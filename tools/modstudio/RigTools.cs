using System;
using System.Linq;
using System.Collections.Generic;
using System.Text;
using System.Text.RegularExpressions;
using System.Windows.Forms;
using System.Drawing;

partial class Rig
{
    // Rotate all local vectors about the selected joint's parent. Derive every
    // update from the drag start so rounding never accumulates while dragging.
    public bool RotateBranch(Key initial, Key target, int index, int u, int v, double angle)
    {
        var ids = Branch(index);
        double c = Math.Cos(angle), s = Math.Sin(angle);
        var rotated = new List<int[]>();
        foreach (int i in ids)
        {
            var a = initial.Offsets[i];
            int x = (int)Math.Round(a[u] * c - a[v] * s);
            int y = (int)Math.Round(a[u] * s + a[v] * c);
            if (Math.Abs(x) > 400 || Math.Abs(y) > 400)
                return false;
            rotated.Add(new[] { x, y });
        }

        for (int i = 0; i < ids.Length; i++)
        {
            target.Offsets[ids[i]][u] = rotated[i][0];
            target.Offsets[ids[i]][v] = rotated[i][1];
        }

        return true;
    }

    public bool Matches(Rig other)
    {
        return other != null && Nodes.Count == other.Nodes.Count && Enumerable.Range(0, Nodes.Count).All(i => Nodes[i].Art == other.Nodes[i].Art && Nodes[i].Parent == other.Nodes[i].Parent);
    }

    // Same branch selection and fallback as port_pba_layers. Keep the
    // locomotion parent's position when applying weapon-local offsets.
    public double[][] WithMovement(int shotTime, Rig movement, int movementTime)
    {
        var arms = Sample(shotTime);
        if (!Matches(movement))
            return arms;
        var points = movement.Sample(movementTime);
        var attached = new bool[points.Length];
        for (int i = 0; i < Nodes.Count; i++)
        {
            int parent = Nodes[i].Parent;
            attached[i + 1] = (Nodes[i].Art & 15) >= 10 || attached[parent];
            if (attached[i + 1])
                for (int d = 0; d < 3; d++)
                    points[i + 1][d] = points[parent][d] + arms[i + 1][d] - arms[parent][d];
        }

        return points;
    }

    // Node IDs include the root at 0. UI selections and offsets are zero based.
    public int[] Branch(int index)
    {
        var inside = new bool[Nodes.Count + 1];
        for (int i = index; i < Nodes.Count; i++)
            inside[i + 1] = i == index || inside[Nodes[i].Parent];
        return Enumerable.Range(0, Nodes.Count).Where(i => inside[i + 1]).ToArray();
    }

    // Match whole side labels, including walker joints like "Front L socket".
    static readonly Regex sideLabel = new Regex(@"(?<![\p{L}\d])(Left|Right|L|R)(?![\p{L}\d])",
        RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);

    static string OppositeName(string name, out bool left)
    {
        var label = sideLabel.Match(name);
        left = label.Success && Char.ToUpperInvariant(label.Value[0]) == 'L';
        if (!label.Success || label.NextMatch().Success) return null;
        string other = label.Length == 1 ? (left ? "R" : "L") : (left ? "Right" : "Left");
        return name.Substring(0, label.Index) + other + name.Substring(label.Index + label.Length);
    }

    string BranchName(string name, bool mirror)
    {
        bool left;
        string other = mirror ? OppositeName(name, out left) ?? name : name;
        for (int i = 1;; i++)
        {
            string suffix = i == 1 ? "" : " " + i;
            string trimmed = other;
            while (Encoding.UTF8.GetByteCount(trimmed + suffix) > 24)
                trimmed = trimmed.Substring(0, trimmed.Length - (Char.IsLowSurrogate(trimmed[trimmed.Length - 1]) ? 2 : 1));
            string candidate = trimmed + suffix;
            if (!Nodes.Any(n => String.Equals(n.Name, candidate, StringComparison.OrdinalIgnoreCase)))
                return candidate;
        }
    }

