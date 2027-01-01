/* Drive in the mission, with the pilot's real body, weapons and damage
 * handlers. Only the game thread moves the car or touches EDMS. */
#include "g3_a.h"
#include "g8_c.h"
#include "drive.h"
#include "pvp.h"
#include "platform.h"
#include <SDL3/SDL.h>
#include <math.h>
#include <string.h>
#include <stdlib.h>

extern long map_2949C4(long x,long y);
extern long game_35B77C;
extern unsigned char game_in_mission;
extern short hud_441355,hud_441357;

#define METRES (6.f/65536)
#define EDGE (512.f*6)
#define RAD (6.28318530718f/65536)
enum { GAS=1, REVERSE=2, LEFT_KEY=4, RIGHT_KEY=8, BRAKE_KEY=16, DOOR=32 };
enum { HELD=1, PRESSED=2 };
enum { ABSENT, PARKED, NEARBY, SEATED };
static SDL_AtomicInt disabled, trees, lock_request, riders;
static SDL_AtomicInt keys, command, status, kmh, cabin;
static SDL_AtomicInt charge, trigger, ram;
static unsigned ram_until;
static int firing, gun_active;
static unsigned last_shot;
static CarVec muzzle;
static int present;
static DrivePose vehicle;
static unsigned next_hit[GAME_MAX_ENTITIES];

/* A passenger still owns a separate parked (or rolling) car. Keep the
 * last confirmed seat pose for dismounts after a driver disappears. */
static DrivePose match_poses[MATCH_CARS];
static int match_count, match_occupants;
static uint8_t match_drivers[GAME_MAX_ENTITIES], match_pose_index[MATCH_CARS];
static uint8_t match_shared[MATCH_CARS+2]; /* indexed by drive_match_driver() */
static unsigned match_code, car_generation;
static SDL_AtomicInt ride_seat, ride_offer; /* offer is driver + 1, -1 while waiting */
static struct {
    DrivePose pose;
    unsigned code, generation;
    int grounded;
} ride;

static void clear_ride(void)
{
    memset(&ride,0,sizeof ride);
    SDL_SetAtomicInt(&ride_seat,0);
    SDL_SetAtomicInt(&ride_offer,0);
}

void drive_mission_begin(void)
{
    clear_ride();
    match_code=0;
    vehicle=(DrivePose){0};
    present=0;
    SDL_SetAtomicInt(&lock_request,0);
    SDL_SetAtomicInt(&riders,0);
    gun_active=0;
    SDL_SetAtomicInt(&status,ABSENT);
    SDL_SetAtomicInt(&cabin,0);
    SDL_SetAtomicInt(&command,0);
    SDL_SetAtomicInt(&keys,0);
    SDL_SetAtomicInt(&trigger,0);
    SDL_SetAtomicInt(&ram,0);
    ram_until=0;
    memset(next_hit,0,sizeof next_hit);
}

int drive_enabled(void) { return !SDL_GetAtomicInt(&disabled); }
void drive_set_enabled(int on) { SDL_SetAtomicInt(&disabled,!on); }
int drive_trees(void) { return SDL_GetAtomicInt(&trees); }
void drive_set_trees(int on) { SDL_SetAtomicInt(&trees,!!on); }
void drive_request(void) { if (drive_enabled()) SDL_SetAtomicInt(&command,DEMO_CAR_SPAWN); }
void drive_lock(void) { SDL_SetAtomicInt(&lock_request,1); }
void drive_clear_keys(void) { SDL_SetAtomicInt(&lock_request,0); SDL_SetAtomicInt(&keys,0); SDL_SetAtomicInt(&trigger,0); }
/* Latch even a click shorter than a physics tick. */
void drive_trigger(int down)
{
    if (down) SDL_SetAtomicInt(&trigger,HELD|PRESSED);
    else if (!SDL_CompareAndSwapAtomicInt(&trigger,HELD|PRESSED,PRESSED))
        SDL_CompareAndSwapAtomicInt(&trigger,HELD,0);
}
int drive_seated(void) { return game_in_mission && !game_35B77C && SDL_GetAtomicInt(&status)==SEATED; }
int drive_riding(void) { return SDL_GetAtomicInt(&ride_seat); }

/* Camera choice is local to the display and never changes recorded input. */
int drive_view(void)
{
    if (!drive_seated() || hud_38FC80) return DRIVE_FOOT;
    return SDL_GetAtomicInt(&cabin) ? DRIVE_CAB : DRIVE_CHASE;
}

int drive_key(int code,int down,int repeat)
{
    int mode=SDL_GetAtomicInt(&status);
    if (!game_in_mission || game_35B77C || mode<NEARBY) return 0;
    if (down && hud_38FC80 && mode==SEATED) return 0;
    if (code==SDL_SCANCODE_F) {
        if (down && !repeat) SDL_SetAtomicInt(&command,DOOR);
        return 1;
    }
    if (mode!=SEATED) return 0;
    if (code==SDL_SCANCODE_G) {
        if (down && !repeat) SDL_SetAtomicInt(&cabin,!SDL_GetAtomicInt(&cabin));
        return 1;
    }
    int bit=code==SDL_SCANCODE_W ? GAS : code==SDL_SCANCODE_S ? REVERSE :
            code==SDL_SCANCODE_A ? LEFT_KEY : code==SDL_SCANCODE_D ? RIGHT_KEY :
            code==SDL_SCANCODE_SPACE ? BRAKE_KEY : code==SDL_SCANCODE_LSHIFT ? DEMO_BOOST : 0;
    if (!bit) return 0;
    if (drive_riding()) return 1;
    int old=SDL_GetAtomicInt(&keys);
    SDL_SetAtomicInt(&keys,down ? old|bit : old&~bit);
    return 1;
}

