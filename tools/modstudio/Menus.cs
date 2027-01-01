using System;
using System.Drawing;
using System.IO;
using System.Windows.Forms;
using System.Linq;
using System.Text;

class MenuEditor : ToolPanel
{
    public string Key;
    public int Resource, Part;
    public bool Saved;

    static void CheckButton(Rectangle[] buttons, int i)
    {
        var b = buttons[i];
        Res.Check(b.Width == 144 && b.Height == 24 && b.X >= 0 && b.Y >= 0 && b.X <= 496 && b.Y <= 456,
            "Keep each button inside the menu.");
        Res.Check(!b.IntersectsWith(new Rectangle(492, 454, 144, 24)) &&
            !b.IntersectsWith(new Rectangle(80, 358, 212, 80)) &&
            !b.IntersectsWith(new Rectangle(348, 358, 212, 80)) &&
            !buttons.Take(i).Any(r => r.IntersectsWith(b)), "Move overlapping buttons apart and leave the original buttons clear.");
    }

    public static byte[] EncodeLayout(Rectangle[] buttons, string[] labels)
    {
        using (var m = new MemoryStream())
        using (var w = new BinaryWriter(m))
        {
            Res.Check(buttons.Length >= 3 && buttons.Length <= 5 && labels.Length == buttons.Length, "Invalid button layout.");
            w.Write(Encoding.ASCII.GetBytes("KMN" + (buttons.Length - 2)));
            for (int i = 0; i < buttons.Length; i++)
            {
                var b = buttons[i];
                CheckButton(buttons, i);
                Res.Check(!String.IsNullOrWhiteSpace(labels[i]), "Each button needs a name.");
                w.Write((ushort)b.X);
                w.Write((ushort)b.Y);
                w.Write(Fixed(labels[i], 32));
            }

            return m.ToArray();
        }
    }

    public static void DecodeLayout(byte[] data, out Rectangle[] boxes, out string[] labels)
    {
        boxes = new[]
        {
            new Rectangle(4, 454, 144, 24),
            new Rectangle(172, 440, 144, 24),
            new Rectangle(324, 440, 144, 24),
            new Rectangle(492, 4, 144, 24),
            new Rectangle(4, 4, 144, 24)
        };
        labels = new[]
        {
            "Freefall Options",
            "Mission Selector",
            "Replays",
            "Mods",
            "Multiplayer"
        };
        if (data == null) return;
        int count = data.Length == 112 ? 3 : data.Length == 148 ? 4 : data.Length == 184 ? 5 : 0;
        Res.Check(count != 0 && Encoding.ASCII.GetString(data, 0, 4) == "KMN" + (count - 2), "Invalid menu layout.");
        for (int i = 0; i < count; i++)
        {
            int offset = 4 + i * 36;
            boxes[i].X = Res.U(data, offset);
            boxes[i].Y = Res.U(data, offset + 2);
            CheckButton(boxes, i);
            var name = Res.Cut(data, offset + 4, 32);
            int end = Array.IndexOf(name, (byte)0);
            Res.Check(end > 0 && !name.Take(end).Any(c => c < 32 || c == '%'), "Invalid button name.");
            labels[i] = Studio.TextOf(Res.Cut(name, 0, end));
        }

        // Match the in-game placement of buttons missing from older layouts.
        for (int i = count; i < boxes.Length; i++)
            for (int j = 0; j < i; j++)
                if (boxes[i].IntersectsWith(boxes[j]))
                {
                    boxes[i].Y += 24;
                    j = -1;
                }
    }

