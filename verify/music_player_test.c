/* Exercise queue changes and the remote without a desktop player or music files. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#endif
#include "music_player.h"
#include "miles_int.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "Failed line %d: %s\n", __LINE__, #x); return 1; } } while (0)
char port_music_mode[16] = "playlist", port_music_dir[1024];
void port_log(const char *fmt, ...) {}
int port_irq_save(void) { return 0; }
void port_irq_restore(int was) {}
struct MpTrack { int end, variant; };
ModMidi *mp_midi(MpTrack *t) { return NULL; }
int playlist_synth_open(void) { return 1; }
void playlist_synth_reset(void) {}
static int missing;
MpTrack *mp_open_local(const char *path)
{
    if (!strstr(path, "/tracks/")) return NULL;
    int variant = strstr(path, "two.ogg") ? 2 : strstr(path, "b.flac") ? 3 : 1;
    if (variant == missing) return NULL;
    MpTrack *t = SDL_calloc(1, sizeof(MpTrack));
    t->variant = variant;
    return t;
}
void mp_free(MpTrack *t) { SDL_free(t); }
static int reopen(int entry, int num, unsigned *selection)
{
    MpTrack *t = cue_open(entry, num, selection);
    int variant = t ? t->variant : 0;
    mp_free(t);
    return variant;
}
static int chosen(int entry, int num)
{
    unsigned selection = 0;
    return reopen(entry, num, &selection);
}

static int check_shuffle(void)
{
    /* Mix two playlists, retaining a separate two-song rotation on Thatcher. */
    CHECK(cue_assign(26, 1) && cue_find(26, 1) == 1);
    CHECK(!cue_assign(26, 1) && cue_count(26) == 2);
    CHECK(cue_browse(-1) == 3 && cue_assign(26, 2));
    CHECK(cue_assign(18, 1) && cue_assign(18, 2));
    CHECK(cue_count(26) == 3 && !strcmp(cue_track(26, 1), "b.flac"));
    CHECK(!cue_remove(26, 3) && !cue_track(26, 3));
    /* The original track already played before the other two were added. */
    int prev = 1, other = 0;
    for (int round = 0; round < 30; round++) {
        int seen = round == 0 ? 1 << prev : 0;
        for (int i = round == 0 ? 1 : 0; i < 3; i++) {
            unsigned selection = 0;
            int track = reopen(26, 0, &selection);
            CHECK(track >= 1 && track <= 3 && track != prev);
            CHECK(selection && reopen(26, 0, &selection) == track);
            seen |= 1 << track;
            prev = track;
            int second = chosen(18, 0);
            CHECK((second == 1 || second == 2) && second != other);
            other = second;
        }
        CHECK(seen == 14);
    }

    /* Save and reload with one unavailable file. The other two must alternate. */
    char path[128];
    snprintf(path, sizeof path, "%s/settings.ini", port_music_dir);
    FILE *f = fopen(path, "w+");
    CHECK(f);
    cue_save(f);
    /* Grow past the old retry mask and the two-digit INI suffix. */
    enum { MANY = 137 };
    fprintf(f, "cue_34=missing01.ogg\n");
    for (int i = 2; i < MANY; i++)
        fprintf(f, "cue_34_%02d=missing%02d.ogg\n", i, i);
    fprintf(f, "cue_34_%02d=tracks/two.ogg\n", MANY);
    fprintf(f, "cue_42=tracks/song1.mp3\n");
    for (int i = 2; i <= MANY; i++)
        fprintf(f, "cue_42_%02d=tracks/song%d.mp3\n", i, i);
    rewind(f);
    cue_load(f);
    fclose(f);
    CHECK(cue_count(42) == MANY && cue_assign(42, 1));
    f = fopen(path, "w+");
    CHECK(f);
    cue_save(f);
    rewind(f);
    cue_load(f);
    fclose(f);
    SDL_RemovePath(path);
    CHECK(cue_count(42) == MANY+1 && cue_find(42, 1) == MANY);
    unsigned previous_id = 0;
    for (int round = 0; round < 3; round++) {
        unsigned ids[MANY+1] = {0};
        for (int i = 0; i <= MANY; i++) {
            CHECK(reopen(42, 0, &ids[i]) == 1 && ids[i] && ids[i] != previous_id);
            for (int j = 0; j < i; j++) CHECK(ids[j] != ids[i]);
            previous_id = ids[i];
        }
    }
    CHECK(cue_enabled() && cue_count(26) == 3 && cue_find(26, 2) == 2);
    CHECK(cue_count(8) == 1 && chosen(8, 0) == 2);
    CHECK(cue_source(16) == CUE_DEFAULT+1 && cue_source(CUE_NIGHT) == CUE_NIGHT);
    CHECK(cue_count(34) == MANY);
    CHECK(chosen(34, 0) == 2 && chosen(34, 0) == 2);
    CHECK(cue_remove(34, MANY-1) && !chosen(34, 0));
    CHECK(cue_assign(34, 1) && chosen(34, 0) == 1);
    missing = 2;
    prev = 0;
    for (int i = 0; i < 16; i++) {
        int track = chosen(26, 0);
        CHECK((track == 1 || track == 3) && track != prev);
        prev = track;
    }
    CHECK(cue_remove(26, 0) && chosen(26, 0) == 3);
    CHECK(cue_remove(26, 0) && !chosen(26, 0));
    missing = 0;
    CHECK(chosen(26, 0) == 2);
    CHECK(cue_remove(26, 0) && !cue_count(26) && !chosen(26, 0));

    /* Removing a different track cannot change a prepared song's identity. */
    unsigned selection = 0;
    int chosen_song = reopen(18, 0, &selection);
    CHECK(cue_remove(18, chosen_song == 1 ? 1 : 0));
    CHECK(reopen(18, 0, &selection) == chosen_song);
    CHECK(cue_assign(18, chosen_song == 1 ? 2 : 1));
    CHECK(reopen(18, 0, &selection) == chosen_song);
    CHECK(chosen(18, 0) != chosen_song);
    CHECK(cue_assign(CUE_DEFAULT+1, 2));
    CHECK(cue_remove(8, 0) && cue_source(8) == CUE_DEFAULT+1);
    int shared = chosen(8, 0);
    CHECK(shared && chosen(16, 0) != shared);
    CHECK(chosen(8, 8) == 1);
    return 0;
}
int mp_ended(const MpTrack *t) { return t->end; }
void mp_render(MpTrack *t, int32_t *mix, int frames, int gain)
{
    mix[0] = gain;
    t->end = 1;
}

