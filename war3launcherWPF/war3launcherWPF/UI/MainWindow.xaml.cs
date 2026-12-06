using System;
using System.Linq;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Input;
using war3launcherWPF.Services;
using war3launcherWPF.Services.Interfaces;
using war3launcherWPF.UI;
using war3launcherWPF.Utils;
using war3launcherWPF.ViewModels;

namespace war3launcherWPF;

public partial class MainWindow : Window
{
    private MainViewModel? _viewModel;
    private ILogger? _logger;
    private Task? _initializationTask;
    private bool _isClosed;
    private MapManager? _mapPage;
    private ModsViewer? _modsPage;
    private ChatPage? _chatPage;
    private FontFixPage? _fontFixPage;
    private AdvancedSettingsPage? _advancedPage;
    private MemorySettingsPage? _memoryPage;
    private WfeSettingsPage? _wfePage;
    private GameOptimizationPage? _optimizationPage;
    private UnitInfoSettingsPage? _unitInfoPage;
    private HotkeySettingsPage? _hotkeyPage;
    private CameraSettingsPage? _cameraPage;
    private GameFeatureSettingsPage? _platformPage, _tradePage, _fullscreenPage, _mapRevealPage;
    private ReplayManagerPage? _replaysPage;
    private ScreenshotManagerPage? _screenshotsPage;
    private RpgSaveManagerPage? _rpgSavesPage;
    private LanAssistantPage? _lanAssistantPage;

    internal enum LauncherPage { Settings, Maps, Mods, Chat, FontFix, Advanced, Memory, Optimization, UnitInfo, Hotkeys, Platform, Trade, Fullscreen, MapReveal, Wfe, Camera, Replays, Screenshots, RpgSaves, LanAssistant }
    private LauncherPage _cameraReturnPage = LauncherPage.Settings;
    private bool _liveReloadReady;
    private System.Windows.Threading.DispatcherTimer? _liveReloadTimer;
    private System.Windows.Threading.DispatcherTimer? _war3MemTimer;
    private System.Windows.Threading.DispatcherTimer? _war3BgGuardTimer;
    private IDisposable? _screenshotAutoWatcher;
    private string? _screenshotWatchedBasePath;
    private RpgSaveAutoBackupWatcher? _rpgSaveAutoWatcher;
    private string? _rpgSaveWatchedBasePath;
    private SystemTrayIcon? _trayIcon;

    internal bool IsHiddenToTray => _trayIcon?.IsInTray == true;
    internal System.Windows.Controls.ContextMenu? TrayContextMenu => _trayIcon?.Menu;

    public Func<string?>? SelectConfigExportPath { get; set; }
    public Func<string?>? SelectConfigImportPath { get; set; }
    public Func<string?>? SelectDiagnosticExportPath { get; set; }

    public const string LimitPermissionsWarning =
        "確定要關閉「限制權限」嗎？\n\n" +
        "關閉後，遊戲會以與啟動器相同的權限（通常為系統管理員）執行。這代表：\n\n" +
        "• 地圖腳本、外掛模組或被竄改的遊戲檔案可取得管理員權限，能修改系統檔案、登錄檔或安裝惡意程式。\n" +
        "• 遊戲建立的檔案（錄像、存檔、設定）可能變成一般帳戶無法修改。\n" +
        "• 拖放檔案、輸入法等與其他程式的互動可能異常。\n\n" +
        "除非遇到必須以管理員權限才能解決的問題，否則強烈建議保持開啟。";

    public MainWindow()
    {
        InitializeComponent();
        IsVisibleChanged += (_, _) => SyncWar3MemoryBadgeTimerState();
        RefreshLauncherProfilesCombo();
    }

    private async Task InitializeAsync()
    {
        _logger = ServiceContainer.Logger;
        string basePath;
        try { basePath = await ServiceContainer.WarcraftService.GetInstallPathAsync(); }
        catch { basePath = GameDirectory.Current; }
        if (_isClosed) return;

        _viewModel = new MainViewModel(ServiceContainer.RadminService, ServiceContainer.ConfigService, ServiceContainer.WarcraftService, _logger, basePath);
        DataContext = _viewModel;
        await _viewModel.Initialization;
        if (_isClosed) return;

        _viewModel.SharedSettingsSaved += SyncScreenshotAutoWatcher;
        _viewModel.SharedSettingsSaved += SyncRpgSaveAutoWatcher;
        RefreshLauncherProfilesCombo();
        if (App.IsVerifyUiMode) return;

        bool war3RunningAtStartup = await Task.Run(() => War3ProcessMonitor.QueryRunningWar3(basePath).IsRunning);
        if (_isClosed) return;
        if (!war3RunningAtStartup)
        {
            try
            {
                if (ModProfileStore.HasPendingTemporaryRestore(basePath))
                    await Task.Run(() => ModProfileStore.RestoreTemporaryIfAny(basePath));
            }
            catch { }
            try
            {
                if (MainViewModel.HasPendingLaunchSessionRestore(basePath) &&
                    await MainViewModel.RestorePendingLaunchSessionAsync(basePath, ServiceContainer.WarcraftService) &&
                    !_isClosed)
                    await _viewModel.ReloadConfigFromDiskAsync();
            }
            catch { }
        }
        if (_isClosed) return;
        SyncScreenshotAutoWatcher();
        SyncRpgSaveAutoWatcher();
        StartWar3MemoryBadgeTimer();
        await InitializeBackgroundToolsAsync();
    }

