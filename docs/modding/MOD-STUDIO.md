# Kentavra Mod Studio

## Manage mods

Choose **Mods** at the upper right of the main menu or press **Alt+M**. Use the mouse or arrow keys to select a folder or ZIP. Press **F5** to rescan after adding files.

- **1** shows or hides a suit in Mission Outfitting. The preference lives in `hidden-suits.txt` in the save folder. Hidden suits remain available to replays.
- **2** applies a visual set or turns it off. The individual cockpit, arms, effects and object packs can still be mixed in Options.
- **3** selects one loose Resources folder for the next launch, or disables it. This uses the same `Mods/active.txt` as Studio. An explicit `--mod` on a launcher takes precedence.

Studio creates `Mods/<folder>/mod.json` on export. Use **File → Mod details** to edit it. A ZIP can include it beside PBA or the visual folders. The folder or ZIP stem remains the identifier used by replays. Legacy mods still work with `mod.txt` or just the folder name. Use a UTF-8 object up to 16 KB with string values. The in-game font displays printable ASCII. Keep the description to 135 characters.

```json
{
  "name": "CrabTank Low",
  "version": "1.0.0",
  "author": "",
  "description": "Low-resolution four-legged suit with pilot-selected weapons."
}
```

**Replay compatibility.** The library checks recorded suits against local profiles and warns before playback if content is missing. New recordings using resource or visual packs include those folder names in the TNFRPLA format. Use an updated player to open them. Earlier recordings only identify custom suits if they have a V8 or V9 loadout. The checks use names and content types, without verifying identical versions or every individual asset. **Play anyway** keeps the current installation unchanged.

## Make a first edit

1. Close the game. Open **ModStudio.exe** beside the Kentavra build that supports `--mod`. In a source checkout, run `tools\modstudio\Build.cmd` to create `build\ModStudio.exe`. In a Windows package, run `Build-Mod-Studio.cmd`. The editor uses the 64-bit Windows .NET Framework 4 compiler.
2. Click **Connect game**. Select the installed **TNOVA** directory containing `DATA\RESGAME.RES`. Set the output to a separate folder such as `C:\Kentavra\Mods\Workshop`. Use 1–63 letters from A–Z, digits, spaces, underscores or hyphens, with no leading or trailing space. The name `off` is reserved. Avoid junctions and symlinks.
3. Pick **DATA\RESSIM.RES**, filter for **923**, pick a weapon and open **Edit fields**. Make a small change, then click **Export to mod**. A star marks an archive already present in the mod. A dot marks a resource with staged edits.
4. Click **Activate mod** and start Kentavra. This saves one resource selection in `Mods\active.txt`. **Disable mod** returns to the files already on disk, including any changes made by older editors. If you use `--user`, choose the Mods directory inside that user directory.

For a single launch, use `tnfree.exe --mod Workshop` or `tnfree.exe --mod off`. Use `tnfree.exe --game "D:\Games\TNOVA" --check --mod Workshop` to check discovery. This checks the directory and loads a PBA profile if present. It cannot verify every value or reference inside a modified archive.

Use **File**, **Edit** and **Tools** for the main commands. Ctrl+O opens an archive, Ctrl+F finds a resource, Ctrl+S exports to the connected mod and Ctrl+Shift+S saves a new copy. Ctrl+Z and Ctrl+Y undo and redo staged archive edits. A new archive or export starts a new history. **Edit → Show staged changes only** filters the list. Double-click a resource for the first available edit action.

**Edit pixels** opens a zoomable canvas with pencil, fill, color picker, eraser on transparent art, flips and undo. Right-click to sample a color. Apply returns the picture to its parent editor. **Suit art** shows a native game template when the selected direction has no frame 1. Edit it and save to create the first PNG in your mod. **Save as new** in Weapons or Projectiles uses an empty slot. Copied weapons still share their linked projectile until you assign a different one.

## Add content

Connect to a mod before using these tools. **Activate mod** selects its resources for the next run. Each mod has its own profiles, tracks and menu settings.

