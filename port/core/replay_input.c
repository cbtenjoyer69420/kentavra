/* Use the original frame/event writer and reader in replay.c. Keep the
 * mission prefix in memory so arming halfway through is also reproducible.
 * Only the isolated viewer ever drives the simulation from a .tnr. */
#include "g10_c.h"
#include "g1_b.h"
#include "g1_c.h"
#include "platform.h"
#include "port.h"
#include "replays.h"
#include "drive.h"
#include "sharp3d.h"
#include "arms.h"
#include "cockpitpack.h"
#include "player_controls.h"
#include <SDL3/SDL.h>
#include <stdlib.h>

extern uchar game_in_mission;
extern long phys_checksum;
extern RndStream game_rnd_35B674, game_rnd_35B704, dmg_rnd, map_rnd, wx_rnd[1], ptc_rnd1,
                 ptc_rnd2, sfx_rnd, snd_rnd, snd_rnd2, hud_rnd, hud_noise_rnd;
static RndStream *const streams[] = { &game_rnd_35B674, &game_rnd_35B704, &dmg_rnd, &map_rnd,
    wx_rnd, &ptc_rnd1, &ptc_rnd2, &sfx_rnd, &snd_rnd, &snd_rnd2, &hud_rnd, &hud_noise_rnd };
Replay demo_movie;
static uint32_t capacity, allocated, cursor, position;
static int tracking, failed;
static unsigned mismatches;
int demo_writing, demo_reading;
int port_ai_best_weapon;
int port_ct_nav;

unsigned demo_position(void) { return position; }

int demo_write(const void *p, unsigned n)
{
    DemoTape *t = &demo_record;
    if (failed || n > DEMO_LIMIT - t->info.bytes) {
        failed = 1;
        return 0;
    }
    if (t->info.bytes + n > capacity) {
        unsigned next = SDL_max(capacity*2, t->info.bytes+n);
        uint8_t *q = SDL_realloc(t->events, next);
        if (!q) { failed = 1; return 0; }
        capacity = next;
        t->events = q;
    }
    memcpy(t->events+t->info.bytes,p,n);
    t->info.bytes += n;
    return n;
}

/* The DOS reader consumes the following frame's marker. Terminate each
 * bounded slice explicitly, including the very last frame. */
int demo_read(void *p, unsigned n)
{
    DemoTape *t = &demo_movie.tape;
    unsigned end = t->ticks[position].end;
    if (cursor == end && n == 1) {
        *(uint8_t *)p = 0xff;
        return 1;
    }
    if (n > end-cursor) exit(1);
    memcpy(p,t->events+cursor,n);
    cursor += n;
    return n;
}

short demo_spawn_seed(short seed)
{
    if (demo_movie.file) return demo_movie.tape.info.spawn;
    if (tracking) demo_record.info.spawn = seed;
    return seed;
}

