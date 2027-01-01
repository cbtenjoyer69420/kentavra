/* Live mission multiplayer. The host relays pilot state and ordnance,
 * owns the scoreboard and selects when each round begins. */
#include "g9_b.h"
#include "g8_b.h"
#include "g4_b.h"
#include "g2_b2.h"
#include "edms.h"
#include "platform.h"
#include "port.h"
#include "pvp.h"
#include "pvp_kit.h"
#include "pvp_maps.h"
#include "pvp_net.h"
#include "pvp_respawn.h"
#include "pvp_coop.h"
#include "drive.h"
#include <SDL3/SDL.h>

int port_pvp, pvp_mode = PVP_DUEL, pvp_mission = 1, pvp_is_host;
enum Stage { LOAD, RELOAD, SYNC, COUNTDOWN, PLAY, RESULT, STOP };
static enum Stage stage;
static int trace, returning;
static char message[80], verdict[40];
static SDL_AtomicInt live, menu_pending, leave, rematch, use_skill, spawn_car;
static uint64_t car_notice;
static const char *car_message;
static char impact_message[72];
typedef struct {
    MatchCar car;
    MatchMotion motion;
    CarVec pilot;
    uint64_t last, next_hit;
    unsigned life;
} RamTrack;
static RamTrack bumper[PVP_MAX];
static PvpRoom request;
static const char *modes[] = {"", "Duel", "Free for all", "Team DM", "Co-op", "Hegemony vs Centauri"};
static uint64_t deadline, respawn;
static unsigned round_no, match_mask, deaths[PVP_MAX], tally[PVP_MAX];
static int boot, entered, pending_ko;
static PvpRoom room;
static PvpState local;
typedef struct {
    uchar *angles; /* This mount's native yaw/pitch pair, valid for one life. */
    ulong fired;
    short yaw, pitch;
} FiringArm;
static struct { short id, slot; unsigned epoch; int down; FiringArm arm[2]; } units[PVP_MAX];
static int home_x, home_y, home_heading;
#define ME ((int)room.me)
#define PRESENT(i) (room.mask & (1u << (i)))
#define ROUND_EPOCH (round_no * 1000)
enum { DUEL_WIN=1, FFA_WIN, TEAM_WIN, COOP_WIN, COOP_LOSS, DRAW };
enum { TEAM_GOAL=10 };

static char terrain_name[80];

const char *pvp_map(void)
{
    return pvp_map_file(room.map == PVP_TERRAIN ? 0 : room.map);
}

char *pvp_terrain(void) { return terrain_name[0] ? terrain_name : NULL; }

int pvp_player_kind(void)
{
    unsigned suit = PVP_SUIT(local.kit);
    return suit < 3 ? 14 + suit : suit;
}

void pvp_loadout(void)
{
    uchar weapons[4];
    unsigned kit = local.kit;
    unsigned pack = pvp_dentonium(&room,ME) ? 11 : PVP_ASF(kit);
    for (int i=0; i<4; i++) weapons[i] = pvp_kit_weapon(kit,i);
    if (pvp_mode != PVP_COOP) ressim_2CDBB0(2);
    /* Squad slots create AI pilots. Co-op jobs belong to the humans,
     * whose proxies are created separately after the mission loads. */
    mfddata_266320();
    /* The three player cockpits correspond to the three weight classes. */
    mfddata_266390(0, 0, PVP_SUIT(kit)%3, weapons, pack);
    port_log("PvP: P%d loadout %u / %u %u %u %u / %u on %s\n", ME+1,
             PVP_SUIT(kit), weapons[0], weapons[1], weapons[2], weapons[3], pack,
             pvp_mode == PVP_COOP ? "campaign" : terrain_name[0] ? terrain_name : pvp_map());
}

/* The menu owns the connection until this handoff. Only the game thread
 * may touch the native script, regions and resources. */
void pvp_menu_start(const PvpRoom *roster)
{
    request = *roster;
    SDL_SetAtomicInt(&menu_pending, 1);
}

void pvp_menu_poll(void)
{
    if (!SDL_GetAtomicInt(&menu_pending)) return;
    if (port_leave_main_menu()) {
        room = request;
        pvp_mode = room.mode;
        pvp_mission = pvp_mode == PVP_COOP ? room.mission : 1;
        pvp_is_host = ME == 0;
        terrain_name[0] = 0;
        if (room.map == PVP_TERRAIN && pvp_mode != PVP_COOP) {
            /* Read just the landscape reference. All other mission data
             * (scripts, objects, objectives, regions) stays in the arena. */
            char source[32];
            SDL_snprintf(source, sizeof source, "miss%u.res", room.mission);
            int file = ResOpenResFile(source, 0, 0);
            if (file >= 0) {
                ResExtract(0xAA, terrain_name);
                ResCloseFile(file);
            }
            port_log("PvP: terrain %s from %s\n", terrain_name, source);
        }
        local.kit = room.players[ME].kit;
        trace = SDL_getenv("FREEFALL_PVP_TRACE") != NULL;
        stage = LOAD;
        port_pvp = 1;
        port_log("PvP: %s from main menu\n", pvp_is_host ? "Host" : "Join");
    } else {
        port_log("PvP: main menu closed before launch\n");
        pvp_disconnect();
    }
    SDL_SetAtomicInt(&menu_pending, 0);
}

