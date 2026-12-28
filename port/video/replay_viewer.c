/* The live camera runs on the parked game thread. A saved replay gets a
 * private copy of the renderer loaded with its original map. Only camera
 * parameters and recorded poses cross the pipe, never game memory. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#ifdef _WIN32
#include <windows.h>
#endif
#include "platform.h"
#include "port.h"
#include "replays.h"
#include "gpuland.h"
extern const char *port_replay_ini(void);
extern char port_mods_dir[1024];

static ReplayShot request;
static ReplayImage result;
static uint32_t frame_serial;
static SDL_AtomicInt photo_pending;
/* The pipes also signal shutdown. On Windows, pass HD pixels through
 * shared memory and use the pipes only for the request/reply handshake.
 * A full reply must be consumed before submitting another camera. */
typedef struct { ReplayShot shot; ReplayImage image; uint32_t scene[PORT_GL_PACKET/4]; } Exchange;
static Exchange *shared;
static SDL_Renderer *target;
static int flags;
static uint16_t layer_mask[RP_WIDTH*RP_HEIGHT];
static uint8_t requested_palette[768];

void replay_gpu_target(SDL_Renderer *r)
{
    target = r;
    flags = port_gl_replay_ready(r);
    if (!r) result.gpu = 0;
}

const uint16_t *replay_gpu_mask(void) { return layer_mask; }

/* Submit the scene before releasing the shared buffer for the next
 * request. Keep only the compositing keys and indexed fallback locally. */
static void submit_scene(void *capture)
{
    uint32_t pal[256];
    for (int i=0; i<256; i++) {
        const uint8_t *rgb=result.palette+3*i;
        pal[i]=0xff000000u | rgb[0]<<16 | rgb[1]<<8 | rgb[2];
    }
    result.gpu=0;
    if (!target || !capture || !port_gl_render(target,capture,pal)) return;
    const uint16_t *mask=port_gl_mask(capture,0);
    if (!mask) return;
    memcpy(layer_mask,mask,(size_t)result.width*result.height*sizeof *mask);
    result.gpu=1;
}
#ifdef _WIN32
static HANDLE mapping;
static void share_frames(SDL_Environment *env)
{
    char name[96];
    SDL_snprintf(name,sizeof name,"Local\\tnfree-%lu-%llu",GetCurrentProcessId(),
                 (unsigned long long)SDL_GetTicksNS());
    mapping = CreateFileMappingA(INVALID_HANDLE_VALUE,NULL,PAGE_READWRITE,0,sizeof(Exchange),name);
    if (!mapping || GetLastError()==ERROR_ALREADY_EXISTS) return;
    shared = MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(Exchange));
    if (shared) SDL_SetEnvironmentVariable(env,"FREEFALL_VIEWER_BUFFER",name,true);
}
#endif

/* The window thread waits for the corresponding picture before reading it. */
void replay_photo_poll(void)
{
    if (SDL_CompareAndSwapAtomicInt(&photo_pending,1,2))
        SDL_SetAtomicInt(&photo_pending,replay_native(&result,&request) ? 3 : 4);
}

static const char *viewer_map;
const char *replay_viewer_map(void) { return viewer_map; }

/* Restrict map names to the original game resources, including random
 * scenario builder maps. Custom maps use mission 1's shell entry point. */
static int mission_number(const char *map)
{
    static const char *const custom[] = {
        "aren","coas","dval","farm","flat","grid","ice","imbr","keep","lake",
        "penn","sand","smug","vale","wild",NULL
    };
    char name[24];
    for (int i=1; i<=47; i++) {
        if (i==18 || i==28 || (i>=40 && i<=45)) continue;
        SDL_snprintf(name,sizeof name,"miss%d.res",i);
        if (!SDL_strcasecmp(map,name)) return i;
    }
    for (int i=0; custom[i]; i++) {
        SDL_snprintf(name,sizeof name,"miss%s.res",custom[i]);
        if (!SDL_strcasecmp(map,name)) return 1;
    }
    return 0;
}

int replay_viewer_mission(void)
{
    const char *map = SDL_getenv("FREEFALL_VIEWER");
    int n = map ? mission_number(map) : 0;
    if (n) viewer_map = map;
    return n;
}

