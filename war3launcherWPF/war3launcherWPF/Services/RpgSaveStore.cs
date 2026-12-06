using System.Globalization;
using System.IO;
using System.IO.Compression;
using System.Text;
using System.Text.RegularExpressions;
using static war3launcherWPF.Services.SafeArchiveIo;

namespace war3launcherWPF.Services;

public enum RpgSaveEntryKind { ServerSaveSsv = 0, MallOrAddonSpa = 1, AchievementOrStat = 2, OtherIniKey = 3, LocalSaveFile = 4 }

public sealed class RpgSaveEntry
{
    public RpgSaveEntryKind Kind { get; init; }
    public string CategoryDisplay => Kind switch
    {
        RpgSaveEntryKind.ServerSaveSsv => "伺服器存檔 (SSV)",
        RpgSaveEntryKind.MallOrAddonSpa => "商城道具／附加 (SPA)",
        RpgSaveEntryKind.AchievementOrStat => "成就與統計",
        RpgSaveEntryKind.LocalSaveFile => "Save 本地檔案",
        _ => "其他平台鍵值"
    };
    public string Section { get; init; } = "DzAPI";
    public string Key { get; init; } = string.Empty;
    public string Value { get; set; } = string.Empty;
    public int? PlayerSlot { get; init; }
    public string SlotDisplay => PlayerSlot.HasValue ? $"{PlayerSlot.Value + 1} 樓 (Slot {PlayerSlot.Value})" : "全域／檔案";
    public string? FilePath { get; init; }
    public long FileSizeBytes { get; init; }
    public DateTime? LastModified { get; init; }
    public bool IsIniEntry => Kind != RpgSaveEntryKind.LocalSaveFile;
    public string MapGroup => RpgSaveStore.ExtractMapGroup(Kind, Section, Key);
    public string ValuePreview => IsIniEntry ? Value : $"{MapCleanupCandidate.FormatBytes(FileSizeBytes)} · {LastModified:yyyy/MM/dd HH:mm}";
}

public static class RpgSaveStore
{
    public const string IniFileName = "dz_w3_plugin.ini";
    public const string DefaultSection = "DzAPI";
    internal const long MaxIniFileBytes = 8L * 1024 * 1024;
    internal static readonly object IniGate = new();
    private static readonly Regex SlotKeyRegex = new(@"^(?<prefix>SSV|SPA|SAE|SAD|MLS)-(?<slot>\d{1,2})-(?<rest>.+)$",
        RegexOptions.IgnoreCase | RegexOptions.CultureInvariant | RegexOptions.Compiled);

    public static string GetIniPath(string basePath) => Path.Combine(Path.GetFullPath(basePath), IniFileName);
    public static string GetSaveFolderPath(string basePath) => Path.Combine(Path.GetFullPath(basePath), "Save");
    public static string GetBackupDirectory(string basePath) => Path.Combine(Path.GetFullPath(basePath), "Backups", "RpgSaves");

    internal static IEnumerable<(string Section, string Key, string Value, int LineIndex)> EnumerateIniEntries(List<string> lines)
    {
        string currentSection = string.Empty;
        for (int i = 0; i < lines.Count; i++)
        {
            string raw = lines[i], trimmed = raw.Trim();
            if (trimmed.Length == 0 || trimmed[0] is ';' or '#') continue;
            if (trimmed[0] == '[' && trimmed[^1] == ']') { currentSection = trimmed[1..^1].Trim(); continue; }
            int eq = raw.IndexOf('=');
            if (eq <= 0) continue;
            string key = raw[..eq].Trim();
            if (key.Length > 0)
                yield return (string.IsNullOrEmpty(currentSection) ? DefaultSection : currentSection, key, raw[(eq + 1)..].TrimEnd('\r', '\n'), i);
        }
    }

