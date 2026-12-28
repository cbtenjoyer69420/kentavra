/* Replay library and playback transport. Window thread only, including camera
 * input. While open, the game thread waits in port_frame_limit. */
#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "stb/stb_truetype.h"
#include "platform.h"
#include "port.h"
#include "replays.h"
#include "avi.h"
#include "gpuland.h"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

extern const unsigned char port_font_sans_bold[];
extern int port_menu_replays, port_missions_open, port_ms_fading, port_game_typing;
extern unsigned char game_in_mission;
extern volatile int port_audio_mute;
#define ROWS 7
#define CLIP_W RP_WIDTH
#define CLIP_H RP_HEIGHT
#define ACCENT 0xe5b969
#define WHITE 0xe0dfcf
#define MUTED 0xaba891
#define GOLD 0xffc76e
#define PANEL 0x101111
#define BASE 0x050606

static SDL_AtomicInt opened;
static SDL_Renderer *renderer;
static SDL_Texture *atlas, *picture, *helmet;
static stbtt_bakedchar glyph[96];
static int pic_w, pic_h, uploaded = -1, uploaded_mode;
static float k, left, top, mx, my;
static int screen_w, screen_h;
static SDL_FRect entry;
static Replay movie;
static ReplayCamera camera;
static const float rates[] = { .25f, .5f, 1, 2, 4 };
static const char *cameras[] = {"Cockpit", "Clean HD", "Chase HD", "Orbit HD", "Free cam HD"};
static int playing, paused, speed, hidden, drag, loop, old_mute, last_status;
static int dirty, selected, count, bad, marker_in, marker_out;
static double position;
static SDL_AudioStream *sound;
static int photo, snapshot, use_saved, loading, preparing, packet_percent;
static uint64_t prepare_start;
static int clip_fps(void) { return port_smooth_fps ? 60 : 30; }
static const ReplayImage *native;
static void silence(void)
{
    if (sound) SDL_ClearAudioStream(sound);
}

static void play_audio(void)
{
    static double queued;
    static int last_speed;
    if (!sound) return;
    if (paused || drag == 2) { silence(); return; }
    int frames = SDL_max(SDL_GetAudioStreamQueued(sound),0)/4;
    if (!frames || last_speed != speed || fabs(queued-position-frames*rates[speed]/44.1) > 65) {
        silence();
        frames = 0;
        queued = position;
        last_speed = speed;
    }
    int16_t pcm[2*2940];
    if (frames < 2205) {
        int n = 2940-frames;
        replay_audio(&movie,queued,rates[speed],pcm,n);
        SDL_PutAudioStreamData(sound,pcm,4*n);
        queued += n*rates[speed]/44.1;
    }
}

static void close_sound(void)
{
    if (sound) SDL_DestroyAudioStream(sound);
    sound = NULL;
}
static uint64_t last_us, notice_until;
static char **names;
static char dir[1080], message[128];
static avi video;
static SDL_Texture *stage;
static unsigned submitted;
static struct {
    SDL_Thread *thread;
    SDL_Semaphore *ready, *done;
    int quit, result;
    unsigned index;
    uint8_t rgb[2][CLIP_W*CLIP_H*3];
    int16_t pcm[2][1470*2];
} encoder;

/* One pipe for interleaved uncompressed frames and audio. No intermediate
 * movie on disk. FFmpeg sees fixed-rate timestamps even when the display
 * stalls. The original Motion JPEG writer remains available without it. */
static SDL_Process *ffmpeg;
#ifdef _WIN32
static HANDLE encoder_process, encoder_input;
#endif

static int recording(void) { return ffmpeg || video.f; }

static int pipe_write(const void *bytes, size_t size)
{
#ifdef _WIN32
    DWORD sent=0;
    return encoder_input && WriteFile(encoder_input,bytes,(DWORD)size,&sent,NULL) && sent==size;
#else
    SDL_IOStream *io=SDL_GetProcessInput(ffmpeg);
    if (!io) return 0;
    while (size) {
        size_t n=SDL_WriteIO(io,bytes,size);
        if (!n) {
            if (SDL_GetIOStatus(io)!=SDL_IO_STATUS_NOT_READY || SDL_WaitProcess(ffmpeg,false,NULL)) return 0;
            SDL_Delay(1);
            continue;
        }
        bytes=(const uint8_t *)bytes+n;
        size-=n;
    }
    return 1;
#endif
}

static int finish_mp4(void)
{
    int code=-1;
#ifdef _WIN32
    CloseHandle(encoder_input);
    encoder_input=NULL;
#else
    SDL_IOStream *input=SDL_GetProcessInput(ffmpeg);
    if (input) SDL_CloseIO(input);
#endif
    int ok=SDL_WaitProcess(ffmpeg,true,&code);
#ifdef _WIN32
    /* SDL hides the exit status for a background (no console) process. */
    DWORD status;
    if (!encoder_process || !GetExitCodeProcess(encoder_process,&status)) ok=0;
    else code=(int)status;
    if (encoder_process) CloseHandle(encoder_process);
    encoder_process=NULL;
#endif
    SDL_DestroyProcess(ffmpeg);
    ffmpeg=NULL;
    return ok && !code;
}

static int start_mp4(const char *path)
{
    const char *args[]={"ffmpeg","-nostdin","-loglevel","error","-n",
        "-f","avi","-i","pipe:0","-map","0:v:0","-map","0:a:0",
        "-c:v","libx264","-preset","veryfast","-crf","16","-pix_fmt","yuv420p",
        "-vf","scale=out_color_matrix=bt709","-colorspace","bt709",
        "-c:a","aac","-b:a","192k","-movflags","+faststart",path,NULL};
    SDL_PropertiesID props=SDL_CreateProperties();
    if (!props) return 0;
    SDL_SetPointerProperty(props,SDL_PROP_PROCESS_CREATE_ARGS_POINTER,args);
#ifdef _WIN32
    /* A whole BGR frame fits in this pipe. SDL's default 4 KB pipe
     * otherwise needs more than 1,500 handoffs for each picture.
     * SDL duplicates the read handle for the child during creation. */
    HANDLE input=NULL;
    SDL_IOStream *redirect=SDL_IOFromDynamicMem();
    if (!redirect || !CreatePipe(&input,&encoder_input,NULL,CLIP_W*CLIP_H*3+16384) ||
        !SDL_SetPointerProperty(SDL_GetIOProperties(redirect),SDL_PROP_IOSTREAM_WINDOWS_HANDLE_POINTER,input)) {
        if (input) CloseHandle(input);
        if (encoder_input) CloseHandle(encoder_input);
        encoder_input=NULL;
        if (redirect) SDL_CloseIO(redirect);
        SDL_DestroyProperties(props);
        return 0;
    }
    SDL_SetBooleanProperty(props,SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN,true);
    SDL_SetNumberProperty(props,SDL_PROP_PROCESS_CREATE_STDIN_NUMBER,SDL_PROCESS_STDIO_REDIRECT);
    SDL_SetPointerProperty(props,SDL_PROP_PROCESS_CREATE_STDIN_POINTER,redirect);
#else
    SDL_SetNumberProperty(props,SDL_PROP_PROCESS_CREATE_STDIN_NUMBER,SDL_PROCESS_STDIO_APP);
#endif
    ffmpeg=SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);
