using System.ComponentModel;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text;
using System.Windows.Interop;
using System.Windows.Threading;
using war3launcherWPF.Utils;
using static war3launcherWPF.Utils.Win32Native;

namespace war3launcherWPF.Services;

// Warcraft III expects UTF-8 bytes in CF_TEXT, not Unicode clipboard text.
public sealed class ChatNative(nint owner, string? basePath = null) : IChatTransport
{
    private readonly GameWindowTarget _target = new(basePath ?? GameDirectory.Current);
    public nint FindTarget() => _target.Find(IsWindowVisible);
    private bool Valid(nint target) => _target.IsCurrent(target) && IsWindowVisible(target);

    public async Task CopyAsync(string text, CancellationToken token)
    {
        if (text.Contains('\0')) throw new ArgumentException("文字不可包含空字元。");
        byte[] bytes = Encoding.UTF8.GetBytes(text + "\0");
        nint memory = GlobalAlloc(2, (nuint)bytes.Length);
        if (memory == 0) throw new Win32Exception();
        bool opened = false;
        try
        {
            nint data = GlobalLock(memory);
            if (data == 0) throw new Win32Exception();
            try { Marshal.Copy(bytes, 0, data, bytes.Length); }
            finally { GlobalUnlock(memory); }
            for (int i = 0; i < 5; i++)
            {
                token.ThrowIfCancellationRequested();
                if (OpenClipboard(owner)) { opened = true; break; }
                await Task.Delay(30, token);
            }
            if (!opened) throw new InvalidOperationException("剪貼簿正被其他程式使用，請重試。");
            if (!EmptyClipboard() || SetClipboardData(1, memory) == 0) throw new Win32Exception();
            memory = 0; // Ownership transferred to Windows.
        }
        finally { if (opened) CloseClipboard(); if (memory != 0) GlobalFree(memory); }
    }

    public async Task SendLineAsync(nint target, string text, ChatConfig config, CancellationToken token)
    {
        using var typing = KeyboardHookManager.SuspendActions();
        if (!Valid(target)) throw new InvalidOperationException("魔獸視窗已關閉。");
        if (config.OpenChat) { await PressAsync(target, [0x0D], config.KeyDelay, token); await Task.Delay(30, token); }
        _target.Require(target);
        await CopyAsync(text, token);
        await Task.Delay(10, token);
        await PressAsync(target, [0x11, 0x56], config.KeyDelay, token);
        await Task.Delay(10, token);
        await PressAsync(target, [0x0D], config.KeyDelay, token);
    }

    private async Task PressAsync(nint target, uint[] keys, double delay, CancellationToken token)
    {
        int pressed = 0;
        bool completed = false;
        try
        {
            foreach (uint key in keys) { token.ThrowIfCancellationRequested(); pressed++; SendKey(target, key, false); }
            await Task.Delay(TimeSpan.FromSeconds(delay), token);
            completed = true;
        }
        finally
        {
            bool released = true;
            for (int i = pressed - 1; i >= 0; i--) released &= SendKey(target, keys[i], true, ignoreFailure: true);
            if (completed && !released) throw new InvalidOperationException("遊戲未回應按鍵釋放，已停止發送。");
        }
    }

    private bool SendKey(nint target, uint key, bool up, bool ignoreFailure = false)
    {
        if (!_target.IsCurrent(target))
            return ignoreFailure ? false : throw new InvalidOperationException("魔獸視窗已關閉或已變更，已停止發送。");
        uint flags = 1u | (MapVirtualKeyW(key, 0) << 16) | (up ? 0xC0000000u : 0u);
        KeyboardHookManager.ObservePostedChatKey(target, key, up);
        var result = SendMessageTimeoutW(target, up ? 0x101u : 0x100u, (nuint)key, unchecked((nint)(int)flags), 2, 250, out _);
        if (result == 0 && !ignoreFailure) throw new InvalidOperationException("遊戲未回應按鍵，請確認遊戲與啟動器的權限一致。");
        return result != 0;
    }
}

