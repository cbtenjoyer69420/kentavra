/* Human co-op demolitions. Use the host's native ten-charge channel for
 * the team. The mission script still decides when its goals are met. */
#include "g6_a.h"
#include <SDL3/SDL_timer.h>

extern int port_killobj_marked(long obj);

typedef struct {
    uint64_t due;
    short actor, target;
    uchar type, tag;
} CoopFuse;
static CoopFuse coop_fuses[10];

static void coop_demo_reset(void)
{
    /* MissionSetup already resets the native marker and script tables. */
    memset(coop_fuses, 0, sizeof coop_fuses);
}

/* cmd_25FFC8's objective list, narrowed to the installation types and
 * group tags in each mission. Several scripted structures have zero HP. */
static int coop_demo_target(const GameEntity *e)
{
    unsigned type = e->type, tag = e->f23;
    if (pvp_mission == 30)
        return e->cls == 3 && type == 0x0A && tag == 1;
    if (e->cls != 4) return 0;
    switch (pvp_mission) {
    case 21: return (tag == 1 && type == 0x31) || (tag == 2 && type == 0x23);
    case 23: return tag == 3 && type == 0x3A;
    case 24: return (tag == 1 && type == 0x48) || (tag == 2 && type == 0x23);
    case 25: return (tag == 1 && type == 0x2B) || (tag == 2 && type == 0x23) ||
                    ((tag == 3 || tag == 4) && type == 0x28);
    case 27: return tag >= 1 && tag <= 4 && type == 0x2A;
    case 31: return tag == 1 && type == 0x2C;
    case 34: return tag == 1 && type == 0x35;
    default: return 0;
    }
}

static const char *coop_demo_action(short actor, int pilot, int commit)
{
    if ((unsigned)pilot >= PVP_MAX || actor <= 0 || actor >= GAME_MAX_ENTITIES ||
        !game_entities[actor].active || game_entities[actor].cls != 1)
        return "Pilot unavailable";
    if (commit && !pvp_is_host) return "Waiting for host";
    if (pvp_mission == 30 && aircraft_2862B0()) return "Aircraft already launched";
    if (pvp_mission == 31 && mfd_270F0C()) return "Fuel dome already armed";

    /* Like the native squad's range test, use horizontal map coordinates.
     * One 16.16 map square represents six metres. */
    const int64_t range = 8 * 65536;
    int64_t nearest = range * range;
    short target = 0;
    for (short id = 1; id < GAME_MAX_ENTITIES; id++) {
        GameEntity *e = &game_entities[id];
        if (!e->active || !coop_demo_target(e) || port_killobj_marked(id)) continue;
        if (pvp_mission == 30) {
            if (id != game_35B60C) continue;
        } else if (simtype_27B398(id) || simtype_27B420(id)) continue;
        int64_t dx = (int64_t)e->x - game_entities[actor].x;
        int64_t dy = (int64_t)e->y - game_entities[actor].y;
        if (dx < -range || dx > range || dy < -range || dy > range) continue;
        int64_t dist = dx*dx + dy*dy;
        if (dist <= nearest) {
            target = id;
            nearest = dist;
        }
    }
    if (!target) return pvp_mission == 30 ? "Move within 48 m of the aircraft" :
                                         "No unarmed objective within 48 m";
    if (pvp_mission == 30) {
        if (!game_35B19C) return "Electronics must ready aircraft first";
        if (commit) {
            /* mfd_27065C command 9 normally removes the AI pilot. Keep the
             * human's PBA and start the same scripted return flight. */
            drawobj_35B1A0 = 1;
            air_mission_flags[4] |= 1;
            port_log("Co-op: P%d launched aircraft %d\n",pilot+1,target);
        }
        return NULL;
    }

    GameEntity *e = &game_entities[target];
    int dome = pvp_mission == 31;
    int count = dome ? 1 : cmd_39238A[e->type];
    /* simtype_27AE24 takes the first free marker and the count-1 entries
     * immediately after it. Check the entire run before calling it. */
    int k = 0;
    while (k < 10 && NAV(0,k)->colour != -1) k++;
    if (!count || count > 10-k) return "Not enough charges";
    for (int j = 1; j < count; j++)
        if (NAV(0,k+j)->colour != -1) return "Not enough charges";
    if (!simtype_27B398(-1)) return "Charge target list full";
    if (!commit) return NULL;
    simtype_27B3C8(target);
    simtype_27ADAC(NULL,target,0);
    simtype_27AE24(count,dome ? 3 : 0,0);
    if (dome) {
        /* Mission 31 tests placement of a special charge, not a blast. */
        game_35B150 |= 0x10;
    } else {
        coop_fuses[k] = (CoopFuse){SDL_GetTicks()+5000,actor,target,e->type,e->f23};
    }
    port_log("Co-op: P%d planted %d charge(s) on %d, mission %d\n",
             pilot+1,count,target,pvp_mission);
    return NULL;
}

static void coop_demo_tick(uint64_t now)
{
    if (!pvp_is_host) return;
    for (int k = 0; k < 10; k++) {
        CoopFuse *f = &coop_fuses[k];
        if (!f->due) continue;
        NavMark *m = NAV(0,k);
        GameEntity *e = &game_entities[f->target];
        /* A hit can set off a planted charge before the fuse expires. */
        if (m->ent != f->target || m->colour != 0) {
            if (m->ent == f->target && m->colour == -2) m->ent = 0;
            f->due = 0;
            continue;
        }
        if (e->active && e->type == f->type && e->f23 == f->tag &&
            coop_demo_target(e) && !port_killobj_marked(f->target)) {
            if (now < f->due) continue;
            /* simtype_27AEEC allocates its blast from the front of pool 8.
             * The native owner defaults to channel zero. Credit the pilot
             * who actually placed the charge before physics runs. */
            GamePoolRec *pool = (GamePoolRec *)game_pools[8].base;
            short slot = pool->next;
            if (slot <= 0 || slot >= game_pools[8].count) continue;
            simtype_27AEEC(0,k,1);
            if (m->colour == 0) continue;  /* No free entity. Retry next tick. */
            if ((pool->w0 & 0x7fff) == slot)
                memcpy(game_cls8[slot]+6, &f->actor, sizeof f->actor);
            port_log("Co-op: charge detonated on %d\n",f->target);
        }
        /* simtype_27B450 looks at ent even on a spent marker. */
        m->ent = 0;
        m->colour = -2;
        f->due = 0;
    }
}
