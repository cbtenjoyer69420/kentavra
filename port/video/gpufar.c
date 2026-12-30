/* gpufar.c -- Freefall: the GPU ground's far land (gpuland.c).
 *
 * Beyond the terrain's polygons (the smooth bands, at most 48 squares out: the ring patterns end
 * there) the game draws the land with its ray caster (haze.c, colras.c), column by column in
 * screen space: nothing there is a polygon the GPU ground could catch.  So the far land is made
 * here from the map, in the main view's sharp drawing after the game drew it: for each of the
 * camera's column bands, the squares of its rings at its step (1, 2, 4, 8 squares), each turned
 * into the game's view space the way terrrast.c turns the near ground's corners (the ff_view
 * matrix, a cell 1.0, the height times its height column), lit by its corners' shade as the near
 * ground is, through the light table of its haze level and fog as weather.c's squares are, with
 * its square's texture.  The caster's pixels are noted as the ground's (colras.c, haze.c), so the
 * card's far land shows where the game's does. Only geometry gets coarser:
 * each square keeps its own texture, orientation and water mask. */
#include "terrain_mesh.h"
#include <math.h>
#include <string.h>
#include "g5_a.h"
#include "g5_c.h"
#include "g6_b.h"
#include "mapedge.h"
#include "gpuland.h"

extern ushort port_poly_have[PF_W][PF_W], port_poly_gen;   /* terrstrp.c: squares with polygons */
uchar *port_marks_tex(long tex, int big);                  /* marks.c */
int port_hz_water(uchar *c);                                /* haze.c */
int port_fog_gpu(float *start, float *end, int *colour);    /* fog.c */
extern unsigned long tn_ticks;                              /* the game's 250 Hz clock */

#define NEAR_Z 0.05f
#define SIDE 1.15f                      /* x / z and y / z past the view's edge still kept */
static const float hmax = 512.0f;      /* a square's height around its middle's, at most (map units;
                                         * the quick test's room: generous) */

static uchar *far_cell(long x, long y)
{
    x = x < -PF_M ? -PF_M : x > 0x200 + PF_M ? 0x200 + PF_M : x;
    y = y < -PF_M ? -PF_M : y > 0x200 + PF_M ? 0x200 + PF_M : y;
    return PF_CELL(x, y);
}

/* the haze level of a square d squares away (weather.c bin_haze) */
static long far_haze(long d, long bv)
{
    long v;
    d = d < 0 ? 0 : d > 0x3FF ? 0x3FF : d;
    v = (long)((ulong)hviewdiv_2AB3CC(d, bv) << 4) >> 16;
    return v > 15 ? 15 : v < 0 ? 0 : v;
}

static int far_material(uchar *cell)
{
    int tile = *cell & 0x7f, id = tile & 0x3f;
    if (id >= planet_tex_count || port_hz_water(cell))
        return -1;
    int layer = port_gl_tile(tile, NULL);
    if (layer < 0) {
        uchar *tex = planet_tex[id];
        if (tile & 0x40) {
            tex = port_marks_tex(id, 0);
            if (!tex)
                tex = BlastFindTmap(id);
        }
        layer = port_gl_tile(tile, tex);
    }
    return layer;
}

/* The camera uses powers of two. Never exceed the patch's 8 x 8 storage. */
static int band_step(int k)
{
    if (k < ff_cam.band0 || k >= ff_cam.band_end || k >= 6)
        return 1;
    int s = ff_cam.band[k].step;
    return s >= 8 ? 8 : s >= 4 ? 4 : s >= 2 ? 2 : 1;
}

/* Four neighbouring patches share a projection, but have different local
 * UVs. Keep two grid rows and check both coordinates on every hit: a wide
 * band or an extra vertex on a seam can map to an occupied slot. */
typedef struct {
    int col, row;
    unsigned clip;
    float x, y, z, shade;
} FarPoint;