static void return_to_menu(void)
{
    /* The mission supervisor needs two ticks to release its children
     * before the shell can reopen resbase and switch video modes. */
    install_2DD828();
    SDL_zero(room);
    SDL_zero(local);
    SDL_zeroa(units);
    message[0] = 0;
    boot = entered = pending_ko = 0;
    round_no = match_mask = 0;
    pvp_is_host = 0;
    pvp_mode = PVP_DUEL;
    pvp_mission = 1;
    stage = LOAD;
    port_pvp = 0;
    pvp_auto_menu = -1;  /* Skip the opening movies when the shell restarts. */
    SDL_SetAtomicInt(&leave, 0);
    shell_thread = ScriptStart(0x3e90004);
    shell_thread_id = shell_thread->id;
    port_log("PvP: returned to main menu\n");
}

int pvp_key(int code, int down)
{
    if (code == SDL_SCANCODE_ESCAPE) {
        if (down) SDL_SetAtomicInt(&leave, 1);
        return 1;
    }
    if (SDL_GetAtomicInt(&live)) {
        if (code==SDL_SCANCODE_F8) {
            if (down) SDL_SetAtomicInt(&spawn_car,1);
            return 1;
        }
        if (pvp_mode!=PVP_COOP || code!=SDL_SCANCODE_U) return 0;
        if (down) SDL_SetAtomicInt(&use_skill,1);
        return 1;
    }
    if (down && (code == SDL_SCANCODE_RETURN || code == SDL_SCANCODE_KP_ENTER))
        SDL_SetAtomicInt(&rematch, 1);
    return 1;
}

const char *pvp_message(void) { return message; }
int pvp_can_fire(void) { return stage == PLAY && !local.dead; }
void pvp_close(void) { pvp_disconnect(); }

static void end_round_media(void)
{
    if (stage==PLAY) replay_capture_frame();
    replay_capture_finish();
    drive_stop_fire();
    drive_mission_begin();
    drive_match_show(NULL,NULL,-1);
    SDL_zeroa(bumper);
    SDL_SetAtomicInt(&spawn_car,0);
    car_notice=0;
}

static void stop(const char *reason)
{
    end_round_media();
    stage = STOP;
    SDL_SetAtomicInt(&live, 0);
    SDL_snprintf(message, sizeof message, "%s   [Esc] Menu", reason);
    port_log("PvP: %s\n", reason);
    pvp_disconnect();
}

static int player_index(short id)
{
    if (id == game_player_entity && id) return ME;
    if (id > 0)
        for (int i=0; i<PVP_MAX; i++)
            if (i != ME && units[i].id == id) return i;
    return -1;
}

int pvp_is_remote(short id)
{
    return id != game_player_entity && player_index(id) >= 0;
}

/* Index 0 is Blue or Centauri, 1 is Gold or Hegemony. The host can
 * choose either faction, so a pilot's parity alone is not a faction. */
static unsigned team_of(unsigned id)
{
    return pvp_mode == PVP_FACTIONS ? pvp_is_hog(&room,id) : (id & 1u);
}

static int friendly(int id)
{
    return pvp_mode == PVP_COOP || (pvp_team_mode(pvp_mode) && team_of(id) == team_of(ME));
}

int pvp_label(short entity, char *name)
{
    int id = player_index(entity);
    if (id < 0 || id == ME) return 0;
    if (!name) return friendly(id); /* color only, after hud_26A6D4 */
    const char *pilot = pvp_display_name(&room,id);
    if (pvp_team_mode(pvp_mode)) {
        const char *team = pvp_mode == PVP_FACTIONS ? pvp_faction_name(&room,id)
                                                   : (id&1 ? "Gold" : "Blue");
        SDL_snprintf(name,32,"%s %s",team,pilot);
    }
    else if (room.names[id][0]) SDL_strlcpy(name,pilot,32);
    else SDL_snprintf(name,32,"Pilot %d",id+1);
    return friendly(id);
}

