using System.Text.Json.Serialization;

namespace war3launcherWPF.Config;
public sealed class WarcraftHelperSettings
{
    public bool UnlockFPS { get; set; } = true;
    public bool ShowFPS { get; set; } = true;
    public bool WideScreen { get; set; } = true;
    public bool AutoFullScreen { get; set; }
    public bool UnlockMapSize { get; set; } = true;
    public bool ShowHPBar { get; set; }
    public bool AutoSaveReplay { get; set; } = true;
    public bool FpsLimit { get; set; } = true;
    public int TargetFps { get; set; } = 300;
    [JsonIgnore] public string? ValidationError => TargetFps is < 20 or > 1000 ? "FPS 上限需為 20–1000 的整數。" : null;
    public WarcraftHelperSettings Copy() => (WarcraftHelperSettings)MemberwiseClone();
}
