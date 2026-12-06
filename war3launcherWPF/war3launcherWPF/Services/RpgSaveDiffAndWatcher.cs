using System.Collections.Concurrent;
using System.IO;
using System.Security.Cryptography;
using System.Text;
using static war3launcherWPF.Services.SafeArchiveIo;

namespace war3launcherWPF.Services;

public enum RpgSaveDiffKind { AddedInCurrent = 0, ModifiedInCurrent = 1, RemovedInCurrent = 2 }

public sealed class RpgSaveDiffItem
{
    public required RpgSaveDiffKind DiffKind { get; init; }
    public required string SectionOrFolder { get; init; }
    public required string Key { get; init; }
    public required string SnapshotValue { get; init; }
    public required string CurrentValue { get; init; }

    public string DiffBadge => DiffKind switch
    {
        RpgSaveDiffKind.AddedInCurrent => "目前新增 (+)",
        RpgSaveDiffKind.ModifiedInCurrent => "數值變更 (Δ)",
        RpgSaveDiffKind.RemovedInCurrent => "目前已刪 (-)",
        _ => "變更"
    };
}

public sealed class RpgSaveDiffReport
{
    public required string SnapshotFileName { get; init; }
    public DateTime SnapshotTime { get; init; }
    public IReadOnlyList<RpgSaveDiffItem> Items { get; init; } = [];
    public int AddedCount => Items.Count(i => i.DiffKind == RpgSaveDiffKind.AddedInCurrent);
    public int ModifiedCount => Items.Count(i => i.DiffKind == RpgSaveDiffKind.ModifiedInCurrent);
    public int RemovedCount => Items.Count(i => i.DiffKind == RpgSaveDiffKind.RemovedInCurrent);
    public bool IsIdentical => Items.Count == 0;
    public string SummaryText => IsIdentical
        ? $"與快照「{SnapshotFileName}」內容完全一致（0 項差異）。"
        : $"與快照「{SnapshotFileName}」共有 {Items.Count} 項差異（新增 {AddedCount} · 變更 {ModifiedCount} · 已刪 {RemovedCount}）。";
}

public static class RpgSaveSnapshotDiffService
{
    private const int MaxSnapshotEntries = 4096, MaxSaveHashCacheEntries = 16384;
    private const long MaxSingleEntryBytes = 64L * 1024 * 1024, MaxTotalSnapshotBytes = 256L * 1024 * 1024;

    private readonly record struct ComparableValue(string Section, string DisplayKey, string DisplayValue, string CompareToken);
    private readonly record struct CachedSaveFileHash(long Length, long LastWriteUtcTicks, string Sha256Hex);
    private static readonly ConcurrentDictionary<string, CachedSaveFileHash> SaveFileHashCache = new(StringComparer.OrdinalIgnoreCase);

    public static List<FileInfo> ListSnapshots(string? basePath)
    {
        if (string.IsNullOrWhiteSpace(basePath)) return new();
        string dir = RpgSaveStore.GetBackupDirectory(basePath);
        if (!Directory.Exists(dir)) return new();
        try { MapArchiveEditor.RejectExportLinks(dir, allowCloudAncestors: true); return new DirectoryInfo(dir).EnumerateFiles("*.zip", SafeEnumFlat).OrderByDescending(f => f.LastWriteTimeUtc).ToList(); }
        catch { return new(); }
    }

