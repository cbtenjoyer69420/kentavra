using System;
using System.IO;
using System.Drawing;
using System.Linq;
using System.Diagnostics;
using System.Globalization;
using System.Threading.Tasks;
using System.Windows.Forms;

// The worker owns the game's image and global state for exactly one take.
// No preset data is used in the native path.
class NativeMotion
{
    public static readonly string[] Actions =
    {
        "Stand",
        "Walk",
        "Run",
        "Strafe left",
        "Strafe right",
        "Backpedal",
        "Crouch and stand",
        "Low crouch and stand",
        "Jump and land",
        "Squad crouch and stand"
    };
    public const int Count = 160;
    public readonly int[][] Frames;
    public int First, End;
    // Index 0 is the KRG root. The visible torso also ends at the pelvis.
    static readonly int[] JointMap =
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
    static readonly int[] Axes =
    {
        1,
        0,
        2
    };
    static string Run(Workspace ws, int[] request, bool crab = false)
    {
        string exe = Path.Combine(AppDomain.CurrentDomain.BaseDirectory, "tnfree.exe");
        Res.Check(File.Exists(exe), "Place the matching Kentavra tnfree.exe next to ModStudio.exe to sample game motion.");
        string command = request == null ? "--studio-lights" : crab ? "--studio-crab" : "--studio-pose";
        var info = new ProcessStartInfo(exe, command + " \"" + Path.Combine(ws.root, "__FF.EXE") + "\" --check")
        {
            WorkingDirectory = AppDomain.CurrentDomain.BaseDirectory,
            CreateNoWindow = true,
            UseShellExecute = false,
            RedirectStandardInput = true,
            RedirectStandardOutput = true,
            RedirectStandardError = true
        };
        using (var process = Process.Start(info))
        {
            var output = Task.Factory.StartNew(() => process.StandardOutput.ReadToEnd());
            var errors = Task.Factory.StartNew(() => process.StandardError.ReadToEnd());
            using (var input = process.StandardInput)
                if (request != null) input.WriteLine(String.Join(" ", request.Select(n => n.ToString(CultureInfo.InvariantCulture))));
            if (!process.WaitForExit(6000))
            {
                process.Kill();
                throw new TimeoutException("Kentavra took too long to sample this motion.");
            }

            string result = output.Result;
            string header = request == null ? "Kentavra-Lights-1" : crab ? "Kentavra-Crab-1" : "Kentavra-Pose-1";
            Res.Check(process.ExitCode == 0 && result.StartsWith(header, StringComparison.Ordinal), "Could not sample game motion. Check the game folder and use the matching tnfree.exe.\n" + errors.Result.Trim());
            return result;
        }
    }

    static string lightSource;
    static Color[] lights;
    public static Color[] Lights(Workspace ws)
    {
        if (ws.root != lightSource)
        {
            var rows = Run(ws, null).Split(new[] { '\r', '\n' }, StringSplitOptions.RemoveEmptyEntries);
            Res.Check(rows.Length == 4, "Missing game light colors.");
            var result = new Color[3];
            for (int i = 0; i < 3; ++i)
            {
                var rgb = rows[i + 1].Split(' ').Select(Byte.Parse).ToArray();
                result[i] = Color.FromArgb(rgb[0], rgb[1], rgb[2]);
            }
            lights = result;
            lightSource = ws.root;
        }
        return lights;
    }