#ifdef _WIN32
    CloseHandle(input);
    SDL_CloseIO(redirect);
    if (!ffmpeg) {
        CloseHandle(encoder_input);
        encoder_input=NULL;
    }
#endif
    if (!ffmpeg) {
        port_log("MP4 encoder unavailable: %s\n",SDL_GetError());
        return 0;
    }
#ifdef _WIN32
    DWORD pid=(DWORD)SDL_GetNumberProperty(SDL_GetProcessProperties(ffmpeg),SDL_PROP_PROCESS_PID_NUMBER,0);
    encoder_process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
#endif
    video=(avi){.w=CLIP_W,.h=CLIP_H,.fps=clip_fps(),.audio=1,.max_chunk=CLIP_W*CLIP_H*3};
    uint8_t header[AVI_HEADER_MAX];
    size_t bytes=avi_header(&video,header,1);
    if (pipe_write(header,bytes)) return 1;
    finish_mp4();
    return 0;
}

static int mp4_frame(int i)
{
    uint32_t frame[]={SDL_FOURCC('0','0','d','b'),sizeof encoder.rgb[i]};
    uint32_t sound[]={SDL_FOURCC('0','1','w','b'),176400u/video.fps};
    if (!pipe_write(frame,sizeof frame) || !pipe_write(encoder.rgb[i],frame[1]) ||
        !pipe_write(sound,sizeof sound) || !pipe_write(encoder.pcm[i],sound[1])) return 0;
    video.frames++;
    return 1;
}

/* The queue keeps every effect frame and its corresponding audio. */
static int SDLCALL encode_frames(void *unused)
{
    (void)unused;
    for (;;) {
        SDL_WaitSemaphore(encoder.ready);
        if (encoder.quit) break;
        int i = encoder.index;
        if (ffmpeg) {
            if (!mp4_frame(i)) encoder.result=-1;
        } else if (!avi_frame_av(&video,encoder.rgb[i],encoder.pcm[i])) encoder.result = -1;
        else if (ftell(video.f)>1890000000L || video.frames>=108000) encoder.result = 1;
        SDL_SignalSemaphore(encoder.done);
    }
    return 0;
}

static int start_encoder(void)
{
    submitted = 0;
    encoder.quit = encoder.result = 0;
    encoder.ready = SDL_CreateSemaphore(0);
    encoder.done = SDL_CreateSemaphore(1);
    if (encoder.ready && encoder.done)
        encoder.thread = SDL_CreateThread(encode_frames,"Replay encoder",NULL);
    return encoder.thread != NULL;
}

static int finish_encoder(void)
{
    if (encoder.thread) {
        SDL_WaitSemaphore(encoder.done);
        encoder.quit = 1;
        SDL_SignalSemaphore(encoder.ready);
        SDL_WaitThread(encoder.thread,NULL);
        encoder.thread = NULL;
    }
    if (encoder.ready) SDL_DestroySemaphore(encoder.ready);
    if (encoder.done) SDL_DestroySemaphore(encoder.done);
    encoder.ready = encoder.done = NULL;
    return encoder.result>=0;
}
static uint64_t capture_due;
static char clip_path[1200], video_notice[120];
static uint64_t video_notice_until;

static void stop_video(int ok)
{
    if (!recording()) return;
    int mp4=ffmpeg!=NULL;
    if (!finish_encoder() || !video.frames) ok = 0;
    if (!(mp4 ? finish_mp4() : avi_close(&video))) ok = 0;
    if (stage) SDL_DestroyTexture(stage);
    stage = NULL;
    snprintf(video_notice,sizeof video_notice,"%s",ok ? (mp4 ? "MP4 saved in Replays" : "AVI saved in Replays") : "Video capture failed");
    video_notice_until = port_now_us()+4000000;
    port_log("%s: %s\n",video_notice,clip_path);
    if (ok) snprintf(message,sizeof message,"Video saved as %s",strrchr(clip_path,'/')+1);
    else snprintf(message,sizeof message,"Video capture failed. Check available disk space.");
}

static void toggle_video(void)
{
    if (recording()) { stop_video(1); return; }
    SDL_PathInfo info;
    for (int i = 1; i <= 9999; i++) {
        char fallback[1200];
        snprintf(fallback,sizeof fallback,"%s/clip-%04d.avi",dir,i);
        if (SDL_GetPathInfo(fallback,&info)) continue;
        snprintf(clip_path,sizeof clip_path,"%s/clip-%04d.mp4",dir,i);
        if (SDL_GetPathInfo(clip_path,&info)) continue;
        stage = SDL_CreateTexture(renderer,SDL_PIXELFORMAT_XRGB8888,SDL_TEXTUREACCESS_TARGET,CLIP_W,CLIP_H);
        if (stage && !start_mp4(clip_path)) {
            SDL_strlcpy(clip_path,fallback,sizeof clip_path);
            avi_open_audio(&video,clip_path,CLIP_W,CLIP_H,clip_fps());
        }
        if (recording()) {
            if (!start_encoder()) { stop_video(0); return; }
            capture_due = 0;
            return;
        }
        if (stage) SDL_DestroyTexture(stage);
        stage = NULL;
        break;
    }
    snprintf(video_notice,sizeof video_notice,"Could not start video capture");
    video_notice_until = port_now_us()+4000000;
    hidden = 0;
}

int replay_menu_open(void) { return SDL_GetAtomicInt(&opened); }
int replay_look(void) { return (photo || (playing && camera.mode >= RP_ORBIT)) && hidden; }

void replay_renderer_gone(void)
{
    stop_video(1);
    if (picture) SDL_DestroyTexture(picture);
    if (atlas) SDL_DestroyTexture(atlas);
    replay_gpu_target(NULL);
    if (helmet) SDL_DestroyTexture(helmet);
    atlas = picture = helmet = NULL;
    renderer = NULL;
    uploaded = -1;
}

void replay_shutdown(void)
{
    stop_video(1);
    replay_viewer_end();
    close_sound();
    replay_close(&movie);
    SDL_free(names);
    names = NULL;
}

