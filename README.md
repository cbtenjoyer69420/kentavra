# Kentavra

> [!WARNING]
> **Kentavra is EXTREMELY WIP.** Expect crashes, visual glitches and replay desyncs. Back up your saves before trying a new build.

Kentavra is a development fork of [Replica-/terranova-freefall](https://github.com/Replica-/terranova-freefall/tree/414ddcdbf80d4f277293453817c16dfee2f9b239), built on [Cyber1on's Terra Nova Freefall](https://github.com/Cyber1on/terranova-freefall). It runs **Terra Nova: Strike Force Centauri** on Windows. You need your own English v1.09 Steam or GOG installation.

- [Download Multiplayer Preview 1](https://github.com/cbtenjoyer69420/kentavra/releases/tag/v1.1.0-mp.1) and [set up a LAN match](#lan-multiplayer). Everyone in the room needs the same build.
- [Download the stable Windows release](https://github.com/cbtenjoyer69420/kentavra/releases/tag/v1.0.1) or [build the source](#building). The executable is still named `tnfree.exe`.
- [Record and film a mission](#replays-and-filming) with a seekable timeline, free flight, orbit and HD cockpit cameras.
- [Set up controls](#controls) for Plus mouselook, running and separate replay bindings.
- [Add pilots, weapons, projectiles, MIDI, FLAC and animated suits or edit menus and RES archives](docs/modding/MOD-STUDIO.md) with [Kentavra Mod Studio](tools/modstudio). Use `--mod NAME` or `--mod off` to select a resource folder for one run.
- [Try the CrabTank example mod](examples/README.md). The Windows package includes **CrabTank** and **CrabTank Low**. Pick either suit in **Mission Outfitting** for yourself or a squadmate.

**CrabTank credits.** Nintendo created *Splatoon 3* and the original Crab Tank design, model, textures and animations. This is an unofficial fan adaptation for Kentavra.

**Development status.** Replay physics can diverge on some missions. The viewer logs mismatches and uses recorded scene corrections. The performance comparisons and original-game verification described below are from upstream.

## GPU rendering inherited from Freefall

### How GPU rendering works

Terra Nova draws its world on the processor, into a 256-colour picture that the game's own logic also reads (what you see through the probe, what the AI can see). GPU rendering keeps that picture for the game and replaces only what you see:

1. **Catching the world as it is drawn.** While the game draws its sharp 3D view, its ground, far land, textured models, effects and weather are handed to the graphics card instead of being drawn pixel by pixel: view-space points, texels, light level, texture and light table. The processor still marks where each thing shows: the ground's polygons are filled with one plain colour instead of being texture-mapped, and with 3D resolution 6x the processor's picture is drawn at no more than 4x while the card draws at the full 6x.
2. **Drawing it on the card** (SDL_gpu on Direct3D 12): perspective-correct texturing with a depth buffer and floating-point positions, so nothing swims or wobbles; the game's square texels close up with smoothed edges, full-colour mipmaps with 8x anisotropic filtering further away; light blended smoothly between the game's light levels; fog per pixel by real distance; the far land built from the map's heights; rain and snow as thousands of particles in the world; effects-pack explosions and smoke in their own colours and alpha.
3. **Putting it together.** A mask from the game's picture says, pixel by pixel, whether the ground, an object, an effect or nothing of the card's shows there, so the game's own drawing order, the cockpit, the HUD, target brackets and everything drawn over the 3D stay exactly where they were. Where the card has nothing (water, units drawn as sprites), the game's own pixel shows.

GPU rendering defaults to **On** when no renderer is saved, including in older settings files. It needs Direct3D 12 and always uses full colour. Use **O → Display → GPU rendering** to switch. Kentavra saves either `screen_renderer=gpu` or `screen_renderer=software` in `tnfree.ini`.

To check performance, run `tnfree --bench` with `FREEFALL_PRESENT_TIMES=1` in the environment. Check `tnfree.log` for the active renderer and the `game shown` rate during each mission scene. The benchmark counts frames the game can produce. The display log counts distinct game frames presented each second, so repeated refreshes of one frame only count once. The `gpu` and `unlock` times measure CPU time spent submitting GPU work and uploading pixels.

Use `FREEFALL_RP_TIME=1` for replay camera and viewer timings in `tnfree.log` and `tnfree-viewer.log`. A paused camera can reuse the same frame until the view changes.

### Software renderer vs GPU renderer

The same frames of the same missions, frame for frame (lockstep runs, 1920x1080, the Freefall settings with 3D resolution 4x). Top: the whole screen. Bottom: the middle of the 3D view at full size.

![Operation Seagull: software renderer on the left, GPU renderer on the right](docs/images/gpu-vs-software-seagull.jpg)

Operation Seagull. The distant hills take real per-pixel fog instead of 16 banded steps, and the far ground is smooth instead of breaking into noisy pixels.

![Operation Ivanhoe: software renderer on the left, GPU renderer on the right](docs/images/gpu-vs-software-ivanhoe.jpg)

Operation Ivanhoe. The mountains and the far land are full colour, filtered and fogged by distance. Still to fix: the bright seam along the left hillside's edge in the GPU picture.

![Operation Icepick in the rain: software renderer on the left, GPU renderer on the right](docs/images/gpu-vs-software-icepick.jpg)

Operation Icepick, in the rain. The software renderer's rain is dots on the screen; the card's is streaks falling in the world. The near ice keeps the game's crisp texels, and the far ice no longer shimmers.

![The same walk in Operation Seagull: the original software ground above, the GPU ground below](docs/images/gpu-ground-walk.gif)

The same walk in Operation Seagull. Above: the original renderer, whose ground textures swim and shimmer as the view moves. Below: the same ground drawn by the graphics card.

![Snow in Operation Sherwood: the original's dark dots on the left, GPU rendering's flakes on the right](docs/images/gpu-snow.gif)

Snow in Operation Sherwood. Left: the original's dots and short streaks on the screen. Right: flakes placed in the world around you, so they stay put as you turn and walk, hidden behind hills, soft and in full colour.

| | Software renderer (original) | GPU renderer (this fork) |
|---|---|---|
| Ground texturing | Linear mapping on many polygons: textures swim and bend as you move | Perspective-correct on every polygon: textures stay put |
| Colour | 256-colour palette; light in whole steps | Full colour; light blends smoothly between the game's own light levels |
| Hiding what's behind | Drawn far to near (painter's order) | Depth buffer |
| Precision | 1990s fixed-point screen positions | Floating point |
| Far texturing | One texel per pixel: distant ground shimmers | Mipmaps with 8x anisotropic filtering |
| Fog | 16 levels through light tables, a square at a time | Per pixel by real distance, full colour |
| Rain and snow | Dots and short streaks on the screen | Particles in the world: rain streaks, soft drifting flakes |
| Explosions and smoke (effects pack) | Through the 256 colours | The pack's own colours and alpha |
| Status | Complete | **Ground (near and far), fog, weather, textured models and effects.** Units and trees (sprites) and water come next |

### Frame rate and smoothness

Press **O → Display → Frame rate** to choose 25 (classic), 60, 120 or 144 game frames per second. This changes the gameplay limit independently of resolution, GPU rendering and controls. The game still advances by elapsed time. Actual FPS depends on the scene and hardware. **Show FPS** reports game frames and display refreshes separately.

The setting is stored as `game_fps` in `tnfree.ini`. Older files with `smooth_fps=true` start at 60. The command-line option `--fps N` overrides the limit for one run. Set `FREEFALL_GAME_FPS=1` to log mission FPS, 3D drawing time, longest frame and elapsed game time in `tnfree.log`. A late frame took over 1.5 times the target interval.

Measured with the built-in benchmark (`tnfree --bench`: a fixed course through mission 3, every frame drawn as fast as the PC can) on a Ryzen 7 5800X with an RTX 3080, 1920x1080, the Freefall settings:

| 3D resolution | Software renderer | GPU renderer | |
|---|---|---|---|
| 6x | 46 fps (95% of frames under 31.9 ms) | **71 fps** (95% under 18.2 ms) | GPU **54% faster**; by the lake in the goggles 37 → 59 fps |
| 4x | 95 fps | 85 fps | GPU 10% slower |
| Off | 101 fps | 85 fps | GPU 15% slower |

At 6x the GPU renderer is clearly faster, because the processor no longer texture-maps the ground and draws its own picture at 4x while the card draws at 6x (a walk in mission 3 at 2560x1440 with 6x and water High: median frame 19.1 → 9.3 ms, frames over 16.7 ms 433 → 2 of 570). At 4x and below the processor still draws its picture alongside the card's, so GPU rendering costs a little; every setting stays well above the game's 60 frames a second. The gains grow as more of the world moves to the card.

A steady frame rate isn't enough on its own: on a 120 Hz display, looking around also has to be even. These fixes made that so:

- **The display's work per new picture** (mission 3, turning, 2560x1440): 15–22 ms → 8 ms. Mipmaps were being built inside memory the card reads (6 ms a picture), and the layered helmet's art was recoloured on every palette change (4 ms), even when no colour it uses had changed.
- **Frame pacing:** each game frame is shown once, for exactly its 2 refreshes at 60 fps on 120 Hz. Frames shown for their 2 refreshes while turning: 80% → 99% (3D resolution off), 50% → 80% (6x).
- **Mouse look, even per frame:** each frame takes exactly one frame's worth of mouse movement, read straight from SDL's input queue with each move's timestamp. Before, the moves reached the game only when the display thread read events after its present, which on a full screen waits for the flip, so a frame got no new movement or double. With the frame rate steady at 60, the view still turned in uneven steps. Measured headless with a 1 kHz test mouse: the turn per frame went from 180–648 (2–11 frames a second off by 25% or more) to 360–504 (none).

**Terra Nova: Strike Force Centauri** (Looking Glass Technologies, 1996) for modern Windows, built from a complete decompilation of the game into C.

Freefall is not an emulator and does not need DOSBox. The game's program was turned back into C, function by function, each one checked against the original, and then given a new layer for video, sound and input (SDL3). Everything new is an option: with the **Classic** preset it is the DOS game.

> **This repository contains no game data.** You need your own copy of the game ([GOG](https://www.gog.com/game/terra_nova_strike_force_centauri) or [Steam](https://store.steampowered.com/app/368600)). Freefall reads the game's files, including the original `__FF.EXE`, from your installation and never changes them.

## Contents

- [Main features](#main-features)
- [Download and play](#download-and-play)
- [Controls](#controls)
- [Replays and filming](#replays-and-filming)
- [How the game was decompiled](#how-the-game-was-decompiled)
- [How we know it is true to the original](#how-we-know-it-is-true-to-the-original)
- [How the port works](#how-the-port-works)
- [Building](#building)
- [Running the tests yourself](#running-the-tests-yourself)
- [Repository layout](#repository-layout)
- [Documentation](#documentation)
- [Credits, purpose and licence](#credits-purpose-and-licence)

## Main features

- **Runs natively on modern Windows** from your Steam or GOG copy: the whole campaign, the movies, saved games, joysticks.
- **Three presets**, chosen at the first start and changeable at any time:
  - **Classic**: the DOS game as it was.
  - **Vanilla+**: the classic look with modern controls and comfort.
  - **Freefall**: every improvement on.
- **Picture:** widescreen with 16:9 cockpits and goggles for every suit, sharp 3D up to 6 times the original resolution, up to 144 game frames a second, longer terrain and object distances, true colour sky and fog, water reflection and ripples, sharp maps, a science-fiction infrared view, screen filters (smooth edges, CRT, scanlines).
- **Controls:** mouse look, a second controls style with its own key bindings, auto-aim, keys you can rebind, a new help screen.
- **Optional Freefall Mod Pack:** new cockpits with a helmet that moves as you turn, your suit's arms, new explosions and effects, trees, bushes and rocks. Every mod is one zip file in the `Mods` folder, and you can make your own: [docs/modding/](docs/modding/).
- **Music:** the soundtrack recorded as MP3 by Rich "Weeds" Nagel, SoundFont music (GeneralUser GS, and the game's own AWE32 bank), the Sound Blaster's FM music through an OPL3 emulator, General MIDI. Your own OGG, FLAC or MP3 packs play too.
- **Menus and tools:** an options screen in the game's own style, a Mission Selector, a built-in benchmark, movies smoothed to 30 pictures a second. [Replays and filming](#replays-and-filming) lets you play back a mission, fly the camera and save 1080p clips.
- **48 bugs of the original game fixed**, each one documented: [docs/BUGS.md](docs/BUGS.md).

Everything Freefall changes or adds, by version: [docs/CHANGES.md](docs/CHANGES.md).

## Download and play

1. In the fork's **Actions** tab, open a successful **build** run. Download the **kentavra-...-windows-x86** artifact, or [compile from source](#building).
2. Unzip it into a folder of its own that you can write to (not Program Files).
3. Double-click `tnfree.exe`. It finds a Steam or GOG installation by itself. If it finds none, it asks once for the folder of your game.

The packaged build contains the player guide, FFmpeg and its notices. The original game files and optional Freefall music and graphics packs are supplied separately. See [the player guide](dist/README.txt) for controls and settings.

Freefall keeps its own files next to `tnfree.exe`: saved games in `Saves`, settings in `tnfree.ini`, messages in `tnfree.log`. Nothing is written to AppData or to your game folder.

**Requirements:** Windows 10 or 11 (Windows 7 and 8 should work but are untested), and Terra Nova in its English v1.09 version (the GOG and Steam release).

> **Terra Nova Plus.** If [Terra Nova Plus](https://github.com/skw-1337/terra-nova-plus) has changed `__FF.EXE` (its HD mode does), Freefall uses the original that Terra Nova Plus keeps next to it. Your Terra Nova Plus setup keeps working.

The most useful command-line options (the full list is in the player guide):

| Option | Meaning |
|---|---|
| `--game DIR` | The folder with `__FF.EXE` and `DATA` |
| `--cd DIR` | The contents of the game CD, or the CD image, if Freefall does not find them by itself |
| `--preset classic\|vanilla+\|freefall` | Start with that preset |
| `--mission N` | A new campaign starts at mission N |
| `--bench` | Run the built-in benchmark |
| `--pvp` | Open the Multiplayer menu |
| `--pvp-host` or `--pvp-join IPv4` | Host or join directly. Both players can add `--pvp-port N` to change UDP port 37881. |
| `--check` | Only load and check the original data, then exit |

Please attach `tnfree.log` when you report a problem.

## LAN multiplayer

Open **Multiplayer** on each PC. Use the same build on a trusted LAN. Click **Pilot name** or press **F2**, type up to 11 letters, digits, hyphens or underscores, then press **Enter**. A blank name uses your slot number. Names appear on the ready screen and in the cockpit when you identify another pilot.

Choose a mode and map, set the equipment rules, then click **Host**. Other pilots enter the host’s IPv4 address and click **Join**.

| Host key | Mode | Win condition |
|---|---|---|
| 1 | Duel | One knockout |
| 2 | Free-for-all | Five kills |
| 3 | Team deathmatch | Ten kills for Blue or Gold |
| 4 | Co-op | Complete the selected mission together |
| 5 | Hegemony vs Centauri | First faction to ten kills |

**Map set** switches competitive modes between 15 skirmish maps and terrain from 39 campaign entries. Use the arrows to pick a map. Competitive matches have human pilots only. Co-op loads the campaign mission with its objectives and enemies.

**Restrictions** lets the host ban weapons, suits and auxiliary systems. With **Player choice**, each pilot uses **Mission Outfitting** and presses **Ready**. For identical equipment, switch to **Fixed kit** and choose **Edit kit** before hosting. The host validates the loadouts. Duels begin when both pilots are ready. In other modes the host selects **Start Match** once everyone is ready.

In **Hegemony vs Centauri**, click **Side** or press **S** to pick the host's faction. Pilots alternate sides. Centauri pilots choose Scout, Standard or Heavy. Hegemony pilots choose Stinger, Assault, Juggernaut or Clone Warrior Mk I, II or III. The host can edit a fixed kit for each faction. Both factions must have a pilot and a usable kit.

Regular **Team deathmatch** lets both teams pick any armor. In either team mode, press **K** with Hegemony armor to switch between campaign weapons and custom weapons. Hegemony starts with campaign weapons in the faction mode when the host permits them. Banning a weapon family blocks any preset that uses it.

**Two human pilots** can cover every co-op specialist assignment. The mission assigns roles to the first one or two pilots and shows them in Mission Outfitting. Move within 48 m of the relevant objective, press **U** and stay in range for three seconds. The host checks the action. On mission 5, one pilot reboots the disabled suit and the other repairs it. There are no AI squadmates. See the [player guide](dist/README.txt) for the other assignments.

**DiegoCar** starts banned. The host can allow it under **Restrictions**. Enable it in **Gameplay** before entering the room. Press **F8** to spawn your own car. Walk up and press **F** to drive it or to ride with another driver. Press **F** again to cancel boarding or get out. **G** switches views.

Each driver can carry three passengers. The host assigns seats as requests arrive. In team modes you can ride only with teammates. Passengers aim and fire their own weapons. When the driver leaves or disconnects, everyone gets out. Multiplayer replays retain the seat assignments.

Driving into an opponent on foot at over 3 m/s can knock them back and deal damage based on closing speed. The driver gets credit for a kill. Ramming leaves teammates, co-op partners and seated pilots unharmed.

**Enter** as host starts a rematch from the results. **Esc** leaves the match and returns to the main menu. The host leaving ends the session.

With **Replays → Auto-save** enabled, each pilot records a separate file for each round. Open **Replays** after leaving the room. **1** plays your recorded cockpit. **2–5** use the recorded world for clean, chase, orbit and free cameras. Multiplayer files use TNFRPLC and include digital effects and speech. They can take more space than mission input recordings. Press **R** in the main menu replay library to toggle auto-save for this session.

Up to 16 players can connect, including the host. Each client handles damage to its own pilot. Use a trusted, low-latency LAN. Co-op is experimental. Mission actors use the same limited pool of suits, and scripted reinforcements can differ between machines. See the [player guide](dist/README.txt) for commands and mode details.

## Controls

These keys help you get started. The mission shows a short reminder until you open the help screen for the first time.

| Key | What it does |
|---|---|
| **H** | The help screen, in a mission: your own cockpit with each part named, and every control with the key you set for it |
| **O** | The Freefall options screen, in the menus and in missions (Alt+O is the game's own options screen) |
| **Esc** | Also opens the Freefall options in a mission, when the game has no other use for it |
| **X** | Switch between direct suit steering and independent head movement in Advanced controls |
| **F** | Align the suit with your aim when using independent head movement |

There are two controls styles, chosen on the options screen (Gameplay, **Controls style**). Each keeps its own key bindings, and every key can be changed on the **Key bindings** page.

**Classic** is the original game's keyboard and mouse: the mouse moves the aiming reticle over the view, and the keys turn the body and the head. The game's manual and its own help screen describe it.

**Advanced** (Vanilla+ and Freefall) starts every mission with **Plus mouselook**. The mouse turns the suit directly, so W follows your aim. Press **X** for independent head movement and press it again to return to Plus mouselook. Switching modes keeps the sight on target. Left and right click fire and target at the centred reticle.

Hold **Left Shift** with a movement key to run. The suit's speed factor increases by 45% while held, with the usual damage and diagonal limits. Hold **Right Shift** for the original short bounds. Run and Plus mouselook each have their own binding in the Advanced controls. Existing custom Gimbal bindings carry over to Plus mouselook.

| Key | What it does |
|---|---|
| Mouse | Look around |
| W / S | Forward / back |
| Z | Forward at half speed |
| A / D | Strafe left / right |
| Q / E | Turn left / right |
| F | Align the suit with your head in independent look |
| X | Toggle Plus mouselook |
| Middle button | Free the pointer for the HUD / capture it again |
| Mouse 4 (hold) | Free the pointer while held |
| Left Shift (hold) | Run |
| Right Shift (hold) | Short bound |
| Mouse wheel | Zoom in / out |

The full-screen map (M) releases the pointer. Scroll to zoom and drag with the right button to pan. Closing the map restores the selected look mode.

The run factor, direct steering and pitch limits follow skw-1337's Terra Nova Plus 1.2.6. At 100% sensitivity, Plus mouselook uses 12 heading units horizontally and 8 pitch units vertically per mouse count. Your sensitivity and invert settings still apply. New replays store both actions with the mission inputs. Older replays retain their original turning behaviour.

**The help screen (H).** With the Classic preset it is the game's own help screen. With any other settings it is Freefall's: your cockpit or goggles as they were when you pressed H, each part named with its key, and the controls of your controls style in five lists. The keys shown are the ones you set. Press H again for the game's own help screen; any other key or a click goes back to the mission.

## Replays and filming

Press **O** during a mission to find **Photo Mode**, **Live Freecam** and **Replays** across the top of the settings screen. These buttons also work while driving. Press **Esc** to leave the camera or library.

Missions record automatically and save to the **Replays** library when they end. Press **R** in the main menu's replay library to switch automatic recording off or on for this session. During a mission, **Alt+R** opens the library and pauses the action. Press **R** there to stop and save early or start recording from that point. Select a recording and press **Enter** to watch.

Press **F2** in the library, replay or photo mode to open **Key bindings**. Stop video capture first. You can also use **O → Key bindings → Replay / Photo** in a mission. **Tab** switches between gameplay and camera controls. Click a slot or select it with the arrows and press **Enter**, then press a key or mouse button 3, 4 or 5. **Esc** cancels and **Backspace** clears the slot. Assigning a key already in use swaps the two bindings. Changes save immediately. **Default keys** resets just the selected tab and control style.

During a mission, **Alt+F** opens live freecam. The battle continues and your pilot can still take damage. **Alt+P** freezes the action for photo mode. Switch between these modes with the same shortcuts, or press **Esc** to return to the controls.

By default, move the mouse to look, use **WASD** to fly, **Space / Ctrl** to rise or descend, **Shift** for a boost and the wheel to set speed. **Q / E** rolls the camera and **Z / C** narrows or widens the field of view. **R** resets to the pilot's eye. **Enter** saves a clean PNG. **V** films a camera move.

### DiegoCar

Watch the same run [from the roadside](docs/images/diegocar-roadside.gif) or [from above](docs/images/diegocar-overlook.gif).

**O → Gameplay → DiegoCar** controls whether you can spawn a car. It starts on. Switching it off hides the spawn button, lets everyone out and removes the car when play resumes. **Car tree collision** starts off and affects only the car. Both settings are saved.

During a mission press **O** and choose **Spawn DiegoCar** at the lower left. On foot the car appears nine metres ahead. Walk up and press **F** to enter. In midair you start in the driver’s seat with your current velocity. Press **F** to get out beside the car. On the ground, everyone steps clear without inheriting the car’s speed. In flight, everyone keeps the car’s momentum. The empty car keeps moving and brakes as it lands.

While driving, open the squad menu with **F4** for everyone or **F1–F3** for one squadmate. Choose **F6 Board car**. Up to three squadmates can board within 20 metres. The readout shows how many have boarded out of those ordered in. Use **F6 Disembark** in the same menu to let them out, or leave with **F** and all passengers follow.

| Driving key | Action |
| --- | --- |
| W / S | Accelerate / brake, then reverse |
| A / D | Steer |
| Left Shift | Hold for up to two seconds of rocket boost. Release to recharge in six seconds |
| Mouse | Aim independently of the car, including out the side windows |
| Right click | Lock the target near the sight or release the lock. The helmet’s target label shows the name, range and lock status |
| Left click | Fire the selected suit weapon. Hold to keep firing as it becomes ready |
| Space | Lock the rear wheels |
| G | Switch between chase and driver views |
| F | Get out with your passengers |

Ramming a PBA knocks it back and takes off HP based on closing speed. The readout shows how much HP the last hit took. In single player, friendly units can take damage too. Boost works in midair and cuts out while braking or reversing. Drive-by shots use your suit's ammo, energy and cooldowns. The reticle stays centered in both views. The driver view looks along the firing line. The chase camera lines up with it at 40 metres, so use the driver view for close shots. Locking a target alone won’t steer shots. The normal **Auto-aim** setting controls aim assistance. Choose **Off** for manual aim.

The live map appears on the dashboard in driver view and at the bottom right in chase view. The upper display shows suit health, power, heading and the selected weapon.

The car has four independent spring dampers and eight-sided wheels with smooth tire contacts. The animated wrap uses the four frames in `port/res/diegocar`. Buildings block the car even with tree collision off. Hit a wall head-on at more than 29 km/h to damage a destructible building. Only the speed into the wall counts. A direct boost hit can blow it up and clear a path. Sloped roofs and domes use a flat collision surface at their highest point. Some decorative scenery still has no collision.

With mission recording on, driving controls are part of the same `.tnr` as the battle. Press **Alt+R** then **R** to stop and save early. Select the recording in **Alt+R** and press **Enter** to play it. During a drive, **1** puts you in the driver’s seat with the recorded aim and dashboard map. **2** looks forward over the hood and **3** follows the car from behind. **4** orbits and **5** flies freely. The cameras return to suit views on exit. Earlier version B replays with separate driving sections still support the recorded, chase, orbit and free cameras.

Replays start with a clean widescreen view. **H** shows the timeline, pointer and controls. Drag the timeline to scrub. All replay cameras work during playback and while paused.

| Key | Replay control |
|---|---|
| Space or P | Pause or resume |
| Comma / period | Step one frame backward / forward |
| Left / right, Home / End | Skip five seconds, jump to start / end |
| Minus / plus | Set speed from 0.25x to 4x |
| I / O, L | Set loop start / end, toggle looping |
| 1 / 2 / 3 | HD cockpit, HD pilot view without HUD, HD chase. Wheel or Q / E to zoom, drag or WASD to pan |
| 6 / 7 | Classic clean / chase resolution. Older recordings use their saved pictures |
| 4 | Orbit. Mouse to rotate, wheel to change distance, Tab to follow another unit |
| 5 | Free flight. Photo controls with X / Ctrl for height. Space stays bound to pause |
| F / R | Cycle cameras / reset the current camera |
| Enter | Save a PNG without the controls |
| H / V | Hide controls / start or stop recording a video |
| Esc | Back to the library, then back to the game |

With controls visible, drag to look. Esc twice returns to the live mission you paused when opening the library. Replays cannot be turned into playable saves.

Version 7 recordings contain Terra Nova's original **TN.REC** event stream inside the Freefall `.tnr` file. The game keeps the mission's input history in memory so **Record from here** can reproduce what happened before the first visible frame. The file includes that earlier input history. Playback and export start at the selected point. The original DOS `+REC` and `+PLAY` commands still use separate `.rec` files.

Press **Play** to load the timeline and audio. A separate viewer runs the mission once using the recorded timing, random streams, squad, scenario settings and controls. It checks the original physics checksums and logs the result in `tnfree-viewer.log`. **Esc** cancels preparation. Once ready, the viewer can jump in either direction without rerunning the mission. Large recordings use a temporary cache when they exceed the in-memory budget. The end of a replay stays paused.

Cameras **1 to 5** render the world at 1920 x 1080 on input replays. Camera **1** overlays the original indexed helmet art, instruments and reticle. The Windows viewer uses Freefall's GPU terrain, object, weather and effect passes where available, with a software fallback. The classic cameras stay available on **6** and **7**. These choices leave the live game's controls and display preferences intact.

The replay stores one library thumbnail and lossless corrections for camera position, poses, shots and effects. Versions 7 through 9 compress the input history and each indexed frame with Zstandard. These versions store no audio samples. The viewer draws physical rounds using the same artwork as the live game. Beam weapons keep their beam and particle effects without an extra grenade sprite. During preparation the viewer also computes missing strides for distant suits with the game's biped animation code, after all physics checks have finished. Use the same game data and mods for playback. Different assets, display filters and visibility can affect the result.

The tactical map keeps recording the pilot's position and suit animation. When opening older version 5 or 6 recordings, the viewer also rebuilds map frames from mission inputs so the suit can keep moving. It leaves the original file untouched.

Versions 2 through 6 still play. Versions 5 and 6 get HD cockpit playback and the timeline cache. Version 4 uses saved views, poses and effects. Version 3 supports free flight and orbit with limited effects. Version 2 has only the original views and no audio.

Live freecam and external cameras in version 7 through 9 replays place the listener at the camera. Turning and flying changes the direction and volume of positional sounds. Radio and music stay in stereo. During preparation the engine caches the sounds for playback, seeking and video export. Closing the replay releases the cache. Versions 3 through 6 use their original fixed audio mix.

Choose your music setting before opening a version 7, 8 or 9 replay. Sound depends on the local game data, music packs and synthesizer. Select **OPL3** for Terra Nova's FM arrangements and `SOUND/FF.OPL` instruments. Recording leaves the live controls, graphics and music settings in place.

OPL3 follows the Steam release's Sound Blaster Pro 2 driver channel order, including its unusual hard panning. The emulator runs at 49,716 Hz with buffered register writes, 1.5x gain and a 20 Hz high-pass filter. Freefall mixes at 44.1 kHz and uses its own peak limiter. The bundled DOSBox Staging setup mixes at 48 kHz and compresses the master output, so a busy scene can sound slightly different.

System MIDI plays on the selected Windows device in missions. The replay viewer uses FluidSynth with Windows' `gm.dls` bank and falls back to OPL3 if unavailable. It can sound different from an external device. Paused playback, scrubbing and frozen photo mode are silent. Direct video capture in live freecam also produces a silent clip. To include camera audio, film from the saved replay.

Files go in `Saves/Replays` or the `Replays` folder under `--user`. Each `.tnr` stops and saves at roughly 1 GiB or 216,000 frames. **V** starts and stops 1080p MP4 capture with H.264 video and 44.1 kHz stereo AAC. The Windows package includes [FFmpeg 9.1 Essentials](https://github.com/GyanD/codexffmpeg/releases/tag/9.1) for 64-bit Windows. Keep the `FFmpeg` folder next to `tnfree.exe`. If the bundled executable is missing, Freefall looks for `ffmpeg` on the search path. If FFmpeg cannot start, capture falls back to Motion JPEG AVI with stereo PCM, limited to about 1.89 GB or 108,000 frames. Clips run at 30 fps for the classic 25 FPS setting and 60 fps for all higher settings. Export steps through every output frame, so the preview can run slower than real time.

While the library or photo mode is open, Freefall tests H.264 encoding with three synthetic frames. It tries the display GPU first, then other available encoders. It supports NVIDIA NVENC, AMD AMF, Intel Quick Sync and, on Windows, hardware encoding through Media Foundation. It uses libx264 if no hardware encoder passes or if recording starts before a test succeeds. Each clip keeps one encoder for its entire duration. GPU capture queues up to three frames with their audio for a background thread.

To prefer a particular encoder on a multi-GPU system, set `FREEFALL_VIDEO_ENCODER` to `nvenc`, `amf`, `qsv` or `mf` before launching the game. Leave it unset for automatic selection. `x264` forces software encoding. The choice affects MP4 capture only and leaves game rendering and `.tnr` files unchanged.

For troubleshooting, set `FREEFALL_SOFTWARE_ENCODE=1` to use libx264 or `FREEFALL_SYNC_CAPTURE=1` to read each image back on the display thread. Check `tnfree.log` for the encoder and capture mode in use.

## How the game was decompiled

This part is for people who want to study the game or do something similar with another one.

**The target.** `__FF.EXE`, English v1.09: a 32-bit DOS program in the LE format, compiled with Watcom C. No source code of Terra Nova is public.

**What was decompiled.**

| | Functions |
|---|---|
| Written as C and verified | 4,138 |
| Left as they were (third-party code, replaced by the port) | 209 |

The third-party code is the Watcom C runtime, the Miles Sound System, the Smacker movie player, the UniVBE video driver, the head-mounted display drivers and the Spaceball driver. The port replaces these with its own code, so in Freefall no routine of the original program runs.

**The order of work.** The engine libraries came first, then the game on top of them:

1. Fixed-point math, the resource file system and LZW compression.
2. The 2D graphics library (canvases, blits, texture mappers, fonts).
3. The 3D library and the EDMS physics.
4. Looking Glass support code and Terra Nova's own UI code.
5. The game itself in ten parts: foundation, objects and weapons, units, AI, terrain and the 3D view, object drawing and effects, the HUD, missions and campaign, the menus.

Terra Nova shares its engine libraries with System Shock, whose source Nightdive Studios released under the GPL. That source was a guide to the names and structure of about a quarter of the code. The rest had only the machine code, the game's own error messages and the manuals.

**How to read the result.** Each file in `src/` opens with the address range it comes from in `__FF.EXE`. A function that the original names in an error string keeps that name. The others are named `<file>_<address>` until someone understands them well enough to give them a better name. `symbols/` lists every function and data address of the original. `docs/decompilation/` holds code maps of the whole program and a report for each part.

**The rule that made it checkable.** The C keeps the original's memory layout: every global variable sits at its original address, and structures have their original shapes. That is what lets one C function be swapped in for one original function while everything else stays as it was.

## How we know it is true to the original

"It looks right" was never accepted as proof. There are four layers of checking, each one catching what the layer before it can miss.

### 1. Every function, side by side in an emulator

The original program runs in a CPU emulator (Unicorn). Our C is compiled with GCC and loaded into the same emulated memory, next to the original.

For each test case a function is called twice from exactly the same state: once at its original address and once as our C. Afterwards the two results are compared:

- the return value;
- all memory the function can touch (the data segment, the heap, every heap block, low memory);
- file positions and the contents of every file written.

Watcom passes arguments in registers in its own way, so small generated bridges ("thunks") translate between the original's calling convention and GCC's. They are generated from `symbols/`.

There are 58 test suites, one or more for each part. Together they take about 26 hours of processor time. All pass with 0 differences.

### 2. Checking that the tests can fail

A comparison that never fails proves nothing. Deliberate one-line bugs were put into the C to see whether the tests notice:

- A bug in the resource system's `ResLock` was caught 12 times.
- A sine function made wrong by one bit changed the game's state in the first frame.
- A distance function made wrong by one did **not** change the game's state in 60 frames, because the game only uses it in comparisons. This showed that whole-game runs can miss small errors, so a function's own results are also compared call by call.

### 3. The whole game, frame by frame, with the C swapped in

The original game boots in the emulator and plays a mission from scripted input. Then the same run is repeated with the decompiled functions redirected to our C (3,932 of them in one build). After every frame the complete game state of both runs is compared.

Missions 1, 2, 10 and 25 run identically, frame by frame. The harness also checks that two runs of the original are identical to each other, and that a game saved in mid-run and loaded into a fresh emulator continues identically.

### 4. The finished port against the DOS original

The first three layers check the C inside the emulator. The last one checks the real program that players run.

Freefall has a **lockstep mode** in which it sees exactly the input and timing that the emulated original sees. `verify/port_compare.py` runs both from the title screen, the way a player goes: New Game, the base, the briefing, outfitting, then about 300 frames of walking, turning, jumping and firing. At every frame it compares:

- the screen, every pixel, and the palette;
- the game's whole data area (about 1.1 MB), with pointers compared by what they point to;
- every heap block, every 50 frames.

| Mission | Frames compared | Result |
|---|---|---|
| 1 | 627 | every frame matches |
| 2 | 614 | every frame matches |
| 10 | 574 | every frame matches |
| 25 | 596 | every frame matches |

This step found real differences that the function tests could not see, and they were fixed. The most interesting one: the original divides with the CPU's `idiv` instruction and relies on the divide-error handler to give a saturated result on overflow. Plain C division never faults, so terrain went wrong 120 frames into mission 1. The port now divides the same way the original does. The full list: [docs/decompilation/frame-comparison.md](docs/decompilation/frame-comparison.md).

### Keeping it true while adding features

- **The verification build must not change.** `verify/build.sh` builds the C into a copy of the original program's layout. Its hash has to stay the same after every change to the port. Code that only the port needs sits under `#ifndef TN_WATCOM_ABI`, outside that build.
- **Every improvement is an option, off in Classic.** The Classic preset is the game that passed the comparison above.
- **Options that only change the picture are proven not to change the game.** `verify/state_compare.py` runs the same mission with the same input twice, with an option off and on, and compares the game state of both runs. Sharp 3D, widescreen and the screen filters are checked this way.
- **Bug fixes are deliberate and listed.** Where Freefall behaves differently from the DOS game on purpose, the bug has a number, a description and a reason in [docs/BUGS.md](docs/BUGS.md) (G numbers for the original game's bugs, P numbers for bugs in the port).

### Quirks of the original that were kept

The 1996 program has oddities that the C repeats on purpose, because removing them would change the game. For example, one routine reads past the end of an array and uses whatever lies after it, and another reads a stack slot that was never written. Each file in `src/` lists its own under "Quirks kept", and the comparison's allowances for them are explained in the frame comparison report.

### What is not covered

To be exact about the limits:

- The frame-by-frame comparison covers four missions for about 600 frames each, not all 39 missions from start to end.
- The third-party code (sound, movies, video driver) was replaced, not decompiled. The port's versions were written to behave the same towards the game, and the game's own state matches, but their inner workings differ.
- A few routines that only talk to DOS hardware cannot run in the emulator and were checked by reading.

## How the port works

- `src/` and `include/` hold the decompiled C. The same files build two ways: as the port (CMake) and as the verification build (`verify/build.sh`).
- The game's tables are not in this repository. At start-up the port copies them out of **your** `__FF.EXE` and fixes up the pointers in them (`port/core/image.c`).
- DOS and the third-party pieces are replaced by the port's own code on top of SDL3: video, keyboard, mouse, joystick, timer, a Miles-compatible sound mixer, FM and MIDI music, a Smacker movie decoder written for this project.
- The game still draws its 256-colour picture exactly as before. The improvements (sharp 3D, widescreen, true colour, mods) are drawn by the port beside or over that, without changing what the game computes.

More detail: [docs/PORTING.md](docs/PORTING.md).

## Building

You need CMake, Python 3 and a 32-bit GNU-compatible C compiler (MinGW-w64 GCC or Clang). Microsoft's Visual C++ compiler can't build this code yet, because it uses GNU C extensions.

CMake downloads Zstandard 1.5.7 for the replay codec and links it statically. To use an existing source tree, configure with `-DFETCHCONTENT_SOURCE_DIR_ZSTD=/path/to/zstd-1.5.7`.

**On Windows with MSYS2** (free, [msys2.org](https://www.msys2.org)): open the **MSYS2 MINGW32** shell and run:

```sh
pacman -S --needed mingw-w64-i686-gcc mingw-w64-i686-cmake mingw-w64-i686-ninja mingw-w64-i686-python git
# Run the following commands from the Kentavra source directory.
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

**Cross-compiling on Linux** (Debian or Ubuntu: `apt install gcc-mingw-w64-i686 cmake ninja-build python3`):

```sh
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64-i686.cmake
cmake --build build
```

**32-bit Linux build** (a testing aid; needs `gcc-multilib`): use `-DCMAKE_TOOLCHAIN_FILE=cmake/linux-i386.cmake`.

The result is `build/tnfree.exe`, a single file with no extra DLLs. On Windows the build also makes `tnfree-rife.dll` for the optional video smoothing; `-DFREEFALL_RIFE=OFF` leaves it out.

Windows builds also prepare `build/FFmpeg` for MP4 capture. `tools/bundle_ffmpeg.py` verifies the pinned archive against its SHA-256 checksum and caches it in `build/ffmpeg-cache`. Use `-DFREEFALL_BUNDLE_FFMPEG=OFF` in a clean build to skip that download.

To assemble a Windows release from the source root, run `sh tools/package.sh build/tnfree.exe build/package` in a POSIX shell. The script replaces the output directory. Zip its contents to distribute the build. The GitHub workflow also includes GeneralUser GS. Optional Freefall graphics and music packs are separate from this fork.

## Running the tests yourself

For the replay tests, configure with `-DFREEFALL_REPLAY_TESTS=ON`, rebuild, then run `ctest --test-dir build -R "^replay-" --output-on-failure` on the target system. These tests check file round trips, damaged recordings, control bindings and encoder selection. They run without game assets or a GPU. To check a hardware encoder, record an MP4 on a machine with that GPU and look for `Video encoder` in `tnfree.log`.

### Original game verification

Requirements: Linux, `gcc-multilib`, Python 3 with `unicorn==2.1.4` and `capstone`, and your own copy of the game.

1. Point the scripts at your game: `export TN_GAME_ROOT="/path/to/Terra Nova"`. That folder holds `01_Game/TNOVA` (the game) and, for some frame tests, `01_Game/CD_MAPS` (the maps from the CD image).
2. Make the program image from **your** `__FF.EXE` (the script checks that it is the English v1.09 file):
   ```sh
   python3 tools/mkimage.py "$TN_GAME_ROOT/01_Game/TNOVA/__FF.EXE" build-img
   ```
3. Build and test:
   ```sh
   sh verify/build.sh
   cd verify
   python3 test_fix.py       # one library, about a minute
   python3 test_frame.py     # the whole game: mission 1 frame by frame
   ```

Every test exits with 0 when everything matches. The tests work on copies of the game files in a scratch folder, so your installation is never written to. The list of suites and how long they take: [docs/decompilation/progress.md](docs/decompilation/progress.md). Comparing the port itself with the original: [docs/PORTING.md](docs/PORTING.md).

Files made from your copy of the game (the program image, emulator snapshots, build output) must never be committed. `.gitignore` keeps them out.

## Repository layout

| Path | Contents |
|---|---|
| [`src/`](src/), `include/` | The decompiled C: the engine libraries (`fix`, `res`, `2d`, `3d`, `edms`, `lg` and others) and the game (`src/game/`, by subsystem) |
| [`port/`](port/) | The port: `core` (start-up, loader, files, platform), `original` (C for routines the decompilation kept as machine code), `video`, `audio`, `ui`, `mods`, `test` |
| [`symbols/`](symbols/) | Every function and data address of the original: name, kind, decompiled or original |
| [`verify/`](verify/) | The emulator test harness (Python and Unicorn) and the test suites |
| [`tools/`](tools/) | Build helpers: the generator for the port's data layout, the image tool, packaging |
| [`docs/`](docs/) | Documentation (below) |
| `dist/` | What goes into the release zip beside the program: the player guide, release notes, third-party licences |
| `third_party/`, `rife/`, `cmake/` | Bundled open-source components, the video smoothing module, toolchain files |

Each main folder has its own short README.

## Documentation

| Read this | For |
|---|---|
| [docs/HISTORY.md](docs/HISTORY.md) | How the project was made, step by step |
| [docs/CHANGES.md](docs/CHANGES.md) | Everything Freefall changes or adds, by version |
| [docs/BUGS.md](docs/BUGS.md) | Every bug fixed, in the original game and in the port |
| [docs/PORTING.md](docs/PORTING.md) | How the port works inside |
| [docs/modding/](docs/modding/) | Guides for mod makers: cockpit, effect, object and music packs |
| [docs/decompilation/](docs/decompilation/) | The decompilation's records: code maps, function lists, a report for each part, the frame comparison |

## Credits, purpose and licence

**Terra Nova: Freefall** was created by Nikolay "Cyberion" Ivliev. The decompilation and the port were written by Claude (Anthropic's AI model) under his direction, and tested by him in the game.

**[skw-1337](https://github.com/skw-1337)** created [Terra Nova Plus](https://github.com/skw-1337/terra-nova-plus). Kentavra's running speed, direct mouse steering and pitch limits follow Terra Nova Plus 1.2.6.

Rich "Weeds" Nagel synthesized the optional Freefall MP3 pack. The SoundFont is GeneralUser GS by S. Christian Collins. All bundled components and their licences: [dist/THIRD-PARTY.txt](dist/THIRD-PARTY.txt).

**Purpose.** Preservation, running the game on modern systems, study and modding. The project is non-commercial. Please buy the game: [GOG](https://www.gog.com/game/terra_nova_strike_force_centauri) · [Steam](https://store.steampowered.com/app/368600).

**Sources.** The C was written by studying the machine code of a legally owned copy of the game, together with public material: the manuals, earlier community projects, and the System Shock source released by Nightdive Studios under the GPL. No leaked or unreleased source code was used.

**Licence.** This project's own files are licensed under the **GNU General Public License v3.0**: see [LICENSE](LICENSE). `tools/le_image.py` comes from TN_SFC_improved (MIT licence). `third_party/nuked-opl3` is Nuked OPL3 by Nuke.YKT (LGPL-2.1 or later). `third_party/stb_vorbis`, `third_party/stb` (Sean Barrett) and `third_party/dr_libs/dr_mp3.h` (David Reid) are public domain or MIT. The FM music driver in `port/audio/fmsynth.c` follows ScummVM's Miles AdLib driver (GPL-3.0 or later). Terra Nova and its data belong to their rights holders.
