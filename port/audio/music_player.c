/* Standalone playlists and the Winamp desktop remote. The window thread owns
 * the queue. Only the active decoder and pause flag cross into the mixer. */
#include <SDL3/SDL.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/stat.h>
#endif
#include "platform.h"
#include "port.h"
#include "miles_int.h"
#include "music_player.h"

char player_list[MUSIC_PATH];
enum { MAX_PLAYLIST_ENTRIES = 4096 };
typedef struct { char *path, *title; int cue; } Song;
static Song *songs;
static int count, index_now, direction, attempts, stopped, paused, in_playlist;
static int direct_queue;
static MpTrack *current;
static SDL_AtomicInt ended;
static struct {
    SDL_Thread *thread;
    SDL_AtomicInt done;
    char *path;
    MpTrack *track;
    int discard;
} load;

int player_active(void)
{
    return !strcmp(port_music_mode, "playlist") || !strcmp(port_music_mode, "winamp");
}

static int extension(const char *name, const char *ext)
{
    const char *p = strrchr(name, '.');
    return p && !SDL_strcasecmp(p, ext);
}

static int list_ext(const char *s)
{
    return extension(s, ".m3u") || extension(s, ".m3u8") || extension(s, ".pls");
}

static int song_ext(const char *s)
{
    return extension(s, ".ogg") || extension(s, ".mp3") || extension(s, ".flac") ||
           extension(s, ".wav") || extension(s, ".mid") || extension(s, ".midi");
}

static void normalize_path(char *path)
{
    for (; *path; path++) if (*path == '\\') *path = '/';
}

static int absolute_path(const char *s)
{
    return *s == '/' || (SDL_isalpha((unsigned char)s[0]) && s[1] == ':' && s[2] == '/');
}

static int local_path(const char *s)
{
    if (!*s || !strncmp(s, "//", 2) || strpbrk(s, "\\\r\n")) return 0;
    return !strchr(s + (absolute_path(s) && *s != '/' ? 2 : 0), ':');
}

static int list_name(const char *s)
{
    return strlen(s) < MUSIC_PATH && list_ext(s) && local_path(s) &&
           (absolute_path(s) || !strchr(s, '/'));
}

typedef struct { char first[256], next[256]; int dir; const char *from; } Search;
static SDL_EnumerationResult SDLCALL find_list(void *data, const char *dir, const char *name)
{
    Search *s = data;
    char path[1300];
    SDL_PathInfo info;
    if (strlen(name) >= sizeof s->first || !list_name(name)) return SDL_ENUM_CONTINUE;
    snprintf(path, sizeof path, "%s/%s", port_music_dir, name);
    if (!SDL_GetPathInfo(path, &info) || info.type != SDL_PATHTYPE_FILE) return SDL_ENUM_CONTINUE;
    if (!*s->first || SDL_strcasecmp(name, s->first) * s->dir < 0)
        SDL_strlcpy(s->first, name, sizeof s->first);
    if (SDL_strcasecmp(name, s->from) * s->dir > 0 &&
        (!*s->next || SDL_strcasecmp(name, s->next) * s->dir < 0))
        SDL_strlcpy(s->next, name, sizeof s->next);
    return SDL_ENUM_CONTINUE;
}

static char *trim(char *s)
{
    s += strspn(s, " \t");
    size_t n = strlen(s);
    while (n && (s[n-1] == ' ' || s[n-1] == '\t')) s[--n] = 0;
    return s;
}

static char *song_path(char *s, const char *base)
{
    size_t n = strlen(s);
    if (n >= 2 && *s == '"' && s[n-1] == '"') s[n-1] = 0, s++;
    normalize_path(s);
    /* No URLs, UNC paths or nested playlists. */
    if (!local_path(s) || !song_ext(s)) return NULL;
    if (absolute_path(s)) return SDL_strdup(s);
    if (!base) return NULL;
    char *out = NULL;
    SDL_asprintf(&out, "%s/%s", base, s);
    return out;
}

