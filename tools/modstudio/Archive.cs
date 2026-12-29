using System;
using System.IO;
using System.Linq;
using System.Collections.Generic;

// The source can be an installation, a loose RES or an existing user override.
// Installation files are never write targets. Save As only creates new files.
class Archive
{
    public readonly string PathName, Target, Name;
    public Res FileData { get; private set; }

    class Revision
    {
        public Res Data;
        public int[] Changed;
    }

    List<Revision> undo = new List<Revision>(), redo = new List<Revision>();
    public bool CanUndo
    {
        get
        {
            return undo.Count > 0;
        }
    }

    public bool CanRedo
    {
        get
        {
            return redo.Count > 0;
        }
    }

    Revision Capture()
    {
        return new Revision
        {
            Data = FileData.Snapshot(),
            Changed = Dirty.ToArray()
        };
    }

    void Commit(Revision prior, int id)
    {
        undo.Add(prior);
        if (undo.Count > 24)
            undo.RemoveAt(0);
        redo.Clear();
        if (id >= 0)
            Dirty.Add(id);
    }

    public void History(bool backward)
    {
        var from = backward ? undo : redo;
        var to = backward ? redo : undo;
        if (from.Count == 0)
            return;
        to.Add(Capture());
        var state = from[from.Count - 1];
        from.RemoveAt(from.Count - 1);
        FileData = state.Data;
        Dirty.Clear();
        Dirty.UnionWith(state.Changed);
    }

    public readonly HashSet<int> Dirty = new HashSet<int>();
    public Archive(string path, string target)
    {
        PathName = Path.GetFullPath(path);
        Target = target;
        Name = Path.GetFileNameWithoutExtension(path).ToUpperInvariant();
        FileData = new Res(PathName);
        var ids = FileData.Ids;
        Res.Check(ids.Length > 0 && ids.Distinct().Count() == ids.Length, "Empty archive or duplicate resource IDs.");
    }

    public byte[][] Read(int id)
    {
        if ((FileData.Flags(id) & 2) != 0)
            return FileData.Items(id);
        var raw = FileData.Raw(id);
        int unit = 0;
        if (Name.StartsWith("RESPLNT"))
        {
            if (id == 48)
                unit = 4096;
            if (id == 49)
                unit = 256;
            if (id == 50)
                unit = 3;
        }

        if (unit > 0 && raw.Length % unit == 0)
            return Enumerable.Range(0, raw.Length / unit).Select(i => Res.Cut(raw, i * unit, unit)).ToArray();
        return new[]
        {
            raw
        };
    }

    public void Replace(int id, int index, byte[] value)
    {
        var parts = Read(id);
        if (parts[index].SequenceEqual(value))
            return;
        if (FileData.Kind(id) == 2 && parts[index].Length != value.Length)
        {
            // Palette pointers are relative to the compound resource, including
            // its directory. Shift later frames along with their palettes.
            for (int j = index + 1; j < parts.Length; j++)
            {
                var frame = parts[j];
                if (frame.Length < 28)
                    continue;
                int p = Res.I(frame, 24);
                if (p != 0)
                    BitConverter.GetBytes(checked(p + value.Length - parts[index].Length)).CopyTo(frame, 24);
            }
        }

        var prior = Capture();
        parts[index] = value;
        if ((FileData.Flags(id) & 2) != 0)
            FileData.Table(id, parts);
        else
            FileData.Put(id, parts.Length == 1 ? value : parts.SelectMany(p => p).ToArray());
        Commit(prior, id);
    }

    // Ref indices are stable when appending. The extra directory word moves
    // all embedded palettes four bytes, including that of a duplicated frame.
    public int Append(int id, int index)
    {
        Res.Check((FileData.Flags(id) & 2) != 0, "Only compound resources can take new items.");
        var parts = FileData.Items(id).ToList();
        var copy = (byte[])parts[index].Clone();
        if (FileData.Kind(id) == 2)
        {
            int offset = Res.I(FileData.Raw(id), 2 + 4 * index);
            int dest = FileData.Size(id);
            foreach (var f in parts)
                if (f.Length >= 28 && Res.I(f, 24) != 0)
                    BitConverter.GetBytes(checked(Res.I(f, 24) + 4)).CopyTo(f, 24);
            if (copy.Length >= 28 && Res.I(copy, 24) != 0)
                BitConverter.GetBytes(checked(dest + 4 + Res.I(copy, 24) - offset)).CopyTo(copy, 24);
        }

        var prior = Capture();
        parts.Add(copy);
        FileData.Table(id, parts.ToArray());
        Commit(prior, id);
        return parts.Count - 1;
    }

    public void Add(int id, int kind, int flags, byte[] data)
    {
        var prior = Capture();
        FileData.Add(id, kind, flags, data);
        Commit(prior, id);
    }

    public static void NewFile(string path, byte[] data)
    {
        Workspace.CheckPath(path);
        using (var stream = new FileStream(path, FileMode.CreateNew, FileAccess.Write, FileShare.None))
            stream.Write(data, 0, data.Length);
    }

    public string Backup(string folder)
    {
        Workspace.CheckPath(folder);
        Directory.CreateDirectory(folder);
        string path = Path.Combine(folder, Name + "-" + DateTime.Now.ToString("yyyyMMdd-HHmmss-fffffff") + ".res.bak");
        NewFile(path, FileData.original);
        return path;
    }

    public string Apply(string backupRoot)
    {
        Res.Check(Target != null, "Use Save copy for a loose RES file.");
        Workspace.CheckPath(Target);
        var built = FileData.Build();
        Res.Check(File.ReadAllBytes(PathName).SequenceEqual(FileData.original), "Source changed. Reopen before saving.");
        bool exists = File.Exists(Target);
        Res.Check(exists == String.Equals(PathName, Target, StringComparison.OrdinalIgnoreCase), "The override changed. Reopen before saving.");
        var backup = Backup(backupRoot);
        if (exists)
            Workspace.Write(Target, built);
        else
        {
            Directory.CreateDirectory(Path.GetDirectoryName(Target));
            NewFile(Target, built);
        }

        return backup;
    }

    public void Restore(string backup)
    {
        var previous = new Res(backup);
        Func<int, bool> stock = i => i < 10000 || i > 15999;
        Res.Check(previous.Ids.Where(stock).SequenceEqual(FileData.Ids.Where(stock)) && previous.Ids.Where(stock).All(i => previous.Kind(i) == FileData.Kind(i) && (previous.Flags(i) & 2) == (FileData.Flags(i) & 2)), "This backup has a different resource directory.");
        foreach (int id in previous.Ids)
            if ((previous.Flags(id) & 2) != 0)
                previous.Items(id);
        var prior = Capture();
        FileData.Restore(previous);
        Dirty.Clear();
        Commit(prior, -1);
        Dirty.UnionWith(previous.Ids);
    }
}
