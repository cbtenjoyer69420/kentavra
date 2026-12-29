using System;
using System.IO;
using System.Linq;
using System.Collections.Generic;
using System.Text;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Media;

class Res
{
    public static int U(byte[] b, int p)
    {
        return BitConverter.ToUInt16(b, p);
    }

    public static int I(byte[] b, int p)
    {
        return BitConverter.ToInt32(b, p);
    }

    public static byte[] Cut(byte[] b, int p, int n)
    {
        Check(p >= 0 && n >= 0 && n <= b.Length - p, "Invalid resource slice");
        var a = new byte[n];
        Buffer.BlockCopy(b, p, a, 0, n);
        return a;
    }

    public static void Check(bool ok, string msg)
    {
        if (!ok)
            throw new InvalidDataException(msg);
    }

    public string PathName;
    public byte[] original;
    class Entry
    {
        public int id, flags, len, type;
        public byte[] data;
    }

    List<Entry> entries = new List<Entry>();
    int start;
    Entry Find(int id)
    {
        var e = entries.FirstOrDefault(x => x.id == id);
        Check(e != null, "Missing resource " + id + " in " + PathName);
        return e;
    }

    // Edits replace payload arrays. Snapshot directory metadata while sharing
    // the unmodified compressed bytes, including the original file for backup.
    public Res Snapshot()
    {
        var r = (Res)MemberwiseClone();
        r.entries = entries.Select(e => new Entry { id = e.id, type = e.type, flags = e.flags, len = e.len, data = e.data }).ToList();
        return r;
    }

    public void Restore(Res source)
    {
        var copy = new Res(source.original);
        entries = copy.entries;
    }

    public int Kind(int id)
    {
        return Find(id).type;
    }

    public int Flags(int id)
    {
        return Find(id).flags;
    }

    public int Size(int id)
    {
        return Find(id).len;
    }

    public int[] Ids
    {
        get
        {
            return entries.Select(x => x.id).ToArray();
        }
    }

    public Res(string path) : this(File.ReadAllBytes(path))
    {
        PathName = path;
    }

    public Res(byte[] b)
    {
        original = b;
        Check(b.Length >= 134 && Encoding.ASCII.GetString(b, 0, 14) == "LG Res File v2", "Expected LG Res File v2.");
        int d = I(b, 124);
        Check(d >= 128 && d <= b.Length - 6, "Bad directory offset");
        int n = U(b, d), p = start = I(b, d + 2);
        Check(start >= 128 && d >= start && 10 * n <= b.Length - d - 6, "Bad directory");
        for (int j = 0; j < n; j++)
        {
            int a = d + 6 + j * 10, c = I(b, a + 6) & 0xffffff;
            Check(c <= d - p, "Invalid entry");
            entries.Add(new Entry { id = U(b, a), len = I(b, a + 2) & 0xffffff, flags = b[a + 5], type = b[a + 9], data = Cut(b, p, c) });
            p += (c + 3) & ~3;
        }
    }

    public byte[] Raw(int id)
    {
        var e = Find(id);
        if (e.flags == 1)
            return Expand(e.data, e.len);
        if (e.flags == 3)
        {
            int header = 6 + 4 * U(e.data, 0);
            Check(header <= e.len && header <= e.data.Length, "Invalid packed table");
            return Cut(e.data, 0, header).Concat(Expand(Cut(e.data, header, e.data.Length - header), e.len - header)).ToArray();
        }

        Check((e.flags & 1) == 0 && e.len == e.data.Length, "Unsupported compression " + id);
        return e.data;
    }

    public void Add(int id, int kind, int flags, byte[] data)
    {
        Check(id >= 10000 && id <= 15999 && !Ids.Contains(id), "Choose an unused mod ID from 10000 to 15999.");
        Check(entries.Count < 32767 && kind >= 0 && kind <= 255 && (flags & ~2) == 0, "Unsupported entry.");
        Check(data.Length > 0 && data.Length < 0x1000000, "Choose 1 to 16777215 bytes.");
        entries.Add(new Entry { id = id, type = kind, flags = flags, len = data.Length, data = data });
    }

