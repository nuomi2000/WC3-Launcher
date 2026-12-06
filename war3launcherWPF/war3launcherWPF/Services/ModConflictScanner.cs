using System.Buffers;
using System.Collections.Concurrent;
using System.IO;
using System.Text;

namespace war3launcherWPF.Services;

public sealed record ModResourceConflict(string InternalPath, string WinningArchive, IReadOnlyList<string> OverriddenArchives)
{
    public string OverriddenDisplay => string.Join("、", OverriddenArchives);
}

public sealed record ModConflictScanReport(int ScannedArchiveCount, int TotalIndexedFileCount, IReadOnlyList<ModResourceConflict> Conflicts);

public static class ModConflictScanner
{
    private readonly record struct CachedArchiveEntries(long Length, long LastWriteUtcTicks, bool IsValidMpq, string[] CanonicalPaths);
    private static readonly ConcurrentDictionary<string, CachedArchiveEntries> ArchiveListCache = new(StringComparer.OrdinalIgnoreCase);
    private const int MaxCachedArchives = 4096;

    private static readonly HashSet<string> ExcludedCoreArchives = new(StringComparer.OrdinalIgnoreCase)
        { "war3.mpq", "war3x.mpq", "war3xlocal.mpq", "war3patch.mpq", "deprecated.mpq", "sodafat.mix" };

    public static ModConflictScanReport ScanEnabledArchives(string installPath)
    {
        if (string.IsNullOrWhiteSpace(installPath) || !Directory.Exists(installPath))
            return new(0, 0, []);

        string fullRoot = Path.GetFullPath(installPath);
        MapArchiveEditor.RejectExportLinks(fullRoot, allowCloudAncestors: true);

        var candidates = new List<(string DisplayName, string FullPath, int LoadOrder)>();
        int order = 0;
        // Root archives mount first, followed by Mods, then Extensions in lexical order.
        foreach (string relSub in (string[])[".", "Mods", "Extensions"])
        {
            string dir = relSub == "." ? fullRoot : Path.Combine(fullRoot, relSub);
            if (!Directory.Exists(dir)) continue;
            try { MapArchiveEditor.RejectExportLinks(dir, allowCloudAncestors: true); }
            catch { continue; }

            var found = Directory.EnumerateFiles(dir, "*.mpq", SafeArchiveIo.SafeEnumFlat)
                .Concat(Directory.EnumerateFiles(dir, "*.mix", SafeArchiveIo.SafeEnumFlat))
                .Distinct(StringComparer.OrdinalIgnoreCase)
                .OrderBy(Path.GetFileName, StringComparer.OrdinalIgnoreCase);

            foreach (string file in found)
            {
                string fileName = Path.GetFileName(file);
                if (fileName.EndsWith(".disabled", StringComparison.OrdinalIgnoreCase) || ExcludedCoreArchives.Contains(fileName))
                    continue;
                candidates.Add((relSub == "." ? fileName : $"{relSub}\\{fileName}", file, order++));
            }
        }
        if (candidates.Count == 0) return new(0, 0, []);
        if (ArchiveListCache.Count > MaxCachedArchives) ArchiveListCache.Clear();

        var perArchive = new (bool IsValid, string[] Paths)[candidates.Count];
        if (candidates.Count >= 2)
            Parallel.For(0, candidates.Count, i => perArchive[i] = ReadArchiveCanonicalPaths(candidates[i].FullPath));
        else
            perArchive[0] = ReadArchiveCanonicalPaths(candidates[0].FullPath);

        int scannedArchives = 0, totalIndexed = 0;
        var pathOwners = new Dictionary<string, (string OriginalPath, List<(string DisplayName, int Order)> Owners)>(StringComparer.OrdinalIgnoreCase);

        for (int i = 0; i < candidates.Count; i++)
        {
            var (isValid, paths) = perArchive[i];
            if (!isValid) continue;
            scannedArchives++;
            var (displayName, _, loadOrder) = candidates[i];
            foreach (string canonical in paths)
            {
                totalIndexed++;
                if (!pathOwners.TryGetValue(canonical, out var bucket))
                    pathOwners[canonical] = bucket = (canonical, new List<(string, int)>(2));
                bucket.Owners.Add((displayName, loadOrder));
            }
        }

        var conflicts = pathOwners.Values
            .Where(b => b.Owners.Count >= 2)
            .Select(b =>
            {
                var ordered = b.Owners.OrderByDescending(x => x.Order).ToList();
                return new ModResourceConflict(b.OriginalPath, ordered[0].DisplayName, ordered.Skip(1).Select(x => x.DisplayName).ToList());
            })
            .OrderBy(c => c.InternalPath, StringComparer.OrdinalIgnoreCase)
            .ToList();
        return new(scannedArchives, totalIndexed, conflicts);
    }

