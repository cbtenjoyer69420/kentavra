using System;
using System.IO;
using System.Linq;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Text;
using System.Windows.Forms;

class Arsenal
{
    public static readonly string[] Presets =
    {
        "Orbital relay",
        "Scatter rifle",
        "Arc launcher",
        "Medic pulse",
        "Repair torch",
        "Pulse carbine"
    };
    public static readonly string[] Modes =
    {
        "Hitscan",
        "Moving projectile",
        "Orbital strike",
        "Self pulse"
    };
    public static readonly string[] Effects =
    {
        "Damage",
        "Heal HP",
        "Repair parts"
    };
    public static readonly string[] Filters =
    {
        "Everyone",
        "Squad only",
        "Outside squad"
    };
    public static readonly string[] Rounds =
    {
        "Sky lance",
        "Flechette",
        "Arc bomb",
        "Recovery wave",
        "Repair beam",
        "Ion bolt"
    };
    public static readonly int[][] Ammo =
    {
        new[]
        {
            2,
            0,
            180,
            200,
            0,
            20,
            1500,
            29,
            5,
            1,
            2,
            10
        },
        new[]
        {
            0,
            0,
            9,
            200,
            0,
            0,
            0,
            68,
            1,
            0,
            2,
            1
        },
        new[]
        {
            1,
            0,
            80,
            75,
            98,
            10,
            0,
            78,
            3,
            1,
            2,
            6
        },
        new[]
        {
            3,
            1,
            40,
            200,
            0,
            18,
            0,
            29,
            2,
            0,
            1,
            0
        },
        new[]
        {
            0,
            2,
            15,
            200,
            0,
            4,
            0,
            68,
            2,
            0,
            1,
            0
        },
        new[]
        {
            1,
            0,
            30,
            220,
            0,
            0,
            0,
            29,
            2,
            0,
            2,
            2
        }
    };
    public static int[] Launcher(int preset, int slot)
    {
        return new[]
        {
            slot + 1,
            preset == 1 ? 9 : 1,
            preset == 1 ? 45 : 0,
            new[]
            {
                900,
                120,
                250,
                18,
                60,
                420
            }[preset],
            new[]
            {
                4000,
                550,
                950,
                2000,
                240,
                160
            }[preset],
            0,
            preset == 1 ? 18 : 6,
            new[]
            {
                3,
                2,
                3,
                0,
                4,
                1
            }[preset],
            1,
            54,
            61,
            41,
            9,
            17
        };
    }

    public static string PathOf(Workspace w, bool ammo, int i)
    {
        Res.Check(i >= 0 && i < (ammo ? 32 : 8), "Choose a profile slot.");
        return ammo ? Path.Combine(w.dest, "Projectiles", (i + 1).ToString("00") + ".kpr") : ToolPanel.Slot(w, false, i);
    }

    public static int Free(Workspace w, bool ammo)
    {
        return Enumerable.Range(0, ammo ? 32 : 8).Where(i => !File.Exists(PathOf(w, ammo, i))).DefaultIfEmpty(-1).First();
    }

    public static string Title(string file)
    {
        if (!File.Exists(file))
            return "";
        var b = File.ReadAllBytes(file);
        return b.Length < 36 ? "[invalid]" : Studio.TextOf(Res.Cut(b, 4, 32));
    }

    public static int[] Decode(byte[] b, bool ammo)
    {
        int n = ammo ? 12 : 14;
        Res.Check(b.Length >= 36 + n * 2 && (Encoding.ASCII.GetString(b, 0, 4) == (ammo ? "KPR1" : "KWP2") || ammo && Encoding.ASCII.GetString(b, 0, 4) == "KPR2"), "Invalid profile format.");
        var v = Enumerable.Range(0, n).Select(i => (int)Res.U(b, 36 + i * 2)).ToArray();
        int[] min = ammo ? new[]
        {
            0,
            0,
            1,
            10,
            0,
            0,
            0,
            1,
            1,
            0,
            0,
            0
        }

        : new[]
        {
            1,
            1,
            0,
            1,
            20,
            0,
            0,
            0,
            0,
            0,
            0,
            5,
            0,
            0
        };
        int[] max = ammo ? new[]
        {
            3,
            2,
            32767,
            2000,
            1000,
            250,
            30000,
            255,
            8,
            1,
            2,
            100
        }

        : new[]
        {
            32,
            32,
            900,
            3000,
            60000,
            1000,
            100,
            17,
            1,
            99,
            99,
            100,
            100,
            100
        };
        Res.Check((ammo || b.Length >= 64 + v[8] * 160 * 96) && Enumerable.Range(0, n).All(i => v[i] >= min[i] && v[i] <= max[i]), "Invalid profile values or artwork.");
        if (ammo)
            RoundStyle.Read(b);
        else
            Motion.Read(b, v[8]);
        return v;
    }

