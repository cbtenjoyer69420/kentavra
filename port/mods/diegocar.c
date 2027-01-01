/* A four-corner sprung body. Contact depends only on the round tire and
 * terrain, never on the phase, tessellation or angle of the visible tread. */
#include "diegocar.h"
#include <math.h>

#define MASS 1380.f
/* The mesh origin is at the beltline. Forces act about the lower mass centre. */
#define MASS_DROP(c) (.43f*(c)->scale)
#define STEP (1.0/120)
#define MAX_TRAVEL .34f

static float limit(float v,float lo,float hi) { return fminf(hi,fmaxf(lo,v)); }
static CarVec unit(CarVec v) { return cv_mul(v,1.f/sqrtf(fmaxf(.000001f,cv_dot(v,v)))); }

static CarVec normal_at(CarGround h, CarVec p)
{
    float dx=h(p.x-.12f,p.y)-h(p.x+.12f,p.y);
    float dy=h(p.x,p.y-.12f)-h(p.x,p.y+.12f);
    return unit((CarVec){dx,dy,.24f});
}

typedef struct { CarVec force,torque; } Forces;

static void apply(Forces *f, CarVec arm, CarVec force)
{
    f->force=cv_add(f->force,force);
    f->torque=cv_add(f->torque,cv_cross(arm,force));
}

static CarVec mass_center(const DiegoCar *c)
{
    return cv_sub(c->pos,cv_mul(c->up,MASS_DROP(c)));
}

static CarVec hub(const DiegoCar *c,int i,float travel)
{
    return car_point(c,(i<2?.5f:-.5f)*CAR_BASE,(i&1?.5f:-.5f)*CAR_TRACK,travel-.55f);
}

static void tire(DiegoCar *c, CarGround h, Forces *f, int i, float throttle, int brake)
{
    CarWheel *w=&c->wheel[i];
    CarVec p=hub(c,i,0), n=normal_at(h,p);
    float align=cv_dot(n,c->up);
    /* Signed distance to the tangent plane. Resolve along the strut axis. */
    float depth=car_radius(c)-(p.z-h(p.x,p.y))*n.z;
    float travel=align>.25f ? depth/(align*c->scale) : 0;
    w->travel=limit(travel,0,MAX_TRAVEL);
    w->center=hub(c,i,w->travel);
    CarVec arm=cv_sub(cv_sub(w->center,cv_mul(n,car_radius(c))),mass_center(c));
    CarVec v=cv_add(c->velocity,cv_cross(c->omega,arm));
    float compression=36000*w->travel+145000*fmaxf(0,travel-MAX_TRAVEL);
    w->load=travel>0 ? limit(compression-4500*cv_dot(v,n),0,32000) : 0;
    /* Ackermann steering, with the inside tire turning further. */
    float k=tanf(c->steer);
    w->steer=i<2 ? atan2f(k,1-(i&1?.5f:-.5f)*CAR_TRACK*k/CAR_BASE) : 0;
    CarVec dir=cv_add(cv_mul(c->front,cosf(w->steer)),cv_mul(c->right,sinf(w->steer)));
    CarVec side=unit(cv_cross(n,dir)), forward=cv_cross(side,n);
    float speed=cv_dot(v,forward), slip=cv_dot(v,side);
    int locked=brake && i>=2;
    if (!locked) w->spin=remainderf(w->spin+speed*(float)STEP/car_radius(c),6.2831853f);
    if (!w->load) return;

    float drive=throttle*(throttle*speed<0 ? 3400 : throttle<0 ? 1250 : 2420);
    if (throttle<0 && speed < -10) drive=0;
    if (speed>27) drive*=limit((34-speed)/7,0,1);
    float longitudinal=locked ? -speed*2600 : drive-speed*25-135*tanhf(speed*3);
    float lateral=-slip*(locked ? 360 : c->legacy ? 3200 : 5500);
    float grip=w->load*(locked ? .61f : c->legacy ? .96f : brake ? 1.2f : 1.85f);
    float scale=grip/fmaxf(grip,sqrtf(longitudinal*longitudinal+lateral*lateral));
    CarVec shear=cv_add(cv_mul(forward,longitudinal),cv_mul(side,lateral));
    apply(f,arm,cv_add(cv_mul(n,w->load),cv_mul(shear,scale)));
}