static int parse_list(char *text, int pls, Song *items, const char *base)
{
    int n = 0;
    char *title = NULL, *save = NULL;
    if (!strncmp(text, "\xef\xbb\xbf", 3)) text += 3;
    for (char *line = SDL_strtok_r(text, "\r\n", &save); line && n < MAX_PLAYLIST_ENTRIES;
         line = SDL_strtok_r(NULL, "\r\n", &save)) {
        char *s = trim(line);
        if (!*s) continue;
        if (pls) {
            int file = !SDL_strncasecmp(s, "File", 4);
            int mapped = !SDL_strncasecmp(s, "KentavraCue", 11);
            if (!file && !mapped && SDL_strncasecmp(s, "Title", 5)) continue;
            char *end;
            long k = strtol(s + (file ? 4 : mapped ? 11 : 5), &end, 10);
            end += strspn(end, " \t");
            if (k < 1 || k > MAX_PLAYLIST_ENTRIES || *end != '=') continue;
            Song *song = &items[k-1];
            s = trim(end+1);
            if (mapped) {
                long slot = strtol(s, &end, 10);
                if (!*end && slot > 0 && slot < CUE_SLOTS) song->cue = (int)slot;
            } else if (file) {
                if (!song->path) song->path = song_path(s, base);
            } else if (!song->title && *s) song->title = SDL_strdup(s);
        } else if (*s == '#') {
            if (!SDL_strncasecmp(s, "#EXTINF:", 8) && (title = strchr(s, ','))) title = trim(title+1);
        } else {
            char *path = song_path(s, base);
            if (path) items[n++] = (Song){path, title && *title ? SDL_strdup(title) : NULL, 0};
            title = NULL;
        }
    }
    if (pls) {  /* FileN and TitleN need not be adjacent or in order. */
        for (int i = 0; i < MAX_PLAYLIST_ENTRIES; i++) {
            Song song = items[i];
            items[i] = (Song){0};
            if (song.path) items[n++] = song;
            else SDL_free(song.title);
        }
    }
    return n;
}

/* Folder imports and saved queues can be larger than a single playlist. */
static int push_song(Song **items, int *n, int *capacity, char *path)
{
    if (*n == *capacity) {
        size_t cap = *capacity ? (size_t)*capacity * 2 : 64;
        if (cap > INT_MAX || cap > SIZE_MAX / sizeof **items) return 0;
        Song *more = SDL_realloc(*items, cap * sizeof *more);
        if (!more) return 0;
        *capacity = (int)cap;
        *items = more;
    }
    (*items)[(*n)++] = (Song){path, NULL, 0};
    return 1;
}

static void free_songs(Song *items, int n)
{
    for (int i = 0; i < n; i++) {
        SDL_free(items[i].path);
        SDL_free(items[i].title);
    }
    SDL_free(items);
}

static int read_songs(const char *name, Song *items)
{
    char path[1300];
    SDL_PathInfo info;
    if (!list_name(name)) return 0;
    if (absolute_path(name)) SDL_strlcpy(path, name, sizeof path);
    else snprintf(path, sizeof path, "%s/%s", port_music_dir, name);
    normalize_path(path);
    if (!SDL_GetPathInfo(path, &info) || info.type != SDL_PATHTYPE_FILE || info.size > 4194304) return 0;
    char *data = SDL_LoadFile(path, NULL);
    if (!data) return 0;
#ifdef _WIN32
    /* Older Winamp exports use the Windows code page. */
    if (!extension(path, ".m3u8") && !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, data, -1, NULL, 0)) {
        int n = MultiByteToWideChar(CP_ACP, 0, data, -1, NULL, 0);
        wchar_t *w = SDL_malloc(n * sizeof *w);
        if (w && MultiByteToWideChar(CP_ACP, 0, data, -1, w, n)) {
            char *u = SDL_iconv_wchar_utf8(w);
            if (u) { SDL_free(data); data = u; }
        }
        SDL_free(w);
    }
#endif
    int pls = extension(path, ".pls");
    *strrchr(path, '/') = 0;
    int n = parse_list(data, pls, items, path);
    SDL_free(data);
    port_log("Playlist %s: %d local tracks\n", name, n);
    return n;
}

static void clear_list(void)
{
    free_songs(songs, count);
    songs = NULL;
    count = index_now = 0;
}

static void read_list(void)
{
    if (direct_queue) { index_now = 0; return; }
    clear_list();
    songs = SDL_calloc(MAX_PLAYLIST_ENTRIES, sizeof *songs);
    if (songs) count = read_songs(player_list, songs);
}

/* Loading compressed files never holds the audio lock. A rapid skip invalidates
 * the previous request without blocking the window or starting a second worker. */
static int SDLCALL load_song(void *unused)
{
    load.track = mp_open_local(load.path);
    SDL_SetAtomicInt(&load.done, 1);
    return 0;
}

static void replace_track(MpTrack *track)
{
    int was = port_irq_save();
    MpTrack *old = current;
    if (old && mp_midi(old)) playlist_synth_reset();
    current = track;
    SDL_SetAtomicInt(&ended, 0);
    port_irq_restore(was);
    mp_free(old);
}

static void request(int step, int stop)
{
    load.discard = 1;
    replace_track(NULL);
    if (count) index_now = (index_now + count + step) % count;
    direction = step < 0 ? -1 : 1;
    attempts = 0;
    paused = 0;
    stopped = stop || !count;
}

