/* Optional depth sprites for a KRG skeleton. Storage stays with the pack. */
#ifndef PORT_PARTS_H
#define PORT_PARTS_H
#include "pba.h"
#include <stddef.h>

enum { PART_VIEWS = 16, PART_LEVELS = 3, PART_SIZE = 448 };
typedef struct {
    const unsigned char *pixels;
    int x, y, w, h;
} PartImage;
typedef struct { double x, y, z; } PartVec;
typedef struct {
    PartVec joint[4][3]; /* native hip, knee and contact in model space */
    PartVec screen[3];
    double perspective;
} PartWalk;
typedef struct {
    int nodes, scale;
    unsigned char flags[PBA_NODES];
    unsigned gait_keys;
    const unsigned char *gait[PBA_NODES];
    int legs, knee[4];
    PartVec tip[4];
    PartImage image[PBA_NODES][PART_LEVELS][PART_VIEWS];
} PartSet;
typedef struct {
    double angle, elevation, aim, pitch, stride_x, stride_y;
    const PartWalk *walk;
} PartView;
typedef struct {
    int16_t z[PART_SIZE * PART_SIZE];
    uint32_t rgba[PART_SIZE * PART_SIZE];
} PartCanvas;
int parts_decode(PartSet *set, const unsigned char *data, size_t size, const PbaRig *base);
int parts_compose(PartCanvas *canvas, const PartSet *set, const PbaRig *base,
                  const PbaRig *clip, unsigned ms, const PartView *view);
const PartSet *port_pba_parts(int member);
#endif
