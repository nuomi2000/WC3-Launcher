using System.Diagnostics;
using System.IO;
using System.Runtime.ExceptionServices;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using static war3launcherWPF.Services.MapArchiveNative;
using static war3launcherWPF.Services.SafeArchiveIo;

namespace war3launcherWPF.Services;

public sealed record MapArchiveEntry(string Name, uint Size, uint CompressedSize, uint Flags, uint BlockIndex, uint HashIndex, uint Locale)
{
    public string Extension => Path.GetExtension(Name).ToLowerInvariant();
    public bool UnknownName => Name.Length >= 13 && Name.StartsWith("File", StringComparison.OrdinalIgnoreCase) && Name[12] == '.' &&
        Name.AsSpan(4, 8).IndexOfAnyExceptInRange('0', '9') < 0;
    public bool InternalName => Name.Equals("(listfile)", StringComparison.OrdinalIgnoreCase) ||
        Name.Equals("(attributes)", StringComparison.OrdinalIgnoreCase) || Name.Equals("(signature)", StringComparison.OrdinalIgnoreCase);
    public string SizeText => $"{Size:N0} B";
    public string FlagsText => $"0x{Flags:X8}";
    public string Kind => UnknownName ? "未知檔名" : Extension.TrimStart('.').ToUpperInvariant();
}

public sealed record MapArchiveSummary(ulong HeaderOffset, uint Version, uint SectorSize, uint MaxFiles, uint FileCount, uint Flags, string MapName)
{
    public string Description => $"MPQ {Version + 1}.0 · {FileCount:N0} 個檔案 · 容量 {MaxFiles:N0} · 區塊 {SectorSize:N0} B";
    public string Protection => (Flags & 0x1C) != 0 ? "偵測到異常或保護結構；強制修改仍可能失敗，原始檔會保留。" : "檔案結構可正常讀取。";
}

public sealed record MapTableRow(int Index, string Column1, string Column2, string Column3, string Column4);

// Every write takes place on a sibling copy. Only a closed and verified MPQ replaces the original.
public sealed class MapArchiveEditor : IDisposable
{
    public const int MaxPreviewBytes = 64 * 1024 * 1024;
    public string FilePath { get; }
    public bool ReadOnly { get; set; } = true;
    public bool ForceVersion1 { get; private set; }
    public string? LastBackup { get; private set; }
    public bool HasBackup => GetPreferredBackupPath() != null;

    private readonly List<string> _listfiles = new();
    private readonly Dictionary<string, string> _ownedLists = new();
    private string? _analysisListfile;
    private bool _disposed;
    private static readonly Lazy<string> DefaultListfile = new(WriteDefaultListfile);
    private byte[] _baseline;

    public MapArchiveEditor(string path, bool forceVersion1 = false)
    {
        FilePath = Path.GetFullPath(path);
        ForceVersion1 = forceVersion1;
        _baseline = Fingerprint(FilePath);
        _listfiles.Add(DefaultListfile.Value);
        WithReadArchive(_ => true);
    }

    private T WithReadArchive<T>(Func<ArchiveHandle, T> action)
    {
        lock (Gate) { using var archive = OpenArchive(FilePath, true); return action(archive); }
    }

    public static string? FindSebakBackupPath(string? mapFilePath)
    {
        if (string.IsNullOrWhiteSpace(mapFilePath)) return null;
        string sebak = mapFilePath + ".sebak";
        if (File.Exists(sebak)) return sebak;
        string? dir = Path.GetDirectoryName(mapFilePath);
        string file = Path.GetFileName(mapFilePath);
        if (string.IsNullOrEmpty(dir) || string.IsNullOrEmpty(file) || !Directory.Exists(dir)) return null;
        return Directory.EnumerateFiles(dir, file + ".sebak.*")
            .Where(p => Path.GetFileName(p).StartsWith(file + ".sebak.", StringComparison.OrdinalIgnoreCase))
            .OrderByDescending(static p => p, StringComparer.OrdinalIgnoreCase).FirstOrDefault();
    }

    public string? GetPreferredBackupPath() =>
        !string.IsNullOrEmpty(LastBackup) && File.Exists(LastBackup) ? LastBackup : FindSebakBackupPath(FilePath);

