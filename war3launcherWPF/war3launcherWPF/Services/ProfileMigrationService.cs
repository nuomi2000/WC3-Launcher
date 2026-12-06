using System.IO;
using System.IO.Compression;
using System.Text;
using System.Text.Json;
using static war3launcherWPF.Services.SafeArchiveIo;

namespace war3launcherWPF.Services;

public sealed class ProfileBundleManifest
{
    public int FormatVersion { get; set; } = 1;
    public string CreatedUtc { get; set; } = string.Empty;
    public string SourceBasePath { get; set; } = string.Empty;
    public bool HasLauncherConfig { get; set; }
    public int NamedProfileCount { get; set; }
    public int MapFavoriteCount { get; set; }
    public int MapNoteCount { get; set; }
    public int ModProfileCount { get; set; }
    public bool HasRpgSaves { get; set; }
}

public sealed class ProfileImportOptions
{
    public bool ImportLauncherConfig { get; set; } = true;
    public bool ImportNamedProfiles { get; set; } = true;
    public bool ImportMapProfilesAndNotes { get; set; } = true;
    public bool ImportModProfiles { get; set; } = true;
    public bool ImportRpgSaves { get; set; } = true;
}

public static class ProfileMigrationService
{
    private const string ManifestEntry = "manifest.json", ConfigEntry = "config/config.json",
        NamedProfilesEntry = "profiles/LauncherProfiles.v1.json", MapProfilesEntry = "profiles/MapProfiles.v1.json",
        ModProfilesEntry = "profiles/ModProfiles.v1.json", RpgIniEntry = "saves/dz_w3_plugin.ini", RpgSavePrefix = "saves/Save/";
    private const int MaxArchiveEntries = 2048;
    private const long MaxTotalUncompressedBytes = 256L * 1024 * 1024;
    private static readonly JsonSerializerOptions JsonOpts = new() { WriteIndented = true };

    public static ProfileBundleManifest ExportBundle(string basePath, string destinationZipPath)
    {
        if (string.IsNullOrWhiteSpace(basePath)) throw new ArgumentException("遊戲目錄不可為空。", nameof(basePath));
        if (string.IsNullOrWhiteSpace(destinationZipPath)) throw new ArgumentException("匯出檔案路徑不可為空。", nameof(destinationZipPath));

        string fullBase = Path.GetFullPath(basePath), fullZip = Path.GetFullPath(destinationZipPath);
        MapArchiveEditor.RejectExportLinks(fullBase, allowCloudAncestors: true);

        var manifest = new ProfileBundleManifest { FormatVersion = 1, CreatedUtc = DateTime.UtcNow.ToString("O"), SourceBasePath = fullBase };
        AtomicWrite(fullZip, tempZip =>
        {
            using var fs = new FileStream(tempZip, FileMode.CreateNew, FileAccess.Write, FileShare.None);
            using var zip = new ZipArchive(fs, ZipArchiveMode.Create, leaveOpen: false, entryNameEncoding: Encoding.UTF8);

            (string Src, string Entry, Action OnAdded)[] items =
            [
                (Path.Combine(fullBase, "config.json"), ConfigEntry, () => manifest.HasLauncherConfig = true),
                (LauncherProfileStore.GetStorePath(), NamedProfilesEntry, () => manifest.NamedProfileCount = LauncherProfileStore.ListProfileNames().Count),
                (MapUserProfileStore.GetStorePath(), MapProfilesEntry, () =>
                {
                    try
                    {
                        var doc = JsonSerializer.Deserialize<MapUserProfileDocument>(File.ReadAllText(MapUserProfileStore.GetStorePath(), Encoding.UTF8));
                        manifest.MapFavoriteCount = doc?.Favorites?.Count ?? 0;
                        manifest.MapNoteCount = doc?.MapNotes?.Count ?? 0;
                    }
                    catch { }
                }),
                (ModProfileStore.GetStorePath(), ModProfilesEntry, () => manifest.ModProfileCount = ModProfileStore.ListProfiles().Count),
                (RpgSaveStore.GetIniPath(fullBase), RpgIniEntry, () => manifest.HasRpgSaves = true)
            ];
            foreach (var (src, entryName, onAdded) in items)
            {
                if (!IsRegularExistingFile(src)) continue;
                AddFileToZip(zip, src, entryName);
                onAdded();
            }
            if (AddDirectoryToZip(zip, RpgSaveStore.GetSaveFolderPath(fullBase), RpgSavePrefix) > 0)
                manifest.HasRpgSaves = true;

            using var ms = zip.CreateEntry(ManifestEntry, CompressionLevel.Optimal).Open();
            byte[] manifestBytes = Encoding.UTF8.GetBytes(JsonSerializer.Serialize(manifest, JsonOpts));
            ms.Write(manifestBytes, 0, manifestBytes.Length);
        });
        return manifest;
    }