static void make_font(void)
{
    static unsigned char alpha[512*512];
    static uint32_t pixels[512*512];
    if (stbtt_BakeFontBitmap(port_font_sans_bold, 0, 48, alpha, 512, 512, 32, 96, glyph) <= 0)
        return;
    for (int i = 0; i < 512*512; i++)
        pixels[i] = 0xffffff | (uint32_t)alpha[i] << 24;
    atlas = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, 512, 512);
    if (atlas) {
        SDL_UpdateTexture(atlas, NULL, pixels, 512*4);
        SDL_SetTextureBlendMode(atlas, SDL_BLENDMODE_BLEND);
    }
}

static void label(float x, float y, float size, unsigned col, const char *s)
{
    float scale = size*k/48;
    if (!atlas) make_font();
    if (!atlas) return;
    SDL_SetTextureColorMod(atlas, col >> 16, col >> 8, col);
    float pen = left+x*k;
    for (; *s; s++) {
        int ch = (unsigned char)*s;
        stbtt_bakedchar *g = glyph + (ch < 32 || ch >= 128 ? '?' : ch) - 32;
        SDL_FRect src = { g->x0, g->y0, g->x1-g->x0, g->y1-g->y0 };
        SDL_FRect dst = { pen+g->xoff*scale, top+y*k+g->yoff*scale, src.w*scale, src.h*scale };
        if (src.w) SDL_RenderTexture(renderer, atlas, &src, &dst);
        pen += g->xadvance*scale;
    }
}

static void box(float x, float y, float w, float h, unsigned col)
{
    SDL_SetRenderDrawColor(renderer, col >> 16, col >> 8, col, 255);
    SDL_RenderFillRect(renderer, &(SDL_FRect){ left+x*k, top+y*k, w*k, h*k });
}

static int hit(int x, int y, int w, int h)
{
    return mx >= x && my >= y && mx < x+w && my < y+h;
}

static void button(int x, int y, int w, const char *name, int active)
{
    int hover = hit(x,y,w,38);
    box(x,y,w,38, hover ? WHITE : active ? ACCENT : 0x242524);
    label(x+12,y+25,19,hover || active ? BASE : WHITE,name);
}

static void clock_text(char *buf, uint32_t ms)
{
    snprintf(buf, 24, "%02u:%02u.%02u", ms/60000, ms/1000%60, ms/10%100);
}

static int newest(const void *a, const void *b)
{
    return strcmp(*(const char *const *)b, *(const char *const *)a);
}

static void filename(int i, char path[1400])
{
    snprintf(path, 1400, "%s/%s", dir, names[i]);
}

static void select_row(int i)
{
    char path[1400];
    selected = SDL_clamp(i, 0, SDL_max(0,count-1));
    uploaded = -1;
    bad = 0;
    replay_close(&movie);
    if (count) {
        filename(selected, path);
        bad = !replay_load(&movie,path);
    }
}

static void refresh(void)
{
    dirty = 1;
    SDL_free(names);
    replay_folder(dir,sizeof dir);
    count = 0;
    names = SDL_GlobDirectory(dir,"*.tnr",SDL_GLOB_CASEINSENSITIVE,&count);
    if (!names) count = 0;
    if (count) SDL_qsort(names,count,sizeof *names,newest);
    select_row(0);
}

static void show_library(void)
{
    old_mute = port_audio_mute;
    port_audio_mute = 1;
    port_music_pause(1);
    playing = drag = hidden = 0;
    message[0] = 0;
    SDL_SetAtomicInt(&opened,1);
    refresh();
}

static void back(void)
{
    stop_video(1);
    drag = hidden = photo = snapshot = preparing = loading = 0;
    native = NULL;
    close_sound();
    replay_viewer_end();
    if (playing) {
        playing = 0;
        select_row(selected);
        return;
    }
    replay_close(&movie);
    SDL_free(names);
    names = NULL;
    count = 0;
    port_audio_mute = old_mute;
    port_music_pause(0);
    SDL_SetAtomicInt(&opened,0);
}

static void start(void)
{
    if (!movie.file) return;
    preparing = 1;
    packet_percent = 0;
    prepare_start = port_now_us();
    replay_viewer_start(&movie);
}

/* The transport and audio clock do not exist until both the timeline
 * and the renderer have finished. Esc remains available during loading. */
static void prepare(void)
{
    if (packet_percent<100) packet_percent=replay_preload(&movie);
    int pct = replay_viewer_progress();
    if (packet_percent<0 || (pct<0 && movie.tape.info.steps)) {
        preparing=0;
        replay_viewer_end();
        select_row(selected);
        snprintf(message,sizeof message,"Could not prepare replay. Check the file and viewer log.");
        return;
    }
    if (pct<0) pct=100; /* pre-v5 files also have saved pictures */
    if (packet_percent<100 || pct<100) {
        char text[100];
        int done=movie.tape.info.steps ? (packet_percent+9*pct)/10 : packet_percent;
        snprintf(text,sizeof text,"Preparing replay    %d%%",done);
        label(238,276,26,WHITE,text);
        box(238,306,484,5,0x48483c);
        box(238,306,4.84f*done,5,ACCENT);
        label(238,352,17,MUTED,packet_percent<100 ? "Checking frames and audio" : "Simulating mission and caching cameras");
        label(238,399,17,MUTED,"Esc    Cancel");
        return;
    }
    preparing=0;
    port_log("Replay prepared in %.2f s\n",(port_now_us()-prepare_start)*1e-6);
    use_saved = movie.head.magic[6]<'4';
    replay_camera_reset(&camera,&movie,RP_CLEAN);
    if (movie.tape.info.steps) {
        replay_gpu_target(renderer);
        native=replay_view(&movie,&camera,1);
        if (!native) {
            replay_viewer_end();
            select_row(selected);
            snprintf(message,sizeof message,"Cannot render replay. Check the viewer log.");
            return;
        }
    }
    if (movie.head.magic[6]>='3') {
        SDL_AudioSpec spec = {.format=SDL_AUDIO_S16LE,.channels=2,.freq=44100};
        sound = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK,&spec,NULL,NULL);
        if (sound) SDL_ResumeAudioStreamDevice(sound);
        else port_log("Replay audio: %s\n",SDL_GetError());
    }
    playing = 1;
    hidden = 1;
    paused = drag = loop = marker_in = 0;
    marker_out = movie.head.frames-1;
    speed = 2;
    position = 0;
    loading = 0;
    last_us = port_now_us();
    port_log("Playing replay %s, %u frames\n", names[selected],movie.head.frames);
}

static void toggle_record(void)
{
    int on = !replay_wanted();
    replay_arm(on);
    if (on) {
        snprintf(message,sizeof message,"Recording starts when you enter or resume a mission.");
        if (game_in_mission) back();
    } else
        snprintf(message,sizeof message,"Recording off.");
}

