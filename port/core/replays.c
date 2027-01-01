/* Indexed replay container for the DOS input stream and camera corrections. Only the game
 * thread touches the writer, even when the replay screen asks it to finish. */
#include "game.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stddef.h>
#include <string.h>
#include <time.h>
#include "platform.h"
#include "port.h"
#include "replays.h"
#include <zstd.h>

extern char port_user_dir[1024];
extern long game_359708;
extern char mission_file_name[];
extern uchar game_in_mission, game_paused;
static SDL_AtomicInt armed, status;
static SDL_AtomicInt auto_disabled;
int replay_auto(void) { return !SDL_GetAtomicInt(&auto_disabled); }
void replay_set_auto(int enabled) { SDL_SetAtomicInt(&auto_disabled,!enabled); }
static Replay writer;
#define STATE_SIZE offsetof(ReplayFrame,pixels)
#define DATA_START (sizeof(ReplayHeader) + sizeof(writer.terrain))
DemoTape demo_record;

/* Reject partial records and file/blob imports before calling the DOS
 * event reader. A tick must be self-contained and fit its event queues. */
int demo_valid_tick(const DemoTape *t, unsigned i)
{
    unsigned p = i ? t->ticks[i-1].end : DEMO_HEADER;
    unsigned end = t->ticks[i].end;
    if (p >= end || end > t->info.bytes) return 0;
    const uint8_t *b = t->events;
    if (b[p] == 0xff) p += 9;
    else if (b[p] == 0xf7) p++;
    else return 0;
    int keys=0, mouse=0;
    while (p < end) {
        switch (b[p++]) {
        case 0xfe: if (++keys>36) return 0; p+=2; break;
        case 0xfd: if (++mouse>36) return 0; p+=12; break;
        case 0xfc: case 0xf5: p+=4; break;
        case 0xfb: p+=32; break;
        case 0xfa: p+=6; break;
        case 0xf6: p+=5; break;
        case 0xf3: p+=18; break;
        case 0xf2: p+=10; break;
        default: return 0;
        }
    }
    return p == end;
}

/* V8 has the same four members, each ending before the exact ratings.
 * Use the on-disk stride for both IO and checksum. */
static size_t member_size(char version)
{
    return version=='8' ? offsetof(PbaSpec,kph10) : sizeof(PbaSpec);
}

static uint32_t tape_crc(const DemoTape *t, char version)
{
    DemoInfo info = t->info;
    info.crc = 0;
    uint32_t crc = SDL_crc32(0,&info,sizeof info);
    if (version>='A') crc=SDL_crc32(crc,t->packs,sizeof t->packs);
    if (pba_any(&t->pba))
        for (int i=0;i<PBA_MEMBERS;i++)
            crc=SDL_crc32(crc,&t->pba.member[i],member_size(version));
    crc = SDL_crc32(crc,t->events,info.bytes);
    return SDL_crc32(crc,t->ticks,info.steps*sizeof(DemoTick));
}

/* The native loader indexes the installed type tables directly. Check
 * their counts (simload.c), squad channels and scenario grid first. */
static int valid_setup(const DemoInfo *d)
{
    if (d->members>4) return 0;
    for (int i=0; i<d->members; i++) {
        const uint8_t *s = d->squad[i];
        if (s[0]>=33 || s[1]>3 || s[2]>3) return 0;
        for (int j=3; j<7; j++)
            if (s[j]>=34 && s[j]!=255) return 0;
    }
    if (!d->custom) return 1;
    if (d->mission<42 || d->mission>44 || d->regions<2 || d->regions>32 ||
        d->difficulty>=9 || d->map>=15) return 0;
    for (int i=0; i<5; i++) {
        const uint8_t *s = d->slots + 4*i;
        static const int types[] = {0,18,12,17};
        if (!s[3]) continue;
        if (s[3]>6 || s[2]>3 || s[1]>=types[s[2]]) return 0;
        for (int j=0; j<(s[2]==1 ? 4 : 2); j++) {
            unsigned k = d->grid[5*i+j];
            if (k>=sizeof d->names || d->names[k]>=34) return 0;
        }
    }
    return 1;
}

/* Both compressed lengths and decoded limits are checked before use. */
static int read_blob(Replay *r, void *dst, size_t raw, size_t size)
{
    if (!size || size > ZSTD_compressBound(raw)) return 0;
    void *data = SDL_malloc(size);
    int ok = data && SDL_ReadIO(r->file,data,size)==size &&
             ZSTD_decompressDCtx(r->decoder,dst,raw,data,size)==raw;
    SDL_free(data);
    return ok;
}

static int load_tape(Replay *r)
{
    DemoTape *t = &r->tape;
    DemoInfo *d = &t->info;
    if (r->data_end < sizeof *d ||
        SDL_SeekIO(r->file,r->data_end-sizeof *d,SDL_IO_SEEK_SET)<0 ||
        SDL_ReadIO(r->file,d,sizeof *d)!=sizeof *d ||
        !d->steps || d->steps>DEMO_LIMIT/sizeof(DemoTick) || !valid_setup(d) || d->mission!=r->head.mission ||
        d->bytes<=DEMO_HEADER || d->bytes>DEMO_LIMIT) return 0;
    size_t bytes = d->steps*sizeof(DemoTick);
    uint32_t sizes[2]={d->bytes,bytes};
    r->data_end -= sizeof *d;
    if (r->head.magic[6]>='A') {
        if (r->data_end < sizeof t->packs) return 0;
        r->data_end -= sizeof t->packs;
        if (SDL_SeekIO(r->file,r->data_end,SDL_IO_SEEK_SET)<0 ||
            SDL_ReadIO(r->file,t->packs,sizeof t->packs)!=sizeof t->packs) return 0;
        for (int i=0;i<5;i++) {
            const char *s=t->packs[i];
            if (!memchr(s,0,64) || strpbrk(s,"/\\:") || !strcmp(s,".") || !strcmp(s,"..")) return 0;
        }
    }
    if (r->head.magic[6] >= '8') {
        size_t stride=member_size(r->head.magic[6]);
        if (r->data_end < stride*PBA_MEMBERS) return 0;
        r->data_end -= stride*PBA_MEMBERS;
        if (SDL_SeekIO(r->file,r->data_end,SDL_IO_SEEK_SET)<0) return 0;
        memset(&t->pba,0,sizeof t->pba);
        for (int i=0;i<PBA_MEMBERS;i++)
            if (SDL_ReadIO(r->file,&t->pba.member[i],stride)!=stride) return 0;
        if ((r->head.magic[6]<'A' || pba_any(&t->pba)) && !pba_loadout_valid(&t->pba)) return 0;
    }
    if (r->decoder) {
        if (r->data_end < sizeof sizes) return 0;
        r->data_end -= sizeof sizes;
        if (SDL_SeekIO(r->file,r->data_end,SDL_IO_SEEK_SET)<0 ||
            SDL_ReadIO(r->file,sizes,sizeof sizes)!=sizeof sizes ||
            sizes[0]>ZSTD_compressBound(d->bytes) || sizes[1]>ZSTD_compressBound(bytes)) return 0;
    }
    if (r->data_end < sizeof(ReplayHeader) + sizeof r->map + sizes[0] + sizes[1]) return 0;
    r->data_end -= sizes[0] + sizes[1];
    t->events = SDL_malloc(d->bytes);
    t->ticks = SDL_malloc(bytes);
    if (!t->events || !t->ticks || SDL_SeekIO(r->file,r->data_end,SDL_IO_SEEK_SET)<0) return 0;
    if (r->decoder) {
        if (!read_blob(r,t->events,d->bytes,sizes[0]) || !read_blob(r,t->ticks,bytes,sizes[1])) return 0;
    } else if (SDL_ReadIO(r->file,t->events,d->bytes)!=d->bytes ||
               SDL_ReadIO(r->file,t->ticks,bytes)!=bytes) return 0;
    if (memcmp(t->events,"\xf8\x04\xf9",3) || tape_crc(t,r->head.magic[6])!=d->crc ||
        t->ticks[d->steps-1].end!=d->bytes) return 0;
    for (unsigned i=0; i<d->steps; i++)
        if (!demo_valid_tick(t,i)) return 0;
    return 1;
}