| Goal | Where to start | What happens in Kentavra |
| --- | --- | --- |
| Create a new resource | **+ Add** in the archive browser | Duplicate a whole resource, import a binary, create a text table, or append a copy of a compound item. Edit the new entry and choose **Export to mod**. |
| Add a pilot | **Pilot Studio** → pick a template → edit → **+ Add pilot** | Open a changeable squad position in Mission Outfitting. The new list also includes **Campaign pilots** for the original picker. |
| Add a weapon | **Weapons** → select an empty row → **Save to mod** | Select its name in Mission Outfitting. Use **Animation** for hold and recoil. |
| Create a projectile | **Projectiles** → choose a free slot → **Save to mod** | Pick it under **Linked projectile** in Weapons. Several weapons can share a projectile. |
| Add animated art | **Suit art** → choose a part, side and angle → **Add PNG frames** | Select the suit in Mission Outfitting. Its external art takes priority over the native sprites in sharp view. |
| Add music | **Music tracks** → select a cue → **+ Add alternate** | Each cue can cycle through 16 alternates and the primary version. |
| Edit the main menu | **Menus** | Preview and rename the seven original buttons. Drag or rename the five Kentavra buttons. Export labels and layout separately. |
| Prepare a multiplayer room | **Tools → Multiplayer defaults** | Set the starting mode, map, host faction, equipment policy, restrictions and DiegoCar availability. |

**Resource IDs.** New IDs use 10000–15999. The editor checks existing game and mod archives for conflicts. Compound items append at the end to preserve other indices. A new resource needs a consumer such as an asset reference. The original game's fixed tables can ignore extra records. Use the dedicated profile tools to create selectable pilots and weapons.

**Pilots.** Up to eight additional profiles live in `Resources/Pilots/01.kpl` through `08.kpl`. **Extra pilots** reopens them. Each stores its own names, biography, portraits and skill data. Mission selection uses the names, portraits and weapon skill, with a dedicated 265-line `Resources/SPEECH/KP01.RES` bank for regular voices 1–15. Reserve voices retain the campaign's shared banks. The assigned position still determines story, specialty, availability and campaign history. The active squad size stays the same. Use **Export pilot to mod** on a standard roster entry only when you want to change that entry in the mod.

## Weapon Studio and Projectile Studio

### Create a weapon with a custom projectile

1. In **Weapons**, choose **New weapon** and name it. Empty slots start with neutral settings. Starter presets are optional.
2. Choose **New projectile...**, set its name, flight mode and payload, then open **Flight and artwork...**. **Edit projectile...** opens the current link or unsaved draft. A shared projectile defaults to **Use a separate copy**. Clear that option only if you want the other weapons to change too.
3. **In flight** and **Impact** each hold up to eight 32 × 32 transparent frames. Use **Paint new...** or **Import PNGs...**. Imports are sorted by filename, fitted to the square and mapped to game colors. Use **Edit pixels...**, **Duplicate** and the ordering buttons to animate them. Flight loops while the round travels. Impact plays once over its duration. Removing every frame restores the built-in effect.
4. Choose **Apply to draft** in both dialogs, then **Save to mod** in the weapon. This writes the projectile and the weapon link together. **Projectile library...** edits saved files directly. Select **Link selected to weapon** to assign one to your draft.
5. Activate the resource mod and equip the weapon in Mission Outfitting. The matching Kentavra build reads older KPR1 files and new KPR2 files with embedded artwork and flight settings.

The preview simulates a level, unlocked shot over the weapon’s range. Standalone Projectile Studio uses 100 m. It shows flight time, forward distance and vertical drop. The mission also applies target lead, collisions, and any active lock. **Tracking** limits steering in degrees per second. **Acceleration** adds speed in m/s² up to 4,000 m/s. **Airburst fuse** counts from launch after the delay. Zero turns off each of these options. A contact or range limit ends travel early.

**Collision radius** sets the EDMS hit test in millimeters. **Blast radius** sets the area affected in meters. **Trail length** is in meters, independent of the sprite size in screen pixels. **Reduce damage over distance** uses the original ray damage curve beyond a quarter of the weapon range. **Impact sound** selects a stock sound for the player’s shots.

**Try a relay.** Pick an empty slot in **Weapons**, choose **Orbital relay**, click **Use preset**, then **Save to mod**. The **+ Create** choice writes a new projectile alongside the weapon. Activate the mod and select the relay in Mission Outfitting. Aim at the ground near a target and fire. A marker appears before the descending strike. The default delay is 1.5 seconds. The strike stays on the designated point if the target moves.