static void choose_list(char *name, int dir)
{
    Search s = {.dir = dir < 0 ? -1 : 1, .from = name};
    SDL_EnumerateDirectory(port_music_dir, find_list, &s);
    SDL_strlcpy(name, *s.next ? s.next : s.first, sizeof player_list);
}

/* Browsing a list must never start the stand-alone player or change its queue.
 * Store filenames, so reordering a playlist cannot change a mission's score. */
char cue_list[MUSIC_PATH];
char cue_synth[16] = "opl3";

static int score_mode(const char *mode)
{
    return !strcmp(mode, "gm") || !strcmp(mode, "soundfont") ||
           !strcmp(mode, "opl2") || !strcmp(mode, "opl3");
}

void cue_remember_synth(void)
{
    if (score_mode(port_music_mode)) SDL_strlcpy(cue_synth, port_music_mode, sizeof cue_synth);
}

static Song *catalog;
static int catalog_count, direct_catalog, enabled_cues;
enum { CUE_PATH = MUSIC_PATH };
typedef struct {
    char *path;
    unsigned id;
    int played;
} CueTrack;
typedef struct {
    CueTrack *tracks;
    int *by_path;
    int count, capacity;
    unsigned last;
} CueSet;
static CueSet assignments[CUE_SLOTS];
static unsigned next_id;
static Uint64 shuffle_state;           /* private to music, independent of the simulation */

static void free_cues(void)
{
    for (int i = 1; i < CUE_SLOTS; i++) {
        CueSet *set = &assignments[i];
        for (int j = 0; j < set->count; j++) SDL_free(set->tracks[j].path);
        SDL_free(set->tracks);
        SDL_free(set->by_path);
        *set = (CueSet){0};
    }
}

/* Keep the displayed order and stable IDs. The separate sorted index avoids
 * comparing every pair of paths when adding an entire library to a cue. */
static int path_position(const CueSet *set, const char *path, int *insertion)
{
    int lo = 0, hi = set->count;
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2, index = set->by_path[mid];
        int cmp = SDL_strcasecmp(set->tracks[index].path, path);
        if (!cmp) return index;
        if (cmp < 0) lo = mid + 1;
        else hi = mid;
    }
    if (insertion) *insertion = lo;
    return -1;
}

static int append_path(CueSet *set, const char *path)
{
    int insert;
    if (!*path || strlen(path) >= CUE_PATH || path_position(set, path, &insert) >= 0) return 0;
    if (set->count == set->capacity) {
        size_t capacity = set->capacity ? (size_t)set->capacity * 2 : 4;
        if (capacity > INT_MAX || capacity > SIZE_MAX / sizeof *set->tracks) return 0;
        CueTrack *tracks = SDL_realloc(set->tracks, capacity * sizeof *tracks);
        if (!tracks) return 0;
        set->tracks = tracks;
        int *by_path = SDL_realloc(set->by_path, capacity * sizeof *by_path);
        if (!by_path) return 0;
        set->by_path = by_path;
        set->capacity = (int)capacity;
    }
    char *copy = SDL_strdup(path);
    if (!copy) return 0;
    memmove(set->by_path + insert + 1, set->by_path + insert, (set->count - insert) * sizeof *set->by_path);
    set->by_path[insert] = set->count;
    set->tracks[set->count++] = (CueTrack){copy, ++next_id, 0};
    return 1;
}

/* One pass even when many cues have long lists. The first track keeps the
 * original cue_NN key. Later tracks have their own numbered keys. */
void cue_load(FILE *f)
{
    char line[1200];
    int capacity = 0;
    free_cues();
    if (direct_queue || !*player_list) clear_list();
    direct_queue = 0;
    enabled_cues = 0;
    cue_list[0] = 0;
    while (f && fgets(line, sizeof line, f)) {
        if (!strncmp(line,"playlist_item=",14) && !*player_list) {
            line[strcspn(line,"\r\n")] = 0;
            char *path = song_path(line+14, NULL);
            if (path && strlen(path) < MUSIC_PATH && push_song(&songs, &count, &capacity, path)) {
                direct_queue = 1;
            } else SDL_free(path);
            continue;
        }
        if (strncmp(line, "cue_", 4)) continue;
        char *key = line + 4, *value = strchr(key, '=');
        if (!value) continue;
        *value++ = 0;
        value[strcspn(value, "\r\n")] = 0;
        if (!strcmp(key, "music")) enabled_cues = !strcmp(value, "on");
        else if (!strcmp(key, "playlist")) SDL_strlcpy(cue_list, value, sizeof cue_list);
        else if (!strcmp(key, "synth")) {
            if (score_mode(value)) SDL_strlcpy(cue_synth, value, sizeof cue_synth);
        } else {
            char *end;
            long slot = strtol(key, &end, 10);
            if (slot <= 0 || slot >= CUE_SLOTS) continue;
            if (*end == '_') {
                long position = strtol(end+1, &end, 10);
                if (position < 2) continue;
            }
            if (!*end) append_path(&assignments[slot], value);
        }
    }
    cue_remember_synth();
}