    public static List<RpgSaveEntry> LoadAll(string basePath)
    {
        if (string.IsNullOrWhiteSpace(basePath)) return new();
        var result = new List<RpgSaveEntry>();
        string iniPath = GetIniPath(basePath);
        List<string>? iniLines = null;
        lock (IniGate)
            if (File.Exists(iniPath)) { MapArchiveEditor.RejectExportLinks(iniPath, allowCloudAncestors: true); (iniLines, _) = ReadIniLines(iniPath); }

        if (iniLines != null)
            foreach (var (sec, key, val, _) in EnumerateIniEntries(iniLines))
            {
                var (kind, slot) = ClassifyIniKey(key);
                result.Add(new RpgSaveEntry { Kind = kind, Section = sec, Key = key, Value = val, PlayerSlot = slot });
            }

        string saveDir = GetSaveFolderPath(basePath);
        if (Directory.Exists(saveDir))
        {
            try
            {
                MapArchiveEditor.RejectExportLinks(saveDir, allowCloudAncestors: true);
                foreach (var fi in new DirectoryInfo(saveDir).EnumerateFiles("*", SafeEnumRecursive).OrderByDescending(f => f.LastWriteTimeUtc))
                    result.Add(new RpgSaveEntry
                    {
                        Kind = RpgSaveEntryKind.LocalSaveFile, Section = "Save",
                        Key = Path.GetRelativePath(saveDir, fi.FullName), Value = fi.FullName,
                        FilePath = fi.FullName, FileSizeBytes = fi.Length, LastModified = fi.LastWriteTime
                    });
            }
            catch { }
        }
        return result;
    }

    public static void SetIniValue(string basePath, string key, string value, string section = DefaultSection)
    {
        ValidateKeyAndValue(key, value, section);
        string iniPath = GetIniPath(basePath);
        lock (IniGate)
        {
            MapArchiveEditor.RejectExportLinks(iniPath, allowCloudAncestors: true);
            var (lines, encoding) = File.Exists(iniPath) ? ReadIniLines(iniPath) : (new List<string>(), AtomicJsonStore.Utf8NoBom);
            UpsertKeysBatchInLines(lines, [(section, key.Trim(), value)]);
            WriteIniLinesAtomically(iniPath, lines, encoding);
        }
    }

    public static bool DeleteIniKey(string basePath, string key, string section = DefaultSection)
    {
        if (string.IsNullOrWhiteSpace(key)) return false;
        string iniPath = GetIniPath(basePath);
        lock (IniGate)
        {
            if (!File.Exists(iniPath)) return false;
            MapArchiveEditor.RejectExportLinks(iniPath, allowCloudAncestors: true);
            var (lines, encoding) = ReadIniLines(iniPath);
            string targetKey = key.Trim();
            var toRemove = EnumerateIniEntries(lines)
                .Where(e => e.Section.Equals(section, StringComparison.OrdinalIgnoreCase) && e.Key.Equals(targetKey, StringComparison.OrdinalIgnoreCase))
                .Select(e => e.LineIndex).ToHashSet();
            if (toRemove.Count == 0) return false;
            WriteIniLinesAtomically(iniPath, lines.Where((_, i) => !toRemove.Contains(i)).ToList(), encoding);
            return true;
        }
    }

    public static string ExtractMapGroup(RpgSaveEntryKind kind, string? section, string? key)
    {
        string cleanKey = (key ?? string.Empty).Trim();
        if (kind == RpgSaveEntryKind.LocalSaveFile)
        {
            int sep = cleanKey.IndexOfAny(['\\', '/']);
            return sep > 0 ? cleanKey[..sep].Trim() : "Save 根目錄";
        }
        string cleanSec = (section ?? DefaultSection).Trim();
        if (cleanSec.Length > 0 && !cleanSec.Equals(DefaultSection, StringComparison.OrdinalIgnoreCase)) return cleanSec;
        var m = SlotKeyRegex.Match(cleanKey);
        string rest = m.Success ? m.Groups["rest"].Value : cleanKey;
        int delim = rest.IndexOfAny(['_', '-', ':']);
        return delim is >= 2 and <= 24 ? $"DzAPI:{rest[..delim]}" : "DzAPI 通用";
    }

