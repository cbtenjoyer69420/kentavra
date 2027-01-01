using System;
using System.Drawing;
using System.IO;
using System.Linq;
using System.Text;
using System.Windows.Forms;

// KMP1 is a host's initial selection. The game sends the resulting stock
// equipment rules to guests, so they don't need this file to join.
class MatchDefaults
{
    public const uint All = 0x7fe7ffff; // port/include/pvp_kit.h, including cars
    public int Mode = 1, Map, Mission = 1;
    public bool Outfit = true, HostHog;
    public uint Allowed = All & ~1u;

    public static bool ValidMission(int n)
    {
        return (n >= 1 && n <= 39 && n != 18 && n != 28) || n == 46 || n == 47;
    }

    bool CanEquip(int first, int end)
    {
        for (int i = first; i < end; i++)
        {
            uint weapons = i % 3 == 0 ? 0x0bfcu : i % 3 == 1 ? 0x1ffcu : 0x7ffcu;
            if ((Allowed & (1u << (22 + i))) != 0 && (Allowed & weapons) != 0) return true;
        }
        return false;
    }

    void Validate()
    {
        Res.Check(Mode >= 1 && Mode <= 5 && Map >= 0 && Map <= 15 && ValidMission(Mission), "Invalid mode, map or mission.");
        Res.Check((Allowed & ~All) == 0, "Unknown equipment in this profile.");
        Res.Check((Allowed & 0x278000u) != 0, "Allow at least one auxiliary system.");
        Res.Check(CanEquip(0, 9), "Allow a suit with a compatible weapon.");
        Res.Check(Mode != 5 || (CanEquip(0, 3) && CanEquip(3, 9)), "Each faction needs a suit with a compatible weapon.");
    }

    public byte[] Encode()
    {
        Validate();
        using (var file = new MemoryStream())
        using (var writer = new BinaryWriter(file))
        {
            writer.Write(Encoding.ASCII.GetBytes("KMP1"));
            writer.Write((byte)Mode);
            writer.Write((byte)Map);
            writer.Write((byte)Mission);
            writer.Write((byte)((Outfit ? 1 : 0) | (HostHog ? 2 : 0)));
            writer.Write(Allowed);
            return file.ToArray();
        }
    }

    public static MatchDefaults Read(byte[] data)
    {
        Res.Check(data.Length == 12 && Encoding.ASCII.GetString(data, 0, 4) == "KMP1" && data[7] < 4,
                  "Invalid multiplayer defaults.");
        var match = new MatchDefaults {
            Mode = data[4], Map = data[5], Mission = data[6], Outfit = (data[7] & 1) != 0,
            HostHog = (data[7] & 2) != 0, Allowed = BitConverter.ToUInt32(data, 8)
        };
        match.Validate();
        return match;
    }
}

class MultiplayerEditor : ToolPanel
{
    static readonly string[] Maps = {
        "Arena", "Coastline", "Grid", "Farms", "Lake", "Flatland", "Valley", "SandDunes",
        "MountainBase", "Lunar", "Wilderness", "IcyPonds", "DeathValley", "Peninsula", "Keep",
        "Campaign terrain"
    };
    static readonly string[] Weapons = {
        "Smoke Grenade", "Grenade Launcher", "Laser", "Multipulsar", "Particle Beam", "Railgun",
        "EM Emitter", "Thermal Disruptor", "Missile Launcher", "Ionic Fusion Rifle", "SIR Mark IV",
        "M-B Cannon", "M-B Accelerator"
    };

    static string Jobs(int mission)
    {
        switch (mission)
        {
            case 5: case 32: return "Electronics and Repair";
            case 21: case 24: case 25: return "Electronics and Demolitions";
            case 23: case 27: case 31: case 34: return "Demolitions";
            case 30: return "Electronics and Flight";
            case 33: return "Electronics";
            case 36: return "Dentonium module for the leader";
            default: return "No specialist assignment";
        }
    }

    CheckedListBox ListAt(string title, string[] names, int x, int y, int height)
    {
        LabelAt(title, x, y, 285);
        var list = Put(new CheckedListBox { CheckOnClick = true, IntegralHeight = false }, x, y + 34, 285, height);
        list.Items.AddRange(names);
        return list;
    }