void cue_save(FILE *f)
{
    if (direct_queue)
        for (int i = 0; i < count; i++) fprintf(f, "playlist_item=%s\n", songs[i].path);
    fprintf(f, "cue_music=%s\ncue_playlist=%s\n", enabled_cues ? "on" : "off", cue_list);
    fprintf(f, "cue_synth=%s\n", cue_synth);
    for (int i = 1; i < CUE_SLOTS; i++) {
        const CueSet *set = &assignments[i];
        for (int j = 0; j < set->count; j++) {
            fprintf(f, "cue_%02d", i);
            if (j) fprintf(f, "_%02d", j+1);
            fprintf(f, "=%s\n", set->tracks[j].path);
        }
    }
}

int cue_enabled(void) { return enabled_cues; }
void cue_enable(int on)
{
    int was = port_irq_save();
    enabled_cues = on;
    port_irq_restore(was);
}

int cue_browse(int direction)
{
    if (!direction && direct_catalog) return catalog_count;
    free_songs(catalog, catalog_count);
    catalog = SDL_calloc(MAX_PLAYLIST_ENTRIES, sizeof *catalog);
    direct_catalog = catalog_count = 0;
    if (!catalog) return 0;
    if (!direction && !*cue_list) SDL_strlcpy(cue_list, player_list, sizeof cue_list);
    if (direction || !list_name(cue_list)) choose_list(cue_list, direction);
    catalog_count = read_songs(cue_list, catalog);
    return catalog_count;
}

int cue_catalog_count(void) { return catalog_count; }

static const char *basename_of(const char *s)
{
    const char *p = strrchr(s, '/');
    return p ? p+1 : s;
}

const char *music_list_label(int adaptive)
{
    if (adaptive ? direct_catalog : direct_queue) return "Selected songs";
    const char *name = adaptive ? cue_list : player_list;
    return *name ? basename_of(name) : "No playlist";
}

const char *cue_song(int index)
{
    if (index < 0 || index >= catalog_count) return NULL;
    const Song *song = &catalog[index];
    return song->title ? song->title : basename_of(song->path);
}

static int parent_slot(int slot)
{
    if (slot == CUE_NIGHT) return 8;
    if (slot >= 7 && slot <= 46) return CUE_DEFAULT + (slot-7) % 8;
    return 0;
}

int cue_count(int slot)
{
    return slot > 0 && slot < CUE_SLOTS ? assignments[slot].count : 0;
}

int cue_source(int slot)
{
    while (slot && !cue_count(slot)) slot = parent_slot(slot);
    return slot;
}

const char *cue_track(int slot, int position)
{
    if (position < 0 || position >= cue_count(slot)) return NULL;
    return basename_of(assignments[slot].tracks[position].path);
}

static const char *stored_path(const char *path)
{
    char base[sizeof port_music_dir];
    size_t n = strlen(port_music_dir);
    SDL_strlcpy(base, port_music_dir, sizeof base);
    normalize_path(base);
#ifdef _WIN32
    if (n && !SDL_strncasecmp(path, base, n) && path[n] == '/') path += n+1;
#else
    if (n && !strncmp(path, base, n) && path[n] == '/') path += n+1;
#endif
    return path;
}

int cue_find(int slot, int index)
{
    if (slot <= 0 || slot >= CUE_SLOTS || index < 0 || index >= catalog_count) return -1;
    return path_position(&assignments[slot], stored_path(catalog[index].path), NULL);
}

/* FileN, TitleN and LengthN remain ordinary PLS fields. KentavraCueN is
 * optional and only affects assignments after the user clicks Apply cue map. */
int cue_has_map(void)
{
    if (direct_catalog || !extension(cue_list, ".pls")) return 0;
    for (int i = 0; i < catalog_count; i++)
        if (catalog[i].cue) return 1;
    return 0;
}

int cue_apply_map(int *matched)
{
    int added = 0;
    *matched = 0;
    for (int i = 0; i < catalog_count; i++) {
        int slot = catalog[i].cue;
        const char *path = catalog[i].path;
        SDL_PathInfo info;
        if (!slot || !SDL_GetPathInfo(path, &info) || info.type != SDL_PATHTYPE_FILE ||
            !info.size || info.size > 256u * 1024 * 1024) continue;
        if (cue_find(slot, i) < 0) {
            const char *stored = stored_path(path);
            int was = port_irq_save();
            int ok = append_path(&assignments[slot], stored);
            port_irq_restore(was);
            if (!ok) continue;
            added++;
        }
        (*matched)++;
    }
    return added;
}