    public static ProfileBundleManifest InspectBundle(string zipPath)
    {
        if (string.IsNullOrWhiteSpace(zipPath) || !File.Exists(zipPath))
            throw new FileNotFoundException("找不到指定的偏好遷移包檔案。", zipPath);

        using var zip = OpenValidatedBundle(zipPath);
        var manifestEntry = zip.GetEntry(ManifestEntry)
            ?? throw new InvalidDataException("此壓縮包缺少 manifest.json，不是有效的 .wc3profile.zip 遷移包。");
        long ignored = 0;
        var manifest = ReadJsonEntry<ProfileBundleManifest>(manifestEntry, 256 * 1024, ref ignored)
            ?? throw new InvalidDataException("無法解析遷移包 manifest.json。");

        manifest.HasLauncherConfig = zip.GetEntry(ConfigEntry) != null;
        manifest.HasRpgSaves = zip.GetEntry(RpgIniEntry) != null ||
            zip.Entries.Any(e => NormalizeEntryName(e.FullName).StartsWith(RpgSavePrefix, StringComparison.OrdinalIgnoreCase));
        return manifest;
    }

    public static (List<string> RestoredSections, string? BackupFolder) ImportBundle(
        string zipPath, string targetBasePath, ProfileImportOptions options)
    {
        ArgumentNullException.ThrowIfNull(options);
        if (string.IsNullOrWhiteSpace(targetBasePath))
            throw new ArgumentException("目標遊戲目錄不可為空。", nameof(targetBasePath));

        string fullBase = Path.GetFullPath(targetBasePath);
        EnsureSafeDirectory(fullBase);
        using var zip = OpenValidatedBundle(zipPath);

        string sourceBase = string.Empty;
        if (zip.GetEntry(ManifestEntry) is ZipArchiveEntry mfEntry)
        {
            try { long ignored = 0; sourceBase = ReadJsonEntry<ProfileBundleManifest>(mfEntry, 256 * 1024, ref ignored)?.SourceBasePath ?? string.Empty; }
            catch { }
        }

        string backupDir = Path.Combine(fullBase, "Backups", $"ProfileImport-{DateTime.Now:yyyyMMdd_HHmmss}");
        bool createdAnyBackup = false;
        void BackupExisting(string existingPath, string backupSubName)
        {
            if (!File.Exists(existingPath)) return;
            MapArchiveEditor.RejectExportLinks(existingPath, allowCloudAncestors: true);
            EnsureSafeDirectory(backupDir);
            string dst = Path.Combine(backupDir, backupSubName);
            EnsureSafeParentDirectory(dst);
            MapArchiveEditor.RejectExportLinks(dst, allowCloudAncestors: true);
            File.Copy(existingPath, dst, overwrite: true);
            createdAnyBackup = true;
        }

        var restored = new List<string>();
        long totalBytes = 0;

        if (options.ImportLauncherConfig && zip.GetEntry(ConfigEntry) is ZipArchiveEntry cfgEntry)
        {
            var parsedCfg = ConfigurationJson.Deserialize(ReadEntryUtf8(cfgEntry, 2 * 1024 * 1024, ref totalBytes))
                ?? throw new InvalidDataException("遷移包內的 config.json 內容無效。");
            parsedCfg.Name = ConfigValidator.NormalizePlayerName(parsedCfg.Name);
            var validation = ConfigValidator.ValidateConfig(parsedCfg, checkSharedKeys: false);
            if (!validation.IsValid)
                throw new InvalidDataException("遷移包內的 config.json 未通過驗證：" + string.Join("；", validation.Errors));

            string targetCfg = Path.Combine(fullBase, "config.json");
            MapArchiveEditor.RejectExportLinks(targetCfg, allowCloudAncestors: true);
            BackupExisting(targetCfg, "config.json");
            AtomicWriteUtf8(targetCfg, ConfigurationJson.Serialize(parsedCfg));
            restored.Add("啟動器設定 (config.json)");
        }

        if (options.ImportNamedProfiles && zip.GetEntry(NamedProfilesEntry) is ZipArchiveEntry npEntry &&
            ReadJsonEntry<LauncherProfilesDocument>(npEntry, 4 * 1024 * 1024, ref totalBytes)?.Profiles is { Count: > 0 } incomingProfiles)
        {
            BackupExisting(LauncherProfileStore.GetStorePath(), "LauncherProfiles.v1.json");
            int importedCount = 0, skippedCap = 0, skippedInvalid = 0;
            foreach (var prof in incomingProfiles)
            {
                if (string.IsNullOrWhiteSpace(prof.Name) || string.IsNullOrWhiteSpace(prof.ConfigJson)) { skippedInvalid++; continue; }
                try
                {
                    if (ConfigurationJson.Deserialize(prof.ConfigJson) is not { } cfg) { skippedInvalid++; continue; }
                    LauncherProfileStore.SaveProfile(prof.Name, cfg);
                    importedCount++;
                }
                catch (InvalidOperationException) { skippedCap++; }
                catch (Exception ex) when (ex is JsonException or InvalidDataException or ArgumentException or IOException or UnauthorizedAccessException) { skippedInvalid++; }
            }
            if (importedCount + skippedCap + skippedInvalid > 0)
            {
                var notes = new List<string>();
                if (skippedCap > 0) notes.Add($"{skippedCap} 組超過 50 組上限已略過");
                if (skippedInvalid > 0) notes.Add($"{skippedInvalid} 組損毀或格式無效已略過");
                restored.Add(notes.Count > 0
                    ? $"命名設定方案 ({importedCount} 組，另有 {string.Join("、", notes)})"
                    : $"命名設定方案 ({importedCount} 組)");
            }
        }

        if (options.ImportMapProfilesAndNotes && zip.GetEntry(MapProfilesEntry) is ZipArchiveEntry mpEntry &&
            ReadJsonEntry<MapUserProfileDocument>(mpEntry, 8 * 1024 * 1024, ref totalBytes) is { } incomingMp)
        {
            BackupExisting(MapUserProfileStore.GetStorePath(), "MapProfiles.v1.json");
            MergeMapUserProfileWithRemap(incomingMp, sourceBase, fullBase);
            restored.Add("地圖收藏、專屬配置與密碼備忘錄");
        }

        if (options.ImportModProfiles && zip.GetEntry(ModProfilesEntry) is ZipArchiveEntry modEntry &&
            ReadJsonEntry<ModProfileDocument>(modEntry, 4 * 1024 * 1024, ref totalBytes)?.Profiles is { Count: > 0 } incomingMods)
        {
            BackupExisting(ModProfileStore.GetStorePath(), "ModProfiles.v1.json");
            int mergedCount = ModProfileStore.MergeImportedProfiles(incomingMods);
            if (mergedCount > 0) restored.Add($"模組啟停方案 ({mergedCount} 組)");
        }

        if (options.ImportRpgSaves)
        {
            bool anySaveRestored = false;
            const string limitMsg = "遷移包實際解壓縮總容量超過 256 MB 安全上限。";
            if (zip.GetEntry(RpgIniEntry) is ZipArchiveEntry iniEntry)
            {
                string targetIni = RpgSaveStore.GetIniPath(fullBase);
                BackupExisting(targetIni, RpgSaveStore.IniFileName);
                ExtractEntryAtomically(iniEntry, targetIni, ref totalBytes, MaxTotalUncompressedBytes, limitMsg);
                anySaveRestored = true;
            }
            string saveRoot = RpgSaveStore.GetSaveFolderPath(fullBase);
            foreach (var entry in zip.Entries)
            {
                string norm = NormalizeEntryName(entry.FullName);
                if (!norm.StartsWith(RpgSavePrefix, StringComparison.OrdinalIgnoreCase)) continue;
                string relInsideSave = norm[RpgSavePrefix.Length..];
                if (string.IsNullOrWhiteSpace(relInsideSave) || relInsideSave.EndsWith('/')) continue;

                string destFile = ResolveSubPathUnderRoot(saveRoot, relInsideSave, entry.FullName, "偵測到不安全的 Save 相對路徑：");
                BackupExisting(destFile, Path.Combine("Save", relInsideSave.Replace('/', Path.DirectorySeparatorChar)));
                ExtractEntryAtomically(entry, destFile, ref totalBytes, MaxTotalUncompressedBytes, limitMsg);
                anySaveRestored = true;
            }
            if (anySaveRestored) restored.Add("RPG 平台與本地存檔");
        }

        return (restored, createdAnyBackup ? backupDir : null);
    }

