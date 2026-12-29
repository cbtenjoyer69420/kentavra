using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.Linq;
using System.Collections.Generic;
using System.Runtime.InteropServices;

class PaletteSet
{
    public Color[] Colors = Enumerable.Range(0, 256).Select(i => Color.FromArgb(i, i, i)).ToArray();
    public string Label = "Grayscale fallback";
    public void Patch(byte[] b, int pos)
    {
        int start = Res.U(b, pos), n = Res.U(b, pos + 2);
        // Some v1.09 frames (RESBASE 229) declare more colors than
        // fit in the palette. Read only complete, addressable entries.
        n = Math.Min(n, Math.Min(256 - start, (b.Length - pos - 4) / 3));
        Res.Check(n > 0, "Invalid palette");
        for (int i = 0; i < n; i++)
        {
            int p = pos + 4 + 3 * i;
            Colors[start + i] = Color.FromArgb(b[p], b[p + 1], b[p + 2]);
        }
    }

    public void Embedded(Res r, int id, int index)
    {
        var b = r.Raw(id);
        int pos = Res.I(b, Res.I(b, 2 + 4 * index) + 24);
        if (pos != 0)
        {
            Patch(b, pos);
            Label = "Embedded palette";
        }
    }

    public PaletteSet(Workspace ws, Archive a, int planet)
    {
        string name = a.Name;
        bool shell = name == "RESBASE" || name == "RESGAME" || name == "RESPTERM" || name == "RESCUSTM";
        Func<string, Res> read = key =>
        {
            if (name == "RES" + key)
                return a.FileData;
            string sibling = Path.Combine(Path.GetDirectoryName(a.PathName), "RES" + key + ".RES");
            if (ws != null && File.Exists(ws.Source("DATA/RES" + key + ".RES")))
                return ws.Data(key);
            return File.Exists(sibling) ? new Res(sibling) : null;
        };
        if (shell)
        {
            var game = read("GAME");
            if (game != null)
            {
                Embedded(game, 448, 0);
                Label = "Shell palette";
            }
        }
        else
        {
            var helm = read("HELMN");
            if (helm != null)
                Embedded(helm, 750, 0);
            var world = read("PLNT" + planet);
            if (world != null)
            {
                var rgb = world.Raw(50);
                Res.Check(rgb.Length % 3 == 0 && rgb.Length <= 768, "Invalid planet palette.");
                for (int i = 0; i < rgb.Length; i += 3)
                    Colors[256 - (rgb.Length - i) / 3] = Color.FromArgb(rgb[i], rgb[i + 1], rgb[i + 2]);
                Label = "Planet " + planet;
            }
        }
    }
}

// One editable native-resolution image. Keep anchors, flags, mip dimensions
// and index zero. RSD remains RSD even when the encoded length changes.
class Picture
{
    public int Width, Height, Angles = 1;
    public bool Transparent;
    public byte[] Pixels;
    readonly byte[] item;
    readonly int start, header, palette;
    readonly bool rsd;
    public Picture(Archive a, int id, int index, byte[] data, int angle, PaletteSet pal)
    {
        item = data;
        if (a.Name.StartsWith("RESPLNT") && (id == 48 || id == 49))
        {
            Width = Height = id == 48 ? 64 : 16;
            Res.Check(data.Length == Width * Height, "Unexpected tile size.");
            Pixels = data;
            return;
        }

        if (a.FileData.Kind(id) == 2)
        {
            header = 28;
            int pointer = Res.I(data, 24);
            if (pointer != 0)
            {
                var raw = a.FileData.Raw(id);
                palette = pointer - Res.I(raw, 2 + index * 4);
                Res.Check(palette >= 28 && palette < data.Length, "Palette is outside the frame.");
                pal.Embedded(a.FileData, id, index);
            }
        }
        else
        {
            Angles = Res.I(data, 0);
            Res.Check((Angles == 9 || Angles == 16) && angle >= 0 && angle < Angles, "No sprite bank.");
            start = Res.I(data, 13 + 4 * angle);
            header = 32;
        }

        Width = Res.U(data, start + 8);
        Height = Res.U(data, start + 10);
        Res.Check(Width > 0 && Height > 0 && (long)Width * Height <= 4194304 && Res.U(data, start + 12) == Width, "Unsupported bitmap dimensions.");
        Transparent = (data[start + 6] & 1) != 0 || header == 32;
        rsd = data[start + 4] == 4;
        Res.Check(rsd || data[start + 4] == 2 || data[start + 4] == 5, "Unknown pixel format.");
        Pixels = rsd ? Art.Pixels(data) : Res.Cut(data, start + header, Width * Height);
    }

