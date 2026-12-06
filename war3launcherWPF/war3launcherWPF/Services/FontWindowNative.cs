// Adapted from Zonciu/War3FixFont/Fixer.cs (MIT). Uses the game's monitor and client coordinates.
using System.ComponentModel;
using System.Runtime.InteropServices;
using war3launcherWPF.Utils;
using static war3launcherWPF.Utils.Win32Native;

namespace war3launcherWPF.Services;

public sealed class FontWindowNative : IFontWindow
{
    private bool _delegatedCursor;
    private readonly GameWindowTarget _target;

    public FontWindowNative(string? basePath = null) => _target = new(basePath ?? GameDirectory.Current);
    public bool? RepairThroughController(nint window) { _target.Require(window); return NativeGameWindowControls.Request(window, 1); }
    public bool IsMaximized(nint window) => _target.IsCurrent(window) && IsZoomed(window);
    public FontRect? CurrentBounds(nint window) => _target.IsCurrent(window) && GetWindowRect(window, out var rect) ? Convert(rect) : null;
    public nint Find() => _target.Find();
    public bool Available(nint window) => _target.IsCurrent(window) && IsWindowVisible(window) && !IsIconic(GetAncestor(window, 2));
    public bool Foreground(nint window) => _target.IsCurrent(window) && GetForegroundWindow() == GetAncestor(window, 2);

    public (FontRect Bounds, FontRect WorkArea) Monitor(nint window)
    {
        _target.Require(window);
        var info = new MonitorInfo { Size = Marshal.SizeOf<MonitorInfo>() };
        if (!GetMonitorInfoW(MonitorFromWindow(window, 2), ref info)) throw new Win32Exception();
        return (Convert(info.Bounds), Convert(info.Work));
    }

    private static FontRect Convert(Rect rect) => new(rect.Left, rect.Top, rect.Right - rect.Left, rect.Bottom - rect.Top);

    public void Border(nint window, bool enabled)
    {
        _target.Require(window);
        ChangeStyle(window, -16, 0x00C40000, enabled);
        _target.Require(window);
        ChangeStyle(window, -20, 0x101, enabled);
    }

    private static void ChangeStyle(nint window, int index, int mask, bool enabled)
    {
        int style = GetWindowLongW(window, index);
        Marshal.SetLastPInvokeError(0);
        int previous = SetWindowLongW(window, index, enabled ? style | mask : style & ~mask);
        if (previous == 0 && Marshal.GetLastPInvokeError() != 0) throw new Win32Exception();
    }

    public void Normal(nint window) { _target.Require(window); ShowWindow(window, 4); } // SW_SHOWNOACTIVATE

    public void Maximize(nint window)
    {
        _target.Require(window);
        if (!SetWindowPos(window, 0, 0, 0, 0, 0, 0x37)) throw new Win32Exception();
        _target.Require(window);
        ShowWindow(window, 3);
    }

    public void Move(nint window, FontRect rect)
    {
        _target.Require(window);
        var point = new Point { X = rect.X, Y = rect.Y };
        if ((GetWindowLongW(window, -16) & 0x40000000) != 0)
        {
            var parent = GetParent(window);
            if (parent == 0 || !ScreenToClient(parent, ref point)) throw new Win32Exception();
        }
        _target.Require(window);
        if (!SetWindowPos(window, 0, point.X, point.Y, rect.Width, rect.Height, 0x34)) throw new Win32Exception();
    }

    public void Clip(nint window)
    {
        _target.Require(window);
        if (NativeGameWindowControls.Owns(window)) { _delegatedCursor = true; return; }
        _delegatedCursor = false;
        if (!GetClientRect(window, out var rect)) throw new Win32Exception();
        var start = new Point { X = rect.Left, Y = rect.Top };
        var end = new Point { X = rect.Right, Y = rect.Bottom };
        if (!ClientToScreen(window, ref start) || !ClientToScreen(window, ref end)) throw new Win32Exception();
        rect = new() { Left = start.X, Top = start.Y, Right = end.X, Bottom = end.Y };
        if (rect.Right > rect.Left && rect.Bottom > rect.Top && !ClipCursor(ref rect)) throw new Win32Exception();
    }

    public void ReleaseCursor()
    {
        if (!_delegatedCursor) ClipCursor(0);
        _delegatedCursor = false;
    }
}
