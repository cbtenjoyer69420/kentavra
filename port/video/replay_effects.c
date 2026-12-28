/* Freeze the draw inputs for a single instant. Replay never spawns an
 * explosion or advances a particle system. It projects the recorded state
 * with the normal depth, terrain clipping and palette paths. */
#include <string.h>
#include "g6_c.h"
#include "res.h"
#include "mapedge.h"
#include "replays.h"
#include "projectiles.h"

static const ReplayEffects *drawing;
static uint32_t line_seed[64];
static unsigned char seeded[64];

/* Record each group's initial line-pair state, since sorting groups by
 * camera depth can change the order of calls to RndRange. */
void replay_particle_lines(long g)
{
    if ((unsigned long)g >= 64) return;
    if (drawing)
        game_rnd_text->curr = drawing->line_seed[g];
    else if (!port_s3d_on && replay_wanted()) {
        line_seed[g] = game_rnd_text->curr;
        seeded[g] = 1;
    }
}

static void save_particles(ReplayEffects *fx)
{
    if (ptc_ngroups < 1 || ptc_ngroups > 64) return;
    /* ptc_nparts can still be the cursor before the last allocation. */
    long n = ptc_start[ptc_ngroups];
    if (n < 1 || n > 1024) return;
    fx->n_groups = ptc_ngroups;
    fx->n_parts = n;
    memcpy(fx->particles,ptc_parts,n*sizeof(Particle));
    memcpy(fx->groups,ptc_groups,ptc_ngroups*sizeof(PtcGroup));
    memcpy(fx->angles,ptc_angles,ptc_ngroups*sizeof(PtcAngles));
    for (int g=0; g<ptc_ngroups; g++) {
        fx->colors[g] = ptc_motion[g].color;
        fx->start[g] = ptc_start[g];
        fx->line_seed[g] = seeded[g] ? line_seed[g] : fx->seed;
    }
    fx->start[ptc_ngroups] = ptc_start[ptc_ngroups];
}

void replay_effects_save(ReplayEffects *fx)
{
    memset(fx,0,sizeof *fx);
    fx->time = game_time;
    fx->seed = game_rnd_text->curr;
    save_particles(fx);
    memset(seeded,0,sizeof seeded);
    for (int id=1; id<GAME_MAX_ENTITIES; id++) {
        const GameEntity *e = &game_entities[id];
        if (!e->active || e->slot < 0) continue;
        ReplayEffect *v = fx->entity+id;
        v->pitch = e->f1d;
        v->bank = e->f1f;
        if (e->cls==0) v->variant = game_cls0[e->slot][6];
        if (e->cls==4) v->variant = game_cls4[e->slot][0x78];
        if (e->cls!=5 && e->cls!=6) continue;
        v->slot = e->slot;
        if (e->cls==5) {
            /* fire_lob enters the grid. fire_ray only moves the ray's
             * collision record and spawns independent visible effects. */
            v->flags = e->f05 ? SHOT_IN_GRID : SHOT_TRACE;
            v->a = *(short *)(game_cls5[e->slot]+6);
            continue;
        }
        const SfxObj *s = SFX_OBJ(e->slot);
        v->flags = s->flags;
        switch (e->type) {
        case 0x1c:
            v->a = s->seg.x;
            v->b = s->seg.y;
            v->c = s->seg.z;
            v->color = s->seg.color;
            break;
        case 0x1d: {
            long h = s->fx.handle;
            v->a = h>=0 && h<ptc_max_groups ? ptc_handles[h] : -1;
            break;
        }
        case 0x1f:
            v->a = s->fx.handle;
            v->b = s->fx.count;
            break;
        case 0x20:
            v->a = s->fly.image;
            break;
        case 0x21:
            v->a = s->fx.handle;
            if ((unsigned)v->a<RAGDOLL_N) {
                uchar *rd = ragdoll_recs[v->a];
                v->variant = *(long *)rd;
                memcpy(fx->bodies[v->a],rd+0xd1,sizeof fx->bodies[0]);
            }
            break;
        default: {
            const ActAnim *a = s->anim;
            if (!a || !(a->flags & 0x10)) break;
            v->frame_ref = a->frame_ref;
            v->frame = a->frame;
            v->frame_time = a->frame_time;
            v->last_time = a->last_time;
            v->next_time = a->next_time;
            break;
        }
        }
    }
    for (int b=1; b<8; b++) {
        if (!bolt_head[b]) continue;
        memcpy(fx->bolt_heads,bolt_head,sizeof bolt_head);
        memcpy(fx->segments,bolt_seg,sizeof bolt_seg);
        memcpy(fx->points,bolt_pt,sizeof bolt_pt);
        memcpy(fx->roots,bolt_root,sizeof bolt_root);
        fx->bolt = ff_bolt;
        memcpy(fx->bolt_pos,ff_bolt_pos,sizeof ff_bolt_pos);
        fx->bolt_time = ff_bolt_time;
        break;
    }
    port_pf_sync();
    for (int y=0; y<512; y++) {
        const uchar *p = PF_CELL(0,y);
        for (int x=0; x<512; x++,p+=3)
            if (*p & 0x40) fx->scorch[y][x>>3] |= 1u<<(x&7);
    }
}

