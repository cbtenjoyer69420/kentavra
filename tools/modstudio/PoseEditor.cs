using System;
using System.Drawing;
using System.Linq;
using System.IO;
using System.Windows.Forms;
using System.Diagnostics;
using System.Text;
using System.Text.RegularExpressions;

partial class PoseEditor : StudioForm
{
    sealed class View : Panel
    {
        public View()
        {
            DoubleBuffered = true;
        }
    }

    Rig rig = Rig.Gait(false);
    Workspace ws;
    SuitSprites sprites;
    readonly CheckBox pbaLegs = new CheckBox { Text = "PBA legs", Visible = false };
    NativeMotion legMotion;
    bool NativeLegs
    {
        get { return pbaLegs.Checked && legMotion != null && sprites != null &&
                     sprites.Parts != null && sprites.Parts.Walker && sprites.Parts.Matches(rig); }
    }
    ComboBox suit = Choice();
    CheckBox showArt = new CheckBox
    {
        Text = "Sprites",
        Checked = true
    };
    CheckBox showBones = new CheckBox
    {
        Text = "Joints",
        Checked = true
    };
    CheckBox ghost = new CheckBox
    {
        Text = "Onion skin"
    };
    string preset = "Example - Walk";
    View view = new View();
    ListBox tree = new ListBox
    {
        BackColor = PanelColor,
        ForeColor = Light,
        BorderStyle = BorderStyle.Fixed3D,
        IntegralHeight = false
    };
    ComboBox parent = Choice(), art = Choice(), camera = Choice(), key = Choice();
    TextBox name = Input("");
    NumericUpDown[] xyz = new NumericUpDown[3];
    NumericUpDown duration;
    Label state;
    Button play;
    Timer timer = new Timer
    {
        Interval = 20
    };
    Stopwatch clock = new Stopwatch();
    Timer lights = new Timer { Interval = 125 };
    int joint, frame, start;
    bool busy, dirty, drag;
    float zoom = 1, scale;
    PointF[] screen;
    string file, mods;
    byte[] saved;
    static ComboBox Choice()
    {
        return new ComboBox
        {
            DropDownStyle = ComboBoxStyle.DropDownList,
            BackColor = ControlColor,
            ForeColor = Light,
            FlatStyle = FlatStyle.System
        };
    }

    void Put(Control c, int x, int y, int w, int h = 32)
    {
        c.Dock = DockStyle.None;
        c.SetBounds(x, y, w, h);
        Controls.Add(c);
    }

    void LabelAt(string s, int x, int y, int w = 210)
    {
        Put(Caption(s, true), x, y, w, 26);
    }

    NumericUpDown Number(int x, int y, int min, int max)
    {
        var n = new NumericUpDown
        {
            Minimum = min,
            Maximum = max,
            BackColor = ControlColor,
            ForeColor = Light
        };
        Put(n, x, y, 98);
        return n;
    }

