using System;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.Linq;
using System.Web.Script.Serialization;
using System.Windows.Forms;

// Blender is a background converter only. The game reads normal PBA PNGs.
sealed class ModelPart : ToolPanel
{
    readonly Workspace workspace;
    readonly string source, blender, folder;
    readonly string[] files;
    readonly CheckedListBox objects = new CheckedListBox { CheckOnClick = true, IntegralHeight = false };
    readonly PictureBox[] previews = new PictureBox[8];
    readonly Bitmap[] frames = new Bitmap[8];
    readonly ComboBox size, front;
    readonly Button render, apply;
    readonly Label status;
    readonly Timer poll = new Timer { Interval = 150 };
    Process worker;
    bool scanning, valid;

    public static string FindBlender()
    {
        string path = Environment.GetEnvironmentVariable("BLENDER_EXE");
        if (File.Exists(path)) return path;
        string root = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles), "Blender Foundation");
        return !Directory.Exists(root) ? null : Directory.GetDirectories(root, "Blender *")
            .OrderByDescending(p => p).Select(p => Path.Combine(p, "blender.exe")).FirstOrDefault(File.Exists);
    }

    public static bool Import(IWin32Window owner, Workspace ws, int part, int side, int frame)
    {
        string dir = Path.Combine(ws.mod, "PBA");
        Res.Check(!File.Exists(Path.Combine(dir, "parts.ksp")),
            "This mod uses a parts.ksp atlas. Choose a sprite-based destination mod to import individual parts.");
        var paths = Enumerable.Range(0, 8).Select(i => Path.Combine(dir, SpriteEditor.FileName(part, side, i, frame))).ToArray();
        for (int k = 1; k < frame; k++)
            for (int i = 0; i < 8; i++)
                Res.Check(File.Exists(Path.Combine(dir, SpriteEditor.FileName(part, side, i, k))),
                    "Fill earlier frames for all eight angles first, or select frame 1.");
        string path, exe = FindBlender();
        using (var pick = new OpenFileDialog { RestoreDirectory = true, Title = "Choose a body part or scene",
            Filter = "3D models|*.blend;*.obj;*.fbx;*.glb;*.gltf;*.ply;*.stl" })
        {
            if (pick.ShowDialog(owner) != DialogResult.OK) return false;
            path = pick.FileName;
            if (exe == null)
            {
                pick.Title = "Locate Blender 4.4 or newer to render this part";
                pick.FileName = "blender.exe";
                pick.Filter = "Blender|blender.exe";
                if (pick.ShowDialog(owner) != DialogResult.OK) return false;
                exe = pick.FileName;
            }
        }
        using (var dialog = new ModelPart(ws, path, exe, paths))
            return dialog.ShowDialog(owner) == DialogResult.OK;
    }

    public ModelPart(Workspace ws, string input, string exe, string[] paths)
        : base("Import 3D part   /   " + Path.GetFileName(input), 982, 526)
    {
        workspace = ws;
        source = input;
        blender = exe;
        files = paths;
        folder = Path.Combine(Path.GetTempPath(), "KentavraPart-" + Guid.NewGuid().ToString("N"));
        LabelAt("Meshes in the saved scene", 10, 8, 234);
        Put(objects, 16, 44, 224, 253);
        objects.ItemCheck += delegate { InvalidateBake(); };
        Put(ActionButton("Select all", () => SelectObjects(true)), 16, 305, 108);
        Put(ActionButton("Clear", () => SelectObjects(false)), 132, 305, 108);
        LabelAt("Resolution", 10, 350, 103);
        size = Choice(new[] { "64 px", "128 px", "256 px" }, 119, 355, 121);
        size.SelectedIndex = 1;
        size.SelectedIndexChanged += delegate { InvalidateBake(); };
        LabelAt("Model front", 10, 389, 104);
        front = Choice(new[] { "-Y (Blender)", "+X", "+Y", "-X" }, 119, 394, 121);
        front.SelectedIndexChanged += delegate { ShowViews(); };
        LabelAt("Destination    " + Path.GetFileName(ws.mod) + " / PBA / " + Path.GetFileName(paths[0]) +
            "    + 7 directions", 248, 8, 713);
        for (int i = 0; i < 8; i++)
        {
            int x = 257 + 178 * (i % 4), y = 44 + 198 * (i / 4);
            previews[i] = Put(new PictureBox { BackColor = CanvasColor, SizeMode = PictureBoxSizeMode.Zoom }, x, y, 169, 159);
            LabelAt(SpriteEditor.Views[i], x, y + 158, 167);
        }
        render = Put(ActionButton("Render 8 views", () => Run(false)), 16, 466, 224);
        status = LabelAt("", 248, 443, 466, 69);
        apply = Put(ActionButton("Save to mod", Save), 719, 466, 142);
        CancelButton = Put(ActionButton("Cancel", Close), 868, 466, 98);
        render.Enabled = apply.Enabled = false;
        poll.Tick += delegate { Guard(Finish); };
        Shown += delegate { Guard(() => Run(true)); };
    }

    void SelectObjects(bool check)
    {
        if (worker == null)
            for (int i = 0; i < objects.Items.Count; i++) objects.SetItemChecked(i, check);
    }

    void InvalidateBake()
    {
        valid = apply.Enabled = false;
        foreach (var preview in previews) preview.Image = null;
        if (worker == null) status.Text = "Choose the meshes for this part and click Render 8 views.";
    }

    void ShowViews()
    {
        if (!valid) return;
        for (int i = 0; i < 8; i++) previews[i].Image = frames[(i + 2 * front.SelectedIndex) % 8];
    }

    static Process Start(string exe, string folder, object job)
    {
        Directory.CreateDirectory(folder);
        string script = Path.Combine(folder, "BlenderPart.py");
        using (var stream = typeof(ModelPart).Assembly.GetManifestResourceStream("BlenderPart.py"))
        using (var output = File.Create(script)) stream.CopyTo(output);
        File.WriteAllText(Path.Combine(folder, "job.json"), new JavaScriptSerializer().Serialize(job));
        File.Delete(Path.Combine(folder, "error.txt"));
        return Process.Start(new ProcessStartInfo(exe,
            "-b --factory-startup --disable-autoexec --python-exit-code 1 --python \"" + script + "\" -- \"" + folder + "\"")
        {
            WorkingDirectory = folder, CreateNoWindow = true, UseShellExecute = false
        });
    }

    void Run(bool inspect)
    {
        var names = objects.CheckedItems.Cast<string>().ToArray();
        Res.Check(inspect || names.Length > 0, "Check at least one mesh to render.");
        InvalidateBake();
        scanning = inspect;
        worker = Start(blender, folder, inspect ? (object)new { path = source }
            : new { path = source, names, size = 64 << size.SelectedIndex });
        objects.Enabled = size.Enabled = render.Enabled = false;
        status.Text = inspect ? "Reading the scene in Blender..." : "Rendering eight views in Blender...";
        poll.Start();
    }

    void Finish()
    {
        if (!worker.HasExited) return;
        poll.Stop();
        int code = worker.ExitCode;
        worker.Dispose();
        worker = null;
        objects.Enabled = size.Enabled = true;
        render.Enabled = !scanning;
        status.Text = scanning ? "Could not open this scene." : "Could not render this part.";
        string error = Path.Combine(folder, "error.txt");
        if (code != 0 || File.Exists(error))
            throw new InvalidDataException(File.Exists(error) ? File.ReadAllText(error) : "Blender stopped. Check the model and Blender installation.");
        if (scanning)
        {
            var list = new JavaScriptSerializer().Deserialize<System.Collections.Generic.Dictionary<string, string[]>>(
                File.ReadAllText(Path.Combine(folder, "objects.json")));
            foreach (string name in list["objects"])
                objects.Items.Add(name, list["selected"].Length == 0 || list["selected"].Contains(name));
            render.Enabled = true;
            InvalidateBake();
            return;
        }
        for (int i = 0; i < 8; i++)
        {
            if (frames[i] != null) frames[i].Dispose();
            using (var b = new Bitmap(Path.Combine(folder, i + ".png"))) frames[i] = new Bitmap(b);
        }
        valid = apply.Enabled = true;
        ShowViews();
        int existing = files.Count(File.Exists);
        status.Text = "Check the front direction before saving. " + (existing == 0
            ? "This adds eight new sprites."
            : "Studio will back up and replace " + existing + " existing view(s).");
    }

    void Save()
    {
        if (!valid || (files.Any(File.Exists) && !Yes("Back up and replace the existing views in this frame?"))) return;
        SaveViews(workspace, files, previews.Select(p => (Bitmap)p.Image).ToArray());
        DialogResult = DialogResult.OK;
    }

    public static void SaveViews(Workspace ws, string[] paths, Bitmap[] views)
    {
        string dir = Path.Combine(ws.mod, "PBA");
        Workspace.CheckPath(dir);
        var bytes = views.Select(SpriteEditor.Encode).ToArray();
        long pixels = views.Sum(b => (long)b.Width * b.Height);
        if (Directory.Exists(dir))
            foreach (string file in Directory.GetFiles(dir, "*.png").Except(paths, StringComparer.OrdinalIgnoreCase))
                using (var old = new Bitmap(file)) pixels += (long)old.Width * old.Height;
        Res.Check(pixels <= 8388608, "This suit exceeds the 8 megapixel budget. Try a smaller render size.");
        var originals = new byte[paths.Length][];
        for (int i = 0; i < paths.Length; i++)
        {
            Workspace.CheckPath(paths[i]);
            if (!File.Exists(paths[i])) continue;
            originals[i] = File.ReadAllBytes(paths[i]);
            if (File.Exists(SuitLights.PathFor(paths[i])))
                using (var old = new Bitmap(paths[i]))
                    Res.Check(old.Size == views[i].Size, "Remove the lights before resizing " + Path.GetFileName(paths[i]) + ".");
        }
        int saved = 0;
        try
        {
            for (; saved < paths.Length; saved++) SaveAsset(ws, paths[saved], bytes[saved]);
        }
        catch
        {
            for (int i = 0; i < saved; i++)
                if (originals[i] == null) File.Delete(paths[i]);
                else Workspace.Write(paths[i], originals[i]);
            throw;
        }
    }

    protected override void Dispose(bool disposing)
    {
        if (disposing)
        {
            poll.Dispose();
            if (worker != null)
            {
                try { if (!worker.HasExited) { worker.Kill(); worker.WaitForExit(2000); } }
                catch (InvalidOperationException) { }
                worker.Dispose();
                worker = null;
            }
            foreach (var image in frames) if (image != null) image.Dispose();
            try { if (Directory.Exists(folder)) Directory.Delete(folder, true); }
            catch (IOException) { }
        }
        base.Dispose(disposing);
    }
}
