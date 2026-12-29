using System;
using System.IO;
using System.Windows.Forms;
using System.Linq;

class SuitEditor : ToolPanel
{
    readonly Workspace ws;
    byte[] original;
    ComboBox basis, model, arms, legs, animation;
    NumericUpDown speed, armor, energy;
    readonly byte[][] hp, types;
    readonly int[] kph = { 60, 50, 40, 40 };
    readonly SuitSpec profile;
    RigPreview view;
    bool dirty, loading = true;
    Label note, stats;
    Button play;
    readonly ToolTip tips = new ToolTip();
    public SuitEditor(Workspace w) : base("Suit setup - " + Path.GetFileName(w.mod), 940, 452)
    {
        ws = w;
        string file = SuitSpec.FileFor(ws);
        if (File.Exists(file))
            original = File.ReadAllBytes(file);
        profile = original == null ? new SuitSpec() : SuitSpec.Read(original);
        var sim = w.Data("SIM");
        hp = sim.Items(901);
        types = sim.Items(919);
        LabelAt("Preview", 10, 8, 77);
        var clips = new[]
        {
            "Game walk",
            "Fallback pose"
        }.Concat(ClipLibrary.Titles).ToArray();
        animation = Choice(clips, 94, 13, 237);
        play = Put(ActionButton("Pause", () => view.Toggle(play)), 341, 8, 101);
        view = Put(new RigPreview { BackColor = CanvasColor }, 16, 52, 426, 330);
        stats = LabelAt("", 458, 267, 460, 51);
        var hint = LabelAt("Drag to rotate. Scroll to zoom. Assigned animations supply their own joints and override the native limb counts.", 458, 323, 460, 62);
        LabelAt("Base suit", 458, 9, 142);
        basis = Choice(new[] { "Scout", "Standard", "Heavy", "Pirate" }, 606, 14, 312);
        LabelAt("Sprite model", 458, 48, 140);
        model = Choice(SuitSpec.Models, 606, 53, 312);
        LabelAt("Native arms", 458, 88, 110);
        arms = Choice(new[] { "2", "4" }, 580, 93, 76);
        LabelAt("Native legs", 681, 88, 120);
        legs = Choice(new[] { "2", "4" }, 809, 93, 109);
        LabelAt("Speed (km/h)", 458, 130, 140);
        speed = Number(606, 135, 1, 200, 1);
        LabelAt("Armor per section", 458, 168, 144);
        armor = Number(606, 173, 1, 32767, 1);
        LabelAt("Energy capacity", 458, 206, 140);
        energy = Number(606, 211, 0, 6554, 1);
        speed.DecimalPlaces = energy.DecimalPlaces = 1;
        energy.Minimum = .1m;
        energy.Maximum = 6553.5m;
        tips.SetToolTip(speed, "Nominal top speed in Mission Outfitting.");
        tips.SetToolTip(armor, "Maximum hit points for each of the four armor sections.");
        Put(ActionButton("Reset stats", () =>
        {
            profile.Speed = profile.Armor = profile.Energy = 100;
            profile.Kph = profile.ArmorPoints = profile.EnergyUnits = 0;
            LoadRatings();
            Changed(null, EventArgs.Empty);
        }), 734, 151, 184);
        model.SelectedIndex = profile.Model;
        basis.SelectedIndex = profile.Base;
        LoadRatings();
        arms.SelectedIndex = profile.Arms == 4 ? 1 : 0;
        legs.SelectedIndex = profile.Legs == 4 ? 1 : 0;
        note = LabelAt(original == null ? "New suit. Saving creates PBA\\suit.txt." : file, 10, 397, 600);
        Put(ActionButton("Close", Close), 652, 397, 116);
        Put(ActionButton("Save to mod", Save), 776, 397, 142);
        foreach (var c in new[]
        {
            model,
            basis,
            arms,
            legs
        }

        )
            c.SelectedIndexChanged += Changed;
        foreach (var n in new[]
        {
            speed,
            armor,
            energy
        }

        )
            n.ValueChanged += Changed;
        animation.SelectedIndexChanged += delegate
        {
            Guard(LoadClip);
        };
        FormClosing += (s, e) =>
        {
            if (dirty)
                e.Cancel = !Yes("Discard unsaved changes to the suit?");
        };
        view.Art = new SuitSprites(ws, profile.Model, null);
        if (view.Art.Parts != null && view.Art.Parts.Walker)
        {
            hint.Text = "Drag to rotate. Right-click to change elevation. Scroll to zoom. Four native legs use the game’s walker on flat ground.";
            animation.Items[0] = "Game walk";
            animation.Items.AddRange(new[] { "Strafe left", "Strafe right", "Backpedal" });
        }
        loading = false;
        if (view.Art.Parts != null && view.Art.Parts.Walker && legs.SelectedIndex == 1)
            animation.SelectedIndex = 3;
        else if (File.Exists(ClipLibrary.Binding(ws, 0)))
            animation.SelectedIndex = 2;
        else if (File.Exists(Path.Combine(ws.mod, "PBA", "pose.krg")))
            animation.SelectedIndex = 1;
        else
            LoadClip();
    }

