/* A squad suit is a per-mission instance. No changes to the shared class tables. */
#ifndef PORT_PBA_H
#define PORT_PBA_H
#include <stdint.h>

/* The first 74 bytes are the V8 replay record. V9 appends exact ratings.
 * Zero in an exact field selects the original percentage for that field. */
/* The original model number occupies the low nibble. Carry both optional
 * pairs in the spare bits of the V8 byte so old kits remain two by two. */
enum { PBA_MODEL_MASK = 15, PBA_REAR_LEGS = 16, PBA_LOWER_ARMS = 32 };
typedef struct {
    char name[64];
    uint8_t base, rig, weapon[4], equipment;
    uint8_t speed, armor, energy;
    uint16_t kph10, armor_points, energy10;
} PbaSpec;

/* Nominal outfitting speeds (RESPTERM 1451, entries 0x170..0x173).
 * Movement internals use a different scale for pilots and squadmates. */
static inline unsigned pba_base_kph(unsigned base)
{
    static const unsigned ratings[] = {60,50,40,40};
    return ratings[base];
}
static inline unsigned pba_kph10(const PbaSpec *p)
{
    return p->kph10 ? p->kph10 : pba_base_kph(p->base)*p->speed/10;
}

static inline unsigned pba_model(const PbaSpec *p) { return p->rig & PBA_MODEL_MASK; }
static inline unsigned pba_arms(const PbaSpec *p) { return p->rig & PBA_LOWER_ARMS ? 4 : 2; }
static inline unsigned pba_legs(const PbaSpec *p) { return p->rig & PBA_REAR_LEGS ? 4 : 2; }

static inline int pba_name_valid(const char *s)
{
    for (int i = 0; i < 64; i++) {
        unsigned char c = s[i];
        if (!c)
            return i > 0 && s[i-1] != ' ';
        if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') ||
              (c >= 'a' && c <= 'z') || c == '-' || c == '_' || (i && c == ' ')))
            return 0;
    }
    return 0;
}

/* A pilot loadout uses the squad record already saved with the mission.
 * Keep the replay layout and reserve a value outside the ASF table. */
enum { PBA_PILOT_LOADOUT = 255 };
static inline int pba_fixed_loadout(const PbaSpec *p)
{
    return p->name[0] && p->equipment != PBA_PILOT_LOADOUT;
}

static inline int pba_valid(const PbaSpec *p)
{
    if (!pba_name_valid(p->name) || p->base > 3 || pba_model(p) > 10 ||
        (p->rig & ~(PBA_MODEL_MASK | PBA_REAR_LEGS | PBA_LOWER_ARMS)) ||
        p->speed < 25 || p->speed > 200 || p->armor < 25 || p->armor > 250 ||
        p->energy < 25 || p->energy > 250 ||
        (p->kph10 && (p->kph10 < 10 || p->kph10 > 2000)) || p->armor_points > 32767)
        return 0;
    if (p->equipment == PBA_PILOT_LOADOUT)
        return !(p->weapon[0] | p->weapon[1] | p->weapon[2] | p->weapon[3]);
    if (p->equipment > 11 || !p->weapon[0]) return 0;
    for (int i = 0; i < 4; i++) {
        unsigned w = p->weapon[i];
        if (w > 17) return 0;
        /* Full-arm weapons occupy both slots on the same arm. */
        if ((w == 10 || (w >= 12 && w <= 14)) && ((i & 1) || p->weapon[i+1])) return 0;
    }
    return 1;
}

enum { PBA_MEMBERS = 4 };
typedef struct { PbaSpec member[PBA_MEMBERS]; } PbaLoadout;

static inline int pba_any(const PbaLoadout *kit)
{
    for (int i = 0; i < PBA_MEMBERS; i++)
        if (kit->member[i].name[0]) return 1;
    return 0;
}

static inline int pba_loadout_valid(const PbaLoadout *kit)
{
    for (int i = 0; i < PBA_MEMBERS; i++)
        if (kit->member[i].name[0] && !pba_valid(&kit->member[i])) return 0;
    return pba_any(kit);
}

extern PbaLoadout port_pba_next, port_pba_active;
/* KJT1 uses the same pelvis origin and hundredths of a shoulder span as KRG1. */
enum { PBA_JETS = 16 };
typedef struct {
    int count;
    int16_t offset[PBA_JETS][3];
} PbaJets;
int port_pba_decode_jets(PbaJets *out, const unsigned char *data, unsigned length);
const PbaJets *port_pba_jets(int entity);
/* Optional visual rig in PBA/pose.krg. Node zero is the native pelvis. */
enum { PBA_NODES = 63, PBA_KEYS = 64 };
typedef struct {
    int nodes, keys, period;
    unsigned char parent[PBA_NODES], art[PBA_NODES];
    unsigned duration[PBA_KEYS];
    int16_t offset[PBA_KEYS][PBA_NODES][3];
} PbaRig;
int port_pba_decode(PbaRig *out, const unsigned char *data, unsigned length);
const PbaRig *port_pba_rig(int member);
enum { PBA_BASE, PBA_IDLE, PBA_WALK, PBA_RUN, PBA_CROUCH, PBA_LOW,
       PBA_RISE, PBA_FALL, PBA_LAND, PBA_CLIPS };