static int expect(const char *status, const char *name)
{
    char state[64], title[96];
    for (int i = 0; i < 500; i++) {
        player_update();
        player_status(state, sizeof state, title, sizeof title);
        if (!strcmp(state, status) && !strcmp(title, name)) return 1;
        SDL_Delay(2);
    }
    fprintf(stderr, "Got %s / %s\n", state, title);
    return 0;
}

static int finished, imported;
static const char *scan_error;
static void folder_done(const char *error, int added)
{
    scan_error = error;
    imported = added;
    finished = 1;
}

static int scan_folder(int slot, const char *dir, int cancel)
{
    finished = 0;
    CHECK(!music_pick_folder(slot, dir, folder_done));
    CHECK(music_pick_folder(slot, dir, folder_done)); /* only one scan at a time */
    if (cancel) music_cancel_folder();
    for (int i = 0; !finished && i < 2500; i++) {
        player_update();
        SDL_Delay(2);
    }
    CHECK(finished);
    return 0;
}

static int check_folder_picker(const char *root)
{
    char album[MUSIC_PATH], disc[MUSIC_PATH], empty[MUSIC_PATH], one[MUSIC_PATH],
         two[MUSIC_PATH], wav[MUSIC_PATH], art[MUSIC_PATH], list[MUSIC_PATH], ini[128];
    snprintf(album, sizeof album, "%s/Album A", root);
    snprintf(disc, sizeof disc, "%s/Disc 1", album);
    snprintf(empty, sizeof empty, "%s/Artwork", root);
    snprintf(one, sizeof one, "%s/01.MP3", disc);
    snprintf(two, sizeof two, "%s/two.ogg", album);
    snprintf(wav, sizeof wav, "%s/02.WaV", disc);
    snprintf(art, sizeof art, "%s/cover.jpg", empty);
    snprintf(list, sizeof list, "%s/Mix.m3u8", album);
    snprintf(ini, sizeof ini, "%s/folder.ini", port_music_dir);
    CHECK(SDL_CreateDirectory(disc) && SDL_CreateDirectory(empty));
    CHECK(SDL_SaveFile(one, "1", 1) && SDL_SaveFile(two, "2", 1) && SDL_SaveFile(wav, "3", 1));
    CHECK(SDL_SaveFile(art, "4", 1));
    const char data[] = "Disc 1\\02.WaV\ntwo.ogg\n";
    CHECK(SDL_SaveFile(list, data, sizeof data - 1));
    const char *playlist[] = {list, NULL}, *single[] = {wav, NULL};
    int added;
    CHECK(!music_pick_files(0, playlist, &added) && expect("Playing  1 / 2", "02.WaV"));
    const char midi[] = "Disc 1/track.mid\nDisc 1/other.MIDI\n";
    CHECK(SDL_SaveFile(list, midi, sizeof midi - 1));
    CHECK(!music_pick_files(0, playlist, &added) && expect("Playing  1 / 2", "track.mid"));
    player_command(PLAYER_NEXT);
    CHECK(expect("Playing  2 / 2", "other.MIDI"));
    CHECK(!music_pick_files(5, single, &added) && added == 1);
    CHECK(!scan_folder(5, root, 1) && scan_error && !imported && cue_count(5) == 1);
    CHECK(!scan_folder(5, root, 0) && !scan_error && imported == 2);
    CHECK(cue_count(5) == 3 && cue_catalog_count() == 3 && cue_find(5, 1) == 0);
    CHECK(!scan_folder(5, root, 0) && !scan_error && !imported && cue_count(5) == 3);
    CHECK(cue_remove(5, 0) && cue_find(5, 0) == 0 && cue_find(5, 1) == -1 && cue_find(5, 2) == 1);
    CHECK(!scan_folder(0, root, 0) && !scan_error && imported == 3);
    CHECK(expect("Playing  1 / 3", "01.MP3"));
    player_command(PLAYER_NEXT);
    CHECK(expect("Playing  2 / 3", "02.WaV"));
    CHECK(!scan_folder(0, empty, 0) && scan_error && !imported);
    CHECK(!scan_folder(0, root, 1) && scan_error && !imported);
    CHECK(expect("Playing  2 / 3", "02.WaV"));
    CHECK(music_pick_folder(0, "//server/share", folder_done));
    FILE *f = fopen(ini, "w+");
    CHECK(f);
    cue_save(f);
    strcpy(port_music_mode, "opl3");
    player_update();
    rewind(f);
    cue_load(f);
    fclose(f);
    strcpy(port_music_mode, "playlist");
    CHECK(expect("Playing  1 / 3", "01.MP3") && cue_count(5) == 2);
    player_command(PLAYER_PREV);
    CHECK(expect("Playing  3 / 3", "two.ogg"));
    /* Opening the PLS is passive. Explicit import preserves prior choices,
     * compacts missing indices and skips unknown, invalid and missing files. */
    char mapped[MUSIC_PATH];
    snprintf(mapped, sizeof mapped, "%s/Mapped.pls", album);
    const char map[] = "[playlist]\nKentavraCue2=55\nFile2=Disc 1/02.WaV\n"
        "File4=two.ogg\nKentavraCue4=5\nFile5=Disc 1/01.MP3\nKentavraCue5=55\n"
        "File6=missing.flac\nKentavraCue6=55\nFile7=two.ogg\nKentavraCue7=56\n"
        "File8=two.ogg\nKentavraCue8=10xyz\nTitle2=Night\nVersion=2\n";
    CHECK(SDL_SaveFile(mapped, map, sizeof map - 1));
    const char *pick[] = {mapped, NULL};
    int matched = 0, original = cue_count(CUE_NIGHT), battle = cue_count(10);
    CHECK(!music_pick_files(5, pick, &added) && !added && cue_has_map());
    CHECK(!strcmp(cue_song(0), "Night") && cue_count(CUE_NIGHT) == original);
    CHECK(cue_apply_map(&matched) == 2 && matched == 3);
    CHECK(cue_count(CUE_NIGHT) == original + 2 && cue_count(5) == 2 && cue_count(10) == battle);
    CHECK(!cue_apply_map(&matched) && matched == 3 && expect("Playing  3 / 3", "two.ogg"));
    CHECK(!music_pick_files(5, playlist, &added) && !cue_has_map());
    SDL_RemovePath(mapped);
    SDL_RemovePath(ini);
    SDL_RemovePath(list);
    SDL_RemovePath(art);
    SDL_RemovePath(wav);
    SDL_RemovePath(one);
    SDL_RemovePath(two);
    SDL_RemovePath(disc);
    SDL_RemovePath(album);
    SDL_RemovePath(empty);
    return 0;
}

