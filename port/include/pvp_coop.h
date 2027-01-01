#ifndef KENTAVRA_PVP_COOP_H
#define KENTAVRA_PVP_COOP_H
#include "pvp_net.h"

/* Mission 36 assigns the Dentonium module to the mission leader. */
static inline int pvp_dentonium(const PvpRoom *room, unsigned id)
{
    return room->mode==PVP_COOP && room->mission==36 && id==0;
}

int pvp_coop_valid(int mission);
void pvp_coop_start(void);
void pvp_coop_frame(uint64_t now, const PvpRoom *room, const short *actors);
unsigned pvp_coop_input(unsigned previous, int press, int target);
const char *pvp_coop_prompt(void);
int pvp_coop_result(void); /* 0 running, 1 won, 2 lost */
int pvp_coop_block_damage(short victim, short attacker);
void pvp_coop_end(void);
int pvp_coop_teardown(void);
#endif
