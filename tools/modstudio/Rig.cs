using System;
using System.IO;
using System.Linq;
using System.Text;
using System.Collections.Generic;

class Joint
{
    public string Name;
    public int Parent, Art;
}

class Key
{
    public int Ms = 180;
    public List<int[]> Offsets = new List<int[]>();
    public Key Copy()
    {
        return new Key
        {
            Ms = Ms,
            Offsets = Offsets.Select(v => (int[])v.Clone()).ToList()
        };
    }
}

partial class Rig
{
    // Art codes are the start joints in the native skeleton. +16 selects
    // the extra- art set and falls back to the same native model.
    public static readonly int[] Codes =
    {
        0,
        9,
        6,
        7,
        4,
        5,
        2,
        3,
        10,
        11,
        12,
        13,
        22,
        23,
        20,
        21,
        18,
        19,
        26,
        27,
        28,
        29
    };
    public static readonly string[] Parts =
    {
        "Anchor (hidden)",
        "Body",
        "Left thigh",
        "Right thigh",
        "Left shin",
        "Right shin",
        "Left foot",
        "Right foot",
        "Left upper arm",
        "Right upper arm",
        "Left forearm",
        "Right forearm",
        "Extra left thigh",
        "Extra right thigh",
        "Extra left shin",
        "Extra right shin",
        "Extra left foot",
        "Extra right foot",
        "Extra left upper arm",
        "Extra right upper arm",
        "Extra left forearm",
        "Extra right forearm"
    };
    public List<Joint> Nodes = new List<Joint>();
    public List<Key> Keys = new List<Key>
    {
        new Key()
    };
    public int Period
    {
        get
        {
            return Keys.Sum(f => f.Ms);
        }
    }

    public int Add(string name, int parent, int art, int x, int y, int z)
    {
        Res.Check(Nodes.Count < 63, "A rig can hold 63 attachments.");
        Nodes.Add(new Joint { Name = name, Parent = parent, Art = art });
        foreach (var frame in Keys)
            frame.Offsets.Add(new[] { x, y, z });
        return Nodes.Count;
    }

    public void Remove(int i)
    {
        Res.Check(Nodes.Count > 1 && !Nodes.Any(n => n.Parent == i + 1), "Remove or reattach the children first.");
        Nodes.RemoveAt(i);
        foreach (var k in Keys)
            k.Offsets.RemoveAt(i);
        foreach (var n in Nodes)
            if (n.Parent > i + 1)
                n.Parent--;
    }

    // Standard model 1. Width 40 and segment lengths 22,27,31,21,20,44
    // from the sprite headers. See biped_2817B0 for native body scaling.
    public static Rig Standard()
    {
        var r = new Rig();
        int spine = r.Add("Upper spine", 0, 0, 0, 0, 108);
        r.Add("Torso", spine, 9, 0, 0, -108);
        for (int j = 0; j < 2; j++)
        {
            int s = j == 0 ? -1 : 1;
            string label = j == 0 ? "Left " : "Right ";
            int hip = r.Add(label + "hip", 0, 0, s * 20, 0, 0);
            int knee = r.Add(label + "knee", hip, 6 + j, s * 6, 12, -74);
            int ankle = r.Add(label + "ankle", knee, 4 + j, s * 3, -12, -65);
            r.Add(label + "toe", ankle, 2 + j, 0, 42, -17);
            int shoulder = r.Add(label + "shoulder", spine, 0, s * 50, 0, -14);
            int elbow = r.Add(label + "elbow", shoulder, 10 + j, s * 7, -15, -49);
            r.Add(label + "wrist", elbow, 12 + j, -s * 5, 46, -18);
        }

        return r;
    }

    public Rig Copy()
    {
        return new Rig
        {
            Nodes = Nodes.Select(n => new Joint { Name = n.Name, Parent = n.Parent, Art = n.Art }).ToList(),
            Keys = Keys.Select(k => k.Copy()).ToList()
        };
    }

