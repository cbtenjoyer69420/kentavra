#ifndef PORT_DIEGOCAR_H
#define PORT_DIEGOCAR_H
#include "match_cars.h"

/* SI units, positive local axes pointing forward, right and up. */
typedef struct { float x,y,z; } CarVec;
typedef float (*CarGround)(float x, float y);
typedef struct {
    CarVec center;
    float travel, spin, steer, load;
} CarWheel;
typedef struct {
    CarVec pos, velocity, omega, front, right, up;
    CarWheel wheel[4];
    float steer, time, scale;
    int fuel, boosting, legacy;
    double remainder;
} DiegoCar;

#define CAR_OLD_SCALE 1.35f /* input tapes recorded before per-tick assist */
#define CAR_SCALE 1.75f
static inline float car_radius(const DiegoCar *c) { return .46f*c->scale; }
#define CAR_TRACK 1.92f
#define CAR_BASE 2.88f
#define CAR_FUEL 720  /* 240 boosted steps, 720 steps to recharge */

static inline CarVec cv_add(CarVec a, CarVec b) { return (CarVec){a.x+b.x,a.y+b.y,a.z+b.z}; }
static inline CarVec cv_sub(CarVec a, CarVec b) { return (CarVec){a.x-b.x,a.y-b.y,a.z-b.z}; }
static inline CarVec cv_mul(CarVec a,float k) { return (CarVec){a.x*k,a.y*k,a.z*k}; }
static inline float cv_dot(CarVec a,CarVec b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
static inline CarVec cv_cross(CarVec a,CarVec b)
{
    return (CarVec){a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};
}
static inline CarVec car_point(const DiegoCar *c, float x,float y,float z)
{
    return cv_add(c->pos,cv_mul(cv_add(cv_mul(c->front,x),cv_add(cv_mul(c->right,y),cv_mul(c->up,z))),c->scale));
}

void car_spawn(DiegoCar *c, CarGround ground, float x, float y, float yaw, float scale);
void car_advance(DiegoCar *c, CarGround ground, double dt, float throttle, float steer, int handbrake, int boost);
void car_air_spawn(DiegoCar *c, CarVec pos, CarVec velocity, float yaw, float scale);
/* Four vertices relative to the base, or a positive radius for round structures. */
typedef struct {
    CarVec base, corner[4];
    float radius, height;
} CarBuilding;
int car_building(DiegoCar *c, CarVec start, const CarBuilding *b);
void car_tree(DiegoCar *c, CarVec start, CarVec trunk, float height);
int car_ram_damage(float closing_speed);
/* Victim positions and velocity in SI units. A hit returns HP damage
 * and the replacement EDMS velocity. A miss clears the output. */
int car_ram_contact(const MatchCar *before, const MatchMotion *previous,
                    const MatchCar *after, const MatchMotion *motion,
                    CarVec start, CarVec end, CarVec velocity, CarVec *impulse);
int car_building_damage(float closing_speed);
int car_in_sight(CarVec offset, CarVec direction, CarVec right, int pixels);

#endif
