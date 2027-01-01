using System;
using System.Collections.Generic;
using System.Linq;
using System.Text;
using System.IO;
using System.Text.RegularExpressions;
using System.Globalization;

// Keep the file format aligned with port/mods/pba.c and port/include/pba.h.
class SuitSpec
{
    public static readonly string[] Bases =
    {
        "scout",
        "standard",
        "heavy",
        "pirate"
    };
    public static readonly string[] Models =
    {
        "Scout",
        "Standard",
        "Heavy",
        "Hegemony Stinger",
        "Hegemony Assault",
        "Hegemony Juggernaut",
        "Clone Warrior Mk I",
        "Clone Warrior Mk II",
        "Clone Warrior Mk III",
        "Pirate",
        "Alternate"
    };
    static readonly string[] Fields =
    {
        "base",
        "weapons",
        "equipment",
        "model",
        "speed",
        "armor",
        "energy",
        "arms",
        "legs"
    };
    static readonly string[] Units = { "speed_kph", "armor_points", "energy_units" };
    public int Base = 1, Model = 1, Equipment, Speed = 100, Armor = 100, Energy = 100, Arms = 2, Legs = 2;
    public decimal Kph, ArmorPoints, EnergyUnits;
    public bool PilotLoadout;
    public int[] Weapons =
    {
        4,
        0,
        5,
        0
    };
    public static string FileFor(Workspace ws)
    {
        return Path.Combine(ws.mod, "PBA", "suit.txt");
    }

    public static int ModelFor(Workspace ws)
    {
        if (ws == null || !File.Exists(FileFor(ws)))
            return 1;
        return Read(File.ReadAllBytes(FileFor(ws))).Model;
    }

    public static bool WholeArm(int w)
    {
        return w == 10 || w >= 12 && w <= 14;
    }

    public void Validate()
    {
        Res.Check(Base >= 0 && Base < Bases.Length && Model >= 0 && Model < Models.Length, "Invalid suit or model.");
        Res.Check(Equipment >= 0 && Equipment <= 11, "Equipment must be 0 to 11.");
        Res.Check(Speed >= 25 && Speed <= 200 && Armor >= 25 && Armor <= 250 && Energy >= 25 && Energy <= 250, "Check the speed, armor and energy percentages.");
        Res.Check((Kph == 0 || Kph >= 1 && Kph <= 200) && ArmorPoints >= 0 && ArmorPoints <= 32767 &&
            EnergyUnits >= 0 && EnergyUnits <= 6553.5m, "Invalid suit ratings.");
        Res.Check((Arms == 2 || Arms == 4) && (Legs == 2 || Legs == 4), "Native limb counts must be two or four. Use the pose editor for custom rigs.");
        Res.Check(Weapons.Length == 4 && Weapons[0] != 0, "Choose a primary weapon for the left arm.");
        for (int i = 0; i < 4; i++)
        {
            Res.Check(Weapons[i] >= 0 && Weapons[i] <= 17, "Weapon IDs range from 0 to 17.");
            if (WholeArm(Weapons[i]))
                Res.Check((i & 1) == 0 && Weapons[i + 1] == 0, "A full-arm weapon needs the first slot and an empty second slot.");
        }
    }

    static int Number(string s)
    {
        int n = 0;
        Res.Check(Regex.IsMatch(s, @"^[0-9]+$") && int.TryParse(s, out n), "Expected a nonnegative whole number in suit.txt.");
        return n;
    }

    static decimal Rating(string text)
    {
        decimal n;
        Res.Check(Regex.IsMatch(text, @"^[0-9]+(\.[0-9])?$"), "Expected a rating with at most one decimal place.");
        Res.Check(decimal.TryParse(text, NumberStyles.AllowDecimalPoint, CultureInfo.InvariantCulture, out n) && n > 0, "Expected a positive rating.");
        return n;
    }

    public static SuitSpec Read(byte[] bytes)
    {
        Res.Check(bytes.Length > 0 && bytes.Length <= 8192 && !bytes.Contains((byte)0), "suit.txt must be 1 to 8192 bytes without nulls.");
        var p = new SuitSpec();
        var seen = new HashSet<string>();
        foreach (string line in Encoding.UTF8.GetString(bytes).Split('\n'))
        {
            var item = line.Split('#')[0].Trim(' ', '\r', '\t');
            if (item.Length == 0)
                continue;
            int cut = item.IndexOf('=');
            Res.Check(cut > 0, "Expected key=value in suit.txt.");
            string key = item.Substring(0, cut).Trim().ToLowerInvariant();
            string value = item.Substring(cut + 1).Trim();
            int unit = Array.IndexOf(Units, key);
            Res.Check((Fields.Contains(key) || unit >= 0 || key == "loadout") && seen.Add(unit >= 0 ? Fields[4+unit] : key), "Unknown or duplicate suit.txt field " + key + ".");
            switch (key)
            {
                case "loadout":
                    Res.Check(value.Equals("pilot", StringComparison.OrdinalIgnoreCase), "Expected loadout=pilot.");
                    p.PilotLoadout = true;
                    break;
                case "base":
                    p.Base = Array.IndexOf(Bases, value.ToLowerInvariant());
                    break;
                case "model":
                    p.Model = Number(value);
                    break;
                case "weapons":
                    p.Weapons = value.Split(',').Select(x => Number(x.Trim())).ToArray();
                    break;
                case "equipment":
                    p.Equipment = Number(value);
                    break;
                case "speed":
                    p.Speed = Number(value);
                    break;
                case "armor":
                    p.Armor = Number(value);
                    break;
                case "energy":
                    p.Energy = Number(value);
                    break;
                case "speed_kph":
                    p.Kph = Rating(value);
                    break;
                case "armor_points":
                    p.ArmorPoints = Number(value);
                    Res.Check(p.ArmorPoints > 0, "Armor must be positive.");
                    break;
                case "energy_units":
                    p.EnergyUnits = Rating(value);
                    break;
                case "arms":
                    p.Arms = Number(value);
                    break;
                case "legs":
                    p.Legs = Number(value);
                    break;
            }
        }

        Res.Check(seen.Contains("base") && p.Base >= 0, "A suit needs a recognized base.");
        Res.Check(seen.Contains("weapons") == !p.PilotLoadout && seen.Contains("equipment") == !p.PilotLoadout,
            "Use either loadout=pilot or fixed weapons and equipment.");
        if (!seen.Contains("model"))
            p.Model = new[]
            {
                0,
                1,
                2,
                9
            }[p.Base];
        p.Validate();
        return p;
    }

