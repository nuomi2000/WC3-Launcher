namespace war3launcherWPF.Config;

public sealed class StormBreakerSettings
{
    public string NativeSmallRepair { get; set; } = "search";
    public int ControlPanelIntervalSeconds { get; set; } = 60;
    public bool DisableControlPanel { get; set; }
    public bool DisableDebugConsole { get; set; }
    public bool MemoryMonitor { get; set; }
    public bool Telemetry { get; set; }
    public string Profiler { get; set; } = "off";
    public bool MemorySafety { get; set; }

    [System.Text.Json.Serialization.JsonIgnore]
    public string? ValidationError =>
        NativeSmallRepair is not ("off" or "search" or "coalesce") ? "請選擇有效的小區塊修復模式。" :
        ControlPanelIntervalSeconds is < 5 or > 3600 ? "控制面板刷新間隔需為 5–3600 秒的整數。" :
        Profiler is not ("off" or "sampled" or "full") ? "請選擇有效的效能分析模式。" : null;

    public StormBreakerSettings Copy() => (StormBreakerSettings)MemberwiseClone();
}
