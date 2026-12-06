using System;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;
using war3launcherWPF.Config;
using war3launcherWPF.Services;
using war3launcherWPF.ViewModels;

namespace war3launcherWPF;

public partial class MemorySettingsPage : UserControl
{
    private readonly DispatcherTimer _monitorTimer;
    public event Action? BackRequested;
    public bool HasInvalidInput => Validation.GetHasError(intervalBox);

    public MemorySettingsPage()
    {
        InitializeComponent();
        _monitorTimer = new DispatcherTimer { Interval = TimeSpan.FromSeconds(3) };
        _monitorTimer.Tick += async (_, _) => await RefreshProcessMemoryAsync();
        Loaded += async (_, _) => await SyncMonitorAsync(true);
        IsVisibleChanged += async (_, e) => await SyncMonitorAsync(e.NewValue is true);
        Unloaded += (_, _) => _monitorTimer.Stop();
    }

    private async Task SyncMonitorAsync(bool active)
    {
        if (!active) { _monitorTimer.Stop(); return; }
        await RefreshProcessMemoryAsync();
        if (IsVisible && !App.IsVerifyUiMode) _monitorTimer.Start();
    }

    public async Task RefreshProcessMemoryAsync()
    {
        try
        {
            var snap = await Task.Run(() => War3ProcessMonitor.QueryRunningWar3((DataContext as MainViewModel)?.BasePath));
            if (war3MemoryStatusText != null)
            {
                string laaSuffix = !snap.IsRunning && snap.IsLargeAddressAware ? "（目錄下 War3.exe 已啟用 4GB LAA）" : "";
                war3MemoryStatusText.Text = snap.SummaryDisplay + laaSuffix;
            }
            if (war3MemoryWarningBorder != null)
                war3MemoryWarningBorder.Visibility = snap.IsHighMemoryWarning ? Visibility.Visible : Visibility.Collapsed;
        }
        catch (Exception ex)
        {
            if (war3MemoryStatusText != null)
                war3MemoryStatusText.Text = $"無法讀取魔獸記憶體狀態：{ex.Message}";
        }
    }

    private async void RefreshWar3Memory_Click(object sender, RoutedEventArgs e) => await RefreshProcessMemoryAsync();
    private void Back_Click(object sender, RoutedEventArgs e) => BackRequested?.Invoke();
    private void Defaults_Click(object sender, RoutedEventArgs e)
    {
        if (DataContext is MainViewModel model) model.StormBreaker = new StormBreakerSettings();
    }
}