    // Editable approximation of BipedComputePose. Stance retreats linearly,
    // the other foot lifts on a parabola. Solve the knee in the Y/Z plane.
    public static Rig Gait(bool run)
    {
        var r = Standard();
        var rest = r.Keys[0];
        r.Keys.Clear();
        for (int i = 0; i < 12; i++)
        {
            var key = rest.Copy();
            r.Keys.Add(key);
            key.Ms = run ? 52 : 85;
            key.Offsets[0][1] = run ? 22 : 6;
            key.Offsets[1][1] = -key.Offsets[0][1];
            for (int side = 0; side < 2; side++)
            {
                double t = (i % 6) / 6.0;
                bool swing = (i / 6) == side;
                double y = (run ? 54 : 37) * (2 * t - 1) * (swing ? 1 : -1);
                double z = (run ? -127 : -134) + (swing ? (run ? 39 : 23) * 4 * t * (1 - t) : 0);
                var d = Math.Sqrt(y * y + z * z);
                var along = (75 * 75 - 66 * 66 + d * d) / (2 * d);
                var bend = Math.Sqrt(Math.Max(0, 75 * 75 - along * along));
                int j = 3 + 7 * side;
                var knee = key.Offsets[j];
                knee[1] = (int)Math.Round((along * y - bend * z) / d);
                knee[2] = (int)Math.Round((along * z + bend * y) / d);
                key.Offsets[j + 1][1] = (int)Math.Round(y) - knee[1];
                key.Offsets[j + 1][2] = (int)Math.Round(z) - knee[2];
                double angle = -y * .013;
                key.Offsets[j + 4][1] = (int)Math.Round(51 * Math.Sin(angle));
                key.Offsets[j + 4][2] = -(int)Math.Round(51 * Math.Cos(angle));
                angle += run ? 1.5 : 1.02;
                key.Offsets[j + 5][1] = (int)Math.Round(49 * Math.Sin(angle));
                key.Offsets[j + 5][2] = -(int)Math.Round(49 * Math.Cos(angle));
            }
        }

        return r;
    }

    public static Rig Walker()
    {
        var r = new Rig();
        int roof = r.Add("Hull mount", 0, 0, 0, 0, 85);
        r.Add("Hull", roof, 9, 0, 0, -108);
        for (int j = 0; j < 4; j++)
        {
            int s = j % 2 == 0 ? -1 : 1, f = j < 2 ? 1 : -1, art = (j < 2 ? 0 : 16) + j % 2;
            string label = (f > 0 ? "Front " : "Rear ") + (s < 0 ? "L" : "R");
            int hip = r.Add(label + " socket", 0, 0, 42 * s, 48 * f, 8);
            int knee = r.Add(label + " knee", hip, art + 6, 65 * s, 30 * f, 22);
            int foot = r.Add(label + " ankle", knee, art + 4, 39 * s, 16 * f, -148);
            r.Add(label + " toe", foot, art + 2, 12 * s, 26, -8);
        }

        for (int j = 0; j < 2; j++)
        {
            int s = j == 0 ? -1 : 1;
            string label = j == 0 ? "Left" : "Right";
            int baseId = r.Add(label + " shoulder", roof, 0, 52 * s, 22, -24);
            int elbow = r.Add(label + " elbow", baseId, 10 + j, 32 * s, 48, -38);
            r.Add(label + " claw", elbow, 12 + j, -14 * s, 67, 10);
        }

        for (int k = 1; k < 4; k++)
            r.Keys.Add(r.Keys[0].Copy());
        for (int k = 0; k < 4; k++)
            for (int j = 0; j < 4; j++)
            {
                var step = r.Keys[k].Offsets[4 + 4 * j];
                int phase = (k + (j == 0 || j == 3 ? 0 : 2)) % 4;
                step[1] += new[]
                {
                    -30,
                    0,
                    30,
                    0
                }[phase];
                if (phase == 1)
                    step[2] += 30;
            }

        return r;
    }

    public Key At(int ms)
    {
        var points = Sample(ms);
        var key = new Key();
        for (int i = 0; i < Nodes.Count; i++)
        {
            var p = points[Nodes[i].Parent];
            key.Offsets.Add(Enumerable.Range(0, 3).Select(j => (int)Math.Round(points[i + 1][j] - p[j])).ToArray());
        }

        return key;
    }

