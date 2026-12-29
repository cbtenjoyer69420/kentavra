using System;
using System.Drawing;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using System.Windows.Forms;

// A state can have a primary and eight alternates. Named clips remain independent
// editable copies so subsequent edits do not silently alter live bindings.
class ClipLibrary : ToolPanel
{
    public static readonly string[] Slots =
    {
        "idle",
        "walk",
        "run",
        "crouch",
        "low",
        "rise",
        "fall",
        "land"
    };
    public static readonly string[] Titles =
    {
        "Idle",
        "Walk",
        "Run",
        "Crouch",
        "Low crouch",
        "Rising",
        "Falling",
        "Hard landing"
    };
    public static string Binding(Workspace w, int id)
    {
        return Path.Combine(w.mod, "PBA", "Animations", Slots[id] + ".krg");
    }

    public static string Named(Workspace w, string name)
    {
        Res.Check(Regex.IsMatch(name, @"^[\p{L}\p{N}_-][\p{L}\p{N} _-]{0,62}\z") && !Regex.IsMatch(name, @"^(con|prn|aux|nul|com[1-9]|lpt[1-9])$", RegexOptions.IgnoreCase), "Use a clip name with 1 to 63 letters, digits, spaces, hyphens or underscores.");
        return Path.Combine(w.mod, "PBA", "Clips", name + ".krg");
    }

    public static void Assign(Workspace w, int id, byte[] data, int model)
    {
        Rig.Decode(data);
        string suit = Path.Combine(w.mod, "PBA", "suit.txt");
        if (!File.Exists(suit))
            ToolPanel.SaveAsset(w, suit, PoseEditor.SuitProfile(suit, model));
        ToolPanel.SaveAsset(w, Binding(w, id), data);
    }

    // Match the optional files loaded by port/mods/fxpack.c. Use CreateNew
    // even if another editor takes the free number after it was selected.
    public const int ExtraLimit = 8;
    static readonly string[] EventFiles =
    {
        "hurt",
        "fire",
        "fire1",
        "fire2",
        "fire3",
        "fire4"
    };
    static readonly string[] EventTitles =
    {
        "On damage",
        "On fire (any weapon)",
        "On fire (slot 1)",
        "On fire (slot 2)",
        "On fire (slot 3)",
        "On fire (slot 4)"
    };
    public static readonly string[] Groups = new[]
    {
        "Gesture (key binding)"
    }.Concat(Titles.Select(t => t + " alternate")).Concat(EventTitles).ToArray();
    static string EventHelp(int index)
    {
        if (index == 0)
            return "Plays once on nonlethal armor or HP loss. A hit interrupts a firing clip. Healing and repairs do not trigger it.";
        if (index == 1)
            return "Plays once for each successful shot unless that weapon slot has its own clips. Dry fire and aiming do not trigger it.";
        return "Only fires from weapon slot " + (index - 1) + ". These clips take priority over On fire (any weapon). Multiple clips rotate in number order.";
    }

    public static string Extra(Workspace w, int kind, int number)
    {
        Res.Check(kind >= 0 && kind < Groups.Length && number >= 1 && number <= ExtraLimit, "Choose a valid extra animation.");
        string stem = kind == 0 ? "gesture" : kind <= Slots.Length ? Slots[kind - 1] : EventFiles[kind - Slots.Length - 1];
        return Path.Combine(w.mod, "PBA", "Animations", stem + "-" + number.ToString("00", System.Globalization.CultureInfo.InvariantCulture) + ".krg");
    }

    public static string AddExtra(Workspace w, int kind, int number, byte[] data, int model)
    {
        Rig.Decode(data);
        string path = Extra(w, kind, number);
        Workspace.CheckPath(path);
        Res.Check(!File.Exists(path), "That animation already exists. Choose a free number.");
        string suit = SuitSpec.FileFor(w);
        if (!File.Exists(suit))
        {
            Workspace.CheckPath(suit);
            Directory.CreateDirectory(Path.GetDirectoryName(suit));
            Archive.NewFile(suit, PoseEditor.SuitProfile(suit, model));
        }

        Directory.CreateDirectory(Path.GetDirectoryName(path));
        Archive.NewFile(path, data);
        return path;
    }

