using System;
using System.IO;
using System.Linq;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Collections.Generic;
using System.Windows.Forms;

// KPR2 extends the twelve KPR1 fields. Art is stored with the round so
// duplicating, renaming or sharing a round never leaves a sprite behind.
class RoundStyle
{
    public int[] V =
    {
        63,
        0,
        0,
        0,
        4,
        12,
        240,
        80,
        0,
        0
    };
    public static readonly int[] Min =
    {
        50,
        0,
        0,
        0,
        0,
        1,
        40,
        20,
        0,
        0
    };
    public static readonly int[] Max =
    {
        500,
        30000,
        720,
        2000,
        250,
        64,
        2000,
        2000,
        1,
        17
    };
    public List<byte[]>[] Art =
    {
        new List<byte[]>(),
        new List<byte[]>()
    };
    public RoundStyle Copy()
    {
        var next = new RoundStyle();
        next.V = (int[])V.Clone();
        for (int i = 0; i < 2; i++)
            next.Art[i] = new List<byte[]>(Art[i]);
        return next;
    }

    public static RoundStyle Read(byte[] bytes)
    {
        if (bytes.Length == 60 && bytes[3] == '1')
            return null;
        Res.Check(bytes.Length >= 84 && bytes[3] == '2', "Invalid custom projectile.");
        var style = new RoundStyle();
        for (int i = 0; i < 10; i++)
        {
            style.V[i] = Res.U(bytes, 60 + 2 * i);
            Res.Check(style.V[i] >= Min[i] && style.V[i] <= Max[i], "Invalid projectile flight settings.");
        }

        int offset = 84;
        for (int i = 0; i < 2; i++)
        {
            int count = Res.U(bytes, 80 + i * 2);
            Res.Check(count <= 8 && offset + 1024 * count <= bytes.Length, "Invalid projectile frame count.");
            for (int k = 0; k < count; k++, offset += 1024)
                style.Art[i].Add(Res.Cut(bytes, offset, 1024));
        }

        Res.Check(offset == bytes.Length, "Unexpected projectile data.");
        return style;
    }

    public static byte[] Encode(string name, int[] values, RoundStyle style)
    {
        byte[] basic = Arsenal.Encode(name, true, values);
        if (style == null)
            return basic;
        basic[3] = (byte)'2';
        using (var m = new MemoryStream())
        using (var writer = new BinaryWriter(m))
        {
            writer.Write(basic);
            foreach (int v in style.V)
                writer.Write(checked((ushort)v));
            foreach (var track in style.Art)
                writer.Write((ushort)track.Count);
            foreach (var frame in style.Art.SelectMany(t => t))
                writer.Write(frame);
            var result = m.ToArray();
            Arsenal.Decode(result, true);
            return result;
        }
    }

    public static Bitmap ImageOf(byte[] pixels, Color[] palette)
    {
        var b = new Bitmap(32, 32);
        for (int i = 0; i < 1024; i++)
            if (pixels[i] != 0)
                b.SetPixel(i % 32, i / 32, palette[pixels[i]]);
        return b;
    }

    public static byte[] Import(Image source, Color[] palette)
    {
        var pixels = new byte[1024];
        using (var b = new Bitmap(32, 32))
        {
            using (var g = Graphics.FromImage(b))
            {
                float ratio = 32f / Math.Max(source.Width, source.Height);
                g.InterpolationMode = InterpolationMode.NearestNeighbor;
                g.PixelOffsetMode = PixelOffsetMode.Half;
                g.DrawImage(source, (32 - source.Width * ratio) / 2, (32 - source.Height * ratio) / 2, source.Width * ratio, source.Height * ratio);
            }

            for (int i = 0; i < pixels.Length; i++)
            {
                var color = b.GetPixel(i % 32, i / 32);
                if (color.A < 128)
                    continue;
                int best = Int32.MaxValue;
                for (int j = 1; j < 248; j++)
                {
                    Color other = palette[j];
                    if (other.A == 0)
                        continue;
                    int r = color.R - other.R, g = color.G - other.G, blue = color.B - other.B;
                    int diff = 2 * r * r + 3 * g * g + blue * blue;
                    if (diff >= best)
                        continue;
                    pixels[i] = (byte)j;
                    best = diff;
                }
            }
        }

        Res.Check(pixels.Any(v => v > 0), "Draw at least one visible pixel.");
        return pixels;
    }
}