public sealed class ChatHotkeys : IDisposable
{
    private const int MaxFastUnsettledOwnershipRetries = 6;
    internal const long DefaultUnsettledBackoffMs = 4000;
    internal const int FastWatchIntervalMs = 500, MidWatchIntervalMs = 2000, IdleWatchIntervalMs = 4000;

    private sealed record SyncedWindowEntry(
        uint ProcessId, string? ImagePath, bool HasOwnerProperty, uint InputGeneration,
        long Version, bool Settled, int UnsettledRetries, long LastQueryTickMs, string?[] Errors);

    private readonly record struct TargetEvaluationResult(
        Dictionary<nint, SyncedWindowEntry>? Synced, string?[]? Errors,
        bool FailClosedUnknown, bool NeedsApply, Exception? FailedException);

    private static readonly object SharedGate = new();
    private static readonly Dictionary<(nint Handle, uint Modifiers, uint Key), List<(ChatHotkeys Owner, int Id)>> SharedRegistrations = new();

    private readonly HwndSource _source;
    private readonly Dictionary<int, string> _texts = new();
    private readonly Dictionary<int, (uint Modifiers, uint Key)> _registeredChords = new();
    private readonly Dictionary<nint, SyncedWindowEntry> _syncedWindows = new();
    private readonly Action<string> _send;
    private readonly int _firstId;
    private readonly DispatcherTimer _watch = new(DispatcherPriority.Background) { Interval = TimeSpan.FromMilliseconds(FastWatchIntervalMs) };
    private Func<ChatBinding[], Task<string?[]>>? _ownership;
    private Func<ChatBinding[], RuntimeInputOwnership.LocalOwnershipSnapshot>? _localOwnership;
    private Func<RuntimeInputOwnership.TargetEnumeration>? _enumerateTargets;
    private Func<WfeGraphicsRefresh.Target, ChatBinding[], string?[], Stopwatch, RuntimeInputOwnership.TargetQueryResult>? _queryTarget;
    private Action<string>? _status;
    private ChatBinding[] _desired = [];
    private bool[] _suspended = [];
    private long _version, _lastEvaluatedVersion = -1, _unsettledBackoffMs = DefaultUnsettledBackoffMs;
    private bool _lastSynchronized = true, _lastFailClosedUnknown, _checking, _disposed;
    private object? _lastConfigToken;
    private Func<long> _clockMs = static () => Environment.TickCount64;

    public ChatHotkeys(nint owner, Action<string> send, int firstId = 0x5100)
    {
        _source = HwndSource.FromHwnd(owner) ?? throw new InvalidOperationException("啟動器視窗尚未建立。");
        _send = send; _firstId = firstId;
        _source.AddHook(Hook);
        _watch.Tick += CheckOwnership;
    }

    internal TimeSpan WatchInterval => _watch.Interval;
    internal long CurrentVersion => _version;
    internal int TrackedWindowCount => _syncedWindows.Count;
    internal Task CheckOwnershipNowAsync() => CheckOwnershipCoreAsync();

    private void ResetWatchCadence()
    {
        if (_watch.Interval <= TimeSpan.FromMilliseconds(IdleWatchIntervalMs))
            _watch.Interval = TimeSpan.FromMilliseconds(FastWatchIntervalMs);
    }

    private void BackoffWatchCadence()
    {
        var current = _watch.Interval;
        if (current > TimeSpan.FromMilliseconds(IdleWatchIntervalMs)) return;
        if (current < TimeSpan.FromMilliseconds(MidWatchIntervalMs)) _watch.Interval = TimeSpan.FromMilliseconds(MidWatchIntervalMs);
        else if (current < TimeSpan.FromMilliseconds(IdleWatchIntervalMs)) _watch.Interval = TimeSpan.FromMilliseconds(IdleWatchIntervalMs);
    }

