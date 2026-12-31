using System;
using System.IO;
using System.Text;
using System.Linq;
using System.Drawing;
using System.Collections.Generic;
using System.Security.Cryptography;
using System.Text.RegularExpressions;

class Workspace
{
    public static bool ValidModName(string name)
    {
        return Regex.IsMatch(name, @"^[a-zA-Z0-9_-][a-zA-Z0-9 _-]{0,62}\z") &&
            !name.Equals("off", StringComparison.OrdinalIgnoreCase) && !name.EndsWith(" ");
    }

    public readonly string root, dest, history, mod;
    public Workspace(string folder, string modFolder)
    {
        root = Path.GetFullPath(folder).TrimEnd(Path.DirectorySeparatorChar);
        mod = Path.GetFullPath(modFolder).TrimEnd(Path.DirectorySeparatorChar);
        var name = Path.GetFileName(mod);
        Res.Check(ValidModName(name), "Choose a mod name of 1 to 63 letters, digits, spaces, _ or -.");
        Res.Check(String.Equals(Path.GetFileName(Path.GetDirectoryName(mod)), "Mods", StringComparison.OrdinalIgnoreCase), "Choose a folder under Kentavra's Mods folder.");
        dest = Path.Combine(mod, "Resources");
        Res.Check(!mod.StartsWith(root + "\\", StringComparison.OrdinalIgnoreCase) && !mod.Equals(root, StringComparison.OrdinalIgnoreCase), "Choose a separate Mods folder outside TNOVA.");
        Res.Check(!root.StartsWith(mod + "\\", StringComparison.OrdinalIgnoreCase), "Keep the game outside your mod folder.");
        CheckPath(dest);
        history = Path.Combine(BackupRoot, "PilotBackups");
    }

    public string BackupRoot
    {
        get
        {
            return Path.Combine(Directory.GetParent(Path.GetDirectoryName(mod)).FullName, "ModStudio", "Backups", Path.GetFileName(mod));
        }
    }

    public string ActiveFile
    {
        get
        {
            return Path.Combine(Path.GetDirectoryName(mod), "active.txt");
        }
    }

    public string ActiveMod
    {
        get
        {
            return File.Exists(ActiveFile) ? File.ReadAllText(ActiveFile).Trim() : "off";
        }
    }

    public void Activate(bool on)
    {
        if (on) ModDetails.Ensure(mod);
        Write(ActiveFile, Encoding.ASCII.GetBytes((on ? Path.GetFileName(mod) : "off") + "\r\n"));
    }

    public string Source(string rel)
    {
        return File.Exists(dest + "/" + rel) ? dest + "/" + rel : root + "/" + rel;
    }

    public Res Read(string rel)
    {
        return new Res(Source(rel));
    }

    public Res Data(string name)
    {
        return Read("DATA/RES" + name + ".RES");
    }

    public string Latest()
    {
        return !Directory.Exists(history) ? null : Directory.GetDirectories(history).Where(x => File.Exists(x + "/done")).OrderByDescending(x => x).FirstOrDefault();
    }

    static string Hash(byte[] b)
    {
        using (var h = SHA256.Create())
            return BitConverter.ToString(h.ComputeHash(b));
    }

    // Validate again immediately before writing. A directory junction in a
    // previously valid workspace could redirect a mod edit into the installation.
    public static void CheckPath(string path)
    {
        for (string p = Path.GetFullPath(path); p != null; p = Path.GetDirectoryName(p))
        {
            try
            {
                Res.Check((File.GetAttributes(p) & FileAttributes.ReparsePoint) == 0, "Choose a local folder without links or junctions: " + p);
            }
            catch (FileNotFoundException)
            {
            }
            catch (DirectoryNotFoundException)
            {
            }
        }
    }

    string Output(string rel)
    {
        Allowed(rel);
        var file = Path.GetFullPath(Path.Combine(dest, rel));
        Res.Check(file.StartsWith(dest + "\\", StringComparison.OrdinalIgnoreCase), "Invalid mod resource path.");
        CheckPath(file);
        return file;
    }

