# CrabTank example mod

Choose **CrabTank** for the detailed sprites or **CrabTank Low** for a pixel scale closer to Terra Nova's original suits. Both use the same four-legged rig, stats and pilot-selected loadout. They stay in combat stance throughout the mission.

## Play

1. The Windows package includes both suits. If you built Kentavra from source, copy either or both folders from `examples/Mods` into `Mods` beside `tnfree.exe`. If you launch with `--user`, use the `Mods` folder inside that directory.
2. In **Mission Outfitting**, open your suit list or a squadmate's and select **CrabTank** or **CrabTank Low**. Pick weapons and an ASF using the pilot's usual restrictions. No separate weapon pack or `--mod` flag is needed.
3. Use freecam or a replay to see the articulated suit from outside. The cockpit uses the Heavy Suit view.

If a suit is missing, open **Mods** from the main menu with **Alt+M**, press **F5** to rescan, then select the suit and press **1** if it's hidden.

## Edit a copy

Open the copied folder in Kentavra Mod Studio. **Suit setup** previews movement and **Pose editor** lets you adjust the joints. Each folder includes a `mod.json` manifest, suit settings in `PBA/suit.txt`, directional sprites in `PBA/parts.ksp`, a rig in `PBA/pose.krg` and idle, walk and run clips in `PBA/Animations`.

## Credits

Nintendo created *Splatoon 3* and the original Crab Tank design, model, textures and animations. These unofficial examples use sprites and motion exported from those assets for Kentavra.