    public static IReadOnlyList<string> ListMapGroups(IEnumerable<RpgSaveEntry> entries) =>
        entries.Select(e => e.MapGroup).Where(g => !string.IsNullOrWhiteSpace(g))
            .Distinct(StringComparer.OrdinalIgnoreCase).OrderBy(g => g, StringComparer.CurrentCultureIgnoreCase).ToArray();

    public static int MigratePlayerSlot(string basePath, int fromSlot, int toSlot, bool overwriteExisting = true, string? mapGroupFilter = null)
    {
        if (fromSlot is < 0 or > 15) throw new ArgumentOutOfRangeException(nameof(fromSlot), "來源樓層範圍需為 0–15。");
        if (toSlot is < 0 or > 15) throw new ArgumentOutOfRangeException(nameof(toSlot), "目標樓層範圍需為 0–15。");
        if (fromSlot == toSlot) return 0;

        string iniPath = GetIniPath(basePath);
        lock (IniGate)
        {
            if (!File.Exists(iniPath)) return 0;
            MapArchiveEditor.RejectExportLinks(iniPath, allowCloudAncestors: true);
            var (lines, encoding) = ReadIniLines(iniPath);
            var existingKeys = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            var pending = new List<(string Section, string TargetKey, string Value)>();
            string? groupFilter = string.IsNullOrWhiteSpace(mapGroupFilter) ? null : mapGroupFilter.Trim();

            foreach (var (sec, key, val, _) in EnumerateIniEntries(lines))
            {
                existingKeys.Add($"{sec}\u001F{key}");
                var m = SlotKeyRegex.Match(key);
                if (!m.Success || !int.TryParse(m.Groups["slot"].Value, NumberStyles.None, CultureInfo.InvariantCulture, out int slot) || slot != fromSlot) continue;
                if (groupFilter != null && !ExtractMapGroup(ClassifyIniKey(key).Kind, sec, key).Equals(groupFilter, StringComparison.OrdinalIgnoreCase)) continue;
                pending.Add((sec, $"{m.Groups["prefix"].Value}-{toSlot}-{m.Groups["rest"].Value}", val));
            }

            var toApply = pending.Where(item => overwriteExisting || !existingKeys.Contains($"{item.Section}\u001F{item.TargetKey}")).ToList();
            if (toApply.Count > 0) { UpsertKeysBatchInLines(lines, toApply); WriteIniLinesAtomically(iniPath, lines, encoding); }
            return toApply.Count;
        }
    }

    public static (int IniCount, int FileCount) ExportSingleMapSavePack(string basePath, string mapGroup, string targetZipPath)
    {
        if (string.IsNullOrWhiteSpace(basePath)) throw new ArgumentException("遊戲目錄不可為空。", nameof(basePath));
        if (string.IsNullOrWhiteSpace(mapGroup)) throw new ArgumentException("請選擇要匯出的地圖／存檔群組。", nameof(mapGroup));
        if (string.IsNullOrWhiteSpace(targetZipPath)) throw new ArgumentException("請指定匯出檔案路徑。", nameof(targetZipPath));

        string targetGroup = mapGroup.Trim();
        var matching = LoadAll(basePath).Where(e => e.MapGroup.Equals(targetGroup, StringComparison.OrdinalIgnoreCase)).ToList();
        if (matching.Count == 0) throw new InvalidOperationException($"找不到屬於群組「{targetGroup}」的任何存檔項目。");

        var iniItems = matching.Where(e => e.IsIniEntry).ToList();
        var fileItems = matching.Where(e => !e.IsIniEntry && !string.IsNullOrWhiteSpace(e.FilePath) && File.Exists(e.FilePath)).ToList();
        string saveRoot = GetSaveFolderPath(basePath);
        int writtenFiles = 0;

        AtomicWrite(Path.GetFullPath(targetZipPath), tempZip =>
        {
            using var fs = new FileStream(tempZip, FileMode.Create, FileAccess.Write, FileShare.None);
            using var zip = new ZipArchive(fs, ZipArchiveMode.Create);
            if (iniItems.Count > 0)
            {
                var iniLines = new List<string>();
                foreach (var secGroup in iniItems.GroupBy(x => x.Section, StringComparer.OrdinalIgnoreCase))
                {
                    iniLines.Add($"[{secGroup.Key}]");
                    foreach (var kv in secGroup) iniLines.Add($"{kv.Key}={kv.Value}");
                    iniLines.Add(string.Empty);
                }
                using var writer = new StreamWriter(zip.CreateEntry("partial_dz_w3_plugin.ini", CompressionLevel.Optimal).Open(), AtomicJsonStore.Utf8NoBom);
                writer.Write(string.Join("\r\n", iniLines));
            }
            foreach (var f in fileItems)
            {
                var fi = new FileInfo(f.FilePath!);
                if (fi.Length > 64L * 1024 * 1024) continue;
                AddFileToZip(zip, fi.FullName, "Save/" + Path.GetRelativePath(saveRoot, fi.FullName).Replace('\\', '/'));
                writtenFiles++;
            }
        });
        return (iniItems.Count, writtenFiles);
    }

