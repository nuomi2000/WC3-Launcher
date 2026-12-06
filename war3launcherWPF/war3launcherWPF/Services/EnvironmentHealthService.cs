using System.Buffers.Binary;
using System.Diagnostics;
using System.IO;
using System.Text;
using System.Text.RegularExpressions;
using Microsoft.Win32;

namespace war3launcherWPF.Services;

public sealed record HealthCheckItem(string Category, bool IsHealthy, string StatusText);
public sealed record EnvironmentHealthReport(bool AllHealthy, string SummaryLine, IReadOnlyList<HealthCheckItem> Items);

public static class EnvironmentHealthService
{
    public static EnvironmentHealthReport InspectExtended(string? basePath) => Inspect(basePath, includeExtendedChecks: true);

    public static string CheckPeMachine(string? filePath)
    {
        if (string.IsNullOrWhiteSpace(filePath) || !File.Exists(filePath)) return "Missing";
        try
        {
            using var fs = new FileStream(filePath, FileMode.Open, FileAccess.Read, FileShare.ReadWrite);
            Span<byte> mz = stackalloc byte[64], pe = stackalloc byte[6];
            if (fs.Length < 0x100 || fs.ReadAtLeast(mz, 64, false) < 64 || mz[0] != 'M' || mz[1] != 'Z') return "Invalid";
            int peOffset = BinaryPrimitives.ReadInt32LittleEndian(mz.Slice(0x3C, 4));
            if (peOffset < 0x40 || (long)peOffset + 6L > fs.Length) return "Invalid";
            fs.Position = peOffset;
            if (fs.ReadAtLeast(pe, 6, false) < 6 || pe[0] != 'P' || pe[1] != 'E' || pe[2] != 0 || pe[3] != 0) return "Invalid";
            ushort machine = BinaryPrimitives.ReadUInt16LittleEndian(pe.Slice(4, 2));
            return machine switch { 0x014C => "x86", 0x8664 => "x64", 0xAA64 => "ARM64", _ => $"0x{machine:X4}" };
        }
        catch { return "Unreadable"; }
    }