    public string OpenFile, Stored;
    public byte[] OpenBytes;
    public bool RemovedCurrent;
    public ClipLibrary(Workspace ws, Rig current, string currentFile, byte[] original, int model, string title, SuitSprites sprites = null) : base("Animations - " + Path.GetFileName(ws.mod), 1150, 660)
    {
        string dir = Path.Combine(ws.mod, "PBA", "Clips");
        LabelAt("Current timeline    " + title + "    (" + current.Keys.Count + " keys, " + current.Period + " ms)", 10, 7, 765);
        LabelAt("Saved clips", 10, 48, 356);
        LabelAt("Primary animations", 398, 48, 356);
        var clips = Put(new ListBox { IntegralHeight = false, HorizontalScrollbar = true }, 16, 86, 368, 202);
        var states = Put(new ListBox { IntegralHeight = false }, 403, 86, 372, 202);
        var name = Put(Input(""), 16, 304, 218);
        name.MaxLength = 63;
        var info = LabelAt("Add an animation below to keep every existing clip.", 10, 601, 960, 47);
        var caption = LabelAt("", 788, 5, 344, 47);
        var preview = Put(new RigPreview { Art = sprites, BackColor = CanvasColor }, 794, 55, 339, 323);
        Action<string, Rig> show = (label, clip) =>
        {
            caption.Text = label + (clip == null ? "" : "\n" + clip.Keys.Count + " keys, " + clip.Period + " ms");
            preview.SetClip(clip);
        };
        Action<string, string> inspect = (label, path) =>
        {
            try
            {
                if (File.Exists(path))
                    show(label, Rig.Decode(File.ReadAllBytes(path)));
                else
                {
                    var fallback = Path.Combine(ws.mod, "PBA", "pose.krg");
                    if (File.Exists(fallback))
                        show(label + " (fallback)", Rig.Decode(File.ReadAllBytes(fallback)));
                    else
                        show(label + " uses procedural motion", null);
                }
            }
            catch (Exception ex)
            {
                show("Cannot preview " + label, null);
                info.Text = ex.Message;
            }
        };
        LabelAt("Drag to rotate. Scroll to zoom.", 788, 395, 344);
        Button pause = null;
        pause = Put(ActionButton("Pause", () => preview.Toggle(pause)), 794, 441, 115);
        Put(ActionButton("Preview timeline", () => show("Current timeline", current)), 918, 441, 215);
        Func<string, string> details = path =>
        {
            if (!File.Exists(path))
                return "Default";
            try
            {
                var r = Rig.Decode(File.ReadAllBytes(path));
                return r.Keys.Count + " keys, " + r.Period + " ms";
            }
            catch (InvalidDataException)
            {
                return "Invalid clip";
            }
            catch (IOException)
            {
                return "Invalid clip";
            }
        };
        LabelAt("Additional animations    /    Trigger", 10, 392, 366);
        var kind = Choice(Groups, 16, 431, 229);
        kind.MaxDropDownItems = Groups.Length;
        LabelAt("No.", 245, 425, 39);
        var number = Choice(new[] { "1" }, 288, 431, 96);
        var extras = Put(new ListBox { IntegralHeight = false }, 403, 431, 372, 112);
        LabelAt("Added to this group", 398, 392, 360);
        var guide = LabelAt("", 10, 508, 368, 85);
        Button addCurrent = null, addSelected = null;
        Action refreshExtras = () =>
        {
            extras.Items.Clear();
            number.Items.Clear();
            for (int n = 1; n <= ExtraLimit; n++)
            {
                var path = Extra(ws, kind.SelectedIndex, n);
                if (File.Exists(path))
                    extras.Items.Add(n + "    " + Path.GetFileName(path) + "    " + details(path));
                else
                    number.Items.Add(n);
            }

            if (number.Items.Count > 0)
                number.SelectedIndex = 0;
            addCurrent.Enabled = addSelected.Enabled = number.Items.Count > 0;
            if (number.Items.Count == 0)
                guide.Text = "All eight numbers are in use. Select another group or remove an extra.";
            else if (kind.SelectedIndex > Slots.Length)
                guide.Text = EventHelp(kind.SelectedIndex - Slots.Length - 1);
            else if (kind.SelectedIndex == 0)
                guide.Text = "Choose a free number, then bind the matching PBA gesture in Key Bindings. It plays once on your suit.";
            else
                guide.Text = "The original " + Titles[kind.SelectedIndex - 1] + " plays first. Each alternate gets a turn in number order, including after a state change.";
        };
        kind.SelectedIndexChanged += delegate
        {
            refreshExtras();
        };
        Func<string> chosenExtra = () =>
        {
            Res.Check(extras.SelectedIndex >= 0, "Select an added animation.");
            return Extra(ws, kind.SelectedIndex, extras.SelectedItem.ToString()[0] - '0');
        };
        extras.SelectedIndexChanged += delegate
        {
            if (extras.SelectedIndex >= 0)
                inspect(kind.Text + " " + extras.SelectedItem.ToString()[0], chosenExtra());
        };
        extras.Click += delegate
        {
            if (extras.SelectedIndex >= 0)
                inspect(kind.Text + " " + extras.SelectedItem.ToString()[0], chosenExtra());
        };
        Action refresh = () =>
        {
            refreshExtras();
            int old = Math.Max(0, states.SelectedIndex);
            states.Items.Clear();
            for (int i = 0; i < Slots.Length; i++)
                states.Items.Add(Titles[i] + "     -     " + details(Binding(ws, i)));
            states.SelectedIndex = old;
            clips.Items.Clear();
            if (Directory.Exists(dir))
                foreach (var file in Directory.GetFiles(dir, "*.krg").OrderBy(x => x))
                    clips.Items.Add(Path.GetFileNameWithoutExtension(file));
        };
        Func<string> selected = () =>
        {
            Res.Check(clips.SelectedIndex >= 0, "Choose a saved clip.");
            return Named(ws, clips.SelectedItem.ToString());
        };
        Func<string> slot = () => Binding(ws, states.SelectedIndex);
        Func<string, bool> isCurrent = path => String.Equals(path, currentFile, StringComparison.OrdinalIgnoreCase);
        Func<string, bool> replace = path =>
        {
            if (!File.Exists(path))
                return true;
            if (isCurrent(path) && !isCurrent(Stored))
                Res.Check(File.ReadAllBytes(path).SequenceEqual(original), "This clip changed on disk. Reopen it first.");
            return Yes("Back up and replace " + Path.GetFileName(path) + "?");
        };
        Action<string> load = path =>
        {
            Res.Check(File.Exists(path), "No clip is assigned to this state.");
            var bytes = File.ReadAllBytes(path);
            Rig.Decode(bytes);
            OpenFile = path;
            OpenBytes = bytes;
            DialogResult = DialogResult.OK;
        };
        Action<string> remove = path =>
        {
            Res.Check(File.Exists(path), "No animation here.");
            if (!Yes("Move " + Path.GetFileName(path) + " to backups?"))
                return;
            Retire(ws, path);
            if (isCurrent(path))
                RemovedCurrent = true;
            if (String.Equals(path, Stored, StringComparison.OrdinalIgnoreCase))
                Stored = null;
            refresh();
            info.Text = "Moved to backups.";
        };
        clips.SelectedIndexChanged += delegate
        {
            if (clips.SelectedIndex < 0)
                return;
            name.Text = clips.SelectedItem.ToString();
            Guard(() =>
            {
                info.Text = "Double-click to open this clip, or assign this copy directly.";
                inspect(name.Text, selected());
            });
        };
        Action previewSlot = () =>
        {
            if (states.SelectedIndex >= 0)
                inspect(Titles[states.SelectedIndex], slot());
        };
        states.SelectedIndexChanged += delegate
        {
            previewSlot();
        };
        states.Click += delegate
        {
            previewSlot();
        };
        clips.Click += delegate
        {
            if (clips.SelectedIndex >= 0)
                Guard(() => inspect(clips.SelectedItem.ToString(), selected()));
        };
        clips.DoubleClick += delegate
        {
            Guard(() => load(selected()));
        };
        states.DoubleClick += delegate
        {
            Guard(() => load(slot()));
        };
        Put(ActionButton("Save current", () =>
        {
            var path = Named(ws, name.Text.Trim());
            if (!replace(path))
                return;
            SaveAsset(ws, path, current.Encode());
            Stored = path;
            refresh();
            clips.SelectedItem = Path.GetFileNameWithoutExtension(path);
            info.Text = "Saved " + path;
        }), 243, 298, 141);
        Put(ActionButton("Open clip", () => load(selected())), 16, 346, 175);
        Put(ActionButton("Remove clip", () => remove(selected())), 200, 346, 184);
        Action<bool> bind = fromLibrary =>
        {
            var path = slot();
            var data = fromLibrary ? File.ReadAllBytes(selected()) : current.Encode();
            if (!replace(path))
                return;
            Assign(ws, states.SelectedIndex, data, model);
            if (!fromLibrary && (isCurrent(path) || (Stored == null && currentFile == null)))
                Stored = path;
            if (fromLibrary && isCurrent(path))
                RemovedCurrent = true;
            if (fromLibrary && String.Equals(path, Stored, StringComparison.OrdinalIgnoreCase))
                Stored = null;
            refresh();
            info.Text = "Assigned " + Titles[states.SelectedIndex] + ". Select this mod's suit in Mission Outfitting.";
        };
        Put(ActionButton("Assign current", () => bind(false)), 403, 298, 180);
        Put(ActionButton("Assign selected clip", () => bind(true)), 592, 298, 183);
        Put(ActionButton("Open assigned", () => load(slot())), 403, 346, 180);
        Put(ActionButton("Clear slot", () => remove(slot())), 592, 346, 183);
        Action<bool> add = fromLibrary =>
        {
            Res.Check(number.SelectedIndex >= 0, "This group is full.");
            var bytes = fromLibrary ? File.ReadAllBytes(selected()) : current.Encode();
            int n = (int)number.SelectedItem;
            var path = AddExtra(ws, kind.SelectedIndex, n, bytes, model);
            if (!fromLibrary)
                Stored = path;
            refreshExtras();
            for (int i = 0; i < extras.Items.Count; i++)
                if (extras.Items[i].ToString()[0] - '0' == n)
                    extras.SelectedIndex = i;
            info.Text = "Added " + Path.GetFileName(path) + ". " + (kind.SelectedIndex == 0 ? "Bind PBA gesture " + n + " in the game's controls." : "Restart the game and equip this mod's suit.");
        };
        addCurrent = Put(ActionButton("+ Add current", () => add(false)), 16, 469, 175);
        addSelected = Put(ActionButton("+ Add selected clip", () => add(true)), 200, 469, 184);
        Put(ActionButton("Open extra", () => load(chosenExtra())), 403, 553, 180);
        Put(ActionButton("Remove extra", () => remove(chosenExtra())), 592, 553, 183);
        extras.DoubleClick += delegate
        {
            Guard(() => load(chosenExtra()));
        };
        LabelAt("Choose On damage or On fire to play a clip automatically. Add current opens a new copy. Add selected clip copies a saved clip.", 788, 489, 345, 98);
        Put(ActionButton("Done", Close), 1017, 607, 116);
        refresh();
        show("Current timeline", current);
    }
}