int pvp_block_damage(short victim, short attacker)
{
    if (pvp_is_remote(victim)) return 1;
    if (victim == game_player_entity) {
        if (!pvp_can_fire()) return 1;
        short owner = attacker > 0 && attacker < GAME_MAX_ENTITIES ? (short)obj_owner(attacker) : 0;
        int index = player_index(owner ? owner : attacker);
        return index >= 0 && index != ME && friendly(index);
    }
    return pvp_mode == PVP_COOP && pvp_coop_block_damage(victim,attacker);
}

void pvp_killed(short killer)
{
    if (!pvp_can_fire()) return;
    local.killer = player_index(killer) + 1;
    local.dead = pending_ko = 1;
    local.health = 0;
    respawn = SDL_GetTicks() + 3500;
    port_log("PvP: P%d down, killer P%u\n", ME+1, local.killer);
}

static void location(int i, unsigned life, int *x, int *y, int *heading)
{
    if (pvp_mode == PVP_COOP) {
        *x = SDL_clamp(home_x + (i%4)*2, 16, 495);
        *y = SDL_clamp(home_y + (i/4)*2, 16, 495);
        *heading = home_heading;
        return;
    }
    /* Mirrored starting lines. Rotate lanes on respawn. */
    int cx, cy;
    if (room.map == PVP_TERRAIN) pvp_campaign_center(room.mission, &cx, &cy);
    else pvp_map_center(room.map, &cx, &cy);
    int lane = (i/2 + life*3) % 8;
    int off = lane ? ((lane+1)/2) * (lane%2 ? 4 : -4) : 0;
    int d = 3 + (lane%3);
    *x = cx + (i%2 ? d : -d);
    *y = cy + off;
    *heading = i%2 ? 0x8000 : 0;
}

/* Proxies skip the AI aiming loop. Drive the same arm joints that
 * drawobj_29C508 blends into the walking pose, once per simulation tick. */
static void rest_arms(int i)
{
    SDL_zeroa(units[i].arm);
    objtype_2933FC(units[i].id, i == ME ? 0x8000 : 0);
}

static void animate_arms(int i)
{
    enum { KICK_MS = 120, HOLD_MS = 220, LOWER_MS = 220 };
    int idle = i == ME ? 0x8000 : 0;
    for (int arm=0; arm<2; arm++) {
        FiringArm *a = &units[i].arm[arm];
        if (!a->angles) continue;
        int age = (int)SDL_min(game_time - a->fired, (ulong)(HOLD_MS + LOWER_MS));
        int raise = SDL_min(LOWER_MS, HOLD_MS + LOWER_MS - age);
        int kick = SDL_max(0, KICK_MS - age);
        short angles[2] = {
            a->yaw * raise / LOWER_MS,
            a->pitch * raise / LOWER_MS + 0x600 * kick * kick / (KICK_MS * KICK_MS)
        };
        SDL_memcpy(a->angles, angles, sizeof angles);
        pbasim_28A66C(units[i].id)[arm] = idle + (0x10000 - idle) * raise / LOWER_MS;
        if (!raise) a->angles = NULL;
    }
}

static void aim_shot(int i, const PvpShot *shot, short target)
{
    short id = units[i].id;
    if (!id || shot->slot >= 4 || PBA_REC(units[i].slot)[0xCE] != shot->slot) return;
    int arm = pbasim_28A69C(id);
    if (arm < 0) return;
    FiringArm *a = &units[i].arm[arm];
    fix dir[3] = {shot->tx, shot->ty, shot->tz};
    if (target>0 && target<GAME_MAX_ENTITIES && game_entities[target].active)
        interact_298864(target, dir);
    dir[0] -= shot->x;
    dir[1] -= shot->y;
    dir[2] -= shot->z;
    ushort yaw, pitch;
    pbasim_28A5A0(&a->angles, &yaw, &pitch, id, dir);
    a->yaw = dir[0] || dir[1] ? SDL_clamp((short)yaw, -0x3000, 0x3000) : 0;
    a->pitch = SDL_clamp((short)pitch, -0x3000, 0x3000);
    a->fired = game_time;
    animate_arms(i);
}

static void place(short id,int i,unsigned life)
{
    int x,y,h;
    location(i,life,&x,&y,&h);
    game_entities[id].heading = h;
    physics_2D47D8(id,x<<16,y<<16);
    physics_2D3C80(id);
    biped_27EE34(id);
    rest_arms(i);
    if (id == game_player_entity) hud_441355 = hud_441357 = 0;
}

static void park(int i)
{
    short id = units[i].id;
    if (!id || units[i].down) return;
    rest_arms(i);
    pvp_knockout(id);
    units[i].down = 1;
    /* Retain the PBA slot and its callbacks until the next life. */
    if (pvp_mode != PVP_COOP) {
        physics_2D47D8(id, (48+i*2)<<16, 48<<16);
        physics_2D3C80(id);
    }
}

