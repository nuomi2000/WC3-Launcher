namespace war3launcherWPF.Services;

public sealed class CachedMapMetadata
{
    public long FileSizeBytes { get; set; }
    public long LastWriteTimeUtcTicks { get; set; }
    public long LastAccessUtcTicks { get; set; }
    public string MapName { get; set; } = string.Empty;
    public string Author { get; set; } = string.Empty;
    public string Description { get; set; } = string.Empty;
    public string MapType { get; set; } = string.Empty;
    public string PlayerCount { get; set; } = string.Empty;
    public bool HasDzApi { get; set; }
    public bool HasYdweJapi { get; set; }
    public bool HasLua { get; set; }
    public bool HasCloudScript { get; set; }
    public bool IsProtected { get; set; }
}

internal sealed class MapMetadataCacheDocument
{
    public int Version { get; set; } = 1;
    public Dictionary<string, CachedMapMetadata> Entries { get; set; } = new();
}

public static class MapMetadataCacheStore
{
    private const int SchemaVersion = 1;
    private static readonly AtomicJsonStore.BoundedJsonCache<CachedMapMetadata, MapMetadataCacheDocument> Cache = new(
        ["WC3", "Cache", "MapMetadataCache.v1.json"],
        maxEntries: 10_000,
        doc => doc.Version == SchemaVersion ? doc.Entries : null,
        entries => new MapMetadataCacheDocument { Version = SchemaVersion, Entries = entries },
        e => e.LastAccessUtcTicks,
        AtomicJsonStore.CompactOptions);

    internal static string? OverrideCachePath { get => Cache.OverridePath; set => Cache.OverridePath = value; }
    public static string GetCachePath() => Cache.GetPath();

    public static bool TryGet(string filePath, long fileSizeBytes, long lastWriteUtcTicks, out CachedMapMetadata? entry)
    {
        entry = null;
        string key = MapUserProfileStore.NormalizeMapKey(filePath);
        if (key.Length == 0) return false;
        return Cache.TryRead(key, found =>
        {
            if (found.FileSizeBytes != fileSizeBytes || found.LastWriteTimeUtcTicks != lastWriteUtcTicks) return (false, null);
            found.LastAccessUtcTicks = DateTime.UtcNow.Ticks;
            return (true, found);
        }, out entry);
    }

    public static void Put(string filePath, CachedMapMetadata metadata)
    {
        string key = MapUserProfileStore.NormalizeMapKey(filePath);
        if (key.Length == 0 || metadata == null) return;
        metadata.LastAccessUtcTicks = DateTime.UtcNow.Ticks;
        Cache.Put(key, metadata);
    }

    public static void FlushIfDirty() => Cache.FlushIfDirty();

    public static (bool HasDzApi, bool HasYdweJapi, bool HasLua, bool HasCloudScript) AnalyzeScriptBytes(ReadOnlySpan<byte> scriptBytes)
    {
        if (scriptBytes.IsEmpty) return (false, false, false, false);
        ReadOnlySpan<byte> sample = scriptBytes[..Math.Min(scriptBytes.Length, 4 * 1024 * 1024)];

        bool hasDz = false, hasJapi = false, hasLua = false, hasCloud = false;
        // Scan in L2-cache-resident 256 KiB slices with 32-byte overlap at full AVX2 Span.IndexOf speed.
        const int chunkSize = 256 * 1024, overlap = 32;
        for (int offset = 0; offset < sample.Length; offset += chunkSize)
        {
            int start = offset == 0 ? 0 : offset - overlap;
            int len = Math.Min(sample.Length - start, chunkSize + (offset == 0 ? 0 : overlap));
            ReadOnlySpan<byte> slice = sample.Slice(start, len);

            if (!hasDz && (slice.IndexOf("DzAPI_"u8) >= 0 || slice.IndexOf("RequestExtraBooleanData"u8) >= 0 ||
                slice.IndexOf("RequestExtraIntegerData"u8) >= 0 || slice.IndexOf("DzGetPlayer"u8) >= 0))
                hasDz = true;

            if (!hasJapi)
            {
                for (int exPos = 0; exPos < slice.Length;)
                {
                    int rel = slice[exPos..].IndexOf("EX"u8);
                    if (rel < 0) break;
                    exPos += rel;
                    ReadOnlySpan<byte> tail = slice[exPos..];
                    if (tail.StartsWith("EXExecuteScript"u8) || tail.StartsWith("EXGetUnit"u8) ||
                        tail.StartsWith("EXSetUnit"u8) || tail.StartsWith("EXGetAbility"u8) ||
                        tail.StartsWith("EXDisplayChat"u8))
                    {
                        hasJapi = true;
                        break;
                    }
                    exPos += 2;
                }
            }

            if (!hasLua && (slice.IndexOf("jass.common"u8) >= 0 || slice.IndexOf("jass.japi"u8) >= 0 ||
                ContainsAsciiIgnoreCaseAnchor(slice, (byte)':', 8, "exec-lua:"u8)))
                hasLua = true;

            if (!hasCloud && ((hasDz && (slice.IndexOf("DzAPI_Map_GetServerValue"u8) >= 0 ||
                slice.IndexOf("DzAPI_Map_SaveServerValue"u8) >= 0)) ||
                slice.IndexOf("YDWERPGBilling"u8) >= 0 ||
                ContainsAsciiIgnoreCaseAnchor(slice, (byte)'@', 9, "11billing@"u8)))
                hasCloud = true;

            if (hasDz && hasJapi && hasLua && hasCloud) return (true, true, true, true);
        }
        return (hasDz, hasJapi, hasLua, hasCloud);
    }

    private static bool ContainsAsciiIgnoreCaseAnchor(ReadOnlySpan<byte> data, byte anchor, int prefixOffset, ReadOnlySpan<byte> lowerNeedle)
    {
        for (int pos = prefixOffset; pos < data.Length; pos++)
        {
            int rel = data[pos..].IndexOf(anchor);
            if (rel < 0) return false;
            pos += rel;
            ReadOnlySpan<byte> candidate = data[(pos - prefixOffset)..];
            if (candidate.Length < lowerNeedle.Length) continue;
            bool match = true;
            for (int i = 0; i < lowerNeedle.Length; i++)
            {
                byte b = candidate[i];
                if ((uint)(b - (byte)'A') <= ('Z' - 'A')) b |= 0x20;
                if (b != lowerNeedle[i]) { match = false; break; }
            }
            if (match) return true;
        }
        return false;
    }
}
