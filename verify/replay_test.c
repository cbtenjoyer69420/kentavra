/* Round trip with synthetic game frames. No original game resources needed. */
#include "game.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>
#include "platform.h"
#include "replays.h"
#include "projectiles.h"

char port_user_dir[1024];
char mission_file_name[] = "miss3.res";
long game_359708 = 3;
uchar game_in_mission, game_paused;
ulong game_time;
short game_player_entity = 1;
GameEntity game_entities[GAME_MAX_ENTITIES];
GamePBA game_pba[GAME_MAX_PBA];
static uchar vram[PORT_VRAM_KB * 1024];
port_video_state port_video;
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
FILE *replay_temporary_cache(void) { return tmpfile(); }
void port_log(const char *fmt, ...) { (void)fmt; }

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "Line %d: %s\n", __LINE__, #c); return 1; } } while (0)
static Replay r;
static int width(int i) { return i % 3 ? 320 : 640; }
static int height(int i) { return i % 3 ? 200 : 480; }
static uint8_t pixel(int i, int x, int y)
{
    return x < 160 ? (x * 7 + y) : (x*y + i*13);
}

/* The game writes only V7. Build an old V4 file independently to check
 * the legacy view, sound, corruption and seek paths. */
static int legacy_file(const char *path)
{
    static ReplayFrame frame;
    static uint8_t prev[sizeof frame.pixels], packet[2*sizeof frame];
    ReplayIndex index[60];
    ReplayHeader h={.magic="TNFRPL4",.mission=3,.frames=60,.duration=2360};
    r.terrain[512][512]=48;
    h.map_crc=SDL_crc32(0,r.terrain,sizeof r.terrain);
    SDL_IOStream *file=SDL_IOFromFile(path,"wb");
    CHECK(file && SDL_WriteIO(file,&h,sizeof h)==sizeof h);
    CHECK(SDL_WriteIO(file,r.terrain,sizeof r.terrain)==sizeof r.terrain);
    char map[16]="miss3.res";
    CHECK(SDL_WriteIO(file,map,sizeof map)==sizeof map);
    for (int i=0;i<60;i++) {
        int w=width(i), height_px=height(i), size=w*height_px;
        frame.pic=(ReplayPicture){.w=w,.h=height_px,.count=1,.player=1};
        frame.pic.palette[4]=255;
        frame.units[0]=(ReplayUnit){.x=i*100,.id=1,.cls=1};
        frame.eye=(ReplayEye){.x=900-i,.pitch=-10};
        frame.poses=1;
        frame.pose[0]=(ReplayPose){.id=1,.count=RP_JOINTS};
        frame.pose[0].joints[RP_JOINTS*3-1]=i;
        for (int y=0;y<height_px;y++)
            for (int x=0;x<w;x++) frame.pixels[y*w+x]=pixel(i,x,y);
        if (i!=24) {
            frame.pic.vw=w;
            frame.pic.vh=height_px;
            memcpy(frame.pixels+size,frame.pixels,size);
            memset(frame.pixels+2*size,i,RP_CHASE_SIZE);
            size=2*size+RP_CHASE_SIZE;
        }
        game_time=900+i*40;
        replay_effects_save(&frame.effects);
        memcpy(frame.pixels+size,&frame.effects,sizeof frame.effects);
        if (!(i%RP_GROUP)) memset(prev,0,sizeof prev);
        size_t n=sizeof frame.pic+sizeof frame.units[0];
        memcpy(packet,&frame,n);
        n+=replay_pack(packet+n,prev,frame.pixels,size+sizeof frame.effects);
        memcpy(packet+n,frame.pose,sizeof frame.pose[0]);
        n+=sizeof frame.pose[0];
        memcpy(packet+n,&frame.poses,sizeof frame.poses);
        n+=sizeof frame.poses;
        memcpy(packet+n,&frame.eye,sizeof frame.eye);
        n+=sizeof frame.eye;
        if (i) {
            int16_t stereo[2]={i-1,1-i};
            for (int j=0;j<1764;j++,n+=4) memcpy(packet+n,stereo,4);
        }
        index[i]=(ReplayIndex){i*40,SDL_TellIO(file),SDL_crc32(0,packet,n)};
        CHECK(SDL_WriteIO(file,packet,n)==n);
    }
    h.index=SDL_TellIO(file);
    CHECK(SDL_WriteIO(file,index,sizeof index)==sizeof index);
    CHECK(SDL_SeekIO(file,0,SDL_IO_SEEK_SET)==0 && SDL_WriteIO(file,&h,sizeof h)==sizeof h);
    CHECK(SDL_CloseIO(file));
    return 0;
}

