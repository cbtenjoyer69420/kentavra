/* External PBA pose expansion for both live and recorded views. The
 * animation state stays in the original 16 joints. Derive the extra joints
 * in world space before projection, lighting and segment depth sorting. */
#include "pba_pose.h"
#include <math.h>
#include <string.h>

typedef g3s_vector Vec;

static Vec shift(Vec p, Vec d, double amount)
{
    return (Vec){p.x + (fix)(d.x * amount), p.y + (fix)(d.y * amount), p.z + (fix)(d.z * amount)};
}

static Vec delta(Vec a, Vec b)
{
    return (Vec){a.x - b.x, a.y - b.y, a.z - b.z};
}

static double dot(Vec a, Vec b)
{
    return (double)a.x*b.x + (double)a.y*b.y + (double)a.z*b.z;
}

/* Bend a joint toward pole while preserving the original two bone lengths.
 * The native pose can also be straight, very low detail or fully folded. */
static Vec bend(Vec root, Vec end, Vec pole, Vec upper, Vec lower)
{
    Vec axis = delta(end, root);
    double len2 = dot(axis, axis);
    if (len2 < 1) return shift(root, axis, 0.5);
    double a2 = dot(upper, upper), b2 = dot(lower, lower);
    double t = (len2 + a2 - b2) / (2 * len2);
    if (t < 0 || t > 1) return shift(root, axis, 0.5);
    Vec m = shift(root, axis, t);
    Vec across = shift(pole, axis, -dot(pole, axis) / len2);
    double p2 = dot(across, across), h2 = a2 - t*t*len2;
    return p2 > 1 && h2 > 0 ? shift(m, across, sqrt(h2 / p2)) : m;
}

/* Both visual rigs use the same native footfall, including turns, crouches,
 * flight and the ankle positions stored in a replay. The crab ends in a
 * point instead of a separate boot. Move the ankle out to the wider track
 * and carry its clearance across the terrain to the point of contact. */
static PbaLeg walker_leg(const Vec *src, int side, int rear, Vec forward, Vec across,
                         int crab, fix boot, fix (*ground)(fix,fix))
{
    int driver=side^rear;
    double sign=side ? 1 : -1;
    Vec hip=src[6+side], root, end;
    Vec pole=rear ? delta((Vec){0},forward) : forward;
    Vec upper=delta(src[4+driver],src[6+driver]);
    Vec lower=delta(src[2+driver],src[4+driver]);
    if (!rear) {
        root=shift(hip,forward,.20);
        end=shift(src[2+side],forward,.50);
    } else {
        root=shift(shift(hip,forward,-.22),across,.08*sign);
        Vec step=delta(src[2+driver],src[6+driver]);
        end=shift(shift(shift(root,step,1),forward,-.40),across,.36*sign);
    }
    if (crab) {
        /* Fixed socket and link dimensions in shoulder spans. Only the
         * leg geometry changes. Never move the pelvis or steer the hull. */
        double span=sqrt(dot(across,across));
        root=shift(shift(root,across,sign*(rear ? .50 : .68)),forward,rear ? -.22 : -.18);
        root.y-=(fix)(span*(rear ? .08 : .16));
        end=shift(end,across,sign*(rear ? .95 : 1.38));
        end.y+=boot;
        Vec ankle=src[2+driver];
        if (ground && (unsigned)end.z<0x2000000 && (unsigned)end.x<0x2000000 &&
            (unsigned)ankle.z<0x2000000 && (unsigned)ankle.x<0x2000000) {
            double dz=(double)ground(end.z,end.x)-ground(ankle.z,ankle.x);
            if (fabs(dz)<span*.65) end.y-=(fix)dz;
        }
        pole=shift(pole,across,sign*1.65);
        /* Leave knee travel at the native runner's longest lateral step. */
        upper=shift((Vec){0},across,1.13);
        lower=shift((Vec){0},across,1.34);
    }
    return (PbaLeg){root,bend(root,end,pole,upper,lower),end};
}

void port_pba_crab_legs(PbaLeg out[4], const Vec *src, fix boot, fix (*ground)(fix,fix))
{
    Vec across=delta(src[11],src[10]);
    across.y=0;
    Vec forward={-across.z,0,across.x};
    for (int i=0;i<4;i++)
        out[i]=walker_leg(src,i/2,i%2,forward,across,1,boot,ground);
}

static void legs(Vec *j, Vec *rear, const Vec *src, Vec forward, Vec across)
{
    for (int side=0;side<2;side++) {
        PbaLeg front=walker_leg(src,side,0,forward,across,0,0,NULL);
        PbaLeg hind=walker_leg(src,side,1,forward,across,0,0,NULL);
        j[6+side]=front.hip;
        j[4+side]=front.knee;
        j[2+side]=front.foot;
        j[side]=shift(src[side],forward,.50);
        rear[6+side]=hind.hip;
        rear[4+side]=hind.knee;
        rear[2+side]=hind.foot;
        int other=side^1;
        rear[side]=shift(hind.foot,delta(src[other],src[2+other]),1);
    }
}