/* Skid plate and roof contacts keep the chassis above the map even
 * when the struts bottom out, or when the car lands upside down. */
static void chassis(DiegoCar *c,CarGround h,Forces *f)
{
    for (int i=0;i<8;i++) {
        float x=i&4 ? 1.f : 2.02f;
        CarVec p=car_point(c,i&1 ? x : -x,i&2 ? .85f : -.85f,i&4 ? .94f : -.34f);
        float gap=p.z-h(p.x,p.y);
        if (gap>=0) continue;
        CarVec n=normal_at(h,p), arm=cv_sub(p,mass_center(c));
        CarVec v=cv_add(c->velocity,cv_cross(c->omega,arm));
        float vn=cv_dot(v,n), load=limit(-125000*gap*n.z-6900*vn,0,56000);
        CarVec tangent=cv_sub(v,cv_mul(n,vn));
        float drag=fminf(2800,.7f*load/sqrtf(.01f+cv_dot(tangent,tangent)));
        apply(f,arm,cv_sub(cv_mul(n,load),cv_mul(tangent,drag)));
    }
}

static void integrate(DiegoCar *c,CarGround h,float gas,float turn,int brake,int boost)
{
    const float dt=(float)STEP;
    float speed=sqrtf(cv_dot(c->velocity,c->velocity));
    /* Limit high-speed lateral demand, retaining full parking lock. */
    float angle=turn*atanf(c->legacy ? .70f/(1+.019f*speed*speed) : (.88f*(c->scale/CAR_OLD_SCALE))/(1+.007f*speed*speed));
    float slew=c->legacy ? dt*2.6f/(1+.12f*speed) : dt*5.f/(1+.05f*speed);
    c->steer+=limit(angle-c->steer,-slew,slew);
    Forces f={0};
    f.force=cv_mul(c->velocity,-.62f*speed);
    f.force.z-=MASS*9.81f;
    /* Thrust through the centre of mass, independent of tire contact.
     * Empty tanks need a release before recharging to avoid pulsing. */
    c->boosting=boost && !brake && gas>=0 && c->fuel>=3;
    if (c->boosting) {
        float thrust=limit((55-cv_dot(c->velocity,c->front))/8,0,1);
        f.force=cv_add(f.force,cv_mul(c->front,MASS*19*thrust));
        c->fuel-=3;
    } else if (!boost && c->fuel<CAR_FUEL) c->fuel++;
    for (int i=0;i<4;i++) tire(c,h,&f,i,gas,brake);
    /* Anti-roll bars transfer load within an axle, never pulling a
     * wheel off the road for extra grip. */
    for (int i=0;i<4;i+=2) {
        CarWheel *l=&c->wheel[i], *r=l+1;
        float bar=limit(9600*(r->travel-l->travel),-r->load,l->load);
        l->load-=bar;
        r->load+=bar;
        f.torque=cv_add(f.torque,cv_mul(c->front,bar*CAR_TRACK*c->scale));
    }
    chassis(c,h,&f);
    c->velocity=cv_add(c->velocity,cv_mul(f.force,dt/MASS));
    CarVec center=cv_add(mass_center(c),cv_mul(c->velocity,dt));
    /* Inertia in chassis coordinates, torque and angular velocity in world space. */
    CarVec a=cv_mul(c->front,cv_dot(c->front,f.torque)/960);
    a=cv_add(a,cv_mul(c->right,cv_dot(c->right,f.torque)/2100));
    a=cv_add(a,cv_mul(c->up,cv_dot(c->up,f.torque)/2420));
    c->omega=cv_add(c->omega,cv_mul(a,dt/(c->scale*c->scale)));
    /* Damp the roll and pitch excited by a one-wheel landing without
     * slowing steering or generating a righting force in mid-air. */
    CarVec yaw=cv_mul(c->up,cv_dot(c->up,c->omega));
    CarVec tilt=cv_sub(c->omega,yaw);
    c->omega=cv_add(cv_mul(yaw,1-.5f*dt),cv_mul(tilt,1-2.8f*dt));
    CarVec rot=cv_mul(c->omega,dt);
    c->front=unit(cv_add(c->front,cv_cross(rot,c->front)));
    c->right=cv_add(c->right,cv_cross(rot,c->right));
    c->up=unit(cv_cross(c->front,c->right));
    c->right=cv_cross(c->up,c->front);
    c->pos=cv_add(center,cv_mul(c->up,MASS_DROP(c)));
    for (int i=0;i<4;i++) c->wheel[i].center=hub(c,i,c->wheel[i].travel);
    c->time+=dt;
}