    private async Task InitializeBackgroundToolsAsync()
    {
        if (_isClosed || App.IsVerifyUiMode || _viewModel == null) return;
        try { await EnsureFontFixPageCreated().EnsureBackgroundInitializedAsync(this); }
        catch (Exception ex) { _logger?.LogWarning($"背景啟用疊字修復服務未完成：{ex.Message}"); }
        if (_isClosed) return;
        try { await EnsureChatPageCreated().EnsureBackgroundInitializedAsync(this); }
        catch (Exception ex) { _logger?.LogWarning($"背景啟用快捷發話熱鍵未完成：{ex.Message}"); }
    }

    private async void MainWindow_Loaded(object sender, RoutedEventArgs e)
    {
        try
        {
            if (!App.IsVerifyUiMode) { Topmost = true; Topmost = false; }
            await (_initializationTask ??= InitializeAsync());
            string? mapArgument = Environment.GetCommandLineArgs().Skip(1).FirstOrDefault(arg =>
                System.IO.File.Exists(arg) && new[] { ".w3x", ".w3m", ".w3n", ".mpq" }.Contains(System.IO.Path.GetExtension(arg).ToLowerInvariant()));
            if (mapArgument != null) { ShowPage(LauncherPage.Maps); await _mapPage!.OpenEditorAsync(mapArgument); }
            SetupLiveReloadHandlers();
        }
        catch (Exception ex)
        {
            try { _logger?.LogError("主視窗載入時發生錯誤", ex); } catch { }
        }
    }

    public async Task OpenMapInEditorFromExternalAsync(string mapArgument)
    {
        if (_isClosed || string.IsNullOrWhiteSpace(mapArgument) || !System.IO.File.Exists(mapArgument)) return;
        try
        {
            await (_initializationTask ??= InitializeAsync());
            if (_isClosed) return;
            ShowPage(LauncherPage.Maps);
            if (_mapPage != null) await _mapPage.OpenEditorAsync(mapArgument);
        }
        catch (Exception ex) { _logger?.LogError("由外部參數開啟地圖失敗", ex); }
    }

    protected override void OnClosing(System.ComponentModel.CancelEventArgs e)
    {
        if (_mapPage?.CanClose() == false) e.Cancel = true;
        base.OnClosing(e);
    }

    protected override void OnPropertyChanged(DependencyPropertyChangedEventArgs e)
    {
        base.OnPropertyChanged(e);
        if (e.Property == WindowStateProperty) SyncWar3MemoryBadgeTimerState();
    }

    protected override void OnStateChanged(EventArgs e)
    {
        base.OnStateChanged(e);
        if (!_isClosed && WindowState == WindowState.Minimized && _viewModel?.MinimizeToTray == true) HideToTray();
        SyncWar3MemoryBadgeTimerState();
    }

    internal SystemTrayIcon EnsureTrayIcon()
    {
        if (_trayIcon != null) return _trayIcon;
        _trayIcon = new SystemTrayIcon(this, Title);
        _trayIcon.RestoreRequested += RestoreFromTray;
        _trayIcon.LaunchGameRequested += () => button1_Click(this, new RoutedEventArgs());
        _trayIcon.LaunchMapRequested += LaunchMapFromManager;
        _trayIcon.ApplyScenarioRequested += preset =>
        {
            ApplyScenarioPresetWithRefresh(preset);
            if (_viewModel is { IsLoading: false }) UiTask.Run(() => _viewModel.SaveConfigAsync(), "套用系統匣情境設定");
        };
        _trayIcon.ApplyNamedProfileRequested += name => UiTask.Run(() => ApplyNamedProfileWithUiRefreshAsync(name, showDialog: false), "套用系統匣設定方案");
        _trayIcon.OpenQuickFolderRequested += key =>
        {
            switch (key)
            {
                case "Game" when _viewModel != null:
                    try { MapArchiveEditor.RejectExportLinks(_viewModel.BasePath, allowCloudAncestors: true); MapArchiveEditor.OpenDirectoryInExplorer(_viewModel.BasePath); }
                    catch (Exception ex) { ErrorHandler.HandleException(ex, "開啟遊戲根目錄"); }
                    break;
                case "Maps": _viewModel?.OpenMapsFolder(); break;
                case "Screenshots": _viewModel?.OpenScreenshotsFolder(); break;
                case "Replays": _viewModel?.OpenReplayFolder(); break;
            }
        };
        _trayIcon.ExitRequested += Close;
        return _trayIcon;
    }

    public void HideToTray()
    {
        if (_isClosed) return;
        EnsureTrayIcon().ShowInTray();
        ShowInTaskbar = false;
        if (IsLoaded) Hide();
        SyncWar3MemoryBadgeTimerState();
    }

    public void RestoreFromTray()
    {
        if (_isClosed) return;
        _trayIcon?.HideFromTray();
        ShowInTaskbar = true;
        if (IsLoaded)
        {
            Show();
            if (WindowState == WindowState.Minimized) WindowState = WindowState.Normal;
            Activate();
        }
        else if (WindowState == WindowState.Minimized)
        {
            WindowState = WindowState.Normal;
        }
        SyncWar3MemoryBadgeTimerState();
    }

    protected override void OnClosed(EventArgs e)
    {
        _isClosed = true;
        _liveReloadReady = false;
        _liveReloadTimer?.Stop();
        _war3MemTimer?.Stop();
        _war3BgGuardTimer?.Stop();
        if (_viewModel != null)
        {
            _viewModel.SharedSettingsSaved -= SyncScreenshotAutoWatcher;
            _viewModel.SharedSettingsSaved -= SyncRpgSaveAutoWatcher;
        }
        _screenshotAutoWatcher?.Dispose(); _screenshotAutoWatcher = null;
        _rpgSaveAutoWatcher?.Dispose(); _rpgSaveAutoWatcher = null;
        _screenshotsPage?.Dispose();
        _trayIcon?.Dispose();
        _chatPage?.Dispose();
        _mapPage?.Dispose();
        _fontFixPage?.Dispose();
        KeyboardHookManager.Stop();
        _logger?.LogInformation("主視窗關閉");
        base.OnClosed(e);
    }

