using System.Text.Json;
using SharedUI;
using static war3apienvWPF.ManifestFileMigrator;

namespace war3apienvWPF;

public static class LegacyMemoryOptimizationMigration
{
    private const long MaxMigratableConfigBytes = 1024 * 1024;
    private static readonly string[] AllModuleFolders = ["", "Mods", "Extensions"], PluginFolders = ["Mods", "Extensions"];
    private static readonly string[] RetiredFontSourceFiles = ["Unicode/source.ttf", "zhtw/source.ttf", "zhcn/source.ttf", "OFL-1.1.txt", ".wc3font"];
    private static readonly string[] FontAliasFiles = [.. CoreFontAliases, "nimrodmt.ttf", "arialn.ttf", "arheiuhk_bd.ttf", "edosz.ttf"];

    private static (string Name, string[] Folders)[] All(params string[] names) => names.Select(n => (n, AllModuleFolders)).ToArray();

    private static readonly (string Feature, (string Name, string[] Folders)[] Files)[] StandaloneModuleGroups =
    [
        ("MemoryOptimization", All("StormBreaker.dll", "StormBreaker.PathCapUnlock.dll", "StormBreaker.asi")),
        ("ShowTrade", All("ShowTrade.dll")),
        ("FullScreenSwitcher", All("FullScreenSwitcher.dll")),
        ("MapReveal", All("SodaFat.dll")),
        ("GameAssist", All("WFEDll.dll", "WFE.mix")),
        ("GameOptimization", [("WarcraftHelper.dll", AllModuleFolders), ("SodaSoFat.ini", AllModuleFolders), ("d3d9.dll", PluginFolders)]),
        ("BuiltInModules", All("JassDebug.dll", "ShowUnitInfo.dll", "SodaFatPlatformName.dll", "FontOptimization.dll"))
    ];

    private static readonly HashSet<string> ObsoletePluginFiles = CiSet(StandaloneModuleGroups.SelectMany(g => g.Files).Select(f => f.Name));

    public static string? Backup(string gameDirectory) => BackupGroup(gameDirectory, 0);
    public static string? BackupTradeDisplay(string gameDirectory) => BackupGroup(gameDirectory, 1);
    public static string? BackupFullScreenSwitcher(string gameDirectory) => BackupGroup(gameDirectory, 2);
    public static string? BackupMapReveal(string gameDirectory) => BackupGroup(gameDirectory, 3);
    public static string? BackupWfe(string gameDirectory) => BackupGroup(gameDirectory, 4);
    public static string? BackupWarcraftHelper(string gameDirectory) => BackupGroup(gameDirectory, 5);
    public static string? BackupBuiltInReplacements(string gameDirectory) => BackupGroup(gameDirectory, 6);

    internal static void BackupAllStandaloneModules(string gameDirectory)
    {
        for (int i = 0; i < StandaloneModuleGroups.Length; i++) BackupGroup(gameDirectory, i);
    }

    private static string? BackupGroup(string gameDirectory, int i) =>
        BackupKnownModules(gameDirectory, StandaloneModuleGroups[i].Feature, StandaloneModuleGroups[i].Files);

    public static string GetEmbeddedRuntimeDirectory(string basePath) => RuntimePathHash.GetRuntimeDirectory(basePath, null);
    public static string? GetProtectedElevatedRuntimeDirectory(string basePath, string? programDataOverride = null) =>
        RuntimePathHash.GetProtectedElevatedRuntimeDirectory(basePath, programDataOverride);
    public static string GetEmbeddedRuntimeDirectory(string basePath, string? localAppDataOverride) =>
        RuntimePathHash.GetRuntimeDirectory(basePath, localAppDataOverride);
    public static bool IsObsoletePluginFile(string name) => ObsoletePluginFiles.Contains(name);

