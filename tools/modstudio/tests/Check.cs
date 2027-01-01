using System;
using System.Linq;
using System.IO;
using System.Drawing;
using System.Drawing.Imaging;
using System.Windows.Forms;
using System.Collections.Generic;

// Run only against your local TNOVA folder. Every write goes to a fresh
// directory under the specified test output folder.
class Check
{
    static void Assert(bool ok, string label)
    {
        if (!ok)
            throw new Exception(label);
    }

    static void Reject(Action act)
    {
        try
        {
            act();
        }
        catch (InvalidDataException)
        {
            return;
        }

        throw new Exception("Expected unsafe output to be blocked");
    }

    static byte[] CheckMultiplayer()
    {
        var match = new MatchDefaults { Mode = 5, Map = 15, Mission = 31, HostHog = true, Allowed = MatchDefaults.All };
        var encoded = match.Encode();
        Assert(encoded.Length == 12 && encoded[7] == 3 && encoded[8] == 255 && encoded[11] == 127,
               "multiplayer profile layout");
        Assert(MatchDefaults.Read(encoded).Encode().SequenceEqual(encoded), "multiplayer profile round trip");
        Reject(() => MatchDefaults.Read(encoded.Take(11).ToArray()));
        match.Allowed &= ~(7u << 22);
        Reject(() => match.Encode());
        match.Mode = 4;
        match.Mission = 18;
        Reject(() => match.Encode());
        match.Mission = 5;
        match.Allowed = (1u << 22) | (1u << 15) | (1u << 14);
        Reject(() => match.Encode());
        match.Allowed = 1u << 4 | 1u << 22;
        Reject(() => match.Encode());
        return encoded;
    }

    static byte[] CheckMenus()
    {
        Rectangle[] boxes;
        string[] labels;
        MenuEditor.DecodeLayout(null, out boxes, out labels);
        Assert(boxes.Length == 5 && labels[4] == "Multiplayer" && boxes[4].Location == new Point(4, 4), "default multiplayer button");

        // Occupy both corners and force the placement search to revisit an earlier button.
        boxes[0].Location = new Point(492, 4);
        boxes[1].Location = new Point(4, 28);
        boxes[2].Location = new Point(4, 4);
        var three = MenuEditor.EncodeLayout(boxes.Take(3).ToArray(), labels.Take(3).ToArray());
        Assert(three.Length == 112 && three[3] == '1', "legacy menu format");
        MenuEditor.DecodeLayout(three, out boxes, out labels);
        Assert(boxes[3].Location == new Point(492, 28) && boxes[4].Location == new Point(4, 52), "legacy button placement");
        boxes[3].Location = new Point(4, 52);
        labels[3] = "Workshop";
        var four = MenuEditor.EncodeLayout(boxes.Take(4).ToArray(), labels.Take(4).ToArray());
        Assert(four.Length == 148 && four[3] == '2', "four-button menu format");
        MenuEditor.DecodeLayout(four, out boxes, out labels);
        Assert(labels[3] == "Workshop" && labels[4] == "Multiplayer" && boxes[4].Location == new Point(4, 76), "four-button upgrade");

        boxes[4].Location = new Point(240, 48);
        labels[4] = "Squad LAN";
        var five = MenuEditor.EncodeLayout(boxes, labels);
        Assert(five.Length == 184 && System.Text.Encoding.ASCII.GetString(five, 0, 4) == "KMN3" &&
            Res.U(five, 148) == 240 && Res.U(five, 150) == 48 && Studio.TextOf(Res.Cut(five, 152, 32)) == labels[4], "multiplayer layout");
        MenuEditor.DecodeLayout(five, out boxes, out labels);
        Assert(five.SequenceEqual(MenuEditor.EncodeLayout(boxes, labels)), "five-button round trip");
        Reject(() => MenuEditor.DecodeLayout(five.Take(148).ToArray(), out boxes, out labels));
        var bad = (byte[])five.Clone();
        for (int i = 152; i < bad.Length; i++) bad[i] = (byte)'x';
        Reject(() => MenuEditor.DecodeLayout(bad, out boxes, out labels));
        MenuEditor.DecodeLayout(five, out boxes, out labels);
        boxes[4] = boxes[0];
        Reject(() => MenuEditor.EncodeLayout(boxes, labels));
        boxes[4].Location = new Point(497, 100);
        Reject(() => MenuEditor.EncodeLayout(boxes, labels));
        return five;
    }

    static string output;
    static void Screen(Form f, string name)
    {
        f.StartPosition = FormStartPosition.Manual;
        f.Location = new Point(-5000, -5000);
        f.ShowInTaskbar = false;
        f.Show();
        Application.DoEvents();
        using (var b = new Bitmap(f.Width, f.Height))
        {
            f.DrawToBitmap(b, new Rectangle(Point.Empty, b.Size));
            b.Save(Path.Combine(output, name + ".png"), ImageFormat.Png);
        }
    }

    // Optional third argument supplies a model for the installed Blender.
    static void CheckPartImport(Workspace w, string source)
    {
        string blender = ModelPart.FindBlender();
        Assert(blender != null, "Blender installation");
        var paths = Enumerable.Range(0, 8).Select(i =>
            Path.Combine(w.mod, "PBA", SpriteEditor.FileName(5, 1, i, 1))).ToArray();
        using (var dialog = new ModelPart(w, Path.GetFullPath(source), blender, paths))
        {
            Screen(dialog, "model-loading");
            Func<string, Button> button = title => dialog.Controls.OfType<Button>().Single(b => b.Text == title);
            Action<string> click = title =>
            {
                var wait = System.Diagnostics.Stopwatch.StartNew();
                while (!button(title).Enabled && wait.ElapsedMilliseconds < 90000)
                {
                    System.Threading.Thread.Sleep(40);
                    Application.DoEvents();
                }
                Assert(button(title).Enabled, "waiting for " + title);
                if (title == "Render 8 views") button("Select all").PerformClick();
                button(title).PerformClick();
            };
            click("Render 8 views");
            var clock = System.Diagnostics.Stopwatch.StartNew();
            while (!button("Save to mod").Enabled && clock.ElapsedMilliseconds < 90000)
            {
                System.Threading.Thread.Sleep(40);
                Application.DoEvents();
            }
            Assert(button("Save to mod").Enabled && paths.All(p => !File.Exists(p)), "preview before saving");
            var pics = dialog.Controls.OfType<PictureBox>().OrderBy(p => p.Top).ThenBy(p => p.Left).ToArray();
            var right = pics[2].Image;
            dialog.Controls.OfType<ComboBox>().Single(b => b.Items.Count == 4).SelectedIndex = 1;
            Assert(pics[0].Image == right, "rotate view assignment");
            Screen(dialog, "model-part");
            click("Save to mod");
        }
        foreach (string file in paths)
            using (var b = new Bitmap(file))
                Assert(b.Width == 128 && b.Height == 128 && b.GetPixel(0, 0).A == 0, "transparent directional part");
        using (var sprites = new SuitSprites(w, 1, null))
        using (var b = new Bitmap(220, 220))
        using (var g = Graphics.FromImage(b))
            for (int i = 0; i < 8; i++)
                Assert(sprites.Draw(g, 12, i * Math.PI / 4, new PointF(90, 60), new PointF(90, 140), 1, 0), "part on forearm");
        Console.WriteLine("3D part OK");
    }