    public static (int MergedIniKeys, int ExtractedFiles) ImportSingleMapSavePack(string basePath, string sourceZipPath, bool overwriteExisting = true)
    {
        if (string.IsNullOrWhiteSpace(basePath)) throw new ArgumentException("遊戲目錄不可為空。", nameof(basePath));
        if (string.IsNullOrWhiteSpace(sourceZipPath) || !File.Exists(sourceZipPath))
            throw new FileNotFoundException("找不到指定的單圖存檔壓縮包。", sourceZipPath);

        string fullBase = Path.GetFullPath(basePath), fullZip = Path.GetFullPath(sourceZipPath);
        MapArchiveEditor.RejectExportLinks(fullBase, allowCloudAncestors: true);
        MapArchiveEditor.RejectExportLinks(fullZip, allowCloudAncestors: true);

        const long maxTotalBytes = 128L * 1024 * 1024;
        long totalBytes = 0;
        int mergedKeys = 0, extractedFiles = 0;
        string backupStamp = DateTime.Now.ToString("yyyyMMdd_HHmmss_fff", CultureInfo.InvariantCulture);

        using var zip = OpenZipBounded(fullZip, maxTotalBytes, 4096, "單圖存檔壓縮包超過安全大小上限（128 MB）。", "單圖存檔包項目數量超過安全上限（最多 4096 項）。");
        using var rollback = new FileRollbackScope();
        lock (IniGate)
        {
            try
            {
                foreach (var entry in zip.Entries)
                {
                    if (NormalizeZipEntryPath(entry, "存檔包包含不安全的相對路徑：") is not string norm) continue;
                    if (norm.Equals("partial_dz_w3_plugin.ini", StringComparison.OrdinalIgnoreCase) || norm.Equals(IniFileName, StringComparison.OrdinalIgnoreCase))
                    {
                        byte[] raw = ReadEntryBytesBounded(entry, 4L * 1024 * 1024, ref totalBytes, maxTotalBytes,
                            "存檔包內的 INI 檔案超過安全上限（4 MB）。", "存檔包解壓縮大小超過安全上限（128 MB）。");
                        var (incomingLines, _) = DecodeIniBytes(raw);
                        string iniPath = GetIniPath(fullBase);
                        MapArchiveEditor.RejectExportLinks(iniPath, allowCloudAncestors: true);
                        var (lines, encoding) = File.Exists(iniPath) ? ReadIniLines(iniPath) : (new List<string>(), AtomicJsonStore.Utf8NoBom);
                        var existingSet = EnumerateIniEntries(lines).Select(x => $"{x.Section}\u001F{x.Key}").ToHashSet(StringComparer.OrdinalIgnoreCase);

                        var batchUpdates = new List<(string Section, string Key, string Value)>();
                        foreach (var (sec, k, v, _) in EnumerateIniEntries(incomingLines))
                        {
                            try { ValidateKeyAndValue(k, v, sec); } catch (Exception ex) when (ex is ArgumentException or InvalidDataException) { continue; }
                            string comp = $"{sec}\u001F{k}";
                            if (!overwriteExisting && existingSet.Contains(comp)) continue;
                            batchUpdates.Add((sec, k, v)); existingSet.Add(comp); mergedKeys++;
                        }
                        if (batchUpdates.Count > 0)
                        {
                            rollback.RecordBeforeMutate(iniPath);
                            UpsertKeysBatchInLines(lines, batchUpdates);
                            WriteIniLinesAtomically(iniPath, lines, encoding);
                        }
                    }
                    else if (norm.StartsWith("Save/", StringComparison.OrdinalIgnoreCase) && !string.IsNullOrWhiteSpace(norm["Save/".Length..]))
                    {
                        string subRel = norm["Save/".Length..];
                        string destPath = ResolveSubPathUnderRoot(GetSaveFolderPath(fullBase), subRel, entry.FullName, "存檔包路徑超出 Save 目錄範圍：");
                        if (!overwriteExisting && File.Exists(destPath)) continue;
                        if (File.Exists(destPath))
                        {
                            try
                            {
                                string bakDest = ResolveSubPathUnderRoot(Path.Combine(GetBackupDirectory(fullBase), "SingleMapBackup", backupStamp), subRel, entry.FullName, "");
                                EnsureSafeParentDirectory(bakDest);
                                MapArchiveEditor.RejectExportLinks(bakDest, allowCloudAncestors: true);
                                File.Copy(destPath, bakDest, overwrite: true);
                            }
                            catch (InvalidDataException) { }
                        }
                        ExtractEntryAtomically(entry, destPath, ref totalBytes, maxTotalBytes, "存檔包解壓縮大小超過安全上限（128 MB）。", rollback.RecordBeforeMutate);
                        extractedFiles++;
                    }
                }
                if (mergedKeys == 0 && extractedFiles == 0)
                    throw new InvalidDataException("所選壓縮包內沒有可匯入的單圖存檔資料（或同名項目已存在且未勾選覆蓋）。");
                return (mergedKeys, extractedFiles);
            }
            catch { rollback.Rollback(); throw; }
        }
    }