    public static byte[] Encode(string name, bool ammo, int[] v, byte[] art = null, Motion motion = null)
    {
        Res.Check(!String.IsNullOrWhiteSpace(name), "Give this profile a name.");
        using (var m = new MemoryStream())
        using (var bw = new BinaryWriter(m))
        {
            bw.Write(Encoding.ASCII.GetBytes(ammo ? "KPR1" : "KWP2"));
            bw.Write(ToolPanel.Fixed(name.Trim(), 32));
            foreach (int n in v)
                bw.Write(checked((ushort)n));
            if (art != null)
                bw.Write(art);
            if (motion != null)
                motion.Write(bw);
            var b = m.ToArray();
            Decode(b, ammo);
            return b;
        }
    }

    public static string Users(Workspace w, int id, int except = -1)
    {
        return String.Join(", ", Enumerable.Range(0, 8).Where(i => i != except).Select(i => PathOf(w, false, i)).Where(File.Exists).Where(f =>
        {
            byte[] b = File.ReadAllBytes(f);
            return b.Length >= 64 && Encoding.ASCII.GetString(b, 0, 4) == "KWP2" && Res.U(b, 36) == id + 1;
        }).Select(Title));
    }

    // The two files are one edit. Validate both before writing and undo the
    // projectile write if the weapon cannot be committed.
    public static void SavePair(Workspace w, int slot, byte[] weapon, byte[] round, byte[] original)
    {
        int link = Decode(weapon, false)[0] - 1;
        string path = PathOf(w, true, link), target = PathOf(w, false, slot);
        Workspace.CheckPath(target);
        if (round == null)
        {
            Decode(File.ReadAllBytes(path), true);
            ToolPanel.SaveAsset(w, target, weapon);
            return;
        }

        Decode(round, true);
        Workspace.CheckPath(path);
        if (original == null)
        {
            Directory.CreateDirectory(Path.GetDirectoryName(path));
            Archive.NewFile(path, round);
        }
        else
        {
            Res.Check(File.Exists(path) && original.SequenceEqual(File.ReadAllBytes(path)), "The linked projectile changed on disk. Reload it before saving.");
            ToolPanel.SaveAsset(w, path, round);
        }

        try
        {
            ToolPanel.SaveAsset(w, target, weapon);
        }
        catch
        {
            if (File.Exists(path) && File.ReadAllBytes(path).SequenceEqual(round))
            {
                if (original == null)
                    File.Delete(path);
                else
                    Workspace.Write(path, original);
            }

            throw;
        }
    }

    public static Color[] Palette(Workspace w)
    {
        return Art.Palette(w.Data("HELMN"), 750, w.Data("PLNT0"));
    }

    public static byte[] Import(Image image, Color[] pal)
    {
        byte[] result = new byte[160 * 96];
        var choices = Enumerable.Range(1, 175).Where(i => pal[i].A != 0).ToArray();
        using (var b = new Bitmap(160, 96))
        {
            using (var g = Graphics.FromImage(b))
            {
                float ratio = Math.Min(160f / image.Width, 96f / image.Height);
                float width = image.Width * ratio, height = image.Height * ratio;
                g.DrawImage(image, (160 - width) / 2, 96 - height, width, height);
            }

            for (int i = 0; i < result.Length; i++)
            {
                Color c = b.GetPixel(i % 160, i / 160);
                if (c.A < 128)
                    continue;
                int best = int.MaxValue;
                foreach (int j in choices)
                {
                    Color p = pal[j];
                    int r = p.R - c.R, g = p.G - c.G, z = p.B - c.B;
                    int d = 2 * r * r + 3 * g * g + z * z;
                    if (d < best)
                    {
                        best = d;
                        result[i] = (byte)j;
                    }
                }
            }
        }

        return result;
    }

