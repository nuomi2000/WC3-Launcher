using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Interop;
using System.Windows.Threading;
using war3launcherWPF.Services;
using war3launcherWPF.Utils;
using war3launcherWPF.ViewModels;

namespace war3launcherWPF;

public partial class FontFixPage : UserControl, IDisposable
{
    private FontFixSettings _settings = new();
    private FontFixSettings? _active;
    private FontFixService? _service;
    private ChatHotkeys? _hotkeys;
    private CancellationTokenSource? _operation;
    private readonly DispatcherTimer _timer = new() { Interval = TimeSpan.FromSeconds(2) };
    private bool _initialized, _disposed, _pollInFlight, _keysDirty, _editingKeys;
    private long _lastRepair, _lastCheck;
    private string _savePath = "";

    public event Action? RequestShow;
    public event Action? CommonRequested;
    public MainViewModel? Model { get; set; }

    internal bool IsPollingTimerEnabled => _timer.IsEnabled;
    internal TimeSpan PollingTimerInterval => _timer.Interval;
    internal bool IsRuntimeActive => _active != null;
    internal bool IsPageInitialized => _initialized;

    public FontFixPage()
    {
        InitializeComponent();
        DataContext = _settings;
        _timer.Tick += Tick;
        RefreshFontPreview();
    }

    public void RefreshFontPreview()
    {
        if (activeGameFontLabelText == null || activeGameFontSampleText == null) return;
        var (family, label) = FontPreviewHelper.ResolveActiveGameFont(Model?.BasePath, Model?.SelectedFont);
        activeGameFontLabelText.Text = "目前遊戲字體：" + label;
        activeGameFontSampleText.FontFamily = family;
        activeGameFontSampleText.Text = FontPreviewHelper.SamplePreviewText;
    }

    private async void Page_Loaded(object sender, RoutedEventArgs e) =>
        await InitializeCoreAsync(Window.GetWindow(this));

    internal Task EnsureBackgroundInitializedAsync(Window ownerWindow) =>
        InitializeCoreAsync(ownerWindow);

    private void LoadSettingsFromDiskCandidates(string root)
    {
        string? source = File.Exists(_savePath) ? _savePath : CatalogUiHelpers.FindFontFixConfigPath(root);
        if (source != null)
        {
            _settings = FontFixSettings.Load(source);
            DataContext = _settings;
        }
    }

    private async Task InitializeCoreAsync(Window? ownerWindow)
    {
        if (_initialized || _disposed) return;
        nint ownerHandle = ownerWindow != null ? new WindowInteropHelper(ownerWindow).Handle : 0;
        if (ownerHandle == 0) return;
        _initialized = true;
        try
        {
            if (Model != null) await Model.Initialization;
            if (_disposed) return;
            string root = Model?.BasePath ?? GameDirectory.Current;
            _savePath = Path.Combine(root, "War3FixFont.json");
            _service = new FontFixService(new FontWindowNative(root));
            _hotkeys = new ChatHotkeys(ownerHandle, OnHotkey, 0x6100);
            if (Model != null) Model.SharedSettingsSaved += SharedSettingsChanged;
            LoadSettingsFromDiskCandidates(root);
            RefreshFontPreview();
            Activate(_settings.Snapshot());
        }
        catch (Exception ex) { statusText.Text = $"初始化未完成：{ex.Message}（原設定檔未修改）"; }
    }

    internal void ReloadFromDisk()
    {
        if (_disposed) return;
        RefreshFontPreview();
        if (!_initialized || string.IsNullOrEmpty(_savePath)) return;
        try
        {
            LoadSettingsFromDiskCandidates(Model?.BasePath ?? GameDirectory.Current);
            if (_service is { IsBusy: true }) { _keysDirty = true; return; }
            if (!_editingKeys) ActivateCore(_settings.Snapshot(), resetRepairTimer: false);
        }
        catch (Exception ex) { statusText.Text = $"重新載入疊字修復設定未完成：{ex.Message}"; }
    }

