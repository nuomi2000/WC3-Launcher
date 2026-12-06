using System.Collections.ObjectModel;
using System.Diagnostics.CodeAnalysis;
using System.IO;
using System.Runtime.CompilerServices;
using System.Text.Json;
using System.Windows.Input;
using System.Windows.Media;
using war3launcherWPF.Config;
using war3launcherWPF.Constants;
using war3launcherWPF.Services;
using war3launcherWPF.Services.Interfaces;
using war3launcherWPF.Utils;

namespace war3launcherWPF.ViewModels;

public partial class MainViewModel : BaseViewModel
{
    private readonly IRadminService _radminService;
    private readonly IConfigService _configService;
    private readonly IWarcraftService _warcraftService;
    private readonly IProcessService? _processService;
    private readonly ILogger _logger;
    private readonly string _basePath;
    private readonly SemaphoreSlim _settingsSaveGate = new(1, 1);

    private long _configCommitGeneration;
    private RuntimeSettingsReload.Result? _lastReloadResult;
    private AppConfig? _savedInputConfiguration;
    private int _knownInputMasters, _modeIndex;
    private AppConfig _cfg = new() { FontOption = AppConstants.UnicodeFont, Hotkeys = KeyboardHookManager.Settings };
    private Brush _radminStatusColor = Brushes.Gray;
    private bool _radminIsRunning, _hasVirtualIp, _isLoading;
    private string _runtimeSettingsStatus = "執行中魔獸：功能內設定、改鍵與智能施法開關變更後實時熱加載（亦可按「保存設定」手動同步）；其他主開關於下次啟動生效。";
    private string _userName = AppConstants.DefaultPlaceholderText, _lastSavedUserName = string.Empty, _reloadSettingsKey = string.Empty;
    private string _radminStatusText = "檢查中...", _radminButtonText = AppConstants.RadminStartButtonText;
    private string _lanPeerIpsText = string.Empty, _virtualIpAddress = string.Empty, _virtualIpText = "未偵測到虛擬 IP";

    public MainViewModel(
        IRadminService radminService, IConfigService configService, IWarcraftService warcraftService,
        ILogger logger, string basePath, IProcessService? processService = null)
    {
        (_radminService, _configService, _warcraftService, _processService, _logger, _basePath) =
            (radminService, configService, warcraftService, processService, logger, basePath);
        Common = new SharedFeatureViewModel(CommonDraft);
        ToggleRadminCommand = new RelayCommand(async () => await ToggleRadminAsync());
        Initialization = InitializeAsync();
    }

    public Task Initialization { get; }
    public string BasePath => _basePath;
    internal IWarcraftService WarcraftService => _warcraftService;
    public SharedFeatureViewModel Common { get; }
    public ICommand ToggleRadminCommand { get; }
    public ObservableCollection<string> FontOptions { get; } = new(CustomFontStore.BuiltInFonts);
    public bool IsCustomFontSelected => !CustomFontStore.IsBuiltIn(SelectedFont);
    public event Action? SharedSettingsSaved;
    internal string? WfeExportProfileId { get; set; }
    internal bool WindowsHotkeysSynchronized { get; private set; } = true;
    internal DateTime LastLaunchAttemptUtc { get; private set; } = DateTime.MinValue;
    public string RuntimeSettingsStatus { get => _runtimeSettingsStatus; private set => SetProperty(ref _runtimeSettingsStatus, value); }

    internal AppConfig SavedInputConfiguration =>
        (_savedInputConfiguration ?? throw new InvalidOperationException("尚未完成設定初始化。")).Copy();

    internal AppConfig InputOwnershipConfiguration
    {
        get
        {
            var v = SavedInputConfiguration;
            if (_lastReloadResult is { } r && r.Applied + r.Pending > 0)
            {
                v.Cheat |= (_knownInputMasters & 1) != 0;
                v.MapHack |= (_knownInputMasters & 2) != 0;
                v.FullScreenSwitcher |= (_knownInputMasters & 4) != 0;
                v.ShowUnitInfo |= (_knownInputMasters & 8) != 0;
            }
            return v;
        }
    }

    private static bool Blank([NotNullWhen(false)] string? s) => string.IsNullOrWhiteSpace(s);
    private string P(string rel) => Path.Combine(_basePath, rel);
    private string P(string a, string b) => Path.Combine(_basePath, a, b);

    private static int InputMasters(AppConfig c) =>
        (c.Cheat ? 1 : 0) | (c.MapHack ? 2 : 0) | (c.FullScreenSwitcher ? 4 : 0) | (c.ShowUnitInfo ? 8 : 0);

    private void S<T>(T cur, T val, Action<T> assign, [CallerMemberName] string? n = null) => SetValue(cur, val, assign, n);

    private void SW<T>(T cur, T val, Action<T> assign, Action? onChanged = null, bool always = false, [CallerMemberName] string? n = null)
    {
        bool changed = SetValue(cur, val, assign, n);
        if (!changed && always) OnPropertyChanged(n);
        if (changed || always) onChanged?.Invoke();
    }

