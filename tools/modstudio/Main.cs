using System;
using System.IO;
using System.Linq;
using System.Drawing;
using System.Drawing.Imaging;
using System.Media;
using System.Windows.Forms;
using System.Collections.Generic;
using System.Text;

partial class MainWindow : StudioForm
{
    Workspace ws;
    Archive archive;
    ListBox files = List(), ids = List();
    TextBox filter = Input(""), info = Input("");
    Label title = Caption("Mod Studio", true), status = Caption(""), details = Caption("", true);
    ComboBox items = Combo(), planet = Combo();
    FlowLayoutPanel actions = Bar();
    Panel viewport = new Panel
    {
        Dock = DockStyle.Fill,
        BackColor = PanelColor
    };
    PictureBox image = new PictureBox
    {
        Dock = DockStyle.Fill,
        SizeMode = PictureBoxSizeMode.Zoom
    };
    SoundPlayer sound = new SoundPlayer();
    Button apply, toggle;
    int id, index, angle;
    int[] shown;
    byte[][] parts;
    string[] names;
    bool busy;
    string home = AppDomain.CurrentDomain.BaseDirectory;
    string Mods
    {
        get
        {
            return Path.Combine(home, "Mods");
        }
    }

    string BackupDir
    {
        get
        {
            return ws == null ? Path.Combine(home, "ModStudio", "Backups") : ws.BackupRoot;
        }
    }

    static ListBox List()
    {
        return new ListBox
        {
            Dock = DockStyle.Fill,
            BackColor = PanelColor,
            ForeColor = Light,
            IntegralHeight = false,
            BorderStyle = BorderStyle.Fixed3D,
            HorizontalScrollbar = true
        };
    }

    static ComboBox Combo()
    {
        return new ComboBox
        {
            DropDownStyle = ComboBoxStyle.DropDownList,
            FlatStyle = FlatStyle.System,
            BackColor = ControlColor,
            ForeColor = Light
        };
    }

    static FlowLayoutPanel Bar()
    {
        return new FlowLayoutPanel
        {
            Dock = DockStyle.Fill,
            WrapContents = true,
            AutoScroll = true,
            Margin = Padding.Empty
        };
    }