/* A second shoulder girdle below the first. Splay the elbows out and
 * keep the lower hands forward of the hips as the upper arms aim. */
static void arms(Vec *lower, const Vec *src, Vec forward, Vec across)
{
    for (int side = 0; side < 2; side++) {
        double sign = side ? 1 : -1;
        Vec shoulder = src[10+side], elbow = src[12+side], wrist = src[14+side];
        Vec up = delta(shift(shoulder, across, -0.50*sign), src[8]);
        Vec root = shift(shift(shoulder, up, -0.48), forward, -0.10);
        Vec hand = shift(root, delta(wrist, shoulder), 0.66);
        hand = shift(shift(hand, forward, 0.20), across, 0.44*sign);
        Vec pole = shift(shift((Vec){0}, across, sign), forward, -0.7);
        lower[side] = root;
        lower[2+side] = bend(root, hand, pole, delta(elbow, shoulder), delta(wrist, elbow));
        lower[4+side] = hand;
    }
}

int port_pba_pose(PbaPose *out, const Skel *src, const PbaSpec *kit)
{
    int four_legs = pba_legs(kit) == 4, four_arms = pba_arms(kit) == 4;
    if ((!four_legs && !four_arms) || src->type != 2 || src->njoint != PBA_JOINTS ||
        src->nseg != PBA_SEGMENTS || src->n3 < 5) return 0;
    const Vec *j = src->joint;
    Vec across = delta(j[11], j[10]);
    /* Skeleton coordinates are (world Y, -world Z, world X). */
    Vec forward = {-across.z, 0, across.x};
    out->sk = *src;
    out->sk.joint = out->joint;
    out->sk.seg = out->seg;
    memcpy(out->joint, j, PBA_JOINTS * sizeof *j);
    memcpy(out->seg, src->seg, PBA_SEGMENTS * sizeof *src->seg);
    if (four_legs) {
        legs(out->joint, out->joint + PBA_JOINTS, j, forward, across);
        out->sk.njoint += 8;
    }
    int arm_start = out->sk.njoint;
    if (four_arms) {
        arms(out->joint + arm_start, j, forward, across);
        out->sk.njoint += 6;
    }
    /* Reuse the already locked part models, normals, flags and palette.
     * New indices are only for drawing. Gameplay hooks keep their IDs. */
    for (int i = 0; i < PBA_SEGMENTS; i++) {
        SkSeg s = src->seg[i];
        out->art_joint[i] = s.j0;
        if (s.j0 == 9 && s.j1 == 8) continue;
        int leg = s.j0 >= 2 && s.j0 <= 7 && s.j1 == s.j0 - 2;
        int arm = s.j0 >= 10 && s.j0 <= 13 && s.j1 == s.j0 + 2;
        if (!leg && !arm) return 0;
        if (!(leg ? four_legs : four_arms)) continue;
        int k = out->sk.nseg++;
        out->art_joint[k] = s.j0 + PBA_JOINTS;
        int offset = leg ? PBA_JOINTS : arm_start - 10;
        s.j0 += offset;
        s.j1 += offset;
        out->seg[k] = s;
    }
    return 1;
}

static unsigned little16(const unsigned char *p)
{
    return p[0] | (unsigned)p[1] << 8;
}

int port_pba_decode_jets(PbaJets *out, const unsigned char *p, unsigned size)
{
    out->count = 0;
    if (!p || size < 5 || memcmp(p, "KJT1", 4) || p[4] > PBA_JETS || size != 5u + 6u*p[4]) return 0;
    for (int i = 0; i < p[4]; i++)
        for (int d = 0; d < 3; d++) {
            int v = (int16_t)little16(p + 5 + i*6 + d*2);
            if (v < -400 || v > 400) return 0;
            out->offset[i][d] = v;
        }
    out->count = p[4];
    return 1;
}

/* KRG1 is a counted, parent-before-child tree, followed by a loop of
 * timed local offsets. Only set period (the ready flag) after validation. */
int port_pba_decode(PbaRig *r, const unsigned char *p, unsigned size)
{
    memset(r, 0, sizeof *r);
    if (!p || size < 6 || memcmp(p, "KRG1", 4)) return 0;
    int n = p[4], keys = p[5], total = 0, visible = 0;
    if (!n || n > PBA_NODES || !keys || keys > PBA_KEYS ||
        size != 6u + 26u*n + keys*(2u + 6u*n)) return 0;
    p += 6;
    for (int i = 0; i < n; i++, p += 26) {
        int part = p[1] & 15;
        if (p[0] > i || (p[1] && (p[1] >= 32 || part < 2 || part == 8 ||
                                  part > 13 || p[1] == 25))) return 0;
        r->parent[i] = p[0];
        r->art[i] = p[1];
        visible |= p[1];
    }
    if (!visible) return 0;
    for (int k = 0; k < keys; k++) {
        unsigned ms = little16(p);
        if (ms < 20 || ms > 10000) return 0;
        p += 2;
        total += ms;
        r->duration[k] = ms;
        for (int i = 0; i < n; i++)
            for (int d = 0; d < 3; d++, p += 2) {
                int v = (int16_t)little16(p);
                if (v < -400 || v > 400) return 0;
                r->offset[k][i][d] = (int16_t)v;
            }
    }
    r->nodes = n;
    r->keys = keys;
    r->period = total;
    return 1;
}