    private void SC<T>(T cur, T val, Action<T> assign, bool always = false, [CallerMemberName] string? n = null) =>
        SW(cur, val, assign, () => Common?.Refresh(), always, n);

    public string UserName { get => _userName; set => SetProperty(ref _userName, value); }
    public int ModeIndex { get => _modeIndex; set => SetProperty(ref _modeIndex, value); }
    public bool IsLoading { get => _isLoading; set => SetProperty(ref _isLoading, value); }
    public string RadminStatusText { get => _radminStatusText; set => SetProperty(ref _radminStatusText, value); }
    public Brush RadminStatusColor { get => _radminStatusColor; set => SetProperty(ref _radminStatusColor, value); }
    public bool RadminIsRunning { get => _radminIsRunning; set => SetProperty(ref _radminIsRunning, value); }
    public string RadminButtonText { get => _radminButtonText; set => SetProperty(ref _radminButtonText, value); }
    public string ReloadSettingsKey { get => _reloadSettingsKey; set => SetProperty(ref _reloadSettingsKey, value ?? string.Empty); }
    public string LanPeerIpsText { get => _lanPeerIpsText; set => SetProperty(ref _lanPeerIpsText, value ?? string.Empty); }
    public string VirtualIpAddress { get => _virtualIpAddress; set => SetProperty(ref _virtualIpAddress, value ?? string.Empty); }
    public string VirtualIpText { get => _virtualIpText; set => SetProperty(ref _virtualIpText, value ?? string.Empty); }
    public bool HasVirtualIp { get => _hasVirtualIp; set => SetProperty(ref _hasVirtualIp, value); }

    public bool CheatEnabled { get => _cfg.Cheat; set => SC(_cfg.Cheat, value, v => _cfg.Cheat = v); }
    public bool ShowUnitInfoEnabled { get => _cfg.ShowUnitInfo; set => SC(_cfg.ShowUnitInfo, value, v => _cfg.ShowUnitInfo = v); }
    public bool InvEnabled { get => _cfg.Inv; set => SW(_cfg.Inv, value, v => _cfg.Inv = v, () => KeyboardHookManager.IsInventoryRemappingEnabled = value); }
    public bool SkillEnabled { get => _cfg.Skill; set => SW(_cfg.Skill, value, v => _cfg.Skill = v, () => KeyboardHookManager.IsSmartCastEnabled = value); }
    public bool MapHackEnabled { get => _cfg.MapHack; set => S(_cfg.MapHack, value, v => _cfg.MapHack = v); }
    public bool PlatformPlayerNameEnabled { get => _cfg.PlatformPlayerName; set => S(_cfg.PlatformPlayerName, value, v => _cfg.PlatformPlayerName = v); }
    public bool PlatformLocalValuesEnabled { get => _cfg.PlatformLocalValues; set => S(_cfg.PlatformLocalValues, value, v => _cfg.PlatformLocalValues = v); }
    public bool LimitAppPermissionsEnabled { get => _cfg.LimitAppPermissions; set => S(_cfg.LimitAppPermissions, value, v => _cfg.LimitAppPermissions = v); }
    public bool ShowTradeEnabled { get => _cfg.ShowTrade; set => S(_cfg.ShowTrade, value, v => _cfg.ShowTrade = v); }
    public bool FullScreenSwitcherEnabled { get => _cfg.FullScreenSwitcher; set => S(_cfg.FullScreenSwitcher, value, v => _cfg.FullScreenSwitcher = v); }
    public bool CrashTrackingEnabled { get => _cfg.CrashTracking; set => S(_cfg.CrashTracking, value, v => _cfg.CrashTracking = v); }
    public bool MemoryOptimizationEnabled { get => _cfg.MemoryOptimization; set => S(_cfg.MemoryOptimization, value, v => _cfg.MemoryOptimization = v); }
    public bool MinimizeToTray { get => _cfg.MinimizeToTray; set => S(_cfg.MinimizeToTray, value, v => _cfg.MinimizeToTray = v); }
    public bool AutoConvertScreenshotsToPng { get => _cfg.AutoConvertScreenshotsToPng; set => S(_cfg.AutoConvertScreenshotsToPng, value, v => _cfg.AutoConvertScreenshotsToPng = v); }
    public bool AutoCopyScreenshotsToClipboard { get => _cfg.AutoCopyScreenshotsToClipboard; set => S(_cfg.AutoCopyScreenshotsToClipboard, value, v => _cfg.AutoCopyScreenshotsToClipboard = v); }
    public bool AutoBackupRpgSaves { get => _cfg.AutoBackupRpgSaves; set => S(_cfg.AutoBackupRpgSaves, value, v => _cfg.AutoBackupRpgSaves = v); }
    public bool LanBroadcastEnhance { get => _cfg.LanBroadcastEnhance; set => S(_cfg.LanBroadcastEnhance, value, v => _cfg.LanBroadcastEnhance = v); }
    public SharedChatSettings? SharedChat { get => _cfg.SharedChat; set => S(_cfg.SharedChat, value, v => _cfg.SharedChat = v); }
    public StormBreakerSettings StormBreaker { get => _cfg.StormBreaker; set => S(_cfg.StormBreaker, value, v => _cfg.StormBreaker = v); }
    public PlatformSimulationSettings PlatformSimulation { get => _cfg.PlatformSimulation; set => S(_cfg.PlatformSimulation, value, v => _cfg.PlatformSimulation = v); }
    public TradeDisplaySettings TradeDisplay { get => _cfg.TradeDisplay; set => S(_cfg.TradeDisplay, value, v => _cfg.TradeDisplay = v); }
    public FullScreenSettings Fullscreen { get => _cfg.Fullscreen; set => S(_cfg.Fullscreen, value, v => _cfg.Fullscreen = v); }
    public WarcraftHelperSettings WarcraftHelper { get => _cfg.WarcraftHelper; set => SC(_cfg.WarcraftHelper, value, v => _cfg.WarcraftHelper = v); }
    public UnitInfoSettings UnitInfo { get => _cfg.UnitInfo; set => SC(_cfg.UnitInfo, value, v => _cfg.UnitInfo = v); }
    public WfeSettings Wfe { get => _cfg.Wfe; set => SC(_cfg.Wfe, value, v => _cfg.Wfe = v, true); }
    public MapRevealSettings MapReveal { get => _cfg.MapReveal; set => SW(_cfg.MapReveal, value, v => _cfg.MapReveal = v, always: true); }
    public HotkeySettings Hotkeys { get => _cfg.Hotkeys; set => SW(_cfg.Hotkeys, value, v => _cfg.Hotkeys = v, () => KeyboardHookManager.Settings = value); }
    public string SelectedFont
    {
        get => _cfg.FontOption ?? AppConstants.UnicodeFont;
        set => SW(SelectedFont, value ?? AppConstants.UnicodeFont, v => _cfg.FontOption = v, () => OnPropertyChanged(nameof(IsCustomFontSelected)));
    }

