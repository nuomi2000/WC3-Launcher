using System.IO;
using war3launcherWPF.Config;

namespace war3launcherWPF.ViewModels;

public sealed class SharedFeatureViewModel : BaseViewModel
{
    private readonly Func<AppConfig> _read;
    private SharedFeatureSettings.Values _values => Settings.Resolve(_read());
    private StartupWindowSettings Window => Settings.StartupWindow ?? new() { Mode = _values.AutoFullScreen ? 1 : 0 };

    public SharedFeatureSettings Settings { get; private set; } = new();

    public SharedFeatureViewModel(Func<AppConfig> read)
    {
        _read = read;
        Refresh();
    }

    public void Load(SharedFeatureSettings? settings)
    {
        Settings = settings?.Copy() ?? new();
        Refresh();
    }

    public void Refresh() => OnPropertyChanged(string.Empty);
    public void Defaults() => Load(SharedFeatureSettings.Defaults());

    private void Change(Action<SharedFeatureSettings> change)
    {
        change(Settings);
        Settings.MigrationVersion = Math.Max(1, Settings.MigrationVersion);
        Refresh();
    }

    private void ValidateAndChange(Action<SharedFeatureSettings> change)
    {
        var candidate = Settings.Copy();
        change(candidate);
        if (candidate.ValidationError is string error) throw new InvalidDataException(error);
        Change(change);
    }

    private void ChangeWindow<T>(T current, T value, Action<StartupWindowSettings> change)
    {
        if (EqualityComparer<T>.Default.Equals(current, value)) return;
        var next = Window.Copy();
        change(next);
        if (!next.Valid) throw new InvalidDataException("請檢查啟動視窗的大小與座標。");
        Change(s => { s.StartupWindow = next; s.AutoFullScreen = next.Mode == 1; });
    }

    public bool UnlockFPS { get => _values.UnlockFPS; set => Change(s => s.UnlockFPS = value); }
    public bool ShowFPS { get => _values.ShowFPS; set => Change(s => s.ShowFPS = value); }
    public int FpsLimit { get => _values.FpsLimit; set => ValidateAndChange(s => s.FpsLimit = value); }
    public int RefreshRate { get => _values.RefreshRate; set => ValidateAndChange(s => s.RefreshRate = value); }
    public bool UnlockMapSize { get => _values.UnlockMapSize; set => Change(s => s.UnlockMapSize = value); }
    public bool MouseLock { get => _values.MouseLock; set => Change(s => s.MouseLock = value); }
    public bool DisablePause { get => _values.DisablePause; set => Change(s => s.DisablePause = value); }
    public bool AutoFullScreen { get => _values.AutoFullScreen; set => Change(s => s.AutoFullScreen = value); }
    public int StartupMode { get => Window.Mode; set => ChangeWindow(StartupMode, value, s => s.Mode = value); }
    public int WindowWidth { get => Window.Width; set => ChangeWindow(WindowWidth, value, s => s.Width = value); }
    public int WindowHeight { get => Window.Height; set => ChangeWindow(WindowHeight, value, s => s.Height = value); }
    public bool CustomPosition { get => Window.CustomPosition; set => ChangeWindow(CustomPosition, value, s => s.CustomPosition = value); }
    public int WindowX { get => Window.X; set => ChangeWindow(WindowX, value, s => s.X = value); }
    public int WindowY { get => Window.Y; set => ChangeWindow(WindowY, value, s => s.Y = value); }

    public string PreferenceStatus => Settings.IsEmpty
        ? "沿用原有設定與功能優先順序；修改後改由共用選項控制。"
        : "已使用共用選項；原有設定保留作為舊版偏好。";
}