    Key[] BranchPoses(bool oppositePhase)
    {
        // Sample by elapsed time because key durations can differ.
        int at = 0;
        return Keys.Select(k =>
        {
            var value = oppositePhase ? At((at + Period / 2) % Period) : k;
            at += k.Ms;
            return value;
        }).ToArray();
    }

    static void MirrorOffset(Key source, int from, Key target, int to)
    {
        var v = source.Offsets[from];
        target.Offsets[to] = new[] { -v[0], v[1], v[2] };
    }

    // Live edits affect just the manipulated links, including the IK parent
    // or rotated descendants. Leave ambiguous or missing pairs alone.
    public void MirrorLeftEdit(int frame, IEnumerable<int> changed)
    {
        var names = Enumerable.Range(0, Nodes.Count).ToLookup(i => Nodes[i].Name, StringComparer.OrdinalIgnoreCase);
        foreach (int i in changed)
        {
            bool left;
            string other = OppositeName(Nodes[i].Name, out left);
            if (left && other != null && names[Nodes[i].Name].Count() == 1 && names[other].Count() == 1)
                MirrorOffset(Keys[frame], i, Keys[frame], names[other].Single());
        }
    }

    // Overwrite existing offsets only. Resolve all pairs before touching any key.
    public int MirrorMotion(bool fromLeft, bool oppositePhase, int onlyKey = -1, int root = -1)
    {
        if (root >= 0)
            Res.Check(OppositeName(Nodes[root].Name, out fromLeft) != null,
                "Select a left or right joint, such as Left shoulder.");
        var names = Enumerable.Range(0, Nodes.Count).ToLookup(i => Nodes[i].Name, StringComparer.OrdinalIgnoreCase);
        var pairs = new Dictionary<int, int>();
        var sources = root < 0 ? Enumerable.Range(0, Nodes.Count) : Branch(root);
        foreach (int i in sources)
        {
            bool left;
            string other = OppositeName(Nodes[i].Name, out left);
            if (other == null || left != fromLeft) continue;
            if (!names.Contains(other) && i != root) continue;
            Res.Check(names[Nodes[i].Name].Count() == 1 && names[other].Count() == 1,
                "Expected one matching pair for " + Nodes[i].Name + ". Check the joint names or use Copy motion.");
            pairs.Add(i, names[other].Single());
        }
        Res.Check(pairs.Count > 0, "No matching left and right joints. Use names like Left wrist and Right wrist, or use Copy motion for custom names.");
        var poses = BranchPoses(oppositePhase);
        for (int k = 0; k < Keys.Count; k++)
        {
            if (onlyKey >= 0 && k != onlyKey) continue;
            foreach (var pair in pairs)
                MirrorOffset(poses[k], pair.Key, Keys[k], pair.Value);
        }
        return pairs.Count;
    }

    public int CopyBranch(int root, bool mirror, bool oppositePhase)
    {
        var ids = Branch(root);
        Res.Check(ids.Length + Nodes.Count <= 63, "This copy would exceed 63 attachments.");
        var map = new int[Nodes.Count + 1];
        var poses = BranchPoses(oppositePhase);
        foreach (int i in ids)
        {
            var n = Nodes[i];
            int art = n.Art;
            if (mirror && art != 0 && art != 9)
                art ^= 1;
            int node = Add(BranchName(n.Name, mirror), i == root ? n.Parent : map[n.Parent], art, 0, 0, 0);
            map[i + 1] = node;
            for (int k = 0; k < Keys.Count; k++)
            {
                int[] v = (int[])poses[k].Offsets[i].Clone();
                if (mirror)
                    v[0] = -v[0];
                Keys[k].Offsets[node - 1] = v;
            }
        }

        return map[root + 1] - 1;
    }

