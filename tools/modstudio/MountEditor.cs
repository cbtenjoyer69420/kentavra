using System;
using System.Drawing;
using System.IO;
using System.Linq;
using System.Windows.Forms;

class MountEditor : ToolPanel
{
    public Mount Result;
    Mount draft;
    Color[] palette;
    bool native;
    Rig rig;
    SuitSprites sprites;
    PictureBox view;
    Bitmap image;
    ComboBox joint;
    CheckBox enabled, follow;
    NumericUpDown[] fields = new NumericUpDown[13];
    Label status;
    double angle = -1.15;
    int last;
    TrackBar time;
    Rig movement;
    Timer previewTimer = new Timer
    {
        Interval = 20
    };
    System.Diagnostics.Stopwatch animationClock = new System.Diagnostics.Stopwatch();
    long shot = -1;
    int movementTime;
    public MountEditor(Workspace ws, Motion motion, Color[] pal) : base("Third-person weapon", 888, 648)
    {
        palette = pal;
        native = motion.Clip == null;
        rig = native ? Rig.Standard() : Rig.Decode(motion.Clip);
        sprites = new SuitSprites(ws, SuitSpec.ModelFor(ws), null);
        draft = motion.Mount == null ? Mount.Starter(pal) : motion.Mount.Copy();
        view = Put(new PictureBox { BackColor = CanvasColor }, 14, 53, 520, 440);
        view.MouseDown += (s, e) => last = e.X;
        view.MouseMove += (s, e) =>
        {
            if (e.Button == MouseButtons.Left)
            {
                angle += (e.X - last) * .012;
                last = e.X;
                view.Invalidate();
            }
        };
        enabled = Put(new CheckBox { Text = "Show in third person", Checked = motion.Mount != null }, 16, 10, 164);
        Put(ActionButton("Import PNG...", () => Import(false)), 185, 10, 110);
        Put(ActionButton("Import OBJ...", () => Import(true)), 300, 10, 112);
        Put(ActionButton("Starter art", () => Swap(Mount.Starter(palette))), 419, 10, 115);
        status = LabelAt("", 546, 10, 325);
        LabelAt("Attach to", 546, 52, 88);
        joint = Choice(new[] { "Pelvis" }.Concat(rig.Nodes.Select((n, i) => (i + 1).ToString("00") + "   " + n.Name)).ToArray(), 634, 57, 234);
        int selected = motion.Mount == null ? Math.Min(16, rig.Nodes.Count) : native ? Array.IndexOf(Mount.Native, draft.V[1]) : draft.V[1] - 16;
        joint.SelectedIndex = selected < 0 || selected > rig.Nodes.Count ? 0 : selected;
        follow = Put(new CheckBox { Text = "Follow limb direction", Checked = draft.V[3] != 0 }, 553, 91, 315);
        var labels = new[]
        {
            "Size (% of shoulder span)",
            "Grip X (%)",
            "Grip Y (%)",
            "Offset right",
            "Offset forward",
            "Offset up",
            "Yaw (degrees)",
            "Pitch (degrees)",
            "Roll (degrees)"
        };
        for (int j = 4; j < 13; j++)
        {
            int i = j, y = 134 + 38 * (i - 4);
            LabelAt(labels[i - 4], 546, y - 5, 211);
            fields[i] = Number(768, y, i == 4 ? 5 : i < 7 ? 0 : i < 10 ? -400 : -180, i == 4 ? 400 : i < 7 ? 100 : i < 10 ? 400 : 180, draft.V[i]);
            fields[i].ValueChanged += delegate
            {
                draft.V[i] = (int)fields[i].Value;
                view.Invalidate();
            };
        }

        LabelAt("Drag to rotate. Scrub the weapon pose below.", 10, 496, 520, 23);
        var states = Choice(new[] { "Weapon only" }.Concat(ClipLibrary.Titles).ToArray(), 14, 562, 194);
        states.Enabled = !native;
        var message = LabelAt(native ? "Native joints shown at rest." : "Select an assigned movement slot to preview it with the weapon.", 8, 599, 528, 38);
        var fireClock = System.Diagnostics.Stopwatch.StartNew();
        var fire = Put(ActionButton("Fire once", () =>
        {
            shot = fireClock.ElapsedMilliseconds;
            time.Value = 0;
            previewTimer.Start();
            view.Invalidate();
        }), 219, 557, 125);
        fire.Enabled = rig.Keys.Count > 1;
        var pause = Put(ActionButton("Pause movement", () =>
        {
            if (animationClock.IsRunning)
                animationClock.Stop();
            else
                animationClock.Start();
        }), 353, 557, 181);
        pause.Enabled = false;
        pause.Click += delegate
        {
            pause.Text = animationClock.IsRunning ? "Pause movement" : "Play movement";
        };
        states.SelectedIndexChanged += delegate
        {
            movement = null;
            movementTime = 0;
            shot = -1;
            time.Value = 0;
            previewTimer.Stop();
            animationClock.Restart();
            pause.Enabled = false;
            pause.Text = "Pause movement";
            message.Text = "Weapon pose only.";
            view.Invalidate();
            if (states.SelectedIndex == 0)
                return;
            Guard(() =>
            {
                var path = ClipLibrary.Binding(ws, states.SelectedIndex - 1);
                if (!File.Exists(path))
                {
                    message.Text = "Unassigned slot. Kentavra uses the full weapon pose.";
                    return;
                }

                var candidate = Rig.Decode(File.ReadAllBytes(path));
                if (!rig.Matches(candidate))
                {
                    message.Text = "Different joint layout. Kentavra uses the full weapon pose.";
                    return;
                }

                movement = candidate;
                message.Text = states.Text + " with weapon arm motion. Fire once to preview the recoil.";
                pause.Enabled = true;
                previewTimer.Start();
            });
        };
        time = Put(new TrackBar { AutoSize = false, Minimum = 0, Maximum = rig.Period - 1, TickStyle = TickStyle.None, Enabled = rig.Keys.Count > 1 }, 12, 525, 519, 28);
        time.Scroll += delegate
        {
            shot = -1;
        };
        previewTimer.Tick += delegate
        {
            if (movement != null)
                movementTime = (int)(animationClock.ElapsedMilliseconds % movement.Period);
            if (shot >= 0)
            {
                long t = fireClock.ElapsedMilliseconds - shot;
                if (t >= rig.Period)
                {
                    shot = -1;
                    time.Value = 0;
                }
                else
                    time.Value = (int)t;
            }

            if (movement == null && shot < 0)
                previewTimer.Stop();
            view.Invalidate();
        };
        time.ValueChanged += delegate
        {
            view.Invalidate();
        };
        LabelAt("PNG muzzle points right. For OBJ, use X right, Y forward and Z up. Offsets use percent of shoulder span.", 546, 477, 326, 58);
        Put(ActionButton("Cancel", () => DialogResult = DialogResult.Cancel), 552, 545, 130);
        Put(ActionButton("Apply to draft", () =>
        {
            Result = enabled.Checked ? draft : null;
            DialogResult = DialogResult.OK;
        }), 694, 545, 174);
        follow.CheckedChanged += delegate
        {
            UpdateMount();
        };
        joint.SelectedIndexChanged += delegate
        {
            UpdateMount();
        };
        enabled.CheckedChanged += delegate
        {
            view.Invalidate();
        };
        view.Paint += Draw;
        UpdateMount();
        RefreshImage();
    }

