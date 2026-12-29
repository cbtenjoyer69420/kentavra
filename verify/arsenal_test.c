/* Exercise the real simulation against deterministic terrain and damage records. */
#include "g2_a.h"
#include "g5_b.h"
#include "g2_b2.h"
#include "g2_c.h"
#include "edms.h"
#include "port.h"
#include "additions.h"
#include "pba.h"

#define CHECK(x) do { if (!(x)) return __LINE__; } while (0)
GameEntity game_entities[GAME_MAX_ENTITIES];
GamePBA game_pba[GAME_MAX_PBA];
uchar game_weapon_types[48][36];
int port_pba_entity[PBA_MEMBERS];
short game_player_entity=1,phys_ent[256]={0,1,2};
ulong game_time=100;
ExtraWeapon extra_weapons[ADD_LIMIT], *chosen_weapon[4][4];
int extra_weapon_count=1;
static uchar parts[7],systems[10];
static int calls,cost;
static fix last_z,last_y,last_radius,last_range;
static int open_air;
EDMS_ObjState edms_S[EDMS_MAX_OBJ];
Q edms_I[EDMS_MAX_OBJ][EDMS_DOF_MAX];
object_number edms_ph2on[EDMS_MAX_OBJ];
physics_handle edms_on2ph[EDMS_MAX_OBJ];
fix biped_27ED34(long e) { return 0; }
fix physics_2D3E74(long ent,fix *x,fix *y,fix *z) { *x=*z=0; *y=65536; return 0; }
void port_log(const char *fmt,...) {}
int mod_squad_member(int e) { return e==1 ? 0 : -1; }
ExtraWeapon *mod_player_weapon(const uchar *w) { return NULL; }
long SndPlay(ushort id,long t,long p,long l,long a,long b,long c) { return 0; }
void EDMS_marble_add_I14(int ph,fix x,fix y,fix z) {}
uchar interact_298864(long e,fix *out) { return 0; }
long objacc_28B854(void *m,fix amount,long exact,long take)
{
    if (take) cost+=amount>>16;
    return amount;
}
uchar static_286794(long e,void *p,void *s,void *np,void *ns,void *a,void *w,void *nw)
{
    *(uchar **)p=parts;
    *(uchar **)s=systems;
    *(long *)np=1;
    *(long *)ns=2;
    return 1;
}
void objdmg_impact(long e,long killer,long power) { U16(systems,3)-=power; }
int EDMS_cast_projectile(fix x[3],fix d[3],fix speed,fix mass,fix size,fix range,
                        int exclude,int shooter,long *g,long *w,bool *hit)
{
    calls++;
    last_z=d[2]; last_y=d[1];
    last_radius=size; last_range=range;
    if (open_air) {
        *hit=0;
        for (int i=0;i<3;i++) x[i]+=(fix)(((long long)d[i]*range)>>16);
        return -1;
    }
    *hit=1;
    return 2;
}
static int trigger(ExtraWeapon *w,uchar *rec,int real)
{
    return arsenal_fire(w,rec,NULL,1,0,0,0,0x10000,0,0,0,real);
}
int main(void)
{
    uchar record[15]={4,2,100};
    ModRound p={.mode=ROUND_RAY,.power=9,.speed=100,.filter=2};
    ExtraWeapon w={.round=&p,.count=9,.spread=50,.cost=4,.meters=120,.delay=400,.type=4};
    arsenal_reset();
    game_entities[1].cls=game_entities[2].cls=1;
    game_entities[1].active=game_entities[2].active=1;
    game_entities[1].body=1;
    U16(systems,1)=U16(systems,3)=100;
    CHECK(trigger(&w,record,0)==0 && !calls && !cost);
    CHECK(arsenal_ready(&w,record,NULL)==0 && trigger(&w,record,1)==0);
    CHECK(calls==9 && cost==4 && U16(systems,3)==19 && last_z!=0);
    CHECK(arsenal_ready(&w,record,NULL)==5);
    game_time+=400;
    CHECK(!arsenal_ready(&w,record,NULL));
    w.count=1;
    p.mode=ROUND_PULSE;
    p.filter=1;
    p.effect=1;
    p.power=200;
    CHECK(!trigger(&w,record,1) && U16(systems,3)==100);
    U16(systems,3)=40;
    U16(systems,6)=52;
    U16(parts,2)=80;
    p.effect=2;
    CHECK(!trigger(&w,record,1) && U16(systems,3)==40 && U16(systems,8)==52 && U16(parts,0)==80);
    p.mode=ROUND_BOLT;
    p.gravity=98;
    CHECK(!trigger(&w,record,1) && calls==9);
    arsenal_tick(25);
    CHECK(calls==10 && last_z<0);
    p.mode=ROUND_ORBIT;
    p.wait=1500;
    CHECK(!trigger(&w,record,1) && calls==11);
    arsenal_tick(900);
    arsenal_tick(599);
    CHECK(calls==11);
    arsenal_tick(1);
    CHECK(calls==12 && last_z<-65000);
    static PbaRig clip;
    clip.period=350;
    w.pose=&clip;
    chosen_weapon[0][0]=&w;
    ((uchar *)game_pba)[0x45]=4;
    unsigned time;
    game_time+=75;
    CHECK(arsenal_pose(0,&time)==&clip && time==75);
    game_time+=275;
    CHECK(arsenal_pose(0,&time)==&clip && time==0);
    arsenal_reset();
    game_entities[2].body=2;
    edms_on2ph[2]=edms_ph2on[2]=2;
    edms_S[2][0][0]=100*65536;
    edms_I[2][EDMS_IDOF_PARAM39]=65536;
    edms_I[2][EDMS_IDOF_RADIUS]=65536;
    p.mode=ROUND_BOLT;
    p.wait=0;
    CHECK(!arsenal_fire(&w,record,NULL,1,0,0,0,0,0,0,2,1));
    arsenal_tick(25);
    CHECK(last_z>3400 && last_y>3700);
    FfView view={0};
    FfCamera cam={0};
    cam.half_w=160; cam.half_h=100;
    view.z=-58*65536;
    view.m[0]=view.m[8]=65536;
    view.m[4]=-2730;
    fix x,y,z;
    arsenal_pointer(&view,&cam,160,100,&x,&y,&z);
    CHECK(x==655360 && !y && z==view.z);
    arsenal_pointer(&view,&cam,160,50,&x,&y,&z);
    CHECK(z>view.z && x>0);
    arsenal_pointer(&view,&cam,160,150,&x,&y,&z);
    CHECK(z<view.z && x>0);

    /* Exercise an unobstructed accelerated bolt through its fuse, including
     * the actual indexed renderer, then steer it toward a moving lock. */
    arsenal_reset();
    static RoundStyle style={.radius_mm=150,.fuse=50,.boost=200,.size=10,
                             .duration=200,.interval=20,.flight=2,.impact=2};
    for (int i=0; i<4*ROUND_PIXELS; i++) style.art[i]=40+i/ROUND_PIXELS;
    p.style=&style; p.gravity=0; p.effect=0; p.filter=2;
    w.cost=0; w.pose=NULL;
    open_air=1; calls=0; view.z=0;
    uchar pixels[64*64]={0};
    CHECK(!trigger(&w,record,1));
    arsenal_tick(25);
    CHECK(calls==1 && last_range==172032 && last_radius==9830);
    arsenal_draw(&view,pixels,64,64,64,NULL,NULL);
    CHECK(pixels[32*64+32]==41);
    arsenal_tick(25);
    CHECK(calls==2 && last_range==180224);
    arsenal_draw(&view,pixels,64,64,64,NULL,NULL);
    CHECK(pixels[32*64+32]==42);
    arsenal_tick(100);
    arsenal_draw(&view,pixels,64,64,64,NULL,NULL);
    CHECK(calls==2 && pixels[32*64+32]==43);
    arsenal_tick(100);
    pixels[32*64+32]=0;
    arsenal_draw(&view,pixels,64,64,64,NULL,NULL);
    CHECK(!pixels[32*64+32]);
    style.turn=360; style.fuse=0; style.boost=0;
    CHECK(!arsenal_fire(&w,record,NULL,1,0,0,0,0,0,0,2,1));
    edms_S[2][1][0]=-50*65536;
    arsenal_tick(25);
    CHECK(last_y<0 && last_y>-11000);

    /* Ramp only on successful sustained shots, reset after a pause. */
    arsenal_reset();
    p.mode=ROUND_RAY; p.style=NULL; p.wait=0;
    w.min_delay=65; w.delay=190; w.count=1;
    double yaw,pitch;
    CHECK(!arsenal_aim(0,&yaw,&pitch));
    arsenal_track(&view,&cam,160,50);
    CHECK(arsenal_aim(0,&yaw,&pitch) && pitch>0);
    for (int i=0; i<8; i++) {
        CHECK(!trigger(&w,record,0));
        CHECK(!trigger(&w,record,1));
        CHECK(arsenal_aim(0,&yaw,&pitch) && yaw==0 && pitch==0);
        unsigned delay=i<5 ? 190-25*i : 65;
        CHECK(U32(record,10)==game_time+delay);
        CHECK(arsenal_ready(&w,record,NULL)==5);
        game_time+=delay;
        CHECK(!arsenal_ready(&w,record,NULL));
    }
    game_time+=500;
    CHECK(!trigger(&w,record,1) && U32(record,10)==game_time+190);
    /* Blast applies full damage once to the direct hit, half to a unit
     * four metres away, and none beyond the eight metre radius. */
    arsenal_reset();
    open_air=0;
    game_entities[0].f05=2;
    game_entities[2].f07=3;
    game_entities[3].active=1; game_entities[3].cls=1;
    game_entities[3].y=43691;
    U16(systems,3)=1000;
    p.power=160; p.radius=8; p.falloff=1; p.filter=2;
    CHECK(!trigger(&w,record,1) && U16(systems,3)==760);
    game_entities[3].y=131072;
    CHECK(!trigger(&w,record,1) && U16(systems,3)==600);
    /* No damage during flight. Both hits register on their collision tick. */
    arsenal_reset();
    p.mode=ROUND_BOLT; p.speed=430; p.power=18; p.radius=0;
    style.turn=style.flight=style.impact=0;
    style.duration=130; style.size=6; p.style=&style;
    open_air=1;
    U16(systems,3)=36;
    for (int hp=36;hp>0;hp-=18) {
        style.impact=hp==18 ? 2 : 0; /* Keep the hit mark over animated splashes too. */
        CHECK(!trigger(&w,record,1));
        arsenal_tick(100);
        CHECK(U16(systems,3)==hp);
        open_air=0;
        arsenal_tick(1);
        CHECK(U16(systems,3)==hp-18);
        pixels[32*64+32]=0;
        arsenal_draw(&view,pixels,64,64,64,NULL,NULL);
        CHECK(pixels[32*64+32]==0x44);
        open_air=1;
    }
    return 0;
}