int port_pba_animate(PbaPose *out, const Skel *src, const PbaRig *r, unsigned time_ms)
{
    return port_pba_layers(out, src, r, time_ms, NULL, 0);
}

static int current_key(const PbaRig *r, unsigned time_ms, double *t)
{
    unsigned time = time_ms % r->period;
    int k = 0;
    while (time >= r->duration[k]) time -= r->duration[k++];
    *t = (double)time / r->duration[k];
    return k;
}

int port_pba_layers(PbaPose *out, const Skel *src, const PbaRig *r, unsigned time_ms,
                    const PbaRig *arms, unsigned arms_time)
{
    if (!r || !r->period || src->type != 2 || src->njoint != PBA_JOINTS ||
        src->nseg != PBA_SEGMENTS || src->n3 < 5) return 0;
    Vec across = delta(src->joint[11], src->joint[10]);
    across.y = 0;
    double span = sqrt(dot(across, across));
    if (span < 1 || span > 65536) return 0;
    Vec forward = {-across.z, 0, across.x};
    /* A weapon can animate the arms over a matching locomotion skeleton.
     * Preserve older full-body weapons when there is no compatible layer. */
    if (arms && (!arms->period || arms->nodes != r->nodes ||
                 memcmp(arms->parent, r->parent, r->nodes) || memcmp(arms->art, r->art, r->nodes)))
        return port_pba_animate(out, src, arms, arms_time);
    double t, u = 0;
    int k = current_key(r, time_ms, &t);
    int hand = arms ? current_key(arms, arms_time, &u) : 0;
    unsigned char branch[PBA_NODES+1] = {0};
    out->sk = *src;
    out->sk.joint = out->joint;
    out->sk.seg = out->seg;
    memcpy(out->joint, src->joint, PBA_JOINTS * sizeof(Vec));
    memcpy(out->seg, src->seg, PBA_SEGMENTS * sizeof(SkSeg));
    /* Preserve all 11 native callback slots and their world-space joints.
     * Only the added segments draw. No game records are mutated. */
    Vec *node = out->joint + PBA_JOINTS;
    node[0] = src->joint[8];
    out->sk.njoint += 1 + r->nodes;
    for (int i = 0; i < r->nodes; i++) {
        double off[3];
        branch[i+1] = arms && ((r->art[i] & 15) >= 10 || branch[r->parent[i]]);
        const PbaRig *layer = branch[i+1] ? arms : r;
        int key = branch[i+1] ? hand : k, next = (key+1) % layer->keys;
        double f = branch[i+1] ? u : t;
        for (int d = 0; d < 3; d++)
            off[d] = (layer->offset[key][i][d]*(1-f) + layer->offset[next][i][d]*f) / 100.0;
        Vec root = node[r->parent[i]];
        Vec end = shift(shift(root, across, off[0]), forward, off[1]);
        end.y -= (fix)(span * off[2]);
        node[i+1] = end;
        if (!r->art[i] || (end.x == root.x && end.y == root.y && end.z == root.z)) continue;
        int j = 0;
        while (j < PBA_SEGMENTS && src->seg[j].j0 != (r->art[i] & 15)) j++;
        if (j == PBA_SEGMENTS) return 0;
        int slot = out->sk.nseg++;
        SkSeg s = src->seg[j];
        s.j0 = PBA_JOINTS + r->parent[i];
        s.j1 = PBA_JOINTS + i + 1;
        out->seg[slot] = s;
        out->art_joint[slot] = r->art[i];
    }
    return out->sk.nseg > PBA_SEGMENTS;
}

const PbaRig *pba_reaction_at(const PbaReaction *r, unsigned now, unsigned *local)
{
    const PbaRig *rig = r->rig;
    unsigned elapsed = now - r->start;
    if (!rig || elapsed >= (unsigned)rig->period) return NULL;
    *local = elapsed;
    return rig;
}

int pba_react(PbaReaction *r, const PbaCycle *events, int event, unsigned now)
{
    if ((unsigned)event >= PBA_EVENTS) return 0;
    if (event >= PBA_FIRE1 && event <= PBA_FIRE4 && !events[event].count)
        event = PBA_FIRE;
    const PbaCycle *pool = &events[event];
    if (!pool->count) return 0;
    unsigned t;
    if (pba_reaction_at(r,now,&t) &&
        r->event == PBA_HURT && event < PBA_HURT) return 0;
    r->event = event;
    r->start = now;
    r->rig = pool->clip[r->next[event]++ % pool->count];
    return 1;
}