void car_spawn(DiegoCar *c,CarGround h,float x,float y,float yaw,float scale)
{
    CarVec n=normal_at(h,(CarVec){x,y,0});
    CarVec right=unit(cv_cross(n,(CarVec){cosf(yaw),sinf(yaw),0}));
    *c=(DiegoCar){.scale=scale,.front=cv_cross(right,n),.up=n,.right=right,.pos={x,y,h(x,y)+.92f*scale/n.z},.fuel=CAR_FUEL};
    for (int i=0;i<4;i++) {
        CarVec p=hub(c,i,0);
        c->pos.z+=fmaxf(0,h(p.x,p.y)+car_radius(c)-.09f*c->scale-p.z);
    }
    for (int i=0;i<4;i++) c->wheel[i].center=hub(c,i,0);
}

void car_air_spawn(DiegoCar *c,CarVec pos,CarVec velocity,float yaw,float scale)
{
    *c=(DiegoCar){.scale=scale,.front={cosf(yaw),sinf(yaw),0},.right={-sinf(yaw),cosf(yaw),0},
                  .up={0,0,1},.pos=pos,.velocity=velocity,.fuel=CAR_FUEL};
    for (int i=0;i<4;i++) c->wheel[i].center=hub(c,i,0);
}

/* Sweep the chassis against the building along every separating axis.
 * A wall can be much wider than the distance travelled in one tick.
 * Testing its centre alone misses both corners and long walls. */
