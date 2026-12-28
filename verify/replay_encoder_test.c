/* Selection and command-line tests need neither game files nor a GPU. */
#include <stdio.h>
#include <string.h>
#include "replay_encoder.h"

#define CHECK(c) do { if (!(c)) { fprintf(stderr,"failed at %d: %s\n",__LINE__,#c); return 1; } } while (0)

static const char *option(const char **args, const char *key)
{
    for (int i=0; i<RP_ENCODER_ARGS-1 && args[i] && args[i+1]; i++)
        if (!strcmp(args[i],key)) return args[i+1];
    return "";
}

int main(void)
{
    ReplayEncoderPlan p;
    replay_encoder_plan(&p,"NVIDIA GeForce RTX",NULL);
    CHECK(p.order[0]==RP_NVENC && p.selected==RP_X264);
    replay_encoder_result(&p,1);
    CHECK(p.selected==RP_NVENC && p.next==p.count);
    replay_encoder_plan(&p,"AMD Radeon RX",NULL);
    CHECK(p.order[0]==RP_AMF);
    replay_encoder_plan(&p,"intel arc",NULL);
    CHECK(p.order[0]==RP_QSV);
    replay_encoder_plan(&p,"AMD Radeon","NVENC");
    CHECK(p.order[0]==RP_NVENC && p.order[1]==RP_AMF);
    replay_encoder_result(&p,0);
    CHECK(p.selected==RP_X264 && p.next==1);
    replay_encoder_result(&p,1);
    CHECK(p.selected==RP_AMF && p.next==p.count);
    replay_encoder_plan(&p,"GeForce","h264_qsv");
    CHECK(p.order[0]==RP_QSV && p.order[1]==RP_NVENC);
    replay_encoder_plan(&p,NULL,"not-an-encoder");
    CHECK(p.count==RP_X264);
    int seen[RP_ENCODERS]={0};
    while (p.next<p.count) {
        CHECK(!seen[p.order[p.next]]++);
        replay_encoder_result(&p,0);
    }
    CHECK(p.selected==RP_X264);
    replay_encoder_plan(&p,"GeForce","x264");
    CHECK(p.selected==RP_X264 && !p.count);

    const char *path="test output/clip-0001.mp4";
    for (int i=0; i<RP_ENCODERS; i++) {
        const char *probe[RP_ENCODER_ARGS], *clip[RP_ENCODER_ARGS];
        replay_encoder_args(probe,i,30,NULL);
        replay_encoder_args(clip,i,60,path);
        CHECK(!strcmp(option(probe,"-c:v"),replay_encoder_name(i)));
        CHECK(!strcmp(option(clip,"-c:v"),replay_encoder_name(i)));
        CHECK(!strcmp(option(clip,"-pix_fmt"),i==RP_X264 ? "yuv420p" : "nv12"));
        CHECK(!strcmp(option(clip,"-c:a"),"aac"));
        CHECK(strstr(option(probe,"-i"),"1920x1080:r=30"));
        CHECK(!strcmp(option(clip,"-i"),"pipe:0"));
        int a=0,b=0;
        while (a<RP_ENCODER_ARGS && probe[a]) a++;
        while (b<RP_ENCODER_ARGS && clip[b]) b++;
        CHECK(a>1 && a<RP_ENCODER_ARGS && !strcmp(probe[a-1],"-"));
        CHECK(b>1 && b<RP_ENCODER_ARGS && !strcmp(clip[b-1],path));
        /* Compare the common encoding options, excluding inputs and muxer. */
        int x=0, y=0;
        while (x<a && strcmp(probe[x],"-filter_threads")) x++;
        while (y<b && strcmp(clip[y],"-filter_threads")) y++;
        CHECK(x<a-3 && a-x==b-y);
        while (x<a-3) CHECK(!strcmp(probe[x++],clip[y++]));
#ifdef _WIN32
        if (i==RP_MF) CHECK(!strcmp(option(clip,"-hw_encoding"),"1"));
#endif
    }
    return 0;
}