    public NativeMotion(Workspace ws, Archive staged, int model, int action, int size = 11, int basis = -1, bool crab = false)
    {
        Res.Check(ws != null, "Connect the game to sample its motion.");
        if (basis < 0)
        {
            string file = SuitSpec.FileFor(ws);
            basis = File.Exists(file) ? SuitSpec.Read(File.ReadAllBytes(file)).Base : model == 9 ? 3 : model <= 2 ? model : 1;
        }

        var archive = staged != null && staged.Name == "RESTNOBJ" ? staged : new Archive(ws.Source("DATA/RESTNOBJ.RES"), null);
        byte[] skel = archive.FileData.Raw(model == 6 || model == 7 || model == 9 ? 885 : 884);
        var types = staged != null && staged.Name == "RESSIM" ? staged.Read(919) : ws.Data("SIM").Items(919);
        var args = new int[11];
        args[0] = model;
        args[1] = model >= 6 && model <= 8 ? 11 : size;
        args[2] = action;
        args[3] = Res.I(types[14 + basis], 0x22);
        for (int j = 0; j < 6; j++)
        {
            byte[] header = archive.Read(800 + model * 7 + Res.I(skel, 24 + j * 16))[0];
            if (j == 0)
                args[4] = Res.I(header, 4);
            args[5 + j] = Res.I(header, 8);
        }

        var lines = Run(ws, args, crab).Split(new[] { '\r', '\n' }, StringSplitOptions.RemoveEmptyEntries);
        Res.Check(lines.Length == Count + 1, "Incomplete game motion.");
        Frames = lines.Skip(1).Select(line => line.Split(' ').Select(v => Int32.Parse(v, CultureInfo.InvariantCulture)).ToArray()).ToArray();
        Res.Check(Frames.All(row => row.Length == (crab ? 86 : 50) && Span(row) > 0 && row[0] >= 1 && row[0] <= 8), "Invalid game pose.");
        First = 0;
        End = action == 0 ? 1 : action == 8 ? 64 : 55;
        if (action >= 1 && action <= 5)
        {
            // The running leg starts a swing and a support step each cycle.
            int steps = action == 2 ? 2 : 1;
            var changes = Enumerable.Range(1, Count - 1).Where(i => Frames[i][1] != Frames[i - 1][1]).ToArray();
            Res.Check(changes.Length > steps, "The game didn't complete a stride.");
            First = changes[0];
            End = changes[steps];
        }
    }

    public bool Phase(int state)
    {
        int start = Array.FindIndex(Frames, row => row[0] == state);
        if (start < 0)
            return false;
        First = start;
        End = start + 1;
        while (End < Count && Frames[End][0] == state)
            End++;
        return true;
    }

    static int Span(int[] row)
    {
        return row[36] - row[33];
    }

    public int Duration { get { return (End - First) * 20; } }
    public double Floor { get { return -100.0 * Frames[First][28] / Span(Frames[First]); } }

    public static NativeMotion CrabState(Workspace ws, Archive staged, int model, int state, int basis = -1)
    {
        int action = new[] { 0, 0, 1, 2, 6, 7, 8, 8, 8 }[state];
        var take = new NativeMotion(ws, staged, model, action, 11, basis, true);
        if (state >= 4) Res.Check(take.Phase(state), "Missing game state.");
        return take;
    }

    // The game supplies the full solved chains, in pelvis-relative coordinates.
    // Scrubbing an existing KRG maps one native stride to its editable timeline.
    public double[][] CrabJoints(int ms, int period)
    {
        double frame = (double)(ms % period) * (End - First) / period;
        int k = First + (int)frame;
        double t = frame - (int)frame;
        int[] a = Frames[k], b = Frames[k+1 == End ? First : k+1];
        var result = new double[12][];
        for (int j = 0; j < 12; j++)
        {
            result[j] = new double[3];
            for (int d = 0; d < 3; d++)
            {
                int p = 50 + 3*j + d;
                result[j][d] = 100*((1-t)*a[p]/Span(a) + t*b[p]/Span(b));
            }
        }
        return result;
    }

    // Keep the camera fixed vertically, following only horizontal travel.
    // Do not apply this displacement to KRG: its root is the live pelvis.
    public double[][][] Preview()
    {
        var poses = Frames.Skip(First).Take(End - First).Select(row =>
            JointMap.Select(index => Axes.Select(axis =>
            {
                int origin = axis == 2 ? 0 : row[26 + axis];
                return (row[2 + index * 3 + axis] - origin) * 100.0 / Span(row);
            }).ToArray()).ToArray()).ToArray();
        var points = poses.SelectMany(p => p).ToArray();
        double center = (points.Max(p => p[2]) + points.Min(p => p[2])) / 2;
        foreach (var point in points)
            point[2] -= center;
        return poses;
    }

