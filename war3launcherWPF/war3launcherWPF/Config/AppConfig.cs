using System.Text.Json.Serialization;

namespace war3launcherWPF.Config;

public class AppConfig
{
    public string? Name { get; set; }
    public bool Cheat { get; set; }
    public bool LegacyExtensionLoading { get; set; }
    public WfeSettings Wfe { get; set; } = new();
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public SharedFeatureSettings? SharedFeatures { get; set; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public SharedChatSettings? SharedChat { get; set; }
    public bool Inv { get; set; }
    public bool Skill { get; set; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)] public bool SmartCastProbe { get; set; }
    public bool MapHack { get; set; }
    public MapRevealSettings MapReveal { get; set; } = new();
    public bool ShowUnitInfo { get; set; }
    public bool PlatformPlayerName { get; set; } = true;
    public bool PlatformLocalValues { get; set; }
    public bool LimitAppPermissions { get; set; } = true;
    public bool ShowTrade { get; set; }
    public bool FullScreenSwitcher { get; set; }
    public bool CrashTracking { get; set; }
    public bool MemoryOptimization { get; set; }
    public StormBreakerSettings StormBreaker { get; set; } = new();
    public PlatformSimulationSettings PlatformSimulation { get; set; } = new();
    public TradeDisplaySettings TradeDisplay { get; set; } = new();
    public FullScreenSettings Fullscreen { get; set; } = new();
    public WarcraftHelperSettings WarcraftHelper { get; set; } = new();
    public UnitInfoSettings UnitInfo { get; set; } = new();
    public HotkeySettings Hotkeys { get; set; } = new();
    public string? Mode { get; set; }
    public string? FontOption { get; set; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)] public bool MinimizeToTray { get; set; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)] public bool AutoConvertScreenshotsToPng { get; set; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)] public bool AutoCopyScreenshotsToClipboard { get; set; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)] public bool AutoBackupRpgSaves { get; set; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)] public bool LanBroadcastEnhance { get; set; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public List<string>? LanPeerIps { get; set; }

    private string? _reloadSettingsKey;
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public string? ReloadSettingsKey
    {
        get => _reloadSettingsKey;
        set => _reloadSettingsKey = string.IsNullOrWhiteSpace(value) ? null : value.Trim();
    }

    public AppConfig Copy()
    {
        var copy = (AppConfig)MemberwiseClone();
        copy.Wfe = (Wfe ?? new()).Copy();
        copy.SharedFeatures = SharedFeatures?.Copy();
        copy.SharedChat = SharedChat?.Copy();
        copy.MapReveal = (MapReveal ?? new()).Copy();
        copy.StormBreaker = (StormBreaker ?? new()).Copy();
        copy.PlatformSimulation = (PlatformSimulation ?? new()).Copy();
        copy.TradeDisplay = (TradeDisplay ?? new()).Copy();
        copy.Fullscreen = (Fullscreen ?? new()).Copy();
        copy.WarcraftHelper = (WarcraftHelper ?? new()).Copy();
        copy.UnitInfo = (UnitInfo ?? new()).Copy();
        copy.Hotkeys = (Hotkeys ?? new()).Copy();
        copy.LanPeerIps = LanPeerIps == null ? null : new List<string>(LanPeerIps);
        return copy;
    }
}