    private static bool TryValidateSafeRoot(string gameDirectory, out string root)
    {
        root = Path.GetFullPath(gameDirectory);
        PathGuard.RejectLinkedAncestors(root);
        string backups = Path.Combine(root, "Backups");
        return !IsReparsePointEntry(root) && !(Directory.Exists(backups) && IsReparsePointEntry(backups));
    }

    private static void TryMoveToBackup(string root, string preferredName, ref string? backup, string sourceFile, string backupRelPath)
    {
        try { backup ??= AllocateBackupDirectory(root, preferredName); MoveFileSafely(sourceFile, Path.Combine(backup, backupRelPath)); }
        catch { }
    }

    public static string? BackupIntegratedWar3Launch(string gameDirectory) => BackupIntegratedWar3Launch(gameDirectory, null);

    public static string? BackupIntegratedWar3Launch(string gameDirectory, string? localAppDataOverride)
    {
        if (!TryValidateSafeRoot(gameDirectory, out string root)) return null;
        string launch = Path.Combine(root, "war3launch");
        if (!Directory.Exists(launch) || File.Exists(Path.Combine(launch, "YDWE.exe")) || IsReparsePointEntry(launch)) return null;

        var unmigrated = MigrateWar3LaunchConfigs(root, launch, localAppDataOverride);
        string? backup = null;
        string ydweConfig = Path.Combine(launch, "bin", "YDWEConfig.exe");
        if (File.Exists(ydweConfig) && !HasReparsePointWithin(ydweConfig, launch))
            try
            {
                backup ??= AllocateBackupDirectory(root, "War3Launch-Integrated");
                MoveFileSafely(ydweConfig, Path.Combine(backup, "war3launch", "bin", "YDWEConfig.exe"));
            }
            catch { return null; }

        try
        {
            string patchPrefix = Path.Combine("share", "patch") + Path.DirectorySeparatorChar;
            foreach (string residual in Directory.EnumerateFiles(launch, "*", SafeRecursiveEnum).ToArray())
            {
                string full = Path.GetFullPath(residual), relPath = Path.GetRelativePath(launch, full);
                if (!relPath.StartsWith(patchPrefix, StringComparison.OrdinalIgnoreCase) &&
                    File.Exists(full) && !HasReparsePointWithin(full, launch) && !unmigrated.Contains(full))
                    TryMoveToBackup(root, "War3Launch-Integrated", ref backup, full, Path.Combine("war3launch", relPath));
            }
        }
        catch { }
        CleanupEmptyDirectoryTree(launch);
        return backup;
    }

    private static HashSet<string> MigrateWar3LaunchConfigs(string root, string launch, string? localAppDataOverride)
    {
        var unmigrated = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        string runtimeCache = GetEmbeddedRuntimeDirectory(root, localAppDataOverride);
        bool cacheSafe = false;
        try { PathGuard.RejectLinkedAncestors(runtimeCache); cacheSafe = !IsReparsePointEntry(runtimeCache); } catch { }

        foreach (var (cfgRel, isEverCfg) in RuntimeConfigEntries)
        {
            string relNorm = NormRel(cfgRel), srcCfg = Path.GetFullPath(Path.Combine(launch, relNorm));
            if (!File.Exists(srcCfg) || HasReparsePointWithin(srcCfg, launch)) continue;
            long srcLen = -1;
            try { srcLen = new FileInfo(srcCfg).Length; } catch { }
            if (srcLen <= 0) continue;

            bool confirmed = false;
            if (cacheSafe && srcLen <= MaxMigratableConfigBytes)
                try
                {
                    string dstCfg = Path.Combine(runtimeCache, relNorm);
                    if (!HasReparsePointWithin(dstCfg, runtimeCache))
                    {
                        if (!HasNonEmptyRegularFile(dstCfg) || RuntimePathHash.FileMatchesDefaultConfigTemplate(dstCfg, isEverCfg))
                            CopyFileSafely(srcCfg, dstCfg, true);
                        confirmed = HasNonEmptyRegularFile(dstCfg) &&
                            (!RuntimePathHash.FileMatchesDefaultConfigTemplate(dstCfg, isEverCfg) || RuntimePathHash.FileMatchesDefaultConfigTemplate(srcCfg, isEverCfg));
                    }
                }
                catch { }
            if (!confirmed) unmigrated.Add(srcCfg);
        }

        MigrateLegacyRootJsons(root, launch, MaxMigratableConfigBytes, unmigrated);
        return unmigrated;
    }