static int spawn(int i)
{
    int x,y,h;
    location(i,0,&x,&y,&h);
    unsigned kit = room.players[i].kit;
    uchar tmpl[sizeof game_unit_tmpl];
    SDL_memcpy(tmpl, game_unit_tmpl, sizeof tmpl);
    for (int j=0; j<4; j++) tmpl[8+j] = pvp_kit_weapon(kit,j);
    tmpl[13] = pvp_dentonium(&room,i) ? 11 : PVP_ASF(kit);
    uchar squad = aiperc_253AE8(0, ((ulong)y<<16)|x, friendly(i) ? 1 : 2);
    if (!squad || squad >= GAME_MAX_SQUADS) return 0;
    short slot = (short)ailow_24B8A0(PVP_SUIT(kit), squad, x<<16, y<<16, tmpl);
    if (slot <= 0 || slot >= GAME_MAX_PBA) return 0;
    short id = game_pba[slot].f000 & 0x7fff;
    if (!id || id >= GAME_MAX_ENTITIES || !game_pba[slot].f09c) return 0;
    GameEntity *e = &game_entities[id];
    if (!e->active || !e->f21 || e->f21 >= GAME_MAX_BRAINS) return 0;
    game_brains[e->f21].alt_think = 1;
    units[i].id = id;
    units[i].slot = slot;
    pvp_save_suit(slot);
    return e->body != 0;
}

static void sample(void)
{
    if (local.dead) return;
    GameEntity *e = &game_entities[game_player_entity];
    if (!e->active || !e->body || !game_pba[game_player_slot].f09c) return;
    animate_arms(ME);
    State s;
    EDMS_get_state(e->body, &s);
    local.x = s.X;
    local.y = s.Y;
    local.z = s.Z;
    local.vx = s.X_dot;
    local.vy = s.Y_dot;
    local.vz = s.Z_dot;
    local.heading = (ushort)e->heading;
    local.health = damage_27DF14(game_player_entity, 0);
    local.armor = 0;
    for (int i=0; i<4; i++) {
        uchar *part = (uchar *)&game_pba[game_player_slot] + 0x15 + i*7;
        int max = *(short *)(part+2);
        int pct = max > 0 ? 100 * *(short *)part / max : 0;
        local.armor |= (uint32_t)SDL_clamp(pct, 0, 100) << (8*i);
    }
}

static void move_player(int i)
{
    PvpState peer = room.players[i];
    short id = units[i].id, slot = units[i].slot;
    if (!id || peer.epoch/1000 != round_no) return;
    GameEntity *e = &game_entities[id];
    if (peer.dead) {
        park(i);
        return;
    }
    if (units[i].epoch != peer.epoch) {
        pvp_reset_suit(slot);
        place(id,i,peer.epoch%1000);
        units[i].epoch = peer.epoch;
        units[i].down = 0;
    }
    if (!e->active || !e->body || e->slot != slot) return;
    State s = {peer.x, peer.y, peer.z, peer.vx, peer.vy, peer.vz};
    e->heading = (ushort)peer.heading;
    EDMS_holistic_teleport(e->body, &s);
    physics_2D3C80(id);
    animate_arms(i);
    uchar *sys = (uchar *)game_pba[slot].f09c;
    *(ushort *)(sys+3) = SDL_max(1u, *(ushort *)(sys+1) * peer.health / 100);
    for (int i=0; i<4; i++) {
        uchar *part = (uchar *)&game_pba[slot] + 0x15 + i*7;
        int pct = (peer.armor >> (8*i)) & 255;
        *(short *)part = (short)(*(short *)(part+2) * pct / 100);
    }
}

void pvp_fired(int slot, long x, long y, long z, long tx, long ty, long tz, short target)
{
    PvpShot shot = {x,y,z,tx,ty,tz,slot,player_index(target)+1,local.epoch,room.me};
    aim_shot(ME, &shot, target);
    if (!pvp_send_shot(&shot)) port_log("PvP: shot queue rejected slot %d\n", slot);
}

static void receive_fire(void)
{
    PvpShot shot;
    while (pvp_take_shot(&shot)) {
        unsigned i = shot.owner;
        if (i >= PVP_MAX || i == room.me || !PRESENT(i) || !units[i].id ||
            shot.epoch != room.players[i].epoch || shot.slot >= 4 || units[i].down) continue;
        short id = units[i].id;
        GameEntity *e = &game_entities[id];
        if (!e->active || !e->body || e->cls != 1 || e->slot != units[i].slot) continue;
        if (SDL_abs(shot.x-e->x) > 6*65536 || SDL_abs(shot.y-e->y) > 6*65536 ||
            SDL_abs(shot.z-e->z) > 6*65536) continue;
        short target = 0;
        if (shot.locked && shot.locked <= PVP_MAX && PRESENT(shot.locked-1))
            target = units[shot.locked-1].id;
        uchar *p = (uchar *)&game_pba[units[i].slot];
        if (!p[0x45 + shot.slot*15]) continue;
        p[0xce] = (uchar)shot.slot;
        aim_shot(i, &shot, target);
        weapon_fire(p + 0x45 + shot.slot*15, id, shot.x,shot.y,shot.z,
                    shot.tx,shot.ty,shot.tz, target, p+0x86, 1);
    }
}

