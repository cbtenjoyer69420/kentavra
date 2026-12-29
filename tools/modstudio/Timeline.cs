using System;
using System.Drawing;
using System.IO;
using System.Linq;
using System.Collections.Generic;
using System.Windows.Forms;

partial class PoseEditor
{
    View strip = new View();
    int head;
    double rate = 1;
    Rig snapshot;
    Key copied;
    List<Rig> undo = new List<Rig>(), redo = new List<Rig>();
    bool draggingEdit, once;
    int divider = -1, originX, originalMs, pairMs;
    void PlayOnce()
    {
        Stop();
        Seek(0);
        Toggle();
        once = timer.Enabled;
    }

    int DividerAt(int x)
    {
        int t = 0;
        for (int i = 0; i < rig.Keys.Count - 1; i++)
        {
            t += rig.Keys[i].Ms;
            if (Math.Abs((long)t * strip.Width / rig.Period - x) <= 3)
                return i;
        }

        return -1;
    }

    void BeginTiming(int index, int x)
    {
        Stop();
        divider = index;
        originX = x;
        originalMs = rig.Keys[index].Ms;
        pairMs = originalMs + rig.Keys[index + 1].Ms;
        Seek(rig.Keys.Take(index + 1).Sum(k => k.Ms));
    }

    void AdjustTiming(int x)
    {
        int delta = (int)Math.Round((double)(x - originX) * rig.Period / strip.Width);
        int ms = Math.Max(Math.Max(20, pairMs - 10000), Math.Min(Math.Min(10000, pairMs - 20), originalMs + delta));
        if (ms == rig.Keys[divider].Ms)
            return;
        rig.Keys[divider].Ms = ms;
        rig.Keys[divider + 1].Ms = pairMs - ms;
        Change();
        RefreshFields();
    }

    void EndTiming()
    {
        if (divider < 0)
            return;
        divider = -1;
        draggingEdit = false;
        strip.Cursor = Cursors.Hand;
    }