    private bool ConfirmAdvancedUnsavedBeforeLaunch(string launchPrompt)
    {
        if (_advancedPage?.HasUnsavedChanges == true &&
            WC3.SharedUI.ConfirmationDialog.Ask(this, "進階設定尚未保存", launchPrompt, "保存並啟動", "不保存直接啟動"))
            return _advancedPage.TrySave();
        return true;
    }

    private async Task RefreshChildPagesAfterConfigLoadAsync()
    {
        if (_advancedPage != null) await _advancedPage.LoadSettingsAsync();
        if (_isClosed) return;
        _hotkeyPage?.RefreshOverview();
        _optimizationPage?.RefreshCommon();
        _wfePage?.RefreshExternalState();
        war3OptionsPanel?.Reload();
        if (_lanAssistantPage != null) await _lanAssistantPage.RefreshDiagnosticsAsync();
    }

    private async Task RunWithConfigReloadLockAsync(Func<Task> action, Action<Exception>? onError = null)
    {
        if (_viewModel == null || _viewModel.IsLoading) return;
        _viewModel.IsLoading = true;
        try { await action(); }
        catch (Exception ex) { onError?.Invoke(ex); }
        finally { _liveReloadTimer?.Stop(); _viewModel.IsLoading = false; }
    }

    private void button1_Click(object sender, RoutedEventArgs e)
    {
        if (_viewModel == null || !ValidateOptimizationInput()) return;
        if (!ConfirmAdvancedUnsavedBeforeLaunch("「進階設定」頁面有尚未保存的修改。是否在啟動遊戲前先保存進階設定？")) return;
        UiTask.Run(() => _viewModel.StartGameAsync(), "啟動遊戲");
    }

    private void Settings_Click(object sender, RoutedEventArgs e) => ShowPage(LauncherPage.Settings);
    private void button2_Click(object sender, RoutedEventArgs e) => ShowPage(LauncherPage.Chat);
    private void button3_Click(object sender, RoutedEventArgs e) => ShowPage(LauncherPage.FontFix);
    private void button4_Click(object sender, RoutedEventArgs e) => ShowPage(LauncherPage.Advanced);
    private void button5_Click(object sender, RoutedEventArgs e) { if (_viewModel != null && ValidateOptimizationInput()) UiTask.Run(() => _viewModel.SaveConfigAsync(), "儲存設定"); }
    private void button7_Click(object sender, RoutedEventArgs e) => ShowPage(LauncherPage.Maps);
    private void button8_Click(object sender, RoutedEventArgs e) => ShowPage(LauncherPage.Mods);
    private void button9_Click(object sender, RoutedEventArgs e) => _viewModel?.OpenCreatorProfile();
    private void button11_Click(object sender, RoutedEventArgs e) => _viewModel?.OpenExtensionsFolder();
    private void button12_Click(object sender, RoutedEventArgs e) => _viewModel?.OpenMapsFolder();
    private void OpenLogs_Click(object sender, RoutedEventArgs e) => _viewModel?.OpenLogsFolder();
    private void WfeSettings_Click(object sender, RoutedEventArgs e) => ShowPage(LauncherPage.Wfe);
    private void MemorySettings_Click(object sender, RoutedEventArgs e) => ShowPage(LauncherPage.Memory);
    private void PlatformSettings_Click(object sender, RoutedEventArgs e) => ShowPage(LauncherPage.Platform);
    private void TradeSettings_Click(object sender, RoutedEventArgs e) => ShowPage(LauncherPage.Trade);
    private void FullscreenSettings_Click(object sender, RoutedEventArgs e) => ShowPage(LauncherPage.Fullscreen);
    private void MapRevealSettings_Click(object sender, RoutedEventArgs e) => ShowPage(LauncherPage.MapReveal);
    private void UnitInfoSettings_Click(object sender, RoutedEventArgs e) => ShowPage(LauncherPage.UnitInfo);
    private void HotkeySettings_Click(object sender, RoutedEventArgs e) => ShowPage(LauncherPage.Hotkeys);
    private void HotkeyOverview_Click(object sender, RoutedEventArgs e) { ShowPage(LauncherPage.Hotkeys); _hotkeyPage?.OpenTab(2); }
    private void Optimization_Click(object sender, RoutedEventArgs e) => ShowPage(LauncherPage.Optimization);
    private void Replays_Click(object sender, RoutedEventArgs e) => ShowPage(LauncherPage.Replays);
    private void Screenshots_Click(object sender, RoutedEventArgs e) => ShowPage(LauncherPage.Screenshots);
    private void RpgSaves_Click(object sender, RoutedEventArgs e) => ShowPage(LauncherPage.RpgSaves);
    private void LanAssistant_Click(object sender, RoutedEventArgs e) => ShowPage(LauncherPage.LanAssistant);

    private async void button6_Click(object sender, RoutedEventArgs e)
    {
        if (_viewModel == null || _viewModel.IsLoading) return;
        if (!WC3.SharedUI.ConfirmationDialog.Ask(this, "重置設定？",
            "將恢復玩家名稱、遊戲選項、進階設定與插件開關的預設值。\nJASS 偵錯插件仍會保持關閉。\n\n地圖、存檔與已安裝的模組檔案不會刪除。", "重置設定", "保留設定")) return;
        await RunWithConfigReloadLockAsync(async () =>
        {
            await _viewModel.RestoreConfigAsync();
            if (!_isClosed) await RefreshChildPagesAfterConfigLoadAsync();
        }, ex => { if (!_isClosed) ErrorHandler.HandleException(ex, "重置設定"); });
    }

