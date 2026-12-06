using System.Globalization;
using System.IO;
using System.Text;
using war3launcherWPF.Utils;
using static war3launcherWPF.Services.SafeArchiveIo;

namespace war3launcherWPF.Services;

public enum ReplayMapStatusKind { UnknownMapPath = 0, PresentExact = 1, FoundElsewhereInMaps = 2, MissingCompletely = 3 }

public sealed class ReplayMapAvailability
{
    public ReplayMapStatusKind Status { get; init; }
    public string ExpectedFullPath { get; init; } = string.Empty;
    public string? AlternateFoundPath { get; init; }
    public string StatusBadgeText { get; init; } = string.Empty;
    public bool CanAutoStage => Status == ReplayMapStatusKind.FoundElsewhereInMaps && !string.IsNullOrWhiteSpace(AlternateFoundPath);
}

public static class ReplayAdvancedService
{
    private static readonly string[] CommandKeywords = ["vip", "save", "load", "密碼", "隱藏", "禮包", "兌換"];
    private static readonly string[] MapExtensions = [".w3x", ".w3m", ".w3n"];

    public static ReplayMapAvailability CheckMapAvailability(string? basePath, string? replayMapPath)
    {
        if (string.IsNullOrWhiteSpace(basePath) || string.IsNullOrWhiteSpace(replayMapPath))
            return new() { Status = ReplayMapStatusKind.UnknownMapPath, StatusBadgeText = "錄像未記錄地圖路徑" };

        string fullBase = Path.GetFullPath(basePath).TrimEnd('\\');
        string? expectedFull = TryResolveSafeReplayMapTargetPath(fullBase, replayMapPath);
        if (string.IsNullOrEmpty(expectedFull))
            return new() { Status = ReplayMapStatusKind.UnknownMapPath, StatusBadgeText = "地圖相對路徑超出安全範圍" };
        if (File.Exists(expectedFull))
            return new() { Status = ReplayMapStatusKind.PresentExact, ExpectedFullPath = expectedFull, StatusBadgeText = "✓ 本機地圖路徑已就緒（可直接播放）" };

        string leafName = Path.GetFileName(expectedFull), mapsRoot = Path.Combine(fullBase, "Maps");
        if (!string.IsNullOrWhiteSpace(leafName) && Directory.Exists(mapsRoot))
        {
            try
            {
                if (new DirectoryInfo(mapsRoot).EnumerateFiles("*", SafeEnumRecursive)
                    .FirstOrDefault(f => f.Name.Equals(leafName, StringComparison.OrdinalIgnoreCase)) is { } alt)
                    return new()
                    {
                        Status = ReplayMapStatusKind.FoundElsewhereInMaps,
                        ExpectedFullPath = expectedFull, AlternateFoundPath = alt.FullName,
                        StatusBadgeText = $"⚠ 路徑不符：已於「{Path.GetRelativePath(fullBase, alt.FullName)}」找到同名地圖，可一鍵補齊路徑"
                    };
            }
            catch { }
        }
        return new()
        {
            Status = ReplayMapStatusKind.MissingCompletely, ExpectedFullPath = expectedFull,
            StatusBadgeText = $"✕ 本機缺少地圖「{Path.GetFileName(expectedFull)}」（直接播放可能失敗）"
        };
    }