    void Timeline()
    {
        var clips = Choice();
        if (ws != null) clips.Items.Add("Game - Walk");
        clips.Items.AddRange(Rig.Examples.Select(s => "Example - " + s).ToArray());
        clips.DropDownWidth = 230;
        clips.Items.Add("Current mod");
        clips.SelectedIndex = 0;
        Put(clips, 873, 480, 155);
        Put(ActionButton("Load", () =>
        {
            bool fromMod = clips.Text == "Current mod";
            string path = fromMod && ws != null ? Path.Combine(ws.mod, "PBA", "pose.krg") : null;
            Res.Check(!fromMod || File.Exists(path), "The connected mod has no PBA\\pose.krg.");
            byte[] data = path == null ? null : File.ReadAllBytes(path);
            NativeMotion take = null;
            Rig next;
            if (fromMod) next = Rig.Decode(data);
            else if (clips.Text == "Game - Walk")
            {
                if (sprites != null && sprites.Parts != null && sprites.Parts.Walker)
                {
                    take = NativeMotion.CrabState(ws, motionArchive, suit.SelectedIndex, 2);
                    next = sprites.Parts.CaptureLegs(take, 1);
                }
                else next = new NativeMotion(ws, motionArchive, suit.SelectedIndex, 1).Capture();
            }
            else next = Rig.Preset(clips.Text.Substring("Example - ".Length));
            if (!Discard())
                return;
            rig = next;
            preset = clips.Text;
            file = path;
            saved = data;
            ResetRig(take);
        }), 1035, 477, 92);
        var speed = Choice();
        speed.Items.AddRange(new[] { "0.25x", "0.5x", "1x", "2x" });
        speed.SelectedIndex = 2;
        speed.SelectedIndexChanged += delegate
        {
            rate = new[]
            {
                .25,
                .5,
                1,
                2
            }[speed.SelectedIndex];
            start = head;
            clock.Restart();
        };
        Put(ActionButton("Copy motion...", CopyMotion), 873, 515, 144);
        tips.SetToolTip(speed, "Preview speed");
        Put(speed, 1029, 520, 98);
        Put(strip, 242, 642, 613, 32);
        strip.Paint += (s, e) =>
        {
            var g = e.Graphics;
            int t = 0;
            for (int i = 0; i < rig.Keys.Count; i++)
            {
                int x = (int)((long)t * strip.Width / rig.Period);
                t += rig.Keys[i].Ms;
                int w = (int)((long)t * strip.Width / rig.Period) - x;
                g.FillRectangle(i == frame ? SystemBrushes.Highlight : SystemBrushes.Window, x, 0, Math.Max(1, w - 1), 31);
                if (w > 18)
                    TextRenderer.DrawText(g, (i + 1).ToString(), Font, new Rectangle(x, 0, w, 31), i == frame ? SystemColors.HighlightText : SystemColors.WindowText, TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter);
            }

            using (var pen = new Pen(Color.DarkOrange, 3))
                g.DrawLine(pen, (int)((long)head * strip.Width / rig.Period), 0, (int)((long)head * strip.Width / rig.Period), 32);
        };
        strip.Cursor = Cursors.Hand;
        tips.SetToolTip(strip, "Drag to scrub. Drag a key boundary to change timing. Right-click for more commands.");
        MouseEventHandler scrub = (s, e) =>
        {
            if (e.Button == MouseButtons.Left)
            {
                Stop();
                Seek((int)((long)Math.Max(0, Math.Min(strip.Width - 1, e.X)) * rig.Period / strip.Width));
            }
        };
        strip.MouseDown += (s, e) =>
        {
            int index = DividerAt(e.X);
            if (e.Button == MouseButtons.Left && index >= 0)
                BeginTiming(index, e.X);
            else
                scrub(s, e);
        };
        strip.MouseMove += (s, e) =>
        {
            if (divider >= 0)
            {
                if (e.Button == MouseButtons.Left)
                    AdjustTiming(e.X);
                return;
            }

            strip.Cursor = DividerAt(e.X) >= 0 ? Cursors.SizeWE : Cursors.Hand;
            scrub(s, e);
        };
        strip.MouseUp += delegate
        {
            EndTiming();
        };
        strip.MouseCaptureChanged += delegate
        {
            if (!strip.Capture)
                EndTiming();
        };
        strip.DoubleClick += delegate
        {
            Stop();
            Seek(TimeAtKey());
        };
        Put(ActionButton("Undo", () => History(undo, redo)), 16, 642, 103);
        Put(ActionButton("Redo", () => History(redo, undo)), 126, 642, 103);
        Put(ActionButton("Previous", () => StepKey(-1)), 873, 642, 80);
        Put(ActionButton("Next", () => StepKey(1)), 958, 642, 65);
        var edit = new ContextMenuStrip();
        edit.Items.Add("Play once from start    Shift+Space", null, (s, e) => PlayOnce());
        tips.SetToolTip(play, "Space plays or pauses. Shift+Space plays once from the first key.");
        edit.Items.Add("Copy key", null, (s, e) =>
        {
            Stop();
            copied = rig.Keys[frame].Copy();
        });
        edit.Items.Add("Paste key", null, (s, e) => Guard(() =>
        {
            Stop();
            Res.Check(copied != null && copied.Offsets.Count == rig.Nodes.Count, "Copy a key with the same number of joints first.");
            rig.Keys[frame] = copied.Copy();
            Change();
            RefreshFields();
        }));
        edit.Items.Add("Move earlier", null, (s, e) => MoveKey(-1));
        edit.Items.Add("Move later", null, (s, e) => MoveKey(1));
        edit.Items.Add("Insert at playhead", null, (s, e) => Guard(InsertAtCursor));
        edit.Items.Add("Ease to next key (4 steps)", null, (s, e) => Guard(() =>
        {
            Stop();
            rig.Ease(frame, 4);
            Change();
            RefreshList();
        }));
        edit.Items.Add("Reverse animation", null, (s, e) =>
        {
            Stop();
            rig.Keys.Reverse();
            // Durations belong to outgoing transitions. Reverse them too.
            int ms = rig.Keys[0].Ms;
            for (int i = 0; i < rig.Keys.Count - 1; i++)
                rig.Keys[i].Ms = rig.Keys[i + 1].Ms;
            rig.Keys[rig.Keys.Count - 1].Ms = ms;
            frame = rig.Keys.Count - 1 - frame;
            Change();
            RefreshList();
        });
        edit.Items.Add("Set all durations from this key", null, (s, e) =>
        {
            Stop();
            foreach (var k in rig.Keys)
                k.Ms = rig.Keys[frame].Ms;
            Change();
            RefreshList();
        });
        strip.ContextMenuStrip = edit;
        Put(ActionButton("Edit key...", () => edit.Show(strip, strip.Width, 0)), 1028, 642, 99);
    }

