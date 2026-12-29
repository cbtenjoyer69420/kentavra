using System;
using System.Collections.Generic;
using System.Drawing;
using System.IO;
using System.Windows.Forms;

class JumpJets : ToolPanel
{
    const int Limit = 16;
    readonly List<int[]> points = new List<int[]>();
    readonly NumericUpDown[] xyz = new NumericUpDown[3];
    readonly ComboBox camera, selected;
    readonly PictureBox view;
    readonly float zoom;
    readonly Button add, remove;
    bool syncing, dragging;
    Point grab;

    public JumpJets(Workspace ws, SuitSprites art, Rig rig, int ms, NativeMotion legs)
        : base("Jumpjet exhaust - " + Path.GetFileName(ws.mod), 830, 528)
    {
        string file = Path.Combine(ws.mod, "PBA", "jets.kjt");
        Workspace.CheckPath(file);
        if (File.Exists(file)) ReadPoints(file);
        view = Put(new PictureBox { BackColor = CanvasColor, Cursor = Cursors.Cross }, 12, 12, 554, 504);
        zoom = rig.FitScale(view.ClientSize, 1.35f, art, 0);
        var pose = rig.Sample(ms);
        var ends = legs == null ? null : art.Parts.ApplyLegs(pose, legs, ms, rig.Period);
        LabelAt("View", 582, 9, 228, 24);
        camera = Choice(new[] { "Front   X / Z", "Rear   X / Z", "Side   Y / Z" }, 582, 36, 230);
        camera.SelectedIndex = 1;
        camera.SelectedIndexChanged += delegate { view.Invalidate(); };
        view.Paint += (s, e) =>
        {
            double angle = camera.SelectedIndex == 0 ? 0 : Side ? -Math.PI/2 : Math.PI;
            rig.DrawPreview(e.Graphics, art, view.ClientSize, angle, zoom, ms, -1, pose, 0, ends);
            e.Graphics.SmoothingMode = System.Drawing.Drawing2D.SmoothingMode.AntiAlias;
            for (int i = 0; i < points.Count; i++)
                if (i != selected.SelectedIndex) DrawPoint(e.Graphics, i, false);
            if (selected.SelectedIndex >= 0) DrawPoint(e.Graphics, selected.SelectedIndex, true);
        };
        LabelAt("Exhaust point", 582, 74, 228, 25);
        selected = Put(new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList }, 582, 101, 230);
        selected.SelectedIndexChanged += delegate { if (!syncing) Sync(); };
        add = Put(ActionButton("Add point", () => Add(new[] { 0, -35, 0 })), 582, 140, 111);
        remove = Put(ActionButton("Remove", () =>
        {
            int index = selected.SelectedIndex;
            points.RemoveAt(index);
            RefreshList(Math.Min(index, points.Count-1));
        }), 701, 140, 111);

