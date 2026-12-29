using System;
using System.IO;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Collections.Generic;

// Read directional sprite banks from the player's own RESTNOBJ. The game
// stores the origin and end pixel in bytes 16..19 of each angle header.
class SuitSprites : IDisposable
{
    class Sprite
    {
        public Bitmap Image;
        public float X, Y, Length;
    }

    Dictionary<int, Sprite[]> slots = new Dictionary<int, Sprite[]>();
    readonly Dictionary<string, Bitmap> custom = new Dictionary<string, Bitmap>(StringComparer.OrdinalIgnoreCase);
    Bitmap Artwork(int art, double yaw, int time, ref bool mirror)
    {
        if (custom.Count == 0)
            return null;
        int joint = art & 15, part = joint == 9 ? 0 : joint < 8 ? joint / 2 : joint / 2 - 1;
        int angle = ((int)Math.Round(yaw * 4 / Math.PI)) & 7;
        for (int extra = art >= 16 ? 3 : 0; extra >= 0; extra -= 3)
            foreach (int side in joint == 9 ? new[]
            {
                0
            }

            : new[]
            {
                (joint & 1) == 0 ? 1 : 2,
                0
            }

            )
            {
                Bitmap first;
                if (!custom.TryGetValue(SpriteEditor.FileName(part, extra + side, angle, 1), out first))
                    continue;
                mirror = side == 0 && (joint & 1) == 0;
                int count = 1;
                while (count < 8 && custom.ContainsKey(SpriteEditor.FileName(part, extra + side, angle, count + 1)))
                    count++;
                return custom[SpriteEditor.FileName(part, extra + side, angle, 1 + (time / 100) % count)];
            }

        return null;
    }

    public SuitSprites(Workspace ws, int model, Archive staged)
    {
        string folder = Path.Combine(ws.mod, "PBA");
        if (Directory.Exists(folder))
        {
            long total = 0;
            foreach (string path in Directory.GetFiles(folder, "*.png"))
                using (var b = new Bitmap(path))
                {
                    total += (long)b.Width * b.Height;
                    if (b.Width <= 1024 && b.Height <= 1024 && total <= 8388608)
                        custom[Path.GetFileName(path)] = new Bitmap(b);
                }
        }

        const string name = "DATA/RESTNOBJ.RES";
        var a = staged != null && staged.Name == "RESTNOBJ" ? staged : new Archive(ws.Source(name), null);
        var colors = new PaletteSet(ws, a, 0);
        var skeleton = a.FileData.Raw(model == 6 || model == 7 || model == 9 ? 885 : 884);
        for (int j = 0; j < skeleton[1]; j++)
        {
            int offset = 20 + j * 16, art = skeleton[offset];
            int id = 800 + model * 7 + Res.I(skeleton, offset + 4);
            var data = a.Read(id)[0];
            if (data.Length < 32)
                continue;
            int count = Res.I(data, 0);
            Res.Check(count == 9 || count == 16, "Unexpected angle count in " + id);
            var bank = new Sprite[count];
            slots[art] = bank;
            for (int k = 0; k < bank.Length; k++)
            {
                int pos = Res.I(data, 13 + 4 * k);
                var pic = new Picture(a, id, 0, data, k, colors);
                var img = pic.Render(colors.Colors);
                bank[k] = new Sprite
                {
                    Image = img,
                    X = data[pos + 16],
                    Y = data[pos + 17],
                    Length = Math.Max(1, data[pos + 19] - data[pos + 17])
                };
            }
        }
    }

    Sprite Native(int art, double yaw, out bool mirror)
    {
        var bank = slots[art & 15];
        mirror = (art & 1) == 0;
        int k = (8 + (int)Math.Round(yaw * 8 / Math.PI)) & 15;
        if (mirror)
            k = (16 - k) & 15;
        if (k >= bank.Length)
        {
            k = 16 - k;
            mirror = !mirror;
        }

        return bank[k];
    }

    public Bitmap Template(int part, int side, int angle)
    {
        bool left = side == 1 || side == 4;
        int art = new[]
        {
            9,
            3,
            5,
            7,
            11,
            13
        }[part];
        if (left && part != 0)
            art--;
        bool mirror;
        var frame = Native(art, angle * Math.PI / 4, out mirror);
        var image = new Bitmap(frame.Image);
        if (mirror)
            image.RotateFlip(RotateFlipType.RotateNoneFlipX);
        return image;
    }

    public bool Draw(Graphics g, int art, double yaw, PointF a, PointF b, float scale, int time)
    {
        if (art == 0 || !slots.ContainsKey(art & 15))
            return false;
        bool mirror;
        var frame = Native(art, yaw, out mirror);
        var img = Artwork(art, yaw, time, ref mirror) ?? frame.Image;
        float dx = b.X - a.X, dy = b.Y - a.Y;
        float distance = (float)Math.Sqrt(dx * dx + dy * dy);
        if (distance < 1)
            return false;
        float across = scale * 2.5f * (mirror ? -1 : 1);
        PointF u = new PointF(dy / distance * across, -dx / distance * across);
        PointF v = new PointF(dx / frame.Length, dy / frame.Length);
        PointF origin = new PointF(a.X - u.X * frame.X - v.X * frame.Y, a.Y - u.Y * frame.X - v.Y * frame.Y);
        g.InterpolationMode = InterpolationMode.NearestNeighbor;
        g.PixelOffsetMode = PixelOffsetMode.Half;
        g.DrawImage(img, new[] { origin, new PointF(origin.X + frame.Image.Width * u.X, origin.Y + frame.Image.Width * u.Y), new PointF(origin.X + frame.Image.Height * v.X, origin.Y + frame.Image.Height * v.Y) });
        return true;
    }

    public void Dispose()
    {
        foreach (var b in custom.Values)
            b.Dispose();
        foreach (var bank in slots.Values)
            foreach (var sprite in bank)
                sprite.Image.Dispose();
    }
}