**Design a projectile.** In **Projectiles**, choose a free slot and name it. Pick a flight mode and payload independently. **Hitscan** traces to the first contact immediately after the configured delay. **Moving projectile** advances at the chosen velocity with gravity in tenths of m/s². **Orbital strike** marks the first contact, using the aim point within range on a miss. **Self pulse** starts at the shooter. Set a blast radius for area effects. The preview uses the first planet’s palette.

- **Damage** subtracts HP directly, bypassing armor. **Heal HP** restores living units up to maximum health. **Repair parts** restores armor and subsystems up to their limits. Each projectile applies its own points. Full direct hits and optional linear area falloff apply to all three payloads.
- Choose **Everyone**, **Squad only** or **Outside squad**. This controls who receives the effect. Bodies and terrain still intercept shots. Area effects use distance without testing cover. **Outside squad** includes neutral objects.
- Set tracer color, width and impact impulse. Save to mod. Editing a linked profile affects every weapon using it. **Duplicate to free slot** creates an independent draft. Unlink weapons before removing a projectile.

**Design a weapon.** Link the projectile in **Weapons**. Set 1–32 projectiles per trigger, cone half-angle in tenths of a degree, range in meters, cooldown, energy cost, physical recoil and shot sound. Zero energy cost gives unlimited use. The energy cost applies once per trigger. A single projectile travels on axis. Additional projectiles spread around it. There are 256 simultaneous simulation slots, including short impact effects. A shot waits if there is insufficient room for the entire volley.

**Held art and animation.** Import a transparent PNG. Studio fits it into 160 × 96 indexed pixels. Adjust position and width and click the sprite to place its muzzle flash. The cockpit sprite follows your **Animation** settings for idle sway, kick and recovery. The weapon slot's physical firing origin remains on the suit. The cockpit image is a first-person sprite.

1. Choose **Animation** → **Fire preview** to test the first-person motion. **Match recoil** creates a fresh two-key suit pose from the current settings.
2. For your own suit animation choose **Edit suit poses** or **Load .krg**. Key 1 is the holding pose. Each shot starts one playthrough with interpolation back to key 1. **Attach to weapon** returns to Animation. **Native pose** keeps the suit's regular animation.
3. Choose **Apply to draft** → **Save to mod**. The weapon embeds the clip. With a matching movement slot, the weapon controls the arm segments and their descendants while the slot controls the rest of the rig. Matching rigs have the same node count, parents and segment art. With a different skeleton or no active slot the weapon controls the full body. Use your existing rig to keep extra limbs.
4. Choose **Third person** to mount a sprite or mesh on any joint of the weapon rig. A native pose offers the standard joints. Import a transparent side-view PNG with the muzzle pointing right, or an OBJ with X right, Y forward and Z up. OBJ accepts up to 512 vertices and 1024 triangles. Use convex faces or triangulate first. The editor scales the longest axis and generates flat palette shading. Materials and textures are ignored.
5. Drag to rotate and scrub to examine the grip. Adjust size, offsets, grip point and angles. **Follow limb direction** adds the parent-to-joint orientation. Enable **Show in third person**, apply and save the weapon. The KWM1 attachment is embedded in the KWP2 weapon. It affects the sharp renderer only. Collision and the firing origin stay on the suit.

**Compatibility.** Each mod supports eight additional weapons in `Resources/Weapons/01.kwp` through `08.kwp` and 32 projectiles in `Resources/Projectiles/01.kpr` through `32.kpr`. New profiles use their own firing behavior. A one-slot laser token keeps the original equipment arrays valid, so some stock icons and AI selection logic still refer to that type. Use an available single slot on a custom suit or select a weapon slot on a stock suit. **Suit default** or **Stock weapons** restores the original selection. **Legacy variants** edits earlier KWP1 profiles using their original template restrictions. Extra pilot and weapon selections are mission-local. Recordings do not embed these profiles and can replay differently.

## Menus and sprites

