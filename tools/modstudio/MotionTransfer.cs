using System;
using System.Linq;
using System.IO;
using System.Collections.Generic;
using System.Windows.Forms;

partial class Rig
{
    public static readonly string[] Examples =
    {
        "Walk",
        "Run",
        "Idle",
        "Crouch",
        "Low crouch",
        "Rising",
        "Falling",
        "Hard landing",
        "Wave",
        "Hold and recoil",
        "Hit reaction",
        "Standing pose",
        "Walker"
    };
    // Pair branches by child order, independently of names, art or node numbers.
    // Siblings may be interleaved in the file after duplicating or reparenting.
    void Pair(Rig src, int from, int to, Dictionary<int, int> pairs)
    {
        pairs.Add(to, from);
        var a = src.Children(from);
        var b = Children(to);
        Res.Check(a.Length == b.Length, "These branches have different children. Pick matching branches or copy one joint.");
        for (int i = 0; i < a.Length; i++)
            Pair(src, a[i], b[i], pairs);
    }

    int[] Children(int index)
    {
        return Enumerable.Range(0, Nodes.Count).Where(i => Nodes[i].Parent == index + 1).ToArray();
    }

    // Store the result as ordinary timed local offsets for port_pba_layers.
    // Work on a copy so a rejected transfer never mutates either timeline.
    public Rig Transfer(Rig src, int from, int to, bool branch, bool relative, bool mirror, int timing, int startKey)
    {
        var pairs = new Dictionary<int, int>();
        if (branch)
            Pair(src, from, to, pairs);
        else
            pairs.Add(to, from);
        var result = Copy();
        result.Keys.Clear();
        int start = src.Keys.Take(startKey).Sum(k => k.Ms);
        int length = timing == 1 ? src.Period : Period;
        var boundaries = new SortedSet<int>
        {
            0,
            length
        };
        int t = 0;
        if (timing != 1)
            foreach (var key in Keys)
                boundaries.Add(t += key.Ms);
        if (timing != 0)
        {
            t = 0;
            for (int i = 0; i < src.Keys.Count; i++)
            {
                t += src.Keys[(startKey + i) % src.Keys.Count].Ms;
                int mapped = (int)Math.Round((double)t * length / src.Period);
                if (timing == 2)
                {
                    int previous = (int)Math.Round((double)(t - src.Keys[(startKey + i) % src.Keys.Count].Ms) * length / src.Period);
                    Res.Check(mapped - previous >= 20, "Source keys would be too close together. Choose Use source keys.");
                }

                boundaries.Add(mapped);
            }
        }

        var times = boundaries.ToArray();
        Res.Check(times.Length <= 65, "Combining both timelines exceeds 64 keys. Choose one timeline instead.");
        for (int i = 0; i < times.Length - 1; i++)
        {
            int duration = times[i + 1] - times[i];
            Res.Check(duration >= 20, "Combined keys are less than 20 ms apart. Choose one timeline instead.");
            var target = At((int)Math.Round((double)times[i] * Period / length));
            target.Ms = duration;
            var sample = src.At(start + (int)Math.Round((double)times[i] * src.Period / length));
            foreach (var pair in pairs)
                for (int d = 0; d < 3; d++)
                {
                    int sign = mirror && d == 0 ? -1 : 1;
                    int v = sample.Offsets[pair.Value][d] * sign;
                    if (relative)
                        v += Keys[0].Offsets[pair.Key][d] - src.Keys[0].Offsets[pair.Value][d] * sign;
                    Res.Check(v >= -400 && v <= 400, "The new motion would put " + Nodes[pair.Key].Name + " outside the allowed range.");
                    target.Offsets[pair.Key][d] = v;
                }

            result.Keys.Add(target);
        }

        return result;
    }
}

class MotionTransfer : ToolPanel
{
    readonly Rig target;
    Rig source;
    public Rig Result { get; private set; }

