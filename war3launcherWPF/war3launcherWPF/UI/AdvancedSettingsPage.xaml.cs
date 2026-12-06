using System;
using System.Collections.Generic;
using System.Collections.ObjectModel;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Data;
using Microsoft.Win32;
using war3launcherWPF.Services;
using war3launcherWPF.Utils;

namespace war3launcherWPF;

public partial class AdvancedSettingsPage : UserControl, INotifyPropertyChanged
{
    public event PropertyChangedEventHandler? PropertyChanged;
    public event Action<string>? EngineSaved;
    public event Action? CommonRequested;
    public event Action? ModsRequested;
    public event Func<Task>? ProfileBundleImported;
    public Func<int?>? CurrentMode { get; set; }
    public string[] Groups { get; }
    public bool HasEditor { get; }
    public ObservableCollection<AdvancedOption> Options { get; } = new(AdvancedOptions.Create());
    public ICollectionView VisibleOptions { get; }
    public string GamePath { get; }

    private readonly AdvancedSettingsSession _session;
    private bool _initialized, _busy, _loaded, _syncingEngine, _reloadRequested, _bundleBusy, _reloading;
    private Task? _activeLoadTask;

    private static bool IsConsolidatedOption(AdvancedOption option) =>
        option.Key is "LaunchRenderingEngine" or "LaunchWindowed" or "LaunchFullWindowed" or "LaunchLockingMouse" or "LaunchFixedRatioWindowed" or "LaunchWideScreenSupport" or "yd_jass_debug.dll";

    public bool HasUnsavedChanges => _loaded && Options.Any(o => !IsConsolidatedOption(o) && o.Changed);

    public bool TrySave()
    {
        if (_busy || !_loaded) return false;
        Save_Click(this, new RoutedEventArgs());
        return !HasUnsavedChanges;
    }

    private string _selectedGroup = AdvancedOptions.Groups[0];
    public string SelectedGroup
    {
        get => _selectedGroup;
        set
        {
            if (_selectedGroup == value) return;
            _selectedGroup = value;
            VisibleOptions.Refresh();
            PropertyChanged?.Invoke(this, new(nameof(SelectedGroup)));
            PropertyChanged?.Invoke(this, new(nameof(GroupDescription)));
            contentScroll?.ScrollToTop();
        }
    }

    public string GroupDescription => SelectedGroup switch
    {
        "遊戲與視窗" => "程序存取限制、加速載入、魔獸補丁版本與雲端腳本；啟動模式與視窗／滑鼠／寬螢幕已整合至「遊戲設定」與「遊戲優化」。",
        "地圖編譯" => "供地圖作者使用，調整保存版本、腳本編譯與語法檢查。",
        "區域網路" => "設定從地圖編輯器啟動測試時的玩家模式。",
        "編輯器" => "這些設定作用於地圖編輯器，部分選項需重新啟動編輯器。",
        "遊戲插件" => "切換 war3launch 啟動器插件（config.cfg）。崩潰追蹤已整合至「遊戲設定」；遊戲目錄與 Mods／Extensions 的模組請在「模組與插件」管理。",
        _ => "檢視目前遊戲位置，並管理本地檔案與 Windows 整合。"
    };

    public AdvancedSettingsPage(string? gamePath = null)
    {
        GamePath = gamePath ?? GameDirectory.Current;
        _session = new AdvancedSettingsSession(GamePath);
        HasEditor = File.Exists(AdvancedSystemIntegration.EditorPath(GamePath));
        Groups = AdvancedOptions.VisibleGroups(HasEditor);
        VisibleOptions = CollectionViewSource.GetDefaultView(Options);
        VisibleOptions.Filter = item => item is AdvancedOption option && (SelectedGroup == "全部" || option.Group == SelectedGroup) && !IsConsolidatedOption(option);
        InitializeComponent();
        DataContext = this;
        foreach (var opt in Options) opt.PropertyChanged += OptionChanged;
        UpdateEditorFontPreview();
        RefreshEnvironmentHealth();
        RefreshCrashLogs();
    }

    private void Page_Loaded(object sender, RoutedEventArgs e) => UiTask.Run(InitializePageAsync, "讀取進階設定");

