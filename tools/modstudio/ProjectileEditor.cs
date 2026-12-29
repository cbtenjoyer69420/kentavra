using System;
using System.Drawing;
using System.IO;
using System.Windows.Forms;

class ProjectileEditor : ArsenalPanel
{
    ComboBox mode, effect, filter, falloff;
    NumericUpDown power, speed, gravity, delay, radius, color, width, force;
    Label readout;
    public int Saved = -1;
    public ProjectileEditor(Workspace w, int selected = -1, int starter = 0) : base(w, true)
    {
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
        Put(ActionButton("Duplicate to free slot", () =>
        {
            int i = Arsenal.Free(ws, true);
            Res.Check(i >= 0 && File.Exists(FileFor(list.SelectedIndex)), "Choose a saved projectile and leave at least one slot free.");
            int[] v = Values();
            string name = title.Text;
            dirty = false;
            list.SelectedIndex = i;
            Fill(name, v);
            dirty = true;
        }), 251, 560, 212);
        preset.SelectedIndex = starter;
        Start(selected);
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
        note.Text = hints[mode.SelectedIndex] + "  " + effects[effect.SelectedIndex];
    }

    void Preview(object sender, PaintEventArgs e)
    {
        var g = e.Graphics;
        Grid(g);
        var c = palette[(int)color.Value];
        using (var p = new Pen(c, (float)width.Value))
        using (var brush = new SolidBrush(c))
        {
            int x = mode.SelectedIndex == 3 ? 164 : 262, y = 128;
            int r = Math.Min(60, 4 + (int)radius.Value * 2);
            if (radius.Value > 0)
                g.DrawEllipse(p, x - r, y - r, 2 * r, 2 * r);
            if (mode.SelectedIndex == 2)
                g.DrawLine(p, x, 12, x, y);
            if (mode.SelectedIndex == 0)
                g.DrawLine(p, 30, 72, x, y);
            if (mode.SelectedIndex == 1)
            {
                float drop = (float)Math.Min(96, 12000 * (double)gravity.Value / Math.Pow((double)speed.Value, 2));
                g.DrawBezier(p, 30, 72, 100, 91 - drop, 185, 110 - drop, x, y);
            }

            g.FillEllipse(brush, x - 6, y - 6, 12, 12);
            g.DrawString(Arsenal.Modes[mode.SelectedIndex] + "   /   " + delay.Value + " ms", Font, Brushes.White, 10, 10);
            g.FillRectangle(brush, 12, 166, 20, 20);
            g.DrawString(effect.Text + "   ×   " + power.Value, Font, Brushes.White, 40, 165);
        }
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
        Fill(Arsenal.Rounds[i], Arsenal.Ammo[i]);
    }

    protected override void LoadSlot(int id)
    {
        string file = FileFor(id);
        if (File.Exists(file))
            Fill(Arsenal.Title(file), Arsenal.Decode(File.ReadAllBytes(file), true));
        else
            ApplyPreset(preset.SelectedIndex);
        var users = Arsenal.Users(ws, id);
        readout.Text = users == "" ? "Unlinked projectile" : "Used by " + users;
    }

    protected override void SaveSlot(int id)
    {
        SaveAsset(ws, FileFor(id), Arsenal.Encode(title.Text, true, Values()));
        Saved = id;
    }
}