    private static void CopyQuickChat(WfeSettings dst, WfeSettings src)
    {
        dst.QuickChat = src.QuickChat;
        dst.QuickChatSendToAll = src.QuickChatSendToAll;
        dst.QuickChatBindings = src.QuickChatBindings == null ? new() : new(src.QuickChatBindings.Select(b => b?.Copy()!));
    }

    private static AppConfig HotSettingsProjection(AppConfig source, AppConfig? b)
    {
        var c = source.Copy();
        if (b == null) return c;
        c.Cheat = b.Cheat;
        c.LegacyExtensionLoading = b.LegacyExtensionLoading;
        c.MapHack = b.MapHack;
        c.ShowUnitInfo = b.ShowUnitInfo;
        c.PlatformPlayerName = b.PlatformPlayerName;
        c.PlatformLocalValues = b.PlatformLocalValues;
        c.LimitAppPermissions = b.LimitAppPermissions;
        c.ShowTrade = b.ShowTrade;
        c.FullScreenSwitcher = b.FullScreenSwitcher;
        c.CrashTracking = b.CrashTracking;
        c.MemoryOptimization = b.MemoryOptimization;
        c.Mode = b.Mode;
        c.FontOption = b.FontOption;
        c.MinimizeToTray = b.MinimizeToTray;
        c.AutoConvertScreenshotsToPng = b.AutoConvertScreenshotsToPng;
        c.AutoCopyScreenshotsToClipboard = b.AutoCopyScreenshotsToClipboard;
        c.AutoBackupRpgSaves = b.AutoBackupRpgSaves;
        c.SharedChat = b.SharedChat?.Copy();
        if (c.Wfe != null && b.Wfe != null) CopyQuickChat(c.Wfe, b.Wfe);
        return c;
    }

    internal bool HasUnsavedSettings(AppConfig? current = null)
    {
        if (_savedInputConfiguration is not { } saved) return false;
        try
        {
            return ConfigurationJson.Serialize(HotSettingsProjection(current ?? CaptureConfiguration(), saved)) !=
                   ConfigurationJson.Serialize(HotSettingsProjection(saved, saved));
        }
        catch { return false; }
    }

    private static bool IsValidReloadKey(string? key) =>
        string.IsNullOrEmpty(key) ||
        (key.Length <= 40 && WfeCommandBinding.Parse(key).Code is (> 0 and <= 255) and not (0x10 or 0x11 or 0x12 or 1 or 2 or 4 or 5 or 6));