    static void CheckCustomArt(Workspace w)
    {
        Console.WriteLine("Custom art " + w.mod);
        var colors = Arsenal.Palette(w);
        var style = new RoundStyle();
        style.V = new[]
        {
            150,
            750,
            85,
            20,
            6,
            18,
            320,
            65,
            1,
            3
        };
        using (var bitmap = new Bitmap(32, 32))
        {
            using (var g = Graphics.FromImage(bitmap))
                g.FillEllipse(Brushes.Yellow, 6, 6, 20, 20);
            var pixels = RoundStyle.Import(bitmap, colors);
            style.Art[0].Add(pixels);
            style.Art[1].Add(pixels);
            style.Art[1].Add(pixels.Select(v => (byte)(v == 0 ? 0 : 32)).ToArray());
            using (var editor = new RoundEditor(w, style, 1, colors))
                Screen(editor, "round-art");
            string png = Path.Combine(w.mod, "PBA", "body-front.png");
            ToolPanel.SaveAsset(w, png, SpriteEditor.Encode(bitmap));
            new SuitSpec().Save(w, null);
            using (var lights = new SuitLights(bitmap, colors))
            {
                lights.Frames[0][16 * 32 + 16] = 29;
                lights.Frames.Add(new byte[1024]);
                lights.Interval = 125;
                lights.Save(w, png);
                using (var editor = new LightEditor(bitmap, lights, colors, "body-front.png"))
                    Screen(editor, "paint-lights");
            }

            using (var lights = SuitLights.Read(png, bitmap, colors))
            {
                Assert(lights.At(0).GetPixel(16, 16).A != 0 && lights.At(125).GetPixel(16, 16).A == 0 && lights.At(250) == lights.At(0), "lighting animation");
            }

            using (var atlas = new SuitSprites(w, 4, null))
                Assert(atlas.HasLights, "custom suit lights loaded");
        }

        byte[] round = RoundStyle.Encode("Test bolt", Arsenal.Ammo[2], style);
        var copy = RoundStyle.Read(round);
        Assert(copy.V.SequenceEqual(style.V) && copy.Art[1][1].SequenceEqual(style.Art[1][1]), "projectile sprites");
        Reject(() => Arsenal.Decode(round.Take(round.Length - 1).ToArray(), true));
        var corrupt = (byte[])round.Clone();
        corrupt[80] = 9;
        Reject(() => Arsenal.Decode(corrupt, true));
        using (var editor = new ProjectileEditor(w, -1, 0, round, 0, 125))
        {
            Screen(editor, "round-draft");
            editor.Controls.OfType<TextBox>().Single().Text = "Custom bolt";
            editor.Controls.OfType<Button>().Single(b => b.Text == "Apply to draft").PerformClick();
            Assert(editor.Draft != null && editor.Separate && !File.Exists(Arsenal.PathOf(w, true, 0)), "stage projectile");
            round = editor.Draft;
        }

        using (var gun = new WeaponEditor(w, 4))
        {
            gun.SetRound(round, -1, null);
            Screen(gun, "weapon-draft");
            gun.Controls.OfType<Button>().Single(b => b.Text == "Save to mod").PerformClick();
        }

        var launcher = File.ReadAllBytes(Arsenal.PathOf(w, false, 0));
        Assert(Arsenal.Decode(launcher, false)[0] == 1 && File.ReadAllBytes(Arsenal.PathOf(w, true, 0)).SequenceEqual(round), "weapon linked to draft");
        Arsenal.SavePair(w, 1, launcher, null, null);
        using (var editor = new ProjectileEditor(w, 0, 0, round, 0))
        {
            Screen(editor, "round-shared");
            var controls = editor.Controls.OfType<CheckBox>();
            Assert(controls.Single(c => c.Text == "Use a separate copy").Checked, "shared defaults to copy");
            Assert(!controls.Single(c => c.Text == "Preview at 1/4 speed").Checked, "preview starts at real time");
        }

        Reject(() => Arsenal.SavePair(w, 0, launcher, round, ProjectileEditor.Blank()));
        using (var editor = new ProjectileEditor(w, 0))
        {
            Screen(editor, "round-library");
            editor.Controls.OfType<Button>().Single(b => b.Text == "New projectile").PerformClick();
            editor.Controls.OfType<Button>().Single(b => b.Text == "Save to mod").PerformClick();
            Assert(editor.Saved == 1 && RoundStyle.Read(File.ReadAllBytes(Arsenal.PathOf(w, true, 1))) != null, "new blank projectile");
        }

        Console.WriteLine("Custom art OK");
    }

    static void CheckGameMotion(Workspace w)
    {
        var archive = new Archive(w.Source("DATA/RESTNOBJ.RES"), null);
        int[] states =
        {
            1,
            2,
            3,
            2,
            2,
            2,
            4,
            5,
            6,
            4
        };
        var cycle = NativeMotion.Lights(w);
        Assert(cycle.Length == 3 && cycle.Distinct().Count() == 3, "native palette cycle");
        for (int model = 0; model <= 3; model++)
            using (var sprites = new SuitSprites(w, model, archive))
            {
                int lit = 0;
                for (int view = 0; view < 8; view++)
                    using (var a = sprites.Template(0, 0, view, 0))
                    using (var b = sprites.Template(0, 0, view, 1))
                    using (var c = sprites.Template(0, 0, view, 2))
                        for (int y = 0; y < a.Height; y++)
                            for (int x = 0; x < a.Width; x++)
                            {
                                Color first = a.GetPixel(x, y);
                                if (first == b.GetPixel(x, y) && first == c.GetPixel(x, y))
                                    continue;
                                Assert(first == cycle[0] && b.GetPixel(x, y) == cycle[1] && c.GetPixel(x, y) == cycle[2], "only palette lights change");
                                lit++;
                            }

                Assert((model < 3) == (lit > 0), "vanilla torso lighting");
            }

        for (int model = 0; model < SuitSpec.Models.Length; model++)
            for (int action = 0; action < NativeMotion.Actions.Length; action++)
            {
                var take = new NativeMotion(w, archive, model, action);
                var clip = take.Capture();
                var data = clip.Encode();
                Assert(data.SequenceEqual(Rig.Decode(data).Encode()), "game motion round trip");
                Assert(take.Frames.Any(f => f[0] == states[action]), "game motion state");
                Assert(clip.Period == (take.End - take.First) * 20 && take.Capture(3).Period == clip.Period, "capture timing");
                var native = take.Preview();
                for (int k = 0; k < native.Length; k++)
                {
                    var points = clip.Sample(20 * k);
                    for (int j = 1; j < points.Length; j++)
                        for (int axis = 0; axis < 3; axis++)
                        {
                            int parent = clip.Nodes[j - 1].Parent;
                            double raw = native[k][j][axis] - native[k][parent][axis];
                            Assert(Math.Abs(raw - points[j][axis] + points[parent][axis]) <= .50001, "native joint mismatch");
                        }
                }

                if (action == 8)
                {
                    Assert(take.Phase(7) && take.Phase(8), "fall and landing");
                    Assert(take.Capture().Keys.Count > 1, "landing keys");
                }

                if (model == 1 && action == 1)
                {
                    Assert(!data.SequenceEqual(Rig.Gait(false).Encode()), "example substituted for game gait");
                    Assert(clip.Keys[0].Offsets[6][0] == -50 && clip.Keys[0].Offsets[13][0] == 50, "shoulder mapping");
                    take.First = 0;
                    take.End = 65;
                    Reject(() => take.Capture());
                }
            }

        using (var art = new SuitSprites(w, 1, null))
        using (var dialog = new GameMotionDialog(w, archive, 1, art))
        {
            Screen(dialog, "game-motion");
            var boxes = dialog.Controls.OfType<ComboBox>().OrderBy(c => c.Top).ToArray();
            boxes[0].SelectedItem = "Jump and land";
            boxes[1].SelectedItem = "Hard landing";
            var preview = dialog.Controls.OfType<RigPreview>().Single();
            Assert(preview.GameFrames.Length == dialog.Result.Keys.Count && dialog.Result.Keys.Count < 20, "game phase");
            int period = dialog.Result.Period;
            boxes[2].SelectedIndex = 2;
            Assert(dialog.Result.Period == period && dialog.Result.Keys.Count < preview.GameFrames.Length, "thin keys");
            dialog.Controls.OfType<CheckBox>().Single().Checked = false;
            Assert(preview.GameFrames == null, "toggle raw poses");
            Screen(dialog, "game-landing");
        }

        Console.WriteLine("Game motion OK");
    }