    public static RpgSaveDiffReport CompareSnapshotWithCurrent(string basePath, string snapshotZipPath)
    {
        if (string.IsNullOrWhiteSpace(basePath)) throw new ArgumentException("遊戲目錄不可為空。", nameof(basePath));
        if (string.IsNullOrWhiteSpace(snapshotZipPath) || !File.Exists(snapshotZipPath))
            throw new FileNotFoundException("找不到指定的存檔備份快照。", snapshotZipPath);

        string fullBase = Path.GetFullPath(basePath), fullZip = Path.GetFullPath(snapshotZipPath);
        MapArchiveEditor.RejectExportLinks(fullBase, allowCloudAncestors: true);
        MapArchiveEditor.RejectExportLinks(fullZip, allowCloudAncestors: true);

        var snapDict = ReadSnapshotComparableMap(fullZip);
        var currDict = ReadCurrentComparableMap(fullBase);
        var diffs = new List<RpgSaveDiffItem>();
        var allKeys = new HashSet<string>(snapDict.Keys, StringComparer.OrdinalIgnoreCase);
        allKeys.UnionWith(currDict.Keys);

        foreach (string key in allKeys.OrderBy(k => k, StringComparer.OrdinalIgnoreCase))
        {
            bool inSnap = snapDict.TryGetValue(key, out var s), inCurr = currDict.TryGetValue(key, out var c);
            if (!inSnap && inCurr) diffs.Add(new() { DiffKind = RpgSaveDiffKind.AddedInCurrent, SectionOrFolder = c.Section, Key = c.DisplayKey, SnapshotValue = "（快照無此項）", CurrentValue = c.DisplayValue });
            else if (inSnap && !inCurr) diffs.Add(new() { DiffKind = RpgSaveDiffKind.RemovedInCurrent, SectionOrFolder = s.Section, Key = s.DisplayKey, SnapshotValue = s.DisplayValue, CurrentValue = "（目前已不存在）" });
            else if (inSnap && inCurr && !string.Equals(s.CompareToken, c.CompareToken, StringComparison.Ordinal))
                diffs.Add(new() { DiffKind = RpgSaveDiffKind.ModifiedInCurrent, SectionOrFolder = c.Section, Key = c.DisplayKey, SnapshotValue = s.DisplayValue, CurrentValue = c.DisplayValue });
        }

        var zipInfo = new FileInfo(fullZip);
        return new RpgSaveDiffReport
        {
            SnapshotFileName = zipInfo.Name, SnapshotTime = zipInfo.LastWriteTime,
            Items = diffs.OrderBy(d => d.DiffKind).ThenBy(d => d.SectionOrFolder, StringComparer.OrdinalIgnoreCase).ThenBy(d => d.Key, StringComparer.OrdinalIgnoreCase).ToList()
        };
    }

