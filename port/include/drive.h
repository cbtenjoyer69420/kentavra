#ifndef PORT_DRIVE_H
#define PORT_DRIVE_H
#include "replays.h"

#include "diegocar.h"
#include "match_cars.h"

typedef struct {
    DiegoCar car;
    int seated, brake, rolling;
    short passengers[3];
} DrivePose;

void drive_match_capture(MatchCar *out, unsigned epoch);
void drive_match_motion(MatchMotion *out);
void drive_match_ram(int hp);
void drive_match_show(const MatchCar cars[MATCH_CARS], const short pilots[MATCH_CARS], int local);
void drive_match_ride(const MatchMotion motion[MATCH_CARS],unsigned eligible,int pending);
/* 0 on foot, otherwise a one-based pose index or MATCH_CARS+1 for the live driver. */
int drive_match_driver(int entity);
/* Multiplayer only. EDMS object numbers for contacts, entity for a moving ray. */
int drive_match_ignore(int first,int second);
int drive_match_shooter(int projectile);
int drive_match_poses(const DrivePose **out);
void drive_match_aux(const void *view,const void *camera);

/* SDL input is consumed once per physics tick, including during replay. */
void drive_mission_begin(void);
void drive_request(void);
int drive_enabled(void);
void drive_set_enabled(int on);
void drive_lock(void);
int drive_target(CarVec *target);
int drive_assisted(void);
#define DRIVE_MAP_W 96
#define DRIVE_MAP_H 76
const uint8_t *drive_map(void);
void drive_dashboard(const uint8_t *map);
int drive_trees(void);
void drive_set_trees(int on);
int drive_passenger(int entity);
int drive_boarding(int entity);
void drive_order(int entity,int board);
const char *drive_order_label(void);
void drive_order_select(void);
int drive_key(int code,int down,int repeat);
void drive_trigger(int down);
void drive_stop_fire(void); /* game thread only */
int drive_muzzle(long *x,long *y,long *z);
void drive_angles(unsigned short *yaw,unsigned short *pitch);
void drive_clear_keys(void);
int drive_seated(void);
int drive_riding(void); /* 1 front right, 2 rear left, 3 rear right, 0 otherwise */
CarVec drive_eye(const DiegoCar *car);
enum { DRIVE_FOOT, DRIVE_CHASE, DRIVE_CAB, DRIVE_HOOD, DRIVE_TRACK };
int drive_view(void);
float drive_set_view(void *view,int mode,unsigned short yaw,unsigned short pitch);
int drive_hint(char *text,int length);
void drive_tick(void);
const DrivePose *drive_pose(void);
const DrivePose *drive_owned_pose(void);
void drive_restore(const DrivePose *pose);
void drive_world(const void *view,const void *camera,uint32_t *tc,const uint8_t *rows);

/* Earlier photo-mode recordings have their own recorded camera. */
void drive_play(const DriveSample *sample, ReplayCamera *cam);
void drive_camera_mode(ReplayCamera *cam,int mode);
void drive_play_orbit(ReplayCamera *cam,float dx,float dy,float zoom);
/* Window thread, once the corresponding photo is ready. */
void drive_draw(struct SDL_Renderer *renderer,const struct SDL_FRect *dst,const ReplayImage *image);
void drive_release(void);

#endif