static int transfer(int writing, void *buf, size_t bytes)
{
#ifdef _WIN32
    HANDLE file = GetStdHandle(writing ? STD_OUTPUT_HANDLE : STD_INPUT_HANDLE);
    while (bytes) {
        DWORD n = 0;
        if (writing) {
            if (!WriteFile(file,buf,bytes,&n,NULL)) return 0;
        } else if (!ReadFile(file,buf,bytes,&n,NULL)) return 0;
        if (!n) return 0;
        bytes -= n;
        buf = (uint8_t *)buf+n;
    }
    return 1;
#else
    return writing ? fwrite(buf,1,bytes,stdout)==bytes && !fflush(stdout) :
                     fread(buf,1,bytes,stdin)==bytes;
#endif
}

void replay_viewer_run(void)
{
    static int ready, last=-1;
    uint8_t signal = 1;
    if (!ready) {
        port_log("Replay renderer ready on %s\n", viewer_map);
#ifdef _WIN32
        const char *name = SDL_getenv("FREEFALL_VIEWER_BUFFER");
        if (name) {
            mapping = OpenFileMappingA(FILE_MAP_ALL_ACCESS,FALSE,name);
            if (!mapping || !(shared=MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(Exchange)))) exit(1);
        }
#endif
        ready = 1;
    }
    int percent = demo_prepare();
    if (percent!=last) {
        signal = last = percent;
        if (!transfer(1,&signal,1)) exit(0);
    }
    if (percent<100) return;
    const int timing = SDL_getenv("FREEFALL_RP_TIME") != NULL;
    for (;;) {
        if (shared) {
            if (!transfer(0,&signal,1)) exit(0);
            request = shared->shot;
        } else if (!transfer(0,&request,sizeof request)) exit(0);
        uint64_t ts=timing ? port_now_us() : 0;
        ReplayImage *out = shared ? &shared->image : &result;
        out->gpu=out->hud_w=out->hud_h=0;
        if (request.step && !replay_restore_frame(out,&request)) exit(1);
        port_gl_replay_mode(request.gpu);
        if (!replay_native(out,&request)) exit(1);
        uint64_t te=timing ? port_now_us() : 0;
        if (out->gpu && (!shared || !port_gl_send(replay_gl_capture,shared->scene))) {
            port_gl_replay_mode(0);
            request.gpu=0;
            if (!replay_native(out,&request)) exit(1);
        }
        if (timing) {
            static uint64_t t, sum, sending;
            static int n;
            if (!n) t=ts;
            sum+=te-ts;
            sending+=port_now_us()-te;
            ++n;
            if (te-t>=1000000) {
                port_log("Worker %d frames, render %.2f ms, send %.2f ms\n",n,sum/(n*1000.),sending/(n*1000.));
                n=0;
                sum=sending=0;
            }
        }
        if (shared ? !transfer(1,&signal,1) : !transfer(1,out,sizeof *out)) exit(0);
    }
}

static SDL_Process *child;
static size_t sent, received;
static int pending, have_frame;
static int progress;
static ReplayImage incoming;

int replay_viewer_available(void) { return child != NULL; }

void replay_viewer_end(void)
{
    if (child) {
        if (!SDL_WaitProcess(child,false,NULL)) SDL_KillProcess(child,true);
        SDL_WaitProcess(child,true,NULL);
        SDL_DestroyProcess(child);
    }
#ifdef _WIN32
    if (shared) UnmapViewOfFile(shared);
    if (mapping) CloseHandle(mapping);
    shared = NULL;
    mapping = NULL;
#endif
    child = NULL;
    progress = pending = have_frame = 0;
}

