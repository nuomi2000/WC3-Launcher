using System.Buffers;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using static war3apienvWPF.ManifestFileMigrator;

namespace war3apienvWPF;

public static class FileCopyService
{
    private const string ExtensionsHintFile = "在這裡放入你的模型包.txt";
    private static readonly HashSet<string> FontAliases = CiSet(CoreFontAliases);

    private static readonly HashSet<string> ProtectedRootThemeNames = CiSet(WarcraftCoreFileNames.Concat(CoreFontAliases).Concat([
        "SodaFat.mix", "SodaFat.mix.disabled", "WFE.mix", "魔獸啟動器.exe", "API環境安裝.exe",
        "config.json", "War3FixFont.json", "WFESettings.ini", "duplicates.json", "themes.json",
        "nimrodmt.ttf", "arialn.ttf", "arheiuhk_bd.ttf", "edosz.ttf", ".wc3font"
    ]));

    private static readonly HashSet<string> ProtectedTopDirectories = CiSet([
        "Backups", "Extensions", "Fonts", "Maps", "Movies", "Save", "Saves", "Replay", "Replays", "Screenshots",
        "Campaigns", "CustomCampaigns", "CustomKeyBindings", "Profiles", "WFEProfiles", "Logs", "Errors",
        "LauncherAssets", "Mods", "war3launch", "redist", "miles"
    ]);

    private static readonly HashSet<string> AllowedRootThemeAssetExtensions = CiSet([".blp", ".tga", ".mdx", ".mdl", ".fdf"]);
    private static readonly HashSet<string> ForbiddenThemeAssetExtensions = CiSet([
        ".exe", ".dll", ".mix", ".asi", ".m3d", ".flt", ".ax", ".mpq", ".w3x", ".w3m", ".w3n", ".w3g", ".w3z", ".lnk", ".cmd", ".bat", ".ps1"
    ]);

    public static Task CopyDirectoryAsync(string source, string destination, bool recursive = true,
        CancellationToken cancellationToken = default) => CopyDirectory(source, destination, recursive, cancellationToken, null);

    private static void ValidateNonOverlapping(ref string source, ref string destination)
    {
        (source, destination) = (PathGuard.Full(source), PathGuard.Full(destination));
        if (PathGuard.Overlaps(source, destination)) throw new IOException("來源與目標目錄不可重疊。");
    }

    private static void RejectPathLinks(string path) =>
        ShortcutCreator.RejectLinksInPath(path, $"檔案複製不可跟隨連結：{path}", allowCloudAncestors: true);

    private static bool IsSafeThemeRelativeAssetPath(string? relPath, string fullRoot, out string fullResolvedPath)
    {
        fullResolvedPath = string.Empty;
        if (string.IsNullOrWhiteSpace(relPath) || Path.IsPathRooted(relPath) || relPath.Contains(':') || relPath.Contains('\0'))
            return false;
        try { fullResolvedPath = PathGuard.Full(Path.Combine(fullRoot, NormRel(relPath))); }
        catch { return false; }
        if (!PathGuard.IsWithin(fullResolvedPath, fullRoot) || Eq(fullResolvedPath, fullRoot)) return false;

        string rel = Path.GetRelativePath(fullRoot, fullResolvedPath);
        int sep = rel.IndexOf(Path.DirectorySeparatorChar);
        return sep < 0
            ? !ProtectedRootThemeNames.Contains(rel) && (Eq(rel, "kar.mix") || AllowedRootThemeAssetExtensions.Contains(Path.GetExtension(rel)))
            : !ProtectedTopDirectories.Contains(rel[..sep]) && !ForbiddenThemeAssetExtensions.Contains(Path.GetExtension(rel));
    }

    private static IEnumerable<FileSystemInfo> EnumerateSafeSubtree(
        string rootDir, bool recursive, CancellationToken token = default, Action<string>? onEnterDirectory = null)
    {
        PathGuard.RejectLinkedAncestorsAllowCloud(rootDir);
        RejectLink(rootDir, true);
        var pending = new Stack<string>([rootDir]);
        while (pending.TryPop(out string? current))
        {
            token.ThrowIfCancellationRequested();
            RejectLink(current, true);
            onEnterDirectory?.Invoke(current);
            foreach (var entry in new DirectoryInfo(current).EnumerateFileSystemInfos())
            {
                token.ThrowIfCancellationRequested();
                if ((entry.Attributes & FileAttributes.ReparsePoint) != 0 && !ShortcutCreator.IsCloudSyncReparsePoint(entry.FullName))
                    throw new IOException($"安裝資源不可包含檔案或目錄連結：{entry.FullName}");
                if (entry is DirectoryInfo && recursive) pending.Push(entry.FullName);
                yield return entry;
            }
        }
    }

