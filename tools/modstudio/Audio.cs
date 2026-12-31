using System;
using System.IO;
using System.Text;
using System.Linq;

static class Audio
{
    public static int Bank(int pilot)
    {
        return pilot < 16 ? pilot : pilot < 24 ? 17 : pilot < 32 ? 16 : 18;
    }

    public static string FileName(int bank)
    {
        return "SPEECH/RESBRK" + bank.ToString("00") + ".RES";
    }

    public static int Rate(byte[] v)
    {
        if (v.Length >= 42 && v[26] == 9)
            return Res.I(v, 30);
        Res.Check(v.Length >= 32 && v[26] == 1, "Unsupported VOC block.");
        return v[30] == 166 ? 11025 : 1000000 / (256 - v[30]);
    }

    public static byte[] Samples(byte[] v)
    {
        Res.Check(v.Length > 32 && v[0] == 67 && (v[26] == 1 && v[31] == 0 || v.Length >= 42 && v[26] == 9 && v[34] == 8 && v[35] == 1 && Res.U(v, 36) == 0), "Unsupported VOC");
        int p = v[26] == 1 ? 32 : 42;
        return Res.Cut(v, p, 30 + (Res.I(v, 27) & 0xffffff) - p);
    }

    public static byte[] Voc(byte[] voice, byte[] pcm)
    {
        Res.Check(pcm.Length > 0 && pcm.Length <= 330750, "Use 0–30 seconds of audio per line.");
        var b = Res.Cut(voice, 0, 32);
        b[22] = 10;
        b[23] = 1;
        b[24] = 41;
        b[25] = 17;
        b[26] = 1;
        BitConverter.GetBytes(pcm.Length + 2).CopyTo(b, 27);
        b[30] = 166;
        b[31] = 0;
        return b.Concat(pcm).Concat(new byte[1]).ToArray();
    }

    public static byte[] Wav(byte[] samples, int rate = 11025)
    {
        using (var m = new MemoryStream())
        using (var w = new BinaryWriter(m))
        {
            w.Write(Encoding.ASCII.GetBytes("RIFF"));
            w.Write(36 + samples.Length + (samples.Length & 1));
            w.Write(Encoding.ASCII.GetBytes("WAVEfmt "));
            w.Write(16);
            w.Write((short)1);
            w.Write((short)1);
            w.Write(rate);
            w.Write(rate);
            w.Write((short)1);
            w.Write((short)8);
            w.Write(Encoding.ASCII.GetBytes("data"));
            w.Write(samples.Length);
            w.Write(samples);
            if (samples.Length % 2 == 1)
                w.Write((byte)0);
            return m.ToArray();
        }
    }

    // Music keeps its original PCM. Only speech is converted to 11025 Hz.
    public static int WaveInfo(byte[] b, out int rate, out int ch, out int bits, out int len)
    {
        Res.Check(b.Length >= 12 && Res.I(b, 0) == 0x46464952 && Res.I(b, 8) == 0x45564157, "Choose a PCM WAV file.");
        rate = ch = bits = len = 0;
        int p = 0;
        for (int a = 12; a <= b.Length - 8;)
        {
            int id = Res.I(b, a), n = Res.I(b, a + 4);
            a += 8;
            Res.Check(n >= 0 && n <= b.Length - a, "Invalid WAV chunk.");
            if (id == 0x20746d66)
            {
                Res.Check(n >= 16 && Res.U(b, a) == 1, "Use integer PCM WAV.");
                ch = Res.U(b, a + 2);
                rate = Res.I(b, a + 4);
                bits = Res.U(b, a + 14);
            }

            if (id == 0x61746164)
            {
                p = a;
                len = n;
                break;
            }

            a += n + (n & 1);
        }

        Res.Check(p > 0 && rate >= 4000 && rate <= 192000 && (ch == 1 || ch == 2) && (bits == 8 || bits == 16 || bits == 24 || bits == 32), "Use mono or stereo 8–32 bit PCM WAV.");
        Res.Check(len >= bits / 8 * ch, "Empty WAV file.");
        return p;
    }

    public static byte[] ReadWave(byte[] b)
    {
        int rate, ch, bits, len;
        int p = WaveInfo(b, out rate, out ch, out bits, out len);
        int stride = bits / 8 * ch, frames = len / stride;
        Res.Check(frames > 0 && frames <= 30 * rate, "Choose a line under 30 seconds.");
        var dst = new byte[(int)Math.Round(frames * 11025.0 / rate)];
        for (int i = 0; i < dst.Length; i++)
        {
            int start = (int)((long)i * rate / 11025), end = Math.Min(frames, Math.Max(start + 1, (int)((long)(i + 1) * rate / 11025)));
            int sum = 0;
            for (int j = p + start * stride; j < p + end * stride; j += bits / 8)
                sum += bits == 8 ? b[j] * 256 : 32768 + BitConverter.ToInt16(b, j + bits / 8 - 2);
            dst[i] = (byte)(sum / ((end - start) * ch * 256));
        }

        return dst;
    }
}