    internal static string ComputeStateFingerprint(string? basePath)
    {
        if (string.IsNullOrWhiteSpace(basePath) || !Directory.Exists(basePath)) return string.Empty;
        var map = ReadCurrentComparableMap(Path.GetFullPath(basePath));
        if (map.Count == 0) return string.Empty;
        var sb = new StringBuilder();
        foreach (var kvp in map.OrderBy(k => k.Key, StringComparer.OrdinalIgnoreCase))
            sb.Append(kvp.Key).Append('=').Append(kvp.Value.CompareToken).Append('\n');
        return Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(sb.ToString())));
    }

    private static Dictionary<string, ComparableValue> ReadCurrentComparableMap(string fullBase)
    {
        var dict = new Dictionary<string, ComparableValue>(StringComparer.OrdinalIgnoreCase);
        string iniPath = RpgSaveStore.GetIniPath(fullBase);
        byte[]? iniBytes = null;
        lock (RpgSaveStore.IniGate)
            if (File.Exists(iniPath))
            {
                MapArchiveEditor.RejectExportLinks(iniPath, allowCloudAncestors: true);
                iniBytes = RpgSaveStore.ReadFileBytesBounded(iniPath, RpgSaveStore.MaxIniFileBytes,
                    $"存檔檔案超過安全讀取上限（{MapCleanupCandidate.FormatBytes(RpgSaveStore.MaxIniFileBytes)}）。");
            }
        if (iniBytes != null) ParseIniBytesIntoMap(iniBytes, dict);

        string saveDir = RpgSaveStore.GetSaveFolderPath(fullBase);
        if (!Directory.Exists(saveDir)) return dict;
        MapArchiveEditor.RejectExportLinks(saveDir, allowCloudAncestors: true);
        if (SaveFileHashCache.Count > MaxSaveHashCacheEntries) SaveFileHashCache.Clear();

        var eligible = new List<(FileInfo File, long ExpectedLen, long LastWriteTicks)>();
        var verifiedDirs = new HashSet<string>(StringComparer.OrdinalIgnoreCase) { saveDir };
        long budgetedBytes = 0;
        foreach (var fi in new DirectoryInfo(saveDir).EnumerateFiles("*", SafeEnumRecursive))
        {
            if (eligible.Count >= MaxSnapshotEntries) break;
            long len, mtime;
            try
            {
                if ((fi.Attributes & FileAttributes.ReparsePoint) != 0) MapArchiveEditor.RejectExportLinks(fi.FullName, allowCloudAncestors: true);
                len = fi.Length; mtime = fi.LastWriteTimeUtc.Ticks;
            }
            catch { continue; }
            if (len > MaxSingleEntryBytes) continue;
            if (budgetedBytes + len > MaxTotalSnapshotBytes) break;
            if (!string.IsNullOrEmpty(fi.DirectoryName) && verifiedDirs.Add(fi.DirectoryName))
                MapArchiveEditor.RejectExportLinks(fi.DirectoryName, allowCloudAncestors: true);
            eligible.Add((fi, len, mtime));
            budgetedBytes += len;
        }
        if (eligible.Count == 0) return dict;

        var results = new (bool Ok, long ActualLen, string Hash)[eligible.Count];
        var missIndices = new List<int>();
        for (int i = 0; i < eligible.Count; i++)
        {
            var item = eligible[i];
            if (SaveFileHashCache.TryGetValue(item.File.FullName, out var cached) &&
                cached.Length == item.ExpectedLen && cached.LastWriteUtcTicks == item.LastWriteTicks)
                results[i] = (true, cached.Length, cached.Sha256Hex);
            else missIndices.Add(i);
        }

        void HashMiss(int m)
        {
            int idx = missIndices[m];
            var item = eligible[idx];
            try
            {
                if (TryHashFileSharedStreaming(item.File.FullName, MaxSingleEntryBytes, out long actualLen, out string hash))
                {
                    results[idx] = (true, actualLen, hash);
                    if (actualLen == item.ExpectedLen) SaveFileHashCache[item.File.FullName] = new(actualLen, item.LastWriteTicks, hash);
                }
            }
            catch (FileNotFoundException) { }
        }

        if (missIndices.Count >= 4) Parallel.For(0, missIndices.Count, HashMiss);
        else for (int m = 0; m < missIndices.Count; m++) HashMiss(m);

        long totalBytes = 0;
        for (int i = 0; i < eligible.Count; i++)
        {
            if (!results[i].Ok) continue;
            long actualLen = results[i].ActualLen;
            if (totalBytes + actualLen > MaxTotalSnapshotBytes) break;
            totalBytes += actualLen;
            string hash = results[i].Hash, rel = Path.GetRelativePath(saveDir, eligible[i].File.FullName).Replace('\\', '/');
            dict[$"FILE\u001F{rel}"] = new("Save 檔案", rel, $"{MapCleanupCandidate.FormatBytes(actualLen)} (SHA256 {hash[..8]})", $"{actualLen}:{hash}");
        }
        return dict;
    }

    private static Dictionary<string, ComparableValue> ReadSnapshotComparableMap(string zipFilePath)
    {
        var dict = new Dictionary<string, ComparableValue>(StringComparer.OrdinalIgnoreCase);
        using var zip = OpenZipBounded(zipFilePath, MaxTotalSnapshotBytes, MaxSnapshotEntries,
            "存檔快照壓縮包超過 256 MB 安全上限。", $"存檔快照內項目數量超過安全上限（最多 {MaxSnapshotEntries} 項）。",
            FileShare.ReadWrite | FileShare.Delete);
        long totalBytes = 0;
        foreach (var entry in zip.Entries)
        {
            if (NormalizeZipEntryPath(entry, "存檔快照包含不安全的路徑項目：") is not string norm) continue;
            if (entry.Length > MaxSingleEntryBytes) throw new InvalidDataException($"存檔快照內單一項目超過 64 MB 安全上限：{norm}");
            string entryLimit = $"快照項目 {entry.FullName} 實際解壓超過 64 MB 安全上限。";
            const string totalLimit = "存檔快照實際解壓縮總容量超過 256 MB 安全上限。";

            if (norm.Equals(RpgSaveStore.IniFileName, StringComparison.OrdinalIgnoreCase) || norm.Equals("partial_dz_w3_plugin.ini", StringComparison.OrdinalIgnoreCase))
                ParseIniBytesIntoMap(ReadEntryBytesBounded(entry, MaxSingleEntryBytes, ref totalBytes, MaxTotalSnapshotBytes, entryLimit, totalLimit), dict);
            else if (norm.StartsWith("Save/", StringComparison.OrdinalIgnoreCase) && !string.IsNullOrWhiteSpace(norm["Save/".Length..]))
            {
                string rel = norm["Save/".Length..];
                byte[] bytes = ReadEntryBytesBounded(entry, MaxSingleEntryBytes, ref totalBytes, MaxTotalSnapshotBytes, entryLimit, totalLimit);
                string hash = Convert.ToHexString(SHA256.HashData(bytes));
                dict[$"FILE\u001F{rel}"] = new("Save 檔案", rel, $"{MapCleanupCandidate.FormatBytes(bytes.Length)} (SHA256 {hash[..8]})", $"{bytes.Length}:{hash}");
            }
        }
        return dict;
    }

    private static void ParseIniBytesIntoMap(byte[] bytes, Dictionary<string, ComparableValue> dict)
    {
        if (bytes.Length == 0) return;
        foreach (var (sec, key, val, _) in RpgSaveStore.EnumerateIniEntries(RpgSaveStore.DecodeIniBytes(bytes).Lines))
            dict[$"INI\u001F{sec}\u001F{key}"] = new(sec, key, val, val);
    }

    private static bool TryHashFileSharedStreaming(string path, long limit, out long actualBytes, out string hashHex)
    {
        actualBytes = 0; hashHex = string.Empty;
        if (limit <= 0) return false;
        using var fs = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
        if (fs.Length > limit) return false;
        using var hasher = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        byte[] buf = new byte[65536];
        long total = 0;
        int n;
        while ((n = fs.Read(buf, 0, buf.Length)) > 0)
        {
            if ((total += n) > limit) return false;
            hasher.AppendData(buf, 0, n);
        }
        actualBytes = total;
        hashHex = Convert.ToHexString(hasher.GetHashAndReset());
        return true;
    }
}

