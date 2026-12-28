#include "avi.h"
#ifdef _WIN32
#define COBJMACROS
#include <windows.h>
#include <initguid.h>
#include <wincodec.h>
#endif
#include <stdlib.h>
#include <string.h>
#define STBI_WRITE_NO_STDIO
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb/stb_image_write.h"

/* ------------------------------------------------------------------ Motion JPEG AVI */
static void put32(FILE *f, uint32_t v)
{
    uint8_t b[4] = { (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24) };
    fwrite(b, 1, 4, f);
}

static void fourcc(FILE *f, const char *c) { fwrite(c, 1, 4, f); }

/* Share the header layout with the FFmpeg pipe. Its uncompressed
 * top-down BGR and PCM chunks have no index or known final length. */
static void word(uint8_t **p, uint16_t v)
{
    *(*p)++=v;
    *(*p)++=v>>8;
}

static void dword(uint8_t **p, uint32_t v)
{
    word(p,v);
    word(p,v>>16);
}

static void tag(uint8_t **p, const char *s)
{
    memcpy(*p,s,4);
    *p+=4;
}

size_t avi_header(avi *a, uint8_t header[AVI_HEADER_MAX], int raw)
{
    uint8_t *f=header;
    tag(&f, "RIFF"); dword(&f, raw ? 0xffffffffu : 0); tag(&f, "AVI ");
    tag(&f, "LIST"); dword(&f, 4 + 8 + 56 + 8 + 4 + 8 + 56 + 8 + 40 + (a->audio ? 100 : 0)); tag(&f, "hdrl");
    tag(&f, "avih"); dword(&f, 56);
    dword(&f, 1000000 / a->fps);         /* microseconds a frame */
    dword(&f, a->max_chunk * a->fps);
    dword(&f, 0);
    dword(&f, raw ? 0 : 0x10);           /* file has an index */
    dword(&f, a->frames);
    dword(&f, 0);
    dword(&f, a->audio ? 2 : 1);            /* streams */
    dword(&f, a->max_chunk);
    dword(&f, a->w); dword(&f, a->h);
    dword(&f, 0); dword(&f, 0); dword(&f, 0); dword(&f, 0);
    tag(&f, "LIST"); dword(&f, 4 + 8 + 56 + 8 + 40); tag(&f, "strl");
    tag(&f, "strh"); dword(&f, 56);
    tag(&f, "vids"); tag(&f, raw ? "DIB " : "MJPG");
    dword(&f, 0); word(&f, 0); word(&f, 0); dword(&f, 0);
    dword(&f, 1); dword(&f, a->fps);      /* scale, rate */
    dword(&f, 0); dword(&f, a->frames);
    dword(&f, a->max_chunk);
    dword(&f, 0xFFFFFFFF); dword(&f, 0);
    word(&f, 0); word(&f, 0); word(&f, (uint16_t)a->w); word(&f, (uint16_t)a->h);
    tag(&f, "strf"); dword(&f, 40);
    dword(&f, 40); dword(&f, a->w); dword(&f, raw ? -a->h : a->h);
    word(&f, 1); word(&f, 24);
    if (raw) dword(&f,0); else tag(&f, "MJPG");
    dword(&f, a->w * a->h * 3);
    dword(&f, 0); dword(&f, 0); dword(&f, 0); dword(&f, 0);
    if (a->audio) {
        tag(&f, "LIST"); dword(&f, 92); tag(&f, "strl");
        tag(&f, "strh"); dword(&f, 56);
        tag(&f, "auds"); dword(&f, 0);
        dword(&f, 0); dword(&f, 0); dword(&f, 0);
        dword(&f, 4); dword(&f, 176400);
        dword(&f, 0); dword(&f, a->frames * (44100 / a->fps));
        dword(&f, 176400 / a->fps); dword(&f, 0xFFFFFFFF); dword(&f, 4);
        dword(&f, 0); dword(&f, 0);
        tag(&f, "strf"); dword(&f, 16);
        word(&f, 1); word(&f, 2); dword(&f, 44100); dword(&f, 176400);
        word(&f, 4); word(&f, 16);
    }
    tag(&f, "LIST"); dword(&f, raw ? 0xffffffffu : 0);
    a->movi = (long)(f-header);
    tag(&f, "movi");
    return f-header;
}

