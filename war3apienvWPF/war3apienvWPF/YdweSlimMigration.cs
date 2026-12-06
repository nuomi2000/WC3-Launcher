using static war3apienvWPF.ManifestFileMigrator;

namespace war3apienvWPF;

public static class YdweSlimMigration
{
    public static IReadOnlyList<string> Entries { get; } = LoadEmbeddedManifestLines(
        typeof(YdweSlimMigration).Assembly, "war3apienvWPF.ydwe-slim.txt", "缺少 YDWE 精簡清單。");

    public static string[] Parse(string text) => ParseManifestLines(text);
    public static YdweSlimResult Backup(string gameDirectory) => Backup(gameDirectory, Entries);

    public static YdweSlimResult Backup(string gameDirectory, IEnumerable<string> entries)
    {
        var failures = new List<string>();
        string? backup = null;
        try
        {
            string root = Path.GetFullPath(gameDirectory);
            PathGuard.RejectLinkedAncestors(root);
            string launch = Path.Combine(root, "war3launch"), backups = Path.Combine(root, "Backups");
            if (!Directory.Exists(launch) || File.Exists(Path.Combine(launch, "YDWE.exe"))) return new(null, []);
            if (IsReparsePointEntry(launch)) return new(null, ["war3launch 是連結目錄，已略過精簡。"]);
            if (Directory.Exists(backups) && IsReparsePointEntry(backups)) return new(null, ["Backups 是連結目錄，已略過精簡。"]);

            string launchPrefix = launch.TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar;
            foreach (string entry in entries)
            {
                bool isDir = entry.EndsWith('/');
                string rel = NormRel(entry.TrimEnd('/')), source = Path.GetFullPath(Path.Combine(launch, rel));
                if (!source.StartsWith(launchPrefix, StringComparison.OrdinalIgnoreCase))
                    return new(backup, [.. failures, "精簡清單包含無效路徑，已停止：" + entry]);
                if (isDir ? !Directory.Exists(source) : !File.Exists(source)) continue;
                if (HasReparsePointWithin(source, launch) || (isDir && ContainsReparsePointInSubtree(source)))
                    { failures.Add(entry + "（連結，未搬移）"); continue; }

                try
                {
                    backup ??= Path.Combine(backups, $"YDWE-Slim-{DateTime.Now:yyyyMMdd-HHmmss}-{Guid.NewGuid():N}"[..34]);
                    string target = Path.Combine(backup, "war3launch", rel);
                    Directory.CreateDirectory(Path.GetDirectoryName(target)!);
                    if (isDir) Directory.Move(source, target); else File.Move(source, target);
                }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { failures.Add($"{entry}（{ex.Message}）"); }
            }
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException or NotSupportedException or InvalidOperationException)
        {
            failures.Add("精簡中止：" + ex.Message);
        }
        return new(backup != null && Directory.Exists(backup) ? backup : null, failures);
    }
}

public sealed record YdweSlimResult(string? BackupPath, IReadOnlyList<string> Failures);