    public Bitmap Render(Color[] colors)
    {
        var b = new Bitmap(Width, Height, PixelFormat.Format8bppIndexed);
        var palette = b.Palette;
        for (int i = 0; i < 256; i++)
            palette.Entries[i] = Transparent && i == 0 ? Color.Transparent : colors[i];
        b.Palette = palette;
        var d = b.LockBits(new Rectangle(0, 0, Width, Height), ImageLockMode.WriteOnly, b.PixelFormat);
        try
        {
            for (int y = 0; y < Height; y++)
                Marshal.Copy(Pixels, y * Width, IntPtr.Add(d.Scan0, y * d.Stride), Width);
        }
        finally
        {
            b.UnlockBits(d);
        }

        return b;
    }

    public byte[] Import(Bitmap b, Color[] colors)
    {
        Res.Check(b.Width == Width && b.Height == Height, "Use an image exactly " + Width + " × " + Height + " pixels.");
        var result = new byte[Pixels.Length];
        var cache = new Dictionary<int, byte>();
        for (int i = 0; i < result.Length; i++)
        {
            Color c = b.GetPixel(i % Width, i / Width);
            if (Transparent && c.A < 128)
                continue;
            int key = c.ToArgb();
            // Keep unpainted pixels even if multiple indices have the same RGB.
            if ((!Transparent || Pixels[i] != 0) && colors[Pixels[i]].ToArgb() == key)
            {
                result[i] = Pixels[i];
                continue;
            }

            byte best;
            if (!cache.TryGetValue(key, out best))
            {
                int dist = int.MaxValue;
                best = 0;
                for (int j = Transparent ? 1 : 0; j < 256; j++)
                {
                    Color q = colors[j];
                    int r = q.R - c.R, g = q.G - c.G, z = q.B - c.B, d = 2 * r * r + 3 * g * g + z * z;
                    if (d < dist)
                    {
                        dist = d;
                        best = (byte)j;
                        if (d == 0)
                            break;
                    }
                }

                cache[key] = best;
            }

            result[i] = best;
        }

        if (result.SequenceEqual(Pixels))
            return item;
        if (!rsd)
        {
            var copy = (byte[])item.Clone();
            result.CopyTo(copy, start + header);
            return copy;
        }

        using (var m = new MemoryStream())
        using (var w = new BinaryWriter(m))
        {
            w.Write(item, 0, 28);
            for (int i = 0; i < result.Length;)
            {
                bool zero = result[i] == 0;
                int n = 1;
                while (n < 127 && i + n < result.Length && (result[i + n] == 0) == zero)
                    n++;
                w.Write((byte)(zero ? 128 + n : n));
                if (!zero)
                    w.Write(result, i, n);
                i += n;
            }

            w.Write((byte)128);
            w.Write((ushort)0);
            if (palette != 0)
            {
                int offset = checked(Res.I(item, 24) + (int)m.Position - palette);
                w.Write(item, palette, item.Length - palette);
                m.Position = 24;
                w.Write(offset);
            }

            var encoded = m.ToArray();
            Res.Check(Art.Pixels(encoded).SequenceEqual(result), "Bitmap verification failed.");
            return encoded;
        }
    }
}
