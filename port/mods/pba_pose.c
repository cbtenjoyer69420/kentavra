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

/* Pairs of toe, ankle, knee and hip. The hind foot on a given side
 * follows the opposite forefoot, giving a diagonal gait without a clock.
 * Offset the feet more than the hips so the torso stays connected. */
static void legs(Vec *j, Vec *rear, const Vec *src, Vec forward, Vec across)
{
    for (int side = 0; side < 2; side++) {
        int other = side ^ 1;
        double sign = side ? 1 : -1;
        Vec hip = src[6+side], front = shift(hip, forward, 0.20);
        Vec foot = shift(src[2+side], forward, 0.50);
        j[6+side] = front;
        j[4+side] = bend(front, foot, forward, delta(src[4+side], hip), delta(src[2+side], src[4+side]));
        j[2+side] = foot;
        j[side] = shift(src[side], forward, 0.50);

        Vec root = shift(shift(hip, forward, -0.22), across, 0.08*sign);
        Vec step = delta(src[2+other], src[6+other]);
        Vec hind = shift(shift(shift(root, step, 1), forward, -0.40), across, 0.36*sign);
        Vec back = delta((Vec){0}, forward);
        rear[6+side] = root;
        rear[4+side] = bend(root, hind, back, delta(src[4+other], src[6+other]),
                            delta(src[2+other], src[4+other]));
        rear[2+side] = hind;
        rear[side] = shift(hind, delta(src[other], src[2+other]), 1);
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
