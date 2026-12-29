using System;
using System.IO;
using System.Drawing;
using System.Linq;
using System.Windows.Forms;
using System.Text;

class ExtraPilot
{
    public string[] Names = new string[7];
    public byte[] Values;
    public byte[][] Frames = new byte[6][];
    public string Bio;
    public static string Radio(Workspace w, int n)
    {
        return Path.Combine(w.dest, "SPEECH", "KP" + (n + 1).ToString("00") + ".RES");
    }

    public static byte[] RadioBytes(Res voice)
    {
        var ids = voice.Ids;
        Res.Check(ids.Length == 265 && ids.Select((a, i) => a == ids[0] + i).All(b => b), "Use a full 265-line squad radio bank.");
        return voice.Build();
    }

    public byte[] Encode()
    {
        Res.Check(Names[0].Trim() != "" && Names[3].Trim() != "", "Fill in the full name and MFD name.");
        using (var m = new MemoryStream())
        using (var w = new BinaryWriter(m))
        {
            w.Write(Encoding.ASCII.GetBytes("KPL1"));
            w.Write(Values);
            foreach (var name in Names)
                w.Write(ToolPanel.Fixed(name, 64));
            foreach (var frame in Frames)
            {
                var head = Res.Cut(frame, 0, 28);
                head[4] = 2;
                Array.Clear(head, 0, 4);
                Array.Clear(head, 24, 4);
                w.Write(head);
                w.Write(Art.Pixels(frame));
            }

            w.Write(Studio.Bytes(Bio));
            return m.ToArray();
        }
    }

    public static ExtraPilot Read(string path)
    {
        var b = File.ReadAllBytes(path);
        Res.Check(Encoding.ASCII.GetString(b, 0, 4) == "KPL1", "Invalid pilot.");
        var p = new ExtraPilot
        {
            Values = Res.Cut(b, 4, 10)
        };
        for (int i = 0; i < 7; i++)
            p.Names[i] = Studio.TextOf(Res.Cut(b, 14 + 64 * i, 64));
        int offset = 462;
        for (int i = 0; i < 6; i++)
        {
            int size = checked(28 + Res.U(b, offset + 8) * Res.U(b, offset + 10));
            p.Frames[i] = Res.Cut(b, offset, size);
            Art.Pixels(p.Frames[i]);
            offset += size;
        }

        p.Bio = Studio.TextOf(Res.Cut(b, offset, b.Length - offset));
        return p;
    }
}

class PilotPicker : ToolPanel
{
    public int Pick;
    public PilotPicker(Workspace w) : base("Additional pilots", 452, 421)
    {
        var list = Put(new ListBox { IntegralHeight = false, BackColor = PanelColor, ForeColor = Light }, 20, 20, 409, 220);
        foreach (var i in Enumerable.Range(0, 8))
        {
            var path = Slot(w, true, i);
            list.Items.Add((i + 1).ToString("00") + "   " + (File.Exists(path) ? ExtraPilot.Read(path).Names[0] : "Empty"));
        }

        LabelAt("Select an added pilot to edit. Profiles include names, portraits, skill and radio. The campaign position supplies specialty and history. Reserve positions share their usual radio.", 15, 246, 420, 96);
        Put(ActionButton("Open pilot", () =>
        {
            Pick = list.SelectedIndex;
            Res.Check(Pick >= 0 && File.Exists(Slot(w, true, Pick)), "Select an existing profile. Use + Add pilot to create one.");
            DialogResult = DialogResult.OK;
        }, 145, true), 280, 363, 145);
        Put(ActionButton("Remove", () =>
        {
            int n = list.SelectedIndex;
            if (n < 0)
                return;
            string file = Slot(w, true, n);
            if (File.Exists(file) && Yes("Move this profile to the backup folder?"))
            {
                var bank = ExtraPilot.Radio(w, n);
                if (File.Exists(bank))
                    ToolPanel.Retire(w, bank);
                ToolPanel.Retire(w, file);
                list.Items[n] = (n + 1).ToString("00") + "   Empty";
            }
        }), 20, 363, 125);
    }
}