int cue_assign(int slot, int index)
{
    if (slot <= 0 || slot >= CUE_SLOTS || index < 0 || index >= catalog_count ||
        cue_find(slot, index) >= 0) return 0;
    MpTrack *test = mp_open_local(catalog[index].path);
    if (!test) return 0;
    mp_free(test);
    int was = port_irq_save();
    int added = append_path(&assignments[slot], stored_path(catalog[index].path));
    port_irq_restore(was);
    return added;
}

/* Take ownership of a complete selection on the window thread. */
static int use_songs(int slot, Song *items, int n, const char *playlist)
{
    if (!slot) {
        clear_list();
        songs = items;
        count = n;
        direct_queue = !playlist;
        SDL_strlcpy(player_list, playlist ? playlist : "", sizeof player_list);
        request(0, 0);
        return n;
    }
    free_songs(catalog, catalog_count);
    catalog = items;
    catalog_count = n;
    direct_catalog = !playlist;
    SDL_strlcpy(cue_list, playlist ? playlist : "", sizeof cue_list);
    if (playlist) return 0; /* Open the list for individual assignments. */

    /* Decode only when a track is needed, even for a whole library. */
    int added = 0;
    for (int i = 0; i < n; i++) {
        const char *path = stored_path(items[i].path);
        int was = port_irq_save();
        added += append_path(&assignments[slot], path);
        port_irq_restore(was);
    }
    return added;
}

/* Stage the selection before replacing either browser's list. A cancelled
 * dialog or unreadable playlist must leave the existing queue alone. */
const char *music_pick_files(int slot, const char *const *paths, int *added)
{
    const char *error = NULL;
    int n = 0, selected = 0;
    char file[MUSIC_PATH];
    *added = 0;
    if (slot < 0 || slot >= CUE_SLOTS || !paths || !paths[0]) return "No selection";
    while (paths[selected]) selected++;
    int playlist = list_ext(paths[0]);
    if (playlist && selected != 1) return "Pick one playlist or select songs";
    Song *items = SDL_calloc(playlist ? MAX_PLAYLIST_ENTRIES : selected, sizeof *items);
    if (!items) return "Out of memory";
    for (int i = 0; i < selected; i++) {
        if (SDL_strlcpy(file, paths[i], sizeof file) >= sizeof file) {
            error = "File path too long";
            break;
        }
        normalize_path(file);
        if (!absolute_path(file) || !local_path(file)) { error = "Choose local files"; break; }
        if (playlist) {
            n = read_songs(file, items);
            if (!n) error = "No supported tracks in playlist";
            break;
        }
        SDL_PathInfo info;
        if (list_ext(file)) { error = "Pick one playlist or select songs"; break; }
        if (!SDL_GetPathInfo(file,&info) || info.type != SDL_PATHTYPE_FILE || !info.size ||
            !(items[n].path = song_path(file, NULL))) {
            error = "Choose MIDI, WAV, MP3, Ogg Vorbis or FLAC files";
            break;
        }
        n++;
    }
    if (error) {
        free_songs(items, n);
        return error;
    }
    *added = use_songs(slot, items, n, playlist ? file : NULL);
    return NULL;
}

/* Scan only the chosen tree. Use a work list so deep album trees do not
 * grow the thread stack or keep an open handle to each parent directory. */
typedef struct Folder {
    struct Folder *next;
    char path[];
} Folder;
static struct {
    SDL_Thread *thread;
    SDL_AtomicInt done, cancel;
    MusicFolderDone notify;
    int slot, n, capacity;
    char root[MUSIC_PATH];
    Folder *pending;
    Song *items;
    const char *error;
} scan;

static int linked_directory(const char *path)
{
#ifdef _WIN32
    /* Skip junctions and directory symlinks, but keep ordinary OneDrive
     * folders, which may also carry a reparse tag. */
    wchar_t w[MUSIC_PATH];
    WIN32_FIND_DATAW entry;
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, w, MUSIC_PATH)) return 1;
    HANDLE h = FindFirstFileW(w, &entry);
    if (h == INVALID_HANDLE_VALUE) return 1;
    FindClose(h);
    return (entry.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
           IsReparseTagNameSurrogate(entry.dwReserved0);
#else
    struct stat st;
    return lstat(path, &st) || S_ISLNK(st.st_mode);
#endif
}

