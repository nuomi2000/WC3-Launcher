using System.ComponentModel;
using System.Diagnostics;
using System.Runtime.InteropServices;
using war3launcherWPF.Config;
using war3launcherWPF.Services;
using static war3launcherWPF.Utils.Win32Native;

namespace war3launcherWPF.Utils;

public static class KeyboardHookManager
{
    private const int WhKeyboardLl = 13;
    private const uint EventSystemForeground = 0x0003;
    private static readonly nint OwnInput = new(0x534F4441);
    // 物品欄六格在遊戲中的預設熱鍵：小鍵盤 7、8、4、5、1、2。
    private static readonly byte[] SlotTargets = [0x67, 0x68, 0x64, 0x65, 0x61, 0x62];
    private static volatile HotkeySettings _settings = new();

    public static HotkeySettings Settings { get => _settings; set => _settings = value ?? new(); }
    public static bool IsInventoryRemappingEnabled { get; set; }
    public static bool IsSmartCastEnabled { get; set; }
    public static bool IsViewDistanceControlEnabled { get; set; }
    public static string InGameMarkerName(int pid) => $"Local\\War3LauncherInGameSmartCast_{pid}";

    public static byte MapInventoryKey(HotkeySettings settings, int key)
    {
        var slots = settings.Slots;
        for (int i = 0; i < slots.Length; i++)
            if (HotkeySettings.ToVirtualKey(slots[i]) == key) return SlotTargets[i];
        return 0;
    }

    public static bool IsSmartCastKey(HotkeySettings settings, int key) =>
        key is >= 0x41 and <= 0x5A && !string.IsNullOrEmpty(settings.SmartCastKeys) &&
        (settings.SmartCastKeys.IndexOf((char)key) >= 0 || settings.SmartCastKeys.IndexOf((char)(key + 32)) >= 0);

    private static readonly LowLevelKeyboardProc Proc = HookCallback;
    private static readonly WinEventProc ForegroundProc = (_, _, window, _, _, _, _) => UpdateForegroundGame(window);
    private static readonly ChatInputGuard Guard = new();
    private static readonly HashSet<int> ConsumedKeys = new();
    private static nint _hook, _foregroundHook;
    private static ChatStateWarmup? _chatWarmup;
    private static int _foregroundGamePid, _busy, _typingOperations, _lastForegroundProcess, _markerPid;
    private static bool _markerPresent;
    private static long _markerCheckedAt;

    private static bool InGameHandles(int pid)
    {
        long now = Environment.TickCount64;
        if (pid != _markerPid || now - _markerCheckedAt > 1000)
            (_markerPid, _markerCheckedAt, _markerPresent) = (pid, now, EventExists(InGameMarkerName(pid)));
        return _markerPresent;
    }

    public static void Start()
    {
        EnsureUiThread();
        if (_hook != 0) return;
        _chatWarmup = new ChatStateWarmup(pid => ServiceContainer.GameMemoryService.ReadChatState(pid));
        _foregroundHook = SetWinEventHook(EventSystemForeground, EventSystemForeground, 0, ForegroundProc, 0, 0, 0);
        UpdateForegroundGame(GetForegroundWindow());
        _hook = SetWindowsHookEx(WhKeyboardLl, Proc, GetModuleHandle(null), 0);
        if (_hook == 0)
        {
            int error = Marshal.GetLastWin32Error();
            ReleaseForegroundAndWarmup();
            throw new Win32Exception(error);
        }
        ServiceContainer.Logger.LogInformation("鍵盤鉤子已啟動，聊天保護已啟用。");
    }

    public static void Stop()
    {
        EnsureUiThread();
        if (_hook != 0) UnhookWindowsHookEx(_hook);
        _hook = 0;
        ReleaseForegroundAndWarmup();
        Volatile.Write(ref _foregroundGamePid, 0);
        ResetTrackingState();
    }

    private static void ReleaseForegroundAndWarmup()
    {
        if (_foregroundHook != 0) UnhookWinEvent(_foregroundHook);
        _foregroundHook = 0;
        _chatWarmup?.Dispose();
        _chatWarmup = null;
    }

    private static void ResetTrackingState()
    {
        ConsumedKeys.Clear();
        Guard.Reset();
        _lastForegroundProcess = _markerPid = 0;
        _markerPresent = false;
        _markerCheckedAt = 0;
    }

    private static void EnsureUiThread()
    {
        if (System.Windows.Application.Current?.Dispatcher is { } d && !d.CheckAccess())
            throw new InvalidOperationException("KeyboardHookManager 必須在 UI 執行緒上啟動或停止。");
    }

    public static IDisposable SuspendActions() => new TypingLease();

    public static void ObservePostedChatKey(nint window, uint key, bool up)
    {
        if (key != 0x0D && key != 0x1B) return;
        GetWindowThreadProcessId(window, out uint pid);
        if ((int)pid == Volatile.Read(ref _foregroundGamePid))
            Guard.Observe((int)pid, (int)key, !up, false, ReadChat((int)pid), Environment.TickCount64);
    }

    private sealed class TypingLease : IDisposable
    {
        private int _disposed;
        public TypingLease() { Interlocked.Increment(ref _typingOperations); Guard.LoseFocus(); }
        public void Dispose() { if (Interlocked.Exchange(ref _disposed, 1) == 0) Interlocked.Decrement(ref _typingOperations); }
    }

    public static int GetChatStatus() =>
        Volatile.Read(ref _foregroundGamePid) is int pid && pid != 0 && Volatile.Read(ref _typingOperations) == 0 ? ReadChat(pid) : -1;

    private static int ReadChat(int pid)
    {
        try { return ServiceContainer.GameMemoryService.TryReadChatStateFast(pid); }
        catch { return -1; }
    }

