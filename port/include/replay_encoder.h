/* FFmpeg selection for video clips. The replay file format is independent. */
#ifndef REPLAY_ENCODER_H
#define REPLAY_ENCODER_H

typedef enum {
    RP_NVENC, RP_AMF, RP_QSV,
#ifdef _WIN32
    RP_MF,
#endif
    RP_X264, RP_ENCODERS
} ReplayEncoder;

typedef struct {
    ReplayEncoder order[RP_ENCODERS];
    int count, next;
    ReplayEncoder selected;
} ReplayEncoderPlan;

void replay_encoder_plan(ReplayEncoderPlan *plan, const char *gpu, const char *preferred);
void replay_encoder_result(ReplayEncoderPlan *plan, int success);
const char *replay_encoder_name(ReplayEncoder codec);
#define RP_ENCODER_ARGS 64
/* A NULL path builds the short synthetic test command. */
void replay_encoder_args(const char **args, ReplayEncoder codec, int fps, const char *path);

#endif
