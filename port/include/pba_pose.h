/* Per-draw scratch data. Original resource locks belong to the source model. */
#ifndef PORT_PBA_POSE_H
#define PORT_PBA_POSE_H
#include "g6_b.h"
#include "pba.h"

enum { PBA_JOINTS = 16, PBA_SEGMENTS = 11 };
typedef struct {
    Skel sk;
    g3s_vector joint[PBA_JOINTS + PBA_NODES + 1];
    SkSeg seg[PBA_SEGMENTS + PBA_NODES];
    uchar art_joint[PBA_SEGMENTS + PBA_NODES];
} PbaPose;

int port_pba_pose(PbaPose *out, const Skel *src, const PbaSpec *kit);
int port_pba_animate(PbaPose *out, const Skel *src, const PbaRig *rig, unsigned time_ms);
int port_pba_layers(PbaPose *out, const Skel *src, const PbaRig *rig, unsigned time_ms,
                    const PbaRig *arms, unsigned arms_time);
#endif