    private static IEnumerable<DirectoryInfo> EnumerateThemeDirectories(string resourceRoot, CancellationToken token = default) =>
        PathGuard.Full(resourceRoot) is var full && Directory.Exists(full)
            ? EnumerateSafeSubtree(full, false, token).OfType<DirectoryInfo>() : [];

    private static IEnumerable<string> EnumerateSafeThemeSourceFiles(string fullTheme) =>
        EnumerateSafeSubtree(fullTheme, true).OfType<FileInfo>()
            .Select(f => (f.FullName, Rel: Path.GetRelativePath(fullTheme, f.FullName)))
            .Where(x => !Eq(x.Rel, "duplicates.json"))
            .Select(x => IsSafeThemeRelativeAssetPath(x.Rel, fullTheme, out _)
                ? x.FullName : throw new InvalidDataException($"主題目錄包含不允許覆寫的路徑：{x.Rel}"));

    private static Dictionary<string, string[]>? ReadDuplicatesMap(string fullTheme, string invalidMessage)
    {
        string dupFile = Path.Combine(fullTheme, "duplicates.json");
        if (!File.Exists(dupFile)) return null;
        RejectPathLinks(dupFile);
        try { return JsonSerializer.Deserialize<Dictionary<string, string[]>>(File.ReadAllText(dupFile, Encoding.UTF8)); }
        catch (JsonException ex) { throw new InvalidDataException(invalidMessage, ex); }
    }

    private static void ProcessThemeDuplicates(string fullSource, string targetRoot, Action<string, string>? onPair = null)
    {
        if (ReadDuplicatesMap(fullSource, "主題重複清單格式損毀。") is not { } map) return;
        foreach (var (canonicalRel, dupRels) in map)
        {
            if (!IsSafeThemeRelativeAssetPath(canonicalRel, fullSource, out string canonicalPath) || dupRels == null || !File.Exists(canonicalPath))
                throw new InvalidDataException($"主題重複清單來源無效：{canonicalRel}");
            RejectPathLinks(canonicalPath);
            foreach (string dupRel in dupRels)
            {
                if (!IsSafeThemeRelativeAssetPath(dupRel, targetRoot, out string dupTarget))
                    throw new InvalidDataException($"主題重複清單目標無效：{dupRel}");
                onPair?.Invoke(canonicalPath, dupTarget);
            }
        }
    }

    public static void ValidateResourceThemesForBackup(string resourceRoot)
    {
        foreach (var d in EnumerateThemeDirectories(resourceRoot)) ValidateThemeManifest(d.FullName);
    }

    public static void ValidateThemeManifest(string themeDirectory)
    {
        string full = PathGuard.Full(themeDirectory);
        _ = EnumerateSafeThemeSourceFiles(full).Count();
        ProcessThemeDuplicates(full, full);
    }

