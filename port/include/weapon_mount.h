#ifndef KENTAVRA_WEAPON_MOUNT_H
#define KENTAVRA_WEAPON_MOUNT_H
#include "additions.h"

/* KWM1 follows KWA1, before the optional KRG1 skeleton.
 * 0..15 are native joints. 16 is the rig root, 17..79 are authored nodes. */
enum { MOUNT_VERTS=512, MOUNT_FACES=1024 };
typedef struct {
    int kind, joint, parent, follow, size, grip_x, grip_y;
    int right, forward, up, yaw, pitch, roll, vertices, faces;
    union {
        unsigned char pixels[ART_W*ART_H];
        struct {
            short xyz[MOUNT_VERTS][3];
            unsigned short tri[MOUNT_FACES][3];
            unsigned char color[MOUNT_FACES];
        } obj;
    };
} WeaponMount;
int weapon_mount_read(WeaponMount *out,const unsigned char *data,unsigned n);
void weapon_mount_draw(const WeaponMount *m,const void *sk);
const ExtraWeapon *arsenal_equipped(int member);
#endif