static SDL_EnumerationResult SDLCALL scan_entry(void *unused, const char *dir, const char *name)
{
    (void)unused;
    if (SDL_GetAtomicInt(&scan.cancel)) return SDL_ENUM_SUCCESS;
    char path[MUSIC_PATH];
    SDL_PathInfo info;
    size_t len = strlen(dir) + strlen(name);
    if (len >= sizeof path) return SDL_ENUM_CONTINUE;
    snprintf(path, sizeof path, "%s%s", dir, name); /* SDL includes the separator. */
    normalize_path(path);
    if (!local_path(path) || !SDL_GetPathInfo(path, &info)) return SDL_ENUM_CONTINUE;
    if (info.type == SDL_PATHTYPE_DIRECTORY) {
        if (linked_directory(path)) return SDL_ENUM_CONTINUE;
        Folder *folder = SDL_malloc(sizeof *folder + len + 1);
        if (!folder) goto failed;
        memcpy(folder->path, path, len+1);
        folder->next = scan.pending;
        scan.pending = folder;
    } else if (info.type == SDL_PATHTYPE_FILE && info.size && info.size <= 256u*1024*1024 && song_ext(name)) {
        char *copy = SDL_strdup(path);
        if (!copy || !push_song(&scan.items, &scan.n, &scan.capacity, copy)) {
            SDL_free(copy);
            goto failed;
        }
    }
    return SDL_ENUM_CONTINUE;
failed:
    scan.error = "Out of memory";
    return SDL_ENUM_FAILURE;
}

static int SDLCALL compare_songs(const void *a, const void *b)
{
    return SDL_strcasecmp(((const Song *)a)->path, ((const Song *)b)->path);
}

static int SDLCALL scan_tree(void *unused)
{
    (void)unused;
    SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_LOW);
    if (!SDL_EnumerateDirectory(scan.root, scan_entry, NULL) && !scan.error)
        scan.error = "Cannot read that folder";
    while (scan.pending) {
        Folder *folder = scan.pending;
        scan.pending = folder->next;
        if (!scan.error && !SDL_GetAtomicInt(&scan.cancel))
            SDL_EnumerateDirectory(folder->path, scan_entry, NULL);
        SDL_free(folder);
    }
    if (!scan.error && !SDL_GetAtomicInt(&scan.cancel)) {
        if (!scan.n) scan.error = "No MIDI, WAV, MP3, Ogg Vorbis or FLAC files found";
        else SDL_qsort(scan.items, scan.n, sizeof *scan.items, compare_songs);
    }
    SDL_SetAtomicInt(&scan.done, 1);
    return 0;
}

const char *music_pick_folder(int slot, const char *path, MusicFolderDone notify)
{
    if (scan.thread) return "Already scanning a folder";
    if (slot < 0 || slot >= CUE_SLOTS || !path || !notify) return "No selection";
    if (SDL_strlcpy(scan.root, path, sizeof scan.root) >= sizeof scan.root) return "Folder path too long";
    normalize_path(scan.root);
    if (!absolute_path(scan.root) || !local_path(scan.root)) return "Choose a local folder";
    scan.slot = slot;
    scan.notify = notify;
    scan.thread = SDL_CreateThread(scan_tree, "music-folders", NULL);
    return scan.thread ? NULL : "Could not start the folder scan";
}

void music_cancel_folder(void)
{
    if (scan.thread) SDL_SetAtomicInt(&scan.cancel, 1);
}

static void finish_folder(int shutdown)
{
    SDL_WaitThread(scan.thread, NULL);
    MusicFolderDone notify = scan.notify;
    const char *error = SDL_GetAtomicInt(&scan.cancel) ? "Folder scan cancelled" : scan.error;
    int added = 0;
    if (shutdown || error) free_songs(scan.items, scan.n);
    else added = use_songs(scan.slot, scan.items, scan.n, NULL);
    SDL_zero(scan);
    if (!shutdown) notify(error, added);
}

int cue_remove(int slot, int position)
{
    if (position < 0 || position >= cue_count(slot)) return 0;
    int was = port_irq_save();
    CueSet *set = &assignments[slot];
    CueTrack *track = &set->tracks[position];
    SDL_free(track->path);
    for (int i = 0, j = 0; i < set->count; i++) {
        int index = set->by_path[i];
        if (index != position) set->by_path[j++] = index - (index > position);
    }
    set->count--;
    memmove(track, track+1, (set->count - position) * sizeof *track);
    port_irq_restore(was);
    return 1;
}

/* Snapshot IDs under the audio lock. A prepared selection goes first,
 * then shuffled unplayed tracks, then shuffled previous picks, and finally
 * the most recent song. Each missing file is tried at most once. */