void replay_round_eye(ReplayEye eye)
{
    writer.frame.eye=eye;
}

void replay_capture_eye(ReplayEye eye)
{
    writer.frame.eye = eye;
    writer.frame.poses = 0;
}

/* New recordings already contain world-space joints during the tactical
 * map. BipedIdleTurn puts joint 8 directly at the entity's X/Y. Keep those
 * poses even if the simulation used to fill gaps has drifted away. */
int replay_map_repairs(const ReplayFrame *frame, ReplayEye *eye, ReplayPose *samples, int count)
{
    ReplayEye sampled_eye = *eye;
    *eye = frame->eye;
    int repairs = 0;
    for (int j=0; j<count; j++) {
        ReplayPose *p = &samples[j];
        if (!p->id || p->id>=GAME_MAX_ENTITIES || p->count<16 || p->count>RP_JOINTS) continue;
        const GameEntity *e = &game_entities[p->id];
        const ReplayUnit *u = NULL;
        for (unsigned i=0; i<frame->pic.count; i++)
            if (frame->units[i].id==p->id) { u=&frame->units[i]; break; }
        if (!u || u->cls!=1 || !e->active || e->cls!=1 || e->type!=u->type) continue;
        const ReplayPose *saved = NULL;
        for (unsigned i=0; i<frame->poses; i++)
            if (frame->pose[i].id==p->id) { saved=&frame->pose[i]; break; }
        if (saved && saved->count==p->count && saved->joints[24]==u->x &&
            saved->joints[25]==u->y) continue;

        /* Older files may have frozen joints or none at all. Rebase only
         * the 16 position vectors. The remaining entries are directions. */
        if ((uint32_t)u->x>=0x2000000 || (uint32_t)u->y>=0x2000000 ||
            u->z < -0x800000 || u->z > 0x1000000) continue;
        int32_t dx=u->x-e->x, dy=u->y-e->y, dz=u->z-e->z;
        for (int k=0; k<16*3; k+=3) {
            p->joints[k]+=dx;
            p->joints[k+1]+=dy;
            p->joints[k+2]+=dz;
        }
        if (p->id==frame->pic.player && p->id==game_player_entity) {
            *eye = sampled_eye;
            eye->x+=dx;
            eye->y+=dy;
            eye->z+=dz;
        }
        samples[repairs++]=*p;
    }
    return repairs;
}

void replay_capture_pose(int id, const void *points, int count)
{
    if (count < 1 || count > RP_JOINTS || writer.frame.poses >= RP_POSES) return;
    ReplayPose *p = &writer.frame.pose[writer.frame.poses++];
    p->id = id;
    p->count = count;
    memset(p->joints,0,sizeof p->joints);
    memcpy(p->joints,points,count*12);
}
static ReplayIndex offsets[RP_MAX_FRAMES];
static uint8_t previous[STATE_SIZE];
static uint32_t last_tick;
static char final_path[1152], temp_path[1160];

#define PACKET_MAX (sizeof(ReplayFrame) + sizeof(writer.frame.pixels) + 16 + 44100 * 4)

static uint8_t encoded[PACKET_MAX], decoded[PACKET_MAX];
/* Independent writer and reader scratch space. The menu can inspect a
 * completed replay while the game is finishing the next one. */
static ZSTD_CCtx *compressor;
static uint8_t compressed[PACKET_MAX], wire[PACKET_MAX];

int replay_wanted(void) { return SDL_GetAtomicInt(&armed); }
int replay_status(void) { return SDL_GetAtomicInt(&status); }
void replay_arm(int on) { SDL_SetAtomicInt(&armed, on); }
void replay_folder(char *path, int len)
{
    snprintf(path, len, "%s/Replays", port_user_dir);
}

static uint64_t sample_at(uint32_t ms) { return (uint64_t)ms * 441 / 10; }

/* Network matches are independently seekable scene recordings. Input
 * tapes cannot reproduce remote movement, weapon timing or respawns. */
static int world_ready;
static char round_map[16];
static unsigned round_mission;
static SDL_AtomicInt round_audio;
static SDL_SpinLock audio_lock;
static int16_t effects_ring[44100*2];
static unsigned effects_head,effects_count;

void replay_round_begin(const char *map,unsigned mission)
{
    replay_capture_finish();
    replay_arm(0);
    if (!replay_auto() || !map || !*map || strlen(map)>=sizeof round_map) return;
    SDL_strlcpy(round_map,map,sizeof round_map);
    round_mission=mission;
    world_ready=0;
    memset(&writer.cars,0,sizeof writer.cars);
    SDL_LockSpinlock(&audio_lock);
    effects_head=effects_count=0;
    SDL_SetAtomicInt(&round_audio,1);
    SDL_UnlockSpinlock(&audio_lock);
    replay_arm(1);
}

void replay_round_cars(const ReplayCars *cars)
{
    if (*round_map) writer.cars=*cars;
}

void replay_round_sound(const int32_t *samples,unsigned frames)
{
    if (!SDL_GetAtomicInt(&round_audio)) return;
    SDL_LockSpinlock(&audio_lock);
    for (unsigned i=0;i<frames;i++) {
        for (int ch=0;ch<2;ch++)
            effects_ring[2*effects_head+ch]=(int16_t)SDL_clamp(samples[2*i+ch],-32768,32767);
        effects_head=(effects_head+1)%44100;
        if (effects_count<44100) effects_count++;
    }
    SDL_UnlockSpinlock(&audio_lock);
}

/* Keep at most one second. A late mixer contributes silence and a long
 * stall drops old samples instead of shifting every subsequent shot. */
