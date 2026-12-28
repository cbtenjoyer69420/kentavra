/* AVI writer shared by the replay camera and the video smoothing test. */
#ifndef PORT_AVI_H
#define PORT_AVI_H
#include <stdio.h>
#include <stdint.h>
typedef struct {
    FILE *f;
    int w, h, fps, failed, audio;
    uint32_t frames, max_chunk;
    long movi;                          /* file offset of the "movi" list's fourcc */
    uint32_t *idx;                      /* offset, size per frame */
    uint32_t idx_cap;
    uint8_t *jpg;
    size_t jpg_len, jpg_cap;
} avi;

#define AVI_HEADER_MAX 324
size_t avi_header(avi *a, uint8_t header[AVI_HEADER_MAX], int raw);
int avi_open(avi *a, const char *path, int w, int h, int fps);
/* Motion JPEG with interleaved stereo PCM. */
int avi_open_audio(avi *a, const char *path, int w, int h, int fps);
int avi_frame(avi *a, const uint8_t *rgb);
int avi_frame_av(avi *a, const uint8_t *rgb, const int16_t *pcm);
int avi_close(avi *a);
#endif