**Multiplayer defaults.** Connect to the game and open **Tools → Multiplayer defaults**. Select a mode, then a skirmish map or campaign mission. Co-op shows the specialist roles for the selected mission. In competitive modes, campaign missions supply terrain only. Choose **Player choice** or **Fixed kit**. The host can edit individual fixed kits in the game.

Check the stock weapons, armor and auxiliary systems to allow. Hegemony kits apply in team modes and honor weapon family bans. The editor checks that each faction has a usable loadout in Hegemony vs Centauri. Allowing DiegoCar enables up to three passengers per driver and ramming against opponents on foot. DiegoCar is off by default.

**Save to mod** writes `Resources/Multiplayer.kmp` in the 12-byte KMP1 format. Activate the resource mod and open Multiplayer. These are editable starting values for the host. Joining players receive the room settings from the host. Explicit command-line mode, mission, direct host and join options bypass these defaults. Multiplayer uses stock kits. Custom suit and weapon profiles remain available in single-player.

**Menus.** Drag any of the five outlined buttons or select Options, Mission Selector, Replays, Mods or Multiplayer in the list to edit its caption and coordinates. **Export button layout** saves a 184-byte KMN3 file at `Resources/Menu.kmn`. Each button's click area follows its position on the 640 × 480 menu. Kentavra shortens long captions to fit the game font.

Studio and Kentavra also read three-button KMN1 and four-button KMN2 layouts. Missing buttons start in the upper right for Mods and the upper left for Multiplayer. If another button occupies that space, the new button moves down in 24-pixel steps until it fits. Studio keeps the old file until you export the layout.

**Export original labels to mod** saves the seven original text fields separately in `RESBABL2.RES` resource 1002, entries 27–33. Their frames are painted into `RESBASE.RES` resource 205 and their click areas stay fixed. **Open resource** jumps to backgrounds, original button sheets, options text and terminal labels.

**Sprites.** Export the suit to the same mod from the pose editor. Import transparent PNG files up to 1024 × 1024 in **Suit art**. Frames append in filename order, up to eight frames for each of eight views. The first frame is unnumbered, followed by `-02` through `-08`. Kentavra uses ten frames per second and an eight-megapixel budget per suit. Reopen the pose editor to preview changes. Animation and angle previews approximate the in-game projection.

## What gets saved

The studio reads mod files first and falls back to TNOVA. Each archive export writes a **whole RES file** under the selected mod. Start from your existing mod if you need to combine edits to the same archive. The runtime checks the selected resource folder on reads. Campaign saves and game settings keep their usual locations. Keep game archives and local backups private.

```text
Mods/
  active.txt
  Workshop/
    Resources/
      DATA/RESSIM.RES
      SPEECH/RESBRK02.RES
      MAPS/
      Music/track02.ogg
      Menu.kmn
      Multiplayer.kmp
    PBA/
      suit.txt
      pose.krg
ModStudio/Backups/Workshop/
```

**Back up** copies the archive as opened. **Restore** stages a compatible backup for inspection. Click **Export to mod** to apply it. The editor also backs up the previous archive automatically and checks for changes on disk. **Save copy** creates a new standalone RES with the staged edits. Open a loose file with **Open .RES**. Existing output files are protected when extracting individual assets or saving a copy.

## Resource guide

| Archive | IDs | Editing options |
| --- | --- | --- |
| RESTNOBJ | 800–876 | PBA parts and angle views. The normal Standard suit uses 807–812 with 813 reserved. |
| RESTNOBJ | 877–883, 1343–1362 | Rotate the wireframe, edit static points or texture links, export static OBJ geometry or replace a native model. Relative points follow their parent. Bounds, normals, collision and animated subobjects are unchanged. OBJ import is available for weapon attachments. |
| RESTNOBJ | 1160–1163, 1165–1193 | Scenery and effect frames. |
| RESPLNT0–4 | 48, 49, 50 | Terrain tiles at 64 and 16 pixels, then RGB palette entries. |
| SKY archives | 152, 153 | Sky sprites, fill color, heading and pitch. |
| RESSIM | 901–904, 910–913, 918–920 | Health, subsystems and meter fields where decoded. |
| RESSIM | 923, 924 | Direct damage, range in 6 m units, speed in 16.16 fixed point, ammo or falloff, recoil, impact and blast values. |
| RESGAME, RESPTERM, RESMISS | 364, 1451, 1463, 1719 | Names, biographies, statistics and mission pilot records. Use Pilot Studio for linked changes. |
| RESBASE, RESHELM, RESHLMHI | 211, 215, 538, 540 onward | Portraits, loadout art, HUD strips and pilot faces. |
| SPEECH/RESBRK banks | Individual lines | Play, extract WAV or replace supported VOC lines with integer PCM WAV of up to 30 seconds. |
| RESSOUND | 2205–2221 | Export or replace native XMIDI banks. For individual recordings use **Music tracks**. |

