using System;
using System.IO;
using System.Linq;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;
using System.Collections.Generic;
using System.Windows.Forms;

// One .kgl per PNG. Pixels are palette indices; zero preserves the base sprite.
class SuitLights : IDisposable
{
    public readonly int Width, Height;
    public int Interval = 250;
    public List<byte[]> Frames = new List<byte[]>();
    readonly Bitmap[] cache = new Bitmap[8];
    readonly Color[] palette;
    public const int Budget = 8388608;
    public SuitLights(Image image, Color[] colors)
    {
        Width = image.Width;
        Height = image.Height;
        palette = colors;
        Frames.Add(new byte[Width * Height]);
    }

    public static string PathFor(string png)
    {
        return Path.ChangeExtension(png, ".kgl");
    }

    public static SuitLights Read(string png, Image image, Color[] colors)
    {
        var lights = new SuitLights(image, colors);
        string path = PathFor(png);
        if (!File.Exists(path))
            return lights;
        using (var reader = new BinaryReader(File.OpenRead(path)))
        {
            Res.Check(reader.ReadUInt32() == 0x314C474B && reader.ReadUInt16() == lights.Width && reader.ReadUInt16() == lights.Height, "Light layer dimensions do not match " + Path.GetFileName(png));
            int count = reader.ReadUInt16();
            lights.Interval = reader.ReadUInt16();
            int size = lights.Width * lights.Height;
            Res.Check(count >= 1 && count <= 8 && lights.Interval >= 20 && lights.Interval <= 10000 && reader.BaseStream.Length == 12L + count * size, "Invalid light animation.");
            lights.Frames.Clear();
            for (int i = 0; i < count; i++)
                lights.Frames.Add(reader.ReadBytes(size));
        }

        return lights;
    }

    public byte[] Encode()
    {
        Res.Check(Interval >= 20 && Interval <= 10000 && Frames.Count >= 1 && Frames.Count <= 8 && Frames.All(f => f.Length == Width * Height), "Invalid light animation.");
        using (var m = new MemoryStream())
        using (var writer = new BinaryWriter(m))
        {
            writer.Write(0x314C474B);
            foreach (int n in new[]
            {
                Width,
                Height,
                Frames.Count,
                Interval
            }

            )
                writer.Write((ushort)n);
            foreach (var frame in Frames)
                writer.Write(frame);
            return m.ToArray();
        }
    }

    public void Save(Workspace ws, string png)
    {
        string path = PathFor(png);
        var bytes = Encode();
        long total = Directory.GetFiles(Path.GetDirectoryName(path), "*.kgl").Where(f => !f.Equals(path, StringComparison.OrdinalIgnoreCase)).Sum(f => Math.Max(0, new FileInfo(f).Length - 12));
        Res.Check(total + bytes.Length - 12 <= Budget, "This suit would exceed the 8 megapixel light animation limit.");
        ToolPanel.SaveAsset(ws, path, bytes);
    }

    public Bitmap At(long ms)
    {
        return Layer((int)(ms / Interval % Frames.Count));
    }

    public Bitmap Layer(int index)
    {
        if (cache[index] != null)
            return cache[index];
        var b = new Bitmap(Width, Height, PixelFormat.Format8bppIndexed);
        var pal = b.Palette;
        for (int i = 1; i < 256; i++)
            pal.Entries[i] = palette[i];
        pal.Entries[0] = Color.Transparent;
        b.Palette = pal;
        var data = b.LockBits(new Rectangle(0, 0, Width, Height), ImageLockMode.WriteOnly, b.PixelFormat);
        try
        {
            for (int y = 0; y < Height; y++)
                Marshal.Copy(Frames[index], y * Width, IntPtr.Add(data.Scan0, y * data.Stride), Width);
        }
        finally
        {
            b.UnlockBits(data);
        }

        return cache[index] = b;
    }

    public void Invalidate(int index)
    {
        if (cache[index] != null)
            cache[index].Dispose();
        cache[index] = null;
    }

    public void Dispose()
    {
        for (int i = 0; i < cache.Length; i++)
            Invalidate(i);
    }
}