    public byte[] WeaponClip;
    public PoseEditor(Workspace workspace, Archive staged = null, Rig weapon = null)
    {
        ws = workspace;
        motionArchive = staged;
        mods = ws == null ? Path.Combine(AppDomain.CurrentDomain.BaseDirectory, "Mods") : Path.GetDirectoryName(ws.mod);
        Text = "PBA Posture and Animation - Kentavra Mod Studio";
        ClientSize = new Size(1150, 714);
        MinimumSize = Size;
        Put(ActionButton("Stand pose", () =>
        {
            if (Discard())
            {
                preset = "Standard PBA";
                rig = Rig.Standard();
                file = null;
                saved = null;
                ResetRig();
            }
        }), 15, 12, 104);
        Put(showArt, 129, 4, 102, 24);
        Put(ghost, 129, 29, 106, 24);
        ghost.CheckedChanged += delegate
        {
            view.Invalidate();
        };
        Put(showBones, 873, 610, 87);
        Put(suit, 964, 610, 165);
        suit.Items.AddRange(new[] { "Scout", "Standard", "Heavy", "Heg scout", "Heg normal", "Heg heavy", "Clone 1", "Clone 2", "Clone 3", "Pirate", "Alternate" });
        suit.SelectedIndexChanged += delegate
        {
            if (sprites != null)
                sprites.Dispose();
            sprites = null;
            if (ws != null)
                Guard(() => sprites = new SuitSprites(ws, suit.SelectedIndex, staged));
            if (legMotion != null) SetLegs(null);
            view.Invalidate();
        };
        suit.SelectedIndex = SuitSpec.ModelFor(ws);
        showArt.Enabled = ws != null;
        showArt.CheckedChanged += delegate
        {
            view.Invalidate();
        };
        showBones.CheckedChanged += delegate
        {
            view.Invalidate();
        };
        Put(ActionButton("New walker", () =>
        {
            if (Discard())
            {
                preset = "Walker";
                rig = Rig.Walker();
                file = null;
                saved = null;
                ResetRig();
            }
        }), 240, 12, 111);
        Put(ActionButton("Open rig", OpenRig), 361, 12, 100);
        Put(ActionButton("Save rig", () => Save(false)), 471, 12, 100);
        Put(ActionButton("Save as", () => Save(true)), 581, 12, 100);
        if (weapon == null)
            Put(ActionButton("Export suit to mod", CreateMod, 164, true), 691, 12, 164);
        else
        {
            Text = "Weapon posture   /   First key holds, firing plays through to the first key";
            rig = weapon;
            preset = "Weapon clip";
            Put(ActionButton("Attach to weapon", () =>
            {
                WeaponClip = rig.Encode();
                dirty = false;
                Close();
            }, 164, true), 691, 12, 164);
        }

        camera.Items.AddRange(new[] { "Orbit · 3D", "Front · X / Z", "Side · Y / Z", "Top · X / Y" });
        camera.SelectedIndex = 0;
        Put(camera, 873, 15, 254);
        LabelAt("Attachments", 10, 65, 105);
        Put(pbaLegs, 1033, 14, 99, 25);
        tips.SetToolTip(pbaLegs, "Preview the game's four legs. Clear to view and edit the saved joint keys.");
        pbaLegs.CheckedChanged += delegate
        {
            start = head;
            if (timer.Enabled) clock.Restart();
            view.Invalidate();
        };
        Put(tree, 16, 97, 213, 315);
        bool canEditJets = ws != null && weapon == null;
        Put(ActionButton("Game motion...", OpenNative), 16, 424, canEditJets ? 112 : 213);
        if (canEditJets)
            Put(ActionButton("Jump jets...", () =>
            {
                bool resume = timer.Enabled;
                Stop();
                try
                {
                    using (var editor = new JumpJets(ws, sprites, rig, head, NativeLegs ? legMotion : null))
                        editor.ShowDialog(this);
                }
                finally { if (resume) Toggle(); }
            }), 132, 424, 97);
        Put(ActionButton("New animation...", NewAnimation), 16, 465, 213);
        Put(ActionButton("Animations and slots...", OpenLibrary), 16, 506, 213);
        Put(ActionButton("Add child", () => AddNode(joint + 1)), 16, 554, 103);
        Put(ActionButton("+ Root", () => AddNode(0)), 126, 554, 103);
        Put(ActionButton("Remove", () =>
        {
            Stop();
            rig.Remove(joint);
            joint = Math.Min(joint, rig.Nodes.Count - 1);
            Change();
            RefreshList();
        }), 16, 596, 103);
        Put(view, 242, 64, 613, 524);
        view.Paint += Draw;
        view.MouseDown += Press;
        view.MouseMove += MoveJoint;
        view.MouseUp += delegate
        {
            FinishDrag();
        };
        view.MouseWheel += (s, e) =>
        {
            zoom = Math.Min(4, Math.Max(.002f, zoom * (e.Delta > 0 ? 1.12f : 0.89f)));
            view.Invalidate();
        };
        camera.SelectedIndexChanged += delegate
        {
            view.Invalidate();
        };
        LabelAt("Joint name", 866, 64);
        Put(name, 873, 94, 254);
        name.MaxLength = 24;
        LabelAt("Attach to", 866, 135);
        Put(parent, 873, 165, 254);
        LabelAt("Segment art", 866, 205);
        Put(art, 873, 235, 254);
        art.Items.AddRange(Rig.Parts);
        LabelAt("Local offset (% of shoulder span)", 866, 280, 265);
        for (int i = 0; i < 3; i++)
        {
            int axis = i;
            LabelAt(new[] { "X    Right", "Y    Forward", "Z    Up" }[i], 866, 314 + i * 40, 140);
            xyz[i] = Number(1029, 314 + i * 40, -400, 400);
            xyz[i].ValueChanged += delegate
            {
                if (!busy)
                {
                    Stop();
                    rig.Keys[frame].Offsets[joint][axis] = (int)xyz[axis].Value;
                    Change();
                }
            };
        }

        BranchTools();
        LabelAt("Key duration (ms)", 866, 562, 150);
        duration = Number(1029, 562, 20, 10000);
        Put(play = ActionButton("Play loop", Toggle, 116, true), 242, 603, 116);
        Put(key, 371, 607, 166);
        Put(ActionButton("Duplicate key", Duplicate), 548, 603, 148);
        Put(ActionButton("Remove key", DeleteKey), 706, 603, 149);
        Put(state = Caption("", true), 11, 681, 1118, 26);
        state.BorderStyle = BorderStyle.Fixed3D;
        Timeline();
        tree.SelectedIndexChanged += delegate
        {
            if (!busy && tree.SelectedIndex >= 0)
            {
                joint = tree.SelectedIndex;
                RefreshFields();
            }
        };
        key.SelectedIndexChanged += delegate
        {
            if (!busy && key.SelectedIndex >= 0)
            {
                Stop();
                frame = key.SelectedIndex;
                head = TimeAtKey();
                strip.Invalidate();
                RefreshFields();
            }
        };
        duration.ValueChanged += delegate
        {
            if (!busy)
            {
                Stop();
                rig.Keys[frame].Ms = (int)duration.Value;
                Change();
            }
        };
        name.TextChanged += delegate
        {
            if (!busy)
            {
                rig.Nodes[joint].Name = name.Text;
                busy = true;
                tree.Items[joint] = Title(joint);
                busy = false;
                Change();
            }
        };
        parent.SelectedIndexChanged += delegate
        {
            if (!busy && parent.SelectedIndex >= 0)
            {
                Stop();
                Guard(() =>
                {
                    rig.Reparent(joint, parent.SelectedIndex);
                    Change();
                });
                RefreshFields();
            }
        };
        art.SelectedIndexChanged += delegate
        {
            if (!busy && art.SelectedIndex >= 0)
            {
                rig.Nodes[joint].Art = Rig.Codes[art.SelectedIndex];
                Change();
            }
        };
        lights.Tick += delegate
        {
            if (!timer.Enabled && sprites != null && sprites.HasLights && showArt.Checked)
                view.Invalidate();
        };
        lights.Start();
        timer.Tick += delegate
        {
            double elapsed = clock.ElapsedMilliseconds * rate;
            if (NativeLegs && legMotion.End-legMotion.First > 1)
                elapsed *= (double)rig.Period/legMotion.Duration;
            if (once && elapsed >= rig.Period - start)
            {
                Stop();
                Seek(0);
            }
            else
                Seek((start + (int)(elapsed % rig.Period)) % rig.Period);
        };
        FormClosing += (s, e) => e.Cancel = !Discard();
        // Give extra space to the viewport, attachment list and timeline.
        foreach (Control c in Controls)
        {
            if (c == view)
                c.Anchor = AnchorStyles.Left | AnchorStyles.Right | AnchorStyles.Top | AnchorStyles.Bottom;
            else if (c == tree)
                c.Anchor = AnchorStyles.Left | AnchorStyles.Top | AnchorStyles.Bottom;
            else if (c == strip || c == state)
                c.Anchor = AnchorStyles.Left | AnchorStyles.Right | AnchorStyles.Bottom;
            else if (c.Left >= 866)
                c.Anchor = AnchorStyles.Right | (c.Top >= 600 ? AnchorStyles.Bottom : AnchorStyles.Top);
            else if (c.Top >= 424)
                c.Anchor = AnchorStyles.Left | AnchorStyles.Bottom;
        }
        view.Resize += delegate { view.Invalidate(); };
        strip.Resize += delegate { strip.Invalidate(); };
        if (weapon == null && sprites != null && sprites.Parts != null)
        {
            file = ClipLibrary.Binding(ws, 1);
            if (!File.Exists(file)) file = Path.Combine(ws.mod, "PBA", "pose.krg");
            saved = File.ReadAllBytes(file);
            rig = Rig.Decode(saved);
            showBones.Checked = false;
        }
        else if (weapon == null && ws != null)
        {
            try
            {
                rig = new NativeMotion(ws, staged, suit.SelectedIndex, 1).Capture();
                preset = "Game - Walk (" + suit.Text + ")";
            }
            catch (Exception ex)
            {
                preset = "Example - Walk (game motion unavailable)";
                tips.SetToolTip(state, ex.Message);
            }
        }
        ResetRig();
    }

