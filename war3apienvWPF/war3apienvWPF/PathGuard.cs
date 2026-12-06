namespace war3apienvWPF;

/// <summary>Single implementation of the path containment rules used by install, copy and cleanup.</summary>
public static class PathGuard
{
    public static string Full(string path) => Path.TrimEndingDirectorySeparator(Path.GetFullPath(path));

    public static bool IsWithin(string path, string parent)
    {
        path = Full(path);
        parent = Full(parent);
        return path.Equals(parent, StringComparison.OrdinalIgnoreCase) ||
            path.StartsWith(Path.EndsInDirectorySeparator(parent) ? parent : parent + Path.DirectorySeparatorChar,
                StringComparison.OrdinalIgnoreCase);
    }

    public static bool Overlaps(string first, string second) => IsWithin(first, second) || IsWithin(second, first);

    public static void RejectLinkedAncestors(string path) =>
        ManifestFileMigrator.RejectLinksInAncestors(path,
            _ => new InvalidOperationException("遊戲目錄及其父目錄不可為目錄連結；請選擇實際遊戲目錄。"));

    public static void RejectLinkedAncestorsAllowCloud(string path) =>
        ManifestFileMigrator.RejectLinksInAncestors(path,
            _ => new InvalidOperationException("安裝包來源目錄及其父目錄不可為目錄連結。"),
            allowCloudAncestors: true);

    public static void EnsureGameNotRunning(string gameDirectory)
    {
        RejectLinkedAncestors(gameDirectory);
        GameProcessGuard.EnsureStopped(gameDirectory);
    }
}
