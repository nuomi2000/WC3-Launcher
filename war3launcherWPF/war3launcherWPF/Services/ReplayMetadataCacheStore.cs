using System.IO;

namespace war3launcherWPF.Services;

public sealed class CachedReplayMetadata
{
    public long FileSizeBytes { get; set; }
    public long LastWriteTimeUtcTicks { get; set; }
    public int HeaderOffset { get; set; }
    public string VersionText { get; set; } = "未知";
    public uint PatchNumber { get; set; }
    public ushort BuildNumber { get; set; }
    public uint DurationMs { get; set; }
    public string RoomName { get; set; } = string.Empty;
    public string MapPath { get; set; } = string.Empty;
    public string MapName { get; set; } = string.Empty;
    public string CreatorName { get; set; } = string.Empty;
    public int? InferredWinningTeam { get; set; }
    public string OutcomeSummary { get; set; } = "完賽";
    public List<ReplayPlayerInfo> Players { get; set; } = new();
    public List<ReplayChatEntry> ChatLog { get; set; } = new();
}

internal sealed class ReplayMetadataCacheDocument
{
    public const int CurrentSchemaVersion = 2;
    public int Version { get; set; } = CurrentSchemaVersion;
    public Dictionary<string, CachedReplayMetadata> Entries { get; set; } = new();
}

public static class ReplayMetadataCacheStore
{
    private static readonly AtomicJsonStore.BoundedJsonCache<CachedReplayMetadata, ReplayMetadataCacheDocument> Cache = new(
        ["WC3", "Cache", "ReplayMetadataCache.v1.json"],
        maxEntries: 1500,
        doc => doc.Version == ReplayMetadataCacheDocument.CurrentSchemaVersion ? doc.Entries : null,
        entries => new ReplayMetadataCacheDocument { Version = ReplayMetadataCacheDocument.CurrentSchemaVersion, Entries = entries },
        e => e.LastWriteTimeUtcTicks);

    internal static string? OverrideCachePath { get => Cache.OverridePath; set => Cache.OverridePath = value; }
    public static string GetCachePath() => Cache.GetPath();
    public static string NormalizeKey(string filePath) => AtomicJsonStore.NormalizePathKey(filePath);

    public static bool TryGet(FileInfo fi, out ReplaySummaryInfo? summary)
    {
        summary = null;
        if (fi == null || !fi.Exists) return false;
        long size = fi.Length, ticks = fi.LastWriteTimeUtc.Ticks;
        return Cache.TryRead(NormalizeKey(fi.FullName), c =>
        {
            if (c.FileSizeBytes != size || c.LastWriteTimeUtcTicks != ticks) return (false, null);
            bool isNwg = fi.Extension.Equals(".nwg", StringComparison.OrdinalIgnoreCase) || c.HeaderOffset > 0;
            return (true, new ReplaySummaryInfo
            {
                FilePath = fi.FullName, FileName = fi.Name, IsNwg = isNwg, FormatTag = isNwg ? "NWG" : "W3G",
                IsArchived = fi.FullName.Contains(@"\WHReplay\", StringComparison.OrdinalIgnoreCase) ||
                             fi.FullName.Contains("/WHReplay/", StringComparison.OrdinalIgnoreCase),
                FileSizeBytes = size, LastWriteTime = fi.LastWriteTime, HeaderOffset = c.HeaderOffset,
                VersionText = c.VersionText, PatchNumber = c.PatchNumber, BuildNumber = c.BuildNumber,
                DurationMs = c.DurationMs, RoomName = c.RoomName, MapPath = c.MapPath, MapName = c.MapName,
                CreatorName = c.CreatorName, InferredWinningTeam = c.InferredWinningTeam,
                OutcomeSummary = string.IsNullOrEmpty(c.OutcomeSummary) ? "完賽" : c.OutcomeSummary,
                Players = c.Players.Select(p => p.Clone()).ToList(),
                ChatLog = c.ChatLog.Select(x => x.Clone()).ToList()
            });
        }, out summary);
    }

    public static void Put(FileInfo fi, ReplaySummaryInfo parsed)
    {
        if (fi == null || parsed == null) return;
        Cache.Put(NormalizeKey(fi.FullName), new CachedReplayMetadata
        {
            FileSizeBytes = fi.Length, LastWriteTimeUtcTicks = fi.LastWriteTimeUtc.Ticks,
            HeaderOffset = parsed.HeaderOffset, VersionText = parsed.VersionText, PatchNumber = parsed.PatchNumber,
            BuildNumber = parsed.BuildNumber, DurationMs = parsed.DurationMs, RoomName = parsed.RoomName,
            MapPath = parsed.MapPath, MapName = parsed.MapName, CreatorName = parsed.CreatorName,
            InferredWinningTeam = parsed.InferredWinningTeam, OutcomeSummary = parsed.OutcomeSummary,
            Players = parsed.Players.Select(p => p.Clone()).ToList(),
            ChatLog = parsed.ChatLog.Select(x => x.Clone()).ToList()
        });
    }

    public static void FlushIfDirty() => Cache.FlushIfDirty();
}
