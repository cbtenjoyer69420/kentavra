using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.IO;
using System.Linq;
using System.Text;
using System.Windows.Forms;

class Motion
{
    public int[] Values =
    {
        25,
        32,
        60,
        180,
        5,
        2100
    };
    public byte[] Clip;
    public Mount Mount;
    public void Write(BinaryWriter writer)
    {
        writer.Write(Encoding.ASCII.GetBytes("KWA1"));
        foreach (var value in Values)
            writer.Write(checked((ushort)value));
        if (Mount != null)
            Mount.Write(writer);
        if (Clip != null)
            writer.Write(Clip);
    }

    public static Motion Read(byte[] b, int held)
    {
        int pos = 64 + held * 160 * 96;
        var result = new Motion();
        if (b.Length == pos)
            return result;
        Res.Check(b.Length >= pos + 16 && Encoding.ASCII.GetString(b, pos, 4) == "KWA1", "Invalid weapon animation header.");
        var v = Enumerable.Range(0, 6).Select(i => (int)Res.U(b, pos + 4 + i * 2)).ToArray();
        Res.Check(v[0] <= 100 && v[1] <= 100 && v[2] >= 1 && v[2] <= 2000 && v[3] >= 1 && v[3] <= 5000 && v[4] <= 50 && v[5] >= 100 && v[5] <= 10000, "Animation values out of range.");
        result.Values = v;
        pos += 16;
        if (b.Length >= pos + 4 && Encoding.ASCII.GetString(b, pos, 4) == "KWM1")
            result.Mount = Mount.Read(b, ref pos);
        if (b.Length > pos)
        {
            result.Clip = Res.Cut(b, pos, b.Length - pos);
            Rig.Decode(result.Clip);
        }

        if (result.Mount != null)
            result.Mount.Check(result.Clip == null ? null : Rig.Decode(result.Clip));
        return result;
    }

    public static Motion Starter(int preset)
    {
        var m = new Motion();
        int[] lift =
        {
            14,
            72,
            55,
            8,
            5,
            26
        }, attack =
        {
            60,
            45,
            70,
            180,
            50,
            38
        }, recover =
        {
            260,
            320,
            390,
            350,
            90,
            108
        };
        m.Values = new[]
        {
            lift[preset] / 2,
            lift[preset],
            attack[preset],
            recover[preset],
            5,
            2100
        };
        m.Clip = Stance(m.Values).Encode();
        return m;
    }

    public static Rig Stance(int[] values)
    {
        var r = Rig.Standard();
        var hold = r.Keys[0];
        hold.Ms = Math.Max(20, values[2]);
        for (int i = 0; i < r.Nodes.Count; i++)
        {
            int part = r.Nodes[i].Art;
            if (part == 10 || part == 11)
                hold.Offsets[i] = new[]
                {
                    part == 10 ? 8 : -6,
                    24,
                    -39
                };
            if (part == 12 || part == 13)
                hold.Offsets[i] = new[]
                {
                    part == 12 ? 39 : -22,
                    44,
                    23
                };
        }

        var kick = hold.Copy();
        kick.Ms = Math.Max(20, values[3]);
        for (int i = 0; i < r.Nodes.Count; i++)
        {
            int part = r.Nodes[i].Art;
            if (part >= 10 && part <= 13)
                kick.Offsets[i][1] -= values[0] / 4;
            if (part == 12 || part == 13)
                kick.Offsets[i][2] += values[1] / 3;
        }

        r.Keys.Add(kick);
        return r;
    }
}