    private FontFixSettings ReadSettings()
    {
        if (CatalogUiHelpers.HasValidationError(settingsEditor))
            throw new InvalidDataException("請將標紅的欄位改成有效整數。");
        var settings = _settings.Snapshot();
        settings.Validate();
        return settings;
    }

    private void Activate(FontFixSettings settings) => ActivateCore(settings, resetRepairTimer: true);

    private void ActivateCore(FontFixSettings settings, bool resetRepairTimer)
    {
        if (_service == null || _hotkeys == null || _disposed) throw new InvalidOperationException("工具尚未初始化。");
        if (_service.IsBusy) throw new InvalidOperationException("請等待本次修復結束。");
        settings.Validate();
        _active = settings;
        _editingKeys = false;
        _keysDirty = false;
        if (resetRepairTimer) _lastRepair = 0;
        _lastCheck = 0;
        var keys = Bindings(settings).ToArray();
        var saved = Model?.InputOwnershipConfiguration;
        CatalogUiHelpers.AttachOwnershipWatch(_hotkeys, Model, fontRepair: true, text => hotkeyStatus.Text = text);
        var conflicts = keys.Select(key => (Key: key, Error: Model == null ? null : !Model.WindowsHotkeysSynchronized ? "遊戲設定尚未確認更新。" :
            SharedHotkeyOwnership.WindowsConflict(saved!, [key], true) ?? RuntimeInputOwnership.Conflict(Model.BasePath, [key])))
            .Where(value => value.Error != null).ToArray();
        string applied = _hotkeys.Apply(keys, key => conflicts.FirstOrDefault(value => ReferenceEquals(value.Key, key)).Error);
        hotkeyStatus.Text = conflicts.Length > 0
            ? applied + "；快捷鍵暫停：" + string.Join("、", conflicts.Select(value => value.Key.Key)) + "。手動與定時修復仍可使用。"
            : applied;
        UpdateTimerRunningState();
        statusText.Text = settings.UseTimer
            ? "已啟用 · 等待前景中的魔獸視窗；修改設定後請保存並啟用。"
            : "已啟用快捷鍵 · 定時修復未勾選；修改設定後請保存並啟用。";
    }

    private void UpdateTimerRunningState()
    {
        if (!_disposed && _active is { UseTimer: true })
        {
            if (!_timer.IsEnabled) _timer.Start();
        }
        else if (_timer.IsEnabled)
        {
            _timer.Stop();
        }
    }

    private void ResetAndSyncTimer()
    {
        if (_disposed || _active == null) return;
        _lastCheck = 0;
        if (CatalogUiHelpers.HasValidationError(settingsEditor) ||
            timerIntervalBox?.IsKeyboardFocused == true ||
            _settings.TimerInterval is < 2 or > 3600)
            return;
        if (_active.UseTimer != _settings.UseTimer || _active.TimerInterval != _settings.TimerInterval)
        {
            _active.UseTimer = _settings.UseTimer;
            _active.TimerInterval = _settings.TimerInterval;
            if (!string.IsNullOrEmpty(_savePath))
            {
                try { _active.Save(_savePath); statusText.Text = "已實時更新定時修復設定。"; }
                catch { }
            }
        }
        UpdateTimerRunningState();
    }

    private static IEnumerable<ChatBinding> Bindings(FontFixSettings settings)
    {
        if (settings.UseHotKey) yield return new ChatBinding { Key = settings.FixKeyText, Text = "fix", Enabled = true };
        if (!string.IsNullOrWhiteSpace(settings.ShowKeyText)) yield return new ChatBinding { Key = settings.ShowKeyText, Text = "show", Enabled = true };
    }