class LightEditor : ToolPanel
{
    readonly SuitLights lights;
    readonly Image image;
    ComboBox frames;
    NumericUpDown color, interval, zoom;
    PictureBox canvas, swatch;
    Label status;
    Button play;
    Timer timer = new Timer();
    CheckBox dim;
    bool dirty;
    int selected;
    Point previous;
    List<byte[]> history = new List<byte[]>();
    public bool Remove;
    public LightEditor(Image source, SuitLights layer, Color[] palette, string name) : base("Animated lights - " + name, 864, 566)
    {
        lights = layer;
        image = source;
        var area = Put(new Panel { AutoScroll = true, BackColor = CanvasColor, BorderStyle = BorderStyle.FixedSingle }, 14, 55, 523, 451);
        canvas = new PictureBox
        {
            Cursor = Cursors.Cross
        };
        area.Controls.Add(canvas);
        LabelAt("Zoom", 8, 10, 61);
        zoom = Number(73, 15, 1, 48, Math.Max(1, Math.Min(32, Math.Min(500 / source.Width, 430 / source.Height))));
        zoom.Width = 64;
        zoom.ValueChanged += delegate
        {
            ResizeCanvas();
        };
        ResizeCanvas();
        dim = Put(new CheckBox { Text = "Dim base", Checked = true }, 154, 11, 112);
        dim.CheckedChanged += delegate
        {
            canvas.Invalidate();
        };
        Put(ActionButton("Undo stroke", UndoStroke), 277, 10, 123);
        Put(ActionButton("Clear frame", () =>
        {
            Stop();
            Remember();
            Array.Clear(Current, 0, Current.Length);
            Changed();
        }), 408, 10, 129);
        LabelAt("Light frame", 548, 10, 113);
        frames = Choice(new[] { "1" }, 665, 15, 87);
        frames.SelectedIndexChanged += delegate
        {
            if (frames.SelectedIndex < 0)
                return;
            selected = frames.SelectedIndex;
            history.Clear();
            canvas.Invalidate();
        };
        play = Put(ActionButton("Play", () =>
        {
            if (timer.Enabled)
                Stop();
            else
            {
                timer.Start();
                play.Text = "Pause";
            }
        }), 761, 10, 88);
        timer.Tick += delegate
        {
            frames.SelectedIndex = (selected + 1) % lights.Frames.Count;
        };
        Put(ActionButton("Add blank", () => Add(false)), 554, 55, 94);
        Put(ActionButton("Duplicate", () => Add(true)), 654, 55, 94);
        Put(ActionButton("Remove", () =>
        {
            Stop();
            Res.Check(lights.Frames.Count > 1, "Use Remove lights to delete the whole animation.");
            lights.Frames.RemoveAt(selected);
            Rebuild(Math.Min(selected, lights.Frames.Count - 1));
            dirty = true;
        }), 754, 55, 95);
        LabelAt("Time per frame (ms)", 548, 99, 184);
        interval = Number(749, 104, 20, 10000, lights.Interval);
        timer.Interval = lights.Interval;
        interval.ValueChanged += delegate
        {
            dirty = true;
            timer.Interval = lights.Interval = (int)interval.Value;
        };
        LabelAt("Paint color", 548, 143, 102);
        color = Number(658, 148, 1, 247, 29);
        swatch = Put(new PictureBox { BorderStyle = BorderStyle.FixedSingle }, 770, 148, 79, 24);
        var table = Put(new PictureBox { Cursor = Cursors.Hand }, 556, 189, 288, 192);
        table.Paint += (s, e) =>
        {
            for (int i = 1; i <= 247; i++)
                using (var brush = new SolidBrush(palette[i]))
                    e.Graphics.FillRectangle(brush, i % 16 * 18, i / 16 * 12, 17, 11);
            int k = (int)color.Value;
            e.Graphics.DrawRectangle(Pens.White, k % 16 * 18, k / 16 * 12, 17, 11);
        };
        table.MouseDown += (s, e) =>
        {
            int k = e.X / 18 + 16 * (e.Y / 12);
            if (k >= 1 && k <= 247)
                color.Value = k;
        };
        color.ValueChanged += delegate
        {
            swatch.BackColor = palette[(int)color.Value];
            table.Invalidate();
        };
        swatch.BackColor = palette[(int)color.Value];
        LabelAt("Left-drag to paint. Right-drag to erase. Add a blank frame for a blink, or duplicate and recolor to make a pulse. Colors use the current planet palette.", 548, 389, 309, 116);
        status = LabelAt("", 8, 516, 310);
        Put(ActionButton("Remove lights", () =>
        {
            if (!Yes("Back up and remove this sprite's light animation?"))
                return;
            Remove = true;
            dirty = false;
            DialogResult = DialogResult.OK;
        }), 326, 519, 144);
        CancelButton = Put(ActionButton("Cancel", () => DialogResult = DialogResult.Cancel), 575, 519, 110);
        Put(ActionButton("Save to mod", () =>
        {
            Res.Check(lights.Frames.Any(f => f.Any(v => v != 0)), "Paint at least one light or use Remove lights.");
            dirty = false;
            DialogResult = DialogResult.OK;
        }), 695, 519, 154);
        FormClosing += (s, e) =>
        {
            if (dirty && !Yes("Discard unsaved lights?"))
                e.Cancel = true;
        };
        canvas.Paint += (s, e) =>
        {
            var g = e.Graphics;
            g.InterpolationMode = InterpolationMode.NearestNeighbor;
            g.PixelOffsetMode = PixelOffsetMode.Half;
            g.DrawImage(image, canvas.ClientRectangle);
            if (dim.Checked)
                using (var brush = new SolidBrush(Color.FromArgb(140, 0, 0, 0)))
                    g.FillRectangle(brush, canvas.ClientRectangle);
            g.DrawImage(lights.Layer(selected), canvas.ClientRectangle);
        };
        canvas.MouseDown += (s, e) =>
        {
            if (e.Button != MouseButtons.Left && e.Button != MouseButtons.Right)
                return;
            Stop();
            Remember();
            previous = Pixel(e);
            PaintTo(previous, e.Button);
        };
        canvas.MouseMove += (s, e) =>
        {
            if (canvas.Capture && (e.Button == MouseButtons.Left || e.Button == MouseButtons.Right))
                PaintTo(Pixel(e), e.Button);
        };
        Rebuild(0);
    }

