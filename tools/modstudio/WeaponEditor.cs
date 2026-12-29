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
    bool blank;
    byte[] draftRound, originalRound;
    int draftLink;
    Button createRound, editRound;
    Motion motion;
    bool legacy;
    public WeaponEditor(Workspace w, int initial) : base(w, false)
    {
        stock = Arsenal.DefaultArt(palette);
        LabelAt("Projectile", 246, 96, 96);
        createRound = Put(ActionButton("New projectile...", () => EditRound(true)), 340, 95, 126, 32);
        editRound = Put(ActionButton("Edit projectile...", () => EditRound(false)), 472, 95, 131, 32);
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
        Put(ActionButton("Projectile library...", () =>
        {
            if (draftRound != null && !Yes("Discard the projectile draft and open the saved library?"))
                return;
            int old = Link();
            int selected = old;
            using (var f = new ProjectileEditor(ws, old, pair, null, list.SelectedIndex, (int)reach.Value))
            {
                f.ShowDialog(this);
                if (f.Chosen >= 0)
                    selected = f.Chosen;
            }

            bool changed = dirty || old != selected;
            draftRound = originalRound = null;
            loading = true;
            try
            {
                Links(selected);
            }
            finally
            {
                loading = false;
            }

            dirty = changed;
        }), 438, 560, 195);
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
        list.Height = 198;
        Put(ActionButton("New weapon", () =>
        {
            int free = Arsenal.Free(ws, false);
            Res.Check(free >= 0, "All eight weapon slots are occupied.");
            if (dirty && !Yes("Discard the current draft and start a new weapon?"))
                return;
            dirty = false;
            list.SelectedIndex = free;
            BlankWeapon();
            dirty = true;
            title.Focus();
            title.SelectAll();
        }), 18, 260, 211);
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
            if (!loading && draftRound != null && ammo.SelectedIndex != ammo.Items.Count - 1)
            {
                loading = true;
                if (!Yes("Discard the unsaved projectile and switch links?"))
                {
                    ammo.SelectedIndex = ammo.Items.Count - 1;
                    loading = false;
                    return;
                }

                draftRound = originalRound = null;
                ammo.Items.RemoveAt(ammo.Items.Count - 1);
                loading = false;
            }

            Describe();
        };
        Start(-1);
    }

    byte[] StarterRound()
    {
        return blank ? ProjectileEditor.Blank() : Arsenal.Encode(Arsenal.Rounds[pair], true, Arsenal.Ammo[pair]);
    }

    void BlankWeapon()
    {
        draftRound = originalRound = null;
        blank = true;
        pair = 0;
        createRound.Enabled = editRound.Enabled = true;
        legacy = false;
        motion = new Motion();
        Fill("New weapon", new[] { 0, 1, 0, 400, 500, 0, 0, 0, 0, 54, 60, 38, 9, 17 }, stock);
    }

    void EditRound(bool fresh)
    {
        Res.Check(!legacy, "Choose a custom weapon or apply a starter first.");
        int link = fresh ? -1 : Link();
        Res.Check(link >= 0 || Arsenal.Free(ws, true) >= 0, "All projectile slots are full. Select an existing round to edit.");
        byte[] original = link < 0 ? null : originalRound ?? File.ReadAllBytes(Arsenal.PathOf(ws, true, link));
        byte[] source = fresh ? ProjectileEditor.Blank() : draftRound ?? original ?? StarterRound();
        using (var editor = new ProjectileEditor(ws, link, pair, source, list.SelectedIndex, (int)reach.Value))
        {
            if (editor.ShowDialog(this) != DialogResult.OK)
                return;
            SetRound(editor.Draft, editor.Separate ? -1 : link, editor.Separate ? null : original);
        }
    }

    internal void SetRound(byte[] bytes, int link, byte[] original)
    {
        draftRound = bytes;
        originalRound = original;
        draftLink = link;
        loading = true;
        try
        {
            Links(link);
        }
        finally
        {
            loading = false;
        }

        dirty = true;
    }

    int Link()
    {
        if (draftRound != null)
            return draftLink;
        if (ammo.SelectedIndex <= 0)
            return -1;
        return Int32.Parse(ammo.Text.Substring(0, 2)) - 1;
    }

    void Links(int id)
    {
        ammo.Items.Clear();
        ammo.Items.Add(blank ? "+ Create   /   New projectile" : "+ Create   /   " + Arsenal.Rounds[pair]);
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

        if (draftRound != null)
            selected = ammo.Items.Add((draftLink < 0 ? "New" : (draftLink + 1).ToString("00")) + " (draft)   " + Studio.TextOf(Res.Cut(draftRound, 4, 32)));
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
        int[] p = draftRound != null ? Arsenal.Decode(draftRound, true) : i < 0 ? Arsenal.Decode(StarterRound(), true) : Arsenal.Decode(File.ReadAllBytes(Arsenal.PathOf(ws, true, i)), true);
        note.Text = (draftRound != null ? (i < 0 ? "New round. " : "Updating linked round. ") : i < 0 ? "Save creates a new projectile.  " : "") + Arsenal.Modes[p[0]] + "   /   " + Arsenal.Effects[p[1]] + " × " + p[2] + "   /   " + p[5] + " m radius.  Click the sprite to position its muzzle flash.";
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
        draftRound = originalRound = null;
        createRound.Enabled = editRound.Enabled = true;
        blank = false;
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
        if (!File.Exists(path))
        {
            BlankWeapon();
            return;
        }

        ApplyPreset(preset.SelectedIndex);
        var b = File.ReadAllBytes(path);
        if (b.Length == 45)
        {
            legacy = true;
            createRound.Enabled = editRound.Enabled = false;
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
        byte[] round = draftRound;
        if (create && round == null)
            round = StarterRound();
        if (draftRound != null && !create)
        {
            string users = Arsenal.Users(ws, link, id);
            Res.Check(users == "" || Yes("This updates the projectile for " + users + " too. Continue?"), "Save cancelled. Choose Use a separate copy to keep the other weapons unchanged.");
        }

        Arsenal.SavePair(ws, id, b, round, originalRound);
    }
}