    public static string StageMapForReplay(string basePath, string replayMapPath)
    {
        var check = CheckMapAvailability(basePath, replayMapPath);
        if (check.Status == ReplayMapStatusKind.PresentExact) return check.ExpectedFullPath;
        if (!check.CanAutoStage || string.IsNullOrWhiteSpace(check.AlternateFoundPath) || string.IsNullOrWhiteSpace(check.ExpectedFullPath))
            throw new FileNotFoundException("本機 Maps 資料夾內找不到可補齊的同名地圖檔案。");

        MapArchiveEditor.RejectExportLinks(check.AlternateFoundPath, allowCloudAncestors: true);
        EnsureSafeDirectory(Path.GetDirectoryName(check.ExpectedFullPath) ?? throw new InvalidOperationException("無法解析目標地圖資料夾。"));
        MapArchiveEditor.RejectExportLinks(check.ExpectedFullPath, allowCloudAncestors: true);

        string tempPath = check.ExpectedFullPath + "." + Guid.NewGuid().ToString("N") + ".tmp";
        MapArchiveEditor.RejectExportLinks(tempPath, allowCloudAncestors: true);
        try
        {
            File.Copy(check.AlternateFoundPath, tempPath, overwrite: true);
            MapArchiveEditor.RejectExportLinks(check.ExpectedFullPath, allowCloudAncestors: true);
            File.Move(tempPath, check.ExpectedFullPath, overwrite: false);
        }
        catch (IOException) when (File.Exists(check.ExpectedFullPath)) { }
        finally { SafeDelete(tempPath); }
        return check.ExpectedFullPath;
    }