partial class Window
{
    int profile = -1;
    Button apply, undoButton;
    void SavePilot(bool add)
    {
        int n = add ? Enumerable.Range(0, 8).Where(i => !File.Exists(ToolPanel.Slot(workspace, true, i)) && !File.Exists(ExtraPilot.Radio(workspace, i))).DefaultIfEmpty(-1).First() : profile;
        Res.Check(n >= 0, "Eight extra pilots are installed. Open an existing profile to update it.");
        var p = new ExtraPilot
        {
            Names = fields.Select(t => t.Text).ToArray(),
            Values = nums.Select(t => t == null ? (byte)0 : (byte)t.Value).ToArray(),
            Bio = bio.Text.Replace("\r", "")
        };
        p.Values[3] = (byte)role.SelectedIndex;
        p.Values[4] = (byte)clan.SelectedIndex;
        for (int i = 0; i < 6; i++)
            p.Frames[i] = images.ContainsKey(i) ? images[i] : model.Frame(i, v);
        var path = ToolPanel.Slot(workspace, true, n);
        var data = p.Encode();
        var source = voice;
        if (source == null && profile >= 0 && File.Exists(ExtraPilot.Radio(workspace, profile)))
            source = new Res(ExtraPilot.Radio(workspace, profile));
        if (source == null)
            source = model.Voice(v >= 1 && v <= 15 ? v : 1);
        string bank = ExtraPilot.Radio(workspace, n);
        byte[] speech = ExtraPilot.RadioBytes(source);
        if (!Confirm((add ? "Add " : "Update ") + p.Names[0] + " in " + Path.GetFileName(workspace.mod) + "?\n\nChoose this pilot in Mission Outfitting. Includes a private radio bank. Specialty and history follow the assigned squad slot. Reserve slots use shared voices."))
            return;
        if (add)
        {
            Workspace.CheckPath(path);
            Workspace.CheckPath(bank);
            Directory.CreateDirectory(Path.GetDirectoryName(path));
            Directory.CreateDirectory(Path.GetDirectoryName(bank));
            Archive.NewFile(bank, speech);
            try
            {
                Archive.NewFile(path, data);
            }
            catch
            {
                File.Delete(bank);
                throw;
            }
        }
        else
        {
            var previous = File.ReadAllBytes(path);
            ToolPanel.SaveAsset(workspace, path, data);
            try
            {
                if (voiceDirty || !File.Exists(bank))
                    ToolPanel.SaveAsset(workspace, bank, speech);
            }
            catch
            {
                Workspace.Write(path, previous);
                throw;
            }
        }

        LoadExtra(n);
    }

    void OpenPilot()
    {
        if (!LeavePilot())
            return;
        using (var f = new PilotPicker(workspace))
        {
            if (f.ShowDialog(this) == DialogResult.OK)
                LoadExtra(f.Pick);
            else if (profile >= 0 && !File.Exists(ToolPanel.Slot(workspace, true, profile)))
                Reload(1);
        }
    }

    internal void LoadExtra(int n)
    {
        var p = ExtraPilot.Read(ToolPanel.Slot(workspace, true, n));
        Page(0);
        Reload(1);
        busy = true;
        try
        {
            profile = n;
            undoButton.Enabled = false;
            title.Text = p.Names[0];
            for (int i = 0; i < 7; i++)
                fields[i].Text = p.Names[i];
            for (int i = 0; i < 10; i++)
                if (nums[i] != null)
                    nums[i].Value = p.Values[i];
            role.SelectedIndex = p.Values[3];
            clan.SelectedIndex = p.Values[4];
            bio.Text = p.Bio.Replace("\n", "\r\n");
            for (int i = 0; i < 6; i++)
                fitted[i] = cropped[i] = p.Frames[i];
            Preview();
            pages[2].Enabled = true;
            bankInfo.Text = "Extra pilot   /   " + Path.GetFileName(ExtraPilot.Radio(workspace, n)) + "   ·   Original squad slots 01–15";
            apply.Text = "Update added pilot";
            skillNote.Text = "Combat uses Weapon skill. Dossier fields stay in the profile.";
            skillNote.ForeColor = mint;
            status.Text = "EXTRA PILOT   /   " + (n + 1).ToString("00") + "   ·   " + Path.GetFileName(workspace.mod);
            list.SelectedIndex = -1;
            dirty = false;
        }
        finally
        {
            busy = false;
        }
    }
}

class VariantEditor : ToolPanel
{
    public static byte[] Encode(string name, int type, int[] v)
    {
        Res.Check(name.Trim() != "" && type >= 1 && type <= 17, "Name the weapon and choose its template.");
        using (var m = new MemoryStream())
        using (var w = new BinaryWriter(m))
        {
            w.Write(Encoding.ASCII.GetBytes("KWP1"));
            w.Write(Fixed(name, 32));
            w.Write((byte)type);
            w.Write((ushort)v[0]);
            w.Write((ushort)v[1]);
            w.Write((ushort)v[2]);
            w.Write((byte)v[3]);
            w.Write((byte)v[4]);
            return m.ToArray();
        }
    }