    public MultiplayerEditor(Workspace ws) : base("Multiplayer defaults   /   " + Path.GetFileName(ws.mod), 915, 566)
    {
        string path = Path.Combine(ws.dest, "Multiplayer.kmp");
        Workspace.CheckPath(path);
        var saved = File.Exists(path) ? MatchDefaults.Read(File.ReadAllBytes(path)) : new MatchDefaults();
        var resources = new Archive(ws.Source("DATA/RESMISS.RES"), null);
        var names = resources.Read(0x6aa);
        int[] missions = resources.Read(0x6ad)[0].Take(47).Select(n => (int)n)
            .TakeWhile(n => n > 0 && (n < 41 || n > 45)).Where(MatchDefaults.ValidMission).ToArray();
        Res.Check(missions.Contains(saved.Mission), "The selected mission is missing from the connected game.");
        LabelAt("These settings open in the host menu. The host can change them before starting a match.", 12, 6, 889);
        LabelAt("Mode", 12, 39, 285);
        var mode = Choice(new[] { "Duel", "Free-for-all", "Team deathmatch", "Co-op", "Hegemony vs Centauri" }, 17, 73, 283);
        LabelAt("Map", 310, 39, 285);
        var map = Choice(Maps, 315, 73, 283);
        LabelAt("Campaign mission", 608, 39, 285);
        var mission = Choice(missions.Select(n => n + "    " + (n <= names.Length ? Studio.TextOf(names[n - 1]) : "Mission " + n)).ToArray(), 613, 73, 283);
        var outfit = Choice(new[] { "Player choice", "Fixed kit" }, 17, 113, 283);
        var side = Choice(new[] { "Host on Centauri", "Host on Hegemony" }, 315, 113, 283);
        var hint = LabelAt("", 608, 101, 286, 49);

        var weapons = ListAt("Allowed weapon families", Weapons, 17, 151, 281);
        var suits = ListAt("Allowed armor", SuitSpec.Models.Take(9).ToArray(), 315, 151, 205);
        var packs = ListAt("Allowed auxiliary systems", new[] { "Auto-Doc", "Dynamo", "Jump Jet Booster", "Universal Backup", "Personal Shield" }, 613, 151, 124);
        var hog = Put(new CheckBox { Text = "Allow Hegemony kits in team modes" }, 315, 404, 284);
        var cars = Put(new CheckBox { Text = "Allow DiegoCar (F8)" }, 315, 437, 284);
        LabelAt("Weapon bans also block Hegemony kits that use that family. Fixed kits can be edited in the lobby.", 613, 316, 283, 76);
        LabelAt("Co-op keeps the mission objectives. Competitive play uses terrain only.", 613, 393, 283, 68);

        var groups = new[] { weapons, suits, packs };
        var bits = new[] { Enumerable.Range(2, 13).ToArray(), Enumerable.Range(22, 9).ToArray(), new[] { 15, 16, 17, 18, 21 } };
        Action update = () => {
            bool coop = mode.SelectedIndex == 3;
            map.Enabled = !coop;
            mission.Enabled = coop || map.SelectedIndex == 15;
            side.Enabled = mode.SelectedIndex == 4;
            hog.Enabled = side.Enabled || mode.SelectedIndex == 2;
            hint.Text = coop && mission.SelectedIndex >= 0 ? Jobs(missions[mission.SelectedIndex]) :
                        mission.Enabled ? "Terrain only" : "Skirmish terrain";
        };
        Action<MatchDefaults> display = m => {
            mode.SelectedIndex = m.Mode - 1;
            map.SelectedIndex = m.Map;
            mission.SelectedIndex = Array.IndexOf(missions, m.Mission);
            outfit.SelectedIndex = m.Outfit ? 0 : 1;
            side.SelectedIndex = m.HostHog ? 1 : 0;
            cars.Checked = (m.Allowed & 1) != 0;
            hog.Checked = (m.Allowed & 2) != 0;
            for (int i = 0; i < groups.Length; i++)
                for (int j = 0; j < bits[i].Length; j++)
                    groups[i].SetItemChecked(j, (m.Allowed & (1u << bits[i][j])) != 0);
            update();
        };
        Func<MatchDefaults> read = () => {
            uint mask = (cars.Checked ? 1u : 0u) | (hog.Checked ? 2u : 0u);
            for (int i = 0; i < groups.Length; i++)
                foreach (int j in groups[i].CheckedIndices) mask |= 1u << bits[i][j];
            return new MatchDefaults { Mode = mode.SelectedIndex + 1, Map = map.SelectedIndex,
                Mission = missions[mission.SelectedIndex], Outfit = outfit.SelectedIndex == 0,
                HostHog = side.SelectedIndex == 1, Allowed = mask };
        };
        mode.SelectedIndexChanged += delegate { update(); };
        map.SelectedIndexChanged += delegate { update(); };
        mission.SelectedIndexChanged += delegate { update(); };
        display(saved);
        Put(ActionButton("Reset to game defaults", () => display(new MatchDefaults())), 17, 509, 200);
        Put(ActionButton("Revert", () => display(saved)), 227, 509, 113);
        Put(ActionButton("Save to mod", () => {
            var next = read();
            SaveAsset(ws, path, next.Encode());
            saved = next;
            Text = "Saved multiplayer defaults   /   " + Path.GetFileName(ws.mod);
        }), 702, 509, 194);
        FormClosing += (s, e) => {
            var m = read();
            if ((m.Mode != saved.Mode || m.Map != saved.Map || m.Mission != saved.Mission ||
                 m.HostHog != saved.HostHog || m.Outfit != saved.Outfit || m.Allowed != saved.Allowed) &&
                !Yes("Discard unsaved multiplayer settings?")) e.Cancel = true;
        };
    }
}
