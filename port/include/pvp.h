#ifndef KENTAVRA_PVP_H
#define KENTAVRA_PVP_H
#include "pvp_net.h"
extern int pvp_auto_menu;
const char *pvp_map(void);
char *pvp_terrain(void);

int pvp_player_kind(void);
extern int port_pvp, pvp_mode, pvp_mission, pvp_is_host;
int pvp_options(int host, const char *peer, const char *port, const char *mode, int mission);
int pvp_is_remote(short entity);
int pvp_label(short entity, char *name);
int pvp_block_damage(short victim, short attacker);
void pvp_killed(short killer);
void pvp_ride(int driver); /* game thread, -1 to leave or cancel */
void port_mission_boot(int step, int reload);
void pvp_loadout(void);
void pvp_frame(void);
int port_leave_main_menu(void);
void pvp_menu_start(const PvpRoom *roster);
void pvp_menu_poll(void);
int pvp_key(int scancode, int down);
const char *pvp_message(void);
int pvp_can_fire(void);
void pvp_fired(int slot, long x, long y, long z, long tx, long ty, long tz, short target);
void pvp_close(void);
#endif