    public void Put(int id, byte[] data)
    {
        Check(data.Length < 0x1000000, "Resource too large");
        var e = Find(id);
        e.data = data;
        e.flags &= ~1;
        e.len = data.Length;
    }

    public byte[][] Items(int id)
    {
        var b = Raw(id);
        int n = U(b, 0);
        Check((Find(id).flags & 2) != 0 && 6 + n * 4 <= b.Length && I(b, 2) == 6 + n * 4 && I(b, 2 + 4 * n) == b.Length, "Invalid table " + id);
        var parts = new byte[n][];
        for (int i = 0; i < n; i++)
        {
            int a = I(b, 2 + 4 * i);
            parts[i] = Cut(b, a, I(b, 6 + 4 * i) - a);
        }

        return parts;
    }

    public void Table(int id, byte[][] parts)
    {
        Put(id, Pack(parts));
    }

    public static byte[] Pack(byte[][] parts)
    {
        Check(parts.Length <= 32767 && 6L + 4L * parts.Length + parts.Sum(x => (long)x.Length) < 0x1000000, "Compound resource too large.");
        using (var m = new MemoryStream())
        using (var w = new BinaryWriter(m))
        {
            w.Write((ushort)parts.Length);
            int a = 6 + 4 * parts.Length;
            w.Write(a);
            foreach (var x in parts)
            {
                a += x.Length;
                w.Write(a);
            }

            foreach (var x in parts)
                w.Write(x);
            return m.ToArray();
        }
    }

    public byte[] Build()
    {
        using (var m = new MemoryStream())
        using (var w = new BinaryWriter(m))
        {
            w.Write(original, 0, start);
            foreach (var e in entries)
            {
                w.Write(e.data);
                while (m.Position % 4 != 0)
                    w.Write((byte)0);
            }

            int dir = (int)m.Position;
            w.Write((ushort)entries.Count);
            w.Write(start);
            foreach (var e in entries)
            {
                Check(e.len < 0x1000000, "Resource too large");
                w.Write((ushort)e.id);
                w.Write(e.len | (e.flags << 24));
                w.Write(e.data.Length | (e.type << 24));
            }

            m.Position = 124;
            w.Write(dir);
            byte[] result = m.ToArray();
            var check = new Res(result);
            for (int i = 0; i < entries.Count; i++)
                Check(check.entries[i].data.SequenceEqual(entries[i].data), "Rebuild mismatch");
            return result;
        }
    }

    // Fixed-width MSB-first LG LZW used by campaign saves.
    static byte[] Expand(byte[] b, int size)
    {
        var table = new byte[16384][];
        for (int i = 0; i < 256; i++)
            table[i] = new[]
            {
                (byte)i
            };
        int next = 256, pos = 0, bits = 0, word = 0;
        byte[] prev = null;
        using (var m = new MemoryStream())
        {
            while (m.Length < size)
            {
                while (bits < 14)
                {
                    word = (word << 8) | b[pos++];
                    bits += 8;
                }

                bits -= 14;
                int code = (word >> bits) & 16383;
                if (code == 16383)
                    break;
                if (code == 16382)
                {
                    next = 256;
                    prev = null;
                    continue;
                }

                Check(code < next || (code == next && prev != null), "Invalid LZW dictionary");
                var cur = code == next ? prev.Concat(new[] { prev[0] }).ToArray() : table[code];
                if (prev != null && next < 16382)
                    table[next++] = prev.Concat(new[] { cur[0] }).ToArray();
                m.Write(cur, 0, cur.Length);
                prev = cur;
            }

            Check(m.Length == size, "Invalid save size");
            return m.ToArray();
        }
    }
}

class Art : Res
{
    public Art(byte[] b) : base(b)
    {
    }

    public static Color[] Palette(Res r, int id, Res planet = null)
    {
        var b = r.Raw(id);
        int p = I(b, I(b, 2) + 24), start = U(b, p), count = U(b, p + 2);
        var colors = new Color[256];
        for (int i = 0; i < count; i++)
        {
            int a = p + 4 + i * 3;
            colors[start + i] = Color.FromArgb(b[a], b[a + 1], b[a + 2]);
        }

        if (planet != null)
        {
            b = planet.Raw(50);
            for (int i = 0; i < b.Length; i += 3)
                colors[256 - (b.Length - i) / 3] = Color.FromArgb(b[i], b[i + 1], b[i + 2]);
        }

        return colors;
    }