static void avi_headers(avi *a)
{
    uint8_t header[AVI_HEADER_MAX];
    size_t size=avi_header(a,header,0);
    fseek(a->f,0,SEEK_SET);
    fwrite(header,1,size,a->f);
}

static int open_stream(avi *a, const char *path, int w, int h, int fps, int audio)
{
    memset(a, 0, sizeof *a);
    a->audio = audio;
    a->f = fopen(path, "wb");
    if (!a->f)
        return 0;
    a->w = w;
    a->h = h;
    a->fps = fps;
    avi_headers(a);
    if (ferror(a->f)) {
        fclose(a->f);
        a->f = NULL;
        return 0;
    }
    return 1;
}

int avi_open(avi *a, const char *path, int w, int h, int fps)
{
    return open_stream(a,path,w,h,fps,0);
}

int avi_open_audio(avi *a, const char *path, int w, int h, int fps)
{
    return fps > 0 && 44100 % fps == 0 && w % 4 == 0 && open_stream(a,path,w,h,fps,1);
}

static void jpg_out(void *ctx, void *data, int size)
{
    avi *a = ctx;
    if (a->failed) return;
    if (a->jpg_len + (size_t)size > a->jpg_cap) {
        size_t cap = (a->jpg_len + size) * 2;
        uint8_t *data_out = realloc(a->jpg, cap);
        if (!data_out) { a->failed = 1; return; }
        a->jpg = data_out;
        a->jpg_cap = cap;
    }
    memcpy(a->jpg + a->jpg_len, data, (size_t)size);
    a->jpg_len += (size_t)size;
}

#ifdef _WIN32
/* Windows' SIMD JPEG encoder keeps 1080p captures responsive. The
 * portable encoder is also used if WIC is unavailable. */
static int jpeg_windows(avi *a, const uint8_t *rgb)
{
    static uint8_t *bgr;
    static size_t allocated;
    size_t bytes = (size_t)a->w*a->h*3;
    if (bytes > allocated) {
        void *larger = realloc(bgr,bytes);
        if (!larger) return 0;
        bgr = larger;
        allocated = bytes;
    }
    for (size_t i=0; i<bytes; i+=3) {
        bgr[i] = rgb[i+2];
        bgr[i+1] = rgb[i+1];
        bgr[i+2] = rgb[i];
    }
    if (a->jpg_cap < bytes) {
        void *larger = realloc(a->jpg,bytes);
        if (!larger) return 0;
        a->jpg = larger;
        a->jpg_cap = bytes;
    }
    HRESULT init = CoInitializeEx(NULL,COINIT_MULTITHREADED);
    IWICImagingFactory *factory = NULL;
    IWICStream *stream = NULL;
    IWICBitmapEncoder *enc = NULL;
    IWICBitmapFrameEncode *frame = NULL;
    IPropertyBag2 *options = NULL;
    WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR;
    LARGE_INTEGER zero = {0};
    ULARGE_INTEGER end = {0};
    PROPBAG2 quality = {.pstrName=L"ImageQuality"};
    VARIANT value;
    VariantInit(&value);
    V_VT(&value) = VT_R4;
    V_R4(&value) = .92f;
    int ok = SUCCEEDED(CoCreateInstance(&CLSID_WICImagingFactory,NULL,CLSCTX_INPROC_SERVER,
                                         &IID_IWICImagingFactory,(void **)&factory)) &&
        SUCCEEDED(IWICImagingFactory_CreateStream(factory,&stream)) &&
        SUCCEEDED(IWICStream_InitializeFromMemory(stream,a->jpg,(DWORD)bytes)) &&
        SUCCEEDED(IWICImagingFactory_CreateEncoder(factory,&GUID_ContainerFormatJpeg,NULL,&enc)) &&
        SUCCEEDED(IWICBitmapEncoder_Initialize(enc,(IStream *)stream,WICBitmapEncoderNoCache)) &&
        SUCCEEDED(IWICBitmapEncoder_CreateNewFrame(enc,&frame,&options)) && options &&
        SUCCEEDED(IPropertyBag2_Write(options,1,&quality,&value)) &&
        SUCCEEDED(IWICBitmapFrameEncode_Initialize(frame,options)) &&
        SUCCEEDED(IWICBitmapFrameEncode_SetSize(frame,a->w,a->h)) &&
        SUCCEEDED(IWICBitmapFrameEncode_SetPixelFormat(frame,&format)) &&
        IsEqualGUID(&format,&GUID_WICPixelFormat24bppBGR) &&
        SUCCEEDED(IWICBitmapFrameEncode_WritePixels(frame,a->h,a->w*3,(UINT)bytes,bgr)) &&
        SUCCEEDED(IWICBitmapFrameEncode_Commit(frame)) && SUCCEEDED(IWICBitmapEncoder_Commit(enc)) &&
        SUCCEEDED(IWICStream_Seek(stream,zero,STREAM_SEEK_CUR,&end)) &&
        end.QuadPart>0 && end.QuadPart<=bytes;
    if (ok) a->jpg_len = (size_t)end.QuadPart;
    if (options) IPropertyBag2_Release(options);
    if (frame) IWICBitmapFrameEncode_Release(frame);
    if (enc) IWICBitmapEncoder_Release(enc);
    if (stream) IWICStream_Release(stream);
    if (factory) IWICImagingFactory_Release(factory);
    if (SUCCEEDED(init)) CoUninitialize();
    return ok;
}
#endif