    private static void SyncKeyboardHookState(bool? invRemap = null, bool? smartCast = null)
    {
        if (invRemap.HasValue) KeyboardHookManager.IsInventoryRemappingEnabled = invRemap.Value;
        if (smartCast.HasValue) KeyboardHookManager.IsSmartCastEnabled = smartCast.Value;
        if (KeyboardHookManager.IsInventoryRemappingEnabled || KeyboardHookManager.IsSmartCastEnabled) KeyboardHookManager.Start();
        else KeyboardHookManager.Stop();
    }

    private void CheckBox2_Checked(object sender, RoutedEventArgs e) => SyncKeyboardHookState(invRemap: true);
    private void CheckBox2_Unchecked(object sender, RoutedEventArgs e) => SyncKeyboardHookState(invRemap: false);
    private void CheckBox3_Checked(object sender, RoutedEventArgs e) => SyncKeyboardHookState(smartCast: true);
    private void CheckBox3_Unchecked(object sender, RoutedEventArgs e) => SyncKeyboardHookState(smartCast: false);

    private void HideToTray_Click(object sender, RoutedEventArgs e) => HideToTray();
    private void Minimize_Click(object sender, RoutedEventArgs e) { if (_viewModel?.MinimizeToTray == true) HideToTray(); else WindowState = WindowState.Minimized; }
    private void btnClose_Click(object sender, RoutedEventArgs e) => Close();

    private void Label_MouseDown(object sender, MouseButtonEventArgs e)
    {
        if (e.LeftButton == MouseButtonState.Pressed) { try { DragMove(); } catch (InvalidOperationException) { } }
    }

    private void TextBox_GotFocus(object sender, RoutedEventArgs e)
    {
        if (sender is System.Windows.Controls.TextBox textBox && textBox.Text == "填入ID") textBox.Text = string.Empty;
    }

    private void TextBox_LostFocus(object sender, RoutedEventArgs e)
    {
        if (sender is not System.Windows.Controls.TextBox textBox) return;
        if (string.IsNullOrWhiteSpace(textBox.Text)) textBox.Text = "填入ID";
        else if (textBox.Text != "填入ID") ScheduleLiveReload(textBox);
    }

    private void ShowFeatureInfo_Click(object sender, RoutedEventArgs e)
    {
        if (sender is not System.Windows.Controls.Button { Tag: string featureName }) return;
        try { new FeatureInfoWindow(featureName) { Owner = this }.ShowDialog(); }
        catch (Exception ex) { _logger?.LogError($"顯示功能介紹時發生錯誤: {featureName}", ex); }
    }

    private void LimitPermissions_Click(object sender, RoutedEventArgs e)
    {
        if (sender is not System.Windows.Controls.CheckBox { IsChecked: false }) return;
        if (WC3.SharedUI.AppDialog.Show(this, LimitPermissionsWarning, "關閉限制權限", MessageBoxButton.YesNo, MessageBoxImage.Warning) != MessageBoxResult.Yes && _viewModel != null)
            _viewModel.LimitAppPermissionsEnabled = true;
    }

    private void ApplyScenarioPresetWithRefresh(FeatureScenarioPreset preset)
    {
        if (_viewModel == null || _viewModel.IsLoading) return;
        _viewModel.ApplyScenarioPreset(preset);
        _hotkeyPage?.RefreshOverview();
        _optimizationPage?.RefreshCommon();
        ScheduleLiveReload(null);
    }

    private void PresetRecommended_Click(object sender, RoutedEventArgs e) => ApplyScenarioPresetWithRefresh(FeatureScenarioPreset.Recommended);
    private void PresetSoloRpg_Click(object sender, RoutedEventArgs e) => ApplyScenarioPresetWithRefresh(FeatureScenarioPreset.SoloFull);
    private void PresetPure_Click(object sender, RoutedEventArgs e) => ApplyScenarioPresetWithRefresh(FeatureScenarioPreset.PureCompatible);

    private async Task RunExportFlowAsync(Func<string?> pathPicker, Func<string, Task> exporter, string successPrefix, string successTitle, string errorTitle)
    {
        string? path = pathPicker();
        if (string.IsNullOrWhiteSpace(path)) return;
        try
        {
            await exporter(path);
            if (!_isClosed) WC3.SharedUI.AppDialog.Show(this, $"{successPrefix}\n{path}", successTitle, MessageBoxButton.OK, MessageBoxImage.Information);
        }
        catch (Exception ex)
        {
            _logger?.LogError($"{errorTitle}失敗", ex);
            if (!_isClosed) WC3.SharedUI.AppDialog.Show(this, $"{errorTitle}失敗：\n{ex.Message}", errorTitle, MessageBoxButton.OK, MessageBoxImage.Warning);
        }
    }

    private async void ExportDiag_Click(object sender, RoutedEventArgs e)
    {
        if (_viewModel == null || _viewModel.IsLoading) return;
        await RunExportFlowAsync(
            () => SelectDiagnosticExportPath != null ? SelectDiagnosticExportPath() : CatalogUiHelpers.PromptSaveFile(this, "匯出魔獸啟動器診斷報告包", "ZIP 診斷壓縮包 (*.zip)|*.zip", $"wc3-diagnostic-{DateTime.Now:yyyyMMdd-HHmmss}.zip"),
            p => _viewModel.ExportDiagnosticBundleAsync(p),
            "已成功匯出診斷報告包：", "匯出診斷包成功", "匯出診斷包");
    }