static int map_pose_test(void)
{
    ReplayFrame *f=&r.frame;
    f->pic.count=2;
    f->pic.player=1;
    f->eye=(ReplayEye){105,205,320};
    f->poses=1;
    for (int i=0;i<2;i++) {
        f->units[i]=(ReplayUnit){.id=i+1,.cls=1,.x=100,.y=200,.z=300};
        game_entities[i+1]=(GameEntity){.active=1,.cls=1,.x=1000,.y=2000,.z=3000};
    }
    ReplayPose sample[2]={0};
    for (int i=0;i<2;i++) {
        sample[i]=(ReplayPose){.id=i+1,.count=RP_JOINTS};
        sample[i].joints[24]=1000;
        sample[i].joints[25]=2000;
        sample[i].joints[26]=3010;
        sample[i].joints[48]=42;
    }
    ReplayPose pilot=sample[0];
    f->pose[0]=pilot;
    f->pose[0].joints[24]=100;
    f->pose[0].joints[25]=200;
    f->pose[0].joints[26]=310;
    ReplayEye eye={1010,2020,3030};
    /* A diverged simulation must not replace the recorded pilot. Only
     * the missing squadmate needs a correction, at its recorded position. */
    CHECK(replay_map_repairs(f,&eye,sample,2)==1);
    CHECK(eye.x==105 && eye.y==205 && eye.z==320);
    CHECK(sample[0].id==2 && sample[0].joints[24]==100 && sample[0].joints[25]==200);
    CHECK(sample[0].joints[26]==310 && sample[0].joints[48]==42);
    /* The stale pilot and camera in an old recording still get repaired. */
    f->pose[0].joints[24]=90;
    eye=(ReplayEye){1010,2020,3030};
    CHECK(replay_map_repairs(f,&eye,&pilot,1)==1);
    CHECK(eye.x==110 && eye.y==220 && eye.z==330 && pilot.joints[24]==100);
    memset(f,0,sizeof *f);
    memset(game_entities,0,sizeof game_entities);
    return 0;
}

/* Network rounds have no input tape. Scrub across two keyframes, then
 * switch maps without publishing another car or sound snapshot. */