    public static string RemapMapPathToTargetBase(string rawMapPath, string? sourceBasePath, string targetBasePath)
    {
        if (string.IsNullOrWhiteSpace(rawMapPath) || string.IsNullOrWhiteSpace(targetBasePath)) return rawMapPath;
        string normalizedRaw = rawMapPath.Replace('/', '\\').Trim();
        string fullTargetBase = Path.GetFullPath(targetBasePath).TrimEnd('\\');

        if (!string.IsNullOrWhiteSpace(sourceBasePath))
        {
            string cleanSource = sourceBasePath.Replace('/', '\\').TrimEnd('\\') + "\\";
            if (normalizedRaw.StartsWith(cleanSource, StringComparison.OrdinalIgnoreCase))
            {
                string rel = normalizedRaw[cleanSource.Length..];
                if (!rel.StartsWith("..", StringComparison.Ordinal) && !Path.IsPathRooted(rel))
                    return Path.Combine(fullTargetBase, rel);
            }
        }
        const string mapsMarker = @"\maps\";
        int idx = normalizedRaw.IndexOf(mapsMarker, StringComparison.OrdinalIgnoreCase);
        if (idx >= 0)
        {
            string relUnderMaps = normalizedRaw[(idx + mapsMarker.Length)..];
            if (!string.IsNullOrWhiteSpace(relUnderMaps) && !relUnderMaps.StartsWith("..", StringComparison.Ordinal))
                return Path.Combine(fullTargetBase, "Maps", relUnderMaps);
        }
        return rawMapPath;
    }

