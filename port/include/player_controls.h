/* TNovaPlus 1.2.6 movement and look behaviour, implemented in the native
 * control loop. The original per-suit speed is never changed in memory. */
#ifndef PORT_PLAYER_CONTROLS_H
#define PORT_PLAYER_CONTROLS_H
#include <stdint.h>

/* Values 0 and 1 are already in saved DemoTicks. Only the replay reader
 * selects the old gradual alignment mode. */
enum { LOOK_HEAD = 0, LOOK_LEGACY_ALIGN = 1, LOOK_PLUS = 2 };
extern int port_look_mode, port_run_held;

enum { PLUS_SENS_X = 12, PLUS_SENS_Y = 8, PLUS_PITCH_MIN = -7187, PLUS_PITCH_MAX = 6127 };

static inline int32_t plus_run_speed(int32_t base)
{
    return (int32_t)((int64_t)base * 145 / 100);
}

static inline int16_t plus_pitch(int16_t pitch, int delta)
{
    if (delta > PLUS_PITCH_MAX - pitch) return PLUS_PITCH_MAX;
    if (delta < PLUS_PITCH_MIN - pitch) return PLUS_PITCH_MIN;
    return (int16_t)(pitch + delta);
}

/* Transfer an existing head offset to the body without moving the sight.
 * A wrapped 16-bit heading covers a full turn. */
static inline uint16_t plus_heading(uint16_t body, int16_t offset, int turn)
{
    return (uint16_t)((uint32_t)body + offset + (uint32_t)turn);
}
#endif
