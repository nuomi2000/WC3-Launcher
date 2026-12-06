using System.Buffers;
using System.Runtime.InteropServices;

namespace war3launcherWPF.Utils;

internal static class Win32Native
{
    internal const uint ProcessQueryLimitedInfo = 0x1000;
    internal const uint SynchronizeAccess = 0x00100000;
    internal const uint WmCopyData = 0x004A;
    internal const uint SmtoFlags = 0x22;

    [StructLayout(LayoutKind.Sequential)]
    internal struct CopyData
    {
        public nuint Protocol;
        public int Bytes;
        public nint Data;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct Rect
    {
        public int Left, Top, Right, Bottom;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct Point
    {
        public int X, Y;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct MonitorInfo
    {
        public int Size;
        public Rect Bounds, Work;
        public uint Flags;
    }

    internal delegate bool WindowCallback(nint window, nint parameter);
    internal delegate nint LowLevelKeyboardProc(int code, nint message, nint data);
    internal delegate void WinEventProc(nint hook, uint eventType, nint window, int objectId, int childId, uint thread, uint time);

    [DllImport("user32.dll")] internal static extern nint GetAncestor(nint window, uint flags);
    [DllImport("user32.dll")] internal static extern nint GetParent(nint window);
    [DllImport("user32.dll")] internal static extern nint GetForegroundWindow();
    [DllImport("user32.dll")] internal static extern bool SetForegroundWindow(nint hWnd);
    [DllImport("user32.dll")] internal static extern nint GetShellWindow();
    [DllImport("user32.dll")] internal static extern bool IsWindowVisible(nint window);
    [DllImport("user32.dll")] internal static extern bool IsIconic(nint window);
    [DllImport("user32.dll")] internal static extern bool IsZoomed(nint window);
    [DllImport("user32.dll")] internal static extern nint MonitorFromWindow(nint window, uint flags);
    [DllImport("user32.dll", SetLastError = true)] internal static extern bool GetMonitorInfoW(nint monitor, ref MonitorInfo info);
    [DllImport("user32.dll")] internal static extern int GetWindowLongW(nint window, int index);
    [DllImport("user32.dll", SetLastError = true)] internal static extern int SetWindowLongW(nint window, int index, int value);
    [DllImport("user32.dll", SetLastError = true)] internal static extern bool SetWindowPos(nint window, nint after, int x, int y, int width, int height, uint flags);
    [DllImport("user32.dll")] internal static extern bool ShowWindow(nint window, int command);
    [DllImport("user32.dll", SetLastError = true)] internal static extern bool GetClientRect(nint window, out Rect rect);
    [DllImport("user32.dll", SetLastError = true)] internal static extern bool GetWindowRect(nint window, out Rect rect);
    [DllImport("user32.dll", SetLastError = true)] internal static extern bool ClientToScreen(nint window, ref Point point);
    [DllImport("user32.dll", SetLastError = true)] internal static extern bool ScreenToClient(nint window, ref Point point);
    [DllImport("user32.dll", SetLastError = true)] internal static extern bool ClipCursor(ref Rect rect);
    [DllImport("user32.dll")] internal static extern bool ClipCursor(nint rect);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] internal static extern nint FindWindowExW(nint parent, nint childAfter, string? className, string? windowName);
    [DllImport("user32.dll")] internal static extern bool EnumChildWindows(nint parent, WindowCallback callback, nint parameter);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] internal static extern int GetClassNameW(nint window, ref char value, int capacity);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] internal static extern nint GetPropW(nint window, string name);
    [DllImport("user32.dll")] internal static extern uint GetWindowThreadProcessId(nint window, out uint processId);
    [DllImport("user32.dll", SetLastError = true)] internal static extern nint SendMessageTimeoutW(nint hwnd, uint message, nuint wparam, nint lparam, uint flags, uint timeout, out nuint result);
    [DllImport("user32.dll", SetLastError = true)] internal static extern nint SendMessageTimeoutW(nint hwnd, uint message, nuint sender, ref CopyData data, uint flags, uint timeout, out nuint result);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] internal static extern nint SendMessageW(nint hWnd, int msg, nint wParam, nint lParam);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] internal static extern uint RegisterWindowMessageW(string lpString);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] internal static extern nint LoadIconW(nint hInstance, nint lpIconName);
    [DllImport("user32.dll", SetLastError = true)] internal static extern bool RegisterHotKey(nint hwnd, int id, uint modifiers, uint key);
    [DllImport("user32.dll")] internal static extern bool UnregisterHotKey(nint hwnd, int id);
    [DllImport("user32.dll", SetLastError = true)] internal static extern bool OpenClipboard(nint owner);
    [DllImport("user32.dll", SetLastError = true)] internal static extern bool EmptyClipboard();
    [DllImport("user32.dll")] internal static extern bool CloseClipboard();
    [DllImport("user32.dll", SetLastError = true)] internal static extern nint SetClipboardData(uint format, nint memory);
    [DllImport("user32.dll")] internal static extern uint MapVirtualKeyW(uint key, uint type);
    [DllImport("user32.dll")] internal static extern nint SetWinEventHook(uint eventMin, uint eventMax, nint module, WinEventProc callback, uint process, uint thread, uint flags);
    [DllImport("user32.dll")] internal static extern bool UnhookWinEvent(nint hook);
    [DllImport("user32.dll", SetLastError = true)] internal static extern nint SetWindowsHookEx(int type, LowLevelKeyboardProc callback, nint module, uint thread);
    [DllImport("user32.dll")] internal static extern bool UnhookWindowsHookEx(nint hook);
    [DllImport("user32.dll")] internal static extern nint CallNextHookEx(nint hook, int code, nint message, nint data);
    [DllImport("user32.dll")] internal static extern short GetAsyncKeyState(int key);
    [DllImport("user32.dll")] internal static extern void keybd_event(byte key, byte scan, uint flags, nint extra);
    [DllImport("user32.dll")] internal static extern void mouse_event(uint flags, uint x, uint y, uint data, nint extra);

    [DllImport("kernel32.dll", SetLastError = true)] internal static extern nint OpenProcess(uint access, bool inherit, uint processId);
    [DllImport("kernel32.dll", SetLastError = true)] internal static extern bool CloseHandle(nint handle);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)] internal static extern nint OpenEventW(uint access, bool inherit, string name);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)] internal static extern bool QueryFullProcessImageNameW(nint process, uint flags, ref char imagePath, ref uint size);
    [DllImport("kernel32.dll", SetLastError = true)] internal static extern bool GetExitCodeProcess(nint process, out uint exitCode);
    [DllImport("kernel32.dll", SetLastError = true)] internal static extern bool ReadProcessMemory(nint process, nint baseAddress, byte[] buffer, nuint size, out nuint bytesRead);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)] internal static extern nint GetModuleHandle(string? module);
    [DllImport("kernel32.dll", SetLastError = true)] internal static extern nint GlobalAlloc(uint flags, nuint size);
    [DllImport("kernel32.dll", SetLastError = true)] internal static extern nint GlobalLock(nint memory);
    [DllImport("kernel32.dll")] internal static extern bool GlobalUnlock(nint memory);
    [DllImport("kernel32.dll")] internal static extern nint GlobalFree(nint memory);

    internal static bool EventExists(string name)
    {
        nint handle = OpenEventW(SynchronizeAccess, false, name);
        if (handle == 0) return false;
        CloseHandle(handle);
        return true;
    }

    internal static string? TryGetWindowClassName(nint window)
    {
        Span<char> buf = stackalloc char[64];
        int len = GetClassNameW(window, ref MemoryMarshal.GetReference(buf), buf.Length);
        return len > 0 ? new string(buf[..Math.Min(len, buf.Length)]) : null;
    }

    internal static string? TryGetProcessImagePath(nint process)
    {
        if (process == 0) return null;
        Span<char> stackBuf = stackalloc char[512];
        uint size = (uint)stackBuf.Length;
        if (QueryFullProcessImageNameW(process, 0, ref MemoryMarshal.GetReference(stackBuf), ref size))
            return new string(stackBuf[..checked((int)size)]);
        if (Marshal.GetLastWin32Error() != 122) return null;

        for (int cap = 2048; cap <= 32768; cap *= 2)
        {
            char[] rented = ArrayPool<char>.Shared.Rent(cap);
            try
            {
                uint rentedSize = (uint)rented.Length;
                if (QueryFullProcessImageNameW(process, 0, ref rented[0], ref rentedSize))
                    return new string(rented, 0, checked((int)rentedSize));
                if (Marshal.GetLastWin32Error() != 122) return null;
            }
            finally { ArrayPool<char>.Shared.Return(rented); }
        }
        return null;
    }

    internal static string? TryQueryProcessImagePath(uint processId)
    {
        nint process = OpenProcess(ProcessQueryLimitedInfo, false, processId);
        if (process == 0) return null;
        try { return TryGetProcessImagePath(process); }
        finally { CloseHandle(process); }
    }

    internal static bool TrySendCopyData(nint window, nuint protocol, byte[] payload, uint timeoutMs, out nuint result)
    {
        nint bytes = Marshal.AllocHGlobal(payload.Length);
        try
        {
            Marshal.Copy(payload, 0, bytes, payload.Length);
            var data = new CopyData { Protocol = protocol, Bytes = payload.Length, Data = bytes };
            return SendMessageTimeoutW(window, WmCopyData, 0, ref data, SmtoFlags, timeoutMs, out result) != 0;
        }
        finally { Marshal.FreeHGlobal(bytes); }
    }

    internal static bool TrySendWindowCommand(nint window, nuint protocol, int command, int argument, uint timeoutMs, out nuint result)
    {
        nint memory = Marshal.AllocHGlobal(12);
        try
        {
            Marshal.WriteInt32(memory, 0, 1);
            Marshal.WriteInt32(memory, 4, command);
            Marshal.WriteInt32(memory, 8, argument);
            var data = new CopyData { Protocol = protocol, Bytes = 12, Data = memory };
            return SendMessageTimeoutW(window, WmCopyData, 0, ref data, SmtoFlags, timeoutMs, out result) != 0;
        }
        finally { Marshal.FreeHGlobal(memory); }
    }
}
