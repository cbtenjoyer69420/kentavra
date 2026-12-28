/* The same recorded pose must expand without any camera, game state or RNG. */
#include "pba_pose.h"
#include <string.h>

#define CHECK(x) do { if (!(x)) return __LINE__; } while (0)

int main(void)
{
    SkSeg seg[] = {{3,1}, {5,3}, {7,5}, {11,13}, {13,15}, {9,8},
                   {2,0}, {4,2}, {6,4}, {10,12}, {12,14}};
    g3s_vector joints[] = {
        {-3, 22, 7}, {3, 20, 2}, {-3, 22, 4}, {3, 20,-1},
        {-3, 10, 5}, {3, 11, 3}, {-3, 0, 0}, {3, 0, 0},
        {0, 0, 0}, {0,-22, 0}, {-6,-18, 0}, {6,-18, 0},
        {-6,-10, 1}, {6,-10, 1}, {-6,-8, 9}, {6,-8, 9}
    };
    Skel sk = {.type=2, .njoint=16, .nseg=11, .n3=5, .seg=seg, .joint=joints};
    g3s_vector before[16];
    memcpy(before,joints,sizeof joints);
    PbaSpec kit = {0};
    PbaPose a, b;
    CHECK(!port_pba_pose(&a,&sk,&kit));
    for (int mode=1; mode<=3; mode++) {
        int legs = mode & 1, arms = mode >> 1;
        kit.rig = (legs ? PBA_REAR_LEGS : 0) | (arms ? PBA_LOWER_ARMS : 0);
        CHECK(port_pba_pose(&a,&sk,&kit));
        CHECK(a.sk.njoint == 16+legs*8+arms*6 && a.sk.nseg == 11+legs*6+arms*4);
        for (int i=0; i<a.sk.nseg; i++) {
            CHECK(a.seg[i].j0 < a.sk.njoint && a.seg[i].j1 < a.sk.njoint);
            CHECK((i<11) == (a.art_joint[i]<16));
        }
        if (legs) {
            CHECK(a.joint[18].y == joints[3].y && a.joint[19].y == joints[2].y);
            CHECK(a.joint[18].z < a.joint[2].z);
        }
        if (arms) {
            int shoulder = 16+8*legs;
            CHECK(a.joint[shoulder].y > joints[10].y);
            CHECK(a.joint[shoulder+4].x < joints[14].x);
            CHECK(a.joint[shoulder+5].x > joints[15].x);
        }
        CHECK(port_pba_pose(&b,&sk,&kit));
        CHECK(!memcmp(a.joint,b.joint,a.sk.njoint*sizeof *joints));
        CHECK(!memcmp(before,joints,sizeof joints));
    }
    sk.njoint=15;
    CHECK(!port_pba_pose(&a,&sk,&kit));
    return 0;
}