static int check_file_picker(void)
{
    char *cwd = SDL_GetCurrentDirectory();
    char dir[1024], one[MUSIC_PATH], two[MUSIC_PATH], list[MUSIC_PATH], ini[256];
    CHECK(cwd);
    snprintf(dir,sizeof dir,"%s%s/tracks",cwd,port_music_dir);
    SDL_free(cwd);
    CHECK(SDL_CreateDirectory(dir));
    snprintf(one,sizeof one,"%s/one.MP3",dir);
    snprintf(two,sizeof two,"%s/two.ogg",dir);
    snprintf(list,sizeof list,"%s/My list.m3u8",dir);
    snprintf(ini,sizeof ini,"%s/picked.ini",port_music_dir);
    const char *playlist[] = {list,NULL}, *songs[] = {one,two,NULL}, *mixed[] = {two,list,NULL};
    const char data[] = "#EXTM3U\none.MP3\ntwo.ogg\n";
    CHECK(SDL_SaveFile(one,"1",1) && SDL_SaveFile(two,"2",1));
    CHECK(SDL_SaveFile(list,data,sizeof data-1));
    int added;
    CHECK(!music_pick_files(0,playlist,&added));
    CHECK(!strcmp(music_list_label(0),"My list.m3u8") && expect("Playing  1 / 2","one.MP3"));
    CHECK(!music_pick_files(3,playlist,&added) && !added);
    CHECK(cue_browse(0) == 2 && cue_assign(3,1));
    cue_enable(1);
    CHECK(chosen(3,0) == 2);
    CHECK(!music_pick_files(4,songs,&added) && added == 2 && cue_count(4) == 2);
    CHECK(!music_pick_files(4,songs,&added) && !added && cue_count(4) == 2);
    CHECK(music_pick_files(4,mixed,&added) && cue_count(4) == 2);
    CHECK(expect("Playing  1 / 2","one.MP3"));
    CHECK(!music_pick_files(0,songs,&added) && !strcmp(music_list_label(0),"Selected songs"));
    CHECK(expect("Playing  1 / 2","one.MP3"));
    player_command(PLAYER_NEXT);
    CHECK(expect("Playing  2 / 2","two.ogg"));
    CHECK(music_pick_files(0,mixed,&added) && expect("Playing  2 / 2","two.ogg"));
    FILE *f = fopen(ini,"w+");
    CHECK(f);
    cue_save(f);
    strcpy(port_music_mode,"opl3");
    player_update();
    rewind(f);
    cue_load(f);
    fclose(f);
    strcpy(port_music_mode,"playlist");
    CHECK(expect("Playing  1 / 2","one.MP3") && cue_count(4) == 2 && chosen(3,0) == 2);
    int first = chosen(4,0);
    CHECK(first && chosen(4,0) != first);
    player_choose(1);
    CHECK(expect("Playing  2 / 3","First track"));
    SDL_RemovePath(ini);
    SDL_RemovePath(list);
    SDL_RemovePath(one);
    SDL_RemovePath(two);
    CHECK(!check_folder_picker(dir));
    SDL_RemovePath(dir);
    return 0;
}

