/* Round trip with synthetic game frames. No original game resources needed. */
#include "game.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>
#include "platform.h"
#include "mapedge.h"
#include "replays.h"

char port_user_dir[1024];
char mission_file_name[] = "miss3.res";
long game_359708 = 3;
uchar game_in_mission, game_paused;
ulong game_time;
short game_player_entity = 1;
GameEntity game_entities[GAME_MAX_ENTITIES];
GamePBA game_pba[GAME_MAX_PBA];
static uchar map[PF_W * RP_SIDE * 3], vram[PORT_VRAM_KB * 1024], chase[RP_CHASE_SIZE];
uchar *port_pf = map;
port_video_state port_video;
void port_pf_sync(void) {}
void replay_effects_save(ReplayEffects *fx)
{
    memset(fx,0,sizeof *fx);
    fx->time = game_time;
    fx->entity[2].frame_ref = game_time*5;
    fx->entity[299].a = game_time*7;
    fx->particles[1023][9] = game_time;
    /* Shift live particles through the packed array and exercise signed
     * velocities, life countdown and wraparound across keyframes. */
    int tick=game_time/40;
    for (unsigned i=0; i<150; i++) {
        uint8_t *p=fx->particles[(tick*11+i)%300];
        p[10]=220-tick%200;
        for (int j=0; j<3; j++) {
            int8_t velocity=(int8_t)(i*37+j*7);
            uint16_t x=32760+i*399-p[10]*velocity;
            memcpy(p+2*j,&x,2);
            p[6+j]=velocity;
        }
    }
    fx->scorch[511][63] = game_time/40;
}
int port_irq_save(void) { return 0; }
void port_irq_restore(int was) { (void)was; }
void replay_music_capture(int on) { (void)on; }
int port_options_open;
int replay_menu_open(void) { return 0; }
void port_log(const char *fmt, ...) { (void)fmt; }

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "Line %d: %s\n", __LINE__, #c); return 1; } } while (0)
static Replay r;
static int width(int i) { return i % 3 ? 320 : 640; }
static int height(int i) { return i % 3 ? 200 : 480; }
static uint8_t pixel(int i, int x, int y)
{
    return x < 160 ? (x * 7 + y) : (x*y + i*13);
}