partial class PoseEditor
{
    void OpenLibrary()
    {
        Stop();
        Res.Check(ws != null, "Connect the game and choose a mod first. You can still use Open rig and Save as offline.");
        using (var editor = new ClipLibrary(ws, rig, file, saved, suit.SelectedIndex, file == null ? preset : Path.GetFileName(file), showArt.Checked ? sprites : null))
        {
            editor.ShowDialog(this);
            if (editor.RemovedCurrent)
            {
                file = null;
                saved = null;
                dirty = true;
            }

            if (editor.Stored != null)
            {
                file = editor.Stored;
                saved = rig.Encode();
                dirty = false;
            }

            UpdateStatus();
            if (editor.OpenBytes == null || !Discard())
                return;
            file = editor.OpenFile;
            saved = editor.OpenBytes;
            rig = Rig.Decode(saved);
            preset = Path.GetFileNameWithoutExtension(file);
            ResetRig();
        }
    }

    void NewAnimation()
    {
        Stop();
        var first = rig.At(head);
        if (!Discard())
            return;
        rig.Keys.Clear();
        first.Ms = 200;
        rig.Keys.Add(first);
        rig.Keys.Add(first.Copy());
        preset = "New animation";
        file = null;
        saved = null;
        ResetRig();
        Stop();
        if (camera.SelectedIndex == 0)
            camera.SelectedIndex = 1;
        frame = 1;
        head = TimeAtKey();
        RefreshList();
        dirty = true;
        state.Text = "Move joints on key 2. Duplicate it to extend the animation. Space plays the loop. Open Animations to save and assign it.";
    }

    void InsertAtCursor()
    {
        Stop();
        int elapsed = head - TimeAtKey(), remaining = rig.Keys[frame].Ms - elapsed;
        Res.Check(rig.Keys.Count < 64 && elapsed >= 20 && remaining >= 20, "Scrub at least 20 ms from each side of a key. A clip holds up to 64 keys.");
        var next = rig.At(head);
        rig.Keys[frame].Ms = elapsed;
        next.Ms = remaining;
        rig.Keys.Insert(++frame, next);
        Change();
        RefreshList();
    }
}