    protected override void Dispose(bool disposing)
    {
        if (disposing)
        {
            lights.Dispose();
            timer.Dispose();
            tips.Dispose();
            if (tree.ContextMenuStrip != null)
                tree.ContextMenuStrip.Dispose();
            if (sprites != null)
                sprites.Dispose();
            if (strip.ContextMenuStrip != null)
                strip.ContextMenuStrip.Dispose();
        }

        base.Dispose(disposing);
    }

    void Change()
    {
        if (NativeLegs && sprites.Parts.Leg(joint)) pbaLegs.Checked = false;
        Record();
        dirty = true;
        UpdateStatus();
        view.Invalidate();
    }

    void UpdateStatus()
    {
        state.Text = (dirty ? "Unsaved    /    " : "") + (file ?? preset + (ws == null ? "    /    Connect game for sprites" : "")) + "    ·    " + rig.Nodes.Count + " attachments    ·    " + rig.Keys.Count + (rig.Keys.Count == 1 ? " key" : " keys") + "    ·    " + rig.Period + " ms";
    }

    string Title(int i)
    {
        return (i + 1).ToString("00") + "    " + rig.Nodes[i].Name;
    }

    bool Discard()
    {
        Stop();
        return !dirty || Yes("Discard unsaved rig changes?");
    }