    void Import(bool obj)
    {
        string file = OpenPath(obj ? "Wavefront mesh|*.obj" : "Transparent sprite|*.png");
        if (file == null)
            return;
        if (obj)
            Swap(Mount.Obj(File.ReadLines(file), palette));
        else
            using (var b = Image.FromFile(file))
                Swap(new Mount { Pixels = Arsenal.Import(b, palette) });
    }

    void Swap(Mount next)
    {
        for (int i = 4; i < 13; i++)
            if (i != 5 && i != 6)
                next.V[i] = draft.V[i];
        draft = next;
        fields[5].Value = draft.V[5];
        fields[6].Value = draft.V[6];
        enabled.Checked = true;
        UpdateMount();
        RefreshImage();
    }

    void RefreshImage()
    {
        if (image != null)
            image.Dispose();
        image = draft.V[0] == 1 ? Arsenal.ImageOf(draft.Pixels, palette) : null;
        status.Text = image == null ? "Mesh   " + draft.Vertices.Length + " vertices, " + draft.Faces.Length + " triangles" : "Sprite   160 x 96";
    }

    void UpdateMount()
    {
        draft.Bind(rig, joint.SelectedIndex, native);
        draft.V[3] = follow.Checked ? 1 : 0;
        view.Invalidate();
    }

