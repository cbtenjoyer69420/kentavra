/* Freefall replays. The game thread only publishes completed files. */
#ifndef PORT_REPLAYS_H
#define PORT_REPLAYS_H
#include <stdint.h>
#include <stddef.h>
#include "replay_input.h"
#include "match_cars.h"
union SDL_Event;
struct SDL_Renderer;
struct SDL_FRect;

typedef struct {
    MatchCar cars[MATCH_CARS];
    int16_t pilots[MATCH_CARS];
} ReplayCars;
void replay_round_begin(const char *map, unsigned mission);
void replay_round_cars(const ReplayCars *cars);
void replay_round_sound(const int32_t *samples, unsigned frames);
void replay_capture_frame(void);
void port_music_pause(int on);
void replay_capture_finish(void);
void replay_capture_poll(void);
int replay_menu_open(void);
enum ReplayAction { RP_PHOTO_MODE, RP_LIVE_CAM, RP_LIBRARY };
int replay_mission_available(void);
void replay_mission_action(enum ReplayAction action);
int replay_live(void);
int replay_hold(void);
int replay_auto(void);
void replay_set_auto(int enabled);
int replay_event(const union SDL_Event *e);
void replay_render(struct SDL_Renderer *r, const struct SDL_FRect *view, int w, int h);
void replay_renderer_gone(void);
void replay_after_present(void);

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
 * lossless compression of the per-frame correction data. V7 uses one
 * Zstd frame per indexed packet, no audio samples, then compressed
 * events and ticks, their two uint32 byte lengths, DemoInfo and index.
 * V8 adds four 74-byte suit records immediately before DemoInfo.
 * V9 extends each to 80 bytes for exact speed, armor and energy.
 * VA adds five optional mod names between the suit records and DemoInfo.
 * VB extends VA for missions containing drives. The high bit of a
 * packet's tick marks a DriveSample immediately before that tick. These
 * frames share the paused mission tick and advance only the index time.
 * VC records a network round without a simulation tape. Each packet is
 * Zstd(scene delta, indexed cockpit, picture length, ReplayCars) followed
 * by stereo S16 effects since the last frame, timed as in V3-V6. */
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
int replay_live_eye(ReplayEye *eye);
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
#define RP_DRIVE_GRID 8
typedef struct {
    float position[3], front[3], right[3], up[3];
    float travel[4], spin[4], steer[4], contact[4];
    float floor[RP_DRIVE_GRID+1][RP_DRIVE_GRID+1];
    float eye[3], yaw, pitch, follow, time;
    uint32_t braking;
} DriveSample;
void replay_capture_drive(const DriveSample *sample, uint32_t elapsed_ms);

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
    struct ReplayAudio *synth;   /* generated by the isolated viewer, never serialized */
    struct ZSTD_DCtx_s *decoder;
    char path[1296];
    int16_t sound[44100 * 2];
    int driving;
    DriveSample drive;
    ReplayCars cars;
} Replay;
int replay_wanted(void);
void replay_arm(int on);
int replay_status(void);
int replay_header(const char *path, ReplayHeader *head);
#define RP_SOUND_BLOCK 16384u  /* stereo sample frames per viewer message */
/* Only used between the isolated viewer and its parent. Music and speech
 * stay stereo. Each effect carries mono PCM and the original pilot gains. */
typedef struct {
    int32_t x,y,z;
    uint16_t first,count,left,right,gain;
    int16_t flip;
} ReplayVoice;
typedef struct {
    uint32_t bytes;
    int16_t stereo[RP_SOUND_BLOCK*2];
    uint8_t voices[1024*1024];
} ReplayMix;
int replay_voice_source(void *sample, ReplayVoice *v);
int replay_mix_append(Replay *r, const ReplayMix *mix, unsigned frames);
void replay_listen(Replay *r, const ReplayEye *eye);
int replay_audio_append(Replay *r, const int16_t *pcm, unsigned frames);
void replay_engine_mix(ReplayMix *block, unsigned offset, int frames);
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
/* The original rasterizer expects writable margins above and below its canvas. */
#define RP_MARGIN 0x10000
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
    uint8_t palette[768]; /* recorded frame, viewer transport only */
    ReplayCars cars;
} ReplayShot;
typedef struct {
    ReplayEye eye;
    int width, height, gpu;
    uint32_t serial;
    uint8_t palette[768], canvas[RP_MARGIN + RP_WIDTH*RP_HEIGHT + RP_MARGIN];
    int hud_w, hud_h;
    float center_y;
    uint8_t hud[RP_MAX_PIXELS+(RP_MAX_PIXELS+7)/8];
} ReplayImage;
extern void *replay_gl_capture;
float replay_helmet(uint8_t *picture, int w, int h, float *center);
void replay_gpu_target(struct SDL_Renderer *r);
const uint16_t *replay_gpu_mask(void);
void replay_capture_eye(ReplayEye eye);
void replay_round_eye(ReplayEye eye);
void replay_capture_pose(int id, const void *points, int count);
int replay_look(void);
void replay_photo_poll(void);
int replay_native(ReplayImage *image, const ReplayShot *shot);
void replay_viewer_start(const Replay *movie);
void replay_viewer_end(void);
int replay_viewer_available(void);
void replay_shutdown(void);
void replay_submit_scene(void);
void replay_prefetch(const Replay *movie, int frame, const ReplayCamera *cam, float dt);
const ReplayImage *replay_view(const Replay *movie, const ReplayCamera *cam, int wait);
int replay_viewer_mission(void);
const char *replay_viewer_map(void);
void replay_viewer_run(void);
int replay_viewer_progress(Replay *movie);
unsigned demo_prepare(void);
int replay_restore_frame(ReplayImage *image, ReplayShot *shot);
void replay_cache_vehicles(void);
int replay_map_sample(ReplayEye *eye, ReplayPose *poses);
int replay_map_repairs(const ReplayFrame *frame, ReplayEye *eye, ReplayPose *samples, int count);
int replay_gather_gaits(const ReplayFrame *frame, ReplayPose *poses);
void replay_animate(ReplayPose *poses, int count);
size_t replay_pack(uint8_t *out, uint8_t *prev, const uint8_t *src, int n);
int replay_unpack(uint8_t *dst, int size, const uint8_t *data, size_t n);
#endif
