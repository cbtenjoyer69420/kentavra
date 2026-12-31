/* musicpack.c -- music packs (Terra Nova: Freefall quality of life, off by default).
 *
 * A pack is a folder in Music/ next to tnfree.exe (with --user, in that folder), or a zip file
 * there (Music/MyPack.zip, read as it is through modzip.c: the files at the zip's top or in one
 * folder in it; a folder of the same name comes first), holding OGG or
 * FLAC, WAV or MP3 files named after the game's music table entries (track07.ogg, track08.mp3, ...) or after
 * the composer's MIDI soundtrack files (Nh1drop.mp3, Main.ogg, ...; the list is in
 * docs/modding/MUSIC-PACKS.md).  Names are matched without regard to case, spaces, '-' or '_'.
 * tnfree.ini music_pack=<folder> (or the options screen) chooses the pack; empty is off.  A
 * new choice applies at once: the pieces playing switch, at the point they have reached.
 *
 * The game's own music logic is not changed.  Each piece it starts is still an XMIDI sequence
 * run by xmidi.c, so its beats, triggers and end come at the same moments and the game moves
 * between pieces exactly as before; when the pack has a file for the piece, the sequence's
 * MIDI output is muted and the file plays instead, from the start when the piece starts, at the
 * piece's volume (with its fades), paused and resumed with it, and cut when it ends.  A file
 * loops only where the original piece loops forever.  A piece without a file plays as before.
 *
 * Decoding happens in the sound service (miles.c render), from the whole compressed file kept
 * in memory, with linear resampling to the output rate.
 */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>
#include "miles_int.h"
#include "music_player.h"
#include "mod_catalog.h"
#include "port.h"
#include "platform.h"
#include "sharp3d.h"

#define STB_VORBIS_NO_STDIO
#define STB_VORBIS_NO_PUSHDATA_API
#include "stb_vorbis/stb_vorbis.c"
#define DR_MP3_IMPLEMENTATION
#define DR_MP3_NO_STDIO
#include "dr_libs/dr_mp3.h"
#define DR_FLAC_IMPLEMENTATION
#define DR_FLAC_NO_STDIO
#define DR_FLAC_NO_OGG
#include "dr_libs/dr_flac.h"

char port_music_pack[128];              /* the pack's name (its folder, or its zip without .zip), "" = off */
static char scanned[128];               /* the pack whose files are in names[] */
static char (*names)[256];              /* its files (in a zip: with the folder they are in) */
static int nnames;
static char pack_path[1300];            /* the pack's folder or zip */
static int pack_zip;                    /* it is a zip */
#define ZIP_FILES 1024                  /* files looked at in a pack's zip */
char port_music_dir[1024];              /* the Music folder */

#define CHUNK 2048                      /* frames decoded at a time */

struct MpTrack {
    void *file;                         /* compressed file, or decoded WAV samples */
    Uint32 wav_frames, wav_pos;
    ModMidi *midi;                      /* local Standard MIDI file */
    stb_vorbis *ogg;
    drmp3 mp3;
    drflac *flac;
    int is_mp3, channels, rate, loop, ended;
    int16_t buf[2 * (CHUNK + 1)];       /* decoded frames (stereo); buf[0] carries the last one */
    int n, pos;                         /* frames in buf, the current one */
    uint32_t frac, step;                /* position between pos and pos + 1, step (16.16) */
};

static int decode(MpTrack *t, int16_t *out, int frames)
{
    if (t->wav_frames) {
        int n = (int)SDL_min((Uint32)frames, t->wav_frames - t->wav_pos);
        const int16_t *src = (const int16_t *)t->file + t->wav_pos * t->channels;
        if (t->channels == 2) memcpy(out, src, 2 * n * sizeof *src);
        else for (int i = 0; i < n; i++) out[2*i] = out[2*i+1] = src[i];
        t->wav_pos += n;
        return n;
    }
    if (t->flac) {
        int n = (int)drflac_read_pcm_frames_s16(t->flac,frames,out);
        if (t->channels==1)
            for (int i=n-1; i>=0; i--) out[2*i+1]=out[2*i]=out[i];
        return n;
    }
    if (t->is_mp3) {
        int16_t tmp[2 * CHUNK];
        int got, i;
        if (t->channels == 2)
            return (int)drmp3_read_pcm_frames_s16(&t->mp3, (drmp3_uint64)frames, out);
        got = (int)drmp3_read_pcm_frames_s16(&t->mp3, (drmp3_uint64)(frames > CHUNK ? CHUNK : frames), tmp);
        for (i = 0; i < got; i++)       /* mono (anything else is refused at open) */
            out[2 * i] = out[2 * i + 1] = tmp[i];
        return got;
    }
    return stb_vorbis_get_samples_short_interleaved(t->ogg, 2, out, frames * 2);
}

