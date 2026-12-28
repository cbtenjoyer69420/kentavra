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
#include "mapedge.h"
#include "replays.h"

extern char port_user_dir[1024];
extern long game_359708;
extern char mission_file_name[];
extern uchar game_in_mission, game_paused;
static SDL_AtomicInt armed, status;
static const char magic[8] = "TNFRPL4";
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

static uint32_t tape_crc(const DemoTape *t)
{
    DemoInfo info = t->info;
    info.crc = 0;
    uint32_t crc = SDL_crc32(0,&info,sizeof info);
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
    if (r->data_end < sizeof(ReplayHeader) + sizeof r->map + d->bytes + bytes + sizeof *d) return 0;
    r->data_end -= d->bytes + bytes + sizeof *d;
    t->events = SDL_malloc(d->bytes);
    t->ticks = SDL_malloc(bytes);
    if (!t->events || !t->ticks || SDL_SeekIO(r->file,r->data_end,SDL_IO_SEEK_SET)<0 ||
        SDL_ReadIO(r->file,t->events,d->bytes)!=d->bytes || SDL_ReadIO(r->file,t->ticks,bytes)!=bytes ||
        memcmp(t->events,"\xf8\x04\xf9",3) || tape_crc(t)!=d->crc ||
        t->ticks[d->steps-1].end!=d->bytes) return 0;
    for (unsigned i=0; i<d->steps; i++)
        if (!demo_valid_tick(t,i)) return 0;
    return 1;
}

