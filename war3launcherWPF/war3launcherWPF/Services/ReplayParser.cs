using System.Buffers;
using System.Buffers.Binary;
using System.IO;
using System.IO.Compression;
using System.Runtime.InteropServices;
using System.Text;
using static war3launcherWPF.Services.SafeArchiveIo;

namespace war3launcherWPF.Services;

public sealed class ReplayPlayerInfo
{
    public byte PlayerId { get; set; }
    public string Name { get; set; } = string.Empty;
    public int Team { get; set; } = -1;
    public string TeamDisplay => Team is >= 0 and < 12 ? $"隊伍 {Team + 1}" : Team == 12 ? "觀看者" : "—";
    public string Race { get; set; } = "未知";
    public bool IsHost { get; set; }
    public bool IsComputer { get; set; }
    public int ActionCount { get; set; }
    public int Apm { get; set; }
    public int PeakApm { get; set; }
    public List<int> MinuteApms { get; set; } = new();
    public int AbilityActions { get; set; }
    public int SelectionActions { get; set; }
    public int HotkeyActions { get; set; }
    public int OtherActions { get; set; }
    public uint? LeaveTimeMs { get; set; }
    public uint? LeaveResult { get; set; }
    public string OutcomeTag { get; set; } = string.Empty;
    public string ApmDisplay => Apm > 0 ? $"{Apm} APM" : "—";
    public string LeaveTimeText => LeaveTimeMs.HasValue ? ReplaySummaryInfo.FormatDuration(LeaveTimeMs.Value) : "完賽";
    public string OutcomeDisplay => string.IsNullOrEmpty(OutcomeTag) ? LeaveTimeText : $"{OutcomeTag} · {LeaveTimeText}";
    public string ActionBreakdownDisplay => ActionCount <= 0
        ? "無操作紀錄"
        : $"施法 {AbilityActions * 100 / ActionCount}% · 編隊 {HotkeyActions * 100 / ActionCount}% · 點選 {SelectionActions * 100 / ActionCount}% · 峰值 {PeakApm}";

    internal ReplayPlayerInfo Clone()
    {
        var copy = (ReplayPlayerInfo)MemberwiseClone();
        copy.MinuteApms = MinuteApms != null ? new(MinuteApms) : new();
        copy.OutcomeTag ??= string.Empty;
        return copy;
    }
}

public sealed class ReplayChatEntry
{
    public int TimeMs { get; set; }
    public string Timestamp => ReplaySummaryInfo.FormatDuration((uint)Math.Max(0, TimeMs));
    public string Sender { get; set; } = string.Empty;
    public string Channel { get; set; } = "全體";
    public string Message { get; set; } = string.Empty;

    internal ReplayChatEntry Clone() => new() { TimeMs = TimeMs, Sender = Sender ?? "", Channel = Channel ?? "全體", Message = Message ?? "" };
}

public sealed class ReplaySummaryInfo
{
    public string FilePath { get; set; } = string.Empty;
    public string FileName { get; set; } = string.Empty;
    public string FormatTag { get; set; } = "W3G";
    public bool IsNwg { get; set; }
    public bool IsArchived { get; set; }
    public long FileSizeBytes { get; set; }
    public DateTime LastWriteTime { get; set; }
    public int HeaderOffset { get; set; }
    public string VersionText { get; set; } = "未知";
    public uint PatchNumber { get; set; }
    public ushort BuildNumber { get; set; }
    public uint DurationMs { get; set; }
    public string DurationText => FormatDuration(DurationMs);
    public string RoomName { get; set; } = string.Empty;
    public string MapPath { get; set; } = string.Empty;
    public string MapName { get; set; } = string.Empty;
    public string CreatorName { get; set; } = string.Empty;
    public int? InferredWinningTeam { get; set; }
    public string OutcomeSummary { get; set; } = "完賽";
    public List<ReplayPlayerInfo> Players { get; set; } = new();
    public List<ReplayChatEntry> ChatLog { get; set; } = new();
    public string PlayersSummary => Players.Count == 0
        ? "—"
        : string.Join(", ", Players.Take(6).Select(p => p.Name)) + (Players.Count > 6 ? $" 等 {Players.Count} 人" : "");

    public static string FormatDuration(uint ms)
    {
        var ts = TimeSpan.FromMilliseconds(ms);
        return ts.TotalHours >= 1 ? $"{(int)ts.TotalHours}:{ts.Minutes:D2}:{ts.Seconds:D2}" : $"{ts.Minutes:D2}:{ts.Seconds:D2}";
    }

    private static string SanitizeMarkdownInline(string? text) =>
        Utils.WarcraftColorText.StripCodes(text ?? string.Empty).Replace("\r", " ").Replace("\n", " ").Replace("|", "｜").Trim();