static unsigned *play_order(const CueSet *set, unsigned selection)
{
    unsigned *order = SDL_malloc(set->count * sizeof *order);
    if (!order) return NULL;
    if (!shuffle_state) shuffle_state = SDL_GetPerformanceCounter();
    int n = 0;
    for (int group = 0; group < 4; group++) {
        int first = n;
        for (int i = 0; i < set->count; i++) {
            const CueTrack *track = &set->tracks[i];
            int rank = track->id == selection ? 0 : track->id == set->last ? 3 :
                       track->played ? 2 : 1;
            if (rank == group) order[n++] = track->id;
        }
        for (int i = n - 1; i > first; i--) {
            int j = first + SDL_rand_r(&shuffle_state, i - first + 1);
            unsigned tmp = order[i];
            order[i] = order[j];
            order[j] = tmp;
        }
    }
    return order;
}

/* Appending and removing tracks preserves ID order. Never hold a pointer
 * into the resizable list across a decoder open. */
static CueTrack *track_by_id(CueSet *set, unsigned id)
{
    int lo = 0, hi = set->count;
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        CueTrack *track = &set->tracks[mid];
        if (track->id == id) return track;
        if (track->id < id) lo = mid + 1;
        else hi = mid;
    }
    return NULL;
}

MpTrack *cue_open(int entry, int num, unsigned *selection)
{
    if (entry < 1 || entry > 46) return NULL;
    int slot = entry == 8 && num == 8 ? CUE_NIGHT : entry;
    for (; slot; slot = parent_slot(slot)) {
        CueSet *set = &assignments[slot];
        int was = port_irq_save();
        int n = enabled_cues ? set->count : 0;
        unsigned *order = n ? play_order(set, *selection) : NULL;
        port_irq_restore(was);
        if (!order) continue;
        for (int i = 0; i < n; i++) {
            char file[CUE_PATH];
            unsigned id = order[i];
            was = port_irq_save();
            CueTrack *track = enabled_cues ? track_by_id(set, id) : NULL;
            if (!track) {
                port_irq_restore(was);
                continue;
            }
            SDL_strlcpy(file, track->path, sizeof file);
            port_irq_restore(was);

            char *path = song_path(file, port_music_dir);
            MpTrack *t = path ? mp_open_local(path) : NULL;
            SDL_free(path);
            if (!t) {
                port_log("Adaptive music: cannot play cue %02d from %s, trying next\n", slot, file);
                continue;
            }
            was = port_irq_save();
            track = enabled_cues ? track_by_id(set, id) : NULL;
            if (!track) {
                port_irq_restore(was);
                mp_free(t);
                continue;
            }
            if (id != *selection) {
                if (track->played)
                    for (int j = 0; j < set->count; j++) set->tracks[j].played = 0;
                track->played = 1;
                set->last = *selection = id;
            }
            port_irq_restore(was);
            SDL_free(order);
            if (SDL_getenv("FREEFALL_TRACE_SOUND"))
                port_log("Adaptive music: track %02d uses cue %02d from %s\n", entry, slot, file);
            return t;
        }
        SDL_free(order);
    }
    return NULL;
}

void player_choose(int dir)
{
    choose_list(player_list, dir);
    direct_queue = 0;
    read_list();
    request(0, 0);
}

void player_update(void)
{
    if (scan.thread && SDL_GetAtomicInt(&scan.done)) finish_folder(0);
    int enabled = !strcmp(port_music_mode, "playlist");
    if (enabled != in_playlist) {
        in_playlist = enabled;
        if (!enabled) { request(0, 1); if (!direct_queue) clear_list(); }
        else if (count) { index_now = 0; request(0, 0); }
        else if (!direct_queue && !list_name(player_list)) player_choose(1);
        else { read_list(); request(0, 0); }
    }
    if (load.thread) {
        if (!SDL_GetAtomicInt(&load.done)) return;
        if (!load.discard && load.track && mp_midi(load.track)) {
            int ready = playlist_synth_open();
            if (ready < 0) return;
            if (!ready) { mp_free(load.track); load.track = NULL; }
        }
        SDL_WaitThread(load.thread, NULL);
        load.thread = NULL;
        SDL_free(load.path);
        if (load.discard) mp_free(load.track);
        else if (load.track) {
            replace_track(load.track);
            port_log("Playlist: playing %d/%d\n", index_now+1, count);
        } else {
            if (++attempts >= count) stopped = 1;
            else index_now = (index_now + count + direction) % count;
        }
    }
    if (!enabled || stopped || !count) return;
    if (SDL_GetAtomicInt(&ended)) request(1, 0);
    if (current) return;
    load.discard = 0;
    SDL_SetAtomicInt(&load.done, 0);
    load.path = SDL_strdup(songs[index_now].path);
    if (load.path) load.thread = SDL_CreateThread(load_song, "playlist", NULL);
    if (!load.thread) { SDL_free(load.path); stopped = 1; }
}

