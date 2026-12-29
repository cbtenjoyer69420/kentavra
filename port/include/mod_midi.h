#ifndef KENTAVRA_MOD_MIDI_H
#define KENTAVRA_MOD_MIDI_H
#include <stdint.h>
#include <stddef.h>

typedef struct {
    unsigned tick, order;
    uint8_t status, a, b;
} MidiEvent;
typedef struct {
    MidiEvent *events;
    unsigned count, length, cursor, tick;
    int loop;
    uint8_t volume[16], held[16][128];
    unsigned channels;
} ModMidi;
ModMidi *mod_midi_parse(const uint8_t *bytes, size_t size, int loop);
void mod_midi_free(ModMidi *song);
#endif
