using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Threading;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Interop;
using System.Windows.Threading;
using war3launcherWPF;
using war3launcherWPF.Config;
using war3launcherWPF.Services;
using war3launcherWPF.Services.Interfaces;
using war3launcherWPF.Utils;
using war3launcherWPF.ViewModels;

internal static class LauncherPerfFixTests
{
    private const BindingFlags Hidden = BindingFlags.Instance | BindingFlags.NonPublic;

    public static void Run(string fixture, Action<bool, string> check)
    {
        string root = Path.Combine(fixture, "launcher-perf-m08");
        Directory.CreateDirectory(root);

        var previous = SynchronizationContext.Current;
        SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext(Dispatcher.CurrentDispatcher));
        try
        {
            TestChatHotkeysSteadyStateDedupAndLifecycle(root, check);
            TestChatHotkeysRealTimerDedupAndRuntimeOwnershipHelpers(root, check);
            TestChatHotkeysUnsettledBackoffRecovery(root, check);
            TestWar3ProcessMonitorLaaCache(root, check);
            TestKeyboardHookInGameHandlesShortCircuit(check);
            TestFontFixPageBackgroundPollingAndTimerLifecycle(root, check);
            TestFontFixTransientFailureAndBackgroundAutoInit(root, check);
            TestFontFixOffUiThreadAndSingleFind(root, check);
            TestChatHotkeysAdaptiveWatchBackoff(root, check);
            TestPerfMonitorThresholdAndGraphicsEnumerate(check);
            TestMainWindowWar3MemTimerPauseResume(check);
            TestMainWindowTrayBackgroundGuardOomAndExitRestore(root, check);
            TestChatPageQuickChatSaveAndProfileImportSync(root, check);
            TestFontPreviewTwoArgUriAndFallbackLabel(root, check);
            TestSodaFatRuntimeLockedMixFailsClosed(root, check);
            TestInstallerPreserveUserConfigsAndProgramDataRuntime(root, check);
        }
        finally
        {
            SynchronizationContext.SetSynchronizationContext(previous);
        }
    }

    private static void TestChatHotkeysSteadyStateDedupAndLifecycle(string root, Action<bool, string> check)
    {
        using var owner = new HwndSource(new HwndSourceParameters("M08 ChatHotkeys dedup fixture") { Width = 1, Height = 1, WindowStyle = 0 });
        using var hotkeys = new ChatHotkeys(owner.Handle, _ => { }, 0x7E00);
        // Disable background timer interference in the deterministic step-by-step state test;
        // real 500ms DispatcherTimer behavior is verified separately below.
        ((DispatcherTimer)typeof(ChatHotkeys).GetField("_watch", Hidden)!.GetValue(hotkeys)!).Interval = TimeSpan.FromMinutes(10);

        string exe1 = Path.Combine(root, "Game1", "War3.exe");
        string exe2 = Path.Combine(root, "Game2", "War3.exe");
        string exe3 = Path.Combine(root, "Game3", "War3.exe");
        var liveTargets = new List<RuntimeInputOwnership.LiveTarget>();
        var queryCalls = new Dictionary<nint, int>();
        var reservedByWindow = new Dictionary<nint, HashSet<string>>();
        var unsettledWindows = new HashSet<nint>();

        int CallsFor(nint hwnd) => queryCalls.TryGetValue(hwnd, out int count) ? count : 0;

        ChatBinding[] initialBindings =
        [
            new() { Key = "Ctrl+Alt+Shift+F9", Text = "msg-1", Enabled = true },
            new() { Key = "Ctrl+Alt+Shift+F8", Text = "msg-2", Enabled = true }
        ];

        int statusUpdates = 0;
        hotkeys.WatchOwnership(
            rows => RuntimeInputOwnership.LocalConflicts(null, synchronized: true, rows),
            () => new RuntimeInputOwnership.TargetEnumeration(liveTargets.ToArray(), FailClosedUnknown: false),
            (target, rows, localErrors, _) =>
            {
                queryCalls[target.Window] = CallsFor(target.Window) + 1;
                var errors = new string?[rows.Length];
                if (unsettledWindows.Contains(target.Window))
                {
                    for (int i = 0; i < rows.Length; i++)
                        if (rows[i].Enabled && localErrors[i] == null)
                            errors[i] = RuntimeInputOwnership.Unknown;
                    return new RuntimeInputOwnership.TargetQueryResult(errors, Settled: false);
                }

                reservedByWindow.TryGetValue(target.Window, out var reserved);
                for (int i = 0; i < rows.Length; i++)
                {
                    if (!rows[i].Enabled || localErrors[i] != null) continue;
                    if (reserved != null && reserved.Contains(rows[i].Key))
                        errors[i] = RuntimeInputOwnership.ReservedConflict;
                }
                return new RuntimeInputOwnership.TargetQueryResult(errors, Settled: true);
            },
            _ => ++statusUpdates);

        nint hwnd1 = (nint)0x1001;
        nint hwnd2 = (nint)0x1002;
        nint hwnd3 = (nint)0x1003;
        liveTargets.Add(new RuntimeInputOwnership.LiveTarget(
            new WfeGraphicsRefresh.Target(hwnd1, 1001, "Warcraft III", exe1),
            HasOwnerProperty: true,
            InputGeneration: 1));

        hotkeys.Apply(initialBindings);
        long v1 = hotkeys.CurrentVersion;
        for (int i = 0; i < 5; i++)
            Pump(hotkeys.CheckOwnershipNowAsync());

        bool steadySingleQuery = CallsFor(hwnd1) == 1
            && hotkeys.TrackedWindowCount == 1
            && hotkeys.TryGetSyncedWindowVersion(hwnd1, out long syncedV1)
            && syncedV1 == v1
            && ActiveCount(hotkeys) == 2;
        check(steadySingleQuery,
            "M-08 ChatHotkeys queries a settled game HWND exactly once at the same config version (0 WM_COPYDATA in steady state)");

        // New HWND appears with chord 0 reserved: only H2 is queried, H1 receives 0 queries.
        reservedByWindow[hwnd2] = ["Ctrl+Alt+Shift+F9"];
        liveTargets.Add(new RuntimeInputOwnership.LiveTarget(
            new WfeGraphicsRefresh.Target(hwnd2, 1002, "Warcraft III", exe2),
            HasOwnerProperty: true,
            InputGeneration: 1));

        for (int i = 0; i < 3; i++)
            Pump(hotkeys.CheckOwnershipNowAsync());

        bool newWindowQueriedOnceOnly = CallsFor(hwnd1) == 1
            && CallsFor(hwnd2) == 1
            && hotkeys.TrackedWindowCount == 2
            && hotkeys.TryGetSyncedWindowVersion(hwnd2, out long syncedV2)
            && syncedV2 == v1
            && ActiveCount(hotkeys) == 1;
        check(newWindowQueriedOnceOnly,
            "M-08 ChatHotkeys queries newly appeared game HWND once without re-querying already synced HWNDs");

        // Closing H2 prunes H2 from the tracked dictionary and resumes the suspended hotkey with 0 queries to H1.
        liveTargets.RemoveAll(t => t.Target.Window == hwnd2);
        Pump(hotkeys.CheckOwnershipNowAsync());
        Pump(hotkeys.CheckOwnershipNowAsync());

        bool closedPrunedAndResumed = CallsFor(hwnd1) == 1
            && CallsFor(hwnd2) == 1
            && hotkeys.TrackedWindowCount == 1
            && !hotkeys.TryGetSyncedWindowVersion(hwnd2, out _)
            && ActiveCount(hotkeys) == 2;
        check(closedPrunedAndResumed,
            "M-08 ChatHotkeys prunes closed HWNDs from tracked cache and resumes suspended hotkeys with 0 extra queries");

        // Process exit & restart reusing the same HWND value with a new PID triggers immediate re-sync once.
        reservedByWindow[hwnd1] = ["Ctrl+Alt+Shift+F8"];
        liveTargets.Clear();
        liveTargets.Add(new RuntimeInputOwnership.LiveTarget(
            new WfeGraphicsRefresh.Target(hwnd1, 2001, "Warcraft III", exe1),
            HasOwnerProperty: true,
            InputGeneration: 1));

        Pump(hotkeys.CheckOwnershipNowAsync());
        Pump(hotkeys.CheckOwnershipNowAsync());

        bool pidChangeResyncedOnce = CallsFor(hwnd1) == 2 && ActiveCount(hotkeys) == 1;

        // Full exit then game relaunch re-syncs cleanly once.
        liveTargets.Clear();
        Pump(hotkeys.CheckOwnershipNowAsync());
        bool clearedOnExit = hotkeys.TrackedWindowCount == 0 && ActiveCount(hotkeys) == 2;

        reservedByWindow.Remove(hwnd1);
        liveTargets.Add(new RuntimeInputOwnership.LiveTarget(
            new WfeGraphicsRefresh.Target(hwnd1, 2002, "Warcraft III", exe1),
            HasOwnerProperty: true,
            InputGeneration: 1));
        Pump(hotkeys.CheckOwnershipNowAsync());
        Pump(hotkeys.CheckOwnershipNowAsync());
        bool relaunchResyncedOnce = CallsFor(hwnd1) == 3 && hotkeys.TrackedWindowCount == 1 && ActiveCount(hotkeys) == 2;

        check(pidChangeResyncedOnce && clearedOnExit && relaunchResyncedOnce,
            "M-08 ChatHotkeys re-syncs once when a game exits and restarts (including recycled HWND with new PID)");

        // Updating hotkey settings via Apply bumps version and re-queries live HWNDs exactly once.
        hotkeys.Apply(
        [
            new() { Key = "Ctrl+Alt+Shift+F9", Text = "msg-1-updated", Enabled = true },
            new() { Key = "Ctrl+Alt+Shift+F8", Text = "msg-2-updated", Enabled = true }
        ]);
        long v2 = hotkeys.CurrentVersion;
        bool versionBumped = v2 > v1 && hotkeys.TrackedWindowCount == 0;
        for (int i = 0; i < 4; i++)
            Pump(hotkeys.CheckOwnershipNowAsync());

        bool versionResyncedOnce = versionBumped
            && CallsFor(hwnd1) == 4
            && hotkeys.TryGetSyncedWindowVersion(hwnd1, out long syncedAfterApply)
            && syncedAfterApply == v2
            && ActiveCount(hotkeys) == 2;
        check(versionResyncedOnce,
            "M-08 ChatHotkeys bumps config version on Apply and re-queries live game HWNDs once then returns to 0 steady-state queries");

        // In-game InputGeneration property bump triggers immediate single re-query (live hot reload / WM_APP+180 parity).
        reservedByWindow[hwnd1] = ["Ctrl+Alt+Shift+F9"];
        liveTargets[0] = new RuntimeInputOwnership.LiveTarget(
            new WfeGraphicsRefresh.Target(hwnd1, 2002, "Warcraft III", exe1),
            HasOwnerProperty: true,
            InputGeneration: 2);
        for (int i = 0; i < 3; i++)
            Pump(hotkeys.CheckOwnershipNowAsync());

        bool inputGenResyncedOnce = CallsFor(hwnd1) == 5 && ActiveCount(hotkeys) == 1;
        check(inputGenResyncedOnce,
            "M-08 ChatHotkeys re-queries once when native SodaFat.WindowControls.InputGen advances on a live window");

        // Window without OwnerProperty yet (startup race) does not hammer queries until OwnerProperty attaches.
        reservedByWindow.Remove(hwnd1);
        liveTargets[0] = new RuntimeInputOwnership.LiveTarget(
            new WfeGraphicsRefresh.Target(hwnd1, 2002, "Warcraft III", exe1),
            HasOwnerProperty: true,
            InputGeneration: 3);
        unsettledWindows.Add(hwnd3);
        liveTargets.Add(new RuntimeInputOwnership.LiveTarget(
            new WfeGraphicsRefresh.Target(hwnd3, 3003, "Warcraft III", exe3),
            HasOwnerProperty: false,
            InputGeneration: 0));
        for (int i = 0; i < 3; i++)
            Pump(hotkeys.CheckOwnershipNowAsync());

        bool unattachedNotHammered = CallsFor(hwnd3) == 1 && ActiveCount(hotkeys) == 0;

        unsettledWindows.Remove(hwnd3);
        liveTargets[1] = new RuntimeInputOwnership.LiveTarget(
            new WfeGraphicsRefresh.Target(hwnd3, 3003, "Warcraft III", exe3),
            HasOwnerProperty: true,
            InputGeneration: 1);
        for (int i = 0; i < 3; i++)
            Pump(hotkeys.CheckOwnershipNowAsync());

        bool attachedRecoversOnce = CallsFor(hwnd3) == 2 && ActiveCount(hotkeys) == 2 && statusUpdates > 0;
        check(unattachedNotHammered && attachedRecoversOnce,
            "M-08 ChatHotkeys avoids hammering newly started unattached game HWNDs and auto-recovers once OwnerProperty attaches");

        hotkeys.Clear();
        int totalBeforeClearCheck = CallsFor(hwnd1) + CallsFor(hwnd2) + CallsFor(hwnd3);
        Pump(hotkeys.CheckOwnershipNowAsync());
        int totalAfterClearCheck = CallsFor(hwnd1) + CallsFor(hwnd2) + CallsFor(hwnd3);
        check(hotkeys.TrackedWindowCount == 0 && ActiveCount(hotkeys) == 0 && totalBeforeClearCheck == totalAfterClearCheck,
            "M-08 ChatHotkeys.Clear resets tracked HWND cache and stops ownership polling");
    }

    private static void TestChatHotkeysRealTimerDedupAndRuntimeOwnershipHelpers(string root, Action<bool, string> check)
    {
        using var owner = new HwndSource(new HwndSourceParameters("M08 real timer dedup fixture") { Width = 1, Height = 1, WindowStyle = 0 });
        using var hotkeys = new ChatHotkeys(owner.Handle, _ => { }, 0x7E80);

        string exePath = Path.Combine(root, "TimerGame", "War3.exe");
        nint mockHwnd = (nint)0x2001;
        int timerQueryCount = 0;

        hotkeys.WatchOwnership(
            rows => RuntimeInputOwnership.LocalConflicts(null, synchronized: true, rows),
            () => new RuntimeInputOwnership.TargetEnumeration(
                [new RuntimeInputOwnership.LiveTarget(new WfeGraphicsRefresh.Target(mockHwnd, 4001, "Warcraft III", exePath), true, 1)],
                FailClosedUnknown: false),
            (target, rows, localErrors, budget) =>
            {
                Interlocked.Increment(ref timerQueryCount);
                return RuntimeInputOwnership.QueryTargetConflicts(
                    root,
                    target,
                    rows,
                    localErrors,
                    budget,
                    (_, _) => RuntimeInputOwnership.Free,
                    _ => true);
            },
            _ => { });

        hotkeys.Apply([new() { Key = "Ctrl+Alt+Shift+F9", Text = "timer-steady", Enabled = true }]);
        // Wait for the first 500ms tick deterministically, then wait across >=2 more ticks to verify 0 steady-state re-queries.
        PumpUntil(() => Volatile.Read(ref timerQueryCount) >= 1);
        Pump(Task.Delay(1100));
        int countAfterSteadyTimer = Volatile.Read(ref timerQueryCount);
        hotkeys.Clear();

        check(countAfterSteadyTimer == 1,
            $"M-08 ChatHotkeys real 500ms DispatcherTimer executes exactly 1 steady-state query across multiple ticks (actual={countAfterSteadyTimer})");

        // Verify RuntimeInputOwnership.EnumerateLiveTargets fail-closed guards & PID deduplication.
        WfeGraphicsRefresh.Target[] dupAndNoise =
        [
            new((nint)0x3001, 5001, "OtherWindow", exePath),
            new((nint)0x3002, 5002, "Warcraft III", Path.Combine(root, "notepad.exe")),
            new((nint)0x3003, 5003, "Warcraft III", exePath),
            new((nint)0x3004, 5003, "Warcraft III", exePath)
        ];
        var filtered = RuntimeInputOwnership.EnumerateLiveTargets(() => dupAndNoise, _ => true, _ => 7u);
        var missingImage = RuntimeInputOwnership.EnumerateLiveTargets(
            () => [new WfeGraphicsRefresh.Target((nint)0x3005, 5005, "Warcraft III", null)],
            _ => true,
            _ => 1u);
        var tooMany = RuntimeInputOwnership.EnumerateLiveTargets(
            () => Enumerable.Range(1, 17).Select(i => new WfeGraphicsRefresh.Target((nint)(0x4000 + i), (uint)(6000 + i), "Warcraft III", exePath)),
            _ => true,
            _ => 1u);

        int deadQueryCalls = 0;
        var deadOutcome = RuntimeInputOwnership.QueryTargetConflicts(
            root,
            new WfeGraphicsRefresh.Target((nint)0x3003, 5003, "Warcraft III", exePath),
            [new() { Key = "Ctrl+Alt+Shift+F9", Enabled = true }, new() { Key = "Ctrl+Alt+Shift+F8", Enabled = true }],
            localErrors: null,
            budget: Stopwatch.StartNew(),
            query: (_, _) => { deadQueryCalls++; return RuntimeInputOwnership.Free; },
            current: _ => false);

        check(!filtered.FailClosedUnknown
            && filtered.Targets.Length == 1
            && filtered.Targets[0].Target.Window == (nint)0x3003
            && filtered.Targets[0].InputGeneration == 7u
            && missingImage.FailClosedUnknown
            && tooMany.FailClosedUnknown
            && !deadOutcome.Settled
            && deadQueryCalls == 0
            && deadOutcome.Errors.All(e => e == RuntimeInputOwnership.Unknown),
            "M-08 RuntimeInputOwnership.EnumerateLiveTargets and QueryTargetConflicts preserve PID dedup, fail-closed guards, and pre-query identity checks");
    }

    private static void TestWar3ProcessMonitorLaaCache(string root, Action<bool, string> check)
    {
        War3ProcessMonitor.ClearLaaCache();

        string exePath = Path.Combine(root, "War3_CacheTest.exe");
        string otherPath = Path.Combine(root, "War3_OtherTest.exe");
        DateTime t0 = new(2026, 11, 22, 12, 0, 0, DateTimeKind.Utc);

        File.WriteAllBytes(exePath, BuildMinimalPeHeader(largeAddressAware: true, totalSize: 512));
        File.SetLastWriteTimeUtc(exePath, t0);

        long reads0 = War3ProcessMonitor.LaaDiskReadCount;

        // 1. Repeated calls with same (exePath, length, lastWriteTimeUtc) including case/relative variants must hit cache.
        bool r1 = War3ProcessMonitor.CheckExeLargeAddressAware(exePath);
        bool r2 = War3ProcessMonitor.CheckExeLargeAddressAware(exePath);
        bool r3 = War3ProcessMonitor.CheckExeLargeAddressAware(exePath.ToUpperInvariant());
        bool r4 = War3ProcessMonitor.CheckExeLargeAddressAware(Path.Combine(root, ".", "War3_CacheTest.exe"));
        long readsAfterHits = War3ProcessMonitor.LaaDiskReadCount;
        check(r1 && r2 && r3 && r4 && readsAfterHits == reads0 + 1,
            $"M-08 War3ProcessMonitor caches LAA PE header by normalized path/size/mtime (reads={readsAfterHits - reads0})");

        // 2. Same size (512 bytes) but modified LastWriteTimeUtc invalidates cache and re-reads once.
        DateTime t1 = t0.AddSeconds(10);
        File.WriteAllBytes(exePath, BuildMinimalPeHeader(largeAddressAware: false, totalSize: 512));
        File.SetLastWriteTimeUtc(exePath, t1);

        bool mtime1 = War3ProcessMonitor.CheckExeLargeAddressAware(exePath);
        bool mtime2 = War3ProcessMonitor.CheckExeLargeAddressAware(exePath);
        long readsAfterMtime = War3ProcessMonitor.LaaDiskReadCount;
        check(!mtime1 && !mtime2 && readsAfterMtime == reads0 + 2,
            $"M-08 War3ProcessMonitor invalidates LAA cache on LastWriteTimeUtc change even with identical file size (reads={readsAfterMtime - reads0})");

        // 3. Same LastWriteTimeUtc (t1) but changed FileLength (1024 bytes) invalidates cache and re-reads once.
        File.WriteAllBytes(exePath, BuildMinimalPeHeader(largeAddressAware: true, totalSize: 1024));
        File.SetLastWriteTimeUtc(exePath, t1);

        bool size1 = War3ProcessMonitor.CheckExeLargeAddressAware(exePath);
        bool size2 = War3ProcessMonitor.CheckExeLargeAddressAware(exePath);
        long readsAfterSize = War3ProcessMonitor.LaaDiskReadCount;
        check(size1 && size2 && readsAfterSize == reads0 + 3,
            $"M-08 War3ProcessMonitor invalidates LAA cache on file length change even with identical LastWriteTimeUtc (reads={readsAfterSize - reads0})");

        // 4. Separate path caches independently without evicting the first path.
        File.WriteAllBytes(otherPath, BuildMinimalPeHeader(largeAddressAware: false, totalSize: 512));
        File.SetLastWriteTimeUtc(otherPath, t0);
        bool other1 = War3ProcessMonitor.CheckExeLargeAddressAware(otherPath);
        bool other2 = War3ProcessMonitor.CheckExeLargeAddressAware(otherPath);
        bool firstStillCached = War3ProcessMonitor.CheckExeLargeAddressAware(exePath);
        long readsAfterOther = War3ProcessMonitor.LaaDiskReadCount;
        check(!other1 && !other2 && firstStillCached && readsAfterOther == reads0 + 4,
            "M-08 War3ProcessMonitor tracks independent LAA cache entries per executable path");

        // 5. Transient exclusive lock failure must not poison the cache with false.
        DateTime t2 = t1.AddSeconds(10);
        File.SetLastWriteTimeUtc(exePath, t2);
        bool lockedResult;
        using (var exclusiveLock = new FileStream(exePath, FileMode.Open, FileAccess.ReadWrite, FileShare.None))
        {
            lockedResult = War3ProcessMonitor.CheckExeLargeAddressAware(exePath);
        }
        bool recoveredAfterUnlock = War3ProcessMonitor.CheckExeLargeAddressAware(exePath);
        long readsAfterUnlock = War3ProcessMonitor.LaaDiskReadCount;
        bool cachedAfterRecover = War3ProcessMonitor.CheckExeLargeAddressAware(exePath);
        long readsAfterRecoverHit = War3ProcessMonitor.LaaDiskReadCount;
        check(!lockedResult && recoveredAfterUnlock && cachedAfterRecover && readsAfterRecoverHit == readsAfterUnlock,
            "M-08 War3ProcessMonitor does not poison LAA cache on transient FileStream lock failure and caches subsequent successful read");

        // 6. Deleting file invalidates cached true immediately without disk read, and recreating re-reads cleanly.
        File.Delete(exePath);
        long readsBeforeMissing = War3ProcessMonitor.LaaDiskReadCount;
        bool deletedResult = War3ProcessMonitor.CheckExeLargeAddressAware(exePath);
        long readsAfterMissing = War3ProcessMonitor.LaaDiskReadCount;
        File.WriteAllBytes(exePath, BuildMinimalPeHeader(largeAddressAware: true, totalSize: 512));
        File.SetLastWriteTimeUtc(exePath, t2.AddSeconds(5));
        bool recreatedResult = War3ProcessMonitor.CheckExeLargeAddressAware(exePath);
        long readsAfterRecreate = War3ProcessMonitor.LaaDiskReadCount;
        check(!deletedResult && readsAfterMissing == readsBeforeMissing && recreatedResult && readsAfterRecreate == readsBeforeMissing + 1,
            "M-08 War3ProcessMonitor evicts LAA cache entry when executable disappears and re-reads once recreated");
    }

    private static void TestKeyboardHookInGameHandlesShortCircuit(Action<bool, string> check)
    {
        const int WmKeyDown = 0x100;
        const int WmKeyUp = 0x101;
        const uint Vk1 = 0x31;
        const uint VkQ = 0x51;
        const uint VkEnter = 0x0D;

        var savedSettings = KeyboardHookManager.Settings;
        bool savedInv = KeyboardHookManager.IsInventoryRemappingEnabled;
        bool savedSkill = KeyboardHookManager.IsSmartCastEnabled;

        try
        {
            KeyboardHookManager.ResetStateForTesting();
            KeyboardHookManager.Settings = new HotkeySettings
            {
                Slot1 = "1",
                SmartCastKeys = "Q",
                InventorySmartCast = true
            };
            KeyboardHookManager.IsInventoryRemappingEnabled = true;
            KeyboardHookManager.IsSmartCastEnabled = true;

            int pid127a = 900001 + (Environment.ProcessId & 0x7FFF);
            int pidLegacy = pid127a + 1;
            int readChatCalls = 0;
            int modifiersCalls = 0;
            int inGameOverrideCalls = 0;
            var castKeys = new List<byte>();
            var pressKeys = new List<byte>();
            int chatState = 0;

            // 1) Real Win32 named event for 1.27a in-game SmartCast short-circuits BEFORE ReadChat on keydown & keyup.
            using (new EventWaitHandle(false, EventResetMode.ManualReset, KeyboardHookManager.InGameMarkerName(pid127a)))
            {
                bool allPassedThrough = true;
                for (int i = 0; i < 5; i++)
                {
                    foreach (uint vk in new[] { Vk1, VkQ, VkEnter })
                    {
                        allPassedThrough &= !KeyboardHookManager.ProcessKeyForTesting(
                            WmKeyDown, vk, 0, 0, pid127a,
                            inGameHandlesOverride: null,
                            readChatOverride: _ => { Interlocked.Increment(ref readChatCalls); return chatState; },
                            modifiersDownOverride: () => { Interlocked.Increment(ref modifiersCalls); return false; },
                            dispatchCastOverride: (k, _) => castKeys.Add(k),
                            dispatchPressOverride: k => pressKeys.Add(k));
                        allPassedThrough &= !KeyboardHookManager.ProcessKeyForTesting(
                            WmKeyUp, vk, 0, 0, pid127a,
                            inGameHandlesOverride: null,
                            readChatOverride: _ => { Interlocked.Increment(ref readChatCalls); return chatState; },
                            modifiersDownOverride: () => { Interlocked.Increment(ref modifiersCalls); return false; },
                            dispatchCastOverride: (k, _) => castKeys.Add(k),
                            dispatchPressOverride: k => pressKeys.Add(k));
                    }
                }
                check(allPassedThrough && readChatCalls == 0 && modifiersCalls == 0 && castKeys.Count == 0 && pressKeys.Count == 0,
                    "R-11 KeyboardHookManager checks InGameHandles(pid) before ReadChat(pid), achieving 0 ReadProcessMemory calls on 1.27a keydown and keyup");
            }

            // 2) Non-1.27a / unmanaged PID preserves chat-state detection, inventory remapping, and smart-cast behavior.
            KeyboardHookManager.ResetStateForTesting();
            readChatCalls = 0;
            castKeys.Clear();
            pressKeys.Clear();
            chatState = 0;

            bool invDownConsumed = KeyboardHookManager.ProcessKeyForTesting(
                WmKeyDown, Vk1, 0, 0, pidLegacy,
                inGameHandlesOverride: null,
                readChatOverride: _ => { Interlocked.Increment(ref readChatCalls); return chatState; },
                modifiersDownOverride: () => false,
                dispatchCastOverride: (k, _) => castKeys.Add(k),
                dispatchPressOverride: k => pressKeys.Add(k));
            bool invUpConsumed = KeyboardHookManager.ProcessKeyForTesting(
                WmKeyUp, Vk1, 0, 0, pidLegacy,
                inGameHandlesOverride: null,
                readChatOverride: _ => { Interlocked.Increment(ref readChatCalls); return chatState; },
                modifiersDownOverride: () => false,
                dispatchCastOverride: (k, _) => castKeys.Add(k),
                dispatchPressOverride: k => pressKeys.Add(k));
            bool skillDownConsumed = KeyboardHookManager.ProcessKeyForTesting(
                WmKeyDown, VkQ, 0, 0, pidLegacy,
                inGameHandlesOverride: null,
                readChatOverride: _ => { Interlocked.Increment(ref readChatCalls); return chatState; },
                modifiersDownOverride: () => false,
                dispatchCastOverride: (k, _) => castKeys.Add(k),
                dispatchPressOverride: k => pressKeys.Add(k));
            bool skillUpConsumed = KeyboardHookManager.ProcessKeyForTesting(
                WmKeyUp, VkQ, 0, 0, pidLegacy,
                inGameHandlesOverride: null,
                readChatOverride: _ => { Interlocked.Increment(ref readChatCalls); return chatState; },
                modifiersDownOverride: () => false,
                dispatchCastOverride: (k, _) => castKeys.Add(k),
                dispatchPressOverride: k => pressKeys.Add(k));

            chatState = 1; // Chat open -> must not remap.
            bool chatBlocked = !KeyboardHookManager.ProcessKeyForTesting(
                WmKeyDown, Vk1, 0, 0, pidLegacy,
                inGameHandlesOverride: null,
                readChatOverride: _ => { Interlocked.Increment(ref readChatCalls); return chatState; },
                modifiersDownOverride: () => false,
                dispatchCastOverride: (k, _) => castKeys.Add(k),
                dispatchPressOverride: k => pressKeys.Add(k));

            check(invDownConsumed && invUpConsumed && skillDownConsumed && skillUpConsumed && chatBlocked &&
                  readChatCalls == 5 && castKeys.Count == 2 && castKeys[0] == 0x67 && castKeys[1] == (byte)'Q',
                "R-11 KeyboardHookManager preserves ReadChat chat protection and remapping/smart-cast when InGameHandles(pid) is false");

            // 3) Consumed keyup cleanup across transition to InGameHandles + pid==0 fast exit without ReadChat/ModifiersDown.
            KeyboardHookManager.ResetStateForTesting();
            readChatCalls = 0;
            modifiersCalls = 0;
            chatState = 0;
            bool downBeforeTakeover = KeyboardHookManager.ProcessKeyForTesting(
                WmKeyDown, Vk1, 0, 0, pidLegacy,
                inGameHandlesOverride: _ => false,
                readChatOverride: _ => { Interlocked.Increment(ref readChatCalls); return 0; },
                modifiersDownOverride: () => false,
                dispatchCastOverride: (_, _) => { });
            int readsBeforeTakeoverUp = readChatCalls;
            bool upAfterTakeoverConsumed = KeyboardHookManager.ProcessKeyForTesting(
                WmKeyUp, Vk1, 0, 0, pidLegacy,
                inGameHandlesOverride: _ => true,
                readChatOverride: _ => { Interlocked.Increment(ref readChatCalls); return 0; },
                modifiersDownOverride: () => { Interlocked.Increment(ref modifiersCalls); return false; });

            bool desktopDownIgnored = !KeyboardHookManager.ProcessKeyForTesting(
                WmKeyDown, Vk1, 0, 0, 0,
                inGameHandlesOverride: _ => { Interlocked.Increment(ref inGameOverrideCalls); return false; },
                readChatOverride: _ => { Interlocked.Increment(ref readChatCalls); return 0; },
                modifiersDownOverride: () => { Interlocked.Increment(ref modifiersCalls); return false; });
            bool desktopUpIgnored = !KeyboardHookManager.ProcessKeyForTesting(
                WmKeyUp, Vk1, 0, 0, 0,
                inGameHandlesOverride: _ => { Interlocked.Increment(ref inGameOverrideCalls); return false; },
                readChatOverride: _ => { Interlocked.Increment(ref readChatCalls); return 0; },
                modifiersDownOverride: () => { Interlocked.Increment(ref modifiersCalls); return false; });

            check(downBeforeTakeover && upAfterTakeoverConsumed && readChatCalls == readsBeforeTakeoverUp &&
                  desktopDownIgnored && desktopUpIgnored && inGameOverrideCalls == 0 && modifiersCalls == 0,
                "R-11 KeyboardHookManager cleanly consumes orphan keyup on InGameHandles takeover and short-circuits pid==0 with 0 syscalls");
        }
        finally
        {
            KeyboardHookManager.ResetStateForTesting();
            KeyboardHookManager.Settings = savedSettings;
            KeyboardHookManager.IsInventoryRemappingEnabled = savedInv;
            KeyboardHookManager.IsSmartCastEnabled = savedSkill;
        }
    }

    private static void TestFontFixPageBackgroundPollingAndTimerLifecycle(string root, Action<bool, string> check)
    {
        using var owner = new HwndSource(new HwndSourceParameters("R11 FontFixPage perf fixture") { Width = 1, Height = 1, WindowStyle = 0 });
        using var hotkeys = new ChatHotkeys(owner.Handle, _ => { }, 0x7D00);
        using var page = new FontFixPage();
        var fakeWindow = new ProbeFontWindow();
        var service = new FontFixService(fakeWindow, (_, _) => Task.CompletedTask);
        typeof(FontFixPage).GetField("_service", Hidden)!.SetValue(page, service);
        typeof(FontFixPage).GetField("_hotkeys", Hidden)!.SetValue(page, hotkeys);

        int uiThreadId = Thread.CurrentThread.ManagedThreadId;

        // 1) UseTimer=false must NOT spin the UI DispatcherTimer.
        var disabledTimerSettings = new FontFixSettings
        {
            UseHotKey = false,
            FixKeyText = "",
            ShowKeyText = "",
            UseTimer = false,
            TimerInterval = 2,
            FixThreshold = 0,
            LockCursor = false
        };
        typeof(FontFixPage).GetMethod("Activate", Hidden)!.Invoke(page, [disabledTimerSettings]);
        bool stoppedWhenUseTimerOff = !page.IsPollingTimerEnabled;
        Pump(page.PollOnceForTestingAsync());
        bool zeroPollsWhenUseTimerOff = fakeWindow.FindCallCount == 0 && fakeWindow.RepairControllerCallCount == 0;
        check(stoppedWhenUseTimerOff && zeroPollsWhenUseTimerOff,
            "R-11 FontFixPage keeps polling DispatcherTimer stopped with 0 window probes when UseTimer is disabled");

        // 2) UseTimer=true uses >=2s interval, offloads Find() off the WPF UI thread, and skips redraw on missing/non-foreground windows.
        var enabledTimerSettings = new FontFixSettings
        {
            UseHotKey = false,
            FixKeyText = "",
            ShowKeyText = "",
            UseTimer = true,
            TimerInterval = 60,
            FixThreshold = 0,
            LockCursor = false
        };
        typeof(FontFixPage).GetMethod("Activate", Hidden)!.Invoke(page, [enabledTimerSettings]);
        bool timerEnabledWithCoarseInterval = page.IsPollingTimerEnabled && page.PollingTimerInterval >= TimeSpan.FromSeconds(2);

        // 2a) No game window found -> runs on background thread, 0 redraws.
        fakeWindow.Target = 0;
        fakeWindow.IsForeground = false;
        Pump(page.PollOnceForTestingAsync());
        bool missingOffUiNoRedraw = fakeWindow.FindCallCount == 1
            && fakeWindow.LastFindThreadId != uiThreadId
            && fakeWindow.RepairControllerCallCount == 0
            && fakeWindow.MoveCallCount == 0;

        // 2b) Game window exists but not foreground -> runs on background thread, 0 redraws.
        fakeWindow.Target = (nint)0x55AA;
        fakeWindow.IsForeground = false;
        Pump(page.PollOnceForTestingAsync());
        bool nonForegroundOffUiNoRedraw = fakeWindow.FindCallCount == 2
            && fakeWindow.LastFindThreadId != uiThreadId
            && fakeWindow.RepairControllerCallCount == 0
            && fakeWindow.MoveCallCount == 0;

        // 2c) Game window in foreground -> triggers repair once, then skips redundant Find() during TimerInterval cooldown.
        fakeWindow.IsForeground = true;
        Pump(page.PollOnceForTestingAsync());
        int findsAfterRepair = fakeWindow.FindCallCount;
        int repairsAfterFirst = fakeWindow.RepairControllerCallCount;
        Pump(page.PollOnceForTestingAsync());
        bool foregroundRepairedAndCooldownSkipsFind = repairsAfterFirst == 1
            && fakeWindow.RepairControllerCallCount == 1
            && fakeWindow.FindCallCount == findsAfterRepair;

        check(timerEnabledWithCoarseInterval && missingOffUiNoRedraw && nonForegroundOffUiNoRedraw && foregroundRepairedAndCooldownSkipsFind,
            "R-11 FontFixPage offloads EnumWindows/Find off UI thread, avoids non-foreground redraws, and skips polls during TimerInterval cooldown");

        // 3) StopRuntime stops timer and prevents an in-flight background poll from triggering a late redraw.
        typeof(FontFixPage).GetField("_lastRepair", Hidden)!.SetValue(page, 0L);
        using var enteredFind = new ManualResetEventSlim(false);
        using var releaseFind = new ManualResetEventSlim(false);
        fakeWindow.OnFind = () =>
        {
            enteredFind.Set();
            releaseFind.Wait(5000);
        };
        var inFlightPoll = page.PollOnceForTestingAsync();
        bool backgroundEntered = enteredFind.Wait(5000);
        typeof(FontFixPage).GetMethod("StopRuntime", Hidden)!.Invoke(page, null);
        bool timerStoppedOnStopRuntime = !page.IsPollingTimerEnabled;
        releaseFind.Set();
        Pump(inFlightPoll);
        fakeWindow.OnFind = null;
        check(backgroundEntered && timerStoppedOnStopRuntime && fakeWindow.RepairControllerCallCount == repairsAfterFirst,
            "R-11 FontFixPage.StopRuntime halts polling timer and blocks in-flight background polls from redrawing");

        // 4) GameWindowTarget remains thread-safe when Find() on a background thread races with UI-thread IsCurrent().
        string gameExe = Path.Combine(root, "War3.exe");
        nint targetHwnd = (nint)0x7788;
        var windowTarget = new GameWindowTarget(
            root,
            () => [new WfeGraphicsRefresh.Target(targetHwnd, 4321, "Warcraft III", gameExe)],
            _ => true);
        Exception? raceError = null;
        var t1 = Task.Run(() =>
        {
            try
            {
                for (int i = 0; i < 200; i++)
                    if (windowTarget.Find() != targetHwnd) throw new InvalidOperationException("Unexpected target HWND");
            }
            catch (Exception ex) { raceError = ex; }
        });
        var t2 = Task.Run(() =>
        {
            try
            {
                for (int i = 0; i < 200; i++)
                    _ = windowTarget.IsCurrent(targetHwnd);
            }
            catch (Exception ex) { raceError = ex; }
        });
        Task.WaitAll(t1, t2);
        check(raceError == null && windowTarget.IsCurrent(targetHwnd),
            "R-11 GameWindowTarget synchronizes selected-window dictionary across concurrent background Find and UI IsCurrent calls");
    }

    private static void TestMainWindowWar3MemTimerPauseResume(Action<bool, string> check)
    {
        bool purePolicyOk =
            !MainWindow.ShouldPauseWar3MemoryBadgeTimer(isClosed: false, WindowState.Normal, isHiddenToTray: false, isVisible: true) &&
            !MainWindow.ShouldPauseWar3MemoryBadgeTimer(isClosed: false, WindowState.Maximized, isHiddenToTray: false, isVisible: true) &&
            MainWindow.ShouldPauseWar3MemoryBadgeTimer(isClosed: false, WindowState.Minimized, isHiddenToTray: false, isVisible: true) &&
            MainWindow.ShouldPauseWar3MemoryBadgeTimer(isClosed: false, WindowState.Normal, isHiddenToTray: true, isVisible: true) &&
            MainWindow.ShouldPauseWar3MemoryBadgeTimer(isClosed: false, WindowState.Normal, isHiddenToTray: false, isVisible: false) &&
            MainWindow.ShouldPauseWar3MemoryBadgeTimer(isClosed: true, WindowState.Normal, isHiddenToTray: false, isVisible: true);

        var win = new MainWindow();
        bool simulatedVisible = true;
        int refreshCount = 0;
        try
        {
            win.StartWar3MemoryBadgeTimerForTesting(() => simulatedVisible, () => refreshCount++);
            bool startedOk = win.IsWar3MemoryBadgeTimerRunning && refreshCount == 1;

            // Minimizing pauses the timer without extra refresh; restoring immediately triggers 1 refresh & resumes.
            // Also invoke OnStateChanged to verify WM_SIZE notification never triggers a duplicate refresh.
            var onStateChanged = typeof(MainWindow).GetMethod("OnStateChanged", Hidden)!;
            win.WindowState = WindowState.Minimized;
            onStateChanged.Invoke(win, [EventArgs.Empty]);
            bool minimizedPaused = !win.IsWar3MemoryBadgeTimerRunning && refreshCount == 1;
            win.WindowState = WindowState.Normal;
            onStateChanged.Invoke(win, [EventArgs.Empty]);
            bool restoredResumed = win.IsWar3MemoryBadgeTimerRunning && refreshCount == 2;

            // Normal <-> Maximized keeps timer running without spurious immediate refresh.
            win.WindowState = WindowState.Maximized;
            onStateChanged.Invoke(win, [EventArgs.Empty]);
            bool maxNoDuplicate = win.IsWar3MemoryBadgeTimerRunning && refreshCount == 2;
            win.WindowState = WindowState.Normal;
            onStateChanged.Invoke(win, [EventArgs.Empty]);
            bool backNormalNoDuplicate = win.IsWar3MemoryBadgeTimerRunning && refreshCount == 2;

            // HideToTray pauses timer; RestoreFromTray immediately triggers 1 refresh & resumes.
            win.HideToTray();
            bool trayPaused = !win.IsWar3MemoryBadgeTimerRunning && win.IsHiddenToTray && refreshCount == 2;
            win.RestoreFromTray();
            bool trayResumed = win.IsWar3MemoryBadgeTimerRunning && !win.IsHiddenToTray && refreshCount == 3;

            // Visibility false pauses timer; visibility true immediately triggers 1 refresh & resumes.
            simulatedVisible = false;
            win.SyncWar3MemoryBadgeTimerState();
            bool hiddenPaused = !win.IsWar3MemoryBadgeTimerRunning && refreshCount == 3;
            simulatedVisible = true;
            win.SyncWar3MemoryBadgeTimerState();
            bool shownResumed = win.IsWar3MemoryBadgeTimerRunning && refreshCount == 4;

            // Unshown WPF windows skip WM_CLOSE/OnClosed on Close(); invoke OnClosed directly to exercise the close path.
            typeof(MainWindow).GetMethod("OnClosed", Hidden)!.Invoke(win, [EventArgs.Empty]);
            win.SyncWar3MemoryBadgeTimerState();
            bool closedStopped = !win.IsWar3MemoryBadgeTimerRunning && refreshCount == 4;

            check(purePolicyOk && startedOk && minimizedPaused && restoredResumed &&
                  maxNoDuplicate && backNormalNoDuplicate && trayPaused && trayResumed &&
                  hiddenPaused && shownResumed && closedStopped,
                $"R-11 MainWindow pauses _war3MemTimer when minimized or hidden to tray and triggers 1 immediate refresh upon restore/show (policy={purePolicyOk}, start={startedOk}, min={minimizedPaused}, rest={restoredResumed}, max={maxNoDuplicate}, norm={backNormalNoDuplicate}, trayP={trayPaused}, trayR={trayResumed}, hidP={hiddenPaused}, showR={shownResumed}, close={closedStopped}, count={refreshCount})");
        }
        finally
        {
            try { win.Close(); } catch { }
        }
    }

    private static void TestChatHotkeysUnsettledBackoffRecovery(string root, Action<bool, string> check)
    {
        using var owner = new HwndSource(new HwndSourceParameters("M08 backoff fixture") { Width = 1, Height = 1, WindowStyle = 0 });
        using var hotkeys = new ChatHotkeys(owner.Handle, _ => { }, 0x7EC0);
        ((DispatcherTimer)typeof(ChatHotkeys).GetField("_watch", Hidden)!.GetValue(hotkeys)!).Interval = TimeSpan.FromMinutes(10);

        long nowMs = 1000;
        hotkeys.ConfigureUnsettledBackoffForTesting(() => nowMs, 4000);

        string exePath = Path.Combine(root, "BackoffGame", "War3.exe");
        nint hwnd = (nint)0x6101;
        bool isLoadingMap = true;
        int queryCalls = 0;

        hotkeys.WatchOwnership(
            rows => RuntimeInputOwnership.LocalConflicts(null, synchronized: true, rows),
            () => new RuntimeInputOwnership.TargetEnumeration(
                [new RuntimeInputOwnership.LiveTarget(new WfeGraphicsRefresh.Target(hwnd, 6101, "Warcraft III", exePath), HasOwnerProperty: true, InputGeneration: 1)],
                FailClosedUnknown: false),
            (target, rows, localErrors, _) =>
            {
                queryCalls++;
                var errors = new string?[rows.Length];
                if (isLoadingMap)
                {
                    for (int i = 0; i < rows.Length; i++)
                        if (rows[i].Enabled && localErrors[i] == null)
                            errors[i] = RuntimeInputOwnership.Unknown;
                    return new RuntimeInputOwnership.TargetQueryResult(errors, Settled: false);
                }
                return new RuntimeInputOwnership.TargetQueryResult(errors, Settled: true);
            },
            _ => { });

        hotkeys.Apply(
        [
            new() { Key = "Ctrl+Alt+Shift+F9", Text = "b-1", Enabled = true },
            new() { Key = "Ctrl+Alt+Shift+F8", Text = "b-2", Enabled = true }
        ]);

        // 1) First 6 fast retries while map loading blocks War3 message pump.
        for (int i = 0; i < 6; i++)
        {
            nowMs += 500;
            Pump(hotkeys.CheckOwnershipNowAsync());
        }
        bool fastSixDone = queryCalls == 6 && ActiveCount(hotkeys) == 0;

        // 2) Inside 4s backoff window: no extra queries.
        nowMs += 1000;
        Pump(hotkeys.CheckOwnershipNowAsync());
        nowMs += 2500; // total +3500ms < 4000ms
        Pump(hotkeys.CheckOwnershipNowAsync());
        bool backedOffBefore4s = queryCalls == 6 && ActiveCount(hotkeys) == 0;

        // 3) After >=4s backoff, probes again even while still loading; then once map finishes, recovers automatically.
        nowMs += 600; // total +4100ms >= 4000ms
        Pump(hotkeys.CheckOwnershipNowAsync());
        bool retriedAfterBackoff = queryCalls == 7 && ActiveCount(hotkeys) == 0;

        isLoadingMap = false;
        nowMs += 4000;
        Pump(hotkeys.CheckOwnershipNowAsync());
        bool recoveredAfterMapLoad = queryCalls == 8 && ActiveCount(hotkeys) == 2;

        // 4) Once settled, returns to 0 steady-state queries even after long idle.
        nowMs += 20000;
        Pump(hotkeys.CheckOwnershipNowAsync());
        bool steadyAfterRecovery = queryCalls == 8 && ActiveCount(hotkeys) == 2;

        hotkeys.Clear();
        check(fastSixDone && backedOffBefore4s && retriedAfterBackoff && recoveredAfterMapLoad && steadyAfterRecovery,
            $"M-08 ChatHotkeys backs off unsettled queries to 4s instead of permanently short-circuiting and auto-recovers once game responds (fast6={fastSixDone}, backoff={backedOffBefore4s}, retry={retriedAfterBackoff}, rec={recoveredAfterMapLoad}, steady={steadyAfterRecovery})");
    }

    private static void TestFontFixTransientFailureAndBackgroundAutoInit(string root, Action<bool, string> check)
    {
        using var owner = new HwndSource(new HwndSourceParameters("FontFix transient fixture") { Width = 1, Height = 1, WindowStyle = 0 });
        using var hotkeys = new ChatHotkeys(owner.Handle, _ => { }, 0x7D40);
        using var page = new FontFixPage();
        var fakeWindow = new ProbeFontWindow { Target = (nint)0x88AA, IsForeground = true, ControllerRepairResult = false };
        var service = new FontFixService(fakeWindow, (_, _) => Task.CompletedTask);
        typeof(FontFixPage).GetField("_service", Hidden)!.SetValue(page, service);
        typeof(FontFixPage).GetField("_hotkeys", Hidden)!.SetValue(page, hotkeys);

        var settings = new FontFixSettings
        {
            UseHotKey = true,
            FixKeyText = "Ctrl+Alt+Shift+F7",
            ShowKeyText = "",
            UseTimer = true,
            TimerInterval = 60,
            FixThreshold = 60,
            LockCursor = false
        };
        typeof(FontFixPage).GetField("_settings", Hidden)!.SetValue(page, settings);
        typeof(FontFixPage).GetMethod("Activate", Hidden)!.Invoke(page, [settings.Snapshot()]);

        // 1) Controller rejection (transient failure) must NOT call StopRuntime() or kill timer/hotkeys.
        var failTask = page.RunManualForTestingAsync(true);
        Pump(failTask);
        bool survivedControllerReject = !failTask.Result && page.IsRuntimeActive && page.IsPollingTimerEnabled && ActiveCount(hotkeys) == 1;

        // 2) Missing window (transient failure) must NOT call StopRuntime() either.
        fakeWindow.Target = 0;
        var missingTask = page.RunManualForTestingAsync(true);
        Pump(missingTask);
        bool survivedMissingWindow = !missingTask.Result && page.IsRuntimeActive && page.IsPollingTimerEnabled && ActiveCount(hotkeys) == 1;

        // 3) Manual click succeeds immediately twice in a row even with FixThreshold = 60s.
        fakeWindow.Target = (nint)0x88AA;
        fakeWindow.ControllerRepairResult = true;
        int beforeManual = fakeWindow.RepairControllerCallCount;
        var manual1 = page.RunManualForTestingAsync(true);
        Pump(manual1);
        var manual2 = page.RunManualForTestingAsync(true);
        Pump(manual2);
        bool manualBypassesThreshold = manual1.Result && manual2.Result && fakeWindow.RepairControllerCallCount == beforeManual + 2;

        check(survivedControllerReject && survivedMissingWindow && manualBypassesThreshold,
            "RC-3 FontFixPage transient RunAsync errors never invoke StopRuntime(), and manual repair bypasses FixThreshold");

        // 4) Background pre-initialization activates FontFixPage without switching tabs or creating War3FixFont.json.
        //    Default settings keep UseTimer=false (H-3a), while explicit UseTimer=true from War3FixFont.json is honored.
        string bgRoot = Path.Combine(root, "fontfix-bg-init");
        Directory.CreateDirectory(bgRoot);
        var cfg = ConfigValidator.GetDefaultConfig();
        cfg.SharedFeatures = SharedFeatureSettings.Defaults();
        cfg.SharedChat = new();
        var model = new MainViewModel(new StubRadminService(), new StubConfigService(cfg), new StubWarcraftService(bgRoot), new StubLogger(), bgRoot);
        Pump(model.Initialization);
        var hostWin = new Window
        {
            Width = 1,
            Height = 1,
            Left = -10000,
            Top = -10000,
            ShowInTaskbar = false,
            WindowStyle = WindowStyle.None,
            ShowActivated = false
        };
        try
        {
            hostWin.Show();
            using var bgFontPage = new FontFixPage { Model = model };
            Pump(bgFontPage.EnsureBackgroundInitializedAsync(hostWin));
            bool bgFontReady = bgFontPage.IsPageInitialized && bgFontPage.IsRuntimeActive && !bgFontPage.IsPollingTimerEnabled;
            bool noConfigFileCreated = !File.Exists(Path.Combine(bgRoot, "War3FixFont.json"));

            using var bgChatPage = new ChatPage { Model = model };
            Pump(bgChatPage.EnsureBackgroundInitializedAsync(hostWin));
            bool bgChatReady = bgChatPage.IsPageInitialized;

            string timerOptInRoot = Path.Combine(root, "fontfix-bg-timer-optin");
            Directory.CreateDirectory(timerOptInRoot);
            new FontFixSettings { UseTimer = true, TimerInterval = 30 }.Save(Path.Combine(timerOptInRoot, "War3FixFont.json"));
            var optInModel = new MainViewModel(new StubRadminService(), new StubConfigService(cfg), new StubWarcraftService(timerOptInRoot), new StubLogger(), timerOptInRoot);
            Pump(optInModel.Initialization);
            using var optInFontPage = new FontFixPage { Model = optInModel };
            Pump(optInFontPage.EnsureBackgroundInitializedAsync(hostWin));
            bool explicitTimerHonored = optInFontPage.IsPageInitialized && optInFontPage.IsRuntimeActive && optInFontPage.IsPollingTimerEnabled;

            check(bgFontReady && noConfigFileCreated && bgChatReady && explicitTimerHonored,
                $"RC-4 / H-3a Background pre-initialization keeps default UseTimer=false, honors saved UseTimer=true, and skips creating War3FixFont.json (defaultOk={bgFontReady}, noCfg={noConfigFileCreated}, chat={bgChatReady}, optIn={explicitTimerHonored})");
        }
        finally
        {
            try { hostWin.Close(); } catch { }
        }
    }

    private static void TestFontFixOffUiThreadAndSingleFind(string root, Action<bool, string> check)
    {
        using var owner = new HwndSource(new HwndSourceParameters("H3a FontFix off-UI fixture") { Width = 1, Height = 1, WindowStyle = 0 });
        using var hotkeys = new ChatHotkeys(owner.Handle, _ => { }, 0x7D60);
        using var page = new FontFixPage();
        var fakeWindow = new ProbeFontWindow { Target = (nint)0x9191, IsForeground = true, ControllerRepairResult = true };
        var service = new FontFixService(fakeWindow, (_, _) => Task.CompletedTask);
        typeof(FontFixPage).GetField("_service", Hidden)!.SetValue(page, service);
        typeof(FontFixPage).GetField("_hotkeys", Hidden)!.SetValue(page, hotkeys);

        int uiThreadId = Thread.CurrentThread.ManagedThreadId;
        var manualSettings = new FontFixSettings
        {
            UseHotKey = false,
            FixKeyText = "",
            ShowKeyText = "",
            UseTimer = false,
            TimerInterval = 60,
            FixThreshold = 0,
            LockCursor = true
        };
        typeof(FontFixPage).GetField("_settings", Hidden)!.SetValue(page, manualSettings);

        var runManual = page.RunManualForTestingAsync(true);
        Pump(runManual);
        bool manualOffUiSingleFind = runManual.Result &&
            fakeWindow.FindCallCount == 1 &&
            fakeWindow.ClipCallCount == 1 &&
            fakeWindow.LastFindThreadId != uiThreadId &&
            fakeWindow.LastRepairThreadId != uiThreadId &&
            fakeWindow.LastClipThreadId != uiThreadId;

        var timerSettings = new FontFixSettings
        {
            UseHotKey = false,
            FixKeyText = "",
            ShowKeyText = "",
            UseTimer = true,
            TimerInterval = 60,
            FixThreshold = 0,
            LockCursor = true
        };
        typeof(FontFixPage).GetMethod("Activate", Hidden)!.Invoke(page, [timerSettings]);
        fakeWindow.FindCallCount = 0;
        fakeWindow.ClipCallCount = 0;
        fakeWindow.RepairControllerCallCount = 0;
        Pump(page.PollOnceForTestingAsync());
        bool pollReusesPreResolvedTarget = fakeWindow.RepairControllerCallCount == 1 &&
            fakeWindow.FindCallCount == 1 &&
            fakeWindow.ClipCallCount == 1 &&
            fakeWindow.LastRepairThreadId != uiThreadId &&
            fakeWindow.LastClipThreadId != uiThreadId;

        check(manualOffUiSingleFind && pollReusesPreResolvedTarget,
            $"H-3a FontFixPage runs Find/Repair/UpdateCursor off the WPF UI thread with a single EnumWindows pass (manual={manualOffUiSingleFind}, poll={pollReusesPreResolvedTarget})");
    }

    private static void TestChatHotkeysAdaptiveWatchBackoff(string root, Action<bool, string> check)
    {
        using var owner = new HwndSource(new HwndSourceParameters("H3b backoff cadence fixture") { Width = 1, Height = 1, WindowStyle = 0 });
        using var hotkeys = new ChatHotkeys(owner.Handle, _ => { }, 0x7EC8);
        string exePath = Path.Combine(root, "CadenceGame", "War3.exe");
        var liveTargets = new List<RuntimeInputOwnership.LiveTarget>
        {
            new(new WfeGraphicsRefresh.Target((nint)0x6201, 6201, "Warcraft III", exePath), HasOwnerProperty: true, InputGeneration: 1)
        };
        bool settle = true;

        hotkeys.WatchOwnership(
            rows => RuntimeInputOwnership.LocalConflicts(null, synchronized: true, rows),
            () => new RuntimeInputOwnership.TargetEnumeration(liveTargets.ToArray(), FailClosedUnknown: false),
            (target, rows, _, _) => new RuntimeInputOwnership.TargetQueryResult(new string?[rows.Length], Settled: settle),
            _ => { });

        hotkeys.Apply([new() { Key = "Ctrl+Alt+Shift+F9", Text = "c-1", Enabled = true }]);
        bool startsAtFast500 = hotkeys.WatchInterval == TimeSpan.FromMilliseconds(ChatHotkeys.FastWatchIntervalMs);

        // First evaluation discovers the HWND (NeedsApply=true); next two steady ticks back off 500 -> 2000 -> 4000ms.
        Pump(hotkeys.CheckOwnershipNowAsync());
        bool afterInitialSync500 = hotkeys.WatchInterval == TimeSpan.FromMilliseconds(ChatHotkeys.FastWatchIntervalMs);
        Pump(hotkeys.CheckOwnershipNowAsync());
        bool firstSteady2000 = hotkeys.WatchInterval == TimeSpan.FromMilliseconds(ChatHotkeys.MidWatchIntervalMs);
        Pump(hotkeys.CheckOwnershipNowAsync());
        bool secondSteady4000 = hotkeys.WatchInterval == TimeSpan.FromMilliseconds(ChatHotkeys.IdleWatchIntervalMs);
        Pump(hotkeys.CheckOwnershipNowAsync());
        bool cappedAt4000 = hotkeys.WatchInterval == TimeSpan.FromMilliseconds(ChatHotkeys.IdleWatchIntervalMs);

        // Dynamic change (new unsettled window or Apply) immediately resets cadence back to 500ms.
        settle = false;
        liveTargets.Add(new(new WfeGraphicsRefresh.Target((nint)0x6202, 6202, "Warcraft III", exePath), HasOwnerProperty: false, InputGeneration: 0));
        Pump(hotkeys.CheckOwnershipNowAsync());
        bool resetOnUnsettled = hotkeys.WatchInterval == TimeSpan.FromMilliseconds(ChatHotkeys.FastWatchIntervalMs);

        hotkeys.Apply([new() { Key = "Ctrl+Alt+Shift+F8", Text = "c-2", Enabled = true }]);
        bool resetOnApply = hotkeys.WatchInterval == TimeSpan.FromMilliseconds(ChatHotkeys.FastWatchIntervalMs);

        hotkeys.Clear();
        check(startsAtFast500 && afterInitialSync500 && firstSteady2000 && secondSteady4000 && cappedAt4000 && resetOnUnsettled && resetOnApply,
            $"H-3b ChatHotkeys backs off steady-state polling 500->2000->4000ms and resets to 500ms on activity (start={startsAtFast500}, init={afterInitialSync500}, mid={firstSteady2000}, idle={secondSteady4000}, cap={cappedAt4000}, resetU={resetOnUnsettled}, resetA={resetOnApply})");
    }

    private static void TestPerfMonitorThresholdAndGraphicsEnumerate(Action<bool, string> check)
    {
        using var monitor = new PerformanceMonitorService(new StubLogger());
        int thresholdMb = (int)typeof(PerformanceMonitorService).GetField("_memoryThresholdMB", Hidden)!.GetValue(monitor)!;
        var enumerated = WfeGraphicsRefresh.Enumerate().ToArray();
        check(thresholdMb >= 300 && enumerated != null,
            $"PerformanceMonitorService raises default WPF memory warning threshold ({thresholdMb} MB >= 300 MB) and FindWindowExW-based Enumerate succeeds cleanly");
    }

    private static void TestMainWindowTrayBackgroundGuardOomAndExitRestore(string root, Action<bool, string> check)
    {
        string gameDir = Path.Combine(root, "tray-bg-guard-" + Guid.NewGuid().ToString("N")[..6]);
        Directory.CreateDirectory(Path.Combine(gameDir, "Save"));
        File.WriteAllText(Path.Combine(gameDir, "Save", "hero.txt"), "rpg-save-payload");
        string runtimeDir = SodaFatRuntime.GetRuntimeDirectory(gameDir);
        Directory.CreateDirectory(runtimeDir);
        string overridePath = Path.Combine(runtimeDir, "LaunchOverride.config.json");
        string markerPath = Path.Combine(runtimeDir, "PendingLaunchOverrideRestore.v1.json");
        File.WriteAllText(overridePath, "{}");
        File.WriteAllText(markerPath, """{"OriginalMode":"穩定模式","OriginalPlayerName":"玩家","RestoresMode":false,"RestoresPlayerName":false,"UsedLimitAppPermissions":false,"WroteLaunchOverride":true}""");

        var cfg = ConfigValidator.GetDefaultConfig();
        var model = new MainViewModel(new StubRadminService(), new StubConfigService(cfg), new StubWarcraftService(gameDir), new StubLogger(), gameDir);
        Pump(model.Initialization);

        var win = new MainWindow();
        bool simulatedVisible = true;
        int fgRefreshCount = 0;
        var balloons = new List<(string Title, string Body)>();
        var currentSnap = new War3ProcessSnapshot
        {
            IsRunning = true,
            ProcessId = 42424,
            WorkingSetBytes = 2800L * 1024 * 1024,
            PrivateBytes = 3300L * 1024 * 1024,
            IsLargeAddressAware = true,
            IsHighMemoryWarning = true
        };

        try
        {
            win.StartWar3MemoryBadgeTimerForTesting(() => simulatedVisible, () => fgRefreshCount++);
            bool fgRunningBgStopped = win.IsWar3MemoryBadgeTimerRunning && !win.IsWar3BackgroundGuardTimerRunning;

            win.HideToTray();
            bool traySwitchesToBgGuard = !win.IsWar3MemoryBadgeTimerRunning && win.IsWar3BackgroundGuardTimerRunning;

            win.ConfigureWar3GuardForTesting(
                model,
                () => simulatedVisible,
                _ => currentSnap,
                (title, body) => balloons.Add((title, body)),
                () => true);

            // 1) In tray: high-memory War3 snapshot triggers emergency RPG save snapshot & tray balloon without touching foreground badge UI.
            Pump(win.RunBackgroundWar3GuardForTestingAsync());
            string bakDir = RpgSaveStore.GetBackupDirectory(gameDir);
            bool emergencySnapCreated = Directory.Exists(bakDir) && Directory.GetFiles(bakDir, "PreMemWarn-*.zip").Length >= 1;
            var badge = (UIElement)win.FindName("war3MemBadgeBorder");
            bool oomHandledInTray = balloons.Count == 1 && emergencySnapCreated && badge.Visibility != Visibility.Visible;

            // 2) In tray: when War3 exits, pending LaunchOverride & restore marker are automatically cleaned up.
            currentSnap = new War3ProcessSnapshot { IsRunning = false };
            Pump(win.RunBackgroundWar3GuardForTestingAsync());
            bool exitRestoredInTray = !MainViewModel.HasPendingLaunchSessionRestore(gameDir) && !File.Exists(overridePath);

            win.RestoreFromTray();
            bool restoredSwitchesBack = win.IsWar3MemoryBadgeTimerRunning && !win.IsWar3BackgroundGuardTimerRunning;

            typeof(MainWindow).GetMethod("OnClosed", Hidden)!.Invoke(win, [EventArgs.Empty]);
            bool closedStopsBoth = !win.IsWar3MemoryBadgeTimerRunning && !win.IsWar3BackgroundGuardTimerRunning;

            check(fgRunningBgStopped && traySwitchesToBgGuard && oomHandledInTray && exitRestoredInTray && restoredSwitchesBack && closedStopsBoth,
                $"R-11 MainWindow splits foreground badge timer from background tray guard so OOM RPG backup/balloon and exit restore keep working in tray (fg={fgRunningBgStopped}, tray={traySwitchesToBgGuard}, oom={oomHandledInTray}, exit={exitRestoredInTray}, rest={restoredSwitchesBack}, close={closedStopsBoth})");
        }
        finally
        {
            try { win.Close(); } catch { }
            try { if (Directory.Exists(runtimeDir)) Directory.Delete(runtimeDir, recursive: true); } catch { }
        }
    }

    private static void TestChatPageQuickChatSaveAndProfileImportSync(string root, Action<bool, string> check)
    {
        // 1) ChatPage.SaveCoreAsync enables Wfe.QuickChat when user saves an enabled Backend==1 row,
        //    while unrelated saves never flip Wfe.QuickChat on, and conflict rejection rolls it back.
        string chatRoot = Path.Combine(root, "quickchat-save");
        Directory.CreateDirectory(chatRoot);
        var initial = ConfigValidator.GetDefaultConfig();
        initial.Name = "ChatTester";
        initial.Cheat = true;
        initial.Wfe.QuickChat = false;
        initial.SharedFeatures = SharedFeatureSettings.Defaults();
        initial.SharedChat = new SharedChatSettings
        {
            Bindings = [new SharedChatBinding { Backend = 1, Name = "Native1", Key = "F11", Text = "glhf", Enabled = true }]
        };
        var cfgService = new StubConfigService(initial);
        var wcService = new StubWarcraftService(chatRoot);
        var vm = new MainViewModel(new StubRadminService(), cfgService, wcService, new StubLogger(), chatRoot);
        Pump(vm.Initialization);

        bool unrelatedKeepsQuickChatOff = !vm.CreateProfileSnapshot().Wfe.QuickChat;

        using var chatPage = new ChatPage { Model = vm };
        typeof(ChatPage).GetField("_savePath", Hidden)!.SetValue(chatPage, Path.Combine(chatRoot, ChatSettings.FileName));
        chatPage.LoadSettings(vm.SharedChat!);

        // Conflict case: collide with FullScreenSwitcher shortcut -> SaveCoreAsync returns false and rolls back QuickChat=false.
        vm.FullScreenSwitcherEnabled = true;
        vm.Fullscreen.Shortcut = "F11";
        var conflictSave = chatPage.SaveCoreAsync();
        Pump(conflictSave);
        bool conflictRolledBack = !conflictSave.Result && !vm.Wfe.QuickChat;

        // Valid explicit save -> promotes Wfe.QuickChat=true and persists binding.
        vm.FullScreenSwitcherEnabled = false;
        var okSave = chatPage.SaveCoreAsync();
        Pump(okSave);
        bool promotedOnExplicitSave = okSave.Result && vm.Wfe.QuickChat && cfgService.Current.Wfe.QuickChat &&
            cfgService.Current.Wfe.QuickChatBindings.Any(b => b.Key == "F11" && b.Message == "glhf");

        check(unrelatedKeepsQuickChatOff && conflictRolledBack && promotedOnExplicitSave,
            $"ChatPage.SaveCoreAsync promotes Wfe.QuickChat on explicit save, rolls back on conflict, and never enables it on unrelated capture (unrelated={unrelatedKeepsQuickChatOff}, rollback={conflictRolledBack}, ok={promotedOnExplicitSave})");

        // 2) ReloadAndSyncImportedConfigAsync applies imported Mode/Name to EverConfig.cfg without being overwritten by stale EverConfig.cfg.
        string importRoot = Path.Combine(root, "profile-import-sync");
        Directory.CreateDirectory(Path.Combine(importRoot, "war3launch", "bin"));
        string everPath = Path.Combine(importRoot, "war3launch", "bin", "EverConfig.cfg");
        File.WriteAllText(everPath, "[MapTest]\r\nLaunchRenderingEngine = Direct3D 9\r\nUserName = OldName\r\n");
        string cfgPath = Path.Combine(importRoot, "config.json");
        var importDiskService = new ConfigService(new StubLogger(), cfgPath);
        var beforeImport = ConfigValidator.GetDefaultConfig();
        beforeImport.Name = "OldName";
        beforeImport.Mode = RendererModes.Mode(1); // Direct3D 9
        beforeImport.SharedFeatures = SharedFeatureSettings.Defaults();
        beforeImport.SharedChat = new();
        Pump(importDiskService.SaveConfigAsync(beforeImport));

        var importWarcraft = new StubWarcraftService(importRoot, everPath);
        var importVm = new MainViewModel(new StubRadminService(), importDiskService, importWarcraft, new StubLogger(), importRoot);
        Pump(importVm.Initialization);

        var importedCfg = beforeImport.Copy();
        importedCfg.Name = "ImportedHero";
        importedCfg.Mode = RendererModes.Mode(2); // 原版模式 -> Direct3D 8
        File.WriteAllText(cfgPath, ConfigurationJson.Serialize(importedCfg));

        int sharedSavedCount = 0;
        importVm.SharedSettingsSaved += () => sharedSavedCount++;
        Pump(importVm.ReloadAndSyncImportedConfigAsync(enumerate: () => []));

        string updatedEver = File.ReadAllText(everPath);
        bool importSyncedMode = importVm.ModeIndex == 2 &&
            importVm.UserName == "ImportedHero" &&
            updatedEver.Contains("LaunchRenderingEngine = Direct3D 8", StringComparison.Ordinal) &&
            importWarcraft.LastRegistryName == "ImportedHero" &&
            sharedSavedCount == 1;

        check(importSyncedMode,
            $"ReloadAndSyncImportedConfigAsync syncs imported config.json mode/name to EverConfig.cfg, registry, and SharedSettingsSaved without stale EverConfig overwrite (mode={importVm.ModeIndex}, reg={importWarcraft.LastRegistryName}, evt={sharedSavedCount})");
    }

    private static void TestFontPreviewTwoArgUriAndFallbackLabel(string root, Action<bool, string> check)
    {
        string sysFontsDir = Environment.GetFolderPath(Environment.SpecialFolder.Fonts);
        string[] candidates = ["arial.ttf", "cour.ttf", "consola.ttf", "tahoma.ttf", "times.ttf", "verdana.ttf"];
        var found = candidates
            .Select(name => Path.Combine(sysFontsDir, name))
            .Where(File.Exists)
            .Take(2)
            .ToArray();

        bool twoArgDistinguishes = true;
        if (found.Length == 2)
        {
            string sameDir = Path.Combine(root, "font-preview-two-arg");
            Directory.CreateDirectory(sameDir);
            string firstCopy = Path.Combine(sameDir, "a_first.ttf");
            string secondCopy = Path.Combine(sameDir, "z_second.ttf");
            File.Copy(found[0], firstCopy, overwrite: true);
            File.Copy(found[1], secondCopy, overwrite: true);

            var fam1 = FontPreviewHelper.ResolveFontFamily(firstCopy);
            var fam2 = FontPreviewHelper.ResolveFontFamily(secondCopy);
            twoArgDistinguishes = !string.Equals(fam1.Source, fam2.Source, StringComparison.OrdinalIgnoreCase)
                && (fam2.Source?.Contains("z_second.ttf", StringComparison.OrdinalIgnoreCase) == true);
        }

        string emptyGame = Path.Combine(root, "font-preview-empty");
        Directory.CreateDirectory(emptyGame);
        var (_, label) = FontPreviewHelper.ResolveActiveGameFont(emptyGame, "文泉驛微米黑");
        bool labelFixed = label == "萬國碼（SodaFat.mix 內置萬國字體）";

        check(twoArgDistinguishes && labelFixed,
            $"FontPreviewHelper uses 2-arg Fonts.GetFontFamilies(dirUri, ./file) to load distinct fonts in the same directory and uses clean built-in fallback label (distinct={twoArgDistinguishes}, label={label})");
    }

    private static void TestSodaFatRuntimeLockedMixFailsClosed(string root, Action<bool, string> check)
    {
        string gameDir = Path.Combine(root, "locked-mix-game");
        string localApp = Path.Combine(root, "locked-mix-localappdata");
        Directory.CreateDirectory(gameDir);
        string runtimeDir = SodaFatRuntime.GetRuntimeDirectory(gameDir, localApp);
        Directory.CreateDirectory(Path.Combine(runtimeDir, "bin"));
        File.WriteAllText(Path.Combine(runtimeDir, "bin", "YDWEConfig.exe"), "stale-old-exe");

        string mixPath = Path.Combine(gameDir, "SodaFat.mix");
        File.WriteAllBytes(mixPath, BuildMinimalPeHeader(largeAddressAware: false, totalSize: 512));

        bool threwOnLock = false;
        using (new FileStream(mixPath, FileMode.Open, FileAccess.ReadWrite, FileShare.None))
        {
            try { SodaFatRuntime.EnsureExtracted(gameDir, localApp); }
            catch (IOException) { threwOnLock = true; }
        }
        check(threwOnLock,
            "SodaFatRuntime.EnsureExtracted retries and throws IOException instead of silently reusing stale cached DLLs when SodaFat.mix cannot be opened");
    }

    private static void TestInstallerPreserveUserConfigsAndProgramDataRuntime(string root, Action<bool, string> check)
    {
        string gameDir = Path.Combine(root, "installer-preserve-upgrade");
        string fakeLocalApp = Path.Combine(root, "installer-localappdata");
        string fakeProgramData = Path.Combine(root, "installer-programdata");
        Directory.CreateDirectory(Path.Combine(gameDir, "Mods"));
        Directory.CreateDirectory(Path.Combine(gameDir, "Fonts", "Custom"));
        Directory.CreateDirectory(Path.Combine(gameDir, "Fonts", "Unicode"));
        Directory.CreateDirectory(Path.Combine(gameDir, "war3launch", "bin"));
        Directory.CreateDirectory(Path.Combine(gameDir, "war3launch", "plugin", "warcraft3"));

        File.WriteAllText(Path.Combine(gameDir, "War3.exe"), "war3");
        File.WriteAllText(Path.Combine(gameDir, "SodaFat.mix"), "old-loader");
        File.WriteAllText(Path.Combine(gameDir, "config.json"), "{\"Name\":\"KeepPlayer\"}");
        File.WriteAllText(Path.Combine(gameDir, "War3FixFont.json"), "{\"TimerInterval\":45}");
        File.WriteAllText(Path.Combine(gameDir, "soda_chat_state.json"), "{\"Hotkeys\":[]}");
        File.WriteAllText(Path.Combine(gameDir, "Mods", "Localisation.ini"), "Damage=攻擊力");
        File.WriteAllText(Path.Combine(gameDir, "Mods", "OldMod.dll"), "old-mod");
        File.WriteAllText(Path.Combine(gameDir, "Fonts", "Custom", "MyFont.ttf"), "custom-font");
        File.WriteAllText(Path.Combine(gameDir, "Fonts", "Unicode", "source.ttf"), "old-unicode");
        File.WriteAllText(Path.Combine(gameDir, "war3launch", "bin", "EverConfig.cfg"), "[MapTest]\r\nLaunchRenderingEngine = Direct3D 9\r\n");
        File.WriteAllText(Path.Combine(gameDir, "war3launch", "plugin", "warcraft3", "config.cfg"), "[Enable]\r\nyd_jass_api.dll = 0\r\n");

        string userRt = war3apienvWPF.LegacyMemoryOptimizationMigration.GetEmbeddedRuntimeDirectory(gameDir, fakeLocalApp);
        Directory.CreateDirectory(Path.Combine(userRt, "bin"));
        File.WriteAllText(Path.Combine(userRt, "bin", "YDWEConfig.exe"), "stale-rt-exe");

        string elevRt = war3apienvWPF.LegacyMemoryOptimizationMigration.GetProtectedElevatedRuntimeDirectory(gameDir, fakeProgramData)!;
        Directory.CreateDirectory(Path.Combine(elevRt, "bin"));
        File.WriteAllText(Path.Combine(elevRt, "bin", "YDWEConfig.exe"), "stale-elev-exe");
        File.WriteAllText(Path.Combine(elevRt, "bin", "EverConfig.cfg"), "[MapTest]\r\nLaunchRenderingEngine = OpenGL\r\n");

        string backup = war3apienvWPF.RestorationService.Restore(gameDir, keepExtensions: true, preserveUserConfigs: true, fakeLocalApp, fakeProgramData);

        bool configsPreserved =
            File.ReadAllText(Path.Combine(gameDir, "config.json")) == "{\"Name\":\"KeepPlayer\"}" &&
            File.ReadAllText(Path.Combine(gameDir, "War3FixFont.json")) == "{\"TimerInterval\":45}" &&
            File.ReadAllText(Path.Combine(gameDir, "soda_chat_state.json")) == "{\"Hotkeys\":[]}" &&
            File.ReadAllText(Path.Combine(gameDir, "Mods", "Localisation.ini")) == "Damage=攻擊力" &&
            File.ReadAllText(Path.Combine(gameDir, "Fonts", "Custom", "MyFont.ttf")) == "custom-font";

        bool oldModulesMoved =
            !File.Exists(Path.Combine(gameDir, "SodaFat.mix")) &&
            File.Exists(Path.Combine(backup, "SodaFat.mix")) &&
            !File.Exists(Path.Combine(gameDir, "Mods", "OldMod.dll")) &&
            File.Exists(Path.Combine(backup, "Mods", "OldMod.dll")) &&
            !File.Exists(Path.Combine(gameDir, "Fonts", "Unicode", "source.ttf")) &&
            File.Exists(Path.Combine(backup, "Fonts", "Unicode", "source.ttf"));

        bool runtimeMigratedAndCleaned =
            !File.Exists(Path.Combine(userRt, "bin", "YDWEConfig.exe")) &&
            File.ReadAllText(Path.Combine(userRt, "bin", "EverConfig.cfg")).Contains("Direct3D 9", StringComparison.Ordinal) &&
            File.ReadAllText(Path.Combine(userRt, "plugin", "warcraft3", "config.cfg")).Contains("yd_jass_api.dll = 0", StringComparison.Ordinal);

        bool elevatedCleanedAndBackedUp =
            !Directory.Exists(elevRt) &&
            File.Exists(Path.Combine(backup, "SodaFatRuntime-Elevated", "bin", "EverConfig.cfg"));

        check(configsPreserved && oldModulesMoved && runtimeMigratedAndCleaned && elevatedCleanedAndBackedUp,
            $"Installer RestorationService(preserveUserConfigs:true) preserves user configs/custom fonts/Localisation.ini, migrates EverConfig/config.cfg, and cleans ProgramData elevated runtime (cfg={configsPreserved}, moved={oldModulesMoved}, rt={runtimeMigratedAndCleaned}, elev={elevatedCleanedAndBackedUp})");
    }

    private sealed class StubLogger : ILogger
    {
        public void LogInformation(string message) { }
        public void LogWarning(string message) { }
        public void LogError(string message, Exception? exception = null) { }
        public void LogDebug(string message) { }
    }

    private sealed class StubRadminService : IRadminService
    {
        public Task<RadminStatus> GetStatusAsync() => Task.FromResult(new RadminStatus { StatusText = "已停止" });
        public Task StartAsync() => Task.CompletedTask;
        public Task StopAsync() => Task.CompletedTask;
    }

    private sealed class StubConfigService(AppConfig initial) : IConfigService
    {
        public AppConfig Current { get; private set; } = initial.Copy();
        public Task<AppConfig> LoadConfigAsync() => Task.FromResult(Current.Copy());
        public Task SaveConfigAsync(AppConfig config) { Current = config.Copy(); return Task.CompletedTask; }
        public Task<AppConfig> GetDefaultConfigAsync() => Task.FromResult(ConfigValidator.GetDefaultConfig());
        public Task<bool> ValidateConfigAsync(AppConfig config) => Task.FromResult(ConfigValidator.ValidateConfig(config).IsValid);
    }

    private sealed class StubWarcraftService(string basePath, string? everConfigPath = null) : IWarcraftService
    {
        public string? LastRegistryName { get; private set; }
        public Task<string> GetInstallPathAsync() => Task.FromResult(basePath);
        public Task UpdateRegistryAsync(string root, string userName) { LastRegistryName = userName; return Task.CompletedTask; }
        public Task UpdateEverConfigAsync(string root, string selectedMode, string? userName = null)
        {
            if (!string.IsNullOrWhiteSpace(everConfigPath) && File.Exists(everConfigPath))
            {
                lock (IniSettingsFile.Gate)
                {
                    var ini = IniSettingsFile.Read(everConfigPath);
                    ini.Set("MapTest", "LaunchRenderingEngine", RendererModes.Engine(RendererModes.FromMode(selectedMode)));
                    IniSettingsFile.Replace(everConfigPath, ini.ToBytes());
                }
            }
            return Task.CompletedTask;
        }
        public Task RestoreConfigAsync(string root) => Task.CompletedTask;
        public Task StartProcessAsync(string root, string fileName, string arguments) => Task.CompletedTask;
        public Task CopyFontFilesAsync(string sourcePath, string destinationPath, string sourceFont) => Task.CompletedTask;
    }

    private sealed class ProbeFontWindow : IFontWindow
    {
        public nint Target;
        public bool IsForeground;
        public bool? ControllerRepairResult = true;
        public int FindCallCount;
        public int LastFindThreadId;
        public int RepairControllerCallCount;
        public int LastRepairThreadId;
        public int ClipCallCount;
        public int LastClipThreadId;
        public int MoveCallCount;
        public Action? OnFind;

        public nint Find()
        {
            Interlocked.Increment(ref FindCallCount);
            Volatile.Write(ref LastFindThreadId, Thread.CurrentThread.ManagedThreadId);
            OnFind?.Invoke();
            return Target;
        }
        public bool Available(nint window) => window != 0 && window == Target;
        public bool Foreground(nint window) => window != 0 && window == Target && IsForeground;
        public bool? RepairThroughController(nint window)
        {
            Interlocked.Increment(ref RepairControllerCallCount);
            Volatile.Write(ref LastRepairThreadId, Thread.CurrentThread.ManagedThreadId);
            return ControllerRepairResult;
        }
        public FontRect? CurrentBounds(nint window) => new(0, 0, 1280, 960);
        public (FontRect Bounds, FontRect WorkArea) Monitor(nint window) => (new(0, 0, 1920, 1080), new(0, 0, 1920, 1040));
        public void Border(nint window, bool enabled) { }
        public void Normal(nint window) { }
        public void Maximize(nint window) { }
        public void Move(nint window, FontRect rect) => Interlocked.Increment(ref MoveCallCount);
        public void Clip(nint window)
        {
            Interlocked.Increment(ref ClipCallCount);
            Volatile.Write(ref LastClipThreadId, Thread.CurrentThread.ManagedThreadId);
        }
        public void ReleaseCursor() { }
    }

    private static byte[] BuildMinimalPeHeader(bool largeAddressAware, int totalSize)
    {
        byte[] buf = new byte[totalSize];
        buf[0] = (byte)'M';
        buf[1] = (byte)'Z';
        int peOffset = 0x80;
        BinaryPrimitives.WriteInt32LittleEndian(buf.AsSpan(0x3C, 4), peOffset);
        buf[peOffset + 0] = (byte)'P';
        buf[peOffset + 1] = (byte)'E';
        buf[peOffset + 2] = 0;
        buf[peOffset + 3] = 0;
        ushort chars = (ushort)(0x0102 | (largeAddressAware ? 0x0020 : 0x0000));
        BinaryPrimitives.WriteUInt16LittleEndian(buf.AsSpan(peOffset + 22, 2), chars);
        return buf;
    }

    private static int ActiveCount(ChatHotkeys keys) =>
        ((Dictionary<int, string>)typeof(ChatHotkeys).GetField("_texts", Hidden)!.GetValue(keys)!).Count;

    private static void Pump(Task task)
    {
        PumpUntil(() => task.IsCompleted);
        task.GetAwaiter().GetResult();
    }

    private static void PumpUntil(Func<bool> done)
    {
        var watch = Stopwatch.StartNew();
        while (!done())
        {
            if (watch.ElapsedMilliseconds > 15000)
                throw new TimeoutException("LauncherPerfFixTests WPF pump timeout");
            var frame = new DispatcherFrame();
            var timer = new DispatcherTimer(
                TimeSpan.FromMilliseconds(10),
                DispatcherPriority.Background,
                (_, _) => frame.Continue = false,
                Dispatcher.CurrentDispatcher);
            Dispatcher.PushFrame(frame);
            timer.Stop();
        }
    }
}