    public static string? TryCreatePreMemoryWarningSnapshot(string basePath, int maxRetained = 5)
    {
        if (string.IsNullOrWhiteSpace(basePath)) return null;
        try
        {
            string iniPath = GetIniPath(basePath), saveDir = GetSaveFolderPath(basePath);
            if (!File.Exists(iniPath) && !(Directory.Exists(saveDir) && Directory.EnumerateFiles(saveDir, "*", SafeEnumRecursive).Any())) return null;
            string bakDir = GetBackupDirectory(basePath);
            EnsureSafeDirectory(bakDir);
            string created = CreateSnapshotZip(basePath, Path.Combine(bakDir, $"PreMemWarn-{DateTime.Now:yyyyMMdd_HHmmss_fff}-{Guid.NewGuid().ToString("N")[..4]}.zip"));
            PruneMatchingFiles(bakDir, "PreMemWarn-*.zip", maxRetained, created);
            return created;
        }
        catch { return null; }
    }

    public static string CreateSnapshotZip(string basePath, string? targetZipPath = null)
    {
        if (string.IsNullOrWhiteSpace(basePath)) throw new ArgumentException("遊戲目錄不可為空。", nameof(basePath));
        string zipPath = string.IsNullOrWhiteSpace(targetZipPath)
            ? Path.Combine(GetBackupDirectory(basePath), $"RpgSave-{DateTime.Now:yyyyMMdd_HHmmss}.zip")
            : Path.GetFullPath(targetZipPath);
        string iniPath = GetIniPath(basePath), saveDir = GetSaveFolderPath(basePath);
        bool hasIni = File.Exists(iniPath), hasSaveDir = Directory.Exists(saveDir);
        if (!hasIni && !hasSaveDir) throw new InvalidOperationException("目前找不到 dz_w3_plugin.ini 或 Save 資料夾，尚無可備份的 RPG 存檔。");

        AtomicWrite(zipPath, tempZip =>
        {
            using var fs = new FileStream(tempZip, FileMode.Create, FileAccess.Write, FileShare.None);
            using var archive = new ZipArchive(fs, ZipArchiveMode.Create);
            if (hasIni)
            {
                byte[]? iniBytes = null;
                lock (IniGate)
                    if (File.Exists(iniPath))
                    {
                        MapArchiveEditor.RejectExportLinks(iniPath, allowCloudAncestors: true);
                        iniBytes = ReadFileBytesBounded(iniPath, MaxIniFileBytes, "dz_w3_plugin.ini 超過 8 MB 安全上限，無法備份。");
                    }
                if (iniBytes != null) { using var dst = archive.CreateEntry(IniFileName, CompressionLevel.Optimal).Open(); dst.Write(iniBytes, 0, iniBytes.Length); }
            }
            if (hasSaveDir) AddDirectoryToZip(archive, saveDir, "Save/", 64L * 1024 * 1024);
        });
        return zipPath;
    }

