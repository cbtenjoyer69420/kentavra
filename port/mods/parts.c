#include "parts.h"
#include <math.h>
#include <string.h>

static unsigned word(const unsigned char *p) { return p[0] | p[1] << 8; }

static PartVec add(PartVec a, PartVec b)
{
    return (PartVec){a.x+b.x, a.y+b.y, a.z+b.z};
}

static PartVec mul(PartVec v, double k)
{
    return (PartVec){v.x*k,v.y*k,v.z*k};
}

static PartVec sub(PartVec a, PartVec b) { return add(a,mul(b,-1)); }
static double dot(PartVec a, PartVec b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
static double length(PartVec a) { return sqrt(dot(a,a)); }
static PartVec unit(PartVec a) { return mul(a,1/fmax(.00001,length(a))); }
static PartVec cross(PartVec a, PartVec b)
{
    return (PartVec){a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};
}

static PartVec rest_axis(const unsigned char *track, int d)
{
    const unsigned char *p = track+6+d*2;
    return (PartVec){(int16_t)word(p)/10000., (int16_t)word(p+6)/10000., (int16_t)word(p+12)/10000.};
}

/* Find the middle of the toe's contact patch in the standing pose. The
 * knee socket is the origin of the lower sprite, not its centre. */
static PartVec contact(const unsigned char *p, const unsigned char *track, int scale)
{
    PartVec x=rest_axis(track,0), y=rest_axis(track,1), z=rest_axis(track,2);
    PartVec tip={0};
    double bottom=1000;
    int total=0, count=word(p);
    for (int pass=0; pass<2; pass++) {
        const unsigned char *v=p+2;
        for (int i=0;i<count;i++,v+=6) {
            PartVec q=add(add(mul(x,(int8_t)v[0]),mul(y,(int8_t)v[1])),mul(z,(int8_t)v[2]));
            if (!pass) bottom=fmin(bottom,q.z);
            else if (q.z<=bottom+1) {
                tip=add(tip,q);
                total++;
            }
        }
    }
    tip=mul(tip,1./total);
    tip.z=bottom;
    return mul(tip,1./scale);
}

/* KSP1 images are tightly cropped RGB + depth. A depth byte of zero is
 * transparent, 128 is at the joint, larger values are nearer the camera. */
int parts_decode(PartSet *set, const unsigned char *p, size_t size, const PbaRig *base)
{
    set->nodes = 0;
    if (!base || !base->period || !p || size < 8 || size > 34*1024*1024 ||
        memcmp(p, "KSP1", 4) || p[4] != base->nodes || p[5] != PART_VIEWS) return 0;
    set->scale = word(p+6);
    if (set->scale < 8 || set->scale > 128) return 0;
    p += 8;
    size -= 8;
    for (int i = 0; i < base->nodes; i++) {
        if (!size || *p > 2) return 0;
        set->flags[i] = *p++;
        size--;
        for (int l = 0; l < PART_LEVELS; l++) {
            for (int j = 0; j < PART_VIEWS; j++) {
                if (size < 8) return 0;
                int w = word(p), h = word(p+2);
                int x = (int16_t)word(p+4), y = (int16_t)word(p+6);
                if (!w || !h || w > PART_SIZE || h > PART_SIZE ||
                    x < -PART_SIZE || x > PART_SIZE || y < -PART_SIZE || y > PART_SIZE) return 0;
                size_t bytes = 8 + 4*w*h;
                if (bytes > size) return 0;
                set->image[i][l][j] = (PartImage){p+8, x, y, w, h};
                p += bytes;
                size -= bytes;
            }
        }
    }
    set->gait_keys = 0;
    set->legs = 0;
    if (size) {
        /* Optional KGA1: one rest sample followed by four directional
         * sequences per articulated joint, each sample twelve int16s. */
        if (size < 5 || memcmp(p, "KGA1", 4) || !p[4] || p[4] > PBA_KEYS) return 0;
        set->gait_keys = p[4];
        size_t bytes = 24*(1+4*set->gait_keys);
        p += 5;
        size -= 5;
        for (int i = 0; i < base->nodes; i++) {
            if (set->flags[i] != 2) continue;
            if (size < bytes+2) return 0;
            set->gait[i] = p;
            size_t length = bytes+2+6*word(p+bytes);
            if (length > size || length == bytes+2) return 0;
            int parent=base->parent[i]-1;
            if (parent>=0 && set->flags[parent]==2) {
                if (set->legs<4) {
                    set->knee[set->legs]=i;
                    set->tip[set->legs]=contact(p+bytes,p,set->scale);
                }
                set->legs++;
            }
            p += length;
            size -= length;
        }
        if (size) return 0;
    }
    set->nodes = base->nodes;
    return 1;
}

static void put(PartCanvas *out, const unsigned char *p, int k, int depth)
{
    int z = depth + p[3]-128;
    if (!p[3] || z < out->z[k]) return;
    out->z[k] = z;
    out->rgba[k] = 0xff000000u | p[0] | p[1]<<8 | p[2]<<16;
}

static void paste(PartCanvas *out, const PartImage *part, int x, int y, int depth, double roll)
{
    if (fabs(roll) > .001) {
        /* From the side a raised barrel turns in the screen plane. Sample
         * backwards about the socket to avoid holes in the low-res version. */
        double c = cos(roll), s = sin(roll);
        double cx = part->x + .5*part->w, cy = part->y + .5*part->h;
        double ex = .5*(fabs(c)*part->w + fabs(s)*part->h);
        double ey = .5*(fabs(c)*part->h + fabs(s)*part->w);
        x += PART_SIZE/2;
        y += PART_SIZE/2;
        int left = fmax(0, floor(x+c*cx-s*cy-ex));
        int right = fmin(PART_SIZE, ceil(x+c*cx-s*cy+ex));
        int top = fmax(0, floor(y+s*cx+c*cy-ey));
        int bottom = fmin(PART_SIZE, ceil(y+s*cx+c*cy+ey));
        for (int j = top; j < bottom; j++)
            for (int i = left; i < right; i++) {
                int a = (int)floor(c*(i+.5-x)+s*(j+.5-y))-part->x;
                int b = (int)floor(c*(j+.5-y)-s*(i+.5-x))-part->y;
                if ((unsigned)a < (unsigned)part->w && (unsigned)b < (unsigned)part->h)
                    put(out, part->pixels+4*(b*part->w+a), j*PART_SIZE+i, depth);
            }
        return;
    }
    x += part->x + PART_SIZE/2;
    y += part->y + PART_SIZE/2;
    for (int j = 0; j < part->h; j++) {
        if ((unsigned)(y+j) >= PART_SIZE) continue;
        const unsigned char *p = part->pixels + j*part->w*4;
        for (int i = 0; i < part->w; i++, p += 4) {
            if (!p[3] || (unsigned)(x+i) >= PART_SIZE) continue;
            put(out, p, (y+j)*PART_SIZE + x+i, depth);
        }
    }
}

static const double step = 0.39269908169872415; /* 22.5 degrees */

/* Each sample is a local offset correction and a row-major rotation.
 * Interpolate the four source walks at the editable clip's current phase. */
static void limb(const unsigned char *track, int keys, int k, int next, double f,
                 const PartView *v, double off[3], double s, double c, double t, double u,
                 double projection[9])
{
    double m[12] = {0};
    if (!keys) {
        for (int d = 0; d < 12; d++) m[d] = (int16_t)word(track+2*d);
    } else {
        double x = fabs(v->stride_x), y = fabs(v->stride_y);
        double sideways = x+y > 0 ? x/(x+y) : 0;
        for (int axis = 0; axis < 2; axis++) {
            double w = axis ? sideways : 1-sideways;
            if (!w) continue;
            int dir = axis ? (v->stride_x < 0 ? 2 : 3) : (v->stride_y < 0 ? 1 : 0);
            const unsigned char *p = track + 24*(1+dir*keys);
            for (int d = 0; d < 12; d++, p += 2)
                m[d] += w*((1-f)*(int16_t)word(p+24*k) + f*(int16_t)word(p+24*next));
        }
        for (int d = 0; d < 3; d++) off[d] += m[d];
    }

    for (int j = 0; j < 3; j++) {
        double x = m[3+j]/10000., y = m[6+j]/10000., z = m[9+j]/10000.;
        projection[j] = -c*x+s*y;
        projection[3+j] = (s*x+c*y)*t-u*z;
        projection[6+j] = (s*x+c*y)*u+t*z;
    }
}

/* A two-pixel footprint covers adjacent depth samples even at 45 degrees.
 * Keep the depth test per pixel so legs pass behind the shell and claws. */
static void surface(PartCanvas *out, const unsigned char *p, const double m[9],
                    double x, double y, double depth, double perspective)
{
    int count = word(p);
    for (p += 2; count--; p += 6) {
        int a = (int8_t)p[0], b = (int8_t)p[1], c = (int8_t)p[2];
        double near=depth+a*m[6]+b*m[7]+c*m[8];
        double zoom=1/fmax(.4,1-near*perspective);
        int col = (int)(PART_SIZE/2-.5+(x+a*m[0]+b*m[1]+c*m[2])*zoom);
        int row = (int)(PART_SIZE/2-.5+(y+a*m[3]+b*m[4]+c*m[5])*zoom);
        if ((unsigned)col >= PART_SIZE-1 || (unsigned)row >= PART_SIZE-1) continue;
        int z = (int)near;
        uint32_t color = 0xff000000u | p[3] | p[4]<<8 | p[5]<<16;
        int pos = row*PART_SIZE+col;
        for (int i = 0; i < 2; i++, pos += PART_SIZE)
            for (int j = pos; j <= pos+1; j++)
                if (out->z[j] <= z) {
                    out->z[j] = z;
                    out->rgba[j] = color;
                }
    }
}

/* Skin each depth sprite onto the same endpoints as the PBA renderer.
 * Scale along the bone only. Socket thickness and the authored twist stay
 * intact when fitting the crab artwork to the game's segment lengths. */
static void draw_link(PartCanvas *out, const PartSet *set, const PartWalk *walk,
                      int i, PartVec pivot, PartVec end, PartVec rest)
{
    PartVec link=sub(end,pivot);
    double scale=length(link)/fmax(.001,length(rest));
    PartVec a=unit(rest), b=unit(link), v=cross(a,b);
    double k=1/fmax(.0001,1+dot(a,b));
    double m[9];
    for (int d=0;d<3;d++) {
        PartVec axis=rest_axis(set->gait[i],d);
        axis=add(axis,mul(a,dot(axis,a)*(scale-1)));
        PartVec t=cross(v,axis);
        axis=add(add(axis,t),mul(cross(v,t),k));
        for (int r=0;r<3;r++) m[3*r+d]=dot(walk->screen[r],axis);
    }
    pivot=mul(pivot,set->scale);
    surface(out,set->gait[i]+24*(1+4*set->gait_keys),m,
            dot(walk->screen[0],pivot),dot(walk->screen[1],pivot),
            dot(walk->screen[2],pivot),walk->perspective);
}

/* Snap camera and anchor projection together. Even a foreshortened part
 * pointing straight at the eye retains its silhouette and its depth. */
int parts_compose(PartCanvas *out, const PartSet *set, const PbaRig *base,
                  const PbaRig *clip, unsigned ms, const PartView *v)
{
    if (!set || !set->nodes || !base || !clip || !clip->period ||
        set->nodes != base->nodes || set->nodes != clip->nodes ||
        memcmp(base->parent, clip->parent, set->nodes) ||
        memcmp(base->art, clip->art, set->nodes)) return 0;
    int angle = (int)lround(v->angle/step) & 15;
    int level = (int)lround(fmax(0, fmin(2, v->elevation/step)));
    double s = sin(angle*step), c = cos(angle*step);
    double t = sin(level*step), u = cos(level*step);
    double sa = sin(v->aim), ca = cos(v->aim), sp = sin(v->pitch), cp = cos(v->pitch);
    /* Transform the camera into the articulated weapon's local axes. */
    double lateral = s*ca-c*sa, forward = c*ca+s*sa;
    int gun_angle = (int)lround(atan2(lateral*u,forward*u*cp+t*sp)/step) & 15;
    double altitude = asin(fmax(-1,fmin(1,t*cp-forward*u*sp)));
    int gun_level = (int)lround(fmax(0,fmin(2,altitude/step)));
    double roll = atan2(-sp*lateral, cp*u+sp*forward*t);
    double node[PBA_NODES+1][3] = {{0}};
    int k = 0;
    ms %= clip->period;
    while (ms >= clip->duration[k]) ms -= clip->duration[k++];
    double f = (double)ms/clip->duration[k];
    int next = (k+1)%clip->keys;
    const PartWalk *walk=set->legs==4 ? v->walk : NULL;
    memset(out->rgba, 0, sizeof out->rgba);
    memset(out->z, 0x80, sizeof out->z);
    for (int i = 0; i < set->nodes; i++) {
        int parent = clip->parent[i], aim = set->flags[i] == 1;
        double off[3];
        for (int d = 0; d < 3; d++)
            off[d] = clip->offset[k][i][d]*(1-f) + clip->offset[next][i][d]*f;
        double projection[9];
        int moving = set->flags[i] == 2 && set->gait_keys;
        if (moving && !walk) {
            int keys = (unsigned)clip->keys == set->gait_keys ? clip->keys : 0;
            limb(set->gait[i], keys, k, next, f, v, off, s, c, t, u, projection);
        } else if (!moving && set->flags[i] == 2) {
            double stride = off[1] - base->offset[0][i][1];
            off[0] += stride*v->stride_x;
            off[1] += stride*(v->stride_y-1);
        }
        /* Each aiming subtree rotates about its socket, independently
         * of the chassis. Keep child pivots glued to their parent. */
        if (aim && parent && set->flags[parent-1] == 1) {
            double forward = cp*off[1]-sp*off[2];
            off[2] = sp*off[1]+cp*off[2];
            off[1] = ca*forward-sa*off[0];
            off[0] = sa*forward+ca*off[0];
        }
        double *p = node[i+1];
        for (int d = 0; d < 3; d++)
            p[d] = node[parent][d] + off[d]*set->scale/100.;
        double near = p[0]*s+p[1]*c;
        if (moving) {
            if (walk) continue;
            surface(out, set->gait[i]+24*(1+4*set->gait_keys), projection,
                    -p[0]*c+p[1]*s, near*t-p[2]*u, near*u+p[2]*t,0);
            continue;
        }
        paste(out, &set->image[i][aim ? gun_level : level][aim ? gun_angle : angle],
              lround(-p[0]*c+p[1]*s), lround(near*t-p[2]*u), lround(near*u+p[2]*t),
              aim ? roll : 0);
    }
    if (walk) {
        for (int leg=0;leg<4;leg++) {
            int lower=set->knee[leg], upper=base->parent[lower]-1;
            const int16_t *k=base->offset[0][lower];
            PartVec rest={k[0]*.01,k[1]*.01,k[2]*.01};
            const PartVec *p=walk->joint[leg];
            draw_link(out,set,walk,upper,p[0],p[1],rest);
            draw_link(out,set,walk,lower,p[1],p[2],set->tip[leg]);
        }
    }
    return 1;
}
