/* Reuse live mission entities so their grid, brain, camera and skeleton
 * references survive across lives. The caller handles body placement. */
#include "g9_b.h"
#include "g7_b.h"
#include "pvp_respawn.h"
#include <string.h>

/* damage_27D818 initializes this range between the PBA list links and
 * skeleton. Its two pointers refer to this same slot and the player's
 * shared systems. Capture the actual equipped stats after loadout scaling. */
enum { SUIT_START = 6, SUIT_SIZE = offsetof(GamePBA, suit) - SUIT_START };
static struct {
    short entity;
    uchar data[SUIT_SIZE];
} suits[GAME_MAX_PBA];
static uchar player_systems[8 * 5];  /* proxies keep four systems inline */

static short suit_entity(short slot)
{
    if (slot <= 0 || slot >= GAME_MAX_PBA || !game_pba[slot].f09c) return 0;
    short id = game_pba[slot].f000 & 0x7fff;
    if (!id || id >= GAME_MAX_ENTITIES) return 0;
    GameEntity *e = &game_entities[id];
    return e->active && e->cls == 1 && e->slot == slot ? id : 0;
}

void pvp_save_suit(short slot)
{
    short id = suit_entity(slot);
    if (!id) return;
    suits[slot].entity = id;
    memcpy(suits[slot].data, PBA_REC(slot) + SUIT_START, SUIT_SIZE);
    if (id == game_player_entity)
        memcpy(player_systems, game_441369, sizeof player_systems);
}

static void stop_gun(short slot)
{
    uchar *p = PBA_REC(slot);
    long *channel = (long *)(p + 0x82);
    p[0xCF] &= ~2;
    if (*channel >= 0) snd_chan_stop(*channel);
    *channel = -1;
}

void pvp_knockout(short entity)
{
    if (entity <= 0 || entity >= GAME_MAX_ENTITIES) return;
    short slot = game_entities[entity].slot;
    if (suit_entity(slot) != entity) return;
    stop_gun(slot);
    if (targ_current && (entity == game_player_entity || entity == targ_current)) {
        short old = targ_current;
        helm_262D4C(0);  /* unregister the target's kill callback */
        if (targ_current) helm_262A88(old);  /* damaged targeting system */
    }
    sfx_28CB24(sfx_28C300(entity), entity);
}

void pvp_reset_suit(short slot)
{
    short id = suit_entity(slot);
    if (!id || suits[slot].entity != id) return;
    static_288040(id);  /* cancel any delayed native death */
    stop_gun(slot);
    memcpy(PBA_REC(slot) + SUIT_START, suits[slot].data, SUIT_SIZE);
    damage_27D158(id)->buf->id = 0;
    game_entities[id].f1d = game_entities[id].f1f = 0;
    if (id != game_player_entity) return;

    /* The damage display toggle shares a byte with the HUD subsystem. */
    int damage_display = game_441369[0x1E];
    memcpy(game_441369, player_systems, sizeof player_systems);
    damage_27E0B4();
    objdmg_radio_level = 0;
    game_441367 = 0;
    memset(game_441391, 0, sizeof game_441391);
    memset(&game_ctl_sum, 0, sizeof game_ctl_sum);
    fire_next_time = pba_targ_lost_time = 0;
    pba_edge_flags = 0;
    mis103_2C9130();
    reticle_reset();
    hud_441355 = hud_pitch_smooth = 0;
    hud_shake = hud_shake_max = 0;
    dmgdisp_27AA80();
    if (game_camera_38FB20) hud_26AF24();
    hud_26BA18();
    helm_262D4C(0);
    if (damage_display) hudview_26C848(0);
    pvp_reset_hud_damage();
}
