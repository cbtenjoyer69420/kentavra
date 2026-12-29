/* The same recorded pose must expand without any camera, game state or RNG. */
#include "pba_pose.h"
#include <string.h>
/* The game headers declare fopen/fclose with opaque file handles. */
extern unsigned fread(void *, unsigned, unsigned, void *);

#define CHECK(x) do { if (!(x)) return __LINE__; } while (0)

static fix grade(fix x, fix y) { return x/8 + y/8; }

int main(int argc, char **argv)
{
    PbaJets jets;
    unsigned char nozzles[] = {'K','J','T','1',2, 52,0,221,255,0,0, 176,255,190,255,12,0};
    CHECK(port_pba_decode_jets(&jets,nozzles,sizeof nozzles));
    CHECK(jets.count==2 && jets.offset[0][1]==-35 && jets.offset[1][0]==-80 && jets.offset[1][2]==12);
    CHECK(!port_pba_decode_jets(&jets,nozzles,sizeof nozzles-1) && !jets.count);
    nozzles[6]=2;
    CHECK(!port_pba_decode_jets(&jets,nozzles,sizeof nozzles));
    nozzles[4]=0;
    CHECK(port_pba_decode_jets(&jets,nozzles,5) && !jets.count);
    unsigned char bp[0x300]={0};
    CHECK(pba_motion_state(bp)==PBA_IDLE);
    bp[0x2E6]=1; CHECK(pba_motion_state(bp)==PBA_WALK);
    bp[0x2E6]=2; CHECK(pba_motion_state(bp)==PBA_RUN);
    bp[4]=1; CHECK(pba_motion_state(bp)==PBA_LAND);
    bp[0x2BF]=1; CHECK(pba_motion_state(bp)==PBA_CROUCH);
    bp[0x2BF]=2; CHECK(pba_motion_state(bp)==PBA_LOW);
    bp[4]=2; CHECK(pba_motion_state(bp)==PBA_RISE);
    bp[0x2D1]=255; CHECK(pba_motion_state(bp)==PBA_FALL);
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
    PbaPose a, b;
    static PbaRig walk,weapon;
    walk.period=walk.duration[0]=100;
    walk.nodes=2;walk.keys=1;
    walk.art[0]=6;walk.art[1]=10;
    walk.offset[0][0][2]=-50;walk.offset[0][1][2]=-25;
    weapon=walk;
    weapon.offset[0][0][2]=-25;weapon.offset[0][1][2]=50;
    static PbaRig alt;
    alt.period=200;
    PbaCycle cycle={{&walk,&alt,&weapon},3}, native={{0,&alt},2}, none={0};
    PbaPlayback play={0};
    unsigned local=0;
    CHECK(pba_cycle(&cycle,&play,PBA_WALK,10,&local)==&walk && local==0);
    CHECK(pba_cycle(&cycle,&play,PBA_WALK,110,&local)==&alt && local==0);
    CHECK(pba_cycle(&cycle,&play,PBA_WALK,309,&local)==&alt && local==199);
    CHECK(pba_cycle(&cycle,&play,PBA_WALK,315,&local)==&weapon && local==5);
    CHECK(pba_cycle(&cycle,&play,PBA_WALK,1211,&local)==&walk && local==1);
    CHECK(!pba_cycle(&none,&play,PBA_IDLE,1212,&local));
    CHECK(pba_cycle(&cycle,&play,PBA_WALK,1213,&local)==&alt && local==0);
    CHECK(!pba_cycle(&native,&play,PBA_RUN,1230,&local));
    CHECK(pba_cycle(&native,&play,PBA_RUN,1430,&local)==&alt && local==0);
    CHECK(pba_cycle(&cycle,&play,PBA_WALK,1,&local)==&walk && local==0);
    PbaCycle events[PBA_EVENTS]={0};
    PbaReaction reaction={0}, squadmate={0};
    CHECK(!pba_react(&reaction,events,PBA_HURT,10));
    events[PBA_FIRE]=(PbaCycle){{&walk,&weapon},2};
    events[PBA_FIRE2]=(PbaCycle){{&weapon},1};
    events[PBA_HURT]=(PbaCycle){{&alt},1};
    CHECK(pba_react(&reaction,events,PBA_FIRE4,10));
    CHECK(pba_reaction_at(&reaction,15,&local)==&walk && local==5);
    CHECK(pba_react(&reaction,events,PBA_FIRE1,20));
    CHECK(pba_reaction_at(&reaction,20,&local)==&weapon && local==0);
    CHECK(pba_react(&squadmate,events,PBA_FIRE1,30) && squadmate.rig==&walk);
    CHECK(pba_react(&reaction,events,PBA_FIRE2,40) && reaction.event==PBA_FIRE2);
    CHECK(pba_react(&reaction,events,PBA_HURT,41));
    CHECK(!pba_react(&reaction,events,PBA_FIRE3,42));
    CHECK(pba_reaction_at(&reaction,240,&local)==&alt && local==199);
    CHECK(!pba_reaction_at(&reaction,241,&local));
    CHECK(pba_react(&reaction,events,PBA_FIRE3,241) && reaction.rig==&walk);
    CHECK(!pba_reaction_at(&reaction,1,&local));
    CHECK(port_pba_layers(&a,&sk,&walk,0,&weapon,0));
    CHECK(a.joint[17].y==6 && a.joint[18].y==-6);
    PbaSpec kit = {0};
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
    /* The articulated rig inherits native stance and swing. Lifting the
     * left ankle must affect only the left front and right rear feet. */
    PbaLeg stance[4], raised[4], slope[4];
    for (int i=0;i<16;i++) {
        joints[i].x+=128;
        joints[i].z+=128;
    }
    port_pba_crab_legs(stance,joints,3,NULL);
    port_pba_crab_legs(slope,joints,3,grade);
    joints[2].y-=5;
    joints[2].x+=2;
    port_pba_crab_legs(raised,joints,3,NULL);
    joints[2].y+=5;
    joints[2].x-=2;
    for (int i=0;i<4;i++) {
        int driver=(i>>1)^(i&1);
        g3s_vector ankle=joints[2+driver], foot=stance[i].foot;
        CHECK(foot.y==ankle.y+3);
        CHECK(slope[i].foot.y==foot.y-grade(foot.z,foot.x)+grade(ankle.z,ankle.x));
        CHECK(!memcmp(&stance[i].hip,&raised[i].hip,sizeof(g3s_vector)));
        CHECK(raised[i].foot.y==foot.y-(driver ? 0 : 5));
        CHECK(raised[i].foot.x==foot.x+(driver ? 0 : 2));
        if (driver) CHECK(!memcmp(stance+i,raised+i,sizeof(PbaLeg)));
    }
    memcpy(joints,before,sizeof joints);
    /* A hidden socket and a visible limb, two 100 ms keys. */
    unsigned char bytes[6+2*26+2*14] = {'K','R','G','1',2,2};
    bytes[32]=1; bytes[33]=10;
    bytes[58]=bytes[72]=100;
    bytes[60]=bytes[74]=100;
    bytes[66]=50; bytes[80]=100;
    PbaRig r;
    CHECK(port_pba_decode(&r,bytes,sizeof bytes));
    CHECK(port_pba_animate(&a,&sk,&r,50));
    CHECK(a.sk.njoint==19 && a.sk.nseg==12);
    CHECK(a.seg[11].j0==17 && a.seg[11].j1==18 && a.art_joint[11]==10);
    CHECK(a.joint[17].x==12 && a.joint[18].x==21);
    CHECK(port_pba_animate(&b,&sk,&r,250));
    CHECK(!memcmp(a.joint,b.joint,a.sk.njoint*sizeof *joints));
    CHECK(!memcmp(before,joints,sizeof joints));
    CHECK(!port_pba_decode(&r,bytes,sizeof bytes-1));
    bytes[32]=2;
    CHECK(!port_pba_decode(&r,bytes,sizeof bytes));
    CHECK(!port_pba_animate(&a,&sk,&r,0));
    if (argc==2) {
        unsigned char file[32768];
        void *f=fopen(argv[1],"rb");
        CHECK(f);
        unsigned size=fread(file,1,sizeof file,f);
        fclose(f);
        CHECK(port_pba_decode(&r,file,(unsigned)size));
        for (int t=0;t<r.period;t+=10) {
            CHECK(port_pba_animate(&a,&sk,&r,t));
            CHECK(a.sk.njoint==17+r.nodes);
            for (int j=0;j<a.sk.nseg;j++)
                CHECK(a.seg[j].j0<a.sk.njoint && a.seg[j].j1<a.sk.njoint);
        }
    }
    sk.njoint=15;
    CHECK(!port_pba_pose(&a,&sk,&kit));
    return 0;
}
