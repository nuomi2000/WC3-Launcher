using System.ComponentModel;
using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Data;
using System.Windows.Input;
using System.Windows.Interop;
using war3launcherWPF.Config;
using war3launcherWPF.Services;
using war3launcherWPF.Utils;
using war3launcherWPF.ViewModels;

namespace war3launcherWPF;

public partial class ChatPage : UserControl, IDisposable
{
    private SharedChatSettings _state = new();
    public MainViewModel? Model { get; set; }
    private ChatNative? _native;
    private ChatSender? _sender;
    private ChatHotkeys? _hotkeys;
    private ChatConfig _hotkeyConfig = new();
    private CancellationTokenSource? _sending;
    private readonly CancellationTokenSource _lifetime = new();
    private string _savePath = "";
    private bool _initialized, _disposed, _copying, _userPaused;
    private long _pauseVersion;

    internal bool IsPageInitialized => _initialized;

    public ChatPage()
    {
        InitializeComponent();
        DataContext = _state;
    }

    internal void LoadSettings(SharedChatSettings state)
    {
        ++_pauseVersion;
        _userPaused = false;
        _hotkeys?.Clear();
        _state = state;
        DataContext = state;
        ApplyBindingsViewFilter();
    }

    private async void Page_Loaded(object sender, RoutedEventArgs e) =>
        await InitializeCoreAsync(Window.GetWindow(this));

    internal Task EnsureBackgroundInitializedAsync(Window ownerWindow) =>
        InitializeCoreAsync(ownerWindow);

    private bool EnsureModelSharedChatMigrated(bool allowEmptyFallback)
    {
        if (Model == null) return false;
        if (Model.SharedChat == null)
        {
            var draft = Model.InputDraft();
            SharedChatMigration.Apply(draft, Model.BasePath);
            Model.SharedChat = draft.SharedChat ?? (allowEmptyFallback ? new SharedChatSettings() : null);
        }
        return Model.SharedChat != null;
    }

    private async Task InitializeCoreAsync(Window? ownerWindow)
    {
        if (_initialized || _disposed) return;
        nint owner = ownerWindow != null ? new WindowInteropHelper(ownerWindow).Handle : 0;
        if (owner == 0) return;
        _initialized = true;
        try
        {
            if (Model != null) await Model.Initialization;
            if (_disposed) return;
            string root = Model?.BasePath ?? GameDirectory.Current;
            _native = new ChatNative(owner, root);
            _sender = new ChatSender(_native);
            _hotkeys = new ChatHotkeys(owner, text => _ = SendAsync(text, _hotkeyConfig));
            _savePath = Path.Combine(root, ChatSettings.FileName);
            if (Model != null)
            {
                if (!EnsureModelSharedChatMigrated(allowEmptyFallback: false))
                    throw new InvalidDataException("舊聊天設定無法匯入，原檔保留；請先修正設定檔。多行發送與剪貼簿仍可使用。");
                LoadSettings(Model.SharedChat!);
                Model.PropertyChanged += ModelChanged;
                Model.SharedSettingsSaved += ApplySavedHotkeys;
                statusText.Text = "已讀取共用發話清單，原始設定檔保留。保存後可即時更新遊戲內訊息。";
            }
            ApplySavedHotkeys();
        }
        catch (Exception ex)
        {
            statusText.Text = $"初始化未完成：{ex.Message}（原設定檔未修改）";
            hotkeyStatus.Text = "快捷鍵尚未啟用";
        }
    }

    private static ChatConfig SnapshotConfig(ChatConfig source) => new()
    {
        LineDelay = source.LineDelay,
        KeyDelay = source.KeyDelay,
        MaxLineBytes = source.MaxLineBytes,
        OpenChat = source.OpenChat
    };

