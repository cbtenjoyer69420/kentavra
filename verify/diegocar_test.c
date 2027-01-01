#include "diegocar.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr,"line %d: %s\n",__LINE__,#x); return 1; } } while (0)
static float flat(float x,float y) { (void)x; (void)y; return 0; }
static float bump(float x,float y) { return x>0 && y>0 ? .17f : 0; }
static float rolling(float x,float y) { return .8f*sinf(.4f*x)+.35f*cosf(.6f*y); }

static int ram_contacts(void)
{
    MatchCar a={.epoch=7,.x=100*256,.y=100*256,.z=410,.axes={127,0,0,0,127,0,0,0,127},
                .flags=CAR_PRESENT|CAR_SEATED}, b=a;
    MatchMotion v={.stamp=1000,.generation=3,.velocity={2000,0,0},.grounded=1}, w=v;
    CarVec pilot={106,100,1.1f},still={0},push;
    b.x+=4*256;
    w.stamp+=200;
    int direct=car_ram_contact(&a,&v,&b,&w,pilot,pilot,still,&push);
    CHECK(abs(direct-car_ram_damage(20))<=1);
    CHECK(fabsf(push.x-20*48000.f/65536)<.001f && !push.y && fabsf(push.z-20*19000.f/65536)<.001f);
    /* The pilot can cross the whole lane between two snapshots. Only
     * relative speed along the contacted face contributes to damage. */
    CarVec left=pilot,right=pilot,ahead=pilot;
    left.y-=3; right.y+=3; ahead.x+=2;
    CHECK(abs(car_ram_contact(&a,&v,&b,&w,right,left,(CarVec){0,-30,0},&push)-direct)<=1);
    CHECK(abs(car_ram_contact(&a,&v,&b,&w,pilot,ahead,(CarVec){10,0,0},&push)-car_ram_damage(10))<=1);
    CHECK(abs(car_ram_contact(&a,&v,&b,&w,ahead,pilot,(CarVec){-10,0,0},&push)-car_ram_damage(30))<=1);
    CHECK(!car_ram_contact(&a,&v,&b,&w,pilot,pilot,(CarVec){18,0,0},&push));
    CHECK(!cv_dot(push,push));
    CarVec edge=pilot;
    edge.y+=2.45f;
    int graze=car_ram_contact(&a,&v,&b,&w,edge,edge,still,&push);
    CHECK(graze>0 && graze<direct/2 && push.y>0);
    edge.y+=.1f;
    CHECK(!car_ram_contact(&a,&v,&b,&w,edge,edge,still,&push));
    MatchCar turned=b;
    turned.axes[0]=turned.axes[4]=126;
    turned.axes[1]=12; turned.axes[3]=-12;
    CHECK(car_ram_contact(&a,&v,&turned,&w,pilot,pilot,still,&push)>0 && push.y>0);

    /* Neither a new car nor a parked car can sweep its previous path. */
    MatchCar bad=b;
    bad.flags=CAR_PRESENT;
    CHECK(!car_ram_contact(&a,&v,&bad,&w,pilot,pilot,still,&push));
    bad=a; bad.flags=CAR_PRESENT;
    CHECK(!car_ram_contact(&bad,&v,&b,&w,pilot,pilot,still,&push));
    bad=a; bad.seat=match_seat(1,2);
    CHECK(!car_ram_contact(&bad,&v,&b,&w,pilot,pilot,still,&push));
    bad=b; bad.epoch++;
    CHECK(!car_ram_contact(&a,&v,&bad,&w,pilot,pilot,still,&push));
    bad=b; bad.axes[3]=127; bad.axes[4]=0;
    CHECK(!car_ram_contact(&a,&v,&bad,&w,pilot,pilot,still,&push));
    bad=b; bad.x+=40*256;
    CHECK(!car_ram_contact(&a,&v,&bad,&w,pilot,pilot,still,&push));
    CHECK(!car_ram_contact(&a,&v,&a,&w,pilot,pilot,still,&push));
    MatchMotion stale=w;
    stale.generation++;
    CHECK(!car_ram_contact(&a,&v,&b,&stale,pilot,pilot,still,&push));
    stale=w; stale.velocity[0]=30000;
    CHECK(!car_ram_contact(&a,&v,&b,&stale,pilot,pilot,still,&push));
    stale=w; stale.reserved=1;
    CHECK(!car_ram_contact(&a,&v,&b,&stale,pilot,pilot,still,&push));
    stale=w; stale.stamp=v.stamp+251;
    CHECK(!car_ram_contact(&a,&v,&b,&stale,pilot,pilot,still,&push));
    CHECK(!car_ram_contact(&a,&v,&b,&v,pilot,pilot,still,&push));
    CHECK(!car_ram_contact(&a,&w,&b,&v,pilot,pilot,still,&push));
    CHECK(!car_ram_contact(&a,&v,&b,&w,pilot,pilot,(CarVec){NAN,0,0},&push));
    CHECK(!car_ram_contact(&a,&v,&b,&w,pilot,(CarVec){30,100,1},still,&push));
    CHECK(!car_ram_contact(&a,&v,&b,&w,pilot,pilot,still,NULL));

    /* Both ends of a boost pass miss the suit. Include clock rollover. */
    v.stamp=UINT32_MAX-100;
    w.stamp=v.stamp+240;
    b.x=a.x+12*256;
    v.velocity[0]=w.velocity[0]=5000;
    CHECK(car_ram_contact(&a,&v,&b,&w,pilot,pilot,still,&push)==900 && push.x>35);
    v.grounded=w.grounded=0;
    a.z=b.z=8*256;
    CHECK(!car_ram_contact(&a,&v,&b,&w,pilot,pilot,still,&push));
    /* A descending car can land on the pilot. */
    w.stamp=v.stamp+250;
    a.x=b.x=106*256;
    b.z=3*256;
    v.velocity[0]=w.velocity[0]=0;
    v.velocity[2]=w.velocity[2]=-2000;
    CHECK(abs(car_ram_contact(&a,&v,&b,&w,pilot,pilot,still,&push)-direct)<=1 && push.z>0);
    /* The rear bumper must launch the suit in the reverse direction. */
    a.z=b.z=410;
    a.x=112*256; b.x=110*256;
    w.stamp=v.stamp+200;
    v.grounded=w.grounded=1;
    v.velocity[0]=w.velocity[0]=-1000;
    v.velocity[2]=w.velocity[2]=0;
    CHECK(abs(car_ram_contact(&a,&v,&b,&w,pilot,pilot,still,&push)-car_ram_damage(10))<=1 && push.x<0);
    return 0;
}

