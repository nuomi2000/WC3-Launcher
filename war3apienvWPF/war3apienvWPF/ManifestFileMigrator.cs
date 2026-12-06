global using System.IO;
using System.ComponentModel;
using System.Diagnostics;
using System.Reflection;
using System.Security.Cryptography;
using System.Text.Json;

namespace war3apienvWPF;

internal static class ManifestFileMigrator
{
    private static readonly JsonSerializerOptions IndentedJson = new() { WriteIndented = true };

    internal static readonly EnumerationOptions SafeRecursiveEnum = new()
        { IgnoreInaccessible = true, RecurseSubdirectories = true, AttributesToSkip = FileAttributes.ReparsePoint };

    internal static readonly string[] WarcraftCoreFileNames =
    [
        "blizzard.ax", "Frozen Throne.exe", "Game.dll", "ijl15.dll", "Mss32.dll", "msvcp120.dll", "msvcr120.dll",
        "Storm.dll", "War3.exe", "war3.mpq", "War3Patch.mpq", "War3x.mpq", "War3xLocal.mpq", "Warcraft III.exe",
        "World Editor.exe", "WorldEdit.exe", "HumanEd.mpq", "HumanOp.mpq", "IntroX.mpq", "NightElfEd.mpq",
        "OrcEd.mpq", "OutroX.mpq", "TutorialIn.mpq", "TutorialOp.mpq", "UndeadEd.mpq",
        "Mp3dec.asi", "Mssdolby.m3d", "Msseax2.m3d", "Mssfast.m3d", "Reverb3.flt"
    ];

    internal static readonly string[] CoreFontAliases =
        ["dffn_b31.ttf", "DFHeiMd.ttf", "dfst-m3u.ttf", "FRIZQT__.ttf", "NIM_____.ttf", "tt5500m_.ttf"];

    internal static readonly (string RelPath, bool IsEverConfig)[] RuntimeConfigEntries =
        [("bin/EverConfig.cfg", true), ("plugin/warcraft3/config.cfg", false)];

    internal static readonly (string RootFile, string[] LegacyCandidates)[] LegacyRootJsonEntries =
    [
        ("War3FixFont.json", [Path.Combine("War3FixFont", "War3FixFont.json"), "War3FixFont.json"]),
        ("soda_chat_state.json", ["soda_chat_state.json", Path.Combine("War3Chat", "soda_chat_state.json")])
    ];

    internal static bool Eq(string? a, string? b) => string.Equals(a, b, StringComparison.OrdinalIgnoreCase);
    internal static HashSet<string> CiSet(IEnumerable<string> items) => new(items, StringComparer.OrdinalIgnoreCase);
    internal static string NormRel(string rel) => rel.Replace('/', Path.DirectorySeparatorChar);

    internal static void ClearReadOnlyIfExists(string path)
    {
        if (Path.Exists(path) && (File.GetAttributes(path) & FileAttributes.ReadOnly) != 0)
            File.SetAttributes(path, File.GetAttributes(path) & ~FileAttributes.ReadOnly);
    }

    internal static void CopyFileSafely(string source, string destination, bool overwrite) =>
        TransferFileSafely(source, destination, false, overwrite);

    internal static void MoveFileSafely(string source, string destination, bool overwrite = true) =>
        TransferFileSafely(source, destination, true, overwrite);

    private static void TransferFileSafely(string source, string destination, bool move, bool overwrite)
    {
        ClearReadOnlyIfExists(source);
        if (overwrite || File.Exists(destination)) ClearReadOnlyIfExists(destination);
        Directory.CreateDirectory(Path.GetDirectoryName(destination)!);
        if (move) File.Move(source, destination, overwrite); else File.Copy(source, destination, overwrite);
    }