class RoundEditor : ToolPanel
{
    public readonly RoundStyle Style;
    readonly Color[] palette;
    ComboBox track, frame;
    PictureBox canvas;
    Label info;
    Timer timer = new Timer();
    Button play;
    bool dirty;
    List<byte[]> Frames
    {
        get
        {
            return Style.Art[track.SelectedIndex];
        }
    }

    public RoundEditor(Workspace ws, RoundStyle current, int mode, Color[] colors) : base("Projectile flight and artwork", 850, 563)
    {
        Style = current == null ? new RoundStyle() : current.Copy();
        palette = colors;
        string[] labels =
        {
            "Collision radius (mm)",
            "Airburst fuse (ms, 0 off)",
            "Tracking (degrees/s)",
            "Acceleration (m/s²)",
            "Trail length (m, 0 off)",
            "Sprite size (base pixels)",
            "Impact duration (ms)",
            "Flight frame time (ms)"
        };
        for (int i = 0; i < 8; i++)
        {
            int k = i;
            LabelAt(labels[i], 10, 11 + 42 * i, 228);
            var n = Number(244, 16 + 42 * i, RoundStyle.Min[i], RoundStyle.Max[i], Style.V[i]);
            n.Enabled = i >= 5 || i == 0 && mode != 3 || mode == 1;
            n.ValueChanged += delegate
            {
                Style.V[k] = (int)n.Value;
                dirty = true;
                UpdateTimer();
            };
        }

        var fade = Put(new CheckBox { Text = "Reduce damage over distance", Checked = Style.V[8] != 0, Enabled = mode <= 1 }, 16, 347, 330);
        fade.CheckedChanged += delegate
        {
            Style.V[8] = fade.Checked ? 1 : 0;
            dirty = true;
        };
        LabelAt("Impact sound", 10, 387, 139);
        var names = ws.Data("GAME").Items(366);
        var sound = Choice(Enumerable.Range(0, 18).Select(i => i == 0 ? "Silent" : Studio.TextOf(names[i])).ToArray(), 151, 393, 193);
        sound.SelectedIndex = Style.V[9];
        sound.SelectedIndexChanged += delegate
        {
            Style.V[9] = sound.SelectedIndex;
            dirty = true;
        };
        LabelAt("Tracking steers toward a live lock. The fuse starts after launch delay. Zero disables each effect.", 10, 431, 340, 78);
        track = Choice(new[] { "In flight", "Impact" }, 372, 16, 143);
        track.SelectedIndex = mode == 1 ? 0 : 1;
        track.Enabled = mode == 1;
        frame = Choice(new[] { "Default" }, 523, 16, 147);
        play = Put(ActionButton("Play", () =>
        {
            if (timer.Enabled)
                Stop();
            else
            {
                UpdateTimer();
                timer.Start();
                play.Text = "Pause";
            }
        }), 680, 11, 153);
        canvas = Put(new PictureBox { BackColor = CanvasColor }, 372, 60, 320, 320);
        canvas.Paint += (s, e) =>
        {
            if (frame.SelectedIndex < 0 || Frames.Count == 0)
                return;
            using (var image = RoundStyle.ImageOf(Frames[frame.SelectedIndex], palette))
            {
                e.Graphics.InterpolationMode = InterpolationMode.NearestNeighbor;
                e.Graphics.PixelOffsetMode = PixelOffsetMode.Half;
                e.Graphics.DrawImage(image, canvas.ClientRectangle);
            }
        };
        Put(ActionButton("Paint new...", () => PaintArt(true)), 702, 60, 131);
        Put(ActionButton("Edit pixels...", () => PaintArt(false)), 702, 102, 131);
        Put(ActionButton("Import PNGs...", Import), 702, 144, 131);
        Put(ActionButton("Duplicate", () =>
        {
            Stop();
            Res.Check(Frames.Count > 0 && Frames.Count < 8, "Choose a frame and leave one empty slot.");
            Frames.Insert(frame.SelectedIndex + 1, Frames[frame.SelectedIndex]);
            dirty = true;
            RefreshArt(frame.SelectedIndex + 1);
        }), 702, 186, 131);
        Put(ActionButton("Move earlier", () => MoveArt(-1)), 702, 228, 131);
        Put(ActionButton("Move later", () => MoveArt(1)), 702, 270, 131);
        Put(ActionButton("Remove", () =>
        {
            Stop();
            if (Frames.Count == 0)
                return;
            int k = frame.SelectedIndex;
            Frames.RemoveAt(k);
            dirty = true;
            RefreshArt(Math.Max(0, Math.Min(k, Frames.Count - 1)));
        }), 702, 312, 131);
        info = LabelAt("", 366, 387, 475, 101);
        track.SelectedIndexChanged += delegate
        {
            Stop();
            RefreshArt(0);
        };
        frame.SelectedIndexChanged += delegate
        {
            canvas.Invalidate();
        };
        timer.Tick += delegate
        {
            if (Frames.Count > 0)
                frame.SelectedIndex = (frame.SelectedIndex + 1) % Frames.Count;
        };
        CancelButton = Put(ActionButton("Cancel", () => DialogResult = DialogResult.Cancel), 532, 512, 130);
        Put(ActionButton("Apply to draft", () =>
        {
            dirty = false;
            DialogResult = DialogResult.OK;
        }), 672, 512, 161);
        FormClosing += (s, e) =>
        {
            if (dirty && !Yes("Discard flight and artwork changes?"))
                e.Cancel = true;
        };
        RefreshArt(0);
    }

