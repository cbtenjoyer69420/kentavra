#ifndef KENTAVRA_PVP_RESPAWN_H
#define KENTAVRA_PVP_RESPAWN_H

/* Game thread only. Save the equipped PBA once after spawning. Restore
 * that same PBA slot before placing its physics body at the new spawn. */
void pvp_save_suit(short slot);
void pvp_reset_suit(short slot);
void pvp_knockout(short entity);
void pvp_reset_hud_damage(void);

#endif