    private async Task SendAsync(string text, ChatConfig? config = null)
    {
        if (_disposed || _sending != null || _copying) return;
        if (_sender == null) { statusText.Text = "文字功能尚未初始化。"; return; }
        using var cancellation = CancellationTokenSource.CreateLinkedTokenSource(_lifetime.Token);
        _sending = cancellation;
        CatalogUiHelpers.SetEnabledAll(false, sendButton, copyButton, settingsEditor);
        stopButton.IsEnabled = true;
        int count = 0, skipped = 0;
        try
        {
            await _sender.SendAsync(
                SharedChatBinding.ExpandLauncherVariables(text, Model?.UserName),
                SnapshotConfig(config ?? _state.Config),
                (current, total, omitted) =>
                {
                    count = current;
                    skipped = omitted;
                    sendProgress.Value = current * 100d / total;
                    statusText.Text = $"發送進度 {current} / {total} · 略過 {omitted} 行";
                },
                cancellation.Token);
            statusText.Text = $"發送完成，共 {count} 行；略過 {skipped} 行。";
        }
        catch (OperationCanceledException) { statusText.Text = $"已停止，完成 {count} 行。"; }
        catch (Exception ex) { statusText.Text = $"發送失敗：{ex.Message}"; }
        finally
        {
            _sending = null;
            CatalogUiHelpers.SetEnabledAll(true, sendButton, copyButton, settingsEditor);
            stopButton.IsEnabled = false;
        }
    }

    private void Send_Click(object sender, RoutedEventArgs e)
    {
        string text = messageBox.Text;
        UiTask.Run(() => SendAsync(text), "發送文字");
    }

    private void Stop_Click(object sender, RoutedEventArgs e) => _sending?.Cancel();
    private void Clear_Click(object sender, RoutedEventArgs e) => messageBox.Clear();

    private void Paste_Click(object sender, RoutedEventArgs e)
    {
        try { if (Clipboard.ContainsText()) messageBox.SelectedText = Clipboard.GetText(); }
        catch (Exception ex) { statusText.Text = $"無法讀取剪貼簿：{ex.Message}"; }
    }

    private async void Copy_Click(object sender, RoutedEventArgs e)
    {
        if (_native == null || _disposed || _sending != null || _copying) return;
        _copying = true;
        CatalogUiHelpers.SetEnabledAll(false, copyButton, sendButton);
        try
        {
            await _native.CopyAsync(SharedChatBinding.ExpandLauncherVariables(messageBox.Text, Model?.UserName), _lifetime.Token);
            statusText.Text = "已複製遊戲文字，可在魔獸聊天框按 Ctrl+V。";
        }
        catch (OperationCanceledException) { }
        catch (Exception ex) { statusText.Text = $"複製失敗：{ex.Message}"; }
        finally
        {
            _copying = false;
            CatalogUiHelpers.SetEnabledAll(_sending == null, copyButton, sendButton);
        }
    }

    private void AddBindingAndEnsureVisible(SharedChatBinding item)
    {
        _state.Bindings.Add(item);
        var view = CollectionViewSource.GetDefaultView(_state.Bindings);
        if (view?.Filter != null && !view.Filter(item))
            ResetChatFilter();
    }

    private void Add_Click(object sender, RoutedEventArgs e) =>
        AddBindingAndEnsureVisible(new SharedChatBinding());

    private void AddNative_Click(object sender, RoutedEventArgs e) =>
        AddBindingAndEnsureVisible(new SharedChatBinding { Backend = 1, Name = "遊戲內訊息", Key = "Ctrl+F1" });

    private void AddUnit_Click(object sender, RoutedEventArgs e)
    {
        if (_state.Bindings.Any(b => b.Backend == 2))
        {
            statusText.Text = "清單中已有單位資訊模板。";
            return;
        }
        AddBindingAndEnsureVisible(new SharedChatBinding
        {
            Backend = 2,
            Name = "單位資訊",
            Key = "Alt+E",
            Text = Model?.UnitInfo.ChatText ?? new UnitInfoSettings().ChatText
        });
    }