    public Rig Capture(int stride = 1)
    {
        Res.Check(First >= 0 && First < End && End <= Count && stride >= 1, "Choose a valid frame range.");
        Res.Check(End - First <= 64 * stride, "A rig holds 64 keys. Shorten the range or increase the key interval.");
        var rig = Rig.Standard();
        rig.Keys.Clear();
        for (int i = First; i < End; i += stride)
        {
            int[] row = Frames[i];
            var key = new Key
            {
                Ms = 20 * Math.Min(stride, End - i)
            };
            for (int j = 0; j < rig.Nodes.Count; j++)
            {
                int a = 2 + JointMap[rig.Nodes[j].Parent] * 3, b = 2 + JointMap[j + 1] * 3;
                int[] offset = Axes.Select(axis => (int)Math.Round((row[b + axis] - row[a + axis]) * 100.0 / Span(row))).ToArray();
                Res.Check(offset.All(n => Math.Abs(n) <= 400), "This pose exceeds the KRG joint range.");
                key.Offsets.Add(offset);
            }

            rig.Keys.Add(key);
        }

        return rig;
    }
}

class GameMotionDialog : ToolPanel
{
    readonly Workspace ws;
    readonly Archive staged;
    readonly int model;
    ComboBox action, interval, phase;
    NumericUpDown size, first, last;
    RigPreview preview;
    Label status;
    Button capture, play;
    CheckBox original;
    TrackBar scrub;
    Label position;
    NativeMotion take;
    public NativeMotion LegMotion { get { return Crab ? take : null; } }
    bool Crab { get { return preview.Art != null && preview.Art.Parts != null && preview.Art.Parts.Walker; } }
    bool updating;
    public Rig Result
    {
        get
        {
            return preview.Clip;
        }
    }

    public string Title
    {
        get
        {
            return "Game - " + action.Text + " (" + SuitSpec.Models[model] + ")";
        }
    }

    public GameMotionDialog(Workspace workspace, Archive archive, int selected, SuitSprites art) : base("Game motion - " + SuitSpec.Models[selected], 796, 539)
    {
        ws = workspace;
        staged = archive;
        model = selected;
        LabelAt("Movement", 10, 10, 130);
        action = Choice(NativeMotion.Actions, 144, 15, 216);
        action.SelectedIndex = 1;
        LabelAt("Body size", 10, 51, 125);
        size = Number(144, 56, 6, 17, 11);
        size.Enabled = model < 6 || model > 8;
        Put(ActionButton("Sample", LoadTake), 253, 51, 107);
        LabelAt("Kentavra runs the player on flat ground with normal gravity. Each frame lasts 20 ms.", 10, 93, 350, 57);
        LabelAt("Section", 10, 162, 124);
        phase = Choice(new[] { "Full motion" }, 144, 167, 216);
        LabelAt("First frame", 10, 204, 124);
        first = Number(144, 209, 1, NativeMotion.Count, 1);
        LabelAt("Last frame", 10, 246, 124);
        last = Number(144, 251, 1, NativeMotion.Count, 1);
        LabelAt("Key interval", 10, 288, 124);
        interval = Choice(new[] { "20 ms", "40 ms", "60 ms", "80 ms", "100 ms" }, 144, 293, 216);
        status = LabelAt("", 10, 330, 358, 86);
        preview = Put(new RigPreview { Art = art, BackColor = CanvasColor }, 378, 15, 402, 352);
        original = Put(new CheckBox { Text = "Show original game frames", Checked = true }, 16, 418, 345, 27);
        original.CheckedChanged += delegate
        {
            ShowSource();
        };
        LabelAt("Editable keys follow the pelvis. The game controls travel and jump height.", 10, 444, 355, 44);
        scrub = Put(new TrackBar { TickStyle = TickStyle.None, AutoSize = false }, 372, 377, 412, 30);
        position = LabelAt("", 372, 409, 411);
        LabelAt("Drag to rotate. Scroll to zoom.", 372, 444, 411);
        preview.PositionChanged = ms =>
        {
            int index = take.First + ms / 20;
            scrub.Value = index;
            position.Text = "Frame " + (index + 1) + "     " + ClipLibrary.Titles[take.Frames[index][0] - 1] + "     " + ms + " ms";
        };
        scrub.Scroll += delegate
        {
            if (play.Text == "Pause")
                preview.Toggle(play);
            preview.Seek((scrub.Value - take.First) * 20);
        };
        play = Put(ActionButton("Pause", () => preview.Toggle(play)), 16, 491, 108);
        CancelButton = Put(ActionButton("Cancel", Close), 451, 491, 123);
        capture = Put(ActionButton("Use editable keys", () => DialogResult = DialogResult.OK), 583, 491, 197);
        action.SelectedIndexChanged += delegate
        {
            LoadTake();
        };
        size.ValueChanged += delegate
        {
            LoadTake();
        };
        first.ValueChanged += delegate
        {
            UpdatePreview();
        };
        last.ValueChanged += delegate
        {
            UpdatePreview();
        };
        interval.SelectedIndexChanged += delegate
        {
            UpdatePreview();
        };
        phase.SelectedIndexChanged += delegate
        {
            if (updating)
                return;
            if (phase.SelectedIndex == 0)
                SetRange(fullFirst, fullEnd);
            else if (take.Phase(Array.IndexOf(ClipLibrary.Titles, phase.Text) + 1))
                SetRange(take.First, take.End);
        };
        LoadTake();
    }