    public void RemoveBranch(int root)
    {
        var ids = Branch(root);
        Res.Check(ids.Length < Nodes.Count, "Keep at least one attachment.");
        foreach (int i in ids.Reverse())
            Remove(i);
    }

    public void Reparent(int index, int parent)
    {
        Res.Check(parent >= 0 && parent <= index, "Choose an earlier joint or the pelvis.");
        var offsets = new List<int[]>();
        int t = 0;
        foreach (var key in Keys)
        {
            var points = Sample(t);
            var v = Enumerable.Range(0, 3).Select(d => (int)(points[index + 1][d] - points[parent][d])).ToArray();
            Res.Check(v.All(c => Math.Abs(c) <= 400), "This parent would put a key outside the allowed offset range.");
            offsets.Add(v);
            t += key.Ms;
        }

        Nodes[index].Parent = parent;
        for (int k = 0; k < Keys.Count; k++)
            Keys[k].Offsets[index] = offsets[k];
    }

    // KRG playback interpolates linearly. Bake smoothstep into ordinary keys
    // so preview and runtime agree, preserving total time including the seam.
    public void Ease(int frame, int divisions)
    {
        Res.Check(Keys.Count > 1, "Duplicate a key and move a joint first.");
        Res.Check(divisions >= 2 && divisions <= 8 && Keys.Count + divisions - 1 <= 64, "This transition would exceed 64 keys.");
        var a = Keys[frame];
        var b = Keys[(frame + 1) % Keys.Count];
        int total = a.Ms;
        Res.Check(total >= 20 * divisions, "Allow at least 20 ms per step.");
        for (int i = 1; i < divisions; i++)
        {
            double t = (double)i / divisions;
            t = t * t * (3 - 2 * t);
            var k = a.Copy();
            k.Ms = (i + 1) * total / divisions - i * total / divisions;
            for (int j = 0; j < Nodes.Count; j++)
                for (int d = 0; d < 3; d++)
                    k.Offsets[j][d] = (int)Math.Round(a.Offsets[j][d] * (1 - t) + b.Offsets[j][d] * t);
            Keys.Insert(frame + i, k);
        }

        a.Ms = total / divisions;
    }

    // Two-link IK in an orthographic editing plane. Retain the hidden
    // coordinate and the initial bend direction, as in pba_pose.c bend().
    public static bool Bend(int[] upper, int[] lower, int horizontal, int vertical, double x, double y, bool flip, int[] first, int[] second)
    {
        double a = upper[horizontal], b = upper[vertical], c = lower[horizontal], d = lower[vertical];
        double r = Math.Sqrt(a * a + b * b), s = Math.Sqrt(c * c + d * d), dist = Math.Sqrt(x * x + y * y);
        if (r < 1 || s < 1)
            return false;
        double sign = a * d - b * c < 0 ? -1 : 1;
        if (flip)
            sign = -sign;
        double ux = dist < .0001 ? a / r : x / dist, uy = dist < .0001 ? b / r : y / dist;
        double reach = Math.Max(Math.Abs(r - s), Math.Min(r + s, dist));
        double along = reach < .0001 ? 0 : (reach * reach + r * r - s * s) / (2 * reach);
        double h = sign * Math.Sqrt(Math.Max(0, r * r - along * along));
        double ex = reach < .0001 ? a : ux * along + uy * h, ey = reach < .0001 ? b : uy * along - ux * h;
        int ax = (int)Math.Round(ex), ay = (int)Math.Round(ey);
        int bx = (int)Math.Round(ux * reach - ex), by = (int)Math.Round(uy * reach - ey);
        if (new[]
        {
            ax,
            ay,
            bx,
            by
        }.Any(v => Math.Abs(v) > 400))
            return false;
        first[horizontal] = ax;
        first[vertical] = ay;
        second[horizontal] = bx;
        second[vertical] = by;
        return true;
    }
}