enum { ROUND_ON_FOOT, ROUND_DRIVING, ROUND_BAD_SEAT, ROUND_ORPHAN_SEAT };
static int round_test(const char *folder, const char *map, unsigned mission, int vehicles)
{
    enum { FRAMES=2*RP_GROUP+3, MS=33, REMOTE=GAME_MAX_ENTITIES-1 };
    int count=vehicles==ROUND_DRIVING ? FRAMES : 3;
    CHECK(sizeof(MatchCar)==40 && sizeof(ReplayCars)==42*MATCH_CARS);
    ReplayCars cars[FRAMES]={0};
    demo_record=(DemoTape){0};
    game_in_mission=1;
    memset(game_entities,0,sizeof game_entities);
    game_entities[1]=(GameEntity){.active=1,.cls=1};
    game_entities[REMOTE]=(GameEntity){.active=1,.cls=1,.slot=1};
    game_pba[1].suit=6;
    replay_round_begin(map,mission);
    replay_capture_frame();
    CHECK(replay_wanted() && replay_status()!=RP_RECORDING);
    for (int i=0;i<count;i++) {
        game_time=900+i*MS;
        game_entities[REMOTE].x=50000+i*71;
        port_video.w=width(i);
        port_video.h=height(i);
        vram[port_video.start]=i+7;
        vram[port_video.start+(height(i)-1)*port_video.pitch+width(i)-1]=i+21;
        replay_capture_eye((ReplayEye){.x=100+i,.pitch=-i});
        int32_t joints[RP_JOINTS*3]={0};
        joints[24]=game_entities[REMOTE].x;
        replay_capture_pose(REMOTE,joints,RP_JOINTS);
        replay_capture_world();
        if (vehicles) {
            if (i%5) {
                cars[i].pilots[MATCH_CARS-1]=REMOTE;
                cars[i].cars[MATCH_CARS-1]=(MatchCar){
                    .epoch=2,.x=23000+i,.y=37000,.z=-50,.axes={127,0,0,0,127,0,0,0,127},
                    .flags=CAR_PRESENT | (i&1 ? CAR_SEATED : CAR_BRAKING),
                    .phase=i%4,.spin={0,0,0,i},.steer={-12,0,0,0}
                };
                if (i&1) {
                    /* Pilot zero rides in the last pilot's car without
                     * spawning a vehicle of their own. */
                    cars[i].pilots[0]=1;
                    cars[i].cars[0]=(MatchCar){.epoch=1,.seat=match_seat(MATCH_CARS-1,1+i%3)};
                    if (vehicles==ROUND_BAD_SEAT) cars[i].cars[0].seat=UINT8_MAX;
                    if (vehicles==ROUND_ORPHAN_SEAT) cars[i].cars[MATCH_CARS-1].flags=CAR_PRESENT;
                }
            }
            replay_round_cars(&cars[i]);
            /* A mixer block spans the first boundary. Skip the third
             * interval entirely, then run beyond the one-second ring. */
            if (i && i!=3) {
                int32_t pcm[2*1500];
                int n=i*MS*441/10-(i-1)*MS*441/10;
                if (i==2) n-=2;
                for (int j=0;j<n;j++) {
                    pcm[2*j]=100+i;
                    pcm[2*j+1]=-100-i;
                }
                if (i==1) {
                    pcm[0]=40000; pcm[1]=-40000;
                    pcm[2*n]=pcm[2*n+2]=222;
                    pcm[2*n+1]=pcm[2*n+3]=-222;
                    n+=2;
                }
                replay_round_sound(pcm,n);
            }
        }
        replay_capture_frame();
        CHECK(replay_status()==RP_RECORDING);
        game_time+=15;
        replay_capture_world();
        replay_capture_frame(); /* drop the extra refresh */
    }
    replay_capture_finish();
    CHECK(!replay_wanted() && replay_status()==RP_SAVED);
    int n;
    char path[1400];
    char **files=SDL_GlobDirectory(folder,"*.tnr",0,&n);
    CHECK(files && n==1);
    snprintf(path,sizeof path,"%s/%s",folder,files[0]);
    SDL_free(files);
    CHECK(replay_load(&r,path) && !strcmp(r.head.magic,"TNFRPLC"));
    CHECK(r.head.mission==mission && !strcmp(r.map,map) && r.data_end==r.head.index);
    CHECK(!r.tape.info.steps && !r.tape.events && !r.tape.ticks);
    CHECK(r.head.frames==count && r.head.duration==(count-1)*MS);
    if (vehicles==ROUND_BAD_SEAT || vehicles==ROUND_ORPHAN_SEAT) {
        /* The writer produced a valid checksum. Reject an invalid seat
         * byte, or a valid byte pointing at a car without a driver. */
        CHECK(!!match_car_valid(&cars[1].cars[0])==(vehicles==ROUND_ORPHAN_SEAT));
        CHECK(!match_seats_valid(cars[1].cars));
        CHECK(!replay_seek(&r,1));
        replay_close(&r);
        CHECK(SDL_RemovePath(path));
        return 0;
    }
    CHECK(replay_seek(&r,count-1) && !memcmp(&r.cars,&cars[count-1],sizeof r.cars));
    int16_t audio[2*48];
    replay_audio(&r,0,1,audio,2);
    CHECK(audio[0]==(vehicles ? 32767 : 0) && audio[1]==(vehicles ? -32768 : 0));
    int ready;
    do ready=replay_preload(&r); while (ready>=0 && ready<100);
    CHECK(ready==100 && r.current==0 && r.prepared==count);
    for (int j=0;j<count;j++) {
        int i=(j*37)%count;
        CHECK(replay_seek(&r,i) && !r.step && !r.driving && r.index[i].ms==i*MS);
        CHECK(r.frame.pic.w==width(i) && r.frame.pic.h==height(i));
        CHECK(r.frame.pixels[0]==i+7 && r.frame.pixels[width(i)*height(i)-1]==i+21);
        CHECK(r.frame.eye.x==100+i && r.frame.eye.pitch==-i && r.frame.effects.time==900+i*MS);
        CHECK(r.frame.pic.player==1 && r.frame.pic.count==2 && r.frame.units[1].id==REMOTE);
        CHECK(r.frame.units[1].suit==7 && r.frame.units[1].x==50000+i*71);
        CHECK(r.frame.poses==1 && r.frame.pose[0].id==REMOTE && r.frame.pose[0].joints[24]==50000+i*71);
        CHECK(!memcmp(&r.cars,&cars[i],sizeof r.cars));
        if (vehicles && i%5 && (i&1)) {
            unsigned seat=r.cars.cars[0].seat;
            CHECK(r.cars.pilots[0]==1 && !r.cars.cars[0].flags && r.cars.cars[0].epoch==1);
            CHECK(match_driver(seat)==MATCH_CARS-1 && match_place(seat)==1+i%3);
            CHECK(r.cars.pilots[MATCH_CARS-1]==REMOTE && (r.cars.cars[MATCH_CARS-1].flags&CAR_SEATED));
        } else CHECK(!r.cars.cars[0].seat);
        replay_audio(&r,i*MS+1,1,audio,1);
        int expected=vehicles && i!=2 && i+1<count ? 101+i : 0;
        CHECK(audio[0]==expected && audio[1]==-expected);
    }
    if (vehicles) {
        replay_audio(&r,32,1,audio,48);
        CHECK(audio[86]==101 && audio[88]==222 && audio[89]==-222 && audio[90]==222 && audio[92]==102);
    }
    uint32_t tail=r.index[2].offset-1;
    replay_close(&r);
    if (vehicles) {
        /* The packet checksum must cover the appended stereo samples. */
        SDL_IOStream *f=SDL_IOFromFile(path,"r+b");
        CHECK(f && SDL_SeekIO(f,tail,SDL_IO_SEEK_SET)==tail && SDL_WriteU8(f,0) && SDL_CloseIO(f));
        CHECK(replay_load(&r,path) && !replay_seek(&r,1));
        replay_close(&r);
    }
    CHECK(SDL_RemovePath(path));
    return 0;
}

