/* Freefall replays. The game thread only publishes completed files. */
#ifndef PORT_REPLAYS_H
#define PORT_REPLAYS_H
#include <stdint.h>
#include <stddef.h>
#include "replay_input.h"
union SDL_Event;
struct SDL_Renderer;
struct SDL_FRect;

void replay_capture_view(const uint8_t *src, int w, int h, int pitch, const uint8_t *chase);
void replay_capture_frame(void);
void replay_mix(const int16_t *samples, int n);
void replay_music_capture(int on);
void port_music_pause(int on);
void replay_capture_finish(void);
void replay_capture_poll(void);
int replay_menu_open(void);
int replay_event(const union SDL_Event *e);
void replay_render(struct SDL_Renderer *r, const struct SDL_FRect *view, int w, int h);
void replay_renderer_gone(void);

#define RP_SIDE 513
#define RP_UNITS 300
#define RP_MAX_PIXELS (640 * 480)
#define RP_CHASE_W 320
#define RP_CHASE_H 180
#define RP_CHASE_SIZE (RP_CHASE_W * RP_CHASE_H)
#define RP_LIMIT (1024u * 1024 * 1024)
#define RP_MAX_FRAMES 216000
#define RP_GROUP 25

/* Little endian, fixed width, no process pointers. V5: header, map name,
 * indexed camera corrections and PCM, TN.REC bytes, DemoTick array,
 * DemoInfo footer, then the frame index. Earlier versions have a height
 * field after the header and no input section. V6 changes only the
 * lossless compression of the per-frame correction data. */
typedef struct {
    char magic[8];
    uint32_t mission, frames, duration, index, map_crc;
} ReplayHeader;
typedef struct {
    uint32_t ms, offset, crc;
} ReplayIndex;
typedef struct {
    int32_t x, y, z;
    uint16_t id, heading;
    uint8_t cls, type;
    uint16_t suit; /* one-based suit model, zero when unavailable */
} ReplayUnit;
typedef struct {
    uint16_t w, h, vw, vh, count, player;
    uint8_t palette[768];
} ReplayPicture;
typedef struct {
    int32_t x, y, z;
    uint16_t yaw;
    int16_t pitch;
} ReplayEye;
#define RP_POSES 60
#define RP_JOINTS 21  /* biped offsets 0xd1 through 0x1cc */
typedef struct {
    uint16_t id, count;
    int32_t joints[RP_JOINTS*3];
} ReplayPose;
/* V4. Index by recorded entity, never by a pointer into the running game.
 * Fixed-size arrays match the engine pools. Unused space is zero and is
 * compressed along with the pictures by the keyframe/delta codec. */
typedef struct {
    uint16_t pitch, bank;
    uint8_t slot, flags, color, variant;
    int32_t a, b, c;       /* beam end, particle group, bolt or debris texture */
    uint32_t frame_ref, last_time, next_time;
    int16_t frame, frame_time;
} ReplayEffect;
typedef struct {
    uint32_t time, seed;
    ReplayEffect entity[RP_UNITS];
    uint8_t groups[64][16], angles[64][8], colors[64];
    uint16_t start[65], n_groups, n_parts;
    uint32_t line_seed[64];
    uint8_t particles[1024][12];
    uint8_t bolt_heads[8], segments[256][8], points[512][16];
    int16_t roots[8];
    int32_t bolt, bolt_pos[3];
    uint32_t bolt_time;
    int32_t bodies[12][33*3];
    uint8_t scorch[512][64];
} ReplayEffects;
void replay_effects_save(ReplayEffects *fx);
void replay_effects_begin(const ReplayEffects *fx, int live);
void replay_effects_end(void);
int replay_effect_model(const ReplayEffects *fx, const ReplayUnit *u, void *entity);
void replay_capture_world(void);