    public static int RestoreSnapshotZip(string basePath, string zipFilePath)
    {
        if (string.IsNullOrWhiteSpace(basePath)) throw new ArgumentException("遊戲目錄不可為空。", nameof(basePath));
        if (string.IsNullOrWhiteSpace(zipFilePath) || !File.Exists(zipFilePath))
            throw new FileNotFoundException("找不到指定的存檔備份壓縮包。", zipFilePath);

        string fullBase = Path.GetFullPath(basePath), iniPath = GetIniPath(fullBase);
        MapArchiveEditor.RejectExportLinks(zipFilePath, allowCloudAncestors: true);
        MapArchiveEditor.RejectExportLinks(fullBase, allowCloudAncestors: true);

        const long maxTotalRestoreBytes = 256L * 1024 * 1024;
        using var archive = OpenZipBounded(zipFilePath, maxTotalRestoreBytes, 4096, "存檔備份壓縮包超過安全大小上限（256 MB）。", "存檔備份壓縮包內含檔案數量過多。");
        int restoredFiles = 0;
        long totalBytes = 0;
        bool backedUpIni = false;
        using var rollback = new FileRollbackScope();

        lock (IniGate)
        {
            try
            {
                foreach (var entry in archive.Entries)
                {
                    if (NormalizeZipEntryPath(entry, "備份檔包含不安全的相對路徑：") is not string normEntry) continue;
                    string? destPath = normEntry.Equals(IniFileName, StringComparison.OrdinalIgnoreCase) ? iniPath
                        : normEntry.StartsWith("Save/", StringComparison.OrdinalIgnoreCase) ? ResolveSubPathUnderRoot(GetSaveFolderPath(fullBase), normEntry["Save/".Length..], entry.FullName, "備份檔路徑超出 Save 目錄範圍：")
                        : null;
                    if (destPath == null) continue;
                    if (destPath.Equals(iniPath, StringComparison.OrdinalIgnoreCase) && !backedUpIni) { BackupIniSidecar(destPath); backedUpIni = true; }
                    ExtractEntryAtomically(entry, destPath, ref totalBytes, maxTotalRestoreBytes, "解壓縮總大小超過安全上限（256 MB）。", rollback.RecordBeforeMutate);
                    restoredFiles++;
                }
                if (restoredFiles == 0) throw new InvalidDataException("所選的壓縮包內不含有效的 dz_w3_plugin.ini 或 Save 存檔檔案。");
                return restoredFiles;
            }
            catch { rollback.Rollback(); throw; }
        }
    }

    public static string? TryReadLocalSaveTextPreview(string filePath)
    {
        if (string.IsNullOrWhiteSpace(filePath) || !File.Exists(filePath) ||
            Path.GetExtension(filePath).ToLowerInvariant() is not (".txt" or ".pld" or ".ini" or ".sav")) return null;
        try
        {
            if (new FileInfo(filePath).Length is 0 or > 256 * 1024) return null;
            byte[] bytes = File.ReadAllBytes(filePath);
            return bytes.AsSpan().IndexOf((byte)0) >= 0 ? null : MapTextDocument.Decode(bytes).Text;
        }
        catch { return null; }
    }