static int frame_at(double ms)
{
    int lo = 0, hi = movie.head.frames;
    while (hi-lo > 1) {
        int mid = (hi+lo)/2;
        if (movie.index[mid].ms <= ms) lo = mid;
        else hi = mid;
    }
    return lo;
}

static void jump(int frame)
{
    frame = SDL_clamp(frame,0,(int)movie.head.frames-1);
    silence();
    position = movie.index[frame].ms;
    last_us = port_now_us();
}

static void scrub(void)
{
    jump(frame_at(SDL_clamp((mx-44)/872,0.f,1.f)*movie.head.duration));
}

static void choose_camera(int mode)
{
    use_saved = movie.head.magic[6]<'4';
    native = NULL;
    if (mode >= RP_ORBIT && !replay_viewer_available()) {
        snprintf(video_notice,sizeof video_notice,"3D camera unavailable for this file");
        video_notice_until = port_now_us()+3000000;
        hidden = 0;
        mode = RP_CLEAN;
    }
    if (camera.mode == RP_ORBIT && mode == RP_FLY)
        camera.mode = RP_FLY;
    else
        replay_camera_reset(&camera,&movie,mode);
    uploaded = -1;
}

static void photo_reset(void)
{
    camera = (ReplayCamera){.zoom=1,.speed=1};
    native = replay_view(NULL,&camera,1);
    if (!native) { back(); return; }
    camera.mode = RP_FLY;
    camera.x = native->eye.x/65536.f;
    camera.y = native->eye.y/65536.f;
    camera.z = native->eye.z/65536.f;
    camera.yaw = native->eye.yaw/10430.378f;
    camera.pitch = native->eye.pitch/10430.378f;
}

static void enter_photo(void)
{
    if (!replay_menu_open()) {
        old_mute = port_audio_mute;
        port_audio_mute = 1;
        port_music_pause(1);
        SDL_SetAtomicInt(&opened,1);
    }
    replay_folder(dir,sizeof dir);
    SDL_CreateDirectory(dir);
    photo = hidden = paused = 1;
    photo_reset();
    last_us = port_now_us();
}

static void action(SDL_Scancode sc)
{
    if (sc == SDL_SCANCODE_ESCAPE) { back(); return; }
    if ((playing || photo) && (sc == SDL_SCANCODE_RETURN || sc == SDL_SCANCODE_KP_ENTER)) {
        snapshot = 1;
        return;
    }
    if (photo) {
        if (sc == SDL_SCANCODE_H) hidden = !hidden;
        if (sc == SDL_SCANCODE_R) photo_reset();
        if (sc == SDL_SCANCODE_V) toggle_video();
        return;
    }
    if (!playing) {
        switch (sc) {
        case SDL_SCANCODE_R: toggle_record(); break;
        case SDL_SCANCODE_UP: select_row(selected-1); break;
        case SDL_SCANCODE_DOWN: select_row(selected+1); break;
        case SDL_SCANCODE_PAGEUP: select_row(selected-ROWS); break;
        case SDL_SCANCODE_PAGEDOWN: select_row(selected+ROWS); break;
        case SDL_SCANCODE_HOME: select_row(0); break;
        case SDL_SCANCODE_END: select_row(count-1); break;
        case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: start(); break;
        default: break;
        }
        return;
    }
    int frame = frame_at(position);
    switch (sc) {
    case SDL_SCANCODE_SPACE: case SDL_SCANCODE_P: case SDL_SCANCODE_PAUSE:
        if (paused && frame == (int)movie.head.frames-1) jump(loop ? marker_in : 0);
        paused = !paused;
        last_us = port_now_us();
        break;
    case SDL_SCANCODE_COMMA: case SDL_SCANCODE_PERIOD:
        paused = 1;
        jump(frame + (sc == SDL_SCANCODE_COMMA ? -1 : 1));
        break;
    case SDL_SCANCODE_LEFT: jump(frame_at(position-5000)); break;
    case SDL_SCANCODE_RIGHT: jump(frame_at(position+5000)); break;
    case SDL_SCANCODE_HOME: jump(0); break;
    case SDL_SCANCODE_END: paused = 1; jump(movie.head.frames-1); break;
    case SDL_SCANCODE_MINUS: case SDL_SCANCODE_KP_MINUS: speed = SDL_max(speed-1,0); break;
    case SDL_SCANCODE_EQUALS: case SDL_SCANCODE_KP_PLUS: speed = SDL_min(speed+1,4); break;
    case SDL_SCANCODE_H: hidden = !hidden; break;
    case SDL_SCANCODE_V: toggle_video(); break;
    case SDL_SCANCODE_6: case SDL_SCANCODE_7:
        choose_camera(sc==SDL_SCANCODE_6 ? RP_CLEAN : RP_CHASE);
        use_saved = movie.head.magic[6]<'5';
        camera.reference = !use_saved;
        native = NULL;
        break;
    case SDL_SCANCODE_F: choose_camera((camera.mode+1)%5); break;
    case SDL_SCANCODE_1: case SDL_SCANCODE_2: case SDL_SCANCODE_3: case SDL_SCANCODE_4: case SDL_SCANCODE_5:
        choose_camera(sc-SDL_SCANCODE_1); break;
    case SDL_SCANCODE_R: choose_camera(camera.mode); break;
    case SDL_SCANCODE_TAB:
        if (replay_viewer_available()) replay_camera_target(&camera,&movie);
        else choose_camera(RP_ORBIT);
        break;
    case SDL_SCANCODE_I:
        marker_in = frame;
        if (marker_in >= marker_out) marker_out = movie.head.frames-1;
        break;
    case SDL_SCANCODE_O:
        marker_out = frame;
        if (marker_out <= marker_in) marker_in = 0;
        break;
    case SDL_SCANCODE_L:
        loop = !loop;
        if (loop) jump(marker_in);
        break;
    default: break;
    }
}

static void click(void)
{
    if (!playing) {
        int row = (int)((my-172)/48);
        int i = selected/ROWS*ROWS + row;
        if (hit(44,172,476,ROWS*48) && i < count) {
            if (selected == i) start();
            else select_row(i);
        } else if (game_in_mission && hit(44,93,290,38)) enter_photo();
        else if (hit(654,58,262,38)) toggle_record();
        else if (hit(550,454,366,38)) start();
        else if (hit(44,520,64,38)) action(SDL_SCANCODE_PAGEUP);
        else if (hit(116,520,64,38)) action(SDL_SCANCODE_PAGEDOWN);
        else if (hit(793,566,123,38)) back();
    } else if (!hidden && hit(355,455,205,38)) {
        toggle_video();
    } else if (!hidden && hit(32,493,896,30)) {
        drag = 2;
        scrub();
    } else if (!hidden && hit(44,532,872,38)) {
        if (mx < 154) action(SDL_SCANCODE_SPACE);
        else if (mx < 226) action(SDL_SCANCODE_COMMA);
        else if (mx < 298) action(SDL_SCANCODE_PERIOD);
        else if (mx < 358) action(SDL_SCANCODE_MINUS);
        else if (mx < 418) action(SDL_SCANCODE_EQUALS);
        else if (mx < 580) action(SDL_SCANCODE_F);
        else if (mx < 681) action(SDL_SCANCODE_L);
        else if (mx < 794) action(SDL_SCANCODE_H);
        else back();
    } else drag = 1;
}

