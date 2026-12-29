#include "mod_midi.h"
#include <stdio.h>
/* Two tracks, an isolated note, running status and a tempo change halfway. */
int main(void)
{
    uint8_t data[] = {
        'M','T','h','d',0,0,0,6,0,1,0,2,0,96,
        'M','T','r','k',0,0,0,11,96,255,81,3,15,66,64,96,255,47,0,
        'M','T','r','k',0,0,0,12,0,144,60,64,129,64,60,0,0,255,47,0
    };
    ModMidi *m = mod_midi_parse(data,sizeof data,1);
    if (!m || m->count != 2 || !m->loop || m->length != 180 ||
        m->events[1].tick != 180 || m->events[1].status != 144 || m->events[1].b) return 1;
    mod_midi_free(m);
    for (size_t n = 0; n < sizeof data; n++)
        if (mod_midi_parse(data,n,0)) return 2;
    data[13] = 0;
    if (mod_midi_parse(data,sizeof data,0)) return 3;
    data[13] = 96;
    data[42] = 1;
    if (mod_midi_parse(data,sizeof data,0)) return 4;
    puts("MIDI timing and invalid input OK");
    return 0;
}
