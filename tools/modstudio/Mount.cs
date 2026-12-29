using System;
using System.Drawing;
using System.Globalization;
using System.IO;
using System.Text;
using System.Collections.Generic;
using System.Linq;

// KWM1 is optional, between KWA1 and the optional KRG1 clip. The first
// sixteen joint numbers belong to the game, followed by the author rig.
class Mount
{
    public static readonly int[] Native =
    {
        8,
        9,
        8,
        6,
        4,
        2,
        0,
        10,
        12,
        14,
        7,
        5,
        3,
        1,
        11,
        13,
        15
    };
    public int[] V =
    {
        1,
        32,
        31,
        0,
        112,
        29,
        63,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0
    };
    public byte[] Pixels;
    public int[][] Vertices, Faces;
    public Mount Copy()
    {
        var m = (Mount)MemberwiseClone();
        m.V = (int[])V.Clone();
        return m;
    }

    public void Bind(Rig r, int node, bool native)
    {
        int parent = node == 0 ? 0 : r.Nodes[node - 1].Parent;
        V[1] = native ? Native[node] : 16 + node;
        V[2] = native ? Native[parent] : 16 + parent;
    }

    public void Check(Rig r)
    {
        int max = r == null ? 15 : 16 + r.Nodes.Count;
        Res.Check(V[1] <= max && V[2] <= max, "Select a valid attachment in Third person for this pose.");
    }

    public void Write(BinaryWriter w)
    {
        w.Write(Encoding.ASCII.GetBytes("KWM1"));
        foreach (int v in V)
            w.Write(checked((short)v));
        if (V[0] == 1)
            w.Write(Pixels);
        else
        {
            foreach (var point in Vertices)
                foreach (int v in point)
                    w.Write(checked((short)v));
            foreach (var face in Faces)
            {
                for (int i = 0; i < 3; i++)
                    w.Write(checked((ushort)face[i]));
                w.Write(checked((byte)face[3]));
            }
        }
    }

    public static Mount Read(byte[] data, ref int pos)
    {
        var m = new Mount();
        Res.Check(data.Length - pos >= 34, "Incomplete attachment header.");
        pos += 4;
        int[] v = m.V;
        for (int i = 0; i < 15; i++, pos += 2)
            v[i] = (short)Res.U(data, pos);
        int[] min =
        {
            1,
            0,
            0,
            0,
            5,
            0,
            0,
            -400,
            -400,
            -400,
            -180,
            -180,
            -180,
            0,
            0
        };
        int[] max =
        {
            2,
            79,
            79,
            1,
            400,
            100,
            100,
            400,
            400,
            400,
            180,
            180,
            180,
            512,
            1024
        };
        for (int i = 0; i < 15; i++)
            Res.Check(v[i] >= min[i] && v[i] <= max[i], "Invalid attachment field " + i);
        if (v[0] == 1)
        {
            Res.Check(v[13] == 0 && v[14] == 0, "Unexpected mesh in sprite.");
            m.Pixels = Res.Cut(data, pos, 15360);
            pos += 15360;
        }
        else
        {
            Res.Check(v[13] >= 3 && v[14] > 0 && data.Length - pos >= 6 * v[13] + 7 * v[14], "Invalid triangle mesh.");
            m.Vertices = new int[v[13]][];
            m.Faces = new int[v[14]][];
            foreach (var group in new[]
            {
                m.Vertices,
                m.Faces
            }

            )
            {
                bool tri = group == m.Faces;
                for (int i = 0; i < group.Length; i++)
                {
                    var row = group[i] = new int[tri ? 4 : 3];
                    for (int j = 0; j < 3; j++, pos += 2)
                    {
                        row[j] = (short)Res.U(data, pos);
                        Res.Check(tri ? row[j] >= 0 && row[j] < v[13] : Math.Abs(row[j]) <= 1000, "Invalid mesh data.");
                    }

                    if (tri)
                        row[3] = data[pos++];
                }
            }
        }

        return m;
    }