static void round_pcm(uint8_t *dst,unsigned frames)
{
    SDL_LockSpinlock(&audio_lock);
    /* Audio callbacks and video frames don't share a block size. Retain
     * the unused tail for the next frame, bounded to two small blocks. */
    effects_count=frames ? SDL_min(effects_count,frames+4096) : 0;
    unsigned take=SDL_min(frames,effects_count);
    unsigned start=(effects_head+44100-effects_count)%44100;
    unsigned first=SDL_min(take,44100-start);
    memset(dst,0,(frames-take)*4);
    dst+=(frames-take)*4;
    memcpy(dst,effects_ring+2*start,first*4);
    memcpy(dst+first*4,effects_ring,(take-first)*4);
    effects_count-=take;
    SDL_UnlockSpinlock(&audio_lock);
}

static int write_bytes(const void *data, size_t n)
{
    return SDL_WriteIO(writer.file, data, n) == n;
}

static int write_blob(const void *src, size_t size, uint32_t *length)
{
    size_t cap=ZSTD_compressBound(size);
    void *data=SDL_malloc(cap);
    if (!data) return 0;
    size_t n=ZSTD_compressCCtx(compressor,data,cap,src,size,1);
    int ok=!ZSTD_isError(n) && write_bytes(data,n);
    if (ok) *length=n;
    SDL_free(data);
    return ok;
}

static int write_kit(const PbaLoadout *kit, char version)
{
    if (version<'8') return 1;
    for (int i=0;i<PBA_MEMBERS;i++)
        if (!write_bytes(&kit->member[i],member_size(version))) return 0;
    return 1;
}

static void finish(int result)
{
    ReplayHeader *h = &writer.head;
    replay_arm(0);
    round_map[0]=0;
    SDL_SetAtomicInt(&round_audio,0);
    if (writer.file) {
        if (result != RP_ERROR && h->frames && h->magic[6]!='C') {
            /* A mission may end inside a simulation hook. Publish only
             * complete ticks and leave the recording buffer untouched. */
            DemoTape completed=demo_record;
            DemoTape *t=&completed;
            if (t->info.steps) t->info.bytes=t->ticks[t->info.steps-1].end;
            size_t bytes = t->info.steps*sizeof(DemoTick);
            t->info.crc = tape_crc(t,h->magic[6]);
            uint32_t sizes[2];
            if (!write_blob(t->events,t->info.bytes,&sizes[0]) ||
                !write_blob(t->ticks,bytes,&sizes[1]) ||
                !write_bytes(sizes,sizeof sizes) ||
                !write_kit(&t->pba,h->magic[6]) ||
                (h->magic[6]>='A' && !write_bytes(t->packs,sizeof t->packs)) ||
                !write_bytes(&t->info,sizeof t->info))
                result = RP_ERROR;
            else {
                h->index += sizes[0] + sizes[1] + sizeof sizes + sizeof t->info;
                if (h->magic[6]>='8') h->index += PBA_MEMBERS*member_size(h->magic[6]);
                if (h->magic[6]>='A') h->index += sizeof t->packs;
                if (h->index + h->frames*sizeof *offsets > RP_LIMIT) result=RP_ERROR;
            }
        }
        if (result != RP_ERROR && h->frames &&
            (!write_bytes(offsets, h->frames * sizeof *offsets) ||
             SDL_SeekIO(writer.file, 0, SDL_IO_SEEK_SET) != 0 || !write_bytes(h, sizeof *h)))
            result = RP_ERROR;
        if (!SDL_CloseIO(writer.file))
            result = RP_ERROR;
        writer.file = NULL;
        if (result == RP_ERROR || !h->frames)
            SDL_RemovePath(temp_path);
        else if (!SDL_RenamePath(temp_path, final_path))
            result = RP_ERROR;
        else
            port_log("Replay saved: %s (%u frames, %u ms)\n", final_path, h->frames, h->duration);
    }
    ZSTD_freeCCtx(compressor);
    compressor=NULL;
    if (result == RP_ERROR)
        port_log("Replay write failed: %s\n", SDL_GetError());
    SDL_SetAtomicInt(&status, result);
}

void replay_capture_finish(void)
{
    if (writer.file) finish(RP_SAVED);
    else if (*round_map) {
        round_map[0]=0;
        SDL_SetAtomicInt(&round_audio,0);
        replay_arm(0);
    }
}

void replay_capture_poll(void)
{
    if (!replay_wanted())
        replay_capture_finish();
}

static int begin(void)
{
    char dir[1080], date[32];
    SDL_PathInfo info;
    time_t now = time(NULL);
    ReplayHeader *h = &writer.head;
    replay_folder(dir, sizeof dir);
    if (!SDL_CreateDirectory(dir) || !strftime(date, sizeof date, "%Y%m%d-%H%M%S", localtime(&now)))
        return 0;
    for (int i = 0; ; i++) {
        if (i == 100) return 0;
        snprintf(final_path, sizeof final_path, "%s/%s-%02d.tnr", dir, date, i);
        snprintf(temp_path, sizeof temp_path, "%s.part", final_path);
        if (!SDL_GetPathInfo(final_path, &info) && !SDL_GetPathInfo(temp_path, &info))
            break;
    }
    writer.file = SDL_IOFromFile(temp_path, "wb");
    if (!writer.file) return 0;
    *h = (ReplayHeader){ .magic="TNFRPL7", .mission=game_359708, .index=sizeof *h + sizeof writer.map };
    if (pba_any(&demo_record.pba)) h->magic[6]='8';
    for (int i=0;i<PBA_MEMBERS;i++) {
        const PbaSpec *p=&demo_record.pba.member[i];
        if (p->name[0] && (p->kph10 || p->armor_points || p->energy10)) h->magic[6]='9';
    }
    for (int i=0;i<5;i++)
        if (demo_record.packs[i][0]) h->magic[6]='A';
    if (*round_map) {
        h->magic[6]='C';
        h->mission=round_mission;
    }
    compressor=ZSTD_createCCtx();
    if (!compressor) return 0;
    memset(writer.map,0,sizeof writer.map);
    SDL_strlcpy(writer.map, *round_map ? round_map : mission_file_name, sizeof writer.map);
    h->map_crc = SDL_crc32(0,writer.map,sizeof writer.map);
    SDL_SetAtomicInt(&status, RP_RECORDING);
    return write_bytes(h, sizeof *h) &&
           write_bytes(writer.map, sizeof writer.map);
}

/* One byte describes 1..128 pixels. High bit skips unchanged pixels, otherwise
 * the literals follow. Every RP_GROUP frames the reference is all zeroes. */
size_t replay_pack(uint8_t *buffer, uint8_t *previous, const uint8_t *p, int n)
{
    uint8_t *out = buffer;
    for (int i = 0; i < n;) {
        int start = i;
        if (p[i] == previous[i]) {
            do i++; while (i < n && i - start < 128 && p[i] == previous[i]);
            *out++ = 128 + i - start - 1;
        } else {
            do i++; while (i < n && i - start < 128 &&
                           (p[i] != previous[i] || (i+1 < n && p[i+1] != previous[i+1])));
            *out++ = i - start - 1;
            memcpy(out, p + start, i - start);
            out += i - start;
        }
    }
    memcpy(previous, p, n);
    return out - buffer;
}

/* V6/V7 corrections preserve precision and random access. Predict
 * the two large, fast-changing pools
 * from the preceding frame. Every residual is stored, including for
 * changed slots, particle deaths, teleports and simulation divergence.
 * Byte planes group equal magnitudes without relying on host alignment. */