    void SetLegs(NativeMotion take)
    {
        camera.Width = 254;
        legMotion = null;
        pbaLegs.Checked = false;
        pbaLegs.Visible = false;
        if (sprites == null || sprites.Parts == null || !sprites.Parts.Walker || !sprites.Parts.Matches(rig)) return;
        int index = Array.FindIndex(ClipLibrary.Slots, s => String.Equals(s, Path.GetFileNameWithoutExtension(file), StringComparison.OrdinalIgnoreCase));
        if (take == null && index < 0) return;
        camera.Width = 147;
        pbaLegs.Visible = true;
        try
        {
            legMotion = take ?? NativeMotion.CrabState(ws, motionArchive, suit.SelectedIndex, index+1);
            pbaLegs.Enabled = pbaLegs.Checked = true;
            tips.SetToolTip(pbaLegs, "Preview the game's four legs. Clear to view and edit the saved joint keys.");
        }
        catch (Exception ex)
        {
            pbaLegs.Enabled = false;
            tips.SetToolTip(pbaLegs, ex.Message);
        }
    }

    void ResetRig(NativeMotion take = null)
    {
        Stop();
        joint = frame = head = 0;
        SetLegs(take);
        undo.Clear();
        redo.Clear();
        snapshot = rig.Copy();
        copied = null;
        strip.Invalidate();
        dirty = false;
        zoom = rig.FitScale(view.ClientSize, 1.2f, sprites) / 1.2f;
        pan = PointF.Empty;
        screen = null;
        RefreshList();
        if (rig.Keys.Count > 1)
            Toggle();
    }

    void RefreshList()
    {
        busy = true;
        screen = null;
        tree.BeginUpdate();
        tree.Items.Clear();
        for (int i = 0; i < rig.Nodes.Count; i++)
            tree.Items.Add(Title(i));
        tree.SelectedIndex = joint;
        tree.EndUpdate();
        key.Items.Clear();
        for (int i = 0; i < rig.Keys.Count; i++)
            key.Items.Add("Key " + (i + 1) + " of " + rig.Keys.Count);
        key.SelectedIndex = frame;
        RefreshFields();
    }

    void RefreshFields()
    {
        busy = true;
        var n = rig.Nodes[joint];
        name.Text = n.Name;
        parent.Items.Clear();
        parent.Items.Add("00    Pelvis");
        for (int i = 0; i < joint; i++)
            parent.Items.Add(Title(i));
        parent.SelectedIndex = n.Parent;
        art.SelectedIndex = Array.IndexOf(Rig.Codes, n.Art);
        for (int i = 0; i < 3; i++)
            xyz[i].Value = rig.Keys[frame].Offsets[joint][i];
        duration.Value = rig.Keys[frame].Ms;
        busy = false;
        UpdateStatus();
        view.Invalidate();
    }