    private static (RpgSaveEntryKind Kind, int? Slot) ClassifyIniKey(string key)
    {
        var m = SlotKeyRegex.Match(key);
        if (m.Success)
        {
            int? slot = int.TryParse(m.Groups["slot"].Value, NumberStyles.None, CultureInfo.InvariantCulture, out int parsed) ? parsed : null;
            return (m.Groups["prefix"].Value.ToUpperInvariant() switch { "SSV" => RpgSaveEntryKind.ServerSaveSsv, "SPA" => RpgSaveEntryKind.MallOrAddonSpa, _ => RpgSaveEntryKind.AchievementOrStat }, slot);
        }
        if (key.StartsWith("SSV", StringComparison.OrdinalIgnoreCase)) return (RpgSaveEntryKind.ServerSaveSsv, null);
        if (key.StartsWith("SPA", StringComparison.OrdinalIgnoreCase)) return (RpgSaveEntryKind.MallOrAddonSpa, null);
        if (key.StartsWith("SAE", StringComparison.OrdinalIgnoreCase) || key.StartsWith("SAD", StringComparison.OrdinalIgnoreCase) || key.StartsWith("MLS", StringComparison.OrdinalIgnoreCase))
            return (RpgSaveEntryKind.AchievementOrStat, null);
        return (RpgSaveEntryKind.OtherIniKey, null);
    }

    private static void ValidateKeyAndValue(string key, string value, string section)
    {
        if (string.IsNullOrWhiteSpace(section) || section.IndexOfAny(['[', ']', '\r', '\n', '\0']) >= 0) throw new ArgumentException("INI 區段名稱無效。", nameof(section));
        if (string.IsNullOrWhiteSpace(key) || key.IndexOfAny(['=', '[', ']', '\r', '\n', '\0']) >= 0) throw new ArgumentException("存檔鍵名不可為空，且不可包含 '='、'['、']' 或換行符號。", nameof(key));
        if (value == null || value.IndexOfAny(['\r', '\n', '\0']) >= 0) throw new ArgumentException("存檔數值不可包含換行或空字元。", nameof(value));
    }

    private static void UpsertKeysBatchInLines(List<string> lines, IReadOnlyList<(string Section, string Key, string Value)> updates)
    {
        if (updates.Count == 0) return;
        var dedup = new Dictionary<string, (string Section, string Key, string Value)>(StringComparer.OrdinalIgnoreCase);
        var dedupOrder = new List<string>(updates.Count);
        foreach (var (s, k, v) in updates)
        {
            string sec = string.IsNullOrEmpty(s) ? DefaultSection : s, comp = $"{sec}\u001F{k}";
            if (!dedup.ContainsKey(comp)) dedupOrder.Add(comp);
            dedup[comp] = (sec, k, v);
        }

        var keyToLineIndex = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
        var sectionLastLine = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
        string currentSection = string.Empty;
        for (int i = 0; i < lines.Count; i++)
        {
            string trimmed = lines[i].Trim();
            if (trimmed.StartsWith('[') && trimmed.EndsWith(']')) { sectionLastLine[currentSection = trimmed[1..^1].Trim()] = i; continue; }
            string effSec = string.IsNullOrEmpty(currentSection) ? DefaultSection : currentSection;
            if (trimmed.Length > 0 && sectionLastLine.ContainsKey(effSec)) sectionLastLine[effSec] = i;
            int eq = lines[i].IndexOf('=');
            if (eq > 0) keyToLineIndex.TryAdd($"{effSec}\u001F{lines[i][..eq].Trim()}", i);
        }

        var insertionsBySection = new Dictionary<string, List<string>>(StringComparer.OrdinalIgnoreCase);
        var newSections = new List<(string Section, List<string> Entries)>();
        var newSectionMap = new Dictionary<string, List<string>>(StringComparer.OrdinalIgnoreCase);

        foreach (string comp in dedupOrder)
        {
            var (sec, key, val) = dedup[comp];
            string formatted = $"{key}={val}";
            if (keyToLineIndex.TryGetValue(comp, out int existingIdx)) lines[existingIdx] = formatted;
            else if (sectionLastLine.ContainsKey(sec)) (insertionsBySection.TryGetValue(sec, out var list) ? list : insertionsBySection[sec] = new()).Add(formatted);
            else { if (!newSectionMap.TryGetValue(sec, out var list)) newSections.Add((sec, newSectionMap[sec] = list = new())); list.Add(formatted); }
        }

        if (insertionsBySection.Count > 0)
        {
            var insertsAtIndex = new Dictionary<int, List<string>>();
            foreach (var (sec, entries) in insertionsBySection)
                (insertsAtIndex.TryGetValue(sectionLastLine[sec], out var b) ? b : insertsAtIndex[sectionLastLine[sec]] = new()).AddRange(entries);
            var rebuilt = new List<string>(lines.Count + updates.Count);
            for (int i = 0; i < lines.Count; i++) { rebuilt.Add(lines[i]); if (insertsAtIndex.TryGetValue(i, out var extra)) rebuilt.AddRange(extra); }
            lines.Clear(); lines.AddRange(rebuilt);
        }

        foreach (var (sec, entries) in newSections)
        {
            if (lines.Count > 0 && lines[^1].Trim().Length > 0) lines.Add(string.Empty);
            lines.Add($"[{sec}]"); lines.AddRange(entries);
        }
    }