    private void ReapplyActiveHotkeysQuietly()
    {
        if (_disposed || _editingKeys || _active == null) return;
        _keysDirty = false;
        try { ActivateCore(_active.Snapshot(), resetRepairTimer: false); }
        catch (Exception ex) { statusText.Text = $"更新快捷鍵未完成：{ex.Message}"; }
    }

    private void SharedSettingsChanged()
    {
        RefreshFontPreview();
        if (_disposed || _editingKeys || _active == null) return;
        if (_service is { IsBusy: true }) { _keysDirty = true; return; }
        ReapplyActiveHotkeysQuietly();
    }

    private static Task<(nint Target, bool IsForeground)> FindForegroundTargetAsync(FontFixService service) =>
        Task.Run(() =>
        {
            nint hwnd = service.Find();
            return (hwnd, hwnd != 0 && service.Foreground(hwnd));
        });

    private async void OnHotkey(string command)
    {
        if (_disposed || _active == null) return;
        if (command == "show") { RequestShow?.Invoke(); return; }
        var service = _service;
        var active = _active;
        if (service == null || service.IsBusy) return;
        try
        {
            var (target, isForeground) = await FindForegroundTargetAsync(service);
            if (!_disposed && ReferenceEquals(_active, active) && isForeground && !service.IsBusy)
                await RunAsync(active, true, preResolvedTarget: target);
        }
        catch (Exception ex) { statusText.Text = $"快捷鍵修復未完成：{ex.Message}"; }
    }

    private void UseTimer_Click(object sender, RoutedEventArgs e) => ResetAndSyncTimer();
    private void TimerIntervalBox_LostKeyboardFocus(object sender, KeyboardFocusChangedEventArgs e) => ResetAndSyncTimer();
    private async void Tick(object? sender, EventArgs e) => await PollOnceAsync(respectThrottle: true);
    internal Task PollOnceForTestingAsync() => PollOnceAsync(respectThrottle: false);

    private async Task PollOnceAsync(bool respectThrottle)
    {
        if (_active == null || _service == null || _disposed || _pollInFlight) return;
        try
        {
            if (_service.IsBusy) return;
            if (_keysDirty)
            {
                _keysDirty = false;
                if (!_editingKeys) ActivateCore(_active.Snapshot(), resetRepairTimer: false);
                return;
            }
            var active = _active;
            var service = _service;
            if (!active.UseTimer) { UpdateTimerRunningState(); return; }
            long now = Environment.TickCount64;
            if (respectThrottle && _lastCheck != 0 && now - _lastCheck < 2000) return;
            if (_lastRepair != 0 && now - _lastRepair < active.TimerInterval * 1000L) return;

            _lastCheck = now;
            _pollInFlight = true;
            nint target;
            bool isForeground;
            try
            {
                // Offload system-wide EnumWindows + OpenProcess + QueryFullProcessImageNameW
                // to a background thread so WH_KEYBOARD_LL on the UI thread is never stalled.
                (target, isForeground) = await FindForegroundTargetAsync(service);
            }
            finally { _pollInFlight = false; }

            if (_disposed || !ReferenceEquals(_active, active) || !active.UseTimer || service.IsBusy) return;
            if (target == 0 || !isForeground) return;
            if (_lastRepair == 0 || Environment.TickCount64 - _lastRepair >= active.TimerInterval * 1000L)
                await RunAsync(active, true, preResolvedTarget: target);
        }
        catch (Exception ex) { statusText.Text = $"自動修復暫時未完成：{ex.Message}"; }
    }

    internal Task<bool> RunManualForTestingAsync(bool repair = true) => RunAsync(ReadSettings(), repair, manual: true);