    static void CheckAdditions(Workspace w)
    {
        var testMotion = Motion.Starter(0);
        testMotion.Mount = Mount.Starter(Arsenal.Palette(w));
        using (var f = new MountEditor(w, testMotion, Arsenal.Palette(w)))
            Screen(f, "mount");
        var studio = new Studio(w);
        var profile = new ExtraPilot
        {
            Names = Studio.Bases.Select(i => Studio.TextOf(studio.names[i + 1])).ToArray(),
            Frames = Enumerable.Range(0, 6).Select(i => studio.Frame(i, 1)).ToArray(),
            Bio = "Testing",
            Values = new byte[]
            {
                34,
                2,
                86,
                2,
                0,
                7,
                5,
                4,
                3,
                2
            }
        };
        profile.Names[0] = "Workshop";
        profile.Names[3] = "Workshop";
        string pilot = ToolPanel.Slot(w, true, 0);
        ToolPanel.SaveAsset(w, pilot, profile.Encode());
        string radio = ExtraPilot.Radio(w, 0);
        ToolPanel.SaveAsset(w, radio, ExtraPilot.RadioBytes(studio.Voice(2)));
        Assert(new Res(radio).Ids.Length == 265, "private voice bank");
        Assert(ExtraPilot.Read(pilot).Encode().SequenceEqual(profile.Encode()), "pilot profile");
        ToolPanel.SaveAsset(w, ToolPanel.Slot(w, false, 7), VariantEditor.Encode("Workshop", 4, new[] { 12, 50, 380, 5, 3 }));
        var sprite = Arsenal.DefaultArt(Arsenal.Palette(w));
        Assert(sprite.Length == 160 * 96 && sprite.Any(c => c > 0) && sprite.Any(c => c == 0), "held sprite transparency");
        for (int j = 0; j < 6; j++)
        {
            byte[] round = Arsenal.Encode(Arsenal.Rounds[j], true, Arsenal.Ammo[j]);
            Assert(Arsenal.Decode(round, true).SequenceEqual(Arsenal.Ammo[j]), "projectile");
            ToolPanel.SaveAsset(w, Arsenal.PathOf(w, true, j), round);
            var v = Arsenal.Launcher(j, j);
            var motion = Motion.Starter(j);
            if (j == 0)
                motion.Mount = Mount.Starter(Arsenal.Palette(w));
            if (j == 1)
                motion.Mount = Mount.Obj(new[] { "v -1 0 0", "v 1 0 0", "v 1 5 1", "v -1 5 1", "f -4 -3 -2 -1" }, Arsenal.Palette(w));
            var launcher = Arsenal.Encode(Arsenal.Presets[j], false, v, sprite, motion);
            Assert(Arsenal.Decode(launcher, false).SequenceEqual(v), "launcher");
            if (j < 2)
            {
                var m = Motion.Read(launcher, 1).Mount;
                Assert(m.V[0] == j + 1 && m.V[1] == 32, "weapon mount");
                Assert(Arsenal.Encode(Arsenal.Presets[j], false, v, sprite, Motion.Read(launcher, 1)).SequenceEqual(launcher), "attachment roundtrip");
                var bad = (byte[])launcher.Clone();
                bad[64 + 15360 + 16 + 6] = 79;
                Reject(() => Arsenal.Decode(bad, false));
            }

            Assert(Motion.Read(launcher, 1).Clip.SequenceEqual(motion.Clip), "weapon pose");
            Reject(() => Arsenal.Decode(launcher.Take(launcher.Length - 1).ToArray(), false));
            ToolPanel.SaveAsset(w, Arsenal.PathOf(w, false, j), launcher);
            Assert(Arsenal.Users(w, j) == Arsenal.Presets[j], "linked projectile");
        }

        Reject(() => Arsenal.Encode("Bad", true, new int[12]));
        Reject(() => Arsenal.Encode("No link", false, Arsenal.Launcher(0, -1), sprite));
        Reject(() => Tracks.Inspect(System.Text.Encoding.ASCII.GetBytes("fLaC"), ".flac"));
        ToolPanel.SaveAsset(w, Path.Combine(w.dest, "Menu.kmn"), CheckMenus());
        ToolPanel.SaveAsset(w, Path.Combine(w.dest, "Multiplayer.kmp"), CheckMultiplayer());
        using (var match = new MultiplayerEditor(w))
            Assert(match.Controls.OfType<CheckedListBox>().Sum(box => box.Items.Count) == 27,
                   "stock weapons, suits and auxiliary systems");
        Assert(File.Exists(Path.Combine(w.mod,"mod.json")), "export includes mod metadata");
        // One note and its release, for the parser and playback smoke test.
        byte[] mid =
        {
            77,
            84,
            104,
            100,
            0,
            0,
            0,
            6,
            0,
            0,
            0,
            1,
            0,
            96,
            77,
            84,
            114,
            107,
            0,
            0,
            0,
            12,
            0,
            144,
            60,
            64,
            96,
            128,
            60,
            0,
            0,
            255,
            47,
            0
        };
        Reject(() => Tracks.Inspect(mid.Take(29).ToArray(), ".mid"));
        Assert(Tracks.Inspect(mid, ".mid").Contains("96 PPQ"), "MIDI details");
        ToolPanel.SaveAsset(w, Tracks.Track(w, 2, 1, ".mid"), mid);
        using (var b = new Bitmap(24, 32))
        {
            using (var g = Graphics.FromImage(b))
                g.Clear(Color.Teal);
            for (int f = 1; f <= 2; f++)
                ToolPanel.SaveAsset(w, Path.Combine(w.mod, "PBA", SpriteEditor.FileName(1, 1, 0, f)), SpriteEditor.Encode(b));
        }

        var rel = "DATA/RESBABL2.RES";
        var a = new Archive(w.Source(rel), Path.Combine(w.dest, rel));
        var original = a.Read(1002);
        int index = a.Append(1002, 33);
        a.Replace(1002, index, Studio.Bytes("Workshop"));
        a.Add(10000, 1, 2, Res.Pack(new[] { Studio.Bytes("New") }));
        Reject(() => a.Add(10000, 0, 0, new byte[] { 1 }));
        a.Replace(1002, 33, Catalog.TextEdit(original[33], "Start"));
        string backup = a.Apply(w.BackupRoot);
        var reloaded = new Archive(a.Target, a.Target);
        Assert(Studio.TextOf(reloaded.Read(1002)[index]) == "Workshop" && Studio.TextOf(reloaded.Read(10000)[0]) == "New", "append and new ID");
        reloaded.Restore(backup);
        Assert(!reloaded.FileData.Ids.Contains(10000) && reloaded.Read(1002).Length == original.Length, "restore before addition");
        var art = new Archive(w.Source("DATA/RESGAME.RES"), null);
        int copy = art.Append(448, 0);
        var pal = new PaletteSet(w, art, 0);
        var img = new Picture(art, 448, copy, art.Read(448)[copy], 0, pal);
        Assert(img.Pixels.SequenceEqual(new Picture(art, 448, 0, art.Read(448)[0], 0, pal).Pixels), "appended palette");
        using (var f = new Window(w))
        {
            f.LoadExtra(0);
            Screen(f, "pilot-extra");
        }

        CheckGameMotion(w);
        using (var f = new PoseEditor(w))
            Screen(f, "pose-extra");
        using (var f = new WeaponEditor(w, 4))
        {
            Screen(f, "weapon");
            f.Controls.OfType<Button>().Single(b => b.Text == "Save to mod").PerformClick();
            string weapon = Arsenal.PathOf(w, false, 6), round = Arsenal.PathOf(w, true, 6);
            Assert(Arsenal.Decode(File.ReadAllBytes(weapon), false)[0] == 7 && File.Exists(round), "new linked pair from UI");
            ToolPanel.Retire(w, weapon);
            ToolPanel.Retire(w, round);
        }

        using (var f = new ProjectileEditor(w, 2))
            Screen(f, "projectile");
        using (var heldArt = Arsenal.ImageOf(Arsenal.DefaultArt(Arsenal.Palette(w)), Arsenal.Palette(w)))
        using (var f = new MotionEditor(w, Motion.Starter(1), heldArt))
            Screen(f, "motion");
        using (var f = new MenuEditor(w))
        {
            f.Controls.OfType<ComboBox>().Single(c => c.Items.Contains("Multiplayer")).SelectedItem = "Multiplayer";
            Assert(f.Controls.OfType<TextBox>().Any(c => c.Text == "Squad LAN"), "edit multiplayer caption");
            Screen(f, "menus");
        }
        using (var template = new SuitSprites(w, 1, null))
        {
            for (int j = 0; j < 6; j++)
                for (int i = 0; i < 8; i++)
                    using (var bmp = template.Template(j, j % 2 + 1, i))
                        Assert(bmp.Width > 0, "native template");
            using (var bmp = template.Template(0, 0, 0))
            using (var f = new PixelEditor(bmp, true))
            {
                PixelEditor.Flood(f.Pixels, new Point(0, 0), Color.Fuchsia);
                Assert(f.Pixels.GetPixel(0, 0).ToArgb() == Color.Fuchsia.ToArgb(), "fill tool");
                Screen(f, "pixels");
            }
        }

        using (var f = new SpriteEditor(w))
            Screen(f, "sprite");
        using (var f = new Tracks(w))
            Screen(f, "music");
        using (var f = new PilotPicker(w))
            Screen(f, "roster");
        using (var f = new CreateEntry(a, 1002, 1, w))
            Screen(f, "add");
        Console.WriteLine("Additions OK");
    }