static void seek_start(MpTrack *t)
{
    if (t->wav_frames)
        t->wav_pos = 0;
    else if (t->flac)
        drflac_seek_to_pcm_frame(t->flac, 0);
    else if (t->is_mp3)
        drmp3_seek_to_pcm_frame(&t->mp3, 0);
    else
        stb_vorbis_seek_start(t->ogg);
}

/* the next chunk after the frame at pos; 0 at the end of a file that does not loop */
static int refill(MpTrack *t)
{
    int got, tries, skip = 0;

    if (t->n > 0 && t->pos < t->n) {    /* keep the current frame for the interpolation */
        t->buf[0] = t->buf[2 * t->pos];
        t->buf[1] = t->buf[2 * t->pos + 1];
        t->n = 1;
    } else {
        /* P65: a file above 44100 Hz steps more than a frame at a time and can step past the
         * last one: the current frame is then in the next chunk */
        if (t->n > 0)
            skip = t->pos - t->n;
        t->n = 0;
    }
    t->pos = skip;
    for (tries = 0; tries < 2; tries++) {
        got = decode(t, t->buf + 2 * t->n, CHUNK);
        if (got > 0) {
            t->n += got;
            return 1;
        }
        if (!t->loop)
            break;
        seek_start(t);
    }
    t->ended = 1;
    return 0;
}

/* Keep the source rate for the music mixer's existing resampler. Local
 * WAVs go straight to SDL so a large PCM file isn't read into RAM twice. */
static MpTrack *open_wave(const char *path, SDL_IOStream *io)
{
    SDL_AudioSpec spec;
    Uint8 *pcm = NULL;
    Uint32 bytes = 0;
    if (!io || !SDL_LoadWAV_IO(io, true, &spec, &pcm, &bytes)) {
        port_log("Music: cannot read WAV %s (%s)\n", path, SDL_GetError());
        return NULL;
    }
    if ((spec.channels != 1 && spec.channels != 2) || spec.freq < 4000 || spec.freq > 192000 ||
        !bytes || bytes > 256u*1024*1024) {
        port_log("Music: expected mono or stereo WAV at 4-192 kHz in %s\n", path);
        SDL_free(pcm);
        return NULL;
    }
    if (spec.format != SDL_AUDIO_S16) {
        SDL_AudioSpec dst = spec;
        dst.format = SDL_AUDIO_S16;
        Uint8 *converted = NULL;
        int size = 0;
        bool ok = SDL_ConvertAudioSamples(&spec, pcm, (int)bytes, &dst, &converted, &size);
        SDL_free(pcm);
        if (!ok || size <= 0) { SDL_free(converted); return NULL; }
        pcm = converted;
        bytes = (Uint32)size;
    }
    Uint32 frames = bytes / (sizeof(int16_t) * spec.channels);
    MpTrack *t = frames ? SDL_calloc(1, sizeof *t) : NULL;
    if (!t) { SDL_free(pcm); return NULL; }
    t->file = pcm;
    t->wav_frames = frames;
    t->channels = spec.channels;
    t->rate = spec.freq;
    t->step = (uint32_t)(((uint64_t)t->rate << 16) / MIX_RATE);
    return t;
}

/* Some MP3s carry a RIFF/WAVE wrapper (format tag 0x55). SDL's WAV
 * reader handles PCM, so give the compressed data chunk to dr_mp3.
 * Keep the allocation base in t->file for the lifetime of the decoder. */