typedef struct {
    ReplayPicture pic;
    ReplayUnit units[RP_UNITS];
    ReplayEye eye;
    uint32_t poses;
    ReplayPose pose[RP_POSES];
    ReplayEffects effects;
    uint8_t pixels[RP_MAX_PIXELS * 2 + RP_CHASE_SIZE + sizeof(ReplayEffects)];
} ReplayFrame;
typedef struct {
    ReplayHeader head;
    int16_t terrain[RP_SIDE][RP_SIDE];
    char map[16];
    ReplayFrame frame;
    ReplayIndex *index;
    struct SDL_IOStream *file;
    int current, sound_frame;
    uint32_t data_end, step;
    uint8_t **packets;
    uint32_t prepared, resident;
    DemoTape tape;
    char path[1296];
    int16_t sound[44100 * 2];
} Replay;
int replay_wanted(void);
void replay_arm(int on);
int replay_status(void);
int replay_header(const char *path, ReplayHeader *head);
void replay_audio(Replay *r, double ms, double rate, int16_t *out, int frames);
int replay_load(Replay *movie, const char *path);
int replay_seek(Replay *movie, int frame);
int replay_preload(Replay *movie);
void replay_close(Replay *movie);
void replay_folder(char *path, int len);
enum { RP_IDLE, RP_RECORDING, RP_SAVED, RP_ERROR, RP_FULL };

enum { RP_PILOT, RP_CLEAN, RP_CHASE, RP_ORBIT, RP_FLY };
typedef struct {
    int mode, target, reference;
    float x, y, z, yaw, pitch, distance, zoom, pan_x, pan_y, roll, speed;
} ReplayCamera;
void replay_camera_reset(ReplayCamera *cam, const Replay *r, int mode);
void replay_camera_move(ReplayCamera *cam, const Replay *r, float dt, float dx, float dy, float zoom);
void replay_camera_target(ReplayCamera *cam, const Replay *r);
#define RP_WIDTH 1920
#define RP_HEIGHT 1080
#define RP_FEED_W 640
#define RP_FEED_H 360
typedef struct {
    ReplayCamera cam;
    ReplayEye eye;
    int count, player, poses, has_effects, gpu, animated;
    uint32_t step, frame;
    float pilot_zoom;
    ReplayEffects effects;
    ReplayPose pose[RP_POSES];
    ReplayUnit units[RP_UNITS];
} ReplayShot;
typedef struct {
    ReplayEye eye;
    int width, height, gpu;
    uint32_t serial;
    uint8_t palette[768], pixels[RP_WIDTH*RP_HEIGHT];
    int hud_w, hud_h;
    float center_y;
    uint8_t hud[RP_MAX_PIXELS+(RP_MAX_PIXELS+7)/8];
} ReplayImage;
extern void *replay_gl_capture;
float replay_helmet(uint8_t *picture, int w, int h, float *center);
void replay_gpu_target(struct SDL_Renderer *r);
const uint16_t *replay_gpu_mask(void);
void replay_capture_eye(ReplayEye eye);
void replay_capture_pose(int id, const void *points, int count);
int replay_look(void);
void replay_photo_poll(void);
int replay_native(ReplayImage *image, const ReplayShot *shot);
void replay_viewer_start(const Replay *movie);
void replay_viewer_end(void);
int replay_viewer_available(void);
void replay_shutdown(void);
const ReplayImage *replay_view(const Replay *movie, const ReplayCamera *cam, int wait);
int replay_viewer_mission(void);
const char *replay_viewer_map(void);
void replay_viewer_run(void);
int replay_viewer_progress(void);
unsigned demo_prepare(void);
int replay_restore_frame(ReplayImage *image, ReplayShot *shot);
int replay_gather_gaits(const ReplayFrame *frame, ReplayPose *poses);
void replay_animate(ReplayPose *poses, int count);
size_t replay_pack(uint8_t *out, uint8_t *prev, const uint8_t *src, int n);
int replay_unpack(uint8_t *dst, int size, const uint8_t *data, size_t n);
#endif