    ComboBox sources, from, to, mode, timing, phase;
    CheckBox relative, mirror;
    Label info;
    Button apply;
    RigPreview view;
    List<Func<Rig>> readers = new List<Func<Rig>>();
    bool loading;
    public MotionTransfer(Workspace ws, Rig current, int selected, SuitSprites sprites, int model = 1, Archive staged = null) : base("Copy motion to this animation", 888, 477)
    {
        target = current;
        LabelAt("Source animation", 10, 5, 300);
        sources = Choice(new[] { "Current timeline" }, 16, 39, 316);
        readers.Add(() => target);
        foreach (var title in Rig.Examples)
        {
            string preset = title;
            AddSource("Example - " + preset, () => Rig.Preset(preset));
        }

        if (ws != null)
        {
            for (int i = 0; i < NativeMotion.Actions.Length; i++)
            {
                int action = i;
                AddSource("Game - " + NativeMotion.Actions[i], () => new NativeMotion(ws, staged, model, action).Capture());
            }
            string folder = Path.Combine(ws.mod, "PBA", "Clips");
            if (Directory.Exists(folder))
                foreach (var path in Directory.GetFiles(folder, "*.krg").OrderBy(f => f))
                    AddFile("Clip - ", path);
            for (int i = 0; i < ClipLibrary.Slots.Length; i++)
            {
                string file = ClipLibrary.Binding(ws, i);
                if (File.Exists(file))
                    AddFile("In game - ", file);
            }

            for (int kind = 0; kind < ClipLibrary.Groups.Length; kind++)
                for (int n = 1; n <= ClipLibrary.ExtraLimit; n++)
                {
                    string extra = ClipLibrary.Extra(ws, kind, n);
                    if (File.Exists(extra))
                        AddFile("Extra - ", extra);
                }
        }

        Put(ActionButton("Browse...", () =>
        {
            var path = OpenPath("Kentavra animation|*.krg", ws == null ? "" : ws.mod);
            if (path == null)
                return;
            AddFile("File - ", path);
            sources.SelectedIndex = readers.Count - 1;
        }), 340, 34, 100);
        LabelAt("From joint", 10, 74, 118);
        from = Choice(new[] { "None" }, 137, 80, 303);
        LabelAt("To joint", 10, 111, 118);
        to = Choice(Names(current), 137, 117, 303);
        to.SelectedIndex = selected;
        LabelAt("Include", 10, 148, 118);
        mode = Choice(new[] { "Joint and children", "Only this joint" }, 137, 154, 303);
        LabelAt("Timing", 10, 185, 118);
        timing = Choice(new[] { "Use current keys", "Use source keys", "Combine both at current length" }, 137, 191, 303);
        timing.SelectedIndex = current.Keys.Count == 1 ? 1 : 2;
        LabelAt("Start at", 10, 222, 118);
        phase = Choice(new[] { "Key 1" }, 137, 228, 303);
        relative = Put(new CheckBox { Text = "Copy movement relative to each joint's first pose", Checked = true }, 16, 264, 424, 27);
        mirror = Put(new CheckBox { Text = "Mirror left and right (X)" }, 16, 294, 420, 27);
        info = LabelAt("", 10, 330, 430, 79);
        apply = Put(ActionButton("Apply motion", () => DialogResult = DialogResult.OK), 281, 422, 159);
        CancelButton = Put(ActionButton("Cancel", Close), 155, 422, 115);
        view = Put(new RigPreview { BackColor = CanvasColor, Art = sprites }, 458, 16, 414, 397);
        LabelAt("Preview the result. Drag to turn and scroll to zoom.", 453, 420, 422);
        sources.SelectedIndexChanged += delegate
        {
            LoadSource();
        };
        foreach (var field in new[]
        {
            from,
            to,
            mode,
            timing,
            phase
        }

        )
            field.SelectedIndexChanged += delegate
            {
                Preview();
            };
        relative.CheckedChanged += delegate
        {
            Preview();
        };
        mirror.CheckedChanged += delegate
        {
            Preview();
        };
        LoadSource();
    }

    static string[] Names(Rig r)
    {
        return r.Nodes.Select((n, i) => (i + 1).ToString("00") + "    " + n.Name).ToArray();
    }

    void AddSource(string title, Func<Rig> read)
    {
        readers.Add(read);
        sources.Items.Add(title);
    }

    void AddFile(string label, string path)
    {
        AddSource(label + Path.GetFileNameWithoutExtension(path), () => Rig.Decode(File.ReadAllBytes(path)));
    }

    void LoadSource()
    {
        loading = true;
        Result = source = null;
        view.SetClip(null);
        apply.Enabled = false;
        from.Items.Clear();
        phase.Items.Clear();
        try
        {
            source = readers[sources.SelectedIndex]();
            from.Items.AddRange(Names(source));
            int match = source.Nodes.FindIndex(n => n.Name == target.Nodes[to.SelectedIndex].Name);
            from.SelectedIndex = Math.Max(0, match);
            for (int i = 0; i < source.Keys.Count; i++)
                phase.Items.Add("Key " + (i + 1) + " of " + source.Keys.Count);
            phase.SelectedIndex = 0;
        }
        catch (Exception ex)
        {
            info.Text = ex.Message;
        }
        finally
        {
            loading = false;
        }

        Preview();
    }

    void Preview()
    {
        if (loading || source == null)
            return;
        Result = null;
        try
        {
            Result = target.Transfer(source, from.SelectedIndex, to.SelectedIndex, mode.SelectedIndex == 0, relative.Checked, mirror.Checked, timing.SelectedIndex, phase.SelectedIndex);
            int count = mode.SelectedIndex == 0 ? target.Branch(to.SelectedIndex).Length : 1;
            info.Text = count + " joint(s)   /   " + Result.Keys.Count + " keys   /   " + Result.Period + " ms\nChildren match in list order. Existing art and attachments stay in place.";
            if (Result.Keys.Count == 1 && source.Keys.Count > 1)
                info.Text = "One key leaves the pose still. Choose Use source keys to copy the animation.";
        }
        catch (InvalidDataException ex)
        {
            info.Text = ex.Message;
        }

        apply.Enabled = Result != null;
        view.SetClip(Result, to.SelectedIndex);
    }
}

partial class PoseEditor
{
    void CopyMotion()
    {
        Stop();
        using (var panel = new MotionTransfer(ws, rig, joint, showArt.Checked ? sprites : null, suit.SelectedIndex, motionArchive))
        {
            if (panel.ShowDialog(this) != DialogResult.OK)
                return;
            rig = panel.Result;
            frame = 0;
            Change();
            RefreshList();
            if (rig.Keys.Count > 1)
                Toggle();
        }
    }
}
