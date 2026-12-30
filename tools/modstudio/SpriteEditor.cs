using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.Linq;
using System.Windows.Forms;

class SpriteEditor : ToolPanel
{
    static readonly string[] Parts =
    {
        "body",
        "foot",
        "shin",
        "thigh",
        "upper-arm",
        "forearm"
    };
    public static readonly string[] Views =
    {
        "front",
        "front-right",
        "right",
        "back-right",
        "back",
        "back-left",
        "left",
        "front-left"
    };
    static readonly string[] Sides =
    {
        "",
        "left-",
        "right-",
        "extra-",
        "extra-left-",
        "extra-right-"
    };
    public static string FileName(int part, int side, int direction, int frame)
    {
        return (part == 0 ? "" : Sides[side]) + Parts[part] + "-" + Views[direction] + (frame > 1 ? "-" + frame.ToString("00") : "") + ".png";
    }

    public static byte[] Encode(Bitmap b)
    {
        Res.Check(b.Width <= 1024 && b.Height <= 1024, "Maximum frame size is 1024 × 1024.");
        bool visible = false;
        for (int i = 0; i < b.Height && !visible; i++)
            for (int j = 0; j < b.Width; j++)
                if (b.GetPixel(j, i).A >= 16)
                {
                    visible = true;
                    break;
                }

        Res.Check(visible, "Empty frame. Include at least one visible pixel.");
        using (var m = new MemoryStream())
        {
            b.Save(m, ImageFormat.Png);
            return m.ToArray();
        }
    }