    public static void Write(string file, byte[] b)
    {
        CheckPath(file);
        Directory.CreateDirectory(Path.GetDirectoryName(file));
        var tmp = file + "." + Guid.NewGuid().ToString("N") + ".tmp";
        try
        {
            File.WriteAllBytes(tmp, b);
            if (File.Exists(file))
                File.Replace(tmp, file, null);
            else
                File.Move(tmp, file);
        }
        finally
        {
            if (File.Exists(tmp))
                File.Delete(tmp);
        }
    }

    static void Allowed(string rel)
    {
        Res.Check(Regex.IsMatch(rel, @"^(DATA/RES(BASE|GAME|MISS|PTERM|HELM|HLMHI)|SPEECH/RESBRK(0[1-9]|1[0-8]))\.RES\z"), "Unexpected file " + rel);
    }

    public void Commit(Dictionary<string, byte[]> changes, Dictionary<string, byte[]> originals)
    {
        if (changes.Count == 0)
            return;
        ModDetails.Ensure(mod);
        var dir = history + "/" + DateTime.Now.ToString("yyyyMMdd-HHmmss-fffffff");
        CheckPath(dir);
        Directory.CreateDirectory(dir);
        var lines = new List<string>();
        foreach (var pair in changes)
        {
            var rel = pair.Key;
            var file = Output(rel);
            Res.Check(File.ReadAllBytes(Source(rel)).SequenceEqual(originals[rel]), "Reload first. Changed on disk: " + rel);
            bool exists = File.Exists(file);
            if (exists)
                Write(dir + "/" + rel, File.ReadAllBytes(file));
            lines.Add(rel + "|" + Hash(pair.Value) + "|" + (exists ? "1" : "0"));
        }

        Write(dir + "/manifest", Encoding.UTF8.GetBytes(String.Join("\r\n", lines)));
        var written = new List<string>();
        try
        {
            foreach (var pair in changes)
            {
                Write(Output(pair.Key), pair.Value);
                written.Add(pair.Key);
            }

            Write(dir + "/done", Encoding.ASCII.GetBytes("Complete"));
        }
        catch
        {
            foreach (string rel in written)
            {
                if (File.Exists(dir + "/" + rel))
                    Write(Output(rel), File.ReadAllBytes(dir + "/" + rel));
                else
                    File.Delete(Output(rel));
            }

            throw;
        }
    }

    public void Undo()
    {
        string dir = Latest();
        Res.Check(dir != null, "No saved edits to undo.");
        CheckPath(dir);
        var list = File.ReadAllLines(dir + "/manifest").Select(x => x.Split('|')).ToList();
        foreach (var item in list)
        {
            var f = Output(item[0]);
            Res.Check(Hash(File.ReadAllBytes(f)) == item[1], "Changed since apply. Undo stopped to protect " + item[0]);
            if (item[2] == "1")
                Res.Check(File.Exists(dir + "/" + item[0]), "Missing backup.");
        }

        var prior = new Dictionary<string, byte[]>();
        try
        {
            foreach (var item in list)
            {
                string rel = item[0], file = Output(rel);
                prior[file] = File.ReadAllBytes(file);
                if (item[2] == "1")
                    Write(file, File.ReadAllBytes(dir + "/" + rel));
                else
                    File.Delete(file);
            }

            File.Move(dir + "/done", dir + "/undone");
        }
        catch
        {
            foreach (var pair in prior)
                Write(pair.Key, pair.Value);
            throw;
        }
    }
}

class Studio
{
    public Workspace ws;
    public Dictionary<string, Res> files = new Dictionary<string, Res>();
    public byte[][] names, bios, stats, records;
    public Color[][] colors;
    public string[] roles, clans;
    public static readonly int[] Bases =
    {
        98,
        33,
        131,
        0,
        65,
        165,
        198
    };
    public static string TextOf(byte[] data)
    {
        return Encoding.GetEncoding(437).GetString(data).TrimEnd('\0');
    }

    public static byte[] Bytes(string s)
    {
        var bytes = Encoding.GetEncoding(437).GetBytes(s + "\0");
        Res.Check(TextOf(bytes) == s && !s.Contains("\0"), "Use DOS characters (CP437).");
        return bytes;
    }

    public static bool Hud(int i)
    {
        return i >= 1 && i <= 4;
    }

    public static string FileFor(int i)
    {
        return !Hud(i) ? "BASE" : i % 2 == 1 ? "HLMHI" : "HELM";
    }

