WINAMP AND PLAYLISTS
====================

Open O, Music & Movies. Play folder queues songs from a folder and all
its subfolders in path order. Press Esc during a scan to cancel it.
Play files lets you select songs or one .m3u, .m3u8 or .pls playlist
on any local drive. Songs stay where they are. The game saves the paths.

Use MP3, Ogg Vorbis, FLAC, mono or stereo PCM WAV (4-192 kHz), or MIDI
(.mid and .midi, Standard MIDI File format 0 or 1). Playlist mode plays
MIDI through the selected SoundFont, Windows GM bank or OPL3.

Playlist entries can be absolute or relative to the playlist itself.
For example, Flight.m3u8 could contain the following two tracks.

  Tracks\First song.mp3
  Tracks\Second song.flac

The Playlist file arrows cycle through playlists in this Music folder.
Missing files are skipped and the queue repeats. Adjust Music volume on
the Gameplay page. Playlist files can hold up to 4096 entries and 4 MiB.
Direct folder imports can be larger. Each audio file can be up to 256 MiB
and each MIDI file up to 16 MiB. Streams and UNC paths are unsupported.
Use UTF-8 for non-English paths.

To control the desktop player, open Winamp and select Winamp in the game.
The queue and volume stay in Winamp. The game never starts or stops the
desktop app. Both modes replace the mission soundtrack and music pack.

On Music & Movies, click Prev, Play, Pause, Stop or Next below the track
title. Click Pause again to resume.

ADAPTIVE PLAYLISTS
==================

Open Music & Movies, Assign music cues. Pick a planet and a cue. Use Add
folder to add songs from all subfolders. Add the folder again to include
new songs. Browse files adds selected songs or opens a playlist for Add
selected track. Adding songs turns on Playlist overrides. MIDI cues play
through the game's current synthesizer.

When a PLS includes KentavraCue entries, click Apply cue map to add its
songs to their saved planets and cues. Your previous choices stay in place.
You can apply the same file again without creating duplicate assignments.

Add more tracks to each cue, even from different playlists. The game
shuffles the list when the cue returns, using each playable track before
repeating. Use the Shuffle arrows to browse the list. Remove shown track
takes just that song out of this cue.

All planets sets a default for NewHope, Thatcher, Saara, Karros and the
simulator. A choice for one planet takes priority. NewHope's night
exploration uses its normal exploration choice unless assigned separately.
Menus & loading covers the main menu, base and loading screens.

The game controls fades and changes between cues. Short exploration, peril
and battle tracks repeat while the cue lasts. Other tracks follow the
normal cue's timing. The game skips missing files. If the entire list is
unavailable, it tries the shared list or the normal score. Turning
Playlist overrides off preserves all your choices.

MUSIC PACKS
===========

Put a music pack here as a folder of its own, for example:
  Music\Remastered\track01.ogg
  Music\Remastered\track02.ogg
  ...
or as one zip file, as it is (no need to unzip it):
  Music\Remastered.zip
with the music files at the zip's top or in one folder in it. Zip them with
no compression ("Store" in 7-Zip): OGG and MP3 files hardly get smaller, and
the game starts each piece a little sooner. A folder and a zip of the same
name: the folder is used.
Files can be OGG, FLAC, WAV or MP3, named track01 to track46 or after the composer's
soundtrack file names (Main, Sim2explor, ...).
Then choose the pack on the options screen (O, Music & Movies,
Music pack) or with music_pack=Remastered in tnfree.ini. Missing tracks fall
back to the game's own music. Music packs are never part of a mod (the zips
in the Mods folder) or a preset: they stay here.

The full list of tracks, their names and lengths is in MUSIC-PACKS.md in the
Freefall source (docs/modding/MUSIC-PACKS.md).

Freefall-MP3.zip is the optional Freefall Music pack. It contains
the game's music recorded as MP3 by Rich "Weeds" Nagel
(http://www.richnagel.net), shared with his permission. The Freefall preset
plays it; choose it or Off on the Music pack line. Keep it as it is.

SOUNDFONTS
==========
GeneralUser-GS.sf2 is the SoundFont Freefall comes with (GeneralUser GS
2.0.3 by S. Christian Collins, https://www.schristiancollins.com; its
licence is GeneralUser-GS-LICENSE.txt). It plays the SoundFont music
unless you choose another. Put another General MIDI SoundFont (.sf2) or
DLS file (.dls) here for the SoundFont music (options screen, Music &
Movies, Music: SoundFont (AWE32), then the SoundFont for AWE32 line; or
soundfont=<file name> in tnfree.ini). A dump of the AWE32's ROM (awe32.raw, 1 MB) goes here too:
then every sound of the game's own AWE32 bank plays. Get it from the 86Box
emulator's ROM collection:
  https://github.com/86Box/roms/tree/master/sound/creative
(click awe32.raw, then "Download raw file"). Freefall finds it by itself.
See DOWNLOADS and SOUNDFONT MUSIC in README.txt.