partial class PoseEditor
{
    readonly CheckBox liveMirror = new CheckBox { Text = "Live L → R" };
    CheckBox solve = new CheckBox
    {
        Text = "2-bone IK"
    };
    CheckBox autoKey = new CheckBox
    {
        Text = "Auto key"
    };
    ToolTip tips = new ToolTip();
    Key dragStart;
    PointF pointerOffset;
    PointF pan;
    bool panning, rotating;
    CheckBox motionPath = new CheckBox
    {
        Text = "Motion path"
    };
    void DrawPath(Graphics g, Func<double[], PointF> project)
    {
        // Local offsets interpolate linearly in KRG1, so the world path is
        // also piecewise linear. Walk only the selected node's ancestors.
        var points = new PointF[rig.Keys.Count + 1];
        int ms = 0;
        for (int k = 0; k < rig.Keys.Count; k++)
        {
            if (NativeLegs && sprites.Parts.Leg(joint))
            {
                var nodes = rig.Sample(ms);
                sprites.Parts.ApplyLegs(nodes, legMotion, ms, rig.Period);
                points[k] = project(nodes[joint+1]);
                ms += rig.Keys[k].Ms;
                continue;
            }
            var pos = new double[3];
            for (int i = joint; i >= 0; i = rig.Nodes[i].Parent - 1)
                for (int d = 0; d < 3; d++)
                    pos[d] += rig.Keys[k].Offsets[i][d];
            points[k] = project(pos);
        }

        points[points.Length - 1] = points[0];
        using (var trail = new Pen(Color.Gold, 2))
            g.DrawLines(trail, points);
        for (int i = 0; i < points.Length - 1; i++)
            g.FillRectangle(i == frame ? Brushes.OrangeRed : Brushes.Gold, points[i].X - 3, points[i].Y - 3, 6, 6);
    }

    void MirrorMotion(bool fromLeft, bool halfCycle, bool current = false, bool selected = false)
    {
        Stop();
        int count = rig.MirrorMotion(fromLeft, halfCycle, current ? frame : -1, selected ? joint : -1);
        if (NativeLegs) pbaLegs.Checked = false;
        Change();
        RefreshFields();
        state.Text = "Mirrored " + count + (count == 1 ? " joint" : " joints") +
            (current ? " on key " + (frame + 1) : " across all keys") +
            (halfCycle ? " with a half-cycle offset" : "") + ". Ctrl+Z to undo.";
    }

    void MirrorTools()
    {
        var menu = new ContextMenuStrip();
        Action<string, Action> item = (label, action) => menu.Items.Add(label, null, (s, e) => Guard(action));
        item("Left to right · All keys", () => MirrorMotion(true, false));
        item("Right to left · All keys", () => MirrorMotion(false, false));
        menu.Items.Add(new ToolStripSeparator());
        item("Left to right · Half-cycle offset", () => MirrorMotion(true, true));
        item("Right to left · Half-cycle offset", () => MirrorMotion(false, true));
        menu.Items.Add(new ToolStripSeparator());
        item("Left to right · Current key", () => MirrorMotion(true, false, true));
        item("Right to left · Current key", () => MirrorMotion(false, false, true));
        menu.Items.Add(new ToolStripSeparator());
        item("Selected branch to opposite side · All keys", () => MirrorMotion(true, false, selected: true));
        item("Selected branch to opposite side · Half-cycle offset", () => MirrorMotion(true, true, selected: true));

        Button mirror = null;
        mirror = ActionButton("Mirror...", () => menu.Show(mirror, 0, mirror.Height));
        mirror.ContextMenuStrip = menu;
        mirror.Disposed += delegate { menu.Dispose(); };
        Put(mirror, 980, 515, 83);
        tips.SetToolTip(mirror, "Replace motion on existing paired joints. Choose a half-cycle offset for alternating steps.");
    }