#define POSE_AT offsetof(ReplayFrame,pose)
#define PART_AT offsetof(ReplayFrame,effects.particles)
#define PART_COUNT 1024
#define PART_BYTES (PART_COUNT*12)
#define POSE_BYTES (RP_POSES*sizeof(ReplayPose))
#define DIFF_SIZE (STATE_SIZE+2*PART_COUNT)
static uint8_t residual[DIFF_SIZE], unpacked[DIFF_SIZE];

/* A dead particle can compact every later group. Track the projected
 * endpoint (position + remaining life * velocity) instead of treating
 * a shifted pool as hundreds of new particles. A hash hit is only a
 * prediction. Collisions cannot change the decoded result. */
static unsigned particle_key(const uint8_t *p)
{
    uint32_t k=0;
    for (int axis=0; axis<3; axis++) {
        uint16_t end=p[axis*2]+256*p[axis*2+1]+p[10]*(int8_t)p[6+axis];
        k=k*65599u+end;
    }
    return (k*2654435761u)>>20;
}

static void predict_state(uint8_t *delta, const uint8_t *last, uint8_t *state, int read)
{
    for (size_t i=0; i<STATE_SIZE; i++) {
        if (i==POSE_AT) i+=POSE_BYTES;
        if (i==PART_AT) i+=PART_BYTES;
        if (read) state[i]=last[i]^delta[i];
        else delta[i]=last[i]^state[i];
    }
    /* Biped joint 8 is the pelvis. Remove the translation common to
     * moving joints. Unsigned arithmetic wraps in both directions. */
    for (unsigned i=0; i<RP_POSES; i++) {
        const int at=POSE_AT+i*sizeof(ReplayPose);
        uint32_t old[sizeof(ReplayPose)/4], now[sizeof(ReplayPose)/4];
        memcpy(old,last+at,sizeof old);
        if (!read) memcpy(now,state+at,sizeof now);
        int n=sizeof old/4;
        for (int j=0; j<n; j++) {
            int joint=j==0 ? 0 : 1+(j-1+24)%(n-1);
            uint32_t pred=old[joint];
            if (j>3 && joint && joint<=16*3) {
                int root=25+(joint-1)%3;
                pred+=now[root]-old[root];
            }
            uint32_t d=read ? 0 : now[joint]-pred;
            for (int b=0; b<4; b++) {
                uint8_t *p=delta+at+b*n+j;
                if (read) d|=(uint32_t)*p<<(8*b);
                else *p=d>>(8*b);
            }
            if (read) now[joint]=pred+d;
        }
        if (read) memcpy(state+at,now,sizeof now);
    }
    /* particle_2A45D8 / particle_2A4800 add the updated velocity
     * times the step count. Life counts down by those same steps. */
    int16_t table[4096];
    if (!read) {
        memset(table,-1,sizeof table);
        for (int i=0; i<PART_COUNT; i++) {
            const uint8_t *p=last+PART_AT+12*i;
            if (p[10]) table[particle_key(p)]=i;
        }
    }
    unsigned shift=0;
    for (int i=0; i<PART_COUNT; i++) {
        uint8_t *now=state+PART_AT+i*12;
        uint8_t *a=delta+STATE_SIZE+i, *b=a+PART_COUNT;
        if (read) shift=(shift+*a+256u*(*b))&(PART_COUNT-1);
        else {
            unsigned next=shift;
            if (!now[10]) next=0;
            else {
                int match=table[particle_key(now)];
                if (match>=0 && !memcmp(now+6,last+PART_AT+12*match+6,4))
                    next=(match-i)&(PART_COUNT-1);
            }
            unsigned step=(next-shift)&(PART_COUNT-1);
            *a=step;
            *b=step>>8;
            shift=next;
        }
        const uint8_t *old=last+PART_AT+12*((i+shift)&(PART_COUNT-1));
        for (int j=6; j<12; j++) {
            uint8_t *p=delta+PART_AT+j*PART_COUNT+i;
            if (read) now[j]=old[j]+*p;
            else *p=now[j]-old[j];
        }
        int steps=old[10]-now[10];
        for (int j=0; j<3; j++) {
            uint16_t pred=old[2*j]+256*old[2*j+1]+steps*(int8_t)now[6+j];
            uint8_t *lo=delta+PART_AT+2*j*PART_COUNT+i, *hi=lo+PART_COUNT;
            if (read) {
                uint16_t value=pred+*lo+256*(*hi);
                now[2*j]=value;
                now[2*j+1]=value>>8;
            } else {
                uint16_t d=now[2*j]+256*now[2*j+1]-pred;
                *lo=d;
                *hi=d>>8;
            }
        }
    }
}

/* A birth or death in the sorted live list shifts every subsequent
 * entity. Give each ID a stable slot for prediction only. Undo this
 * before exposing the frame so cameras still see the original order. */
static void index_units(ReplayFrame *f)
{
    ReplayUnit slots[RP_UNITS]={0};
    for (unsigned i=0;i<f->pic.count;i++) slots[f->units[i].id]=f->units[i];
    memcpy(f->units,slots,sizeof slots);
}

static int dense_units(ReplayFrame *f)
{
    unsigned count=0;
    if (f->units[0].id) return 0;
    for (unsigned i=1;i<RP_UNITS;i++) {
        if (!f->units[i].id) continue;
        if (f->units[i].id!=i) return 0;
        f->units[count++]=f->units[i];
    }
    memset(f->units+count,0,(RP_UNITS-count)*sizeof *f->units);
    return count==f->pic.count;
}

/* 0..127 literal, 128..253 short zero run, 254 repeated byte,
 * 255 long zero run. Long runs cover unused effects pools at once. */
static size_t pack_state(ReplayFrame *frame, int key)
{
    if (key) memset(previous,0,STATE_SIZE);
    predict_state(residual,previous,(uint8_t *)frame,0);
    memcpy(previous,frame,STATE_SIZE);
    uint8_t *out=encoded;
    for (size_t i=0; i<DIFF_SIZE;) {
        size_t start=i;
        uint8_t c=residual[i++];
        while (i<DIFF_SIZE && residual[i]==c && i-start<65535) i++;
        size_t n=i-start;
        if (!c && n<=126) *out++=127+n;
        else if (!c || n>=5) {
            *out++=c ? 254 : 255;
            *out++=n;
            *out++=n>>8;
            if (c) *out++=c;
        } else {
            while (i<DIFF_SIZE && i-start<128) {
                if (i+1<DIFF_SIZE && !residual[i] && !residual[i+1]) break;
                if (i+4<DIFF_SIZE && !memcmp(residual+i,residual+i+1,4)) break;
                i++;
            }
            n=i-start;
            *out++=n-1;
            memcpy(out,residual+start,n);
            out+=n;
        }
    }
    return out-encoded;
}