int drive_hint(char *text,int length)
{
    int mode=SDL_GetAtomicInt(&status);
    if (game_35B77C || hud_38FC80) return 0;
    if (mode==SEATED) {
        int seat=drive_riding();
        if (seat) {
            const char *place=seat==1 ? "FRONT RIGHT" : seat==2 ? "REAR LEFT" : "REAR RIGHT";
            SDL_snprintf(text,length,"PASSENGER   %s   %d KM/H",place,SDL_GetAtomicInt(&kmh));
            return 1;
        }
        int hit=SDL_GetAtomicInt(&ram);
        SDL_snprintf(text,length,"%d KM/H   BOOST %d%%",SDL_GetAtomicInt(&kmh),SDL_GetAtomicInt(&charge));
        int n=SDL_GetAtomicInt(&riders);
        if (n) SDL_snprintf(text+strlen(text),length-strlen(text),port_pvp ? "   Riders %d/%d" : "   Squad %d/%d",n&15,n>>4);
        if (hit) SDL_snprintf(text+strlen(text),length-strlen(text),"    RAM -%d HP",hit);
    }
    else if (mode==NEARBY) {
        int offer=SDL_GetAtomicInt(&ride_offer);
        if (offer<0) SDL_snprintf(text,length,"Requesting seat    F  Cancel");
        else if (offer) SDL_snprintf(text,length,"DIEGOCAR P%d    F  Ride as passenger",offer);
        else SDL_snprintf(text,length,"DIEGOCAR      F  Enter vehicle");
    }
    else return 0;
    return 1;
}

static float ground(float x,float y)
{
    return map_2949C4((long)(SDL_clamp(x,.1f,EDGE-.1f)/METRES),
                      (long)(SDL_clamp(y,.1f,EDGE-.1f)/METRES))*METRES;
}

static CarVec location(const GameEntity *e)
{
    return (CarVec){e->x*METRES,e->y*METRES,e->z*METRES};
}

static void move_suit(int id,CarVec p,CarVec v)
{
    State st={.X=(long)(p.x*65536),.Y=(long)(p.y*65536),.Z=(long)(p.z*65536)};
    st.X_dot=(long)(v.x*65536);
    st.Y_dot=(long)(v.y*65536);
    st.Z_dot=(long)(v.z*65536);
    EDMS_holistic_teleport(game_entities[id].body,&st);
    physics_2D3C80(id);
}

static void place_pilot(GameEntity *pilot,CarVec p)
{
    move_suit((int)(pilot-game_entities),p,(CarVec){0});
}

static int squad_member(int seat)
{
    if (seat+1>=game_391E4C) return 0;
    GameSpeaker *m=&game_391E50[seat+1];
    short id;
    memcpy(&id,m->g_02,sizeof id);
    if (m->active!=1 || id<=0 || id>=GAME_MAX_ENTITIES || id==game_player_entity) return 0;
    GameEntity *e=&game_entities[id];
    return e->active && e->body && e->cls==1 ? id : 0;
}

int drive_passenger(int id)
{
    /* Do not bracket or acquire the other people in our own cabin.
     * Their bodies remain ordinary targets to every outside observer. */
    if (port_pvp && id!=game_player_entity) {
        int car=drive_match_driver(game_player_entity);
        return car && drive_match_driver(id)==car;
    }
    if (!present || !vehicle.seated || id<=0) return 0;
    for (int i=0;i<3;i++) if (vehicle.passengers[i]==id) return 1;
    return 0;
}

static void collect_buildings(CarVec origin);
static float supported_height(const DiegoCar *c,float x,float y);

/* Seat zero is the driver. Use horizontal offsets even after a rollover. */
static void dismount(int id,int seat,const DiegoCar *c,int grounded)
{
    float yaw=atan2f(c->front.y,c->front.x), x=seat>=2 ? -1.4f : 1.0f, y=seat&1 ? 3.f : -3.f;
    x*=c->scale/CAR_OLD_SCALE;
    y+=copysignf(1.5f*(c->scale-CAR_OLD_SCALE),y);
    CarVec p={c->pos.x+cosf(yaw)*x-sinf(yaw)*y,c->pos.y+sinf(yaw)*x+cosf(yaw)*y,c->pos.z};
    /* Dismount on foot when the car is grounded. An airborne exit
     * still carries the occupants along the same ballistic path. */
    p.x=SDL_clamp(p.x,.1f,EDGE-.1f);
    p.y=SDL_clamp(p.y,.1f,EDGE-.1f);
    float floor=(c->scale==CAR_OLD_SCALE ? ground(p.x,p.y) : supported_height(c,p.x,p.y))+1.1f;
    p.z=grounded ? floor : fmaxf(p.z,floor);
    move_suit(id,p,grounded ? (CarVec){0} : c->velocity);
    next_hit[id]=game_time+1000;
}

static int wheel_contact(const DiegoCar *c)
{
    for (int i=0;i<4;i++) if (c->wheel[i].load>0) return 1;
    return 0;
}

static void leave_seat(int id,int seat)
{
    const DiegoCar *c=&vehicle.car;
    dismount(id,seat,c,c->scale!=CAR_OLD_SCALE && wheel_contact(c));
}

/* Positive entries are riding, negative entries have orders to board.
 * Match by entity since the MFD compacts its roster after a casualty. */
int drive_boarding(int id)
{
    for (int i=0;i<3;i++)
        if (vehicle.passengers[i] && (!id || abs(vehicle.passengers[i])==id)) return 1;
    return 0;
}

void drive_order(int id,int board)
{
    if (port_pvp || !present || !vehicle.seated) return;
    for (int i=0;i<3;i++) {
        int e=squad_member(i);
        if (!e || (id && id!=e)) continue;
        if (board && !drive_boarding(e)) {
            for (int j=0;j<3;j++) if (!vehicle.passengers[j]) {
                vehicle.passengers[j]=-e;
                if (game_entities[e].f21) mfddata_2667AC(game_entities[e].f21,5);
                break;
            }
        } else if (!board) {
            for (int j=0;j<3;j++) if (abs(vehicle.passengers[j])==e) {
                if (vehicle.passengers[j]>0) leave_seat(e,j+1);
                vehicle.passengers[j]=0;
            }
        }
    }
}

static void passengers(void)
{
    DiegoCar *c=&vehicle.car;
    int count=0;
    for (int i=0;i<3;i++) {
        int id=abs(vehicle.passengers[i]);
        if (!id) continue;
        if (id!=squad_member(0) && id!=squad_member(1) && id!=squad_member(2)) {
            vehicle.passengers[i]=0;
            continue;
        }
        count+=16;
        if (vehicle.passengers[i]<0) {
            CarVec d=cv_sub(location(&game_entities[id]),c->pos);
            if (cv_dot(d,d)>20*20 || fabsf(d.z)>5) continue;
            vehicle.passengers[i]=id;
        }
        count++;
        move_suit(id,car_point(c,i ? -1.18f : .72f,i==1 ? -.65f : .65f,0),(CarVec){0});
    }
    SDL_SetAtomicInt(&riders,count);
}