    internal bool CanLiveReload(AppConfig? current = null)
    {
        try
        {
            var captured = current ?? CaptureConfiguration();
            var p = HotSettingsProjection(captured, _savedInputConfiguration);
            if (Blank(p.Name) || p.Name!.Length > 50 || WarcraftPlayerName.Encode(p.Name).Length == 0 ||
                p.Wfe == null || !IsValidReloadKey(p.ReloadSettingsKey))
                return false;
            return new[]
            {
                p.Wfe.ValidationError, MapReveal.ValidationError,
                MapReveal.HotkeyConflict(p.MapHack, p.Inv, p.Hotkeys, p.FullScreenSwitcher, p.Fullscreen),
                PlatformSimulation.ValidationError, TradeDisplay.ValidationError, Fullscreen.ValidationError,
                Fullscreen.HotkeyConflict(p.FullScreenSwitcher, p.Inv, p.Hotkeys),
                WarcraftHelper.ValidationError, Common.Settings.ValidationError, Hotkeys.ValidationError,
                UnitInfo.ValidationError, StormBreaker.ValidationError, ConfigValidator.ValidateLanPeerIps(p.LanPeerIps),
                SharedHotkeyOwnership.Conflict(p),
                SharedHotkeyOwnership.Conflict(HotSettingsProjection(captured, InputOwnershipConfiguration)),
                SharedHotkeyOwnership.FontRepairConflict(p, _basePath)
            }.All(e => e == null);
        }
        catch { return false; }
    }

    internal async Task<bool> ApplyLiveReloadIfRunningAsync(
        Func<IEnumerable<WfeGraphicsRefresh.Target>>? enumerate = null, Func<nint, int, uint>? send = null,
        Func<WfeGraphicsRefresh.Target, bool>? current = null, Func<int, Task>? delay = null)
    {
        bool Ready(out AppConfig s) { s = CaptureConfiguration(); return HasUnsavedSettings(s) && CanLiveReload(s); }
        if (IsLoading || !Ready(out var snapshot)) return false;
        bool running = enumerate != null
            ? RuntimeSettingsReload.HasRunningGame(_basePath, enumerate, current)
            : await Task.Run(() => RuntimeSettingsReload.HasRunningGame(_basePath)).ConfigureAwait(true);
        if (!running || IsLoading || (enumerate == null && !Ready(out snapshot))) return false;

        try
        {
            long expectedGen = Interlocked.Read(ref _configCommitGeneration);
            bool committed = await SaveConfigCoreAsync(
                false, snapshot, null, enumerate, send, current, delay, true, false, true, expectedGen);
            if (!committed || _lastReloadResult is not { } r || r.Applied + r.Pending <= 0) return false;
            RuntimeSettingsStatus = $"{r.Message}（已於 {DateTime.Now:HH:mm:ss} 實時熱加載）";
            return true;
        }
        catch (Exception ex) { _logger.LogWarning($"實時熱加載未完成：{ex.Message}"); return false; }
    }

    private async Task UpdateRunningSettingsAsync(
        Func<IEnumerable<WfeGraphicsRefresh.Target>>? enumerate = null, Func<nint, int, uint>? send = null,
        Func<WfeGraphicsRefresh.Target, bool>? current = null, Func<int, Task>? delay = null)
    {
        WindowsHotkeysSynchronized = false;
        try
        {
            var r = _lastReloadResult = await RuntimeSettingsReload.ApplyAsync(_basePath, enumerate, send, current, delay);
            RuntimeSettingsStatus = r.Message;
            if (_savedInputConfiguration is { } saved)
            {
                int masters = InputMasters(saved);
                _knownInputMasters = r.Applied + r.Pending + r.Failed + r.RestartRequired > 0 ? _knownInputMasters | masters : masters;
            }
            WindowsHotkeysSynchronized = r.Failed == 0 && r.RestartRequired == 0;
        }
        catch (Exception ex)
        {
            _lastReloadResult = null;
            RuntimeSettingsStatus = "已保存；無法通知遊戲更新，請稍後重試。";
            _logger.LogError("通知遊戲更新設定失敗", ex);
        }
    }

    internal WfeSettings CaptureEffectiveWfe()
    {
        var wfe = Wfe.Copy();
        if (SharedChat?.Bindings == null) return wfe;
        static bool HasActive(SharedChatSettings? sc) => sc?.Bindings?.Any(b => b is { Backend: 1, Enabled: true }) == true;
        bool newly = HasActive(SharedChat) && !(_savedInputConfiguration?.Wfe?.QuickChat ?? false) && !HasActive(_savedInputConfiguration?.SharedChat);
        if (wfe.QuickChat || newly)
        {
            wfe.QuickChatSendToAll = SharedChat.NativeSendToAll;
            wfe.QuickChatBindings = new(SharedChat.Bindings
                .Where(b => b is { Backend: 1, Enabled: true })
                .Select(b => new WfeChatBinding { Key = b.Key ?? string.Empty, Message = b.Text ?? string.Empty }));
            if (newly) wfe.QuickChat = true;
        }
        return wfe;
    }