    private async Task InitializePageAsync()
    {
        if (_initialized) return;
        _initialized = true;
        await LoadSettingsAsync();
        try
        {
            localFilesBox.IsChecked = AdvancedSystemIntegration.ReadLocalFiles();
            associateButton.IsEnabled = shortcutButton.IsEnabled = HasEditor;
            editorStatus.Text = HasEditor
                ? "已找到 YDWE 編輯器，可建立地圖開啟方式與桌面捷徑。"
                : "目前安裝包未包含完整 YDWE.exe；加入完整編輯器後可使用地圖關聯及捷徑。";
        }
        catch (Exception ex) { statusText.Text = $"無法讀取系統設定：{ex.Message}"; }
    }

    public void SyncEngine(int index)
    {
        if (!_loaded || _busy) return;
        var engine = Options.Single(f => f.Key == "LaunchRenderingEngine");
        if (!engine.Changed) SyncEngineCore(engine, index);
    }

    private void SyncEngineCore(AdvancedOption engine, int mode)
    {
        _syncingEngine = true;
        try { engine.Value = RendererModes.Engine(mode); engine.Original = engine.Value; }
        finally { _syncingEngine = false; }
    }

    private void SetBusy(bool busy)
    {
        _busy = busy;
        CatalogUiHelpers.SetEnabledAll(!busy, editorPanel, reloadButton, categoryBox);
        CatalogUiHelpers.SetEnabledAll(!busy && _loaded, saveButton, defaultsButton);
    }

    public Task LoadSettingsAsync()
    {
        if (_activeLoadTask != null) { _reloadRequested = true; return _activeLoadTask; }
        if (_busy) { _reloadRequested = true; return Task.CompletedTask; }
        return _activeLoadTask = LoadSettingsCoreAsync();
    }

    private async Task LoadSettingsCoreAsync()
    {
        SetBusy(true);
        try
        {
            do
            {
                _reloadRequested = false;
                await Task.Run(_session.Load);
                foreach (var old in Options) old.PropertyChanged -= OptionChanged;
                Options.Clear();
                foreach (var option in _session.Options) { Options.Add(option); option.PropertyChanged += OptionChanged; }
                _loaded = true;
                if (CurrentMode?.Invoke() is int mode && !_reloading)
                    SyncEngineCore(Options.Single(f => f.Key == "LaunchRenderingEngine"), mode);
                UpdateEditorFontPreview();
                statusText.Text = "已讀取現有設定；切換頁面會保留尚未保存的修改。";
            }
            while (_reloadRequested);
        }
        catch (Exception ex) { _loaded = false; statusText.Text = $"讀取失敗：{ex.Message}"; }
        finally { _activeLoadTask = null; SetBusy(false); }
    }