/* Both views and the mounted suit weapon use the same independent sight. */
CarVec drive_eye(const DiegoCar *c)
{
    int seat=drive_riding();
    if (!seat) return car_point(c,-.09f,-.32f,.77f);
    return car_point(c,seat==1 ? -.09f : -.84f,seat==2 ? -.38f : .38f,seat==1 ? .77f : .83f);
}

void drive_angles(unsigned short *yaw,unsigned short *pitch)
{
    *yaw=game_entities[game_player_entity].heading+hud_441355;
    *pitch=hud_441357;
    const DiegoCar *c=ride.code ? &ride.pose.car : &vehicle.car;
    if (c->scale!=CAR_OLD_SCALE) {
        /* Follow the slope in the direction we look. The camera, lock
         * and muzzle must agree even when looking out of a side window. */
        float a=*yaw*RAD;
        float slope=cosf(a)*c->up.x+sinf(a)*c->up.y;
        float look=(short)*pitch*RAD+.035f+.80f*asinf(SDL_clamp(slope,-.9f,.9f));
        *pitch=(short)(SDL_clamp(look,-1.32f,1.32f)/RAD);
    }
}

int drive_muzzle(long *x,long *y,long *z)
{
    if (!firing) return 0;
    *x=(long)(muzzle.x/METRES);
    *y=(long)(muzzle.y/METRES);
    *z=(long)(muzzle.z/METRES);
    return 1;
}

/* Drive-by fire bypasses the visor's held-trigger bit. Release our own
 * loop on the game thread, leaving single-shot sounds to finish. */
void drive_stop_fire(void)
{
    if (!gun_active) return;
    gun_active=0;
    if (game_in_mission && game_player_slot>=0 && game_player_slot<GAME_MAX_PBA)
        weapons_290858();
}

static CarVec sight_line(void)
{
    ushort yaw,pitch;
    drive_angles(&yaw,&pitch);
    float a=yaw*RAD,b=(short)pitch*RAD;
    return (CarVec){cosf(a)*cosf(b),sinf(a)*cosf(b),-sinf(b)};
}

static int target_point(int id,CarVec *point)
{
    if (id<=0 || id>=GAME_MAX_ENTITIES || id==game_player_entity || drive_passenger(id)) return 0;
    GameEntity *e=&game_entities[id];
    if (!e->active || e->cls<1 || e->cls>4) return 0;
    *point=location(e);
    return 1;
}

int drive_target(CarVec *target)
{
    return target_point(targ_current,target);
}

static int assisted(CarVec offset,CarVec dir,int pixels)
{
    float yaw=(game_entities[game_player_entity].heading+hud_441355)*RAD;
    CarVec right={-sinf(yaw),cosf(yaw),0};
    return hud_35A944 && car_in_sight(offset,dir,right,pixels);
}

int drive_assisted(void)
{
    CarVec point;
    if ((!vehicle.seated && !ride.code) || !drive_target(&point)) return 0;
    CarVec eye=drive_eye(&drive_pose()->car);
    return assisted(cv_sub(point,eye),sight_line(),port_aim_box_now());
}

static void acquire(const DiegoCar *c)
{
    CarVec eye=drive_eye(c),dir=sight_line();
    float best=.985f;
    short chosen=0;
    /* The helmet's target rectangles are in a different camera. Use
     * the sight and the game's sensor/target rules in both car views. */
    for (int id=1;id<GAME_MAX_ENTITIES;id++) {
        CarVec point;
        if (!target_point(id,&point) || !targ_view || !targ_ok(id,0)) continue;
        CarVec d=cv_sub(point,eye);
        float alignment=cv_dot(d,dir)/sqrtf(fmaxf(1,cv_dot(d,d)));
        if (alignment<=best) continue;
        float step=3.f/sqrtf(cv_dot(d,d));
        int clear=1;
        for (float t=step;t<1;t+=step) {
            CarVec p=cv_add(eye,cv_mul(d,t));
            if (ground(p.x,p.y)>p.z) { clear=0; break; }
        }
        if (clear) { best=alignment; chosen=id; }
    }
    helm_262D4C(chosen==targ_current ? 0 : chosen);
}

static void fire_weapon(const DiegoCar *c,unsigned aim)
{
    CarVec dir=sight_line(),eye=drive_eye(c);
    int locked=0;
    CarVec target=cv_add(eye,cv_mul(dir,60)),point;
    if (!c->legacy && drive_target(&point)) {
        CarVec d=cv_sub(point,eye);
        float range=sqrtf(cv_dot(d,d));
        int box=aim==DEMO_AIM_CLASSIC ? AIM_CLASSIC : aim==DEMO_AIM_SMALL ? AIM_SMALL : 0;
        /* Only old input tapes used the original wide lock cone. */
        if (aim ? assisted(d,dir,box) : range>1.2f && cv_dot(d,dir)>range*.7071f) {
            dir=cv_mul(d,1/range);
            target=point;
            locked=targ_current;
        }
    }
    muzzle=cv_add(eye,cv_mul(dir,1.2f));
    /* The normal fire path checks readiness, consumes ammo/energy and
     * handles projectiles, recoil, sound and custom suit weapons. */
    firing=1;
    int result=pbasim_28A878(game_player_slot,(long)(target.x/METRES),(long)(target.y/METRES),
                            (long)(target.z/METRES),locked,1,0);
    firing=0;
    if (!result) {
        gun_active=1;
        last_shot=game_time;
    } else if (game_time-last_shot>=150) {
        /* As on foot, silence the laser when the suit runs out of energy. */
        drive_stop_fire();
    }
}

/* Use the map's shape height, independent of cosmetic tree scaling.
 * Class zero includes rocks, low brush and destroyed stumps as well. */