static int unpack_state(ReplayFrame *frame, size_t bytes)
{
    size_t pos=0;
    for (size_t i=0; i<bytes;) {
        unsigned code=decoded[i++], n=(code&127)+1, c=0;
        if (code>=254) {
            if (bytes-i<2+(code==254)) return 0;
            n=decoded[i]+256*decoded[i+1];
            i+=2;
            if (code==254) c=decoded[i++];
        }
        if (!n || n>DIFF_SIZE-pos) return 0;
        if (code<128) {
            if (n>bytes-i) return 0;
            memcpy(unpacked+pos,decoded+i,n);
            i+=n;
        } else memset(unpacked+pos,c,n);
        pos+=n;
    }
    if (pos!=DIFF_SIZE) return 0;
    static uint8_t prior[STATE_SIZE];
    memcpy(prior,frame,STATE_SIZE);
    predict_state(unpacked,prior,(uint8_t *)frame,1);
    return 1;
}

void replay_capture_world(void)
{
    ReplayFrame *f = &writer.frame;
    ReplayPicture *p = &f->pic;
    p->player = game_player_entity;
    p->count = 0;
    for (int i = 1; i < GAME_MAX_ENTITIES; i++) {
        const GameEntity *e = game_entities + i;
        if (e->active) {
            int suit = e->cls==1 && (unsigned)e->slot < GAME_MAX_PBA ? game_pba[e->slot].suit+1 : 0;
            f->units[p->count++] = (ReplayUnit){e->x, e->y, e->z, i, e->heading, e->cls, e->type, suit};
        }
    }
    replay_effects_save(&f->effects);
    world_ready = 1;
}

#define DRIVE_FLAG 0x80000000u
_Static_assert(sizeof(DriveSample)==468,"drive correction layout");
static void write_frame(const DriveSample *drive)
{
    ReplayHeader *h=&writer.head;
    size_t bytes = pack_state(&writer.frame,h->frames % RP_GROUP == 0);
    int match=h->magic[6]=='C';
    if (match || !h->frames) {
        int w=writer.frame.pic.w, height=writer.frame.pic.h, pitch=port_video.pitch;
        uint32_t base=port_video.start;
        uint32_t picture = w*height;
        for (int y = 0; y < height; y++)
            memcpy(encoded+bytes+y*w, port_video.vram+base+y*pitch, w);
        bytes += picture;
        memcpy(encoded+bytes,&picture,sizeof picture);
        bytes += sizeof picture;
    }
    uint32_t step=writer.step;
    if (drive) {
        h->magic[6]='B';
        step|=DRIVE_FLAG;
        memcpy(encoded+bytes,drive,sizeof *drive);
        bytes+=sizeof *drive;
    }
    if (match) {
        memcpy(encoded+bytes,&writer.cars,sizeof writer.cars);
        bytes+=sizeof writer.cars;
    } else {
        memcpy(encoded+bytes,&step,sizeof step);
        bytes+=sizeof step;
    }
    unsigned audio=match && h->frames ?
        sample_at(h->duration)-sample_at(offsets[h->frames-1].ms) : 0;
    bytes=ZSTD_compressCCtx(compressor,compressed,sizeof compressed-audio*4,encoded,bytes,1);
    if (ZSTD_isError(bytes)) { finish(RP_ERROR); return; }
    if (match) {
        round_pcm(compressed+bytes,audio);
        bytes+=audio*4;
    }
    uint32_t crc = SDL_crc32(0,compressed,bytes);
    offsets[h->frames++] = (ReplayIndex){h->duration, h->index, crc};
    if (!write_bytes(compressed, bytes)) {
        finish(RP_ERROR);
        return;
    }
    h->index += bytes;
    size_t reserve = ZSTD_compressBound(demo_record.info.bytes) +
        ZSTD_compressBound(demo_record.info.steps*sizeof(DemoTick)) + 8 + sizeof(DemoInfo) + sizeof(PbaLoadout);
    if (h->magic[6]>='A') reserve += sizeof demo_record.packs;
    if (match) reserve=0;
    if (h->frames == RP_MAX_FRAMES || h->index + reserve + PACKET_MAX + sizeof offsets > RP_LIMIT)
        finish(RP_FULL);
}

/* Photo mode parks the game thread after a completed mission frame.
 * Keep its indexed world, input tick and game clock frozen. */
void replay_capture_drive(const DriveSample *sample, uint32_t elapsed_ms)
{
    if (*round_map || !writer.file || !replay_wanted() || !elapsed_ms || !sample) return;
    writer.head.duration+=SDL_min(elapsed_ms,1000u);
    memcpy(&writer.frame,previous,STATE_SIZE);
    write_frame(sample);
}

void replay_capture_frame(void)
{
    ReplayFrame *f = &writer.frame;
    ReplayPicture *p = &f->pic;
    ReplayHeader *h = &writer.head;
    int w = port_video.w, height = port_video.h, pitch = port_video.pitch;
    uint32_t base = port_video.start;
    if (!game_in_mission || !replay_wanted()) {
        world_ready = 0;
        replay_capture_finish();
        return;
    }
    if (game_paused || !game_player_entity || w <= 0 || height <= 0 || w > 640 || height > 480 ||
        pitch < w || base + (uint64_t)pitch * (height-1) + w > PORT_VRAM_KB * 1024u)
        return;
    /* Round snapshots include the cockpit every time. Limit their
     * cadence independently of high refresh rates and network updates. */
    if (*round_map) {
        if (!world_ready) return;
        if (writer.file && h->frames && (uint32_t)(game_time-last_tick)<33) {
            world_ready=0;
            return;
        }
    } else if (!writer.file && (!world_ready || !demo_record.info.steps)) return;
    if (!writer.file && !begin()) {
        finish(RP_ERROR);
        return;
    }
    if (h->frames && game_time == last_tick) return;
    if (!*round_map && h->frames && writer.step >= demo_record.info.steps) {
        finish(RP_FULL);
        return;
    }
    writer.step = demo_record.info.steps;
    /* Mission time is in milliseconds. Bound the gap on a clock reset. */
    if (h->frames)
        h->duration += SDL_min((uint32_t)(game_time - last_tick), 1000u);
    last_tick = game_time;
    p->w = w;
    p->h = height;
    p->vw = p->vh = 0;
    if (!world_ready) replay_capture_world();
    world_ready = 0;
    for (int i = 0; i < 768; i++) {
        int v = port_video.dac[i];
        p->palette[i] = port_video.dac_bits == 8 ? v : (v << 2) | (v >> 4);
    }
    /* Input recordings hold a single library thumbnail. The viewer draws the cockpit. */
    index_units(f);
    memset(f->pose+f->poses,0,(RP_POSES-f->poses)*sizeof *f->pose);
    write_frame(NULL);
}

/* The reader runs on the window thread. No decoded bytes go back into the game. */
static int read_header(SDL_IOStream *file, ReplayHeader *h)
{
    return SDL_ReadIO(file, h, sizeof *h) == sizeof *h && !memcmp(h->magic,"TNFRPL",6) &&
           ((h->magic[6]>='2' && h->magic[6]<='9') || (h->magic[6]>='A' && h->magic[6]<='C')) && !h->magic[7] &&
           h->frames && h->frames <= RP_MAX_FRAMES && h->duration <= h->frames * 1000 &&
           h->index > sizeof *h && h->index <= RP_LIMIT &&
           SDL_GetIOSize(file) == h->index + h->frames * sizeof(ReplayIndex);
}