    internal AppConfig InputDraft() => new()
    {
        Cheat = CheatEnabled, Wfe = CaptureEffectiveWfe(), Inv = InvEnabled, Skill = SkillEnabled,
        Hotkeys = Hotkeys, MapHack = MapHackEnabled, MapReveal = MapReveal,
        FullScreenSwitcher = FullScreenSwitcherEnabled, Fullscreen = Fullscreen,
        ShowUnitInfo = ShowUnitInfoEnabled, UnitInfo = UnitInfo,
        SharedChat = SharedChat, ReloadSettingsKey = ReloadSettingsKey
    };

    private AppConfig CommonDraft() => new()
    {
        Cheat = CheatEnabled, Wfe = Wfe, WarcraftHelper = WarcraftHelper, ShowUnitInfo = ShowUnitInfoEnabled, UnitInfo = UnitInfo
    };

    private AppConfig CaptureConfiguration()
    {
        var copy = _cfg.Copy();
        copy.Name = ConfigValidator.NormalizePlayerName(UserName);
        copy.Wfe = CaptureEffectiveWfe();
        copy.SharedFeatures = Common.Settings.IsEmpty ? null : Common.Settings.Copy();
        copy.SmartCastProbe = false;
        copy.Mode = RendererModes.Mode(ModeIndex);
        copy.FontOption = SelectedFont;
        copy.ReloadSettingsKey = ReloadSettingsKey;
        copy.LanPeerIps = ConfigValidator.NormalizeLanPeerIpsText(LanPeerIpsText);
        return copy;
    }

    public AppConfig CreateProfileSnapshot() => CaptureConfiguration();

    public void RefreshFontOptions()
    {
        string current = SelectedFont;
        var names = CustomFontStore.BuiltInFonts.Concat(CustomFontStore.List(_basePath)).ToList();
        FontOptions.Clear();
        foreach (string name in names) FontOptions.Add(name);
        SelectedFont = names.Contains(current) ? current : AppConstants.UnicodeFont;
    }

    public string? AddCustomFont(string sourcePath)
    {
        try
        {
            string name = CustomFontStore.Add(_basePath, sourcePath);
            RefreshFontOptions();
            SelectedFont = name;
            _logger.LogInformation($"已新增自訂字體: {name}");
            return name;
        }
        catch (Exception ex) { _logger.LogWarning($"新增字體失敗: {ex.Message}"); ErrorHandler.HandleWarning($"新增字體失敗：{ex.Message}"); return null; }
    }

    public async Task RemoveSelectedCustomFontAsync()
    {
        if (CustomFontStore.IsBuiltIn(SelectedFont)) return;
        try { CustomFontStore.Remove(_basePath, SelectedFont); }
        catch (Exception ex) { ErrorHandler.HandleWarning($"移除字體失敗：{ex.Message}"); return; }
        RefreshFontOptions();
        SelectedFont = AppConstants.UnicodeFont;
        await SaveConfigAsync(false);
    }

    private sealed class PendingLaunchSessionOverride
    {
        public string? OriginalMode { get; set; }
        public string? OriginalPlayerName { get; set; }
        public bool? RestoresMode { get; set; }
        public bool? RestoresPlayerName { get; set; }
        public bool UsedLimitAppPermissions { get; set; }
        public bool WroteLaunchOverride { get; set; }
    }

    private static string GetLaunchOverridePath(string basePath, string? localAppData = null) =>
        Path.Combine(SodaFatRuntime.GetRuntimeDirectory(basePath, localAppData), "LaunchOverride.config.json");

    private static string GetPendingLaunchRestorePath(string basePath) =>
        Path.Combine(SodaFatRuntime.GetRuntimeDirectory(basePath), "PendingLaunchOverrideRestore.v1.json");

    internal static bool HasPendingLaunchSessionRestore(string basePath) =>
        !Blank(basePath) && File.Exists(GetPendingLaunchRestorePath(basePath));

    private static void RejectLinks(string path) => MapArchiveEditor.RejectExportLinks(path, allowCloudAncestors: true);

    private static void TryDeleteFile(string? path)
    {
        if (!Blank(path) && File.Exists(path)) try { File.Delete(path); } catch { }
    }

    private static string BeginAtomic(string targetPath, out string fullPath)
    {
        fullPath = Path.GetFullPath(targetPath);
        RejectLinks(fullPath);
        if (Path.GetDirectoryName(fullPath) is { Length: > 0 } dir) { RejectLinks(dir); Directory.CreateDirectory(dir); RejectLinks(dir); }
        string tmp = $"{fullPath}.{Guid.NewGuid():N}.tmp";
        RejectLinks(tmp);
        return tmp;
    }

    private static void CommitAtomic(string tmp, string full) { RejectLinks(full); File.Move(tmp, full, true); }

    private static void WriteAtomicText(string targetPath, string content)
    {
        string tmp = BeginAtomic(targetPath, out string full);
        try { File.WriteAllText(tmp, content, AtomicJsonStore.Utf8NoBom); CommitAtomic(tmp, full); }
        finally { TryDeleteFile(tmp); }
    }