static float trunk_height(int type)
{
    ulong ref;
    memcpy(&ref,drawobj_cls0_models+type*8,sizeof ref);
    unsigned id=ref>>16,k=ref&65535;
    if (k>=14 || (id!=1160 && id!=1161) || ((id==1160 ? 0x5e0 : 0xe0)>>k&1)) return 0;
    float h=interact_2986C0(interact_2973E8(0,type))*METRES;
    return h>=2 ? h : 0;
}

static void hit_trees(DiegoCar *c,CarVec start)
{
    if (!drawobj_cls0_models) return;
    for (int i=1;i<GAME_MAX_ENTITIES;i++) {
        GameEntity *e=&game_entities[i];
        if (!e->active || e->cls || G6B_C0_DEAD(e->slot)) continue;
        CarVec p=location(e);
        if (fabsf(p.x-start.x)>12 || fabsf(p.y-start.y)>12) continue;
        float h=trunk_height(e->type);
        if (h) car_tree(c,start,p,h);
    }
    /* A 4x4 group stays tiled until the game materialises its entities. */
    int x0=SDL_max(0,(int)((fminf(start.x,c->pos.x)-5)/24));
    int x1=SDL_min(127,(int)((fmaxf(start.x,c->pos.x)+5)/24));
    int y0=SDL_max(0,(int)((fminf(start.y,c->pos.y)-5)/24));
    int y1=SDL_min(127,(int)((fmaxf(start.y,c->pos.y)+5)/24));
    for (int x=x0;x<=x1;x++) for (int y=y0;y<=y1;y++) {
        int g=game_3C5E1C[x][y];
        if (!g) continue;
        for (int i=0;i<tile_groups[g].count;i++) {
            TileTmpl *t=&tile_tmpls[tile_groups[g].first+i];
            if (t->cls) continue;
            float h=trunk_height(t->type);
            if (!h) continue;
            fix xyz[3];
            memcpy(xyz,t->pos,sizeof xyz);
            CarVec p={24*x+xyz[0]*METRES,24*y+xyz[1]*METRES,xyz[2]*METRES};
            p.z+=ground(p.x,p.y);
            car_tree(c,start,p,h);
        }
    }
}

/* The same class-four collision resources as ObjectInteraction. Work in
 * metres and rotate the local polygon once, before the suspension substeps. */
static CarBuilding buildings[GAME_MAX_ENTITIES];
static short building_id[GAME_MAX_ENTITIES];
static int nbuildings;

static void nearby_building(int id,int type,CarVec base,ushort heading,CarVec origin)
{
    if (nbuildings>=GAME_MAX_ENTITIES) return;
    ShapeItem *s=interact_2973E8(4,type);
    if (!s || s->type<1 || s->type>3) return;
    fix *tail=SHAPE_TAIL(s);
    CarBuilding b={.base=base};
    float range=0;
    if (s->type==1) {
        if (s->npts!=4) return;
        float a=heading*RAD,cs=cosf(a),sn=sinf(a);
        for (int j=0;j<4;j++) {
            float x=s->pt[j][0]*METRES,y=s->pt[j][1]*METRES;
            b.corner[j]=(CarVec){x*cs-y*sn,x*sn+y*cs,0};
            range=fmaxf(range,fabsf(x)+fabsf(y));
            b.height=fmaxf(b.height,tail[j]*METRES);
        }
    } else {
        range=b.radius=tail[0]*METRES;
        b.height=tail[s->type==3]*METRES;
    }
    /* Leave the thin, driveable landing pads alone. Allow for a full
     * boosted step plus the diagonal from beltline to bumper. */
    if (b.height<.35f || fabsf(origin.x-base.x)>range+12 || fabsf(origin.y-base.y)>range+12) return;
    building_id[nbuildings]=id;
    buildings[nbuildings++]=b;
}

static void collect_buildings(CarVec origin)
{
    nbuildings=0;
    if (!shape_tables[4]) return;
    for (int i=1;i<GAME_MAX_ENTITIES;i++) {
        GameEntity *e=&game_entities[i];
        if (e->active && e->cls==4 && !e->body && !game_cls4[e->slot][0x78])
            nearby_building(i,e->type,location(e),e->heading,origin);
    }
    int gx=(int)(origin.x/24),gy=(int)(origin.y/24);
    for (int x=SDL_max(0,gx-2);x<=SDL_min(127,gx+2);x++)
        for (int y=SDL_max(0,gy-2);y<=SDL_min(127,gy+2);y++) {
            int g=game_3C5E1C[x][y];
            if (!g) continue;
            for (int i=0;i<tile_groups[g].count;i++) {
                TileTmpl *t=&tile_tmpls[tile_groups[g].first+i];
                if (t->cls!=4) continue;
                fix xyz[3];
                memcpy(xyz,t->pos,sizeof xyz);
                CarVec p={24*x+xyz[0]*METRES,24*y+xyz[1]*METRES,xyz[2]*METRES};
                p.z+=ground(p.x,p.y);
                nearby_building(0,t->type,p,0,origin);
            }
        }
}

/* Support tires on top of the same collision prism that stops a fall.
 * A tire alongside a wall must never treat the wall as a steep ramp. */
static float supported_height(const DiegoCar *c,float x,float y)
{
    float h=ground(x,y);
    for (int i=0;i<nbuildings;i++) {
        const CarBuilding *b=buildings+i;
        float z=b->base.z+b->height;
        if (z<=h || c->pos.z<z+.75f*c->scale) continue;
        float dx=x-b->base.x,dy=y-b->base.y;
        if (b->radius>0) {
            if (dx*dx+dy*dy<=b->radius*b->radius) h=z;
        } else {
            int pos=0,neg=0;
            for (int j=0;j<4;j++) {
                CarVec a=b->corner[j],d=cv_sub(b->corner[(j+1)&3],a);
                float cross=d.x*(dy-a.y)-d.y*(dx-a.x);
                pos|=cross>0;
                neg|=cross<0;
            }
            if (!(pos && neg)) h=z;
        }
    }
    return h;
}

static float road_height(float x,float y)
{
    return supported_height(&vehicle.car,x,y);
}