    void AddNode(int p)
    {
        Stop();
        joint = rig.Add("New limb", p, 10, 40, 25, -30) - 1;
        Change();
        RefreshList();
    }

    void Duplicate()
    {
        Stop();
        Res.Check(rig.Keys.Count < 64, "The limit is 64 keys.");
        rig.Keys.Insert(frame + 1, rig.Keys[frame].Copy());
        frame++;
        Change();
        RefreshList();
    }

    void DeleteKey()
    {
        Stop();
        Res.Check(rig.Keys.Count > 1, "Keep at least one key.");
        rig.Keys.RemoveAt(frame);
        frame = Math.Min(frame, rig.Keys.Count - 1);
        Change();
        RefreshList();
    }

    int TimeAtKey()
    {
        return rig.Keys.Take(frame).Sum(k => k.Ms);
    }

    void Toggle()
    {
        if (timer.Enabled)
        {
            Stop();
            return;
        }

        if (rig.Keys.Count == 1)
        {
            state.Text = "This pose has one key. Duplicate it and move a joint, or load an animation.";
            return;
        }

        start = head;
        clock.Restart();
        timer.Start();
        play.Text = "Pause";
    }

    void Stop()
    {
        timer.Stop();
        once = false;
        clock.Stop();
        play.Text = "Play loop";
        view.Invalidate();
    }

    double yaw = -.74;
    Point last;
    void Press(object sender, MouseEventArgs e)
    {
        if (screen == null)
            return;
        last = e.Location;
        if (e.Button == MouseButtons.Right)
        {
            panning = true;
            return;
        }

        if (e.Button != MouseButtons.Left)
            return;
        if (camera.SelectedIndex == 0)
        {
            drag = true;
            return;
        }

        Stop();
        int best = -1;
        double min = 17 * 17;
        for (int i = 1; i < screen.Length; i++)
        {
            double x = screen[i].X - e.X, y = screen[i].Y - e.Y;
            if (x * x + y * y < min || (x * x + y * y == min && i == joint + 1))
            {
                best = i - 1;
                min = x * x + y * y;
            }
        }

        if (best >= 0)
        {
            tree.SelectedIndex = best;
            pointerOffset = new PointF(e.X - screen[best + 1].X, e.Y - screen[best + 1].Y);
            dragStart = null;
            drag = true;
        }
    }

    void MoveJoint(object sender, MouseEventArgs e)
    {
        if (panning && e.Button == MouseButtons.Right)
        {
            pan.X += e.X - last.X;
            pan.Y += e.Y - last.Y;
            last = e.Location;
            view.Invalidate();
            return;
        }

        if (!drag || e.Button != MouseButtons.Left || e.Location == last)
            return;
        if (camera.SelectedIndex == 0)
        {
            yaw += (e.X - last.X) * .012;
            last = e.Location;
            view.Invalidate();
            return;
        }

        last = e.Location;
        EditDrag(e);
    }