int avi_frame(avi *a, const uint8_t *rgb)
{
    uint32_t n;
    if (a->failed) return 0;
    a->jpg_len = 0;
#ifdef _WIN32
    if (!a->audio || !jpeg_windows(a,rgb))
#endif
    {
        if (!stbi_write_jpg_to_func(jpg_out,a,a->w,a->h,3,rgb,92) || a->failed)
            return 0;
    }
    n = (uint32_t)a->jpg_len;
    if (a->frames * 2 + 2 > a->idx_cap) {
        uint32_t cap = a->idx_cap ? a->idx_cap * 2 : 1024;
        uint32_t *idx = realloc(a->idx, cap * sizeof *idx);
        if (!idx) { a->failed = 1; return 0; }
        a->idx = idx;
        a->idx_cap = cap;
    }
    a->idx[a->frames * 2] = (uint32_t)(ftell(a->f) - a->movi);
    a->idx[a->frames * 2 + 1] = n;
    fourcc(a->f, "00dc");
    put32(a->f, n);
    fwrite(a->jpg, 1, n, a->f);
    if (n & 1)
        fputc(0, a->f);
    if (n > a->max_chunk)
        a->max_chunk = n;
    a->frames++;
    return !ferror(a->f);
}

int avi_frame_av(avi *a, const uint8_t *rgb, const int16_t *pcm)
{
    if (!a->audio || !avi_frame(a,rgb)) return 0;
    unsigned bytes = 176400 / a->fps;
    fourcc(a->f,"01wb");
    put32(a->f,bytes);
    return fwrite(pcm,1,bytes,a->f) == bytes;
}

int avi_close(avi *a)
{
    long end;
    uint32_t i;
    if (!a->f)
        return 0;
    end = ftell(a->f);
    fourcc(a->f, "idx1");
    put32(a->f, a->frames * (a->audio ? 32 : 16));
    for (i = 0; i < a->frames; i++) {
        fourcc(a->f, "00dc");
        put32(a->f, 0x10);              /* key frame */
        put32(a->f, a->idx[i * 2]);
        put32(a->f, a->idx[i * 2 + 1]);
        if (a->audio) {
            fourcc(a->f,"01wb");
            put32(a->f,0x10);
            put32(a->f,a->idx[i*2]+8+a->idx[i*2+1]+(a->idx[i*2+1]&1));
            put32(a->f,176400 / a->fps);
        }
    }
    {
        long total = ftell(a->f);
        avi_headers(a);                 /* now with the frame count and sizes */
        fseek(a->f, a->movi - 8, SEEK_SET);
        fourcc(a->f, "LIST");
        put32(a->f, (uint32_t)(end - a->movi));
        fseek(a->f, 4, SEEK_SET);
        put32(a->f, (uint32_t)(total - 8));
    }
    int ok = !a->failed && !ferror(a->f) && end > 0;
    if (fclose(a->f)) ok = 0;
    free(a->idx);
    free(a->jpg);
    memset(a, 0, sizeof *a);
    return ok;
}


