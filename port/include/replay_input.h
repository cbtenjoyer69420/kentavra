/* A contiguous v4 TN.REC event stream, accompanied by an index of the
 * additional simulation inputs that the DOS game did not have. */
#ifndef PORT_REPLAY_INPUT_H
#define PORT_REPLAY_INPUT_H
#include <stdint.h>
#include "pba.h"
enum { DEMO_FAST = 1, DEMO_SMOOTH = 2, DEMO_ADVANCED = 4, DEMO_TARGET_CAM = 8, DEMO_RUN = 16,
       DEMO_AI_BEST_WEAPON = 32, DEMO_CT_NAV = 64, DEMO_CAR_SPAWN = 128 };
/* look_mode bits 0..1 are the camera, 2..3 are car aim assist. */
enum { DEMO_REAP_RAYS = 16 };
extern int port_reap_rays;
enum { DEMO_BOOST=256, DEMO_FIRE=512, DEMO_RAM=1024, DEMO_DRIVE_V2=2048, DEMO_TREES=4096,
       DEMO_LOCK=8192, DEMO_REMOVE=16384,
       DEMO_AIM_OFF=32768, DEMO_AIM_SMALL=65536, DEMO_AIM_CLASSIC=98304, DEMO_AIM_MASK=98304 };
#define DEMO_HEADER (3+0xb4)
#define DEMO_LIMIT (64u*1024*1024)
typedef struct {
    uint32_t end, ticks, ticks2, rng, radio;
    uint32_t seeds[12];
    int32_t turn, look, muzzle[3], aim[3];
    uint32_t mount; /* bits 0..1 muzzle/aim, 2..7 car controls, 8..31 mount */
    uint8_t head, look_mode, settings, paused;  /* head bit 0 look, 1..7 car inputs and physics */
} DemoTick;

static inline void demo_store_drive(DemoTick *t,unsigned controls)
{
    /* look_mode bits 2..3 record the driving assist. Zero identifies
     * recordings from before the car used the suit's auto-aim option. */
    t->look_mode|=(controls&DEMO_AIM_MASK)>>13;
    t->mount|=(controls&63)<<2;
    t->settings|=controls&DEMO_CAR_SPAWN;
    t->head|=(controls&(DEMO_BOOST|DEMO_FIRE|DEMO_RAM|DEMO_DRIVE_V2|DEMO_TREES|DEMO_LOCK|DEMO_REMOVE))>>7;
}

static inline unsigned demo_load_drive(const DemoTick *t)
{
    return ((t->look_mode&12)<<13) | ((t->mount>>2)&63) | (t->settings&DEMO_CAR_SPAWN) | ((t->head&254)<<7);
}
typedef struct {
    uint32_t bytes, steps, crc;
    uint8_t members, squad[4][8], custom, regions, side;
    uint8_t difficulty, weather, flags, map;
    uint8_t slots[20], grid[25], names[33];
    int16_t spawn;
    uint32_t mission;
} DemoInfo;
typedef struct {
    DemoInfo info;
    PbaLoadout pba;
    uint8_t *events;
    DemoTick *ticks;
    /* V10 ('A') uses folder names only. The order matches replay_pack_kind. */
    char packs[5][64];
} DemoTape;

extern DemoTape demo_record;
extern int demo_writing, demo_reading;
void demo_setup(void);
short demo_spawn_seed(short seed);
void demo_begin_tick(void);
void demo_end_tick(void);
int demo_write(const void *p, unsigned n);
int demo_read(void *p, unsigned n);
unsigned demo_drive(unsigned controls);
int demo_weapon(int aim, long mount, long *x, long *y, long *z);
int demo_look(int *turn, int *look, int head);
int demo_valid_tick(const DemoTape *t, unsigned i);
unsigned demo_position(void);
#endif