int car_building(DiegoCar *c,CarVec start,const CarBuilding *b)
{
    CarVec f=unit((CarVec){c->front.x,c->front.y,0}),r={-f.y,f.x,0};
    CarVec origin=cv_sub(start,b->base),path=cv_sub(c->pos,start);
    float entry=-1e9f,leave=1,shallow=1e9f;
    CarVec normal={0},out={0};
    /* Tangent planes circumscribe towers. The two car axes additionally
     * give exact face contacts regardless of vehicle heading. */
    int sides=b->radius>0 ? 8 : 4;
    for (int i=-3;i<sides;i++) {
        CarVec axis;
        float lo,hi;
        if (i==-3) {
            axis=(CarVec){0,0,1};
            lo=-.98f*c->scale;
            hi=b->height+.916f*c->scale;
        } else {
            if (i==-2) axis=f;
            else if (i==-1) axis=r;
            else if (b->radius>0) {
                float angle=i*(3.14159265f/8);
                axis=(CarVec){cosf(angle),sinf(angle),0};
            } else {
                CarVec e=cv_sub(b->corner[(i+1)&3],b->corner[i]);
                axis=unit((CarVec){-e.y,e.x,0});
                if (cv_dot(axis,axis)<.99f) continue;
            }
            lo=-b->radius;
            hi=b->radius;
            if (!b->radius) {
                lo=hi=cv_dot(axis,b->corner[0]);
                for (int j=1;j<4;j++) {
                    float p=cv_dot(axis,b->corner[j]);
                    lo=fminf(lo,p);
                    hi=fmaxf(hi,p);
                }
            }
            float pad=c->scale*(2.29f*fabsf(cv_dot(f,axis))+1.2f*fabsf(cv_dot(r,axis)));
            lo-=pad;
            hi+=pad;
        }
        float p=cv_dot(axis,origin),v=cv_dot(axis,path);
        /* A change in heading can put a corner just inside a wall. */
        if (i!=-3 && p-lo<shallow) { shallow=p-lo; out=cv_mul(axis,-1); }
        if ((i!=-3 || p>=b->height) && hi-p<shallow) { shallow=hi-p; out=axis; }
        if (fabsf(v)<.000001f) {
            if (p<lo || p>hi) return 0;
            continue;
        }
        float a=(lo-p)/v,z=(hi-p)/v;
        if (fminf(a,z)>entry) {
            entry=fminf(a,z);
            normal=v>0 ? cv_mul(axis,-1) : axis;
        }
        leave=fminf(leave,fmaxf(a,z));
        if (entry>leave || leave<0) return 0;
    }
    float correction;
    if (entry<0) {
        normal=out;
        correction=shallow-cv_dot(path,normal);
        if (correction<=0) return 0;
    } else correction=-(1-entry)*cv_dot(path,normal);
    /* Cancel only inward motion so the car can slide along a facade,
     * reverse away or drive off a roof. */
    c->pos=cv_add(c->pos,cv_mul(normal,correction+.001f));
    c->velocity=cv_sub(c->velocity,cv_mul(normal,fminf(0,cv_dot(c->velocity,normal))));
    for (int i=0;i<4;i++) c->wheel[i].center=hub(c,i,c->wheel[i].travel);
    return 1;
}

/* Sweep a trunk against the horizontal footprint, including the front
 * corners. Stop at the first contact, retaining velocity along the face. */
void car_tree(DiegoCar *c,CarVec start,CarVec trunk,float height)
{
    CarVec d=cv_sub(trunk,start), path=cv_sub(c->pos,start);
    if (fabsf(d.x)>5+fabsf(path.x) || fabsf(d.y)>5+fabsf(path.y)) return;
    CarVec f=unit((CarVec){c->front.x,c->front.y,0});
    CarVec axes[]={f,{-f.y,f.x,0}};
    float extent[]={2.28f*c->scale+.38f,1.12f*c->scale+.38f};
    float entry=-1e9f,leave=1;
    CarVec normal={0};
    for (int i=0;i<2;i++) {
        float p=cv_dot(d,axes[i]), v=cv_dot(path,axes[i]);
        if (fabsf(v)<.00001f) {
            if (fabsf(p)>extent[i]) return;
            continue;
        }
        float sign=v<0 ? -1 : 1;
        float t=(p-sign*extent[i])/v;
        if (t>entry) { entry=t; normal=cv_mul(axes[i],sign); }
        leave=fminf(leave,(p+sign*extent[i])/v);
    }
    if (entry>leave || leave<0 || cv_dot(normal,d)<=0) return;
    float t=fmaxf(entry,0), z=start.z+t*path.z-trunk.z;
    if (z>height+1.1f*(c->scale/CAR_OLD_SCALE) || z< -1.25f*(c->scale/CAR_OLD_SCALE)) return;
    /* A glancing hit may still slide down the trunk or along the flank. */
    c->pos=cv_sub(c->pos,cv_mul(normal,cv_dot(normal,path)*(1-t)));
    c->velocity=cv_sub(c->velocity,cv_mul(normal,fmaxf(0,cv_dot(normal,c->velocity))));
    for (int i=0;i<4;i++) c->wheel[i].center=hub(c,i,c->wheel[i].travel);
}