void replay_capture_eye(ReplayEye eye)
{
    writer.frame.eye = eye;
    writer.frame.poses = 0;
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
static uint8_t clean[RP_MAX_PIXELS + RP_CHASE_SIZE], previous[sizeof writer.frame.pixels];
static int cw, ch;
static uint32_t last_tick;
static char final_path[1152], temp_path[1160];

#define PACKET_MAX (sizeof(ReplayFrame) + sizeof(previous) + 16 + 44100 * 4)

static uint8_t encoded[PACKET_MAX], decoded[PACKET_MAX];

int replay_wanted(void) { return SDL_GetAtomicInt(&armed); }
int replay_status(void) { return SDL_GetAtomicInt(&status); }
void replay_arm(int on) { SDL_SetAtomicInt(&armed, on); }
void replay_folder(char *path, int len)
{
    snprintf(path, len, "%s/Replays", port_user_dir);
}

/* The Miles timer produces bursts of PCM. Leave a small lead in the FIFO
 * to absorb device callback jitter. The game thread masks that timer while
 * draining, and never holds it across disk I/O. */
#define FIFO 65536
#define AUDIO_LEAD 1764u  /* 40 ms at 44100 Hz */
static int16_t samples[FIFO][2];
static unsigned received, consumed;
static int mixing;

void replay_mix(const int16_t *in, int n)
{
    if (!mixing || game_paused || replay_menu_open() || port_options_open) return;
    for (int i = 0; i < n; i++)
        memcpy(samples[received++ % FIFO], in+2*i, 4);
}

static uint64_t sample_at(uint32_t ms) { return (uint64_t)ms * 441 / 10; }

static size_t drain(uint8_t *out, uint32_t start, uint32_t *end)
{
    unsigned n = (unsigned)(sample_at(*end)-sample_at(start));
    int was = port_irq_save();
    if (received-consumed > FIFO) consumed = received-FIFO;
    unsigned available = received-consumed;
    /* The first game step can include loading time before the mixer
     * started. Keep the callback reserve intact across that silence. */
    if (received == AUDIO_LEAD && !consumed) {
        port_irq_restore(was);
        memset(out, 0, 4*n);
        return 4*n;
    }
    /* A long game frame can outlast the entire device queue. The mixer
     * didn't produce samples for that stall. End this packet earlier
     * on the audio clock, retaining one device callback in reserve.
     * Always preserve frame order, even during an audio device outage. */
    if (available < n + AUDIO_LEAD/2 && *end - start > 1) {
        unsigned usable = available > AUDIO_LEAD/2 ? available - AUDIO_LEAD/2 : 0;
        unsigned span = usable * 10 / 441;
        *end = start + SDL_max(1u, span);
    }
    /* Steer smaller clock drift back toward the 40 ms reserve. */
    else if (available < n + AUDIO_LEAD*3/4 && *end - start > 1)
        --*end;
    else if (available > n + AUDIO_LEAD*3/2 && *end - start < 1000)
        ++*end;
    n = (unsigned)(sample_at(*end)-sample_at(start));
    unsigned take = SDL_min(available,n);
    for (unsigned i = 0; i < take; i++)
        memcpy(out+4*i, samples[consumed++ % FIFO], 4);
    port_irq_restore(was);
    memset(out+4*take,0,4*(n-take));
    return 4*n;
}

static int write_bytes(const void *data, size_t n)
{
    return SDL_WriteIO(writer.file, data, n) == n;
}

static void finish(int result)
{
    ReplayHeader *h = &writer.head;
    replay_arm(0);
    int was = port_irq_save();
    mixing = 0;
    port_irq_restore(was);
    replay_music_capture(0);
    if (writer.file) {
        if (result != RP_ERROR && h->frames && h->magic[6]>='5') {
            DemoTape *t = &demo_record;
            size_t bytes = t->info.steps*sizeof(DemoTick);
            t->info.crc = tape_crc(t);
            h->index += t->info.bytes + bytes + sizeof t->info;
            if (h->index > RP_LIMIT || !write_bytes(t->events,t->info.bytes) ||
                !write_bytes(t->ticks,bytes) || !write_bytes(&t->info,sizeof t->info))
                result = RP_ERROR;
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
    if (result == RP_ERROR)
        port_log("Replay write failed: %s\n", SDL_GetError());
    SDL_SetAtomicInt(&status, result);
}

void replay_capture_finish(void)
{
    cw = ch = 0;
    if (writer.file)
        finish(RP_SAVED);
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
    *h = (ReplayHeader){ .mission = game_359708, .index = DATA_START + sizeof writer.map };
    memcpy(h->magic, magic, sizeof magic);
    if (demo_record.info.steps) h->magic[6] = '6';
    memset(writer.map,0,sizeof writer.map);
    SDL_strlcpy(writer.map, mission_file_name, sizeof writer.map);
    if (h->magic[6]>='5') {
        h->index = sizeof *h + sizeof writer.map;
        h->map_crc = SDL_crc32(0,writer.map,sizeof writer.map);
    } else {
        port_pf_sync();
        for (int y = 0; y < RP_SIDE; y++)
            for (int x = 0; x < RP_SIDE; x++) {
                const uint8_t *c = PF_CELL(x,y);
                writer.terrain[y][x] = (int16_t)(c[1] | c[2] << 8) >> 4;
            }
        h->map_crc = SDL_crc32(0, writer.terrain, sizeof writer.terrain);
    }
    replay_music_capture(1);
    int was = port_irq_save();
    consumed = 0;
    received = AUDIO_LEAD;
    memset(samples,0,received*4);
    mixing = 1;
    port_irq_restore(was);
    SDL_SetAtomicInt(&status, RP_RECORDING);
    return write_bytes(h, sizeof *h) &&
           (h->magic[6]>='5' || write_bytes(writer.terrain, sizeof writer.terrain)) &&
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

static size_t pack(const uint8_t *p, int n, int key)
{
    if (key) memset(previous, 0, sizeof previous);
    return replay_pack(encoded,previous,p,n);
}

/* V6 corrections. Keep the original input history, stereo mix, precision
 * and random-access groups. Predict the two large, fast-changing pools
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

void replay_capture_view(const uint8_t *src, int w, int h, int pitch, const uint8_t *chase)
{
    if (!replay_wanted() || !src || w <= 0 || h <= 0 || w > 640 || h > 480 || pitch < w)
        return;
    cw = w;
    ch = h;
    for (int y = 0; y < h; y++)
        memcpy(clean + y*w, src + y*pitch, w);
    memcpy(clean + w*h, chase, RP_CHASE_SIZE);
}

static int world_ready;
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

void replay_capture_frame(void)
{
    ReplayFrame *f = &writer.frame;
    ReplayPicture *p = &f->pic;
    ReplayHeader *h = &writer.head;
    int w = port_video.w, height = port_video.h, pitch = port_video.pitch;
    uint32_t base = port_video.start;
    int vw = cw, vh = ch;
    cw = ch = 0;
    if (!game_in_mission || !replay_wanted()) {
        world_ready = 0;
        replay_capture_finish();
        return;
    }
    if (game_paused || !game_player_entity || w <= 0 || height <= 0 || w > 640 || height > 480 ||
        pitch < w || base + (uint64_t)pitch * (height-1) + w > PORT_VRAM_KB * 1024u)
        return;
    if (!writer.file && ((!vw || !vh) && (!world_ready || !demo_record.info.steps))) return;   /* first rendered frame, after loading */
    if (!writer.file && !begin()) {
        finish(RP_ERROR);
        return;
    }
    if (h->frames && game_time == last_tick) return;
    int compact = h->magic[6]>='5';
    if (compact) vw = vh = 0;
    if (compact && h->frames && writer.step >= demo_record.info.steps) {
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
    p->vw = vw;
    p->vh = vh;
    if (!world_ready) replay_capture_world();
    world_ready = 0;
    for (int i = 0; i < 768; i++) {
        int v = port_video.dac[i];
        p->palette[i] = port_video.dac_bits == 8 ? v : (v << 2) | (v >> 4);
    }
    /* Input recordings hold a single library thumbnail. The viewer draws the cockpit. */
    int picture = compact && h->frames ? 0 : w*height;
    if (picture)
        for (int y = 0; y < height; y++)
            memcpy(f->pixels + y*w, port_video.vram + base + y*pitch, w);
    size_t prefix = 0, bytes;
    if (compact) {
        /* Delta-code corrections as one stable layout. This also collapses
         * static objects and palettes, even when the camera is moving. */
        memset(f->units+p->count,0,(RP_UNITS-p->count)*sizeof *f->units);
        memset(f->pose+f->poses,0,(RP_POSES-f->poses)*sizeof *f->pose);
        bytes = pack_state(f,h->frames % RP_GROUP == 0);
        if (picture) {
            memcpy(encoded+bytes,f->pixels,picture);
            bytes += picture;
            memcpy(encoded+bytes,&picture,4);
            bytes += 4;
        }
        memcpy(encoded+bytes,&writer.step,sizeof writer.step);
        bytes += sizeof writer.step;
    } else {
        int view_bytes = vw*vh + (vw ? RP_CHASE_SIZE : 0);
        memcpy(f->pixels + picture, clean, view_bytes);
        prefix = sizeof *p + p->count * sizeof(ReplayUnit);
        memcpy(f->pixels+picture+view_bytes,&f->effects,sizeof f->effects);
        bytes = pack(f->pixels, picture + view_bytes + sizeof f->effects, h->frames % RP_GROUP == 0);
        size_t poses = f->poses*sizeof(ReplayPose);
        memcpy(encoded+bytes,f->pose,poses);
        bytes += poses;
        memcpy(encoded+bytes,&f->poses,sizeof f->poses);
        bytes += sizeof f->poses;
        memcpy(encoded+bytes,&f->eye,sizeof f->eye);
        bytes += sizeof f->eye;
    }
    if (h->frames) bytes += drain(encoded+bytes,offsets[h->frames-1].ms,&h->duration);
    uint32_t crc = SDL_crc32(SDL_crc32(0, f, prefix), encoded, bytes);
    offsets[h->frames++] = (ReplayIndex){h->duration, h->index, crc};
    if (!write_bytes(f, prefix) || !write_bytes(encoded, bytes)) {
        finish(RP_ERROR);
        return;
    }
    h->index += prefix + bytes;
    size_t reserve = compact ? demo_record.info.bytes + demo_record.info.steps*sizeof(DemoTick) + sizeof(DemoInfo) : 0;
    if (h->frames == RP_MAX_FRAMES || h->index + reserve + PACKET_MAX + sizeof offsets > RP_LIMIT)
        finish(RP_FULL);
}

/* The reader runs on the window thread. No decoded bytes go back into the game. */
static int read_header(SDL_IOStream *file, ReplayHeader *h)
{
    return SDL_ReadIO(file, h, sizeof *h) == sizeof *h && (!memcmp(h->magic,"TNFRPL6",8) || !memcmp(h->magic,"TNFRPL5",8) || !memcmp(h->magic, magic, sizeof magic) || !memcmp(h->magic, "TNFRPL3", 8) || !memcmp(h->magic, "TNFRPL2", 8)) &&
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

void replay_close(Replay *r)
{
    if (r->file) SDL_CloseIO(r->file);
    r->file = NULL;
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
    if (r->head.magic[6]>='5' && (!load_tape(r) || SDL_strlcpy(r->path,path,sizeof r->path)>=sizeof r->path)) goto bad;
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
        if (!replay_seek(r,i) || (i && r->step && r->step<=step)) return -1;
        uint32_t end = i+1 == r->head.frames ? r->data_end : r->index[i+1].offset;
        uint32_t n = end - r->index[i].offset;
        if (r->resident+n <= 384u*1024*1024 && (r->packets[i]=SDL_malloc(n))) {
            memcpy(r->packets[i],decoded,n);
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
        if (r->packets && r->packets[i]) {
            memcpy(decoded,r->packets[i],n);
        } else {
            if (on_disk!=i && SDL_SeekIO(r->file,r->index[i].offset,SDL_IO_SEEK_SET)<0) return 0;
            if (SDL_ReadIO(r->file,decoded,n)!=n || SDL_crc32(0,decoded,n)!=r->index[i].crc) return 0;
            on_disk=i+1;
        }
        if (i && r->head.magic[6] >= '3') {
            size_t audio = 4*(sample_at(r->index[i].ms)-sample_at(r->index[i-1].ms));
            if (n < audio) return 0;
            n -= audio;
        }
        if (r->head.magic[6]>='5') {
            uint32_t picture = 0;
            if (n < sizeof r->step) return 0;
            n -= sizeof r->step;
            memcpy(&r->step,decoded+n,sizeof r->step);
            if (!r->step || r->step>r->tape.info.steps) return 0;
            if (!i) {
                if (n<4) return 0;
                n -= 4;
                memcpy(&picture,decoded+n,4);
                if (picture>RP_MAX_PIXELS || picture>n) return 0;
                n -= picture;
                memcpy(f->pixels,decoded+n,picture);
            }
            if (i==key) memset(f,0,STATE_SIZE);
            int valid=r->head.magic[6]=='6' ? unpack_state(f,n) :
                        replay_unpack((uint8_t *)f,STATE_SIZE,decoded,n);
            if (!valid || !p->w || !p->h || p->w>640 || p->h>480 ||
                p->vw || p->vh || (!i && p->w*p->h!=picture) || p->count>RP_UNITS || f->poses>RP_POSES) return 0;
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

/* Each packet ends with PCM for the interval since the preceding frame.
 * Absolute sample positions make seeks independent of playback history. */
void replay_audio(Replay *r, double ms, double rate, int16_t *out, int frames)
{
    memset(out,0,frames*4);
    if (!r->file || r->head.magic[6] < '3' || rate <= 0 || ms < 0) return;
    double pos = ms * 44.1;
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