/* The engine indexes its rendering pools by handle. Rebuild these in
 * scratch storage instead of changing the original heap allocations. */
static PtcGroup groups[64];
static Particle parts[1024];
static PtcAngles angles[64];
static PtcMotion motion[64];
static long starts[65], handles[64];
static ActAnim animations[PORT_CLS6_N];
static uchar old_cls6[sizeof port_cls6], old_bodies[sizeof ragdoll_recs];
static uchar old_marks[512][64];

static void load_particles(const ReplayEffects *fx)
{
    ptc_ngroups = ptc_nparts = 0;
    if (fx->n_groups>64 || fx->n_parts>1024 || fx->start[fx->n_groups]!=fx->n_parts) return;
    memcpy(groups,fx->groups,sizeof groups);
    memcpy(angles,fx->angles,sizeof angles);
    memcpy(parts,fx->particles,sizeof parts);
    for (int g=0; g<fx->n_groups; g++) {
        if (fx->start[g]>fx->start[g+1] || groups[g].mode>1) return;
        handles[g] = g;
        motion[g].color = fx->colors[g];
        starts[g] = fx->start[g];
        /* Draw type 2 dispatches once by particle kind. */
        if (groups[g].draw==2)
            for (int i=fx->start[g]; i<fx->start[g+1]; i++)
                if (parts[i].kind==2) return;
    }
    starts[fx->n_groups] = fx->n_parts;
    ptc_groups = groups;
    ptc_parts = parts;
    ptc_angles = angles;
    ptc_motion = motion;
    ptc_start = starts;
    ptc_handles = handles;
    ptc_ngroups = fx->n_groups;
    ptc_nparts = fx->n_parts;
}

/* The native bolt walker follows linked indices until it reaches a base.
 * Accept only finite, in-pool chains. */
static int valid_bolt(int b)
{
    if (b<=0 || b>=8 || !bolt_head[b]) return 0;
    int budget = 1024;
    for (int s=bolt_head[b]; s; s=bolt_seg[s].next) {
        int p = bolt_seg[s].tip;
        do {
            if (--budget<0 || (unsigned)p>=512) return 0;
            p = bolt_pt[p].link;
            if ((unsigned)p>=512) return 0;
        } while (p!=bolt_seg[s].base);
    }
    return 1;
}

static int live_pools;
void replay_effects_begin(const ReplayEffects *fx, int live)
{
    drawing = fx;
    game_time = fx->time;
    game_rnd_text->curr = fx->seed;
    live_pools = live;
    if (live) return;
    memcpy(old_cls6,port_cls6,sizeof old_cls6);
    memcpy(old_bodies,ragdoll_recs,sizeof old_bodies);
    load_particles(fx);
    memcpy(bolt_head,fx->bolt_heads,sizeof bolt_head);
    memcpy(bolt_seg,fx->segments,sizeof bolt_seg);
    memcpy(bolt_pt,fx->points,sizeof bolt_pt);
    memcpy(bolt_root,fx->roots,sizeof bolt_root);
    ff_bolt = valid_bolt(fx->bolt) ? fx->bolt : 0;
    memcpy(ff_bolt_pos,fx->bolt_pos,sizeof ff_bolt_pos);
    ff_bolt_time = fx->bolt_time;
    port_pf_sync();
    memset(old_marks,0,sizeof old_marks);
    for (int y=0; y<512; y++) {
        uchar *p = PF_CELL(0,y);
        for (int x=0; x<512; x++,p+=3) {
            unsigned bit = 1u<<(x&7);
            if (*p&0x40) old_marks[y][x>>3] |= bit;
            *p = (*p & ~0x40) | ((fx->scorch[y][x>>3]&bit) ? 0x40 : 0);
        }
    }
}