    private static bool ValidateBackupArchive(string backupPath, bool preferForceVersion1, IReadOnlyList<string> listfiles)
    {
        ExceptionDispatchInfo? firstFailure = null;
        foreach (bool forceV1 in (bool[])[preferForceVersion1, !preferForceVersion1])
        {
            try
            {
                Check(Open(backupPath, 0x100u | (forceV1 ? 0x80000u : 0u), out var archive));
                using (archive) { foreach (string list in listfiles) Check(ListFile(archive, list)); _ = Enumerate(archive); }
                return forceV1;
            }
            catch (Exception ex) when (firstFailure == null) { firstFailure = ExceptionDispatchInfo.Capture(ex); }
            catch when (firstFailure != null) { firstFailure.Throw(); }
        }
        firstFailure?.Throw();
        return preferForceVersion1;
    }

    public string RestoreBackup()
    {
        lock (Gate)
        {
            ObjectDisposedException.ThrowIf(_disposed, this);
            if (ReadOnly) throw new InvalidOperationException("目前為唯讀模式，請先關閉「唯讀」。");
            string backup = GetPreferredBackupPath() ?? throw new FileNotFoundException("找不到此地圖的 .sebak 備份檔。");
            RejectExportLinks(FilePath, allowCloudAncestors: true);
            RejectExportLinks(backup, allowCloudAncestors: true);
            ForceVersion1 = ValidateBackupArchive(backup, ForceVersion1, _listfiles);
            ReplaceAtomicallyFromBackup(backup, FilePath);
            _baseline = Fingerprint(FilePath);
            return backup;
        }
    }

    public static string RestoreSebakFile(string mapFilePath)
    {
        if (string.IsNullOrWhiteSpace(mapFilePath) || !File.Exists(mapFilePath))
            throw new FileNotFoundException("找不到指定的地圖檔案。", mapFilePath);
        string fullPath = Path.GetFullPath(mapFilePath);
        RejectExportLinks(fullPath, allowCloudAncestors: true);
        string sebak = FindSebakBackupPath(fullPath) ?? throw new FileNotFoundException("找不到此地圖的 .sebak 備份檔。", fullPath + ".sebak");
        RejectExportLinks(sebak, allowCloudAncestors: true);
        lock (Gate)
        {
            _ = ValidateBackupArchive(sebak, false, [DefaultListfile.Value]);
            ReplaceAtomicallyFromBackup(sebak, fullPath);
            return sebak;
        }
    }

    private static void ClearReadOnly(string path)
    {
        if (File.Exists(path) && (File.GetAttributes(path) & FileAttributes.ReadOnly) is var attrs && attrs != 0)
            File.SetAttributes(path, File.GetAttributes(path) & ~FileAttributes.ReadOnly);
    }

    private static void ReplaceAtomicallyFromBackup(string backupPath, string targetPath)
    {
        RejectExportLinks(backupPath, allowCloudAncestors: true);
        AtomicWrite(targetPath, tmp => { File.Copy(backupPath, tmp, overwrite: false); ClearReadOnly(tmp); }, ClearReadOnly);
    }

    private static string WriteDefaultListfile()
    {
        using var stream = typeof(MapArchiveEditor).Assembly.GetManifestResourceStream("MapEditor.Listfile")!;
        using var memory = new MemoryStream();
        stream.CopyTo(memory);
        byte[] data = memory.ToArray(), hashBytes = SHA256.HashData(data);
        bool elevated = IsRunningElevated();
        string folder = GetMapEditorCacheRoot(elevated);
        if (elevated) { EnsureProtectedAdminDirectory(Path.GetDirectoryName(folder)!); EnsureProtectedAdminDirectory(folder); }
        else EnsureSafeDirectory(folder);

        string path = Path.Combine(folder, "listfile-" + Convert.ToHexString(hashBytes) + ".txt");
        RejectExportLinks(path);
        if (!File.Exists(path) || !Fingerprint(path).SequenceEqual(hashBytes))
        {
            string temp = path + "." + Guid.NewGuid().ToString("N");
            RejectExportLinks(temp);
            try { File.WriteAllBytes(temp, data); RejectExportLinks(path); File.Move(temp, path, true); }
            finally { SafeDelete(temp); }
        }
        return path;
    }

