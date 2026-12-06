using System.Globalization;
using System.IO;
using System.Text;
using System.Text.RegularExpressions;
using static war3launcherWPF.Services.SafeArchiveIo;

namespace war3launcherWPF.Services;

public sealed class CrashLogReportItem
{
    public required string FilePath { get; init; }
    public required string FileName { get; init; }
    public required string SourceKind { get; init; }
    public DateTime CrashTime { get; init; }
    public long FileSizeBytes { get; init; }
    public string ExceptionCode { get; init; } = "—";
    public string FaultModule { get; init; } = "—";
    public string MapPath { get; init; } = "—";
    public string JassLocation { get; init; } = "—";
    public required string PlainDiagnosisTitle { get; init; }
    public required string PlainDiagnosisAdvice { get; init; }
    public required string RawPreview { get; init; }

    public string CrashTimeText => CrashTime.ToString("yyyy/MM/dd HH:mm:ss", CultureInfo.InvariantCulture);
    public string SummaryLine => $"[{CrashTimeText}] {PlainDiagnosisTitle}（{FileName}）";
}

public static class CrashLogAnalyzerService
{
    private const int MaxPreviewBytes = 32 * 1024;
    private const RegexOptions RxInv = RegexOptions.CultureInvariant | RegexOptions.Compiled, RxI = RegexOptions.IgnoreCase | RxInv;

    private static readonly Regex JassDebugExceptionRegex = new(@"例外代碼：\s*(?<code>0x[0-9A-Fa-f]+)\s*(?:—|-)\s*(?<desc>[^\r\n]+)", RxInv);
    private static readonly Regex JassDebugAddrRegex = new(@"例外位址：\s*(?<addr>[^\r\n]+)", RxInv);
    private static readonly Regex JassDebugMapRegex = new(@"(?:目前地圖|地圖路徑|Map)[：:]\s*(?<map>[^\r\n]+)", RxI);
    private static readonly Regex JassFuncRegex = new(@"(?:當前函式|目前函式|定義函式|呼叫原生函式|呼叫JASS函式)[：:]\s*(?<fn>[^\r\n]+)", RxInv);
    private static readonly Regex BlizzardExceptionRegex = new(@"Exception:\s*(?<code>0x[0-9A-Fa-f]+)\s*(?:\((?<desc>[^)]+)\))?", RxI);
    private static readonly Regex BlizzardModuleRegex = new(@"(?:at\s+[0-9A-Fa-f]{4}:[0-9A-Fa-f]+|Process\s+[^\r\n]*?in\s+module\s+)(?<mod>[^\r\n]+)", RxI);
    private static readonly Regex AssetExtRegex = new(@"(?<asset>[\w\-./\\]+\.(?:mdx|mdl|blp|tga|mp3|wav|slk|w3x|w3m))\b", RxI);

    private static readonly string[] ErrorExtsRead = [".txt", ".err", ".log"], ErrorExtsClean = [".txt", ".err", ".dmp", ".log"];

    private static List<(FileInfo File, string SourceKind)> CollectCandidateFiles(string fullBase, bool includeDmp, bool swallowErrors)
    {
        var list = new List<(FileInfo, string)>();
        void ScanDir(string subDir, string pattern, string kind, string[]? allowedExts)
        {
            string dir = Path.Combine(fullBase, subDir);
            if (!Directory.Exists(dir)) return;
            try
            {
                MapArchiveEditor.RejectExportLinks(dir, allowCloudAncestors: true);
                foreach (var fi in new DirectoryInfo(dir).EnumerateFiles(pattern, SafeEnumFlat))
                    if (allowedExts == null || allowedExts.Any(ext => fi.Extension.Equals(ext, StringComparison.OrdinalIgnoreCase)))
                        list.Add((fi, kind));
            }
            catch when (swallowErrors) { }
        }
        ScanDir("Logs", "Crash-*.log", "JassDebug 崩潰追蹤", null);
        ScanDir("Errors", "*", "魔獸原生 Errors", includeDmp ? ErrorExtsClean : ErrorExtsRead);
        return list;
    }

    public static List<CrashLogReportItem> ScanCrashLogs(string? basePath, int maxItems = 100)
    {
        if (string.IsNullOrWhiteSpace(basePath) || !Directory.Exists(basePath)) return [];
        int limit = Math.Max(1, maxItems);
        var candidateFiles = CollectCandidateFiles(Path.GetFullPath(basePath), includeDmp: false, swallowErrors: true);
        if (candidateFiles.Count == 0) return [];

        // Pre-sort by filesystem LastWriteTimeUtc descending and parse only the top window.
        var toParse = candidateFiles
            .OrderByDescending(c => c.File.LastWriteTimeUtc)
            .ThenByDescending(c => c.File.Name, StringComparer.OrdinalIgnoreCase)
            .Take(Math.Min(candidateFiles.Count, Math.Max(limit * 2, limit + 32)))
            .ToArray();

        var parsed = new CrashLogReportItem?[toParse.Length];
        if (toParse.Length >= 8)
            Parallel.For(0, toParse.Length, i => parsed[i] = ParseCrashFile(toParse[i].File, toParse[i].SourceKind));
        else
            for (int i = 0; i < toParse.Length; i++) parsed[i] = ParseCrashFile(toParse[i].File, toParse[i].SourceKind);

        return parsed.Where(r => r != null).Select(r => r!)
            .OrderByDescending(r => r.CrashTime)
            .ThenByDescending(r => r.FileName, StringComparer.OrdinalIgnoreCase)
            .Take(limit).ToList();
    }

