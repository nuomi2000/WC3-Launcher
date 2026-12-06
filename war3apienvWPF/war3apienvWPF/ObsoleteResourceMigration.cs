using static war3apienvWPF.ManifestFileMigrator;

namespace war3apienvWPF;

public static class ObsoleteResourceMigration
{
    private static readonly HashSet<string> PreservedTopLevelDirectories = CiSet([
        "Mods", "Extensions", "Maps", "Save", "Saves", "Replay", "Replays", "Screenshots", "Logs", "Backups"
    ]);

    public static IReadOnlyList<string> Entries { get; } = LoadEntries();

    private static IReadOnlyList<string> LoadEntries()
    {
        string[] entries = LoadEmbeddedManifestLines(
            typeof(ObsoleteResourceMigration).Assembly, "war3apienvWPF.obsolete-resources.txt", "缺少舊版檔案清理清單。");
        if (entries.Any(e => Path.IsPathRooted(e) || e.Contains('\\') || e.Contains(':') || e.Split('/').Any(p => p is "" or "." or "..")))
            throw new InvalidOperationException("舊版檔案清理清單包含無效路徑。");
        return Array.AsReadOnly(entries);
    }

    public static string? Backup(string gameDirectory)
    {
        string root = ValidateRoot(gameDirectory);
        if (!Sources(root).Any()) return null;
        string backup = AllocateUniqueBackupDirectory(root, "ObsoleteResources");
        MoveToBackup(root, backup);
        return backup;
    }

    public static void MoveToBackup(string gameDirectory, string backupDirectory, IList<(string Source, string Destination, bool IsDirectory)>? movedLog = null)
    {
        string root = ValidateRoot(gameDirectory), backup = PathGuard.Full(backupDirectory), parent = Path.Combine(root, "Backups");
        if (!PathGuard.IsWithin(backup, parent) || Eq(backup, parent)) throw new IOException("舊檔備份必須位於遊戲 Backups 子目錄。");
        EnsureNoLinks(backup, root);

        var sources = Sources(root).ToArray();
        MoveBatchWithRollback(moved =>
        {
            foreach (var (source, relative) in sources)
            {
                string target = Path.GetFullPath(Path.Combine(backup, relative));
                if (!PathGuard.IsWithin(target, backup)) throw new IOException("舊檔備份路徑無效。");
                EnsureNoLinks(target, root);
                MoveEntryTracked(source, target, false, moved);
                CleanupEmptyAncestors(source, root, PreservedTopLevelDirectories);
            }
        }, emptyBackupDirToClean: movedLog == null ? backup : null, externalLog: movedLog);
    }

    private static string ValidateRoot(string gameDirectory)
    {
        string root = PathGuard.Full(gameDirectory);
        EnsureNoLinks(root, root);
        if (!File.Exists(Path.Combine(root, "War3.exe"))) throw new IOException("目錄必須包含 War3.exe。");
        return root;
    }

    private static IEnumerable<(string Source, string Relative)> Sources(string root)
    {
        foreach (string relative in Entries)
        {
            string source = Path.GetFullPath(Path.Combine(root, relative));
            if (!PathGuard.IsWithin(source, root)) throw new IOException("舊版檔案路徑無效。");
            if (!File.Exists(source)) continue;
            EnsureNoLinks(source, root);
            yield return (source, relative);
        }
    }

    private static void EnsureNoLinks(string path, string root) =>
        RejectLinksInAncestors(path, cur => new IOException("舊版檔案清理不可跟隨連結：" + cur), stopWithinRoot: root);
}