    public static string? TryResolveSafeReplayMapTargetPath(string fullBasePath, string replayMapPath)
    {
        if (string.IsNullOrWhiteSpace(fullBasePath) || string.IsNullOrWhiteSpace(replayMapPath)) return null;
        string rel = replayMapPath.Replace('/', '\\').Trim().TrimStart('\\');
        char[] invalidSeg = Path.GetInvalidFileNameChars();
        if (string.IsNullOrWhiteSpace(rel) || rel.Contains(':', StringComparison.Ordinal) ||
            rel.IndexOfAny(Path.GetInvalidPathChars()) >= 0 ||
            rel.Split('\\', StringSplitOptions.RemoveEmptyEntries).Any(seg => seg.IndexOfAny(invalidSeg) >= 0))
            return null;

        try
        {
            if (!rel.StartsWith(@"Maps\", StringComparison.OrdinalIgnoreCase)) rel = Path.Combine("Maps", rel);
            string candidate = Path.GetFullPath(Path.Combine(fullBasePath, rel));
            string allowedPrefix = Path.GetFullPath(Path.Combine(fullBasePath, "Maps")).TrimEnd('\\') + "\\";
            return candidate.StartsWith(allowedPrefix, StringComparison.OrdinalIgnoreCase) &&
                   MapExtensions.Any(e => Path.GetExtension(candidate).Equals(e, StringComparison.OrdinalIgnoreCase))
                ? candidate : null;
        }
        catch (Exception ex) when (ex is ArgumentException or NotSupportedException or PathTooLongException) { return null; }
    }

    public static string BuildSmartReplayFileName(ReplaySummaryInfo summary)
    {
        ArgumentNullException.ThrowIfNull(summary);
        string ext = Path.GetExtension(summary.FileName) is { Length: > 0 } e ? e : (summary.IsNwg ? ".nwg" : ".w3g");
        string mapPart = SanitizeFileSegment(WarcraftColorText.StripCodes(summary.MapName), 28);
        var primary = summary.Players.FirstOrDefault(p => p.IsHost) ?? summary.Players.FirstOrDefault();
        string playerPart = primary != null ? SanitizeFileSegment(WarcraftColorText.StripCodes(primary.Name), 16) : string.Empty;
        string durPart = summary.DurationMs > 0 ? $"{Math.Max(1, (int)Math.Round(summary.DurationMs / 60000.0))}m" : string.Empty;

        string[] parts = [summary.LastWriteTime.ToString("yyyy-MM-dd_HHmm", CultureInfo.InvariantCulture),
            string.IsNullOrWhiteSpace(mapPart) ? "UnknownMap" : mapPart, playerPart, durPart];
        return string.Join("_", parts.Where(p => !string.IsNullOrWhiteSpace(p))) + ext;
    }

    public static (int RenamedCount, int SkippedCount) BatchSmartRenameReplays(IEnumerable<ReplaySummaryInfo> replays)
    {
        ArgumentNullException.ThrowIfNull(replays);
        int renamed = 0, skipped = 0;
        foreach (var rep in replays)
        {
            if (rep == null || string.IsNullOrWhiteSpace(rep.FilePath) || !File.Exists(rep.FilePath) ||
                rep.FileName.StartsWith("LastReplay.", StringComparison.OrdinalIgnoreCase) ||
                Path.GetDirectoryName(rep.FilePath) is not { Length: > 0 } dir)
            { skipped++; continue; }

            string targetName = BuildSmartReplayFileName(rep);
            if (rep.FileName.Equals(targetName, StringComparison.OrdinalIgnoreCase)) { skipped++; continue; }

            try
            {
                string fullSource = Path.GetFullPath(rep.FilePath);
                MapArchiveEditor.RejectExportLinks(fullSource, allowCloudAncestors: true);
                string stem = Path.GetFileNameWithoutExtension(targetName), ext = Path.GetExtension(targetName);
                string dest = Path.GetFullPath(Path.Combine(dir, targetName));
                bool sameSlot = false;
                for (int suffix = 1; File.Exists(dest) && suffix < 200; suffix++)
                {
                    if (dest.Equals(fullSource, StringComparison.OrdinalIgnoreCase)) { sameSlot = true; break; }
                    dest = Path.GetFullPath(Path.Combine(dir, $"{stem}-{suffix}{ext}"));
                }
                if (sameSlot || dest.Equals(fullSource, StringComparison.OrdinalIgnoreCase) || File.Exists(dest)) { skipped++; continue; }
                MapArchiveEditor.RejectExportLinks(dest, allowCloudAncestors: true);
                File.Move(fullSource, dest);
                renamed++;
            }
            catch { skipped++; }
        }
        return (renamed, skipped);
    }

    public static List<ReplayChatEntry> FilterChatMessages(IEnumerable<ReplayChatEntry>? chatLog, string? keyword, bool commandsAndCodesOnly)
    {
        if (chatLog == null) return [];
        string q = keyword?.Trim() ?? string.Empty;
        return chatLog.Where(c => c != null && !string.IsNullOrWhiteSpace(c.Message)
            && (!commandsAndCodesOnly || LooksLikeCommandOrCode(c.Message))
            && (q.Length == 0 || c.Message.Contains(q, StringComparison.OrdinalIgnoreCase) || c.Sender.Contains(q, StringComparison.OrdinalIgnoreCase))).ToList();
    }

    public static bool LooksLikeCommandOrCode(string? message)
    {
        if (string.IsNullOrWhiteSpace(message)) return false;
        string m = message.Trim();
        return m[0] is '-' or '+' or '!' or '.' or '/'
            || (m.Length is >= 4 and <= 48 && CommandKeywords.Any(k => m.Contains(k, StringComparison.OrdinalIgnoreCase)))
            || (m.Length is >= 5 and <= 32 && !m.Contains(' ') && m.All(ch => char.IsLetterOrDigit(ch) || ch is '_' or '-'));
    }

    private static string SanitizeFileSegment(string? raw, int maxLen)
    {
        if (string.IsNullOrWhiteSpace(raw)) return string.Empty;
        var invalid = Path.GetInvalidFileNameChars().ToHashSet();
        var sb = new StringBuilder(raw.Length);
        foreach (char ch in raw.Trim())
        {
            if (char.IsControl(ch) || invalid.Contains(ch) || char.IsWhiteSpace(ch))
            {
                if (sb.Length > 0 && sb[^1] != '_') sb.Append('_');
            }
            else sb.Append(ch);
        }
        string cleaned = sb.ToString().Trim('_', '.', ' ');
        if (cleaned.Length <= maxLen) return cleaned;
        cleaned = cleaned[..maxLen];
        if (cleaned.Length > 0 && char.IsHighSurrogate(cleaned[^1])) cleaned = cleaned[..^1];
        return cleaned.TrimEnd('_', '.', ' ');
    }
}