    private async void ExportConfig_Click(object sender, RoutedEventArgs e)
    {
        if (_viewModel == null || _viewModel.IsLoading || !ValidateOptimizationInput()) return;
        await RunExportFlowAsync(
            () => SelectConfigExportPath != null ? SelectConfigExportPath() : CatalogUiHelpers.PromptSaveFile(this, "匯出魔獸啟動器設定備份", "JSON 設定備份 (*.json)|*.json", $"war3launcher-config-{DateTime.Now:yyyyMMdd}.json"),
            p => _viewModel.ExportConfigToFileAsync(p),
            "已成功將完整啟動器設定匯出至：", "匯出設定成功", "匯出設定");
    }

    private async void ImportConfig_Click(object sender, RoutedEventArgs e)
    {
        if (_viewModel == null || _viewModel.IsLoading) return;
        string? path = SelectConfigImportPath != null
            ? SelectConfigImportPath()
            : CatalogUiHelpers.PromptOpenFile(this, "選擇要匯入的魔獸啟動器設定備份", "JSON 設定備份 (*.json)|*.json");
        if (string.IsNullOrWhiteSpace(path)) return;

        await RunWithConfigReloadLockAsync(async () =>
        {
            await _viewModel.ImportConfigFromFileAsync(path);
            if (_isClosed) return;
            await RefreshChildPagesAfterConfigLoadAsync();
            if (!_isClosed) WC3.SharedUI.AppDialog.Show(this, $"已成功匯入並套用啟動器設定：\n{path}", "匯入設定成功", MessageBoxButton.OK, MessageBoxImage.Information);
        }, ex =>
        {
            _logger?.LogError("匯入設定失敗", ex);
            if (!_isClosed) WC3.SharedUI.AppDialog.Show(this, $"匯入設定失敗：\n{ex.Message}", "匯入設定", MessageBoxButton.OK, MessageBoxImage.Warning);
        });
    }

    private void SyncWatcher<T>(ref T? watcher, ref string? watchedBasePath, bool enabled, Func<string, T?> factory) where T : class, IDisposable
    {
        if (_isClosed || App.IsVerifyUiMode || _viewModel == null || !enabled)
        {
            watcher?.Dispose();
            watcher = null;
            watchedBasePath = null;
            return;
        }
        if (watcher != null && string.Equals(watchedBasePath, _viewModel.BasePath, StringComparison.OrdinalIgnoreCase)) return;
        watcher?.Dispose();
        watchedBasePath = _viewModel.BasePath;
        watcher = factory(_viewModel.BasePath);
    }

    private void SyncScreenshotAutoWatcher() =>
        SyncWatcher(ref _screenshotAutoWatcher, ref _screenshotWatchedBasePath, _viewModel?.AutoConvertScreenshotsToPng == true,
            basePath => ScreenshotService.StartAutoConvertWatcher(basePath, OnAutoScreenshotConverted));

    private void OnAutoScreenshotConverted(string pngPath)
    {
        if (_isClosed) return;
        System.Windows.Media.Imaging.BitmapSource? decoded = null;
        if (_viewModel?.AutoCopyScreenshotsToClipboard == true)
        {
            try { decoded = ScreenshotService.DecodeImage(pngPath); } catch { }
        }
        Dispatcher.BeginInvoke(async () =>
        {
            try
            {
                if (_isClosed) return;
                if (decoded != null && _viewModel?.AutoCopyScreenshotsToClipboard == true)
                {
                    for (int attempt = 0; attempt < 3; attempt++)
                    {
                        try { Clipboard.SetImage(decoded); break; }
                        catch (System.Runtime.InteropServices.COMException) when (attempt < 2) { await Task.Delay(60); }
                        catch { break; }
                    }
                }
                if (!_isClosed && _screenshotsPage is { IsVisible: true })
                    await _screenshotsPage.RefreshScreenshotsAsync();
            }
            catch (Exception ex) { _logger?.LogWarning($"處理自動截圖後續作業失敗：{ex.Message}"); }
        });
    }

    private void SyncRpgSaveAutoWatcher() =>
        SyncWatcher(ref _rpgSaveAutoWatcher, ref _rpgSaveWatchedBasePath, _viewModel?.AutoBackupRpgSaves == true,
            basePath => new RpgSaveAutoBackupWatcher(basePath, maxRetainedAutoSnapshots: 15, deferInitialFingerprint: true));

    private async Task OnProfileBundleImportedAsync()
    {
        if (_isClosed || _viewModel == null) return;
        await RunWithConfigReloadLockAsync(async () =>
        {
            await _viewModel.ReloadAndSyncImportedConfigAsync();
            if (_isClosed) return;
            await RefreshChildPagesAfterConfigLoadAsync();
            if (_isClosed) return;
            RefreshLauncherProfilesCombo();
            if (_modsPage != null) await _modsPage.RefreshFilesAndProfilesAsync();
            if (_isClosed) return;
            if (_mapPage?.DataContext is MapManagerViewModel mapVm && mapVm.RefreshListCommand.CanExecute(null))
                mapVm.RefreshListCommand.Execute(null);
            _fontFixPage?.ReloadFromDisk();
            if (_rpgSavesPage != null) await _rpgSavesPage.RefreshAsync();
            if (_isClosed) return;
            _trayIcon?.RebuildMenu();
            SyncScreenshotAutoWatcher();
            SyncRpgSaveAutoWatcher();
        });
    }

    private bool _wasWar3Running;
    private bool _memBadgeInFlight;
    private bool _pendingUiBadgeRefresh;
    private int _lastHighMemAlertPid = -1;