int main(void)
{
    CHECK(map_pose_test()==0);
    CHECK(replay_auto());
    replay_set_auto(0);
    CHECK(!replay_auto());
    replay_set_auto(1);
    CHECK(!projectile_visible(SHOT_TRACE,0) && !projectile_visible(SHOT_LEGACY,1));
    CHECK(projectile_visible(SHOT_IN_GRID,1) && projectile_visible(SHOT_LEGACY,0));
    CHECK(projectile_missile(10) && projectile_missile(30) && projectile_missile(32));
    CHECK(!projectile_missile(3) && !projectile_pixels(3));
    CHECK(projectile_pixels(8)==projectile_pixels(28) && projectile_pixels(13)==projectile_pixels(14));
    int art[]={2,8,14,31};
    for (int i=0;i<4;i++) {
        CHECK(projectile_pixels(art[i]));
        for (int j=0;j<i;j++) CHECK(memcmp(projectile_pixels(art[i]),projectile_pixels(art[j]),90));
    }
    char folder[1100], path[1400];
    /* First SDL tick readings regularly repeat across test runs. Avoid
     * picking up a previous interrupted run's recordings. */
    SDL_Time now;
    CHECK(SDL_GetCurrentTime(&now));
    snprintf(port_user_dir,sizeof port_user_dir,"replay-test-%llu",(unsigned long long)now);
    replay_folder(folder,sizeof folder);
    CHECK(SDL_CreateDirectory(folder));
    port_video.vram = vram;
    port_video.dac_bits = 6;
    port_video.dac[4] = 63;
    port_video.pitch = 672;
    port_video.start = 53;
    game_entities[1].active = 1;
    game_entities[1].cls = 1;
    snprintf(path,sizeof path,"%s/legacy.tnr",folder);
    CHECK(legacy_file(path)==0);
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

    replay_arm(1);
    replay_capture_frame();
    CHECK(replay_wanted() && replay_status()==RP_IDLE);
    game_in_mission=1;
    port_video.w=320;
    port_video.h=200;
    replay_capture_frame();
    CHECK(replay_wanted() && replay_status()==RP_IDLE);
    /* Input replay starting mid-mission. Only the first packet contains
     * a preview. Exercise both sides of keyframe and audio boundaries. */
    static uint8_t events[DEMO_HEADER+80*14] = {0xf8,4,0xf9};
    static DemoTick steps[80];
    unsigned drive_inputs[80];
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
        steps[i].look_mode = i%3;
        steps[i].settings = DEMO_ADVANCED | ((i&2) ? DEMO_RUN : 0);
        steps[i].head=i&1;
        steps[i].mount=0x12345603;
        drive_inputs[i]=(i&63)|DEMO_RAM|DEMO_DRIVE_V2|((i%4)*DEMO_AIM_OFF)|((i&1) ? DEMO_BOOST : 0)|
                         ((i&2) ? DEMO_FIRE : 0)|((i&4) ? DEMO_TREES : 0)|
                         ((i&8) ? DEMO_LOCK : 0)|((i&16) ? DEMO_REMOVE : 0);
        demo_store_drive(&steps[i],drive_inputs[i]);
        CHECK(demo_valid_tick(&demo_record,i));
        demo_record.info.steps++;
        if (i<20) continue;
        game_time = time;
        game_entities[1].x = i*7;
        game_entities[18].active = i&1;
        game_entities[299].active = 1;
        game_entities[299].z = 99999;
        int32_t joints[RP_JOINTS*3];
        for (int j=0; j<RP_JOINTS*3; j++)
            joints[j]=i+j*0x210003u+i*j*0x600081u;
        replay_capture_eye((ReplayEye){.x=i});
        replay_capture_pose(1,joints,RP_JOINTS);
        replay_capture_world();
        replay_capture_frame();
        CHECK(replay_status()==RP_RECORDING);
        game_paused=1;
        game_time+=10;
        replay_capture_frame();
        game_paused=0;
    }
    game_in_mission=0;
    replay_capture_frame();
    CHECK(replay_status()==RP_SAVED && !replay_wanted());
    int n;
    char **files=SDL_GlobDirectory(folder,"*.tnr",0,&n);
    CHECK(files && n==1);
    snprintf(path,sizeof path,"%s/%s",folder,files[0]);
    SDL_free(files);
    CHECK(replay_load(&r,path) && r.head.magic[6]=='7' && r.head.frames==60);
    CHECK(!pba_any(&r.tape.pba));
    int ready;
    do {
        ready = replay_preload(&r);
        CHECK(ready>=0 && ready<=100);
    } while (ready<100);
    CHECK(r.prepared==60 && r.resident && r.current==0);
    for (int i=0; i<60; i++) CHECK(r.packets[i]);
    CHECK(r.head.index<1000000 && r.tape.info.steps==80 && r.step==21);
    CHECK(!memcmp(events,r.tape.events,sizeof events));
    CHECK(!memcmp(steps,r.tape.ticks,sizeof steps));
    for (int j=0; j<120; j++) {
        int i = (j*37)%60;
        CHECK(replay_seek(&r,i) && r.step==i+21);
        CHECK(r.tape.ticks[r.step-1].turn==-i-20 && r.frame.eye.x==i+20);
        const DemoTick *t=&r.tape.ticks[r.step-1];
        CHECK((t->head&1)==(i&1) && (t->mount&0xffffff03)==0x12345603);
        CHECK((t->look_mode&3)==(i+20)%3);
        CHECK(demo_load_drive(t)==drive_inputs[i+20]);
        CHECK(r.frame.effects.time==(i+20)*40 && r.frame.units[0].x==(i+20)*7);
        CHECK(r.frame.pic.count==2+(i&1));
        CHECK(r.frame.units[1+(i&1)].id==299 && r.frame.units[1+(i&1)].z==99999);
        CHECK(r.frame.poses==1 && r.frame.pose[0].count==RP_JOINTS);
        for (int k=0; k<RP_JOINTS*3; k++)
            CHECK((uint32_t)r.frame.pose[0].joints[k]==i+20+k*0x210003u+(i+20)*k*0x600081u);
        static ReplayEffects expected;
        game_time=(i+20)*40;
        replay_effects_save(&expected);
        CHECK(!memcmp(&expected,&r.frame.effects,sizeof expected));
    }
    /* No live sound enters a V7 packet. Populate the viewer's cache, then
     * check sample-accurate seeking and rate changes across a block. */
    replay_audio(&r,2320,1,audio,100);
    CHECK(!audio[0] && !audio[1] && r.head.duration==2360);
    static int16_t generated[RP_SOUND_BLOCK*2];
    unsigned total=r.head.duration*441/10;
    CHECK(!replay_audio_append(&r,generated,1));
    for (unsigned k=0; k<total; k+=RP_SOUND_BLOCK) {
        unsigned n=SDL_min(RP_SOUND_BLOCK,total-k);
        for (unsigned j=0;j<n;j++) {
            generated[2*j]=(int16_t)(k+j);
            generated[2*j+1]=(int16_t)(-(int)(k+j));
        }
        if (!k) {
            static ReplayMix block;
            memcpy(block.stereo,generated,n*4);
            ReplayVoice v={.y=65536,.first=441,.count=2,.left=8192,.right=8192,.gain=16384};
            int16_t dry[]={10000,5000};
            memcpy(block.voices,&v,sizeof v);
            memcpy(block.voices+sizeof v,dry,sizeof dry);
            block.bytes=sizeof v+sizeof dry-1;
            CHECK(!replay_mix_append(&r,&block,n));
            block.bytes++;
            CHECK(replay_mix_append(&r,&block,n));
        } else CHECK(replay_audio_append(&r,generated,n));
    }
    replay_audio(&r,10,1,audio,2);
    CHECK(audio[0]==5441 && audio[1]==4559);
    replay_listen(&r,&(ReplayEye){0});
    replay_audio(&r,10,1,audio,2);
    CHECK(audio[0]<600 && audio[1]>7000);
    replay_listen(&r,&(ReplayEye){.yaw=32768});
    replay_audio(&r,10,1,audio,2);
    CHECK(audio[0]>7000 && audio[1]<0);
    replay_listen(&r,&(ReplayEye){.z=40*65536});
    replay_audio(&r,10,1,audio,2);
    CHECK(audio[0]==441 && audio[1]==-441);
    replay_listen(&r,NULL);
    replay_audio(&r,370,2,audio,100);
    for (int i=0;i<100;i++) CHECK(audio[i*2]==16317+2*i && audio[i*2+1]==-16317-2*i);
    replay_audio(&r,2359,1,audio,100);
    CHECK(audio[0]==(int16_t)(2359*441/10) && !audio[90]);
    replay_audio(&r,0,1,audio,100);
    CHECK(audio[2]==1 && audio[3]==-1);
    off = r.data_end;
    uint32_t packet = r.index[27].offset;
    replay_close(&r);
    f = SDL_IOFromFile(path,"r+b");
    CHECK(f && SDL_SeekIO(f,packet,SDL_IO_SEEK_SET)==packet);
    CHECK(SDL_WriteU8(f,0xf4) && SDL_CloseIO(f));
    CHECK(replay_load(&r,path) && !replay_seek(&r,27));
    replay_close(&r);
    events[DEMO_HEADER+9] = 0xf4;
    CHECK(!demo_valid_tick(&demo_record,0));
    events[DEMO_HEADER+9] = 0xfb;
    CHECK(!demo_valid_tick(&demo_record,0));
    f = SDL_IOFromFile(path,"r+b");
    CHECK(f && SDL_SeekIO(f,off,SDL_IO_SEEK_SET)==off);
    CHECK(SDL_WriteU8(f,0xf4) && SDL_CloseIO(f) && !replay_load(&r,path));
    CHECK(SDL_RemovePath(path));
    /* Custom kits are part of the verified mission input, once per tape. */
    events[DEMO_HEADER+9] = 0xf5;
    demo_record.pba.member[0] = (PbaSpec){.name="Test Pilot",.base=2,.rig=8 | PBA_LOWER_ARMS | PBA_REAR_LEGS,.weapon={13,0,10,0},
                                .equipment=8,.speed=82,.armor=155,.energy=140};
    demo_record.pba.member[2] = (PbaSpec){.name="Test Ally",.weapon={5,0,7,0},.equipment=4,
                                           .speed=135,.armor=85,.energy=110};
    CHECK(sizeof(PbaSpec)==80 && offsetof(PbaSpec,kph10)==74 && pba_loadout_valid(&demo_record.pba));
    PbaSpec bad = demo_record.pba.member[0];
    bad.weapon[1]=4;
    CHECK(!pba_valid(&bad) && !pba_name_valid("../test"));
    bad=demo_record.pba.member[0];
    CHECK(pba_arms(&demo_record.pba.member[0])==4 && pba_legs(&demo_record.pba.member[0])==4);
    CHECK(pba_model(&demo_record.pba.member[0])==8 && pba_arms(&demo_record.pba.member[2])==2);
    bad.rig=64;
    CHECK(!pba_valid(&bad));
    bad.rig=11;
    CHECK(!pba_valid(&bad));
    PbaSpec pilot = demo_record.pba.member[0];
    pilot.equipment = PBA_PILOT_LOADOUT;
    CHECK(!pba_valid(&pilot));
    memset(pilot.weapon,0,sizeof pilot.weapon);
    CHECK(pba_valid(&pilot) && !pba_fixed_loadout(&pilot));
    pilot.equipment = 0;
    CHECK(!pba_valid(&pilot));
    for (int exact=0;exact<=3;exact++) {
        if (exact) {
            demo_record.pba.member[0].kph10=453;
            demo_record.pba.member[0].armor_points=5601;
            demo_record.pba.member[0].energy10=16875;
        }
        if (exact>=2) {
            strcpy(demo_record.packs[0],"Test pilots");
            strcpy(demo_record.packs[4],"Trees");
        }
        if (exact==3) demo_record.pba=(PbaLoadout){0};
        replay_arm(1);
        game_in_mission=1;
        for (int i=0; i<2; i++) {
            demo_record.info.steps=79+i;
            demo_record.info.bytes=steps[78+i].end;
            game_time=(78+i)*40;
            replay_capture_eye((ReplayEye){.x=i});
            replay_capture_world();
            replay_capture_frame();
            CHECK(replay_status()==RP_RECORDING);
        }
        game_in_mission=0;
        replay_capture_frame();
        CHECK(replay_status()==RP_SAVED);
        files=SDL_GlobDirectory(folder,"*.tnr",0,&n);
        CHECK(files && n==1);
        snprintf(path,sizeof path,"%s/%s",folder,files[0]);
        SDL_free(files);
        CHECK(replay_load(&r,path) && r.head.magic[6]==(exact>=2 ? 'A' : '8'+exact) && replay_seek(&r,1));
        CHECK(!memcmp(&r.tape.pba,&demo_record.pba,sizeof(PbaLoadout)));
        CHECK(!memcmp(r.tape.packs,demo_record.packs,sizeof demo_record.packs));
        off=r.head.index-sizeof(DemoInfo)-(exact ? sizeof(PbaLoadout) : 296);
        if (exact>=2) off=r.head.index-sizeof(DemoInfo)-sizeof demo_record.packs;
        replay_close(&r);
        /* A valid but edited profile must still fail the input checksum. */
        f=SDL_IOFromFile(path,"r+b");
        CHECK(f && SDL_SeekIO(f,off,SDL_IO_SEEK_SET)==off);
        CHECK(SDL_WriteU8(f,'X') && SDL_CloseIO(f) && !replay_load(&r,path));
        CHECK(SDL_RemovePath(path));
    }
    /* One mission, two ticks and a drive spanning multiple keyframes.
     * The paused world must survive seeking into and out of the drive. */
    DriveSample drive[60]={0};
    game_in_mission=1;
    replay_arm(1);
    demo_record.info.steps=79;
    demo_record.info.bytes=steps[78].end;
    game_time=3120;
    game_entities[1].x=1234;
    replay_capture_eye((ReplayEye){.x=10});
    replay_capture_world();
    replay_capture_frame();
    CHECK(replay_status()==RP_RECORDING);
    for (int i=0;i<60;i++) {
        drive[i].time=(i%32)/30.f;
        drive[i].front[0]=drive[i].right[1]=drive[i].up[2]=1;
        drive[i].position[0]=40+i;
        drive[i].spin[2]=i*.04f;
        drive[i].travel[3]=.1f;
        drive[i].floor[3][5]=i/60.f;
        drive[i].braking=i>50;
        replay_capture_drive(drive+i,33);
    }
    demo_record.info.steps++;
    demo_record.info.bytes=steps[79].end;
    game_time+=40;
    game_entities[1].x=5678;
    replay_capture_eye((ReplayEye){.x=11});
    replay_capture_world();
    replay_capture_frame();
    replay_capture_finish();
    CHECK(replay_status()==RP_SAVED);
    files=SDL_GlobDirectory(folder,"*.tnr",0,&n);
    CHECK(files && n==1);
    snprintf(path,sizeof path,"%s/%s",folder,files[0]);
    SDL_free(files);
    CHECK(replay_load(&r,path) && !strcmp(r.head.magic,"TNFRPLB") && !r.driving);
    CHECK(r.head.frames==62 && r.head.duration==60*33+40 && r.tape.info.steps==80);
    CHECK(!memcmp(r.tape.packs,demo_record.packs,sizeof demo_record.packs));
    CHECK(replay_seek(&r,61) && !r.driving && r.step==80 && r.frame.units[0].x==5678);
    do ready=replay_preload(&r); while (ready>=0 && ready<100);
    CHECK(ready==100);
    for (int j=0;j<60;j++) {
        int i=(j*37)%60;
        CHECK(replay_seek(&r,i+1) && r.driving && r.step==79);
        CHECK(!memcmp(&r.drive,drive+i,sizeof *drive) && r.index[i+1].ms==(i+1)*33);
        CHECK(r.frame.eye.x==10 && r.frame.units[0].x==1234 && r.frame.effects.time==3120);
    }
    CHECK(replay_seek(&r,0) && !r.driving && r.step==79);
    CHECK(replay_seek(&r,60) && r.driving && replay_seek(&r,61) && !r.driving);
    packet=r.index[22].offset;
    replay_close(&r);
    f=SDL_IOFromFile(path,"r+b");
    CHECK(f && SDL_SeekIO(f,packet,SDL_IO_SEEK_SET)==packet && SDL_WriteU8(f,0xff) && SDL_CloseIO(f));
    CHECK(replay_load(&r,path) && !replay_seek(&r,22));
    replay_close(&r);
    CHECK(SDL_RemovePath(path));
    replay_set_auto(0);
    replay_round_begin("missaren.res",1);
    CHECK(!replay_wanted());
    replay_set_auto(1);
    CHECK(round_test(folder,"misskeep.res",1,ROUND_DRIVING)==0);
    CHECK(round_test(folder,"miss31.res",31,ROUND_ON_FOOT)==0);
    CHECK(round_test(folder,"misskeep.res",1,ROUND_BAD_SEAT)==0);
    CHECK(round_test(folder,"misskeep.res",1,ROUND_ORPHAN_SEAT)==0);
    CHECK(SDL_RemovePath(folder) && SDL_RemovePath(port_user_dir));
    return 0;
}
