using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.IO;
using System.Linq;
using System.Windows.Forms;

class WeaponEditor : ArsenalPanel
{
    ComboBox ammo, sound;
    NumericUpDown count, spread, reach, cooldown, cost, kick, x, y, width, mx, my;
    CheckBox held;
    byte[] art, stock;
    Bitmap sprite;
    int pair;
    Motion motion;
    bool legacy;
    public WeaponEditor(Workspace w, int initial) : base(w, false)
    {
        stock = Arsenal.DefaultArt(palette);
        LabelAt("Linked projectile", 246, 100, 173);
        ammo = Put(new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, DropDownWidth = 315 }, 252, 139, 351);
        count = Field("Projectiles per shot", 2, 1, 32, 1);
        spread = Field("Cone   /   0.1 degrees", 3, 0, 900, 0);
        reach = Field("Range   /   m", 4, 1, 3000, 400);
        cooldown = Field("Cooldown   /   ms", 5, 20, 60000, 500);
        cost = Field("Energy per shot", 6, 0, 1000, 0);
        kick = Field("Recoil", 7, 0, 100, 0);
        var names = w.Data("GAME").Items(366);
        sound = Drop("Shot sound", 8, Enumerable.Range(0, 18).Select(i => i == 0 ? "Silent" : Studio.TextOf(names[i])).ToArray());
        held = Put(new CheckBox { Text = "Held sprite", ForeColor = Mint }, 639, 315, 145);
        Put(ActionButton("Import PNG", () =>
        {
            string path = OpenPath("Transparent sprite|*.png");
            if (String.IsNullOrEmpty(path))
                return;
            using (var image = Image.FromFile(path))
                SetArt(Arsenal.Import(image, palette));
            held.Checked = true;
            Changed(null, null);
        }), 812, 314, 155);
        LabelAt("Left %", 634, 359, 77);
        x = Number(709, 362, 0, 99, 54);
        x.Width = 70;
        LabelAt("Top %", 803, 359, 73);
        y = Number(897, 362, 0, 99, 60);
        y.Width = 70;
        LabelAt("Width %", 634, 394, 98);
        width = Number(738, 398, 5, 100, 38);
        width.Width = 72;
        Put(ActionButton("Reset art", () =>
        {
            SetArt(stock);
            Changed(null, null);
        }), 831, 395, 136);
        LabelAt("Tip X %", 634, 431, 77);
        mx = Number(709, 435, 0, 100, 9);
        mx.Width = 70;
        LabelAt("Tip Y %", 803, 431, 91);
        my = Number(897, 435, 0, 100, 17);
        my.Width = 70;
        Put(ActionButton("Legacy variants", () =>
        {
            if (dirty && !Yes("Discard unsaved edits and open the legacy editor?"))
                return;
            int i = list.SelectedIndex;
            using (var f = new VariantEditor(ws, initial))
                f.ShowDialog(this);
            dirty = false;
            RefreshList(i);
        }), 251, 560, 171);
        Put(ActionButton("Projectile Studio", () =>
        {
            int original = Link(), current = original;
            using (var f = new ProjectileEditor(ws, current, pair))
            {
                f.ShowDialog(this);
                if (f.Saved >= 0)
                    current = f.Saved;
            }

            bool wasDirty = dirty;
            loading = true;
            Links(current);
            loading = false;
            dirty = wasDirty || current != original;
        }, 190, true), 438, 560, 195);
        Put(ActionButton("Animation", () =>
        {
            using (var editor = new MotionEditor(ws, motion, sprite))
            {
                if (editor.ShowDialog(this) != DialogResult.OK)
                    return;
                motion = editor.Motion;
                dirty = true;
                note.Text = "Animation attached to this draft. Save to mod to export the weapon.";
            }
        }), 646, 560, 143);
        list.Height = 235;
        Put(ActionButton("Third person...", () =>
        {
            using (var editor = new MountEditor(ws, motion, palette))
            {
                if (editor.ShowDialog(this) != DialogResult.OK)
                    return;
                motion.Mount = editor.Result;
                dirty = true;
                note.Text = "Attachment updated. Save to mod to export this weapon.";
            }
        }), 18, 303, 211);
        LabelAt("Attach a sprite or OBJ mesh to a joint. Use Animation to edit the holding and recoil poses.", 12, 346, 220, 94);
        Put(ActionButton("Edit cockpit pixels...", () =>
        {
            using (var editor = new PixelEditor(sprite, true))
            {
                if (editor.ShowDialog(this) != DialogResult.OK)
                    return;
                SetArt(Arsenal.Import(editor.Pixels, palette));
                held.Checked = true;
                Changed(null, null);
            }
        }), 18, 449, 211);
        screen.Paint += Preview;
        screen.MouseDown += delegate (object sender, MouseEventArgs e)
        {
            if (!held.Checked)
                return;
            var box = ArtRect();
            if (!box.Contains(e.Location))
                return;
            mx.Value = (e.X - box.X) * 100 / box.Width;
            my.Value = (e.Y - box.Y) * 100 / box.Height;
        };
        ammo.SelectedIndexChanged += delegate
        {
            Describe();
        };
        Start(-1);
    }

    int Link()
    {
        if (ammo.SelectedIndex <= 0)
            return -1;
        return Int32.Parse(ammo.Text.Substring(0, 2)) - 1;
    }

    void Links(int id)
    {
        ammo.Items.Clear();
        ammo.Items.Add("+ Create   /   " + Arsenal.Rounds[pair]);
        int selected = 0;
        for (int i = 0; i < 32; i++)
        {
            string path = Arsenal.PathOf(ws, true, i);
            if (!File.Exists(path))
                continue;
            int n = ammo.Items.Add((i + 1).ToString("00") + "   " + Arsenal.Title(path));
            if (i == id)
                selected = n;
        }

        ammo.SelectedIndex = selected;
        if (id >= 0 && selected == 0)
        {
            ammo.SelectedIndex = -1;
            note.Text = "Missing projectile. Choose a new link.";
        }
    }

    void Describe()
    {
        if (ammo.SelectedIndex < 0)
            return;
        int i = Link();
        int[] p = i < 0 ? Arsenal.Ammo[pair] : Arsenal.Decode(File.ReadAllBytes(Arsenal.PathOf(ws, true, i)), true);
        note.Text = (i < 0 ? "Save creates a new projectile.  " : "") + Arsenal.Modes[p[0]] + "   /   " + Arsenal.Effects[p[1]] + " × " + p[2] + "   /   " + p[5] + " m radius.  Click the sprite to position its muzzle flash.";
    }

    void SetArt(byte[] data)
    {
        art = data;
        if (sprite != null)
            sprite.Dispose();
        sprite = Arsenal.ImageOf(data, palette);
        screen.Invalidate();
    }

    protected override void Dispose(bool disposing)
    {
        if (disposing && sprite != null)
            sprite.Dispose();
        base.Dispose(disposing);
    }

    Rectangle ArtRect()
    {
        int w = (int)width.Value * screen.Width / 100;
        return new Rectangle((int)x.Value * screen.Width / 100, (int)y.Value * screen.Height / 100, w, w * 96 / 160);
    }

    void Preview(object sender, PaintEventArgs e)
    {
        var g = e.Graphics;
        Grid(g);
        var r = ArtRect();
        g.InterpolationMode = InterpolationMode.NearestNeighbor;
        if (held.Checked && sprite != null)
            g.DrawImage(sprite, r);
        var m = held.Checked ? new Point(r.X + r.Width * (int)mx.Value / 100, r.Y + r.Height * (int)my.Value / 100) : new Point(289, 166);
        for (int j = 0; j < (int)count.Value; j++)
        {
            double t = j * 2.39996323;
            double d = (double)spread.Value * .4 * Math.Sqrt(j / Math.Max(1.0, (double)count.Value - 1));
            g.DrawLine(Pens.Aquamarine, m, new Point(115 + (int)(Math.Cos(t) * d), 71 + (int)(Math.Sin(t) * d)));
        }

        g.DrawEllipse(Pens.White, m.X - 4, m.Y - 4, 8, 8);
        g.DrawString(count.Value + " ×   /   " + reach.Value + " m", Font, Brushes.White, 12, 12);
    }

    protected override void ApplyPreset(int i)
    {
        pair = i;
        legacy = false;
        motion = Motion.Starter(i);
        motion.Mount = Mount.Starter(palette);
        Fill(Arsenal.Presets[i], Arsenal.Launcher(i, -1), stock);
    }

    void Fill(string name, int[] v, byte[] pixels)
    {
        title.Text = name;
        Links(v[0] - 1);
        count.Value = v[1];
        spread.Value = v[2];
        reach.Value = v[3];
        cooldown.Value = v[4];
        cost.Value = v[5];
        kick.Value = v[6];
        sound.SelectedIndex = v[7];
        held.Checked = v[8] == 1;
        x.Value = v[9];
        y.Value = v[10];
        width.Value = v[11];
        mx.Value = v[12];
        my.Value = v[13];
        SetArt(pixels);
    }

    protected override void LoadSlot(int id)
    {
        string path = FileFor(id);
        ApplyPreset(preset.SelectedIndex);
        if (!File.Exists(path))
            return;
        var b = File.ReadAllBytes(path);
        if (b.Length == 45)
        {
            legacy = true;
            title.Text = Arsenal.Title(path);
            note.Text = "This is a legacy weapon. Open Legacy variants to edit it or use a preset to replace it.";
            return;
        }

        int[] v = Arsenal.Decode(b, false);
        motion = Motion.Read(b, v[8]);
        Fill(Arsenal.Title(path), v, v[8] == 1 ? Res.Cut(b, 64, 160 * 96) : stock);
    }

    protected override void SaveSlot(int id)
    {
        Res.Check(!legacy, "Open Legacy variants or choose Use preset first.");
        Res.Check(ammo.SelectedIndex >= 0, "Choose a projectile.");
        int link = Link();
        bool create = link < 0;
        if (create)
            link = Arsenal.Free(ws, true);
        Res.Check(link >= 0, "All 32 projectile slots are occupied. Link an existing projectile.");
        int[] v =
        {
            link + 1,
            (int)count.Value,
            (int)spread.Value,
            (int)reach.Value,
            (int)cooldown.Value,
            (int)cost.Value,
            (int)kick.Value,
            sound.SelectedIndex,
            held.Checked ? 1 : 0,
            (int)x.Value,
            (int)y.Value,
            (int)width.Value,
            (int)mx.Value,
            (int)my.Value
        };
        byte[] b = Arsenal.Encode(title.Text, false, v, held.Checked ? art : null, motion);
        string path = Arsenal.PathOf(ws, true, link);
        if (create)
            SaveAsset(ws, path, Arsenal.Encode(Arsenal.Rounds[pair], true, Arsenal.Ammo[pair]));
        else
            Arsenal.Decode(File.ReadAllBytes(path), true);
        SaveAsset(ws, FileFor(id), b);
    }
}