    static void Rotate(ref double x, ref double y, double a)
    {
        double ox = x;
        x = x * Math.Cos(a) - y * Math.Sin(a);
        y = ox * Math.Sin(a) + y * Math.Cos(a);
    }

    void Draw(object sender, PaintEventArgs e)
    {
        var g = e.Graphics;
        double c = Math.Cos(angle), s = Math.Sin(angle);
        Func<double[], PointF> project = p => new PointF((float)(222 + c * p[0] - s * p[1]), (float)(206 - p[2] * .98 + .2 * (s * p[0] + c * p[1])));
        Func<double[], double> depth = p => s * p[0] + c * p[1] + .2 * p[2];
        var nodes = rig.WithMovement(time.Value, movement, movementTime);
        foreach (int i in Enumerable.Range(0, rig.Nodes.Count).OrderBy(k => depth(nodes[k + 1]) + depth(nodes[rig.Nodes[k].Parent])))
        {
            var n = rig.Nodes[i];
            sprites.Draw(g, n.Art, angle, project(nodes[n.Parent]), project(nodes[i + 1]), 1, movement == null ? time.Value : movementTime);
        }

        if (!enabled.Checked)
            return;
        int j = joint.SelectedIndex;
        var a = nodes[j];
        var b = nodes[j == 0 ? 0 : rig.Nodes[j - 1].Parent];
        int[] v = draft.V;
        double yaw = v[10] * Math.PI / 180, pitch = v[11] * Math.PI / 180, roll = v[12] * Math.PI / 180;
        if (follow.Checked)
        {
            double dx = a[0] - b[0], dy = a[1] - b[1];
            yaw += Math.Atan2(dx, dy);
            pitch += Math.Atan2(a[2] - b[2], Math.Sqrt(dx * dx + dy * dy));
        }

        var origin = new[]
        {
            a[0] + v[7],
            a[1] + v[8],
            a[2] + v[9]
        };
        var point = project(origin);
        if (image != null)
        {
            var tip = project(new[] { origin[0] + 100 * Math.Sin(yaw) * Math.Cos(pitch), origin[1] + 100 * Math.Cos(yaw) * Math.Cos(pitch), origin[2] + 100 * Math.Sin(pitch) });
            var state = g.Save();
            g.TranslateTransform(point.X, point.Y);
            g.RotateTransform((float)((Math.Atan2(tip.Y - point.Y, tip.X - point.X) + roll) * 180 / Math.PI));
            g.DrawImage(image, -v[5] * v[4] * .01f, -v[6] * v[4] * .006f, v[4], v[4] * .6f);
            g.Restore(state);
        }
        else
        {
            var points = draft.Vertices.Select(p =>
            {
                double x = p[0] * .001, y = p[1] * .001 + .5 - v[5] * .01, z = p[2] * .001 - .5 + v[6] * .01;
                Rotate(ref x, ref z, roll);
                Rotate(ref y, ref z, pitch);
                Rotate(ref y, ref x, yaw);
                return new[]
                {
                    origin[0] + x * v[4],
                    origin[1] + y * v[4],
                    origin[2] + z * v[4]
                };
            }).ToArray();
            foreach (var f in draft.Faces.OrderBy(t => depth(points[t[0]]) + depth(points[t[1]]) + depth(points[t[2]])))
                using (var brush = new SolidBrush(palette[f[3]]))
                    g.FillPolygon(brush, f.Take(3).Select(i => project(points[i])).ToArray());
        }

        g.DrawEllipse(Pens.Orange, point.X - 4, point.Y - 4, 8, 8);
    }

    protected override void Dispose(bool disposing)
    {
        if (disposing)
        {
            previewTimer.Dispose();
            if (image != null)
                image.Dispose();
            if (sprites != null)
                sprites.Dispose();
        }

        base.Dispose(disposing);
    }
}
