/* Co-op uses a stock mission on each machine. The host resolves objectives
 * and damage to mission objects. Each pilot simulates their own suit. */
#include "g9_b.h"
#include "g1_a.h"
#include "edms.h"
#include "port.h"
#include "pvp.h"
#include "pvp_coop.h"
#include "pvp_net.h"
#include "g2_b2.h"
#include "g7_b.h"
#include "g8_a.h"
#include "g9_a.h"
#include "pvp_skills.inc"

/* A native class slot survives differences in the two machines' allocation
 * of projectiles and effects. Classes 1..4 each have at most 63 live slots.
 * Positions use 1/128 of a map square, velocities 1/256 metre per second. */
typedef struct {
    uint8_t key, type, tag, moving;
    uint16_t hp, heading, x, y;
    int16_t z, vx, vy, vz;
    uint8_t armor[4];
} Unit;
typedef struct {
    uint8_t mission, count, result, enabled, goals[3], reserved;
    SkillState skills;
    Unit units[40];
} World;
_Static_assert(sizeof(World) <= 1100, "world snapshot must fit a single packet");

static Unit known[256];
static unsigned cursor;
static uint64_t next_send;
static int result, ending;

int pvp_coop_valid(int n)
{
    /* The original mission list has two deleted operations and two tutorials. */
    return (n >= 1 && n <= 39 && n != 18 && n != 28) || n == 46 || n == 47;
}

void pvp_coop_start(void)
{
    reset_skills();
    memset(known, 0, sizeof known);
    cursor = next_send = result = 0;
    port_log("Co-op: deployed in native mission %d\n", pvp_mission);
}

int pvp_coop_block_damage(short victim, short attacker)
{
    (void)attacker;
    if (victim <= 0 || victim >= GAME_MAX_ENTITIES || pvp_is_remote(victim)) return 1;
    if (victim == game_player_entity) return !pvp_can_fire();
    return !pvp_is_host;
}

/* At extraction the campaign awards the mission if any active goal has
 * a completion time (mstat_2C73E8). During play leave open goals running. */
static int objectives(int final)
{
    MissionStats *m = (MissionStats *)ordn_mission_state;
    int active = 0, won = 0, failed = 0;
    if (!m || game_35A95C || game_397B70 == 2) return 2;
    for (int i = 0; i < 3; i++) {
        if (!ordn_flags[i]) continue;
        active++;
        if (m->goal_state[i] == 1 || (final && m->goal_time[i])) won++;
        else if (m->goal_state[i] == 4) failed++;
    }
    if (final) return won ? 1 : 2;
    if (!active || game_time < 5000) return 0;
    if (won == active) return 1;
    if (failed == active) return 2;
    return 0;
}

int pvp_coop_result(void)
{
    if (!result && game_in_mission && pvp_mode == PVP_COOP && pvp_is_host)
        result = objectives(0);
    return result;
}

/* Script native 88 can arrive while the network is still showing results.
 * Defer actual teardown until the lobby advances both sides. No online round
 * should advance the local single-player campaign or write its statistics. */
int pvp_coop_teardown(void)
{
    if (!ending) {
        if (pvp_mode == PVP_COOP && pvp_is_host && !result) result = objectives(1);
        ordn_goal_c = strike_35BF40 = 0;
        return 0;
    }
    game_35B77C = 1;
    return 1;
}

void pvp_coop_end(void)
{
    if (!game_in_mission || ending) return;
    ending = 1;
    if (pba_saved_mask) game_hook_mask = pba_saved_mask;
    pba_saved_mask = pba_end_timer = 0;
    ordn_goal_c = strike_35BF40 = 0;
    if (game_paused) GameTimeResume();
    GameTimeReset();
    main_2451D0();
    ending = 0;
}

/* Build a local lookup. No entity, body or pointer comes from the wire. */
static void units(short ids[256])
{
    for (short id = 1; id < GAME_MAX_ENTITIES; id++) {
        GameEntity *e = &game_entities[id];
        if (!e->active || e->cls < 1 || e->cls > 4 || id == game_player_entity ||
            e->slot < 1 || e->slot >= game_pools[e->cls].count || e->slot >= 64 ||
            pvp_is_remote(id)) continue;
        if (e->cls == 1 && (!game_pba[e->slot].f09c || e->type >= 14)) continue;
        ids[((e->cls - 1) << 6) | e->slot] = id;
    }
}

static int16_t quantize(long v)
{
    return (int16_t)(v < -32768 ? -32768 : v > 32767 ? 32767 : v);
}

