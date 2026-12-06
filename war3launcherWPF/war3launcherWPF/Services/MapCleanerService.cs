using System.Buffers;
using System.Collections.Concurrent;
using System.ComponentModel;
using System.Globalization;
using System.IO;
using System.Security.Cryptography;
using System.Text.RegularExpressions;
using static war3launcherWPF.Services.SafeArchiveIo;

namespace war3launcherWPF.Services;

public enum MapCleanupKind { ExactDuplicate = 0, OlderVersion = 1, OrphanedBackup = 2 }

public sealed class MapCleanupCandidate : INotifyPropertyChanged
{
    private bool _isSelected;
    public event PropertyChangedEventHandler? PropertyChanged;

    public bool IsSelected
    {
        get => _isSelected;
        set { if (_isSelected != value) { _isSelected = value; PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(nameof(IsSelected))); } }
    }

    public required MapCleanupKind Kind { get; init; }
    public required string FilePath { get; init; }
    public required string RelativePath { get; init; }
    public required string FileName { get; init; }
    public long FileSizeBytes { get; init; }
    public DateTime LastWriteTime { get; init; }
    public bool IsFavorite { get; init; }
    public required string Reason { get; init; }
    public string KeptReference { get; init; } = string.Empty;

    public string KindBadge => Kind switch
    {
        MapCleanupKind.ExactDuplicate => "重複檔案",
        MapCleanupKind.OlderVersion => "舊版地圖",
        MapCleanupKind.OrphanedBackup => "孤立備份",
        _ => "其他"
    };

    public string SizeText => FormatBytes(FileSizeBytes);
    public string LastWriteText => LastWriteTime.ToString("yyyy/MM/dd HH:mm", CultureInfo.InvariantCulture);

    public static string FormatBytes(long bytes) =>
        bytes < 1024 ? $"{bytes} B"
        : bytes < 1024 * 1024 ? $"{bytes / 1024.0:0.#} KB"
        : bytes < 1024L * 1024 * 1024 ? $"{bytes / (1024.0 * 1024.0):0.##} MB"
        : $"{bytes / (1024.0 * 1024.0 * 1024.0):0.##} GB";
}

public sealed class MapCleanupScanResult
{
    public IReadOnlyList<MapCleanupCandidate> Candidates { get; init; } = [];
    public int ScannedMapCount { get; init; }
    public int ExactDuplicateCount => Candidates.Count(c => c.Kind == MapCleanupKind.ExactDuplicate);
    public int OlderVersionCount => Candidates.Count(c => c.Kind == MapCleanupKind.OlderVersion);
    public int OrphanedBackupCount => Candidates.Count(c => c.Kind == MapCleanupKind.OrphanedBackup);
}

public sealed record MapCleanupFailure(string FilePath, string FileName, string ErrorMessage);

public sealed class MapCleanupExecutionResult
{
    public int ProcessedCount { get; init; }
    public long FreedBytes { get; init; }
    public string? BackupDir { get; init; }
    public IReadOnlyList<string> SucceededPaths { get; init; } = [];
    public IReadOnlyList<MapCleanupFailure> Failures { get; init; } = [];
}

public static class MapCleanerService
{
    private const RegexOptions RxI = RegexOptions.IgnoreCase | RegexOptions.CultureInvariant | RegexOptions.Compiled;
    private static readonly Regex CopySuffixRegex = new(@"\s*(?:\(\d+\)|（\d+）|-copy|_copy)\s*$", RxI);
    private static readonly Regex SeriesSeparatorRegex = new(@"[\s_\-]+", RegexOptions.CultureInvariant | RegexOptions.Compiled);
    private static readonly Regex VersionPattern = new(@"^(?<series>.+?)[_\-\s]*(?:[vV]|ver\.?)?\s*(?<ver>\d+(?:\.\d+){1,3})(?<tag>[a-zA-Z])?(?:正式版|最終版|修正版|測試版|完美版)?$", RxI);
    private static readonly Regex TimestampedSebakRegex = new(@"^(?<orig>.+\.(?:w3x|w3m|w3n))(?:\.(?:\d{8}[-_]\d{6}\.)?sebak|\.sebak\.[A-Za-z0-9._-]+)$", RxI);