const PbaRig *port_pba_clip(int member, int state);
int port_pba_clips_valid(void);
enum { PBA_EXTRAS = 8 };
typedef struct {
    const PbaRig *clip[1 + PBA_EXTRAS]; /* zero preserves the original, including native movement */
    unsigned count;
} PbaCycle;
typedef struct {
    unsigned start, last, index[PBA_CLIPS];
    int state;
} PbaPlayback;
const PbaRig *port_pba_motion(int member, int state, unsigned now, unsigned *local);
void port_pba_request_gesture(int slot);
const PbaRig *port_pba_gesture(unsigned now, unsigned *local);
void port_pba_reset_motion(void);

/* Visual reactions, selected per wearer. The same suit can be on multiple
 * squad members, each with their own event clock and variant order. */
enum { PBA_FIRE, PBA_FIRE1, PBA_FIRE2, PBA_FIRE3, PBA_FIRE4,
       PBA_HURT, PBA_EVENTS };
typedef struct {
    const PbaRig *rig;
    unsigned start, next[PBA_EVENTS];
    int event;
} PbaReaction;
const PbaRig *pba_reaction_at(const PbaReaction *r, unsigned now, unsigned *local);
int pba_react(PbaReaction *r, const PbaCycle *events, int event, unsigned now);
void port_pba_trigger(int entity, int event, unsigned now);
const PbaRig *port_pba_reaction(int member, unsigned now, unsigned *local);


/* A short state (landing, for example) may end before a full loop.
 * Advance on re-entry too. Each member has a separate cursor. */
static inline const PbaRig *pba_cycle(const PbaCycle *cycle, PbaPlayback *play,
                                     int state, unsigned now, unsigned *local)
{
    if (now < play->last) *play = (PbaPlayback){0};
    if (state != play->state) {
        if (play->state) play->index[play->state]++;
        play->state = state;
        play->start = now;
    }
    play->last = now;
    if (!cycle->count) return 0;
    unsigned count = cycle->count, total = 0, durations[1 + PBA_EXTRAS];
    for (unsigned i = 0; i < count; i++) {
        /* A procedural first turn has no duration of its own. */
        durations[i] = (cycle->clip[i] ? cycle->clip[i] : cycle->clip[1])->period;
        total += durations[i];
    }
    unsigned elapsed = (now - play->start) % total;
    unsigned index = play->index[state] % count;
    while (elapsed >= durations[index]) {
        elapsed -= durations[index];
        index = (index + 1) % count;
    }
    play->index[state] = index;
    play->start = now - elapsed;
    if (cycle->clip[index]) *local = elapsed;
    return cycle->clip[index];
}

/* BipedIdleTurn stores the gait after its native speed thresholds. The
 * 0x2CE fixed-point vertical velocity is signed, little endian. */
static inline int pba_motion_state(const unsigned char *bp)
{
    if (bp[4] == 2) return bp[0x2CE + 3] & 128 ? PBA_FALL : PBA_RISE;
    if (bp[0x2BF] == 2) return PBA_LOW;
    if (bp[0x2BF]) return PBA_CROUCH;
    if (bp[4] == 1) return PBA_LAND;
    return bp[0x2E6] == 2 ? PBA_RUN : bp[0x2E6] == 1 ? PBA_WALK : PBA_IDLE;
}
/* Studio requests a single deterministic series of world-space poses.
 * Each row contains the motion state, left step timestamp and 16 xyz joints. */
enum { PBA_SAMPLE_COUNT = 160, PBA_SAMPLE_FIELDS = 50, PBA_CRAB_FIELDS = 4*3*3 };
typedef struct {
    int model, size, action, height, width, length[6];
} PbaSampleRequest;
int port_sample_biped(const PbaSampleRequest *req, int out[][PBA_SAMPLE_FIELDS],
                      int crab[][PBA_CRAB_FIELDS]);
extern int port_pba_entity[PBA_MEMBERS];
void port_pba_scale(unsigned char *record, int member);
int port_pba_read(const char *name, PbaSpec *out);
int port_pba_folders(char out[][64], int max);
#endif