static const void *wave_mp3_data(const Uint8 *p, size_t size, size_t *payload_len)
{
    int mp3 = 0;
    while (size >= 8) {
        Uint32 n;
        memcpy(&n, p+4, sizeof n);
        n = SDL_Swap32LE(n);
        if (n > size-8) break;
        if (!memcmp(p, "fmt ", 4))
            mp3 = n >= 2 && p[8] == 0x55 && p[9] == 0;
        else if (mp3 && n && !memcmp(p, "data", 4)) {
            *payload_len = n;
            return p+8;
        }
        size_t step = 8 + n + (n & 1);
        if (step > size) break;
        p += step;
        size -= step;
    }
    return NULL;
}

static MpTrack *decode_file(const char *path, void *data, size_t len)
{
    MpTrack *t;
    int err = 0;
    const void *mp3 = data;
    size_t mp3_len = len;

    if (!data)
        return NULL;
    if (len >= 12 && !memcmp(data, "RIFF", 4) && !memcmp((char *)data + 8, "WAVE", 4)) {
        mp3 = wave_mp3_data((const Uint8 *)data + 12, len-12, &mp3_len);
        if (!mp3) {
            t = open_wave(path, SDL_IOFromConstMem(data, len));
            SDL_free(data);
            return t;
        }
    }
    t = SDL_calloc(1, sizeof *t);
    if (!t) {
        SDL_free(data);
        return NULL;
    }
    t->file = data;
    /* Start dr_flac at the actual stream marker. A large ID3v2 cover
     * before it can exceed the decoder's initial search window. */
    const Uint8 *stream = data;
    size_t remaining = len;
    while (remaining >= 10 && !memcmp(stream, "ID3", 3)) {
        if ((stream[6] | stream[7] | stream[8] | stream[9]) & 0x80) break;
        size_t tagsize = ((size_t)stream[6] << 21) | ((size_t)stream[7] << 14) |
                         ((size_t)stream[8] << 7) | stream[9];
        tagsize += 10 + (stream[3] == 4 && (stream[5] & 0x10) ? 10 : 0);
        if (tagsize > remaining) break;
        stream += tagsize;
        remaining -= tagsize;
    }
    if (remaining >= 4 && !memcmp(stream, "fLaC", 4)) {
        t->flac=drflac_open_memory(stream,remaining,NULL);
        if (!t->flac || t->flac->channels>2 || t->flac->sampleRate<4000 || t->flac->sampleRate>192000) {
            port_log("Music pack: expected mono or stereo FLAC at 4–192 kHz in %s\n",path);
            mp_free(t);
            return NULL;
        }
        t->channels=t->flac->channels;
        t->rate=t->flac->sampleRate;
    } else if ((t->ogg = stb_vorbis_open_memory(data, (int)len, &err, NULL)) != NULL) {
        stb_vorbis_info i = stb_vorbis_get_info(t->ogg);
        t->channels = i.channels;
        t->rate = (int)i.sample_rate;
    } else if (drmp3_init_memory(&t->mp3, mp3, mp3_len, NULL)) {
        t->is_mp3 = 1;
        t->channels = (int)t->mp3.channels;
        t->rate = (int)t->mp3.sampleRate;
        if (t->channels != 1 && t->channels != 2) {
            port_log("Music pack: %s has %d channels (1 or 2 only)\n", path, t->channels);
            drmp3_uninit(&t->mp3);
            SDL_free(data);
            SDL_free(t);
            return NULL;
        }
    } else {
        port_log("Music pack: cannot decode %s\n", path);
        SDL_free(data);
        SDL_free(t);
        return NULL;
    }
    if (t->rate < 4000 || t->rate > 192000)
        t->rate = MIX_RATE;
    t->step = (uint32_t)(((uint64_t)t->rate << 16) / MIX_RATE);
    return t;
}

static MpTrack *open_file(const char *path)
{
    size_t len = 0;
    void *data = port_mod_load(path, &len);
    return decode_file(path, data, len);
}