    public static byte[] DefaultArt(Color[] pal)
    {
        using (var b = new Bitmap(160, 96))
        using (var g = Graphics.FromImage(b))
        {
            g.FillPolygon(Brushes.Black, new[] { new Point(5, 9), new Point(32, 6), new Point(90, 27), new Point(147, 72), new Point(160, 96), new Point(57, 96), new Point(17, 39) });
            g.FillPolygon(Brushes.SlateGray, new[] { new Point(8, 12), new Point(31, 9), new Point(87, 29), new Point(66, 39) });
            g.FillPolygon(Brushes.DarkSlateGray, new[] { new Point(9, 14), new Point(66, 42), new Point(66, 66), new Point(18, 35) });
            for (int i = 0; i < 4; i++)
                g.FillRectangle(Brushes.Black, 25 + i * 8, 25 + i * 4, 4, 11);
            g.FillPolygon(Brushes.LightSlateGray, new[] { new Point(54, 40), new Point(87, 30), new Point(152, 84), new Point(101, 96) });
            g.FillPolygon(Brushes.DimGray, new[] { new Point(51, 43), new Point(98, 96), new Point(63, 96), new Point(48, 78) });
            g.FillRectangle(Brushes.Black, 65, 17, 27, 28);
            g.FillRectangle(Brushes.CadetBlue, 68, 20, 21, 19);
            g.FillRectangle(Brushes.Black, 71, 23, 15, 13);
            g.FillRectangle(Brushes.Cyan, 77, 28, 3, 3);
            g.FillPolygon(Brushes.Black, new[] { new Point(78, 51), new Point(98, 46), new Point(143, 85), new Point(115, 91) });
            for (int i = 0; i < 5; i++)
                g.FillRectangle(Brushes.Aquamarine, 88 + i * 6, 54 + i * 5, 10, 3);
            return Import(b, pal);
        }
    }

    public static Bitmap ImageOf(byte[] bytes, Color[] pal)
    {
        var b = new Bitmap(160, 96);
        for (int i = 0; i < bytes.Length; i++)
            if (bytes[i] != 0)
                b.SetPixel(i % 160, i / 160, pal[bytes[i]]);
        return b;
    }
}

abstract class ArsenalPanel : ToolPanel
{
    protected Workspace ws;
    protected ListBox list;
    protected TextBox title;
    protected Color[] palette;
    protected Label note;
    protected PictureBox screen;
    protected ComboBox preset;
    protected bool loading, dirty;
    int current = -1;
    bool ammo;
    protected abstract void LoadSlot(int id);
    protected abstract void ApplyPreset(int id);
    protected abstract void SaveSlot(int id);
    protected string FileFor(int i)
    {
        return Arsenal.PathOf(ws, ammo, i);
    }

    protected void RefreshList(int select)
    {
        loading = true;
        list.Items.Clear();
        for (int i = 0; i < (ammo ? 32 : 8); i++)
        {
            var path = FileFor(i);
            var label = File.Exists(path) ? Arsenal.Title(path) : "+ New " + (ammo ? "projectile" : "weapon");
            if (!ammo && File.Exists(path) && new FileInfo(path).Length == 45)
                label = "Legacy / " + label;
            list.Items.Add((i + 1).ToString("00") + "   " + label);
        }

        list.SelectedIndex = select;
        loading = false;
        SelectSlot(select);
    }

    void SelectSlot(int id)
    {
        if (loading || id < 0)
            return;
        loading = true;
        try
        {
            if (dirty && !Yes("Discard unsaved edits to this slot?"))
            {
                list.SelectedIndex = current;
                return;
            }

            current = id;
            dirty = false;
            LoadSlot(id);
        }
        finally
        {
            loading = false;
        }
    }

    protected void Changed(object sender, EventArgs e)
    {
        if (!loading)
            dirty = true;
        screen.Invalidate();
    }