    [STAThread]
    static void Main(string[] args)
    {
        Application.EnableVisualStyles();
        Application.SetCompatibleTextRenderingDefault(false);
        output = Path.GetFullPath(args[1]);
        Directory.CreateDirectory(output);
        var w = new Workspace(args[0], Path.Combine(output, Guid.NewGuid().ToString("N"), "Mods", Guid.NewGuid().ToString("N")));
        Console.WriteLine("Test folder " + w.dest);
        if (args.Length >= 3 && args[2].Length > 0) CheckPartImport(new Workspace(w.root, Path.Combine(Path.GetDirectoryName(w.mod), "PartTest")), args[2]);
        CheckCustomArt(new Workspace(w.root, Path.Combine(Path.GetDirectoryName(w.mod), "LightTest")));
        Reject(() => new Workspace(w.root, w.root));
        Reject(() => new Workspace(w.root, Path.Combine(w.root, "Mods", "Bad")));
        Reject(() => new Workspace(w.root, Path.Combine(output, "Mods", "Bad", "Resources")));
        Reject(() => w.Commit(new Dictionary<string, byte[]> { { "DATA/../RESGAME.RES", new byte[0] } }, new Dictionary<string, byte[]>()));
        var profileInput = System.Text.Encoding.UTF8.GetBytes("# loadout\r\nBase = heavy # body\r\nWeapons=4,0,5,0\r\nequipment = 0\r\n");
        var setup = SuitSpec.Read(profileInput);
        Assert(setup.Base == 2 && setup.Model == 2 && setup.Speed == 100, "suit defaults");
        var pilotInput = System.Text.Encoding.ASCII.GetBytes("base=heavy\nloadout=pilot\nlegs=4\n");
        var pilotSuit = SuitSpec.Read(pilotInput);
        Assert(pilotSuit.PilotLoadout && SuitSpec.Read(pilotSuit.Encode(pilotInput)).PilotLoadout &&
            SuitSpec.Read(pilotSuit.Encode(null)).PilotLoadout, "preserve pilot loadout");
        Reject(() => SuitSpec.Read(pilotInput.Concat(System.Text.Encoding.ASCII.GetBytes("equipment=0\n")).ToArray()));
        Reject(() => SuitSpec.Read(pilotInput.Concat(System.Text.Encoding.ASCII.GetBytes("weapons=4,0,4,0\n")).ToArray()));
        setup.Arms = setup.Legs = 4;
        setup.Speed = 135;
        setup.Energy = 220;
        setup.Armor = 180;
        var savedProfile = setup.Encode(profileInput);
        var checkProfile = SuitSpec.Read(savedProfile);
        Assert(checkProfile.Arms == 4 && checkProfile.Legs == 4 && checkProfile.Speed == 135 && checkProfile.Weapons.SequenceEqual(setup.Weapons) && System.Text.Encoding.UTF8.GetString(savedProfile).Contains("# body"), "suit profile roundtrip");
        Reject(() => SuitSpec.Read(savedProfile.Concat(System.Text.Encoding.ASCII.GetBytes("speed=101\n")).ToArray()));
        setup.Weapons[0] = 10;
        setup.Weapons[1] = 4;
        Reject(() => setup.Validate());
        setup.Weapons[1] = 0;
        setup.Weapons[3] = 13;
        Reject(() => setup.Validate());
        setup.Weapons[3] = 4;
        setup.Armor = 251;
        Reject(() => setup.Validate());
        Assert(SuitSpec.NativePreview(true, true).Nodes.Count == 30, "preview native limbs");
        var mirrored = Rig.Gait(false);
        mirrored.Keys[0].Ms = 120;
        mirrored.Keys[3].Offsets[8] = new[] { -37, 77, -12 };
        mirrored.Add("Left accessory", 9, 0, -4, 5, 8);
        var originalMotion = mirrored.Copy();
        Assert(mirrored.MirrorMotion(true, false) == 7, "seven existing pairs");
        Assert(mirrored.Matches(originalMotion) && mirrored.Keys.Count == originalMotion.Keys.Count, "mirror preserves rig and key count");
        for (int k = 0; k < mirrored.Keys.Count; k++)
        {
            var src = originalMotion.Keys[k];
            var dst = mirrored.Keys[k];
            Assert(src.Ms == dst.Ms, "mirror keeps durations");
            for (int j = 0; j < mirrored.Nodes.Count; j++)
            {
                if (j >= 9 && j <= 15)
                {
                    var a = src.Offsets[j - 7];
                    Assert(dst.Offsets[j].SequenceEqual(new[] { -a[0], a[1], a[2] }), "mirror only X on every key");
                }
                else Assert(dst.Offsets[j].SequenceEqual(src.Offsets[j]), "source, center and unmatched joints unchanged");
            }
        }
        var oneKey = originalMotion.Copy();
        oneKey.MirrorMotion(false, false, 3);
        Assert(oneKey.Keys[3].Offsets[8][0] == -originalMotion.Keys[3].Offsets[15][0] &&
            oneKey.Keys[2].Offsets[8].SequenceEqual(originalMotion.Keys[2].Offsets[8]), "reverse direction on current key");
        var shifted = originalMotion.Copy();
        Assert(shifted.MirrorMotion(true, true, root: 6) == 3, "arm branch only");
        Assert(shifted.Keys[0].Offsets[15][1] == originalMotion.At(originalMotion.Period / 2).Offsets[8][1] &&
            shifted.Keys[0].Offsets[10].SequenceEqual(originalMotion.Keys[0].Offsets[10]), "time-based phase, no leg change");
        var fourLegs = Rig.Walker();
        Assert(fourLegs.MirrorMotion(true, false) == 11, "front, rear and arms on walker");
        var ambiguous = Rig.Standard();
        ambiguous.Nodes[15].Name = "Right elbow";
        var priorMirror = ambiguous.Encode();
        Reject(() => ambiguous.MirrorMotion(true, false));
        Assert(priorMirror.SequenceEqual(ambiguous.Encode()), "ambiguous mirror is atomic");
        var branch = Rig.Gait(false);
        var unmodified = branch.Encode();
        int branchId = branch.CopyBranch(2, true, true);
        Assert(branchId == 16 && branch.Nodes[17].Parent == 17 && branch.Nodes[17].Art == 7 && branch.Nodes[19].Art == 3, "mirror branch");
        Assert(branch.Keys[0].Offsets[16][0] == 20 && branch.Keys[0].Offsets[17][1] == branch.Keys[6].Offsets[3][1], "opposite gait");
        Assert(Rig.Decode(branch.Encode()).Nodes.Count == 20, "branch round trip");
        branch.RemoveBranch(branchId);
        Assert(branch.Encode().SequenceEqual(unmodified), "branch removal preserves other nodes");
        var positions = Enumerable.Range(0, 12).Select(i => branch.Sample(i * 85)[9]).ToArray();
        branch.Reparent(8, 0);
        Assert(Enumerable.Range(0, 12).All(i => branch.Sample(85 * i)[9].SequenceEqual(positions[i])), "preserve world position");
        Reject(() => branch.Reparent(5, 6));
        int period = branch.Period;
        branch.Ease(11, 4);
        Assert(branch.Keys.Count == 15 && branch.Period == period && Rig.Decode(branch.Encode()).Period == period, "ease across loop");
        Reject(() => branch.Ease(12, 4));
        var upper = new[]
        {
            0,
            30,
            4
        };
        var lower = new[]
        {
            40,
            0,
            6
        };
        var a1 = (int[])upper.Clone();
        var b1 = (int[])lower.Clone();
        Assert(Rig.Bend(upper, lower, 0, 1, 40, 30, false, a1, b1) && a1.SequenceEqual(upper) && b1.SequenceEqual(lower), "IK bend sign");
        Assert(Rig.Bend(upper, lower, 0, 1, 150, 0, false, a1, b1) && a1[0] == 30 && b1[0] == 40 && a1[2] == 4 && b1[2] == 6, "IK reach clamp");
        Assert(Rig.Bend(upper, lower, 0, 1, 40, 30, true, a1, b1) && a1[0] > 0 && a1[0] + b1[0] == 40, "reverse bend");
        var walk = Rig.Gait(false);
        var walker = Rig.Walker();
        float fit = walker.FitScale(new Size(339, 323), 1);
        Assert(fit > .5f && fit < .8f, "fit all four legs in library preview");
        var turned = walker.Keys[0].Copy();
        int[] startLeg = walker.Keys[0].Offsets[4];
        Assert(walker.RotateBranch(walker.Keys[0], turned, 3, 0, 2, Math.PI / 2), "rotate with children");
        Assert(turned.Offsets[4].SequenceEqual(new[] { -startLeg[2], startLeg[1], startLeg[0] }) && turned.Offsets[2].SequenceEqual(walker.Keys[0].Offsets[2]), "rotate about parent");
        var invalid = walker.Keys[0].Copy();
        invalid.Offsets[4] = new[]
        {
            400,
            0,
            400
        };
        var priorTurn = (int[])turned.Offsets[3].Clone();
        Assert(!walker.RotateBranch(invalid, turned, 3, 0, 2, Math.PI / 4) && turned.Offsets[3].SequenceEqual(priorTurn), "rotation stops before clipping");
        var unchanged = walker.Encode();
        var combined = walker.Transfer(walk, 2, 10, true, true, false, 2, 0);
        Assert(combined.Matches(walker) && combined.Keys.Count == 12 && combined.Period == walker.Period, "keep walker skeleton, combine keys");
        Assert(combined.Keys[0].Offsets[11].SequenceEqual(walker.Keys[0].Offsets[11]), "relative movement begins at original pose");
        Assert(combined.Keys[6].Offsets[12][1] == walker.Keys[0].Offsets[12][1] + walk.Keys[6].Offsets[4][1] - walk.Keys[0].Offsets[4][1], "retarget ankle movement");
        Assert(combined.Keys[3].Offsets[4].SequenceEqual(walker.Keys[1].Offsets[4]), "unrelated limb preserved");
        var flipped = walker.Transfer(walk, 2, 6, true, false, true, 1, 3);
        Assert(flipped.Period == walk.Period && flipped.Keys[0].Offsets[6][0] == -walk.Keys[3].Offsets[2][0] && flipped.Keys[0].Offsets[7][1] == walk.Keys[3].Offsets[3][1], "mirror and shift source keys");
        var single = walker.Transfer(walk, 0, 2, false, false, false, 0, 0);
        Assert(single.Keys.Count == 4 && single.Keys[1].Offsets[3].SequenceEqual(walker.Keys[1].Offsets[3]), "only one joint");
        Reject(() => walker.Transfer(walk, 0, 2, true, true, false, 0, 0));
        var dense = walk.Copy();
        dense.Keys[0].Ms += 4;
        Reject(() => walk.Transfer(dense, 0, 0, false, true, false, 2, 0));
        Assert(unchanged.SequenceEqual(walker.Encode()), "transfers preserve source data");
        ToolPanel.SaveAsset(w, ClipLibrary.Named(w, "Rear leg test"), combined.Encode());
        using (var art = new SuitSprites(w, 1, null))
        using (var transfer = new MotionTransfer(w, walker, 10, art))
        {
            Screen(transfer, "transfer");
            var boxes = transfer.Controls.OfType<ComboBox>().OrderBy(c => c.Top).ToArray();
            boxes[0].SelectedIndex = 1;
            boxes[1].SelectedIndex = 2;
            Assert(transfer.Result != null && combined.Encode().SequenceEqual(transfer.Result.Encode()), "motion transfer controls");
            Screen(transfer, "transfer");
            boxes[1].SelectedIndex = 0;
            Assert(transfer.Result == null && !transfer.Controls.OfType<Button>().Single(b => b.Text == "Apply motion").Enabled, "invalid branch disabled");
        }

        var recoil = Motion.Stance(Motion.Starter(0).Values);
        var layer = recoil.WithMovement(50, walk, 200);
        Assert(layer[5].SequenceEqual(walk.Sample(200)[5]), "movement leg layer");
        Assert(Math.Abs(layer[9][1] - layer[7][1] - recoil.Sample(50)[9][1] + recoil.Sample(50)[7][1]) < .01, "weapon arm layer");
        Assert(recoil.WithMovement(50, Rig.Walker(), 200)[5].SequenceEqual(recoil.Sample(50)[5]), "incompatible movement fallback");
        var titles = new[]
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
        for (int slot = 0; slot < titles.Length; slot++)
        {
            var data = Rig.Preset(titles[slot]).Encode();
            ClipLibrary.Assign(w, slot, data, 1);
            Assert(File.ReadAllBytes(ClipLibrary.Binding(w, slot)).SequenceEqual(data), "assigned " + titles[slot]);
        }

        ClipLibrary.Assign(w, 1, combined.Encode(), 1);
        Assert(Rig.Decode(File.ReadAllBytes(ClipLibrary.Binding(w, 1))).Matches(walker), "assign transferred walker clip");
        Reject(() => ClipLibrary.Named(w, "../other"));
        ToolPanel.SaveAsset(w, ClipLibrary.Named(w, "Greeting"), Rig.Preset("Wave").Encode());
        using (var art = new SuitSprites(w, 1, null))
        using (var library = new ClipLibrary(w, walk, ClipLibrary.Binding(w, 1), File.ReadAllBytes(ClipLibrary.Binding(w, 1)), 1, "Walk", art))
        {
            var preview = library.Controls.OfType<RigPreview>().Single();
            var lists = library.Controls.OfType<ListBox>().OrderBy(c => c.Left).ToArray();
            Assert(preview.Clip == walk, "library opens on current timeline");
            lists[1].SelectedIndex = 2;
            Assert(preview.Clip.Period == Rig.Gait(true).Period, "preview assigned run");
            lists[0].SelectedItem = "Rear leg test";
            Assert(preview.Clip.Encode().SequenceEqual(combined.Encode()) && library.OpenFile == null, "preview a clip without opening");
            Screen(library, "animations");
            library.Controls.OfType<Button>().Single(b => b.Text == "Preview timeline").PerformClick();
            Assert(preview.Clip == walk, "return to current timeline");
            var groups = library.Controls.OfType<ComboBox>().OrderBy(c => c.Left).ToArray();
            var addCurrent = library.Controls.OfType<Button>().Single(b => b.Text == "+ Add current");
            var addSelected = library.Controls.OfType<Button>().Single(b => b.Text == "+ Add selected clip");
            var primary = File.ReadAllBytes(ClipLibrary.Binding(w, 1));
            var suitBefore = File.ReadAllBytes(SuitSpec.FileFor(w));
            groups[1].SelectedItem = 8;
            addSelected.PerformClick();
            var gesturePath = ClipLibrary.Extra(w, 0, 8);
            Assert(File.ReadAllBytes(gesturePath).SequenceEqual(combined.Encode()) && preview.Clip.Matches(walker), "add a gesture at chosen number");
            Assert(groups[1].Items.Count == 7 && (int)groups[1].SelectedItem == 1, "only free numbers offered");
            Reject(() => ClipLibrary.AddExtra(w, 0, 8, walk.Encode(), 1));
            Assert(File.ReadAllBytes(gesturePath).SequenceEqual(combined.Encode()), "occupied gesture protected");
            groups[0].SelectedIndex = 2;
            addCurrent.PerformClick();
            Assert(library.Stored == ClipLibrary.Extra(w, 2, 1), "save targets the new copy");
            groups[1].SelectedItem = 4;
            addSelected.PerformClick();
            Assert(File.ReadAllBytes(ClipLibrary.Extra(w, 2, 1)).SequenceEqual(walk.Encode()) && File.ReadAllBytes(ClipLibrary.Extra(w, 2, 4)).SequenceEqual(combined.Encode()), "sparse walk alternates");
            Assert(File.ReadAllBytes(ClipLibrary.Binding(w, 1)).SequenceEqual(primary) && File.ReadAllBytes(SuitSpec.FileFor(w)).SequenceEqual(suitBefore), "adding preserves primary and suit");
            Assert(lists[2].Items.Count == 2 && (int)groups[1].SelectedItem == 2, "alternate management");
            Screen(library, "extras");
            var hurt = Rig.Preset("Hit reaction");
            Assert(hurt.Period == 380 && hurt.Sample(65)[1][1] < -30 && hurt.Sample(65)[5].SequenceEqual(hurt.Sample(0)[5]), "hit reaction stays planted");
            ToolPanel.SaveAsset(w, ClipLibrary.Named(w, "Flinch"), hurt.Encode());
            groups[0].SelectedItem = "On damage";
            Assert(groups[0].SelectedIndex > ClipLibrary.Slots.Length, "event selector");
            int hitGroup = groups[0].SelectedIndex;
            ClipLibrary.AddExtra(w, hitGroup, 6, hurt.Encode(), 1);
            groups[0].SelectedItem = "On fire (any weapon)";
            addCurrent.PerformClick();
            groups[0].SelectedItem = "On fire (slot 4)";
            groups[1].SelectedItem = 3;
            addSelected.PerformClick();
            var eventDir = Path.GetDirectoryName(ClipLibrary.Binding(w, 0));
            Assert(File.ReadAllBytes(Path.Combine(eventDir, "fire-01.krg")).SequenceEqual(walk.Encode()) && File.ReadAllBytes(Path.Combine(eventDir, "fire4-03.krg")).SequenceEqual(combined.Encode()), "general and slot fire events");
            groups[0].SelectedItem = "On damage";
            lists[2].SelectedIndex = 0;
            Assert(preview.Clip.Period == 380 && File.ReadAllBytes(Path.Combine(eventDir, "hurt-06.krg")).SequenceEqual(hurt.Encode()), "preview hit event");
            Assert(File.ReadAllBytes(ClipLibrary.Binding(w, 1)).SequenceEqual(primary), "primary still intact");
            Screen(library, "events");
            for (int n = 1; n <= 8; n++)
                ClipLibrary.AddExtra(w, 3, n, walk.Encode(), 1);
            groups[0].SelectedIndex = 3;
            Assert(groups[1].Items.Count == 0 && lists[2].Items.Count == 8 && !addCurrent.Enabled && !addSelected.Enabled, "full group");
            Reject(() => ClipLibrary.AddExtra(w, 3, 9, walk.Encode(), 1));
            Reject(() => ClipLibrary.AddExtra(w, 1, 1, new byte[6], 1));
        }

        Assert(walk.Keys.Count == 12 && walk.Sample(0)[5][1] != walk.Sample(walk.Period / 2)[5][1], "alternating gait");
        Assert(Rig.Decode(walk.Encode()).Sample(86)[5].SequenceEqual(walk.Sample(walk.Period + 86)[5]), "timeline interpolation");
        var h = new Archive(Path.Combine(w.root, "DATA", "RESSIM.RES"), null);
        var old = h.Read(923)[0];
        var revisedRecord = (byte[])old.Clone();
        revisedRecord[0] ^= 1;
        h.Replace(923, 0, revisedRecord);
        h.Add(15999, 0, 0, new byte[] { 1 });
        h.History(true);
        Assert(h.Read(923)[0].SequenceEqual(revisedRecord) && !h.FileData.Ids.Contains(15999), "undo addition");
        h.History(true);
        Assert(h.Dirty.Count == 0 && h.Read(923)[0].SequenceEqual(old), "undo edit");
        h.History(false);
        Assert(h.Dirty.Count == 1 && h.Read(923)[0].SequenceEqual(revisedRecord), "redo edit");
        var rig = Rig.Walker();
        rig.Add("Side arm", 2, 11, 35, 22, 0);
        for (int i = rig.Nodes.Count; i < 63; i++)
            rig.Add("Socket", 0, 0, 0, 0, 0);
        while (rig.Keys.Count < 64)
            rig.Keys.Add(rig.Keys[0].Copy());
        var packed = rig.Encode();
        Assert(Rig.Decode(packed).Encode().SequenceEqual(packed), "rig roundtrip");
        File.WriteAllBytes(Path.Combine(output, "max.krg"), packed);
        File.WriteAllBytes(Path.Combine(output, "pose.krg"), Rig.Walker().Encode());
        var pba = Path.Combine(w.mod, "PBA");
        Directory.CreateDirectory(pba);
        File.WriteAllBytes(Path.Combine(pba, "pose.krg"), Rig.Walker().Encode());
        var suit = Path.Combine(pba, "suit.txt");
        File.WriteAllBytes(suit, PoseEditor.SuitProfile(suit, 1));
        Assert(PoseEditor.SuitProfile(suit, 1).SequenceEqual(File.ReadAllBytes(suit)), "suit roundtrip");
        w.Activate(true);
        Assert(w.ActiveMod == Path.GetFileName(w.mod), "active mod");
        for (int modelId = 0; modelId < 11; modelId++)
            using (var sprites = new SuitSprites(w, modelId, null))
            {
            }

        const string preserved = "Weapons = 10, 0, 11, 4 # keep original spacing\r\nequipment = 7";
        File.WriteAllText(suit, File.ReadAllText(suit).Replace("weapons=4,0,5,0\r\nequipment=0", preserved));
        using (var editor = new SuitEditor(w))
        {
            Screen(editor, "suit");
            var controls = editor.Controls.OfType<ComboBox>().OrderBy(c => c.Top).ToArray();
            Assert(controls.Length == 5 && !controls.Any(c => c.Items.Count == 18), "only anatomy and animation selectors");
            var nums = editor.Controls.OfType<NumericUpDown>().OrderBy(c => c.Top).ToArray();
            nums[0].Value = 45.3m;
            nums[1].Value = 5601;
            nums[2].Value = 1687.5m;
            editor.Controls.OfType<Button>().Single(b => b.Text == "Save to mod").PerformClick();
            var actual = SuitSpec.Read(File.ReadAllBytes(suit));
            Assert(actual.Kph == 45.3m && actual.ArmorPoints == 5601 && actual.EnergyUnits == 1687.5m, "exact suit UI save");
            Assert(File.ReadAllText(suit).Contains(preserved), "untouched game settings");
            Reject(() => new SuitSpec().Save(w, profileInput));
        }

        using (var f = new PoseEditor(w))
        {
            Screen(f, "pose");
            f.VerifySuitArt();
            f.VerifyTimeline();
            f.ClientSize = new Size(1350, 810);
            Screen(f, "posture-large");
            f.VerifySize();
        }

        using (var f = new MainWindow(new[] { w.root, w.mod }))
            Screen(f, "main");
        using (var f = new Window(w))
            Screen(f, "pilot");
        CheckAdditions(w);
        int entries = 0, models = 0, images = 0, sounds = 0, wire = 0, files = 0;
        foreach (var sub in new[]
        {
            "DATA",
            "SPEECH",
            ""
        }

        )
            foreach (string path in Directory.GetFiles(Path.Combine(w.root, sub), "*.RES"))
            {
                var a = new Archive(path, null);
                var r = a.FileData;
                var rebuilt = new Res(r.Build());
                files++;
                PaletteSet pal = null;
                foreach (int id in r.Ids)
                {
                    entries++;
                    Assert(r.Raw(id).SequenceEqual(rebuilt.Raw(id)), "archive " + path + ":" + id);
                    var table = a.Read(id);
                    for (int i = 0; i < table.Length; i++)
                    {
                        var b = table[i];
                        if (Catalog.Model(a, id))
                        {
                            var m = new Model(b);
                            if (m.Coordinates.Count > 0 && wire == 0)
                            {
                                using (var editor = new PointEditor(b, m))
                                {
                                    Screen(editor, "points");
                                    Assert(editor.Result.SequenceEqual(b), "preview preserves model");
                                }

                                Assert(m.Obj().Length > 50, "OBJ export");
                            }

                            models++;
                            if (!m.Summary.StartsWith("0 /"))
                            {
                                using (var view = m.Render(25))
                                {
                                }

                                wire++;
                            }
                        }

                        if (r.Kind(id) == 7 && b.Length > 32 && (b[26] == 1 || b[26] == 9))
                        {
                            var samples = Audio.Samples(b);
                            if (samples.Length > 0 && samples.Length <= 330750)
                                Assert(Audio.Samples(Audio.Voc(b, samples)).SequenceEqual(samples), "VOC");
                            sounds++;
                        }

                        if (r.Kind(id) == 2 || Catalog.Suit(a, id) && b.Length > 32 || a.Name.StartsWith("RESPLNT") && (id == 48 || id == 49))
                        {
                            if (pal == null)
                                pal = new PaletteSet(w, a, 0);
                            int angles = 1;
                            for (int angle = 0; angle < angles; angle++)
                            {
                                Picture pic;
                                try
                                {
                                    pic = new Picture(a, id, i, b, angle, pal);
                                }
                                catch (Exception e)
                                {
                                    throw new Exception(path + " " + id + " " + i + " " + angle, e);
                                }

                                angles = pic.Angles;
                                images++;
                                if (i == 0 && angle == 0 && (id == 1160 || id == 152 || id == 800 || id == 448 || id == 48 || id == 750 || id == 211))
                                {
                                    using (var img = pic.Render(pal.Colors))
                                    using (var stream = new MemoryStream())
                                    {
                                        img.Save(stream, ImageFormat.Png);
                                        stream.Position = 0;
                                        using (var png = new Bitmap(stream))
                                        {
                                            Assert(pic.Import(png, pal.Colors).SequenceEqual(b), "PNG roundtrip " + path + " " + id);
                                            using (var bmp = new Bitmap(png))
                                            {
                                                bmp.SetPixel(0, 0, bmp.GetPixel(0, 0).GetBrightness() < .5 ? Color.White : Color.Black);
                                                var changed = pic.Import(bmp, pal.Colors);
                                                Assert(!changed.SequenceEqual(b), "pixel edit");
                                                a.Replace(id, i, changed);
                                                var edited = new Picture(a, id, i, a.Read(id)[i], 0, pal);
                                                Assert(edited.Pixels[0] != pic.Pixels[0] && edited.Pixels.Skip(1).SequenceEqual(pic.Pixels.Skip(1)), "unrelated pixels");
                                                a.Replace(id, i, b);
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }

        Console.WriteLine("{0} archives, {1} resources, {2} images, {3} models ({4} previews), {5} VOC", files, entries, images, models, wire, sounds);
        var source = w.Source("DATA/RESSIM.RES");
        string dest = Path.Combine(w.dest, "DATA", "RESSIM.RES");
        var sim = new Archive(source, dest);
        var record = sim.Read(923)[4];
        Catalog.Fields(sim, 923, 4, record).First().Set(record, 123);
        sim.Replace(923, 4, record);
        string bak = sim.Apply(w.BackupRoot);
        Assert(Res.U(w.Data("SIM").Items(923)[4], 5) == 123, "weapon edit");
        bool blocked = false;
        try
        {
            sim.Apply(w.BackupRoot);
        }
        catch (InvalidDataException)
        {
            blocked = true;
        }

        Assert(blocked, "stale apply");
        sim = new Archive(dest, dest);
        sim.Restore(bak);
        sim.Apply(w.BackupRoot);
        Assert(w.Data("SIM").Raw(923).SequenceEqual(new Res(source).Raw(923)), "restore");
        var model = new Studio(w);
        var names = Studio.Bases.Select(k => Studio.TextOf(model.names[k + 1])).ToArray();
        names[0] = "Test pilot";
        model.Prepare(1, names, "Test", new[] { 31, 3, 90, 2, 3, 4, 5, 6, 7, 8 }, new Dictionary<int, byte[]>(), null);
        w.Commit(model.changes, model.originals);
        Assert(new Studio(w).Name(1) == names[0], "pilot edit");
        w.Undo();
        Assert(new Studio(w).Name(1) == model.Name(1), "pilot undo");
        Console.WriteLine("PASS");
    }
}

partial class PoseEditor
{
    public void VerifySize()
    {
        Res.Check(view.Width == 813 && view.Height == 620 && strip.Width == 813 && tree.Height == 411, "resizable posture workspace");
    }

    public void VerifySuitArt()
    {
        int original = suit.SelectedIndex;
        byte[] before = rig.Encode();
        for (int i = 0; i < SuitSpec.Models.Length; i++)
        {
            suit.SelectedIndex = i;
            Res.Check(suitModel == i && sprites != null && sprites.Parts == null, "stock suit selection");
            using (var torso = sprites.Template(0, 0, 0))
                Res.Check(torso.Width > 0, "stock torso");
        }
        int light = suit.FindStringExact("LightTest (mod)");
        Res.Check(light >= 0, "sibling mod found");
        suit.SelectedIndex = light;
        Res.Check(sprites.HasLights && suitModel == 1, "mod lights");
        suit.SelectedIndex = original;
        Res.Check(before.SequenceEqual(rig.Encode()) && !dirty, "art change preserves rig");
        var game = clips.Items.OfType<MotionChoice>().Where(c => c.Action >= 0).ToArray();
        Res.Check(game.Length == NativeMotion.Actions.Length + 5, "game animations and phases");
        var load = Controls.OfType<Button>().Single(b => b.Text == "Load");
        foreach (var c in game)
        {
            clips.SelectedItem = c;
            load.PerformClick();
            Res.Check(preset.StartsWith(c.Title + " (") && rig.Keys.Count > 0 && rig.Keys.Count <= 64, c.Title);
        }
        clips.SelectedIndex = clips.FindStringExact("Game - Walk");
        load.PerformClick();
    }

    public void VerifyTimeline()
    {
        Res.Check(timer.Enabled && rig.Keys.Count > 1, "Animation did not start");
        Res.Check(preset.StartsWith("Game - Walk") && rig.Keys.Count > 12, "Expected the game walk on open");
        rig = Rig.Gait(false);
        ResetRig();
        ghost.Checked = true;
        Stop();
        Seek(250);
        Res.Check(frame == 2 && head == 250 && key.SelectedIndex == 2, "scrub");
        motionPath.Checked = true;
        int x = rig.Keys[0].Ms * strip.Width / rig.Period;
        Res.Check(DividerAt(x) == 0, "hit timeline divider");
        int oldPeriod = rig.Period;
        BeginTiming(0, x);
        AdjustTiming(x + 8);
        AdjustTiming(x + 50);
        EndTiming();
        Res.Check(rig.Period == oldPeriod && rig.Keys[1].Ms == 20 && head == rig.Keys[0].Ms && undo.Count == 1, "retime with clamping");
        History(undo, redo);
        Res.Check(rig.Keys[0].Ms == 85 && rig.Keys[1].Ms == 85, "retime undo");
        camera.SelectedIndex = 2;
        Seek(42);
        // Offscreen WinForms windows do not always receive WM_PAINT.
        using (var image = new Bitmap(view.Width, view.Height))
            view.DrawToBitmap(image, view.ClientRectangle);
        var wrist = Point.Round(screen[9]);
        autoKey.Checked = solve.Checked = true;
        joint = 8;
        Press(view, new MouseEventArgs(MouseButtons.Left, 1, wrist.X, wrist.Y, 0));
        MoveJoint(new MouseEventArgs(MouseButtons.Left, 1, wrist.X + 5, wrist.Y - 8, 0), Keys.None);
        FinishDrag();
        Res.Check(rig.Keys.Count == 13 && frame == 1 && head == 42, "drag inserts one timed key");
        History(undo, redo);
        Res.Check(rig.Keys.Count == 12, "drag and key undo together");
        autoKey.Checked = solve.Checked = false;
        int total = rig.Period;
        Seek(42);
        InsertAtCursor();
        Res.Check(rig.Keys.Count == 13 && rig.Period == total && TimeAtKey() == 42, "key at playhead");
        History(undo, redo);
        int original = rig.Keys.Count;
        Duplicate();
        Res.Check(rig.Keys.Count == original + 1, "duplicate key");
        History(undo, redo);
        Res.Check(rig.Keys.Count == original, "undo key");
        History(redo, undo);
        Res.Check(rig.Keys.Count == original + 1, "redo key");
        StepKey(-1);
        Res.Check(head == TimeAtKey(), "step key");
        Toggle();
        System.Threading.Thread.Sleep(50);
        Application.DoEvents();
        Res.Check(timer.Enabled && head != start, "paused clock");
        Stop();
        dirty = false;
        NewAnimation();
        Res.Check(!timer.Enabled && frame == 1 && rig.Keys.Count == 2 && rig.Keys[0].Offsets[2].SequenceEqual(rig.Keys[1].Offsets[2]), "new animation");
        using (var before = new Bitmap(view.Width, view.Height))
        using (var after = new Bitmap(view.Width, view.Height))
        {
            var other = rig.Keys[1].Offsets[15].ToArray();
            foreach (int mode in new[] { 2, 4, 0 })
            {
                camera.SelectedIndex = mode;
                tree.SelectedIndex = 8;
                view.DrawToBitmap(before, view.ClientRectangle);
                var a = screen[9];
                Press(view, new MouseEventArgs(MouseButtons.Left, 1, (int)a.X, (int)a.Y, 0));
                MoveJoint(new MouseEventArgs(MouseButtons.Left, 1, (int)a.X + 22, (int)a.Y - 14, 0), Keys.None);
                FinishDrag();
                view.DrawToBitmap(after, view.ClientRectangle);
                Res.Check(joint == 8 && Math.Abs(screen[9].X - a.X - 22) < 2 && Math.Abs(screen[9].Y - a.Y + 14) < 2, "left wrist drag in view " + mode);
                Res.Check(rig.Keys[1].Offsets[15].SequenceEqual(other), "right wrist stays put");
                FlipView();
                Res.Check(mode == 0 || camera.SelectedIndex == 6 - mode, "flip side");
            }
            showBones.Checked = ghost.Checked = motionPath.Checked = false;
            Seek(0);
            view.DrawToBitmap(before, view.ClientRectangle);
            Seek(200);
            view.DrawToBitmap(after, view.ClientRectangle);
            int changed = 0;
            for (int y = 40; y < view.Height - 40; y += 2)
                for (int x1 = 0; x1 < view.Width; x1 += 2)
                    if (before.GetPixel(x1, y) != after.GetPixel(x1, y)) changed++;
            Res.Check(changed > 30, "animated sprite pixels without the skeleton");
            showBones.Checked = true;
        }
        var beforeMirror = rig.Encode();
        liveMirror.Checked = true;
        xyz[0].Value = -22;
        Res.Check(rig.Keys[1].Offsets[15][0] == 22, "live mirrored offset field");
        History(undo, redo);
        Res.Check(beforeMirror.SequenceEqual(rig.Encode()), "undo mirrored field");
        camera.SelectedIndex = 2;
        solve.Checked = true;
        using (var image = new Bitmap(view.Width, view.Height))
            view.DrawToBitmap(image, view.ClientRectangle);
        wrist = Point.Round(screen[9]);
        Press(view, new MouseEventArgs(MouseButtons.Left, 1, wrist.X, wrist.Y, 0));
        MoveJoint(new MouseEventArgs(MouseButtons.Left, 1, wrist.X + 7, wrist.Y - 12, 0), Keys.None);
        foreach (int i in new[] { 7, 8 })
        {
            var v = rig.Keys[1].Offsets[i];
            Res.Check(rig.Keys[1].Offsets[i + 7].SequenceEqual(new[] { -v[0], v[1], v[2] }), "live mirrored IK");
        }
        FinishDrag();
        History(undo, redo);
        Res.Check(beforeMirror.SequenceEqual(rig.Encode()), "undo both IK chains together");
        solve.Checked = false;
        autoKey.Checked = true;
        camera.SelectedIndex = 0;
        tree.SelectedIndex = 7;
        Seek(100);
        using (var image = new Bitmap(view.Width, view.Height))
            view.DrawToBitmap(image, view.ClientRectangle);
        var elbow = Point.Round(screen[8]);
        Press(view, new MouseEventArgs(MouseButtons.Left, 1, elbow.X, elbow.Y, 0));
        MoveJoint(new MouseEventArgs(MouseButtons.Left, 1, elbow.X + 12, elbow.Y - 5, 0), Keys.Control);
        FinishDrag();
        Res.Check(rig.Keys.Count == 3 && head == 100 && frame == 1, "mirrored rotation adds a single auto key");
        foreach (int i in new[] { 7, 8 })
        {
            var v = rig.Keys[1].Offsets[i];
            Res.Check(rig.Keys[1].Offsets[i + 7].SequenceEqual(new[] { -v[0], v[1], v[2] }), "live mirrored branch rotation");
        }
        History(undo, redo);
        Res.Check(beforeMirror.SequenceEqual(rig.Encode()), "undo live mirror and auto key together");
        autoKey.Checked = liveMirror.Checked = false;
        var mirror = Controls.OfType<Button>().Single(b => b.Text == "Mirror...");
        mirror.ContextMenuStrip.Items[0].PerformClick();
        var left = rig.Keys[1].Offsets[8];
        Res.Check(rig.Keys[1].Offsets[15].SequenceEqual(new[] { -left[0], left[1], left[2] }) &&
            !beforeMirror.SequenceEqual(rig.Encode()), "mirror menu updates the right wrist");
        History(undo, redo);
        Res.Check(beforeMirror.SequenceEqual(rig.Encode()), "undo the entire mirror in one step");
        History(redo, undo);
        motionPath.Checked = true;
        tree.SelectedIndex = 8;
        PlayOnce();
        Res.Check(once && timer.Enabled && head == 0, "single playback starts at zero");
        System.Threading.Thread.Sleep(470);
        Application.DoEvents();
        Res.Check(!timer.Enabled && head == 0 && !once, "single playback returns to first key");
        dirty = false;
    }
}
