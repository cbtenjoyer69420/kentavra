/* Standard MIDI files. Merge format 1 tracks before applying the tempo map.
 * Decode outside the sound service, leaving only timed dispatch to xmi_tick. */
#include "mod_midi.h"
#include <stdlib.h>
#include <string.h>

static unsigned big(const uint8_t *p, int n)
{
    unsigned v = 0;
    while (n--) v = (v << 8) | *p++;
    return v;
}

static int vlq(const uint8_t **p, const uint8_t *end, unsigned *value)
{
    *value = 0;
    for (int i = 0; i < 4 && *p < end; i++) {
        int b = *(*p)++;
        *value = (*value << 7) | (b & 127);
        if (b < 128) return 1;
    }
    return 0;
}

static int append(ModMidi *s, unsigned tick, unsigned status, unsigned a, unsigned b)
{
    unsigned i = s->count;
    if (i >= 262144) return 0;
    if (!(i & 1023)) {
        void *next = realloc(s->events, (i + 1024) * sizeof(MidiEvent));
        if (!next) return 0;
        s->events = next;
    }
    s->events[i] = (MidiEvent){tick, i, (uint8_t)status, (uint8_t)a, (uint8_t)b};
    s->count++;
    return 1;
}

static int track(ModMidi *s, const uint8_t *p, const uint8_t *end)
{
    unsigned t = 0, running = 0, n;
    while (p < end) {
        if (!vlq(&p,end,&n) || p == end || n > UINT32_MAX - t) return 0;
        t += n;
        unsigned st = *p >= 128 ? *p++ : running;
        running = st < 240 ? st : 0;
        if (st == 255 || st == 240 || st == 247) {
            if (p == end) return 0;
            int meta = st == 255 ? *p++ : -1;
            if (!vlq(&p,end,&n) || n > (size_t)(end-p)) return 0;
            if (meta == 47) return !n && append(s,t,0,0,0);
            if (meta == 81 && (n != 3 || !big(p,3) || !append(s,t,p[0],p[1],p[2]))) return 0;
            if (meta == 81) s->events[s->count-1].order |= 0x80000000u;
            p += n;
        } else {
            if (st < 128 || st >= 240 || p == end || *p > 127) return 0;
            unsigned a = *p++, b = 0;
            if ((st & 0xe0) != 0xc0) {
                if (p == end || *p > 127) return 0;
                b = *p++;
            }
            if (!append(s,t,st,a,b)) return 0;
        }
    }
    return 0;
}

static int compare(const void *l, const void *r)
{
    const MidiEvent *a = l, *b = r;
    if (a->tick != b->tick) return a->tick < b->tick ? -1 : 1;
    return (int)(a->order & 0x7fffffff) - (int)(b->order & 0x7fffffff);
}

void mod_midi_free(ModMidi *s)
{
    if (s) free(s->events);
    free(s);
}

ModMidi *mod_midi_parse(const uint8_t *p, size_t size, int loop)
{
    if (!p || size < 14 || size > 16*1024*1024 || memcmp(p,"MThd",4)) return NULL;
    unsigned header = big(p+4,4), fmt = big(p+8,2), tracks = big(p+10,2), div = big(p+12,2);
    if (header < 6 || header > size-8 || fmt > 1 || !tracks || tracks > 256 ||
        (!fmt && tracks != 1) || !div || div >= 32768) return NULL;
    const uint8_t *end = p + size;
    p += header + 8;
    ModMidi *s = calloc(1,sizeof *s);
    if (!s) return NULL;
    s->loop = loop;
    memset(s->volume,100,sizeof s->volume);
    while (tracks--) {
        if (end-p < 8 || memcmp(p,"MTrk",4)) goto bad;
        unsigned n = big(p+4,4);
        p += 8;
        if (n > (size_t)(end-p) || !track(s,p,p+n)) goto bad;
        p += n;
    }
    qsort(s->events,s->count,sizeof(MidiEvent),compare);
    unsigned tempo = 500000, prev = 0, used = 0, group = 0;
    uint64_t time = 0;
    for (unsigned i = 0; i < s->count; i++) {
        MidiEvent e = s->events[i];
        time += (uint64_t)(e.tick-prev)*tempo;
        prev = e.tick;
        if (time > (uint64_t)div*3600000000u) goto bad;
        e.tick = (unsigned)((time*120 + (uint64_t)500000*div) / ((uint64_t)1000000*div));
        s->length = e.tick;
        if (e.order & 0x80000000u)
            tempo = (e.status << 16) | (e.a << 8) | e.b;
        else if (e.status) {
            if (!used || e.tick != s->events[used-1].tick) group = 0;
            if (++group > 2048) goto bad;
            s->events[used++] = e;
        }
    }
    if (!used || !s->length) goto bad;
    s->count = used;
    return s;
bad:
    mod_midi_free(s);
    return NULL;
}
