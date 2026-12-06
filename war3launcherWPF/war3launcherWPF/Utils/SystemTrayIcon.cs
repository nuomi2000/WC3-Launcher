using System.ComponentModel;
using System.IO;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Interop;
using System.Windows.Threading;
using war3launcherWPF.Services;
using war3launcherWPF.ViewModels;
using static war3launcherWPF.Utils.Win32Native;

namespace war3launcherWPF.Utils;

internal sealed class SystemTrayIcon : IDisposable
{
    private const int NimAdd = 0, NimModify = 1, NimDelete = 2, WmGetIcon = 0x007F, WmTrayCallback = 0x0554;
    private const int WmLButtonUp = 0x0202, WmLButtonDblClk = 0x0203, WmRButtonUp = 0x0205, WmContextMenu = 0x007B;
    private const uint NifMessage = 1, NifIcon = 2, NifTip = 4, NifInfo = 0x10, NiifInfo = 1, NiifWarning = 2, NiifNoSound = 0x10;
    private static readonly uint s_taskbarCreatedMsg = RegisterWindowMessageW("TaskbarCreated");

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct NOTIFYICONDATAW
    {
        public int cbSize;
        public IntPtr hWnd;
        public uint uID, uFlags, uCallbackMessage;
        public IntPtr hIcon;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string szTip;
        public uint dwState, dwStateMask;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 256)] public string szInfo;
        public uint uTimeoutOrVersion;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 64)] public string szInfoTitle;
        public uint dwInfoFlags;
        public Guid guidItem;
        public IntPtr hBalloonIcon;
    }

    [DllImport("shell32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern bool Shell_NotifyIconW(int dwMessage, ref NOTIFYICONDATAW lpData);

    private readonly Window _window;
    private readonly string _tooltip;
    private readonly ContextMenu _contextMenu;
    private HwndSource? _hwndSource;
    private DispatcherTimer? _tempBalloonCleanupTimer;
    private IntPtr _iconHwnd;
    private bool _added, _disposed;

    public Func<IReadOnlyList<(string Label, string FilePath)>>? QueryRecentMaps { get; set; }
    public Func<IReadOnlyList<string>>? QueryNamedProfiles { get; set; }

    public event Action? RestoreRequested;
    public event Action? LaunchGameRequested;
    public event Action<string>? LaunchMapRequested;
    public event Action<FeatureScenarioPreset>? ApplyScenarioRequested;
    public event Action<string>? ApplyNamedProfileRequested;
    public event Action<string>? OpenQuickFolderRequested;
    public event Action? ExitRequested;

    public bool IsInTray { get; private set; }
    public ContextMenu Menu => _contextMenu;

    public SystemTrayIcon(Window window, string tooltip = "魔獸啟動器")
    {
        _window = window ?? throw new ArgumentNullException(nameof(window));
        _tooltip = tooltip;
        _contextMenu = new ContextMenu { Placement = PlacementMode.MousePoint };
        _contextMenu.Opened += (_, _) => RebuildMenu();
        _window.Closing += OnWindowClosing;
        RebuildMenu();
    }

    private void OnWindowClosing(object? sender, CancelEventArgs e) { if (!e.Cancel) RemoveShellIcon(); }
    private void OnHwndSourceDisposed(object? sender, EventArgs e) => RemoveShellIcon();
    private static string EscapeAccessKey(string? text) => string.IsNullOrEmpty(text) ? string.Empty : text.Replace("_", "__");

    private static MenuItem MakeItem(string header, Action onClick, string? toolTip = null, FontWeight? weight = null)
    {
        var item = new MenuItem { Header = header, ToolTip = toolTip };
        if (weight.HasValue) item.FontWeight = weight.Value;
        item.Click += (_, _) => onClick();
        return item;
    }

    private static MenuItem MakeSubMenu(string header, IEnumerable<MenuItem> children, string? emptyText = null)
    {
        var menu = new MenuItem { Header = header };
        foreach (var child in children) menu.Items.Add(child);
        if (menu.Items.Count == 0 && emptyText != null) menu.Items.Add(new MenuItem { Header = emptyText, IsEnabled = false });
        return menu;
    }

    private static T SafeQuery<T>(Func<T> query, T fallback) { try { return query(); } catch { return fallback; } }

    public void RebuildMenu()
    {
        _contextMenu.Items.Clear();
        var recentMaps = SafeQuery(() => QueryRecentMaps != null ? QueryRecentMaps()
            : MapUserProfileStore.GetRecentMaps()
                .Where(r => !string.IsNullOrWhiteSpace(r.FilePath) && File.Exists(r.FilePath))
                .Take(5).Select(r => (Path.GetFileNameWithoutExtension(r.FilePath), r.FilePath)).ToArray(),
            Array.Empty<(string Label, string FilePath)>());
        var recentMenu = MakeSubMenu("最近遊玩地圖", recentMaps.Take(5).Select(m => MakeItem(
            EscapeAccessKey(string.IsNullOrWhiteSpace(m.Label) ? Path.GetFileNameWithoutExtension(m.FilePath) : m.Label),
            () => LaunchMapRequested?.Invoke(m.FilePath), m.FilePath)), "（尚無最近遊玩紀錄）");

        var scenarioMenu = MakeSubMenu("快速情境切換", new (string Label, FeatureScenarioPreset Preset)[]
        {
            ("推薦輔助（一般／RPG）", FeatureScenarioPreset.Recommended),
            ("單機全開（含開圖／平台模擬）", FeatureScenarioPreset.SoloFull),
            ("純淨對戰（僅基礎優化）", FeatureScenarioPreset.PureCompatible)
        }.Select(s => MakeItem(s.Label, () => ApplyScenarioRequested?.Invoke(s.Preset))));

        var profileNames = SafeQuery(() => QueryNamedProfiles != null ? QueryNamedProfiles() : LauncherProfileStore.ListProfileNames(), Array.Empty<string>());
        var profileMenu = MakeSubMenu("套用設定方案",
            profileNames.Select(n => MakeItem(EscapeAccessKey(n), () => ApplyNamedProfileRequested?.Invoke(n))), "（尚未儲存命名方案）");

        var folderMenu = MakeSubMenu("快速開啟資料夾", new (string Label, string Key)[]
        {
            ("遊戲根目錄", "Game"), ("地圖資料夾 (Maps)", "Maps"),
            ("遊戲截圖 (Screenshots)", "Screenshots"), ("遊戲錄像 (Replay)", "Replays")
        }.Select(f => MakeItem(EscapeAccessKey(f.Label), () => OpenQuickFolderRequested?.Invoke(f.Key))));

        foreach (object item in (object[])[
            MakeItem("顯示主視窗", () => RestoreRequested?.Invoke(), weight: FontWeights.SemiBold),
            MakeItem("啟動魔獸", () => LaunchGameRequested?.Invoke()),
            new Separator(), recentMenu, scenarioMenu, profileMenu, folderMenu,
            new Separator(), MakeItem("結束程式", () => ExitRequested?.Invoke())
        ])
            _contextMenu.Items.Add(item);
    }

    public void ShowInTray() { if (_disposed) return; _tempBalloonCleanupTimer?.Stop(); IsInTray = true; EnsureShellIcon(); }
    public void HideFromTray() { _tempBalloonCleanupTimer?.Stop(); IsInTray = false; RemoveShellIcon(); }

    private static string SafeTruncate(string? value, int maxChars)
    {
        string s = (value ?? string.Empty).Trim();
        if (s.Length <= maxChars) return s;
        return s[..(maxChars > 0 && char.IsHighSurrogate(s[maxChars - 1]) ? maxChars - 1 : maxChars)];
    }

    private IntPtr ResolveWindowHandle() =>
        _hwndSource is { IsDisposed: false, Handle: var cached } && cached != IntPtr.Zero ? cached
        : PresentationSource.FromVisual(_window) is HwndSource src && src.Handle != IntPtr.Zero ? src.Handle
        : new WindowInteropHelper(_window).Handle;

    public bool ShowBalloonTip(string title, string message, bool isWarning = true)
    {
        if (_disposed) return false;
        if (!_window.Dispatcher.CheckAccess()) return _window.Dispatcher.Invoke(() => ShowBalloonTip(title, message, isWarning));

        IntPtr hwnd = ResolveWindowHandle();
        if (hwnd == IntPtr.Zero) return false;
        if (!_added) { EnsureShellIcon(hwnd); if (!_added) return false; }

        var data = CreateNotifyData(hwnd, IntPtr.Zero);
        data.uFlags = NifInfo;
        data.szInfoTitle = SafeTruncate(title, 60);
        data.szInfo = SafeTruncate(message, 240);
        data.dwInfoFlags = (isWarning ? NiifWarning : NiifInfo) | NiifNoSound;
        bool ok = Shell_NotifyIconW(NimModify, ref data);

        if (!IsInTray && _added)
        {
            if (_tempBalloonCleanupTimer == null)
            {
                _tempBalloonCleanupTimer = new DispatcherTimer { Interval = TimeSpan.FromSeconds(12) };
                _tempBalloonCleanupTimer.Tick += (_, _) => { _tempBalloonCleanupTimer.Stop(); if (!_disposed && !IsInTray && _added) RemoveShellIcon(); };
            }
            _tempBalloonCleanupTimer.Stop();
            _tempBalloonCleanupTimer.Start();
        }
        return ok;
    }

    private void DetachHwndSource()
    {
        if (_hwndSource == null) return;
        _hwndSource.Disposed -= OnHwndSourceDisposed;
        _hwndSource.RemoveHook(WndProc);
        _hwndSource = null;
    }

    private void EnsureShellIcon(IntPtr handleOverride = default)
    {
        IntPtr hwnd = handleOverride != IntPtr.Zero ? handleOverride : ResolveWindowHandle();
        if (hwnd == IntPtr.Zero) return;

        var source = (PresentationSource.FromVisual(_window) as HwndSource) ?? HwndSource.FromHwnd(hwnd);
        if (source != null && !ReferenceEquals(_hwndSource, source))
        {
            DetachHwndSource();
            _hwndSource = source;
            _hwndSource.AddHook(WndProc);
            _hwndSource.Disposed += OnHwndSourceDisposed;
        }

        IntPtr hIcon = SendMessageW(hwnd, WmGetIcon, 0, 0);
        if (hIcon == 0) hIcon = SendMessageW(hwnd, WmGetIcon, 1, 0);
        if (hIcon == 0) hIcon = LoadIconW(0, 32512);

        var data = CreateNotifyData(hwnd, hIcon);
        if (_added) Shell_NotifyIconW(NimModify, ref data);
        else if (_added = Shell_NotifyIconW(NimAdd, ref data)) _iconHwnd = hwnd;
    }

    private void RemoveShellIcon()
    {
        _contextMenu.IsOpen = false;
        IntPtr handle = _iconHwnd != IntPtr.Zero ? _iconHwnd : ResolveWindowHandle();
        if (_added && handle != IntPtr.Zero) { var data = CreateNotifyData(handle, IntPtr.Zero); Shell_NotifyIconW(NimDelete, ref data); }
        _added = false;
        _iconHwnd = IntPtr.Zero;
    }

    private NOTIFYICONDATAW CreateNotifyData(IntPtr hwnd, IntPtr hIcon) => new()
    {
        cbSize = Marshal.SizeOf<NOTIFYICONDATAW>(),
        hWnd = hwnd, uID = 1, uFlags = NifMessage | NifIcon | NifTip,
        uCallbackMessage = WmTrayCallback, hIcon = hIcon,
        szTip = _tooltip, szInfo = string.Empty, szInfoTitle = string.Empty
    };

    private IntPtr WndProc(IntPtr hwnd, int msg, IntPtr wParam, IntPtr lParam, ref bool handled)
    {
        if (s_taskbarCreatedMsg != 0 && (uint)msg == s_taskbarCreatedMsg && IsInTray && !_disposed)
        {
            _added = false;
            EnsureShellIcon();
            return IntPtr.Zero;
        }
        if (msg == WmTrayCallback && (uint)wParam == 1)
        {
            int mouseMsg = (int)(lParam.ToInt64() & 0xFFFF);
            if (mouseMsg is WmLButtonUp or WmLButtonDblClk) { handled = true; _contextMenu.IsOpen = false; RestoreRequested?.Invoke(); }
            else if (mouseMsg is WmRButtonUp or WmContextMenu) { handled = true; SetForegroundWindow(hwnd); _contextMenu.IsOpen = true; }
        }
        return IntPtr.Zero;
    }

    public void Dispose()
    {
        if (_disposed) return;
        _disposed = true;
        _window.Closing -= OnWindowClosing;
        HideFromTray();
        DetachHwndSource();
    }
}