ModMidi *player_midi(void)
{
    return current && !paused ? mp_midi(current) : NULL;
}

void player_mix(int32_t *mix, int frames, int volume)
{
    if (!current || paused) return;
    mp_render(current, mix, frames, volume * 0x4000 / 127);
    if (mp_ended(current)) SDL_SetAtomicInt(&ended, 1);
}

void player_shutdown(void)
{
    if (scan.thread) {
        music_cancel_folder();
        finish_folder(1);
    }
    if (load.thread) {
        SDL_WaitThread(load.thread, NULL);
        SDL_free(load.path);
        mp_free(load.track);
        load.thread = NULL;
    }
    replace_track(NULL);
    clear_list();
    free_songs(catalog, catalog_count);
    catalog = NULL;
    catalog_count = direct_catalog = direct_queue = 0;
    free_cues();
}

#ifdef _WIN32
static uint64_t refresh;
#ifndef WINAMP_WINDOW_CLASS
#define WINAMP_WINDOW_CLASS L"Winamp v1.x"
#endif
static HWND winamp(void) { return FindWindowW(WINAMP_WINDOW_CLASS, NULL); }
#endif

void player_command(int command)
{
    if (command < PLAYER_PREV || command > PLAYER_NEXT) return;
    if (!strcmp(port_music_mode, "winamp")) {
#ifdef _WIN32
        HWND window = winamp();
        /* Winamp SDK WINAMP_BUTTON1..5, in physical button order. */
        if (window) PostMessageW(window, WM_COMMAND, 40044 + command, 0);
        refresh = 0;
#endif
    } else if (!strcmp(port_music_mode, "playlist")) {
        if (command == PLAYER_PLAY && (!count || attempts >= count)) {
            if (!direct_queue && !*player_list) player_choose(1);
            else { read_list(); request(0, 0); }
        } else if (command == PLAYER_PLAY && stopped) request(0, 0);
        else if (command == PLAYER_STOP) request(0, 1);
        else if (command == PLAYER_PREV || command == PLAYER_NEXT) request(command == PLAYER_PREV ? -1 : 1, 0);
        else if (!stopped) {
            int was = port_irq_save();
            paused = command == PLAYER_PAUSE && !paused;
            port_irq_restore(was);
        }
    }
}

void player_status(char *state, int size, char *title, int capacity)
{
    if (!strcmp(port_music_mode, "playlist")) {
        if (!count) {
            snprintf(state, size, "%s", *player_list ? "No local tracks" : "No playlists");
            snprintf(title, capacity, "Choose files or a folder");
            return;
        }
        const Song *s = &songs[index_now];
        const char *base = strrchr(s->path, '/');
        snprintf(state, size, "%s  %d / %d", attempts >= count ? "Unavailable" :
                 stopped ? "Stopped" : paused ? "Paused" : current ? "Playing" : "Loading", index_now+1, count);
        snprintf(title, capacity, "%s", s->title ? s->title : base ? base+1 : s->path);
    } else if (!strcmp(port_music_mode, "winamp")) {
#ifdef _WIN32
        static char label[512], status[48];
        if (SDL_GetTicks() >= refresh) {
            HWND window = winamp();
            DWORD_PTR playing;
            wchar_t w[512] = {0};
            refresh = SDL_GetTicks() + 500;
            if (!window || !SendMessageTimeoutW(window, WM_USER, 0, 104 /* IPC_ISPLAYING */,
                    SMTO_ABORTIFHUNG | SMTO_BLOCK, 40, &playing)) {
                SDL_strlcpy(status, window ? "Winamp busy" : "Winamp offline", sizeof status);
                SDL_strlcpy(label, window ? "Waiting for Winamp" : "Open Winamp to connect", sizeof label);
            } else {
                SDL_strlcpy(status, playing == 1 ? "Playing" : playing == 3 ? "Paused" : "Stopped", sizeof status);
                GetWindowTextW(window, w, SDL_arraysize(w));
                char *u = SDL_iconv_wchar_utf8(w);
                SDL_strlcpy(label, u && *u ? u : "Winamp", sizeof label);
                SDL_free(u);
                char *suffix = strstr(label, " - Winamp");
                if (suffix) *suffix = 0;
            }
        }
        snprintf(state, size, "%s", status);
        snprintf(title, capacity, "%s", label);
#else
        snprintf(state, size, "Winamp");
        snprintf(title, capacity, "Windows only");
#endif
    } else {
        snprintf(state, size, "Music controls");
        snprintf(title, capacity, "Choose Playlist or Winamp");
    }
}