static int population(unsigned mask)
{
    int n=0;
    while (mask) { n++; mask &= mask-1; }
    return n;
}

static void reset_player(void)
{
    pvp_reset_suit(game_player_slot);
    place(game_player_entity,ME,local.epoch%1000);
    local.health = 100;
    local.dead = local.killer = pending_ko = 0;
    units[ME].down = 0;
    sample();
}

static void deploy(void)
{
    if (!units[ME].id) {
        GameEntity *e=&game_entities[game_player_entity];
        home_x = e->x >> 16;
        home_y = e->y >> 16;
        home_heading = e->heading;
        units[ME].id = game_player_entity;
        units[ME].slot = game_player_slot;
        pvp_save_suit(game_player_slot);
    }
    /* Leave space for campaign actors. A mission with fewer spare PBA
     * slots than pilots cannot safely accept this roster. */
    int free_suits = 0, free_brains = 0, free_squads = 0, need = 0;
    for (short i=game_pba[0].f002; i>0 && i<GAME_MAX_PBA && free_suits<GAME_MAX_PBA; i=game_pba[i].f002)
        free_suits++;
    for (int i=1; i<GAME_MAX_BRAINS; i++) if (!game_brains[i].active && !game_brains[i].alt_think) free_brains++;
    for (int i=1; i<GAME_MAX_SQUADS; i++) if (!game_squads[i].active) free_squads++;
    for (int i=0; i<PVP_MAX; i++) if (PRESENT(i) && !units[i].id) need++;
    if (need > free_suits || need > free_brains || need > free_squads) {
        stop("Mission has too few free suits");
        return;
    }
    for (int i=0; i<PVP_MAX; i++) {
        if (!PRESENT(i) || i == ME) continue;
        if (!units[i].id && !spawn(i)) {
            stop("Cannot deploy pilot");
            return;
        }
        units[i].epoch = 0;
        units[i].down = 0;
        place(units[i].id,i,0);
    }
    local.epoch = ROUND_EPOCH;
    local.ready = 1;
    reset_player();
    stage = SYNC;
    SDL_strlcpy(message,"Deploying pilots",sizeof message);
    port_log("PvP: %s round %u, P%d of %d in mission %d\n",modes[pvp_mode],
             round_no,ME+1,population(room.mask),pvp_mission);
}

static void begin_round(void)
{
    /* A guest can miss the result snapshots on a quick rematch. */
    if (stage==PLAY) end_round_media();
    /* A departure on the results screen bypasses the live movement loop. */
    if (pvp_team_mode(room.mode))
        for (int i=0; i<PVP_MAX; i++)
            if ((match_mask & (1u<<i)) && !PRESENT(i)) park(i);
    round_no = room.round;
    match_mask = room.mask;
    pending_ko = 0;
    SDL_SetAtomicInt(&use_skill,0);
    SDL_zero(local);
    local.kit = room.players[ME].kit;
    SDL_zeroa(deaths);
    SDL_zeroa(tally);
    if (pvp_is_host)
        for (int i=0; i<PVP_MAX; i++) pvp_score(i,0);
    SDL_SetAtomicInt(&live,0);
    if (room.mode == PVP_COOP && stage != LOAD) {
        pvp_coop_end();
        SDL_zeroa(units);
        pvp_mode = PVP_COOP;
        pvp_mission = room.mission;
        stage = RELOAD;
        boot = -2;
        entered = 0;
        return;
    }
    pvp_mode = room.mode;
    deploy();
}

/* A running room is closed to new pilots. A rematch cannot replace the
 * opposing team if its last pilot leaves during the results screen. */
static int result_prompt(void)
{
    int available = !pvp_team_mode(pvp_mode) || pvp_both_sides(room.mask);
    const char *action = !available ? "Opponents left" :
                         pvp_is_host ? "[Enter] Rematch" : "Waiting for host";
    SDL_snprintf(message,sizeof message,"%s   %s   [Esc] Menu",verdict,action);
    return available;
}