    private static async Task WriteAtomicFileAsync(string targetPath, Func<string, Task> writeAsync)
    {
        string tmp = BeginAtomic(targetPath, out string full);
        try { await writeAsync(tmp); CommitAtomic(tmp, full); }
        finally { TryDeleteFile(tmp); }
    }

    private static PendingLaunchSessionOverride? TryReadPendingSession(string markerPath, bool deleteOnInvalid = false)
    {
        if (!File.Exists(markerPath)) return null;
        try
        {
            var result = JsonSerializer.Deserialize<PendingLaunchSessionOverride>(File.ReadAllText(markerPath));
            if (result == null && deleteOnInvalid) TryDeleteFile(markerPath);
            return result;
        }
        catch (JsonException) { if (deleteOnInvalid) TryDeleteFile(markerPath); return null; }
        catch { return null; }
    }

    public Task StartGameAsync() => StartGameAsync(null, null, null);
    public Task StartGameAsync(string? loadFilePath) => StartGameAsync(loadFilePath, null, null);
    public Task StartGameAsync(string? loadFilePath, FeatureScenarioPreset? mapPresetOverride) => StartGameAsync(loadFilePath, mapPresetOverride, null);

    internal static AppConfig BuildEffectiveLaunchOverrideConfig(
        AppConfig baseLaunch, FeatureScenarioPreset? mapPresetOverride, MapLaunchBinding? mapBinding)
    {
        var b = mapBinding?.Normalize();
        AppConfig cfg = baseLaunch.Copy();
        if (!Blank(b?.LauncherProfileName)) try { cfg = LauncherProfileStore.LoadProfile(b!.LauncherProfileName!); } catch { }
        if (mapPresetOverride.HasValue) ApplyScenarioPresetToConfig(cfg, mapPresetOverride.Value);
        if (!Blank(b?.PlayerName)) cfg.Name = ConfigValidator.NormalizePlayerName(b!.PlayerName);
        if (b?.CameraDistance is int dist)
        {
            double d = Math.Clamp(dist, 500, 10000);
            var wfe = cfg.Wfe ??= new WfeSettings();
            wfe.CameraModifiable = true;
            wfe.CameraDefaultDistance = d;
            if (wfe.CameraDistanceMin > d) wfe.CameraDistanceMin = Math.Min(250, d);
            if (wfe.CameraDistanceMax < d) wfe.CameraDistanceMax = Math.Max(10000, d);
            wfe.CameraFarZ = Math.Max(wfe.CameraFarZ, Math.Max(5000, d * 3.0));
        }
        return cfg;
    }

    internal string WriteOrClearLaunchOverride(
        AppConfig baseLaunch, FeatureScenarioPreset? mapPresetOverride, MapLaunchBinding? mapBinding = null) =>
        WriteOrClearLaunchOverride(baseLaunch, mapPresetOverride, mapBinding, out _);

    internal string WriteOrClearLaunchOverride(
        AppConfig baseLaunch, FeatureScenarioPreset? mapPresetOverride, MapLaunchBinding? mapBinding, out bool wroteOverride)
    {
        string overridePath = GetLaunchOverridePath(_basePath);
        var b = mapBinding?.Normalize();
        wroteOverride = mapPresetOverride.HasValue || (b != null && (!Blank(b.PlayerName) || !Blank(b.LauncherProfileName) || b.CameraDistance.HasValue));
        if (wroteOverride) WriteAtomicText(overridePath, ConfigurationJson.Serialize(BuildEffectiveLaunchOverrideConfig(baseLaunch, mapPresetOverride, b)));
        else TryDeleteFile(overridePath);
        return overridePath;
    }

    private static void RecordPendingLaunchSessionRestore(
        string basePath, string originalMode, string originalPlayerName,
        bool restoresMode, bool restoresPlayerName, bool usedLimitAppPermissions, bool wroteLaunchOverride)
    {
        string markerPath = GetPendingLaunchRestorePath(basePath);
        if (!restoresMode && !restoresPlayerName && !wroteLaunchOverride) { TryDeleteFile(markerPath); return; }
        var p = TryReadPendingSession(markerPath) ?? new()
            { OriginalMode = originalMode, OriginalPlayerName = originalPlayerName, RestoresMode = false, RestoresPlayerName = false };
        p.RestoresMode = (p.RestoresMode ?? true) || restoresMode;
        p.RestoresPlayerName = (p.RestoresPlayerName ?? true) || restoresPlayerName;
        p.UsedLimitAppPermissions |= usedLimitAppPermissions;
        p.WroteLaunchOverride |= wroteLaunchOverride;
        if (Blank(p.OriginalMode)) p.OriginalMode = originalMode;
        if (Blank(p.OriginalPlayerName)) p.OriginalPlayerName = originalPlayerName;
        WriteAtomicText(markerPath, JsonSerializer.Serialize(p));
    }