    private static void MergeMapUserProfileWithRemap(MapUserProfileDocument incoming, string? sourceBase, string targetBase)
    {
        string Remap(string p) => RemapMapPathToTargetBase(p, sourceBase, targetBase);
        if (incoming.Favorites != null)
            foreach (string fav in incoming.Favorites)
                if (Remap(fav) is string r && !MapUserProfileStore.IsFavorite(r)) MapUserProfileStore.ToggleFavorite(r);
        if (incoming.LaunchPresets != null)
            foreach (var (key, presetText) in incoming.LaunchPresets)
                if (Enum.TryParse<ViewModels.FeatureScenarioPreset>(presetText, ignoreCase: true, out var preset))
                    MapUserProfileStore.SetLaunchPreset(Remap(key), preset);
        if (incoming.LaunchBindings != null)
            foreach (var (key, binding) in incoming.LaunchBindings)
                if (binding is { IsEmpty: false }) MapUserProfileStore.SetLaunchBinding(Remap(key), binding);
        if (incoming.MapNotes != null)
            foreach (var (key, note) in incoming.MapNotes)
                if (!string.IsNullOrWhiteSpace(note) && Remap(key) is string r && string.IsNullOrWhiteSpace(MapUserProfileStore.GetMapNote(r)))
                    MapUserProfileStore.SetMapNote(r, note);
    }

    private static ZipArchive OpenValidatedBundle(string zipPath)
    {
        string fullZip = Path.GetFullPath(zipPath);
        MapArchiveEditor.RejectExportLinks(fullZip, allowCloudAncestors: true);
        var fs = new FileStream(fullZip, FileMode.Open, FileAccess.Read, FileShare.Read);
        try
        {
            var zip = new ZipArchive(fs, ZipArchiveMode.Read, leaveOpen: false, entryNameEncoding: Encoding.UTF8);
            try
            {
                if (zip.Entries.Count > MaxArchiveEntries)
                    throw new InvalidDataException($"遷移包內檔案數量超過上限（最多 {MaxArchiveEntries} 個項目）。");
                long totalBytes = 0;
                foreach (var entry in zip.Entries)
                {
                    string norm = NormalizeEntryName(entry.FullName);
                    if (string.IsNullOrWhiteSpace(norm) || norm.StartsWith('/') || norm == ".." ||
                        norm.Contains("../", StringComparison.Ordinal) || norm.Contains("/..", StringComparison.Ordinal) ||
                        norm.Contains(':', StringComparison.Ordinal))
                        throw new InvalidDataException($"遷移包包含不安全的項目路徑：{entry.FullName}");
                    if (entry.Length < 0 || entry.Length > MaxTotalUncompressedBytes - totalBytes)
                        throw new InvalidDataException("遷移包解壓縮總容量超過 256 MB 安全上限。");
                    totalBytes += entry.Length;
                }
                return zip;
            }
            catch { zip.Dispose(); throw; }
        }
        catch { fs.Dispose(); throw; }
    }

    private static string NormalizeEntryName(string name) => (name ?? string.Empty).Replace('\\', '/').TrimStart();

    private static string ReadEntryUtf8(ZipArchiveEntry entry, int maxBytes, ref long totalBytes) =>
        Encoding.UTF8.GetString(ReadEntryBytesBounded(entry, maxBytes, ref totalBytes, MaxTotalUncompressedBytes,
            $"項目 {entry.FullName} 解壓縮後超過大小上限。", "遷移包解壓縮總容量超過 256 MB 安全上限。")).TrimStart('\uFEFF');

    private static T? ReadJsonEntry<T>(ZipArchiveEntry entry, int maxBytes, ref long totalBytes) =>
        JsonSerializer.Deserialize<T>(ReadEntryUtf8(entry, maxBytes, ref totalBytes));
}