public sealed class RpgSaveAutoBackupWatcher : IDisposable
{
    public const string AutoSnapshotPrefix = "AutoRpgSave-";
    private const int MaxTransientIoRetries = 4;
    private readonly string _basePath;
    private readonly int _maxRetainedAutoSnapshots, _debounceMs;
    private readonly object _debounceGate = new(), _snapshotGate = new();
    private FileSystemWatcher? _iniWatcher, _saveDirWatcher;
    private Timer? _debounceTimer;
    private int _transientRetryCount;
    private string _lastFingerprint = string.Empty;
    private bool _fingerprintInitialized;
    private volatile bool _disposed;

    public string BasePath => _basePath;
    internal int TransientRetryScheduledCount { get; private set; }
    public event Action<string>? SnapshotCreated;

    public RpgSaveAutoBackupWatcher(string basePath, int maxRetainedAutoSnapshots = 15, int debounceMs = 1200, bool deferInitialFingerprint = false)
    {
        _basePath = Path.GetFullPath(basePath);
        _maxRetainedAutoSnapshots = Math.Clamp(maxRetainedAutoSnapshots, 3, 100);
        _debounceMs = Math.Clamp(debounceMs, 150, 10000);
        _debounceTimer = new Timer(_ => OnDebounceTimerTick(), null, Timeout.Infinite, Timeout.Infinite);

        if (deferInitialFingerprint)
            _ = Task.Run(() =>
            {
                lock (_snapshotGate)
                {
                    if (_disposed || _fingerprintInitialized) return;
                    try { _lastFingerprint = RpgSaveSnapshotDiffService.ComputeStateFingerprint(_basePath); } catch { _lastFingerprint = string.Empty; }
                    _fingerprintInitialized = true;
                    if (!_disposed) StartWatchers();
                }
            });
        else
        {
            _lastFingerprint = RpgSaveSnapshotDiffService.ComputeStateFingerprint(_basePath);
            _fingerprintInitialized = true;
            StartWatchers();
        }
    }