    public SpriteEditor(Workspace w) : base("Suit sprite frames   /   " + Path.GetFileName(w.mod), 814, 577)
    {
        string dir = Path.Combine(w.mod, "PBA");
        LabelAt("Directional sprites    /    8 angles, up to 8 frames each", 15, 9, 440);
        LabelAt("Template", 482, 9, 85);
        var model = Choice(new[] { "Scout", "Standard", "Heavy", "Heg scout", "Heg normal", "Heg heavy", "Clone 1", "Clone 2", "Clone 3", "Pirate", "Alternate" }, 573, 14, 220);
        model.SelectedIndex = SuitSpec.ModelFor(w);
        SuitSprites sprites = new SuitSprites(w, model.SelectedIndex, null);
        var part = Choice(Parts, 18, 54, 146);
        var side = Choice(new[] { "Both sides", "Left", "Right", "Extra pair", "Extra left", "Extra right" }, 175, 54, 146);
        var view = Choice(Views, 335, 54, 147);
        var frame = Choice(Enumerable.Range(1, 8).Select(i => "Frame " + i).ToArray(), 496, 54, 142);
        var pic = Put(new PictureBox { SizeMode = PictureBoxSizeMode.Zoom, BackColor = CanvasColor }, 18, 104, 460, 395);
        var label = LabelAt("", 487, 99, 304, 76);
        LabelAt("Import a 3D part for all eight views or add PNG frames for one view.", 487, 168, 304, 48);
        var palette = Arsenal.Palette(w);
        SuitLights overlay = null;
        var lightClock = System.Diagnostics.Stopwatch.StartNew();
        pic.Paint += (s, e) =>
        {
            if (overlay == null || pic.Image == null)
                return;
            float fit = Math.Min((float)pic.Width / pic.Image.Width, (float)pic.Height / pic.Image.Height);
            int width = (int)(pic.Image.Width * fit), height = (int)(pic.Image.Height * fit);
            e.Graphics.InterpolationMode = System.Drawing.Drawing2D.InterpolationMode.NearestNeighbor;
            e.Graphics.PixelOffsetMode = System.Drawing.Drawing2D.PixelOffsetMode.Half;
            e.Graphics.DrawImage(overlay.At(lightClock.ElapsedMilliseconds), (pic.Width - width) / 2, (pic.Height - height) / 2, width, height);
        };
        var repaint = new Timer
        {
            Interval = 32,
            Enabled = true
        };
        repaint.Tick += delegate
        {
            if (overlay != null && overlay.Frames.Count > 1)
                pic.Invalidate();
        };
        var timer = new Timer
        {
            Interval = 100
        };
        Func<int, string> file = k => Path.Combine(dir, FileName(part.SelectedIndex, side.SelectedIndex, view.SelectedIndex, k));
        Func<string> path = () => file(frame.SelectedIndex + 1);
        Action show = () =>
        {
            side.Enabled = part.SelectedIndex != 0;
            if (pic.Image != null)
            {
                pic.Image.Dispose();
                pic.Image = null;
            }

            if (overlay != null)
                overlay.Dispose();
            overlay = null;
            string p = path();
            if (File.Exists(p))
            {
                using (var b = new Bitmap(p))
                    pic.Image = new Bitmap(b);
                label.Text = Path.GetFileName(p) + "\n" + pic.Image.Width + " × " + pic.Image.Height;
                if (File.Exists(SuitLights.PathFor(p)))
                {
                    overlay = SuitLights.Read(p, pic.Image, palette);
                    label.Text += "\n" + overlay.Frames.Count + " light frames, " + overlay.Interval + " ms";
                }
            }
            else
            {
                if (frame.SelectedIndex == 0)
                {
                    pic.Image = sprites.Template(part.SelectedIndex, side.SelectedIndex, view.SelectedIndex, timer.Enabled ? SuitSprites.LightPhase : -1);
                    label.Text = Path.GetFileName(p) + "\n" + model.Text + " template (unsaved)";
                    if (sprites.HasLights && part.SelectedIndex == 0)
                        label.Text += "\nPlay previews lights. PNG saves one frame.";
                }
                else
                    label.Text = Path.GetFileName(p) + "\nEmpty";
            }
        };
        foreach (var c in new[]
        {
            part,
            side,
            view,
            frame
        }

        )
            c.SelectedIndexChanged += delegate
            {
                Guard(show);
            };
        model.SelectedIndexChanged += delegate
        {
            Guard(() =>
            {
                var next = new SuitSprites(w, model.SelectedIndex, null);
                sprites.Dispose();
                sprites = next;
                show();
            });
        };
        Put(ActionButton("Import 3D part...", () =>
        {
            timer.Stop();
            if (ModelPart.Import(this, w, part.SelectedIndex, side.SelectedIndex, frame.SelectedIndex + 1))
                show();
        }), 496, 220, 275);
        Put(ActionButton("Paint animated lights...", () =>
        {
            timer.Stop();
            string png = path(), mask = SuitLights.PathFor(png);
            Res.Check(pic.Image != null, "Choose a saved sprite or a frame 1 template first.");
            bool create = !File.Exists(png);
            using (var lights = SuitLights.Read(png, pic.Image, palette))
            using (var editor = new LightEditor(pic.Image, lights, palette, Path.GetFileName(png)))
            {
                if (editor.ShowDialog(this) != DialogResult.OK)
                    return;
                if (editor.Remove)
                {
                    if (File.Exists(mask))
                        Retire(w, mask);
                }
                else
                {
                    if (create)
                    {
                        if (!Yes("Create " + Path.GetFileName(png) + " from this template in your mod and save the lights?"))
                            return;
                        Workspace.CheckPath(dir);
                        Directory.CreateDirectory(dir);
                        long total = Directory.GetFiles(dir, "*.png").Sum(f =>
                        {
                            using (var b = new Bitmap(f))
                                return (long)b.Width * b.Height;
                        });
                        Res.Check(total + pic.Image.Width * pic.Image.Height <= 8388608, "This suit exceeds the 8 megapixel budget.");
                        Archive.NewFile(png, Encode((Bitmap)pic.Image));
                    }

                    try
                    {
                        lights.Save(w, png);
                    }
                    catch
                    {
                        if (create)
                            Retire(w, png);
                        throw;
                    }
                }
            }

            show();
        }), 496, 266, 275);
        Put(ActionButton("Edit pixels...", () =>
        {
            timer.Stop();
            Res.Check(pic.Image != null, "Choose the first frame or an existing PNG.");
            using (var editor = new PixelEditor(pic.Image, true))
            {
                if (editor.ShowDialog(this) != DialogResult.OK)
                    return;
                var bytes = Encode(editor.Pixels);
                if (!File.Exists(path()))
                {
                    long total = Directory.Exists(dir) ? Directory.GetFiles(dir, "*.png").Sum(f =>
                    {
                        using (var b = new Bitmap(f))
                            return (long)b.Width * b.Height;
                    }) : 0;
                    Res.Check(total + editor.Pixels.Width * editor.Pixels.Height <= 8388608, "This suit exceeds the 8 megapixel budget.");
                }

                if (!Yes("Save " + Path.GetFileName(path()) + " to this mod? Existing frames are backed up."))
                    return;
                SaveAsset(w, path(), bytes);
                show();
            }
        }), 496, 465, 133);
        Put(ActionButton("Export PNG...", () =>
        {
            timer.Stop();
            Res.Check(pic.Image != null, "Choose a frame first.");
            Export("PNG image|*.png", Path.GetFileName(path()), Encode((Bitmap)pic.Image));
        }), 637, 465, 134);
        Put(ActionButton("Play / stop", () =>
        {
            timer.Enabled = !timer.Enabled;
        }), 652, 50, 142);
        timer.Tick += delegate
        {
            if (frame.SelectedIndex == 0 && !File.Exists(file(1)) && sprites.HasLights)
            {
                Guard(show);
                return;
            }

            frame.SelectedIndex = frame.SelectedIndex == 7 || !File.Exists(file(frame.SelectedIndex + 2)) ? 0 : frame.SelectedIndex + 1;
        };
        Put(ActionButton("Add PNG frames", () =>
        {
            timer.Stop();
            using (var d = new OpenFileDialog
            {
                Multiselect = true,
                Filter = "PNG sprites|*.png",
                RestoreDirectory = true
            }

            )
            {
                if (d.ShowDialog(this) != DialogResult.OK)
                    return;
                var files = d.FileNames.OrderBy(f => f, StringComparer.OrdinalIgnoreCase).ToArray();
                int start = Enumerable.Range(1, 8).FirstOrDefault(i => !File.Exists(file(i)));
                Res.Check(start > 0 && start + files.Length <= 9 && !Enumerable.Range(start, files.Length).Any(i => File.Exists(file(i))), "Choose fewer frames or remove a frame first.");
                var bytes = files.Select(f =>
                {
                    using (var b = new Bitmap(f))
                        return Encode(b);
                }).ToArray();
                Workspace.CheckPath(dir);
                Directory.CreateDirectory(dir);
                long pixels = Directory.GetFiles(dir, "*.png").Sum(f =>
                {
                    using (var b = new Bitmap(f))
                        return (long)b.Width * b.Height;
                });
                foreach (var f in files)
                    using (var b = new Bitmap(f))
                        pixels += b.Width * b.Height;
                Res.Check(pixels <= 8 * 1024 * 1024, "This suit exceeds the 8 megapixel budget.");
                for (int k = 0; k < files.Length; k++)
                    Archive.NewFile(file(start + k), bytes[k]);
                frame.SelectedIndex = start - 1;
                show();
            }
        }, 215, true), 496, 326, 275);
        Put(ActionButton("Replace selected PNG", () =>
        {
            timer.Stop();
            Res.Check(File.Exists(path()), "Use Add PNG frames for empty slots.");
            var f = OpenPath("PNG sprites|*.png");
            if (f == null)
                return;
            using (var b = new Bitmap(f))
            {
                long pixels = Directory.GetFiles(dir, "*.png").Where(p => !p.Equals(path(), StringComparison.OrdinalIgnoreCase)).Sum(p =>
                {
                    using (var old = new Bitmap(p))
                        return (long)old.Width * old.Height;
                });
                Res.Check(pixels + (long)b.Width * b.Height <= 8 * 1024 * 1024, "This suit exceeds the 8 megapixel budget.");
                Res.Check(!File.Exists(SuitLights.PathFor(path())) || b.Size == pic.Image.Size, "Remove the lights before changing sprite dimensions.");
                SaveAsset(w, path(), Encode(b));
            }

            show();
        }), 496, 373, 275);
        Put(ActionButton("Remove last frame", () =>
        {
            timer.Stop();
            int last = Enumerable.Range(1, 8).LastOrDefault(i => File.Exists(file(i)));
            if (last > 0 && Yes("Back up and remove " + Path.GetFileName(file(last)) + "?"))
            {
                string mask = SuitLights.PathFor(file(last));
                if (File.Exists(mask))
                    Retire(w, mask);
                Retire(w, file(last));
                frame.SelectedIndex = Math.Max(0, last - 2);
                show();
            }
        }), 496, 420, 275);
        LabelAt("Export a suit from the PBA pose editor to this mod to use these frames in Mission Outfitting.", 14, 510, 778, 48);
        FormClosed += delegate
        {
            repaint.Dispose();
            if (overlay != null)
                overlay.Dispose();
            timer.Dispose();
            sprites.Dispose();
            if (pic.Image != null)
                pic.Image.Dispose();
        };
        show();
    }
}