static void hit_buildings(DiegoCar *c,CarVec start)
{
    for (int i=0;i<nbuildings;i++) {
        int id=building_id[i];
        CarVec before=c->velocity;
        if (!car_building(c,start,&buildings[i]) || !id || game_time<next_hit[id]) continue;
        CarVec lost=cv_sub(before,c->velocity);
        int damage=car_building_damage(sqrtf(cv_dot(lost,lost)));
        if (!damage) continue;
        int hp=objdmg_get_hp(id);
        if (!hp) continue;
        /* Let the mission process the explosion, objective and wreckage
         * in its normal death pass, outside the collision iteration. */
        objdmg_impact(id,game_player_entity,damage);
        SDL_SetAtomicInt(&ram,hp-objdmg_get_hp(id));
        ram_until=game_time+850;
        next_hit[id]=game_time+600;
    }
}

/* Sweep the chassis between ticks. */
static void impacts(DiegoCar *c,CarVec start,int combat)
{
    CarVec path=cv_sub(c->pos,start);
    float span=cv_dot(path,path);
    for (int i=1;i<GAME_MAX_ENTITIES;i++) {
        GameEntity *e=&game_entities[i];
        if (i==game_player_entity || drive_passenger(i) || !e->active || e->cls<1 || e->cls>4) continue;
        /* Remote bodies belong to their pilots. A local bumper must not
         * knock the replica away from its network position. */
        if (port_pvp && pvp_is_remote(i)) continue;
        if (e->cls==4 && !e->body && c->scale!=CAR_OLD_SCALE) continue;
        CarVec rel=cv_sub(location(e),start);
        if (fabsf(rel.x)>12 || fabsf(rel.y)>12 || fabsf(rel.z)>6) continue;
        float t=span>.00001f ? SDL_clamp(cv_dot(path,rel)/span,0.f,1.f) : 0;
        CarVec d=cv_sub(rel,cv_mul(path,t));
        float r=e->cls==1 ? .55f : 1.3f;
        if (fabsf(cv_dot(d,c->up))>1.4f*(c->scale/CAR_OLD_SCALE)+r || fabsf(cv_dot(d,c->right))>c->scale*1.12f+r ||
            fabsf(cv_dot(d,c->front))>c->scale*2.28f+r) continue;
        CarVec n=cv_mul(d,1.f/sqrtf(fmaxf(.01f,cv_dot(d,d))));
        float speed=cv_dot(c->velocity,n);
        if (speed<=0) continue;
        /* The bumper transfers momentum once. Don't brake against the
         * same airborne suit again on every frame of the overlap. */
        if (combat && e->cls==1 && game_time<next_hit[i]) continue;
        if (speed>3 && game_time>=next_hit[i]) {
            if (combat) {
                State st={0};
                if (e->body) EDMS_get_state(e->body,&st);
                CarVec v={st.X_dot/65536.f,st.Y_dot/65536.f,st.Z_dot/65536.f};
                int damage=car_ram_damage(speed-cv_dot(v,n));
                if (e->cls==1 && !damage) continue;
                int hp=objdmg_get_hp(i);
                if (damage && hp) {
                    /* Ordinary body contacts are damage mode zero. Use the
                     * same player-owned impact and deferred death as Arsenal. */
                    objdmg_impact(i,game_player_entity,damage);
                    SDL_SetAtomicInt(&ram,hp-objdmg_get_hp(i));
                    ram_until=game_time+850;
                }
            } else {
                /* Preserve the original collision messages on old tapes. */
                physics_2D672C(0,0,i,i,(int)fminf(230,.44f*speed*speed),0,0,NULL);
            }
            if (e->body && e->cls!=4) {
                EDMS_set_X_dot(e->body,(fix)(c->velocity.x*48000));
                EDMS_set_Y_dot(e->body,(fix)(c->velocity.y*48000));
                EDMS_set_Z_dot(e->body,(fix)(speed*(combat && e->cls==1 ? 19000 : 11500)));
            }
            next_hit[i]=game_time+600;
        }
        float stop=e->cls==1 ? .22f : e->cls==4 ? 1.05f : .7f;
        c->velocity=cv_sub(c->velocity,cv_mul(n,stop*speed));
        if (e->cls==4) c->pos=start;
    }
}

static void new_generation(void)
{
    if (!++car_generation) ++car_generation;
}

static float entry_distance(const DiegoCar *c,CarVec p)
{
    CarVec delta=cv_sub(c->pos,p);
    float reach=4.8f+2.28f*(c->scale-CAR_OLD_SCALE);
    float d=cv_dot(delta,delta);
    return d<reach*reach ? d : -1.f;
}

static void place_rider(GameEntity *pilot)
{
    unsigned seat=match_place(ride.code);
    CarVec p=car_point(&ride.pose.car,seat==1 ? .44f : -.98f,seat==2 ? -.53f : .53f,0);
    place_pilot(pilot,p);
}

static void leave_ride(void)
{
    int id=game_player_entity;
    if (ride.code) {
        drive_stop_fire();
        drive_clear_keys();
        SDL_SetAtomicInt(&cabin,0);
        if (id>0 && id<GAME_MAX_ENTITIES && game_entities[id].active && game_entities[id].body) {
            collect_buildings(ride.pose.car.pos);
            dismount(id,match_place(ride.code),&ride.pose.car,ride.grounded);
        }
    }
    if (id>0 && id<GAME_MAX_ENTITIES) match_drivers[id]=vehicle.seated ? MATCH_CARS+1 : 0;
    if (!vehicle.seated) SDL_SetAtomicInt(&status,present ? PARKED : ABSENT);
    clear_ride();
    /* Retire the request serial even after a timeout. A delayed snapshot
     * of the disappearing driver must not put us back in that seat. */
    pvp_ride(-1);
}

