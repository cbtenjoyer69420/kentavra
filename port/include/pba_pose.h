/* Per-draw scratch data. Original resource locks belong to the source model. */
#ifndef PORT_PBA_POSE_H
#define PORT_PBA_POSE_H
#include "g6_b.h"
#include "pba.h"

enum { PBA_JOINTS = 16, PBA_SEGMENTS = 11 };
typedef struct {
    Skel sk;
    g3s_vector joint[PBA_JOINTS + 8 + 6];
    SkSeg seg[PBA_SEGMENTS + 6 + 4];
    uchar art_joint[PBA_SEGMENTS + 6 + 4];
} PbaPose;

int port_pba_pose(PbaPose *out, const Skel *src, const PbaSpec *kit);
#endif