void port_gl_far(void)
{
    FarPoint grid[2][256];
    const fix *m = ff_view.m;
    float M[9], mz[3], vx = ff_view.x / 65536.0f, vy = ff_view.y / 65536.0f;
    long cx = ff_view.x >> 16, cy = ff_view.y >> 16, bv = *(long *)&ff_cam.g_20[0], k, i;
    int fog_c = 0, gpu_fog;
    float fog_s = 0, fog_e = 1;
    long haze_r[1024], origin[3];
    int layers[128];

    if (!port_gl && !port_gl_replay)
        return;
    for (i = 0; i < 128; i++)
        layers[i] = -2;
    for (i = 0; i < 1024; i++)
        haze_r[i] = -1;
    for (i = 0; i < 9; i++)
        M[i] = m[i] / 65536.0f;
    for (i = 0; i < 3; i++)
        mz[i] = ff_view.mz[i] / 65536.0f;
    if (port_fog_on)
        port_fog_view(&ff_cam);
    /* the view and the fog, for the card to fog each pixel by its distance on the map */
    gpu_fog = port_fog_gpu(&fog_s, &fog_e, &fog_c);
    port_gl_view(M, mz, gpu_fog, fog_s, fog_e, fog_c);
    if (!grd_canvas->gc.fill_type && (game_35CADA == 0 || game_35CADA == 1)) {
        /* the weather (weather.c: rain 0, snow 1; not in the infrared, as the game's drops): its
         * drop colour, how many drops the views have against the usual, its drift across the
         * view against its fall */
        const WxType *t = &wx_types[game_35CADA];
        long most = 0, fy = t->dy0 + t->dy1;
        for (i = 0; i < 4; i++)
            if (wx_views[i].drops && wx_views[i].drops != (WxDrop *)-1 && wx_views[i].count > most)
                most = wx_views[i].count;
        port_gl_weather(game_35CADA, t->color, most > 0 ? (most < 60 ? 0.5f : most > 400 ? 2.0f : most / 200.0f) : 1.0f,
                        fy ? (float)(t->dx0 + t->dx1) / fy : 0.0f, tn_ticks / 250.0f, vx, vy);
    }
    if (ff_cam.g_5c != 1 && ff_cam.g_5c != 2)  /* (the ground textured only, as the near ground) */
        return;
    if (grd_canvas->gc.fill_type)       /* the infrared: the game's */
        return;

    /* Round the two fractional offsets separately as terrrast.c does.
     * An integer step then produces the very same shared vertex. */
    for (i = 0; i < 3; i++)
        origin[i] = ff_view.mz[i] + (long)((-(long long)(ff_view.y & 65535) * m[3*i]) >> 16)
                                  + (long)((-(long long)(ff_view.x & 65535) * m[3*i+2]) >> 16);

    TerrainBounds inner = {0};
    int fine = 1;
    memset(grid, 0, sizeof grid);
    for (k = ff_cam.band0 - 1; k < ff_cam.band_end && k < 6; k++) {
        /* Fill gaps in the near polygon cone at unit resolution first. */
        int b = k < ff_cam.band0 ? (ff_cam.band0 < 6 ? ff_cam.band[ff_cam.band0].a : 0)
                                 : ff_cam.band[k].b;
        int s = band_step(k), next = band_step(k + 1);
        int last = gpu_fog && b >= (int)fog_e + s + 1;
        if (last)
            b = (int)fog_e + s + 1;
        if (b <= 0)
            continue;
        TerrainBounds outer = terrain_bounds(cx, cy, b, next > s ? next : s);
        int shift = s == 8 ? 3 : s == 4 ? 2 : s == 2 ? 1 : 0;
        float rz = s * (fabsf(M[6]) + fabsf(M[8])) + hmax * fabsf(M[7]);
        float rx = s * (fabsf(M[0]) + fabsf(M[2])) + hmax * fabsf(M[1]);
        for (int gy = outer.y0; gy < outer.y1; gy += s)
            for (int gx = outer.x0; gx < outer.x1; gx += s) {
                TerrainPoint patch[11];
                PortGlVert v[11];
                /* Skip the entire span already covered by the finer band. */
                if (gx == inner.x0 && gy >= inner.y0 && gy < inner.y1) {
                    gx = inner.x1 - s;
                    continue;
                }
                if (s == 1 && PF_IN(gx, gy) && port_poly_have[gy + PF_M][gx + PF_M] == port_poly_gen)
                    continue;
                uchar *cell = far_cell(gx, gy);
                const uchar *lt;
                {   /* the square's middle at its height, with room for its size: off the view
                     * (behind, or well past a side), before its corners are worked out */
                    float ex = gx + s * 0.5f - vx, ey = gy + s * 0.5f - vy;
                    if (gpu_fog && ex * ex + ey * ey > (fog_e + s) * (fog_e + s))
                        continue;
                    float h = (float)((short)*(ushort *)(cell + 1) >> 4);
                    float zc = ey * M[6] + ex * M[8] + h * M[7] + mz[2];
                    float xc = ey * M[0] + ex * M[2] + h * M[1] + mz[0];
                    if (zc + rz < NEAR_Z || xc - rx > SIDE * (zc + rz) || xc + rx < -SIDE * (zc + rz))
                        continue;
                }
                int n = terrain_patch(patch, gx, gy, s, inner, fine);
                if (!n)
                    continue;
                unsigned outside = 31;
                for (int j = 0; j < n; j++) {
                    int col = gx + patch[j].x, row = gy + patch[j].y;
                    FarPoint *p = &grid[(row & s) != 0][((unsigned)col >> shift) & 255];
                    if (!p->clip || p->col != col || p->row != row) {
                        uchar *c = far_cell(col, row);
                        int ex = col - cx, ey = row - cy, h = (short)*(ushort *)(c + 1) >> 4;
                        float x = (origin[0] + ey*m[0] + ex*m[2] + h*m[1]) / 65536.0f;
                        float y = (origin[1] + ey*m[3] + ex*m[5] + h*m[4]) / 65536.0f;
                        float z = (origin[2] + ey*m[6] + ex*m[8] + h*m[7]) / 65536.0f;
                        /* Five rejection planes, plus a valid bit for points inside. */
                        unsigned clip = 32 | (z < NEAR_Z) | ((x < -SIDE*z) << 1) | ((x > SIDE*z) << 2)
                                           | ((y < -SIDE*z) << 3) | ((y > SIDE*z) << 4);
                        *p = (FarPoint){col, row, clip, x, y, z, 15.5f - ((*(ushort *)c >> 6) & 0xE)};
                    }
                    outside &= p->clip;
                    v[j] = (PortGlVert){p->x, p->y, p->z, patch[j].x * 64, patch[j].y * 64, p->shade};
                }
                if (outside)
                    continue;

                uint16_t tiles[64];
                int land = 0;
                int contiguous = PF_IN(gx, gy) && PF_IN(gx+s-1, gy+s-1);
                for (int y = 0; y < s; y++)
                    for (int x = 0; x < s; x++) {
                        uchar *c = contiguous ? cell + (y*PF_W + x)*3 : far_cell(gx + x, gy + y);
                        int t = *c & 0x7f;
                        if (layers[t] == -2)
                            layers[t] = far_material(c);
                        int layer = layers[t];
                        int turn = (c[1] >> 2) & 3;  /* terrrast.c: variant */
                        tiles[y*s+x] = layer < 0 ? 0xffff : layer | (turn << 8);
                        land |= layer >= 0;
                    }
                if (!land)
                    continue;

                /* Match bin_haze at the transition, including off-axis views. */
                long d = fix_fast_pyth_dist(gx + s / 2 - cx, gy + s / 2 - cy);
                if (d > 1023) d = 1023;
                if (haze_r[d] < 0)
                    haze_r[d] = far_haze(d, bv);
                long lv = haze_r[d];
                lt = port_s3d_haze_ltab ? port_s3d_haze_ltab + lv * 0x1800 : grd_screen->ltab;
                if (port_fog_on && !gpu_fog) {
                    long f = (port_fog_at(((gx << 16) + (s << 15)) - ff_view.x,
                                          ((gy << 16) + (s << 15)) - ff_view.y) + 0x80) >> 8;
                    lt = port_fog_ltab((int)lv, lt, (int)f);
                }
                port_gl_patch(v, n, tiles, s, lt);
            }
        if (last)
            break;
        inner = outer;
        fine = s;
    }
}