void drive_tick(void)
{
    if (!game_in_mission || game_paused || game_player_entity<=0 ||
        game_player_entity>=GAME_MAX_ENTITIES) return;
    if (port_pvp && !pvp_can_fire()) return;
    GameEntity *pilot=&game_entities[game_player_entity];
    if (!pilot->active || !pilot->body || game_35B77C) {
        if (vehicle.seated || ride.code) {
            drive_stop_fire();
            drive_order(0,0);
            drive_mission_begin();
        }
        return;
    }
    int fire;
    do {
        fire=SDL_GetAtomicInt(&trigger);
    } while ((fire&PRESSED) && !SDL_CompareAndSwapAtomicInt(&trigger,fire,fire&HELD));
    if (hud_38FC80 && (vehicle.seated || ride.code)) {
        drive_clear_keys();
        fire=0;
    }
    unsigned input=SDL_GetAtomicInt(&keys)|SDL_SetAtomicInt(&command,0);
    if (!drive_enabled()) {
        if (ride.code || SDL_GetAtomicInt(&ride_offer)<0) leave_ride();
        input=present ? DEMO_REMOVE : 0;
    }
    if (present || (input&DEMO_CAR_SPAWN))
        input|=DEMO_DRIVE_V2|(drive_trees() ? DEMO_TREES : 0);
    if (vehicle.seated || ride.code || (input&(DEMO_CAR_SPAWN|DOOR))) {
        int box=port_aim_box_now();
        input|=box==AIM_CLASSIC ? DEMO_AIM_CLASSIC : box==AIM_SMALL ? DEMO_AIM_SMALL : DEMO_AIM_OFF;
    }
    if (SDL_SetAtomicInt(&lock_request,0)) input|=DEMO_LOCK;
    unsigned controls=demo_drive(input|(fire ? DEMO_FIRE : 0)|(vehicle.seated ? DEMO_RAM : 0));
    if (!(controls&DEMO_FIRE) || (controls&(DOOR|DEMO_REMOVE))) drive_stop_fire();
    DiegoCar *c=&vehicle.car;
    CarVec p=location(pilot);
    if (controls&DEMO_REMOVE) {
        if (vehicle.seated) {
            drive_order(0,0);
            leave_seat(game_player_entity,0);
        }
        drive_mission_begin();
        return;
    }
    if (port_pvp && !vehicle.seated) {
        int offer=SDL_GetAtomicInt(&ride_offer);
        if ((controls&DOOR) && (ride.code || offer)) {
            controls&=~DOOR;
            if (ride.code || offer<0) leave_ride();
            else {
                SDL_SetAtomicInt(&ride_offer,-1);
                pvp_ride(offer-1);
            }
        }
        if (ride.code) {
            /* Only consume the passenger's own look and suit weapon controls.
             * Their unattended car can finish rolling under its own brake. */
            controls&=~DEMO_CAR_SPAWN;
            place_rider(pilot);
            if (controls&DEMO_LOCK) acquire(&ride.pose.car);
            if (controls&DEMO_FIRE) fire_weapon(&ride.pose.car,controls&DEMO_AIM_MASK);
        } else if ((controls&DEMO_CAR_SPAWN) && offer<0) leave_ride();
    }
    if ((controls&DEMO_CAR_SPAWN) && !vehicle.seated) {
        float yaw=pilot->heading*RAD;
        new_generation();
        vehicle=(DrivePose){0};
        /* Older recordings have no aim mode and use the smaller chassis. */
        float scale=(controls&DEMO_AIM_MASK) ? CAR_SCALE : CAR_OLD_SCALE;
        if ((controls&DEMO_DRIVE_V2) && p.z-ground(p.x,p.y)>2.2f) {
            State st;
            EDMS_get_state(pilot->body,&st);
            CarVec v={st.X_dot/65536.f,st.Y_dot/65536.f,st.Z_dot/65536.f};
            p.x=SDL_clamp(p.x,6,EDGE-6);
            p.y=SDL_clamp(p.y,6,EDGE-6);
            car_air_spawn(c,p,v,yaw,scale);
            vehicle.seated=1;
            SDL_SetAtomicInt(&cabin,0);
        } else {
            car_spawn(c,ground,SDL_clamp(p.x+9*cosf(yaw),6,EDGE-6),
                      SDL_clamp(p.y+9*sinf(yaw),6,EDGE-6),yaw,scale);
        }
        if (scale!=CAR_OLD_SCALE) {
            collect_buildings(c->pos);
            for (int i=0;i<nbuildings;i++) car_building(c,c->pos,&buildings[i]);
        }
        present=1;
    }
    if (!present) return;
    c->legacy=!(controls&DEMO_DRIVE_V2);
    int near_car=entry_distance(c,p)>=0;
    if (controls&DOOR) {
        if (vehicle.seated) {
            if (c->legacy) {
                CarVec exit=car_point(c,0,-2.05f,0);
                exit.z=ground(exit.x,exit.y)+1.1f;
                place_pilot(pilot,exit);
                c->velocity=c->omega=(CarVec){0};
            } else {
                drive_order(0,0);
                leave_seat(game_player_entity,0);
                vehicle.rolling=1;
                SDL_SetAtomicInt(&riders,0);
            }
            vehicle.seated=0;
            c->boosting=0;
            if (port_pvp) {
                match_drivers[game_player_entity]=0;
                match_shared[MATCH_CARS+1]=0;
            }
            drive_clear_keys();
            near_car=1;
        } else if (near_car) {
            /* A quick exit and re-entry can fit between two snapshots. */
            new_generation();
            SDL_SetAtomicInt(&cabin,0);
            vehicle.seated=1;
            vehicle.rolling=0;
            pilot->heading=(ushort)(int)(atan2f(c->front.y,c->front.x)/RAD);
        }
    }
    if (vehicle.seated || vehicle.rolling) {
        CarVec old=c->pos;
        float angle=atan2f(c->front.y,c->front.x);
        unsigned held=vehicle.seated ? controls : BRAKE_KEY;
        int gas=!!(held&GAS)-!!(held&REVERSE);
        int turn=!!(held&RIGHT_KEY)-!!(held&LEFT_KEY);
        vehicle.brake=!!(held&BRAKE_KEY) || gas<0;
        if (c->scale!=CAR_OLD_SCALE) collect_buildings(old);
        else nbuildings=0;
        car_advance(c,nbuildings ? road_height : ground,game_frame_dt*.001,gas,turn,held&BRAKE_KEY,held&DEMO_BOOST);
        if (c->pos.x<5 || c->pos.y<5 || c->pos.x>EDGE-5 || c->pos.y>EDGE-5) {
            c->pos.x=old.x;
            c->pos.y=old.y;
            c->velocity.x=c->velocity.y=0;
            if (c->legacy) { c->pos=old; c->velocity=(CarVec){0}; }
        }
        hit_buildings(c,old);
        if (controls&DEMO_TREES) hit_trees(c,old);
        if (game_time>=ram_until) SDL_SetAtomicInt(&ram,0);
        if (vehicle.seated && !port_pvp) passengers();
        impacts(c,old,(controls&DEMO_RAM) || vehicle.rolling);
        if (vehicle.seated) {
            pilot->heading+=(int)((atan2f(c->front.y,c->front.x)-angle)/RAD);
            place_pilot(pilot,c->pos);
            if (controls&DEMO_LOCK) acquire(c);
            if (controls&DEMO_FIRE) fire_weapon(c,controls&DEMO_AIM_MASK);
            SDL_SetAtomicInt(&charge,c->fuel*100/CAR_FUEL);
            SDL_SetAtomicInt(&kmh,(int)(cv_dot(c->velocity,c->front)*3.6f));
        } else {
            near_car=entry_distance(c,location(pilot))>=0;
            if (cv_dot(c->velocity,c->velocity)<.04f && cv_dot(c->omega,c->omega)<.01f &&
                c->wheel[0].load+c->wheel[1].load+c->wheel[2].load+c->wheel[3].load>9000) {
                c->velocity=c->omega=(CarVec){0};
                vehicle.brake=vehicle.rolling=0;
            }
        }
    } else c->time+=game_frame_dt*.001f;
    if (vehicle.seated || ride.code) SDL_SetAtomicInt(&status,SEATED);
    else SDL_SetAtomicInt(&status,near_car || SDL_GetAtomicInt(&ride_offer) ? NEARBY : PARKED);
}