#include "additions.h"
#include "pvp.h"
void demo_setup(void)
{
    /* Original DOS recordings and reference runs retain their AI decisions.
     * Input replays carry the rule in a spare settings bit. */
    port_ai_best_weapon = 0;
    port_ct_nav = 0;
    drive_mission_begin();
    arsenal_reset();
    port_pba_reset_motion();
    memset(port_pba_entity, 0, sizeof port_pba_entity);
    port_pba_active = (PbaLoadout){0};
    if (port_pvp) {
        /* Network rounds publish scene recordings at countdown end. A
         * previous campaign's input writer must not follow us in here. */
        tracking = 0;
        replay_capture_finish();
        replay_arm(0);
        mod_additions_reset();
        return;
    }
    if (port_lockstep) {
        mod_additions_reset();
        const char *path = SDL_getenv("FREEFALL_DEMO");
        if (!replay_viewer_map() || !path) {
            /* A scripted mission skips Mission Outfitting. Give test runs
             * the same kit and launcher bindings as the suit popup. */
            const char *kit = SDL_getenv("FREEFALL_LOCKSTEP_PBA");
            if (kit && SDL_getenv("FREEFALL_LOCKSTEP") && !replay_viewer_map()) {
                PbaSpec *p = port_pba_active.member;
                if (!port_pba_read(kit, p)) exit(2);
                for (int m = 0; m < PBA_MEMBERS; m++) {
                    p[m] = p[0];
                    for (int j = 0; j < 4; j++)
                        chosen_weapon[m][j] = mod_suit_weapon(kit,j,p[m].weapon[j]);
                }
                port_log("Lockstep PBA %s\n",kit);
            }
            return;
        }
        if (!replay_load(&demo_movie,path) || !demo_movie.tape.info.steps ||
            SDL_strcasecmp(demo_movie.map,replay_viewer_map())) exit(1);
        port_pba_active = demo_movie.tape.pba;
        port_ai_best_weapon = !!(demo_movie.tape.ticks[0].settings & DEMO_AI_BEST_WEAPON);
        port_ct_nav = !!(demo_movie.tape.ticks[0].settings & DEMO_CT_NAV);
        DemoInfo *d = &demo_movie.tape.info;
        port_log("TN.REC playback: %u steps, %u bytes, squad %u\n",d->steps,d->bytes,d->members);
        /* Restore the roster, never pointers, filenames or script handles. */
        if (d->custom) {
            game_35CD9C = 1;
            game_359708 = d->mission;
            rsb_nregions = d->regions;
            rsb_side = d->side;
            rsb_difficulty = d->difficulty;
            game_442F1B = d->flags;
            hud_442F1A = d->weather;
            rescustm_idx = d->map;
            memcpy(rsb_slots,d->slots,sizeof rsb_slots);
            memcpy(rsb_names,d->names,sizeof rsb_names);
            memcpy(rsb_grid,d->grid,sizeof rsb_grid);
        }
        game_391E4C = d->members;
        for (int i=0; i<d->members; i++) {
            GameSpeaker *s = &game_391E50[i];
            s->active = 1;
            memcpy(&s->voice,d->squad[i],8);
        }
        position = mismatches = replay_desync = 0;
        return;
    }
    replay_capture_finish();
    DemoTape *t = &demo_record;
    t->info = (DemoInfo){0};
    t->pba = (PbaLoadout){0};
    tracking = !game_replay_flag_c && !game_replay_flag_d && !game_replay_req_rec && !game_replay_req_play;
    port_ai_best_weapon = tracking;
    port_ct_nav = tracking;
    replay_arm(tracking && replay_auto());
    if (!tracking) return;
    const char *packs[] = {port_resource_name,port_ck_pack,port_arms_pack,port_fx_pack,port_obj_pack};
    for (int i=0; i<5; i++) {
        const char *name=packs[i];
        if (strpbrk(name,"/\\:") || !strcmp(name,".") || !strcmp(name,"..")) name="";
        SDL_strlcpy(t->packs[i],name,sizeof t->packs[i]);
    }
    /* Outfitting overrides only the occupied slots on this deployment. */
    for (int i = 0; i < PBA_MEMBERS && i < game_391E4C; i++)
        t->pba.member[i] = port_pba_next.member[i];
    port_pba_active = t->pba;
    port_pba_next = (PbaLoadout){0};
    failed = 0;
    const uint8_t hdr[] = {0xf8,4,0xf9};
    demo_write(hdr,sizeof hdr);
    demo_write(ff_options,0xb4);
    DemoInfo *d = &t->info;
    d->mission = game_359708;
    if (game_35CD9C) {
        d->custom = 1;
        d->regions = rsb_nregions;
        d->side = rsb_side;
        d->difficulty = rsb_difficulty;
        d->flags = game_442F1B;
        d->weather = hud_442F1A;
        d->map = rescustm_idx;
        memcpy(d->slots,rsb_slots,sizeof rsb_slots);
        memcpy(d->names,rsb_names,sizeof rsb_names);
        memcpy(d->grid,rsb_grid,sizeof rsb_grid);
    }
    t->info.members = SDL_clamp(game_391E4C,0,4);
    for (int i=0; i<t->info.members; i++)
        memcpy(t->info.squad[i],&game_391E50[i].voice,8);
}