    void Draw(object sender, PaintEventArgs e)
    {
        var g = e.Graphics;
        g.Clear(CanvasColor);
        g.SmoothingMode = System.Drawing.Drawing2D.SmoothingMode.AntiAlias;
        int at = head;
        var nodes = rig.Sample(at);
        var ends = NativeLegs ? sprites.Parts.ApplyLegs(nodes, legMotion, at, rig.Period) : null;
        scale = 1.20f * zoom;
        int mode = camera.SelectedIndex;
        bool parts = showArt.Checked && sprites != null && sprites.Parts != null && sprites.Parts.Matches(rig);
        double orbit = parts ? Math.Round(yaw * 8 / Math.PI) * Math.PI / 8 : yaw;
        Func<double[], PointF> project = p =>
        {
            double x = p[0], y = p[1], z = p[2];
            double u = mode == 0 ? x * Math.Cos(orbit) - y * Math.Sin(orbit) : mode == 2 ? y : x;
            double v = mode == 0 ? (parts ? .92388 : .96) * z - (parts ? .38268 : .28) * (y * Math.Cos(orbit) + x * Math.Sin(orbit)) : mode == 3 ? y : z;
            return new PointF(view.Width / 2 + pan.X + (float)u * scale, view.Height / 2 - 9 + pan.Y - (float)v * scale);
        };
        screen = nodes.Select(project).ToArray();
        using (var grid = new Pen(Color.FromArgb(91, 99, 110)))
        {
            double floor = NativeLegs ? legMotion.Floor : -126;
            for (int i = -600; i <= 600; i += 50)
            {
                if (mode == 0)
                {
                    g.DrawLine(grid, project(new double[] { i, -600, floor }), project(new double[] { i, 600, floor }));
                    g.DrawLine(grid, project(new double[] { -600, i, floor }), project(new double[] { 600, i, floor }));
                }
                else
                {
                    g.DrawLine(grid, view.Width / 2 + pan.X + i * scale, 0, view.Width / 2 + pan.X + i * scale, view.Height);
                    g.DrawLine(grid, 0, view.Height / 2 - 9 + pan.Y + i * scale, view.Width, view.Height / 2 - 9 + pan.Y + i * scale);
                }
            }
        }

        double facing = mode == 0 ? yaw : mode == 2 ? -Math.PI / 2 : 0;
        Func<double[], double> depth = p => mode == 3 ? p[2] : p[1] * Math.Cos(facing) + p[0] * Math.Sin(facing) + (mode == 0 ? p[2] * .29 : 0);
        var order = Enumerable.Range(0, rig.Nodes.Count).OrderBy(i => depth(nodes[i + 1]) + depth(nodes[rig.Nodes[i].Parent]));
        if (ghost.Checked && rig.Keys.Count > 1)
        {
            int prior = (frame + rig.Keys.Count - 1) % rig.Keys.Count;
            int previous = rig.Keys.Take(prior).Sum(k => k.Ms);
            var shadow = rig.Sample(previous);
            if (NativeLegs) sprites.Parts.ApplyLegs(shadow, legMotion, previous, rig.Period);
            var old = shadow.Select(project).ToArray();
            using (var pen = new Pen(Color.FromArgb(150, 225, 226, 228), 4))
            {
                pen.DashStyle = System.Drawing.Drawing2D.DashStyle.Dot;
                for (int i = 0; i < rig.Nodes.Count; i++)
                    g.DrawLine(pen, old[rig.Nodes[i].Parent], old[i + 1]);
            }
        }

        bool textured = showArt.Checked && sprites != null && !(parts && mode == 3);
        if (textured && parts)
            sprites.Parts.Draw(g, nodes, facing, mode == 0 ? 1 : 0, scale, screen[0], rig, at, ends);
        else if (textured)
            foreach (int i in order)
            {
                var n = rig.Nodes[i];
                sprites.Draw(g, n.Art, facing, screen[n.Parent], screen[i + 1], scale, (int)at);
            }

        if (!textured || showBones.Checked)
        {
            foreach (int i in order)
            {
                var n = rig.Nodes[i];
                var a = screen[n.Parent];
                var b = screen[i + 1];
                Color color = i == joint ? Color.Orange : n.Art == 0 ? Color.LightGray : (n.Art % 2 == 0 ? Color.LightBlue : Color.CornflowerBlue);
                using (var pen = new Pen(color, textured ? 1.5f : n.Art == 0 ? 1.5f : n.Art == 9 ? 16 : 6))
                {
                    if (n.Art == 0)
                        pen.DashStyle = System.Drawing.Drawing2D.DashStyle.Dash;
                    g.DrawLine(pen, a, b);
                    if (ends != null && ends[i] != null)
                        g.DrawLine(pen, b, project(ends[i]));
                }
            }

            for (int i = 0; i < screen.Length; i++)
            {
                var p = screen[i];
                g.FillEllipse(i == joint + 1 ? Brushes.Orange : Brushes.White, p.X - 4, p.Y - 4, 8, 8);
            }
        }

        if (motionPath.Checked && rig.Keys.Count > 1)
            DrawPath(g, project);
        string native = NativeLegs ? "     PBA " + legMotion.Duration + " ms" : "";
        g.DrawString(Title(joint) + "     " + at + " / " + rig.Period + " ms" + native, Font, Brushes.White, 12, 11);
        using (var pen = new Pen(SystemColors.Highlight, 4))
            g.DrawLine(pen, 0, view.Height - 3, (float)view.Width * at / rig.Period, view.Height - 3);
    }

    void OpenRig()
    {
        var path = OpenPath("Kentavra rig|*.krg", mods);
        if (path == null)
            return;
        var bytes = File.ReadAllBytes(path);
        var next = Rig.Decode(bytes);
        if (!Discard())
            return;
        rig = next;
        file = path;
        saved = bytes;
        ResetRig();
    }