    public static CrashLogReportItem? ParseCrashFile(FileInfo fi, string sourceKind)
    {
        if (fi == null || !fi.Exists || (fi.Attributes & FileAttributes.ReparsePoint) != 0) return null;
        string rawText;
        try
        {
            using var fs = new FileStream(fi.FullName, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
            byte[] buf = new byte[(int)Math.Min(fs.Length, MaxPreviewBytes)];
            rawText = DecodeUtf8OrSystemText(buf.AsSpan(0, fs.Read(buf, 0, buf.Length)));
        }
        catch { return null; }

        var (exCode, faultModule, mapPath, jassLoc, title, advice) = AnalyzeCrashText(rawText);
        return new()
        {
            FilePath = fi.FullName, FileName = fi.Name, SourceKind = sourceKind,
            CrashTime = fi.LastWriteTime, FileSizeBytes = fi.Length,
            ExceptionCode = exCode, FaultModule = faultModule, MapPath = mapPath, JassLocation = jassLoc,
            PlainDiagnosisTitle = title, PlainDiagnosisAdvice = advice, RawPreview = rawText
        };
    }

    private sealed record DiagnosisRule(Func<string, string, string, string?> MatchTitle, string Advice);

    private static readonly DiagnosisRule[] DiagnosisRules =
    [
        new((c, _, _) => ContainsAny(c, "Not enough storage", "Out of memory", "Memory exhausted", "CBlockAllocator", "虛擬記憶體不足")
            ? "32 位元虛擬記憶體耗盡（Out of Memory）" : null,
            "魔獸爭霸 III 為 32 位元程式，大型 RPG 長時間遊玩或載入過多高清貼圖時容易觸頂。建議：1) 確認「記憶體管理」已啟用 4GB 大位址空間（LAA）與定期釋放；2) 於魔獸影像選項將材質品質調為「中」；3) 打完一場大型 RPG 後重開魔獸再進下一局。"),
        new((c, _, j) => ContainsAny(c, "0xC00000FD", "STACK_OVERFLOW", "Stack Overflow", "堆疊溢位")
            ? $"觸發器／腳本無限遞迴導致堆疊溢位{(j != "—" ? $"（觸發位置：{j}）" : "")}" : null,
            "地圖內的觸發器事件（例如受傷事件又造成傷害、單位死亡又創建同類事件）彼此循環呼叫耗盡執行緒堆疊。此為地圖腳本邏輯缺陷，建議回報地圖作者或避開觸發該連鎖技能的組合。"),
        new((c, _, j) => ContainsAny(c, "0xC0000094", "0xC000008E", "DIVIDE_BY_ZERO", "Divide by Zero", "除以零")
            ? $"地圖腳本除以零運算錯誤{(j != "—" ? $"（函式：{j}）" : "")}" : null,
            "地圖 JASS 或原生計算中出現分母為 0 的除法／取餘運算。建議檢查該英雄屬性公式或換用新版地圖。"),
        new((c, _, _) => AssetExtRegex.Match(c) is { Success: true } m && ContainsAny(c, "Failed to", "corrupt", "Unable to load", "Mdx", "Blp", "SFile", "Storm.dll")
            ? $"模型／貼圖／音效資源載入損毀（{m.Groups["asset"].Value}）" : null,
            "閃退與特定模型或貼圖資產損毀／覆寫有關。建議前往「模組與插件」執行「檢查 MPQ 資源衝突」，或暫時停用外部高清模型包後重試。"),
        new((c, _, j) => j != "—" && !c.Contains("非 JASS 語句錯誤", StringComparison.Ordinal)
            ? $"地圖 JASS／JAPI 腳本執行期崩潰（{j}）" : null,
            "閃退發生於 JASS 虛擬機執行地圖腳本期間，常見原因為傳入已銷毀的單位／特效控柄（null/dangling handle）、陣列越界或缺少地圖所需的擴充插件設定（如「平台參數模擬」或「解除地圖大小限制」）。"),
        new((_, fm, _) => ContainsAny(fm, "d3d8.dll", "d3d9.dll", "igd", "nvlddmkm", "atiumdag", "opengl32.dll")
            ? "圖形渲染層（Direct3D／OpenGL）切換或驅動異常" : null,
            "閃退發生於顯示卡渲染模組，常見於獨佔全螢幕 Alt+Tab 切換失敗或渲染器不相容。建議在「遊戲優化」改選「無邊框全螢幕」，或切換 Direct3D 9／OpenGL 啟動模式。"),
        new((c, _, _) => ContainsAny(c, "0xC0000005", "ACCESS_VIOLATION", "存取違規")
            ? "記憶體存取違規（0xC0000005 Access Violation）" : null,
            "遊戲引擎嘗試讀寫無效的記憶體位址（常見於壞模型指標、第三方 .mix/.asi 插件衝突或舊版地圖記憶體洩漏）。建議檢查外部插件組合並確認「崩潰追蹤」與「4GB 記憶體支援」已啟用。")
    ];

    public static (string ExceptionCode, string FaultModule, string MapPath, string JassLocation, string Title, string Advice)
        AnalyzeCrashText(string? text)
    {
        string content = text ?? string.Empty;
        string exCode = JassDebugExceptionRegex.Match(content) is { Success: true } jdEx
            ? $"{jdEx.Groups["code"].Value} ({jdEx.Groups["desc"].Value.Trim()})"
            : BlizzardExceptionRegex.Match(content) is { Success: true } blzEx
                ? (blzEx.Groups["desc"].Value.Trim() is { Length: > 0 } desc ? $"{blzEx.Groups["code"].Value} ({desc})" : blzEx.Groups["code"].Value)
                : "—";
        string faultMod = JassDebugAddrRegex.Match(content) is { Success: true } jdAddr ? jdAddr.Groups["addr"].Value.Trim()
            : BlizzardModuleRegex.Match(content) is { Success: true } blzMod ? blzMod.Groups["mod"].Value.Trim() : "—";
        string mapPath = JassDebugMapRegex.Match(content) is { Success: true } mapMatch ? mapMatch.Groups["map"].Value.Trim() : "—";
        string joined = string.Join(" → ", JassFuncRegex.Matches(content)
            .Select(m => m.Groups["fn"].Value.Trim()).Where(s => !string.IsNullOrWhiteSpace(s)).Distinct(StringComparer.Ordinal).Take(3));
        string jassLoc = string.IsNullOrWhiteSpace(joined) ? "—" : joined;

        foreach (var rule in DiagnosisRules)
            if (rule.MatchTitle(content, faultMod, jassLoc) is string title)
                return (exCode, faultMod, mapPath, jassLoc, title, rule.Advice);

        return (exCode, faultMod, mapPath, jassLoc, "未分類的遊戲異常終止紀錄",
            "可檢視下方原始堆疊與暫存器紀錄，或點擊「複製診斷摘要」提供給地圖／插件作者協助排查。");
    }

    public static string FormatClipboardSummary(CrashLogReportItem item)
    {
        ArgumentNullException.ThrowIfNull(item);
        var sb = new StringBuilder();
        sb.AppendLine("=== 魔獸啟動器 · 崩潰日誌白話診斷摘要 ===")
          .AppendLine($"檔案名稱：{item.FileName}（{item.SourceKind}）")
          .AppendLine($"發生時間：{item.CrashTimeText}")
          .AppendLine($"判讀結論：{item.PlainDiagnosisTitle}")
          .AppendLine($"例外代碼：{item.ExceptionCode}")
          .AppendLine($"異常模組：{item.FaultModule}");
        if (item.MapPath != "—") sb.AppendLine($"關聯地圖：{item.MapPath}");
        if (item.JassLocation != "—") sb.AppendLine($"JASS 追蹤：{item.JassLocation}");
        sb.Append($"建議處理：{item.PlainDiagnosisAdvice}");
        return sb.ToString().TrimEnd();
    }

    public static int CleanupOldCrashLogs(string? basePath, int keepNewestCount = 0)
    {
        if (string.IsNullOrWhiteSpace(basePath) || !Directory.Exists(basePath)) return 0;
        int deleted = 0;
        foreach (var (fi, _) in CollectCandidateFiles(Path.GetFullPath(basePath), includeDmp: true, swallowErrors: false)
            .OrderByDescending(c => c.File.LastWriteTimeUtc).Skip(Math.Max(0, keepNewestCount)))
        {
            try
            {
                if ((fi.Attributes & FileAttributes.ReparsePoint) != 0) continue;
                if ((fi.Attributes & FileAttributes.ReadOnly) != 0) fi.Attributes &= ~FileAttributes.ReadOnly;
                fi.Delete();
                deleted++;
            }
            catch { }
        }
        return deleted;
    }

    private static bool ContainsAny(string haystack, params string[] needles) =>
        !string.IsNullOrEmpty(haystack) && needles.Any(n => haystack.Contains(n, StringComparison.OrdinalIgnoreCase));

    internal static string DecodeUtf8OrSystemText(ReadOnlySpan<byte> bytes, int? fallbackCodePage = null)
    {
        if (bytes.IsEmpty) return string.Empty;
        if (bytes.Length >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF) bytes = bytes[3..];
        try { return new UTF8Encoding(false, throwOnInvalidBytes: true).GetString(bytes); }
        catch
        {
            try
            {
                Encoding.RegisterProvider(CodePagesEncodingProvider.Instance);
                int cp = fallbackCodePage ?? CultureInfo.CurrentCulture.TextInfo.ANSICodePage;
                if (cp <= 0) cp = CultureInfo.InstalledUICulture.TextInfo.ANSICodePage;
                if (cp > 0) return Encoding.GetEncoding(cp).GetString(bytes);
            }
            catch { }
            return Encoding.UTF8.GetString(bytes);
        }
    }
}