int main(void)
{
    CHECK(ram_contacts()==0);
    DiegoCar a,b;
    CarVec forward={1,0,0}, right={0,1,0};
    CHECK(!car_in_sight((CarVec){40,0,0},forward,right,0));
    CHECK(car_in_sight((CarVec){40,1,-1},forward,right,5));
    CHECK(!car_in_sight((CarVec){40,1.2f,0},forward,right,5));
    CHECK(!car_in_sight((CarVec){40,0,1.2f},forward,right,5));
    CHECK(car_in_sight((CarVec){40,3,0},forward,right,20));
    CHECK(!car_in_sight((CarVec){40,10,0},forward,right,20));
    CHECK(!car_in_sight((CarVec){-40,0,0},forward,right,20));
    car_spawn(&a,flat,0,0,0,CAR_SCALE);
    for (int i=0;i<240;i++) car_advance(&a,flat,1./60,0,0,0,0);
    CHECK(fabsf(a.pos.z-.916f*CAR_SCALE)<.002f);
    for (int j=0;j<4;j++) {
        CHECK(fabsf(a.wheel[j].load-3384)<5);
        CHECK(fabsf(a.wheel[j].center.z-car_radius(&a))<.001f);
    }
    b=a;
    car_advance(&b,bump,1./120,0,0,0,0);
    CHECK(fabsf((b.wheel[1].travel-b.wheel[0].travel)*a.scale-.17f)<.001f && b.wheel[1].load>b.wheel[3].load);
    b=a;
    b.wheel[0].spin=.39f;
    for (int i=0;i<120;i++) car_advance(&a,flat,1./60,1,0,0,0);
    for (int i=0;i<60;i++) car_advance(&b,flat,1./30,1,0,0,0);
    CHECK(a.velocity.x>10 && a.pos.x>10);
    CHECK(fabsf(a.pos.x-b.pos.x)<.0001f && fabsf(a.pos.z-b.pos.z)<.0001f);
    CHECK(fabsf(a.wheel[0].spin-b.wheel[0].spin)>.3f);
    CHECK(a.wheel[2].load>a.wheel[0].load);
    for (int i=0;i<15;i++) car_advance(&b,flat,1./60,0,1,0,0);
    CHECK(b.front.y>0 && b.wheel[1].steer>b.wheel[0].steer);
    float spin=b.wheel[2].spin;
    car_advance(&b,flat,.05,0,0,1,0);
    CHECK(b.wheel[2].spin==spin);
    DiegoCar rocket,slow;
    car_spawn(&rocket,flat,0,0,0,CAR_SCALE);
    slow=rocket;
    for (int i=0;i<120;i++) car_advance(&rocket,flat,1./60,1,0,0,1);
    for (int i=0;i<60;i++) car_advance(&slow,flat,1./30,1,0,0,1);
    CHECK(rocket.velocity.x>40 && rocket.velocity.x<56 && rocket.up.z>.99f);
    CHECK(rocket.fuel==0 && slow.fuel==0 && fabsf(slow.pos.x-rocket.pos.x)<.0001f);
    car_advance(&rocket,flat,.05,1,0,0,1);
    CHECK(!rocket.boosting && !rocket.fuel);
    for (int i=0;i<360;i++) car_advance(&rocket,flat,1./60,0,0,0,0);
    CHECK(rocket.fuel==CAR_FUEL);
    car_advance(&rocket,flat,.05,1,0,1,1);
    car_advance(&rocket,flat,.05,-1,0,0,1);
    CHECK(rocket.fuel==CAR_FUEL && !rocket.boosting);
    CHECK(!car_ram_damage(-10) && !car_ram_damage(3));
    CHECK(car_ram_damage(10)>0 && car_ram_damage(10)<car_ram_damage(20));
    CHECK(car_ram_damage(45)>car_ram_damage(25) && car_ram_damage(90)==900);
    for (int i=0;i<60;i++) car_advance(&a,flat,1./60,-1,0,0,0);
    CHECK(a.velocity.x<6);
    a.pos.z+=3;
    car_advance(&a,flat,.04,0,0,0,0);
    CHECK(a.velocity.z<0 && a.wheel[0].load==0);
    for (int i=0;i<180;i++) car_advance(&a,flat,1./60,0,0,0,0);
    CHECK(fabsf(a.pos.z-.916f*CAR_SCALE)<.01f);
    car_spawn(&b,flat,0,0,0,CAR_SCALE);
    for (int i=0;i<1200;i++) {
        car_advance(&b,flat,1./60,1,i<240?0:1,i%300<20,0);
        CHECK(b.up.z>.9f);
    }
    /* One second of keyboard lock at 90 km/h. Check the path as well as
     * the nose, in both directions and under continuous boost. */
    for (int sign=-1;sign<=1;sign+=2) for (int boost=0;boost<2;boost++) {
        car_spawn(&a,flat,0,0,0,CAR_SCALE);
        a.velocity.x=25;
        car_spawn(&b,flat,0,0,0,CAR_OLD_SCALE);
        b.velocity.x=25;
        b.legacy=1;
        for (int i=0;i<60;i++) {
            car_advance(&a,flat,1./60,1,sign,0,boost);
            car_advance(&b,flat,1./60,1,sign,0,boost);
            CHECK(a.up.z>.95f);
        }
        CHECK(sign*atan2f(a.front.y,a.front.x)>.50f);
        CHECK(sign*atan2f(a.velocity.y,a.velocity.x)>.43f);
        CHECK(sign*b.front.y>0 && sign*b.front.y<.27f);
        car_advance(&a,flat,.1,0,0,0,0);
        CHECK(fabsf(a.steer)<.001f);
    }
    car_air_spawn(&a,(CarVec){10,10,18},(CarVec){12,0,-3},0,CAR_SCALE);
    CHECK(a.pos.z==18 && a.velocity.x==12 && a.wheel[0].center.z>17);
    for (int i=0;i<30;i++) car_advance(&a,flat,1./60,0,0,1,0);
    CHECK(a.pos.z<16 && a.pos.x>15 && a.velocity.z< -7);
    for (int i=0;i<240;i++) car_advance(&a,flat,1./60,0,0,1,0);
    CHECK(fabsf(a.pos.z-.916f*CAR_SCALE)<.02f && a.up.z>.95f);
    /* A boosted tick reaches the far side of the trunk. The bumper
     * should stop, the wheels should follow, and reverse must release. */
    car_spawn(&a,flat,0,0,0,CAR_SCALE);
    CarVec start=a.pos,tree={6,0,0};
    a.pos.x=6.4f;
    a.pos.y=.2f;
    a.pos.z-=.15f;
    a.velocity=(CarVec){54,2,0};
    b=a;
    car_tree(&a,start,tree,5);
    CHECK(a.pos.x>1 && a.pos.x<2 && !a.velocity.x && a.velocity.y==2);
    CHECK(a.pos.y==.2f && a.pos.z==start.z-.15f);
    CHECK(fabsf(a.wheel[0].center.x-a.pos.x-.5f*CAR_BASE*CAR_SCALE)<.01f);
    CarVec at=a.pos;
    a.velocity.x=-5;
    a.pos.x-=.5f;
    car_tree(&a,at,tree,5);
    CHECK(a.velocity.x==-5 && a.pos.x<at.x);
    b.pos.z=start.z=12;
    car_tree(&b,start,tree,5);
    CHECK(b.pos.x==6.4f && b.velocity.x==54);
    CHECK(!car_building_damage(0) && !car_building_damage(8));
    CHECK(car_building_damage(25)>0 && car_building_damage(50)>car_building_damage(25));
    CHECK(car_building_damage(100)==6000);
    /* A long wall well away from its anchor. Sweep past the far face in
     * one update, slide along it, then back away and clear the roof. */
    CarBuilding wall={.base={9,15,0},.height=6,
        .corner={{-1,-20,0},{1,-20,0},{1,20,0},{-1,20,0}}};
    car_spawn(&a,flat,0,0,0,CAR_SCALE);
    start=a.pos;
    a.pos.x=16;
    a.pos.y=1;
    a.velocity=(CarVec){55,4,0};
    CHECK(car_building(&a,start,&wall));
    CHECK(fabsf(a.pos.x+2.29f*a.scale-8)<.003f && a.pos.y==1);
    CHECK(a.velocity.x==0 && a.velocity.y==4);
    at=a.pos;
    a.pos.x-=1;
    a.velocity.x=-10;
    CHECK(!car_building(&a,at,&wall) && a.velocity.x==-10);
    start.z=a.pos.z=10;
    a.pos.x=16;
    CHECK(!car_building(&a,start,&wall));
    start.x=a.pos.x=9;
    a.pos.z=2;
    a.velocity.z=-20;
    CHECK(car_building(&a,start,&wall) && !a.velocity.z && a.pos.z>=6+.916f*a.scale);
    car_spawn(&a,flat,0,0,0,CAR_SCALE);
    start=a.pos;
    a.pos.x=12;
    a.velocity.x=50;
    CarBuilding tower={.base={9,0,0},.radius=2,.height=8};
    CHECK(car_building(&a,start,&tower) && fabsf(a.pos.x+2.29f*a.scale-7)<.003f);
    wall=(CarBuilding){.base={10,0,0},.height=5,
        .corner={{0,-4,0},{4,0,0},{0,4,0},{-4,0,0}}};
    car_spawn(&a,flat,0,4,0,CAR_SCALE);
    start=a.pos;
    a.pos.x=9;
    a.velocity.x=50;
    CHECK(car_building(&a,start,&wall));
    CHECK(a.velocity.x>24 && a.velocity.x<26 && a.velocity.y>24 && a.velocity.y<26);
    CHECK(a.pos.y>4 && a.pos.x<9);
    car_spawn(&a,rolling,10,0,0,CAR_SCALE);
    for (int i=0;i<1200;i++) {
        car_advance(&a,rolling,1./60,1,sinf(.01f*i),i%300<20,0);
        CHECK(a.up.z>.65f);
        CHECK(fabsf(cv_dot(a.front,a.up))<.001f);
        CHECK(fabsf(cv_dot(a.right,a.right)-1)<.001f);
        CHECK(a.pos.z>rolling(a.pos.x,a.pos.y)-.1f);
    }
    return 0;
}