    // Freefall shlist.c shell_2C0304 uses 0xD7 for the loadout header, not 0xD3.
    public static int ImageId(int i, int v)
    {
        return i == 5 ? 215 : i == 0 ? 211 : i <= 2 ? 540 + v : 538;
    }

    public static int Index(int i, int v)
    {
        return i == 1 || i == 2 ? 0 : v;
    }

    public Studio(Workspace w)
    {
        ws = w;
        foreach (var key in new[]
        {
            "BASE",
            "HELM",
            "HLMHI",
            "MISS",
            "PTERM",
            "GAME"
        }

        )
            files[key] = ws.Data(key);
        names = files["GAME"].Items(364);
        bios = files["PTERM"].Items(1451);
        stats = files["PTERM"].Items(1463);
        records = files["MISS"].Items(1719);
        roles = files["GAME"].Items(366).Skip(104).Take(6).Select(TextOf).ToArray();
        clans = bios.Skip(186).Take(13).Select(TextOf).ToArray();
        roles[0] = "Unassigned";
        clans[0] = "None";
        colors = new[]
        {
            Art.Palette(files["GAME"], 448),
            Art.Palette(ws.Data("HELMN"), 750, ws.Data("PLNT0"))
        };
    }

    public string Name(int v)
    {
        return TextOf(names[98 + v]);
    }

    public byte[] Frame(int i, int v)
    {
        return files[FileFor(i)].Items(ImageId(i, v))[Index(i, v)];
    }

    public Res Voice(int v)
    {
        return ws.Read(Audio.FileName(Audio.Bank(v)));
    }

    public Dictionary<string, byte[]> changes = new Dictionary<string, byte[]>();
    public Dictionary<string, byte[]> originals = new Dictionary<string, byte[]>();
    void Stage(string rel, Res r)
    {
        Res.Check(File.ReadAllBytes(ws.Source(rel)).SequenceEqual(r.original), "Changed on disk. Reload before editing " + rel);
        originals[rel] = r.original;
        changes[rel] = r.Build();
    }

    public void Prepare(int v, string[] fields, string bio, int[] values, Dictionary<int, byte[]> images, Res voice)
    {
        changes.Clear();
        var dirty = new HashSet<string>();
        var copy = files.ToDictionary(p => p.Key, p => new Res(p.Value.original));
        var names = copy["GAME"].Items(364);
        var bios = copy["PTERM"].Items(1451);
        var stats = copy["PTERM"].Items(1463);
        var records = copy["MISS"].Items(1719);
        for (int i = 0; i < Bases.Length; i++)
        {
            if (i == 1 && v == 32)
                continue; // No callsign. Index 65 is the player's debrief name.
            int idx = Bases[i] + v;
            if (TextOf(names[idx]) != fields[i])
            {
                names[idx] = Bytes(fields[i]);
                dirty.Add("GAME");
            }
        }

        if (dirty.Contains("GAME"))
            copy["GAME"].Table(364, names);
        if (v < 32 && TextOf(bios[121 + v]) != bio)
        {
            bios[121 + v] = Bytes(bio);
            copy["PTERM"].Table(1451, bios);
            dirty.Add("PTERM");
        }

        if (v < 32)
            for (int i = 0; i < 3; i++)
                if (stats[0][v * 3 + i] != values[i])
                {
                    stats[0][v * 3 + i] = (byte)values[i];
                    copy["PTERM"].Table(1463, stats);
                    dirty.Add("PTERM");
                }

        var offsets = new[]
        {
            3,
            4,
            13,
            14,
            15,
            16,
            17
        };
        if (v < 16)
            for (int i = 0; i < 7; i++)
                if (records[v][offsets[i]] != values[3 + i])
                {
                    records[v][offsets[i]] = (byte)values[3 + i];
                    dirty.Add("MISS");
                }

        if (dirty.Contains("MISS"))
            copy["MISS"].Table(1719, records);
        foreach (var pair in images)
        {
            int i = pair.Key, id = ImageId(i, v);
            string key = FileFor(i);
            var r = copy[key];
            var frames = r.Items(id);
            frames[Index(i, v)] = pair.Value;
            r.Table(id, frames);
            dirty.Add(key);
        }

        foreach (var key in dirty)
            Stage("DATA/RES" + key + ".RES", copy[key]);
        if (voice != null)
            Stage(Audio.FileName(Audio.Bank(v)), voice);
    }
}