    [System.Runtime.InteropServices.DllImport("user32.dll", CharSet = System.Runtime.InteropServices.CharSet.Unicode)]
    private static extern nint FindWindowW(string? lpClassName, string? lpWindowName);

    private static readonly System.Windows.Media.SolidColorBrush s_highMemBg = CatalogUiHelpers.FreezeRgb(0xFF, 0xF4, 0xE5);
    private static readonly System.Windows.Media.SolidColorBrush s_highMemBorder = CatalogUiHelpers.FreezeRgb(0xF5, 0xC2, 0x7A);
    private static readonly System.Windows.Media.SolidColorBrush s_highMemFg = CatalogUiHelpers.FreezeRgb(0x9A, 0x56, 0x00);
    private static readonly System.Windows.Media.SolidColorBrush s_normalMemBg = CatalogUiHelpers.FreezeRgb(0xEA, 0xF3, 0xFF);
    private static readonly System.Windows.Media.SolidColorBrush s_normalMemBorder = CatalogUiHelpers.FreezeRgb(0xB8, 0xD4, 0xFF);
    private static readonly System.Windows.Media.SolidColorBrush s_normalMemFg = CatalogUiHelpers.FreezeRgb(0x1B, 0x5E, 0xBE);

    private Func<bool>? _isVisibleOverrideForTesting;
    private Action? _war3MemRefreshHookForTesting;
    private Func<string, War3ProcessSnapshot>? _war3SnapshotProviderForTesting;
    private Action<string, string>? _highMemBalloonOverrideForTesting;
    private Func<bool>? _hasAnyWar3WindowOverrideForTesting;
    internal bool IsWar3MemoryBadgeTimerRunning => _war3MemTimer?.IsEnabled == true;
    internal bool IsWar3BackgroundGuardTimerRunning => _war3BgGuardTimer?.IsEnabled == true;
    private bool IsWindowCurrentlyVisible => _isVisibleOverrideForTesting?.Invoke() ?? IsVisible;
    private bool HasAnyWar3Window() => _hasAnyWar3WindowOverrideForTesting?.Invoke() ?? (FindWindowW("Warcraft III", null) != 0);

    internal static bool ShouldPauseWar3MemoryBadgeTimer(bool isClosed, WindowState windowState, bool isHiddenToTray, bool isVisible) =>
        isClosed || windowState == WindowState.Minimized || isHiddenToTray || !isVisible;

    internal void StartWar3MemoryBadgeTimerForTesting(Func<bool> isVisibleOverride, Action onRefresh)
    {
        _isVisibleOverrideForTesting = isVisibleOverride;
        _war3MemRefreshHookForTesting = onRefresh;
        StartWar3MemoryBadgeTimer();
    }

    internal void ConfigureWar3GuardForTesting(
        MainViewModel viewModel, Func<bool> isVisibleOverride, Func<string, War3ProcessSnapshot> snapshotProvider,
        Action<string, string>? onHighMemBalloon = null, Func<bool>? hasAnyWar3Window = null)
    {
        _viewModel = viewModel;
        _isVisibleOverrideForTesting = isVisibleOverride;
        _war3SnapshotProviderForTesting = snapshotProvider;
        _highMemBalloonOverrideForTesting = onHighMemBalloon;
        _hasAnyWar3WindowOverrideForTesting = hasAnyWar3Window;
    }

    internal Task RunBackgroundWar3GuardForTestingAsync() => RunBackgroundWar3GuardAsync();

    internal void SyncWar3MemoryBadgeTimerState()
    {
        if (_war3MemTimer == null) return;
        if (_isClosed)
        {
            _war3MemTimer.Stop();
            _war3BgGuardTimer?.Stop();
            return;
        }
        if (ShouldPauseWar3MemoryBadgeTimer(_isClosed, WindowState, IsHiddenToTray, IsWindowCurrentlyVisible))
        {
            _war3MemTimer.Stop();
            if (_war3BgGuardTimer is { IsEnabled: false }) _war3BgGuardTimer.Start();
            return;
        }
        _war3BgGuardTimer?.Stop();
        if (!_war3MemTimer.IsEnabled)
        {
            _war3MemTimer.Start();
            TriggerWar3MemoryBadgeRefresh();
        }
    }

    private void TriggerWar3MemoryBadgeRefresh()
    {
        if (_war3MemRefreshHookForTesting != null) { _war3MemRefreshHookForTesting(); return; }
        _ = RefreshWar3MemoryBadgeAsync();
    }

    private void StartWar3MemoryBadgeTimer()
    {
        if (_war3MemTimer != null) return;
        _war3MemTimer = new System.Windows.Threading.DispatcherTimer { Interval = TimeSpan.FromSeconds(5) };
        _war3MemTimer.Tick += (_, _) => TriggerWar3MemoryBadgeRefresh();
        _war3BgGuardTimer = new System.Windows.Threading.DispatcherTimer(System.Windows.Threading.DispatcherPriority.Background) { Interval = TimeSpan.FromSeconds(15) };
        _war3BgGuardTimer.Tick += (_, _) => _ = RunBackgroundWar3GuardAsync();
        SyncWar3MemoryBadgeTimerState();
    }

    private Task RefreshWar3MemoryBadgeAsync()
    {
        if (_isClosed || _viewModel == null || war3MemBadgeBorder == null || war3MemBadgeText == null ||
            ShouldPauseWar3MemoryBadgeTimer(_isClosed, WindowState, IsHiddenToTray, IsWindowCurrentlyVisible))
            return Task.CompletedTask;
        if (_memBadgeInFlight) { _pendingUiBadgeRefresh = true; return Task.CompletedTask; }
        return RefreshWar3GuardCoreAsync(updateUiBadge: true);
    }