static void mouse_at(float x, float y)
{
    float rx = x, ry = y;
    if (renderer) SDL_RenderCoordinatesFromWindow(renderer,x,y,&rx,&ry);
    mx = (rx-left)/k;
    my = (ry-top)/k;
}

int replay_event(const SDL_Event *e)
{
    int down = e->type == SDL_EVENT_KEY_DOWN;
    int button_event = e->type == SDL_EVENT_MOUSE_BUTTON_DOWN || e->type == SDL_EVENT_MOUSE_BUTTON_UP;
    int hotkey = down && e->key.scancode == SDL_SCANCODE_R && (e->key.mod & SDL_KMOD_ALT);
    if (!replay_menu_open()) {
        if (port_options_open || port_game_options_up || port_game_typing || port_game_dialog_up ||
            port_missions_open || port_ms_fading || port_movies_open || !renderer) return 0;
        if (game_in_mission && down && e->key.scancode == SDL_SCANCODE_P && (e->key.mod & SDL_KMOD_ALT)) {
            if (!e->key.repeat) enter_photo();
            return 1;
        }
        if (hotkey && (game_in_mission || port_menu_replays)) {
            if (!e->key.repeat) show_library();
            return 1;
        }
        if (button_event && port_menu_replays && e->button.button == SDL_BUTTON_LEFT) {
            float x, y;
            SDL_RenderCoordinatesFromWindow(renderer,e->button.x,e->button.y,&x,&y);
            if (port_video.w == 640 && port_video.h == 480 && SDL_PointInRectFloat(&(SDL_FPoint){x,y},&entry)) {
                if (e->type == SDL_EVENT_MOUSE_BUTTON_UP) show_library();
                return 1;
            }
        }
        return 0;
    }
    if (preparing) {
        if (down && (e->key.scancode==SDL_SCANCODE_ESCAPE || hotkey)) {
            replay_viewer_end();
            preparing=0;
            select_row(selected);
        }
        return down || button_event || e->type==SDL_EVENT_MOUSE_MOTION ||
               e->type==SDL_EVENT_MOUSE_WHEEL || e->type==SDL_EVENT_KEY_UP;
    }
    if (down) {
        SDL_Scancode sc = e->key.scancode;
        if (!e->key.repeat || sc == SDL_SCANCODE_COMMA || sc == SDL_SCANCODE_PERIOD ||
            (sc >= SDL_SCANCODE_RIGHT && sc <= SDL_SCANCODE_UP))
        {
            int alt_p = sc == SDL_SCANCODE_P && (e->key.mod & SDL_KMOD_ALT);
            if (alt_p && !photo && !playing && game_in_mission) enter_photo();
            else action(hotkey || (photo && alt_p) ? SDL_SCANCODE_ESCAPE : sc);
        }
    } else if (button_event) {
        mouse_at(e->button.x,e->button.y);
        if (e->type == SDL_EVENT_MOUSE_BUTTON_UP) drag = 0;
        else if (photo) drag = 1;
        else if (e->button.button == SDL_BUTTON_LEFT) click();
        else if (e->button.button == SDL_BUTTON_RIGHT && playing) drag = 1;
    } else if (e->type == SDL_EVENT_MOUSE_MOTION) {
        mouse_at(e->motion.x,e->motion.y);
        if (drag == 2) scrub();
        else if (replay_look() || (drag && (playing || photo)))
            replay_camera_move(&camera,&movie,0,e->motion.xrel/screen_w,e->motion.yrel/screen_h,0);
    } else if (e->type == SDL_EVENT_MOUSE_WHEEL) {
        float z = e->wheel.y * (e->wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1 : 1);
        if (playing || photo) replay_camera_move(&camera,&movie,0,0,0,z);
        else if (z) select_row(selected+(z > 0 ? -1 : 1));
    } else {
        if (e->type == SDL_EVENT_WINDOW_FOCUS_LOST) drag = 0;
        return e->type == SDL_EVENT_KEY_UP || e->type == SDL_EVENT_TEXT_INPUT;
    }
    return 1;
}

typedef struct {
    uint8_t *out;
    const uint8_t *pixels;
    const uint16_t *mask;
    const uint32_t *colors;
    int width, height, pitch;
} ReplayRows;

/* Do the colour lookup and layer key in one pass. The HUD is composited
 * separately, so this pass is shared by all replay cameras. */
static void replay_rows(void *arg, int part, int thread)
{
    const ReplayRows *r=arg;
    int first=part*16, last=SDL_min(first+16,r->height);
    (void)thread;
    for (int y=first; y<last; y++) {
        uint32_t *row=(uint32_t *)(r->out+y*r->pitch);
        const uint8_t *src=r->pixels+y*r->width;
        if (r->mask) {
            const uint16_t *mask=r->mask+y*r->width;
            for (int x=0; x<r->width; x++) {
                unsigned pixel=src[x], kind=PORT_GL_K(mask[x],pixel);
                row[x]=(r->colors[pixel]&0xffffffu) | ((254u-(kind&3)-(kind&4 ? 3 : 0))<<24);
            }
        } else for (int x=0; x<r->width; x++) row[x]=r->colors[src[x]];
    }
}