static void finish(unsigned result)
{
    const char *reason = "Draw";
    unsigned who = result >> 8;
    switch (result & 255) {
    case DUEL_WIN: case FFA_WIN: reason = who == room.me ? "Victory" : "Defeat"; break;
    case TEAM_WIN: reason = who == team_of(ME) ? "Victory" : "Defeat"; break;
    case COOP_WIN: reason = "Mission complete"; break;
    case COOP_LOSS: reason = "Mission failed"; break;
    }
    end_round_media();
    stage = RESULT;
    SDL_SetAtomicInt(&rematch,0);
    SDL_SetAtomicInt(&live,0);
    if (pvp_mode == PVP_FACTIONS)
        SDL_snprintf(verdict,sizeof verdict,"%s for %s",reason,pvp_faction_name(&room,ME));
    else if (((result&255)==DUEL_WIN || (result&255)==FFA_WIN) && who<PVP_MAX && PRESENT(who))
        SDL_snprintf(verdict,sizeof verdict,"%s   %s wins",reason,pvp_display_name(&room,who));
    else SDL_strlcpy(verdict,reason,sizeof verdict);
    result_prompt();
    port_log("PvP: %s, round %u\n",verdict,round_no);
}

static unsigned referee(void)
{
    if (pvp_mode == PVP_COOP) {
        int objective = pvp_coop_result();
        if (objective) return objective == 1 ? COOP_WIN : COOP_LOSS;
    }
    unsigned alive = 0, teams[2] = {0}, sides = 0;
    for (int i=0; i<PVP_MAX; i++) {
        if (!PRESENT(i)) continue;
        PvpState *s = room.players+i;
        sides |= 1u << team_of(i);
        if (!s->dead) alive |= 1u<<i;
        else if (deaths[i] != s->epoch) {
            deaths[i] = s->epoch;
            int killer = (int)s->killer-1;
            if (killer >= 0 && killer < PVP_MAX && killer != i && PRESENT(killer) &&
                (!pvp_team_mode(pvp_mode) || team_of(killer) != team_of(i))) {
                pvp_score(killer,++tally[killer]);
                port_log("PvP: P%d scores, total %u\n",killer+1,tally[killer]);
            }
        }
    }
    for (int i=0; i<PVP_MAX; i++) {
        /* A departing pilot's kills still count for the faction. */
        if (PRESENT(i) || pvp_mode == PVP_FACTIONS) teams[team_of(i)] += tally[i];
        if (!PRESENT(i)) continue;
        if (pvp_mode == PVP_DUEL && population(alive) == 1 && (alive & (1u<<i)))
            return DUEL_WIN | (i<<8);
        if (pvp_mode == PVP_FFA && tally[i] >= 5) return FFA_WIN | (i<<8);
    }
    if (pvp_team_mode(pvp_mode)) {
        for (unsigned i=0; i<2; i++)
            if (teams[i] >= TEAM_GOAL || sides == (1u<<i)) return TEAM_WIN | (i<<8);
        /* Room snapshots omit departed pilots. Keep authoritative faction
         * scores in the high bytes of aux, above the result and winner. */
        if (pvp_mode == PVP_FACTIONS) local.aux = (teams[0]<<16) | (teams[1]<<24);
    }
    if (!alive && pvp_mode == PVP_DUEL) return DRAW;
    if (!alive && pvp_mode == PVP_COOP) return COOP_LOSS;
    return 0;
}

static void scoreboard(uint64_t now)
{
    if (local.dead) {
        int seconds=now < respawn ? (int)((respawn-now+999)/1000) : 0;
        unsigned killer=local.killer-1;
        if (killer<PVP_MAX && killer!=room.me && PRESENT(killer))
            SDL_snprintf(message,sizeof message,"Downed by %s   Respawn %d",pvp_display_name(&room,killer),seconds);
        else SDL_snprintf(message,sizeof message,"Suit destroyed   Respawn %d",seconds);
    } else if (pvp_mode == PVP_COOP) {
        SDL_strlcpy(message,pvp_coop_prompt(),sizeof message);
    } else if (pvp_mode == PVP_FACTIONS) {
        unsigned scores = pvp_is_host ? local.aux : room.players[0].aux;
        unsigned pts[2] = {(scores>>16) & 255, scores>>24};
        unsigned us = team_of(ME);
        SDL_snprintf(message,sizeof message,"%s (you) %u   %s %u   First to %d",
                     pvp_faction_name(&room,ME),pts[us],
                     pvp_faction_name(&room,ME^1),pts[us^1],TEAM_GOAL);
    } else if (pvp_mode == PVP_TEAM) {
        unsigned pts[2] = {0};
        for (int i=0; i<PVP_MAX; i++)
            if (PRESENT(i)) pts[i&1] += room.players[i].score;
        SDL_snprintf(message,sizeof message,"%s team   Blue %u   Gold %u   / %d",
                     ME&1 ? "Gold" : "Blue",pts[0],pts[1],TEAM_GOAL);
    } else if (pvp_mode == PVP_FFA) {
        int top = ME;
        for (int i=0; i<PVP_MAX; i++)
            if (PRESENT(i) && room.players[i].score>room.players[top].score) top=i;
        SDL_snprintf(message,sizeof message,"%s   Kills %u / 5   Leader %s %u",
                     pvp_display_name(&room,ME),room.players[ME].score,
                     pvp_display_name(&room,top),room.players[top].score);
    } else message[0] = 0;
}