    public MenuEditor(Workspace ws) : base("Menus   /   " + Path.GetFileName(ws.mod), 1030, 686)
    {
        var path = Path.Combine(ws.dest, "Menu.kmn");
        Rectangle[] boxes;
        string[] labels;
        DecodeLayout(File.Exists(path) ? File.ReadAllBytes(path) : null, out boxes, out labels);
        var source = new Archive(ws.Source("DATA/RESBASE.RES"), null);
        var pal = new PaletteSet(ws, source, 0);
        var pic = new Picture(source, 205, 0, source.Read(205)[0], 0, pal);
        var background = pic.Render(pal.Colors);
        var canvas = Put(new PictureBox { Image = background }, 20, 56, 640, 480);
        FormClosed += delegate
        {
            background.Dispose();
        };
        LabelAt("MAIN MENU    /    Drag the five outlined buttons. Native button frames are part of the background.", 15, 10, 989);
        var action = Choice(new[] { "Options", "Mission Selector", "Replays", "Mods", "Multiplayer" }, 687, 56, 315);
        var caption = Put(Input(labels[0]), 687, 96, 315);
        caption.MaxLength = 31;
        LabelAt("X", 680, 138, 40);
        LabelAt("Y", 838, 138, 40);
        var x = Number(722, 142, 0, 496, 4);
        var y = Number(885, 142, 0, 456, 454);
        bool busy = false, layoutDirty = false, labelsDirty = false;
        var savedBoxes = (Rectangle[])boxes.Clone();
        var savedLabels = (string[])labels.Clone();
        FormClosing += (s, e) =>
        {
            if ((layoutDirty || labelsDirty) && !Yes("Discard unsaved menu changes?"))
            {
                e.Cancel = true;
                DialogResult = DialogResult.None;
                Key = null;
            }
        };
        Action select = () =>
        {
            busy = true;
            int i = action.SelectedIndex;
            caption.Text = labels[i];
            x.Value = boxes[i].X;
            y.Value = boxes[i].Y;
            busy = false;
            canvas.Invalidate();
        };
        action.SelectedIndexChanged += delegate
        {
            select();
        };
        EventHandler changed = delegate
        {
            if (busy)
                return;
            int i = action.SelectedIndex;
            layoutDirty = true;
            labels[i] = caption.Text;
            boxes[i].Location = new Point((int)x.Value, (int)y.Value);
            canvas.Invalidate();
        };
        x.ValueChanged += changed;
        y.ValueChanged += changed;
        caption.TextChanged += changed;
        select();
        canvas.Paint += (s, e) =>
        {
            for (int i = 0; i < boxes.Length; i++)
            {
                e.Graphics.FillRectangle(Brushes.Black, boxes[i]);
                e.Graphics.DrawRectangle(i == action.SelectedIndex ? Pens.Orange : Pens.SteelBlue, boxes[i]);
                TextRenderer.DrawText(e.Graphics, labels[i], Font, boxes[i], Color.White, TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix);
            }
        };
        Point grab = Point.Empty;
        bool drag = false;
        canvas.MouseDown += (s, e) =>
        {
            int i = Array.FindIndex(boxes, r => r.Contains(e.Location));
            if (i < 0)
                return;
            action.SelectedIndex = i;
            drag = true;
            grab = new Point(e.X - boxes[i].X, e.Y - boxes[i].Y);
        };
        canvas.MouseUp += delegate
        {
            drag = false;
        };
        canvas.MouseMove += (s, e) =>
        {
            if (drag)
            {
                x.Value = Math.Max(0, Math.Min(496, e.X - grab.X));
                y.Value = Math.Max(0, Math.Min(456, e.Y - grab.Y));
            }
        };
        Put(ActionButton("Export button layout", () =>
        {
            SaveAsset(ws, path, EncodeLayout(boxes, labels));
            layoutDirty = false;
            savedBoxes = (Rectangle[])boxes.Clone();
            savedLabels = (string[])labels.Clone();
            Text = "Saved layout   /   " + path;
        }, 260, true), 687, 188, 315);
        LabelAt("ORIGINAL BUTTON LABELS", 682, 245, 313);
        var entries = new Archive(ws.Source("DATA/RESBABL2.RES"), Path.Combine(ws.dest, "DATA", "RESBABL2.RES"));
        var text = entries.Read(1002);
        var fields = new TextBox[7];
        var stock = new Res(Path.Combine(ws.root, "DATA", "RESBABL2.RES")).Items(1002);
        var original = new[]
        {
            new Rectangle(80, 358, 212, 24),
            new Rectangle(80, 386, 212, 24),
            new Rectangle(80, 414, 212, 24),
            new Rectangle(348, 358, 212, 24),
            new Rectangle(348, 386, 212, 24),
            new Rectangle(348, 414, 212, 24),
            new Rectangle(492, 454, 144, 24)
        };
        for (int i = 0; i < 7; i++)
        {
            int k = 33 - i;
            LabelAt(k.ToString(), 680, 281 + i * 36, 42);
            fields[i] = Put(Input(Studio.TextOf(text[k])), 726, 285 + i * 36, 276, 28);
            fields[i].MaxLength = Math.Max(stock[k].Length - 1, text[k].Length - 1);
            fields[i].TextChanged += delegate
            {
                labelsDirty = true;
                canvas.Invalidate();
            };
        }

        canvas.Paint += (s, e) =>
        {
            using (var f = new Font("Consolas", 8))
                for (int i = 0; i < 7; i++)
                    TextRenderer.DrawText(e.Graphics, fields[i].Text, f, original[i], Color.White, TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix);
        };
        Put(ActionButton("Export original labels to mod", () =>
        {
            for (int i = 0; i < 7; i++)
            {
                int k = 33 - i;
                Res.Check(!String.IsNullOrWhiteSpace(fields[i].Text), "A label cannot be blank.");
                var sourceText = stock[k].Length >= text[k].Length ? stock[k] : text[k];
                entries.Replace(1002, k, Catalog.TextEdit(sourceText, fields[i].Text));
            }

            labelsDirty = false;
            if (entries.Dirty.Count == 0)
                return;
            labelsDirty = true;
            entries.Apply(ws.BackupRoot);
            labelsDirty = false;
            Saved = true;
            entries = new Archive(entries.Target, entries.Target);
            text = entries.Read(1002);
            Text = "Saved labels   /   " + entries.Target;
        }, 304, true), 687, 545, 315);
        LabelAt("OPEN ORIGINAL ART OR TEXT IN THE RES EDITOR", 15, 546, 625);
        var assets = Choice(new[] { "Main menu backdrop", "Button graphics", "Base interiors", "Save screen", "Options graphics", "Options text", "Orders and communications", "Terminal and outfitting labels", "Base navigation", "Help screen" }, 20, 590, 378);
        Put(ActionButton("Open resource", () =>
        {
            int i = assets.SelectedIndex;
            Key = new[]
            {
                "BASE",
                "BASE",
                "BASE",
                "BASE",
                "GAME",
                "GAME",
                "GAME",
                "PTERM",
                "BABL2",
                "GAME"
            }[i];
            Resource = new[]
            {
                205,
                210,
                200,
                201,
                392,
                371,
                367,
                1451,
                1002,
                391
            }[i];
            Part = 0;
            DialogResult = DialogResult.OK;
        }, 180), 414, 588, 192);
        Put(ActionButton("Reset layout", () =>
        {
            Array.Copy(savedBoxes, boxes, boxes.Length);
            Array.Copy(savedLabels, labels, labels.Length);
            select();
            layoutDirty = false;
        }), 687, 589, 151);
        Put(ActionButton("Reset labels", () =>
        {
            for (int i = 0; i < 7; i++)
                fields[i].Text = Studio.TextOf(text[33 - i]);
            labelsDirty = false;
        }), 850, 589, 152);
        LabelAt("Export layout and labels separately before leaving. Label length follows the DOS field. The preview uses a Windows font.", 15, 631, 995, 38);
    }
}