    private static byte[] Fingerprint(string path) { using var stream = File.OpenRead(path); return SHA256.HashData(stream); }

    private ArchiveHandle OpenArchive(string path, bool readOnly)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        Check(Open(path, (readOnly ? 0x100u : 0) | (ForceVersion1 ? 0x80000u : 0), out var archive));
        try { foreach (string list in _listfiles) Check(ListFile(archive, list)); return archive; }
        catch { archive.Dispose(); throw; }
    }

    private static List<MapArchiveEntry> Enumerate(ArchiveHandle archive)
    {
        var entries = new List<MapArchiveEntry>();
        bool overflow = false;
        EntryCallback callback = (name, size, compressed, flags, block, hash, locale) =>
        {
            if (entries.Count >= 1_000_000) { overflow = true; return; }
            entries.Add(new(Marshal.PtrToStringUTF8(name) ?? "", size, compressed, flags, block, hash, locale));
        };
        Check(List(archive, callback));
        GC.KeepAlive(callback);
        if (overflow) throw new InvalidDataException("檔案表超過 100 萬筆，無法安全顯示。");
        return entries.OrderBy(e => e.Name, StringComparer.OrdinalIgnoreCase).ThenBy(e => e.Locale).ToList();
    }

    public IReadOnlyList<MapArchiveEntry> GetEntries() => WithReadArchive(Enumerate);

    // Single-open read-only entry listing without computing a full-file SHA-256 baseline (used by ModConflictScanner).
    internal static IReadOnlyList<MapArchiveEntry> ListEntriesReadOnlyFast(string path)
    {
        string full = Path.GetFullPath(path), defaultList = DefaultListfile.Value;
        lock (Gate)
        {
            Check(Open(full, 0x100u, out var archive));
            using (archive) { Check(ListFile(archive, defaultList)); return Enumerate(archive); }
        }
    }

    private static byte[] GetInfo(ArchiveHandle archive, uint kind, int limit = MaxPreviewBytes)
    {
        uint error = Info(archive, kind, null, 0, out uint length);
        if (error != 0 && error != 122) Check(error);
        if (length > limit) throw new InvalidDataException("MPQ 表格過大。");
        byte[] bytes = new byte[length];
        Check(Info(archive, kind, bytes, length, out _));
        return bytes;
    }

    public MapArchiveSummary GetSummary() => WithReadArchive(archive =>
    {
        uint Int(uint kind) => BitConverter.ToUInt32(GetInfo(archive, kind));
        byte[] header = GetInfo(archive, 7);
        return new MapArchiveSummary(BitConverter.ToUInt64(GetInfo(archive, 5)), BitConverter.ToUInt16(header, 12), Int(35), Int(33), Int(36), Int(39), MapOuterHeader.ReadName(FilePath));
    });

    public byte[] ReadEntry(string name, uint locale = 0, int limit = MaxPreviewBytes) =>
        WithReadArchive(archive => ReadBytes(archive, name, locale, limit));

    private static bool HasEntry(ArchiveHandle archive, string name, uint locale)
    {
        bool found = false, overflow = false;
        int count = 0;
        EntryCallback callback = (entryName, _, _, _, _, _, entryLocale) =>
        {
            if (++count > 1_000_000) { overflow = true; return; }
            if (!found && entryLocale == locale && Marshal.PtrToStringUTF8(entryName) is string text &&
                text.Replace('/', '\\').Equals(name, StringComparison.OrdinalIgnoreCase)) found = true;
        };
        Check(List(archive, callback));
        GC.KeepAlive(callback);
        if (overflow) throw new InvalidDataException("檔案表超過 100 萬筆，無法安全顯示。");
        return found;
    }

    internal byte[]? ReadEntryVersion(string name, uint locale, int limit = 16 * 1024 * 1024)
    {
        name = NormalizeName(name);
        return WithReadArchive(archive => HasEntry(archive, name, locale) ? ReadBytes(archive, name, locale, limit) : null);
    }

    internal (bool Exists, bool TooLarge, byte[]? Bytes) ProbeEntryVersion(string name, uint locale, int limit = 16 * 1024 * 1024)
    {
        name = NormalizeName(name);
        return WithReadArchive(archive =>
        {
            if (!HasEntry(archive, name, locale)) return (false, false, (byte[]?)null);
            uint error = Read(archive, name, locale, null, 0, out uint size);
            if ((error != 122 && error != 0) || size > limit) return (true, true, null);
            byte[] bytes = new byte[size];
            return Read(archive, name, locale, bytes, size, out _) == 0 ? (true, false, bytes) : (true, true, null);
        });
    }

    internal void WriteEntryIfUnchanged(string name, byte[] data, byte[] expected, uint locale = 0, bool force = false)
    {
        lock (Gate)
        {
            var current = ProbeEntryVersion(name, locale);
            if (!current.Exists || current.TooLarge || current.Bytes == null || !current.Bytes.AsSpan().SequenceEqual(expected))
                throw new IOException("此文字資源已被替換、刪除或重新命名，草稿尚未保存。請先匯出草稿，再重新載入資源後合併修改。");
            WriteEntry(name, data, locale, force);
        }
    }

    internal void ScanEntries(Action<MapArchiveEntry, Func<byte[]>> visit, CancellationToken cancellation, int limit) =>
        WithReadArchive(archive =>
        {
            foreach (var entry in Enumerate(archive))
            {
                cancellation.ThrowIfCancellationRequested();
                visit(entry, () => ReadBytes(archive, entry.Name, entry.Locale, limit));
            }
            return true;
        });

    private static byte[] ReadBytes(ArchiveHandle archive, string name, uint locale, int limit)
    {
        uint error = Read(archive, name, locale, null, 0, out uint size);
        if (error != 122 && error != 0) Check(error);
        if (size > limit) throw new InvalidDataException($"檔案超過 {limit / 1024 / 1024} MiB 預覽上限，請改用匯出。");
        byte[] bytes = new byte[size];
        Check(Read(archive, name, locale, bytes, size, out _));
        return bytes;
    }

    private string RegisterTempListfile(string key, byte[] data, bool overwriteExisting = false)
    {
        if (_ownedLists.TryGetValue(key, out string? existing))
        {
            if (overwriteExisting && File.Exists(existing)) File.WriteAllBytes(existing, data);
            if (!overwriteExisting || File.Exists(existing)) return existing;
        }
        string snapshot = Path.Combine(Path.GetTempPath(), "SodaFat-list-" + Guid.NewGuid().ToString("N") + ".txt");
        File.WriteAllBytes(snapshot, data);
        _ownedLists[key] = snapshot;
        if (!_listfiles.Contains(snapshot)) _listfiles.Add(snapshot);
        return snapshot;
    }

    public string ImportListfile(string path)
    {
        if (new FileInfo(path).Length > 32 * 1024 * 1024) throw new InvalidDataException("列表檔超過 32 MiB。");
        byte[] data = Encoding.UTF8.GetBytes(MapTextDocument.Decode(File.ReadAllBytes(path)).Text);
        string hash = Convert.ToHexString(SHA256.HashData(data));
        lock (Gate) { ObjectDisposedException.ThrowIf(_disposed, this); return RegisterTempListfile(hash, data); }
    }

    internal string SetAnalysisListfile(IEnumerable<string> names)
    {
        byte[] data = AtomicJsonStore.Utf8NoBom.GetBytes(string.Join(Environment.NewLine, names));
        lock (Gate) { ObjectDisposedException.ThrowIf(_disposed, this); return _analysisListfile = RegisterTempListfile("__analysis__", data, true); }
    }

    public void Dispose()
    {
        lock (Gate)
        {
            _disposed = true;
            foreach (string path in _ownedLists.Values) SafeDelete(path);
            _analysisListfile = null; _ownedLists.Clear(); _listfiles.Clear();
        }
    }

    public void ExportListfile(string path) =>
        MapFileExport.WriteLines(path, GetEntries().Where(e => !e.UnknownName).Select(e => e.Name).Distinct(StringComparer.OrdinalIgnoreCase), AtomicJsonStore.Utf8NoBom, FilePath);

    public void ExtractEntries(IEnumerable<MapArchiveEntry> entries, string folder, CancellationToken cancellation = default) =>
        WithReadArchive(archive =>
        {
            var items = entries.Select(e => (Entry: e, Path: ExtractionPath(folder, e.Name))).ToArray();
            var originalNames = items.Select(e => e.Path).ToHashSet(StringComparer.OrdinalIgnoreCase);
            var reserved = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            var plan = new List<(MapArchiveEntry Entry, string Path)>();
            foreach (var item in items)
            {
                cancellation.ThrowIfCancellationRequested();
                string desired = item.Entry.Locale != 0
                    ? Path.Combine(Path.GetDirectoryName(item.Path)!, $"{Path.GetFileNameWithoutExtension(item.Path)}.locale-{item.Entry.Locale:X}{Path.GetExtension(item.Path)}")
                    : item.Path;
                string path = desired;
                int suffix = 1;
                while (reserved.Contains(path) || File.Exists(path) || Directory.Exists(path) ||
                    (originalNames.Contains(path) && !path.Equals(item.Path, StringComparison.OrdinalIgnoreCase)))
                    path = Path.Combine(Path.GetDirectoryName(desired)!, $"{Path.GetFileNameWithoutExtension(desired)}.{++suffix}{Path.GetExtension(desired)}");
                RejectExportLinks(path, allowCloudAncestors: true);
                reserved.Add(path); plan.Add((item.Entry, path));
            }
            string fullRoot = Path.GetFullPath(folder);
            foreach (var item in plan)
            {
                cancellation.ThrowIfCancellationRequested();
                RejectExportLinks(item.Path, allowCloudAncestors: true);
                EnsureSafeParentDirectory(item.Path);
                string temp = Path.Combine(fullRoot, Guid.NewGuid().ToString("N") + ".exporting");
                string nativeTemp = temp.Length < 260 ? temp : temp.StartsWith(@"\\", StringComparison.Ordinal) ? @"\\?\UNC\" + temp[2..] : @"\\?\" + temp;
                try
                {
                    RejectExportLinks(temp, allowCloudAncestors: true);
                    Check(Extract(archive, item.Entry.Name, item.Entry.Locale, nativeTemp));
                    cancellation.ThrowIfCancellationRequested();
                    RejectExportLinks(item.Path, allowCloudAncestors: true);
                    File.Move(temp, item.Path);
                }
                finally { SafeDelete(temp); }
            }
            return true;
        });

    internal static void RejectExportLinks(string path, bool allowCloudAncestors = true)
    {
        for (string? current = Path.TrimEndingDirectorySeparator(Path.GetFullPath(path)); current != null; current = Path.GetDirectoryName(current))
        {
            FileAttributes attributes;
            try { attributes = File.GetAttributes(current); }
            catch (Exception ex) when (ex is FileNotFoundException or DirectoryNotFoundException) { continue; }
            if ((attributes & FileAttributes.ReparsePoint) != 0 && !(allowCloudAncestors && IsCloudSyncReparsePoint(current)))
                throw new IOException("匯出目錄及其父目錄不可為目錄連結；請選擇實際資料夾。");
        }
    }

    internal static bool IsCloudSyncTag(uint reparseTag) => (reparseTag & 0x20000000U) == 0 && (reparseTag & 0xFFFF0FFFU) == 0x9000001AU;

    internal static bool IsCloudSyncReparsePoint(string targetPath)
    {
        nint handle = FindFirstFileW(Path.TrimEndingDirectorySeparator(targetPath), out Win32FindDataW data);
        if (handle is -1 or 0) return false;
        try { return (data.dwFileAttributes & 0x400U) != 0 && IsCloudSyncTag(data.dwReserved0); }
        finally { FindClose(handle); }
    }

    internal static void OpenDirectoryInExplorer(string directoryPath)
    {
        var psi = new ProcessStartInfo(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.Windows), "explorer.exe")) { UseShellExecute = false };
        psi.ArgumentList.Add(Path.GetFullPath(directoryPath));
        using var _ = Process.Start(psi);
    }

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct Win32FindDataW
    {
        public uint dwFileAttributes, ftCreationTimeLow, ftCreationTimeHigh, ftLastAccessTimeLow, ftLastAccessTimeHigh, ftLastWriteTimeLow, ftLastWriteTimeHigh, nFileSizeHigh, nFileSizeLow, dwReserved0, dwReserved1;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 260)] public string cFileName;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 14)] public string cAlternateFileName;
    }

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)] private static extern nint FindFirstFileW(string lpFileName, out Win32FindDataW lpFindFileData);
    [DllImport("kernel32.dll", SetLastError = true)] private static extern bool FindClose(nint hFindFile);

    public static string NormalizeName(string name)
    {
        string result = name.Replace('/', '\\');
        if (string.IsNullOrWhiteSpace(result) || Encoding.UTF8.GetByteCount(result) >= 260 || result.Contains('\0') || result.Contains(':') || result.StartsWith('\\') ||
            result.Split('\\').Any(p => p is "" or "." or ".."))
            throw new InvalidDataException("檔名必須是 MPQ 內的相對路徑，且 UTF-8 長度少於 260 位元組。");
        return result;
    }

    public static string ExtractionPath(string folder, string name)
    {
        name = NormalizeName(name);
        string root = Path.GetFullPath(folder).TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar;
        string path = Path.GetFullPath(Path.Combine(root, name));
        if (!path.StartsWith(root, StringComparison.OrdinalIgnoreCase) || name.Split('\\').Any(p => p.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0))
            throw new InvalidDataException("檔案路徑無法安全匯出。");
        return path;
    }

    private void Transaction(Action<ArchiveHandle> action, bool force = false, Action<string>? afterClose = null)
    {
        lock (Gate)
        {
            ObjectDisposedException.ThrowIf(_disposed, this);
            if (ReadOnly) throw new InvalidOperationException("目前為唯讀模式，請先關閉「唯讀」。");
            RejectExportLinks(FilePath, allowCloudAncestors: true);
            if ((File.GetAttributes(FilePath) & FileAttributes.ReadOnly) != 0)
                throw new IOException("地圖檔案目前為唯讀屬性，請先解除檔案的唯讀屬性後再儲存。");
            if (!Fingerprint(FilePath).SequenceEqual(_baseline)) throw new IOException("地圖已被其他程式修改，請重新開啟後再操作。");
            string temp = FilePath + ".editing-" + Guid.NewGuid().ToString("N");
            string backup = FilePath + ".sebak";
            if (File.Exists(backup)) backup += "." + DateTime.Now.ToString("yyyyMMdd-HHmmss") + "-" + Guid.NewGuid().ToString("N")[..6];
            RejectExportLinks(temp, allowCloudAncestors: true);
            RejectExportLinks(backup, allowCloudAncestors: true);
            try
            {
                File.Copy(FilePath, temp);
                using (var archive = OpenArchive(temp, false)) { if (force) Check(Writable(archive)); action(archive); Check(Flush(archive)); }
                afterClose?.Invoke(temp);
                using (var archive = OpenArchive(temp, true)) _ = Enumerate(archive);
                RejectExportLinks(FilePath, allowCloudAncestors: true);
                RejectExportLinks(backup, allowCloudAncestors: true);
                if (!Fingerprint(FilePath).SequenceEqual(_baseline)) throw new IOException("地圖在儲存前發生變動，修改已取消。");
                File.Replace(temp, FilePath, backup);
                LastBackup = backup;
                _baseline = Fingerprint(FilePath);
            }
            finally { ClearReadOnly(temp); SafeDelete(temp); SafeDelete(temp + ".tmp"); }
        }
    }

    public void AddFiles(IEnumerable<(string LocalPath, string ArchiveName)> files, bool force = false, uint locale = 0)
    {
        var items = PrepareFiles(files);
        if (items.Length == 0) return;
        Transaction(archive =>
        {
            foreach (var file in items)
            {
                CheckEdit(Write(archive, file.ArchiveName, locale, file.LocalPath, force ? 1u : 0));
                string verify = Path.Combine(Path.GetTempPath(), "SodaFat-check-" + Guid.NewGuid().ToString("N"));
                try { Check(Extract(archive, file.ArchiveName, locale, verify)); if (!Fingerprint(verify).SequenceEqual(Fingerprint(file.LocalPath))) throw new InvalidDataException("替換後的檔案校驗失敗。"); }
                finally { SafeDelete(verify); }
            }
        }, force);
    }

    private static (string LocalPath, string ArchiveName)[] PrepareFiles(IEnumerable<(string LocalPath, string ArchiveName)> files)
    {
        var items = files.Select(file => (file.LocalPath, ArchiveName: NormalizeName(file.ArchiveName))).ToArray();
        var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var item in items)
            if (!names.Add(item.ArchiveName)) throw new InvalidDataException("同一批來源包含重複的 MPQ 目標名稱，尚未寫入任何檔案：" + item.ArchiveName);
        return items;
    }

    public void WriteEntry(string name, byte[] data, uint locale = 0, bool force = false)
    {
        string temp = Path.Combine(Path.GetTempPath(), "SodaFat-entry-" + Guid.NewGuid().ToString("N"));
        try { File.WriteAllBytes(temp, data); AddFiles([(temp, name)], force, locale); }
        finally { SafeDelete(temp); }
    }

    private static void CheckEdit(uint error)
    {
        if (error == 50) throw new IOException("此地圖包含無法安全修改的資源結構，例如資源共用區塊、不完整索引或差分資源；原始地圖已保留。");
        Check(error);
    }

    public void DeleteEntries(IEnumerable<MapArchiveEntry> entries) => Transaction(archive => { foreach (var entry in entries) CheckEdit(Remove(archive, entry.Name, entry.Locale)); });

    public void RenameEntry(MapArchiveEntry entry, string newName)
    {
        if (entry.UnknownName) throw new InvalidOperationException("請先識別原始檔名，再重新命名，以免破壞遊戲的資源引用。");
        newName = NormalizeName(newName);
        Transaction(archive => CheckEdit(Rename(archive, entry.Name, newName, entry.Locale)));
    }

    public void CompactArchive(bool force = false) => Transaction(archive => Check(Compact(archive)), force);

    public void Recompress(CancellationToken cancellation, IProgress<string>? progress = null, bool force = false) =>
        Transaction(archive =>
        {
            var entries = Enumerate(archive).Where(e => !e.InternalName).DistinctBy(e => e.BlockIndex).ToArray();
            string folder = Path.Combine(Path.GetTempPath(), "SodaFat-recompress-" + Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(folder);
            try
            {
                for (int i = 0; i < entries.Length; i++)
                {
                    cancellation.ThrowIfCancellationRequested();
                    var entry = entries[i];
                    string local = Path.Combine(folder, i.ToString());
                    Check(Extract(archive, entry.Name, entry.Locale, local));
                    byte[] expected = Fingerprint(local);
                    CheckEdit(RecompressEntry(archive, entry.Name, entry.Locale, local));
                    File.Delete(local);
                    Check(Extract(archive, entry.Name, entry.Locale, local));
                    if (!Fingerprint(local).SequenceEqual(expected)) throw new InvalidDataException("重新壓縮校驗失敗：" + entry.Name);
                    File.Delete(local);
                    progress?.Report($"重新壓縮 {i + 1:N0} / {entries.Length:N0}：{entry.Name}");
                }
                cancellation.ThrowIfCancellationRequested();
                Check(Compact(archive));
                cancellation.ThrowIfCancellationRequested();
            }
            finally { Directory.Delete(folder, true); }
        }, force);

    public void SetMaxFiles(uint count)
    {
        if (count is < 4 or > 1_048_576) throw new ArgumentOutOfRangeException(nameof(count), "容量須介於 4 與 1048576。");
        Transaction(archive =>
        {
            uint error = MaxFiles(archive, count);
            if (error == 50) throw new IOException("此地圖包含共用區塊別名或無法安全重建的資源索引，不能修改最大檔案數；原始地圖已保留。");
            Check(error);
        });
    }

    public void UpdateAttributes() => Transaction(archive => CheckEdit(Attributes(archive)));
    public void AddWeakSignature() => Transaction(archive => Check(Sign(archive)));
    public uint VerifySignature() => WithReadArchive(Verify);

    public void SetMapName(string name)
    {
        if (name.Contains('\0')) throw new InvalidDataException("地圖名稱不能包含空字元。");
        if (Encoding.UTF8.GetByteCount(name) + 17 > 512) throw new InvalidDataException("地圖名稱過長。");
        Transaction(_ => { }, afterClose: path => MapOuterHeader.WriteName(path, name));
    }

    public IReadOnlyList<MapTableRow> GetTable(bool hashTable) => WithReadArchive(archive =>
    {
        byte[] bytes = GetInfo(archive, hashTable ? 19u : 23u);
        var rows = new List<MapTableRow>(bytes.Length / 16);
        for (int i = 0; i + 16 <= bytes.Length; i += 16)
            rows.Add(new(i / 16, $"0x{BitConverter.ToUInt32(bytes, i):X8}", $"0x{BitConverter.ToUInt32(bytes, i + 4):X8}",
                $"0x{BitConverter.ToUInt32(bytes, i + 8):X8}", $"0x{BitConverter.ToUInt32(bytes, i + 12):X8}"));
        return (IReadOnlyList<MapTableRow>)rows;
    });

    public void ExportTable(string path, bool hash)
    {
        string heading = hash ? "Index,NameHashA,NameHashB,LocalePlatform,BlockIndex" : "Index,FilePosition,CompressedSize,FileSize,Flags";
        MapFileExport.WriteLines(path, new[] { heading }.Concat(GetTable(hash).Select(r => $"{r.Index},{r.Column1},{r.Column2},{r.Column3},{r.Column4}")), new UTF8Encoding(true), FilePath);
    }

    public static void CreateArchive(string path, uint version = 0, uint maxFiles = 4096, uint sector = 4096,
        IEnumerable<(string LocalPath, string ArchiveName)>? files = null, CancellationToken cancellation = default)
    {
        if (version > 3 || maxFiles is < 4 or > 1_048_576 || sector is < 1024 or > 4_194_304 || (sector & (sector - 1)) != 0)
            throw new ArgumentOutOfRangeException(nameof(version), "MPQ 參數無效。");
        string fullPath = Path.GetFullPath(path);
        RejectExportLinks(fullPath, allowCloudAncestors: true);
        var items = PrepareFiles(files ?? []);
        string temp = fullPath + ".creating-" + Guid.NewGuid().ToString("N");
        RejectExportLinks(temp, allowCloudAncestors: true);
        lock (Gate)
        {
            try
            {
                Check(Create(temp, version, maxFiles, sector, out var archive));
                using (archive)
                {
                    foreach (var file in items) { cancellation.ThrowIfCancellationRequested(); Check(Write(archive, file.ArchiveName, 0, file.LocalPath, 0)); }
                    Check(Flush(archive));
                }
                cancellation.ThrowIfCancellationRequested();
                RejectExportLinks(fullPath, allowCloudAncestors: true);
                File.Move(temp, fullPath, false);
            }
            finally { SafeDelete(temp); }
        }
    }
}