void demo_begin_tick(void)
{
    if (!game_in_mission) return;
    if (demo_movie.file) {
        replay_viewer_run(); /* returns only when another simulation tick is needed */
        DemoTape *t = &demo_movie.tape;
        if (position >= t->info.steps) exit(1);
        DemoTick *step = &t->ticks[position];
        cursor = position ? step[-1].end : DEMO_HEADER;
        replay_no_time = t->events[cursor++] == 0xf7;
        game_paused = step->paused;
        game_replay_version = 4;
        game_replay_flag_d = demo_reading = 1;
        tn_ticks = step->ticks;
        tn_ticks2 = step->ticks2;
        game_rnd_text->curr = step->rng;
        rnd_stream_35B48C.curr = step->radio;
        for (int i=0; i<SDL_arraysize(streams); i++) streams[i]->curr = step->seeds[i];
        port_look_mode = (step->look_mode&3) <= LOOK_PLUS ? (step->look_mode&3) : LOOK_HEAD;
        port_run_held = !!(step->settings & DEMO_RUN);
        port_highfps_fix = !!(step->settings & DEMO_FAST);
        port_smooth_fps = !!(step->settings & DEMO_SMOOTH);
        port_mouselook = !!(step->settings & DEMO_ADVANCED);
        port_auto_targcam = !!(step->settings & DEMO_TARGET_CAM);
        return;
    }
    if (!tracking || failed || game_replay_flag_c || game_replay_flag_d ||
        game_replay_req_rec || game_replay_req_play) return;
    DemoTape *t = &demo_record;
    if (t->info.steps >= allocated) {
        unsigned next = allocated+4096;
        DemoTick *q = next <= DEMO_LIMIT/sizeof *q ? SDL_realloc(t->ticks,next*sizeof *q) : NULL;
        if (!q) { failed = 1; return; }
        allocated = next;
        t->ticks = q;
    }
    t->ticks[t->info.steps] = (DemoTick){.ticks=tn_ticks, .ticks2=tn_ticks2,
        .rng=game_rnd_text->curr, .radio=rnd_stream_35B48C.curr, .look_mode=port_look_mode,
        .settings=(port_ai_best_weapon ? DEMO_AI_BEST_WEAPON : 0) |
                  (port_ct_nav ? DEMO_CT_NAV : 0) |
                  (port_highfps_fix ? DEMO_FAST : 0) | (port_smooth_fps ? DEMO_SMOOTH : 0) |
                  (port_mouselook ? DEMO_ADVANCED : 0) | (port_auto_targcam ? DEMO_TARGET_CAM : 0),
        .paused=game_paused};
    for (int i=0; i<SDL_arraysize(streams); i++) t->ticks[t->info.steps].seeds[i] = streams[i]->curr;
    game_replay_flag_c = demo_writing = 1;
}

/* Keep the existing DemoTick size and the full weapon mount id. */
unsigned demo_drive(unsigned controls)
{
    if (demo_reading) {
        const DemoTick *t=&demo_movie.tape.ticks[position];
        return demo_load_drive(t);
    }
    if (demo_writing) {
        DemoTick *t=&demo_record.ticks[demo_record.info.steps];
        demo_store_drive(t,controls);
    }
    return controls;
}

/* An arms pack can move both the muzzle and the aim point according to
 * display geometry. Replay those resolved coordinates on any display. */
int demo_weapon(int aim, long mount, long *x, long *y, long *z)
{
    if (!demo_reading && !demo_writing) return 0;
    DemoTick *t = demo_reading ? &demo_movie.tape.ticks[position] : &demo_record.ticks[demo_record.info.steps];
    int32_t *p = aim ? t->aim : t->muzzle;
    if (demo_reading) {
        if (!(t->mount & (1u<<aim)) || (t->mount>>8)!=(unsigned)mount) return 0;
        *x = p[0]; *y = p[1]; *z = p[2];
    } else {
        p[0] = *x; p[1] = *y; p[2] = *z;
        t->mount |= ((unsigned)mount<<8) | (1u<<aim);
    }
    return 1;
}

int demo_look(int *turn, int *look, int head)
{
    if (demo_reading) {
        DemoTick *t = &demo_movie.tape.ticks[position];
        *turn = t->turn;
        *look = t->look;
        return t->head&1;
    }
    if (demo_writing) {
        DemoTick *t = &demo_record.ticks[demo_record.info.steps];
        t->turn = *turn;
        t->look = *look;
        t->head = (t->head&~1) | !!head;
        /* Save the states sampled by this physics tick, even if an input
         * event arrived between demo_begin_tick and CtrlApplySlots. */
        t->look_mode = (t->look_mode&12) | port_look_mode;
        if (port_run_held) t->settings |= DEMO_RUN;
        else t->settings &= ~DEMO_RUN;
    }
    return head;
}

void demo_end_tick(void)
{
    if (demo_reading) {
        game_replay_flag_d = demo_reading = 0;
        position++;
        if (replay_desync && !mismatches++)
            port_log("TN.REC physics mismatch at step %u, expected %ld got %ld\n",position,replay_check,phys_checksum);
        if (position%500==0 || position == demo_movie.tape.info.steps)
            port_log("TN.REC step %u time %lu, %u physics mismatches\n",position,game_time,mismatches);
        replay_desync = 0;
    }
    if (demo_writing) {
        DemoTape *t = &demo_record;
        game_replay_flag_c = demo_writing = 0;
        t->ticks[t->info.steps].end = t->info.bytes;
        if (failed || !demo_valid_tick(t,t->info.steps)) {
            port_log("TN.REC stopped at invalid step %u\n", t->info.steps);
            failed = 1;
            t->info.bytes = t->info.steps ? t->ticks[t->info.steps-1].end : DEMO_HEADER;
            return;
        }
        t->info.steps++;
    }
}