    static TableLayoutPanel Grid(params int[] rows)
    {
        var p = new TableLayoutPanel
        {
            Dock = DockStyle.Fill,
            ColumnCount = 1,
            RowCount = rows.Length,
            Margin = Padding.Empty
        };
        p.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100));
        foreach (int h in rows)
            p.RowStyles.Add(h > 0 ? new RowStyle(SizeType.Absolute, h) : new RowStyle(SizeType.Percent, 100));
        return p;
    }

    public MainWindow(string[] args)
    {
        Text = "Kentavra Mod Studio";
        ClientSize = new Size(1240, 750);
        MinimumSize = new Size(1190, 680);
        Padding = new Padding(6);
        var layout = Grid(42, 43, 0, 34);
        Controls.Add(layout);
        var top = Bar();
        layout.Controls.Add(top);
        title.Dock = DockStyle.None;
        title.Width = 113;
        title.Height = 34;
        title.Font = new Font("Segoe UI", 10, FontStyle.Bold);
        top.Controls.AddRange(new Control[] { title, ActionButton("Connect game", Connect, 116), ActionButton("Open .RES", Loose), ActionButton("Pilot Studio", Pilot, 103), ActionButton("PBA pose editor", () =>
        {
            using (var f = new PoseEditor(ws, archive))
                f.ShowDialog(this);
        }, 135, true), ActionButton("Suit setup", () =>
        {
            if (Connected())
                using (var editor = new SuitEditor(ws))
                    editor.ShowDialog(this);
        }, 103), ActionButton("Back up", Backup, 86), ActionButton("Restore", Restore, 84), ActionButton("Save copy", SaveCopy), apply = ActionButton("Export to mod", Apply, 131, true) });
        var summary = new Panel
        {
            Dock = DockStyle.Fill
        };
        toggle = ActionButton("Activate mod", ToggleMod, 132);
        toggle.Dock = DockStyle.Right;
        var tracks = ActionButton("Music tracks", () =>
        {
            if (ws == null)
                Connect();
            if (ws != null)
                using (var t = new Tracks(ws))
                    t.ShowDialog(this);
        }, 125);
        tracks.Dock = DockStyle.Right;
        summary.Controls.Add(details);
        foreach (var b in new[]
        {
            ActionButton("+ Add", AddContent, 82, true),
            ActionButton("Menus", Menus, 83),
            ActionButton("Suit art", SuitArt, 88),
            ActionButton("Weapons", Weapons, 97),
            ActionButton("Projectiles", () =>
            {
                if (Connected())
                    using (var editor = new ProjectileEditor(ws))
                        editor.ShowDialog(this);
            }, 109)
        }

        )
        {
            b.Dock = DockStyle.Right;
            summary.Controls.Add(b);
        }

        summary.Controls.Add(tracks);
        summary.Controls.Add(toggle);
        layout.Controls.Add(summary);
        InstallMenus(top, summary);
        status.BorderStyle = BorderStyle.Fixed3D;
        var body = Grid(0);
        body.ColumnCount = 3;
        body.ColumnStyles.Clear();
        body.ColumnStyles.Add(new ColumnStyle(SizeType.Absolute, 211));
        body.ColumnStyles.Add(new ColumnStyle(SizeType.Absolute, 276));
        body.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100));
        layout.Controls.Add(body);
        layout.Controls.Add(status);
        var left = Grid(34, 0);
        left.Controls.Add(Caption("Archives (* mod override)", true));
        left.Controls.Add(files);
        var middle = Grid(34, 33, 0);
        middle.Controls.Add(Caption("Filter by resource name or ID", true));
        middle.Controls.Add(filter);
        middle.Controls.Add(ids);
        var right = Grid(40, 0, 120);
        body.Controls.Add(left, 0, 0);
        body.Controls.Add(middle, 1, 0);
        body.Controls.Add(right, 2, 0);
        var nav = Bar();
        items.Width = 324;
        planet.Width = 115;
        planet.Items.AddRange(Enumerable.Range(0, 5).Select(i => "Planet " + i).ToArray());
        planet.SelectedIndex = 0;
        nav.Controls.AddRange(new Control[] { ActionButton("◀", () => Step(-1), 43), items, ActionButton("▶", () => Step(1), 43), planet });
        right.Controls.Add(nav);
        right.Controls.Add(viewport);
        right.Controls.Add(actions);
        info.Multiline = true;
        info.ReadOnly = true;
        info.Font = new Font("Consolas", 10);
        info.BorderStyle = BorderStyle.Fixed3D;
        info.ScrollBars = ScrollBars.Both;
        info.BackColor = PanelColor;
        info.WordWrap = false;
        viewport.Controls.Add(info);
        viewport.Controls.Add(image);
        files.SelectedIndexChanged += delegate
        {
            if (!busy && files.SelectedIndex >= 0)
                Guard(SelectArchive);
        };
        filter.TextChanged += delegate
        {
            if (!busy)
                Guard(() => Filter(-1));
        };
        ids.SelectedIndexChanged += delegate
        {
            if (!busy && ids.SelectedIndex >= 0)
                Guard(() => SelectId(shown[ids.SelectedIndex], 0));
        };
        items.SelectedIndexChanged += delegate
        {
            if (!busy && items.SelectedIndex >= 0)
            {
                index = items.SelectedIndex;
                angle = 0;
                Guard(ShowItem);
            }
        };
        planet.SelectedIndexChanged += delegate
        {
            if (!busy && parts != null)
                Guard(ShowItem);
        };
        FormClosing += (s, e) =>
        {
            e.Cancel = !Discard();
            if (!e.Cancel)
                sound.Dispose();
        };
        apply.Enabled = false;
        info.Text = "\r\n   Connect game to browse TNOVA and your mod folder.\r\n\r\n   Open .RES to inspect a single archive.\r\n\r\n   The PBA pose editor works without a game installation.";
        image.Visible = false;
        Shown += delegate
        {
            Guard(() =>
            {
                if (args.Length >= 2)
                {
                    LoadWorkspace(new Workspace(args[0], args[1]));
                    if (args.Length == 3 && args[2] == "--suit")
                        using (var editor = new SuitEditor(ws)) editor.ShowDialog(this);
                    if (args.Length == 3 && args[2] == "--pose")
                        using (var editor = new PoseEditor(ws, archive)) editor.ShowDialog(this);
                }
                else if (args.Length == 1 && File.Exists(args[0]))
                    LoadArchive(new Archive(args[0], null));
                else
                {
                    var settings = Path.Combine(home, "ModStudio.paths");
                    if (File.Exists(settings))
                    {
                        var paths = File.ReadAllLines(settings);
                        if (paths.Length == 2 && Directory.Exists(paths[0]))
                            LoadWorkspace(new Workspace(paths[0], paths[1]));
                    }
                }
            });
        };
    }

    bool Discard()
    {
        return archive == null || archive.Dirty.Count == 0 || Yes("Discard all staged edits to " + archive.Name + "?");
    }

    void ToggleMod()
    {
        if (ws == null)
            Connect();
        if (ws == null)
            return;
        bool enable = !String.Equals(ws.ActiveMod, Path.GetFileName(ws.mod), StringComparison.OrdinalIgnoreCase);
        if (!Yes((enable ? "Activate " + ws.mod : "Disable resource overrides") + " on next launch?\n\nCurrent resource mod: " + ws.ActiveMod + "\nStaged edits must be exported first. PBA suits are selected in Mission Outfitting."))
            return;
        ws.Activate(enable);
        UpdateTitle();
    }

    void UpdateTitle()
    {
        toggle.Text = String.Equals(ws.ActiveMod, Path.GetFileName(ws.mod), StringComparison.OrdinalIgnoreCase) ? "Disable mod" : "Activate mod";
        Text = "Kentavra Mod Studio     /     " + ws.mod + "     /     Active resources  ·  " + ws.ActiveMod;
    }

    void Connect()
    {
        if (!Discard())
            return;
        using (var d = new Setup(ws == null ? "" : ws.root, ws == null ? Path.Combine(Mods, "Workshop") : ws.mod))
        {
            if (d.ShowDialog(this) != DialogResult.OK)
                return;
            LoadWorkspace(d.Result);
            File.WriteAllLines(Path.Combine(home, "ModStudio.paths"), new[] { ws.root, ws.mod });
        }
    }

    string selected;
    void LoadWorkspace(Workspace w, string preferred = "DATA\\RESSIM.RES")
    {
        Res.Check(File.Exists(Path.Combine(w.root, "DATA", "RESGAME.RES")), "Connect to TNOVA first.");
        var all = new SortedSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var root in new[]
        {
            w.root,
            w.dest
        }

        )
            foreach (var sub in new[]
            {
                "DATA",
                "SPEECH",
                "MAPS"
            }

            )
            {
                var folder = Path.Combine(root, sub);
                if (Directory.Exists(folder))
                    foreach (var f in Directory.GetFiles(folder, "*.res"))
                        all.Add(Path.Combine(sub, Path.GetFileName(f)));
            }

        ws = w;
        UpdateTitle();
        busy = true;
        files.Items.Clear();
        foreach (string rel in all)
            files.Items.Add((File.Exists(Path.Combine(ws.dest, rel)) ? "* " : "  ") + rel);
        files.SelectedIndex = Math.Max(0, all.ToList().FindIndex(x => String.Equals(x, preferred, StringComparison.OrdinalIgnoreCase)));
        busy = false;
        selected = null;
        archive = null;
        SelectArchive();
    }

    void SelectArchive()
    {
        string rel = files.SelectedItem.ToString().Substring(2);
        if (!Discard())
        {
            Reselect();
            return;
        }

        Archive next;
        try
        {
            next = new Archive(ws.Source(rel), Path.Combine(ws.dest, rel));
        }
        catch
        {
            Reselect();
            throw;
        }

        selected = files.SelectedItem.ToString();
        LoadArchive(next);
    }

    void Reselect()
    {
        busy = true;
        files.SelectedItem = selected;
        busy = false;
    }

    void Loose()
    {
        string path = OpenPath("Looking Glass archives|*.res;*.res.bak|All files|*.*");
        if (path == null || !Discard())
            return;
        var next = new Archive(path, null);
        if (ws != null)
        {
            foreach (var dir in new[]
            {
                "DATA",
                "SPEECH",
                "MAPS"
            }

            )
            {
                string rel = Path.Combine(dir, Path.GetFileName(path));
                if (!File.Exists(ws.Source(rel)))
                    continue;
                if (String.Equals(ws.Source(rel), path, StringComparison.OrdinalIgnoreCase))
                {
                    LoadWorkspace(ws, rel);
                    return;
                }
            }
        }

        selected = null;
        Reselect();
        LoadArchive(next);
    }

    void LoadArchive(Archive next)
    {
        archive = next;
        stagedOnly.Checked = false;
        busy = true;
        filter.Clear();
        if (next.Name.StartsWith("SKY") || next.Name.StartsWith("RESPLNT"))
        {
            int p = next.Name.FirstOrDefault(Char.IsDigit) - '0';
            if (p >= 0 && p <= 4)
                planet.SelectedIndex = p;
        }

        busy = false;
        Filter(next.Name == "RESSIM" ? 923 : -1);
        if (next.Name == "RESSIM" && items.Items.Count > 4)
            items.SelectedIndex = 4;
    }

    void Filter(int keep)
    {
        if (archive == null)
            return;
        Func<int, string> row = i => (archive.Dirty.Contains(i) ? "• " : "  ") + i + "   " + Catalog.Label(archive, i);
        shown = archive.FileData.Ids.OrderBy(i => i).Where(i => !stagedOnly.Checked || archive.Dirty.Contains(i)).Where(i => row(i).IndexOf(filter.Text, StringComparison.OrdinalIgnoreCase) >= 0).ToArray();
        busy = true;
        ids.BeginUpdate();
        ids.Items.Clear();
        ids.Items.AddRange(shown.Select(row).ToArray());
        ids.SelectedIndex = shown.Length == 0 ? -1 : Math.Max(0, Array.IndexOf(shown, keep));
        ids.EndUpdate();
        busy = false;
        if (shown.Length > 0)
            SelectId(shown[ids.SelectedIndex], keep == id ? index : 0);
        else
        {
            ClearView();
            items.Items.Clear();
            parts = null;
            details.Text = "No resources match the filter.";
            status.Text = archive.Dirty.Count + " staged resources";
            apply.Enabled = archive.Dirty.Count > 0 || archive.Target == null;
        }
    }

    ToolStripMenuItem stagedOnly = new ToolStripMenuItem("Show staged changes only")
    {
        CheckOnClick = true
    };
    void InstallMenus(Control top, Control summary)
    {
        var bar = new MenuStrip
        {
            RenderMode = ToolStripRenderMode.System
        };
        var file = new ToolStripMenuItem("&File");
        var edit = new ToolStripMenuItem("&Edit");
        var tools = new ToolStripMenuItem("&Tools");
        bar.Items.AddRange(new ToolStripItem[] { file, edit, tools });
        MainMenuStrip = bar;
        Controls.Add(bar);
        Func<ToolStripMenuItem, string, Keys, Action, ToolStripMenuItem> add = (parent, label, keys, run) =>
        {
            var item = new ToolStripMenuItem(label, null, (s, e) => Guard(run))
            {
                ShortcutKeys = keys
            };
            parent.DropDownItems.Add(item);
            return item;
        };
        add(file, "Connect game...", Keys.Control | Keys.G, Connect);
        add(file, "Mod details...", Keys.None, () =>
        {
            if (ws == null) Connect();
            if (ws != null) using (var editor = new ModDetails(ws)) editor.ShowDialog(this);
        });
        add(file, "Open RES...", Keys.Control | Keys.O, Loose);
        add(file, "Export to mod...", Keys.Control | Keys.S, () => apply.PerformClick());
        add(file, "Save copy...", Keys.Control | Keys.Shift | Keys.S, SaveCopy);
        file.DropDownItems.Add(new ToolStripSeparator());
        add(file, "Back up archive", Keys.None, Backup);
        add(file, "Restore backup...", Keys.None, Restore);
        add(file, "Exit", Keys.None, Close);
        var undo = add(edit, "Undo", Keys.None, () =>
        {
            if (archive != null && archive.CanUndo)
            {
                archive.History(true);
                Filter(id);
            }
        });
        var redo = add(edit, "Redo", Keys.None, () =>
        {
            if (archive != null && archive.CanRedo)
            {
                archive.History(false);
                Filter(id);
            }
        });
        undo.ShortcutKeyDisplayString = "Ctrl+Z";
        redo.ShortcutKeyDisplayString = "Ctrl+Y";
        edit.DropDownOpening += delegate
        {
            undo.Enabled = archive != null && archive.CanUndo;
            redo.Enabled = archive != null && archive.CanRedo;
        };
        add(edit, "Find resource", Keys.Control | Keys.F, () =>
        {
            filter.Focus();
            filter.SelectAll();
        });
        add(edit, "Clear filter", Keys.Control | Keys.L, () =>
        {
            stagedOnly.Checked = false;
            filter.Clear();
        });
        edit.DropDownItems.Add(stagedOnly);
        stagedOnly.CheckedChanged += delegate
        {
            Guard(() => Filter(id));
        };
        foreach (var button in top.Controls.OfType<Button>().Skip(2).Take(3).Concat(summary.Controls.OfType<Button>().Where(b => b != toggle)))
        {
            var b = button;
            add(tools, b.Text, Keys.None, () => b.PerformClick());
        }

        add(tools, "Multiplayer defaults...", Keys.None, () =>
        {
            if (ws == null) Connect();
            if (ws != null) using (var editor = new MultiplayerEditor(ws)) editor.ShowDialog(this);
        });

        ids.DoubleClick += delegate
        {
            var first = actions.Controls.OfType<Button>().FirstOrDefault(b => b.Text.StartsWith("Edit"));
            if (first != null)
                first.PerformClick();
        };
    }

    protected override bool ProcessCmdKey(ref Message msg, Keys k)
    {
        if (!filter.Focused && archive != null && (k == (Keys.Control | Keys.Z) || k == (Keys.Control | Keys.Y)))
        {
            Guard(() =>
            {
                archive.History(k == (Keys.Control | Keys.Z));
                Filter(id);
            });
            return true;
        }

        return base.ProcessCmdKey(ref msg, k);
    }

    void ClearView()
    {
        sound.Stop();
        image.Visible = false;
        if (image.Image != null)
        {
            image.Image.Dispose();
            image.Image = null;
        }

        info.Visible = true;
        info.Clear();
        info.WordWrap = false;
        while (actions.Controls.Count > 0)
            actions.Controls[0].Dispose();
    }

    void SelectId(int next, int item)
    {
        ClearView();
        parts = null;
        items.Items.Clear();
        id = next;
        angle = 0;
        details.Text = archive.PathName + "    /    " + id;
        parts = archive.Read(id);
        names = Catalog.Names(archive, ws, id, parts);
        busy = true;
        items.BeginUpdate();
        for (int i = 0; i < parts.Length; i++)
            items.Items.Add(i.ToString("000") + "     " + names[i]);
        index = items.SelectedIndex = Math.Min(item, parts.Length - 1);
        items.EndUpdate();
        busy = false;
        if (index >= 0)
            ShowItem();
    }

    void Step(int n)
    {
        if (items.Items.Count > 0)
            items.SelectedIndex = (index + n + items.Items.Count) % items.Items.Count;
    }

    void Command(string text, Action run, int width = 112, bool primary = false)
    {
        actions.Controls.Add(ActionButton(text, run, width, primary));
    }

    void Display(Bitmap b)
    {
        info.Visible = false;
        image.Visible = true;
        image.Image = b;
    }

    void Stage(byte[] data)
    {
        int prev = angle;
        archive.Replace(id, index, data);
        Filter(id);
        if (prev != 0)
        {
            angle = prev;
            ShowItem();
        }
    }

    void EditData(List<Field> fields, bool text, string help)
    {
        using (var f = new Edit(Catalog.Label(archive, id) + "    /    " + id + "." + index, parts[index], fields, text, help))
            if (f.ShowDialog(this) == DialogResult.OK)
                Stage(f.Result);
    }

    void ShowItem()
    {
        ClearView();
        byte[] b = parts[index];
        int kind = archive.FileData.Kind(id);
        string basename = archive.Name + "-" + id + "-" + index;
        details.Text = archive.Name + "    /    " + Catalog.Label(archive, id) + "    ·    " + id + ":" + index + "    ·    " + b.Length.ToString("N0") + " bytes    ·    Type " + kind + "    ·    Flags " + archive.FileData.Flags(id);
        status.Text = archive.Dirty.Count + " staged resources     /     " + archive.PathName;
        apply.Enabled = archive.Dirty.Count > 0 || archive.Target == null;
        info.Text = Hex(b);
        try
        {
            if (kind == 2 || Catalog.Suit(archive, id) && b.Length > 32 || archive.Name.StartsWith("RESPLNT") && (id == 48 || id == 49))
            {
                var pal = new PaletteSet(ws, archive, planet.SelectedIndex);
                var pic = new Picture(archive, id, index, b, angle, pal);
                details.Text += "    ·    " + pic.Width + " × " + pic.Height + "    ·    " + pal.Label;
                Display(pic.Render(pal.Colors));
                if (pic.Angles > 1)
                {
                    details.Text += "    ·    Angle " + angle;
                    Command("Angle ◀", () =>
                    {
                        angle = (angle + pic.Angles - 1) % pic.Angles;
                        ShowItem();
                    }, 90);
                    Command("Angle ▶", () =>
                    {
                        angle = (angle + 1) % pic.Angles;
                        ShowItem();
                    }, 90);
                }

                Command("Edit pixels", () =>
                {
                    using (var editor = new PixelEditor(image.Image, pic.Transparent))
                        if (editor.ShowDialog(this) == DialogResult.OK)
                            Stage(pic.Import(editor.Pixels, pal.Colors));
                });
                Command("Import PNG", () =>
                {
                    string path = OpenPath("PNG image|*.png");
                    if (path == null)
                        return;
                    using (var bitmap = new Bitmap(path))
                        Stage(pic.Import(bitmap, pal.Colors));
                }, 117, true);
                Command("Export PNG", () =>
                {
                    using (var m = new MemoryStream())
                    {
                        image.Image.Save(m, ImageFormat.Png);
                        Export("PNG image|*.png", basename + "-" + angle + ".png", m.ToArray());
                    }
                });
            }
            else if (Catalog.Model(archive, id))
            {
                var model = new Model(b);
                details.Text += "    ·    " + model.Summary;
                Display(model.Render(angle + 25));
                Command("Edit points...", () =>
                {
                    using (var editor = new PointEditor(b, model))
                        if (editor.ShowDialog(this) == DialogResult.OK)
                            Stage(editor.Result);
                });
                Command("Export OBJ...", () => Export("Wavefront OBJ|*.obj", basename + ".obj", model.Obj()));
                Command("Turn left", () =>
                {
                    angle -= 15;
                    ShowItem();
                });
                Command("Turn right", () =>
                {
                    angle += 15;
                    ShowItem();
                });
                if (model.Textures.Count > 0)
                    Command("Texture links", () => TextureLinks(model, b), 125, true);
            }
            else if (kind == 1)
            {
                info.Text = Studio.TextOf(b).Replace("\n", "\r\n");
                info.WordWrap = true;
                Command("Edit text", () => EditData(null, true, "DOS CP437    /    Up to " + (b.Length - 1) + " characters. Keep format codes in order."), 107, true);
            }
            else if (kind == 7)
            {
                var pcm = Audio.Samples(b);
                int rate = Audio.Rate(b);
                var wav = Audio.Wav(pcm, rate);
                info.Text = "  VOC    /    " + rate + " Hz    ·    " + (pcm.Length / (double)rate).ToString("0.00") + " s\r\n\r\n" + Hex(b);
                Command("Play", () =>
                {
                    sound.Stop();
                    sound.Stream = new MemoryStream(wav);
                    sound.Play();
                }, 78);
                Command("Stop", () => sound.Stop(), 75);
                Command("Import WAV", () =>
                {
                    var path = OpenPath("PCM wave|*.wav");
                    if (path != null)
                        Stage(Audio.Voc(b, Audio.ReadWave(File.ReadAllBytes(path))));
                }, 119, true);
                Command("Export WAV", () => Export("Wave|*.wav", basename + ".wav", wav));
            }
            else
            {
                var fields = Catalog.Fields(archive, id, index, b);
                if (fields.Count > 0)
                {
                    string note = id == 923 ? "Blast record 924:" + b[7] + "    /    Range " + Res.U(b, 14) * 6 + " m" : "";
                    info.Text = "\r\n  " + names[index] + "   " + note + "\r\n\r\n" + string.Join("\r\n", fields.Select(f => "  " + f.Name.PadRight(24) + f.Get(b) + (f.Bytes == 4 ? "   (" + (f.Get(b) / 65536.0).ToString("0.####") + ")" : ""))) + "\r\n\r\n" + Hex(b);
                    Command("Edit fields", () => EditData(fields, false, note + "   Values are stored as integers. 16.16 values use 65536 per unit."), 120, true);
                }
            }
        }
        catch (Exception e)
        {
            info.Text = e.Message + "\r\n\r\n" + Hex(b);
        }

        string ext = Catalog.Music(archive, id) ? "xmi" : kind == 7 ? "voc" : "bin";
        Command("Export raw", () => Export("Native data|*." + ext, basename + "." + ext, b));
        Command("Replace raw", () =>
        {
            var path = OpenPath("Native data|*.*");
            if (path == null)
                return;
            var data = File.ReadAllBytes(path);
            bool music = Catalog.Music(archive, id), model = Catalog.Model(archive, id);
            if (music)
                Res.Check(data.Length >= 16 && Encoding.ASCII.GetString(data, 0, 12).StartsWith("FORM") && Encoding.ASCII.GetString(data, 8, 4) == "XDIR", "Expected an XMIDI bank, not an audio track.");
            if (model)
                new Model(data);
            if (!music && !model)
                Res.Check(data.Length == b.Length, "Raw replacement must have the same byte count. Use a format-specific importer to resize.");
            if (Yes("Replace this item with native binary data? Invalid references or values can crash the game."))
                Stage(data);
        }, 121);
        if (b.Length <= 65536)
            Command("Edit hex", () => EditData(null, false, "Expert edit   /   " + b.Length + " bytes. Invalid data may crash the game."), 94);
        if (!info.Visible)
        {
            Button hex = null;
            hex = ActionButton("Hex view", () =>
            {
                image.Visible = !image.Visible;
                info.Visible = !image.Visible;
                hex.Text = image.Visible ? "Hex view" : "Preview";
            }, 94);
            actions.Controls.Add(hex);
        }
    }

    void TextureLinks(Model m, byte[] b)
    {
        var fields = new List<Field>();
        foreach (int pos in m.Textures)
        {
            fields.Add(new Field("Texture " + b[pos - 1] + " resource ID", pos + 2, 2));
            fields.Add(new Field("Frame", pos, 2));
        }

        using (var f = new Edit("Model texture links", b, fields, false, "Choose a type 2 bitmap ID and a zero-based frame in this archive."))
        {
            if (f.ShowDialog(this) != DialogResult.OK)
                return;
            foreach (int pos in m.Textures)
            {
                int rid = Res.U(f.Result, pos + 2);
                Res.Check(archive.FileData.Kind(rid) == 2 && Res.U(f.Result, pos) < archive.FileData.Items(rid).Length, "Invalid texture reference.");
            }

            Stage(f.Result);
        }
    }

    static string Hex(byte[] b)
    {
        var s = new StringBuilder();
        int end = Math.Min(8192, b.Length);
        for (int p = 0; p < end; p += 16)
        {
            var bytes = Res.Cut(b, p, Math.Min(16, end - p));
            s.AppendFormat(" {0:X6}   {1,-47}   ", p, BitConverter.ToString(bytes).Replace('-', ' '));
            foreach (byte c in bytes)
                s.Append(c >= 32 && c < 127 ? (char)c : '.');
            s.AppendLine();
        }

        if (b.Length > end)
            s.AppendLine(" Preview limited to 8192 bytes. Export includes the full item.");
        return s.ToString();
    }

    void Require()
    {
        Res.Check(archive != null, "Open a resource archive first.");
    }

    void Backup()
    {
        Require();
        status.Text = "Original backed up    /    " + archive.Backup(BackupDir);
    }

    void SaveCopy()
    {
        Require();
        Export("Resource archive|*.res", archive.Name + ".RES", archive.FileData.Build());
    }

    void Restore()
    {
        Require();
        var path = OpenPath("Archive backups|*.res.bak;*.res", BackupDir);
        if (path == null || !Discard())
            return;
        archive.Restore(path);
        filter.Text = "";
        Filter(id);
        status.Text = "Backup staged. Export to mod or save a new copy to finish.";
    }

    void Apply()
    {
        Require();
        if (archive.Target == null)
        {
            var loose = archive;
            var name = Path.GetFileName(loose.PathName);
            Res.Check(name.EndsWith(".res", StringComparison.OrdinalIgnoreCase) && !name.StartsWith("SAVE", StringComparison.OrdinalIgnoreCase) && !name.StartsWith("MSTAT", StringComparison.OrdinalIgnoreCase), "Use Save copy for saved games or backups.");
            if (ws == null)
            {
                using (var d = new Setup("", Path.Combine(Mods, "Workshop")))
                {
                    if (d.ShowDialog(this) != DialogResult.OK)
                        return;
                    ws = d.Result;
                    UpdateTitle();
                }
            }

            string dir = name.StartsWith("RESBRK", StringComparison.OrdinalIgnoreCase) ? "SPEECH" : name.StartsWith("MAP", StringComparison.OrdinalIgnoreCase) ? "MAPS" : "DATA";
            string relative = Path.Combine(dir, name);
            string target = Path.Combine(ws.dest, relative);
            Res.Check(!File.Exists(target), "This mod already has that archive. Open it from the list and use Restore to stage the other copy.");
            if (!Yes("Create " + target + " from this loose archive?"))
                return;
            Directory.CreateDirectory(Path.GetDirectoryName(target));
            ModDetails.Ensure(ws.mod);
            Archive.NewFile(target, loose.FileData.Build());
            LoadWorkspace(ws, relative);
            return;
        }

        if (!Yes("Close Kentavra first. Save " + archive.Dirty.Count + " edited resources to\n" + archive.Target + "?\n\nThe current archive will be backed up."))
            return;
        ModDetails.Ensure(ws.mod);
        var backup = archive.Apply(ws.BackupRoot);
        var rel = selected.Substring(2);
        int previous = id, item = index;
        LoadWorkspace(ws, rel);
        Filter(previous);
        if (item < items.Items.Count)
            items.SelectedIndex = item;
        status.Text = "Applied. Backup    /    " + backup;
    }

    void Pilot()
    {
        if (ws == null)
            Connect();
        if (ws == null || !Discard())
            return;
        using (var f = new Window(ws))
            f.ShowDialog(this);
        LoadWorkspace(ws, selected == null ? "DATA\\RESSIM.RES" : selected.Substring(2));
    }

    [STAThread]
    static void Main(string[] args)
    {
        Application.EnableVisualStyles();
        Application.SetCompatibleTextRenderingDefault(false);
        Application.Run(new MainWindow(args));
    }
}