    public static EnvironmentHealthReport Inspect(string? basePath, bool includeExtendedChecks = false)
    {
        string dir = string.IsNullOrWhiteSpace(basePath) ? GameDirectory.Current : Path.GetFullPath(basePath);
        var items = new List<HealthCheckItem>();

        string war3Exe = Path.Combine(dir, "War3.exe");
        if (!File.Exists(war3Exe)) war3Exe = Path.Combine(dir, "Warcraft III.exe");
        string gameDll = Path.Combine(dir, "Game.dll");
        bool hasWar3 = File.Exists(war3Exe), hasGameDll = File.Exists(gameDll);

        string verDetail = "未找到 War3.exe / Game.dll";
        if (hasWar3 && hasGameDll)
        {
            try
            {
                var info = FileVersionInfo.GetVersionInfo(gameDll);
                string raw = !string.IsNullOrWhiteSpace(info.FileVersion)
                    ? info.FileVersion.Replace(", ", ".").Trim()
                    : $"{info.FileMajorPart}.{info.FileMinorPart}.{info.FileBuildPart}.{info.FilePrivatePart}";
                verDetail = info.FileMajorPart == 1 && info.FileMinorPart == 27 && info.FileBuildPart == 0
                    ? $"正常 · 1.27a ({raw})" : $"已偵測 · {raw}（部分內置功能僅針對 1.27a）";
            }
            catch { verDetail = "已存在（無法讀取版本字串）"; }
        }
        items.Add(new("主程式與 Game.dll", hasWar3 && hasGameDll, verDetail));

        bool isLaa = hasWar3 && War3ProcessMonitor.CheckExeLargeAddressAware(war3Exe);
        items.Add(new("4GB 大記憶體支援 (LAA)", isLaa,
            isLaa ? "已啟用（支援大型 RPG 地圖至 4 GB 位址空間）"
            : hasWar3 ? "未啟用（大型 RPG 易於 1.8 GB 閃退，可透過安裝器補齊）" : "待檢測"));

        string[] missingMpqs = new[] { "war3.mpq", "War3x.mpq", "War3Patch.mpq" }
            .Where(mpq => { string p = Path.Combine(dir, mpq); return !File.Exists(p) || new FileInfo(p).Length < 1024; }).ToArray();
        items.Add(new("核心 MPQ 資料檔", missingMpqs.Length == 0,
            missingMpqs.Length == 0 ? "完整（war3 / War3x / War3Patch）" : $"缺少或異常：{string.Join("、", missingMpqs)}"));

        string sodaMix = Path.Combine(dir, "SodaFat.mix");
        bool hasSoda = false;
        long sodaBytes = 0;
        if (File.Exists(sodaMix))
        {
            try
            {
                using var fs = new FileStream(sodaMix, FileMode.Open, FileAccess.Read, FileShare.ReadWrite);
                sodaBytes = fs.Length;
                hasSoda = sodaBytes > 64 * 1024 && fs.ReadByte() == 'M' && fs.ReadByte() == 'Z';
            }
            catch { }
        }
        bool hasDisabledSoda = !hasSoda && File.Exists(sodaMix + ".disabled");
        items.Add(new("內置核心載入器 (SodaFat.mix)", hasSoda,
            hasSoda ? $"正常（{sodaBytes / (1024.0 * 1024.0):F2} MB）"
            : hasDisabledSoda ? "目前已設為 .disabled 停用狀態" : "未偵測到 SodaFat.mix"));

        string? regInstallPath = null;
        try { using var key = Registry.CurrentUser.OpenSubKey(@"Software\Blizzard Entertainment\Warcraft III"); regInstallPath = key?.GetValue("InstallPath") as string; } catch { }
        bool regAligned = false;
        if (!string.IsNullOrWhiteSpace(regInstallPath))
            try { regAligned = Path.GetFullPath(regInstallPath).TrimEnd('\\', '/').Equals(dir.TrimEnd('\\', '/'), StringComparison.OrdinalIgnoreCase); } catch { }
        items.Add(new("登錄檔 InstallPath 指向", regAligned,
            regAligned ? "一致（與目前遊戲目錄相符）"
            : string.IsNullOrWhiteSpace(regInstallPath) ? "尚未寫入（首次透過啟動器啟動遊戲時將自動對齊）"
            : $"指向其他目錄（{regInstallPath}；啟動遊戲時將自動更新）"));

        if (includeExtendedChecks)
        {
            string sysWow64 = Environment.GetFolderPath(Environment.SpecialFolder.SystemX86);
            if (string.IsNullOrWhiteSpace(sysWow64) && !Environment.Is64BitOperatingSystem) sysWow64 = Environment.SystemDirectory;
            var missingVc = new List<string>();
            var wrongArchVc = new List<string>();
            foreach (string dll in (string[])["msvcr120.dll", "msvcp120.dll"])
            {
                string localDll = Path.Combine(dir, dll);
                string sysDll = string.IsNullOrWhiteSpace(sysWow64) ? string.Empty : Path.Combine(sysWow64, dll);
                var (path, label) = File.Exists(localDll) ? (localDll, dll)
                    : !string.IsNullOrEmpty(sysDll) && File.Exists(sysDll) ? (sysDll, $"SysWOW64\\{dll}") : (string.Empty, dll);
                if (path.Length == 0) missingVc.Add(dll);
                else if (CheckPeMachine(path) is var arch && arch != "x86") wrongArchVc.Add($"{label} ({arch}，魔獸需 32 位元 x86)");
            }
            items.Add(new("VC++ 2013 (x86) 執行期組件", missingVc.Count == 0 && wrongArchVc.Count == 0,
                wrongArchVc.Count > 0 ? $"位元架構錯誤（易導致 0xC000007B 無法啟動）：{string.Join("、", wrongArchVc)}"
                : missingVc.Count > 0 ? $"缺少 32 位元執行期組件：{string.Join("、", missingVc)}"
                : "正常（32 位元 x86 執行期組件就緒）"));

            bool usesEmbedded = SodaFatRuntime.UsesEmbeddedRuntime(dir);
            string launchRoot = usesEmbedded ? SodaFatRuntime.GetRuntimeDirectory(dir) : Path.Combine(dir, "war3launch");
            bool hasYdwe = File.Exists(Path.Combine(launchRoot, Constants.AppConstants.YDWEConfigExe));
            bool hasEver = File.Exists(Path.Combine(launchRoot, "bin", "EverConfig.cfg"));
            bool launchHealthy = usesEmbedded ? hasSoda : (hasYdwe && hasEver);
            string launchStatus = usesEmbedded
                ? !hasSoda ? (hasDisabledSoda ? "內建啟動載入器 SodaFat.mix 目前已停用（.disabled）" : "缺少或無效的 SodaFat.mix 內建啟動模組")
                  : (hasYdwe && hasEver) ? "正常（內建 SodaFat 啟動鏈與 EverConfig.cfg 已就緒）"
                  : "正常（使用 SodaFat.mix 內建啟動鏈，首次啟動遊戲時將自動解壓快取）"
                : launchHealthy ? "正常（YDWEConfig 啟動鏈與 EverConfig.cfg 完整）"
                  : $"缺少啟動元件：{(!hasYdwe ? "YDWEConfig.exe " : "")}{(!hasEver ? "EverConfig.cfg" : "")}".Trim();
            items.Add(new("啟動器引導鏈 (war3launch)", launchHealthy, launchStatus));
        }

        int okCount = items.Count(x => x.IsHealthy);
        bool allOk = okCount == items.Count;
        string summary = allOk
            ? $"環境自檢通過（{okCount}/{items.Count} 項全部正常）"
            : $"環境自檢完成（{okCount}/{items.Count} 項正常，{items.Count - okCount} 項可留意）";
        return new(allOk, summary, items);
    }