    internal static void SyncPendingLaunchSessionAfterUserSave(
        string basePath, string? savedMode, string? savedPlayerName, bool modeCommitted)
    {
        if (Blank(basePath)) return;
        string markerPath = GetPendingLaunchRestorePath(basePath);
        if (TryReadPendingSession(markerPath) is not { } p) return;

        bool restoresMode = p.RestoresMode ?? true, restoresName = p.RestoresPlayerName ?? true, changed = false;
        if (modeCommitted && restoresMode && !Blank(savedMode) && !string.Equals(savedMode, p.OriginalMode, StringComparison.OrdinalIgnoreCase))
            { p.OriginalMode = savedMode; p.RestoresMode = restoresMode = false; changed = true; }
        if (restoresName && !Blank(savedPlayerName) && !string.Equals(savedPlayerName, p.OriginalPlayerName, StringComparison.Ordinal))
            { p.OriginalPlayerName = savedPlayerName; p.RestoresPlayerName = restoresName = false; changed = true; }
        if (!changed) return;
        try
        {
            if (!restoresMode && !restoresName && !p.WroteLaunchOverride) TryDeleteFile(markerPath);
            else WriteAtomicText(markerPath, JsonSerializer.Serialize(p));
        }
        catch { }
    }

    internal static async Task<bool> RestorePendingLaunchSessionAsync(string basePath, IWarcraftService warcraftService)
    {
        if (Blank(basePath)) return false;
        string markerPath = GetPendingLaunchRestorePath(basePath);
        if (TryReadPendingSession(markerPath, true) is not { } p) return false;

        bool restoreMode = (p.RestoresMode ?? true) && !Blank(p.OriginalMode);
        bool restoreName = (p.RestoresPlayerName ?? true) && !Blank(p.OriginalPlayerName);
        if (!restoreMode && !restoreName && !p.WroteLaunchOverride) { TryDeleteFile(markerPath); return false; }

        if (restoreMode || restoreName)
        {
            string mode = p.OriginalMode ?? RendererModes.Mode(0), name = p.OriginalPlayerName ?? string.Empty;
            if (!restoreMode || !restoreName) ReadCurrentEverValues(basePath, ref mode, ref name, restoreMode, restoreName);
            await warcraftService.UpdateEverConfigAsync(basePath, mode, restoreName ? p.OriginalPlayerName : name);
            if (restoreName && !Blank(p.OriginalPlayerName)) await warcraftService.UpdateRegistryAsync(basePath, p.OriginalPlayerName!);
        }

        TryDeleteFile(GetLaunchOverridePath(basePath));
        if (p.UsedLimitAppPermissions)
            RestoreDesktopUserLaunchArtifacts(basePath, warcraftService, p.OriginalPlayerName, restoreMode, restoreName);
        TryDeleteFile(markerPath);
        return true;
    }

    private static void ReadCurrentEverValues(string basePath, ref string mode, ref string name, bool restoringMode, bool restoringName)
    {
        try
        {
            string everPath = SodaFatRuntime.ResolveEverConfigPath(basePath);
            if (!File.Exists(everPath)) return;
            lock (IniSettingsFile.Gate)
            {
                var ini = IniSettingsFile.Read(everPath);
                if (!restoringMode && ini.Get("MapTest", "LaunchRenderingEngine") is string eng && !Blank(eng))
                    mode = RendererModes.Mode(RendererModes.FromEngine(eng));
                if (!restoringName && ini.Get("MapTest", "UserName") is string user && !Blank(user)) name = user;
            }
        }
        catch { }
    }

    private static void RestoreDesktopUserLaunchArtifacts(
        string basePath, IWarcraftService warcraftService, string? originalPlayerName, bool restoreMode, bool restoreName) =>
        ProcessService.TryRunAsDesktopUser(tokenLocalAppData =>
        {
            if (restoreName && !Blank(originalPlayerName))
                try { warcraftService.UpdateRegistryAsync(basePath, originalPlayerName!).GetAwaiter().GetResult(); } catch { }
            if (Blank(tokenLocalAppData)) return;
            try
            {
                TryDeleteFile(GetLaunchOverridePath(basePath, tokenLocalAppData));
                if (!restoreMode && !restoreName) return;
                string userEver = Path.Combine(SodaFatRuntime.GetRuntimeDirectory(basePath, tokenLocalAppData), "bin", "EverConfig.cfg");
                string currentEver = Path.Combine(SodaFatRuntime.GetRuntimeDirectory(basePath), "bin", "EverConfig.cfg");
                if (File.Exists(currentEver) && Directory.Exists(Path.GetDirectoryName(userEver)!))
                    lock (IniSettingsFile.Gate) IniSettingsFile.Replace(userEver, File.ReadAllBytes(currentEver));
            }
            catch { }
        });

