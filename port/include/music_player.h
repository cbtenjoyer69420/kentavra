#ifndef TN_MUSIC_PLAYER_H
#define TN_MUSIC_PLAYER_H

#include <stdint.h>
#include <stdio.h>

enum { PLAYER_PREV, PLAYER_PLAY, PLAYER_PAUSE, PLAYER_STOP, PLAYER_NEXT };
enum { MUSIC_PATH = 1100 };
extern char player_list[MUSIC_PATH]; /* basename in Music or an absolute path */
const char *music_list_label(int adaptive);
/* Slot zero opens a standalone queue. A positive slot imports selected
 * songs into that cue, or opens one playlist in the cue browser. */
const char *music_pick_files(int slot, const char *const *paths, int *added);
/* Scan a folder off the window thread. On success, player_update delivers
 * completion on the main thread, including any scan error or cancellation. */
typedef void (*MusicFolderDone)(const char *error, int added);
const char *music_pick_folder(int slot, const char *path, MusicFolderDone done);
void music_cancel_folder(void);
int player_active(void);
void player_choose(int direction);
void player_command(int command);
void player_status(char *state, int size, char *title, int capacity);
void player_update(void);
void player_shutdown(void);
void player_mix(int32_t *mix, int frames, int volume);

/* Slots 1..46 are native track IDs. The default set covers all eight mission
 * cues. NewHope's alternate exploration sequence has its own optional slot. */
enum { CUE_DEFAULT = 47, CUE_NIGHT = 55, CUE_SLOTS = 56 };
extern char cue_list[MUSIC_PATH];
extern char cue_synth[16];
void cue_remember_synth(void);
void cue_load(FILE *f);
void cue_save(FILE *f);
int cue_enabled(void);
void cue_enable(int on);
int cue_browse(int direction);
int cue_catalog_count(void);
int cue_has_map(void);
int cue_apply_map(int *matched); /* returns new assignments, matched includes existing ones */
const char *cue_song(int index);
int cue_source(int slot);       /* nearest assigned slot, or zero for the normal score */
int cue_count(int slot);
const char *cue_track(int slot, int position);
int cue_find(int slot, int index);  /* position of a playlist song in this slot, or -1 */
int cue_assign(int slot, int index);
int cue_remove(int slot, int position);
struct MpTrack *cue_open(int entry, int num, unsigned *selection);

#endif
