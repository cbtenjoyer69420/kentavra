using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;

class MountedSample
{
    static void Box(List<string> obj, int x, int y, int z, int w, int length, int height)
    {
        for (int k = 0; k < 8; k++)
            obj.Add("v " + (x + (k & 1) * w) + " " + (y + ((k >> 1) & 1) * length) + " " + (z + (k >> 2) * height));
        obj.AddRange(new[] { "f -8 -6 -5 -7", "f -4 -3 -1 -2", "f -8 -7 -3 -4", "f -6 -2 -1 -5", "f -8 -4 -2 -6", "f -7 -5 -1 -3" });
    }

    static void Main(string[] args)
    {
        var w = new Workspace(args[0], args[1]);
        Res.Check(!Directory.Exists(w.mod), "Choose a new mod for this sample.");
        string[] states =
        {
            "Idle",
            "Walk",
            "Run",
            "Crouch",
            "Low crouch",
            "Rising",
            "Falling",
            "Hard landing"
        };
        for (int j = 0; j < states.Length; j++)
            ClipLibrary.Assign(w, j, Rig.Preset(states[j]).Encode(), 1);
        ToolPanel.SaveAsset(w, ClipLibrary.Named(w, "Greeting"), Rig.Preset("Wave").Encode());
        var pal = Arsenal.Palette(w);
        var obj = new List<string>();
        Box(obj, -7, 0, -8, 14, 54, 16);
        Box(obj, -5, 54, -4, 10, 42, 8);
        Box(obj, -8, 91, -6, 16, 10, 12);
        Box(obj, -4, 20, -20, 8, 10, 12);
        Box(obj, -4, 12, 8, 8, 20, 5);
        var mesh = Mount.Obj(obj, pal);
        mesh.V[5] = 25;
        mesh.V[6] = 56;
        var sprite = Mount.Starter(pal);
        for (int j = 0; j < 6; j++)
        {
            var motion = Motion.Starter(j);
            motion.Mount = j % 2 == 0 ? sprite : mesh;
            var launcher = Arsenal.Encode(Arsenal.Presets[j], false, Arsenal.Launcher(j, j), Arsenal.DefaultArt(pal), motion);
            ToolPanel.SaveAsset(w, Arsenal.PathOf(w, true, j), Arsenal.Encode(Arsenal.Rounds[j], true, Arsenal.Ammo[j]));
            ToolPanel.SaveAsset(w, Arsenal.PathOf(w, false, j), launcher);
        }
    }
}