void replay_effects_end(void)
{
    if (!drawing) return;
    if (live_pools) { drawing = NULL; return; }
    for (int y=0; y<512; y++) {
        uchar *p = PF_CELL(0,y);
        for (int x=0; x<512; x++,p+=3)
            *p = (*p & ~0x40) | ((old_marks[y][x>>3]>>(x&7)&1)<<6);
    }
    memcpy(port_cls6,old_cls6,sizeof old_cls6);
    memcpy(ragdoll_recs,old_bodies,sizeof old_bodies);
    drawing = NULL;
}

static int bitmap_ref(uint32_t ref)
{
    Id id = REFID(ref);
    return id && id<=resDescMax && ResInUse(id) && ResType(id)==2 && ResIsCompound(id) &&
           (int)REFINDEX(ref)<ResNumRefs(id);
}

/* Rebuild the segment layout in vec3_2825DC using a local skeleton and
 * the actual 22 endpoints and 11 normal vectors captured at this instant. */
static int body(const ReplayEffects *fx, const ReplayEffect *v)
{
    if ((unsigned)v->a>=RAGDOLL_N || v->variant>10) return 0;
    uchar *rd = ragdoll_recs[v->a], *sk = rd+13;
    int type = v->variant;
    if (!ResExtract(type==6 || type==7 || type==9 ? 0x375 : 0x374,sk) || sk[1]>11) return 0;
    *(long *)rd = type;
    rd[4] = 3;
    sk[2] = 22;
    sk[3] = 11;
    *(uchar **)(sk+8) = rd+0x21;
    for (int j=0; j<sk[1]; j++) {
        uchar *seg = rd+0x21+16*j;
        seg[0] = 2*j;
        seg[1] = 2*j+1;
        seg[2] = j;
        uint32_t *ref = (uint32_t *)(seg+4);
        *ref = (*ref+type*7+0x320)<<16;
    }
    memcpy(rd+0xd1,fx->bodies[v->a],sizeof fx->bodies[0]);
    return 1;
}

int replay_effect_model(const ReplayEffects *fx, const ReplayUnit *u, void *entity)
{
    GameEntity *e = entity;
    const ReplayEffect *v = fx->entity+u->id;
    if (!v->slot || u->type>=0x80) return 0;
    *e = (GameEntity){.active=1,.cls=u->cls,.type=u->type,.slot=v->slot};
    if (u->cls==5) {
        if (v->slot>=0x50 || u->type>=0x22 ||
            !projectile_visible(v->flags,ord_table[u->type].ray)) {
            e->active=0;
            return 0;
        }
        uchar *shot = game_cls5[v->slot];
        memset(shot,0,0x1e);
        *(short *)shot = u->id;
        if ((unsigned)v->a<GAME_MAX_ENTITIES) *(short *)(shot+6) = v->a;
        return 1;
    }
    if (u->cls!=6 || u->type>0x21) return 0;
    SfxObj *s = SFX_OBJ(v->slot);
    memset(s,0,sizeof *s);
    s->ent = u->id;
    s->flags = v->flags;
    switch (u->type) {
    case 0x1c:
        s->seg.x = v->a;
        s->seg.y = v->b;
        s->seg.z = v->c;
        s->seg.color = v->color;
        break;
    case 0x1d:
        if (v->a<0 || v->a>=ptc_ngroups) return 0;
        s->fx.handle = v->a;
        break;
    case 0x1f:
        if (!valid_bolt(v->a) || (unsigned)v->b>255) return 0;
        s->fx.handle = v->a;
        s->fx.count = v->b;
        break;
    case 0x20:
        s->fly.image = (unsigned)v->a<256 && bitmap_ref(ff_res_tab[v->a]) ? v->a : -1;
        break;
    case 0x21:
        if (!body(fx,v)) return 0;
        s->fx.handle = v->a;
        break;
    default: {
        if (!bitmap_ref(v->frame_ref)) return 0;
        ActAnim *a = animations+v->slot;
        *a = (ActAnim){.frame_ref=v->frame_ref,.frame=v->frame,.frame_time=v->frame_time,
                       .last_time=v->last_time,.next_time=v->next_time,.flags=0x10};
        s->anim = a;
        break;
    }
    }
    return 1;
}