    public static byte[] Pixels(byte[] frame)
    {
        int size = checked(U(frame, 8) * U(frame, 10)), p = 28, k = 0;
        Check(size > 0 && size <= 4194304 && U(frame, 12) == U(frame, 8), "Unexpected image dimensions");
        if (frame[4] == 2 || frame[4] == 5)
            return Cut(frame, p, size);
        Check(frame[4] == 4, "Unexpected bitmap type");
        var dst = new byte[size];
        while (k < size)
        {
            int n = frame[p++], op = 1;
            if (n == 0)
            {
                op = 0;
                n = frame[p++];
            }
            else if (n == 128)
            {
                n = U(frame, p);
                p += 2;
                if (n == 0)
                    break;
                if (n >= 49152)
                {
                    op = 0;
                    n &= 16383;
                }
                else if (n >= 32768)
                    n &= 16383;
                else
                    op = 2;
            }
            else if (n > 128)
            {
                op = 2;
                n -= 128;
            }

            Check(k + n <= size, "Frame overflow");
            if (op == 1)
            {
                Buffer.BlockCopy(frame, p, dst, k, n);
                p += n;
            }

            if (op == 0)
            {
                byte v = frame[p++];
                for (int j = 0; j < n; j++)
                    dst[k + j] = v;
            }

            k += n;
        }

        return dst;
    }

    public static Bitmap Preview(byte[] f, Color[] pal)
    {
        int w = U(f, 8), h = U(f, 10);
        var pixels = Pixels(f);
        var b = new Bitmap(w, h);
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
                b.SetPixel(x, y, pal[pixels[y * w + x]]);
        return b;
    }

    public static byte[] ConvertImage(byte[] f, Color[] pal, Image src, bool hud, bool fit = false)
    {
        int w = U(f, 8), h = U(f, 10);
        Check(I(f, 24) == 0, "Embedded palette on pilot frame");
        // Both HUD resolutions occupy the same physical area on the display.
        float ratio = hud ? (w == 21 ? 21f / 27 : 58f / 82) : (float)w / h;
        float cw = Math.Min(src.Width, src.Height * ratio), ch = cw / ratio;
        using (var b = new Bitmap(w, h))
        using (var m = new MemoryStream())
        {
            using (var g = Graphics.FromImage(b))
            {
                g.Clear(Color.Black);
                g.InterpolationMode = InterpolationMode.HighQualityBicubic;
                if (fit)
                {
                    float imageRatio = (float)src.Width / src.Height;
                    int dw = Math.Max(1, (int)Math.Round(w * Math.Min(1f, imageRatio / ratio)));
                    int dh = Math.Max(1, (int)Math.Round(h * Math.Min(1f, ratio / imageRatio)));
                    var area = new Rectangle((w - dw) / 2, (h - dh) / 2, dw, dh);
                    g.DrawImage(src, area, 0, 0, src.Width, src.Height, GraphicsUnit.Pixel);
                }
                else
                {
                    g.DrawImage(src, new Rectangle(0, 0, w, h), (src.Width - cw) / 2, (src.Height - ch) / 2, cw, ch, GraphicsUnit.Pixel);
                }
            }

            var head = Cut(f, 0, 28);
            head[4] = 2;
            m.Write(head, 0, 28);
            var candidates = Enumerable.Range(1, 255).Where(i => pal[i].A != 0 && (!hud || i < 176)).ToArray();
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++)
                {
                    Color c = b.GetPixel(x, y);
                    int best = 0, dist = int.MaxValue;
                    foreach (int i in candidates)
                    {
                        Color a = pal[i];
                        int r = c.R - a.R, g = c.G - a.G, z = c.B - a.B, d = 2 * r * r + 3 * g * g + z * z;
                        if (d < dist)
                        {
                            dist = d;
                            best = i;
                        }
                    }

                    m.WriteByte((byte)best);
                }

            return m.ToArray();
        }
    }
}