    public byte[] Encode(byte[] prior)
    {
        Validate();
        string[] values =
        {
            Bases[Base],
            String.Join(",", Weapons),
            Equipment.ToString(),
            Model.ToString(),
            Speed.ToString(),
            Armor.ToString(),
            Energy.ToString(),
            Arms.ToString(),
            Legs.ToString()
        };
        decimal[] exact = { Kph, ArmorPoints, EnergyUnits };
        string text = prior == null ? (PilotLoadout ? "loadout=pilot\r\n" : "") : Encoding.UTF8.GetString(prior);
        if (prior != null)
            Read(prior);
        for (int i = 0; i < Fields.Length; i++)
        {
            if ((prior != null || PilotLoadout) && (Fields[i] == "weapons" || Fields[i] == "equipment"))
                continue;
            string key = Fields[i], match = key;
            if (i >= 4 && i <= 6)
            {
                match = "(?:" + key + "|" + Units[i-4] + ")";
                if (exact[i-4] > 0)
                {
                    key = Units[i-4];
                    values[i] = exact[i-4].ToString("0.#", CultureInfo.InvariantCulture);
                }
            }
            var pattern = new Regex(@"^([ \t]*)" + match + @"([ \t]*=[ \t]*)([^#\r\n]*?)([ \t]*)(?=#|\r?$)", RegexOptions.Multiline | RegexOptions.IgnoreCase);
            if (pattern.IsMatch(text))
                text = pattern.Replace(text, m => m.Groups[1].Value + key + m.Groups[2].Value + values[i] + m.Groups[4].Value);
            else
            {
                if (text.Length > 0 && !text.EndsWith("\n"))
                    text += "\r\n";
                text += key + "=" + values[i] + "\r\n";
            }
        }

        var data = Encoding.UTF8.GetBytes(text);
        Read(data);
        return data;
    }

    public byte[] Save(Workspace ws, byte[] original)
    {
        string file = FileFor(ws);
        var data = Encode(original);
        Workspace.CheckPath(file);
        if (original == null)
        {
            Res.Check(!File.Exists(file), "Another editor created suit.txt. Reopen Suit setup.");
            Directory.CreateDirectory(Path.GetDirectoryName(file));
            Archive.NewFile(file, data);
        }
        else
        {
            Res.Check(File.Exists(file) && File.ReadAllBytes(file).SequenceEqual(original), "suit.txt changed on disk. Reopen Suit setup before saving.");
            if (!original.SequenceEqual(data))
                ToolPanel.SaveAsset(ws, file, data);
        }

        return data;
    }

    // Approximate the native extra pairs for a preview with no custom KRG.
    public static Rig NativePreview(bool arms, bool legs, Rig motion = null)
    {
        var r = motion ?? Rig.Gait(false);
        for (int j = 0; j < 2; j++)
        {
            int side = j == 0 ? -1 : 1;
            if (legs)
            {
                int hip = 2 + j * 7;
                int copy = r.CopyBranch(hip, false, true);
                for (int k = 0; k < r.Keys.Count; k++)
                {
                    var offsets = r.Keys[k].Offsets;
                    offsets[hip][1] += 20;
                    offsets[hip + 1][1] += 15;
                    offsets[hip + 2][1] += 15;
                    offsets[copy][0] += side * 8;
                    offsets[copy][1] -= 22;
                    offsets[copy + 1][0] += side * 18;
                    offsets[copy + 2][0] += side * 18;
                    offsets[copy + 1][1] -= 42;
                    offsets[copy + 2][1] += 2;
                }

                for (int i = 1; i <= 3; i++)
                    r.Nodes[copy + i].Art += 16;
            }

            if (arms)
            {
                int copy = r.CopyBranch(6 + j * 7, false, false);
                foreach (var key in r.Keys)
                {
                    var offsets = key.Offsets;
                    offsets[copy][2] -= 45;
                    offsets[copy][1] -= 10;
                    offsets[copy + 1][0] += side * 34;
                    offsets[copy + 2][0] += side * 10;
                    offsets[copy + 2][1] += 20;
                }

                r.Nodes[copy + 1].Art += 16;
                r.Nodes[copy + 2].Art += 16;
            }
        }

        return r;
    }
}