    void LoadClip()
    {
        tips.SetToolTip(stats, "");
        Rig rig;
        int id = animation.SelectedIndex;
        int extra = id - 2 - ClipLibrary.Slots.Length;
        if (extra >= 0) id = 3;
        if (id != 1 && legs.SelectedIndex == 1 && view.Art.Parts != null && view.Art.Parts.Walker)
        {
            int state = id == 0 ? 2 : id-1;
            string binding = ClipLibrary.Binding(ws, state-1);
            if (!File.Exists(binding)) binding = Path.Combine(ws.mod, "PBA", "pose.krg");
            rig = Rig.Decode(File.ReadAllBytes(binding));
            if (view.Art.Parts.Matches(rig))
            {
                view.SetClip(rig);
                stats.Text = "Loading game motion…";
                try
                {
                    view.LegMotion = extra >= 0
                        ? new NativeMotion(ws, null, model.SelectedIndex, extra+3, 11, basis.SelectedIndex, true)
                        : NativeMotion.CrabState(ws, null, model.SelectedIndex, state, basis.SelectedIndex);
                    stats.Text = animation.Text + " · Native PBA legs\n" + view.LegMotion.Duration + " ms per cycle";
                }
                catch (Exception ex)
                {
                    stats.Text = "Showing the saved clip. Game motion unavailable.";
                    tips.SetToolTip(stats, ex.Message);
                }
                return;
            }
        }
        string path = id == 0 ? null : id == 1 ? Path.Combine(ws.mod, "PBA", "pose.krg") : ClipLibrary.Binding(ws, id - 2);
        string title = id == 0 ? "Native gait preview" : animation.Text;
        if (id >= 2 && !File.Exists(path))
        {
            path = Path.Combine(ws.mod, "PBA", "pose.krg");
            title += " uses fallback";
        }

        if (!File.Exists(path))
        {
            int state = id >= 2 ? id - 1 : 2;
            int action = new[] { 0, 0, 1, 2, 6, 7, 8, 8, 8 }[state];
            title = "Game - " + ClipLibrary.Titles[state - 1];
            try
            {
                var take = new NativeMotion(ws, null, model.SelectedIndex, action, 11, basis.SelectedIndex);
                if (state >= 4)
                    Res.Check(take.Phase(state), "Missing game state.");
                rig = take.Capture();
            }
            catch (Exception ex)
            {
                title = "Example - Walk (game motion unavailable)";
                tips.SetToolTip(stats, ex.Message);
                rig = Rig.Gait(false);
            }
            if (arms.SelectedIndex == 1 || legs.SelectedIndex == 1)
            {
                rig = SuitSpec.NativePreview(arms.SelectedIndex == 1, legs.SelectedIndex == 1, rig);
                title += " (extra limbs approximate)";
            }
        }
        else
            rig = Rig.Decode(File.ReadAllBytes(path));
        stats.Text = title + "\n" + rig.Nodes.Count + " attachments, " + rig.Keys.Count + " keys, " + rig.Period + " ms";
        view.SetClip(rig);
    }

    void LoadRatings()
    {
        int id = basis.SelectedIndex, player = 14+id;
        bool prior = loading;
        loading = true;
        try
        {
            speed.Value = profile.Kph > 0 ? profile.Kph : kph[id]*profile.Speed/100m;
            armor.Value = profile.ArmorPoints > 0 ? profile.ArmorPoints :
                Math.Min(32767, Math.Max(1, (Res.U(hp[player],0)*profile.Armor+50)/100));
            energy.Value = profile.EnergyUnits > 0 ? profile.EnergyUnits :
                Math.Min(energy.Maximum, Math.Max(energy.Minimum, Math.Round(Res.U(types[player],0)*profile.Energy/100m,1)));
        }
        finally { loading = prior; }
    }

    void Changed(object sender, EventArgs e)
    {
        if (loading)
            return;
        dirty = true;
        note.Text = "Unsaved suit changes";
        Guard(() =>
        {
            if (sender == speed) profile.Kph = speed.Value;
            if (sender == armor) profile.ArmorPoints = armor.Value;
            if (sender == energy) profile.EnergyUnits = energy.Value;
            if (sender == basis) LoadRatings();
            if (sender == model)
            {
                var next = new SuitSprites(ws, model.SelectedIndex, null);
                view.Art.Dispose();
                view.Art = next;
                view.Invalidate();
            }

            if (sender == arms || sender == legs || sender == model || sender == basis)
                LoadClip();
        });
    }

    void Save()
    {
        if (original != null && !dirty)
            return;
        var body = profile;
        body.Base = basis.SelectedIndex;
        body.Model = model.SelectedIndex;
        body.Arms = arms.SelectedIndex == 0 ? 2 : 4;
        body.Legs = legs.SelectedIndex == 0 ? 2 : 4;
        original = body.Save(ws, original);
        dirty = false;
        note.Text = "Saved. Equip " + Path.GetFileName(ws.mod) + " in Mission Outfitting.";
    }

    protected override void Dispose(bool disposing)
    {
        if (disposing)
            tips.Dispose();
        if (disposing && view.Art != null)
            view.Art.Dispose();
        base.Dispose(disposing);
    }
}
