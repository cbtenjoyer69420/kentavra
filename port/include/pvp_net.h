#ifndef KENTAVRA_PVP_NET_H
#define KENTAVRA_PVP_NET_H
#include <stdint.h>
#include "match_cars.h"
#define PVP_MAX 16
#define PVP_NAME_BYTES 12

enum { PVP_DUEL=1, PVP_FFA, PVP_TEAM, PVP_COOP, PVP_FACTIONS, PVP_LAST_MODE=PVP_FACTIONS };

static inline int pvp_team_mode(unsigned mode)
{
    return mode==PVP_TEAM || mode==PVP_FACTIONS;
}

typedef struct {
    int32_t x,y,z,vx,vy,vz; /* EDMS 16.16 metres and metres per second */
    uint32_t heading,health,dead,ready,epoch;
    uint32_t armor; /* four native armor percentages, low byte first */
    uint32_t killer,score,aux; /* killer is one plus player ID, zero if unknown */
    uint32_t kit; /* loadout confirmed by the host at the first deployment */
} PvpState;

typedef struct {
    int32_t x,y,z,tx,ty,tz; /* absolute muzzle and aim in 16.16 map squares */
    uint32_t slot,locked,epoch,owner; /* locked is target ID + 1, zero for a free shot */
} PvpShot;

typedef struct {
    uint32_t me,mask,mode,mission,started,round;
    uint32_t map,allowed,outfit; /* arena, weapon mask, individual outfitting */
    uint32_t fixed; /* shared kit, or the Centauri kit in faction matches */
    uint32_t host_hog, fixed_hog; /* host faction and Hegemony kit, zero in other modes */
    PvpState players[PVP_MAX];
    char names[PVP_MAX][PVP_NAME_BYTES]; /* blank means the numbered pilot slot */
} PvpRoom;

/* Both the shell and the cockpit use the game's bitmap fonts. Spaces
 * are line breaks in a target label. */
static inline int pvp_name_char(int c)
{
    return (c>='a' && c<='z') || (c>='A' && c<='Z') || (c>='0' && c<='9') ||
           c=='-' || c=='_';
}

int pvp_valid_name(const char *name);
int pvp_set_name(const char *name); /* after opening a socket, before the first exchange */
const char *pvp_display_name(const PvpRoom *room, unsigned id);

/* Slot parity is stable across respawns and rematches, even on disconnect. */
static inline int pvp_is_hog(const PvpRoom *room, unsigned id)
{
    return room->mode==PVP_FACTIONS && ((id & 1u) ^ room->host_hog);
}

static inline const char *pvp_faction_name(const PvpRoom *room, unsigned id)
{
    return pvp_is_hog(room,id) ? "Hegemony" : "Centauri";
}

static inline int pvp_both_sides(unsigned mask)
{
    return (mask & 0x5555u) && (mask & 0xaaaau);
}

enum { PVP_LOST=-2, PVP_LEFT_GAME=-1, PVP_WAITING=0, PVP_CONNECTED };
unsigned pvp_pilot_allowed(const PvpRoom *room, unsigned id);
unsigned pvp_pilot_kit(const PvpRoom *room, unsigned id);
int pvp_address(const char *ip);
int pvp_open(const char *ip, int port, uint64_t now);
void pvp_configure(int mode, int mission, int capacity);
void pvp_rules(unsigned map, unsigned allowed, int outfit, unsigned fixed);
int pvp_faction_rules(unsigned map, unsigned allowed, int outfit, unsigned host_hog,
                      unsigned centauri, unsigned hog);
void pvp_start(unsigned round);
void pvp_score(int index, unsigned score);
int pvp_host_address(char ip[16]);
/* Call all functions from one thread. now is monotonic milliseconds. */
int pvp_exchange(const PvpState *local, PvpRoom *room, uint64_t now);
int pvp_send_shot(const PvpShot *shot);
int pvp_take_shot(PvpShot *shot);
void pvp_car_report(unsigned driver,int loss);
int pvp_car_feedback(void);
int pvp_car_request(int driver);
int pvp_car_pending(void);
unsigned pvp_car_eligible(void);
void pvp_cars(const MatchCar *local, const MatchMotion *drive, MatchCar cars[MATCH_CARS],
              MatchMotion motion[MATCH_CARS], uint64_t now);
void pvp_send_world(const void *data, int size);
int pvp_take_world(void *out, int cap);
void pvp_disconnect(void);
#endif