    protected void Start(int id)
    {
        foreach (Control c in Controls)
        {
            if (c is NumericUpDown)
                ((NumericUpDown)c).ValueChanged += Changed;
            if (c is ComboBox && c != preset)
                ((ComboBox)c).SelectedIndexChanged += Changed;
            if (c is TextBox)
                c.TextChanged += Changed;
            if (c is CheckBox)
                ((CheckBox)c).CheckedChanged += Changed;
        }

        if (list != null)
            RefreshList(id >= 0 ? id : Math.Max(0, Arsenal.Free(ws, ammo)));
    }

    protected ArsenalPanel(Workspace w, bool isAmmo, bool draft = false) : base((isAmmo ? "Projectile Studio" : "Weapon Studio") + "   /   " + Path.GetFileName(w.mod), 986, 616)
    {
        ws = w;
        ammo = isAmmo;
        palette = Arsenal.Palette(w);
        if (!draft)
        {
            Put(Caption(ammo ? "PROJECTILES   /   32" : "WEAPONS   /   08", true), 12, 10, 222);
            list = Put(new ListBox { IntegralHeight = false, HorizontalScrollbar = true, BackColor = PanelColor, ForeColor = Light, BorderStyle = BorderStyle.Fixed3D }, 18, 54, 211, 474);
            list.SelectedIndexChanged += delegate
            {
                Guard(() => SelectSlot(list.SelectedIndex));
            };
        }

        LabelAt("Profile name", 246, 10, 300);
        title = Put(Input(""), 252, 54, 306);
        title.MaxLength = 31;
        LabelAt("Starter settings", 570, 10, 280);
        preset = Choice(ammo ? Arsenal.Rounds : Arsenal.Presets, 576, 54, 237);
        Put(ActionButton("Use preset", () =>
        {
            if (!dirty || Yes("Replace these unsaved settings?"))
            {
                ApplyPreset(preset.SelectedIndex);
                dirty = true;
            }
        }), 825, 51, 142);
        screen = Put(new PictureBox { BackColor = CanvasColor }, 639, 111, 328, 198);
        note = LabelAt("", 246, 467, 717, 76);
        if (draft)
            return;
        Put(ActionButton("Remove", () =>
        {
            int i = list.SelectedIndex;
            if (!File.Exists(FileFor(i)))
                return;
            var users = ammo ? Arsenal.Users(ws, i) : "";
            Res.Check(users == "", "First unlink this projectile from " + users + ".");
            if (!Yes("Move this profile to backups?"))
                return;
            Retire(ws, FileFor(i));
            dirty = false;
            RefreshList(i);
        }), 18, 560, 98);
        Put(ActionButton("Save as new", () =>
        {
            int free = Arsenal.Free(ws, ammo);
            Res.Check(free >= 0, "All slots are occupied.");
            SaveSlot(free);
            dirty = false;
            RefreshList(free);
            note.Text = "Saved a new profile in slot " + (free + 1) + ".";
        }), 120, 560, 109);
        Put(ActionButton("Save to mod", () =>
        {
            int i = list.SelectedIndex;
            if (File.Exists(FileFor(i)) && !Yes("Back up and update this profile in " + Path.GetFileName(ws.mod) + "?"))
                return;
            SaveSlot(i);
            dirty = false;
            RefreshList(i);
            note.Text = "Saved   /   " + FileFor(i);
        }, 164, true), 803, 560, 164);
        FormClosing += delegate (object sender, FormClosingEventArgs e)
        {
            if (dirty && !Yes("Close without saving your edits?"))
                e.Cancel = true;
        };
    }

    protected NumericUpDown Field(string label, int row, int min, int max, int value)
    {
        LabelAt(label, 246, 103 + row * 40, 222);
        return Number(503, 106 + row * 40, min, max, value);
    }

    protected ComboBox Drop(string label, int row, string[] data)
    {
        LabelAt(label, 246, 103 + row * 40, 142);
        return Choice(data, 399, 106 + row * 40, 204);
    }

    protected void Grid(Graphics g)
    {
        for (int x = 4; x < 328; x += 20)
            g.DrawLine(Pens.DarkSlateGray, x, 0, x, 198);
        for (int y = 9; y < 198; y += 20)
            g.DrawLine(Pens.DarkSlateGray, 0, y, 328, y);
    }
}