For indexed images, export the PNG first and keep the dimensions. Import maps pixels to the selected palette. Check the planet and angle before exporting. DOS text uses CP437 and must preserve format codes. Unknown items can be extracted and replaced with same-size native data. Small items also have a hex editor. Invalid native references can crash the game.

**Pilot Studio** edits one roster slot at a time. **Export pilot to mod** lists the affected archives before writing them and keeps an undo history under the mod's backup folder. **Undo last apply** checks that the affected mod files still match. Slots 16–23 share one radio bank and 24–31 share another. Existing campaign records may retain earlier stats. The separate legacy Pilot Studio executable has its own write modes.

**Music tracks** accepts your own MID, MIDI, OGG, MP3 and FLAC files. Native FLAC supports mono or stereo at 4–192 kHz. Studio preserves the uploaded file, and Kentavra decodes it during playback. **Preview** uses the Windows MIDI device or installed Windows media codecs. Codec support varies by PC. Use **Set primary** to set a default for a cue and **+ Add alternate** to keep the original in rotation. For example `Resources/Music/track02-01.mid` plays on the first preparation of the main menu cue, followed by `track02.mid` or the original if no primary exists on the next preparation. Alternates advance on preparation, including preloaded cues. A looping cue repeats its current version until it is prepared again. A new process restarts the rotation.

**MIDI playback.** Use Standard MIDI File format 0 or 1 with ticks per quarter note. The engine merges tracks, follows tempo changes and dispatches channel messages at 120 Hz through the selected music driver. It ignores SysEx. Files are limited to 16 MB, 256 tracks, 262144 events and one hour. Unsupported files fall back to the next available source. **Preview** for MIDI uses the Windows MIDI device, which may sound different from the game. The game keeps its original triggers and transitions, so longer pieces can be interrupted. Keep music enabled. **Export file** copies an imported track in its original format.

## Pose a suit

**Suit setup** previews the mod’s model and movement. You can change the base, sprite model, native limb counts, speed, armor and energy. An assigned animation supplies its own attachment tree. With a matching engine, **Game walk** samples the original two-arm, two-leg motion. Extra limb pairs in Suit setup are approximations.

Connect the game and open **PBA pose editor**. **Game - Walk** starts with editable keys sampled from Kentavra. **Example** entries are hand-built presets. If Studio cannot sample the game, the status bar identifies the example fallback. The lower-right picker previews all 11 built-in sprite models and installed PBA folders. **Load suit...** opens another folder through its suit.txt, parts.ksp or a suit PNG. A parts atlas with different joints needs its companion pose.krg. Studio asks before switching rigs. Export still targets the active mod.

Choose a **Game** action in the dropdown and click **Load** for editable keys. The list includes the ten game actions, five phase cuts, saved clips and examples. **Stand pose** uses the selected model. **New walker** gives you a multi-leg starting point.

### Paint animated suit lights

In **Suit art** choose a part, direction and PNG frame, then **Paint animated lights...**. Select a palette color. Left-drag to paint and right-drag to erase. **Dim base** only changes the editing view. Add a blank frame to blink, or duplicate a frame and recolor the lights. Set the frame time from 20 to 10,000 ms and press **Play**. Each PNG can have up to eight light frames.

**Save to mod** writes a matching `.kgl` file in the mod’s `PBA` folder. Starting from a native template asks to create its PNG too. For an animated base sprite, paint each PNG that needs lights. Erased pixels show the normal shaded art. Lights use the scene palette and render at full brightness in the regular sharp view. Infrared uses the normal thermal rendering. Keep light layers within eight megapixels total per suit. Remove the light layer before resizing its PNG.

### Replay screenshots