    internal static byte[] ReadFileBytesBounded(string path, long maxBytes, string limitMsg)
    {
        using var fs = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
        if (fs.Length > maxBytes) throw new InvalidDataException(limitMsg);
        using var ms = new MemoryStream((int)Math.Min(fs.Length, maxBytes));
        long total = 0;
        CopyStreamBounded(fs, ms, maxBytes, ref total, maxBytes, limitMsg, limitMsg);
        return ms.ToArray();
    }

    private static (List<string> Lines, Encoding Encoding) ReadIniLines(string iniPath) =>
        DecodeIniBytes(ReadFileBytesBounded(iniPath, MaxIniFileBytes, "RPG 存檔設定檔 (dz_w3_plugin.ini) 超過安全大小上限（8 MB）。"));

    internal static (List<string> Lines, Encoding Encoding) DecodeIniBytes(byte[] bytes)
    {
        Encoding encoding;
        string content;
        if (bytes.Length >= 2 && bytes[0] == 0xFF && bytes[1] == 0xFE)
        {
            encoding = new UnicodeEncoding(bigEndian: false, byteOrderMark: true);
            content = encoding.GetString(bytes, 2, bytes.Length - 2);
        }
        else
        {
            int offset = bytes.Length >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF ? 3 : 0;
            try { content = new UTF8Encoding(false, true).GetString(bytes, offset, bytes.Length - offset); encoding = AtomicJsonStore.Utf8NoBom; }
            catch { Encoding.RegisterProvider(CodePagesEncodingProvider.Instance); encoding = Encoding.GetEncoding(936); content = encoding.GetString(bytes); }
        }
        var lines = new List<string>();
        using var reader = new StringReader(content);
        while (reader.ReadLine() is string line) lines.Add(line);
        return (lines, encoding);
    }

    private static void BackupIniSidecar(string iniPath)
    {
        if (!File.Exists(iniPath)) return;
        string bakPath = iniPath + ".bak";
        MapArchiveEditor.RejectExportLinks(bakPath, allowCloudAncestors: true);
        File.Copy(iniPath, bakPath, overwrite: true);
    }

    private static void WriteIniLinesAtomically(string iniPath, List<string> lines, Encoding encoding)
    {
        BackupIniSidecar(iniPath);
        string text = string.Join("\r\n", lines) + "\r\n";
        byte[] payload;
        if (encoding is UnicodeEncoding)
        {
            byte[] preamble = encoding.GetPreamble(), body = encoding.GetBytes(text);
            payload = [.. preamble, .. body];
        }
        else payload = (encoding.CodePage == 65001 ? AtomicJsonStore.Utf8NoBom : encoding).GetBytes(text);
        AtomicWriteBytes(iniPath, payload);
    }
}
