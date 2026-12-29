using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using System.Web.Script.Serialization;
using System.Windows.Forms;

sealed class ModDetails : ToolPanel
{
    static readonly string[] KeysInOrder = { "name", "version", "author", "description" };
    static readonly JavaScriptSerializer Json = new JavaScriptSerializer { MaxJsonLength = 16384, RecursionLimit = 4 };

    static Dictionary<string,string> DefaultFields(string folder)
    {
        var data = new Dictionary<string,string> {
            { "name", Path.GetFileName(folder) }, { "version", "1.0.0" },
            { "author", "" }, { "description", "" }
        };
        var legacy = Path.Combine(folder, "mod.txt");
        Workspace.CheckPath(legacy);
        if (File.Exists(legacy))
            foreach (var line in File.ReadLines(legacy))
            {
                var parts = line.Split(new[] { ' ', '\t' }, 2);
                var key = parts[0].ToLowerInvariant();
                if (parts.Length == 2 && data.ContainsKey(key)) data[key] = parts[1].Trim();
            }
        return data;
    }

    static byte[] Encode(Dictionary<string,string> fields)
    {
        Res.Check(!String.IsNullOrWhiteSpace(fields["name"]), "Give the mod a name.");
        var bytes = Encoding.UTF8.GetBytes("{\n" + String.Join(",\n", fields.Select(kv =>
            "  " + Json.Serialize(kv.Key) + ": " + Json.Serialize(kv.Value))) + "\n}\n");
        Res.Check(bytes.Length <= 16384, "Keep mod.json under 16 KB.");
        return bytes;
    }

    public static void Ensure(string folder)
    {
        string path = Path.Combine(folder, "mod.json");
        Workspace.CheckPath(path);
        if (File.Exists(path)) return;
        Directory.CreateDirectory(folder);
        Archive.NewFile(path, Encode(DefaultFields(folder)));
    }

    public ModDetails(Workspace w) : base("Mod details   /   " + Path.GetFileName(w.mod), 600, 382)
    {
        string path = Path.Combine(w.mod, "mod.json");
        Workspace.CheckPath(path);
        var data = DefaultFields(w.mod);
        string original = File.Exists(path) ? File.ReadAllText(path) : null;
        if (original != null)
        {
            var fields = Json.Deserialize<Dictionary<string,object>>(original);
            Res.Check(fields != null && fields.Values.All(v => v is string), "Use text values in mod.json.");
            foreach (var item in fields) data[item.Key] = (string)item.Value;
        }
        LabelAt("MOD.JSON    /    The folder name identifies this mod in replays.", 18, 12, 556);
        var inputs = new TextBox[4];
        string[] titles = { "Display name", "Version", "Author", "Description" };
        int[] limits = { 95, 31, 79, 135 };
        for (int i=0;i<4;i++) {
            LabelAt(titles[i], 18, 60+i*49, 125);
            var input = inputs[i] = Input(data[KeysInOrder[i]]);
            input.MaxLength = limits[i];
            input.Multiline = i == 3;
            Put(input, 151, 62+i*49, 425, i==3 ? 88 : 32);
        }
        Put(ActionButton("Save details", () => {
            Workspace.CheckPath(path);
            Res.Check((File.Exists(path) ? File.ReadAllText(path) : null) == original, "Mod details changed on disk. Reopen this window.");
            for (int i=0;i<4;i++)
                data[KeysInOrder[i]] = inputs[i].Text.Trim().Replace("\r","").Replace("\n"," ");
            SaveAsset(w,path,Encode(data));
            DialogResult = DialogResult.OK;
        }, 150, true), 426, 322, 150);
        Put(ActionButton("Cancel", Close), 306, 322, 108);
    }
}