    void ResizeCanvas()
    {
        canvas.Size = new Size(image.Width * (int)zoom.Value, image.Height * (int)zoom.Value);
        canvas.Invalidate();
    }

    void Stop()
    {
        timer.Stop();
        play.Text = "Play";
    }

    void Rebuild(int k)
    {
        lights.Dispose();
        frames.Items.Clear();
        for (int i = 0; i < lights.Frames.Count; i++)
            frames.Items.Add((i + 1) + " of " + lights.Frames.Count);
        frames.SelectedIndex = k;
        status.Text = image.Width + " × " + image.Height + " pixels    /    Up to 8 light frames";
    }

    void Add(bool copy)
    {
        Stop();
        Res.Check(lights.Frames.Count < 8, "All eight frames are in use.");
        lights.Frames.Insert(selected + 1, copy ? (byte[])Current.Clone() : new byte[Current.Length]);
        Rebuild(selected + 1);
        dirty = true;
    }

    byte[] Current
    {
        get
        {
            return lights.Frames[selected];
        }
    }

    void Remember()
    {
        history.Add((byte[])Current.Clone());
        if (history.Count > Math.Min(32, 8388608 / Current.Length))
            history.RemoveAt(0);
    }

    void Changed()
    {
        dirty = true;
        lights.Invalidate(selected);
        canvas.Invalidate();
    }

    void UndoStroke()
    {
        Stop();
        if (history.Count == 0)
            return;
        lights.Frames[selected] = history.Last();
        history.RemoveAt(history.Count - 1);
        Changed();
    }

    Point Pixel(MouseEventArgs e)
    {
        return new Point(Math.Max(0, Math.Min(image.Width - 1, e.X / (int)zoom.Value)), Math.Max(0, Math.Min(image.Height - 1, e.Y / (int)zoom.Value)));
    }

    void PaintTo(Point end, MouseButtons button)
    {
        int dx = end.X - previous.X, dy = end.Y - previous.Y, n = Math.Max(1, Math.Max(Math.Abs(dx), Math.Abs(dy)));
        for (int i = 0; i <= n; i++)
            Current[(previous.Y + dy * i / n) * image.Width + previous.X + dx * i / n] = button == MouseButtons.Right ? (byte)0 : (byte)color.Value;
        previous = end;
        Changed();
    }

    protected override void Dispose(bool disposing)
    {
        if (disposing)
            timer.Dispose();
        base.Dispose(disposing);
    }
}