    private async Task RunBackgroundWar3GuardAsync()
    {
        if (_memBadgeInFlight || _isClosed || _viewModel == null ||
            !ShouldPauseWar3MemoryBadgeTimer(_isClosed, WindowState, IsHiddenToTray, IsWindowCurrentlyVisible))
            return;

        string basePath = _viewModel.BasePath;
        bool recentLaunch = _viewModel.LastLaunchAttemptUtc != DateTime.MinValue && (DateTime.UtcNow - _viewModel.LastLaunchAttemptUtc) <= TimeSpan.FromMinutes(2);
        if (!_wasWar3Running && !recentLaunch)
        {
            bool shouldCheck = await Task.Run(() =>
                HasAnyWar3Window() || ModProfileStore.HasPendingTemporaryRestore(basePath) || MainViewModel.HasPendingLaunchSessionRestore(basePath));
            if (_isClosed || !shouldCheck) return;
        }
        if (!ShouldPauseWar3MemoryBadgeTimer(_isClosed, WindowState, IsHiddenToTray, IsWindowCurrentlyVisible)) return;
        await RefreshWar3GuardCoreAsync(updateUiBadge: false);
    }

    private async Task RefreshWar3GuardCoreAsync(bool updateUiBadge)
    {
        if (_memBadgeInFlight || _isClosed || _viewModel == null) return;
        _memBadgeInFlight = true;
        try
        {
            string basePath = _viewModel.BasePath;
            var provider = _war3SnapshotProviderForTesting ?? War3ProcessMonitor.QueryRunningWar3;
            var snap = await Task.Run(() => provider(basePath));
            if (_isClosed) return;

            if (!snap.IsRunning)
            {
                _lastHighMemAlertPid = -1;
                bool pastLaunchGrace = (DateTime.UtcNow - _viewModel.LastLaunchAttemptUtc) > TimeSpan.FromSeconds(15);
                bool shouldRestorePending = _wasWar3Running ||
                    (!_viewModel.IsLoading && pastLaunchGrace &&
                     (ModProfileStore.HasPendingTemporaryRestore(basePath) || MainViewModel.HasPendingLaunchSessionRestore(basePath)));
                _wasWar3Running = false;
                if (shouldRestorePending)
                {
                    bool restoredMods = await Task.Run(() => ModProfileStore.RestoreTemporaryIfAny(basePath));
                    await MainViewModel.RestorePendingLaunchSessionAsync(basePath, _viewModel.WarcraftService);
                    if (!_isClosed && restoredMods && _modsPage != null) await _modsPage.RefreshFilesAndProfilesAsync();
                }
                if (updateUiBadge && !_isClosed && war3MemBadgeBorder != null) war3MemBadgeBorder.Visibility = Visibility.Collapsed;
                return;
            }

            _wasWar3Running = true;
            if (snap.IsHighMemoryWarning && _lastHighMemAlertPid != snap.ProcessId)
            {
                _lastHighMemAlertPid = snap.ProcessId;
                string? emergencyZip = await Task.Run(() => RpgSaveStore.TryCreatePreMemoryWarningSnapshot(basePath, maxRetained: 5));
                if (!_isClosed)
                {
                    string saveNote = emergencyZip != null ? "已自動建立 RPG 存檔預備快照；" : string.Empty;
                    string alertTitle = $"魔獸記憶體高水位預警 ({snap.PrivateMb:F0} MB)";
                    string alertBody = $"{saveNote}目前已逼近 32 位元記憶體上限，建議盡快於場內輸入存檔指令並於本局結束後重開魔獸。";
                    if (_highMemBalloonOverrideForTesting != null) _highMemBalloonOverrideForTesting(alertTitle, alertBody);
                    else EnsureTrayIcon().ShowBalloonTip(alertTitle, alertBody);
                }
            }

            if (!updateUiBadge || _isClosed || war3MemBadgeBorder == null || war3MemBadgeText == null) return;
            war3MemBadgeText.Text = snap.CompactBadgeText;
            war3MemBadgeBorder.ToolTip = snap.SummaryDisplay + "\n（點擊前往「記憶體優化」檢視詳情）";
            war3MemBadgeBorder.Background = snap.IsHighMemoryWarning ? s_highMemBg : s_normalMemBg;
            war3MemBadgeBorder.BorderBrush = snap.IsHighMemoryWarning ? s_highMemBorder : s_normalMemBorder;
            war3MemBadgeText.Foreground = snap.IsHighMemoryWarning ? s_highMemFg : s_normalMemFg;
            war3MemBadgeBorder.Visibility = Visibility.Visible;
        }
        catch (Exception ex) { _logger?.LogWarning($"更新魔獸記憶體狀態失敗：{ex.Message}"); }
        finally
        {
            _memBadgeInFlight = false;
            if (_pendingUiBadgeRefresh && !_isClosed && !ShouldPauseWar3MemoryBadgeTimer(_isClosed, WindowState, IsHiddenToTray, IsWindowCurrentlyVisible))
            {
                _pendingUiBadgeRefresh = false;
                _ = RefreshWar3MemoryBadgeAsync();
            }
        }
    }

    public void RefreshLauncherProfilesCombo(string? selectName = null) =>
        CatalogUiHelpers.RefreshNameCombo(launcherProfileCombo, LauncherProfileStore.ListProfileNames(), selectName, applyLauncherProfileButton, deleteLauncherProfileButton);