int main(void)
{
    char folder[1100], path[1400];
    snprintf(port_user_dir,sizeof port_user_dir,"replay-test-%llu",(unsigned long long)SDL_GetTicksNS());
    replay_folder(folder,sizeof folder);
    CHECK(SDL_CreateDirectory(folder));
    port_video.vram = vram;
    port_video.dac_bits = 6;
    port_video.dac[4] = 63;
    port_video.pitch = 672;
    port_video.start = 53;
    game_entities[1].active = 1;
    game_entities[1].cls = 1;
    PF_CELL(512,512)[2] = 3;
    replay_arm(1);
    replay_capture_frame();
    CHECK(replay_wanted() && replay_status() == RP_IDLE);
    game_in_mission = 1;
    for (int i = 0; i < 60; i++) {
        int32_t joints[RP_JOINTS*3] = {0};
        joints[RP_JOINTS*3-1] = i;
        replay_capture_eye((ReplayEye){.x=900-i,.pitch=-10});
        replay_capture_pose(1,joints,RP_JOINTS);
        int16_t block[1764*2];
        for (int j=0; j<1764; j++) { block[2*j]=i; block[2*j+1]=-i; }
        replay_mix(block,1764);
        game_time = 900 + i*40;
        game_entities[1].x = i*100;
        port_video.w = width(i);
        port_video.h = height(i);
        for (int y = 0; y < height(i); y++)
            for (int x = 0; x < width(i); x++)
                vram[53+672*y+x] = pixel(i,x,y);
        memset(chase,i,sizeof chase);
        if (i != 24) replay_capture_view(vram+53,width(i),height(i),672,chase);
        replay_capture_frame();
        CHECK(replay_status() == RP_RECORDING);
        game_paused = 1;
        game_time += 10;
        replay_capture_frame();
        game_paused = 0;
    }
    game_in_mission = 0;
    replay_capture_frame();
    CHECK(replay_status() == RP_SAVED && !replay_wanted());
    int n;
    char **files = SDL_GlobDirectory(folder,"*.tnr",0,&n);
    CHECK(files && n == 1);
    snprintf(path,sizeof path,"%s/%s",folder,files[0]);
    SDL_free(files);
    CHECK(replay_load(&r,path));
    CHECK(r.head.frames == 60 && r.head.duration == 2360 && r.terrain[512][512] == 48);
    CHECK(!replay_seek(&r,-1) && !replay_seek(&r,60));
    for (int j = 0; j < 120; j++) {
        int i = j < 60 ? j : (j*37)%60;
        CHECK(replay_seek(&r,i));
        CHECK(!strcmp(r.map,"miss3.res") && r.frame.eye.x==900-i && r.frame.eye.pitch==-10);
        uint32_t t = 900+i*40;
        CHECK(r.frame.effects.time==t && r.frame.effects.entity[2].frame_ref==t*5);
        CHECK(r.frame.effects.entity[299].a==t*7 && r.frame.effects.particles[1023][9]==(uint8_t)t);
        CHECK(r.frame.effects.scorch[511][63]==t/40);
        CHECK(r.frame.poses==1 && r.frame.pose[0].joints[RP_JOINTS*3-1]==i);
        CHECK(r.index[i].ms == (uint32_t)i*40 && r.frame.pic.palette[4] == 255);
        CHECK(r.frame.pic.count == 1 && r.frame.units[0].x == i*100);
        CHECK(r.frame.pic.w == width(i) && r.frame.pic.h == height(i));
        int area = width(i)*height(i);
        for (int y = 0; y < height(i); y++)
            for (int x = 0; x < width(i); x++) {
                int pos = y*width(i)+x;
                CHECK(r.frame.pixels[pos] == pixel(i,x,y));
                if (i != 24) CHECK(r.frame.pixels[area+pos] == pixel(i,x,y));
            }
        if (i != 24) CHECK(r.frame.pixels[2*area+RP_CHASE_SIZE-1] == i);
    }
    int16_t audio[4000];
    replay_audio(&r,80,1,audio,2000);
    CHECK(audio[0]==2 && audio[1]==-2 && audio[3528]==3);
    replay_audio(&r,40,2,audio,2000);
    CHECK(audio[0]==1 && audio[1764]==2);
    replay_audio(&r,60,0,audio,2000);
    CHECK(!audio[0] && !audio[1]);
    uint32_t off = r.index[27].offset;
    replay_close(&r);
    SDL_IOStream *f = SDL_IOFromFile(path,"r+b");
    CHECK(f && SDL_SeekIO(f,off,SDL_IO_SEEK_SET) == off);
    CHECK(SDL_WriteU8(f,0xff) && SDL_CloseIO(f));
    CHECK(replay_load(&r,path) && !replay_seek(&r,27));
    replay_close(&r);
    CHECK(SDL_SaveFile(path,"TNFRPL",6) && !replay_load(&r,path));
    CHECK(SDL_RemovePath(path));

    /* A long initial game step before audio starts, followed by a device
     * delivering 419 frames per 10 ms. No gaps or duplicate samples. */
    game_in_mission = 1;
    replay_arm(1);
    replay_capture_view(vram+53,320,200,672,chase);
    replay_capture_frame();
    game_time += 73;
    replay_capture_frame();
    int sent = 0;
    for (int i=0; i<100; i++) {
        for (int k=0; k<419; k++) {
            audio[2*k] = 1 + (sent++ % 30000);
            audio[2*k+1] = -audio[2*k];
        }
        replay_mix(audio,419);
        /* Two display stalls outlast the device queue. */
        game_time += (i == 25 || i == 65) ? 105 : 10;
        replay_capture_frame();
    }
    replay_capture_finish();
    files = SDL_GlobDirectory(folder,"*.tnr",0,&n);
    CHECK(files && n == 1);
    snprintf(path,sizeof path,"%s/%s",folder,files[0]);
    SDL_free(files);
    CHECK(replay_load(&r,path));
    int count = r.head.duration*441/10;
    int16_t *pcm = SDL_malloc(count*4);
    CHECK(pcm && count > 43000);
    replay_audio(&r,0,1,pcm,count);
    int first = 0;
    while (first < count && !pcm[2*first]) first++;
    CHECK(count-first > 40000);
    for (int k=first; k<count; k++) {
        CHECK(pcm[2*k] == 1 + (k-first)%30000);
        CHECK(pcm[2*k+1] == -pcm[2*k]);
    }
    SDL_free(pcm);
    replay_close(&r);
    CHECK(SDL_RemovePath(path));

    /* Input replay starting mid-mission. Only the first packet contains
     * a preview. Exercise both sides of keyframe and audio boundaries. */
    static uint8_t events[DEMO_HEADER+80*14] = {0xf8,4,0xf9};
    static DemoTick steps[80];
    demo_record.events = events;
    demo_record.ticks = steps;
    demo_record.info.mission = game_359708;
    demo_record.info.bytes = DEMO_HEADER;
    replay_arm(1);
    for (int i=0; i<80; i++) {
        uint8_t *b = events+demo_record.info.bytes;
        uint32_t time = i*40;
        b[0] = 0xff;
        memcpy(b+1,&i,4);
        memcpy(b+5,&time,4);
        b[9] = 0xf5;
        memcpy(b+10,&i,4);
        demo_record.info.bytes += 14;
        steps[i].end = demo_record.info.bytes;
        steps[i].rng = i*17;
        steps[i].turn = -i;
        CHECK(demo_valid_tick(&demo_record,i));
        demo_record.info.steps++;
        if (i<20) continue;
        game_time = time;
        game_entities[1].x = i*7;
        int32_t joints[RP_JOINTS*3];
        for (int j=0; j<RP_JOINTS*3; j++)
            joints[j]=i+j*0x210003u+i*j*0x600081u;
        replay_capture_eye((ReplayEye){.x=i});
        replay_capture_pose(1,joints,RP_JOINTS);
        replay_capture_world();
        int16_t block[1764*2];
        for (int j=0; j<1764*2; j++) block[j] = i;
        replay_mix(block,1764);
        replay_capture_frame();
    }
    replay_capture_finish();
    files = SDL_GlobDirectory(folder,"*.tnr",0,&n);
    CHECK(files && n==1);
    snprintf(path,sizeof path,"%s/%s",folder,files[0]);
    SDL_free(files);
    CHECK(replay_load(&r,path) && r.head.magic[6]=='6' && r.head.frames==60);
    int ready;
    do {
        ready = replay_preload(&r);
        CHECK(ready>=0 && ready<=100);
    } while (ready<100);
    CHECK(r.prepared==60 && r.resident && r.current==0);
    for (int i=0; i<60; i++) CHECK(r.packets[i]);
    CHECK(r.head.index<1000000 && r.tape.info.steps==80 && r.step==21);
    CHECK(!memcmp(events,r.tape.events,sizeof events));
    for (int j=0; j<120; j++) {
        int i = (j*37)%60;
        CHECK(replay_seek(&r,i) && r.step==i+21);
        CHECK(r.tape.ticks[r.step-1].turn==-i-20 && r.frame.eye.x==i+20);
        CHECK(r.frame.effects.time==(i+20)*40 && r.frame.units[0].x==(i+20)*7);
        CHECK(r.frame.poses==1 && r.frame.pose[0].count==RP_JOINTS);
        for (int k=0; k<RP_JOINTS*3; k++)
            CHECK((uint32_t)r.frame.pose[0].joints[k]==i+20+k*0x210003u+(i+20)*k*0x600081u);
        static ReplayEffects expected;
        game_time=(i+20)*40;
        replay_effects_save(&expected);
        CHECK(!memcmp(&expected,&r.frame.effects,sizeof expected));
    }
    replay_audio(&r,2320,1,audio,100);
    CHECK(audio[0]==78);
    off = r.data_end;
    replay_close(&r);
    events[DEMO_HEADER+9] = 0xf4;
    CHECK(!demo_valid_tick(&demo_record,0));
    events[DEMO_HEADER+9] = 0xfb;
    CHECK(!demo_valid_tick(&demo_record,0));
    f = SDL_IOFromFile(path,"r+b");
    CHECK(f && SDL_SeekIO(f,off+DEMO_HEADER,SDL_IO_SEEK_SET)==off+DEMO_HEADER);
    CHECK(SDL_WriteU8(f,0xf4) && SDL_CloseIO(f) && !replay_load(&r,path));
    CHECK(SDL_RemovePath(path) && SDL_RemovePath(folder) && SDL_RemovePath(port_user_dir));
    return 0;
}
