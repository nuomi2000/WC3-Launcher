using System;
using System.IO;
using System.Windows;
using System.Windows.Controls;
using war3launcherWPF.Config;
using war3launcherWPF.ViewModels;

namespace war3launcherWPF;

public partial class GameOptimizationPage : UserControl
{
    public event Action<string>? PlayReplayRequested;
    public event Action? OpenReplayManagerRequested;
    public bool HasInvalidInput => CatalogUiHelpers.HasValidationError(this);

    public GameOptimizationPage()
    {
        InitializeComponent();
        DataContextChanged += (_, _) => RefreshCommon();
        IsVisibleChanged += (_, e) => { if (e.NewValue is true) RefreshCommon(); };
    }

    public void RefreshCommon()
    {
        if (DataContext is not MainViewModel model) return;
        model.Common.Refresh();
        var (summaryText, latestPath) = model.GetReplaySummaryAndLatestPath();
        replayStatusText.Text = summaryText;
        playLatestReplayButton.IsEnabled = latestPath != null;
    }

    public bool PlayLatestReplay()
    {
        if (DataContext is not MainViewModel model) return false;
        string? latest = model.GetLatestReplayPath();
        if (string.IsNullOrWhiteSpace(latest) || !File.Exists(latest)) return false;
        PlayReplayRequested?.Invoke(latest);
        return true;
    }

    private void PlayLatestReplay_Click(object sender, RoutedEventArgs e)
    {
        if (!PlayLatestReplay())
            WC3.SharedUI.AppDialog.Show("目前找不到可播放的錄像檔案（.w3g）。", "播放錄像");
    }

    private void PickReplay_Click(object sender, RoutedEventArgs e)
    {
        string? initialDir = DataContext is MainViewModel model ? Path.Combine(model.BasePath, "Replay") : null;
        string? file = CatalogUiHelpers.PromptOpenFile(Window.GetWindow(this), "選擇要播放的魔獸錄像",
            "魔獸爭霸 III 錄像 (*.w3g;*.nwg)|*.w3g;*.nwg|所有檔案 (*.*)|*.*", initialDir);
        if (file != null && File.Exists(file))
            PlayReplayRequested?.Invoke(file);
    }

    private void OpenReplayFolder_Click(object sender, RoutedEventArgs e) { if (DataContext is MainViewModel model) model.OpenReplayFolder(); }
    private void OpenReplayManager_Click(object sender, RoutedEventArgs e) => OpenReplayManagerRequested?.Invoke();
    private void NativeWar3OptionsExpander_Expanded(object sender, RoutedEventArgs e) => optNativeOptionsPanel?.RefreshIfClean();

    private void Defaults_Click(object sender, RoutedEventArgs e)
    {
        if (DataContext is not MainViewModel model) return;
        var d = new WfeSettings();
        model.Wfe.Graphics = d.Graphics;
        model.Wfe.FpsInLobby = d.FpsInLobby;
        model.Wfe.AdvancedFps = d.AdvancedFps;
        model.Wfe.FrameBufferUnlocked = d.FrameBufferUnlocked;
        model.Wfe.DirectX9 = d.DirectX9;
        model.Wfe.VSync = d.VSync;
        model.Wfe.UtilityWideScreenKey = d.UtilityWideScreenKey;
        model.Wfe.UtilityMouseLockKey = d.UtilityMouseLockKey;
        model.Wfe.UtilityPauseKey = d.UtilityPauseKey;
        model.Wfe = model.Wfe.Copy();
        model.WarcraftHelper = new WarcraftHelperSettings();
        model.Common.Defaults();
    }
}