        for (int i = 0; i < 3; i++)
        {
            int d = i, y = 192 + 40*i;
            LabelAt(new[] { "X   Right", "Y   Forward", "Z   Up" }[i], 582, y, 122, 25);
            xyz[i] = Number(712, y, -400, 400, 0);
            xyz[i].ValueChanged += delegate
            {
                if (syncing || selected.SelectedIndex < 0) return;
                points[selected.SelectedIndex][d] = (int)xyz[d].Value;
                view.Invalidate();
            };
        }
        LabelAt("Click to add a point. Drag to move it. Use Side to adjust depth.", 582, 316, 230, 60);
        LabelAt("Points apply to every pose in this suit. Remove all points to restore the original exhaust.", 582, 386, 230, 78);
        Put(ActionButton("Save to mod", () =>
        {
            SaveAsset(ws, file, Encode());
            DialogResult = DialogResult.OK;
        }), 582, 478, 132, 38);
        CancelButton = Put(ActionButton("Cancel", Close), 720, 478, 92, 38);
        view.MouseDown += BeginDrag;
        view.MouseMove += (s, e) => { if (dragging) Place(e.Location); };
        view.MouseUp += delegate { view.Capture = false; dragging = false; };
        view.MouseCaptureChanged += delegate { if (!view.Capture) dragging = false; };
        RefreshList(points.Count-1);
    }

    bool Side { get { return camera.SelectedIndex == 2; } }
    int Sign { get { return camera.SelectedIndex == 1 ? -1 : 1; } }

    Point Project(int[] p)
    {
        return new Point(view.Width/2 + (int)Math.Round(Sign * zoom * p[Side ? 1 : 0]),
                         view.Height/2 - (int)Math.Round(zoom * p[2]));
    }

    void DrawPoint(Graphics g, int i, bool active)
    {
        Point p = Project(points[i]);
        var box = new Rectangle(p.X-10, p.Y-10, 20, 20);
        Brush color = active ? Brushes.Gold : Brushes.White;
        g.FillPolygon(color, new[] { new Point(p.X-5, p.Y+8), new Point(p.X+5, p.Y+8), new Point(p.X, p.Y+26) });
        g.FillEllipse(Brushes.Black, box);
        g.DrawEllipse(active ? Pens.Gold : Pens.White, box);
        TextRenderer.DrawText(g, (i+1).ToString(), Font, box, active ? Color.Gold : Color.White,
            TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPadding);
    }

    void BeginDrag(object sender, MouseEventArgs e)
    {
        if (e.Button != MouseButtons.Left) return;
        int found = -1, nearest = 13*13;
        for (int i = 0; i < points.Count; i++)
        {
            Point q = Project(points[i]);
            int dx = q.X-e.X, dy = q.Y-e.Y, distance = dx*dx+dy*dy;
            if (distance < nearest || (distance == nearest && i == selected.SelectedIndex))
            {
                found = i;
                nearest = distance;
                grab = new Point(dx, dy);
            }
        }
        if (found >= 0) selected.SelectedIndex = found;
        else
        {
            if (points.Count == Limit) return;
            Add(new[] { 0, -35, 0 });
            grab = Point.Empty;
            Place(e.Location);
        }
        dragging = view.Capture = true;
    }

    void Place(Point mouse)
    {
        int[] p = points[selected.SelectedIndex];
        p[Side ? 1 : 0] = Coordinate(Sign * (mouse.X + grab.X - view.Width/2));
        p[2] = Coordinate(view.Height/2 - mouse.Y - grab.Y);
        Sync();
    }

    int Coordinate(int pixels)
    {
        return Math.Max(-400, Math.Min(400, (int)Math.Round(pixels / zoom)));
    }

    void Add(int[] p)
    {
        points.Add(p);
        RefreshList(points.Count-1);
    }

    void RefreshList(int index)
    {
        syncing = true;
        selected.Items.Clear();
        for (int i = 0; i < points.Count; i++) selected.Items.Add("Point " + (i+1));
        selected.SelectedIndex = index;
        remove.Enabled = selected.Enabled = points.Count > 0;
        add.Enabled = points.Count < Limit;
        Sync();
    }

    void Sync()
    {
        syncing = true;
        int i = selected.SelectedIndex;
        for (int d = 0; d < 3; d++)
        {
            xyz[d].Enabled = i >= 0;
            xyz[d].Value = i >= 0 ? points[i][d] : 0;
        }
        syncing = false;
        view.Invalidate();
    }

    void ReadPoints(string path)
    {
        using (var r = new BinaryReader(File.OpenRead(path)))
        {
            const string error = "Invalid PBA jumpjet file.";
            Res.Check(r.BaseStream.Length >= 5 && r.ReadUInt32() == 0x31544A4B, error);
            int count = r.ReadByte();
            Res.Check(count <= Limit && r.BaseStream.Length == 5+6*count, error);
            for (int i = 0; i < count; i++)
            {
                var p = new int[3];
                for (int d = 0; d < 3; d++)
                {
                    p[d] = r.ReadInt16();
                    Res.Check(Math.Abs(p[d]) <= 400, error);
                }
                points.Add(p);
            }
        }
    }

    byte[] Encode()
    {
        using (var stream = new MemoryStream())
        using (var w = new BinaryWriter(stream))
        {
            w.Write(0x31544A4B); // KJT1
            w.Write((byte)points.Count);
            foreach (var p in points)
                foreach (int v in p) w.Write((short)v);
            return stream.ToArray();
        }
    }
}