    private void OptionChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (_syncingEngine || e.PropertyName != nameof(AdvancedOption.Value) || sender is not AdvancedOption field) return;
        if (field.Value == "1")
        {
            if (field.Key == "LaunchWideScreenSupport") _session.Get("MapTest", "LaunchFixedRatioWindowed").Value = "0";
            if (field.Key == "LaunchFixedRatioWindowed") _session.Get("MapTest", "LaunchWideScreenSupport").Value = "0";
            if (field.Key == "EnableCJass")
            {
                _session.Get("ThirdPartyPlugin", "EnableYDTrigger").Value = "0";
                _session.Get("ScriptInjection", "Option").Value = "1";
            }
        }
        if (field.Key is "FontEnable" or "FontName" or "FontSize") UpdateEditorFontPreview();
        statusText.Text = HasUnsavedChanges ? "設定已修改，請按「保存進階設定」套用。" : "已讀取現有設定；切換頁面會保留尚未保存的修改。";
    }

    public void UpdateEditorFontPreview()
    {
        if (editorFontPreviewText == null || editorFontPreviewCaption == null) return;
        bool customEnabled = Options.FirstOrDefault(o => o.Key == "FontEnable")?.Enabled == true;
        string rawName = Options.FirstOrDefault(o => o.Key == "FontName")?.Value?.Trim() ?? string.Empty;
        int parsedSize = int.TryParse(Options.FirstOrDefault(o => o.Key == "FontSize")?.Value?.Trim(), out int sz) ? Math.Clamp(sz, 10, 28) : 15;

        bool useCustom = customEnabled && !string.IsNullOrWhiteSpace(rawName);
        editorFontPreviewText.FontFamily = FontPreviewHelper.ResolveFontFamily(useCustom ? rawName : "Microsoft JhengHei UI");
        editorFontPreviewText.FontSize = parsedSize;
        editorFontPreviewText.Text = FontPreviewHelper.SamplePreviewText;
        editorFontPreviewCaption.Text = useCustom
            ? $"編輯器字型即時字樣預覽（{rawName} · 預覽字級 {parsedSize} pt）"
            : "編輯器字型即時字樣預覽（預設系統字型 Microsoft JhengHei UI；勾選「自訂編輯器字型」並輸入字型名稱即可即時預覽）";
    }

    public EnvironmentHealthReport RefreshEnvironmentHealth()
    {
        var report = EnvironmentHealthService.InspectExtended(GamePath);
        if (healthSummaryText != null) healthSummaryText.Text = report.SummaryLine;
        if (healthItemsControl != null) healthItemsControl.ItemsSource = report.Items;
        return report;
    }

    private void RefreshHealth_Click(object sender, RoutedEventArgs e) => statusText.Text = RefreshEnvironmentHealth().SummaryLine;

    private void CopyPrivacyDiag_Click(object sender, RoutedEventArgs e) =>
        RunSystem(() => Clipboard.SetText(EnvironmentHealthService.BuildPrivacySafeDiagnosticReport(GamePath)),
            "已複製去識別化環境健檢與閃退診斷報告（本機使用者名稱已自動遮蔽為 <USER>）。");

    private void Save_Click(object sender, RoutedEventArgs e)
    {
        if (_busy || !_loaded) return;
        SetBusy(true);
        try
        {
            bool engineChanged = Options.FirstOrDefault(f => f.Key == "LaunchRenderingEngine")?.Changed == true;
            string? backup = _session.Save();
            if (backup != null && engineChanged)
            {
                string engine;
                lock (IniSettingsFile.Gate) engine = IniSettingsFile.Read(_session.ConfigPath).Get("MapTest", "LaunchRenderingEngine") ?? "OpenGL";
                EngineSaved?.Invoke(engine);
            }
            statusText.Text = backup == null ? "目前沒有需要保存的變更。" : "已保存，下次啟動生效。原檔已備份至遊戲 Backups 資料夾。";
        }
        catch (Exception ex) { statusText.Text = ex.Message; }
        finally { SetBusy(false); }
    }

    private void Reload_Click(object sender, RoutedEventArgs e) => UiTask.Run(ReloadAsync, "重新讀取進階設定");

    private async Task ReloadAsync()
    {
        if (_busy) return;
        if (HasUnsavedChanges && WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), "重新讀取將捨棄此頁尚未保存的修改。", "重新讀取", MessageBoxButton.OKCancel, MessageBoxImage.Question) != MessageBoxResult.OK) return;
        _reloading = true;
        try
        {
            await LoadSettingsAsync();
            if (_loaded) EngineSaved?.Invoke(_session.Get("MapTest", "LaunchRenderingEngine").Value);
        }
        finally { _reloading = false; }
    }

    private void Defaults_Click(object sender, RoutedEventArgs e)
    {
        if (_busy || !_loaded) return;
        foreach (var option in Options.Where(o => (SelectedGroup == "全部" || o.Group == SelectedGroup) && !IsConsolidatedOption(o)))
            option.Value = option.DefaultValue;
        UpdateEditorFontPreview();
        statusText.Text = "已填入此分類的預設值，按「保存進階設定」才會寫入。";
    }

    private void Browse_Click(object sender, RoutedEventArgs e)
    {
        if (sender is not FrameworkElement { DataContext: AdvancedOption option }) return;
        var dialog = new OpenFolderDialog { Title = "選擇雲端腳本目錄" };
        if (dialog.ShowDialog(Window.GetWindow(this)) == true) option.Value = dialog.FolderName;
    }

    private void Common_Click(object sender, RoutedEventArgs e) => CommonRequested?.Invoke();
    private void Mods_Click(object sender, RoutedEventArgs e) => ModsRequested?.Invoke();

    private void RunSystem(Action action, string success)
    {
        try { action(); statusText.Text = success; }
        catch (Exception ex) { statusText.Text = $"操作失敗：{ex.Message}"; }
    }

    private void OpenFolder_Click(object sender, RoutedEventArgs e) => RunSystem(() => CatalogUiHelpers.OpenFolderInExplorer(GamePath), "已開啟遊戲資料夾。");
    private void Registry_Click(object sender, RoutedEventArgs e) => RunSystem(() => AdvancedSystemIntegration.SetLocalFiles(localFilesBox.IsChecked == true), "已套用本地檔案設定。");
    private void Association_Click(object sender, RoutedEventArgs e) => RunSystem(() => AdvancedSystemIntegration.RegisterMapEditor(GamePath), "已加入 .w3x／.w3m 開啟方式；預設程式請在 Windows 設定選擇。");
    private void Shortcut_Click(object sender, RoutedEventArgs e) => RunSystem(() => AdvancedSystemIntegration.CreateShortcut(GamePath), "已建立 YDWE 編輯器桌面捷徑。");
    private void DefaultApps_Click(object sender, RoutedEventArgs e) => RunSystem(() => { using var _ = Process.Start(new ProcessStartInfo("ms-settings:defaultapps") { UseShellExecute = true }); }, "已開啟 Windows 預設應用程式設定。");

    public IReadOnlyList<CrashLogReportItem> RefreshCrashLogs()
    {
        var logs = CrashLogAnalyzerService.ScanCrashLogs(GamePath);
        if (crashLogComboBox != null)
        {
            crashLogComboBox.ItemsSource = logs;
            crashLogComboBox.Visibility = logs.Count > 0 ? Visibility.Visible : Visibility.Collapsed;
            if (logs.Count > 0) crashLogComboBox.SelectedIndex = 0;
        }
        if (crashSummaryStatusText != null)
        {
            crashSummaryStatusText.Text = logs.Count == 0
                ? "目前 Logs 與 Errors 資料夾未發現遊戲崩潰紀錄（狀態良好）。"
                : $"共偵測到 {logs.Count} 份崩潰紀錄（已自動選取最新一筆並完成白話判讀）：";
        }
        if (logs.Count == 0) UpdateCrashDetailSelection(null);
        return logs;
    }

    private void UpdateCrashDetailSelection(CrashLogReportItem? item)
    {
        if (copyCrashSummaryButton != null) copyCrashSummaryButton.IsEnabled = item != null;
        if (crashDetailPanel == null) return;
        if (item == null) { crashDetailPanel.Visibility = Visibility.Collapsed; return; }

        crashDiagTitleText.Text = "判讀結論：" + item.PlainDiagnosisTitle;
        string extra = item.JassLocation != "—" ? $" · JASS：{item.JassLocation}" : (item.MapPath != "—" ? $" · 地圖：{item.MapPath}" : string.Empty);
        crashDiagMetaText.Text = $"來源：{item.SourceKind} · 例外：{item.ExceptionCode} · 模組：{item.FaultModule}{extra}";
        crashDiagAdviceText.Text = "建議處理：" + item.PlainDiagnosisAdvice;
        crashRawPreviewBox.Text = item.RawPreview;
        crashDetailPanel.Visibility = Visibility.Visible;
    }

    private void ScanCrashLogs_Click(object sender, RoutedEventArgs e)
    {
        var logs = RefreshCrashLogs();
        statusText.Text = logs.Count == 0 ? "掃描完成：目前無任何崩潰紀錄。" : $"掃描完成：共讀取 {logs.Count} 份崩潰診斷紀錄。";
    }

    private void CrashLogCombo_SelectionChanged(object sender, SelectionChangedEventArgs e) =>
        UpdateCrashDetailSelection(crashLogComboBox?.SelectedItem as CrashLogReportItem);

    private void CopyCrashSummary_Click(object sender, RoutedEventArgs e)
    {
        if (crashLogComboBox?.SelectedItem is not CrashLogReportItem item) return;
        RunSystem(() => Clipboard.SetText(CrashLogAnalyzerService.FormatClipboardSummary(item)),
            $"已將「{item.FileName}」的白話診斷摘要複製至剪貼簿。");
    }

    private void CleanCrashLogs_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            if (CrashLogAnalyzerService.ScanCrashLogs(GamePath).Count == 0)
            {
                WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), "目前沒有需要清理的崩潰或錯誤紀錄檔。", "清理舊錯誤檔");
                return;
            }
            if (!WC3.SharedUI.ConfirmationDialog.Ask(Window.GetWindow(this), "清理崩潰與錯誤紀錄",
                    "確定要清理 Logs\\Crash-*.log 與 Errors 內的舊崩潰紀錄嗎？（將保留最新 1 筆供參考，其餘清除）", "清理舊檔", "取消"))
                return;
            int removed = CrashLogAnalyzerService.CleanupOldCrashLogs(GamePath, keepNewestCount: 1);
            RefreshCrashLogs();
            statusText.Text = $"已清理 {removed} 個陳舊崩潰與錯誤紀錄檔。";
        }
        catch (Exception ex)
        {
            statusText.Text = $"清理舊錯誤檔失敗：{ex.Message}";
            WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), $"清理舊錯誤檔失敗：\n{ex.Message}", "清理舊錯誤檔", MessageBoxButton.OK, MessageBoxImage.Warning);
        }
    }

    private async Task RunBundleFlowAsync(string initialStatus, string errPrefix, string errTitle, Func<Task> action)
    {
        if (_bundleBusy) return;
        _bundleBusy = true;
        CatalogUiHelpers.SetEnabledAll(false, exportProfileBundleButton, importProfileBundleButton);
        statusText.Text = initialStatus;
        try { await action(); }
        catch (Exception ex)
        {
            statusText.Text = $"{errPrefix}：{ex.Message}";
            if (Window.GetWindow(this) is Window owner && owner.IsLoaded)
                WC3.SharedUI.AppDialog.Show(owner, $"{errPrefix}：\n{ex.Message}", errTitle, MessageBoxButton.OK, MessageBoxImage.Error);
        }
        finally
        {
            _bundleBusy = false;
            CatalogUiHelpers.SetEnabledAll(true, exportProfileBundleButton, importProfileBundleButton);
        }
    }

    private async void ExportProfileBundle_Click(object sender, RoutedEventArgs e)
    {
        if (_bundleBusy) return;
        string? targetPath = CatalogUiHelpers.PromptSaveFile(Window.GetWindow(this), "匯出魔獸啟動器個人完整偏好遷移包",
            "魔獸偏好遷移包 (*.wc3profile.zip)|*.wc3profile.zip|ZIP 壓縮檔 (*.zip)|*.zip", $"WC3-Profile-{DateTime.Now:yyyyMMdd_HHmm}.wc3profile.zip");
        if (string.IsNullOrEmpty(targetPath)) return;

        await RunBundleFlowAsync("正在匯出個人完整偏好遷移包…", "匯出遷移包失敗", "匯出完整遷移包", async () =>
        {
            var mf = await Task.Run(() => ProfileMigrationService.ExportBundle(GamePath, targetPath));
            statusText.Text = $"已匯出個人完整遷移包：{Path.GetFileName(targetPath)}";
            if (Window.GetWindow(this) is Window owner && owner.IsLoaded)
            {
                WC3.SharedUI.AppDialog.Show(owner,
                    $"已成功匯出個人完整偏好遷移包！\n\n• 啟動器設定 (config.json)：{(mf.HasLauncherConfig ? "已包含" : "無")}\n• 命名設定方案：{mf.NamedProfileCount} 組\n• 地圖收藏／密碼備忘錄：{mf.MapFavoriteCount} 筆收藏 / {mf.MapNoteCount} 筆備忘\n• 模組組合方案：{mf.ModProfileCount} 組\n• RPG 存檔：{(mf.HasRpgSaves ? "已包含" : "無")}",
                    "匯出完整遷移包", MessageBoxButton.OK, MessageBoxImage.Information);
            }
        });
    }

    private async void ImportProfileBundle_Click(object sender, RoutedEventArgs e)
    {
        if (_bundleBusy) return;
        string? sourcePath = CatalogUiHelpers.PromptOpenFile(Window.GetWindow(this), "選擇要匯入的個人完整偏好遷移包",
            "魔獸偏好遷移包 (*.wc3profile.zip;*.zip)|*.wc3profile.zip;*.zip");
        if (string.IsNullOrEmpty(sourcePath)) return;

        await RunBundleFlowAsync("正在解析個人偏好遷移包…", "匯入遷移包失敗", "匯入完整遷移包", async () =>
        {
            var mf = await Task.Run(() => ProfileMigrationService.InspectBundle(sourcePath));
            var owner = Window.GetWindow(this);
            if (owner is { IsLoaded: false }) return;
            var opts = PromptProfileImportOptionsDialog(owner, mf);
            if (opts == null) { statusText.Text = "已取消匯入遷移包。"; return; }

            statusText.Text = "正在備份原檔並還原遷移包…";
            var (restored, backupDir) = await Task.Run(() => ProfileMigrationService.ImportBundle(sourcePath, GamePath, opts));
            if (ProfileBundleImported != null)
            {
                foreach (var handler in ProfileBundleImported.GetInvocationList().Cast<Func<Task>>())
                    await handler();
            }
            string bakLine = string.IsNullOrEmpty(backupDir) ? string.Empty : $"\n\n原檔案已自動備份至：\n{backupDir}";
            statusText.Text = restored.Count == 0 ? "遷移包匯入完成（未勾選或無對應分項可還原）。" : $"已從遷移包還原：{string.Join("、", restored)}";
            if (Window.GetWindow(this) is Window activeOwner && activeOwner.IsLoaded)
            {
                WC3.SharedUI.AppDialog.Show(activeOwner,
                    (restored.Count == 0 ? "未變更任何項目。" : "已成功還原以下分項：\n• " + string.Join("\n• ", restored)) + bakLine,
                    "匯入完整遷移包", MessageBoxButton.OK, MessageBoxImage.Information);
            }
        });
    }

    private static ProfileImportOptions? PromptProfileImportOptionsDialog(Window? owner, ProfileBundleManifest mf)
    {
        (string Label, bool Enabled, bool Checked, double BottomMargin)[] specs =
        [
            ($"啟動器主設定 (config.json) [{(mf.HasLauncherConfig ? "內含" : "無")}]", mf.HasLauncherConfig, mf.HasLauncherConfig, 4),
            ($"命名設定方案 ({mf.NamedProfileCount} 組)", mf.NamedProfileCount > 0, mf.NamedProfileCount > 0, 4),
            ($"地圖收藏、專屬配置與密碼備忘錄 ({mf.MapFavoriteCount} 收藏 / {mf.MapNoteCount} 備忘 · 自動對映路徑)", true, true, 4),
            ($"模組啟停組合方案 ({mf.ModProfileCount} 組)", mf.ModProfileCount > 0, mf.ModProfileCount > 0, 4),
            ($"RPG 平台與 Save 本地存檔 [{(mf.HasRpgSaves ? "內含" : "無")}]", mf.HasRpgSaves, mf.HasRpgSaves, 12)
        ];
        var boxes = specs.Select(s => new CheckBox { Content = s.Label, IsChecked = s.Checked, IsEnabled = s.Enabled, Margin = new Thickness(0, 4, 0, s.BottomMargin) }).ToArray();
        bool accepted = CatalogUiHelpers.ShowFormDialog(owner, "匯入個人完整偏好遷移包", "選擇要還原的偏好分項",
            "請勾選要從此 .wc3profile.zip 還原的項目（覆寫前會自動備份現有檔案至 Backups）：", 490, "開始匯入", null, boxes);
        if (!accepted) return null;

        return new ProfileImportOptions
        {
            ImportLauncherConfig = boxes[0].IsChecked == true,
            ImportNamedProfiles = boxes[1].IsChecked == true,
            ImportMapProfilesAndNotes = boxes[2].IsChecked == true,
            ImportModProfiles = boxes[3].IsChecked == true,
            ImportRpgSaves = boxes[4].IsChecked == true
        };
    }
}