const DrivePose *drive_owned_pose(void) { return present ? &vehicle : NULL; }
const DrivePose *drive_pose(void) { return ride.code ? &ride.pose : drive_owned_pose(); }
void drive_restore(const DrivePose *pose)
{
    clear_ride();
    present=pose!=NULL;
    if (pose) vehicle=*pose;
}

void drive_match_motion(MatchMotion *out)
{
    *out=(MatchMotion){.stamp=game_time};
    if (!present) return;
    out->generation=car_generation ? car_generation : 1;
    const DiegoCar *c=&vehicle.car;
    out->grounded=wheel_contact(c) || (!vehicle.seated && !vehicle.rolling);
    float speed[]={c->velocity.x,c->velocity.y,c->velocity.z};
    for (int i=0;i<3;i++) out->velocity[i]=(int16_t)lroundf(SDL_clamp(speed[i]*100,-32768.f,32767.f));
}

void drive_match_ram(int hp)
{
    if (!present || !vehicle.seated || hp<=0) return;
    SDL_SetAtomicInt(&ram,hp);
    ram_until=game_time+850;
}

void drive_match_capture(MatchCar *out,unsigned epoch)
{
    *out=(MatchCar){.epoch=epoch};
    if (!present) return;
    const DiegoCar *c=&vehicle.car;
    out->x=lroundf(c->pos.x*256);
    out->y=lroundf(c->pos.y*256);
    out->z=lroundf(c->pos.z*256);
    out->flags=CAR_PRESENT | (vehicle.seated ? CAR_SEATED : 0) |
               (vehicle.brake ? CAR_BRAKING : 0) | (c->boosting ? CAR_BOOSTING : 0);
    out->phase=(unsigned)(c->time*8)&3;
    CarVec axes[]={c->front,c->right,c->up};
    for (int i=0;i<3;i++) {
        out->axes[i*3]=lroundf(axes[i].x*127);
        out->axes[i*3+1]=lroundf(axes[i].y*127);
        out->axes[i*3+2]=lroundf(axes[i].z*127);
    }
    for (int i=0;i<4;i++) {
        const CarWheel *w=c->wheel+i;
        out->travel[i]=lroundf(w->travel*256);
        out->steer[i]=lroundf(SDL_clamp(w->steer,-1.f,1.f)*127);
        out->spin[i]=(uint8_t)lroundf(w->spin/(RAD*256));
    }
    if (!match_car_valid(out)) *out=(MatchCar){.epoch=epoch};
}

static CarVec match_axis(const int8_t *v)
{
    return (CarVec){v[0]/127.f,v[1]/127.f,v[2]/127.f};
}

void drive_match_show(const MatchCar cars[MATCH_CARS],const short pilots[MATCH_CARS],int local)
{
    match_count=match_occupants=match_code=0;
    memset(match_drivers,0,sizeof match_drivers);
    memset(match_shared,0,sizeof match_shared);
    memset(match_pose_index,0,sizeof match_pose_index);
    if (!cars || !pilots) return;
    for (int i=0;i<MATCH_CARS;i++) {
        const MatchCar *s=cars+i;
        int id=pilots[i];
        if (i==local) {
            if (present && vehicle.seated && id>0 && id<GAME_MAX_ENTITIES)
                match_pose_index[i]=match_drivers[id]=MATCH_CARS+1;
            continue;
        }
        if (!(s->flags&CAR_PRESENT) || !match_car_valid(s)) continue;
        CarVec front=match_axis(s->axes), right=match_axis(s->axes+3);
        CarVec up=cv_cross(front,right);
        /* Remove quantization skew without flattening a bank or rollover. */
        if (cv_dot(up,match_axis(s->axes+6))<.9f) continue;
        DrivePose *pose=match_poses+match_count++;
        *pose=(DrivePose){.seated=!!(s->flags&CAR_SEATED),.brake=!!(s->flags&CAR_BRAKING)};
        if (pose->seated && id>0 && id<GAME_MAX_ENTITIES)
            match_pose_index[i]=match_drivers[id]=match_count;
        DiegoCar *c=&pose->car;
        c->scale=CAR_SCALE;
        c->pos=(CarVec){s->x/256.f,s->y/256.f,s->z/256.f};
        c->front=cv_mul(front,1.f/sqrtf(cv_dot(front,front)));
        c->up=cv_mul(up,1.f/sqrtf(cv_dot(up,up)));
        c->right=cv_cross(c->up,c->front);
        c->time=s->phase*.125f;
        c->boosting=!!(s->flags&CAR_BOOSTING);
        for (int j=0;j<4;j++) {
            CarWheel *w=c->wheel+j;
            w->travel=s->travel[j]/256.f;
            w->steer=s->steer[j]/127.f;
            w->spin=s->spin[j]*(RAD*256);
            w->center=car_point(c,(j<2?.5f:-.5f)*CAR_BASE,(j&1?.5f:-.5f)*CAR_TRACK,w->travel-.55f);
        }
        c->steer=.5f*(c->wheel[0].steer+c->wheel[1].steer);
    }
    /* Resolve occupied seats after the driver list is complete. The rider
     * may precede the driver, own a parked car or have no vehicle at all. */
    for (int i=0;i<MATCH_CARS;i++) {
        int id=pilots[i];
        unsigned code=cars[i].seat;
        if (!code || id<=0 || id>=GAME_MAX_ENTITIES || !match_car_valid(cars+i)) continue;
        int driver=match_driver(code);
        if (driver==i || !match_pose_index[driver]) continue;
        match_drivers[id]=match_pose_index[driver];
        match_shared[match_drivers[id]]=1;
        if (driver==local) match_occupants++;
        if (i==local) match_code=match_seat(driver,match_place(code));
    }
}