    private readonly record struct CachedFileHash(long Length, long LastWriteUtcTicks, string PartialHash, string? FullSha256);
    private static readonly ConcurrentDictionary<string, CachedFileHash> HashCache = new(StringComparer.OrdinalIgnoreCase);
    private const int MaxHashCacheEntries = 16384;

    private static Dictionary<string, List<FileInfo>> GroupFilesByHash(IReadOnlyList<FileInfo> files, Func<FileInfo, string?> hashSelector)
    {
        var hashes = new string?[files.Count];
        if (files.Count >= 4) Parallel.For(0, files.Count, i => hashes[i] = hashSelector(files[i]));
        else for (int i = 0; i < files.Count; i++) hashes[i] = hashSelector(files[i]);

        var grouped = new Dictionary<string, List<FileInfo>>(StringComparer.OrdinalIgnoreCase);
        for (int i = 0; i < files.Count; i++)
            if (!string.IsNullOrEmpty(hashes[i]))
                (grouped.TryGetValue(hashes[i]!, out var list) ? list : grouped[hashes[i]!] = new()).Add(files[i]);
        return grouped;
    }

    public static MapCleanupScanResult ScanMapsDirectory(string? mapsRoot, Func<string, bool>? isFavorite = null)
    {
        if (string.IsNullOrWhiteSpace(mapsRoot) || !Directory.Exists(mapsRoot)) return new();
        string fullMapsRoot = Path.GetFullPath(mapsRoot);
        MapArchiveEditor.RejectExportLinks(fullMapsRoot, allowCloudAncestors: true);

        var mapFiles = new List<FileInfo>();
        var sebakFiles = new List<FileInfo>();
        foreach (var fi in new DirectoryInfo(fullMapsRoot).EnumerateFiles("*", SafeEnumRecursive))
        {
            if (MapUserProfileStore.IsPlayableMapExtension(fi.Name)) { if (fi.Length > 0) mapFiles.Add(fi); }
            else if (IsSebakFileName(fi.Name)) sebakFiles.Add(fi);
        }

        bool CheckFav(string path) => isFavorite != null ? isFavorite(path) : MapUserProfileStore.IsFavorite(path);
        MapCleanupCandidate MakeCandidate(FileInfo fi, MapCleanupKind kind, bool selected, bool fav, string keptRef, string reason) => new()
        {
            Kind = kind, IsSelected = selected, FilePath = fi.FullName,
            RelativePath = Path.GetRelativePath(fullMapsRoot, fi.FullName), FileName = fi.Name,
            FileSizeBytes = fi.Length, LastWriteTime = fi.LastWriteTime, IsFavorite = fav,
            KeptReference = keptRef, Reason = reason
        };

        var candidates = new List<MapCleanupCandidate>();
        var duplicatePaths = new HashSet<string>(StringComparer.OrdinalIgnoreCase);

        // 1. Three-stage Exact Duplicate detection: Size -> Parallel 3x4KB Partial -> Parallel Full SHA-256
        if (HashCache.Count > MaxHashCacheEntries) HashCache.Clear();
        foreach (var sizeGroup in mapFiles.GroupBy(f => f.Length).Where(g => g.Count() >= 2))
            foreach (var (_, partialGroup) in GroupFilesByHash(sizeGroup.ToArray(), TryGetOrComputePartialHash))
            {
                if (partialGroup.Count < 2) continue;
                foreach (var (_, identicals) in GroupFilesByHash(partialGroup, TryGetOrComputeFullSha256))
                {
                    if (identicals.Count < 2) continue;
                    var ordered = identicals
                        .OrderByDescending(f => CheckFav(f.FullName))
                        .ThenBy(f => IsInDownloadFolder(fullMapsRoot, f.FullName) ? 1 : 0)
                        .ThenBy(f => CopySuffixRegex.IsMatch(Path.GetFileNameWithoutExtension(f.Name)) ? 1 : 0)
                        .ThenBy(f => f.Name.Length)
                        .ThenByDescending(f => f.LastWriteTimeUtc).ToList();
                    string keeperRel = Path.GetRelativePath(fullMapsRoot, ordered[0].FullName);
                    for (int i = 1; i < ordered.Count; i++)
                    {
                        var dup = ordered[i];
                        bool fav = CheckFav(dup.FullName);
                        duplicatePaths.Add(dup.FullName);
                        candidates.Add(MakeCandidate(dup, MapCleanupKind.ExactDuplicate, !fav, fav, keeperRel, $"與「{keeperRel}」內容 100% 相同（SHA-256 一致）"));
                    }
                }
            }

        // 2. Multi-version series grouping among remaining non-duplicate maps
        var seriesBuckets = new Dictionary<string, List<(FileInfo File, Version Ver, char Tag, string RawVer)>>(StringComparer.OrdinalIgnoreCase);
        foreach (var fi in mapFiles)
            if (!duplicatePaths.Contains(fi.FullName) && TryParseSeriesAndVersion(fi.Name, out string seriesKey, out Version? ver, out char tag, out string rawVer) && ver != null)
                (seriesBuckets.TryGetValue(seriesKey, out var list) ? list : seriesBuckets[seriesKey] = new()).Add((fi, ver, tag, rawVer));

        foreach (var (_, items) in seriesBuckets)
        {
            if (items.Count < 2) continue;
            var sorted = items.OrderByDescending(x => x.Ver).ThenByDescending(x => char.ToLowerInvariant(x.Tag)).ThenByDescending(x => x.File.LastWriteTimeUtc).ToList();
            var newest = sorted[0];
            string newestRel = Path.GetRelativePath(fullMapsRoot, newest.File.FullName);
            for (int i = 1; i < sorted.Count; i++)
            {
                var older = sorted[i];
                if (older.Ver == newest.Ver && char.ToLowerInvariant(older.Tag) == char.ToLowerInvariant(newest.Tag)) continue;
                candidates.Add(MakeCandidate(older.File, MapCleanupKind.OlderVersion, false, CheckFav(older.File.FullName), newestRel,
                    $"同系列已有較新版本「{newest.File.Name}」（舊版 v{older.RawVer}）"));
            }
        }

        // 3. Orphaned .sebak editor backup files
        foreach (var bak in sebakFiles)
            if (ResolveOriginalMapPathFromSebak(bak.FullName) is { } expectedMap && !File.Exists(expectedMap))
                candidates.Add(MakeCandidate(bak, MapCleanupKind.OrphanedBackup, true, false, "（原始地圖已移除）",
                    "孤立的編輯器 .sebak 備份檔（對應的原始地圖已不存在）"));

        return new MapCleanupScanResult
        {
            Candidates = candidates.OrderBy(c => c.Kind).ThenByDescending(c => c.FileSizeBytes).ThenBy(c => c.RelativePath, StringComparer.CurrentCultureIgnoreCase).ToList(),
            ScannedMapCount = mapFiles.Count
        };
    }

