using static war3apienvWPF.ManifestFileMigrator;
using static war3apienvWPF.LegacyMemoryOptimizationMigration;

namespace war3apienvWPF;

public static class RestorationService
{
    private static readonly HashSet<string> PreservedNames = CiSet(WarcraftCoreFileNames.Concat([
        "Maps", "Movies", "redist", "miles", "Save", "Saves", "Replay", "Replays",
        "Screenshots", "Logs", "Backups", "dz_w3_plugin.ini", "CustomKeys.txt", "CustomKeysSample.txt"
    ]));

    private static readonly HashSet<string> PreservedUserConfigNames = CiSet(["config.json", "War3FixFont.json", "soda_chat_state.json"]);
    private static bool IsLink(FileSystemInfo f) => (f.Attributes & FileAttributes.ReparsePoint) != 0;

    public static string Restore(string gameDirectory, bool keepExtensions) => Restore(gameDirectory, keepExtensions, false);
    public static string Restore(string gameDirectory, bool keepExtensions, bool preserveUserConfigs) =>
        Restore(gameDirectory, keepExtensions, preserveUserConfigs, null, null);

    internal static string Restore(
        string gameDirectory, bool keepExtensions, bool preserveUserConfigs,
        string? localAppDataOverride, string? programDataOverride)
    {
        var root = new DirectoryInfo(Path.GetFullPath(gameDirectory));
        PathGuard.RejectLinkedAncestors(root.FullName);
        if (!File.Exists(Path.Combine(root.FullName, "War3.exe"))) throw new InvalidOperationException("目錄必須包含 War3.exe。");
        if (IsLink(root)) throw new InvalidOperationException("請選擇實際遊戲目錄，而非目錄連結。");
        PathGuard.EnsureGameNotRunning(root.FullName);

        string backupParent = Path.Combine(root.FullName, "Backups");
        if (Directory.Exists(backupParent) && IsReparsePointEntry(backupParent))
            throw new InvalidOperationException("備份目錄不可為目錄連結。");
        if (preserveUserConfigs) MigrateLegacyUserConfigsIfNeeded(root.FullName, localAppDataOverride);

        string backup = Path.Combine(backupParent, $"Restore-{DateTime.Now:yyyyMMdd-HHmmss}-{Guid.NewGuid():N}");
        Directory.CreateDirectory(backup);

        MoveBatchWithRollback(moved =>
        {
            foreach (var entry in root.GetFileSystemInfos())
            {
                if (PreservedNames.Contains(entry.Name) || IsLink(entry) ||
                    (entry is FileInfo && (IsMap(entry.Name) || (preserveUserConfigs && PreservedUserConfigNames.Contains(entry.Name)))))
                    continue;

                bool kept = keepExtensions && Eq(entry.Name, "Extensions");
                if (entry is DirectoryInfo folder && (kept || (Eq(folder.Name, "war3launch")
                    ? ContainsReparsePointInSubtree(folder.FullName) : ContainsUserData(folder))))
                {
                    MoveObsoleteModules(folder, Path.Combine(backup, entry.Name), moved);
                    continue;
                }
                if (kept) continue;
                if (preserveUserConfigs && entry is DirectoryInfo subDir && TryMoveDirectoryPreserving(subDir, Path.Combine(backup, entry.Name), moved))
                    continue;
                MoveEntryTracked(entry.FullName, Path.Combine(backup, entry.Name), entry is DirectoryInfo, moved);
            }
            ObsoleteResourceMigration.MoveToBackup(root.FullName, backup, moved);
        }, emptyBackupDirToClean: backup);

        string userCache = GetEmbeddedRuntimeDirectory(root.FullName, localAppDataOverride);
        CleanRuntimeCacheDirectory(userCache, Path.Combine(backup, "SodaFatRuntime"), preserveUserConfigs);
        string? elevated = GetProtectedElevatedRuntimeDirectory(root.FullName, programDataOverride);
        if (!string.IsNullOrWhiteSpace(elevated) && !Eq(Path.GetFullPath(elevated), Path.GetFullPath(userCache)))
            CleanRuntimeCacheDirectory(elevated, Path.Combine(backup, "SodaFatRuntime-Elevated"), false);
        return backup;
    }