void pvp_ride(int driver)
{
    if (pvp_can_fire()) pvp_car_request(driver);
}

/* Compare the local pilot against each new driver sample exactly once.
 * The local pilot owns damage, like a replicated weapon impact. Never
 * move the proxy or let a driver choose another pilot's damage amount. */
static void player_impacts(const ReplayCars *frame,const MatchMotion motion[MATCH_CARS],uint64_t now)
{
    short me=game_player_entity;
    if (local.dead || drive_seated() || frame->cars[ME].seat ||
        !game_entities[me].body || pvp_mode==PVP_COOP) {
        SDL_zeroa(bumper);
        return;
    }
    CarVec position={local.x/65536.f,local.y/65536.f,local.z/65536.f};
    CarVec velocity={local.vx/65536.f,local.vy/65536.f,local.vz/65536.f};
    for (int i=0;i<PVP_MAX;i++) {
        RamTrack *track=bumper+i;
        const MatchCar *car=frame->cars+i;
        short driver=frame->pilots[i];
        if (i==ME || !driver || friendly(i) || !(car->flags&CAR_SEATED) ||
            room.players[i].dead || car->epoch!=room.players[i].epoch) {
            SDL_zero(*track);
            continue;
        }
        if (track->life==local.epoch && track->car.epoch==car->epoch &&
            track->motion.generation==motion[i].generation &&
            track->motion.stamp==motion[i].stamp) continue;
        int damage=0;
        CarVec impulse;
        if (track->life==local.epoch && now-track->last<=250 && now>=track->next_hit)
            damage=car_ram_contact(&track->car,&track->motion,car,motion+i,
                                   track->pilot,position,velocity,&impulse);
        track->car=*car;
        track->motion=motion[i];
        track->pilot=position;
        track->life=local.epoch;
        track->last=now;
        if (!damage || pvp_block_damage(me,driver)) continue;
        int hp=objdmg_get_hp(me);
        if (!hp) continue;
        objdmg_impact(me,driver,damage);
        int lost=local.dead ? hp : hp-objdmg_get_hp(me);
        if (lost<=0) continue;
        track->next_hit=now+600;
        pvp_car_report(i,lost);
        if (local.dead) break;
        EDMS_set_X_dot(game_entities[me].body,(fix)(impulse.x*65536));
        EDMS_set_Y_dot(game_entities[me].body,(fix)(impulse.y*65536));
        EDMS_set_Z_dot(game_entities[me].body,(fix)(impulse.z*65536));
        SDL_snprintf(impact_message,sizeof impact_message,"Rammed by %s   -%d HP",
                     pvp_display_name(&room,i),lost);
        car_message=impact_message;
        car_notice=now+1200;
    }
}

static void match_vehicles(uint64_t now)
{
    if (SDL_SetAtomicInt(&spawn_car,0) && !local.dead && !drive_seated() && !pvp_car_pending()) {
        car_notice=now+2200;
        if (!(room.allowed&PVP_CARS)) car_message="DiegoCar banned by host";
        else if (!drive_enabled()) car_message="DiegoCar off in Gameplay";
        else {
            drive_request();
            car_message="DiegoCar   F to drive or ride   G for view";
        }
    }
    if (!(room.allowed&PVP_CARS)) return;
    MatchCar car;
    MatchMotion own,motion[MATCH_CARS];
    ReplayCars frame={0};
    drive_match_capture(&car,local.epoch);
    drive_match_motion(&own);
    pvp_cars(&car,&own,frame.cars,motion,now);
    for (int i=0;i<PVP_MAX;i++)
        if (PRESENT(i) && !units[i].down) frame.pilots[i]=units[i].id;
    drive_match_show(frame.cars,frame.pilots,ME);
    drive_match_ride(motion,pvp_car_eligible(),pvp_car_pending());
    player_impacts(&frame,motion,now);
    int hit=pvp_car_feedback();
    if (hit) drive_match_ram(hit);
    replay_round_cars(&frame);
}