    void Stop()
    {
        timer.Stop();
        play.Text = "Play";
    }

    void UpdateTimer()
    {
        timer.Interval = track.SelectedIndex == 0 ? Style.V[7] : Math.Max(1, Style.V[6] / Math.Max(1, Frames.Count));
    }

    void RefreshArt(int k)
    {
        frame.Items.Clear();
        if (Frames.Count == 0)
            frame.Items.Add("Default");
        for (int i = 0; i < Frames.Count; i++)
            frame.Items.Add("Frame " + (i + 1) + " of " + Frames.Count);
        frame.SelectedIndex = k;
        info.Text = (Frames.Count == 0 ? "Default effect. Paint a sprite or import PNGs. " : "") + "Up to 8 transparent 32 × 32 frames per track. Flight loops. Impact plays once over its duration. PNGs are fitted and mapped to game colors.";
        canvas.Invalidate();
    }

    void MoveArt(int delta)
    {
        Stop();
        int k = frame.SelectedIndex, next = k + delta;
        if (next < 0 || next >= Frames.Count)
            return;
        var art = Frames[k];
        Frames.RemoveAt(k);
        Frames.Insert(next, art);
        dirty = true;
        RefreshArt(next);
    }

    void PaintArt(bool add)
    {
        Stop();
        add |= Frames.Count == 0;
        Res.Check(!add || Frames.Count < 8, "All eight frames are in use.");
        using (var image = add ? new Bitmap(32, 32) : RoundStyle.ImageOf(Frames[frame.SelectedIndex], palette))
        using (var editor = new PixelEditor(image, true))
        {
            if (editor.ShowDialog(this) != DialogResult.OK)
                return;
            byte[] bytes = RoundStyle.Import(editor.Pixels, palette);
            if (add)
                Frames.Add(bytes);
            else
                Frames[frame.SelectedIndex] = bytes;
            dirty = true;
            RefreshArt(add ? Frames.Count - 1 : frame.SelectedIndex);
        }
    }

    void Import()
    {
        Stop();
        using (var d = new OpenFileDialog
        {
            Multiselect = true,
            Filter = "Transparent sprites|*.png",
            RestoreDirectory = true
        }

        )
        {
            if (d.ShowDialog(this) != DialogResult.OK)
                return;
            Res.Check(Frames.Count + d.FileNames.Length <= 8, "Up to eight frames per track.");
            var images = d.FileNames.OrderBy(f => f, StringComparer.OrdinalIgnoreCase).Select(f =>
            {
                using (var b = new Bitmap(f))
                    return RoundStyle.Import(b, palette);
            }).ToArray();
            int k = Frames.Count;
            Frames.AddRange(images);
            dirty = true;
            RefreshArt(k);
        }
    }

    protected override void Dispose(bool disposing)
    {
        if (disposing)
            timer.Dispose();
        base.Dispose(disposing);
    }
}