    public static string ScrubPersonalPaths(string? input)
    {
        if (string.IsNullOrEmpty(input)) return string.Empty;
        string result = input;
        string userProfile = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
        if (!string.IsNullOrWhiteSpace(userProfile))
        {
            string norm = userProfile.TrimEnd('\\', '/');
            result = result.Replace(norm, @"C:\Users\<USER>", StringComparison.OrdinalIgnoreCase)
                           .Replace(norm.Replace('\\', '/'), "C:/Users/<USER>", StringComparison.OrdinalIgnoreCase);
        }
        if (!string.IsNullOrWhiteSpace(Environment.UserName))
            result = result.Replace($@"\Users\{Environment.UserName}", @"\Users\<USER>", StringComparison.OrdinalIgnoreCase)
                           .Replace($"/Users/{Environment.UserName}", "/Users/<USER>", StringComparison.OrdinalIgnoreCase);
        return Regex.Replace(result, @"(?<=([A-Za-z]:\\Users\\|[A-Za-z]:/Users/))[^\\/\r\n\s""'<>|;；,，()（）]+", "<USER>", RegexOptions.IgnoreCase);
    }

    public static string BuildPrivacySafeDiagnosticReport(string? basePath)
    {
        string dir = string.IsNullOrWhiteSpace(basePath) ? GameDirectory.Current : Path.GetFullPath(basePath);
        var report = InspectExtended(dir);
        var sb = new StringBuilder(1536);
        sb.AppendLine("=== 魔獸爭霸 III 環境健檢與去識別化診斷摘要 ===")
          .AppendLine($"產生時間：{DateTime.Now:yyyy-MM-dd HH:mm:ss}")
          .AppendLine($"作業系統：{Environment.OSVersion} ({(Environment.Is64BitOperatingSystem ? "64-bit" : "32-bit")})")
          .AppendLine($"遊戲目錄：{ScrubPersonalPaths(dir)}")
          .AppendLine($"總體結論：{ScrubPersonalPaths(report.SummaryLine)}")
          .AppendLine()
          .AppendLine("[環境健檢項目]");
        foreach (var item in report.Items)
            sb.AppendLine($"{(item.IsHealthy ? "[正常]" : "[留意]")} {item.Category}：{ScrubPersonalPaths(item.StatusText)}");

        var crashes = CrashLogAnalyzerService.ScanCrashLogs(dir);
        sb.AppendLine();
        if (crashes.Count == 0) sb.AppendLine("[近期閃退紀錄] 無（Logs 與 Errors 內無崩潰紀錄）");
        else sb.AppendLine($"[最新閃退判讀]（共偵測 {crashes.Count} 份紀錄）").AppendLine(ScrubPersonalPaths(CrashLogAnalyzerService.FormatClipboardSummary(crashes[0])));
        return sb.ToString().TrimEnd();
    }
}
