using System.IO;
using System.IO.Compression;
using System.Text;

namespace war3launcherWPF.Services;

internal static class SafeArchiveIo
{
    internal static readonly EnumerationOptions SafeEnumRecursive = new() { RecurseSubdirectories = true, AttributesToSkip = FileAttributes.ReparsePoint, IgnoreInaccessible = true };
    internal static readonly EnumerationOptions SafeEnumFlat = new() { RecurseSubdirectories = false, AttributesToSkip = FileAttributes.ReparsePoint, IgnoreInaccessible = true };

    internal static bool IsRegularExistingFile(string path) =>
        File.Exists(path) && (File.GetAttributes(path) & FileAttributes.ReparsePoint) == 0;

    internal static void ClearReadOnly(string path)
    {
        var attrs = File.GetAttributes(path);
        if ((attrs & FileAttributes.ReadOnly) != 0) File.SetAttributes(path, attrs & ~FileAttributes.ReadOnly);
    }

    internal static void SafeDelete(string? path)
    {
        if (!string.IsNullOrEmpty(path)) try { if (File.Exists(path)) File.Delete(path); } catch { }
    }

    internal static void EnsureSafeDirectory(string? dir)
    {
        if (string.IsNullOrEmpty(dir)) return;
        MapArchiveEditor.RejectExportLinks(dir, allowCloudAncestors: true);
        Directory.CreateDirectory(dir);
        MapArchiveEditor.RejectExportLinks(dir, allowCloudAncestors: true);
    }

    internal static void EnsureSafeParentDirectory(string filePath) => EnsureSafeDirectory(Path.GetDirectoryName(filePath));

    internal static void AtomicWrite(string targetPath, Action<string> writeTemp, Action<string>? beforeMove = null)
    {
        MapArchiveEditor.RejectExportLinks(targetPath, allowCloudAncestors: true);
        EnsureSafeParentDirectory(targetPath);
        string tempPath = targetPath + "." + Guid.NewGuid().ToString("N") + ".tmp";
        MapArchiveEditor.RejectExportLinks(tempPath, allowCloudAncestors: true);
        try
        {
            writeTemp(tempPath);
            beforeMove?.Invoke(targetPath);
            MapArchiveEditor.RejectExportLinks(targetPath, allowCloudAncestors: true);
            File.Move(tempPath, targetPath, overwrite: true);
        }
        finally { SafeDelete(tempPath); }
    }

    internal static void AtomicWriteBytes(string targetPath, byte[] bytes, Action<string>? beforeMove = null) =>
        AtomicWrite(targetPath, tmp => File.WriteAllBytes(tmp, bytes), beforeMove);

    internal static void AtomicWriteUtf8(string targetPath, string content, Action<string>? beforeMove = null) =>
        AtomicWrite(targetPath, tmp => File.WriteAllText(tmp, content, new UTF8Encoding(false)), beforeMove);