public static class MapOuterHeader
{
    private static int NameEnd(byte[] header)
    {
        if (header.Length < 512 || Encoding.ASCII.GetString(header, 0, 4) != "HM3W") return -1;
        int end = Array.IndexOf(header, (byte)0, 8, 496);
        return end < 8 || end + 9 > 512 ? throw new InvalidDataException("地圖外部標頭格式損壞。") : end;
    }

    public static string ReadName(string path)
    {
        using var stream = File.OpenRead(path);
        byte[] bytes = new byte[512];
        if (stream.Read(bytes) < 512) return "";
        int end = NameEnd(bytes);
        return end < 0 ? "" : Encoding.UTF8.GetString(bytes, 8, end - 8);
    }

    public static void WriteName(string path, string name)
    {
        if (name.Contains('\0')) throw new InvalidDataException("地圖名稱不能包含空字元。");
        byte[] title = Encoding.UTF8.GetBytes(name);
        using var stream = new FileStream(path, FileMode.Open, FileAccess.ReadWrite, FileShare.None);
        byte[] header = new byte[512];
        stream.ReadExactly(header);
        int end = NameEnd(header);
        if (end < 0) throw new InvalidDataException("此 MPQ 沒有魔獸地圖外部標頭。");
        if (title.Length + 17 > 512) throw new InvalidDataException("地圖名稱過長。");
        byte[] changed = new byte[512];
        Array.Copy(header, changed, 8);
        title.CopyTo(changed, 8);
        Array.Copy(header, end + 1, changed, 9 + title.Length, 8);
        stream.Position = 0; stream.Write(changed); stream.Flush(true);
    }
}