    void Save(bool copy)
    {
        Stop();
        var bytes = rig.Encode();
        string path = file;
        if (copy || path == null)
            using (var d = new SaveFileDialog
            {
                Filter = "Kentavra rig|*.krg",
                FileName = "pose.krg",
                InitialDirectory = mods,
                RestoreDirectory = true
            }

            )
            {
                if (d.ShowDialog(this) != DialogResult.OK)
                    return;
                path = d.FileName;
            }

        Res.Check(String.Equals(Path.GetExtension(path), ".krg", StringComparison.OrdinalIgnoreCase), "Save rig files with the .krg extension.");
        Workspace.CheckPath(path);
        if (File.Exists(path))
        {
            var old = File.ReadAllBytes(path);
            if (String.Equals(path, file, StringComparison.OrdinalIgnoreCase))
                Res.Check(old.SequenceEqual(saved), "Rig changed on disk. Save as a new file.");
            else
                Res.Check(Yes("Replace this rig and keep a dated backup?"), "No files changed.");
            Archive.NewFile(path + "." + DateTime.Now.ToString("yyyyMMddHHmmssfffffff") + ".bak", old);
        }

        Workspace.Write(path, bytes);
        file = path;
        saved = bytes;
        dirty = false;
        UpdateStatus();
    }

    public static byte[] SuitProfile(string path, int model)
    {
        string row = "model=" + model;
        if (!File.Exists(path))
            return Encoding.ASCII.GetBytes(row + "\r\nbase=standard\r\nweapons=4,0,5,0\r\nequipment=0\r\n");
        string text = File.ReadAllText(path);
        var key = new Regex(@"^[ \t]*model[ \t]*=[ \t]*\d+", RegexOptions.Multiline | RegexOptions.IgnoreCase);
        return Encoding.UTF8.GetBytes(key.IsMatch(text) ? key.Replace(text, row) : row + "\r\n" + text);
    }

    void CreateMod()
    {
        Stop();
        var bytes = rig.Encode();
        var folder = ws != null ? ws.mod : Folder("Choose a new or empty mod folder inside Mods, for example Mods\\Walker", mods);
        if (folder == null)
            return;
        Res.Check(Regex.IsMatch(Path.GetFileName(folder), @"^[a-zA-Z0-9_-][a-zA-Z0-9 _-]{0,62}$"), "Use up to 63 letters, digits, spaces, _ or - for the mod name.");
        string pba = Path.Combine(folder, "PBA"), path = Path.Combine(pba, "pose.krg"), suit = Path.Combine(pba, "suit.txt");
        Res.Check(String.Equals(Path.GetFileName(Path.GetDirectoryName(folder)), "Mods", StringComparison.OrdinalIgnoreCase) && !Path.GetFileName(folder).Equals("off", StringComparison.OrdinalIgnoreCase), "Choose a mod folder inside Mods.");
        Workspace.CheckPath(path);
        Workspace.CheckPath(suit);
        if (File.Exists(path))
        {
            if (!Yes("Replace " + path + " and keep a backup?"))
                return;
            var prior = File.ReadAllBytes(path);
            if (String.Equals(path, file, StringComparison.OrdinalIgnoreCase))
                Res.Check(prior.SequenceEqual(saved), "Rig changed on disk. Reopen first.");
            Archive.NewFile(path + "." + DateTime.Now.ToString("yyyyMMddHHmmssfffffff") + ".bak", prior);
        }

        Directory.CreateDirectory(pba);
        var profile = SuitProfile(suit, this.suit.SelectedIndex);
        if (File.Exists(suit) && !File.ReadAllBytes(suit).SequenceEqual(profile))
        {
            if (!Yes("Update the model in suit.txt to " + this.suit.Text + "? All other settings will stay the same."))
                return;
            Archive.NewFile(suit + "." + DateTime.Now.ToString("yyyyMMddHHmmssfffffff") + ".bak", File.ReadAllBytes(suit));
        }

        ModDetails.Ensure(folder);
        Workspace.Write(suit, profile);
        Workspace.Write(path, bytes);
        file = path;
        saved = bytes;
        dirty = false;
        UpdateStatus();
        MessageBox.Show(this, "Created " + pba + "\n\nRestart Kentavra and select the suit in Mission Outfitting. Use the sharp view.", "Mod created");
    }
}
