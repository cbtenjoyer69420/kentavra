using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using System.Windows.Forms;

// Keep per-installation choices outside the exported mod and active.txt.
sealed class ClientModSettings
{
    readonly string file, original;
    readonly Dictionary<string,string> names = new Dictionary<string,string>(StringComparer.OrdinalIgnoreCase);

    public ClientModSettings(Workspace w)
    {
        file = Path.Combine(Path.GetDirectoryName(w.mod), "client.ini");
        Workspace.CheckPath(file);
        original = File.Exists(file) ? File.ReadAllText(file) : null;
        if (original == null) return;
        foreach (string line in original.Split(new[] { '\r','\n' }, StringSplitOptions.RemoveEmptyEntries))
        {
            int sep = line.IndexOf('=');
            Res.Check(sep > 0 && !names.ContainsKey(line.Substring(0, sep)), "Check the entries in Mods\\client.ini.");
            Set(line.Substring(0, sep), line.Substring(sep + 1));
        }
    }

    public string Get(string key)
    {
        string value;
        return names.TryGetValue(key, out value) ? value : "";
    }

    public void Set(string key, string name)
    {
        Res.Check(key == "music" || key == "menu" ||
            (key.StartsWith("skin.", StringComparison.OrdinalIgnoreCase) && Workspace.ValidModName(key.Substring(5))),
            "Choose a music folder, a menu layout or a suit skin.");
        if (name.Length == 0) { names.Remove(key); return; }
        Res.Check(Workspace.ValidModName(name), "Use a mod folder name in Mods\\client.ini.");
        names[key] = name;
    }

    public void Save()
    {
        Workspace.CheckPath(file);
        Res.Check((File.Exists(file) ? File.ReadAllText(file) : null) == original,
            "Client choices changed on disk. Reopen this window.");
        var bytes = Encoding.ASCII.GetBytes(String.Concat(names.OrderBy(e => e.Key).Select(e => e.Key + "=" + e.Value + "\r\n")));
        Res.Check(bytes.Length <= 16384, "Keep Mods\\client.ini under 16 KB.");
        Workspace.Write(file, bytes);
    }
}

sealed class ClientMods : ToolPanel
{
    readonly ClientModSettings settings;

    static bool HasArt(string pba)
    {
        return File.Exists(Path.Combine(pba, "pose.krg")) ||
            (Directory.Exists(pba) && Directory.EnumerateFiles(pba, "*.png").Any());
    }

    static void Fill(ComboBox box, IEnumerable<string> choices, string selected)
    {
        box.Items.Clear();
        box.Items.Add("(Use original)");
        foreach (var name in choices) box.Items.Add(name);
        int index = selected.Length == 0 ? 0 : box.FindStringExact(selected);
        if (index < 0) index = box.Items.Add(selected);
        box.SelectedIndex = index;
    }

    public ClientMods(Workspace w) : base("Client-only mods", 600, 416)
    {
        settings = new ClientModSettings(w);
        var root = Path.GetDirectoryName(w.mod);
        var folders = Directory.Exists(root) ? Directory.GetDirectories(root)
            .Where(f => Workspace.ValidModName(Path.GetFileName(f)) &&
                   (File.GetAttributes(f) & FileAttributes.ReparsePoint) == 0)
            .OrderBy(f => f, StringComparer.OrdinalIgnoreCase).ToArray() : new string[0];
        LabelAt("Choose local files for the next launch. Active resources stay on " + w.ActiveMod + ".", 16, 9, 566, 44);
        LabelAt("Music tracks", 16, 62, 144);
        LabelAt("Menu layout", 16, 105, 144);
        var music = Choice(new[] { "" }, 165, 68, 408);
        var menu = Choice(new[] { "" }, 165, 111, 408);
        Fill(music, folders.Where(f => Directory.Exists(Path.Combine(f, "Resources", "Music")))
            .Select(Path.GetFileName), settings.Get("music"));
        Fill(menu, folders.Where(f => File.Exists(Path.Combine(f, "Resources", "Menu.kmn")))
            .Select(Path.GetFileName), settings.Get("menu"));

        LabelAt("SUIT ART    /    Choose the suit you equip, then the art to display on this PC.", 16, 154, 565, 45);
        LabelAt("Equipped suit", 16, 202, 144);
        LabelAt("Display art from", 16, 245, 144);
        var suits = folders.Where(f => File.Exists(Path.Combine(f, "PBA", "suit.txt"))).Select(Path.GetFileName).ToArray();
        var skins = folders.Where(f => HasArt(Path.Combine(f, "PBA"))).Select(Path.GetFileName).ToArray();
        var target = Choice(suits.Length == 0 ? new[] { "(No installed suits)" } : suits, 165, 208, 408);
        var skin = Choice(new[] { "(Use original)" }, 165, 251, 408);
        target.Enabled = skin.Enabled = suits.Length != 0;
        if (suits.Length != 0)
        {
            Action refresh = () => Fill(skin, skins.Where(n => !n.Equals(target.Text, StringComparison.OrdinalIgnoreCase)),
                settings.Get("skin." + target.Text));
            target.SelectedIndex = Math.Max(0, target.FindStringExact(Path.GetFileName(w.mod)));
            refresh();
            target.SelectedIndexChanged += delegate { refresh(); };
            skin.SelectedIndexChanged += delegate {
                if (skin.SelectedIndex >= 0)
                    settings.Set("skin." + target.Text, skin.SelectedIndex == 0 ? "" : skin.Text);
            };
        }
        LabelAt("Armor, speed, weapons and jump jets follow the equipped suit. Pick art with a matching rig. You can set a different skin for each suit.", 16, 288, 566, 54);
        Put(ActionButton("Cancel", Close), 312, 360, 106);
        Put(ActionButton("Save locally", () => {
            settings.Set("music", music.SelectedIndex == 0 ? "" : music.Text);
            settings.Set("menu", menu.SelectedIndex == 0 ? "" : menu.Text);
            settings.Save();
            DialogResult = DialogResult.OK;
        }, 142, true), 430, 360, 143);
    }
}