void replay_viewer_start(const Replay *r)
{
    char binary[1152], folder[1152];
    if (child || !mission_number(r->map)) return;
#ifdef _WIN32
    wchar_t path[1152];
    DWORD len = GetModuleFileNameW(NULL,path,1152);
    if (!len || len>=1152 || !WideCharToMultiByte(CP_UTF8,0,path,-1,binary,sizeof binary,NULL,NULL)) return;
#else
    SDL_snprintf(binary,sizeof binary,"%stnfree",SDL_GetBasePath());
#endif
    replay_folder(folder,sizeof folder);
    SDL_strlcat(folder,"/Viewer",sizeof folder);
    if (!SDL_CreateDirectory(folder)) return;
    const char *args[] = {binary,"--game",port_game_dir,"--cd",port_cd_dir[0] ? port_cd_dir : port_game_dir,
                          "--user",folder,"--music","off",NULL};
    SDL_Environment *env = SDL_CreateEnvironment(true);
    SDL_PropertiesID p = SDL_CreateProperties();
    if (env && p) {
        SDL_UnsetEnvironmentVariable(env,"FREEFALL_VIEWER_BUFFER");
        SDL_UnsetEnvironmentVariable(env,"FREEFALL_DEMO");
        if (r->tape.info.steps) SDL_SetEnvironmentVariable(env,"FREEFALL_DEMO",r->path,true);
#ifdef _WIN32
        share_frames(env);
#endif
        SDL_UnsetEnvironmentVariable(env,"FREEFALL_SCRIPT");
        SDL_UnsetEnvironmentVariable(env,"FREEFALL_SHOT");
        SDL_UnsetEnvironmentVariable(env,"FREEFALL_SOUND_DUMP");
        SDL_SetEnvironmentVariable(env,"FREEFALL_VIEWER",r->map,true);
        SDL_SetEnvironmentVariable(env,"FREEFALL_VIEWER_INI",port_replay_ini(),true);
        SDL_SetEnvironmentVariable(env,"FREEFALL_VIEWER_MODS",port_mods_dir,true);
        SDL_SetEnvironmentVariable(env,"FREEFALL_HIDDEN","1",true);
        SDL_SetEnvironmentVariable(env,"SDL_AUDIO_DRIVER","dummy",true);
        SDL_SetPointerProperty(p,SDL_PROP_PROCESS_CREATE_ARGS_POINTER,args);
        SDL_SetPointerProperty(p,SDL_PROP_PROCESS_CREATE_ENVIRONMENT_POINTER,env);
        SDL_SetNumberProperty(p,SDL_PROP_PROCESS_CREATE_STDIN_NUMBER,SDL_PROCESS_STDIO_APP);
        SDL_SetNumberProperty(p,SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER,SDL_PROCESS_STDIO_APP);
        child = SDL_CreateProcessWithProperties(p);
    }
    SDL_DestroyProperties(p);
    SDL_DestroyEnvironment(env);
    if (!child) {
        port_log("Cannot start replay renderer: %s\n",SDL_GetError());
        replay_viewer_end();
    }
}

int replay_viewer_progress(void)
{
    if (!child) return -1;
    while (progress<100) {
        uint8_t value;
        if (!SDL_ReadIO(SDL_GetProcessOutput(child),&value,1)) break;
        progress = value;
    }
    if (SDL_WaitProcess(child,false,NULL)) {
        port_log("Replay renderer exited while loading at %d%%.\n",progress);
        replay_viewer_end();
        return -1;
    }
    return progress;
}