class MotionEditor : ToolPanel
{
    public Motion Motion;
    readonly NumericUpDown[] fields = new NumericUpDown[6];
    readonly Timer timer = new Timer
    {
        Interval = 25
    };
    int fired = -10000;
    readonly System.Diagnostics.Stopwatch clock = System.Diagnostics.Stopwatch.StartNew();
    public MotionEditor(Workspace w, Motion source, Bitmap sprite) : base("Weapon animation   /   " + Path.GetFileName(w.mod), 838, 512)
    {
        Motion = new Motion
        {
            Values = (int[])source.Values.Clone(),
            Mount = source.Mount == null ? null : source.Mount.Copy(),
            Clip = source.Clip
        };
        Put(Caption("FIRST PERSON   /   SPRITE MOTION", true), 15, 12, 417);
        var view = Put(new PictureBox { BackColor = CanvasColor }, 20, 58, 416, 250);
        var labels = new[]
        {
            "Pull right   /   ‰",
            "Muzzle lift   /   ‰",
            "Kick time   /   ms",
            "Recovery   /   ms",
            "Idle sway   /   ‰",
            "Sway cycle   /   ms"
        };
        int[] min =
        {
            0,
            0,
            1,
            1,
            0,
            100
        }, max =
        {
            100,
            100,
            2000,
            5000,
            50,
            10000
        };
        for (int i = 0; i < 6; i++)
        {
            LabelAt(labels[i], 454, 52 + i * 44, 246);
            int index = i;
            fields[i] = Number(716, 57 + i * 44, min[i], max[i], Motion.Values[i]);
            fields[i].ValueChanged += delegate
            {
                Motion.Values[index] = (int)fields[index].Value;
            };
        }

        Put(ActionButton("Fire preview", () => fired = (int)clock.ElapsedMilliseconds, 154, true), 660, 10, 156);
        LabelAt("Movement uses thousandths of the viewport. Physical recoil stays separate.", 15, 311, 798, 39);
        var status = Put(Caption("", true), 15, 352, 790);
        Action refresh = () =>
        {
            if (Motion.Clip == null)
                status.Text = "SUIT   /   Native posture";
            else
            {
                var r = Rig.Decode(Motion.Clip);
                status.Text = "SUIT   /   " + r.Nodes.Count + " attachments   ·   " + r.Keys.Count + " keys   ·   " + r.Period + " ms   ·   Holds key 1 until fired";
            }
        };
        refresh();
        Put(ActionButton("Edit suit poses", () =>
        {
            using (var editor = new PoseEditor(w, null, Motion.Clip == null ? Motion.Stance(Motion.Values) : Rig.Decode(Motion.Clip)))
            {
                editor.ShowDialog(this);
                if (editor.WeaponClip != null)
                    Motion.Clip = editor.WeaponClip;
            }

            refresh();
        }), 20, 401, 165);
        Put(ActionButton("Load .krg", () =>
        {
            var path = OpenPath("Kentavra animation|*.krg", Path.GetDirectoryName(w.mod));
            if (String.IsNullOrEmpty(path))
                return;
            var b = File.ReadAllBytes(path);
            Rig.Decode(b);
            Motion.Clip = b;
            refresh();
        }), 195, 401, 132);
        Put(ActionButton("Match recoil", () =>
        {
            Motion.Clip = Motion.Stance(Motion.Values).Encode();
            refresh();
        }), 337, 401, 142);
        Put(ActionButton("Native pose", () =>
        {
            Motion.Clip = null;
            refresh();
        }), 489, 401, 139);
        Put(ActionButton("Apply to draft", () =>
        {
            if (Motion.Mount != null)
            {
                var oldRig = source.Clip == null ? Rig.Standard() : Rig.Decode(source.Clip);
                var next = Motion.Clip == null ? Rig.Standard() : Rig.Decode(Motion.Clip);
                int node = source.Clip == null ? Array.IndexOf(Mount.Native, Motion.Mount.V[1]) : Motion.Mount.V[1] - 16;
                if (node > 0)
                {
                    string name = oldRig.Nodes[node - 1].Name;
                    if (node > next.Nodes.Count || next.Nodes[node - 1].Name != name)
                        node = next.Nodes.FindIndex(n => n.Name == name) + 1;
                    if (node == 0 && !Yes("This pose no longer has that joint. Move the weapon to the pelvis?"))
                        return;
                }

                Motion.Mount.Bind(next, Math.Max(0, node), Motion.Clip == null);
            }

            DialogResult = DialogResult.OK;
        }, 166, true), 650, 458, 166);
        LabelAt("Match recoil builds a new two-key suit animation from the sliders.", 14, 453, 612, 46);
        view.Paint += delegate (object sender, PaintEventArgs e)
        {
            var g = e.Graphics;
            int[] v = Motion.Values;
            int time = (int)clock.ElapsedMilliseconds, elapsed = time - fired;
            double phase = 2 * Math.PI * (time % v[5]) / v[5];
            double k = elapsed < v[2] ? elapsed / (double)v[2] : Math.Max(0, 1 - (elapsed - v[2]) / (double)v[3]);
            k = k * k * (3 - 2 * k);
            int x = 140 + (int)(.416 * (v[0] * k + .5 * v[4] * Math.Sin(phase)));
            int y = 87 + (int)(.250 * (v[4] * Math.Cos(phase) - v[1] * k));
            g.InterpolationMode = InterpolationMode.NearestNeighbor;
            g.DrawLine(Pens.DarkSlateGray, 0, 120, 416, 120);
            g.DrawLine(Pens.DarkSlateGray, 208, 0, 208, 250);
            g.DrawImage(sprite, x, y, 275, 165);
            g.DrawString(elapsed < v[2] ? "FIRE" : k > 0 ? "RECOVER" : "HOLD", Font, Brushes.White, 14, 14);
        };
        timer.Tick += delegate
        {
            view.Invalidate();
        };
        timer.Start();
    }

    protected override void Dispose(bool disposing)
    {
        if (disposing)
            timer.Dispose();
        base.Dispose(disposing);
    }
}
