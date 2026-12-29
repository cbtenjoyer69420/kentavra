using System;
using System.IO;
using System.Linq;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Imaging;
using System.Windows.Forms;
using System.Media;

partial class Window : Form
{
    static Color bg = SystemColors.Control, card = SystemColors.Window, input = SystemColors.Window, mint = SystemColors.ControlText, light = SystemColors.WindowText, dim = SystemColors.ControlText, amber = SystemColors.ControlText;
    Studio model;
    Workspace workspace;
    int v = 1;
    bool busy = true, dirty;
    ListBox list;
    ComboBox role, clan, donor, line;
    Label title, status, counter, bankInfo, length, skillNote;
    Panel[] pages = new Panel[3];
    Button[] tabs = new Button[3];
    TextBox[] fields = new TextBox[7];
    TextBox bio;
    NumericUpDown[] nums = new NumericUpDown[10];
    PictureBox[] art = new PictureBox[6];
    PictureBox head;
    readonly CheckBox fit = new CheckBox
    {
        Text = "Don't crop image",
        Checked = true,
        AutoSize = false,
        Cursor = Cursors.Hand
    };
    readonly Dictionary<int, byte[]> fitted = new Dictionary<int, byte[]>(), cropped = new Dictionary<int, byte[]>();
    Dictionary<int, byte[]> images
    {
        get
        {
            return fit.Checked ? fitted : cropped;
        }
    }

    Res voice;
    bool voiceDirty;
    SoundPlayer player = new SoundPlayer();
    T Add<T>(Control parent, T c, int x, int y, int w, int h)
        where T : Control
    {
        c.SetBounds(x, y, w, h);
        parent.Controls.Add(c);
        return c;
    }

    static Font F(float size, bool bold = false)
    {
        return new Font("Segoe UI", size, bold ? FontStyle.Bold : FontStyle.Regular, GraphicsUnit.Pixel);
    }

    Label L(Control p, string s, int x, int y, int w, int h = 21, int size = 13, bool bold = false)
    {
        return Add(p, new Label { UseMnemonic = false, Text = s, ForeColor = bold ? light : dim, Font = F(size, bold), TextAlign = ContentAlignment.MiddleLeft }, x, y, w, h);
    }

    Button B(Control p, string s, int x, int y, int w, Action a, int h = 34)
    {
        var b = Add(p, new Button { UseMnemonic = false, Text = s, FlatStyle = FlatStyle.System, UseVisualStyleBackColor = true, Font = SystemFonts.MessageBoxFont }, x, y, w, h);
        b.Click += delegate
        {
            Safe(a);
        };
        return b;
    }

    void Safe(Action a)
    {
        try
        {
            a();
        }
        catch (Exception e)
        {
            MessageBox.Show(this, e.Message, Text, MessageBoxButtons.OK, MessageBoxIcon.Warning);
        }
    }

