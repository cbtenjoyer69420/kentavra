using System;
using System.Drawing;
using System.Linq;
using System.Windows.Forms;

class PointEditor : ToolPanel
{
    public byte[] Result;
    PictureBox preview;
    NumericUpDown[] xyz = new NumericUpDown[3];
    ListBox list;
    int[] ids;
    int angle = 25;
    bool busy;
    Model model;
    public PointEditor(byte[] data, Model source) : base("Static model points", 922, 584)
    {
        Result = (byte[])data.Clone();
        model = source;
        ids = source.Coordinates.Keys.OrderBy(k => k).ToArray();
        list = Put(new ListBox { IntegralHeight = false }, 12, 15, 136, 472);
        foreach (var id in ids)
            list.Items.Add("Point " + id);
        preview = Put(new PictureBox { SizeMode = PictureBoxSizeMode.Zoom, BackColor = CanvasColor }, 159, 15, 748, 412);
        for (int i = 0; i < 3; i++)
        {
            int axis = i;
            LabelAt("XYZ"[i].ToString(), 156 + i * 178, 444, 24);
            var n = xyz[i] = Number(184 + i * 178, 448, -32768, 32768, 0);
            n.Width = 139;
            n.DecimalPlaces = 6;
            n.Increment = .01m;
            n.Maximum = Int32.MaxValue / 65536m;
            n.ValueChanged += delegate
            {
                if (busy)
                    return;
                int offset = model.Coordinates[ids[list.SelectedIndex]][axis];
                if (offset < 0)
                    return;
                BitConverter.GetBytes(checked((int)Math.Round(n.Value * 65536))).CopyTo(Result, offset);
                Draw();
            };
        }

        list.SelectedIndexChanged += delegate
        {
            busy = true;
            var offsets = model.Coordinates[ids[list.SelectedIndex]];
            for (int k = 0; k < 3; k++)
            {
                xyz[k].Enabled = offsets[k] >= 0;
                xyz[k].Value = offsets[k] < 0 ? 0 : Res.I(Result, offsets[k]) / 65536m;
            }

            busy = false;
            Draw();
        };
        Put(ActionButton("Turn left", () =>
        {
            angle -= 15;
            Draw();
        }), 704, 442, 98);
        Put(ActionButton("Turn right", () =>
        {
            angle += 15;
            Draw();
        }), 808, 442, 99);
        LabelAt("Values use native XYZ coordinates. Relative points store offsets on enabled axes and follow their parent. Bounds, lighting and collision stay unchanged.", 6, 491, 645, 73);
        Put(ActionButton("Reset", () =>
        {
            Buffer.BlockCopy(data, 0, Result, 0, data.Length);
            int current = list.SelectedIndex;
            busy = true;
            var offsets = model.Coordinates[ids[current]];
            for (int k = 0; k < 3; k++)
                xyz[k].Value = offsets[k] < 0 ? 0 : Res.I(Result, offsets[k]) / 65536m;
            busy = false;
            Draw();
        }), 661, 525, 106);
        Put(ActionButton("Stage edit", () => DialogResult = DialogResult.OK), 773, 525, 134);
        list.SelectedIndex = 0;
    }

    void Draw()
    {
        var bitmap = new Model(Result).Render(angle, ids[list.SelectedIndex]);
        if (preview.Image != null)
            preview.Image.Dispose();
        preview.Image = bitmap;
    }

    protected override void Dispose(bool disposing)
    {
        if (disposing && preview != null && preview.Image != null)
            preview.Image.Dispose();
        base.Dispose(disposing);
    }
}