MpTrack *mp_open_local(const char *path)
{
    SDL_PathInfo info;
    size_t len = 0;
    if (!SDL_GetPathInfo(path, &info) || info.type != SDL_PATHTYPE_FILE ||
        !info.size || info.size > 256u * 1024 * 1024) return NULL;
    const char *ext = strrchr(path, '.');
    if (ext && !SDL_strcasecmp(ext, ".wav")) return open_wave(path, SDL_IOFromFile(path, "rb"));
    if (ext && (!SDL_strcasecmp(ext, ".mid") || !SDL_strcasecmp(ext, ".midi"))) {
        if (info.size > 16u*1024*1024) return NULL;
        void *bytes = SDL_LoadFile(path, &len);
        ModMidi *m = mod_midi_parse(bytes, len, 0);
        SDL_free(bytes);
        if (!m) return NULL;
        MpTrack *t = SDL_calloc(1, sizeof *t);
        if (!t) { mod_midi_free(m); return NULL; }
        t->midi = m;
        return t;
    }
    void *data = SDL_LoadFile(path, &len);
    return decode_file(path, data, len);
}

ModMidi *mp_midi(MpTrack *t) { return t->midi; }
int mp_ended(const MpTrack *t) { return t->midi ? t->midi->tick > t->midi->length : t->ended; }

/* the composer's MIDI soundtrack names of the music table entries (as the database viewer) */
static const char *const set_prefix[5] = { "NH", "Tha", "Sar", "Kar", "Sim" };
static const char *const set_piece[8] = { "1drop", "2explor", "3peril", "4battle",
    "6peril-explor trans", "5battle-peril trans", "7vict", "8fail" };
/* the NH set's soundtrack files are numbered differently (NH1explor, Nh2peril) */
static const char *const nh_piece[8] = { "Nh1drop", "NH1explor", "Nh2peril", "NH4battle",
    "NH6peril-explor trans", "NH5battle-peril trans", "Nh7vict", "Nh8fail" };

static int soundtrack_name(int entry, int num, char *out, int size)
{
    static const char *const shell[7] = { NULL, NULL, "Main", NULL, "Base", "Load1intro", "Load2loop" };
    if (entry >= 1 && entry <= 6) {
        if (!shell[entry])
            return 0;
        snprintf(out, size, "%s", shell[entry]);
    } else if (entry >= 7 && entry <= 46) {
        if (entry == 8 && num == 8)     /* the night missions' Explore piece */
            snprintf(out, size, "NH1night");
        else if (entry < 15)
            snprintf(out, size, "%s", nh_piece[entry - 7]);
        else
            snprintf(out, size, "%s%s", set_prefix[(entry - 7) / 8], set_piece[(entry - 7) % 8]);
    } else
        return 0;
    return 1;
}

/* lower case letters and digits only */
static void squash(const char *s, char *out, int size)
{
    int n = 0;
    for (; *s && n < size - 1; s++)
        if ((*s >= '0' && *s <= '9') || (*s >= 'a' && *s <= 'z'))
            out[n++] = *s;
        else if (*s >= 'A' && *s <= 'Z')
            out[n++] = (char)(*s - 'A' + 'a');
    out[n] = 0;
}

/* Match a supported music file and put its name without the extension into base. */
static int audio_file(const char *name, char *base, int size)
{
    const char *dot, *sl = pack_zip ? strrchr(name, '/') : NULL;
    int n;
    if (sl)                             /* in a zip: the name without its folder */
        name = sl + 1;
    dot = strrchr(name, '.');
    if (!dot || (SDL_strcasecmp(dot, ".ogg") && SDL_strcasecmp(dot, ".mp3") &&
                 SDL_strcasecmp(dot, ".flac") && SDL_strcasecmp(dot, ".wav")))
        return 0;
    n = (int)(dot - name);
    if (n >= size)
        n = size - 1;
    memcpy(base, name, n);
    base[n] = 0;
    return 1;
}