    public string FormatBattleReportMarkdown()
    {
        var sb = new StringBuilder(1024);
        sb.AppendLine($"### ⚔ 魔獸爭霸 III 對戰戰報 — {SanitizeMarkdownInline(string.IsNullOrWhiteSpace(MapName) ? FileName : MapName)}")
          .AppendLine($"- **房間／模式**：{SanitizeMarkdownInline(string.IsNullOrWhiteSpace(RoomName) ? "單人／本地建房" : RoomName)}")
          .AppendLine($"- **版本／時長**：{VersionText} · `{DurationText}`")
          .AppendLine($"- **對局結果**：{OutcomeSummary}")
          .AppendLine()
          .AppendLine("| 玩家 | 隊伍 | 種族 | 平均 APM | 峰值 APM | 操作組成 | 完賽狀態 |")
          .AppendLine("|---|---|---|---:|---:|---|---|");
        foreach (var p in Players)
        {
            string breakdown = p.ActionCount > 0
                ? $"施法 {p.AbilityActions * 100 / p.ActionCount}% / 編隊 {p.HotkeyActions * 100 / p.ActionCount}% / 點選 {p.SelectionActions * 100 / p.ActionCount}%"
                : "—";
            sb.AppendLine($"| {SanitizeMarkdownInline(p.Name)} | {p.TeamDisplay} | {p.Race} | {p.Apm} | {p.PeakApm} | {breakdown} | {p.OutcomeDisplay} |");
        }
        var commands = ReplayAdvancedService.FilterChatMessages(ChatLog, null, true);
        if (commands.Count > 0)
        {
            sb.AppendLine().AppendLine("#### 🔑 場內關鍵指令／密碼摘錄");
            foreach (var c in commands.Take(10))
                sb.AppendLine($"- `[{c.Timestamp}]` **{SanitizeMarkdownInline(c.Sender).Replace("*", "＊")}**: `{SanitizeMarkdownInline(c.Message).Replace("`", "'")}`");
        }
        return sb.ToString().TrimEnd();
    }
}

public static class ReplayParser
{
    private static ReadOnlySpan<byte> MagicBytes => "Warcraft III recorded game\x1A\x00"u8;
    private const int MaxScanPrefixBytes = 8192, MaxDecompressBytes = 8 * 1024 * 1024, MaxBlocksToRead = 2048, MaxChatMessages = 300;

    private static int FindMagicOffset(Stream stream)
    {
        byte[] prefix = new byte[(int)Math.Min(MaxScanPrefixBytes, stream.Length)];
        return prefix.AsSpan(0, stream.Read(prefix, 0, prefix.Length)).IndexOf(MagicBytes);
    }