Press **F12** during replay playback, while paused, or in Photo mode to save a 1920 × 1080 PNG without replay controls under `Replays/photo-0001.png` and the next available number. Enter and keypad Enter remain photo shortcuts. Open **F2** to rebind **Save screenshot (PNG)**. An existing replay assignment to F12 takes priority.

### Import a 3D body part

Select a visible joint in **PBA pose editor**, then click **Import 3D part...** next to **Segment art**. For a shared left/right sprite, extra pair, or later animation frame, open **Suit art**, select the part, side and frame, then click **Import 3D part...** there.

1. Open a **.blend**, **.obj**, **.fbx**, **.glb**, **.gltf**, **.ply** or **.stl** file. Keep any external textures, materials and buffers with the model. Studio uses Blender in the background. It looks in the standard Windows installation directory or uses `BLENDER_EXE`. You can also browse to blender.exe. Tested with Blender 4.4.
2. Check the meshes that make up the part and choose a resolution. For a Blender scene, save the pose you want with those meshes visible and enabled for rendering. Studio starts with the saved selection when available.
3. Click **Render 8 views**. Use **Model front** to assign the correct angle to the front sprite. Blender uses Z up. **Save to mod** writes eight transparent PNGs to the active mod’s PBA folder and backs up replaced views. The pose editor targets frame 1 and refreshes its preview.
4. Animate the part with the existing rig. Each import captures one pose. A suit using a custom `parts.ksp` atlas needs its own atlas exporter. Each sprite slot is shared by all joints that use that part and side.

### Capture game motion

Keep the matching `tnfree.exe` beside `ModStudio.exe`. The worker reads your game image and uses the selected model’s segment dimensions and suit height. It runs `BipedIdleTurn` and `BipedComputePose` at 20 ms intervals with controlled movement on flat ground, normal gravity and no weapon aiming. It does not record a mission, apply your assigned clips or start a game session.

1. Pick the sprite model at the lower right, then click **Game motion...**. Choose standing, walking, running, strafing, backpedaling, crouching or jumping. The player crouch and squad crouch use different game routines. Body size defaults to 11 and is fixed for clones.
2. **Show original game frames** displays the sampled joints with their vertical movement. Drag the slider to pause and inspect a frame. Clear the checkbox to compare the editable version. KRG uses local offsets rounded to one percent of shoulder span. The pelvis follows the player in the running game.
3. Choose a section such as **Falling** or **Hard landing**, or set the first and last frames. Increase **Key interval** to fit longer takes within the 64-key limit. The total time stays the same.
4. **Use editable keys** opens a new unsaved clip. Save a named copy in **Animations and slots** to keep existing assignments intact. To bring just one limb into your own rig, use **Copy motion...** and choose a **Game** source instead.

Scout, Standard and Heavy lights use palette entry 252. Studio reads its three blue shades from the game image and cycles them about every 250 ms, independently of key timing. In **Suit art**, use **Play / stop** on a native body template to see the effect. A PNG captures one phase. Custom PNG sequences have their own frame timing.

### Edit the pose

1. Select a joint. **Add child** attaches a new segment there. **+ Root** starts another branch at the pelvis. **Attach to** lists earlier joints to keep the tree acyclic. Choose **Anchor (hidden)** to move a branch without drawing a segment.
2. Drag a joint to pose it. Choose **Left** or **Right** to face that side. **Flip 180°** swaps sides or turns the orbit camera halfway around. For overlapping handles select the joint in Attachments first. In Orbit, drag the background to turn the view. Right-drag to pan and scroll to zoom. Coordinates are percentages of shoulder width relative to the parent. X points right, Y forward and Z up.
3. Use **New animation...** for a two-key clip. Pose the second key and press **Space** to preview. **Duplicate key** extends the clip. Scrub between keys and use **Insert key** to preserve timing. The tree and artwork apply to every key. Each key holds its own offsets and duration. A rig supports 63 nodes and 64 keys of 20–10000 ms each.
4. **Save rig** keeps an editable KRG file. **Export suit to mod** writes `PBA\pose.krg` and creates or updates the model in `PBA\suit.txt`. Select the suit in **Mission Outfitting** and use the sharp view. Resource activation is separate from suit selection.

### Build and pose limbs

