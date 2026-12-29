using System;
using System.IO;
using System.Drawing;
using System.Linq;
using System.Windows.Forms;
using System.Collections.Generic;
using System.Text.RegularExpressions;
using System.Globalization;

class StudioForm : Form
{
    protected static readonly Color Ink = SystemColors.Control, PanelColor = SystemColors.Window, ControlColor = SystemColors.Window, Mint = SystemColors.ControlText, Light = SystemColors.WindowText, Dim = SystemColors.ControlText, CanvasColor = Color.FromArgb(74, 81, 90);
    protected StudioForm()
    {
        BackColor = Ink;
        ForeColor = Light;
        Font = SystemFonts.MessageBoxFont;
        StartPosition = FormStartPosition.CenterScreen;
    }

    Button saveCommand;
    protected override bool ProcessCmdKey(ref Message msg, Keys k)
    {
        if (k == (Keys.Control | Keys.S) && saveCommand != null)
        {
            saveCommand.PerformClick();
            return true;
        }

        return base.ProcessCmdKey(ref msg, k);
    }

    protected Button ActionButton(string text, Action run, int width = 100, bool primary = false)
    {
        var b = new Button
        {
            Text = text,
            Width = width,
            Height = 34,
            FlatStyle = FlatStyle.System,
            UseVisualStyleBackColor = true,
            UseMnemonic = false
        };
        b.Click += delegate
        {
            Guard(run);
        };
        if (new[]
        {
            "Stage edit",
            "Stage addition",
            "Save to mod",
            "Apply to draft",
            "Export button layout"
        }.Contains(text))
            saveCommand = b;
        return b;
    }

    protected static Label Caption(string text, bool accent = false)
    {
        return new Label
        {
            Text = text,
            UseMnemonic = false,
            AutoEllipsis = true,
            ForeColor = accent ? Mint : Dim,
            TextAlign = ContentAlignment.MiddleLeft,
            Dock = DockStyle.Fill,
            Padding = new Padding(6, 0, 0, 0)
        };
    }

    protected static TextBox Input(string text)
    {
        return new TextBox
        {
            Text = text,
            BackColor = ControlColor,
            ForeColor = Light,
            BorderStyle = BorderStyle.Fixed3D,
            Dock = DockStyle.Fill
        };
    }

    protected void Guard(Action run)
    {
        try
        {
            run();
        }
        catch (Exception e)
        {
            MessageBox.Show(this, e.Message, "Kentavra Mod Studio", MessageBoxButtons.OK, MessageBoxIcon.Warning);
        }
    }

    protected bool Yes(string text)
    {
        return MessageBox.Show(this, text, Text, MessageBoxButtons.YesNo, MessageBoxIcon.Question, MessageBoxDefaultButton.Button2) == DialogResult.Yes;
    }

    protected static string Folder(string label, string path)
    {
        using (var d = new FolderBrowserDialog
        {
            Description = label,
            SelectedPath = path
        }

        )
            return d.ShowDialog() == DialogResult.OK ? d.SelectedPath : null;
    }

    protected string OpenPath(string filter, string root = "")
    {
        using (var d = new OpenFileDialog
        {
            Filter = filter,
            InitialDirectory = root,
            RestoreDirectory = true
        }

        )
            return d.ShowDialog(this) == DialogResult.OK ? d.FileName : null;
    }

    protected void Export(string filter, string name, byte[] bytes)
    {
        using (var d = new SaveFileDialog
        {
            Filter = filter,
            FileName = name,
            RestoreDirectory = true,
            OverwritePrompt = false
        }

        )
            if (d.ShowDialog(this) == DialogResult.OK)
                Archive.NewFile(d.FileName, bytes);
    }
}