void drive_match_ride(const MatchMotion motion[MATCH_CARS],unsigned eligible,int pending)
{
    int id=game_player_entity;
    if (!port_pvp || !pvp_can_fire() || id<=0 || id>=GAME_MAX_ENTITIES ||
        !game_entities[id].active || !game_entities[id].body) {
        if (ride.code) {
            drive_stop_fire();
            drive_clear_keys();
            SDL_SetAtomicInt(&cabin,0);
        }
        if (!vehicle.seated) SDL_SetAtomicInt(&status,present ? PARKED : ABSENT);
        clear_ride();
        return;
    }
    GameEntity *pilot=&game_entities[id];
    SDL_SetAtomicInt(&riders,vehicle.seated ? (3<<4)|match_occupants : 0);
    if (!drive_enabled() || !motion || vehicle.seated) {
        if (ride.code || match_code || pending) leave_ride();
        if (!vehicle.seated) SDL_SetAtomicInt(&status,present ? PARKED : ABSENT);
        SDL_SetAtomicInt(&ride_offer,0);
        return;
    }
    unsigned driver=match_driver(match_code);
    const MatchMotion *m=motion+driver;
    if (ride.code && (ride.code!=match_code || ride.generation!=m->generation)) {
        leave_ride();
        return;
    }
    if (match_code) {
        int index=match_pose_index[driver];
        if (!m->generation || !index || index>match_count) {
            leave_ride();
            return;
        }
        const DrivePose *next=match_poses+index-1;
        float yaw=atan2f(next->car.front.y,next->car.front.x);
        if (!ride.code) {
            drive_clear_keys();
            drive_stop_fire();
            SDL_SetAtomicInt(&cabin,0);
            pilot->heading=(ushort)(int)(yaw/RAD);
        } else {
            /* Carry the body rotation without overwriting the gunner's look. */
            float old=atan2f(ride.pose.car.front.y,ride.pose.car.front.x);
            pilot->heading+=(int)((yaw-old)/RAD);
        }
        ride.pose=*next;
        ride.generation=m->generation;
        ride.grounded=m->grounded;
        ride.code=match_code;
        CarVec v={m->velocity[0]*.01f,m->velocity[1]*.01f,m->velocity[2]*.01f};
        /* Keep airborne dismounts within the network pilot speed limit. */
        float speed2=cv_dot(v,v);
        if (speed2>255*255) v=cv_mul(v,255.f/sqrtf(speed2));
        ride.pose.car.velocity=v;
        place_rider(pilot);
        SDL_SetAtomicInt(&kmh,(int)(cv_dot(v,ride.pose.car.front)*3.6f));
        SDL_SetAtomicInt(&ride_offer,0);
        SDL_SetAtomicInt(&ride_seat,match_place(ride.code));
        SDL_SetAtomicInt(&status,SEATED);
        return;
    }
    CarVec p=location(pilot);
    float nearest=present ? entry_distance(&vehicle.car,p) : -1;
    int offer=0;
    for (int i=0;i<MATCH_CARS;i++) {
        int index=match_pose_index[i];
        if (!(eligible&(1u<<i)) || !motion[i].generation || !index || index>match_count) continue;
        float d=entry_distance(&match_poses[index-1].car,p);
        if (d>=0 && (nearest<0 || d<nearest)) {
            nearest=d;
            offer=i+1;
        }
    }
    SDL_SetAtomicInt(&ride_offer,pending ? -1 : offer);
    SDL_SetAtomicInt(&status,pending || nearest>=0 ? NEARBY : present ? PARKED : ABSENT);
}

int drive_match_driver(int id)
{
    return id>0 && id<GAME_MAX_ENTITIES ? match_drivers[id] : 0;
}

/* The EDMS ignore list holds one pair per body. Replacing that pair for
 * each rider would re-enable earlier hits. Resolve seats at contact time,
 * including other pilots' replicated shots and both directions of a lob. */
static int cabin_body(int object)
{
    if ((unsigned)object>=EDMS_MAX_OBJ) return 0;
    int ph=edms_on2ph[object];
    if (ph<=0 || ph>=EDMS_MAX_OBJ) return 0;
    int id=phys_ent[ph];
    if (id<=0 || id>=GAME_MAX_ENTITIES || !game_entities[id].active ||
        game_entities[id].body!=ph) return 0;
    return id;
}

int drive_match_ignore(int first,int second)
{
    if (!port_pvp || (!match_count && !match_occupants)) return 0;
    int a=cabin_body(first), b=cabin_body(second);
    if (!a || !b) return 0;
    if (game_entities[a].cls==5) a=obj_owner(a);
    else if (game_entities[b].cls==5) b=obj_owner(b);
    int car=drive_match_driver(a);
    return a!=b && match_shared[car] && car==drive_match_driver(b);
}

int drive_match_shooter(int projectile)
{
    if (!port_pvp || projectile<=0 || projectile>=GAME_MAX_ENTITIES ||
        game_entities[projectile].cls!=5) return 0;
    int owner=obj_owner(projectile);
    if (!match_shared[drive_match_driver(owner)]) return 0;
    int ph=game_entities[owner].body;
    return ph>0 && ph<EDMS_MAX_OBJ && phys_ent[ph]==owner ? ph : 0;
}

int drive_match_poses(const DrivePose **out)
{
    for (int i=0;i<match_count;i++) out[i]=match_poses+i;
    return match_count;
}