#ifdef _WIN32
static LRESULT CALLBACK remote(HWND window, UINT msg, WPARAM w, LPARAM l)
{
    if (msg == WM_USER && l == 104) return 3;
    return DefWindowProcW(window, msg, w, l);
}
#endif

int main(void)
{
    const char m3u[] = "\xef\xbb\xbf#EXTM3U\r\nhttps://example.invalid/x.mp3\r\n"
        "\\\\host\\share\\x.ogg\nmissing.mp3\n#EXTINF:2,First track\n\"tracks\\one.MP3\"\ntracks/two.ogg\n";
    const char pls[] = "[playlist]\nFile3=tracks/b.flac\nTitle1=Test A\nFile1=tracks/a.mp3\nTitle3=Test B\n";
    char a[128], b[128];
    snprintf(port_music_dir, sizeof port_music_dir, "test-music-%llu", (unsigned long long)SDL_GetPerformanceCounter());
    CHECK(SDL_CreateDirectory(port_music_dir));
    snprintf(a, sizeof a, "%s/A.m3u8", port_music_dir);
    snprintf(b, sizeof b, "%s/B.PLS", port_music_dir);
    CHECK(SDL_SaveFile(a, m3u, sizeof m3u-1));
    CHECK(SDL_SaveFile(b, pls, sizeof pls-1));
    CHECK(expect("Playing  2 / 3", "First track"));
    CHECK(cue_browse(0) == 3 && !strcmp(cue_song(1), "First track"));
    CHECK(!cue_assign(8, 0) && !cue_assign(-1, 2));
    CHECK(cue_assign(CUE_DEFAULT+1, 1) && cue_assign(16, 2));
    CHECK(!chosen(8, 0));
    cue_enable(1);
    for (int set = 0; set < 5; set++)
        for (int phase = 0; phase < 8; phase++)
            CHECK(chosen(7+set*8+phase, 0) == (phase == 1 ? (set == 1 ? 2 : 1) : 0));
    CHECK(cue_assign(8, 2) && chosen(8, 8) == 2);
    CHECK(cue_assign(CUE_NIGHT, 1) && chosen(8, 8) == 1 && chosen(8, 0) == 2);
    CHECK(cue_assign(26, 1) && chosen(26, 0) == 1 && !chosen(34, 0));
    CHECK(cue_assign(2, 2) && chosen(2, 0) == 2 && !chosen(4, 0));
    missing = 2;
    CHECK(chosen(16, 0) == 1 && !chosen(2, 0));
    missing = 0;
    CHECK(cue_remove(16, 0) && chosen(16, 0) == 1);
    CHECK(cue_browse(1) == 2 && chosen(8, 0) == 2);
    CHECK(!check_shuffle());
    CHECK(expect("Playing  2 / 3", "First track"));
    cue_enable(0);
    CHECK(!chosen(18, 0) && !chosen(8, 0));
    player_command(PLAYER_PAUSE);
    int32_t mix[2] = {0};
    player_mix(mix, 1, 127);
    CHECK(!mix[0] && expect("Paused  2 / 3", "First track"));
    player_command(PLAYER_PLAY);
    player_mix(mix, 1, 127);
    CHECK(mix[0] == 0x4000 && expect("Playing  3 / 3", "two.ogg"));
    player_command(PLAYER_NEXT);
    CHECK(expect("Playing  2 / 3", "First track"));
    player_command(PLAYER_PREV);
    CHECK(expect("Playing  3 / 3", "two.ogg"));
    player_choose(1);
    CHECK(expect("Playing  1 / 2", "Test A"));
    player_command(PLAYER_PREV);
    CHECK(expect("Playing  2 / 2", "Test B"));
    player_command(PLAYER_STOP);
    CHECK(expect("Stopped  2 / 2", "Test B"));
    player_command(PLAYER_PLAY);
    player_update();
    player_choose(-1);
    CHECK(expect("Playing  2 / 3", "First track"));
    CHECK(SDL_SaveFile(b, "File1=gone.mp3", 14));
    player_choose(1);
    CHECK(expect("Unavailable  1 / 1", "gone.mp3"));
    CHECK(!check_file_picker());
    SDL_RemovePath(a);
    SDL_RemovePath(b);
    SDL_RemovePath(port_music_dir);
    strcpy(port_music_mode, "winamp");
    player_update();
#ifdef _WIN32
    WNDCLASSW wc = {0};
    wc.lpfnWndProc = remote;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = WINAMP_WINDOW_CLASS;
    CHECK(RegisterClassW(&wc));
    HWND hwnd = CreateWindowW(wc.lpszClassName, L"Test song - Winamp", 0, 0, 0, 0, 0,
                              NULL, NULL, wc.hInstance, NULL);
    CHECK(hwnd && expect("Paused", "Test song"));
    for (int k = 0; k < 5; k++) {
        MSG message;
        player_command(k);
        CHECK(PeekMessageW(&message, hwnd, WM_COMMAND, WM_COMMAND, PM_REMOVE));
        CHECK(message.wParam == 40044 + k);
    }
    DestroyWindow(hwnd);
    CHECK(expect("Winamp offline", "Open Winamp to connect"));
#endif
    player_shutdown();
    return 0;
}