    void BranchTools()
    {
        Put(motionPath, 116, 65, 114, 26);
        motionPath.CheckedChanged += delegate
        {
            view.Invalidate();
        };
        tips.SetToolTip(motionPath, "Trace the selected joint through all keys, including the loop back to key 1.");
        Put(solve, 873, 427, 84, 27);
        Put(autoKey, 959, 427, 75, 27);
        Put(liveMirror, 1036, 427, 94, 27);
        tips.SetToolTip(liveMirror, "Mirror left joint edits onto their right partners as you drag, rotate, use IK or type offsets. Existing keys stay unchanged until edited.");
        tips.SetToolTip(solve, "Drag a wrist or ankle to bend two linked segments. Hold Shift to reverse the bend.");
        tips.SetToolTip(autoKey, "Insert a key at the playhead when you drag a joint between keys.");
        tips.SetToolTip(view, "Drag joints in any view. Drag the background in Orbit to turn. Ctrl-drag rotates a branch about its parent. Right-drag to pan. Double-click to reset the view.");
        Put(Caption("Drag a joint to pose. Ctrl-drag to rotate."), 866, 452, 268, 22);
        var menu = new ContextMenuStrip();
        Action<string, Action> item = (label, action) => menu.Items.Add(label, null, (s, e) => Guard(action));
        item("Copy motion from animation...", CopyMotion);
        item("Duplicate branch", () => CloneBranch(false, false));
        item("Create mirrored branch", () => CloneBranch(true, false));
        item("Create mirrored branch with half-cycle offset", () => CloneBranch(true, true));
        menu.Items.Add(new ToolStripSeparator());
        item("Copy this branch pose to all keys", () =>
        {
            Stop();
            foreach (int i in rig.Branch(joint))
                foreach (var k in rig.Keys)
                    k.Offsets[i] = (int[])rig.Keys[frame].Offsets[i].Clone();
            Change();
            RefreshFields();
        });
        item("Remove whole branch...", () =>
        {
            Stop();
            var count = rig.Branch(joint).Length;
            if (!Yes("Remove " + count + " joint(s) starting at " + rig.Nodes[joint].Name + " from every key?"))
                return;
            rig.RemoveBranch(joint);
            joint = Math.Min(joint, rig.Nodes.Count - 1);
            copied = null;
            Change();
            RefreshList();
        });
        tree.ContextMenuStrip = menu;
        tree.MouseDown += (s, e) =>
        {
            if (e.Button == MouseButtons.Right)
            {
                int i = tree.IndexFromPoint(e.Location);
                if (i >= 0)
                    tree.SelectedIndex = i;
            }
        };
        Put(ActionButton("Branch...", () => menu.Show(tree, 0, tree.Height)), 126, 596, 103);
        tips.SetToolTip(parent, "Reattach while preserving positions in every key. Only earlier joints can be parents.");
        view.MouseDoubleClick += (s, e) =>
        {
            if (e.Button == MouseButtons.Left)
            {
                pan = PointF.Empty;
                zoom = rig.FitScale(view.ClientSize, 1.2f, sprites) / 1.2f;
                yaw = -.74;
                view.Invalidate();
            }
        };
        view.MouseCaptureChanged += delegate
        {
            if (!view.Capture)
                FinishDrag();
        };
    }

    void CloneBranch(bool mirror, bool opposite)
    {
        Stop();
        joint = rig.CopyBranch(joint, mirror, opposite);
        copied = null;
        Change();
        RefreshList();
        state.Text = mirror ? "Mirrored the branch across its parent. Adjust the new root to position the limb." : "The copy overlaps the original. Move its root to position the new limb.";
    }

    void FinishDrag()
    {
        draggingEdit = drag = panning = orbiting = false;
        dragStart = null;
    }

