using System;
using System.Linq;
using System.IO;
using System.Drawing;
using System.Collections.Generic;
using System.Windows.Forms;

class ToolPanel : StudioForm
{
    protected T Put<T>(T c, int x, int y, int w, int h = 34)
        where T : Control
    {
        c.Dock = DockStyle.None;
        c.SetBounds(x, y, w, h);
        Controls.Add(c);
        return c;
    }

    protected Label LabelAt(string s, int x, int y, int w, int h = 34)
    {
        return Put(Caption(s), x, y, w, h);
    }

    protected ComboBox Choice(string[] names, int x, int y, int w)
    {
        var c = Put(new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList }, x, y, w);
        c.Items.AddRange(names);
        c.SelectedIndex = 0;
        return c;
    }

    protected NumericUpDown Number(int x, int y, int min, int max, int value)
    {
        return Put(new NumericUpDown { Minimum = min, Maximum = max, Value = value }, x, y, 100);
    }

    protected ToolPanel(string title, int width, int height)
    {
        Text = title;
        ClientSize = new Size(width, height);
        FormBorderStyle = FormBorderStyle.FixedDialog;
        MaximizeBox = false;
    }

    public static string Slot(Workspace w, bool pilot, int i)
    {
        return Path.Combine(w.dest, pilot ? "Pilots" : "Weapons", (i + 1).ToString("00") + (pilot ? ".kpl" : ".kwp"));
    }

    public static void SaveAsset(Workspace w, string path, byte[] bytes)
    {
        Workspace.CheckPath(path);
        if (!String.Equals(path, Path.Combine(w.mod,"mod.json"), StringComparison.OrdinalIgnoreCase))
            ModDetails.Ensure(w.mod);
        if (File.Exists(path))
        {
            Workspace.CheckPath(w.BackupRoot);
            Directory.CreateDirectory(w.BackupRoot);
            string backup = Path.Combine(w.BackupRoot, Path.GetFileName(path) + "." + DateTime.Now.ToString("yyyyMMddHHmmssfffffff") + ".bak");
            Archive.NewFile(backup, File.ReadAllBytes(path));
        }

        Workspace.Write(path, bytes);
    }

    public static void Retire(Workspace w, string path)
    {
        Workspace.CheckPath(path);
        Workspace.CheckPath(w.BackupRoot);
        Directory.CreateDirectory(w.BackupRoot);
        var backup = Path.Combine(w.BackupRoot, Path.GetFileName(path) + "." + DateTime.Now.ToString("yyyyMMddHHmmssfffffff") + ".bak");
        Archive.NewFile(backup, File.ReadAllBytes(path));
        File.Delete(path);
    }

    public static byte[] Fixed(string s, int length)
    {
        Res.Check(!s.Contains("%") && !s.Any(Char.IsControl), "Use a single line without % signs.");
        byte[] b = Studio.Bytes(s);
        Res.Check(b.Length <= length, "Use up to " + (length - 1) + " DOS characters.");
        Array.Resize(ref b, length);
        return b;
    }
}