static void feed(SDL_FRect area, int clean, int preview)
{
    ReplayPicture *p = &movie.frame.pic;
    uint8_t *pixels = movie.frame.pixels;
    int w = p->w, h = p->h;
    float aspect = 4.f/3;
    if (!preview && native) {
        pixels = (uint8_t *)native->pixels;
        w = native->width;
        h = native->height;
        aspect = (float)w/h;
    } else if (clean == RP_CHASE && p->vw && p->vh) {
        pixels += w*h + p->vw*p->vh;
        w = RP_CHASE_W;
        h = RP_CHASE_H;
        aspect = (float)w/h;
    } else if (clean && p->vw && p->vh) {
        pixels += w*h;
        aspect = movie.head.magic[6]>='3' ? (float)p->vw/p->vh : aspect*(float)p->vw*h/(p->vh*w);
        w = p->vw;
        h = p->vh;
    }
    if (!picture || w != pic_w || h != pic_h) {
        if (picture) SDL_DestroyTexture(picture);
        picture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, w,h);
        if (!picture) return;
        SDL_SetTextureBlendMode(picture,SDL_BLENDMODE_NONE);
        SDL_SetTextureScaleMode(picture, SDL_SCALEMODE_NEAREST);
        pic_w = w;
        pic_h = h;
        uploaded = -1;
    }
    int gpu=!preview && native && native->gpu;
    int pilot=!preview && native && clean==RP_PILOT && native->hud_w && native->hud_h;
    static uint32_t serial;
    uint32_t id=!preview && native ? native->serial : 0;
    if (uploaded<0 || (!id && uploaded!=movie.current) || uploaded_mode!=clean || serial!=id) {
        void *out;
        int pitch;
        if (!port_frame_lock(renderer, picture, &out,&pitch)) return;
        uint32_t colors[256];
        for (int i = 0; i < 256; i++) {
            const uint8_t *rgb = (!preview && native ? native->palette : p->palette)+3*i;
            colors[i] = 0xff000000u | rgb[0]<<16 | rgb[1]<<8 | rgb[2];
        }
        ReplayRows rows={out,pixels,gpu ? replay_gpu_mask() : NULL,colors,w,h,pitch};
        port_parallel_display(replay_rows,&rows,(h+15)/16);
        port_frame_unlock(picture);
        if (pilot) {
            int hw=native->hud_w, hh=native->hud_h;
            if (helmet && (helmet->w!=hw || helmet->h!=hh)) {
                SDL_DestroyTexture(helmet);
                helmet=NULL;
            }
            if (!helmet) {
                helmet=SDL_CreateTexture(renderer,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_STREAMING,hw,hh);
                if (!helmet) return;
                SDL_SetTextureBlendMode(helmet,SDL_BLENDMODE_BLEND);
                SDL_SetTextureScaleMode(helmet,SDL_SCALEMODE_NEAREST);
            }
            if (!port_frame_lock(renderer, helmet, &out,&pitch)) return;
            const uint8_t *mask=native->hud+hw*hh;
            for (int y=0; y<hh; y++) {
                uint32_t *row=(uint32_t *)((uint8_t *)out+y*pitch);
                for (int x=0; x<hw; x++) {
                    int i=y*hw+x;
                    row[x]=mask[i>>3]&(1<<(i&7)) ? 0 : colors[native->hud[i]];
                }
            }
            port_frame_unlock(helmet);
        }
        serial=id;
        uploaded = movie.current;
        uploaded_mode = clean;
    }
    float height = SDL_min(area.h,area.w/aspect), width = height*aspect;
    SDL_FRect dst = {area.x+(area.w-width)/2,area.y+(area.h-height)/2,width,height};
    SDL_GPURenderState *mix=gpu ? port_gl_state(renderer,1,1,0,1) : NULL;
    if (mix) SDL_SetGPURenderState(renderer,mix);
    if (clean >= RP_ORBIT && native) {
        float cover = fabsf(cosf(camera.roll))+aspect*fabsf(sinf(camera.roll));
        dst.x -= dst.w*(cover-1)*.5f;
        dst.y -= dst.h*(cover-1)*.5f;
        dst.w *= cover;
        dst.h *= cover;
        SDL_SetRenderClipRect(renderer,&(SDL_Rect){(int)((area.w-width)/2),(int)((area.h-height)/2),(int)width,(int)height});
        SDL_RenderTextureRotated(renderer,picture,NULL,&dst,camera.roll*57.29578,NULL,SDL_FLIP_NONE);
        SDL_SetRenderClipRect(renderer,NULL);
        if (mix) SDL_SetGPURenderState(renderer,NULL);
        return;
    }
    float z = preview || camera.mode >= RP_ORBIT ? 1 : camera.zoom;
    SDL_FRect src = { w*((1-1/z)*.5f + (preview ? 0 : camera.pan_x)),
                      h*((1-1/z)*.5f + (preview ? 0 : camera.pan_y)), w/z,h/z };
    SDL_FRect world=src;
    SDL_FRect view=dst;
    if (pilot) {
        float shift=(.5f-native->center_y)*h;
        world.y+=shift;
        /* Trim only the part hidden under the panel. SDL otherwise
         * stretches the clipped source, moving targets off the reticle. */
        if (world.y+world.h>h) {
            view.h*=(h-world.y)/world.h;
            world.h=h-world.y;
        }
        if (world.y<0) {
            float cut=-world.y*view.h/world.h;
            view.y+=cut;
            view.h-=cut;
            world.h+=world.y;
            world.y=0;
        }
    }
    SDL_RenderTexture(renderer,picture,&world,&view);
    if (mix) SDL_SetGPURenderState(renderer,NULL);
    if (pilot) {
        SDL_FRect hud={src.x*helmet->w/w,src.y*helmet->h/h,src.w*helmet->w/w,src.h*helmet->h/h};
        SDL_RenderTexture(renderer,helmet,&hud,&dst);
    }
}