static void play(uint64_t now)
{
    if (pending_ko) {
        drive_stop_fire();
        drive_mission_begin();
        rest_arms(ME);
        pvp_knockout(game_player_entity);
        pending_ko = 0;
    }
    for (int i=0; i<PVP_MAX; i++) {
        if (i == ME || !(match_mask & (1u<<i))) continue;
        if (!PRESENT(i)) park(i);
        else move_player(i);
    }
    if (pvp_mode == PVP_COOP) {
        short actors[PVP_MAX];
        for (int i=0;i<PVP_MAX;i++) actors[i]=units[i].id;
        pvp_coop_frame(now,&room,actors);
    }
    unsigned end = pvp_is_host ? referee() : (room.players[0].aux & 0xffffu);
    if (end) {
        if (pvp_is_host) local.aux = end;
        finish(end);
        return;
    }
    if (local.dead && now >= respawn && pvp_mode != PVP_DUEL) {
        ++local.epoch;
        reset_player();
        port_log("PvP: P%d respawned with %u HP\n",ME+1,local.health);
    }
    match_vehicles(now);
    scoreboard(now);
    if (!local.dead && now<car_notice) SDL_strlcpy(message,car_message,sizeof message);
    receive_fire();
    if (trace) {
        static uint64_t next;
        if (now >= next) {
            next = now + 500;
            port_log("PvP: P%d at (%d %d %d) heading %u hp %u score %u\n",
                     ME+1,local.x>>16,local.y>>16,local.z>>16,local.heading,local.health,
                     room.players[ME].score);
        }
    }
}

void pvp_frame(void)
{
    uint64_t now = SDL_GetTicks();
    if (returning) {
        if (!--returning) return_to_menu();
        return;
    }
    if (SDL_GetAtomicInt(&leave) && game_in_mission) {
        SDL_SetAtomicInt(&live, 0);
        end_round_media();
        pvp_disconnect();
        pvp_coop_end();
        returning = 2;
        return;
    }
    if (stage == STOP) return;
    if (boot < 2) {
        /* Finish creating the mission even on disconnect so Esc can
         * always use the native teardown path. */
        pvp_exchange(&local, &room, now);
        if (boot >= 0) port_mission_boot(boot, stage == RELOAD);
        boot++;
        return;
    }
    if (!game_in_mission) return;
    if (!entered) {
        entered = 1;
        if (stage == RELOAD) {
            deploy();
            return;
        }
    }
    sample();
    if (pvp_mode==PVP_COOP && stage==PLAY) {
        int use=SDL_SetAtomicInt(&use_skill,0);
        if (!local.dead) local.aux=pvp_coop_input(local.aux,use,player_index(targ_current));
    }
    int link = pvp_exchange(&local,&room,now);
    if (link < 0) { stop(link == PVP_LEFT_GAME ? "Host left" : "Connection timed out"); return; }
    if (link == PVP_WAITING && !(pvp_team_mode(pvp_mode) && (stage == PLAY || stage == RESULT))) {
        stop("Other pilots left");
        return;
    }
    if (room.round != round_no) {
        if (room.mode == PVP_COOP && !pvp_coop_valid(room.mission)) { stop("Invalid mission"); return; }
        begin_round();
        return;
    }
    if (stage == RESULT) {
        if (result_prompt() && pvp_is_host && SDL_SetAtomicInt(&rematch,0)) {
            pvp_start(round_no+1);
        }
        return;
    }
    if (stage == SYNC) {
        for (int i=0; i<PVP_MAX; i++) if (PRESENT(i) &&
            (!room.players[i].ready || room.players[i].epoch != ROUND_EPOCH)) return;
        stage = COUNTDOWN;
        deadline = now + 3000;
    }
    if (stage == COUNTDOWN) {
        if (now < deadline) {
            int seconds = (int)((deadline-now+999)/1000);
            if (pvp_mode == PVP_FACTIONS)
                SDL_snprintf(message,sizeof message,"%s   %s pilot   %d",modes[pvp_mode],
                             pvp_faction_name(&room,ME),seconds);
            else if (pvp_mode == PVP_DUEL)
                SDL_snprintf(message,sizeof message,"%s vs %s   %d",
                             pvp_display_name(&room,0),pvp_display_name(&room,1),seconds);
            else SDL_snprintf(message,sizeof message,"%s   %d",modes[pvp_mode],seconds);
            return;
        }
        stage = PLAY;
        /* A terrain-only round boots the Arena script. Record the actual
         * landscape resource for the viewer, just as for campaign co-op. */
        if (pvp_mode==PVP_COOP || pvp_terrain()) {
            char map[16];
            SDL_snprintf(map,sizeof map,"miss%u.res",room.mission);
            replay_round_begin(map,room.mission);
        } else replay_round_begin(pvp_map(),pvp_mission);
        SDL_SetAtomicInt(&live,1);
        port_log("PvP: round %u live\n",round_no);
    }
    if (stage == PLAY) play(now);
}