    private static bool HasActiveCustomFontPreference(string root, string fontsDir)
    {
        try
        {
            string configPath = Path.Combine(root, "config.json");
            if (!File.Exists(configPath) || new FileInfo(configPath).Length > MaxMigratableConfigBytes) return false;
            using var doc = JsonDocument.Parse(File.ReadAllText(configPath));
            if (!doc.RootElement.TryGetProperty("FontOption", out var prop) || prop.ValueKind != JsonValueKind.String) return false;
            string? opt = prop.GetString()?.Trim();
            if (string.IsNullOrEmpty(opt) || opt is "萬國碼" or "文泉驛微米黑" or "文泉驛正黑" || opt.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0)
                return false;
            string customDir = Path.Combine(fontsDir, "Custom");
            return File.Exists(Path.Combine(customDir, opt + ".ttf")) || File.Exists(Path.Combine(customDir, opt + ".otf"));
        }
        catch { return false; }
    }

    public static string? BackupIntegratedFonts(string gameDirectory)
    {
        if (!TryValidateSafeRoot(gameDirectory, out string root)) return null;
        string fontsDir = Path.Combine(root, "Fonts");
        string? backup = null;

        if (Directory.Exists(fontsDir) && !IsReparsePointEntry(fontsDir))
        {
            var toRetire = HasActiveCustomFontPreference(root, fontsDir) ? RetiredFontSourceFiles : RetiredFontSourceFiles.Concat(FontAliasFiles);
            foreach (string rel in toRetire)
            {
                string relNorm = NormRel(rel), file = Path.Combine(fontsDir, relNorm);
                if (File.Exists(file) && !HasReparsePointWithin(file, fontsDir))
                    TryMoveToBackup(root, "Fonts-Integrated", ref backup, file, Path.Combine("Fonts", relNorm));
            }
            CleanupEmptyDirectoryTree(fontsDir);
        }

        foreach (string alias in FontAliasFiles.Append(".wc3font"))
            if (Path.Combine(root, alias) is var file && File.Exists(file) && !IsReparsePointEntry(file))
                TryMoveToBackup(root, "Fonts-Integrated", ref backup, file, alias);
        return backup;
    }

    private static string? BackupKnownModules(string gameDirectory, string feature, (string Name, string[] Folders)[] files)
    {
        string root = Path.GetFullPath(gameDirectory), rootPrefix = root.TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar;
        string backupsDir = Path.Combine(root, "Backups");
        string? backup = null;

        foreach (string dir in AllModuleFolders)
        foreach (var (name, folders) in files)
        {
            if (!folders.Contains(dir)) continue;
            string file = Path.GetFullPath(Path.Combine(root, dir, name));
            if (!file.StartsWith(rootPrefix, StringComparison.OrdinalIgnoreCase)) throw new IOException("舊版模組路徑無效。");
            if (!File.Exists(file)) continue;
            if (HasReparsePointWithin(Path.GetDirectoryName(file)!, root)) throw new IOException("舊版模組位於連結目錄，無法自動搬移。");
            if (IsReparsePointEntry(file)) throw new IOException("舊版模組是連結檔案，無法自動搬移。");
            backup ??= AllocateUniqueBackupDirectory(root, feature);
            if (Directory.Exists(backupsDir) && IsReparsePointEntry(backupsDir)) throw new IOException("備份目錄不能是連結。");
            MoveFileSafely(file, Path.Combine(backup, dir, name), false);
        }
        return backup;
    }
}