static void library(void)
{
    static int page = -1;
    static ReplayHeader meta[ROWS];
    char text[128], duration[24];
    int first = selected/ROWS*ROWS;
    if (page != first || dirty) {
        page = first;
        dirty = 0;
        for (int i = 0; i < ROWS && first+i < count; i++) {
            char path[1400];
            filename(first+i,path);
            if (!replay_header(path,&meta[i])) meta[i].frames = 0;
        }
    }
    label(44,83,34,ACCENT,"MISSION REPLAYS");
    if (game_in_mission) button(44,93,290,"Alt + P    Photo mode",0);
    else label(44,117,18,MUTED,"Alt + P    Photo mode in a mission");
    button(654,58,262,replay_wanted() ? (replay_status() == RP_RECORDING ? "R    Stop and save" : "R    Cancel recording") :
           (game_in_mission ? "R    Record from here" : "R    Record next mission"),!replay_wanted());
    label(654,118,17,MUTED,"Alt + R    Open in a mission");
    box(44,135,872,1,0x474737);
    label(60,161,16,MUTED,"RECORDED");
    label(300,161,16,MUTED,"MISSION");
    label(411,161,16,MUTED,"LENGTH");
    for (int i = 0; i < ROWS && first+i < count; i++) {
        int y = 172+i*48, active = first+i == selected;
        ReplayHeader *h = meta+i;
        char *name = names[first+i];
        box(44,y,476,44,active ? 0x383324 : hit(44,y,476,44) ? 0x232421 : PANEL);
        if (active) box(44,y,4,44,ACCENT);
        if (strlen(name) == 22 && name[8] == '-' && name[15] == '-')
            snprintf(text,sizeof text,"%.4s-%.2s-%.2s    %.2s:%.2s:%.2s",name,name+4,name+6,name+9,name+11,name+13);
        else snprintf(text,sizeof text,"%.19s",name);
        label(60,y+28,19,active ? WHITE : MUTED,text);
        if (!h->frames) { label(300,y+28,18,GOLD,"Unreadable"); continue; }
        snprintf(text,sizeof text,"%02u",h->mission);
        label(300,y+28,19,active ? ACCENT : WHITE,text);
        clock_text(duration,h->duration);
        label(411,y+28,19,WHITE,duration);
    }
    box(550,172,366,268,PANEL);
    if (!count) {
        label(60,225,27,WHITE,"No recordings yet");
        label(60,265,19,MUTED,"Press R to start recording, then close this menu.");
        label(60,295,19,MUTED,"The mission saves automatically when it ends.");
        label(60,325,19,MUTED,"To save early, open Alt + R and stop recording.");
        label(590,300,18,MUTED,"NO VIDEO");
    } else {
        button(44,520,64,"Prev",0);
        button(116,520,64,"Next",0);
        snprintf(text,sizeof text,"%d / %d recordings",selected+1,count);
        label(198,545,19,MUTED,text);
        if (!bad && movie.file) {
            feed((SDL_FRect){left+550*k,top+172*k,366*k,268*k},RP_CLEAN,1);
            button(550,454,366,"Enter    Play replay",1);
            snprintf(text,sizeof text,"%u frames      %.1f MB      %s",movie.head.frames,movie.head.index/1e6, movie.head.magic[6]>='5' ? "Input + FX" : movie.head.magic[6]=='4' ? "HD + FX" : movie.head.magic[6]=='3' ? "Legacy / stereo" : "Legacy / silent");
            label(550,523,18,MUTED,text);
        } else {
            label(575,298,22,GOLD,"This replay cannot be opened.");
            label(575,328,18,MUTED,"Damaged or incompatible recording.");
        }
    }
    if (movie.file && movie.head.magic[6]<'4')
        label(550,548,16,GOLD,"Older file. Use 6 / 7 for recorded effects.");
    label(44,592,18,message[0] ? GOLD : MUTED,message[0] ? message : "H  Controls       Space  Pause       4  Orbit       5  Fly       V  Video       Enter  Photo");
    button(793,566,123,"Esc    Back",0);
}

static void transport(void)
{
    char text[160], now[24], end[24];
    clock_text(now,movie.index[movie.current].ms);
    clock_text(end,movie.head.duration);
    box(28,448,904,181,BASE);
    box(28,448,904,2,ACCENT);
    const char *name = cameras[camera.mode];
    if (native && camera.mode==RP_PILOT) name="Cockpit HD";
    if (!native && camera.mode==RP_CLEAN) name = "Saved clean";
    if (!native && camera.mode==RP_CHASE) name = "Saved chase";
    snprintf(text,sizeof text,"%s    /    %gx    /    %s",paused ? "PAUSED" : "PLAYING",rates[speed],name);
    label(44,484,22,paused ? GOLD : ACCENT,text);
    snprintf(text,sizeof text,"V    Stop %s    %02u:%02u",ffmpeg ? "MP4" : "AVI",submitted/(60*clip_fps()),submitted/clip_fps()%60);
    label(368,484,18,recording() ? GOLD : ACCENT,recording() ? text : "V    Record 1080p");
    snprintf(text,sizeof text,"%s  /  %s      Frame %d",now,end,movie.current+1);
    label(584,484,20,WHITE,text);
    float fraction = 872.f/SDL_max(movie.head.duration,1u);
    box(44,505,872,5,0x48483c);
    box(44,505,position*fraction,5,ACCENT);
    box(42+movie.index[marker_in].ms*fraction,498,3,18,GOLD);
    box(42+movie.index[marker_out].ms*fraction,498,3,18,GOLD);
    box(41+position*fraction,498,6,18,WHITE);
    button(44,532,104,paused ? "Play" : "Pause",1);
    button(154,532,66,"<  1",0);
    button(226,532,66,"1  >",0);
    button(298,532,54,"-  x",0);
    button(358,532,54,"+  x",0);
    button(418,532,156,"F    Camera",0);
    button(580,532,95,"L    Loop",loop);
    button(681,532,107,"H    Hide",0);
    button(794,532,122,"Esc    Back",0);
    label(44,594,17,WHITE,"Space   Play / pause       ,  .   Step       Left / right   5 sec       I / O   Loop points       1 - 5   Cameras       R   Reset");
    label(44,616,17,MUTED,camera.mode < RP_ORBIT ?
          "Drag / WASD   Pan      Wheel or Q / E   Zoom      1 - 5   HD on new files      6 / 7   Classic views" :
          camera.mode == RP_ORBIT ? "Drag or A / D   Orbit       Wheel   Distance       Q / E   Roll       Z / C   Lens       Tab   Next unit" :
          "Mouse   Look       WASD   Fly       X / Ctrl   Height       Q / E   Roll       Z / C   Lens       Shift or wheel   Speed");
}

static void scene(int w, int h)
{
    SDL_SetRenderDrawColor(renderer,0,0,0,255);
    SDL_RenderClear(renderer);
    if (photo && !native) return;
    feed((SDL_FRect){0,0,w,h},camera.mode,0);
}

/* Capture before drawing the transport or cursor. Step by exactly one
 * output frame even if rendering takes longer. */
static void film(uint64_t us)
{
    unsigned index = submitted&1;
    uint8_t *rgb = encoder.rgb[index];
    if (native && camera.mode!=RP_PILOT && !native->gpu && native->width==CLIP_W && native->height==CLIP_H && camera.roll==0 && (camera.mode>=RP_ORBIT || camera.zoom==1)) {
        int swap=ffmpeg ? 2 : 0;
        for (int i=0; i<CLIP_W*CLIP_H; i++) {
            const uint8_t *color=native->palette+3*native->pixels[i];
            rgb[3*i]=color[swap];
            rgb[3*i+1]=color[1];
            rgb[3*i+2]=color[2-swap];
        }
    } else {
        if (!SDL_SetRenderTarget(renderer,stage)) { stop_video(0); return; }
        scene(CLIP_W,CLIP_H);
        SDL_Surface *shot = SDL_RenderReadPixels(renderer,NULL);
        SDL_SetRenderTarget(renderer,NULL);
        int ok = shot && shot->w == CLIP_W && shot->h == CLIP_H &&
            SDL_ConvertPixels(CLIP_W,CLIP_H,shot->format,shot->pixels,shot->pitch,
                              ffmpeg ? SDL_PIXELFORMAT_BGR24 : SDL_PIXELFORMAT_RGB24,rgb,CLIP_W*3);
        if (shot) SDL_DestroySurface(shot);
        if (!ok) { stop_video(0); return; }
    }
    replay_audio(&movie,position,paused || drag==2 || photo ? 0 : rates[speed],
                 encoder.pcm[index],44100/video.fps);
    SDL_WaitSemaphore(encoder.done);
    if (encoder.result) {
        SDL_SignalSemaphore(encoder.done);
        stop_video(encoder.result>0);
        return;
    }
    encoder.index = index;
    SDL_SignalSemaphore(encoder.ready);
    submitted++;
    capture_due = SDL_max(capture_due+1000000/video.fps,us);
    if (submitted==1) capture_due = us+1000000/video.fps;
}

