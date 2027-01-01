/* Included by pvp_coop.c. Use the campaign targets and completion effects
 * from cmd_25FD80, mfd_270930 and mfd_27065C without sending AI orders. */
#include "g6_b.h"

static int coop_shock_pending;
static int coop_shock_applied;

static void coop_electronics_reset(void)
{
    coop_shock_pending = coop_shock_applied = 0;
}

/* A mission 32 overload hits the pilot who operated the telescope.
 * Only that pilot's machine owns the eight live suit systems. */
static void coop_electronics_shock(void)
{
    if (pvp_mode != PVP_COOP || pvp_mission != 32 || coop_shock_applied ||
        !pvp_can_fire() || game_player_slot <= 0 || game_player_slot >= GAME_MAX_PBA)
        return;
    uchar *sys = (uchar *)game_pba[game_player_slot].f09c;
    if (!sys || !*(ushort *)(sys + 3)) return;
    coop_shock_applied = 1;
    for (int i = 0; i < 4; i++) {
        ushort *hp = (ushort *)(sys + 5*i + 3);
        *hp = (ushort)(*hp * RndRange(&rnd_stream_35B48C, 10, 20) / 100);
        /* Lethal damage must pass through the normal knockout hook. */
        if (!i && !*hp) *hp = 1;
    }
    /* The station may already have been replaced on this machine. Use
     * environmental damage instead of passing an entity ID over the wire. */
    static_287168(game_player_entity, 0, 3, 1, 0x320);
}

static int coop_serviceable_brain(const GameEntity *e)
{
    if (!e->f21 || e->f21 >= GAME_MAX_BRAINS) return 0;
    const GameBrain *b = &game_brains[e->f21];
    return b->active && b->f006 && b->f006 < GAME_MAX_SQUADS &&
           game_squads[b->f006].active;
}

/* The scout aircraft and both telescope types have zero core HP in
 * RESSIM. Their active mission objects are the targets, even at zero. */
static int coop_electronics_candidate(short id, int repair)
{
    const GameEntity *e = &game_entities[id];
    if (!e->active || (e->cls != 1 && e->cls != 3 && e->cls != 4) ||
        e->slot <= 0 || e->slot >= game_pools[e->cls].count)
        return 0;
    if (e->cls == 1) {
        return pvp_mission == 5 && e->type == 13 && e->f23 == 1 &&
               !(game_3599E8 & (repair ? 3 : 5)) && coop_serviceable_brain(e) &&
               game_pba[e->slot].f09c && objdmg_get_hp(id);
    }
    if (repair || simtype_27B4D8(id)) return 0;
    if (e->cls == 3)
        return pvp_mission == 30 && e->type == 10 && !game_35B19C;
    if (e->type == 0x45 || e->type == 0x46) {
        /* instsim_288E40 allocates a new friendly turret squad. */
        return coop_serviceable_brain(e) && game_brains[e->f21].f005 == 2 &&
               objdmg_get_hp(id) && game_squads[0].next &&
               game_squads[0].next < GAME_MAX_SQUADS;
    }
    switch (pvp_mission) {
    case 21: return e->type == 0x23 && !(inst_siren_flags & 2);
    case 24: return e->type == 0x23 && !game_35B1A4;
    case 25: return e->type == 0x23 && !game_35B1A8;
    case 32: return e->type == 0x34 && !game_35B1AC;
    case 33: return e->type == 0x37 && !game_35B1B0;
    default: return 0;
    }
}

/* Recheck distance on commit. Mission coordinates are 16.16 map squares,
 * six metres per square, and the native command uses horizontal range. */
static short coop_service_target(short actor, int repair)
{
    if (!pvp_is_host || pvp_mode != PVP_COOP || actor <= 0 || actor >= GAME_MAX_ENTITIES)
        return 0;
    const GameEntity *me = &game_entities[actor];
    if (!me->active || me->cls != 1 || (actor != game_player_entity && !pvp_is_remote(actor)))
        return 0;
    const int64_t reach = 8 << 16;
    int64_t best = reach * reach + 1;
    short target = 0;
    for (short id = 1; id < GAME_MAX_ENTITIES; id++) {
        const GameEntity *e = &game_entities[id];
        if (!e->active || id == actor) continue;
        int64_t dx = (int64_t)e->x - me->x, dy = (int64_t)e->y - me->y;
        if (dx < -reach || dx > reach || dy < -reach || dy > reach) continue;
        int64_t d = dx*dx + dy*dy;
        if (d < best && coop_electronics_candidate(id, repair)) {
            target = id;
            best = d;
        }
    }
    return target;
}

/* Either specialist can go first. Release the disabled soldier in the
 * existing mission squad without recruiting an AI specialist or expanding
 * the human pilot's single-entry speaker table. */
static void coop_rescue_step(short target, int repair)
{
    hud_389BDC = target;
    game_3599E8 |= repair ? (8 | 2) : 4;
    if ((game_3599E8 & 6) == 6) {
        game_squads[game_brains[game_entities[target].f21].f006].f002 = 0;
        game_3599E8 |= 1;
    }
    port_log("Co-op: mission 5 %s on PBA %d, flags %u\n",
             repair ? "repair" : "electronics", target, (unsigned)game_3599E8);
}

static const char *coop_repair_objective(short actor, int commit)
{
    if (pvp_mission != 5) return "No mission suit to repair";
    short target = coop_service_target(actor, 1);
    if (!target) return "No disabled suit within 48 m";
    if (commit) coop_rescue_step(target, 1);
    return NULL;
}

static const char *coop_electronics_action(short actor, int pilot, int commit)
{
    short target = coop_service_target(actor, 0);
    if (!target) return "No electronics target within 48 m";
    /* The native overload creates a damaged telescope before the intact
     * one is removed. Its allocation routine assumes both pools have room. */
    if (pvp_mission == 32 && game_entities[target].type == 0x34 &&
        (!game_entities[0].f07 || !((GamePoolRec *)game_pools[4].base)->next))
        return "No room for damaged telescope";
    if (!commit) return NULL;

    GameEntity *e = &game_entities[target];
    port_log("Co-op: P%d electronics on %d (class %u type %u) mission %d\n",
             pilot+1, target, (unsigned)e->cls, (unsigned)e->type, pvp_mission);
    simtype_27B4AC(target);
    if (e->cls == 4 && (e->type == 0x45 || e->type == 0x46)) {
        instsim_288E40(target);
        return NULL;
    }
    switch (pvp_mission) {
    case 5:  coop_rescue_step(target, 0); break;
    case 21: inst_siren_flags |= 2; break;
    case 24: game_35B1A4 = 1; break;
    case 25: game_35B1A8 = 1; break;
    case 30: game_35B19C = 1; break;
    case 32:
        game_35B1AC = 1;
        instsim_288554(target, 1);
        coop_shock_pending = 1;
        break;
    case 33:
        flash_28E630();
        game_35B1B0 = 1;
        break;
    }
    return NULL;
}
