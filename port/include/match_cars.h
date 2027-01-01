/* The driver simulates the car. The host assigns passenger seats and
 * the victim's client applies impacts to its own pilot's collision body. */
#ifndef KENTAVRA_MATCH_CARS_H
#define KENTAVRA_MATCH_CARS_H
#include <stdint.h>

#define MATCH_CARS 16
enum { CAR_PRESENT=1, CAR_SEATED=2, CAR_BRAKING=4, CAR_BOOSTING=8 };
typedef struct {
    uint32_t epoch;
    int32_t x,y,z;                 /* 1/256 metre */
    int8_t axes[9];               /* front, right, up in 1/127 units */
    uint8_t flags, phase, seat;   /* wrap frame, then pilot's assigned seat */
    int8_t travel[4],steer[4];    /* 1/256 metre, 1/127 radian */
    uint8_t spin[4];              /* 1/256 turn */
} MatchCar;

/* Keep the original 40-byte replay record. The last header byte was
 * always zero in recordings made before passengers were supported. */
static inline unsigned match_seat(unsigned driver,unsigned seat)
{
    return driver<MATCH_CARS && seat>=1 && seat<=3 ? driver*4+seat : 0;
}
static inline unsigned match_driver(unsigned code) { return code>>2; }
static inline unsigned match_place(unsigned code) { return code&3u; }

typedef struct {
    uint32_t stamp, generation;   /* driver simulation ms, spawn number */
    int16_t velocity[3];          /* cm/s */
    uint8_t grounded, reserved;
} MatchMotion;

static inline int match_car_valid(const MatchCar *c)
{
    if (c->seat && (!match_place(c->seat) || match_driver(c->seat)>=MATCH_CARS ||
                     (c->flags&CAR_SEATED))) return 0;
    if (!c->flags) return 1;
    if (!(c->flags&CAR_PRESENT) || c->flags>15 || c->phase>3 ||
        (uint32_t)c->x>3072*256 || (uint32_t)c->y>3072*256 ||
        c->z< -768*256 || c->z>1536*256) return 0;
    for (int i=0;i<9;i+=3) {
        int length=0;
        for (int j=0;j<3;j++) length+=c->axes[i+j]*c->axes[i+j];
        if (length<15000 || length>17200) return 0;
    }
    /* Passengers need a usable, right-handed frame to attach to.
     * Check (front x right) . up before accepting a driver pose. */
    const int8_t *a=c->axes;
    int volume=(a[1]*a[5]-a[2]*a[4])*a[6]+(a[2]*a[3]-a[0]*a[5])*a[7]+
               (a[0]*a[4]-a[1]*a[3])*a[8];
    return volume>=9*127*127*127/10;
}

/* A single pilot may own a parked car and be in another driver's car.
 * Seat codes refer to the pilot slot even when that pilot has no car. */
static inline int match_seats_valid(const MatchCar cars[MATCH_CARS])
{
    unsigned used[MATCH_CARS]={0};
    for (unsigned i=0;i<MATCH_CARS;i++) {
        unsigned code=cars[i].seat;
        if (!code) continue;
        unsigned driver=match_driver(code), bit=1u<<match_place(code);
        if (!match_car_valid(cars+i) || driver==i || !(cars[driver].flags&CAR_SEATED) ||
            (used[driver]&bit)) return 0;
        used[driver]|=bit;
    }
    return 1;
}
#endif
