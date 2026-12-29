using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Windows.Forms;

// Works on a private ARGB copy. The calling editor quantizes on Apply.
class PixelEditor : ToolPanel
{
    public Bitmap Pixels;
    List<Bitmap> undo = new List<Bitmap>(), redo = new List<Bitmap>();
    PictureBox canvas, swatch;
    ComboBox tool;
    Point last;
    int zoom, limit;
    bool painting;
    public PixelEditor(Image source, bool transparent) : base("Edit pixels", 856, 594)
    {
        Res.Check(source.Width * (long)source.Height <= 4194304, "Use Import PNG for images larger than 4 megapixels.");
        Pixels = new Bitmap(source);
        limit = Math.Max(2, Math.Min(32, 8388608 / (source.Width * source.Height)));
        tool = Choice(transparent ? new[] { "Pencil", "Fill", "Pick color", "Eraser" } : new[] { "Pencil", "Fill", "Pick color" }, 12, 14, 118);
        swatch = Put(new PictureBox { BackColor = Color.Firebrick, BorderStyle = BorderStyle.Fixed3D }, 139, 14, 35, 25);
        Put(ActionButton("Color...", () =>
        {
            using (var d = new ColorDialog
            {
                Color = swatch.BackColor,
                FullOpen = true
            }

            )
                if (d.ShowDialog(this) == DialogResult.OK)
                    swatch.BackColor = d.Color;
        }), 180, 10, 78);
        Put(ActionButton("Undo", () => History(undo, redo)), 269, 10, 73);
        Put(ActionButton("Redo", () => History(redo, undo)), 346, 10, 73);
        Put(ActionButton("Flip X", () => Flip(RotateFlipType.RotateNoneFlipX)), 432, 10, 72);
        Put(ActionButton("Flip Y", () => Flip(RotateFlipType.RotateNoneFlipY)), 509, 10, 72);
        LabelAt("Zoom", 588, 10, 55);
        var z = Number(646, 15, 1, 32, Math.Max(1, Math.Min(20, Math.Min(800 / Pixels.Width, 450 / Pixels.Height))));
        z.Width = 64;
        LabelAt(Pixels.Width + " x " + Pixels.Height, 724, 10, 112);
        var panel = Put(new Panel { AutoScroll = true, BackColor = CanvasColor, BorderStyle = BorderStyle.Fixed3D }, 12, 55, 830, 477);
        canvas = new PictureBox
        {
            Cursor = Cursors.Cross
        };
        panel.Controls.Add(canvas);
        Action scale = () =>
        {
            zoom = (int)z.Value;
            canvas.Size = new Size(Pixels.Width * zoom, Pixels.Height * zoom);
            canvas.Invalidate();
        };
        z.ValueChanged += delegate
        {
            scale();
        };
        scale();
        canvas.Paint += (s, e) =>
        {
            using (var brush = new HatchBrush(HatchStyle.LargeCheckerBoard, Color.White, Color.LightGray))
                e.Graphics.FillRectangle(brush, e.ClipRectangle);
            e.Graphics.InterpolationMode = InterpolationMode.NearestNeighbor;
            e.Graphics.PixelOffsetMode = PixelOffsetMode.Half;
            e.Graphics.DrawImage(Pixels, canvas.ClientRectangle, 0, 0, Pixels.Width, Pixels.Height, GraphicsUnit.Pixel);
        };
        canvas.MouseDown += (s, e) =>
        {
            Point p = PointAt(e);
            if (e.Button == MouseButtons.Right || tool.SelectedIndex == 2)
            {
                var c = Pixels.GetPixel(p.X, p.Y);
                if (c.A != 0)
                    swatch.BackColor = Color.FromArgb(c.R, c.G, c.B);
                tool.SelectedIndex = 0;
                return;
            }

            Clear(redo);
            undo.Add((Bitmap)Pixels.Clone());
            if (undo.Count > limit)
            {
                undo[0].Dispose();
                undo.RemoveAt(0);
            }

            last = p;
            if (tool.SelectedIndex == 1)
                Flood(Pixels, p, swatch.BackColor);
            else
            {
                painting = true;
                Stroke(p);
            }

            canvas.Invalidate();
        };
        canvas.MouseMove += (s, e) =>
        {
            if (painting && e.Button == MouseButtons.Left)
                Stroke(PointAt(e));
        };
        canvas.MouseUp += delegate
        {
            painting = false;
        };
        LabelAt("Right-click to pick a color. Changes return to the parent editor on Apply.", 6, 546, 555);
        Put(ActionButton("Cancel", () => DialogResult = DialogResult.Cancel), 602, 545, 110);
        Put(ActionButton("Apply to draft", () => DialogResult = DialogResult.OK), 720, 545, 122);
    }

    Point PointAt(MouseEventArgs e)
    {
        return new Point(Math.Min(Pixels.Width - 1, Math.Max(0, e.X / zoom)), Math.Min(Pixels.Height - 1, Math.Max(0, e.Y / zoom)));
    }

    void Stroke(Point p)
    {
        int dx = p.X - last.X, dy = p.Y - last.Y, n = Math.Max(1, Math.Max(Math.Abs(dx), Math.Abs(dy)));
        for (int k = 0; k <= n; k++)
            Pixels.SetPixel(last.X + dx * k / n, last.Y + dy * k / n, tool.SelectedIndex == 3 ? Color.Transparent : swatch.BackColor);
        last = p;
        canvas.Invalidate();
    }

    public static void Flood(Bitmap b, Point p, Color color)
    {
        int old = b.GetPixel(p.X, p.Y).ToArgb();
        if (old == color.ToArgb())
            return;
        var q = new Queue<Point>();
        Action<int, int> add = (x, y) =>
        {
            if (x < 0 || y < 0 || x >= b.Width || y >= b.Height || b.GetPixel(x, y).ToArgb() != old)
                return;
            b.SetPixel(x, y, color);
            q.Enqueue(new Point(x, y));
        };
        add(p.X, p.Y);
        while (q.Count > 0)
        {
            var n = q.Dequeue();
            add(n.X - 1, n.Y);
            add(n.X + 1, n.Y);
            add(n.X, n.Y - 1);
            add(n.X, n.Y + 1);
        }
    }

    void Flip(RotateFlipType type)
    {
        Clear(redo);
        undo.Add((Bitmap)Pixels.Clone());
        if (undo.Count > limit)
        {
            undo[0].Dispose();
            undo.RemoveAt(0);
        }

        Pixels.RotateFlip(type);
        canvas.Invalidate();
    }

    void History(List<Bitmap> from, List<Bitmap> to)
    {
        if (from.Count == 0)
            return;
        to.Add(Pixels);
        Pixels = from[from.Count - 1];
        from.RemoveAt(from.Count - 1);
        canvas.Invalidate();
    }

    protected override bool ProcessCmdKey(ref Message msg, Keys k)
    {
        if (k == (Keys.Control | Keys.Z))
            History(undo, redo);
        else if (k == (Keys.Control | Keys.Y))
            History(redo, undo);
        else
            return base.ProcessCmdKey(ref msg, k);
        return true;
    }

    static void Clear(List<Bitmap> set)
    {
        foreach (var b in set)
            b.Dispose();
        set.Clear();
    }

    protected override void Dispose(bool disposing)
    {
        if (disposing)
        {
            Clear(undo);
            Clear(redo);
            if (Pixels != null)
                Pixels.Dispose();
        }

        base.Dispose(disposing);
    }
}