    private async Task<bool> RunAsync(FontFixSettings settings, bool repair, bool manual = false, nint preResolvedTarget = 0)
    {
        var service = _service;
        if (_disposed || service == null || service.IsBusy) return false;
        if (!manual && repair && _lastRepair != 0 && Environment.TickCount64 - _lastRepair < settings.FixThreshold * 1000L) return false;
        using var operation = new CancellationTokenSource();
        _operation = operation;
        CatalogUiHelpers.SetEnabledAll(false, repairButton, saveButton);
        try
        {
            statusText.Text = repair ? "正在重新繪製遊戲畫面…" : "正在套用視窗模式…";
            await Task.Run(() => service.RunAsync(settings, repair, operation.Token, preResolvedTarget), operation.Token);
            if (_active == null) await Task.Run(() => service.UpdateCursor(false));
            _lastRepair = Environment.TickCount64;
            statusText.Text = repair ? "已完成文字重繪。" : "已套用視窗模式。";
            return true;
        }
        catch (OperationCanceledException) { statusText.Text = "已停止並解除滑鼠限制。"; }
        catch (Exception ex) { statusText.Text = $"操作未完成：{ex.Message}"; }
        finally
        {
            _operation = null;
            CatalogUiHelpers.SetEnabledAll(true, repairButton, saveButton);
            if (_keysDirty && _service is { IsBusy: false })
                ReapplyActiveHotkeysQuietly();
        }
        return false;
    }

    private void Repair_Click(object sender, RoutedEventArgs e) => UiTask.Run(async () =>
    {
        try { await RunAsync(ReadSettings(), true, manual: true); }
        catch (Exception ex) { statusText.Text = ex.Message; }
    }, "修復字體");

    private void Common_Click(object sender, RoutedEventArgs e) => CommonRequested?.Invoke();

    private void Save_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            if (_disposed || _service == null || _service.IsBusy || _savePath.Length == 0)
                throw new InvalidOperationException("工具尚未就緒。");
            var settings = ReadSettings();
            var bindings = Bindings(settings).ToArray();
            if (Model != null)
            {
                string? conflict = SharedHotkeyOwnership.WindowsConflict(Model.InputDraft(), bindings, true)
                    ?? SharedHotkeyOwnership.WindowsConflict(Model.InputOwnershipConfiguration, bindings, true);
                if (conflict != null) throw new InvalidDataException(conflict);
            }
            settings.Save(_savePath);
            Activate(settings);
            statusText.Text = "已保存並啟用。下次進入此頁會自動讀取。";
        }
        catch (Exception ex) { statusText.Text = $"無法保存：{ex.Message}"; }
    }

    private void BeginKeyEdit(object sender, KeyboardFocusChangedEventArgs e)
    {
        _editingKeys = true;
        _keysDirty = false;
        _hotkeys?.Clear();
        hotkeyStatus.Text = "編輯中，快捷鍵已暫停；完成後請保存並啟用";
    }

    private void CaptureKey(object sender, KeyEventArgs e)
    {
        var key = e.Key == Key.System ? e.SystemKey : e.Key;
        if (sender is TextBox box && CatalogUiHelpers.TryFormatCapturedHotkey(key, Keyboard.Modifiers) is string value)
        {
            box.Text = value;
            e.Handled = true;
        }
    }

    private void StopRuntime()
    {
        _editingKeys = false;
        _keysDirty = false;
        _timer.Stop();
        _active = null;
        _operation?.Cancel();
        _hotkeys?.Clear();
        try { _service?.Stop(); }
        catch (Exception ex) { statusText.Text = $"已停止；恢復視窗未完成：{ex.Message}"; }
        hotkeyStatus.Text = "快捷鍵與自動修復已停止";
    }

    private void Stop_Click(object sender, RoutedEventArgs e)
    {
        statusText.Text = "已停止修復；滑鼠鎖定由共用遊戲設定控制。按「保存並啟用」恢復修復工具。";
        StopRuntime();
    }

    public void Dispose()
    {
        if (_disposed) return;
        _disposed = true;
        if (Model != null) Model.SharedSettingsSaved -= SharedSettingsChanged;
        StopRuntime();
        _timer.Tick -= Tick;
        _hotkeys?.Dispose();
    }
}