    public void AppendQuickChatText(string label, string text)
    {
        string cleanText = (text ?? string.Empty).Replace("\0", "").Trim();
        if (cleanText.Length == 0) return;

        if (EnsureModelSharedChatMigrated(allowEmptyFallback: true) && !ReferenceEquals(_state, Model!.SharedChat))
            LoadSettings(Model.SharedChat!);

        string cleanLabel = string.IsNullOrWhiteSpace(label) ? "地圖密碼" : WarcraftColorText.StripCodes(label).Trim();
        if (cleanLabel.Length > 32) cleanLabel = cleanLabel[..32];

        messageBox.Text = cleanText;
        if (!_state.Bindings.Any(b => b != null && string.Equals(b.Text, cleanText, StringComparison.Ordinal)) &&
            _state.Bindings.Count < 512)
        {
            AddBindingAndEnsureVisible(new SharedChatBinding
            {
                Backend = 0,
                Category = "地圖密碼",
                Name = cleanLabel,
                Key = string.Empty,
                Text = cleanText,
                Enabled = false
            });
        }
        statusText.Text = $"已帶入「{cleanLabel}」密碼文字（可直接按上方「複製」或「發送」，亦可設定快捷鍵後按「保存」）。";
    }

    private void Remove_Click(object sender, RoutedEventArgs e)
    {
        if (sender is FrameworkElement { DataContext: SharedChatBinding binding })
            _state.Bindings.Remove(binding);
    }

    private async void QuickSend_Click(object sender, RoutedEventArgs e)
    {
        if (sender is FrameworkElement { DataContext: ChatBinding binding })
            await SendAsync(binding.Text);
    }

    private void Defaults_Click(object sender, RoutedEventArgs e)
    {
        foreach (var binding in _state.Bindings.Where(b => b.Backend == 0).ToArray())
            _state.Bindings.Remove(binding);
        foreach (var binding in new ChatState().Hotkeys)
        {
            _state.Bindings.Add(new SharedChatBinding
            {
                Name = binding.Name,
                Key = binding.Key == "Alt+E" ? "Ctrl+Alt+E" : binding.Key,
                Text = binding.Text,
                Enabled = binding.Enabled,
                Backend = 0
            });
        }
        hotkeyStatus.Text = "已恢復編輯內容，請套用或保存";
    }

    private void WatchOwnership() =>
        CatalogUiHelpers.AttachOwnershipWatch(_hotkeys, Model, fontRepair: false, text => hotkeyStatus.Text = text);

    private void ApplyHotkeys()
    {
        _state.Validate();
        var windows = _state.Bindings.Where(b => b.Backend == 0).ToArray();
        if (Model != null)
        {
            if (!Model.WindowsHotkeysSynchronized)
                throw new InvalidOperationException("遊戲內快捷鍵尚未確認更新，Windows 發話快捷鍵暫停；請稍後重新保存或重開遊戲。");
            string? conflict = SharedHotkeyOwnership.WindowsConflict(Model.InputDraft(), windows)
                ?? SharedHotkeyOwnership.WindowsConflict(Model.InputOwnershipConfiguration, windows)
                ?? SharedHotkeyOwnership.FontRepairConflict(Model.InputDraft(), Model.BasePath)
                ?? RuntimeInputOwnership.Conflict(Model.BasePath, windows);
            if (conflict != null) throw new InvalidDataException(conflict);
        }
        _hotkeyConfig = SnapshotConfig(_state.Config);
        ++_pauseVersion;
        _userPaused = false;
        WatchOwnership();
        hotkeyStatus.Text = _hotkeys?.Apply(windows) ?? "快捷鍵尚未初始化";
    }

    private void Apply_Click(object sender, RoutedEventArgs e)
    {
        try { ApplyHotkeys(); }
        catch (Exception ex) { hotkeyStatus.Text = ex.Message; }
    }

    private void PauseHotkeys(string statusMessage)
    {
        ++_pauseVersion;
        _userPaused = true;
        _hotkeys?.Clear();
        hotkeyStatus.Text = statusMessage;
    }

    private void Pause_Click(object sender, RoutedEventArgs e) => PauseHotkeys("快捷鍵已暫停");
    private void BeginKeyEdit(object sender, KeyboardFocusChangedEventArgs e) =>
        PauseHotkeys("編輯快捷鍵中，已暫停監聽；完成後請重新啟用或保存");

    private async void Save_Click(object sender, RoutedEventArgs e) => await SaveCoreAsync();