static void scan_pack(void)
{
    char dir[1200], **list;
    int count = 0, i;

    if (!strcmp(scanned, port_music_pack))
        return;
    snprintf(scanned, sizeof scanned, "%s", port_music_pack);
    SDL_free(names);
    names = NULL;
    nnames = 0;
    if (!port_music_pack[0])
        return;
    snprintf(dir, sizeof dir, "%s/%s", port_music_dir, port_music_pack);
    {
        SDL_PathInfo info;
        pack_zip = !SDL_GetPathInfo(dir, &info) || info.type != SDL_PATHTYPE_DIRECTORY;
    }
    if (pack_zip) {                     /* Music/<pack>.zip: its files at the top or in one folder */
        int n;
        snprintf(pack_path, sizeof pack_path, "%s.zip", dir);
        names = SDL_calloc(ZIP_FILES, sizeof *names);
        n = port_zip_files(pack_path, names, ZIP_FILES);
        for (i = 0; i < n; i++) {
            char base[256];
            const char *sl = strchr(names[i], '/');
            if (audio_file(names[i], base, sizeof base) && (!sl || !strchr(sl + 1, '/')))
                memmove(names[nnames++], names[i], 256);
        }
        if (n < 0)
            port_log("Music pack %s: no folder or zip of that name in %s\n", port_music_pack, port_music_dir);
    } else {
        snprintf(pack_path, sizeof pack_path, "%s", dir);
        list = SDL_GlobDirectory(dir, NULL, 0, &count);
        names = SDL_calloc(count > 0 ? count : 1, sizeof *names);
        for (i = 0; list && i < count; i++) {
            char base[256];
            if (audio_file(list[i], base, sizeof base))
                snprintf(names[nnames++], 256, "%s", list[i]);
        }
        SDL_free(list);
    }
    {                                   /* which tracks the pack has (tnfree.log) */
        int e, found = 0, k;
        char used[512] = "";
        for (k = 0; k < nnames; k++) {
            char base[256], a[256], b[256], t[64];
            int hit = 0;
            audio_file(names[k], base, sizeof base);
            squash(base, a, sizeof a);
            for (e = 1; e <= 46 && !hit; e++) {
                snprintf(t, sizeof t, "track%02d", e);
                squash(t, b, sizeof b);
                hit = !strcmp(a, b);
                if (!hit && soundtrack_name(e, e == 8 ? 1 : 0, t, sizeof t)) {
                    squash(t, b, sizeof b);
                    hit = !strcmp(a, b);
                }
                if (!hit && e >= 7 && e < 15) {
                    snprintf(t, sizeof t, "NH%s", set_piece[e - 7]);
                    squash(t, b, sizeof b);
                    hit = !strcmp(a, b);
                }
            }
            if (!hit && !strcmp(a, "nh1night"))
                hit = 1;
            if (hit)
                found++;
            else if (strlen(used) + strlen(names[k]) + 3 < sizeof used)
                snprintf(used + strlen(used), sizeof used - strlen(used), "%s%s", used[0] ? ", " : "", names[k]);
        }
        port_log("Music pack %s%s: %d music files%s%s\n", port_music_pack, pack_zip ? " (zip)" : "", found,
                 used[0] ? "; names not known (see docs/modding/MUSIC-PACKS.md): " : "", used);
    }
}

