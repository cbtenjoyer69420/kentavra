using System;
using System.IO;
using System.Drawing;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;

// KSP1 stores a cropped orthographic image and a depth byte per pixel.
// Project the editable rig's actual anchors so dragging also moves the art.
sealed class PartSprites : IDisposable
{
    struct Frame
    {
        public int X, Y, W, H, Start;
    }

    readonly Frame[,,] frames;
    readonly int scale;
    readonly int[] gait;
    readonly int gaitKeys;
    readonly byte[] data;
    readonly Rig basis;
    const int Size = 448;
    readonly int[] pixels = new int[Size * Size], depths = new int[Size * Size];
    readonly Bitmap bitmap;

    public PartSprites(string folder, Color[] palette)
    {
        string path = Path.Combine(folder, "parts.ksp");
        Res.Check(new FileInfo(path).Length <= 34 * 1024 * 1024, "Oversized parts.ksp");
        basis = Rig.Decode(File.ReadAllBytes(Path.Combine(folder, "pose.krg")));
        data = File.ReadAllBytes(path);
        using (var reader = new BinaryReader(new MemoryStream(data)))
        {
            Res.Check(reader.ReadUInt32() == 0x3150534b && reader.ReadByte() == basis.Nodes.Count &&
                      reader.ReadByte() == 16, "Invalid parts.ksp or mismatched pose.");
            scale = reader.ReadUInt16();
            Res.Check(scale >= 8 && scale <= 128, "Invalid part scale.");
            frames = new Frame[basis.Nodes.Count, 3, 16];
            gait = new int[basis.Nodes.Count];
            for (int i = 0; i < basis.Nodes.Count; i++)
            {
                int flag = reader.ReadByte();
                Res.Check(flag <= 2, "Invalid part flags.");
                if (flag == 2) gait[i] = -1;
                for (int level = 0; level < 3; level++)
                    for (int a = 0; a < 16; a++)
                    {
                        var f = new Frame { W = reader.ReadUInt16(), H = reader.ReadUInt16(),
                            X = reader.ReadInt16(), Y = reader.ReadInt16(), Start = (int)reader.BaseStream.Position };
                        Res.Check(f.W > 0 && f.H > 0 && f.W <= Size && f.H <= Size &&
                                  Math.Abs(f.X) <= Size && Math.Abs(f.Y) <= Size, "Invalid part dimensions.");
                        frames[i, level, a] = f;
                        reader.BaseStream.Position += f.W * f.H * 4;
                    }
            }
            if (reader.BaseStream.Position < data.Length)
            {
                Res.Check(reader.ReadUInt32() == 0x3141474b, "Invalid gait header.");
                gaitKeys = reader.ReadByte();
                Res.Check(gaitKeys > 0 && gaitKeys <= 64, "Invalid gait length.");
                for (int i = 0; i < gait.Length; i++)
                {
                    if (gait[i] != -1) continue;
                    gait[i] = (int)reader.BaseStream.Position;
                    reader.BaseStream.Position += 24*(1+4*gaitKeys);
                    int points = reader.ReadUInt16();
                    Res.Check(points > 0, "Empty limb surface.");
                    reader.BaseStream.Position += points*6;
                }
            }
            Res.Check(reader.BaseStream.Position == data.Length, "Invalid part data.");
        }
        links = new double[gait.Length][];
        BindLegs();
        if (scale <= 24) IndexColors(palette);
        bitmap = new Bitmap(Size, Size, PixelFormat.Format32bppArgb);
    }

    void IndexColors(Color[] palette)
    {
        var cache = new Color[32768];
        foreach (Frame frame in frames)
            IndexRange(palette, cache, frame.Start, frame.W*frame.H, 4);
        foreach (int start in gait)
            if (start > 0)
            {
                int offset = start + 24*(1+4*gaitKeys);
                IndexRange(palette, cache, offset+5, BitConverter.ToUInt16(data, offset), 6);
            }
    }