    private static (bool IsValid, string[] Paths) ReadArchiveCanonicalPaths(string fullPath)
    {
        long length, mtime;
        try
        {
            var fi = new FileInfo(fullPath);
            if (!fi.Exists || fi.Length < 32) return (false, []);
            (length, mtime) = (fi.Length, fi.LastWriteTimeUtc.Ticks);
        }
        catch { return (false, []); }

        if (ArchiveListCache.TryGetValue(fullPath, out var cached) && cached.Length == length && cached.LastWriteUtcTicks == mtime)
            return (cached.IsValidMpq, cached.CanonicalPaths);

        (bool, string[]) Cache(bool valid, string[] paths)
        {
            ArchiveListCache[fullPath] = new(length, mtime, valid, paths);
            return (valid, paths);
        }

        if (!LooksLikeContainingMpq(fullPath)) return Cache(false, []);
        // Fast lock-free path: pure managed MapMpqArchive "(listfile)" scan; falls back to StormLib when absent.
        if (TryReadListfileManaged(fullPath, out string[] managedPaths)) return Cache(true, managedPaths);

        try
        {
            var entries = MapArchiveEditor.ListEntriesReadOnlyFast(fullPath);
            var seen = new HashSet<string>(entries.Count, StringComparer.OrdinalIgnoreCase);
            var list = new List<string>(entries.Count);
            foreach (var entry in entries)
            {
                if (entry.InternalName || entry.UnknownName || string.IsNullOrWhiteSpace(entry.Name)) continue;
                string canonical = entry.Name.Trim().Replace('/', '\\');
                if (seen.Add(canonical)) list.Add(canonical);
            }
            return Cache(true, list.ToArray());
        }
        catch { return Cache(false, []); }
    }

    private static bool TryReadListfileManaged(string fullPath, out string[] paths)
    {
        paths = [];
        try
        {
            using var arc = MapMpqArchive.Open(fullPath);
            using var stream = arc.OpenFile("(listfile)");
            using var reader = new StreamReader(stream, Encoding.UTF8, detectEncodingFromByteOrderMarks: true);
            var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            var list = new List<string>(256);
            while (reader.ReadLine() is string line)
            {
                if (string.IsNullOrWhiteSpace(line)) continue;
                string canonical = line.Trim().Replace('/', '\\');
                if (!IsInternalOrUnknownName(canonical) && seen.Add(canonical)) list.Add(canonical);
            }
            if (list.Count == 0) return false;
            paths = list.ToArray();
            return true;
        }
        catch { return false; }
    }

    private static bool IsInternalOrUnknownName(string name)
    {
        if (name.Equals("(listfile)", StringComparison.OrdinalIgnoreCase) ||
            name.Equals("(attributes)", StringComparison.OrdinalIgnoreCase) ||
            name.Equals("(signature)", StringComparison.OrdinalIgnoreCase))
            return true;
        if (name.Length < 13 || name[12] != '.' || !name.StartsWith("File", StringComparison.OrdinalIgnoreCase)) return false;
        for (int i = 4; i < 12; i++)
            if ((uint)(name[i] - '0') > 9) return false;
        return true;
    }

    private static bool LooksLikeContainingMpq(string filePath)
    {
        const int chunkSize = 65536;
        byte[] buf = ArrayPool<byte>.Shared.Rent(chunkSize);
        try
        {
            using var fs = new FileStream(filePath, FileMode.Open, FileAccess.Read, FileShare.ReadWrite, chunkSize, FileOptions.SequentialScan);
            long len = fs.Length;
            if (len < 32) return false;

            // Storm checks 512-byte aligned offsets for 'MPQ\x1A' (including PE stub + appended MPQ .mix packs).
            long maxOffset = Math.Min(len - 32, 4L * 1024 * 1024);
            for (long baseOffset = 0; baseOffset <= maxOffset;)
            {
                int toRead = (int)Math.Min(chunkSize, len - baseOffset);
                int read = fs.ReadAtLeast(buf.AsSpan(0, toRead), toRead, throwOnEndOfStream: false);
                if (read < 4) break;
                int limit = (int)Math.Min(read - 4, maxOffset - baseOffset);
                for (int off = 0; off <= limit; off += 512)
                    if (buf[off] == (byte)'M' && buf[off + 1] == (byte)'P' && buf[off + 2] == (byte)'Q' && buf[off + 3] == 0x1A)
                        return true;
                baseOffset += read;
                if (read < toRead) break;
            }
            return false;
        }
        catch { return false; }
        finally { ArrayPool<byte>.Shared.Return(buf); }
    }
}