    public static ReplaySummaryInfo? TryParse(string filePath, bool includeChat = true, bool includeActions = true)
    {
        if (string.IsNullOrWhiteSpace(filePath) || !File.Exists(filePath)) return null;
        try
        {
            var fi = new FileInfo(filePath);
            if (fi.Length is < 68 or > 128L * 1024 * 1024) return null;

            using var fs = new FileStream(filePath, FileMode.Open, FileAccess.Read, FileShare.ReadWrite);
            int magicOffset = FindMagicOffset(fs);
            if (magicOffset < 0 || magicOffset + 64 > fs.Length) return null;

            fs.Position = magicOffset;
            Span<byte> hdr = stackalloc byte[68];
            int hdrRead = fs.Read(hdr);
            if (hdrRead < 64) return null;

            uint headerSize = BinaryPrimitives.ReadUInt32LittleEndian(hdr.Slice(28, 4));
            if (headerSize is not (0x40u or 0x44u) || magicOffset + headerSize > fs.Length) return null;

            uint headerVersion = BinaryPrimitives.ReadUInt32LittleEndian(hdr.Slice(36, 4));
            uint blockCount = BinaryPrimitives.ReadUInt32LittleEndian(hdr.Slice(44, 4));
            uint patch = 0, durationMs = 0;
            ushort build = 0;
            string product = "TFT";
            if (headerVersion >= 1 && hdrRead >= 68 && headerSize >= 0x44)
            {
                product = Encoding.ASCII.GetString(hdr.Slice(48, 4)) == "3RAW" ? "RoC" : "TFT";
                patch = BinaryPrimitives.ReadUInt32LittleEndian(hdr.Slice(52, 4));
                build = BinaryPrimitives.ReadUInt16LittleEndian(hdr.Slice(56, 2));
                durationMs = BinaryPrimitives.ReadUInt32LittleEndian(hdr.Slice(60, 4));
            }

            bool isNwg = fi.Extension.Equals(".nwg", StringComparison.OrdinalIgnoreCase) || magicOffset > 0;
            var summary = new ReplaySummaryInfo
            {
                FilePath = fi.FullName, FileName = fi.Name, FormatTag = isNwg ? "NWG" : "W3G", IsNwg = isNwg,
                IsArchived = fi.FullName.Contains(@"\WHReplay\", StringComparison.OrdinalIgnoreCase) ||
                             fi.FullName.Contains("/WHReplay/", StringComparison.OrdinalIgnoreCase),
                FileSizeBytes = fi.Length, LastWriteTime = fi.LastWriteTime, HeaderOffset = magicOffset,
                PatchNumber = patch, BuildNumber = build, VersionText = FormatVersion(patch, build, product), DurationMs = durationMs
            };

            fs.Position = magicOffset + headerSize;
            bool readFull = includeChat || includeActions;
            byte[] decompressed = DecompressBlocks(fs, headerVersion,
                (int)Math.Min(blockCount, readFull ? (uint)MaxBlocksToRead : 4u),
                readFull ? MaxDecompressBytes : 32768);
            if (decompressed.Length >= 8) ParseDecompressedPayload(decompressed, summary, includeChat, includeActions);
            if (string.IsNullOrWhiteSpace(summary.MapName)) summary.MapName = Path.GetFileNameWithoutExtension(fi.Name);
            return summary;
        }
        catch { return null; }
    }

    public static void ExportNwgToW3g(string sourceNwgPath, string targetW3gPath)
    {
        if (string.IsNullOrWhiteSpace(sourceNwgPath) || !File.Exists(sourceNwgPath))
            throw new FileNotFoundException("找不到來源錄像檔案。", sourceNwgPath);
        if (string.IsNullOrWhiteSpace(targetW3gPath))
            throw new ArgumentException("請指定有效的 .w3g 匯出路徑。", nameof(targetW3gPath));

        MapArchiveEditor.RejectExportLinks(sourceNwgPath, allowCloudAncestors: true);
        AtomicWrite(Path.GetFullPath(targetW3gPath), tempPath =>
        {
            using var src = new FileStream(sourceNwgPath, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
            if (src.Length is < 68 or > 128L * 1024 * 1024) throw new InvalidDataException("錄像檔案大小異常，無法轉換。");
            int magicOffset = FindMagicOffset(src);
            if (magicOffset < 0) throw new InvalidDataException("檔案中找不到標準魔獸錄像標頭（Warcraft III recorded game）。");
            src.Position = magicOffset;
            using var dst = new FileStream(tempPath, FileMode.Create, FileAccess.Write, FileShare.None);
            src.CopyTo(dst);
        });
    }

    public static string PreparePlayableW3gPath(string sourcePath, bool isNwgOrPrefixed, string? overrideTempDir = null)
    {
        if (string.IsNullOrWhiteSpace(sourcePath) || !File.Exists(sourcePath))
            throw new FileNotFoundException("找不到來源錄像檔案。", sourcePath);
        if (!isNwgOrPrefixed && sourcePath.EndsWith(".w3g", StringComparison.OrdinalIgnoreCase)) return sourcePath;

        string tempDir = !string.IsNullOrWhiteSpace(overrideTempDir)
            ? Path.GetFullPath(overrideTempDir)
            : AtomicJsonStore.GetLocalAppDataPath("WC3", "TempPlayReplays");
        EnsureSafeDirectory(tempDir);
        try { foreach (var old in new DirectoryInfo(tempDir).EnumerateFiles("*.w3g").OrderByDescending(f => f.LastWriteTimeUtc).Skip(4).ToList()) SafeDelete(old.FullName); }
        catch { }

        char[] invalidChars = Path.GetInvalidFileNameChars();
        string safeStem = new string(Path.GetFileNameWithoutExtension(sourcePath).Select(ch => Array.IndexOf(invalidChars, ch) >= 0 ? '_' : ch).ToArray()).Trim();
        safeStem = safeStem.Length == 0 ? "replay" : safeStem.Length > 48 ? safeStem[..48] : safeStem;

        string targetPath = Path.Combine(tempDir, $"{safeStem}_{Guid.NewGuid().ToString("N")[..8]}.w3g");
        ExportNwgToW3g(sourcePath, targetPath);
        return targetPath;
    }

    private static string FormatVersion(uint patch, ushort build, string product)
    {
        if (patch == 0) return "舊版 W3G";
        string suffix = (patch, build) switch
        {
            (20, 6059) => "1.20e", (24, 6387) => "1.24e", (26, 6401) => "1.26a",
            (27, 52240) => "1.27a", (27, >= 52241) => "1.27b",
            _ when patch < 100 => $"1.{patch}", _ => $"{patch}"
        };
        return product == "RoC" ? $"{suffix} (混亂之治)" : suffix;
    }

    private static bool TryParseBlockHeader(ReadOnlySpan<byte> hdr, uint headerVersion, out int compSize, out int decompSize)
    {
        compSize = headerVersion >= 2 ? (int)BinaryPrimitives.ReadUInt32LittleEndian(hdr[..4]) : BinaryPrimitives.ReadUInt16LittleEndian(hdr[..2]);
        decompSize = headerVersion >= 2 ? (int)BinaryPrimitives.ReadUInt32LittleEndian(hdr.Slice(4, 4)) : BinaryPrimitives.ReadUInt16LittleEndian(hdr.Slice(2, 2));
        return compSize is > 2 and <= 262144 && decompSize is > 0 and <= 65536;
    }

    private static bool TryGetZlibDeflateOffset(byte cmf, byte flg, int compSize, out int deflateRel)
    {
        deflateRel = (flg & 0x20) != 0 ? 6 : 2;
        return (cmf & 0x0F) == 8 && (((cmf << 8) | flg) % 31) == 0 && deflateRel < compSize;
    }

    private static byte[] DecompressBlocks(Stream stream, uint headerVersion, int maxBlocks, int maxOutputBytes)
    {
        long availLong = stream.CanSeek ? (stream.Length - stream.Position) : -1;
        if (availLong is <= 0 or > 64L * 1024 * 1024)
            return DecompressBlocksStreaming(stream, headerVersion, maxBlocks, maxOutputBytes);

        int avail = (int)availLong;
        byte[] raw = ArrayPool<byte>.Shared.Rent(avail);
        try
        {
            int rawLen = stream.ReadAtLeast(raw.AsSpan(0, avail), avail, false);
            int hdrLen = headerVersion >= 2 ? 12 : 8;
            var specs = new List<(int DeflateOff, int DeflateLen, int OutOff, int OutLen)>(Math.Min(maxBlocks, 1024));
            int pos = 0, totalOut = 0;

            for (int b = 0; b < maxBlocks && totalOut < maxOutputBytes; b++)
            {
                if (pos + hdrLen > rawLen || !TryParseBlockHeader(raw.AsSpan(pos, hdrLen), headerVersion, out int compSize, out int decompSize)) break;
                pos += hdrLen;
                if (pos + compSize > rawLen || !TryGetZlibDeflateOffset(raw[pos], raw[pos + 1], compSize, out int deflateRel)) break;
                int outLen = Math.Min(decompSize, maxOutputBytes - totalOut);
                specs.Add((pos + deflateRel, compSize - deflateRel, totalOut, outLen));
                pos += compSize; totalOut += outLen;
            }

            if (specs.Count == 0 || totalOut == 0) return [];
            byte[] output = new byte[totalOut];
            int[] actualLens = new int[specs.Count];
            bool[] failed = new bool[specs.Count];

            void InflateBlock(int idx)
            {
                var sp = specs[idx];
                try
                {
                    using var compStream = new MemoryStream(raw, sp.DeflateOff, sp.DeflateLen, writable: false);
                    using var deflate = new DeflateStream(compStream, CompressionMode.Decompress);
                    actualLens[idx] = deflate.ReadAtLeast(output.AsSpan(sp.OutOff, sp.OutLen), sp.OutLen, false);
                }
                catch { failed[idx] = true; }
            }

            if (specs.Count >= 16) Parallel.For(0, specs.Count, InflateBlock);
            else for (int i = 0; i < specs.Count; i++) InflateBlock(i);

            bool exact = true;
            for (int i = 0; i < specs.Count; i++)
                if (failed[i] || actualLens[i] != specs[i].OutLen) { exact = false; break; }
            if (exact) return output;

            int compactLen = 0;
            for (int i = 0; i < specs.Count && !failed[i]; i++)
            {
                int got = actualLens[i];
                if (compactLen != specs[i].OutOff && got > 0) Buffer.BlockCopy(output, specs[i].OutOff, output, compactLen, got);
                compactLen += got;
            }
            return compactLen == output.Length ? output : output[..compactLen];
        }
        finally { ArrayPool<byte>.Shared.Return(raw); }
    }

    private static byte[] DecompressBlocksStreaming(Stream stream, uint headerVersion, int maxBlocks, int maxOutputBytes)
    {
        using var outMs = new MemoryStream(Math.Min(maxOutputBytes, 65536));
        Span<byte> blockHdr = stackalloc byte[12];
        byte[] outScratch = new byte[8192];
        int hdrLen = headerVersion >= 2 ? 12 : 8;

        for (int b = 0; b < maxBlocks && outMs.Length < maxOutputBytes; b++)
        {
            if (stream.Read(blockHdr[..hdrLen]) < hdrLen ||
                !TryParseBlockHeader(blockHdr[..hdrLen], headerVersion, out int compSize, out int decompSize) ||
                (stream.CanSeek && stream.Position + compSize > stream.Length))
                break;

            byte[] compBuf = ArrayPool<byte>.Shared.Rent(compSize);
            try
            {
                stream.ReadExactly(compBuf, 0, compSize);
                if (!TryGetZlibDeflateOffset(compBuf[0], compBuf[1], compSize, out int deflateOffset)) break;
                using var compStream = new MemoryStream(compBuf, deflateOffset, compSize - deflateOffset, writable: false);
                using var deflate = new DeflateStream(compStream, CompressionMode.Decompress);
                int remaining = Math.Min(decompSize, maxOutputBytes - (int)outMs.Length);
                while (remaining > 0)
                {
                    int got = deflate.Read(outScratch, 0, Math.Min(outScratch.Length, remaining));
                    if (got <= 0) break;
                    outMs.Write(outScratch, 0, got);
                    remaining -= got;
                }
            }
            catch { break; }
            finally { ArrayPool<byte>.Shared.Return(compBuf); }
        }
        return outMs.ToArray();
    }

    private static void ParseDecompressedPayload(ReadOnlySpan<byte> data, ReplaySummaryInfo info, bool includeChat, bool includeActions = true)
    {
        int pos = 4;
        if (pos >= data.Length) return;
        var playersById = new ReplayPlayerInfo?[256];

        if (data[pos] == 0x00)
        {
            pos++;
            if (!TryReadPlayerRecord(data, ref pos, isHost: true, out var hostPlayer)) return;
            info.Players.Add(hostPlayer);
            playersById[hostPlayer.PlayerId] = hostPlayer;
        }
        if (!TryReadCString(data, ref pos, out string roomName)) return;
        info.RoomName = roomName;
        if (pos >= data.Length) return;
        if (data[pos] == 0x00) pos++;

        int statStart = pos;
        while (pos < data.Length && data[pos] != 0x00) pos++;
        if (pos >= data.Length) return;
        DecodeStatString(data.Slice(statStart, pos - statStart), out string mapPath, out string creator);
        pos++;
        info.MapPath = mapPath; info.CreatorName = creator;
        if (!string.IsNullOrWhiteSpace(mapPath)) info.MapName = Path.GetFileNameWithoutExtension(mapPath.Replace('/', '\\'));

        if (pos + 12 > data.Length) return;
        pos += 12;
        uint elapsedMs = 0;

        while (pos < data.Length)
        {
            byte id = data[pos++];
            switch (id)
            {
                case 0x16:
                    if (!TryReadPlayerRecord(data, ref pos, isHost: false, out var player) || pos + 4 > data.Length) return;
                    pos += 4;
                    if (playersById[player.PlayerId] == null) { info.Players.Add(player); playersById[player.PlayerId] = player; }
                    break;
                case 0x19:
                {
                    if (pos + 3 > data.Length) return;
                    ushort byteCount = BinaryPrimitives.ReadUInt16LittleEndian(data.Slice(pos, 2));
                    if (byteCount < 7 || pos + 2 + byteCount > data.Length) return;
                    int nextPos = pos + 2 + byteCount;
                    byte slotCount = data[pos + 2];
                    for (int s = 0, slotOff = pos + 3; s < slotCount && slotOff + 9 <= nextPos - 6; s++, slotOff += 9)
                    {
                        if (data[slotOff + 2] != 2) continue;
                        byte pid = data[slotOff], team = data[slotOff + 4], raceFlags = data[slotOff + 6];
                        if (playersById[pid] is ReplayPlayerInfo p) { p.Team = team; p.Race = DecodeRace(raceFlags); }
                        else if (data[slotOff + 3] == 1)
                        {
                            string diff = data[slotOff + 7] switch { 0 => "簡單", 1 => "中等", 2 => "瘋狂", _ => "" };
                            info.Players.Add(new ReplayPlayerInfo { PlayerId = pid, Name = $"電腦（{diff}）", IsComputer = true, Team = team, Race = DecodeRace(raceFlags) });
                        }
                    }
                    pos = nextPos;
                    if (!includeChat && !includeActions) goto Done;
                    break;
                }
                case 0x1A or 0x1B or 0x1C: if (pos + 4 > data.Length) goto Done; pos += 4; break;
                case 0x1E or 0x1F:
                {
                    if (pos + 2 > data.Length) goto Done;
                    ushort n = BinaryPrimitives.ReadUInt16LittleEndian(data.Slice(pos, 2));
                    if (n < 2 || pos + 2 + n > data.Length) goto Done;
                    elapsedMs += BinaryPrimitives.ReadUInt16LittleEndian(data.Slice(pos + 2, 2));
                    if (includeActions && n > 2) CountTimeSlotPlayerActions(data.Slice(pos + 4, n - 2), playersById, info.PatchNumber, elapsedMs);
                    pos += 2 + n;
                    break;
                }
                case 0x17:
                    if (pos + 13 > data.Length) goto Done;
                    if (playersById[data[pos + 4]] is ReplayPlayerInfo lp && !lp.LeaveTimeMs.HasValue)
                    {
                        lp.LeaveTimeMs = elapsedMs;
                        lp.LeaveResult = BinaryPrimitives.ReadUInt32LittleEndian(data.Slice(pos + 5, 4));
                    }
                    pos += 13;
                    break;
                case 0x20:
                {
                    if (pos + 4 > data.Length) goto Done;
                    byte pid = data[pos];
                    ushort byteCount = BinaryPrimitives.ReadUInt16LittleEndian(data.Slice(pos + 1, 2));
                    if (byteCount < 2 || pos + 3 + byteCount > data.Length) goto Done;
                    int nextPos = pos + 3 + byteCount, msgPos = pos + 4;
                    byte flags = data[pos + 3];
                    string channel = "大廳";
                    if (flags == 0x20)
                    {
                        if (msgPos + 4 > nextPos) { pos = nextPos; break; }
                        channel = BinaryPrimitives.ReadUInt32LittleEndian(data.Slice(msgPos, 4)) switch { 0 => "全體", 1 => "盟友", 2 => "觀看者", _ => "私訊" };
                        msgPos += 4;
                    }
                    if (includeChat && flags != 0x10 && msgPos < nextPos && info.ChatLog.Count < MaxChatMessages)
                    {
                        int msgEnd = msgPos;
                        while (msgEnd < nextPos && data[msgEnd] != 0) msgEnd++;
                        string text = DecodeString(data.Slice(msgPos, msgEnd - msgPos));
                        if (!string.IsNullOrWhiteSpace(text))
                            info.ChatLog.Add(new ReplayChatEntry
                            {
                                TimeMs = (int)Math.Min(elapsedMs, (uint)int.MaxValue),
                                Sender = playersById[pid]?.Name ?? $"玩家 {pid}", Channel = channel, Message = text
                            });
                    }
                    pos = nextPos;
                    break;
                }
                case 0x22: if (pos >= data.Length || pos + 1 + data[pos] > data.Length) goto Done; pos += 1 + data[pos]; break;
                case 0x23: if (pos + 10 > data.Length) goto Done; pos += 10; break;
                case 0x2F: if (pos + 8 > data.Length) goto Done; pos += 8; break;
                default: goto Done;
            }
        }

    Done:
        if (info.DurationMs == 0 && elapsedMs > 0) info.DurationMs = elapsedMs;
        FinalizePlayerApms(info, elapsedMs);
    }

    private static void FinalizePlayerApms(ReplaySummaryInfo info, uint elapsedMs)
    {
        uint totalMs = info.DurationMs > 0 ? info.DurationMs : elapsedMs;
        foreach (var p in info.Players)
        {
            uint activeMs = p.LeaveTimeMs is > 0 && (totalMs == 0 || p.LeaveTimeMs.Value < totalMs) ? p.LeaveTimeMs.Value : totalMs;
            if (p.ActionCount > 0 && activeMs >= 1000) p.Apm = (int)Math.Round(p.ActionCount * 60000.0 / activeMs);
            int expectedMinutes = activeMs > 0 ? (int)Math.Clamp(((ulong)activeMs + 59999UL) / 60000UL, 1UL, 240UL) : 0;
            while (p.MinuteApms.Count < expectedMinutes) p.MinuteApms.Add(0);
            p.PeakApm = p.MinuteApms.Count > 0 ? Math.Max(p.Apm, p.MinuteApms.Max()) : p.Apm;
        }
        InferMatchOutcome(info, totalMs);
    }

    private static void InferMatchOutcome(ReplaySummaryInfo info, uint totalMs)
    {
        foreach (var obs in info.Players.Where(p => p.Team >= 12)) obs.OutcomeTag = "觀看者";
        var combatants = info.Players.Where(p => p.Team is >= 0 and < 12).ToList();
        if (combatants.Count == 0) { info.OutcomeSummary = "無對戰陣容"; return; }
        if (combatants.Select(p => p.Team).Distinct().Count() <= 1) { info.OutcomeSummary = combatants.Count == 1 ? "單人場次" : "合作闖關／同隊完賽"; return; }
        if (totalMs < 10000) { info.OutcomeSummary = "開場短局"; return; }

        void MarkWinner(int winTeam, string summary)
        {
            info.InferredWinningTeam = winTeam;
            info.OutcomeSummary = summary;
            foreach (var p in combatants)
                if (p.Team == winTeam) p.OutcomeTag = "🏆 勝方推斷";
                else if (p.LeaveTimeMs.HasValue) p.OutcomeTag = "先離場";
        }

        var nativeWinners = combatants.Where(p => !p.IsComputer && p.LeaveResult == 0x09u).Select(p => p.Team).Distinct().ToList();
        if (nativeWinners.Count == 1) { MarkWinner(nativeWinners[0], $"對局勝方：隊伍 {nativeWinners[0] + 1}"); return; }

        var humanTeams = combatants.Where(p => !p.IsComputer).GroupBy(p => p.Team).ToList();
        if (humanTeams.Count <= 1) { info.OutcomeSummary = combatants.Any(p => p.IsComputer) ? "人機對戰完賽" : "對局完賽"; return; }

        ulong humanEndMs = humanTeams.SelectMany(g => g).Max(p => (ulong)(p.LeaveTimeMs ?? totalMs));
        var teamStats = humanTeams.Select(g => (
            Team: g.Key,
            LastStayMs: g.Max(p => (ulong)(p.LeaveTimeMs ?? totalMs)),
            AllLeftEarly: g.All(p => p.LeaveTimeMs.HasValue && (ulong)p.LeaveTimeMs.Value + 3000UL < humanEndMs)
        )).OrderByDescending(t => t.LastStayMs).ToList();

        if (!teamStats[0].AllLeftEarly && teamStats[1].AllLeftEarly && teamStats[0].LastStayMs >= teamStats[1].LastStayMs + 3000UL)
            MarkWinner(teamStats[0].Team, $"推斷勝方：隊伍 {teamStats[0].Team + 1}（對手先行離場）");
        else info.OutcomeSummary = "對局完賽";
    }

    private readonly record struct ActionBreakdownDelta(int Total, int Ability, int Selection, int Hotkey, int Other);

    private static void CountTimeSlotPlayerActions(ReadOnlySpan<byte> payload, ReplayPlayerInfo?[] playersById, uint patchNumber, uint elapsedMs)
    {
        int minuteIdx = (int)Math.Min(elapsedMs / 60000u, 239u);
        for (int p = 0; p + 3 <= payload.Length;)
        {
            byte pid = payload[p];
            ushort blockLen = BinaryPrimitives.ReadUInt16LittleEndian(payload.Slice(p + 1, 2));
            p += 3;
            if (p + blockLen > payload.Length) break;
            if (blockLen > 0 && playersById[pid] is ReplayPlayerInfo player)
            {
                var delta = CountDiscreteActions(payload.Slice(p, blockLen), patchNumber);
                if (delta.Total > 0)
                {
                    player.ActionCount += delta.Total; player.AbilityActions += delta.Ability;
                    player.SelectionActions += delta.Selection; player.HotkeyActions += delta.Hotkey; player.OtherActions += delta.Other;
                    while (player.MinuteApms.Count <= minuteIdx) player.MinuteApms.Add(0);
                    player.MinuteApms[minuteIdx] += delta.Total;
                }
            }
            p += blockLen;
        }
    }

    private static bool TrySkipCString(ReadOnlySpan<byte> block, ref int i)
    {
        int nul = block[i..].IndexOf((byte)0);
        if (nul < 0) return false;
        i += nul + 1;
        return true;
    }

    // Category: 0=none, 1=ability, 2=selection, 3=hotkey, 4=other; Length < 0 means variable/unknown.
    private static ActionBreakdownDelta CountDiscreteActions(ReadOnlySpan<byte> block, uint patchNumber)
    {
        int count = 0, ability = 0, selection = 0, hotkey = 0, other = 0, i = 0;
        byte prevSelectionMode = 0;
        bool modern13 = patchNumber == 0 || patchNumber >= 13, modern14 = patchNumber == 0 || patchNumber >= 14;
        ActionBreakdownDelta Fallback() => count > 0 ? new(count, ability, selection, hotkey, other) : new(1, 0, 0, 0, 1);

        while (i < block.Length)
        {
            byte aid = block[i++];
            if (aid == 0x06) { if (!TrySkipCString(block, ref i)) return Fallback(); prevSelectionMode = 0; continue; }
            if (aid is 0x16 or 0x17)
            {
                if (i + 3 > block.Length) return Fallback();
                byte first = block[i];
                int len = 3 + BinaryPrimitives.ReadUInt16LittleEndian(block.Slice(i + 1, 2)) * 8;
                if (i + len > block.Length) return Fallback();
                i += len;
                if (aid == 0x16) { if (first == 0x02 || prevSelectionMode != 0x02) { count++; selection++; } prevSelectionMode = first; }
                else { count++; hotkey++; prevSelectionMode = 0; }
                continue;
            }
            if (aid == 0x60)
            {
                if (i + 8 > block.Length) return Fallback();
                i += 8;
                if (!TrySkipCString(block, ref i)) return Fallback();
                count++; other++; prevSelectionMode = 0;
                continue;
            }
            if (aid == 0x6B)
            {
                for (int s = 0; s < 3; s++) if (!TrySkipCString(block, ref i)) return new(count, ability, selection, hotkey, other);
                if (i + 4 > block.Length) return new(count, ability, selection, hotkey, other);
                i += 4; prevSelectionMode = 0;
                continue;
            }

            (int skip, int cat) = aid switch
            {
                0x01 or 0x02 or 0x04 or 0x05 or 0x1A => (0, 0),
                0x03 or 0x75 => (1, 0),
                0x07 => (4, 0),
                0x10 => (modern13 ? 14 : 6, 1),
                0x11 => (modern13 ? 22 : 14, 1),
                0x12 => (modern13 ? 30 : 22, 1),
                0x13 => (modern13 ? 38 : 30, 1),
                0x14 => (modern13 ? 43 : 35, 1),
                0x18 => (2, 3),
                0x19 => modern14 ? (12, 0) : (1, 2),
                0x1B => (9, 0), 0x1C => (9, 2), 0x1D => (8, 4), 0x1E or 0x1F => (5, 4),
                0x21 => (8, 0), 0x50 => (5, 0), 0x51 => (9, 4),
                0x61 or 0x65 or 0x66 or 0x67 => (0, 4),
                0x62 => (12, 0), 0x68 => (12, 4), 0x69 or 0x6A => (16, 0),
                _ => (-1, 0)
            };
            if (skip < 0 || i + skip > block.Length) return Fallback();
            i += skip;
            prevSelectionMode = 0;
            if (cat != 0)
            {
                count++;
                if (cat == 1) ability++; else if (cat == 2) selection++; else if (cat == 3) hotkey++; else other++;
            }
        }
        return new(count, ability, selection, hotkey, other);
    }

    private static bool TryReadPlayerRecord(ReadOnlySpan<byte> data, ref int pos, bool isHost, out ReplayPlayerInfo player)
    {
        player = new ReplayPlayerInfo();
        if (pos >= data.Length) return false;
        byte pid = data[pos++];
        if (!TryReadCString(data, ref pos, out string name) || pos >= data.Length) return false;
        int skip = data[pos++];
        if (pos + skip > data.Length) return false;
        pos += skip;
        player = new ReplayPlayerInfo { PlayerId = pid, Name = string.IsNullOrWhiteSpace(name) ? $"玩家 {pid}" : name, IsHost = isHost };
        return true;
    }

    private static bool TryReadCString(ReadOnlySpan<byte> data, ref int pos, out string value)
    {
        value = string.Empty;
        int nul = data[pos..].IndexOf((byte)0);
        if (nul < 0) return false;
        value = DecodeString(data.Slice(pos, nul));
        pos += nul + 1;
        return true;
    }

    internal static void DecodeStatString(ReadOnlySpan<byte> encoded, out string mapPath, out string creator)
    {
        mapPath = creator = string.Empty;
        if (encoded.IsEmpty) return;
        var decoded = new List<byte>(encoded.Length);
        byte mask = 0;
        for (int i = 0; i < encoded.Length; i++)
        {
            int bit = i & 7;
            if (bit == 0) mask = encoded[i];
            else decoded.Add((mask & (1 << bit)) == 0 ? (byte)(encoded[i] - 1) : encoded[i]);
        }
        if (decoded.Count <= 13) return;
        ReadOnlySpan<byte> span = CollectionsMarshal.AsSpan(decoded);
        int pos = 13;
        if (TryReadCString(span, ref pos, out string parsedMap)) mapPath = parsedMap;
        if (TryReadCString(span, ref pos, out string parsedCreator)) creator = parsedCreator;
    }

    private static string DecodeRace(byte flags) => (flags & 0x3F) switch
    {
        0x01 => "人類", 0x02 => "獸族", 0x04 => "夜精靈", 0x08 => "不死族", 0x20 => "隨機", _ => "自訂"
    };

    private static readonly UTF8Encoding StrictUtf8 = new(false, throwOnInvalidBytes: true);
    private static readonly Lazy<Encoding> GbkEncoding = new(() =>
    {
        try { Encoding.RegisterProvider(CodePagesEncodingProvider.Instance); return Encoding.GetEncoding(936); }
        catch { return Encoding.UTF8; }
    });

    private static string DecodeString(ReadOnlySpan<byte> bytes)
    {
        if (bytes.IsEmpty) return string.Empty;
        try { return StrictUtf8.GetString(bytes); }
        catch { return GbkEncoding.Value.GetString(bytes); }
    }
}