    ComboBox C(Control p, int x, int y, int w, params string[] items)
    {
        var c = Add(p, new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, FlatStyle = FlatStyle.System, ForeColor = light, BackColor = input, MaxDropDownItems = 14 }, x, y, w, 28);
        c.Items.AddRange(items);
        if (items.Length > 0)
            c.SelectedIndex = 0;
        return c;
    }

    PictureBox Pic(Control p, int x, int y, int w, int h)
    {
        return Add(p, new PictureBox { BackColor = Color.Black, SizeMode = PictureBoxSizeMode.StretchImage }, x, y, w, h);
    }

    void SetPic(PictureBox b, Bitmap m)
    {
        var prev = b.Image;
        b.Image = m;
        if (prev != null)
            prev.Dispose();
    }

    void Mark()
    {
        if (!busy)
        {
            dirty = true;
            status.Text = "Unsaved changes   /   " + title.Text;
            status.ForeColor = amber;
        }
    }

    bool Confirm(string text)
    {
        return MessageBox.Show(this, text, Text, MessageBoxButtons.YesNo, MessageBoxIcon.Question) == DialogResult.Yes;
    }

    bool LeavePilot()
    {
        return !dirty || Confirm("Discard the unsaved changes to " + title.Text + "?");
    }

    public Window(Workspace ws)
    {
        workspace = ws;
        Text = "Pilot Studio   /   Terra Nova";
        BackColor = bg;
        ForeColor = light;
        Font = F(15);
        AutoScaleMode = AutoScaleMode.None;
        ClientSize = new Size(1060, 670);
        FormBorderStyle = FormBorderStyle.FixedSingle;
        StartPosition = FormStartPosition.CenterScreen;
        MaximizeBox = false;
        DoubleBuffered = true;
        L(this, "Pilot Studio", 22, 12, 395, 35, 22, true).ForeColor = mint;
        L(this, "TERRA NOVA     •     STRIKE FORCE CENTAURI", 24, 46, 390, 18, 12);
        L(this, "MOD     /     " + ws.mod, 426, 22, 610, 28, 13, true).AutoEllipsis = true;
        var rail = Add(this, new Panel { BackColor = card }, 20, 81, 246, 510);
        L(rail, "Personnel (33)", 16, 10, 216, 26, 13, true).ForeColor = mint;
        list = Add(rail, new ListBox { BorderStyle = BorderStyle.Fixed3D, BackColor = card, ForeColor = light, ItemHeight = 35, DrawMode = DrawMode.OwnerDrawFixed, IntegralHeight = false }, 0, 45, 246, 455);
        list.DrawItem += delegate (object sender, DrawItemEventArgs e)
        {
            if (e.Index < 0)
                return;
            bool selected = profile < 0 && e.Index == v;
            var g = e.Graphics;
            int y = e.Bounds.Y;
            using (var brush = new SolidBrush(selected ? SystemColors.Highlight : card))
                g.FillRectangle(brush, e.Bounds);
            if (selected)
                using (var brush = new SolidBrush(mint))
                    g.FillRectangle(brush, 0, y, 4, 35);
            TextRenderer.DrawText(g, e.Index.ToString("00"), Font, new Point(13, y + 7), selected ? SystemColors.HighlightText : dim);
            TextRenderer.DrawText(g, list.Items[e.Index].ToString(), Font, new Rectangle(45, y, 181, 35), selected ? SystemColors.HighlightText : light, TextFormatFlags.VerticalCenter | TextFormatFlags.EndEllipsis | TextFormatFlags.SingleLine);
        };
        list.SelectedIndexChanged += delegate
        {
            if (busy || list.SelectedIndex < 0)
                return;
            if (!LeavePilot())
            {
                busy = true;
                list.SelectedIndex = profile >= 0 ? -1 : v;
                busy = false;
                return;
            }

            Safe(() => SelectPilot(list.SelectedIndex));
        };
        head = Pic(this, 286, 81, 62, 62);
        title = L(this, "", 365, 78, 390, 39, 25, true);
        B(this, "+ Add pilot", 756, 86, 125, () => SavePilot(true), 38);
        B(this, "Extra pilots", 888, 86, 147, OpenPilot, 38);
        L(this, "PERSONNEL FILE    /    CENTAURI COMMAND", 367, 118, 378, 20, 12);
        for (int i = 0; i < 3; i++)
        {
            int j = i;
            tabs[i] = B(this, new[] { "01    Dossier", "02    Portraits & MFD", "03    Radio voice" }[i], 286 + i * 252, 158, 248, () => Page(j), 38);
            pages[i] = Add(this, new Panel { BackColor = card }, 286, 196, 752, 395);
        }

        Dossier();
        Pictures();
        Voices();
        status = L(this, "", 22, 611, 501, 38, 14, true);
        undoButton = B(this, "Undo last apply", 528, 610, 149, Undo, 40);
        B(this, "Reload", 687, 610, 115, () =>
        {
            if (LeavePilot())
            {
                if (profile >= 0)
                    LoadExtra(profile);
                else
                    Reload(v);
            }
        }, 40);
        KeyPreview = true;
        KeyDown += (s, e) =>
        {
            if (e.Control && e.KeyCode == Keys.S)
            {
                e.SuppressKeyPress = true;
                apply.PerformClick();
            }
        };
        apply = B(this, "Export pilot to mod", 812, 610, 226, Apply, 40);
        FormClosing += delegate (object sender, FormClosingEventArgs e)
        {
            e.Cancel = !LeavePilot();
            if (!e.Cancel)
                player.Stop();
        };
        Reload(1);
        Page(0);
    }

    void Page(int i)
    {
        for (int j = 0; j < 3; j++)
        {
            pages[j].Visible = i == j;
            tabs[j].Enabled = i != j;
        }

        if (i == 2 && v > 0 && voice == null)
            LoadVoice();
    }

    void Dossier()
    {
        Panel p = pages[0];
        string[] labels =
        {
            "Full name",
            "Callsign",
            "Service ID",
            "MFD name",
            "Debrief name",
            "Family name",
            "Given name"
        };
        int[] x =
        {
            18,
            260,
            415,
            575,
            18,
            335,
            536
        }, w =
        {
            230,
            143,
            148,
            157,
            305,
            189,
            196
        }, max =
        {
            30,
            22,
            14,
            13,
            37,
            18,
            16
        };
        for (int i = 0; i < 7; i++)
        {
            int y = i < 4 ? 9 : 62;
            L(p, labels[i], x[i], y, w[i]);
            fields[i] = Add(p, new TextBox { MaxLength = max[i], BackColor = input, ForeColor = light, BorderStyle = BorderStyle.Fixed3D }, x[i], y + 21, w[i], 27);
            fields[i].TextChanged += delegate
            {
                Mark();
            };
        }

        string[] captions =
        {
            "Age",
            "Years / SF",
            "Proficiency %",
            "Role",
            "Clan",
            "Weapon",
            "Skill 2",
            "Skill 3",
            "Electronics",
            "Demolition"
        };
        int[] xx =
        {
            18,
            98,
            194,
            319,
            535,
            18,
            110,
            197,
            286,
            401
        };
        int[] ww =
        {
            68,
            84,
            112,
            203,
            197,
            80,
            75,
            77,
            102,
            103
        };
        for (int i = 0; i < 10; i++)
        {
            int y = i < 5 ? 115 : 168;
            L(p, captions[i], xx[i], y, ww[i]);
            if (i == 3 || i == 4)
                continue;
            nums[i] = Add(p, new NumericUpDown { Maximum = i < 2 ? 255 : i == 2 ? 100 : 10, BackColor = input, ForeColor = light, BorderStyle = BorderStyle.Fixed3D }, xx[i], y + 21, ww[i], 26);
            nums[i].ValueChanged += delegate
            {
                Mark();
            };
        }

        role = C(p, 319, 136, 203);
        clan = C(p, 535, 136, 197);
        role.SelectedIndexChanged += delegate
        {
            Mark();
        };
        clan.SelectedIndexChanged += delegate
        {
            Mark();
        };
        skillNote = L(p, "", 18, 218, 715, 22, 12);
        counter = L(p, "", 18, 242, 714, 22, 13, true);
        counter.ForeColor = mint;
        bio = Add(p, new TextBox { Multiline = true, AcceptsReturn = true, ScrollBars = ScrollBars.Vertical, BackColor = input, ForeColor = light, BorderStyle = BorderStyle.Fixed3D, MaxLength = 960 }, 18, 268, 714, 111);
        bio.TextChanged += delegate
        {
            counter.Text = "BIOGRAPHY     /     " + bio.Text.Length + " characters";
            Mark();
        };
    }

    void Pictures()
    {
        var p = pages[1];
        L(p, "IMAGE SLOTS", 19, 12, 146, 26, 14, true).ForeColor = mint;
        Add(p, fit, 173, 10, 300, 30);
        var hint = L(p, "Fit the full picture with dark padding where needed.", 19, 42, 483);
        fit.CheckedChanged += delegate
        {
            hint.Text = fit.Checked ? "Fit the full picture with dark padding where needed." : "Fill the slot by cropping from the center.";
            if (images.Count > 0)
            {
                Preview();
                Mark();
            }
        };
        B(p, "Import one photo for all", 512, 19, 220, () => Import(-1));
        string[] names =
        {
            "Portrait",
            "MFD  /  high",
            "MFD  /  low",
            "Strip  /  high",
            "Strip  /  low",
            "Loadout"
        };
        int[] order =
        {
            0,
            5,
            1,
            2,
            3,
            4
        };
        for (int col = 0; col < order.Length; col++)
        {
            int i = order[col], x = 18 + col * 121;
            L(p, names[i], x, 79, 114, 23, 14, true);
            int w = !Studio.Hud(i) ? 110 : i <= 2 ? 104 : 84, h = !Studio.Hud(i) ? 110 : i <= 2 ? 147 : 108;
            art[i] = Pic(p, x + (111 - w) / 2, 114 + (148 - h) / 2, w, h);
            B(p, "Edit pixels", x, 257, 111, () =>
            {
                using (var editor = new PixelEditor(art[i].Image, Studio.Hud(i)))
                    if (editor.ShowDialog(this) == DialogResult.OK)
                        StageImage(i, editor.Pixels);
            }, 28);
            B(p, "Replace", x, 288, 111, () => Import(i), 28);
            B(p, "Export PNG", x, 319, 111, () => Export(i), 28);
        }

        B(p, "Use portrait for loadout", 18, 354, 232, () => StageImage(5, art[0].Image), 31);
        L(p, "Portrait and loadout are separate. Import one photo for all fills both.", 261, 357, 483);
    }

    string OpenFile(string filter)
    {
        using (var d = new OpenFileDialog
        {
            Filter = filter,
            RestoreDirectory = true
        }

        )
            return d.ShowDialog(this) == DialogResult.OK ? d.FileName : null;
    }

    string Output(string filter, string name)
    {
        using (var d = new SaveFileDialog
        {
            Filter = filter,
            FileName = name,
            RestoreDirectory = true,
            OverwritePrompt = false
        }

        )
        {
            if (d.ShowDialog(this) != DialogResult.OK)
                return null;
            Res.Check(String.Equals(Path.GetExtension(name), Path.GetExtension(d.FileName), StringComparison.OrdinalIgnoreCase), "Keep the original file extension.");
            return d.FileName;
        }
    }

    void Import(int i)
    {
        var path = OpenFile("Pictures|*.png;*.jpg;*.jpeg;*.bmp;*.gif");
        if (path == null)
            return;
        using (var b = Image.FromFile(path))
            StageImage(i, b);
    }

    void StageImage(int i, Image b)
    {
        // Cache the two tiny, palette-mapped frames so the toggle works after the source file closes.
        var full = new Dictionary<int, byte[]>();
        var fill = new Dictionary<int, byte[]>();
        for (int k = 0; k < art.Length; k++)
            if (i < 0 || i == k)
            {
                bool hud = Studio.Hud(k);
                var frame = model.Frame(k, v);
                var palette = model.colors[hud ? 1 : 0];
                full[k] = Art.ConvertImage(frame, palette, b, hud, true);
                fill[k] = Art.ConvertImage(frame, palette, b, hud, false);
            }

        foreach (int k in full.Keys)
        {
            fitted[k] = full[k];
            cropped[k] = fill[k];
        }

        Mark();
        Preview();
    }

    void Export(int i)
    {
        var path = Output("PNG image|*.png", "pilot-" + v + "-" + new[] { "portrait", "mfd-hi", "mfd-lo", "strip-hi", "strip-lo", "loadout" }[i] + ".png");
        if (path != null)
            using (var stream = new MemoryStream())
            {
                art[i].Image.Save(stream, ImageFormat.Png);
                Archive.NewFile(path, stream.ToArray());
            }
    }

    void Preview()
    {
        for (int i = 0; i < art.Length; i++)
            SetPic(art[i], Art.Preview(images.ContainsKey(i) ? images[i] : model.Frame(i, v), model.colors[Studio.Hud(i) ? 1 : 0]));
        SetPic(head, new Bitmap(art[0].Image));
    }

    PictureBox waveform;
    void Wave(byte[] samples)
    {
        var b = new Bitmap(262, 38);
        using (var g = Graphics.FromImage(b))
        using (var pen = new Pen(mint))
        {
            g.Clear(bg);
            for (int i = 0; i < 262; i++)
            {
                int peak = 0;
                for (int k = i * samples.Length / 262; k < (i + 1) * samples.Length / 262; k++)
                    peak = Math.Max(peak, Math.Abs(samples[k] - 128));
                int h = peak * 18 / 128;
                g.DrawLine(pen, i, 19 - h, i, 19 + h + 1);
            }
        }

        SetPic(waveform, b);
    }

    void Voices()
    {
        var p = pages[2];
        bankInfo = L(p, "", 22, 12, 708, 45, 15, true);
        bankInfo.ForeColor = mint;
        L(p, "COPY A VOICE BANK", 22, 75, 450, 24, 14, true);
        donor = C(p, 22, 109, 408);
        B(p, "Copy all lines", 445, 106, 130, CopyBank);
        B(p, "Import folder", 585, 106, 132, ImportFolder);
        L(p, "Copy another pilot’s voice or import numbered WAVs (001.wav to 265.wav).", 22, 147, 703);
        L(p, "INDIVIDUAL TRANSMISSIONS", 22, 194, 450, 24, 14, true);
        waveform = Pic(p, 455, 222, 262, 38);
        line = C(p, 22, 228, 230);
        line.SelectedIndexChanged += delegate
        {
            ShowLength();
        };
        length = L(p, "", 268, 216, 182, 49);
        B(p, "▶   Play", 22, 276, 130, () =>
        {
            player.Stop();
            player.Stream = new MemoryStream(Audio.Wav(Playable()));
            player.Play();
        });
        B(p, "Stop", 162, 276, 106, () => player.Stop());
        B(p, "Replace WAV", 278, 276, 162, ReplaceWave);
        B(p, "Export WAV", 450, 276, 159, () =>
        {
            byte[] b = Audio.Wav(Current());
            var path = Output("Wave audio|*.wav", "voice-" + v + "-line-" + (line.SelectedIndex + 1) + ".wav");
            if (path != null)
                Archive.NewFile(path, b);
        });
        L(p, "Use mono or stereo PCM WAV up to 30 seconds. Very short entries may be silent placeholders.", 22, 335, 710, 38);
    }

    int LineId()
    {
        Res.Check(voice != null && line.SelectedIndex >= 0, "Select a radio line first.");
        return voice.Ids[line.SelectedIndex];
    }

    byte[] Current()
    {
        return Audio.Samples(voice == null ? new byte[0] : voice.Raw(LineId()));
    }

    void ShowLength()
    {
        if (voice != null && line.SelectedIndex >= 0)
        {
            var a = Current();
            Wave(a);
            length.Text = a.Length == 0 ? "Empty placeholder" : (a.Length / 11025.0).ToString("0.00") + " seconds\n" + a.Length + " samples";
        }
        else
        {
            length.Text = "";
            Wave(new byte[0]);
        }
    }

    byte[] Playable()
    {
        var a = Current();
        Res.Check(a.Length > 0, "Empty placeholder. Select another line or import WAV.");
        return a;
    }

    void ReplaceWave()
    {
        int id = LineId();
        var file = OpenFile("PCM wave audio|*.wav");
        if (file == null)
            return;
        var a = Audio.ReadWave(File.ReadAllBytes(file));
        voice.Put(id, Audio.Voc(voice.Raw(id), a));
        voiceDirty = true;
        Mark();
        ShowLength();
    }

    void ImportFolder()
    {
        if (voice == null)
            return;
        using (var d = new FolderBrowserDialog
        {
            Description = "Select a folder of numbered WAVs, 001.wav through 265.wav. Missing files leave lines unchanged."
        }

        )
        {
            if (d.ShowDialog(this) != DialogResult.OK)
                return;
            var staged = new Dictionary<int, byte[]>();
            var ids = voice.Ids;
            for (int i = 0; i < ids.Length; i++)
            {
                string path = Path.Combine(d.SelectedPath, (i + 1).ToString("000") + ".wav");
                if (File.Exists(path))
                    staged.Add(ids[i], Audio.Voc(voice.Raw(ids[i]), Audio.ReadWave(File.ReadAllBytes(path))));
            }

            Res.Check(staged.Count > 0, "No numbered files found. Use 001.wav, 002.wav and so on.");
            if (!Confirm("Replace " + staged.Count + " matching lines in the current voice?"))
                return;
            foreach (var pair in staged)
                voice.Put(pair.Key, pair.Value);
            voiceDirty = true;
            Mark();
            ShowLength();
        }
    }

    void CopyBank()
    {
        int bank = donor.SelectedIndex + 1;
        Res.Check(voice != null && donor.SelectedIndex >= 0, "Select a bank first.");
        var other = model.ws.Read(Audio.FileName(bank));
        var ids = voice.Ids;
        var source = other.Ids;
        Res.Check(ids.Length == source.Length && ids.Select(id => id - ids[0]).SequenceEqual(source.Select(id => id - source[0])), "Line IDs differ.");
        if (!Confirm("Replace all staged radio lines with the selected voice? This includes silent entries."))
            return;
        for (int i = 0; i < ids.Length; i++)
            voice.Put(ids[i], other.Raw(source[i]));
        voiceDirty = true;
        Mark();
        ShowLength();
    }

    void LoadVoice()
    {
        voice = profile >= 0 && File.Exists(ExtraPilot.Radio(workspace, profile)) ? new Res(ExtraPilot.Radio(workspace, profile)) : model.Voice(v);
        var ids = voice.Ids;
        line.BeginUpdate();
        line.Items.Clear();
        for (int i = 0; i < ids.Length; i++)
            line.Items.Add("Line " + (i + 1).ToString("000") + "    /    ID " + ids[i]);
        line.EndUpdate();
        line.SelectedIndex = 0;
        donor.SelectedIndex = Audio.Bank(v) - 1;
    }

    void Reload(int pilot)
    {
        var next = new Studio(workspace);
        busy = true;
        model = next;
        list.BeginUpdate();
        list.Items.Clear();
        donor.Items.Clear();
        for (int i = 0; i < 33; i++)
            list.Items.Add(model.Name(i));
        list.EndUpdate();
        for (int i = 1; i <= 18; i++)
            donor.Items.Add(i.ToString("00") + "    " + (i == 16 ? "Shared pilots 24–31" : i == 17 ? "Shared pilots 16–23" : model.Name(i == 18 ? 32 : i)));
        role.Items.Clear();
        role.Items.AddRange(model.roles);
        clan.Items.Clear();
        clan.Items.AddRange(model.clans);
        list.SelectedIndex = pilot;
        SelectPilot(pilot);
    }

    void SelectPilot(int pilot)
    {
        busy = true;
        player.Stop();
        v = pilot;
        profile = -1;
        undoButton.Enabled = true;
        apply.Text = "Export pilot to mod";
        list.Invalidate();
        voice = null;
        voiceDirty = false;
        fitted.Clear();
        cropped.Clear();
        title.Text = model.Name(v);
        for (int i = 0; i < fields.Length; i++)
            fields[i].Text = Studio.TextOf(model.names[Studio.Bases[i] + v]);
        fields[1].Enabled = v < 32;
        if (v == 32)
            fields[1].Text = "";
        bio.Enabled = v < 32;
        bio.Text = v < 32 ? Studio.TextOf(model.bios[121 + v]).Replace("\n", "\r\n") : "No dossier entry for this special pilot.";
        for (int i = 0; i < 3; i++)
        {
            nums[i].Enabled = v < 32;
            nums[i].Value = v < 32 ? model.stats[0][3 * v + i] : 0;
        }

        role.SelectedIndex = model.records[Math.Min(v, 31)][3];
        clan.SelectedIndex = model.records[Math.Min(v, 31)][4];
        for (int i = 5; i < 10; i++)
            nums[i].Value = model.records[Math.Min(v, 31)][8 + i];
        skillNote.Text = v < 16 ? "Skills use 0–10. Weapon affects combat. Proficiency % appears in the dossier." : "Replacement pilots inherit role and skills when recruited.";
        if (v == 32)
            skillNote.Text = "Special radio slot. Campaign attributes are unavailable.";
        UpdateSkills();
        Preview();
        pages[2].Enabled = v > 0;
        bankInfo.Text = v == 0 ? "The player has no squad chatter bank." : v >= 16 && v < 32 ? "Shared voice   /   Changes affect every pilot in slots " + (v < 24 ? "16–23" : "24–31") + "." : "Squad radio   /   " + Audio.FileName(Audio.Bank(v));
        line.Items.Clear();
        donor.SelectedIndex = -1;
        ShowLength();
        if (v > 0 && pages[2].Visible)
            Safe(LoadVoice);
        dirty = false;
        busy = false;
        status.Text = "Export to    /    " + Path.GetFileName(workspace.mod);
        status.ForeColor = dim;
    }

    void UpdateSkills()
    {
        bool enabled = v < 16;
        role.Enabled = clan.Enabled = enabled;
        for (int i = 5; i < 10; i++)
            nums[i].Enabled = enabled;
    }

    void Apply()
    {
        if (profile >= 0)
        {
            SavePilot(false);
            return;
        }

        var values = nums.Select(n => n == null ? 0 : (int)n.Value).ToArray();
        values[3] = role.SelectedIndex;
        values[4] = clan.SelectedIndex;
        var names = fields.Select(f => f.Text).ToArray();
        Res.Check(v >= 16 || role.SelectedIndex > 0, "Choose one of the five squad specialties.");
        Res.Check(names[0].Trim().Length > 0 && names[3].Trim().Length > 0, "Provide a full name and an MFD name.");
        var text = bio.Text.Replace("\r", "");
        Res.Check(!names.Any(n => n.Contains("%")), "Remove % signs from names to avoid DOS format codes.");
        model.Prepare(v, names, text, values, images, voiceDirty ? voice : null);
        if (model.changes.Count == 0)
        {
            status.Text = "No changes to apply.";
            return;
        }

        if (!Confirm("Close the game before applying changes.\n\n" + model.ws.dest + "\n\n" + string.Join("\n", model.changes.Keys) + (voiceDirty && v >= 16 && v < 32 ? "\n\n" + bankInfo.Text : "") + "\n\nApply these changes with undo history?"))
            return;
        model.ws.Commit(model.changes, model.originals);
        Reload(v);
        status.Text = "Applied   /   " + model.Name(v) + "   •   Undo available";
        status.ForeColor = mint;
    }

    void Undo()
    {
        string dir = model.ws.Latest();
        Res.Check(dir != null, "No history for this target.");
        if (!LeavePilot() || !Confirm("Close the game first. Undo the last apply to " + workspace.dest + "?\n\n" + string.Join("\n", File.ReadAllLines(dir + "/manifest").Select(x => x.Split('|')[0]))))
            return;
        model.ws.Undo();
        Reload(v);
        status.Text = "Previous files restored.";
    }
}