    private void LauncherProfileCombo_SelectionChanged(object sender, System.Windows.Controls.SelectionChangedEventArgs e) =>
        CatalogUiHelpers.SyncNameComboSelection(launcherProfileCombo, launcherProfileNameBox, applyLauncherProfileButton, deleteLauncherProfileButton);

    private void SaveLauncherProfile_Click(object sender, RoutedEventArgs e)
    {
        if (_viewModel == null || _viewModel.IsLoading || !ValidateOptimizationInput()) return;
        string rawName = launcherProfileNameBox?.Text?.Trim() ?? string.Empty;
        if (string.IsNullOrWhiteSpace(rawName) && launcherProfileCombo?.SelectedItem is string sel) rawName = sel;
        if (string.IsNullOrWhiteSpace(rawName))
        {
            WC3.SharedUI.AppDialog.Show(this, "請先在右側輸入框填寫要儲存的設定方案名稱（例如：天梯對戰、RPG 掛機）。", "儲存設定方案", MessageBoxButton.OK, MessageBoxImage.Information);
            return;
        }
        try
        {
            LauncherProfileStore.SaveProfile(rawName, _viewModel.CreateProfileSnapshot());
            RefreshLauncherProfilesCombo(rawName);
            _trayIcon?.RebuildMenu();
            WC3.SharedUI.AppDialog.Show(this, $"已儲存啟動器設定方案「{rawName}」。\n可隨時從主頁下拉選單或右下角系統匣選單一鍵切換。", "儲存設定方案", MessageBoxButton.OK, MessageBoxImage.Information);
        }
        catch (Exception ex) { WC3.SharedUI.AppDialog.Show(this, $"儲存設定方案失敗：\n{ex.Message}", "儲存設定方案", MessageBoxButton.OK, MessageBoxImage.Warning); }
    }

    private async void ApplyLauncherProfile_Click(object sender, RoutedEventArgs e)
    {
        if (launcherProfileCombo?.SelectedItem is not string profileName || string.IsNullOrWhiteSpace(profileName))
        {
            WC3.SharedUI.AppDialog.Show(this, "請先選擇要套用的命名設定方案。", "套用設定方案");
            return;
        }
        await ApplyNamedProfileWithUiRefreshAsync(profileName, showDialog: true);
    }

    private async Task ApplyNamedProfileWithUiRefreshAsync(string profileName, bool showDialog)
    {
        if (_viewModel == null || _viewModel.IsLoading) return;
        await RunWithConfigReloadLockAsync(async () =>
        {
            await _viewModel.ApplyNamedProfileAsync(profileName);
            if (_isClosed) return;
            await RefreshChildPagesAfterConfigLoadAsync();
            if (_isClosed) return;
            RefreshLauncherProfilesCombo(profileName);
            SyncScreenshotAutoWatcher();
            SyncRpgSaveAutoWatcher();
            if (showDialog) WC3.SharedUI.AppDialog.Show(this, $"已載入並套用設定方案「{profileName}」。", "套用設定方案", MessageBoxButton.OK, MessageBoxImage.Information);
        }, ex =>
        {
            _logger?.LogError("套用命名設定方案失敗", ex);
            if (!_isClosed && showDialog) WC3.SharedUI.AppDialog.Show(this, $"套用設定方案失敗：\n{ex.Message}", "套用設定方案", MessageBoxButton.OK, MessageBoxImage.Warning);
        });
    }

    private void DeleteLauncherProfile_Click(object sender, RoutedEventArgs e)
    {
        if (launcherProfileCombo?.SelectedItem is not string profileName || string.IsNullOrWhiteSpace(profileName))
        {
            WC3.SharedUI.AppDialog.Show(this, "請先選擇要刪除的命名設定方案。", "刪除設定方案");
            return;
        }
        if (!WC3.SharedUI.ConfirmationDialog.Ask(this, "刪除命名設定方案",
            $"確定要刪除設定方案「{profileName}」嗎？\n（目前啟動器設定不會被清除。）", "刪除方案", "取消")) return;
        try
        {
            if (LauncherProfileStore.DeleteProfile(profileName))
            {
                if (launcherProfileNameBox != null && string.Equals(launcherProfileNameBox.Text.Trim(), profileName, StringComparison.OrdinalIgnoreCase))
                    launcherProfileNameBox.Clear();
                RefreshLauncherProfilesCombo();
                _trayIcon?.RebuildMenu();
            }
        }
        catch (Exception ex)
        {
            _logger?.LogError("刪除命名設定方案失敗", ex);
            WC3.SharedUI.AppDialog.Show(this, $"刪除設定方案失敗：\n{ex.Message}", "刪除設定方案", MessageBoxButton.OK, MessageBoxImage.Warning);
        }
    }

    private void CopyVirtualIp_Click(object sender, RoutedEventArgs e)
    {
        if (_viewModel == null || string.IsNullOrWhiteSpace(_viewModel.VirtualIpAddress)) return;
        CatalogUiHelpers.CopyWithButtonFeedback(copyVirtualIpButton, _viewModel.VirtualIpAddress, "複製 IP", "複製虛擬網卡 IP");
    }

    private void Window_PreviewKeyDown(object sender, KeyEventArgs e)
    {
        if (e.Handled || Keyboard.Modifiers != ModifierKeys.Control || _mapPage?.IsVisible == true) return;
        if (e.Key == Key.S && button5.Visibility == Visibility.Visible && button5.IsEnabled && _viewModel is { IsLoading: false })
        {
            button5_Click(this, new RoutedEventArgs());
            e.Handled = true;
        }
        else if (e.Key is Key.F or Key.K && _viewModel is { IsLoading: false })
        {
            navSearchBox.Focus();
            navSearchBox.SelectAll();
            e.Handled = true;
        }
    }
}
