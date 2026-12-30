/* Exercise all grid offsets, including negative coordinates outside the map. */
#include <stdio.h>
#include <stdlib.h>
#include "terrain_mesh.h"

#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "line %d: %s\n", __LINE__, #expr); exit(1); \
} } while (0)

static void check_band(int cx, int cy, int fine, int step)
{
    TerrainBounds inner = terrain_bounds(cx, cy, 13, step);
    TerrainBounds outer = terrain_bounds(cx, cy, 37, step);
    int area = 0, seam = 0;
    for (int y = outer.y0; y < outer.y1; y += step)
        for (int x = outer.x0; x < outer.x1; x += step) {
            TerrainPoint p[11];
            int n = terrain_patch(p, x, y, step, inner, fine);
            int inside = x >= inner.x0 && x < inner.x1 && y >= inner.y0 && y < inner.y1;
            CHECK((n == 0) == inside);
            if (!n) continue;
            CHECK(n >= 4 && n <= 11);
            int twice = 0;
            for (int i = 2; i < n; i++) {
                TerrainPoint a = p[0], b = p[i-1], c = p[i];
                int cross = (b.x-a.x)*(c.y-a.y) - (c.x-a.x)*(b.y-a.y);
                CHECK(cross > 0);
                twice += cross;
            }
            CHECK(twice == 2 * step * step);
            area += twice / 2;
            for (int i = 0; i < n; i++) {
                TerrainPoint a = p[i], b = p[(i+1)%n];
                if ((a.x == b.x && (x+a.x == inner.x0 || x+a.x == inner.x1) &&
                     y >= inner.y0 && y < inner.y1) ||
                    (a.y == b.y && (y+a.y == inner.y0 || y+a.y == inner.y1) &&
                     x >= inner.x0 && x < inner.x1)) {
                    CHECK(abs(a.x-b.x) + abs(a.y-b.y) == fine);
                    seam += fine;
                }
            }
        }
    CHECK(area == (outer.x1-outer.x0)*(outer.y1-outer.y0) - (inner.x1-inner.x0)*(inner.y1-inner.y0));
    CHECK(seam == 2*(inner.x1-inner.x0 + inner.y1-inner.y0));
}

int main(void)
{
    for (int step = 1; step <= 8; step *= 2)
        for (int fine = 1; fine <= step; fine *= 2)
            for (int y = 0; y < step; y++)
                for (int x = 0; x < step; x++)
                    check_band(x, y, fine, step);
    return 0;
}
