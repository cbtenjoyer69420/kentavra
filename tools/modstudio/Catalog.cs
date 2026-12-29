using System;
using System.IO;
using System.Linq;
using System.Text;
using System.Collections.Generic;
using System.Text.RegularExpressions;

// Numeric IDs below are decimal. See simload.c, g2_a.h, dmgsys.c, pbacreate.c,
// physglue.c, g5_b.h and mission/equip.c for the v1.09 disk layouts.
static class Catalog
{
    public static bool Model(Archive a, int id)
    {
        return a.Name == "RESTNOBJ" && (id >= 1343 && id <= 1362 || id >= 877 && id <= 883);
    }

    public static bool Suit(Archive a, int id)
    {
        return a.Name == "RESTNOBJ" && id >= 800 && id <= 876;
    }

    public static bool Music(Archive a, int id)
    {
        return a.Name == "RESSOUND" && id >= 2205 && id <= 2221;
    }

    public static string Label(Archive a, int id)
    {
        if (id >= 10000 && id <= 15999)
            return "Added resource · type " + a.FileData.Kind(id);
        if (Model(a, id))
            return "3D models";
        if (Suit(a, id))
            return "PBA " + (id - 800) / 7 + " · part " + (id - 800) % 7;
        if (Music(a, id))
            return "Music · XMIDI bank";
        if (a.Name.StartsWith("RESPLNT"))
        {
            if (id == 48)
                return "Terrain textures · 64 px";
            if (id == 49)
                return "Terrain textures · 16 px";
            if (id == 50)
                return "Palette · RGB colors";
            if (id == 51)
                return "Terrain names";
        }

        if (a.Name.StartsWith("SKY"))
        {
            if (id == 152)
                return "Sky sprites & clouds";
            if (id == 153)
                return "Sky layout";
            if (id == 154)
                return "Star field";
        }

        if (a.Name == "RESTNOBJ")
        {
            if (id >= 1160 && id <= 1163)
                return "Plants & rocks";
            if (id >= 1165 && id <= 1193)
                return "Effect frames";
            if (id >= 1371 && id <= 1374)
                return "Model references";
            if (id >= 884 && id <= 886)
                return "PBA skeleton";
            if (a.FileData.Kind(id) == 2)
                return "Sprites & textures";
        }

        if (a.Name == "RESSIM")
        {
            string[] classes =
            {
                "PBA",
                "Vehicle",
                "Aircraft",
                "Installation"
            };
            if (id >= 901 && id <= 904)
                return classes[id - 901] + " HP";
            if (id >= 910 && id <= 913)
                return classes[id - 910] + " subsystems";
            if (id >= 918 && id <= 924)
                return new[]
                {
                    "Object HP",
                    "PBA types",
                    "Vehicle types",
                    "Aircraft types",
                    "Installation meters",
                    "Weapons · ordnance",
                    "Blast damage & radius"
                }[id - 918];
            if (id >= 925 && id <= 926)
                return "Camera zoom";
            if (id == 935)
                return "Difficulty scaling";
        }

        switch (id)
        {
            case 211:
                return "Pilot portraits";
            case 215:
                return "Loadout portraits";
            case 364:
                return "Pilot names";
            case 366:
                return "Weapons & equipment names";
            case 381:
            case 382:
            case 383:
            case 384:
            case 385:
                return "Object names";
            case 538:
                return "Squad strip";
            case 750:
                return "Cockpit";
            case 751:
                return "Goggles";
            case 752:
                return "Helmet frame";
            case 1451:
                return "Dossiers & terminal";
            case 1463:
                return "Dossier stats";
            case 1700:
            case 1701:
                return "Mission timing";
            case 1702:
                return "Squad size";
            case 1703:
                return "Fixed squad";
            case 1704:
            case 1705:
                return "Mission kits";
            case 1706:
                return "Operation names";
            case 1709:
                return "Campaign order";
            case 1719:
                return "Pilot templates";
            case 1781:
                return "Saved squad";
        }

        switch (a.FileData.Kind(id))
        {
            case 1:
                return "Text";
            case 2:
                return "Bitmap frames";
            case 3:
                return "Font";
            case 6:
                return "Color lookup";
            case 7:
                return "Sound · VOC";
            default:
                return (a.FileData.Flags(id) & 2) != 0 ? "Record table" : "Binary";
        }
    }