void car_advance(DiegoCar *c, CarGround h, double dt, float throttle, float steer, int brake, int boost)
{
    /* Drop time spent with the window stalled instead of taking a giant step. */
    c->remainder+=fmin(.1,fmax(0,dt));
    while (c->remainder+1e-10>=STEP) {
        integrate(c,h,throttle,steer,brake,boost);
        c->remainder-=STEP;
    }
}

/* The game's aim box is measured in 320-wide view pixels. Use the gun
 * axis, so a camera change cannot steer the shot or change a replay. */
int car_in_sight(CarVec offset, CarVec direction, CarVec right, int pixels)
{
    float depth=cv_dot(offset,direction);
    if (pixels<=0 || depth<=1.2f) return 0;
    float limit=pixels*depth/176.f;
    return fabsf(cv_dot(offset,right))<limit &&
           fabsf(cv_dot(offset,cv_cross(direction,right)))<limit;
}

/* Only speed into the wall counts. Parking bumps and glancing scrapes
 * are harmless, while a direct boost hit can destroy an installation. */
int car_building_damage(float closing_speed)
{
    if (closing_speed<=8) return 0;
    return (int)fminf(6000,2.f*(closing_speed*closing_speed-64));
}

int car_ram_damage(float closing_speed)
{
    if (closing_speed<=3) return 0;
    return (int)fminf(900,.44f*closing_speed*closing_speed);
}

typedef struct {
    CarVec pos,velocity,front,right,up;
} RamPose;

static int ram_pose(RamPose *p,const MatchCar *car,const MatchMotion *m)
{
    if (!car || !m || !match_car_valid(car) || !(car->flags&CAR_SEATED) ||
        !m->generation || m->grounded>1 || m->reserved) return 0;
    p->pos=cv_mul((CarVec){car->x,car->y,car->z},1.f/256);
    p->velocity=cv_mul((CarVec){m->velocity[0],m->velocity[1],m->velocity[2]},.01f);
    if (cv_dot(p->velocity,p->velocity)>120.f*120.f) return 0;
    const int8_t *a=car->axes;
    p->front=unit((CarVec){a[0],a[1],a[2]});
    p->right=unit((CarVec){a[3],a[4],a[5]});
    p->up=unit(cv_cross(p->front,p->right));
    /* Axis lengths alone do not guarantee a right-handed frame. */
    if (fabsf(cv_dot(p->front,p->right))>.025f ||
        cv_dot(p->up,unit((CarVec){a[6],a[7],a[8]}))<.999f) return 0;
    p->right=cv_cross(p->up,p->front);
    return 1;
}

static CarVec ram_lerp(CarVec a,CarVec b,float t)
{
    return cv_add(a,cv_mul(cv_sub(b,a),t));
}

static RamPose ram_frame(const RamPose *a,const RamPose *b,float t)
{
    RamPose p={0};
    p.front=unit(ram_lerp(a->front,b->front,t));
    p.up=unit(cv_cross(p.front,ram_lerp(a->right,b->right,t)));
    p.right=cv_cross(p.up,p.front);
    p.velocity=ram_lerp(a->velocity,b->velocity,t);
    return p;
}

static int ram_in_map(CarVec p)
{
    return p.x>=0 && p.x<=3072 && p.y>=0 && p.y<=3072 && p.z>=-768 && p.z<=1536;
}

static CarVec ram_local(CarVec d,const RamPose *p)
{
    return (CarVec){cv_dot(d,p->front),cv_dot(d,p->right),cv_dot(d,p->up)};
}

/* Native impacts() chassis and suit radius. Advance the moving sphere
 * to the box's nearest tangent plane. Re-evaluating the normal there
 * rounds off the corners and prevents full-speed hits along the flank. */