const ReplayImage *replay_view(const Replay *r, const ReplayCamera *c, int wait)
{
    uint64_t deadline = SDL_GetTicks()+ (wait ? 5000 : 8);
    if (!r) {
        request.cam = *c;
        request.gpu = flags;
        request.step = request.count = 0;
        SDL_SetAtomicInt(&photo_pending,1);
        while (SDL_GetAtomicInt(&photo_pending) <= 2) {
            if (SDL_GetTicks()>deadline && SDL_CompareAndSwapAtomicInt(&photo_pending,1,0)) return NULL;
            SDL_Delay(1);
        }
        if (SDL_GetAtomicInt(&photo_pending)!=3) return NULL;
        result.serial=++frame_serial;
        if (result.gpu) submit_scene(replay_gl_capture);
        return &result;
    }
    if (!child || progress!=100) return NULL;
    int gpu = shared && !c->reference ? flags : 0;
    int same=request.gpu==gpu && request.step==r->step && request.frame==(uint32_t)r->current &&
             !memcmp(&request.cam,c,sizeof *c);
    if (!pending && have_frame && same) return &result;
    /* Allow at most one outstanding request. The UI stays responsive
     * during a drag. Export and screenshots always wait for the exact shot. */
    int earlier = pending && !same, queued=0;
    for (;;) {
        if (!pending) {
            request.cam = *c;
            request.gpu=gpu;
            memcpy(requested_palette,r->frame.pic.palette,sizeof requested_palette);
            request.eye = r->frame.eye;
            request.player = r->frame.pic.player;
            request.count = r->frame.pic.count;
            request.has_effects = r->head.magic[6]>='4';
            request.step = r->step;
            request.frame = r->current;
            if (request.has_effects) request.effects = r->frame.effects;
            request.poses = r->frame.poses;
            memcpy(request.pose,r->frame.pose,request.poses*sizeof *request.pose);
            memcpy(request.units,r->frame.units,request.count*sizeof *request.units);
            if (shared) shared->shot = request;
            sent = received = 0;
            pending = 1;
        }
        size_t to_send = shared ? 1 : sizeof request;
        size_t to_read = shared ? 1 : sizeof incoming;
        if (sent < to_send)
            sent += SDL_WriteIO(SDL_GetProcessInput(child),(uint8_t *)&request+sent,to_send-sent);
        if (queued && !wait) return &result;
        if (sent == to_send) {
            size_t got = SDL_ReadIO(SDL_GetProcessOutput(child),(uint8_t *)&incoming+received,to_read-received);
            received += got;
            if (received == to_read) {
                result = shared ? shared->image : incoming;
                result.serial=++frame_serial;
                memcpy(result.palette,requested_palette,sizeof result.palette);
                if (result.gpu && shared) submit_scene(port_gl_receive(shared->scene,result.width,result.height));
                have_frame = 1;
                pending = 0;
                if (!earlier) return &result;
                /* Start the newest camera while the display presents this
                 * frame. Intermediate scrub positions can be discarded. */
                earlier = 0;
                queued = 1;
                continue;
            }
            if (got && SDL_GetTicks()<deadline) continue;
        }
        if (SDL_WaitProcess(child,false,NULL)) {
            port_log("Replay renderer exited.\n");
            replay_viewer_end();
            return NULL;
        }
        if (SDL_GetTicks()>=deadline) return !wait && have_frame ? &result : NULL;
        SDL_Delay(1);
    }
}

extern Replay demo_movie;
extern unsigned long tn_ticks;
/* Only the viewer owns this cache. Finish the original input simulation
 * before accepting any camera requests. The timeline can then move either
 * way without changing combat or restarting the viewer. */
typedef struct {
    uint8_t *bytes;
    int64_t offset;
    uint32_t size, step, ticks;
    uint16_t width, height, count, key;
    float zoom, center;
} CachedView;

#define COCKPIT_GROUP 12
static CachedView *views;
#define PILOT_BYTES (RP_MAX_PIXELS+(RP_MAX_PIXELS+7)/8)
static uint8_t last_pixels[PILOT_BYTES], pixels[PILOT_BYTES];
static union {
    ReplayPose poses[RP_POSES];
    uint8_t data[sizeof(ReplayPose)*RP_POSES + PILOT_BYTES*2];
} scratch;

#ifdef _WIN32
#include <windows.h>
#include <fcntl.h>
#include <io.h>
static FILE *temporary_cache(void)
{
    wchar_t dir[MAX_PATH], path[MAX_PATH];
    DWORD n = GetTempPathW(MAX_PATH,dir);
    if (!n || n>=MAX_PATH || !GetTempFileNameW(dir,L"tnr",0,path)) return NULL;
    HANDLE h = CreateFileW(path,GENERIC_READ|GENERIC_WRITE,0,NULL,OPEN_EXISTING,
                           FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_DELETE_ON_CLOSE,NULL);
    if (h==INVALID_HANDLE_VALUE) { DeleteFileW(path); return NULL; }
    int fd = _open_osfhandle((intptr_t)h,_O_BINARY|_O_RDWR);
    if (fd<0) { CloseHandle(h); return NULL; }
    FILE *f = _fdopen(fd,"w+b");
    if (!f) _close(fd);
    return f;
}
#define cache_seek _fseeki64
#else
#define temporary_cache tmpfile
#define cache_seek fseeko
#endif

static FILE *overflow;
static uint64_t stored, spilled;
static unsigned animations;