    public static string[] Names(Archive a, Workspace ws, int id, byte[][] parts)
    {
        var labels = Enumerable.Repeat("", parts.Length).ToArray();
        if (Model(a, id))
            return parts.Select(b => Encoding.ASCII.GetString(b, 0, Math.Min(8, b.Length)).TrimEnd('\0')).ToArray();
        if (a.FileData.Kind(id) == 1)
            return parts.Select(b => Studio.TextOf(b).Replace("\n", " ").Replace("\r", " ")).ToArray();
        if (a.Name == "RESSIM")
        {
            int key = id == 923 ? 366 : id == 918 ? 381 : id >= 901 && id <= 904 ? id - 901 + 382 : id >= 910 && id <= 913 ? id - 910 + 382 : id >= 919 && id <= 922 ? id - 919 + 382 : 0;
            if (key != 0)
            {
                string path = Path.Combine(Path.GetDirectoryName(a.PathName), "RESGAME.RES");
                if (ws != null && File.Exists(ws.Source("DATA/RESGAME.RES")))
                    path = ws.Source("DATA/RESGAME.RES");
                if (File.Exists(path))
                {
                    var names = new Res(path).Items(key);
                    for (int i = 0; i < Math.Min(names.Length, parts.Length); i++)
                        labels[i] = Studio.TextOf(names[i]);
                }
            }
        }

        if (a.Name.StartsWith("RESPLNT") && id == 50)
            for (int i = 0; i < parts.Length; i++)
                labels[i] = "Index " + (256 - parts.Length + i);
        return labels;
    }

    public static byte[] TextEdit(byte[] previous, string text)
    {
        text = text.Replace("\r", "");
        // The game passes many strings directly to printf-style functions.
        Func<string, IEnumerable<string>> tokens = s => Regex.Matches(s, @"%(?:%|[-+ #0-9.*]*[hl]*[a-zA-Z])|%").Cast<Match>().Select(m => m.Value);
        Res.Check(tokens(Studio.TextOf(previous)).SequenceEqual(tokens(text)), "Keep format codes such as %s and %d in the original order.");
        Res.Check(text.Length <= Math.Max(0, previous.Length - 1), "Keep text within the original DOS field length.");
        return Studio.Bytes(text);
    }

    public static List<Field> Fields(Archive a, int id, int index, byte[] b)
    {
        var f = new List<Field>();
        if (a.Name == "RESSIM")
        {
            if (id == 923 && index > 0 && b.Length == 36)
            {
                f.Add(new Field("Direct damage", 5, 2));
                f.Add(new Field("Range (×6 m)", 14, 2, 1, 32767));
                f.Add(new Field("Speed (16.16)", 16, 4, 1, int.MaxValue));
                f.Add(new Field("Ammo / falloff", 10, 2));
                f.Add(new Field("Recoil", 31));
                f.Add(new Field("Impact", 32));
            }

            if (id == 924 && b.Length == 9 && index > 0)
            {
                f.Add(new Field("Blast damage", 0, 2));
                f.Add(new Field("Radius (16.16)", 2, 4, 1, int.MaxValue));
            }

            if (b.Length == 3 && (id >= 901 && id <= 904 || id == 918))
                f.Add(new Field("Hit points", id == 918 ? 1 : 0, 2));
            if (id >= 910 && id <= 913)
                for (int i = 0; i + 1 < b.Length; i += 2)
                    f.Add(new Field("System " + (i / 2), i, 2));
            if (id == 919 || id == 920)
            {
                f.Add(new Field("Meter maximum", 0, 2));
                f.Add(new Field("Meter rate", 2, 2));
            }
        }

        if (a.Name.StartsWith("RESPLNT") && id == 50 && b.Length == 3)
            for (int i = 0; i < 3; i++)
                f.Add(new Field(new[] { "Red", "Green", "Blue" }[i], i));
        if (a.Name.StartsWith("SKY") && id == 153 && b.Length >= 32)
        {
            f.Add(new Field("Fill color index", 2, 2, 0, 255));
            for (int i = 0; i < Res.U(b, 0) && i * 12 + 44 <= b.Length; i++)
            {
                int offset = 32 + 12 * i;
                f.Add(new Field("Heading " + i, offset, 2));
                f.Add(new Field("Pitch " + i, offset + 2, 2));
            }
        }

        if (a.Name == "RESMISS" && id == 1719 && index < 16 && b.Length == 20)
        {
            f.Add(new Field("Role", 3, 1, 0, 5));
            f.Add(new Field("Clan", 4, 1, 0, 12));
            for (int i = 0; i < 5; i++)
                f.Add(new Field(new[] { "Weapon", "Skill 2", "Skill 3", "Electronics", "Demolition" }[i], 13 + i, 1, 0, 10));
        }

        return f;
    }
}

class Field
{
    public string Name;
    public int Offset, Bytes, Min, Max;
    public Field(string name, int offset, int bytes = 1, int min = 0, int max = -1)
    {
        Name = name;
        Offset = offset;
        Bytes = bytes;
        Min = min;
        Max = max < 0 ? (bytes == 1 ? 255 : 65535) : max;
    }

    public int Get(byte[] b)
    {
        return Bytes == 1 ? b[Offset] : Bytes == 2 ? Res.U(b, Offset) : Res.I(b, Offset);
    }

    public void Set(byte[] b, int value)
    {
        Res.Check(value >= Min && value <= Max, Name + " must be between " + Min + " and " + Max + ".");
        Buffer.BlockCopy(BitConverter.GetBytes(value), 0, b, Offset, Bytes);
    }
}