    internal static bool IsReparsePointEntry(string path)
    {
        try { return (File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0; }
        catch (Exception ex) when (ex is FileNotFoundException or DirectoryNotFoundException) { return false; }
    }

    internal static bool IsNonCloudLink(string path) => IsReparsePointEntry(path) && !ShortcutCreator.IsCloudSyncReparsePoint(path);

    internal static void RejectLinksInAncestors(
        string path, Func<string, Exception> errorFactory, bool allowCloudAncestors = false, string? stopWithinRoot = null)
    {
        for (string? cur = PathGuard.Full(path); !string.IsNullOrEmpty(cur); cur = Path.GetDirectoryName(cur))
        {
            if (stopWithinRoot != null && !PathGuard.IsWithin(cur, stopWithinRoot)) break;
            if (IsReparsePointEntry(cur) && !(allowCloudAncestors && ShortcutCreator.IsCloudSyncReparsePoint(cur)))
                throw errorFactory(cur);
        }
    }

    internal static bool HasNonEmptyRegularFile(string path, long maxBytes = long.MaxValue)
    {
        try { var i = new FileInfo(path); return i.Exists && (i.Attributes & FileAttributes.ReparsePoint) == 0 && i.Length > 0 && i.Length <= maxBytes; }
        catch { return false; }
    }

    internal static bool HasReparsePointWithin(string fullPath, string boundaryRoot)
    {
        if (IsReparsePointEntry(fullPath)) return true;
        for (string? cur = Path.GetDirectoryName(fullPath); !string.IsNullOrEmpty(cur); cur = Path.GetDirectoryName(cur))
        {
            if (Directory.Exists(cur) && IsReparsePointEntry(cur)) return true;
            if (Eq(cur, boundaryRoot)) break;
        }
        return false;
    }

    internal static bool ContainsReparsePointInSubtree(string dir) =>
        new DirectoryInfo(dir) is var d && ((d.Attributes & FileAttributes.ReparsePoint) != 0 ||
        d.EnumerateFileSystemInfos().Any(e =>
            (e.Attributes & FileAttributes.ReparsePoint) != 0 || (e is DirectoryInfo s && ContainsReparsePointInSubtree(s.FullName))));

    internal static void MigrateLegacyRootJsons(string root, string launch, long maxBytes, HashSet<string>? unmigratedOut = null)
    {
        foreach (var (rootFile, candidates) in LegacyRootJsonEntries)
        {
            string target = Path.Combine(root, rootFile);
            bool targetSafe = !HasReparsePointWithin(target, root);
            var sources = candidates.Select(r => Path.GetFullPath(Path.Combine(launch, r)))
                .Where(src => File.Exists(src) && !HasReparsePointWithin(src, launch)).ToArray();

            if (targetSafe && !HasNonEmptyRegularFile(target))
                foreach (string src in sources)
                    try { if (HasNonEmptyRegularFile(src, maxBytes)) { CopyFileSafely(src, target, true); if (HasNonEmptyRegularFile(target)) break; } }
                    catch { }

            if (unmigratedOut == null) continue;
            bool targetReady = targetSafe && HasNonEmptyRegularFile(target);
            foreach (string src in sources)
            {
                long len = -1;
                try { len = new FileInfo(src).Length; } catch { }
                if (len != 0 && (!targetReady || len > maxBytes)) unmigratedOut.Add(src);
            }
        }
    }

    internal static void MoveEntryTracked(
        string source, string destination, bool isDirectory,
        IList<(string Source, string Destination, bool IsDirectory)> moved, bool overwrite = false)
    {
        if (isDirectory) { Directory.CreateDirectory(Path.GetDirectoryName(destination)!); Directory.Move(source, destination); }
        else MoveFileSafely(source, destination, overwrite);
        moved.Add((source, destination, isDirectory));
    }

    internal static void MoveBatchWithRollback(
        Action<List<(string Source, string Destination, bool IsDirectory)>> moveAction,
        string? emptyBackupDirToClean = null,
        IList<(string Source, string Destination, bool IsDirectory)>? externalLog = null,
        bool overwrite = false)
    {
        var moved = new List<(string Source, string Destination, bool IsDirectory)>();
        try { moveAction(moved); }
        catch
        {
            for (int i = moved.Count - 1; i >= 0; i--)
                try
                {
                    var (src, dst, isDir) = moved[i];
                    if (isDir ? !Directory.Exists(dst) : !File.Exists(dst)) continue;
                    if (Path.GetDirectoryName(src) is { Length: > 0 } srcDir) Directory.CreateDirectory(srcDir);
                    if (isDir) Directory.Move(dst, src); else File.Move(dst, src, overwrite);
                }
                catch { }
            if (!string.IsNullOrEmpty(emptyBackupDirToClean)) try { DeleteIfEmpty(emptyBackupDirToClean); } catch { }
            throw;
        }
        if (externalLog != null) foreach (var item in moved) externalLog.Add(item);
    }

    private static bool DeleteIfEmpty(string dir)
    {
        if (!Directory.Exists(dir) || Directory.EnumerateFileSystemEntries(dir).Any()) return false;
        ClearReadOnlyIfExists(dir);
        Directory.Delete(dir);
        return true;
    }

    internal static void CleanupEmptyAncestors(
        string startFilePath, string stopRoot, IReadOnlySet<string>? preservedTopDirs = null, bool ignoreErrors = false)
    {
        try
        {
            for (string? dir = Path.GetDirectoryName(startFilePath);
                 dir != null && !Eq(dir, stopRoot) && PathGuard.IsWithin(dir, stopRoot);
                 dir = Path.GetDirectoryName(dir))
            {
                if (preservedTopDirs != null && Eq(Path.GetDirectoryName(dir), stopRoot) && preservedTopDirs.Contains(Path.GetFileName(dir))) break;
                if (Directory.Exists(dir) && (IsReparsePointEntry(dir) || !DeleteIfEmpty(dir))) break;
            }
        }
        catch when (ignoreErrors) { }
    }

    internal static void CleanupEmptyDirectoryTree(string targetDir)
    {
        try
        {
            foreach (var dir in new DirectoryInfo(targetDir).EnumerateDirectories("*", SafeRecursiveEnum).OrderByDescending(d => d.FullName.Length))
                if ((dir.Attributes & FileAttributes.ReparsePoint) == 0 && !HasReparsePointWithin(dir.FullName, targetDir))
                    DeleteIfEmpty(dir.FullName);
            DeleteIfEmpty(targetDir);
        }
        catch { }
    }

    internal static string AllocateBackupDirectory(string root, string preferredName)
    {
        string backupsRoot = Path.Combine(root, "Backups"), preferred = Path.Combine(backupsRoot, preferredName);
        return !Path.Exists(preferred) && !IsReparsePointEntry(preferred)
            ? preferred
            : Path.Combine(backupsRoot, $"{preferredName}-{Guid.NewGuid():N}"[..(preferredName.Length + 9)]);
    }

    internal static string AllocateUniqueBackupDirectory(string root, string prefix) =>
        Path.Combine(root, "Backups", $"{prefix}-{Guid.NewGuid():N}");

    internal static string ComputeSha256(string path) { using var s = File.OpenRead(path); return ComputeSha256(s); }
    internal static string ComputeSha256(Stream stream) { stream.Position = 0; return Convert.ToHexString(SHA256.HashData(stream)); }
    internal static void WriteIndentedJson(string path, object payload) => File.WriteAllText(path, JsonSerializer.Serialize(payload, IndentedJson));
    internal static string[] ParseManifestLines(string text) =>
        text.Split('\n').Select(l => l.Trim()).Where(l => l.Length > 0 && !l.StartsWith('#')).ToArray();

    internal static string[] LoadEmbeddedManifestLines(Assembly assembly, string resourceName, string missingMessage)
    {
        using var stream = assembly.GetManifestResourceStream(resourceName) ?? throw new InvalidOperationException(missingMessage);
        using var reader = new StreamReader(stream);
        return ParseManifestLines(reader.ReadToEnd());
    }

    internal static async Task StartProcessWithSharingRetryAsync(ProcessStartInfo psi, int maxAttempts, int delayMs, Func<bool>? shouldAbort = null)
    {
        for (int attempt = 1; ; attempt++)
        {
            if (shouldAbort?.Invoke() == true) return;
            try { using var _ = Process.Start(psi); return; }
            catch (Win32Exception ex) when (attempt < maxAttempts && ex.NativeErrorCode is 32 or 110)
            {
                if (shouldAbort != null) await Task.Delay(delayMs); else Thread.Sleep(delayMs);
            }
        }
    }
}