/* the pack's file for music table entry `entry` (sequence num), or NULL (no pack, no file) */
MpTrack *mp_open(int entry, int num, int loop, ModMidi **midi, int *choice, unsigned *cue_choice)
{
    char want[3][64], path[1400], a[256], b[256];
    MpTrack *t = NULL;
    int k, w, nw = 1;

    /* Keep the original XMIDI clock and callbacks. Sustain the ambient and
     * combat tracks until the game ends their cue, even with short songs. */
    t = cue_open(entry, num, cue_choice);
    if (t) {
        int phase = entry >= 7 ? (entry - 7) % 8 : -1;
        t->loop = loop || (phase >= 1 && phase <= 3);
        if (t->midi) {
            /* Adaptive MIDI runs on the same clock and output as MIDI mods. */
            t->midi->loop = t->loop;
            *midi = t->midi;
            t->midi = NULL;
            mp_free(t);
            return NULL;
        }
        return t;
    }
    *cue_choice = 0;

    /* Choose once per prepared cue. An options change reuses the same
     * variant, without advancing the rotation or interrupting a MIDI. */
    const char *roots[] = {mod_client_music, port_resource_dir};
    for (int layer = 0; layer < 2 && !t && entry >= 1 && entry <= 46; layer++) {
        const char *root = roots[layer];
        if (!*root || (layer && !SDL_strcasecmp(root, roots[0]))) continue;
        static unsigned rotation[47];
        static const char *ext[] = {"mid","ogg","mp3","flac","wav"};
        int available[17], n = 0;
        if (*choice < 0) {
            for (int slot = 1; slot <= 16; slot++) {
                for (int k = 0; k < (int)SDL_arraysize(ext); k++) {
                    snprintf(path,sizeof path,"%s/Music/track%02d-%02d.%s",root,entry,slot,ext[k]);
                    if (port_mod_type(path) == 1) {
                        available[n++] = slot;
                        break;
                    }
                }
            }
            /* A client override owns just its cues. Leave other cues and
             * their alternate rotation to the active resource mod. */
            if (!layer && !n) {
                int present = 0;
                for (int k = 0; k < (int)SDL_arraysize(ext) && !present; k++) {
                    snprintf(path,sizeof path,"%s/Music/track%02d.%s",root,entry,ext[k]);
                    present = port_mod_type(path) == 1;
                }
                if (!present) continue;
            }
            available[n++] = 0; /* original cue, or its primary override */
            *choice = available[rotation[entry]++ % n];
        }
        for (int slot = *choice; ; slot = 0) {
            for (int k = midi ? 0 : 1; k < (int)SDL_arraysize(ext) && !t; k++) {
                if (slot)
                    snprintf(path,sizeof path,"%s/Music/track%02d-%02d.%s",root,entry,slot,ext[k]);
                else
                    snprintf(path,sizeof path,"%s/Music/track%02d.%s",root,entry,ext[k]);
                if (port_mod_type(path) != 1) continue;
                if (k) t = open_file(path);
                else {
                    size_t len = 0;
                    void *data = port_mod_load(path,&len);
                    *midi = mod_midi_parse(data,len,loop);
                    SDL_free(data);
                    if (*midi) {
                        if (getenv("FREEFALL_TRACE_SOUND"))
                            port_log("MIDI: track %02d from %s (%u events, %u ticks)\n",entry,path,(*midi)->count,(*midi)->length);
                        return NULL;
                    }
                    port_log("MIDI: invalid or unsupported file %s\n",path);
                }
            }
            if (!slot || t) break;
        }
    }
    if (t) goto ready;
    if (!port_music_pack[0] || !port_music_dir[0])
        return NULL;
    scan_pack();
    snprintf(want[0], sizeof want[0], "track%02d", entry);
    if (soundtrack_name(entry, num, want[1], sizeof want[1]))
        nw = 2;
    if (entry >= 7 && entry < 15 && !(entry == 8 && num == 8))    /* NH named like the other sets */
        snprintf(want[nw++], sizeof want[0], "NH%s", set_piece[entry - 7]);
    for (w = 0; w < nw && !t; w++) {
        squash(want[w], b, sizeof b);
        for (k = 0; k < nnames && !t; k++) {
            char base[256];
            audio_file(names[k], base, sizeof base);
            squash(base, a, sizeof a);
            if (!strcmp(a, b)) {
                snprintf(path, sizeof path, "%s/%s", pack_path, names[k]);
                t = open_file(path);
            }
        }
    }
    if (!t)
        return NULL;
ready:
    t->loop = loop;
    if (getenv("FREEFALL_TRACE_SOUND"))
        port_log("Music pack: track %02d from %s (%d Hz, %s)\n", entry, path, t->rate,
                 loop ? "loops" : "once");
    return t;
}

/* jumps to ms milliseconds into the file (wrapping if it loops; past the end it is silent) */
void mp_seek_ms(MpTrack *t, unsigned long ms)
{
    uint64_t frame = (uint64_t)ms * (uint64_t)t->rate / 1000, len;

    len = t->wav_frames ? t->wav_frames : t->flac ? t->flac->totalPCMFrameCount :
          t->is_mp3 ? drmp3_get_pcm_frame_count(&t->mp3) : stb_vorbis_stream_length_in_samples(t->ogg);
    mp_rewind(t);
    if (len > 0 && frame >= len) {
        if (!t->loop) {
            t->ended = 1;
            return;
        }
        frame %= len;
    }
    if (t->wav_frames)
        t->wav_pos = (Uint32)frame;
    else if (t->flac)
        drflac_seek_to_pcm_frame(t->flac,frame);
    else if (t->is_mp3)
        drmp3_seek_to_pcm_frame(&t->mp3, frame);
    else
        stb_vorbis_seek(t->ogg, (unsigned)frame);
}