    public async Task StartGameAsync(string? loadFilePath, FeatureScenarioPreset? mapPresetOverride, MapLaunchBinding? mapBinding)
    {
        if (IsLoading) return;
        string? overrideFilePath = null;
        bool appliedTemporaryMods = false, recordedSessionRestore = false;
        try
        {
            IsLoading = true;
            LastLaunchAttemptUtc = DateTime.UtcNow;
            _logger.LogInformation("開始啟動遊戲");

            var launch = CaptureConfiguration();
            string baseName = launch.Name ?? throw new InvalidDataException("啟動快照缺少玩家名稱。");
            string baseMode = launch.Mode ?? throw new InvalidDataException("啟動快照缺少渲染模式。");
            await SaveConfigCoreAsync(false, launch, WfeExportProfileId);

            bool isPlayableMap = !Blank(loadFilePath) && MapUserProfileStore.IsPlayableMapExtension(loadFilePath);
            var effectiveBinding = isPlayableMap ? mapBinding ?? MapUserProfileStore.GetLaunchBinding(loadFilePath!) : mapBinding;
            if (isPlayableMap) mapPresetOverride ??= MapUserProfileStore.GetLaunchPreset(loadFilePath!);

            var overrideCfg = BuildEffectiveLaunchOverrideConfig(launch, mapPresetOverride, effectiveBinding);
            string launchName = !Blank(overrideCfg.Name) ? overrideCfg.Name! : baseName;
            string launchMode = !Blank(overrideCfg.Mode) ? overrideCfg.Mode! : baseMode;
            overrideFilePath = WriteOrClearLaunchOverride(launch, mapPresetOverride, effectiveBinding, out bool wroteOverride);

            if (!Blank(effectiveBinding?.ModProfileName))
                appliedTemporaryMods = ModProfileStore.ApplyTemporaryForLaunch(effectiveBinding!.ModProfileName!, _basePath);
            else if (ModProfileStore.HasPendingTemporaryRestore(_basePath) && !ModProfileStore.RestoreTemporaryIfAny(_basePath))
                throw new IOException("上次啟動的暫時模組方案尚未還原（可能仍有遊戲進程鎖定檔案），請先關閉魔獸後再啟動。");

            if (isPlayableMap) try { MapUserProfileStore.RecordRecentPlayed(loadFilePath!); } catch { }

            bool overridesMode = !string.Equals(launchMode, baseMode, StringComparison.OrdinalIgnoreCase);
            bool overridesName = !string.Equals(launchName, baseName, StringComparison.Ordinal);
            if (overridesMode || overridesName || wroteOverride)
            {
                RecordPendingLaunchSessionRestore(_basePath, baseMode, baseName, overridesMode, overridesName, launch.LimitAppPermissions, wroteOverride);
                recordedSessionRestore = true;
            }
            else TryDeleteFile(GetPendingLaunchRestorePath(_basePath));

            await _warcraftService.UpdateEverConfigAsync(_basePath, launchMode, launchName);
            string arguments = Blank(loadFilePath) ? "-launchwar3" : $"-launchwar3 -loadfile \"{loadFilePath!.Replace("\"", "")}\"";

            if (launch.LimitAppPermissions)
            {
                string filePath = SodaFatRuntime.ResolveYdweConfigExePath(_basePath);
                string? workDir = SodaFatRuntime.UsesEmbeddedRuntime(_basePath) ? _basePath : null;
                await Task.Run(() => (_processService ?? ServiceContainer.ProcessService).StartProcessAsUser(
                    filePath, arguments, () => _warcraftService.UpdateRegistryAsync(_basePath, launchName).GetAwaiter().GetResult(), workDir));
            }
            else
            {
                await _warcraftService.UpdateRegistryAsync(_basePath, launchName);
                await _warcraftService.StartProcessAsync(_basePath, AppConstants.YDWEConfigExe, arguments);
            }

            LastLaunchAttemptUtc = DateTime.UtcNow;
            _logger.LogInformation("遊戲啟動成功");
        }
        catch (Exception ex)
        {
            TryDeleteFile(overrideFilePath);
            if (appliedTemporaryMods) try { ModProfileStore.RestoreTemporaryIfAny(_basePath); } catch { }
            if (recordedSessionRestore) try { await RestorePendingLaunchSessionAsync(_basePath, _warcraftService); } catch { }
            ErrorHandler.HandleException(ex, "啟動遊戲");
        }
        finally { IsLoading = false; }
    }

    public Task SaveConfigAsync() => SaveConfigAsync(true);
    internal Task SaveSharedSettingsAsync() => SaveConfigAsync(false);
    private Task SaveConfigAsync(bool showFeedback) => SaveConfigCoreAsync(showFeedback, null, null);

    internal async Task<WfeGraphicsRefresh.Result> RefreshWfeGraphicsAsync()
    {
        var requested = Common.Settings.ProjectWfe(Wfe);
        if (!CheatEnabled || !requested.Graphics)
            throw new InvalidOperationException("請先啟用遊戲輔助與圖形設定，再重新啟動遊戲。現有開關沒有變更。");
        if (requested.ValidationError is string error) throw new InvalidDataException(error);
        await SaveConfigAsync(false);
        return await Task.Run(() => WfeGraphicsRefresh.Apply(_basePath, requested, true));
    }
}
