using System.IO;
using war3launcherWPF.Config;
using war3launcherWPF.Services;
using war3launcherWPF.Utils;

namespace war3launcherWPF.ViewModels;

public enum FeatureScenarioPreset { Recommended = 0, SoloFull = 1, PureCompatible = 2 }

public partial class MainViewModel
{
    private readonly record struct ScenarioFlags(
        bool Cheat, bool Inv, bool Skill, bool MapHack, bool ShowUnitInfo,
        bool LimitAppPermissions, bool ShowTrade, bool FullScreenSwitcher,
        bool CrashTracking, bool MemoryOptimization, bool PlatformPlayerName, bool PlatformLocalValues);

    private static ScenarioFlags? TryGetScenarioFlags(FeatureScenarioPreset preset) => preset switch
    {
        FeatureScenarioPreset.Recommended => new(true, true, true, false, true, true, false, true, true, true, true, false),
        FeatureScenarioPreset.SoloFull => new(true, true, true, true, true, true, true, true, true, true, true, true),
        FeatureScenarioPreset.PureCompatible => new(false, false, false, false, false, true, false, true, true, true, true, false),
        _ => null
    };

    public static void ApplyScenarioPresetToConfig(AppConfig config, FeatureScenarioPreset preset)
    {
        if (config == null || TryGetScenarioFlags(preset) is not { } s) return;
        config.Cheat = s.Cheat;
        config.Inv = s.Inv;
        config.Skill = s.Skill;
        config.MapHack = s.MapHack;
        config.ShowUnitInfo = s.ShowUnitInfo;
        config.LimitAppPermissions = s.LimitAppPermissions;
        config.ShowTrade = s.ShowTrade;
        config.FullScreenSwitcher = s.FullScreenSwitcher;
        config.CrashTracking = s.CrashTracking;
        config.MemoryOptimization = s.MemoryOptimization;
        config.PlatformPlayerName = s.PlatformPlayerName;
        config.PlatformLocalValues = s.PlatformLocalValues;
    }

    public void ApplyScenarioPreset(FeatureScenarioPreset preset)
    {
        if (TryGetScenarioFlags(preset) is not { } s) return;
        CheatEnabled = s.Cheat;
        InvEnabled = s.Inv;
        SkillEnabled = s.Skill;
        MapHackEnabled = s.MapHack;
        ShowUnitInfoEnabled = s.ShowUnitInfo;
        LimitAppPermissionsEnabled = s.LimitAppPermissions;
        ShowTradeEnabled = s.ShowTrade;
        FullScreenSwitcherEnabled = s.FullScreenSwitcher;
        CrashTrackingEnabled = s.CrashTracking;
        MemoryOptimizationEnabled = s.MemoryOptimization;
        PlatformPlayerNameEnabled = s.PlatformPlayerName;
        PlatformLocalValuesEnabled = s.PlatformLocalValues;
    }

    private (int TotalCount, int ArchivedCount, string? LatestReplayName, DateTime? LatestReplayTime, string? LatestReplayPath) ScanReplayFolder()
    {
        try
        {
            string replayRoot = Path.Combine(_basePath, "Replay");
            if (!Directory.Exists(replayRoot)) return default;
            MapArchiveEditor.RejectExportLinks(replayRoot, allowCloudAncestors: true);

            string whPrefix = Path.GetFullPath(Path.Combine(replayRoot, "WHReplay")).TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar;
            var opts = new EnumerationOptions { RecurseSubdirectories = true, AttributesToSkip = FileAttributes.ReparsePoint, IgnoreInaccessible = true };

            int total = 0, archived = 0;
            FileInfo? latest = null;
            DateTime latestUtc = DateTime.MinValue;
            foreach (var f in new DirectoryInfo(replayRoot).EnumerateFiles("*", opts))
            {
                if (!f.Extension.Equals(".w3g", StringComparison.OrdinalIgnoreCase) &&
                    !f.Extension.Equals(".nwg", StringComparison.OrdinalIgnoreCase)) continue;
                total++;
                if (f.FullName.StartsWith(whPrefix, StringComparison.OrdinalIgnoreCase)) archived++;
                if (latest == null || f.LastWriteTimeUtc > latestUtc) { latest = f; latestUtc = f.LastWriteTimeUtc; }
            }
            return total == 0 || latest == null ? default : (total, archived, latest.Name, latest.LastWriteTime, latest.FullName);
        }
        catch { return default; }
    }

    public (int TotalCount, int ArchivedCount, string? LatestReplayName, DateTime? LatestReplayTime) GetReplaySummary()
    {
        var r = ScanReplayFolder();
        return (r.TotalCount, r.ArchivedCount, r.LatestReplayName, r.LatestReplayTime);
    }

    public string? GetLatestReplayPath() => ScanReplayFolder().LatestReplayPath;
    public string GetReplaySummaryText() => GetReplaySummaryAndLatestPath().SummaryText;

    public (string SummaryText, string? LatestReplayPath) GetReplaySummaryAndLatestPath()
    {
        var r = ScanReplayFolder();
        return r.TotalCount == 0
            ? ("目前尚無已保存的錄像檔案（.w3g）。", null)
            : ($"目前共 {r.TotalCount} 個錄像檔（自動歸檔 {r.ArchivedCount} 個）· 最新：{r.LatestReplayName} ({r.LatestReplayTime:yyyy-MM-dd HH:mm})", r.LatestReplayPath);
    }

    public void OpenReplayFolder()
    {
        string whReplayPath = Path.Combine(_basePath, "Replay", "WHReplay");
        OpenSafeFolder(Directory.Exists(whReplayPath) ? whReplayPath : Path.Combine(_basePath, "Replay"), "開啟錄像資料夾");
    }

    public async Task ApplyNamedProfileAsync(string profileName)
    {
        var loaded = LauncherProfileStore.LoadProfile(profileName);
        loaded.Name = ConfigValidator.NormalizePlayerName(loaded.Name);
        loaded.SharedFeatures ??= new SharedFeatureSettings();
        loaded.SharedFeatures.MigrationVersion = Math.Max(loaded.SharedFeatures.MigrationVersion, 2);
        if (loaded.SharedChat == null) SharedChatMigration.Apply(loaded, _basePath, _logger.LogWarning, importLegacy: false);
        await CommitImportedConfigAsync(loaded, $"套用方案：{profileName}", $"已套用命名設定方案: {profileName}");
    }
}