    internal void ConfigureUnsettledBackoffForTesting(Func<long> clockMs, long backoffMs)
    {
        _clockMs = clockMs ?? throw new ArgumentNullException(nameof(clockMs));
        _unsettledBackoffMs = Math.Max(0, backoffMs);
    }

    internal bool TryGetSyncedWindowVersion(nint hwnd, out long version)
    {
        if (_syncedWindows.TryGetValue(hwnd, out var entry)) { version = entry.Version; return true; }
        version = 0; return false;
    }

    internal void WatchOwnership(Func<ChatBinding[], Task<string?[]>> ownership, Action<string> status) =>
        ConfigureWatch(ownership, null, null, null, status);

    internal void WatchOwnership(
        Func<ChatBinding[], RuntimeInputOwnership.LocalOwnershipSnapshot> localOwnership,
        Func<RuntimeInputOwnership.TargetEnumeration> enumerateTargets,
        Func<WfeGraphicsRefresh.Target, ChatBinding[], string?[], Stopwatch, RuntimeInputOwnership.TargetQueryResult> queryTarget,
        Action<string> status) =>
        ConfigureWatch(null, localOwnership, enumerateTargets, queryTarget, status);

    private void ConfigureWatch(
        Func<ChatBinding[], Task<string?[]>>? ownership,
        Func<ChatBinding[], RuntimeInputOwnership.LocalOwnershipSnapshot>? localOwnership,
        Func<RuntimeInputOwnership.TargetEnumeration>? enumerateTargets,
        Func<WfeGraphicsRefresh.Target, ChatBinding[], string?[], Stopwatch, RuntimeInputOwnership.TargetQueryResult>? queryTarget,
        Action<string> status)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        (_ownership, _localOwnership, _enumerateTargets, _queryTarget, _status) = (ownership, localOwnership, enumerateTargets, queryTarget, status);
        ResetOwnershipTracking(); ResetWatchCadence(); ++_version;
        if (_desired.Length > 0) _watch.Start();
    }

    private void ResetOwnershipTracking()
    {
        _syncedWindows.Clear(); _lastEvaluatedVersion = -1;
        _lastSynchronized = true; _lastConfigToken = null; _lastFailClosedUnknown = false;
    }

    private bool RegisterSlot(int id, ChatKey key, string text)
    {
        uint modifiers = key.Modifiers | 0x4000;
        var slotKey = (_source.Handle, modifiers, key.VirtualKey);
        lock (SharedGate)
        {
            if (SharedRegistrations.TryGetValue(slotKey, out var holders) && holders.Count > 0)
            {
                if (holders.Any(h => !ReferenceEquals(h.Owner, this) || h.Id != id)) return false;
            }
            else
            {
                if (!RegisterHotKey(_source.Handle, id, modifiers, key.VirtualKey)) return false;
                SharedRegistrations[slotKey] = [(this, id)];
            }
            _registeredChords[id] = (modifiers, key.VirtualKey);
            _texts[id] = text;
            return true;
        }
    }

    private void UnregisterSlot(int id)
    {
        _texts.Remove(id);
        if (!_registeredChords.Remove(id, out var chord)) { UnregisterHotKey(_source.Handle, id); return; }
        var slotKey = (_source.Handle, chord.Modifiers, chord.Key);
        lock (SharedGate)
        {
            if (!SharedRegistrations.TryGetValue(slotKey, out var holders)) { UnregisterHotKey(_source.Handle, id); return; }
            bool wasPrimary = holders.Count > 0 && ReferenceEquals(holders[0].Owner, this) && holders[0].Id == id;
            holders.RemoveAll(h => ReferenceEquals(h.Owner, this) && h.Id == id);
            if (wasPrimary)
            {
                UnregisterHotKey(_source.Handle, id);
                while (holders.Count > 0)
                {
                    var next = holders[0];
                    if (RegisterHotKey(_source.Handle, next.Id, chord.Modifiers, chord.Key)) break;
                    next.Owner._texts.Remove(next.Id); next.Owner._registeredChords.Remove(next.Id);
                    int slotIndex = next.Id - next.Owner._firstId - 1;
                    if ((uint)slotIndex < (uint)next.Owner._suspended.Length) next.Owner._suspended[slotIndex] = true;
                    holders.RemoveAt(0);
                }
            }
            if (holders.Count == 0) SharedRegistrations.Remove(slotKey);
        }
    }

    public string Apply(IEnumerable<ChatBinding> bindings, Func<ChatBinding, string?>? conflict = null)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        var prepared = bindings.Where(b => b.Enabled).Select(b => (Key: ChatKey.Parse(b.Key), Binding: b)).ToArray();
        if (prepared.Select(x => x.Key).Distinct().Count() != prepared.Length) throw new InvalidOperationException("有重複的快捷鍵。");
        Clear();
        _desired = prepared.Select(x => new ChatBinding { Key = x.Binding.Key, Text = x.Binding.Text, Enabled = true }).ToArray();
        _suspended = new bool[_desired.Length];
        var failed = new List<string>();
        var suspendedReasons = new List<string>();
        for (int i = 0; i < prepared.Length; i++)
        {
            var entry = prepared[i];
            if (conflict?.Invoke(entry.Binding) is string reason) { _suspended[i] = true; suspendedReasons.Add(reason); continue; }
            if (!RegisterSlot(_firstId + i + 1, entry.Key, entry.Binding.Text)) failed.Add(entry.Binding.Key);
        }
        if ((_ownership != null || _queryTarget != null) && _desired.Length > 0) { ResetWatchCadence(); _watch.Start(); }
        string message = $"已啟用 {_texts.Count} 個快捷鍵";
        if (suspendedReasons.FirstOrDefault() is string firstReason) message += $"；{firstReason}";
        if (failed.Count > 0) message += $"；無法註冊（可能被占用）：{string.Join("、", failed)}";
        return message;
    }

    public void Clear()
    {
        ++_version; _watch.Stop(); ResetWatchCadence(); ResetOwnershipTracking();
        _desired = []; _suspended = [];
        foreach (int id in _texts.Keys.ToArray()) UnregisterSlot(id);
        _texts.Clear(); _registeredChords.Clear();
    }

    private static string?[] OwnershipFailureErrors(int count, Exception error) =>
        Enumerable.Repeat<string?>("無法確認遊戲快捷鍵狀態，已暫停：" + error.Message, count).ToArray();

    private static bool HasUnsettledOwnedWindow(IEnumerable<SyncedWindowEntry> entries) =>
        entries.Any(entry => !entry.Settled && entry.HasOwnerProperty);

    private async void CheckOwnership(object? sender, EventArgs e) { try { await CheckOwnershipCoreAsync(); } catch { } }

    private void CommitOwnershipSnapshot(long version, bool synchronized, object? configToken, bool failClosed,
        ChatBinding[] rows, string?[] errors, Dictionary<nint, SyncedWindowEntry>? synced = null)
    {
        _syncedWindows.Clear();
        if (synced != null) foreach (var pair in synced) _syncedWindows[pair.Key] = pair.Value;
        _lastEvaluatedVersion = version; _lastSynchronized = synchronized;
        _lastConfigToken = configToken; _lastFailClosedUnknown = failClosed;
        ApplyOwnershipErrors(rows, errors);
    }

    private async Task CheckOwnershipCoreAsync()
    {
        if (_disposed || _checking || (_ownership == null && _queryTarget == null) || _desired.Length == 0) return;
        _checking = true;
        long version = _version;
        var rows = _desired;
        try
        {
            if (_ownership != null)
            {
                if (_lastEvaluatedVersion == version) { BackoffWatchCadence(); return; }
                string?[] errors;
                try { errors = await _ownership(rows); if (errors.Length != rows.Length) throw new InvalidOperationException("快捷鍵所有權查詢不完整。"); }
                catch (Exception error) { errors = OwnershipFailureErrors(rows.Length, error); ResetWatchCadence(); }
                if (_disposed || version != _version) return;
                _lastEvaluatedVersion = version;
                ApplyOwnershipErrors(rows, errors);
                return;
            }

            RuntimeInputOwnership.LocalOwnershipSnapshot local;
            try
            {
                local = _localOwnership!(rows);
                if (local.Errors.Length != rows.Length) throw new InvalidOperationException("快捷鍵所有權查詢不完整。");
            }
            catch (Exception error)
            {
                if (!_disposed && version == _version) { ResetOwnershipTracking(); ResetWatchCadence(); ApplyOwnershipErrors(rows, OwnershipFailureErrors(rows.Length, error)); }
                return;
            }

            bool localChanged = _lastEvaluatedVersion != version || _lastSynchronized != local.Synchronized || !ReferenceEquals(_lastConfigToken, local.ConfigToken);
            if (!local.AnyCandidate)
            {
                if (_disposed || version != _version) return;
                if (localChanged || _syncedWindows.Count > 0 || _lastFailClosedUnknown)
                {
                    CommitOwnershipSnapshot(version, local.Synchronized, local.ConfigToken, false, rows, local.Errors);
                    ResetWatchCadence();
                }
                else BackoffWatchCadence();
                return;
            }

            var prevSynced = localChanged ? new Dictionary<nint, SyncedWindowEntry>() : new Dictionary<nint, SyncedWindowEntry>(_syncedWindows);
            bool prevFailClosed = !localChanged && _lastFailClosedUnknown;
            var enumerateTargets = _enumerateTargets!;
            var queryTarget = _queryTarget!;

            var evaluation = await Task.Run(() => EvaluateTargets(
                enumerateTargets, queryTarget, rows, local, version, localChanged, prevSynced, prevFailClosed));
            if (_disposed || version != _version) return;

            if (evaluation.FailedException != null) { ResetOwnershipTracking(); ResetWatchCadence(); ApplyOwnershipErrors(rows, evaluation.Errors!); return; }

            if (evaluation.NeedsApply)
            {
                CommitOwnershipSnapshot(version, local.Synchronized, local.ConfigToken, evaluation.FailClosedUnknown, rows, evaluation.Errors!, evaluation.Synced);
                ResetWatchCadence();
            }
            else if (!evaluation.FailClosedUnknown)
            {
                if (!HasUnsettledOwnedWindow(_syncedWindows.Values)) BackoffWatchCadence();
                else ResetWatchCadence();
            }
        }
        finally { _checking = false; }
    }

    private TargetEvaluationResult EvaluateTargets(
        Func<RuntimeInputOwnership.TargetEnumeration> enumerateTargets,
        Func<WfeGraphicsRefresh.Target, ChatBinding[], string?[], Stopwatch, RuntimeInputOwnership.TargetQueryResult> queryTarget,
        ChatBinding[] rows, RuntimeInputOwnership.LocalOwnershipSnapshot local,
        long version, bool localSnapshotChanged,
        Dictionary<nint, SyncedWindowEntry> previousSynced, bool previousFailClosed)
    {
        try
        {
            var enumeration = enumerateTargets();
            if (enumeration.FailClosedUnknown)
            {
                var failErrors = (string?[])local.Errors.Clone();
                for (int i = 0; i < rows.Length; i++) if (failErrors[i] == null && rows[i].Enabled) failErrors[i] = RuntimeInputOwnership.Unknown;
                return new(new(), failErrors, true, localSnapshotChanged || !previousFailClosed || previousSynced.Count > 0, null);
            }

            var liveTargets = enumeration.Targets;
            var nextSynced = new Dictionary<nint, SyncedWindowEntry>(liveTargets.Length);
            var liveHandles = new HashSet<nint>(liveTargets.Length);
            bool queriedAny = false, windowsChanged = previousFailClosed;
            Stopwatch? budget = null;

            foreach (var live in liveTargets)
            {
                nint hwnd = live.Target.Window;
                liveHandles.Add(hwnd);
                long nowTick = _clockMs();
                bool sameIdentity = previousSynced.TryGetValue(hwnd, out var cached)
                    && cached.Version == version && cached.ProcessId == live.Target.ProcessId
                    && string.Equals(cached.ImagePath, live.Target.ImagePath, StringComparison.OrdinalIgnoreCase)
                    && cached.HasOwnerProperty == live.HasOwnerProperty && cached.InputGeneration == live.InputGeneration;

                if (sameIdentity)
                {
                    bool settledOrUnattached = cached!.Settled || !live.HasOwnerProperty;
                    bool inUnsettledBackoff = !settledOrUnattached
                        && cached.UnsettledRetries >= MaxFastUnsettledOwnershipRetries
                        && nowTick >= cached.LastQueryTickMs
                        && (nowTick - cached.LastQueryTickMs) < _unsettledBackoffMs;
                    if (settledOrUnattached || inUnsettledBackoff) { nextSynced[hwnd] = cached; continue; }
                }

                if (!previousSynced.ContainsKey(hwnd)) windowsChanged = true;
                budget ??= Stopwatch.StartNew();
                var outcome = queryTarget(live.Target, rows, local.Errors, budget);
                if (outcome.Errors.Length != rows.Length) throw new InvalidOperationException("快捷鍵所有權查詢不完整。");

                int retries = outcome.Settled ? 0 : sameIdentity ? Math.Min(cached!.UnsettledRetries + 1, MaxFastUnsettledOwnershipRetries + 1) : 1;
                nextSynced[hwnd] = new(live.Target.ProcessId, live.Target.ImagePath, live.HasOwnerProperty,
                    live.InputGeneration, version, outcome.Settled, retries, _clockMs(), outcome.Errors);
                queriedAny = true;
            }

            if (!windowsChanged && previousSynced.Keys.Any(oldHwnd => !liveHandles.Contains(oldHwnd))) windowsChanged = true;
            if (!(localSnapshotChanged || queriedAny || windowsChanged)) return new(nextSynced, null, false, false, null);

            var combined = (string?[])local.Errors.Clone();
            foreach (var entry in nextSynced.Values)
                for (int i = 0; i < rows.Length; i++)
                    if (combined[i] == null && entry.Errors[i] != null) combined[i] = entry.Errors[i];
            return new(nextSynced, combined, false, true, null);
        }
        catch (Exception error) { return new(null, OwnershipFailureErrors(rows.Length, error), false, true, error); }
    }

    private void ApplyOwnershipErrors(ChatBinding[] rows, string?[] errors)
    {
        bool changed = false;
        var failed = new List<string>();
        for (int i = 0; i < rows.Length; i++)
        {
            int id = _firstId + i + 1;
            if (errors[i] != null)
            {
                if (_texts.ContainsKey(id)) { UnregisterSlot(id); changed = true; }
                if (!_suspended[i]) changed = true;
                _suspended[i] = true;
            }
            else if (_suspended[i])
            {
                _suspended[i] = false; changed = true;
                if (!RegisterSlot(id, ChatKey.Parse(rows[i].Key), rows[i].Text)) failed.Add(rows[i].Key);
            }
        }
        if (changed)
            _status?.Invoke($"已啟用 {_texts.Count} 個快捷鍵" +
                (errors.FirstOrDefault(e => e != null) is string reason ? "；" + reason : "") +
                (failed.Count > 0 ? "；無法重新註冊（可能被占用）：" + string.Join("、", failed) : ""));
    }

    private nint Hook(nint hwnd, int msg, nint wparam, nint lparam, ref bool handled)
    {
        if (msg == 0x312 && _texts.TryGetValue((int)wparam, out string? text)) { handled = true; _send(text); }
        return 0;
    }

    public void Dispose()
    {
        if (_disposed) return;
        _disposed = true;
        Clear();
        _watch.Tick -= CheckOwnership;
        _source.RemoveHook(Hook);
    }
}
