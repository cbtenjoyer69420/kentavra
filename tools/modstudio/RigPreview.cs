using System;
using System.Linq;
using System.Drawing;
using System.Diagnostics;
using System.Windows.Forms;

// Each dialog owns its preview clock but borrows its caller's sprite atlas.
class RigPreview : PictureBox
{
    public SuitSprites Art;
    public Rig Clip { get; private set; }

    // The game preview can show unrounded joint positions and vertical travel.
    public double[][][] GameFrames;
    public Action<int> PositionChanged;
    int offset;
    public void Seek(int ms)
    {
        offset = ms;
        clock.Reset();
        if (timer.Enabled)
            clock.Start();
        Invalidate();
    }

    float zoom = 1, fit = 1;
    double angle = -.72;
    int last, selected;
    Timer timer = new Timer
    {
        Interval = 32
    };
    Stopwatch clock = new Stopwatch();
    public RigPreview()
    {
        MouseDown += (s, e) => last = e.X;
        MouseMove += (s, e) =>
        {
            if (e.Button != MouseButtons.Left)
                return;
            angle += (e.X - last) * .012;
            last = e.X;
            Invalidate();
        };
        MouseWheel += (s, e) =>
        {
            zoom = Math.Max(.2f, Math.Min(3, zoom * (e.Delta > 0 ? 1.12f : .89f)));
            Invalidate();
        };
        timer.Tick += delegate
        {
            Invalidate();
        };
        timer.Start();
    }

    public void SetClip(Rig clip, int highlight = -1)
    {
        offset = 0;
        GameFrames = null;
        Clip = clip;
        selected = highlight;
        fit = clip == null ? 1 : clip.FitScale(ClientSize, 1);
        clock.Reset();
        if (timer.Enabled)
            clock.Start();
        Invalidate();
    }

    public void ShowFrames(double[][][] frames)
    {
        GameFrames = frames;
        fit = frames == null ? Clip.FitScale(ClientSize, 1) : Rig.FitPoints(frames.SelectMany(frame => frame), ClientSize, 1);
        Invalidate();
    }

    public void Toggle(Button button)
    {
        timer.Enabled = !timer.Enabled;
        if (timer.Enabled)
            clock.Start();
        else
            clock.Stop();
        button.Text = timer.Enabled ? "Pause" : "Play";
    }

    protected override void OnPaint(PaintEventArgs e)
    {
        base.OnPaint(e);
        if (Clip == null)
            return;
        int ms = (int)((offset + clock.ElapsedMilliseconds) % Clip.Period);
        if (PositionChanged != null)
            PositionChanged(ms);
        var points = GameFrames == null ? null : GameFrames[ms / 20];
        Clip.DrawPreview(e.Graphics, Art, ClientSize, angle, fit * zoom, ms, selected, points);
    }

    protected override void Dispose(bool disposing)
    {
        if (disposing)
            timer.Dispose();
        base.Dispose(disposing);
    }
}

partial class Rig
{
    // A linear track reaches its maximum extent on a key. Bound every angle
    // and every key once so cycling the clip never pumps the camera zoom.
    public float FitScale(Size size, float maximum)
    {
        int ms = 0;
        var poses = new System.Collections.Generic.List<double[]>();
        foreach (var key in Keys)
        {
            poses.AddRange(Sample(ms));
            ms += key.Ms;
        }
        return FitPoints(poses, size, maximum);
    }

    public static float FitPoints(System.Collections.Generic.IEnumerable<double[]> poses, Size size, float maximum)
    {
        double width = 1, height = 1;
        foreach (var p in poses)
        {
            double r = Math.Sqrt(p[0] * p[0] + p[1] * p[1]);
            width = Math.Max(width, r);
            height = Math.Max(height, Math.Abs(p[2]) + .28 * r);
        }

        return (float)Math.Min(maximum, Math.Min(size.Width / (2 * (width + 24)), size.Height / (2 * (height + 68))));
    }

    public void DrawPreview(Graphics g, SuitSprites sprites, Size size, double angle, float zoom, int ms, int selected, double[][] points = null)
    {
        var p = points ?? Sample(ms);
        double c = Math.Cos(angle), s = Math.Sin(angle);
        Func<double[], PointF> project = q => new PointF((float)(size.Width / 2 + zoom * (c * q[0] - s * q[1])), (float)(size.Height / 2 - zoom * (q[2] * .97 - .24 * (s * q[0] + c * q[1]))));
        Func<double[], double> depth = q => s * q[0] + c * q[1] + .24 * q[2];
        foreach (int k in Enumerable.Range(0, Nodes.Count).OrderBy(i => depth(p[i + 1]) + depth(p[Nodes[i].Parent])))
        {
            var node = Nodes[k];
            var a = project(p[node.Parent]);
            var b = project(p[k + 1]);
            if (sprites != null)
                sprites.Draw(g, node.Art, angle, a, b, zoom, ms);
            else
                g.DrawLine(node.Art == 0 ? Pens.Silver : Pens.White, a, b);
        }

        if (selected < 0)
            return;
        foreach (int k in Branch(selected))
        {
            var a = project(p[Nodes[k].Parent]);
            var b = project(p[k + 1]);
            g.DrawLine(Pens.Orange, a, b);
            g.FillEllipse(Brushes.Orange, b.X - 3, b.Y - 3, 6, 6);
        }
    }
}
