# Crab Tank exporter

The [playable CrabTank examples](../../examples/README.md) include the finished sprites, rig and animation clips in both resolutions. Nintendo created the original Crab Tank model, textures and animations for *Splatoon 3*. To make your own export, supply the Chariot model and textures locally. The source archive is excluded.

1. In Blender 4.4, import your extracted `Wsp_Chariot.bfres` with the [BFRES importer](https://github.com/ranidspace/BlenderBfresImporter/releases/tag/v2.3.0). Keep the imported object, bone and image names. The exporter reads the rest mesh and the Alb, Tcl and Ao maps.
2. Install `kentavra_crab.py` through Preferences → Add-ons → Install from Disk, or run the script in the Text Editor for this session.
3. Choose File → Export → Kentavra Crab Tank. Set **Animation source** to the original `Wsp_Chariot.bfres`. Keep the BFRES importer enabled so the exporter can read the skeletal curves. Select the game's Mods directory and enter a new name such as `CrabTank.ksp`. The exporter uses the name to create a complete mod folder called `CrabTank`. Pick the paint colour before exporting. For a second version, select **Terra Nova resolution** and use `CrabTank Low.ksp`.
4. In Mod Studio, open the mod and choose Suit setup to preview idle, walk and run. Use the Pose editor to move the 19 attachments. Keep the order and parents intact so each sprite stays bound to the correct joint.
5. Select the exported suit in Mission Outfitting. Choose weapons and ASF in the normal heavy PBA slots. Both sizes use `loadout=pilot` to keep the pilot's selections and role restrictions.

The game uses the heavy suit's cockpit and collision model. The articulated art is visible from outside. There is no transformation.

## Suit ratings

Suit setup shows the nominal speed from Mission Outfitting, full hit points per armor section and energy capacity. The original Heavy-based CT is rated at 44 km/h, 5,600 points per section and 1,687.5 energy units. Mission damage and the run modifier still apply. Changed fields use `speed_kph`, `armor_points` and `energy_units` in `PBA/suit.txt`. Older `speed`, `armor` and `energy` fields remain multipliers. Use one format per field. Saved recordings with exact values need the updated player.

## Generated assets

* `PBA/parts.ksp` contains 16 directions including dead ahead, each at three elevations. The 64 and 24 pixels per shoulder span versions use the same rig. Each pixel stores RGB and depth relative to the joint. Zero depth is transparent.
* The optional `KGA1` section at the end of `parts.ksp` holds local position corrections, rotation matrices and textured surface samples for each leg segment. Keep the leg order left front, left rear, right front, right rear, with each knee parented to its own hip.
* Missions, replays and Mod Studio use the PBA walker's ankle motion and knee solver. The renderer offsets each contact for the wider sockets and pointed feet, and follows the terrain in missions. The shell, claws and weapon mounts keep their original animation. Suit setup previews walking, strafing and backpedaling on level ground. Clear **PBA legs** in the Pose editor to edit the saved leg keys. The exported tracks remain available as a fallback.
* In the Pose editor, open **Jump jets...** and click to place up to 16 exhaust points. Drag in Front or Rear to set width and height. Switch to Side for depth. **Save to mod** writes the suit-wide positions to `PBA/jets.kjt`. Remove all points and save to restore the original exhaust. Positions use hundredths of the shoulder span from the pelvis, like the rig.
* `PBA/pose.krg` and `PBA/Animations/*.krg` store the rest pose and motion. Keep the 28 keys of Walk and Run in order when editing. Their local offsets and durations are editable. The animation uses the key count to match the rotation tracks, so other key counts use the stationary leg orientation.