    void IndexRange(Color[] palette, Color[] cache, int start, int count, int step)
    {
        for (int i = start; i < start+count*step; i += step)
        {
            if (step == 4 && data[i+3] == 0) continue;
            int r = data[i], g = data[i+1], b = data[i+2];
            int index = ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3);
            if (cache[index].IsEmpty)
            {
                int best = Int32.MaxValue;
                for (int j = 1; j < 248; j++)
                {
                    Color p = palette[j];
                    int x = p.R-r, y = p.G-g, z = p.B-b;
                    int distance = 2*x*x + 4*y*y + 3*z*z;
                    if (distance >= best) continue;
                    best = distance;
                    cache[index] = p;
                }
            }
            data[i] = cache[index].R;
            data[i+1] = cache[index].G;
            data[i+2] = cache[index].B;
        }
    }

    public bool Matches(Rig clip)
    {
        if (clip.Nodes.Count != basis.Nodes.Count) return false;
        for (int i = 0; i < clip.Nodes.Count; i++)
            if (clip.Nodes[i].Parent != basis.Nodes[i].Parent || clip.Nodes[i].Art != basis.Nodes[i].Art)
                return false;
        return true;
    }

    // Include each image's overhang beyond its pivot. Claws can extend
    // a full shoulder span past the outermost editable joint.
    public float Fit(Rig clip, Size size, float maximum, int elevation)
    {
        double width = 1, height = 1, unit = 100.0 / scale;
        int ms = 0;
        foreach (var key in clip.Keys)
        {
            var points = clip.Sample(ms);
            ms += key.Ms;
            for (int a = 0; a < 16; a++)
            {
                double s = Math.Sin(a*Math.PI/8), c = Math.Cos(a*Math.PI/8);
                for (int level = 0; level <= elevation; level++)
                {
                    double t = Math.Sin(level*Math.PI/8), u = Math.Cos(level*Math.PI/8);
                    for (int i = 0; i < clip.Nodes.Count; i++)
                    {
                        var p = points[i+1];
                        var f = frames[i,level,a];
                        double x = -p[0]*c + p[1]*s + f.X*unit;
                        double y = (p[0]*s + p[1]*c)*t - p[2]*u + f.Y*unit;
                        width = Math.Max(width, Math.Max(-x, x+f.W*unit));
                        height = Math.Max(height, Math.Max(-y, y+f.H*unit));
                    }
                }
            }
        }
        return (float)Math.Min(maximum, Math.Min(size.Width/(2*width+20), size.Height/(2*height+28)));
    }

    readonly int[] knees = new int[4];
    readonly double[][] links;
    public bool Walker { get; private set; }
    public bool Leg(int i) { return Walker && i >= 0 && i < gait.Length && gait[i] > 0; }

    void BindLegs()
    {
        int found = 0, moving = 0;
        for (int i = 0; i < gait.Length; i++)
        {
            if (gait[i] <= 0) continue;
            moving++;
            int upper = basis.Nodes[i].Parent-1;
            if (upper < 0 || gait[upper] <= 0 || found >= 4) continue;
            knees[found++] = i;
            int[] k = basis.Keys[0].Offsets[i];
            links[upper] = new double[] { k[0], k[1], k[2] };
            links[i] = Contact(gait[i]);
        }
        Walker = found == 4 && moving == 8 && Array.TrueForAll(knees, n => Length(links[n]) > 0);
    }

    // Use the same one-pixel contact patch as parts.c for either resolution.
    double[] Contact(int start)
    {
        double[] m = Rotation(start, 0, 0, 0);
        int at = start + 24*(1+4*gaitKeys);
        int count = BitConverter.ToUInt16(data, at);
        double bottom = Double.MaxValue, x = 0, y = 0;
        int hits = 0;
        for (int pass = 0; pass < 2; pass++)
            for (int i = at+2; i < at+2+count*6; i += 6)
            {
                int a = (sbyte)data[i], b = (sbyte)data[i+1], c = (sbyte)data[i+2];
                double z = a*m[6]+b*m[7]+c*m[8];
                if (pass == 0) bottom = Math.Min(bottom, z);
                else if (z <= bottom+1)
                {
                    x += a*m[0]+b*m[1]+c*m[2];
                    y += a*m[3]+b*m[4]+c*m[5];
                    hits++;
                }
            }
        return new[] { x*100/(hits*scale), y*100/(hits*scale), bottom*100/scale };
    }

    public double[][] ApplyLegs(double[][] points, NativeMotion take, int ms, int period)
    {
        if (!Walker || take == null) return null;
        double[][] joints = take.CrabJoints(ms, period);
        var ends = new double[gait.Length][];
        for (int i = 0; i < 4; i++)
        {
            int lower = knees[i], upper = basis.Nodes[lower].Parent-1;
            points[upper+1] = joints[i*3];
            ends[upper] = points[lower+1] = joints[i*3+1];
            ends[lower] = joints[i*3+2];
        }
        return ends;
    }

    public Rig CaptureLegs(NativeMotion take, int stride)
    {
        Res.Check(take.First >= 0 && take.End <= NativeMotion.Count && take.First < take.End, "Choose a valid frame range.");
        Res.Check(take.End-take.First <= 64*stride, "Shorten the range or increase the key interval.");
        Rig clip = basis.Copy();
        clip.Keys.Clear();
        for (int i = take.First; i < take.End; i += stride)
        {
            Key key = basis.Keys[0].Copy();
            key.Ms = 20*Math.Min(stride, take.End-i);
            double[][] points = basis.Sample(0);
            ApplyLegs(points, take, (i-take.First)*20, take.Duration);
            for (int n = 0; n < gait.Length; n++)
                if (Leg(n))
                    for (int d = 0; d < 3; d++)
                        key.Offsets[n][d] = (int)Math.Round(points[n+1][d]-points[basis.Nodes[n].Parent][d]);
            clip.Keys.Add(key);
        }
        return clip;
    }

    static double Length(double[] v)
    {
        return Math.Sqrt(v[0]*v[0]+v[1]*v[1]+v[2]*v[2]);
    }

    // Fit the existing surfaces to the worker's joint positions. As in
    // draw_link(), scale only the component along the bone's long axis.
    static void Align(double[] m, double[] rest, double[] start, double[] end)
    {
        double[] b = { end[0]-start[0], end[1]-start[1], end[2]-start[2] };
        double from = Math.Max(.001, Length(rest)), to = Math.Max(.001, Length(b));
        double ax = rest[0]/from, ay = rest[1]/from, az = rest[2]/from;
        double bx = b[0]/to, by = b[1]/to, bz = b[2]/to;
        double vx = ay*bz-az*by, vy = az*bx-ax*bz, vz = ax*by-ay*bx;
        double k = 1/Math.Max(.0001, 1+ax*bx+ay*by+az*bz);
        for (int d = 0; d < 3; d++)
        {
            double x = m[d], y = m[d+3], z = m[d+6];
            double stretch = (ax*x+ay*y+az*z)*(to/from-1);
            x += ax*stretch;
            y += ay*stretch;
            z += az*stretch;
            double tx = vy*z-vz*y, ty = vz*x-vx*z, tz = vx*y-vy*x;
            m[d] = x+tx+k*(vy*tz-vz*ty);
            m[d+3] = y+ty+k*(vz*tx-vx*tz);
            m[d+6] = z+tz+k*(vx*ty-vy*tx);
        }
    }

    double[] Rotation(int start, int key, int next, double blend)
    {
        double[] m = new double[9];
        for (int j = 0; j < 9; j++)
        {
            int at = start + 6 + j*2;
            m[j] = ((1-blend)*BitConverter.ToInt16(data, at+24*key)
                    + blend*BitConverter.ToInt16(data, at+24*next))/10000;
        }
        return m;
    }

    void DrawLimb(int start, double[] m, double[] p, double s, double c, double t, double u)
    {
        int offset = start + 24*(1+4*gaitKeys);
        int count = BitConverter.ToUInt16(data, offset);
        for (int i = offset+2; i < offset+2+count*6; i += 6)
        {
            int a = (sbyte)data[i], b = (sbyte)data[i+1], d = (sbyte)data[i+2];
            double x = p[0]*scale/100 + a*m[0] + b*m[1] + d*m[2];
            double y = p[1]*scale/100 + a*m[3] + b*m[4] + d*m[5];
            double z = p[2]*scale/100 + a*m[6] + b*m[7] + d*m[8];
            double near = x*s+y*c;
            int col = (int)(Size/2-.5-x*c+y*s);
            int row = (int)(Size/2-.5+near*t-z*u);
            if ((uint)col >= Size-1 || (uint)row >= Size-1) continue;
            int depth = 65536+128+(int)(near*u+z*t);
            int color = (-1 << 24) | data[i+3] << 16 | data[i+4] << 8 | data[i+5];
            int pos = row*Size + Size-2-col;
            for (int line = 0; line < 2; line++, pos += Size)
                for (int j = pos; j <= pos+1; j++)
                    if (depths[j] <= depth)
                    {
                        pixels[j] = color;
                        depths[j] = depth;
                    }
        }
    }

    public void Draw(Graphics g, double[][] points, double angle, int level, float zoom, PointF center,
                     Rig clip, int ms, double[][] ends = null)
    {
        int a = (int)Math.Round(angle * 8 / Math.PI) & 15;
        double c = Math.Cos(a * Math.PI / 8), s = Math.Sin(a * Math.PI / 8);
        double u = Math.Cos(level * Math.PI / 8), t = Math.Sin(level * Math.PI / 8);
        Array.Clear(pixels, 0, pixels.Length);
        Array.Clear(depths, 0, depths.Length);
        int key = 0, next = 0;
        double blend = 0;
        if (ends == null && gaitKeys > 0 && clip.Keys.Count == gaitKeys)
        {
            ms %= clip.Period;
            while (ms >= clip.Keys[key].Ms) ms -= clip.Keys[key++].Ms;
            blend = (double)ms/clip.Keys[key].Ms;
            next = 1+(key+1)%gaitKeys;
            key++;
        }
        for (int i = 0; i < basis.Nodes.Count; i++)
        {
            var p = points[i+1];
            if (gait[i] > 0)
            {
                double[] m = Rotation(gait[i], key, next, blend);
                if (ends != null && ends[i] != null) Align(m, links[i], p, ends[i]);
                DrawLimb(gait[i], m, p, s, c, t, u);
                continue;
            }
            var f = frames[i, level, a];
            double near = p[0]*s + p[1]*c;
            int x = Size/2 + f.X + (int)Math.Round((-p[0]*c+p[1]*s)*scale/100);
            int y = Size/2 + f.Y + (int)Math.Round((near*t-p[2]*u)*scale/100);
            int depth = 65536 + (int)Math.Round((near*u+p[2]*t)*scale/100);
            for (int row = 0; row < f.H; row++)
            {
                if ((uint)(y+row) >= Size) continue;
                int j = f.Start + row*f.W*4;
                for (int col = 0; col < f.W; col++, j += 4)
                {
                    if ((uint)(x+col) >= Size || data[j+3] == 0) continue;
                    // The editor's front view has positive X to screen right.
                    int k = (y+row)*Size + Size-1-x-col;
                    int z = depth + data[j+3];
                    if (z < depths[k]) continue;
                    depths[k] = z;
                    pixels[k] = (-1 << 24) | data[j] << 16 | data[j+1] << 8 | data[j+2];
                }
            }
        }
        var bits = bitmap.LockBits(new Rectangle(0, 0, Size, Size), ImageLockMode.WriteOnly, bitmap.PixelFormat);
        try { Marshal.Copy(pixels, 0, bits.Scan0, pixels.Length); }
        finally { bitmap.UnlockBits(bits); }
        float width = Size * zoom * 100 / scale;
        var state = g.Save();
        if (scale <= 24)
        {
            g.InterpolationMode = System.Drawing.Drawing2D.InterpolationMode.NearestNeighbor;
            g.PixelOffsetMode = System.Drawing.Drawing2D.PixelOffsetMode.Half;
        }
        g.DrawImage(bitmap, center.X-width/2, center.Y-width/2, width, width);
        g.Restore(state);
    }

    public void Dispose() { bitmap.Dispose(); }
}