    // Authored starting points, using the same local offsets as authored KRG files.
    public static Rig Preset(string name)
    {
        if (name == "Walk" || name == "Run")
            return Gait(name == "Run");
        if (name == "Walker")
            return Walker();
        if (name == "Hold and recoil")
            return Motion.Stance(Motion.Starter(0).Values);
        var rig = Standard();
        if (name == "Standing pose")
            return rig;
        var rest = rig.Keys[0];
        rig.Keys.Clear();
        for (int i = 0; i < 8; i++)
        {
            var key = rest.Copy();
            var o = key.Offsets;
            double t = i * Math.PI / 4;
            int breath = (int)Math.Round(2 * Math.Sin(t));
            key.Ms = 320;
            if (name == "Hit reaction")
            {
                // Quick recoil, short overshoot and recovery. Keep both feet
                // planted and the lower end of the torso at the pelvis.
                double lean = new[] { 0, .68, 1, .76, .35, -.12, -.05, 0 }[i];
                key.Ms = new[] { 30, 35, 45, 45, 65, 70, 65, 25 }[i];
                double a = .34 * lean;
                o[0][1] = -(int)Math.Round(108 * Math.Sin(a));
                o[0][2] = (int)Math.Round(108 * Math.Cos(a));
                o[1][1] = -o[0][1];
                o[1][2] = -o[0][2];
                for (int j=0;j<2;j++)
                {
                    double bend=(j==0 ? .48 : .32) * lean;
                    int elbow=7+j*7;
                    o[elbow][1]=(int)Math.Round(51*Math.Sin(bend-.30));
                    o[elbow][2]=-(int)Math.Round(51*Math.Cos(bend-.30));
                    o[elbow+1][1]=(int)Math.Round(49*Math.Cos(2*bend-.37));
                    o[elbow+1][2]=(int)Math.Round(49*Math.Sin(2*bend-.37));
                }
            }
            else if (name == "Wave")
            {
                key.Ms = 145;
                double raise = Math.Min(1, Math.Min(i, 8 - i) * .5);
                double a = raise * (1.55 + .26 * Math.Sin(2 * t));
                o[14] = new[]
                {
                    (int)Math.Round(51 * Math.Sin(a)),
                    0,
                    -(int)Math.Round(51 * Math.Cos(a))
                };
                double w = raise * (2.2 + .5 * Math.Cos(2 * t));
                o[15] = new[]
                {
                    (int)Math.Round(49 * Math.Sin(w) * .8),
                    (int)Math.Round(42 * (1 - raise)),
                    -(int)Math.Round(49 * Math.Cos(w + .94))
                };
            }
            else if (name == "Rising" || name == "Falling")
            {
                key.Ms = 145;
                bool up = name == "Rising";
                o[3] = new[]
                {
                    5,
                    up ? 59 : 33,
                    up ? -46 : -67
                };
                o[4] = new[]
                {
                    4,
                    -42,
                    -50
                };
                o[10] = new[]
                {
                    -5,
                    up ? 20 : 56,
                    up ? -72 : -49
                };
                o[11] = new[]
                {
                    -4,
                    -32,
                    -58
                };
                for (int j = 0; j < 2; j++)
                {
                    o[7 + 7 * j] = new[]
                    {
                        j == 0 ? -40 : 40,
                        breath * 3,
                        up ? -30 : 31
                    };
                    o[8 + 7 * j] = new[]
                    {
                        j == 0 ? -12 : 12,
                        40,
                        up ? -28 : 26
                    };
                }
            }
            else if (name == "Crouch" || name == "Low crouch" || name == "Hard landing")
            {
                bool land = name == "Hard landing";
                key.Ms = land ? 45 : 275;
                double a = land ? .22 + .86 * Math.Sin(Math.PI * i / 8) : name == "Low crouch" ? 1.16 : .91;
                o[0] = new[]
                {
                    0,
                    (int)(34 * a),
                    99 + breath
                };
                o[1] = new[]
                {
                    0,
                    -o[0][1],
                    -o[0][2]
                };
                for (int j = 0; j < 2; j++)
                {
                    o[3 + 7 * j] = new[]
                    {
                        j == 0 ? -6 : 6,
                        (int)(75 * Math.Sin(a)),
                        -(int)(75 * Math.Cos(a))
                    };
                    o[4 + 7 * j] = new[]
                    {
                        0,
                        -(int)(66 * Math.Sin(a)),
                        -(int)(66 * Math.Cos(a))
                    };
                    o[7 + 7 * j][1] = 26;
                    o[8 + 7 * j][2] = 22;
                }
            }
            else
            {
                o[0][2] += breath;
                o[1][2] -= breath;
                o[8][1] += breath;
                o[15][1] += breath;
            }

            rig.Keys.Add(key);
        }

        return rig;
    }