    private static bool IsSebakFileName(string fileName) =>
        fileName.EndsWith(".sebak", StringComparison.OrdinalIgnoreCase) || fileName.Contains(".sebak.", StringComparison.OrdinalIgnoreCase);

    public static (int ProcessedCount, long FreedBytes, string? BackupDir) ExecuteCleanup(
        IEnumerable<MapCleanupCandidate> selectedCandidates, string basePath, bool moveToBackupQuarantine = true)
    {
        var result = ExecuteCleanupBatch(selectedCandidates, basePath, moveToBackupQuarantine);
        if (result.Failures.Count > 0)
            throw new IOException($"清理檔案「{result.Failures[0].FileName}」失敗：{result.Failures[0].ErrorMessage}");
        return (result.ProcessedCount, result.FreedBytes, result.BackupDir);
    }

    public static MapCleanupExecutionResult ExecuteCleanupBatch(
        IEnumerable<MapCleanupCandidate> selectedCandidates, string basePath, bool moveToBackupQuarantine = true)
    {
        ArgumentNullException.ThrowIfNull(selectedCandidates);
        if (string.IsNullOrWhiteSpace(basePath)) throw new ArgumentException("遊戲目錄不可為空。", nameof(basePath));

        string fullBase = Path.TrimEndingDirectorySeparator(Path.GetFullPath(basePath));
        string fullMapsRoot = Path.Combine(fullBase, "Maps");
        string fullMapsPrefix = fullMapsRoot + Path.DirectorySeparatorChar;
        MapArchiveEditor.RejectExportLinks(fullMapsRoot, allowCloudAncestors: true);
        string? quarantineDir = moveToBackupQuarantine ? Path.Combine(fullBase, "Backups", "CleanedMaps", $"Clean-{DateTime.Now:yyyyMMdd_HHmmss}") : null;
        if (quarantineDir != null) MapArchiveEditor.RejectExportLinks(quarantineDir, allowCloudAncestors: true);

        int count = 0;
        long bytes = 0;
        var succeeded = new List<string>();
        var failures = new List<MapCleanupFailure>();

        foreach (var item in selectedCandidates.Where(c => c != null && !string.IsNullOrWhiteSpace(c.FilePath)))
        {
            string fullTarget = Path.GetFullPath(item.FilePath);
            if (!fullTarget.StartsWith(fullMapsPrefix, StringComparison.OrdinalIgnoreCase))
                throw new InvalidDataException($"拒絕清理 Maps 資料夾以外的路徑：{item.FilePath}");
            string targetName = Path.GetFileName(fullTarget);
            if (!MapUserProfileStore.IsPlayableMapExtension(targetName) && !IsSebakFileName(targetName))
                throw new InvalidDataException($"拒絕清理非地圖或備份類型的檔案：{targetName}");
            if (!File.Exists(fullTarget)) continue;
            MapArchiveEditor.RejectExportLinks(fullTarget, allowCloudAncestors: true);

            try
            {
                var attrs = File.GetAttributes(fullTarget);
                if ((attrs & FileAttributes.ReparsePoint) != 0) continue;
                long len = new FileInfo(fullTarget).Length;
                if ((attrs & FileAttributes.ReadOnly) != 0) File.SetAttributes(fullTarget, attrs & ~FileAttributes.ReadOnly);

                if (quarantineDir != null)
                {
                    string rel = Path.GetRelativePath(fullMapsRoot, fullTarget);
                    if (rel.StartsWith("..", StringComparison.Ordinal) || Path.IsPathRooted(rel))
                        throw new InvalidDataException($"無效的地圖相對路徑：{item.FilePath}");
                    string dest = Path.Combine(quarantineDir, rel);
                    EnsureSafeParentDirectory(dest);
                    if (File.Exists(dest))
                        dest = Path.Combine(Path.GetDirectoryName(dest)!, $"{Path.GetFileNameWithoutExtension(dest)}_{Guid.NewGuid().ToString("N")[..6]}{Path.GetExtension(dest)}");
                    MapArchiveEditor.RejectExportLinks(dest, allowCloudAncestors: true);
                    File.Move(fullTarget, dest);
                }
                else File.Delete(fullTarget);

                count++; bytes += len; succeeded.Add(fullTarget);
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
            {
                failures.Add(new(fullTarget, targetName, ex.Message));
            }
        }

        return new MapCleanupExecutionResult
        {
            ProcessedCount = count, FreedBytes = bytes, BackupDir = count > 0 ? quarantineDir : null,
            SucceededPaths = succeeded, Failures = failures
        };
    }

    public static bool TryParseSeriesAndVersion(string fileName, out string normalizedSeriesKey, out Version? parsedVersion, out char suffixTag, out string rawVersionText)
    {
        normalizedSeriesKey = rawVersionText = string.Empty;
        parsedVersion = null;
        suffixTag = '\0';

        string stem = Utils.WarcraftColorText.StripCodes(Path.GetFileNameWithoutExtension(fileName ?? string.Empty).Trim()).Trim();
        if (stem.Length < 3 || VersionPattern.Match(stem) is not { Success: true } m) return false;
        string series = m.Groups["series"].Value.Trim(' ', '_', '-', '.', '【', '】', '[', ']');
        if (series.Length < 2) return false;

        string verStr = m.Groups["ver"].Value;
        string[] parts = verStr.Split('.');
        if (parts.Length is < 2 or > 4) return false;
        int[] nums = new int[4];
        for (int i = 0; i < parts.Length; i++)
            if (!int.TryParse(parts[i], NumberStyles.None, CultureInfo.InvariantCulture, out nums[i]) || nums[i] > 99999) return false;

        parsedVersion = new Version(nums[0], nums[1], nums[2], nums[3]);
        string tagGroup = m.Groups["tag"].Value;
        suffixTag = tagGroup.Length == 1 ? tagGroup[0] : '\0';
        rawVersionText = verStr + tagGroup;
        normalizedSeriesKey = SeriesSeparatorRegex.Replace(series, "").ToLowerInvariant();
        return normalizedSeriesKey.Length >= 2;
    }

    private static string? ResolveOriginalMapPathFromSebak(string sebakFullPath)
    {
        string fileName = Path.GetFileName(sebakFullPath);
        string? dir = Path.GetDirectoryName(sebakFullPath);
        if (string.IsNullOrEmpty(dir)) return null;
        if (TimestampedSebakRegex.Match(fileName) is { Success: true } m) return Path.Combine(dir, m.Groups["orig"].Value);
        return fileName.EndsWith(".sebak", StringComparison.OrdinalIgnoreCase) && fileName.Length > 6 ? Path.Combine(dir, fileName[..^6]) : null;
    }

    private static bool IsInDownloadFolder(string mapsRoot, string fullPath)
    {
        string rel = Path.GetRelativePath(mapsRoot, fullPath);
        return rel.StartsWith("Download" + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase) ||
               rel.StartsWith("Download" + Path.AltDirectorySeparatorChar, StringComparison.OrdinalIgnoreCase);
    }

    private static string? TryGetOrComputePartialHash(FileInfo fi)
    {
        long len = fi.Length, mtime = fi.LastWriteTimeUtc.Ticks;
        if (HashCache.TryGetValue(fi.FullName, out var cached) && cached.Length == len && cached.LastWriteUtcTicks == mtime) return cached.PartialHash;
        string? partial = TryComputePartialHashHex(fi.FullName);
        if (partial != null) HashCache[fi.FullName] = new(len, mtime, partial, len <= 12288 ? partial : null);
        return partial;
    }

    private static string? TryGetOrComputeFullSha256(FileInfo fi)
    {
        long len = fi.Length, mtime = fi.LastWriteTimeUtc.Ticks;
        if (HashCache.TryGetValue(fi.FullName, out var cached) && cached.Length == len && cached.LastWriteUtcTicks == mtime && cached.FullSha256 != null)
            return cached.FullSha256;
        string? full = TryComputeSha256Hex(fi.FullName);
        if (full != null)
            HashCache[fi.FullName] = new(len, mtime, cached.Length == len && cached.LastWriteUtcTicks == mtime ? cached.PartialHash : full, full);
        return full;
    }

    private static string? TryComputePartialHashHex(string filePath)
    {
        byte[] sample = ArrayPool<byte>.Shared.Rent(12288);
        try
        {
            using var fs = new FileStream(filePath, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete, 16384);
            long len = fs.Length;
            if (len <= 12288)
                return Convert.ToHexString(SHA256.HashData(sample.AsSpan(0, fs.ReadAtLeast(sample.AsSpan(0, (int)len), (int)len, false))));
            int read = fs.ReadAtLeast(sample.AsSpan(0, 4096), 4096, false);
            fs.Seek((len / 2) - 2048, SeekOrigin.Begin);
            read += fs.ReadAtLeast(sample.AsSpan(read, 4096), 4096, false);
            fs.Seek(len - 4096, SeekOrigin.Begin);
            read += fs.ReadAtLeast(sample.AsSpan(read, 4096), 4096, false);
            return Convert.ToHexString(SHA256.HashData(sample.AsSpan(0, read)));
        }
        catch { return null; }
        finally { ArrayPool<byte>.Shared.Return(sample); }
    }

    private static string? TryComputeSha256Hex(string filePath)
    {
        try
        {
            using var fs = new FileStream(filePath, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete, 131072, FileOptions.SequentialScan);
            return Convert.ToHexString(SHA256.HashData(fs));
        }
        catch { return null; }
    }
}