    internal static void AddFileToZip(ZipArchive zip, string sourceFile, string entryName)
    {
        var entry = zip.CreateEntry(entryName, CompressionLevel.Optimal);
        entry.LastWriteTime = new DateTimeOffset(File.GetLastWriteTime(sourceFile));
        using var src = new FileStream(sourceFile, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
        using var dst = entry.Open();
        src.CopyTo(dst);
    }

    internal static int AddDirectoryToZip(ZipArchive zip, string rootDir, string entryPrefix, long maxSingleFileBytes = long.MaxValue)
    {
        if (!Directory.Exists(rootDir)) return 0;
        MapArchiveEditor.RejectExportLinks(rootDir, allowCloudAncestors: true);
        int count = 0;
        foreach (var fi in new DirectoryInfo(rootDir).EnumerateFiles("*", SafeEnumRecursive))
        {
            if (fi.Length > maxSingleFileBytes) continue;
            string rel = Path.GetRelativePath(rootDir, fi.FullName).Replace('\\', '/');
            if (rel.StartsWith("..", StringComparison.Ordinal)) continue;
            AddFileToZip(zip, fi.FullName, entryPrefix + rel);
            count++;
        }
        return count;
    }

    internal static void CopyStreamBounded(
        Stream src, Stream dst, long maxEntryBytes, ref long totalBytes, long maxTotalBytes, string entryLimitMsg, string totalLimitMsg)
    {
        byte[] buf = new byte[16384];
        long entryBytes = 0;
        int n;
        while ((n = src.Read(buf, 0, buf.Length)) > 0)
        {
            if ((entryBytes += n) > maxEntryBytes) throw new InvalidDataException(entryLimitMsg);
            if (n > maxTotalBytes - totalBytes) throw new InvalidDataException(totalLimitMsg);
            totalBytes += n;
            dst.Write(buf, 0, n);
        }
    }

    internal static byte[] ReadEntryBytesBounded(
        ZipArchiveEntry entry, long maxEntryBytes, ref long totalBytes, long maxTotalBytes, string entryLimitMsg, string totalLimitMsg)
    {
        if (entry.Length > maxEntryBytes) throw new InvalidDataException(entryLimitMsg);
        using var src = entry.Open();
        using var ms = new MemoryStream();
        CopyStreamBounded(src, ms, maxEntryBytes, ref totalBytes, maxTotalBytes, entryLimitMsg, totalLimitMsg);
        return ms.ToArray();
    }

    internal static void ExtractEntryAtomically(
        ZipArchiveEntry entry, string destPath, ref long totalBytes, long maxTotalBytes, string totalLimitMsg, Action<string>? beforeMove = null)
    {
        long total = totalBytes;
        AtomicWrite(destPath, tmp =>
        {
            using var src = entry.Open();
            using var dst = new FileStream(tmp, FileMode.CreateNew, FileAccess.Write, FileShare.None);
            CopyStreamBounded(src, dst, maxTotalBytes, ref total, maxTotalBytes, totalLimitMsg, totalLimitMsg);
        }, beforeMove);
        totalBytes = total;
    }

    internal static string ResolveSubPathUnderRoot(string rootDir, string relForwardPath, string rawEntryName, string errorPrefix)
    {
        string normalizedRoot = Path.GetFullPath(rootDir).TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar;
        string destPath = Path.GetFullPath(Path.Combine(rootDir, relForwardPath.Replace('/', Path.DirectorySeparatorChar)));
        if (!destPath.StartsWith(normalizedRoot, StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException($"{errorPrefix}{rawEntryName}");
        return destPath;
    }

    internal static ZipArchive OpenZipBounded(string zipPath, long maxBytes, int maxEntries, string sizeMsg, string countMsg, FileShare share = FileShare.Read)
    {
        var fs = new FileStream(zipPath, FileMode.Open, FileAccess.Read, share);
        try
        {
            if (fs.Length > maxBytes) throw new InvalidDataException(sizeMsg);
            var zip = new ZipArchive(fs, ZipArchiveMode.Read, leaveOpen: false);
            if (zip.Entries.Count > maxEntries) { zip.Dispose(); throw new InvalidDataException(countMsg); }
            return zip;
        }
        catch { fs.Dispose(); throw; }
    }

    internal static string? NormalizeZipEntryPath(ZipArchiveEntry entry, string errorPrefix)
    {
        if (string.IsNullOrEmpty(entry.Name) || entry.FullName.EndsWith('/') || entry.FullName.EndsWith('\\')) return null;
        string norm = entry.FullName.Replace('\\', '/').TrimStart('/');
        if (norm.Length == 0 || norm.EndsWith('/')) return null;
        if (norm.Contains("..", StringComparison.Ordinal) || norm.Contains(':', StringComparison.Ordinal) || Path.IsPathRooted(norm))
            throw new InvalidDataException($"{errorPrefix}{entry.FullName}");
        return norm;
    }

    internal static int PruneMatchingFiles(string dir, string pattern, int maxRetained, string? protectFilePath = null)
    {
        if (!Directory.Exists(dir)) return 0;
        int removed = 0;
        try
        {
            MapArchiveEditor.RejectExportLinks(dir, allowCloudAncestors: true);
            string? protectedFull = string.IsNullOrWhiteSpace(protectFilePath) ? null : Path.GetFullPath(protectFilePath);
            var files = new DirectoryInfo(dir).EnumerateFiles(pattern, SafeEnumFlat).ToList();
            bool hasProtected = protectedFull != null && files.Any(f => f.FullName.Equals(protectedFull, StringComparison.OrdinalIgnoreCase));
            int keepOthers = Math.Max(0, Math.Max(1, maxRetained) - (hasProtected ? 1 : 0));
            foreach (var old in files
                .Where(f => protectedFull == null || !f.FullName.Equals(protectedFull, StringComparison.OrdinalIgnoreCase))
                .OrderByDescending(f => f.LastWriteTimeUtc).ThenByDescending(f => f.Name, StringComparer.OrdinalIgnoreCase)
                .Skip(keepOthers))
                try { old.Delete(); removed++; } catch { }
        }
        catch { }
        return removed;
    }

    internal sealed class FileRollbackScope : IDisposable
    {
        private readonly List<(string DestPath, string? BackupPath)> _actions = new();
        private readonly List<string> _tempFiles = new();
        private readonly HashSet<string> _recorded = new(StringComparer.OrdinalIgnoreCase);

        internal void RecordBeforeMutate(string targetPath)
        {
            if (!_recorded.Add(targetPath)) return;
            string? backup = null;
            if (File.Exists(targetPath))
            {
                backup = targetPath + ".rb-" + Guid.NewGuid().ToString("N")[..8] + ".tmp";
                MapArchiveEditor.RejectExportLinks(backup, allowCloudAncestors: true);
                File.Copy(targetPath, backup, overwrite: true);
                _tempFiles.Add(backup);
            }
            _actions.Add((targetPath, backup));
        }

        internal void Rollback()
        {
            for (int i = _actions.Count - 1; i >= 0; i--)
            {
                var (dest, bak) = _actions[i];
                try
                {
                    if (bak != null && File.Exists(bak))
                    {
                        MapArchiveEditor.RejectExportLinks(dest, allowCloudAncestors: true);
                        File.Move(bak, dest, overwrite: true);
                    }
                    else if (bak == null && File.Exists(dest)) File.Delete(dest);
                }
                catch { }
            }
        }

        public void Dispose() { foreach (string rb in _tempFiles) SafeDelete(rb); }
    }
}
