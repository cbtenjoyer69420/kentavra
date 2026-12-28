#include <SDL3/SDL.h>
#include "replay_encoder.h"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

/* No vendor SDK is linked. Test the exact same FFmpeg options used for
 * capture, since listing an encoder says nothing about the local driver. */
static const struct {
    const char *key;
    const char *name;
    const char *options[14];
} codecs[RP_ENCODERS] = {
    [RP_NVENC] = {"nvenc", "h264_nvenc", {
        "-preset","p4","-tune","ll","-rc","constqp","-qp","16","-bf","0" }},
    [RP_AMF] = {"amf", "h264_amf", {
        "-usage","lowlatency","-quality","quality","-rc","cqp","-qp_i","14","-qp_p","16","-qp_b","16" }},
    [RP_QSV] = {"qsv", "h264_qsv", {
        "-preset","medium","-global_quality","16","-bf","0","-look_ahead","0" }},
#ifdef _WIN32
    [RP_MF] = {"mf", "h264_mf", {
        "-hw_encoding","1","-rate_control","quality","-quality","90" }},
#endif
    [RP_X264] = {"x264", "libx264", {"-preset","veryfast","-crf","16" }}
};

const char *replay_encoder_name(ReplayEncoder codec)
{
    return codecs[codec].name;
}

static void add(ReplayEncoderPlan *p, ReplayEncoder codec)
{
    for (int i=0; i<p->count; i++)
        if (p->order[i]==codec) return;
    p->order[p->count++] = codec;
}

void replay_encoder_plan(ReplayEncoderPlan *p, const char *gpu, const char *preferred)
{
    /* Software is immediately usable if recording starts during the probe.
     * A manual preference or the display adapter changes only the order.
     * Other adapters can still encode, including a laptop's integrated GPU. */
    *p = (ReplayEncoderPlan){.selected=RP_X264};
    if (preferred) {
        for (int i=0; i<RP_ENCODERS; i++) {
            if (SDL_strcasecmp(preferred,codecs[i].key) && SDL_strcasecmp(preferred,codecs[i].name)) continue;
            if (i==RP_X264) return;
            add(p,i);
            break;
        }
    }
    if (gpu) {
        if (SDL_strcasestr(gpu,"NVIDIA") || SDL_strcasestr(gpu,"GeForce")) add(p,RP_NVENC);
        else if (SDL_strcasestr(gpu,"AMD") || SDL_strcasestr(gpu,"Radeon")) add(p,RP_AMF);
        else if (SDL_strcasestr(gpu,"Intel")) add(p,RP_QSV);
    }
    for (int i=0; i<RP_X264; i++) add(p,i);
}

void replay_encoder_result(ReplayEncoderPlan *p, int success)
{
    if (p->next>=p->count) return;
    if (success) {
        p->selected=p->order[p->next];
        p->next=p->count;
    } else p->next++;
}

static const char *ffmpeg_program(void)
{
#ifdef _WIN32
    /* Use the copy shipped with the game regardless of its working folder.
     * The standalone 64-bit encoder also works with the 32-bit game. */
    SYSTEM_INFO system;
    GetNativeSystemInfo(&system);
    if (system.wProcessorArchitecture==PROCESSOR_ARCHITECTURE_INTEL) return "ffmpeg";
    static char program[4096];
    const char *base = SDL_GetBasePath();
    SDL_PathInfo info;
    if (base && SDL_snprintf(program,sizeof program,"%sFFmpeg\\ffmpeg.exe",base)<(int)sizeof program &&
        SDL_GetPathInfo(program,&info) && info.type==SDL_PATHTYPE_FILE) return program;
#endif
    return "ffmpeg";
}

void replay_encoder_args(const char **args, ReplayEncoder codec, int fps, const char *path)
{
    /* The AVI pipe header specifies both stream clocks. Sending three test
     * frames to the null muxer exercises the driver without creating a file. */
    const char *capture[] = {"-n","-probesize","32","-analyzeduration","1","-f","avi","-i","pipe:0",
                             "-map","0:v:0","-map","0:a:0"};
    const char *probe[] = {"-f","lavfi","-i",fps==30 ? "color=black:s=1920x1080:r=30" :
                                                       "color=black:s=1920x1080:r=60",
                           "-f","lavfi","-i","anullsrc=r=44100:cl=stereo","-frames:v","3","-t","0.1"};
    const char *head[] = {ffmpeg_program(),"-nostdin","-loglevel","error"};
    const char *video[] = {"-filter_threads","3","-c:v",codecs[codec].name};
    const char *output[] = {"-pix_fmt",codec==RP_X264 ? "yuv420p" : "nv12",
                            "-vf","scale=out_color_matrix=bt709","-colorspace","bt709",
                            "-c:a","aac","-b:a","192k",path ? "-movflags" : "-f",
                            path ? "+faststart" : "null",path ? path : "-",NULL};
    _Static_assert(SDL_arraysize(head)+SDL_arraysize(capture)+SDL_arraysize(video)+
                   SDL_arraysize(codecs[0].options)+SDL_arraysize(output)<=RP_ENCODER_ARGS,
                   "FFmpeg argument array too small");
    _Static_assert(SDL_arraysize(probe)<=SDL_arraysize(capture),"probe arguments too long");
    SDL_memcpy(args,head,sizeof head);
    args+=SDL_arraysize(head);
    if (path) {
        SDL_memcpy(args,capture,sizeof capture);
        args+=SDL_arraysize(capture);
    } else {
        SDL_memcpy(args,probe,sizeof probe);
        args+=SDL_arraysize(probe);
    }
    SDL_memcpy(args,video,sizeof video);
    args+=SDL_arraysize(video);
    for (size_t i=0; i<SDL_arraysize(codecs[codec].options) && codecs[codec].options[i]; i++)
        *args++=codecs[codec].options[i];
    SDL_memcpy(args,output,sizeof output);
}