    int fullFirst, fullEnd;
    void SetRange(int start, int end)
    {
        updating = true;
        first.Value = start + 1;
        last.Value = end;
        updating = false;
        UpdatePreview();
    }

    void LoadTake()
    {
        updating = true;
        take = null;
        phase.Items.Clear();
        phase.Items.Add("Full motion");
        phase.SelectedIndex = 0;
        phase.Enabled = false;
        capture.Enabled = scrub.Enabled = play.Enabled = false;
        position.Text = "";
        preview.SetClip(null);
        try
        {
            take = new NativeMotion(ws, staged, model, action.SelectedIndex, (int)size.Value, -1, Crab);
            fullFirst = take.First;
            fullEnd = take.End;
            if (action.SelectedIndex >= 6)
            {
                foreach (int state in take.Frames.Take(fullEnd).Select(row => row[0]).Distinct().Where(s => s > 1))
                    phase.Items.Add(ClipLibrary.Titles[state - 1]);
                phase.Enabled = true;
            }

            interval.SelectedIndex = 0;
            SetRange(fullFirst, fullEnd);
        }
        catch (Exception ex)
        {
            status.Text = ex.Message;
        }
        finally
        {
            updating = false;
        }
    }

    void ShowSource()
    {
        if (Crab)
        {
            preview.LegMotion = original.Checked ? take : null;
            preview.Invalidate();
            return;
        }
        if (preview.Clip != null)
            preview.ShowFrames(original.Checked ? take.Preview() : null);
    }

    void UpdatePreview()
    {
        if (updating || take == null)
            return;
        capture.Enabled = scrub.Enabled = play.Enabled = false;
        position.Text = "";
        preview.SetClip(null);
        try
        {
            take.First = (int)first.Value - 1;
            take.End = (int)last.Value;
            Rig clip = Crab ? preview.Art.Parts.CaptureLegs(take, interval.SelectedIndex + 1)
                            : take.Capture(interval.SelectedIndex + 1);
            scrub.Minimum = 0;
            scrub.Maximum = take.End - 1;
            scrub.Minimum = take.First;
            preview.SetClip(clip);
            ShowSource();
            var states = take.Frames.Skip(take.First).Take(take.End - take.First).Select(row => ClipLibrary.Titles[row[0] - 1]).Distinct();
            status.Text = String.Join(" / ", states) + "\n" + clip.Keys.Count + " keys, " + clip.Period + " ms\nThe editor opens a new, unsaved clip.";
            capture.Enabled = scrub.Enabled = play.Enabled = true;
        }
        catch (Exception ex)
        {
            status.Text = ex.Message;
        }
    }
}

partial class PoseEditor
{
    Archive motionArchive;
    void OpenNative()
    {
        Res.Check(ws != null, "Connect the game to sample its motion.");
        bool resume = timer.Enabled;
        Stop();
        using (var dialog = new GameMotionDialog(ws, motionArchive, suit.SelectedIndex, showArt.Checked ? sprites : null))
        {
            if (dialog.ShowDialog(this) != DialogResult.OK || !Discard())
            {
                if (resume)
                    Toggle();
                return;
            }

            rig = dialog.Result;
            preset = dialog.Title;
            file = null;
            saved = null;
            ResetRig(dialog.LegMotion);
            dirty = true;
            UpdateStatus();
        }
    }
}
