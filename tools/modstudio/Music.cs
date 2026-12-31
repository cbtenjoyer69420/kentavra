using System;
using System.Drawing;
using System.IO;
using System.Linq;
using System.Windows.Forms;
using System.Runtime.InteropServices;
using System.Text;

class Tracks : ToolPanel
{
    [DllImport("winmm.dll", CharSet = CharSet.Unicode)]
    static extern int mciSendString(string command, StringBuilder result, int length, IntPtr handle);
    System.Windows.Media.MediaPlayer media;
    const string Device = "kentavra_studio_midi";
    readonly Workspace ws;
    readonly ListBox list, versions;
    readonly Label detail;
    static readonly string[] Extensions =
    {
        ".mid",
        ".ogg",
        ".mp3",
        ".flac",
        ".wav"
    };
    public static string Track(Workspace w, int number, int slot, string ext)
    {
        Res.Check(number >= 1 && number <= 46 && slot >= 0 && slot <= 16 && Extensions.Contains(ext), "Invalid cue or type.");
        return Path.Combine(w.dest, "Music", "track" + number.ToString("00") + (slot == 0 ? "" : "-" + slot.ToString("00")) + ext);
    }

    string Existing(int i, int slot)
    {
        return Extensions.Select(ext => Track(ws, i + 1, slot, ext)).FirstOrDefault(File.Exists);
    }

    static int Big(byte[] b, int offset, int n)
    {
        Res.Check(offset >= 0 && offset + n <= b.Length, "Truncated MIDI.");
        int result = 0;
        for (int i = 0; i < n; i++)
            result = checked(result * 256 + b[offset + i]);
        return result;
    }

    public static string Inspect(byte[] b, string ext)
    {
        Res.Check(b.Length >= 4, "Empty recording.");
        if (ext == ".wav")
        {
            int rate, channels, bits, length;
            Audio.WaveInfo(b, out rate, out channels, out bits, out length);
            return "WAV   ·   " + rate + " Hz   ·   " + bits + " bit   ·   " + (channels == 1 ? "mono" : "stereo");
        }

        if (ext == ".flac")
        {
            Res.Check(b.Length > 42 && Encoding.ASCII.GetString(b, 0, 4) == "fLaC" && (b[4] & 127) == 0 && Big(b, 5, 3) == 34, "Expected a native FLAC stream.");
            int rate = Big(b, 18, 3) >> 4, channels = ((b[20] >> 1) & 7) + 1;
            int bits = 1 + ((b[20] & 1) << 4) + (b[21] >> 4);
            Res.Check(channels <= 2 && rate >= 4000 && rate <= 192000 && bits >= 4, "Use mono or stereo FLAC at 4–192 kHz.");
            int cursor = 4;
            bool last = false;
            while (!last)
            {
                Res.Check(cursor <= b.Length - 4, "Truncated FLAC metadata.");
                last = (b[cursor] & 128) != 0;
                cursor += 4 + Big(b, cursor + 1, 3);
            }

            Res.Check(cursor < b.Length - 1 && b[cursor] == 255 && (b[cursor + 1] & 254) == 248, "Missing FLAC frames.");
            return "FLAC   ·   " + rate + " Hz   ·   " + bits + " bit   ·   " + (channels == 1 ? "mono" : "stereo");
        }

        if (ext == ".ogg")
        {
            Res.Check(Encoding.ASCII.GetString(b, 0, 4) == "OggS", "Expected OGG audio.");
            return "Ogg Vorbis";
        }

        if (ext == ".mp3")
        {
            Res.Check(Encoding.ASCII.GetString(b, 0, 3) == "ID3" || (b[0] == 255 && (b[1] & 224) == 224), "Expected MP3 audio.");
            return "MP3";
        }

        Res.Check(ext == ".mid" && b.Length >= 14 && b.Length <= 16 * 1024 * 1024 && Encoding.ASCII.GetString(b, 0, 4) == "MThd", "Expected a standard MIDI file up to 16 MB.");
        int header = Big(b, 4, 4), format = Big(b, 8, 2), count = Big(b, 10, 2), division = Big(b, 12, 2);
        Res.Check(header >= 6 && header <= b.Length - 8 && format <= 1 && count > 0 && count <= 256 && (format != 0 || count == 1) && division > 0 && division < 32768, "Use MIDI format 0 or 1 with ticks per quarter note.");
        int pos = 8 + header;
        for (int j = 0; j < count; j++)
        {
            Res.Check(pos <= b.Length - 8 && Encoding.ASCII.GetString(b, pos, 4) == "MTrk", "Missing MIDI track.");
            int n = Big(b, pos + 4, 4);
            Res.Check(n >= 4 && n <= b.Length - pos - 8, "Truncated MIDI track.");
            pos += 8 + n;
        }

        return "MIDI " + format + "   ·   " + count + " tracks   ·   " + division + " PPQ";
    }