static int cache_view(Replay *r)
{
    unsigned i = r->current;
    CachedView *v = views+i;
    int w=port_video.w, h=port_video.h, pitch=port_video.pitch;
    uint32_t base=port_video.start;
    if (w<=0 || w>640 || h<=0 || h>480 || pitch<w ||
        base+(uint64_t)pitch*(h-1)+w>PORT_VRAM_KB*1024u) return 0;
    v->step = demo_position();
    v->ticks = tn_ticks;
    v->width = w;
    v->height = h;
    v->key = !(i%COCKPIT_GROUP) || w!=v[-1].width || h!=v[-1].height;
    int bytes=w*h+(w*h+7)/8;
    if (v->key) memset(last_pixels,0,bytes);
    for (int y=0; y<h; y++)
        memcpy(pixels+y*w,port_video.vram+base+y*pitch,w);
    v->zoom=replay_helmet(pixels,w,h,&v->center);
    v->count = replay_gather_gaits(&r->frame,scratch.poses);
    animations += v->count;
    unsigned prefix = v->count*sizeof(ReplayPose);
    v->size = prefix+replay_pack(scratch.data+prefix,last_pixels,pixels,bytes);
    if (stored+v->size<=384u*1024*1024) v->bytes = SDL_malloc(v->size);
    if (v->bytes) {
        memcpy(v->bytes,scratch.data,v->size);
        stored += v->size;
    } else {
        /* Limit the 32-bit process's address space even on hour-long
         * recordings. The OS discards this file on close or cancellation. */
        if (!overflow) overflow = temporary_cache();
        if (!overflow || fwrite(scratch.data,1,v->size,overflow)!=v->size) return 0;
        v->offset = spilled;
        spilled += v->size;
    }
    return 1;
}

static uint8_t *read_view(const CachedView *v);

static void finish_gaits(unsigned frames)
{
    for (unsigned i=0; i<frames; i++) {
        CachedView *v=views+i;
        if (!v->count) continue;
        uint8_t *data=read_view(v);
        if (!data) exit(1);
        replay_animate((ReplayPose *)data,v->count);
        size_t n=v->count*sizeof(ReplayPose);
        if (!v->bytes && (cache_seek(overflow,v->offset,SEEK_SET) || fwrite(data,1,n,overflow)!=n)) exit(1);
    }
}

unsigned demo_prepare(void)
{
    Replay *r=&demo_movie;
    if (!r->file) return 100;
    if (!views) {
        views = SDL_calloc(r->head.frames,sizeof *views);
        if (!views) exit(1);
    }
    if (demo_position()==r->step) {
        if (!cache_view(r)) {
            port_log("Replay cache: could not store frame %d\n",r->current);
            exit(1);
        }
        if (r->current+1==(int)r->head.frames) {
            finish_gaits(r->head.frames);
            port_log("Replay cache: %u frames, %u offscreen poses, %.1f MB RAM, %.1f MB temporary\n",
                     r->head.frames,animations,stored/1e6,spilled/1e6);
            return 100;
        }
        if (!replay_seek(r,r->current+1) || r->step<=demo_position()) exit(1);
    }
    return demo_position()*99/r->tape.info.steps;
}

static uint8_t *read_view(const CachedView *v)
{
    if (v->bytes) return v->bytes;
    if (!overflow || cache_seek(overflow,v->offset,SEEK_SET) ||
        fread(scratch.data,1,v->size,overflow)!=v->size) return NULL;
    return scratch.data;
}

int replay_restore_frame(ReplayImage *image, ReplayShot *shot)
{
    if (!views || shot->frame>=demo_movie.head.frames) return 0;
    CachedView *v=views+shot->frame;
    if (v->step!=shot->step) return 0;
    tn_ticks=v->ticks;
    shot->animated=v->count!=0;
    if (shot->cam.mode==RP_PILOT) {
        int n=v->width*v->height;
        n+=(n+7)/8;
        image->hud_w=v->width;
        image->hud_h=v->height;
        image->center_y=v->center;
        shot->pilot_zoom=v->zoom;
        memset(image->hud,0,n);
        CachedView *k=v;
        while (!k->key) k--;
        for (; k<=v; k++) {
            const uint8_t *p=read_view(k);
            size_t off=k->count*sizeof(ReplayPose);
            if (!p || !replay_unpack(image->hud,n,p+off,k->size-off)) return 0;
        }
    }
    if (v->count) {
        const ReplayPose *pose=(const ReplayPose *)read_view(v);
        if (!pose) return 0;
        for (int j=0; j<v->count; j++)
            for (int i=0; i<shot->poses; i++)
                if (pose[j].id==shot->pose[i].id) {
                    shot->pose[i]=pose[j];
                    break;
                }
    }
    return 1;
}