static void playback(void)
{
    uint64_t us = port_now_us();
    double dt = (us-last_us)*1e-6;
    last_us = us;
    int capture = recording() && us >= capture_due;
    if (recording()) dt = capture && submitted ? 1./video.fps : 0;
    if (loading && !photo) dt = 0;
    if (!paused && drag != 2) {
        position += dt*1000*rates[speed];
        if (loop && marker_out > marker_in && position > movie.index[marker_out].ms) {
            double a = movie.index[marker_in].ms;
            position = a + fmod(position-a,movie.index[marker_out].ms-a);
        } else if (position >= movie.head.duration) {
            position = movie.head.duration;
            paused = 1;
        }
    }
    if (!photo && !replay_seek(&movie,frame_at(position))) {
        back();
        snprintf(message,sizeof message,"Playback stopped. A recorded frame is damaged.");
        return;
    }
    replay_camera_move(&camera,photo ? NULL : &movie,SDL_min(dt,.1),0,0,0);
    static int timing = -1;
    if (timing < 0) timing = SDL_getenv("FREEFALL_RP_TIME") != NULL;
    uint64_t tv=timing ? port_now_us() : 0;
    int hd = movie.tape.info.steps || camera.mode >= RP_ORBIT || (camera.mode != RP_PILOT && !use_saved && replay_viewer_available());
    if (hd && (!recording() || capture || snapshot))
        native = replay_view(photo ? NULL : &movie,&camera,capture || snapshot || photo || !native);
    else if (!hd) native = NULL;
    if (!photo && movie.tape.info.steps && !native) {
        silence();
        loading = 1;
        if (!replay_viewer_available()) {
            back();
            snprintf(message,sizeof message,"Cannot run this replay. Check the game data and viewer log.");
        } else {
            box(0,0,960,640,BASE);
            label(400,320,20,MUTED,"Loading replay...");
        }
        return;
    }
    if (loading) last_us = port_now_us();
    loading = 0;
    if (!photo) play_audio();
    if (camera.mode >= RP_ORBIT && !native && !photo && !replay_viewer_available())
        choose_camera(RP_ORBIT);
    if (capture && hd && !native) stop_video(0);
    else if (capture) film(us);
    uint64_t td=timing ? port_now_us() : 0;
    scene(screen_w,screen_h);
    if (native && timing) {
        static uint64_t t, seek, view, draw;
        static unsigned n, distinct, prev;
        if (!n) t=us;
        seek+=tv-us;
        view+=td-tv;
        draw+=port_now_us()-td;
        n++;
        if (prev!=native->serial) distinct++;
        prev=native->serial;
        if (us-t>=1000000) {
            port_log("Replay camera %d: %.1f unique fps / %u presents, seek %.2f, view %.2f, draw %.2f ms\n",
                camera.mode+1,distinct*1e6/(us-t),n,seek/(n*1000.),view/(n*1000.),draw/(n*1000.));
            n=distinct=0;
            seek=view=draw=0;
        }
    }
    if (snapshot) {
        char path[1200];
        SDL_PathInfo info;
        SDL_Texture *target = stage ? stage : SDL_CreateTexture(renderer,SDL_PIXELFORMAT_XRGB8888,
                                                               SDL_TEXTUREACCESS_TARGET,CLIP_W,CLIP_H);
        SDL_Surface *shot = NULL;
        if (target && SDL_SetRenderTarget(renderer,target)) {
            scene(CLIP_W,CLIP_H);
            shot = SDL_RenderReadPixels(renderer,NULL);
            SDL_SetRenderTarget(renderer,NULL);
        }
        if (target && target!=stage) SDL_DestroyTexture(target);
        snapshot = 0;
        if (shot) {
            for (int i=1; i<=9999; i++) {
                snprintf(path,sizeof path,"%s/photo-%04d.png",dir,i);
                if (SDL_GetPathInfo(path,&info)) continue;
                if (SDL_SavePNG(shot,path)) port_log("Saved photo: %s\n",path);
                break;
            }
            SDL_DestroySurface(shot);
        }
    }
    if (!hidden && !photo) transport();
    if (!hidden && photo) {
        box(28,540,904,84,BASE);
        label(44,570,19,ACCENT,"PHOTO MODE     WASD  Fly     Space / Ctrl  Height     Q / E  Roll     Z / C  Lens     Shift or wheel  Speed");
        label(44,602,19,WHITE,"Enter  Save PNG       V  Video       R  Reset       H  Hide controls       Esc  Return to mission");
    }
    if (!hidden && !recording() && us < video_notice_until) {
        box(44,54,340,36,BASE);
        label(56,79,20,GOLD,video_notice);
    }
}

void replay_render(SDL_Renderer *s, const SDL_FRect *view, int w, int h)
{
    if (w < 1 || h < 1) return;
    renderer = s;
    screen_w = w;
    screen_h = h;
    k = SDL_min(w/960.f,h/640.f);
    left = (w-960*k)/2;
    top = (h-640*k)/2;
    entry = (SDL_FRect){view->x+324*view->w/640,view->y+440*view->h/480,144*view->w/640,24*view->h/480};
    int state = replay_status();
    if (state != last_status) {
        last_status = state;
        const char *msg = state == RP_FULL ? "Recording limit reached. Replay saved." :
                          state == RP_ERROR ? "Could not save replay. Check disk space and folder permissions." :
                          state == RP_SAVED ? "Replay saved." : "";
        snprintf(message,sizeof message,"%s",msg);
        notice_until = port_now_us()+4000000;
        if (replay_menu_open() && !photo && !playing && (state == RP_SAVED || state == RP_FULL))
            refresh();
    }
    if (!replay_menu_open()) {
        if (state == RP_ERROR && message[0] && port_now_us() < notice_until) {
            box(16,16,620,36,BASE);
            label(31,40,19,GOLD,message);
        }
        return;
    }
    SDL_SetRenderDrawColor(s,5,6,6,255);
    SDL_RenderClear(s);
    if (playing || photo) replay_gpu_target(s);
    if (preparing) prepare();
    else if (playing || photo) playback();
    else library();
    if (!hidden) {
        float x,y;
        SDL_GetMouseState(&x,&y);
        mouse_at(x,y);
        box(mx-8,my,17,2,WHITE);
        box(mx,my-8,2,17,WHITE);
    }
}