int replay_header(const char *path, ReplayHeader *h)
{
    SDL_IOStream *file = SDL_IOFromFile(path, "rb");
    if (!file) return 0;
    int ok = read_header(file, h);
    SDL_CloseIO(file);
    return ok;
}

/* Temporary per-block audio. The pilot mix and the external camera mix
 * share sample timing, including seeks, slow motion and video export. */
#define SOUND_BUDGET (64u*1024*1024)
extern FILE *replay_temporary_cache(void);
typedef struct {
    uint8_t *ram;
    int64_t offset;
    unsigned size;
} AudioBlock;
typedef struct ReplayAudio {
    AudioBlock *blocks;
    unsigned resident;
    int64_t written;
    uint8_t *scratch;
    FILE *overflow;
    uint64_t frames;
    int external;
    ReplayEye eye;
} ReplayAudio;

void replay_listen(Replay *r, const ReplayEye *eye)
{
    if (!r->synth) return;
    r->synth->external=eye!=NULL;
    if (eye) r->synth->eye=*eye;
}

static void close_audio_cache(Replay *r)
{
    ReplayAudio *a=r->synth;
    if (!a) return;
    for (unsigned i=0; (uint64_t)i*RP_SOUND_BLOCK<a->frames; i++) SDL_free(a->blocks[i].ram);
    SDL_free(a->blocks);
    SDL_free(a->scratch);
    if (a->overflow) fclose(a->overflow);
    SDL_free(a);
    r->synth=NULL;
}

static int store_audio(Replay *r,const int16_t *pcm,unsigned frames,const uint8_t *voices,unsigned bytes)
{
    uint64_t total=sample_at(r->head.duration);
    if (r->head.magic[6]<'7' || !frames || frames>RP_SOUND_BLOCK || !total) return 0;
    if (!r->synth) r->synth=SDL_calloc(1,sizeof(ReplayAudio));
    ReplayAudio *a=r->synth;
    if (!a || a->frames>=total || a->frames%RP_SOUND_BLOCK ||
        frames!=SDL_min(RP_SOUND_BLOCK,total-a->frames)) return 0;
    if (!a->blocks) a->blocks=SDL_calloc((total+RP_SOUND_BLOCK-1)/RP_SOUND_BLOCK,sizeof(AudioBlock));
    if (!a->blocks) return 0;
    AudioBlock *b=&a->blocks[a->frames/RP_SOUND_BLOCK];
    b->size=4*frames+bytes;
    if (a->resident+b->size<=SOUND_BUDGET) {
        b->ram=SDL_malloc(b->size);
        if (!b->ram) return 0;
        memcpy(b->ram,pcm,4*frames);
        if (bytes) memcpy(b->ram+4*frames,voices,bytes);
        a->resident+=b->size;
    } else {
        if (!a->overflow) a->overflow=replay_temporary_cache();
        if (!a->overflow || fwrite(pcm,4,frames,a->overflow)!=frames ||
            (bytes && fwrite(voices,1,bytes,a->overflow)!=bytes)) return 0;
        b->offset=a->written;
        a->written+=b->size;
    }
    a->frames+=frames;
    return 1;
}

int replay_audio_append(Replay *r,const int16_t *pcm,unsigned frames)
{
    return store_audio(r,pcm,frames,NULL,0);
}

int replay_mix_append(Replay *r,const ReplayMix *mix,unsigned frames)
{
    if (mix->bytes>sizeof mix->voices) return 0;
    for (unsigned at=0;at<mix->bytes;) {
        ReplayVoice v;
        if (mix->bytes-at<sizeof v) return 0;
        memcpy(&v,mix->voices+at,sizeof v);
        at+=sizeof v+2*v.count;
        if (!v.count || at>mix->bytes || v.first+v.count>frames ||
            v.gain>16384 || v.left>16384 || v.right>16384) return 0;
    }
    return store_audio(r,mix->stereo,frames,mix->voices,mix->bytes);
}

static const uint8_t *read_audio(Replay *r,unsigned index)
{
    ReplayAudio *a=r->synth;
    AudioBlock *b=a->blocks+index;
    if (b->ram) return b->ram;
    if (r->sound_frame!=(int)index) {
        r->sound_frame=-1;
        if (!a->scratch) a->scratch=SDL_malloc(sizeof(ReplayMix));
        if (!a->scratch) return NULL;
#ifdef _WIN32
        if (_fseeki64(a->overflow,b->offset,SEEK_SET)) return NULL;
#else
        if (fseeko(a->overflow,b->offset,SEEK_SET)) return NULL;
#endif
        if (fread(a->scratch,1,b->size,a->overflow)!=b->size) return NULL;
        r->sound_frame=index;
    }
    return a->scratch;
}

/* World coordinates use 16.16 map units. Positive camera-right is +Y
 * at yaw zero, as in replay_camera_move. Keep the normal 31-unit range. */
static void place_voice(ReplayVoice *v,const ReplayEye *eye,float cs,float sn)
{
    float x=((float)v->x-eye->x)/65536.f, y=((float)v->y-eye->y)/65536.f;
    float z=((float)v->z-eye->z)/65536.f;
    float xy=x*x+y*y, d=SDL_sqrtf(xy+z*z);
    float side=(cs*y-sn*x)/SDL_sqrtf(xy+.01f);
    if (v->flip) side=-side;
    float level=v->gain*SDL_max(0.f,1.f-d/32.f)/(1.f+.21f*d);
    if (cs*x+sn*y<-.0001f) level*=.75f;
    v->left=(uint16_t)(level*(1.f-SDL_max(0.f,side)));
    v->right=(uint16_t)(level*(1.f+SDL_min(0.f,side)));
}

static void engine_audio(Replay *r, double pos, double rate, int16_t *out, int frames)
{
    ReplayAudio *a=r->synth;
    if (!a) return;
    float yaw=a->eye.yaw/10430.378f, cs=SDL_cosf(yaw), sn=SDL_sinf(yaw);
    while (frames>0 && pos<a->frames) {
        unsigned index=(uint64_t)pos/RP_SOUND_BLOCK;
        uint64_t base=(uint64_t)index*RP_SOUND_BLOCK;
        unsigned count=SDL_min(RP_SOUND_BLOCK,a->frames-base);
        const uint8_t *data=read_audio(r,index);
        if (!data) return;
        const int16_t *stereo=(const int16_t *)data;
        int32_t mix[2*4096];
        unsigned sample[4096];
        int n=0;
        while (n<frames && n<4096 && pos<base+count) {
            unsigned j=(uint64_t)pos-base;
            sample[n]=j;
            mix[2*n]=stereo[2*j];
            mix[2*n+1]=stereo[2*j+1];
            n++;
            pos+=rate;
        }
        for (unsigned at=4*count;at<a->blocks[index].size;) {
            ReplayVoice v;
            memcpy(&v,data+at,sizeof v);
            const int16_t *dry=(const int16_t *)(data+at+sizeof v);
            at+=sizeof v+2*v.count;
            unsigned end=v.first+v.count;
            if (v.first>sample[n-1] || end<=sample[0]) continue;
            if (a->external) place_voice(&v,&a->eye,cs,sn);
            if (!(v.left|v.right)) continue;
            int lo=0,hi=n;
            while (lo<hi) {
                int m=(lo+hi)/2;
                if (sample[m]<v.first) lo=m+1; else hi=m;
            }
            for (int i=lo;i<n && sample[i]<end;i++) {
                int s=dry[sample[i]-v.first];
                mix[2*i]+=(s*v.left)>>14;
                mix[2*i+1]+=(s*v.right)>>14;
            }
        }
        for (int i=0;i<2*n;i++) out[i]=(int16_t)SDL_clamp(mix[i],-32768,32767);
        out+=n*2;
        frames-=n;
    }
}

