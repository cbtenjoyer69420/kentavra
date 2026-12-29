using System;
using System.Drawing;
using System.Linq;
using System.Collections.Generic;

// Read static points and polygon records from the TN interpreter stream.
// No code execution, skeleton transforms, parameterized subobjects or lighting.
// src/3d/interp.c and src/game/render/drawobj.c
class Model
{
    readonly Dictionary<int, double[]> points = new Dictionary<int, double[]>();
    readonly List<int[]> faces = new List<int[]>();
    public readonly List<int> Textures = new List<int>();
    public Dictionary<int, int[]> Coordinates = new Dictionary<int, int[]>();
    public int Count;
    public string Summary
    {
        get
        {
            return points.Count + " / " + Count + " points    ·    " + faces.Count + " static faces";
        }
    }

    static double Coord(byte[] b, int i)
    {
        return Res.I(b, i) / 65536.0;
    }

    public Model(byte[] b)
    {
        Res.Check(b.Length >= 94, "Missing model header.");
        Count = Res.U(b, 66);
        int p = Res.I(b, 78);
        Res.Check(p >= 94 && p < b.Length && Count <= 1000, "No supported model stream.");
        for (int i = 0; i < b[73]; i++)
        {
            int t = 94 + b[71] * 16 + 10 * i;
            if (t + 10 <= p && b[t] == 0)
                Textures.Add(t + 2);
        }

        while (p + 6 <= b.Length)
        {
            int op = Res.U(b, p), k = Res.U(b, p + 2);
            if (op == 3)
            {
                int first = Res.U(b, p + 4);
                if (first + k > Count || p + 6 + k * 12 > b.Length)
                    break;
                p += 6;
                for (int i = 0; i < k; i++, p += 12)
                {
                    Coordinates[first + i] = new[]
                    {
                        p,
                        p + 4,
                        p + 8
                    };
                    points[first + i] = new[]
                    {
                        Coord(b, p),
                        Coord(b, p + 4),
                        Coord(b, p + 8)
                    };
                }
            }
            else if (op == 21 || op == 22)
            {
                if (k >= Count || p + 16 > b.Length)
                    break;
                Coordinates[k] = new[]
                {
                    p + 4,
                    p + 8,
                    p + 12
                };
                points[k] = new[]
                {
                    Coord(b, p + 4),
                    Coord(b, p + 8),
                    Coord(b, p + 12)
                };
                p += op == 21 ? 16 : 18;
            }
            else if (op >= 10 && op <= 15)
            {
                int from = Res.U(b, p + 4);
                if (k >= Count || !points.ContainsKey(from) || p + (op <= 12 ? 10 : 14) > b.Length)
                    break;
                var offsets = Coordinates[k] = new[]
                {
                    -1,
                    -1,
                    -1
                };
                offsets[op <= 12 ? op - 10 : op == 15 ? 1 : 0] = p + 6;
                if (op >= 13)
                    offsets[op == 13 ? 1 : 2] = p + 10;
                var v = (double[])points[from].Clone();
                v[op <= 12 ? op - 10 : op == 15 ? 1 : 0] += Coord(b, p + 6);
                if (op >= 13)
                    v[op == 13 ? 1 : 2] += Coord(b, p + 10);
                points[k] = v;
                p += op <= 12 ? 10 : 14;
            }
            else
                break;
        }

        // BSP branches may refer to the same face. Scan complete 0x33 records
        // and accept only known variants with the exact length and valid indices.
        for (; p + 34 <= b.Length; p++)
        {
            if (Res.U(b, p) != 0x33)
                continue;
            int length = Res.U(b, p + 2), type = Res.U(b, p + 28), n = Res.U(b, p + 30);
            if (type > 2 || n < 3 || n > 100 || length != 34 + n * (type == 2 ? 10 : 2) || p + length > b.Length)
                continue;
            int[] face = new int[n];
            for (int i = 0; i < n; i++)
                face[i] = Res.U(b, p + 32 + 2 * i);
            if (face.All(points.ContainsKey))
                faces.Add(face);
            p += length - 1;
        }
    }

    public byte[] Obj()
    {
        var text = new System.Text.StringBuilder("# Static geometry, X right Y forward Z up\n");
        var ids = points.Keys.OrderBy(k => k).ToList();
        foreach (int id in ids)
        {
            var p = points[id];
            text.AppendFormat(System.Globalization.CultureInfo.InvariantCulture, "v {0:R} {1:R} {2:R}\n", p[0], p[2], -p[1]);
        }

        foreach (var f in faces)
            text.AppendLine("f " + String.Join(" ", f.Select(i => (ids.IndexOf(i) + 1).ToString())));
        return System.Text.Encoding.ASCII.GetBytes(text.ToString());
    }

    public Bitmap Render(int angle, int selected = -1)
    {
        Res.Check(points.Count > 0, "No static vertices decoded.");
        double a = angle * Math.PI / 180;
        var xy = points.ToDictionary(pair => pair.Key, pair =>
        {
            var v = pair.Value;
            return new PointF((float)(v[0] * Math.Cos(a) + v[2] * Math.Sin(a)), (float)(v[1] * 0.94 + 0.34 * (v[2] * Math.Cos(a) - v[0] * Math.Sin(a))));
        });
        float x = xy.Values.Min(q => q.X), y = xy.Values.Min(q => q.Y);
        float w = xy.Values.Max(q => q.X) - x, h = xy.Values.Max(q => q.Y) - y;
        float s = Math.Min(740 / Math.Max(w, 0.001f), 440 / Math.Max(h, 0.001f));
        var b = new Bitmap(800, 500);
        using (var g = Graphics.FromImage(b))
        using (var pen = new Pen(Color.FromArgb(220, 188, 215, 241), 1.2f))
        {
            g.Clear(Color.FromArgb(54, 61, 70));
            g.SmoothingMode = System.Drawing.Drawing2D.SmoothingMode.AntiAlias;
            Func<int, PointF> project = i => new PointF(400 + (xy[i].X - x - w / 2) * s, 250 + (xy[i].Y - y - h / 2) * s);
            foreach (var face in faces)
                g.DrawPolygon(pen, face.Select(project).ToArray());
            foreach (int i in xy.Keys)
            {
                var q = project(i);
                g.FillEllipse(Brushes.White, q.X - 2, q.Y - 2, 4, 4);
                if (i == selected)
                    g.FillEllipse(Brushes.OrangeRed, q.X - 6, q.Y - 6, 12, 12);
            }
        }

        return b;
    }
}