    private static void UpdateForegroundGame(nint window)
    {
        int gamePid = 0;
        try
        {
            GetWindowThreadProcessId(window, out uint pid);
            if (pid != 0)
            {
                using var process = Process.GetProcessById((int)pid);
                if (process.ProcessName.Equals("War3", StringComparison.OrdinalIgnoreCase) ||
                    process.ProcessName.Equals("Warcraft III", StringComparison.OrdinalIgnoreCase))
                    gamePid = (int)pid;
            }
        }
        catch { gamePid = 0; }
        Volatile.Write(ref _foregroundGamePid, gamePid);
        _chatWarmup?.SetProcess(gamePid);
    }

    private static bool ModifiersDown() =>
        (((ushort)GetAsyncKeyState(0x11) | (ushort)GetAsyncKeyState(0x12) | (ushort)GetAsyncKeyState(0x5B) | (ushort)GetAsyncKeyState(0x5C)) & 0x8000) != 0;

    internal static bool ProcessKeyForTesting(
        int msg, uint vkCode, uint flags, nint extraInfo, int pid,
        Func<int, bool>? inGameHandlesOverride = null, Func<int, int>? readChatOverride = null,
        Func<bool>? modifiersDownOverride = null, Action<byte, int>? dispatchCastOverride = null,
        Action<byte>? dispatchPressOverride = null)
    {
        bool down = msg is 0x100 or 0x104, up = msg is 0x101 or 0x105;
        if ((!down && !up) || extraInfo == OwnInput) return false;
        bool injected = (flags & 0x10) != 0;
        if (_lastForegroundProcess != pid) { Guard.LoseFocus(); _lastForegroundProcess = pid; }
        if (pid == 0 || (inGameHandlesOverride?.Invoke(pid) ?? InGameHandles(pid)))
            return up && !injected && ConsumedKeys.Remove((int)vkCode);

        int state = readChatOverride?.Invoke(pid) ?? ReadChat(pid);
        long now = Environment.TickCount64;
        bool altDown = (flags & 0x20) != 0 || (modifiersDownOverride == null && (GetAsyncKeyState(0x12) & 0x8000) != 0);
        Guard.Observe(pid, (int)vkCode, down, false, state, now, altDown: altDown);
        if (up) return !injected && ConsumedKeys.Remove((int)vkCode);

        bool modsDown = modifiersDownOverride?.Invoke() ?? ModifiersDown();
        if (injected || Volatile.Read(ref _busy) != 0 || Volatile.Read(ref _typingOperations) != 0 || modsDown || !Guard.CanAct(pid, state, now))
            return false;

        var settings = _settings;
        void DispatchCast(byte k) { if (dispatchCastOverride != null) dispatchCastOverride(k, pid); else _ = CastAsync(k, pid); }

        byte mapped = IsInventoryRemappingEnabled ? MapInventoryKey(settings, (int)vkCode) : (byte)0;
        if (mapped != 0)
        {
            ConsumedKeys.Add((int)vkCode);
            if (IsSmartCastEnabled && settings.InventorySmartCast) DispatchCast(mapped);
            else if (dispatchPressOverride != null) dispatchPressOverride(mapped);
            else Press(mapped);
            return true;
        }
        if (IsSmartCastEnabled && IsSmartCastKey(settings, (int)vkCode))
        {
            ConsumedKeys.Add((int)vkCode);
            DispatchCast((byte)vkCode);
            return true;
        }
        return false;
    }

    internal static void ResetStateForTesting()
    {
        ResetTrackingState();
        Volatile.Write(ref _busy, 0);
        Volatile.Write(ref _typingOperations, 0);
    }

    private static nint HookCallback(int code, nint message, nint data)
    {
        if (code < 0) return CallNextHookEx(_hook, code, message, data);
        try
        {
            int msg = (int)message;
            if (msg is 0x100 or 0x104 or 0x101 or 0x105)
            {
                var key = Marshal.PtrToStructure<KeyboardData>(data);
                if (ProcessKeyForTesting(msg, key.Key, key.Flags, key.ExtraInfo, Volatile.Read(ref _foregroundGamePid)))
                    return 1;
            }
        }
        catch (Exception ex) { try { ServiceContainer.Logger.LogWarning("鍵盤處理已略過：" + ex.Message); } catch { } }
        return CallNextHookEx(_hook, code, message, data);
    }

    private static async Task CastAsync(byte key, int pid)
    {
        Volatile.Write(ref _busy, 1);
        int revision = Guard.Revision;
        try
        {
            await SmartCastSequence.RunAsync(key,
                () => _hook != 0 && IsSmartCastEnabled && Volatile.Read(ref _typingOperations) == 0 &&
                    Guard.Revision == revision && Volatile.Read(ref _foregroundGamePid) == pid &&
                    Guard.CanAct(pid, ReadChat(pid), Environment.TickCount64),
                Press, Click, () => Task.Delay(Math.Clamp(_settings.SmartCastDelayMs, 0, 100)));
        }
        catch (Exception ex) { try { ServiceContainer.Logger.LogError("智能施法已停止", ex); } catch { } }
        finally { Volatile.Write(ref _busy, 0); }
    }

    private static void Press(params byte[] keys)
    {
        foreach (byte key in keys) keybd_event(key, 0, 0, OwnInput);
        for (int i = keys.Length - 1; i >= 0; i--) keybd_event(keys[i], 0, 2, OwnInput);
    }

    private static void Click()
    {
        mouse_event(2, 0, 0, 0, OwnInput);
        mouse_event(4, 0, 0, 0, OwnInput);
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct KeyboardData { public uint Key, ScanCode, Flags, Time; public nint ExtraInfo; }
}