void replay_close(Replay *r)
{
    if (r->file) SDL_CloseIO(r->file);
    r->file = NULL;
    ZSTD_freeDCtx(r->decoder);
    r->decoder=NULL;
    close_audio_cache(r);
    r->sound_frame = -1;
    if (r->packets) {
        for (unsigned i=0; i<r->prepared; i++) SDL_free(r->packets[i]);
        SDL_free(r->packets);
    }
    r->packets = NULL;
    r->prepared = r->resident = 0;
    SDL_free(r->tape.events);
    SDL_free(r->tape.ticks);
    r->tape = (DemoTape){0};
    r->step = 0;
    r->driving = 0;
    memset(&r->cars,0,sizeof r->cars);
    SDL_free(r->index);
    r->index = NULL;
    r->current = -1;
}

int replay_load(Replay *r, const char *path)
{
    replay_close(r);
    r->file = SDL_IOFromFile(path, "rb");
    if (!r->file || !read_header(r->file, &r->head)) goto bad;
    int compact = r->head.magic[6]>='5';
    if (!compact && (SDL_ReadIO(r->file, r->terrain, sizeof r->terrain) != sizeof r->terrain ||
        SDL_crc32(0, r->terrain, sizeof r->terrain) != r->head.map_crc)) goto bad;
    int modern = r->head.magic[6] >= '3';
    r->map[0] = 0;
    if (modern && SDL_ReadIO(r->file,r->map,sizeof r->map) != sizeof r->map) goto bad;
    if (compact && SDL_crc32(0,r->map,sizeof r->map)!=r->head.map_crc) goto bad;
    r->map[sizeof r->map-1] = 0;
    r->data_end = r->head.index;
    if (r->head.magic[6]>='7' && !(r->decoder=ZSTD_createDCtx())) goto bad;
    if (compact && r->head.magic[6]!='C' &&
        (!load_tape(r) || SDL_strlcpy(r->path,path,sizeof r->path)>=sizeof r->path)) goto bad;
    int n = r->head.frames;
    size_t len = n * sizeof *r->index;
    r->index = SDL_malloc(len);
    if (!r->index || SDL_SeekIO(r->file, r->head.index, SDL_IO_SEEK_SET) < 0 ||
        SDL_ReadIO(r->file, r->index, len) != len ||
        r->index[0].offset != (compact ? sizeof(ReplayHeader) : DATA_START) + (modern ? sizeof r->map : 0) || r->index[0].ms || r->index[n-1].ms != r->head.duration)
        goto bad;
    for (int i = 0; i < n; i++) {
        ReplayIndex a = r->index[i];
        uint32_t end = i+1 == n ? r->data_end : r->index[i+1].offset;
        if (end <= a.offset || end - a.offset > PACKET_MAX || end - a.offset < (compact ? 4 : sizeof(ReplayPicture)) ||
            (i && (a.ms <= r->index[i-1].ms || a.ms-r->index[i-1].ms > 1000)))
            goto bad;
    }
    if (replay_seek(r, 0)) return 1;
bad:
    replay_close(r);
    return 0;
}

int replay_unpack(uint8_t *dst, int size, const uint8_t *decoded, size_t n)
{
    size_t at = 0;
    int pos = 0;
    while (at < n) {
        int code = decoded[at++], len = (code & 127) + 1;
        if (pos + len > size) return 0;
        if (!(code & 128)) {
            if (at + len > n) return 0;
            memcpy(dst+pos,decoded+at,len);
            at += len;
        }
        pos += len;
    }
    return pos == size;
}

/* Read and check the complete timeline before starting playback. Keep
 * compressed packets (including audio) together. The 32-bit build falls
 * back to indexed file reads for packets beyond the memory budget. */
int replay_preload(Replay *r)
{
    if (!r->file) return -1;
    if (!r->packets) {
        r->packets = SDL_calloc(r->head.frames,sizeof *r->packets);
        if (!r->packets) return -1;
        r->current = -1;
    }
    Uint64 until = SDL_GetTicksNS()+5000000;
    while (r->prepared < r->head.frames) {
        unsigned i = r->prepared;
        unsigned step = r->step;
        if (!replay_seek(r,i)) return -1;
        if (i && r->step && (r->driving ? r->step!=step : r->step<=step)) return -1;
        uint32_t end = i+1 == r->head.frames ? r->data_end : r->index[i+1].offset;
        uint32_t n = end - r->index[i].offset;
        if (r->resident+n <= 384u*1024*1024 && (r->packets[i]=SDL_malloc(n))) {
            memcpy(r->packets[i],r->decoder ? wire : decoded,n);
            r->resident += n;
        }
        r->prepared++;
        if (SDL_GetTicksNS()>=until) break;
    }
    if (r->prepared==r->head.frames) {
        port_log("Replay ready: %u packets verified, %.1f MB in memory\n",r->prepared,r->resident/1e6);
        return replay_seek(r,0) ? 100 : -1;
    }
    return r->prepared*100/r->head.frames;
}

static int bounded(const float *values,int count,float limit)
{
    for (int i=0;i<count;i++)
        if (!(values[i]>=-limit && values[i]<=limit)) return 0;
    return 1;
}

static int valid_drive(const DriveSample *s)
{
    if (s->braking>1 || !(s->time>=0 && s->time<=86400) ||
        !bounded(s->position,3,3100) || !bounded(s->eye,3,512) ||
        !bounded(s->front,3,1.01f) || !bounded(s->right,3,1.01f) || !bounded(s->up,3,1.01f) ||
        !bounded(s->spin,4,4) || !bounded(s->steer,4,1) || !bounded(s->travel,4,.35f) ||
        !bounded(s->contact,4,1000) || !bounded(&s->follow,1,7) ||
        !bounded(&s->yaw,1,7) || !bounded(&s->pitch,1,2)) return 0;
    for (int i=0;i<=RP_DRIVE_GRID;i++)
        if (!bounded(s->floor[i],RP_DRIVE_GRID+1,1000)) return 0;
    return 1;
}