    public double[][] Sample(int ms)
    {
        int k = 0;
        ms %= Period;
        while (ms >= Keys[k].Ms)
            ms -= Keys[k++].Ms;
        var a = Keys[k];
        var b = Keys[(k + 1) % Keys.Count];
        double t = (double)ms / a.Ms;
        var points = new double[Nodes.Count + 1][];
        points[0] = new double[3];
        for (int i = 0; i < Nodes.Count; i++)
        {
            var p = points[i + 1] = new double[3];
            for (int d = 0; d < 3; d++)
                p[d] = points[Nodes[i].Parent][d] + a.Offsets[i][d] * (1 - t) + b.Offsets[i][d] * t;
        }

        return points;
    }

    public byte[] Encode()
    {
        using (var m = new MemoryStream())
        using (var w = new BinaryWriter(m))
        {
            w.Write(Encoding.ASCII.GetBytes("KRG1"));
            w.Write((byte)Nodes.Count);
            w.Write((byte)Keys.Count);
            foreach (var node in Nodes)
            {
                w.Write((byte)node.Parent);
                w.Write((byte)node.Art);
                var name = Encoding.UTF8.GetBytes(node.Name);
                Res.Check(name.Length <= 24, "Joint names must fit in 24 UTF-8 bytes.");
                w.Write(name);
                w.Write(new byte[24 - name.Length]);
            }

            foreach (var key in Keys)
            {
                w.Write((ushort)key.Ms);
                foreach (var v in key.Offsets)
                    foreach (int c in v)
                        w.Write((short)c);
            }

            var bytes = m.ToArray();
            Decode(bytes);
            return bytes;
        }
    }

    public static Rig Decode(byte[] bytes)
    {
        using (var b = new BinaryReader(new MemoryStream(bytes)))
        {
            Res.Check(Encoding.ASCII.GetString(b.ReadBytes(4)) == "KRG1", "Expected a Kentavra KRG1 rig.");
            int n = b.ReadByte(), keys = b.ReadByte();
            Res.Check(n > 0 && n <= 63 && keys > 0 && keys <= 64 && bytes.Length == 6 + n * 26 + keys * (2 + 6 * n), "Invalid rig size.");
            var r = new Rig();
            r.Keys.Clear();
            for (int i = 0; i < n; i++)
            {
                int parent = b.ReadByte(), art = b.ReadByte();
                Res.Check(parent <= i && Codes.Contains(art), "Invalid attachment or art slot.");
                r.Nodes.Add(new Joint { Parent = parent, Art = art, Name = Encoding.UTF8.GetString(b.ReadBytes(24)).TrimEnd('\0') });
            }

            Res.Check(r.Nodes.Any(node => node.Art != 0), "Assign at least one visible part.");
            for (int i = 0; i < keys; i++)
            {
                var key = new Key
                {
                    Ms = b.ReadUInt16()
                };
                Res.Check(key.Ms >= 20 && key.Ms <= 10000, "Invalid frame duration.");
                for (int j = 0; j < n; j++)
                {
                    int[] v =
                    {
                        b.ReadInt16(),
                        b.ReadInt16(),
                        b.ReadInt16()
                    };
                    Res.Check(v.All(x => Math.Abs(x) <= 400), "Offset outside the rig range.");
                    key.Offsets.Add(v);
                }

                r.Keys.Add(key);
            }

            return r;
        }
    }
}