    public static Task BackupInstalledThemesAsync(string resourceRoot, string gameDirectory, CancellationToken cancellationToken = default) =>
        Task.Run(() =>
        {
            cancellationToken.ThrowIfCancellationRequested();
            if (!Directory.Exists(resourceRoot)) return;
            string fullGame = PathGuard.Full(gameDirectory);
            var targets = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);

            void Track(string rel) { if (IsSafeThemeRelativeAssetPath(rel, fullGame, out string dst)) targets.TryAdd(rel.Replace('\\', '/'), dst); }

            foreach (var themeDir in EnumerateThemeDirectories(resourceRoot, cancellationToken))
            {
                string fullTheme = PathGuard.Full(themeDir.FullName);
                foreach (string file in EnumerateSafeThemeSourceFiles(fullTheme)) Track(Path.GetRelativePath(fullTheme, file));
                if (ReadDuplicatesMap(fullTheme, $"主題重複清單格式無效：{Path.Combine(fullTheme, "duplicates.json")}") is { } map)
                    foreach (string dup in map.Values.Where(v => v != null).SelectMany(v => v)) Track(dup);
            }

            string? backupDir = null;
            MoveBatchWithRollback(moved =>
            {
                foreach (var (rel, target) in targets)
                {
                    cancellationToken.ThrowIfCancellationRequested();
                    if (!File.Exists(target) || HasReparsePointWithin(target, fullGame)) continue;
                    backupDir ??= AllocateUniqueBackupDirectory(fullGame, "Theme");
                    string backupTarget = Path.Combine(backupDir, NormRel(rel));
                    EnsureDestinationDirectory(Path.GetDirectoryName(backupTarget)!);
                    MoveEntryTracked(target, backupTarget, false, moved, true);
                    CleanupEmptyAncestors(target, fullGame, ignoreErrors: true);
                }
            }, overwrite: true);
        }, cancellationToken);

    public static async Task CopyThemeDirectoryAsync(string source, string destination, CancellationToken cancellationToken = default)
    {
        await Task.Run(() => ValidateThemeManifest(source), cancellationToken).ConfigureAwait(false);
        await CopyDirectory(source, destination, true, cancellationToken, CiSet(["duplicates.json"])).ConfigureAwait(false);
        await Task.Run(() =>
        {
            cancellationToken.ThrowIfCancellationRequested();
            ProcessThemeDuplicates(PathGuard.Full(source), PathGuard.Full(destination), (canonicalPath, dupTarget) =>
            {
                EnsureDestinationDirectory(Path.GetDirectoryName(dupTarget)!);
                CopyFile(canonicalPath, dupTarget, cancellationToken);
            });
        }, cancellationToken).ConfigureAwait(false);
    }

    public static Task CopyCoreFilesAsync(string source, string destination, CancellationToken cancellationToken = default) =>
        CopyDirectory(source, destination, false, cancellationToken, CiSet(["War3Patch.mpq", "War3.exe"]));

    public static Task CopyFontResourcesAsync(string source, string destination, CancellationToken cancellationToken = default) =>
        CopyDirectory(source, destination, true, cancellationToken, FontAliases);

    public static async Task CopyLaunchRuntimeAsync(string source, string destination, CancellationToken cancellationToken = default)
    {
        await Task.Run(() => JapiRuntimeInstallation.Prepare(source, destination, cancellationToken), cancellationToken);
        var preserved = CiSet(RuntimeConfigEntries.Where(e => File.Exists(Path.Combine(destination, e.RelPath))).Select(e => NormRel(e.RelPath)));
        await CopyDirectory(source, destination, true, cancellationToken, preserved);
    }

    public static async Task InstallExtensionsAsync(string source, string destination, CancellationToken cancellationToken = default)
    {
        ValidateNonOverlapping(ref source, ref destination);
        if (Directory.Exists(source)) await CopyDirectory(source, destination, true, cancellationToken, CiSet([ExtensionsHintFile]), true);
        await Task.Run(() =>
        {
            cancellationToken.ThrowIfCancellationRequested();
            EnsureDestinationDirectory(destination);
            string hint = Path.Combine(destination, ExtensionsHintFile);
            if (File.Exists(hint)) { RejectLink(hint); return; }
            using var _ = new FileStream(hint, FileMode.CreateNew, FileAccess.Write, FileShare.None);
        }, cancellationToken);
    }

    private static Task CopyDirectory(string source, string destination, bool recursive, CancellationToken cancellationToken,
        IReadOnlySet<string>? excludedRootFiles, bool preserveExistingFiles = false) => Task.Run(() =>
    {
        ValidateNonOverlapping(ref source, ref destination);
        EnsureDestinationDirectory(destination);

        var pairs = EnumerateSafeSubtree(source, recursive, cancellationToken, curDir =>
        {
            if (Eq(curDir, source)) return;
            string destSub = Path.Combine(destination, Path.GetRelativePath(source, curDir));
            if (Directory.Exists(destSub)) RejectLink(destSub);
            Directory.CreateDirectory(destSub);
        })
        .OfType<FileInfo>()
        .Select(f => (Source: f.FullName, Rel: Path.GetRelativePath(source, f.FullName)))
        .Where(x => excludedRootFiles?.Contains(x.Rel) != true)
        .Select(x => (x.Source, Destination: Path.Combine(destination, x.Rel)));

        Parallel.ForEach(pairs,
            new ParallelOptions { MaxDegreeOfParallelism = Math.Clamp(Environment.ProcessorCount, 4, 8), CancellationToken = cancellationToken },
            pair => CopyFile(pair.Source, pair.Destination, cancellationToken, preserveExistingFiles));
    }, cancellationToken);

    public static Task CopyFontFilesAsync(string source, string destination, CancellationToken cancellationToken = default) =>
        Task.Run(() =>
        {
            cancellationToken.ThrowIfCancellationRequested();
            RejectPathLinks(source);
            RejectLink(source, true);
            EnsureDestinationDirectory(destination);
            foreach (string name in FontAliases) CopyFile(source, Path.Combine(destination, name), cancellationToken, true);
        }, cancellationToken);

    public static bool FilesHaveIdenticalContent(string source, string destination)
    {
        try
        {
            var srcInfo = new FileInfo(source);
            var dstInfo = new FileInfo(destination);
            if (!srcInfo.Exists || !dstInfo.Exists || srcInfo.Length != dstInfo.Length ||
                ((srcInfo.Attributes | dstInfo.Attributes) & FileAttributes.ReparsePoint) != 0)
                return false;

            using var src = new FileStream(source, FileMode.Open, FileAccess.Read, FileShare.Read, 65536, FileOptions.SequentialScan);
            using var dst = new FileStream(destination, FileMode.Open, FileAccess.Read, FileShare.Read, 65536, FileOptions.SequentialScan);
            long len = src.Length;
            if (len != dst.Length) return false;
            if (len == 0) return true;

            int chunkSize = len <= 4096 ? 4096 : 65536;
            byte[] srcBuf = ArrayPool<byte>.Shared.Rent(chunkSize), dstBuf = ArrayPool<byte>.Shared.Rent(chunkSize);
            try
            {
                bool ChunkEquals(int count, out int read)
                {
                    read = src.ReadAtLeast(srcBuf.AsSpan(0, count), count, false);
                    int r2 = dst.ReadAtLeast(dstBuf.AsSpan(0, count), count, false);
                    return read == r2 && srcBuf.AsSpan(0, read).SequenceEqual(dstBuf.AsSpan(0, r2));
                }
                if (len > 4096 && !ChunkEquals(4096, out _)) return false;
                while (ChunkEquals(chunkSize, out int read)) if (read == 0) return true;
                return false;
            }
            finally { ArrayPool<byte>.Shared.Return(srcBuf); ArrayPool<byte>.Shared.Return(dstBuf); }
        }
        catch { return false; }
    }

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern bool DeleteFileW(string lpFileName);

    internal static void TryRemoveZoneIdentifier(string path)
    {
        try
        {
            if (string.IsNullOrWhiteSpace(path)) return;
            string adsPath = Path.GetFullPath(path) + ":Zone.Identifier";
            if (adsPath.Length >= 240 && !adsPath.StartsWith(@"\\?\", StringComparison.Ordinal))
                adsPath = adsPath.StartsWith(@"\\", StringComparison.Ordinal) ? @"\\?\UNC\" + adsPath[2..] : @"\\?\" + adsPath;
            DeleteFileW(adsPath);
        }
        catch { }
    }

    private static void FinalizeWrittenFile(string path) { ClearReadOnlyIfExists(path); TryRemoveZoneIdentifier(path); }

    private static void CopyFile(string source, string destination, CancellationToken token, bool preserveExistingFiles = false)
    {
        token.ThrowIfCancellationRequested();
        RejectLink(source, true);
        if (preserveExistingFiles)
        {
            if (File.Exists(destination)) { RejectLink(destination); return; }
            File.Copy(source, destination, false);
            FinalizeWrittenFile(destination);
            return;
        }
        if (File.Exists(destination))
        {
            RejectLink(destination);
            ClearReadOnlyIfExists(destination);
            if (FilesHaveIdenticalContent(source, destination)) { TryRemoveZoneIdentifier(destination); return; }
        }

        string tempPath = Path.Combine(Path.GetDirectoryName(destination) ?? PathGuard.Full("."),
            $".{Path.GetFileName(destination)}.{Guid.NewGuid():N}.tmp");
        try
        {
            File.Copy(source, tempPath, true);
            FinalizeWrittenFile(tempPath);
            for (int attempt = 1; ; attempt++)
            {
                token.ThrowIfCancellationRequested();
                try
                {
                    if (File.Exists(destination)) { RejectLink(destination); ClearReadOnlyIfExists(destination); }
                    File.Move(tempPath, destination, true);
                    break;
                }
                catch (IOException ex) when (attempt < 5 && ex.HResult is unchecked((int)0x80070020) or unchecked((int)0x80070021))
                    { Thread.Sleep(80 * attempt); }
            }
            TryRemoveZoneIdentifier(destination);
        }
        finally { if (File.Exists(tempPath)) try { File.Delete(tempPath); } catch { } }
    }

    private static void EnsureDestinationDirectory(string path) { RejectLinksInAncestors(path, cur => new IOException($"檔案複製不可跟隨連結：{cur}")); Directory.CreateDirectory(path); }
    private static void RejectLink(string path, bool allowCloud = false) { if (allowCloud ? IsNonCloudLink(path) : IsReparsePointEntry(path)) throw new IOException($"檔案複製不可跟隨連結：{path}"); }
}