static void sample(Unit *u, short id, unsigned key)
{
    GameEntity *e = &game_entities[id];
    *u = (Unit){.key = key, .type = e->type, .tag = e->f23,
                .hp = objdmg_get_hp(id), .heading = e->heading};
    if (e->cls == 1) {
        uchar *p = (uchar *)&game_pba[e->slot] + 0x15;
        for (int i = 0; i < 4; i++, p += 7) {
            int max = *(ushort *)(p + 2);
            int pct = max ? *(ushort *)p * 100 / max : 0;
            u->armor[i] = pct < 100 ? pct : 100;
        }
    }
    if (e->body && e->cls != 4 && e->x >= 65536 && e->y >= 65536 &&
        e->x < (511 << 16) && e->y < (511 << 16)) {
        State s;
        EDMS_get_state(e->body, &s);
        u->moving = 1;
        u->x = e->x / 512;
        u->y = e->y / 512;
        u->z = quantize(e->z / 512);
        u->vx = quantize(s.X_dot / 256);
        u->vy = quantize(s.Y_dot / 256);
        u->vz = quantize(s.Z_dot / 256);
    }
}

static void apply(const Unit *u, short id)
{
    GameEntity *e = &game_entities[id];
    uchar *parts, *sys, *meter, *weapons;
    long np, ns, nw;
    if (e->type != u->type || e->f23 != u->tag) return;
    /* Some mission structures start at zero HP. Remove them only on
     * an explicit tombstone from the host, never on a live snapshot. */
    if (u->moving==2) {
        if (!port_killobj_marked(id)) {
            simtype_27B450(id);
            obj_destroy(id, 1, 0);
        }
        return;
    }
    if (!static_286794(id, &parts, &sys, &np, &ns, &meter, &weapons, &nw) ||
        !sys || u->hp > *(ushort *)(sys + 1)) return;
    if (*(ushort *)(sys + 3)) *(ushort *)(sys + 3) = u->hp;
    if (e->cls == 1)
        for (int i = 0; i < 4; i++, parts += 7)
            if (u->armor[i] <= 100)
                *(ushort *)parts = *(ushort *)(parts + 2) * u->armor[i] / 100;
    if (u->moving && e->body && e->cls != 4 && u->x >= 128 && u->y >= 128 &&
        u->x < 511*128 && u->y < 511*128) {
        State s = { u->x * 3072, u->y * 3072, u->z * 3072,
                    u->vx * 256, u->vy * 256, u->vz * 256 };
        e->heading = u->heading;
        EDMS_holistic_teleport(e->body, &s);
        physics_2D3C80(id);
    }
}

void pvp_coop_frame(uint64_t now, const PvpRoom *room, const short *actors)
{
    World w = {0};
    short ids[256] = {0};
    MissionStats *m = (MissionStats *)ordn_mission_state;
    if (!game_in_mission || pvp_mode != PVP_COOP || !m) return;
    if (pvp_is_host) {
        host_skills(now,room,actors);
        local_skills(now,room);
        if (now < next_send) return;
        next_send = now + 50;
        w.mission = pvp_mission;
        w.skills = skills;
        w.result = pvp_coop_result();
        for (int i = 0; i < 3; i++) {
            if (ordn_flags[i]) w.enabled |= 1 << i;
            w.goals[i] = m->goal_state[i];
        }
        units(ids);
        /* Cycle through larger encounters. Keep sending removed units as
         * zero HP until the slot is reused, so a dropped kill self-corrects. */
        for (int i = 0; i < 256; i++) {
            if (ids[i]) sample(&known[i], ids[i], i);
            else known[i].moving = 2;
        }
        for (int i = 0; i < 256 && w.count < sizeof w.units / sizeof w.units[0]; i++) {
            Unit *u = &known[cursor++ & 255];
            if (u->key) w.units[w.count++] = *u;
        }
        pvp_send_world(&w, offsetof(World, units) + w.count * sizeof(Unit));
    } else {
        int n = pvp_take_world(&w, sizeof w);
        if (n < (int)offsetof(World, units) || w.mission != pvp_mission ||
            w.count > sizeof w.units / sizeof w.units[0] || w.result > 2 ||
            n != (int)(offsetof(World, units) + w.count * sizeof(Unit))) return;
        skills=w.skills;
        local_skills(now,room);
        if (w.result) result = w.result;
        for (int i = 0; i < 3; i++) {
            if (w.goals[i] < 1 || w.goals[i] > 4) continue;
            ordn_flags[i] = (w.enabled >> i) & 1;
            m->goal_state[i] = w.goals[i];
        }
        units(ids);
        for (int i = 0; i < w.count; i++) {
            Unit *u = &w.units[i];
            short id = ids[u->key];
            if (!id) continue;
            ids[u->key] = 0;
            apply(u, id);
        }
    }
}
