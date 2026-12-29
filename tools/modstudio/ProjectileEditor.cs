using System;
using System.Drawing;
using System.IO;
using System.Windows.Forms;

class ProjectileEditor : ArsenalPanel
{
    ComboBox mode, effect, filter, falloff;
    NumericUpDown power, speed, gravity, delay, radius, color, width, force;
    Label readout;
    CheckBox slow;
    RoundStyle style;
    Timer previewTimer = new Timer
    {
        Interval = 33
    };
    System.Diagnostics.Stopwatch previewClock = System.Diagnostics.Stopwatch.StartNew();
    int range;
    public int Saved = -1, Chosen = -1;
    public byte[] Draft;
    public bool Separate;
    public static byte[] Blank()
    {
        return RoundStyle.Encode("New projectile", new[] { 1, 0, 10, 200, 0, 0, 0, 29, 2, 0, 2, 0 }, new RoundStyle());
    }

    public ProjectileEditor(Workspace w, int selected = -1, int starter = 0, byte[] draft = null, int weapon = -1, int meters = 100) : base(w, true, draft != null)
    {
        range = meters;
        mode = Drop("Flight", 0, Arsenal.Modes);
        effect = Drop("Payload", 1, Arsenal.Effects);
        filter = Drop("Affects", 2, Arsenal.Filters);
        power = Field("Points per hit", 3, 1, 32767, 10);
        speed = Field("Velocity   /   m/s", 4, 10, 2000, 200);
        gravity = Field("Gravity   /   0.1 m/s²", 5, 0, 1000, 0);
        delay = Field("Delay   /   ms", 6, 0, 30000, 0);
        radius = Field("Blast radius   /   m", 7, 0, 250, 0);
        falloff = Drop("Area power", 8, new[] { "Constant", "Linear falloff" });
        LabelAt("Palette index", 634, 320, 190);
        color = Number(867, 324, 1, 255, 29);
        LabelAt("Tracer width   /   px", 634, 359, 220);
        width = Number(867, 362, 1, 8, 1);
        LabelAt("Impact impulse", 634, 397, 208);
        force = Number(867, 400, 0, 100, 0);
        readout = Put(Caption("", true), 635, 436, 332);
        screen.Paint += Preview;
        previewTimer.Tick += delegate
        {
            screen.Invalidate();
        };
        previewTimer.Start();
        Put(ActionButton("Flight and artwork...", () =>
        {
            using (var editor = new RoundEditor(ws, style, mode.SelectedIndex, palette))
            {
                if (editor.ShowDialog(this) != DialogResult.OK)
                    return;
                style = editor.Style;
                dirty = true;
                previewClock.Restart();
                UpdateInfo();
            }
        }), draft == null ? 635 : 251, 560, draft == null ? 159 : 193);
        if (draft != null)
            Put(ActionButton("Restart preview", () => previewClock.Restart()), 454, 560, 160);
        else
            screen.Click += delegate
            {
                previewClock.Restart();
            };
        mode.SelectedIndexChanged += delegate
        {
            UpdateInfo();
        };
        effect.SelectedIndexChanged += delegate
        {
            UpdateInfo();
        };
        radius.ValueChanged += delegate
        {
            UpdateInfo();
        };
        preset.SelectedIndex = starter;
        if (draft != null)
        {
            Text = "Projectile for weapon " + (weapon + 1).ToString("00") + " - " + Path.GetFileName(w.mod);
            string others = selected < 0 ? "" : Arsenal.Users(w, selected, weapon);
            LabelAt(selected < 0 ? "New projectile" : "Projectile " + (selected + 1).ToString("00"), 12, 10, 219);
            LabelAt("Apply returns to your weapon. Save to mod writes the weapon and projectile together.", 12, 51, 216, 110);
            var copy = Put(new CheckBox { Text = "Use a separate copy", Checked = selected < 0 || others.Length > 0, Enabled = selected >= 0 }, 18, 174, 210);
            var sharing = LabelAt("", 12, 212, 218, 220);
            Action describe = () =>
            {
                sharing.Text = copy.Checked ? "A free slot will be used. Existing rounds stay unchanged." : "Saving updates the original projectile.";
                if (others.Length > 0)
                    sharing.Text += "\n\nAlso used by " + others;
                readout.Text = copy.Checked ? "New projectile slot" : "Update slot " + (selected + 1).ToString("00");
            };
            copy.CheckedChanged += delegate
            {
                describe();
            };
            describe();
            style = RoundStyle.Read(draft);
            Fill(Studio.TextOf(Res.Cut(draft, 4, 32)), Arsenal.Decode(draft, true));
            CancelButton = Put(ActionButton("Cancel", () => DialogResult = DialogResult.Cancel), 660, 560, 132);
            Put(ActionButton("Apply to draft", () =>
            {
                Separate = copy.Checked;
                Res.Check(!Separate || Arsenal.Free(ws, true) >= 0, "All 32 slots are full. Edit an existing round or free a slot first.");
                Draft = RoundStyle.Encode(title.Text, Values(), style);
                DialogResult = DialogResult.OK;
            }), 803, 560, 164);
            StartPreview(-1);
            return;
        }

        if (weapon >= 0)
        {
            list.Height = 435;
            Put(ActionButton("Link selected to weapon", () =>
            {
                Res.Check(!dirty, "Save this projectile to the mod first.");
                Res.Check(File.Exists(FileFor(list.SelectedIndex)), "Choose a saved projectile.");
                Chosen = list.SelectedIndex;
                DialogResult = DialogResult.OK;
            }), 18, 500, 211);
        }

        Put(ActionButton("New projectile", () =>
        {
            int i = Arsenal.Free(ws, true);
            Res.Check(i >= 0, "All 32 projectile slots are occupied.");
            if (dirty && !Yes("Discard unsaved edits and start a new projectile?"))
                return;
            dirty = false;
            list.SelectedIndex = i;
            style = new RoundStyle();
            Fill("New projectile", Arsenal.Decode(Blank(), true));
            dirty = true;
            title.Focus();
            title.SelectAll();
        }), 251, 560, 166);
        Put(ActionButton("Duplicate to free slot", () =>
        {
            int i = Arsenal.Free(ws, true);
            Res.Check(i >= 0 && File.Exists(FileFor(list.SelectedIndex)), "Choose a saved projectile and leave at least one slot free.");
            int[] v = Values();
            string name = title.Text;
            var copyStyle = style;
            dirty = false;
            list.SelectedIndex = i;
            style = copyStyle;
            Fill(name, v);
            dirty = true;
        }), 427, 560, 200);
        StartPreview(selected);
    }

