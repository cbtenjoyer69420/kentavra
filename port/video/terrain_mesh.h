/* Adjacent terrain bands share a half-open rectangle on the coarser grid.
 * Both the positions and the edge subdivisions have to match across it. */
#ifndef TERRAIN_MESH_H
#define TERRAIN_MESH_H

typedef struct { int x0, y0, x1, y1; } TerrainBounds;
typedef struct { int x, y; } TerrainPoint;

static inline TerrainBounds terrain_bounds(int cx, int cy, int radius, int step)
{
    int mask = -step;
    return (TerrainBounds){ (cx - radius) & mask, (cy - radius) & mask,
                            (cx + radius + step - 1) & mask, (cy + radius + step - 1) & mask };
}

/* A patch outside the inner rectangle can share at most one edge with
 * it. Start the triangle fan opposite that edge so each fine segment
 * gets a real triangle. Otherwise use the near mesh's alternating split. */
static inline int terrain_patch(TerrainPoint p[11], int x, int y, int step,
                                TerrainBounds inner, int fine)
{
    int in_x = x >= inner.x0 && x < inner.x1;
    int in_y = y >= inner.y0 && y < inner.y1;
    if (in_x && in_y)
        return 0;
    int edge = -1;
    if (fine < step) {
        if (in_x && y == inner.y1) edge = 0;
        if (in_y && x + step == inner.x0) edge = 1;
        if (in_x && y + step == inner.y0) edge = 2;
        if (in_y && x == inner.x1) edge = 3;
    }
    int start = edge >= 0 ? (edge + 3) & 3 : ((x ^ y) & step) != 0;
    static const TerrainPoint corner[] = {{0,0}, {1,0}, {1,1}, {0,1}};
    int n = 0;
    for (int i = 0; i < 4; i++) {
        int j = (start + i) & 3;
        TerrainPoint a = corner[j], b = corner[(j + 1) & 3];
        p[n++] = (TerrainPoint){a.x * step, a.y * step};
        if (j == edge)
            for (int t = fine; t < step; t += fine)
                p[n++] = (TerrainPoint){a.x * step + (b.x - a.x) * t,
                                        a.y * step + (b.y - a.y) * t};
    }
    return n;
}
#endif