int replay_seek(Replay *r, int frame)
{
    if (!r->file || frame < 0 || frame >= (int)r->head.frames) return 0;
    if (frame == r->current) return 1;
    int key = frame - frame % RP_GROUP;
    int first = r->current >= key && frame > r->current ? r->current + 1 : key;
    int on_disk = -1;
    r->current = -1;
    for (int i = first; i <= frame; i++) {
        ReplayFrame *f = &r->frame;
        ReplayPicture *p = &f->pic;
        uint32_t end = i+1 == (int)r->head.frames ? r->data_end : r->index[i+1].offset;
        size_t n = end - r->index[i].offset;
        uint8_t *packet=r->decoder ? wire : decoded;
        if (r->packets && r->packets[i]) {
            memcpy(packet,r->packets[i],n);
        } else {
            if (on_disk!=i && SDL_SeekIO(r->file,r->index[i].offset,SDL_IO_SEEK_SET)<0) return 0;
            if (SDL_ReadIO(r->file,packet,n)!=n || SDL_crc32(0,packet,n)!=r->index[i].crc) return 0;
            on_disk=i+1;
        }
        int match=r->head.magic[6]=='C';
        if (match && i) {
            size_t audio=4*(sample_at(r->index[i].ms)-sample_at(r->index[i-1].ms));
            if (n<=audio) return 0;
            n-=audio;
        }
        if (r->decoder) {
            n=ZSTD_decompressDCtx(r->decoder,decoded,sizeof decoded,packet,n);
            if (ZSTD_isError(n)) return 0;
        } else if (i && r->head.magic[6] >= '3') {
            size_t audio = 4*(sample_at(r->index[i].ms)-sample_at(r->index[i-1].ms));
            if (n < audio) return 0;
            n -= audio;
        }
        if (r->head.magic[6]>='5') {
            uint32_t picture = 0;
            if (match) {
                if (n<sizeof r->cars) return 0;
                n-=sizeof r->cars;
                memcpy(&r->cars,decoded+n,sizeof r->cars);
                for (int k=0;k<MATCH_CARS;k++) {
                    if (!match_car_valid(r->cars.cars+k) ||
                        (unsigned)r->cars.pilots[k]>=GAME_MAX_ENTITIES) return 0;
                }
                if (!match_seats_valid(r->cars.cars)) return 0;
                r->step=0;
            } else {
                if (n < sizeof r->step) return 0;
                n -= sizeof r->step;
                memcpy(&r->step,decoded+n,sizeof r->step);
            }
            r->driving = r->head.magic[6]=='B' && (r->step & DRIVE_FLAG);
            if (r->driving) {
                if (!i || n<sizeof r->drive) return 0;
                r->step &= ~DRIVE_FLAG;
                n-=sizeof r->drive;
                memcpy(&r->drive,decoded+n,sizeof r->drive);
                if (!valid_drive(&r->drive)) return 0;
            }
            if (!match && (!r->step || r->step>r->tape.info.steps)) return 0;
            if (match || !i) {
                if (n<4) return 0;
                n -= 4;
                memcpy(&picture,decoded+n,4);
                if (picture>RP_MAX_PIXELS || picture>n) return 0;
                n -= picture;
                memcpy(f->pixels,decoded+n,picture);
            }
            if (i==key) memset(f,0,STATE_SIZE);
            if (r->decoder && i!=key) index_units(f);
            int valid=r->head.magic[6]>='6' ? unpack_state(f,n) :
                        replay_unpack((uint8_t *)f,STATE_SIZE,decoded,n);
            if (r->decoder && (!valid || !dense_units(f))) return 0;
            if (!valid || !p->w || !p->h || p->w>640 || p->h>480 ||
                p->vw || p->vh || ((match || !i) && p->w*p->h!=picture) || p->count>RP_UNITS || f->poses>RP_POSES) return 0;
            continue;
        }
        if (n < sizeof *p) return 0;
        if (r->head.magic[6] >= '3') {
            if (n < sizeof *p + sizeof f->eye + sizeof f->poses) return 0;
            n -= sizeof f->eye;
            memcpy(&f->eye,decoded+n,sizeof f->eye);
            n -= sizeof f->poses;
            memcpy(&f->poses,decoded+n,sizeof f->poses);
            if (f->poses > RP_POSES || n < sizeof *p + f->poses*sizeof(ReplayPose)) return 0;
            n -= f->poses*sizeof(ReplayPose);
            memcpy(f->pose,decoded+n,f->poses*sizeof(ReplayPose));
        } else f->eye = (ReplayEye){0};
        memcpy(p, decoded, sizeof *p);
        size_t at = sizeof *p + p->count * sizeof(ReplayUnit);
        if (at >= n || p->count > RP_UNITS || !p->w || !p->h || p->w > 640 || p->h > 480 ||
            p->vw > 640 || p->vh > 480) return 0;
        memcpy(f->units, decoded + sizeof *p, at - sizeof *p);
        if (i == key) memset(f->pixels, 0, sizeof f->pixels);
        int size = p->w*p->h + p->vw*p->vh + (p->vw ? RP_CHASE_SIZE : 0);
        if (r->head.magic[6]>='4') size += sizeof f->effects;
        if (!replay_unpack(f->pixels,size,decoded+at,n-at)) return 0;
        if (r->head.magic[6]>='4')
            memcpy(&f->effects,f->pixels+size-sizeof f->effects,sizeof f->effects);
    }
    r->current = frame;
    return 1;
}

/* Versions 3-6 and C end each packet with PCM for the interval since the preceding frame.
 * Absolute sample positions make seeks independent of playback history. */
void replay_audio(Replay *r, double ms, double rate, int16_t *out, int frames)
{
    memset(out,0,frames*4);
    if (!r->file || r->head.magic[6] < '3' || rate <= 0 || ms < 0) return;
    double pos = ms * 44.1;
    if (r->head.magic[6]>='7' && r->head.magic[6]!='C') {
        engine_audio(r,pos,rate,out,frames);
        return;
    }
    int lo = 0, hi = r->head.frames;
    while (hi-lo > 1) {
        int mid = (hi+lo)/2;
        if (sample_at(r->index[mid].ms) <= pos) lo = mid;
        else hi = mid;
    }
    for (int i = 0; i < frames; i++, pos += rate) {
        while (hi < (int)r->head.frames && pos >= sample_at(r->index[hi].ms)) hi++;
        if (hi == (int)r->head.frames) return;
        uint64_t base = sample_at(r->index[hi-1].ms);
        if (r->sound_frame != hi) {
            uint32_t end = hi+1 == (int)r->head.frames ? r->data_end : r->index[hi+1].offset;
            size_t len = (sample_at(r->index[hi].ms)-base)*4;
            r->sound_frame = -1;
            size_t n = end-r->index[hi].offset;
            if (n<len) return;
            if (r->packets && r->packets[hi]) memcpy(r->sound,r->packets[hi]+n-len,len);
            else if (SDL_SeekIO(r->file,end-len,SDL_IO_SEEK_SET)<0 ||
                     SDL_ReadIO(r->file,r->sound,len)!=len) return;
            r->sound_frame = hi;
        }
        memcpy(out+2*i,r->sound+2*((uint64_t)pos-base),4);
    }
}
