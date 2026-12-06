using System.IO;
using System.Text.Json.Serialization;
using war3launcherWPF.ViewModels;

namespace war3launcherWPF.Services;

public enum FontWindowMode { FullScreen, Maximum, Ratio43, Custom }

public sealed class FontFixSettings : BaseViewModel
{
    public bool UseHotKey { get; set; } = true;
    public string HotKey { get; set; } = "0,1,1,D";
    public string ShowMe { get; set; } = "1,0,0,Q";
    public FontWindowMode WindowMode { get; set; }
    public bool UseTimer { get; set; }
    public int TimerInterval { get; set; } = 60;
    public int FixThreshold { get; set; } = 1;
    public bool AutoApplyWindow { get; set; } = true;
    public bool LockCursor { get; set; } = true;
    public int Width { get; set; } = 1280;
    public int Height { get; set; } = 960;
    public bool UseCustomPosition { get; set; }
    public int X { get; set; }
    public int Y { get; set; }

    [JsonIgnore] public int ModeIndex { get => (int)WindowMode; set { WindowMode = (FontWindowMode)value; OnPropertyChanged(); } }
    [JsonIgnore] public string FixKeyText { get => SafeDecodeKey(HotKey); set { HotKey = value; OnPropertyChanged(); } }
    [JsonIgnore] public string ShowKeyText { get => SafeDecodeKey(ShowMe); set { ShowMe = value; OnPropertyChanged(); } }

    private static string SafeDecodeKey(string? value)
    {
        if (string.IsNullOrEmpty(value)) return string.Empty;
        try { return DecodeKey(value); }
        catch { return value; }
    }

    public static string DecodeKey(string value)
    {
        if (string.IsNullOrEmpty(value)) return string.Empty;
        string[] parts = value.Split(',');
        if (parts.Length != 4) return value;
        if (parts.Take(3).Any(p => p != "0" && p != "1")) throw new InvalidDataException("舊快捷鍵格式無效。");
        string[] mods = ["Ctrl", "Shift", "Alt"];
        var keys = new List<string>(4);
        for (int i = 0; i < 3; i++)
            if (parts[i] == "1") keys.Add(mods[i]);
        string key = parts[3];
        keys.Add(key.Length == 2 && key[0] == 'D' && char.IsAsciiDigit(key[1]) ? key[1..] : key);
        return string.Join("+", keys);
    }

    public void Validate()
    {
        if (!Enum.IsDefined(WindowMode) || TimerInterval is < 2 or > 3600 || FixThreshold is < 0 or > 60 ||
            (WindowMode == FontWindowMode.Custom && (Width is < 320 or > 16384 || Height is < 200 or > 16384)) ||
            X is < -32768 or > 32767 || Y is < -32768 or > 32767 || HotKey == null || ShowMe == null)
            throw new InvalidDataException("請檢查視窗大小、座標及間隔（2–3600 秒）。");
        string fixKey = DecodeKey(HotKey), showKeyText = DecodeKey(ShowMe);
        if (UseHotKey) ChatKey.Parse(fixKey);
        if (!string.IsNullOrWhiteSpace(showKeyText) && ChatKey.Parse(showKeyText) is var showKey &&
            UseHotKey && showKey == ChatKey.Parse(fixKey))
            throw new InvalidDataException("修復與顯示頁面的快捷鍵不可相同。");
    }

    private const long MaxFileBytes = 8 * 1024 * 1024;
    public FontFixSettings Snapshot() => (FontFixSettings)MemberwiseClone();

    public static FontFixSettings Load(string path)
    {
        var settings = AtomicJsonStore.ReadBoundedJson<FontFixSettings>(
            path, MaxFileBytes, "疊字修復設定檔超過安全大小上限（8 MB）。", "疊字修復設定為空。");
        settings.Validate();
        return settings;
    }

    public void Save(string path)
    {
        Validate();
        AtomicJsonStore.WriteJsonAtomic(Path.GetFullPath(path), this, ConfigurationJson.Options);
    }
}

public readonly record struct FontRect(int X, int Y, int Width, int Height);

public interface IFontWindow
{
    bool? RepairThroughController(nint window) => null;
    bool IsMaximized(nint window) => false;
    FontRect? CurrentBounds(nint window) => null;
    nint Find();
    bool Available(nint window);
    bool Foreground(nint window);
    (FontRect Bounds, FontRect WorkArea) Monitor(nint window);
    void Border(nint window, bool enabled);
    void Normal(nint window);
    void Maximize(nint window);
    void Move(nint window, FontRect rect);
    void Clip(nint window);
    void ReleaseCursor();
}

public sealed class FontFixService(IFontWindow windows, Func<int, CancellationToken, Task>? delay = null)
{
    private readonly Func<int, CancellationToken, Task> _delay = delay ?? Task.Delay;
    private readonly object _stateSync = new();
    private Action? _restore;
    private bool _cursorLocked, _isBusy;
    private long _stopEpoch, _cursorStopEpoch;

    public bool IsBusy { get { lock (_stateSync) return _isBusy; } private set { lock (_stateSync) _isBusy = value; } }
    public nint Find() => windows.Find();
    public bool Foreground(nint window) => window != 0 && windows.Available(window) && windows.Foreground(window);

    public static FontRect Calculate(FontFixSettings settings, FontRect bounds, FontRect work)
    {
        if (settings.WindowMode == FontWindowMode.FullScreen) return bounds;
        if (settings.WindowMode == FontWindowMode.Ratio43)
        {
            int w = Math.Min(work.Width, work.Height * 4 / 3), h = Math.Min(work.Height, w * 3 / 4);
            return new(work.X + (work.Width - w) / 2, work.Y + (work.Height - h) / 2, w, h);
        }
        return new(settings.UseCustomPosition ? settings.X : bounds.X + (bounds.Width - settings.Width) / 2,
            settings.UseCustomPosition ? settings.Y : bounds.Y + (bounds.Height - settings.Height) / 2,
            settings.Width, settings.Height);
    }