    public Tracks(Workspace w) : base("Music   /   " + Path.GetFileName(w.mod), 925, 628)
    {
        ws = w;
        LabelAt("GAME CUE", 14, 8, 362);
        LabelAt("VERSIONS    /    MIDI, WAV, OGG, MP3 or FLAC", 436, 8, 452);
        list = Put(new ListBox { BackColor = PanelColor, ForeColor = Light, IntegralHeight = false }, 20, 50, 400, 508);
        versions = Put(new ListBox { BackColor = PanelColor, ForeColor = Light, IntegralHeight = false }, 440, 50, 462, 331);
        detail = LabelAt("", 437, 387, 468, 65);
        Put(ActionButton("+ Add alternate", () => Import(true), 217, true), 440, 460, 220);
        Put(ActionButton("Set primary", () => Import(false)), 673, 460, 228);
        Put(ActionButton("Preview", Preview), 440, 509, 143);
        Put(ActionButton("Stop", Stop), 590, 509, 91);
        Put(ActionButton("Export file", () =>
        {
            string path = Selected();
            Export("Track|*" + Path.GetExtension(path), Path.GetFileName(path), File.ReadAllBytes(path));
        }), 689, 509, 104);
        Put(ActionButton("Remove", () =>
        {
            string path = Selected();
            if (!Yes("Move " + Path.GetFileName(path) + " to backups?"))
                return;
            Stop();
            Retire(ws, path);
            RefreshTracks(list.SelectedIndex);
        }), 800, 509, 101);
        LabelAt("Alternates play first, then the primary or original, cycling each time the game prepares this cue. Cue transitions still follow the game. Preview uses Windows codecs.", 15, 567, 900, 55);
        list.SelectedIndexChanged += delegate
        {
            if (list.SelectedIndex < 0)
                return;
            Stop();
            versions.Items.Clear();
            for (int i = 0; i <= 16; i++)
            {
                string f = Existing(list.SelectedIndex, i);
                versions.Items.Add((i == 0 ? " Primary        " : " Alternate " + i.ToString("00") + "   ") + (f == null ? (i == 0 ? "Original game cue" : "—") : Path.GetFileName(f)));
            }

            versions.SelectedIndex = 0;
        };
        versions.SelectedIndexChanged += delegate
        {
            Guard(() =>
            {
                Stop();
                if (versions.SelectedIndex < 0)
                    return;
                string path = Existing(list.SelectedIndex, versions.SelectedIndex);
                detail.Text = path == null ? "Choose Add alternate to keep the original available." : Inspect(File.ReadAllBytes(path), Path.GetExtension(path)) + "\n" + Path.GetFileName(path);
            });
        };
        FormClosed += delegate
        {
            Stop();
        };
        RefreshTracks(1);
    }

    void RefreshTracks(int index)
    {
        var shell = new[]
        {
            "Startup",
            "Main menu",
            "Shell",
            "Base",
            "Loading intro",
            "Loading loop"
        };
        var sets = new[]
        {
            "NH",
            "Tha",
            "Sar",
            "Kar",
            "Simulator"
        };
        var parts = new[]
        {
            "Drop",
            "Explore",
            "Peril",
            "Battle",
            "Peril to explore",
            "Battle to peril",
            "Victory",
            "Failure"
        };
        list.Items.Clear();
        for (int i = 0; i < 46; i++)
        {
            string label = i < 6 ? shell[i] : sets[(i - 6) / 8] + "    /    " + parts[(i - 6) % 8];
            int count = Enumerable.Range(0, 17).Count(n => Existing(i, n) != null);
            list.Items.Add("   " + (i + 1).ToString("00") + "     " + label + (count > 0 ? "   ·   " + count + " custom" : ""));
        }

        list.SelectedIndex = index;
    }

    void Import(bool add)
    {
        Stop();
        int i = list.SelectedIndex;
        int slot = add ? Enumerable.Range(1, 16).FirstOrDefault(k => Existing(i, k) == null) : 0;
        Res.Check(!add || slot > 0, "All 16 alternates are in use.");
        string file = OpenPath("MIDI, WAV, OGG, MP3, FLAC|*.mid;*.midi;*.wav;*.ogg;*.mp3;*.flac");
        if (file == null)
            return;
        var ext = Path.GetExtension(file).ToLowerInvariant();
        if (ext == ".midi")
            ext = ".mid";
        var data = File.ReadAllBytes(file);
        string description = Inspect(data, ext);
        string path = Track(ws, i + 1, slot, ext), prior = Existing(i, slot);
        if (!Yes(description + "\n\n" + (add ? "Add alternate" : "Set primary") + " for " + list.SelectedItem + "?\n" + path))
            return;
        if (add)
        {
            Workspace.CheckPath(path);
            Directory.CreateDirectory(Path.GetDirectoryName(path));
            Archive.NewFile(path, data);
        }
        else
        {
            SaveAsset(ws, path, data);
            if (prior != null && !String.Equals(path, prior, StringComparison.OrdinalIgnoreCase))
                Retire(ws, prior);
        }

        RefreshTracks(i);
        versions.SelectedIndex = slot;
    }

    string Selected()
    {
        var path = Existing(list.SelectedIndex, versions.SelectedIndex);
        Res.Check(path != null, "Select an imported version first.");
        return path;
    }

    void Preview()
    {
        string file = Selected();
        Stop();
        if (!file.EndsWith(".mid", StringComparison.OrdinalIgnoreCase))
        {
            var player = new System.Windows.Media.MediaPlayer();
            media = player;
            player.MediaFailed += (s, e) =>
            {
                if (media != player)
                    return;
                Stop();
                detail.Text = "Windows could not preview this file. Kentavra uses its own decoder. " + e.ErrorException.Message;
            };
            player.MediaEnded += delegate
            {
                if (media == player)
                    Stop();
            };
            player.Open(new Uri(Path.GetFullPath(file)));
            player.Play();
            return;
        }

        Res.Check(mciSendString("open \"" + file + "\" type sequencer alias " + Device, null, 0, IntPtr.Zero) == 0 && mciSendString("play " + Device, null, 0, IntPtr.Zero) == 0, "Windows MIDI preview unavailable. Check your MIDI device.");
    }

    void Stop()
    {
        var prior = media;
        media = null;
        if (prior != null)
            prior.Close();
        mciSendString("close " + Device, null, 0, IntPtr.Zero);
    }
}