    private FileSystemWatcher? TryCreateWatcher(string dir, string? filter, bool includeSubdirs, bool watchDelete)
    {
        FileSystemWatcher? w = null;
        try
        {
            MapArchiveEditor.RejectExportLinks(dir, allowCloudAncestors: true);
            Directory.CreateDirectory(dir);
            w = filter != null ? new FileSystemWatcher(dir, filter) : new FileSystemWatcher(dir);
            w.IncludeSubdirectories = includeSubdirs;
            w.NotifyFilter = NotifyFilters.FileName | NotifyFilters.LastWrite | NotifyFilters.Size | NotifyFilters.CreationTime;
            w.Created += OnChanged; w.Changed += OnChanged; w.Renamed += OnChanged;
            if (watchDelete) w.Deleted += OnChanged;
            w.EnableRaisingEvents = true;
            return w;
        }
        catch { w?.Dispose(); return null; }
    }

    private void StartWatchers()
    {
        if (!Directory.Exists(_basePath)) return;
        _iniWatcher = TryCreateWatcher(_basePath, RpgSaveStore.IniFileName, false, false);
        _saveDirWatcher = TryCreateWatcher(RpgSaveStore.GetSaveFolderPath(_basePath), null, true, true);
    }

    private void OnChanged(object sender, FileSystemEventArgs e)
    {
        if (e.Name != null && (e.Name.EndsWith(".tmp", StringComparison.OrdinalIgnoreCase) || e.Name.EndsWith(".bak", StringComparison.OrdinalIgnoreCase))) return;
        lock (_debounceGate)
        {
            if (_disposed) return;
            _transientRetryCount = 0;
            try { _debounceTimer?.Change(_debounceMs, Timeout.Infinite); } catch (ObjectDisposedException) { }
        }
    }

    private void OnDebounceTimerTick()
    {
        if (_disposed) return;
        try { TryCaptureRollingSnapshot(); lock (_debounceGate) _transientRetryCount = 0; }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { ScheduleTransientRetry(); }
        catch { lock (_debounceGate) _transientRetryCount = 0; }
    }

    private void ScheduleTransientRetry()
    {
        lock (_debounceGate)
        {
            if (_disposed) return;
            if (_transientRetryCount >= MaxTransientIoRetries) { _transientRetryCount = 0; return; }
            _transientRetryCount++;
            TransientRetryScheduledCount++;
            try { _debounceTimer?.Change(Math.Min(5000, _debounceMs * (1 << (_transientRetryCount - 1))), Timeout.Infinite); }
            catch (ObjectDisposedException) { }
        }
    }

    public string? TryCaptureRollingSnapshot()
    {
        lock (_snapshotGate)
        {
            if (_disposed) return null;
            string currentFp = RpgSaveSnapshotDiffService.ComputeStateFingerprint(_basePath);
            if (!_fingerprintInitialized) { _lastFingerprint = currentFp; _fingerprintInitialized = true; return null; }
            if (string.IsNullOrEmpty(currentFp) || string.Equals(currentFp, _lastFingerprint, StringComparison.Ordinal)) return null;

            string backupDir = RpgSaveStore.GetBackupDirectory(_basePath);
            EnsureSafeDirectory(backupDir);
            string created = RpgSaveStore.CreateSnapshotZip(_basePath, Path.Combine(backupDir, $"{AutoSnapshotPrefix}{DateTime.Now:yyyyMMdd_HHmmss_fff}.zip"));
            _lastFingerprint = currentFp;
            PruneOldAutoSnapshots(backupDir, _maxRetainedAutoSnapshots, created);
            if (!_disposed) SnapshotCreated?.Invoke(created);
            return created;
        }
    }

    public static int PruneOldAutoSnapshots(string backupDir, int maxRetained = 15) =>
        PruneOldAutoSnapshots(backupDir, maxRetained, null);

    public static int PruneOldAutoSnapshots(string backupDir, int maxRetained, string? protectFilePath) =>
        PruneMatchingFiles(backupDir, $"{AutoSnapshotPrefix}*.zip", maxRetained, protectFilePath);

    public void Dispose()
    {
        lock (_debounceGate) { if (_disposed) return; _disposed = true; _debounceTimer?.Dispose(); _debounceTimer = null; }
        lock (_snapshotGate) { _iniWatcher?.Dispose(); _iniWatcher = null; _saveDirWatcher?.Dispose(); _saveDirWatcher = null; }
    }
}