* Turn on **Live L → R** beside **Auto key** to mirror edits as you make them. Drag a left joint, rotate a branch, use two-bone IK or type an offset. The paired right joints update on the same key. Changes on the right stay independent. Ctrl+Z undoes both sides of a drag together.
* **Mirror... → Left to right · All keys** copies the left arm and leg animation onto the existing right joints. It reverses the local X offset and keeps Y, Z and key durations. **Right to left** copies in the other direction. Press **Ctrl+Z** once to undo the whole operation.
* For a single arm, select **Left shoulder** and choose **Mirror... → Selected branch to opposite side · All keys**. For alternating steps, choose **Half-cycle offset**. For a single pose, choose **Current key**.
* Mirror pairs joints by name, including **Left wrist** and **Right wrist**, **Front L knee** and **Front R knee**, and suffixes such as **.L** and **.R**. Unpaired joints stay unchanged. Use **Copy motion...** to pick joints manually on custom rigs.
* To create an extra limb, select its top joint and choose **Branch... → Duplicate branch** or **Create mirrored branch**. The copy includes children and their animation across all keys. A plain copy starts on top of its source. Move the new root to separate it.
* **Attach to** preserves each key’s world position when you change parents. **Remove whole branch** removes the selected joint and its children from every key.
* In Front, Side or Top, Ctrl-drag a joint to rotate its branch around its parent. **Two-bone IK** bends a linked pair when you drag a wrist or ankle. Hold Shift to reverse the bend. Switch views if the limb points directly at the camera.
* Right-drag to pan and double-click the viewport to fit the rig again. Maximize the window for a larger viewport and timeline. **Motion path** traces the selected joint through the loop.

### Make your own animation

1. Start from a stand, a loaded rig, or pause a preview on the pose you want. **New animation** (Ctrl+N) keeps every joint and attachment, copies that pose into two keys, and selects key 2. Drag a joint to make it different. Check **Onion skin** for the previous key.
2. Use Space to pause or resume. Click or drag the timeline to scrub. Page Up and Page Down step between keys. Press Insert between keys to capture the interpolated pose and split that key without changing the total duration. Leave 20 ms on both sides. **Auto key** inserts that key when you drag a joint. Drag the boundary between two keys to change their timing while keeping the total duration. Shift+Space plays one cycle from the start and stops at key 1.
3. **Edit key** can copy, paste, reorder, reverse the cycle or set all durations. **Ease to next key** uses four linear steps to soften the transition and needs 80 ms. Ctrl+Z and Ctrl+Y undo and redo. The speed selector affects preview only.
4. Open **Animations and slots** (Ctrl+L), enter a name and click **Save current**. Name as many clips as you want in `PBA/Clips`. Single-click a clip or assigned state to preview it without leaving your timeline. Drag to turn the preview and scroll to zoom. **Preview timeline** returns to your current edits. Double-click a name to open it. Named clips play in the editor and need an assignment to run in a mission.
5. Choose an in-game state and **Assign current** or **Assign selected clip**. This saves a copy directly to `PBA/Animations` and creates a missing suit profile. Use **Open assigned** to edit a live slot, or **Clear slot** to move it to backups. Changes to a library copy require reassignment. Restart the game and equip the mod suit in Mission Outfitting.

### Add animations without replacing anything

In **PBA pose editor → Animations and slots** (Ctrl+L), use **Additional animations** below the two lists. Choose a group and a free number. **+ Add current** copies the timeline and sends subsequent saves to the new file. **+ Add selected clip** copies the highlighted saved clip and keeps your current timeline open. Both commands leave the primary and all existing additions alone.

* **Gesture (key binding)** gives you eight independent actions per suit. Restart Kentavra, choose **Key Bindings**, and bind the matching **PBA gesture 1** through **PBA gesture 8** for your controls style. They start unbound. Equip the suit and press the key during a mission. It plays one full-body cycle in the sharp third-person renderer, then returns to normal movement. Another gesture restarts playback. Gestures are cosmetic and their key presses are not recorded in replays.
* **Walk alternate**, **Idle alternate** and the other movement groups each take up to eight additional clips. The original plays first, then the available extras in numerical order, then the original again. Leaving and re-entering the state advances to the next clip, even for brief motions like landing. A state with no primary keeps a turn for its normal fallback or native motion, timed to the first extra. Weapon arm poses still layer over compatible movement clips.
* Select an added clip to preview it. **Open extra** edits that copy. **Remove extra** moves just that file to backups. Gaps are fine. Editing or removing a named source clip does not change its copies.