    public Task RunAsync(FontFixSettings settings, bool repair, CancellationToken token) => RunAsync(settings, repair, token, 0);

    internal async Task RunAsync(FontFixSettings settings, bool repair, CancellationToken token, nint preResolvedTarget)
    {
        settings = settings.Snapshot();
        settings.Validate();
        token.ThrowIfCancellationRequested();
        long runEpoch;
        lock (_stateSync)
        {
            if (_isBusy) throw new InvalidOperationException("修復進行中，請稍候。");
            _isBusy = true;
            runEpoch = _stopEpoch;
        }
        try
        {
            nint target = preResolvedTarget != 0 && windows.Available(preResolvedTarget) ? preResolvedTarget : windows.Find();
            if (target == 0 || !windows.Available(target))
                throw new InvalidOperationException("找不到可操作的魔獸視窗，請開啟遊戲並離開最小化。");

            if (repair)
            {
                if (windows.RepairThroughController(target) is bool repaired)
                {
                    if (!repaired) throw new InvalidOperationException("共用視窗控制器暫時無法修復，請稍後重試。");
                    UpdateCursor(settings.LockCursor, target, runEpoch);
                    return;
                }
                if (windows.IsMaximized(target))
                {
                    if (await DeformMaximizeAsync(target, runEpoch, token)) UpdateCursor(settings.LockCursor, target, runEpoch);
                    return;
                }
                if (windows.CurrentBounds(target) is FontRect current)
                {
                    if (await DeformResizeAsync(target, current, runEpoch, 100, token)) UpdateCursor(settings.LockCursor, target, runEpoch);
                    return;
                }
            }

            if (IsStoppedSince(runEpoch)) return;
            windows.Border(target, settings.WindowMode is FontWindowMode.Maximum or FontWindowMode.Custom);
            if (settings.WindowMode == FontWindowMode.Maximum)
            {
                if (repair) { if (!await DeformMaximizeAsync(target, runEpoch, token)) return; }
                else windows.Maximize(target);
            }
            else
            {
                var (bounds, workArea) = windows.Monitor(target);
                FontRect rect = Calculate(settings, bounds, workArea);
                windows.Normal(target);
                if (repair) { if (!await DeformResizeAsync(target, rect, runEpoch, 1000, token)) return; }
                else windows.Move(target, rect);
            }
            UpdateCursor(settings.LockCursor, target, runEpoch);
        }
        finally
        {
            try { RestorePending(); }
            finally { IsBusy = false; }
        }
    }

    private Task<bool> DeformMaximizeAsync(nint target, long runEpoch, CancellationToken token) =>
        DeformTemporarilyAsync(runEpoch, 100, token, () => windows.Normal(target), () => { if (windows.Available(target)) windows.Maximize(target); });

    private Task<bool> DeformResizeAsync(nint target, FontRect rect, long runEpoch, int delayMs, CancellationToken token) =>
        DeformTemporarilyAsync(runEpoch, delayMs, token,
            () => windows.Move(target, rect with { Width = checked(rect.Width + 1) }),
            () => { if (windows.Available(target)) windows.Move(target, rect); });

    private async Task<bool> DeformTemporarilyAsync(long runEpoch, int delayMs, CancellationToken token, Action deform, Action restore)
    {
        if (!BeginTemporaryDeform(runEpoch, deform, restore)) return false;
        await _delay(delayMs, token);
        RestorePending();
        return true;
    }

    private bool IsStoppedSince(long runEpoch) { lock (_stateSync) return _stopEpoch != runEpoch; }

    // Deform before publishing _restore and verify _stopEpoch under _stateSync afterwards.
    private bool BeginTemporaryDeform(long runEpoch, Action deform, Action restore)
    {
        if (IsStoppedSince(runEpoch)) return false;
        try { deform(); }
        catch { restore(); throw; }
        lock (_stateSync) { if (_stopEpoch == runEpoch) { _restore = restore; return true; } }
        restore();
        return false;
    }

    public void RestorePending()
    {
        Action? action;
        lock (_stateSync) { action = _restore; _restore = null; }
        action?.Invoke();
    }

    public void UpdateCursor(bool enabled) => UpdateCursor(enabled, 0, null);

    private void UpdateCursor(bool enabled, nint knownTarget, long? runEpoch)
    {
        if (enabled)
        {
            long cursorEpoch;
            lock (_stateSync)
            {
                if (runEpoch.HasValue && _stopEpoch != runEpoch.Value) return;
                cursorEpoch = _cursorStopEpoch;
            }
            nint target = knownTarget != 0 ? knownTarget : windows.Find();
            if (Foreground(target))
            {
                windows.Clip(target);
                lock (_stateSync)
                {
                    // Undo Clip() if Stop() or UpdateCursor(false) raced while Clip() executed.
                    if (_cursorStopEpoch == cursorEpoch && (!runEpoch.HasValue || _stopEpoch == runEpoch.Value))
                    {
                        _cursorLocked = true;
                        return;
                    }
                }
                windows.ReleaseCursor();
                return;
            }
        }
        bool release;
        lock (_stateSync) { _cursorStopEpoch++; release = _cursorLocked; _cursorLocked = false; }
        if (release) windows.ReleaseCursor();
    }

    public void Stop()
    {
        lock (_stateSync) { _stopEpoch++; _cursorStopEpoch++; }
        try { RestorePending(); }
        finally { UpdateCursor(false, 0, null); }
    }
}