    internal async Task<bool> SaveCoreAsync()
    {
        try
        {
            if (string.IsNullOrEmpty(_savePath)) throw new InvalidOperationException("尚未完成初始化。");
            if (Model == null) throw new InvalidOperationException("共用設定尚未載入。");
            if (!ReferenceEquals(Model.SharedChat, _state)) throw new InvalidOperationException("發話清單尚未完成匯入，沒有保存任何變更。");
            _state.Validate();
            bool hasEnabledNative = _state.Bindings.Any(b => b != null && b.Backend == 1 && b.Enabled);
            bool previousQuickChat = Model.Wfe.QuickChat;
            bool promotedQuickChat = hasEnabledNative && !previousQuickChat;
            if (promotedQuickChat) Model.Wfe.QuickChat = true;
            try
            {
                var draft = Model.InputDraft();
                string? conflict = SharedHotkeyOwnership.Conflict(draft)
                    ?? SharedHotkeyOwnership.FontRepairConflict(draft, Model.BasePath);
                if (conflict != null) throw new InvalidDataException(conflict);
                bool wasPaused = _userPaused;
                long pauseVersion = ++_pauseVersion;
                _userPaused = false;
                try { await Model.SaveSharedSettingsAsync(); }
                catch { if (_pauseVersion == pauseVersion) _userPaused = wasPaused; throw; }
                statusText.Text = Model.RuntimeSettingsStatus;
                return true;
            }
            catch
            {
                if (promotedQuickChat) Model.Wfe.QuickChat = previousQuickChat;
                throw;
            }
        }
        catch (Exception ex) { statusText.Text = $"無法保存：{ex.Message}"; return false; }
    }

    private void CaptureKey(object sender, KeyEventArgs e)
    {
        var key = e.Key == Key.System ? e.SystemKey : e.Key;
        var modifiers = Keyboard.Modifiers;
        if (key is Key.LeftCtrl or Key.RightCtrl or Key.LeftAlt or Key.RightAlt
            or Key.LeftShift or Key.RightShift or Key.LWin or Key.RWin || key == Key.Tab)
            return;
        if (TryCaptureSharedChatKey(sender, key, modifiers, e)) return;
        if (sender is not TextBox { DataContext: ChatBinding binding } box) return;
        if (CatalogUiHelpers.TryFormatCapturedHotkey(key, modifiers) is string value)
        {
            binding.Key = value;
            box.Text = value;
            e.Handled = true;
        }
    }

    public void Dispose()
    {
        if (_disposed) return;
        _disposed = true;
        if (Model != null)
        {
            Model.PropertyChanged -= ModelChanged;
            Model.SharedSettingsSaved -= ApplySavedHotkeys;
        }
        _lifetime.Cancel();
        _hotkeys?.Dispose();
        _lifetime.Dispose();
    }

    private void ApplySavedHotkeys()
    {
        if (_userPaused) return;
        try
        {
            if (Model == null) { ApplyHotkeys(); return; }
            var chat = Model.SavedInputConfiguration.SharedChat ?? new SharedChatSettings();
            chat.Validate();
            var windows = chat.Bindings.Where(binding => binding.Backend == 0).ToArray();
            _hotkeyConfig = SnapshotConfig(chat.Config);
            WatchOwnership();
            hotkeyStatus.Text = _hotkeys?.Apply(windows, binding =>
            {
                if (!Model.WindowsHotkeysSynchronized)
                    return "遊戲內快捷鍵尚未確認更新，Windows 發話快捷鍵暫停；請稍後重新保存或重開遊戲。";
                ChatBinding[] single = [binding];
                return SharedHotkeyOwnership.WindowsConflict(Model.InputOwnershipConfiguration, single)
                    ?? RuntimeInputOwnership.Conflict(Model.BasePath, single);
            }) ?? "快捷鍵尚未初始化";
        }
        catch (Exception error) { _hotkeys?.Clear(); hotkeyStatus.Text = error.Message; }
    }

    private void ModelChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (Model == null) return;
        if (!string.IsNullOrEmpty(e.PropertyName) && e.PropertyName != nameof(MainViewModel.SharedChat)) return;
        if (EnsureModelSharedChatMigrated(allowEmptyFallback: true) && !ReferenceEquals(_state, Model.SharedChat))
            LoadSettings(Model.SharedChat!);
    }
}