    public static Mount Starter(Color[] palette)
    {
        using (var b = new Bitmap(160, 96))
        {
            using (var g = Graphics.FromImage(b))
            {
                g.FillRectangle(Brushes.Black, 5, 35, 94, 26);
                g.FillRectangle(Brushes.Black, 90, 39, 67, 14);
                g.FillRectangle(Brushes.Black, 39, 58, 15, 21);
                g.FillRectangle(Brushes.DimGray, 8, 38, 86, 20);
                g.FillRectangle(Brushes.SlateGray, 60, 41, 94, 8);
                g.FillRectangle(Brushes.LightGray, 23, 37, 65, 4);
                g.FillRectangle(Brushes.Orange, 70, 48, 25, 6);
                g.FillRectangle(Brushes.DarkSlateGray, 143, 35, 14, 22);
                g.FillRectangle(Brushes.Gray, 35, 27, 35, 8);
            }

            return new Mount
            {
                Pixels = Arsenal.Import(b, palette)
            };
        }
    }

    public static Mount Obj(IEnumerable<string> lines, Color[] pal)
    {
        var points = new List<double[]>();
        var faces = new List<int[]>();
        foreach (var line in lines)
        {
            var t = line.Split('#')[0].Split((char[])null, StringSplitOptions.RemoveEmptyEntries);
            if (t.Length == 0)
                continue;
            if (t[0] == "v")
            {
                Res.Check(t.Length >= 4 && points.Count < 512, "Use at most 512 vertices with X, Y and Z.");
                var p = t.Skip(1).Take(3).Select(s => double.Parse(s, CultureInfo.InvariantCulture)).ToArray();
                Res.Check(p.All(n => Math.Abs(n) < 1e12), "Invalid OBJ vertex.");
                points.Add(p);
            }
            else if (t[0] == "f")
            {
                Res.Check(t.Length >= 4 && faces.Count + t.Length - 3 <= 1024, "Use up to 1024 triangles.");
                var ids = t.Skip(1).Select(s => int.Parse(s.Split('/')[0], CultureInfo.InvariantCulture)).Select(i => i < 0 ? points.Count + i : i - 1).ToArray();
                Res.Check(ids.All(i => i >= 0 && i < points.Count), "Face refers to a missing OBJ vertex.");
                for (int k = 2; k < ids.Length; k++)
                    faces.Add(new[] { ids[0], ids[k - 1], ids[k], 1 });
            }
        }

        Res.Check(points.Count >= 3 && faces.Count > 0, "OBJ needs vertices and faces.");
        var axes = new[]
        {
            0,
            1,
            2
        };
        var lo = axes.Select(i => points.Min(p => p[i])).ToArray();
        var hi = axes.Select(i => points.Max(p => p[i])).ToArray();
        double extent = axes.Max(i => hi[i] - lo[i]);
        Res.Check(extent > 1e-10, "Empty mesh.");
        var m = new Mount();
        m.Vertices = points.Select(p => axes.Select(i => (int)Math.Round(1000 * ((p[i] - lo[i]) - (hi[i] - lo[i]) * .5) / extent)).ToArray()).ToArray();
        m.Faces = faces.ToArray();
        foreach (var f in faces)
        {
            var a = m.Vertices[f[0]];
            var u = axes.Select(i => (double)m.Vertices[f[1]][i] - a[i]).ToArray();
            var v = axes.Select(i => (double)m.Vertices[f[2]][i] - a[i]).ToArray();
            var n = axes.Select(i => u[(i + 1) % 3] * v[(i + 2) % 3] - u[(i + 2) % 3] * v[(i + 1) % 3]).ToArray();
            double len = Math.Sqrt(n.Sum(x => x * x));
            Res.Check(len > 0, "Mesh contains a zero-area triangle after scaling.");
            double shade = 130 + (.4 * n[0] - .3 * n[1] + .8 * n[2]) * 105 / len;
            f[3] = Enumerable.Range(1, 175).OrderBy(i => Math.Abs(pal[i].R - shade) + Math.Abs(pal[i].G - shade) + Math.Abs(pal[i].B - shade)).First();
        }

        m.V[0] = 2;
        m.V[13] = points.Count;
        m.V[14] = faces.Count;
        m.V[6] = 50;
        return m;
    }
}
