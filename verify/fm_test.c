/* Isolated test tones from the player's bank. Verify SBPRO2.MDI panning
 * and that callback sizes and reopening the chip cannot change the mix. */
#include "miles_int.h"
#include <stdio.h>
#include <string.h>

void port_log(const char *fmt, ...) { (void)fmt; }

enum { FRAMES = 8192 };
static int32_t reference[FRAMES*2], split[FRAMES*2];

static int tone(const char *bank, int pan, int32_t *out, int block)
{
    if (fm_open(bank, 1) != 0)
        return 0;
    memset(out, 0, sizeof reference);
    fm_msg(0xc0, 0, 0);
    fm_msg(0xb0, 10, pan);
    fm_msg(0x90, 60, 110);
    for (int i = 0; i < FRAMES; i += block)
        fm_render(out + 2*i, block < FRAMES-i ? block : FRAMES-i);
    fm_close();
    return 1;
}

int main(int argc, char **argv)
{
    /* The DOS driver clears bit 4 at <=27 and bit 5 at >=100. */
    const int pans[] = {27, 28, 99, 100};
    const int channels[] = {2, 3, 3, 1};
    if (argc != 2)
        return 1;
    for (int i = 0; i < 4; i++) {
        int mask = 0;
        if (!tone(argv[1], pans[i], reference, FRAMES) ||
            !tone(argv[1], pans[i], split, 173) ||
            memcmp(reference, split, sizeof reference)) {
            fprintf(stderr, "OPL3 render mismatch at pan %d\n", pans[i]);
            return 1;
        }
        for (int j = 0; j < FRAMES*2; j++)
            if (reference[j])
                mask |= 1 << (j & 1);
        if (mask != channels[i]) {
            fprintf(stderr, "OPL3 pan %d routed to mask %d\n", pans[i], mask);
            return 1;
        }
    }
    return 0;
}