class CreateEntry : ToolPanel
{
    public int Next, Item;
    public CreateEntry(Archive archive, int id, int index, Workspace w) : base("Add to " + archive.Name, 585, 382)
    {
        var data = archive.FileData;
        bool table = (data.Flags(id) & 2) != 0;
        LabelAt("ADD RESOURCE    /    " + id + "." + index, 15, 9, 550);
        var options = new List<string>
        {
            "Duplicate resource with a new ID",
            "New binary resource from file",
            "New text table with one item"
        };
        if (table)
            options.Add("Append a copy of item " + index + " to " + id);
        var mode = Choice(options.ToArray(), 20, 55, 541);
        LabelAt("New resource ID", 15, 100, 190);
        var used = new HashSet<int>(data.Ids);
        if (w != null)
        {
            foreach (string root in new[]
            {
                w.root,
                w.dest
            }

            )
                foreach (string sub in new[]
                {
                    "DATA",
                    "MAPS",
                    "SPEECH"
                }

                )
                {
                    var path = Path.Combine(root, sub);
                    if (!Directory.Exists(path))
                        continue;
                    foreach (string file in Directory.GetFiles(path, "*.res"))
                    {
                        using (var f = File.OpenRead(file))
                        using (var r = new BinaryReader(f))
                        {
                            f.Position = 124;
                            int pos = r.ReadInt32();
                            if (pos < 128 || pos + 6L > f.Length)
                                continue;
                            f.Position = pos;
                            int n = r.ReadUInt16();
                            f.Position += 4;
                            for (int j = 0; j < n && f.Position + 10 <= f.Length; j++)
                            {
                                used.Add(r.ReadUInt16());
                                f.Position += 8;
                            }
                        }
                    }
                }
        }

        var free = Enumerable.Range(10000, 6000).FirstOrDefault(n => !used.Contains(n));
        var number = Number(222, 105, 10000, 15999, Math.Max(free, 10000));
        LabelAt("Binary type", 338, 100, 120);
        var kind = Number(460, 105, 0, 255, 0);
        kind.Enabled = false;
        var input = Put(Input("New text"), 20, 149, 541);
        input.Enabled = false;
        var about = LabelAt("", 15, 185, 549, 119);
        Action update = () =>
        {
            bool append = mode.SelectedIndex == 3;
            number.Enabled = !append;
            input.Enabled = mode.SelectedIndex == 2;
            kind.Enabled = mode.SelectedIndex == 1;
            about.Text = append ? "Existing item numbers stay in place. Edit the new item after appending. Fixed game tables can ignore extra rows. Use Weapons or Pilot Studio for selectable additions." : "Adds a new ID without changing the selected resource. The game needs a reference to use it. Use the dedicated tools for pilots, weapons, suit artwork or music.";
        };
        mode.SelectedIndexChanged += delegate
        {
            update();
        };
        update();
        Put(ActionButton("Stage addition", () =>
        {
            int k = mode.SelectedIndex;
            Next = (int)number.Value;
            if (k == 3)
            {
                Next = id;
                Item = archive.Append(id, index);
            }
            else
            {
                Res.Check(!used.Contains(Next), "ID is already used by a game or mod archive.");
                if (k == 0)
                    archive.Add(Next, data.Kind(id), data.Flags(id) & 2, data.Raw(id));
                if (k == 1)
                {
                    var p = OpenPath("Binary data|*.*");
                    if (p == null)
                        return;
                    archive.Add(Next, (int)kind.Value, 0, File.ReadAllBytes(p));
                }

                if (k == 2)
                    archive.Add(Next, 1, 2, Res.Pack(new[] { Studio.Bytes(input.Text) }));
            }

            DialogResult = DialogResult.OK;
        }, 165, true), 394, 322, 165);
    }
}

partial class MainWindow
{
    void AddContent()
    {
        Require();
        Res.Check(parts != null && index >= 0, "Select a resource first.");
        using (var f = new CreateEntry(archive, id, index, ws))
        {
            if (f.ShowDialog(this) != DialogResult.OK)
                return;
            busy = true;
            filter.Clear();
            busy = false;
            Filter(f.Next);
            items.SelectedIndex = f.Item;
        }
    }

    bool Connected()
    {
        if (ws == null)
            Connect();
        return ws != null;
    }

    void Weapons()
    {
        if (!Connected())
            return;
        using (var f = new WeaponEditor(ws, archive != null && archive.Name == "RESSIM" && id == 923 && index >= 1 && index <= 17 ? index : 4))
            f.ShowDialog(this);
    }

    void SuitArt()
    {
        if (Connected())
            using (var f = new SpriteEditor(ws))
                f.ShowDialog(this);
    }

    void Menus()
    {
        if (!Connected() || !Discard())
            return;
        using (var f = new MenuEditor(ws))
        {
            if (f.ShowDialog(this) != DialogResult.OK)
            {
                if (f.Saved)
                    LoadWorkspace(ws, "DATA\\RESBABL2.RES");
                return;
            }

            LoadWorkspace(ws, "DATA\\RES" + f.Key + ".RES");
            Filter(f.Resource);
            if (f.Part < items.Items.Count)
                items.SelectedIndex = f.Part;
        }
    }
}