void mp_free(MpTrack *t)
{
    if (!t)
        return;
    mod_midi_free(t->midi);
    if (t->flac)
        drflac_close(t->flac);
    else if (t->is_mp3)
        drmp3_uninit(&t->mp3);
    else if (t->ogg)
        stb_vorbis_close(t->ogg);
    SDL_free(t->file);
    SDL_free(t);
}

void mp_rewind(MpTrack *t)
{
    seek_start(t);
    t->n = t->pos = 0;
    t->frac = 0;
    t->ended = 0;
}

/* adds frames of the track to mix (stereo) at gain (of 0x4000) */
void mp_render(MpTrack *t, int32_t *mix, int frames, int gain)
{
    int i;

    if (t->midi) {
        playlist_synth_render(mix, frames, gain);
        return;
    }
    for (i = 0; i < frames && !t->ended; i++) {
        int l, r;
        while (t->pos + 1 >= t->n)
            if (!refill(t))
                return;
        l = t->buf[2 * t->pos] + (int)(((int64_t)(t->buf[2 * t->pos + 2] - t->buf[2 * t->pos]) * t->frac) >> 16);
        r = t->buf[2 * t->pos + 1] + (int)(((int64_t)(t->buf[2 * t->pos + 3] - t->buf[2 * t->pos + 1]) * t->frac) >> 16);
        mix[2 * i] += (l * gain) >> 14;
        mix[2 * i + 1] += (r * gain) >> 14;
        t->frac += t->step;
        t->pos += t->frac >> 16;
        t->frac &= 0xFFFF;
    }
}

/* the packs in Music/: its folders and zips (names into out, a zip's without .zip, a folder and
 * a zip of the same name once; up to max); returns how many */
int port_music_packs(char out[][64], int max)
{
    char **list;
    int n = 0, i, count = 0;

    if (!port_music_dir[0])
        return 0;
    list = SDL_GlobDirectory(port_music_dir, NULL, 0, &count);
    for (i = 0; list && i < count && n < max; i++) {
        char p[1200];
        SDL_PathInfo info;
        snprintf(p, sizeof p, "%s/%s", port_music_dir, list[i]);
        if (strchr(list[i], '/') || strchr(list[i], '\\'))     /* the glob goes into subfolders too (P47) */
            continue;
        if (!SDL_GetPathInfo(p, &info))
            continue;
        if (info.type == SDL_PATHTYPE_DIRECTORY && strlen(list[i]) < 64)
            snprintf(out[n++], 64, "%s", list[i]);
        else if (info.type == SDL_PATHTYPE_FILE && strlen(list[i]) > 4 && strlen(list[i]) < 68 &&
                 !SDL_strcasecmp(list[i] + strlen(list[i]) - 4, ".zip"))
            snprintf(out[n++], 64, "%.*s", (int)strlen(list[i]) - 4, list[i]);
    }
    for (i = 0; i < n; i++) {           /* a folder and a zip of the same name: once */
        int j;
        for (j = i + 1; j < n; j++)
            if (!SDL_strcasecmp(out[i], out[j])) {
                memmove(out[j], out[j + 1], (size_t)(n - j - 1) * 64);
                n--;
                j--;
            }
    }
    SDL_free(list);
    for (i = 1; i < n; i++) {           /* sorted by name */
        int j;
        for (j = i; j > 0 && SDL_strcasecmp(out[j - 1], out[j]) > 0; j--) {
            char tmp[64];
            memcpy(tmp, out[j], 64);
            memcpy(out[j], out[j - 1], 64);
            memcpy(out[j - 1], tmp, 64);
        }
    }
    return n;
}