class Setup : StudioForm
{
    public Workspace Result;
    public Setup(string game, string mod)
    {
        Text = "Connect Kentavra";
        ClientSize = new Size(675, 258);
        MaximizeBox = false;
        FormBorderStyle = FormBorderStyle.FixedDialog;
        var fields = new[]
        {
            Input(game),
            Input(mod)
        };
        for (int i = 0; i < 2; i++)
        {
            int j = i, y = 16 + 82 * i;
            string label = i == 0 ? "TNOVA folder containing DATA and SPEECH" : "Mod folder under Kentavra’s Mods, e.g. Mods\\Workshop";
            var l = Caption(label, true);
            l.Dock = DockStyle.None;
            l.SetBounds(16, y, 620, 28);
            Controls.Add(l);
            var box = fields[i];
            box.Dock = DockStyle.None;
            box.SetBounds(23, y + 33, 512, 30);
            Controls.Add(box);
            var browse = ActionButton("Browse", () =>
            {
                var p = Folder(label, box.Text);
                if (p != null)
                    box.Text = p;
            });
            browse.Location = new Point(545, y + 29);
            Controls.Add(browse);
        }

        var open = ActionButton("Open workspace", () =>
        {
            var ws = new Workspace(fields[0].Text, fields[1].Text);
            Res.Check(File.Exists(Path.Combine(ws.root, "DATA", "RESGAME.RES")), "Select TNOVA containing DATA\\RESGAME.RES.");
            Res.Check(!File.Exists(Path.Combine(ws.dest, "__FF.EXE")), "Choose a separate Mods folder.");
            Result = ws;
            DialogResult = DialogResult.OK;
        }, 164, true);
        open.Location = new Point(480, 197);
        Controls.Add(open);
        var hint = Caption("Writes to this mod. Backups stay outside the mod folder.");
        hint.Dock = DockStyle.None;
        hint.SetBounds(16, 196, 455, 36);
        Controls.Add(hint);
    }
}

class Edit : StudioForm
{
    public byte[] Result;
    public Edit(string title, byte[] bytes, List<Field> fields, bool text, string help)
    {
        Text = title;
        ClientSize = new Size(646, 500);
        MinimumSize = new Size(560, 380);
        var footer = new Panel
        {
            Dock = DockStyle.Bottom,
            Height = 59
        };
        var top = Caption(help, true);
        top.Dock = DockStyle.Top;
        top.Height = 58;
        var body = new Panel
        {
            Dock = DockStyle.Fill,
            AutoScroll = true,
            Padding = new Padding(10)
        };
        Controls.Add(body);
        Controls.Add(top);
        Controls.Add(footer);
        Func<byte[]> get;
        if (fields != null)
        {
            var values = new List<NumericUpDown>();
            foreach (var f in fields)
            {
                int y = values.Count * 40;
                var label = Caption(f.Name);
                label.Dock = DockStyle.None;
                label.SetBounds(12, y, 260, 34);
                body.Controls.Add(label);
                var v = new NumericUpDown
                {
                    Minimum = f.Min,
                    Maximum = f.Max,
                    Value = f.Get(bytes),
                    BackColor = ControlColor,
                    ForeColor = Light
                };
                v.SetBounds(278, y + 5, 160, 30);
                body.Controls.Add(v);
                values.Add(v);
                var at = Caption("+0x" + f.Offset.ToString("X2"));
                at.Dock = DockStyle.None;
                at.SetBounds(454, y, 75, 32);
                body.Controls.Add(at);
            }

            get = () =>
            {
                var output = (byte[])bytes.Clone();
                for (int i = 0; i < fields.Count; i++)
                    fields[i].Set(output, (int)values[i].Value);
                return output;
            };
        }
        else
        {
            Res.Check(text || bytes.Length <= 65536, "For larger items use Export raw and Replace raw.");
            var box = Input(text ? Studio.TextOf(bytes).Replace("\n", "\r\n") : BitConverter.ToString(bytes).Replace('-', ' '));
            box.Multiline = true;
            box.AcceptsReturn = true;
            box.ScrollBars = ScrollBars.Vertical;
            box.MaxLength = 1000000;
            box.Font = new Font("Consolas", 11);
            body.Controls.Add(box);
            get = () =>
            {
                if (text)
                    return Catalog.TextEdit(bytes, box.Text);
                string s = Regex.Replace(box.Text, @"\s+", "");
                Res.Check(s.Length == bytes.Length * 2, "Keep exactly " + bytes.Length + " bytes.");
                var output = new byte[bytes.Length];
                for (int i = 0; i < bytes.Length; i++)
                    output[i] = byte.Parse(s.Substring(2 * i, 2), NumberStyles.HexNumber);
                return output;
            };
        }

        var apply = ActionButton("Stage edit", () =>
        {
            Result = get();
            DialogResult = DialogResult.OK;
        }, 135, true);
        apply.Location = new Point(13, 10);
        footer.Controls.Add(apply);
        var cancel = ActionButton("Cancel", () => Close());
        cancel.Location = new Point(159, 10);
        footer.Controls.Add(cancel);
        CancelButton = cancel;
    }
}