For example, a wave on action 3 lives in `PBA/Animations/gesture-03.krg`. A second walk can live in `PBA/Animations/walk-01.krg` alongside `PBA/Animations/walk.krg`. The **Assign** buttons above this section still set the primary animation.

### Trigger a clip on damage or firing

1. Create a clip, or load **Hit reaction** or **Hold and recoil** as a starting point. Use Shift+Space to preview one cycle. Include the recovery in the clip since the last key interpolates back to the first.
2. Press Ctrl+L. Under **Additional animations / Trigger**, choose **On damage**, **On fire (any weapon)**, or **On fire (slot 1)** through **On fire (slot 4)**. Choose a free number and click **+ Add current**. You can also select a saved clip and click **+ Add selected clip**.
3. Restart Kentavra and equip the mod suit. Each trigger has up to eight clips. Successive events rotate through them in number order for each squad member independently.

**On damage** plays after a hit reduces armor or HP and the suit survives. Healing and repairs do not trigger it. A damage reaction can interrupt a firing clip, and firing cannot interrupt that reaction. Subsequent hits can restart the reaction.

**On fire** plays on a successful shot with a built-in or custom weapon. A slot-specific group takes precedence over the general group. The slot refers to the equipped position on the suit. The number beside the trigger is the clip number within that group. For instance, `PBA/Animations/fire2-03.krg` is variant 3 for weapon slot 2. General fire clips use `fire-01.krg` and damage clips use `hurt-01.krg`.

These clips animate the entire suit in the sharp third-person view. They take priority over gestures, movement and weapon poses during playback. A new shot restarts a firing clip, so use short clips for rapid weapons. When a clip ends, normal movement and weapon poses resume. The cockpit sprite animation is separate.

### Copy movement between limbs

1. Select a joint and open **Copy motion** (Ctrl+M). Choose the current timeline, game motion, an example, a saved clip, an assigned state, or browse for a KRG file.
2. Choose the source and destination joints. For example, start with **New walker**, select **Rear L socket**, choose **Example - Walk**, then pick **Left hip** as the source. The preview highlights the destination branch in orange.
3. Children pair in list order. Use **Only this joint** when the branches have different shapes. Relative movement keeps the destination’s first pose as the reference. Clear that option for exact local offsets. You can mirror the X axis or start on a different source key.
4. **Combine both** keeps the current duration and adds the source key times proportionally. **Use current keys** samples motion at the existing keys. **Use source keys** replaces the timeline timing and resamples the other limbs. This can lose detail, especially with a short source clip.
5. **Apply motion** changes the timeline in one undo step. Save a named clip or assign it in **Animations and slots**. Copying motion preserves your rig’s art, parent links and joint names.

In the third-person weapon preview, select an assigned movement and click **Fire once** to preview recoil. Matching parent links and art codes let the weapon animate the arms over the movement. A different skeleton uses the full weapon pose.

### Movement selection

The game uses the native gait, stance, vertical velocity and landing state to select `idle.krg`, `walk.krg`, `run.krg`, `crouch.krg`, `low.krg`, `rise.krg`, `fall.krg` or `land.krg`. The state’s assigned clips cycle while it lasts. Missing slots use the fallback `PBA/pose.krg` or the game's procedural movement. **Export suit to mod** changes the fallback, independently of the slots. A weapon can supply a separate hold and firing animation. A saved name by itself does not add a new gameplay trigger.

The renderer loops the pose using game time. It keeps native collision, weapon slots and hit detection. Additional limbs are visual. The editor preview approximates the game camera. Keep the same mod installed when replaying a recording.

## Check a source build

Build the current engine in `build` first. Run `tools\modstudio\tests\Check.cmd "D:\Games\TNOVA"` from the checkout. The harness writes test mods and local previews under the ignored build directory. Run `ctest --test-dir build -R pba-pose --output-on-failure` after building the native test target. The game and studio do not bundle game resources.