    void StartPreview(int slot)
    {
        // Playback controls are not edits to the projectile.
        Start(slot);
        slow = Put(new CheckBox { Text = "Preview at 1/4 speed" }, 639, 79, 180, 28);
        slow.CheckedChanged += delegate { previewClock.Restart(); };
    }

    void UpdateInfo()
    {
        speed.Enabled = gravity.Enabled = mode.SelectedIndex == 1;
        falloff.Enabled = radius.Value > 0;
        string[] hints =
        {
            "Instant hit along the aim line.",
            "Travels until contact or range limit. Gravity 98 gives 9.8 m/s².",
            "Marks the aim point, then strikes from above after the delay.",
            "Centers on the shooter. Set a radius to reach nearby units."
        };
        string[] effects =
        {
            "Direct HP damage bypasses armor.",
            "Restores HP up to maximum.",
            "Restores armor and subsystems up to maximum."
        };
        note.Text = hints[mode.SelectedIndex] + "  " + effects[effect.SelectedIndex] + (style == null ? "\nUse Flight and artwork for custom sprites, tracking and fuse settings." : "\n" + style.Art[0].Count + " flight frames, " + style.Art[1].Count + " impact frames. " + (mode.SelectedIndex == 1 ? style.V[1] + " ms fuse, " + style.V[2] + " degrees/s tracking." : ""));
        previewClock.Restart();
    }

    protected override void Dispose(bool disposing)
    {
        if (disposing)
            previewTimer.Dispose();
        base.Dispose(disposing);
    }

