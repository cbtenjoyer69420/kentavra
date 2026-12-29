# Chariot projectile resources

Open **Chariot-projectiles.blend** in Blender 4.4. The first row shows the shared shooter projectile, the Chariot cannon shell, the common ink droplet and the blast splash. The other rows show geometry used by impact and muzzle effects. Objects are spaced apart for inspection and retain source scale. The neutral studio shading makes the geometry easy to see. The original shaders, team colour and runtime particle timing have not been reproduced.

## Effect links

| Role | Effect set | Geometry | Evidence |
| --- | --- | --- | --- |
| Cannon shell | WpSlshWashTubBullet | BulletWashTub00 | BulletSpChariotCannon has a direct Bullet event. Inside and Body share this mesh. Tail and Ptcl are additional emitters. |
| Inner blast | WpCmnBombMiddle | Sphere00 and Splash01 | Direct activation event on BulletBlastSpChariotCannon |
| Outer blast | WpCmnBombOutSide | Circle01 plus splash and spark emitters | Direct activation event on BulletBlastSpChariotCannon |
| Shooter | WpShtrBullet1Emit | BulletShtr | Shared CmnBullet shooter event. BulletSpChariotShooter inherits BulletShooterBase, whose effect entry has no dedicated calls. The exact runtime selection is unconfirmed. |
| Ink droplets | WpCmnBulletSplash1Emit | BulletCmn | Shared generic bullet event |
| Surface hits | CmnFloorSplash1Emit and its Near and Dist variants, CmnWallSplash1Emit | Crown01pro and Ripple01 | Shared floor and wall events |
| Hit | WpCmnHit | Circle00 plus a splash emitter | Shared hit event |
| Muzzles | SpChariotMzf and SpChariotCanonMZF | Crown03Pro, Circle02, Circle01, Spiral00Lite and Circle00 | Direct events on WeaponSpChariot |

The fourth actor, BulletSpChariotBody, defines contact physics including paint and damage shapes. It has no dedicated projectile mesh in its actor record.

## Inspecting deformation

Select **BulletShtr**, **BulletCmn** or **Splash01**. Open Object Data Properties → Shape Keys. Set one Column value to 1 with the others at 0. The keys follow texture column order and have no assumed keyframe timings. The three vertex textures contain 6, 8 and 10 samples respectively. The second UV attribute indexes the texture row. Positions come from XYZ. The fourth component is preserved in the raw data. Blender uses Z up. The OBJ and NumPy files retain the source coordinate system.

## Files

- Actors contains the four unpacked actor resources as JSON with their original internal names, plus the shared parent and game settings in SharedParameters.json.
- Manifest.json lists the effect call offsets in ELink2, effect set offsets in the source BYML, emitter data offsets relative to each ESET, and the model and texture IDs. Shared records are identified on each route.
- Emitters contains the original ESET sections. They reference shared resources and cannot be loaded as standalone VFXB files.
- Meshes contains one indexed OBJ per mesh and a matching NPZ with vertex channels, triangle indices and recovered position samples where present.
- Textures contains 29 original tiled payloads as BIN with format information in the manifest. There are also 26 decoded PNGs and three half-float NPY vertex tables. For normal-map previews the signed red and green channels are biased into bytes and positive blue is reconstructed. The original payloads remain intact.

## Rebuilding

Use Python with NumPy and Pillow. The decoder uses the deswizzle function from the locally installed Blender BFRES importer in build/crab. Pass --swizzle with the path to its bntx/pixelfmt/swizzle.py if installed elsewhere. From the Kentavra project folder, choose a fresh output folder and run

```
py tools/crabtank/decode_projectiles.py "path/to/CrabTank_SP_Chariot.zip" out/Chariot-new
blender -b --factory-startup --python-exit-code 1 -P tools/crabtank/projectile_scene.py -- out/Chariot-new
```

The parsers target this archive's asset versions. No game executable is needed. The installed Kentavra mods are separate from these extracted resources.
