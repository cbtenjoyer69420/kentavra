#ifndef KENTAVRA_ADDITIONS_H
#define KENTAVRA_ADDITIONS_H
/* Extra choices are mission-local. No extended indices enter DOS save records. */
enum { ADD_LIMIT = 8 };
typedef struct {
    char names[7][64];
    unsigned char values[10];
    unsigned char *frame[6];
    int voice, number;
} ExtraPilot;
enum { ROUND_LIMIT = 32, ART_W = 160, ART_H = 96 };
enum { ROUND_RAY, ROUND_BOLT, ROUND_ORBIT, ROUND_PULSE };
enum { ROUND_SIDE = 32, ROUND_PIXELS = ROUND_SIDE * ROUND_SIDE };
typedef struct {
    unsigned radius_mm, fuse, turn, boost, trail, size, duration, interval;
    unsigned attenuate, sound, flight, impact;
    unsigned char art[16 * ROUND_PIXELS];
} RoundStyle;
typedef struct {
    char name[32];
    unsigned mode, effect, power, speed, gravity, radius, wait, color, width, falloff, filter, impulse;
    const RoundStyle *style;
} ModRound;
extern ModRound mod_rounds[ROUND_LIMIT];

typedef struct {
    char name[32];
    unsigned char type;
    unsigned short damage, range, delay;
    unsigned char recoil, impact;
    ModRound *round;
    unsigned count, spread, meters, cost, sound, held, left, top, width, mx, my;
    unsigned pull, lift, attack, recovery, bob, cycle;
    void *pose, *mount;
    unsigned char art[ART_W * ART_H];
    unsigned min_delay; /* optional sustained-fire interval in milliseconds */
} ExtraWeapon;
ExtraWeapon *mod_suit_weapon(const char *name, int slot, int type);
ExtraWeapon *mod_player_weapon(const unsigned char *record);
int arsenal_has_poses(void);
const void *arsenal_pose(int member,unsigned *clock);
int mod_squad_member(int ent);
int arsenal_ready(const ExtraWeapon *w, unsigned char *record, void *store);
int arsenal_fire(const ExtraWeapon *w, unsigned char *record, void *store, int owner,
                 long x, long y, long z, long tx, long ty, long tz, int target, int real);
void arsenal_pointer(void *view,void *cam,int sx,int sy,long *x,long *y,long *z);
void arsenal_track(void *view, void *cam, int sx, int sy);
int arsenal_aim(int member, double *heading, double *pitch);
void arsenal_tick(unsigned long dt);
void arsenal_reset(void);
void arsenal_draw(void *view, unsigned char *bits, int stride, int width, int height,
                  unsigned int *tc, const unsigned char *rows);

typedef struct {
    int x, y;
    char label[32];
} MenuButton;
enum { MENU_BUTTON_COUNT = 5 };
extern MenuButton mod_buttons[MENU_BUTTON_COUNT];
typedef struct {
    unsigned mode, map, mission, outfit, host_hog, allowed;
} ModMatch;
extern ModMatch mod_match;
extern ExtraPilot extra_pilots[ADD_LIMIT];
extern ExtraWeapon extra_weapons[ADD_LIMIT];
extern int mod_voice_bank;
extern int extra_pilot_count, extra_weapon_count;
extern ExtraPilot *chosen_pilot[4];
extern ExtraWeapon *chosen_weapon[4][4];
int mod_additions_load(void);
void mod_additions_reset(void);
void *mod_reference(unsigned ref, void *original);
#endif