    // Unlocked horizontal test shot, using the same SI units and gravity as arsenal.c.
    void Preview(object sender, PaintEventArgs e)
    {
        var g = e.Graphics;
        Grid(g);
        int kind = mode.SelectedIndex;
        int[] v = style == null ? new RoundStyle().V : style.V;
        double t = 0, x = 0, z = 0, vx = (double)speed.Value, vz = 0, remain = range;
        double flight = 0, maxTime = v[1] > 0 ? v[1] * .001 : Double.PositiveInfinity;
        var path = new System.Collections.Generic.List<PointF>
        {
            new PointF(0, 0)
        };
        if (kind == 1)
        {
            while (remain > .1 && t < maxTime && path.Count < 12500)
            {
                double dt = Math.Min(.025, maxTime - t);
                double velocity = Math.Sqrt(vx * vx + vz * vz);
                if (v[3] > 0 && velocity > 0)
                {
                    double boost = Math.Min(4000, velocity + v[3] * dt) / velocity;
                    vx *= boost;
                    vz *= boost;
                }

                double dx = vx * dt, dz = vz * dt + (double)gravity.Value * .05 * dt * dt;
                double distance = Math.Sqrt(dx * dx + dz * dz);
                double fraction = distance > remain ? remain / distance : 1;
                x += dx * fraction;
                z += dz * fraction;
                vz += (double)gravity.Value * .1 * dt;
                remain -= distance;
                t += dt * fraction;
                path.Add(new PointF((float)x, (float)z));
            }

            flight = t * 1000;
        }

        int wait = (int)delay.Value;
        int duration = style == null ? (kind == 2 ? 330 : 140) : v[6];
        double clock = previewClock.ElapsedMilliseconds * (slow != null && slow.Checked ? .25 : 1);
        double ms = clock % (wait + flight + duration + 350) - wait;
        int at = Math.Min(path.Count - 1, (int)(Math.Max(0, ms) / 25));
        float scale = (float)Math.Min(266 / Math.Max(1, x), 93 / Math.Max(.1, z));
        var c = palette[(int)color.Value];
        using (var pen = new Pen(c, (float)width.Value))
        {
            float px = kind == 3 ? 164 : 276, py = 119;
            if (kind == 1)
            {
                var points = path.ConvertAll(p => new PointF(26 + p.X * scale, 52 + p.Y * scale)).ToArray();
                if (points.Length > 1)
                    g.DrawLines(Pens.SlateGray, points);
                px = points[at].X;
                py = points[at].Y;
                if (ms >= 0 && ms < flight && v[4] > 0 && at > 0)
                {
                    var a = points[at - 1];
                    double angle = Math.Atan2(py - a.Y, px - a.X);
                    float len = Math.Min(v[4] * scale, (float)Math.Sqrt((px - 26) * (px - 26) + (py - 52) * (py - 52)));
                    g.DrawLine(pen, px, py, px - len * (float)Math.Cos(angle), py - len * (float)Math.Sin(angle));
                }
            }

            if (ms >= 0 && ms < flight + duration)
            {
                bool hit = ms >= flight;
                if (kind == 0)
                    g.DrawLine(pen, 25, 60, px, py);
                if (kind == 2)
                    g.DrawLine(pen, px, 29, px, py);
                var frames = style == null ? null : style.Art[hit ? 1 : 0];
                if (frames != null && frames.Count > 0)
                {
                    int k = hit ? (int)((ms - flight) * frames.Count / duration) : (int)(ms / v[7]) % frames.Count;
                    using (var sprite = RoundStyle.ImageOf(frames[k], palette))
                    {
                        int side = v[5] * 2;
                        g.InterpolationMode = System.Drawing.Drawing2D.InterpolationMode.NearestNeighbor;
                        g.DrawImage(sprite, px - side / 2, py - side / 2, side, side);
                    }
                }
                else if (hit && style != null)
                {
                    float r = (float)(v[5] * 2 * (.25 + (ms - flight) / duration));
                    g.DrawEllipse(pen, px - r, py - r, r * 2, r * 2);
                }
                else
                {
                    float r = (float)width.Value * 2 + (hit ? 8 : 0);
                    g.DrawLine(pen, px - r, py, px + r, py);
                    g.DrawLine(pen, px, py - r, px, py + r);
                }
            }
        }

        g.DrawString(kind == 1 ? "Level shot   " + range + " m range" : Arsenal.Modes[kind], Font, Brushes.White, 9, 8);
        g.DrawString(kind == 1 ? String.Format("{0:0} ms   /   {1:0.#} m forward   /   {2:0.#} m drop", flight, x, z) : effect.Text + " × " + power.Value + "    " + wait + " ms delay", Font, Brushes.White, 9, 167);
    }

    void Fill(string name, int[] v)
    {
        title.Text = name;
        mode.SelectedIndex = v[0];
        effect.SelectedIndex = v[1];
        power.Value = v[2];
        speed.Value = v[3];
        gravity.Value = v[4];
        radius.Value = v[5];
        delay.Value = v[6];
        color.Value = v[7];
        width.Value = v[8];
        falloff.SelectedIndex = v[9];
        filter.SelectedIndex = v[10];
        force.Value = v[11];
        UpdateInfo();
    }

    int[] Values()
    {
        return new[]
        {
            mode.SelectedIndex,
            effect.SelectedIndex,
            (int)power.Value,
            (int)speed.Value,
            (int)gravity.Value,
            (int)radius.Value,
            (int)delay.Value,
            (int)color.Value,
            (int)width.Value,
            falloff.SelectedIndex,
            filter.SelectedIndex,
            (int)force.Value
        };
    }

    protected override void ApplyPreset(int i)
    {
        style = null;
        Fill(Arsenal.Rounds[i], Arsenal.Ammo[i]);
    }

    protected override void LoadSlot(int id)
    {
        string file = FileFor(id);
        if (File.Exists(file))
        {
            var data = File.ReadAllBytes(file);
            var v = Arsenal.Decode(data, true);
            style = RoundStyle.Read(data);
            Fill(Arsenal.Title(file), v);
        }
        else
        {
            style = new RoundStyle();
            Fill("New projectile", Arsenal.Decode(Blank(), true));
        }

        var users = Arsenal.Users(ws, id);
        readout.Text = users == "" ? "Unlinked projectile" : "Used by " + users;
    }

    protected override void SaveSlot(int id)
    {
        SaveAsset(ws, FileFor(id), RoundStyle.Encode(title.Text, Values(), style));
        Saved = id;
    }
}