static float ram_sweep(CarVec a,CarVec b,CarVec *normal)
{
    const float x=2.28f*CAR_SCALE,y=1.12f*CAR_SCALE,z=1.4f*CAR_SCALE/CAR_OLD_SCALE;
    float t=0;
    for (int i=0;i<12;i++) {
        CarVec p=ram_lerp(a,b,t);
        CarVec closest={limit(p.x,-x,x),limit(p.y,-y,y),limit(p.z,-z,z)};
        CarVec gap=cv_sub(p,closest);
        float distance=sqrtf(cv_dot(gap,gap));
        if (distance<.00001f) return -1; /* already inside */
        *normal=cv_mul(gap,1.f/distance);
        float approach=cv_dot(cv_sub(a,b),*normal);
        if (approach<=.00001f) return -1;
        if (distance<=.55001f) return t;
        t+=(distance-.55f)/approach;
        if (t>1) return -1;
    }
    return -1;
}

int car_ram_contact(const MatchCar *before,const MatchMotion *previous,
                    const MatchCar *after,const MatchMotion *motion,
                    CarVec start,CarVec end,CarVec velocity,CarVec *impulse)
{
    RamPose a,b;
    if (!impulse) return 0;
    *impulse=(CarVec){0};
    if (!ram_pose(&a,before,previous) || !ram_pose(&b,after,motion) ||
        before->epoch!=after->epoch || previous->generation!=motion->generation) return 0;
    uint32_t ms=motion->stamp-previous->stamp;
    if (!ms || ms>250) return 0;
    float dt=ms*.001f;
    CarVec path=cv_sub(b.pos,a.pos), pilot=cv_sub(end,start);
    float max_move=2+120*dt;
    if (!ram_in_map(start) || !ram_in_map(end) || !(cv_dot(velocity,velocity)<=120.f*120.f) ||
        cv_dot(pilot,pilot)>max_move*max_move || cv_dot(path,path)>max_move*max_move) return 0;
    /* Replication and the fixed 120 Hz solver sample different clocks.
     * Allow one solver step, braking and some suspension movement. */
    float speed=sqrtf(fmaxf(cv_dot(a.velocity,a.velocity),cv_dot(b.velocity,b.velocity)));
    CarVec change=cv_sub(b.velocity,a.velocity);
    float slack=.08f+speed*(float)STEP+dt*(3+.5f*sqrtf(cv_dot(change,change)));
    CarVec error=cv_sub(path,cv_mul(cv_add(a.velocity,b.velocity),dt*.5f));
    if (cv_dot(path,path)<.0001f || cv_dot(error,error)>slack*slack) return 0;
    float turn=fminf(cv_dot(a.front,b.front),fminf(cv_dot(a.up,b.up),cv_dot(a.right,b.right)));
    if (turn<cosf(.04f+dt*6)) return 0;

    /* Subdivide only to track rotation. Each subinterval sweeps the
     * entire relative path, including vertical motion during a jump. */
    CarVec d0=cv_sub(start,a.pos),d1=cv_sub(end,b.pos);
    CarVec local=ram_local(d0,&a);
    int steps=turn>.99999f ? 1 : (ms+31)/32;
    for (int i=1;i<=steps;i++) {
        float t=(float)i/steps;
        RamPose p=i==steps ? b : ram_frame(&a,&b,t);
        CarVec next=ram_local(ram_lerp(d0,d1,t),&p),normal;
        float hit=ram_sweep(local,next,&normal);
        local=next;
        if (hit<0) continue;
        t=(i-1+hit)/steps;
        p=ram_frame(&a,&b,t);
        CarVec n=cv_add(cv_mul(p.front,normal.x),cv_add(cv_mul(p.right,normal.y),cv_mul(p.up,normal.z)));
        float into=cv_dot(p.velocity,n);
        if (into<=3 || cv_dot(path,n)<=0) return 0;
        int damage=car_ram_damage(into-cv_dot(velocity,n));
        if (!damage) return 0;
        /* Match the native pilot launch on a direct hit. Only transfer
         * the component into the suit on a glancing hit. */
        *impulse=cv_mul(n,into*(48000.f/65536));
        impulse->z=into*(19000.f/65536);
        return damage;
    }
    return 0;
}
