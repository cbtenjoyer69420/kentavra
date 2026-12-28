#include <SDL3/SDL.h>
#include <math.h>
#include "replays.h"
#include "platform.h"
#include "keys.h"

static const ReplayUnit *subject(const Replay *r, int id)
{
    const ReplayUnit *player = NULL;
    for (int i = 0; i < r->frame.pic.count; i++) {
        const ReplayUnit *u = &r->frame.units[i];
        if (u->id == id) return u;
        if (u->id == r->frame.pic.player) player = u;
    }
    return player;
}

void replay_camera_target(ReplayCamera *c, const Replay *r)
{
    int next = 0, first = 0;
    for (int i = 0; i < r->frame.pic.count; i++) {
        const ReplayUnit *u = &r->frame.units[i];
        if (u->cls != 1 && u->cls != 2 && u->id != r->frame.pic.player) continue;
        if (!first) first = u->id;
        if (u->id > c->target) { next = u->id; break; }
    }
    c->target = next ? next : first;
    c->mode = RP_ORBIT;
    if (c->distance < .5f) c->distance = 1.6f;
}

static void follow(ReplayCamera *c, const Replay *r)
{
    const ReplayUnit *u = subject(r, c->target);
    if (!u) return;
    c->x = u->x / 65536.f - c->distance*cosf(c->pitch)*cosf(c->yaw);
    c->y = u->y / 65536.f - c->distance*cosf(c->pitch)*sinf(c->yaw);
    c->z = u->z / 65536.f + .25f + c->distance*sinf(c->pitch);
}

void replay_camera_reset(ReplayCamera *c, const Replay *r, int mode)
{
    const ReplayUnit *u = subject(r, r->frame.pic.player);
    *c = (ReplayCamera){ .mode = mode, .target = r->frame.pic.player, .zoom = 1,
                        .pitch = .18f, .distance = 1.7f, .speed = 1,
                        .yaw = u ? u->heading * (6.2831853f / 65536) : 0 };
    follow(c, r);
    if (mode == RP_FLY && r->frame.eye.x) {
        ReplayEye eye = r->frame.eye;
        c->x = eye.x/65536.f;
        c->y = eye.y/65536.f;
        c->z = eye.z/65536.f;
        c->yaw = eye.yaw / 10430.378f;
        c->pitch = eye.pitch / 10430.378f;
    }
}

/* Camera integration uses display time even at zero playback speed. */
void replay_camera_move(ReplayCamera *c, const Replay *r, float dt, float dx, float dy, float zoom)
{
    float side = replay_key_down(SDL_SCANCODE_D) - replay_key_down(SDL_SCANCODE_A);
    float forward = replay_key_down(SDL_SCANCODE_W) - replay_key_down(SDL_SCANCODE_S);
    float up = replay_key_down(SDL_SCANCODE_E) - replay_key_down(SDL_SCANCODE_Q);
    float speed = dt * (replay_key_down(SDL_SCANCODE_LSHIFT) ? 4 : 1);
    if (c->mode < RP_ORBIT) {
        c->zoom = SDL_clamp(c->zoom * expf(.15f*zoom + up*speed), 1.f, 8.f);
        float edge = .5f - .5f/c->zoom;
        c->pan_x = SDL_clamp(c->pan_x + (side*speed*.5f - dx)/c->zoom, -edge, edge);
        c->pan_y = SDL_clamp(c->pan_y - (forward*speed*.5f + dy)/c->zoom, -edge, edge);
        return;
    }
    float sensitivity = port_mouselook_sens*.01f;
    c->yaw += dx*3*sensitivity/c->zoom;
    c->pitch += dy*2*sensitivity*(port_mouselook_invert ? -1 : 1)/c->zoom;
    c->roll += up*dt*1.1f;
    c->zoom = SDL_clamp(c->zoom*expf(dt*(replay_key_down(SDL_SCANCODE_Z)-replay_key_down(SDL_SCANCODE_C))),.75f,3.f);
    c->pitch = SDL_clamp(c->pitch,-.87f,.87f);
    if (c->mode == RP_ORBIT) {
        c->yaw += side*speed;
        c->pitch = SDL_max(c->pitch,-.35f);
        c->distance = SDL_clamp(c->distance * expf(-zoom*.15f - forward*speed), .45f, 70.f);
        follow(c, r);
    } else {
        c->speed = SDL_clamp(c->speed*expf(zoom*.25f),.125f,32.f);
        /* Retain Space as a photo shortcut unless it has been reassigned. */
        int photo_rise = !r && replay_keys_translate(SDL_SCANCODE_SPACE)==SDL_SCANCODE_SPACE &&
                         SDL_GetKeyboardState(NULL)[SDL_SCANCODE_SPACE];
        float rise = (replay_key_down(SDL_SCANCODE_X) || photo_rise) - replay_key_down(SDL_SCANCODE_LCTRL);
        speed *= c->speed;
        c->x += (forward*cosf(c->pitch)*cosf(c->yaw) - side*sinf(c->yaw))*speed;
        c->y += (forward*cosf(c->pitch)*sinf(c->yaw) + side*cosf(c->yaw))*speed;
        c->z += (rise-forward*sinf(c->pitch))*speed;
        c->x = SDL_clamp(c->x,.05f,511.95f);
        c->y = SDL_clamp(c->y,.05f,511.95f);
        c->z = SDL_clamp(c->z,-100.f,150.f);
    }
}