    private static bool TryMoveDirectoryPreserving(
        DirectoryInfo folder, string destinationDir, List<(string Source, string Destination, bool IsDirectory)> moved)
    {
        bool isMods = Eq(folder.Name, "Mods"), isFonts = !isMods && Eq(folder.Name, "Fonts");
        if (!isMods && !isFonts) return false;
        string keepName = isMods ? "Localisation.ini" : "Custom", keepPath = Path.Combine(folder.FullName, keepName);
        bool hasKept = isMods
            ? File.Exists(keepPath) && !IsReparsePointEntry(keepPath)
            : Directory.Exists(keepPath) && !IsReparsePointEntry(keepPath) && Directory.EnumerateFileSystemEntries(keepPath).Any();
        if (!hasKept) return false;

        foreach (var child in folder.GetFileSystemInfos())
            if (!IsLink(child) && !((isMods ? child is FileInfo : child is DirectoryInfo) && Eq(child.Name, keepName)))
                MoveEntryTracked(child.FullName, Path.Combine(destinationDir, child.Name), child is DirectoryInfo, moved);
        return true;
    }

    private static void MigrateLegacyUserConfigsIfNeeded(string rootPath, string? localAppDataOverride)
    {
        const long maxBytes = 1024 * 1024;
        string launchDir = Path.Combine(rootPath, "war3launch");
        if (!Directory.Exists(launchDir) || ContainsReparsePointInSubtree(launchDir)) return;
        try
        {
            string cache = GetEmbeddedRuntimeDirectory(rootPath, localAppDataOverride);
            PathGuard.RejectLinkedAncestors(cache);
            if (!Directory.Exists(cache) || !ContainsReparsePointInSubtree(cache))
                foreach (var (cfgRel, _) in RuntimeConfigEntries)
                {
                    string rel = NormRel(cfgRel), src = Path.Combine(launchDir, rel), dst = Path.Combine(cache, rel);
                    if (HasNonEmptyRegularFile(src, maxBytes) && !HasNonEmptyRegularFile(dst)) CopyFileSafely(src, dst, true);
                }
        }
        catch { }
        MigrateLegacyRootJsons(rootPath, launchDir, maxBytes);
    }

    private static void CleanRuntimeCacheDirectory(string runtimeCache, string runtimeBackup, bool preserveConfigs)
    {
        try
        {
            PathGuard.RejectLinkedAncestors(runtimeCache);
            if (!Directory.Exists(runtimeCache) || ContainsReparsePointInSubtree(runtimeCache)) return;

            var backedUp = new List<(string RelNorm, string BackupFile)>();
            foreach (var (cfgRel, _) in RuntimeConfigEntries)
            {
                string rel = NormRel(cfgRel), src = Path.Combine(runtimeCache, rel);
                if (!File.Exists(src) || IsReparsePointEntry(src)) continue;
                string dst = Path.Combine(runtimeBackup, rel);
                CopyFileSafely(src, dst, true);
                backedUp.Add((rel, dst));
            }
            string logsDir = Path.Combine(runtimeCache, "logs");
            if (Directory.Exists(logsDir) && !IsReparsePointEntry(logsDir))
                foreach (string logFile in Directory.EnumerateFiles(logsDir))
                    if (!IsReparsePointEntry(logFile)) CopyFileSafely(logFile, Path.Combine(runtimeBackup, "logs", Path.GetFileName(logFile)), true);

            foreach (string f in Directory.EnumerateFiles(runtimeCache, "*", SafeRecursiveEnum))
                if (!IsReparsePointEntry(f)) ClearReadOnlyIfExists(f);
            Directory.Delete(runtimeCache, true);
            if (preserveConfigs)
                foreach (var (rel, backupFile) in backedUp) CopyFileSafely(backupFile, Path.Combine(runtimeCache, rel), true);
        }
        catch { }
    }

    private static void MoveObsoleteModules(DirectoryInfo folder, string destination, List<(string Source, string Destination, bool IsDirectory)> moved)
    {
        if (!Eq(folder.Name, "Mods") && !Eq(folder.Name, "Extensions")) return;
        foreach (var file in folder.EnumerateFiles())
            if (IsObsoletePluginFile(file.Name) && !IsLink(file))
                MoveEntryTracked(file.FullName, Path.Combine(destination, file.Name), false, moved);
    }

    private static bool IsMap(string name) => Path.GetExtension(name) is var ext && (Eq(ext, ".w3x") || Eq(ext, ".w3m") || Eq(ext, ".w3n"));

    private static bool ContainsUserData(DirectoryInfo directory) =>
        directory.EnumerateFileSystemInfos().Any(e =>
            IsLink(e) || (e is FileInfo && IsMap(e.Name)) || (e is DirectoryInfo child && ContainsUserData(child)));
}