    void EditDrag(MouseEventArgs e, Keys modifiers)
    {
        var projected = screen;
        if (projected == null || projected.Length != rig.Nodes.Count + 1)
            return;
        if (dragStart == null)
        {
            int before = head - TimeAtKey(), after = rig.Keys[frame].Ms - before;
            if (autoKey.Checked && before > 0)
            {
                if (before < 20 || after < 20 || rig.Keys.Count >= 64)
                {
                    state.Text = "Auto key needs 20 ms on both sides and an available key. Double-click the timeline to snap to the current key.";
                    return;
                }

                InsertAtCursor();
            }

            dragStart = rig.Keys[frame].Copy();
            rotating = (modifiers & Keys.Control) != 0;
        }

        int mode = camera.SelectedIndex;
        int u = mode == 2 || mode == 4 ? 1 : 0, v = mode == 3 ? 1 : 2;
        int mid = rig.Nodes[joint].Parent - 1;
        bool ik = !rotating && solve.Checked && mid >= 0 && rig.Nodes[mid].Art != 0 && rig.Nodes[joint].Art != 0;
        int origin = ik ? rig.Nodes[mid].Parent : mid + 1;
        var p = projected[origin];
        double x = (e.X - pointerOffset.X - p.X) / scale, y = (p.Y - e.Y + pointerOffset.Y) / scale;
        if (mode == 4 || mode == 5) x = -x;
        // In orbit, solve in camera coordinates and preserve each link's depth.
        var initial = dragStart;
        var target = rig.Keys[frame];
        int[] affected = rotating ? rig.Branch(joint) : ik ? new[] { mid, joint } : new[] { joint };
        double c = Math.Cos(orbit), s = Math.Sin(orbit);
        if (mode == 0)
        {
            initial = dragStart.Copy();
            foreach (int i in affected)
            {
                var a = dragStart.Offsets[i];
                initial.Offsets[i][0] = (int)Math.Round(a[0] * c - a[1] * s);
                initial.Offsets[i][2] = (int)Math.Round(a[2] * tiltCos - (a[1] * c + a[0] * s) * tiltSin);
            }
            target = initial.Copy();
        }
        var dst = target.Offsets;
        if (rotating)
        {
            var a = initial.Offsets[joint];
            if ((a[u] == 0 && a[v] == 0) || x * x + y * y < 1)
            {
                state.Text = "Rotate in a view where the selected joint and its parent are separated.";
                return;
            }

            double turn = Math.Atan2(y, x) - Math.Atan2(a[v], a[u]);
            if (!rig.RotateBranch(initial, target, joint, u, v, turn))
            {
                state.Text = "Rotation would move a joint beyond the allowed range.";
                return;
            }
        }
        else if (ik)
        {
            if (!Rig.Bend(initial.Offsets[mid], initial.Offsets[joint], u, v, x, y, (modifiers & Keys.Shift) != 0, dst[mid], dst[joint]))
            {
                state.Text = "The chain is edge-on or outside the allowed range. Try a different view or turn off IK.";
                return;
            }
        }
        else
        {
            dst[joint][u] = (int)Math.Max(-400, Math.Min(400, Math.Round(x)));
            dst[joint][v] = (int)Math.Max(-400, Math.Min(400, Math.Round(y)));
        }

        if (mode == 0)
        {
            foreach (int i in affected)
            {
                var a = dragStart.Offsets[i];
                double dx = dst[i][0] - initial.Offsets[i][0], dy = dst[i][2] - initial.Offsets[i][2];
                dst[i][0] = a[0] + (int)Math.Round(dx * c - dy * s * tiltSin);
                dst[i][1] = a[1] + (int)Math.Round(-dx * s - dy * c * tiltSin);
                dst[i][2] = a[2] + (int)Math.Round(dy * tiltCos);
                if (dst[i].Any(value => Math.Abs(value) > 400)) return;
            }
            foreach (int i in affected)
                Array.Copy(dst[i], rig.Keys[frame].Offsets[i], 3);
        }
        if (liveMirror.Checked) rig.MirrorLeftEdit(frame, affected);
        Change();
        busy = true;
        for (int d = 0; d < 3; d++)
            xyz[d].Value = dst[joint][d];
        busy = false;
    }
}