    void StepKey(int step)
    {
        Stop();
        frame = (frame + step + rig.Keys.Count) % rig.Keys.Count;
        Seek(TimeAtKey());
        RefreshFields();
        key.SelectedIndex = frame;
    }

    void MoveKey(int step)
    {
        Stop();
        int to = frame + step;
        if (to < 0 || to >= rig.Keys.Count)
            return;
        var k = rig.Keys[frame];
        rig.Keys.RemoveAt(frame);
        rig.Keys.Insert(to, k);
        frame = to;
        Change();
        RefreshList();
    }

    void Seek(int time)
    {
        head = time;
        int k = 0;
        while (time >= rig.Keys[k].Ms)
            time -= rig.Keys[k++].Ms;
        if (k != frame)
        {
            frame = k;
            busy = true;
            key.SelectedIndex = k;
            for (int i = 0; i < 3; i++)
                xyz[i].Value = rig.Keys[k].Offsets[joint][i];
            duration.Value = rig.Keys[k].Ms;
            busy = false;
        }

        strip.Invalidate();
        view.Invalidate();
    }

    void Record()
    {
        Stop();
        if (!draggingEdit)
            undo.Add(snapshot);
        if (undo.Count > 64)
            undo.RemoveAt(0);
        draggingEdit = drag || divider >= 0;
        redo.Clear();
        snapshot = rig.Copy();
        head = TimeAtKey();
        strip.Invalidate();
    }

    void History(List<Rig> from, List<Rig> to)
    {
        if (from.Count == 0)
            return;
        Stop();
        to.Add(snapshot);
        snapshot = from[from.Count - 1];
        from.RemoveAt(from.Count - 1);
        rig = snapshot.Copy();
        frame = Math.Min(frame, rig.Keys.Count - 1);
        joint = Math.Min(joint, rig.Nodes.Count - 1);
        dirty = true;
        head = TimeAtKey();
        strip.Invalidate();
        RefreshList();
    }

    protected override bool ProcessCmdKey(ref Message msg, Keys k)
    {
        if (divider >= 0)
            return true;
        if (k == (Keys.Shift | Keys.Space) && !name.Focused)
            PlayOnce();
        else if (k == (Keys.Control | Keys.M))
            Guard(CopyMotion);
        else if (k == (Keys.Control | Keys.N))
            Guard(NewAnimation);
        else if (k == (Keys.Control | Keys.L))
            Guard(OpenLibrary);
        else if (k == Keys.Insert)
            Guard(InsertAtCursor);
        else if (k == (Keys.Control | Keys.S))
            Guard(() => Save(false));
        else if (k == (Keys.Control | Keys.Shift | Keys.S))
            Guard(() => Save(true));
        else if (k == (Keys.Control | Keys.O))
            Guard(OpenRig);
        else if (k == (Keys.Control | Keys.Z))
            History(undo, redo);
        else if (k == (Keys.Control | Keys.Y))
            History(redo, undo);
        else if (k == Keys.PageDown)
            StepKey(1);
        else if (k == Keys.PageUp)
            StepKey(-1);
        else if (k == Keys.Space && !name.Focused)
            Toggle();
        else
            return base.ProcessCmdKey(ref msg, k);
        return true;
    }
}