    public VariantEditor(Workspace ws, int initial) : base("Legacy variants   /   " + Path.GetFileName(ws.mod), 694, 540)
    {
        var records = ws.Data("SIM").Items(923);
        var names = ws.Data("GAME").Items(366);
        var types = Enumerable.Range(1, 17).Where(i => records[i][3] != 0 && i != 12).ToArray();
        var list = Put(new ListBox { BackColor = PanelColor, ForeColor = Light, IntegralHeight = false }, 20, 62, 230, 303);
        LabelAt("ADDITIONAL WEAPONS", 15, 16, 238);
        LabelAt("Name", 265, 16, 295);
        var name = Put(Input(""), 270, 60, 390);
        name.MaxLength = 31;
        LabelAt("Base weapon", 265, 99, 330);
        var basis = Choice(types.Select(t => Studio.TextOf(names[t])).ToArray(), 270, 139, 390);
        var values = new NumericUpDown[5];
        var labels = new[]
        {
            "Direct damage",
            "Range (×6 m)",
            "Fire delay (ms)",
            "Recoil",
            "Impact"
        };
        for (int j = 0; j < 5; j++)
        {
            LabelAt(labels[j], 265, 180 + j * 39, 239);
            values[j] = Number(552, 182 + j * 39, j == 1 || j == 2 ? 1 : 0, j >= 3 ? 255 : j == 1 ? 32767 : 65535, 1);
        }

        Action<byte[], int[]> fill = (b, offsets) =>
        {
            for (int j = 0; j < 5; j++)
                values[j].Value = Math.Max(values[j].Minimum, j < 3 ? Res.U(b, offsets[j]) : b[offsets[j]]);
        };
        Action reset = () =>
        {
            int t = types[basis.SelectedIndex];
            fill(records[t], new[] { 5, 14, 22, 31, 32 });
        };
        basis.SelectedIndexChanged += delegate
        {
            reset();
        };
        Action<int> refresh = i =>
        {
            list.Items.Clear();
            for (int j = 0; j < 8; j++)
            {
                string file = Slot(ws, false, j);
                list.Items.Add((j + 1).ToString("00") + "    " + (File.Exists(file) ? Studio.TextOf(Res.Cut(File.ReadAllBytes(file), 4, 32)) : "+ New weapon"));
            }

            list.SelectedIndex = i;
        };
        list.SelectedIndexChanged += delegate
        {
            Guard(() =>
            {
                if (list.SelectedIndex < 0)
                    return;
                string path = Slot(ws, false, list.SelectedIndex);
                if (!File.Exists(path))
                {
                    basis.SelectedIndex = Math.Max(0, Array.IndexOf(types, initial));
                    reset();
                    name.Text = "Custom " + Studio.TextOf(names[types[basis.SelectedIndex]]);
                    return;
                }

                var b = File.ReadAllBytes(path);
                if (b.Length >= 64)
                {
                    name.Text = "Open this slot in Weapon Studio";
                    return;
                }

                Res.Check(b.Length == 45 && Encoding.ASCII.GetString(b, 0, 4) == "KWP1" && types.Contains((int)b[36]), "Invalid weapon file.");
                basis.SelectedIndex = Array.IndexOf(types, (int)b[36]);
                name.Text = Studio.TextOf(Res.Cut(b, 4, 32));
                fill(b, new[] { 37, 39, 41, 43, 44 });
            });
        };
        LabelAt("Choose a free row to add a weapon. Select it on a stock suit in Mission Outfitting once its base is available. The base supplies the firing effect, sound and ammo.", 15, 382, 654, 77);
        Put(ActionButton("Save to mod", () =>
        {
            int i = list.SelectedIndex;
            string path = Slot(ws, false, i);
            Res.Check(!File.Exists(path) || new FileInfo(path).Length == 45, "Use Weapon Studio for this slot.");
            if (File.Exists(path) && !Yes("Back up and update this weapon?"))
                return;
            SaveAsset(ws, path, Encode(name.Text, types[basis.SelectedIndex], values.Select(n => (int)n.Value).ToArray()));
            refresh(i);
        }, 175, true), 485, 478, 175);
        Put(ActionButton("Remove", () =>
        {
            int i = list.SelectedIndex;
            string path = Slot(ws, false, i);
            Res.Check(!File.Exists(path) || new FileInfo(path).Length == 45, "Use Weapon Studio to remove this slot.");
            if (File.Exists(path) && Yes("Move this weapon to backups?"))
            {
                Retire(ws, path);
                refresh(i);
            }
        }), 20, 478, 119);
        refresh(Enumerable.Range(0, 8).FirstOrDefault(i => !File.Exists(Slot(ws, false, i))));
    }
}
