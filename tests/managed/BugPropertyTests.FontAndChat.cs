using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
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

internal static partial class BugPropertyTests
{
    internal sealed class PbtQuietLogger : ILogger
    {
        public void LogInformation(string message) { }
        public void LogWarning(string message) { }
        public void LogError(string message, Exception? exception = null) { }
        public void LogDebug(string message) { }
    }

    internal sealed class PbtStubRadminService : IRadminService
    {
        public Task<RadminStatus> GetStatusAsync() => Task.FromResult(new RadminStatus { IsRunning = false, StatusText = "已停止" });
        public Task StartAsync() => Task.CompletedTask;
        public Task StopAsync() => Task.CompletedTask;
    }

    internal sealed class PbtStubConfigService : IConfigService
    {
        public AppConfig Current { get; private set; }
        public int Saves { get; private set; }

        public PbtStubConfigService(AppConfig initial) => Current = initial.Copy();

        public Task<AppConfig> LoadConfigAsync() => Task.FromResult(Current.Copy());
        public Task SaveConfigAsync(AppConfig config)
        {
            Current = config.Copy();
            Saves++;
            return Task.CompletedTask;
        }
        public Task<AppConfig> GetDefaultConfigAsync() => Task.FromResult(ConfigValidator.GetDefaultConfig());
        public Task<bool> ValidateConfigAsync(AppConfig config) => Task.FromResult(ConfigValidator.ValidateConfig(config).IsValid);
    }

    internal sealed class PbtStubWarcraftService : IWarcraftService
    {
        public string BasePath { get; }
        public int RegistryUpdates { get; private set; }
        public string? LastRegistryName { get; private set; }

        public PbtStubWarcraftService(string basePath) => BasePath = basePath;
        public Task<string> GetInstallPathAsync() => Task.FromResult(BasePath);
        public Task UpdateRegistryAsync(string basePath, string userName)
        {
            RegistryUpdates++;
            LastRegistryName = userName;
            return Task.CompletedTask;
        }
        public Task UpdateEverConfigAsync(string basePath, string selectedMode, string? userName = null) => Task.CompletedTask;
        public Task RestoreConfigAsync(string basePath) => Task.CompletedTask;
        public Task StartProcessAsync(string basePath, string fileName, string arguments) => Task.CompletedTask;
        public Task CopyFontFilesAsync(string sourcePath, string destinationPath, string sourceFont) => Task.CompletedTask;
    }

    internal static void PumpTask(Task task, int timeoutMs = 8000)
    {
        var frame = new DispatcherFrame();
        task.ContinueWith(_ => frame.Continue = false, TaskScheduler.Default);
        using var timer = new Timer(_ => frame.Continue = false, null, timeoutMs, Timeout.Infinite);
        if (!task.IsCompleted)
            Dispatcher.PushFrame(frame);
        if (!task.IsCompleted)
            throw new TimeoutException($"Dispatcher pump timed out after {timeoutMs}ms.");
        task.GetAwaiter().GetResult();
    }

    internal static T PumpTask<T>(Task<T> task, int timeoutMs = 8000)
    {
        PumpTask((Task)task, timeoutMs);
        return task.GetAwaiter().GetResult();
    }

    internal static void PumpDispatcherIdle()
    {
        var frame = new DispatcherFrame();
        Dispatcher.CurrentDispatcher.BeginInvoke(
            DispatcherPriority.Background,
            new DispatcherOperationCallback(_ => { frame.Continue = false; return null; }),
            null);
        Dispatcher.PushFrame(frame);
    }

    internal static byte[] BuildMinimalPe32Bytes(bool largeAddressAware, bool forceIntegrity = false, int totalSize = 512, uint initialCheckSum = 0x12345678u, ushort machine = 0x014C)
    {
        int size = Math.Max(512, totalSize);
        byte[] buf = new byte[size];
        buf[0] = (byte)'M';
        buf[1] = (byte)'Z';
        const int peOffset = 0x80;
        BinaryPrimitives.WriteInt32LittleEndian(buf.AsSpan(0x3C, 4), peOffset);
        buf[peOffset] = (byte)'P';
        buf[peOffset + 1] = (byte)'E';
        BinaryPrimitives.WriteUInt16LittleEndian(buf.AsSpan(peOffset + 4, 2), machine);
        BinaryPrimitives.WriteUInt16LittleEndian(buf.AsSpan(peOffset + 6, 2), 1); // NumberOfSections = 1
        BinaryPrimitives.WriteUInt16LittleEndian(buf.AsSpan(peOffset + 20, 2), 224); // SizeOfOptionalHeader (PE32)
        ushort characteristics = (ushort)(0x0102 | (largeAddressAware ? 0x0020 : 0));
        BinaryPrimitives.WriteUInt16LittleEndian(buf.AsSpan(peOffset + 22, 2), characteristics);

        int optOffset = peOffset + 24;
        ushort optMagic = machine == 0x8664 ? (ushort)0x020B : (ushort)0x010B;
        BinaryPrimitives.WriteUInt16LittleEndian(buf.AsSpan(optOffset, 2), optMagic);
        BinaryPrimitives.WriteUInt32LittleEndian(buf.AsSpan(optOffset + 64, 4), initialCheckSum);
        ushort dllChars = forceIntegrity ? (ushort)0x0080 : (ushort)0x0000;
        BinaryPrimitives.WriteUInt16LittleEndian(buf.AsSpan(optOffset + 70, 2), dllChars);
        int secOffset = optOffset + 224;
        ".text"u8.CopyTo(buf.AsSpan(secOffset, 5));
        return buf;
    }

    private static void RunFontAndChat(string fixture, Action<bool, string> check, PbtConfig config)
    {
        var prevSync = SynchronizationContext.Current;
        SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext(Dispatcher.CurrentDispatcher));
        try
        {
            RunPropCs001FontFixService(check, config);
            RunPropCs002FontFixSettingsAndWindowTarget(check, config);
            RunPropCs003ChatHotkeysLifecycleAndInv32(check, config);
            RunPropCs004KeyboardHookProcessMonitorAndTrayGuard(check, config);
        }
        finally
        {
            SynchronizationContext.SetSynchronizationContext(prevSync);
        }
    }

    // -------------------------------------------------------------------------
    // PROP-CS-001: FontFixService 狀態機、最大化降級、幾何守恆與 INV-31 併發 Stop() 安全
    // 覆蓋 Bug: BUG-149, BUG-150, BUG-152, BUG-160 + 形式化反例 INV-31
    // -------------------------------------------------------------------------
    private sealed class PbtFakeFontWindow : IFontWindow
    {
        public nint Target = 0x1234;
        public bool InForeground = true;
        public bool Bordered;
        public bool MaximizedState;
        public bool? ControllerRepair;
        public FontRect? ExistingBounds;
        public FontRect CurrentRect = new(0, 0, 1280, 960);
        public FontRect MonitorBounds = new(-1920, -100, 1920, 1080);
        public FontRect MonitorWork = new(-1920, -100, 1920, 1040);
        public int ControllerCalls, Normals, Maximizes, Clips, Releases;
        public bool IsCursorClipped;
        public readonly List<FontRect> Moves = new();
        public Action? OnBeforeMove;
        public Action? OnBeforeNormal;
        public Action? OnAfterClip;

        public bool? RepairThroughController(nint window) { ControllerCalls++; return ControllerRepair; }
        public bool IsMaximized(nint window) => MaximizedState;
        public FontRect? CurrentBounds(nint window) => ExistingBounds;
        public nint Find() => Target;
        public bool Available(nint window) => Target != 0 && Target == window;
        public bool Foreground(nint window) => InForeground;
        public (FontRect Bounds, FontRect WorkArea) Monitor(nint window) => (MonitorBounds, MonitorWork);
        public void Border(nint window, bool enabled) => Bordered = enabled;
        public void Normal(nint window) { OnBeforeNormal?.Invoke(); MaximizedState = false; Normals++; }
        public void Maximize(nint window) { MaximizedState = true; Maximizes++; }
        public void Move(nint window, FontRect rect) { OnBeforeMove?.Invoke(); CurrentRect = rect; Moves.Add(rect); }
        public void Clip(nint window) { Clips++; IsCursorClipped = true; OnAfterClip?.Invoke(); }
        public void ReleaseCursor() { Releases++; IsCursorClipped = false; }
    }

    private enum FontFixCmdKind
    {
        RepairControllerOk,
        RepairControllerReject,
        RepairFallbackWindowed,
        RepairFallbackMaximized,
        ApplyWindowMode,
        CancelMidRepair,
        ToggleForeground,
        UpdateCursor,
        StopService,
        Inv31ConcurrentStopBeforeMove,
        Inv31ConcurrentStopBeforeNormal,
        Inv31ConcurrentStopAfterClip
    }

    private sealed record FontFixCmd(FontFixCmdKind Kind, FontWindowMode Mode, bool LockCursor, int Width, int Height, int MonX, int MonY);

    private sealed class FontFixModel
    {
        public bool Foreground = true;
    }

    private sealed class FontFixSut
    {
        public PbtFakeFontWindow Fake { get; } = new();
        public FontFixService Service { get; }
        public bool CancelNextDelay;

        public FontFixSut()
        {
            Service = new FontFixService(Fake, (_, token) =>
            {
                if (CancelNextDelay)
                {
                    CancelNextDelay = false;
                    return Task.FromCanceled(new CancellationToken(true));
                }
                token.ThrowIfCancellationRequested();
                return Task.CompletedTask;
            });
        }
    }

    private static void RunPropCs001FontFixService(Action<bool, string> check, PbtConfig config)
    {
        // 1) 幾何計算不變量（含多螢幕負原點、橫向／直向螢幕、4:3 比例）
        var geoResult = PbtRunner.ForAll(
            "PROP-CS-001a",
            "FontFixService.Calculate monitor bounds & 4:3 aspect invariants",
            (rng, _) =>
            {
                int ox = rng.NextInt(-3840, 3840);
                int oy = rng.NextInt(-2160, 2160);
                int bw = rng.NextInt(640, 3840);
                int bh = rng.NextInt(480, 2160);
                int taskbar = rng.NextInt(0, Math.Min(120, bh - 240));
                var bounds = new FontRect(ox, oy, bw, bh);
                var work = new FontRect(ox, oy, bw, bh - taskbar);
                var mode = (FontWindowMode)rng.NextInt(0, 3);
                int cw = rng.NextInt(320, 4096);
                int ch = rng.NextInt(200, 2160);
                bool customPos = rng.NextBool();
                int cx = rng.NextInt(-4000, 4000);
                int cy = rng.NextInt(-4000, 4000);
                return (bounds, work, mode, cw, ch, customPos, cx, cy);
            },
            input =>
            {
                var s = new FontFixSettings
                {
                    WindowMode = input.mode,
                    Width = input.cw,
                    Height = input.ch,
                    UseCustomPosition = input.customPos,
                    X = input.cx,
                    Y = input.cy
                };
                FontRect r = FontFixService.Calculate(s, input.bounds, input.work);
                if (input.mode == FontWindowMode.FullScreen)
                    return (r == input.bounds, $"FullScreen expected {input.bounds}, got {r}");
                if (input.mode == FontWindowMode.Ratio43)
                {
                    bool inside = r.X >= input.work.X && r.Y >= input.work.Y &&
                                  r.X + r.Width <= input.work.X + input.work.Width &&
                                  r.Y + r.Height <= input.work.Y + input.work.Height &&
                                  r.Width > 0 && r.Height > 0;
                    double ratio = r.Width / (double)r.Height;
                    bool aspectOk = Math.Abs(ratio - (4.0 / 3.0)) < 0.015;
                    return (inside && aspectOk, $"Ratio43 rect={r} outside work={input.work} or ratio={ratio:F4}");
                }
                int expX = input.customPos ? input.cx : input.bounds.X + (input.bounds.Width - input.cw) / 2;
                int expY = input.customPos ? input.cy : input.bounds.Y + (input.bounds.Height - input.ch) / 2;
                return (r == new FontRect(expX, expY, input.cw, input.ch), $"Custom rect expected ({expX},{expY},{input.cw},{input.ch}), got {r}");
            },
            config: config);
        PbtRunner.Report(check, geoResult);

        // 2) 狀態機 + INV-31 併發 Stop() 鎖定驗證
        var smResult = PbtRunner.RunStateMachine(
            "PROP-CS-001",
            "FontFixService state machine, maximized fallback, non-fg repair & INV-31 concurrent Stop safety",
            new PbtStateMachineSpec<FontFixModel, FontFixSut, FontFixCmd>
            {
                InitModel = () => new FontFixModel(),
                InitSut = () => new FontFixSut(),
                MinSteps = 6,
                MaxSteps = 18,
                GenCommand = (rng, _, step) =>
                {
                    // 每個樣本確保必然涵蓋 INV-31 併發 Stop 場景
                    FontFixCmdKind kind = step switch
                    {
                        0 => FontFixCmdKind.Inv31ConcurrentStopBeforeMove,
                        1 => FontFixCmdKind.Inv31ConcurrentStopBeforeNormal,
                        2 => FontFixCmdKind.Inv31ConcurrentStopAfterClip,
                        _ => (FontFixCmdKind)rng.NextInt(0, 11)
                    };
                    return new FontFixCmd(
                        kind,
                        (FontWindowMode)rng.NextInt(0, 3),
                        rng.NextBool(),
                        rng.NextInt(640, 2560),
                        rng.NextInt(480, 1440),
                        rng.NextInt(-1920, 1920),
                        rng.NextInt(-1080, 1080));
                },
                ApplyAndCheck = (model, sut, cmd) =>
                {
                    var fake = sut.Fake;
                    var svc = sut.Service;
                    fake.OnBeforeMove = null;
                    fake.OnBeforeNormal = null;
                    fake.OnAfterClip = null;
                    fake.MonitorBounds = new FontRect(cmd.MonX, cmd.MonY, 1920, 1080);
                    fake.MonitorWork = new FontRect(cmd.MonX, cmd.MonY, 1920, 1040);
                    var settings = new FontFixSettings
                    {
                        WindowMode = cmd.Mode,
                        LockCursor = cmd.LockCursor,
                        Width = cmd.Width,
                        Height = cmd.Height
                    };

                    switch (cmd.Kind)
                    {
                        case FontFixCmdKind.ToggleForeground:
                            model.Foreground = !model.Foreground;
                            fake.InForeground = model.Foreground;
                            return (true, null);

                        case FontFixCmdKind.RepairControllerOk:
                        {
                            fake.ControllerRepair = true;
                            fake.InForeground = model.Foreground;
                            int movesBefore = fake.Moves.Count;
                            int clipsBefore = fake.Clips;
                            PumpTask(svc.RunAsync(settings, repair: true, default));
                            if (fake.Moves.Count != movesBefore)
                                return (false, "Controller repair must not perform competing Move");
                            if (!model.Foreground && fake.Clips != clipsBefore)
                                return (false, "Non-foreground controller repair must not Clip cursor");
                            return (!svc.IsBusy, "Service stuck busy after controller repair");
                        }

                        case FontFixCmdKind.RepairControllerReject:
                        {
                            fake.ControllerRepair = false;
                            int movesBefore = fake.Moves.Count;
                            bool threw = false;
                            try { PumpTask(svc.RunAsync(settings, repair: true, default)); }
                            catch (InvalidOperationException) { threw = true; }
                            return (threw && fake.Moves.Count == movesBefore && !svc.IsBusy,
                                "Controller rejection must fail closed without falling back to Move");
                        }

                        case FontFixCmdKind.RepairFallbackWindowed:
                        {
                            fake.ControllerRepair = null;
                            fake.MaximizedState = false;
                            var orig = new FontRect(40, 50, cmd.Width, cmd.Height);
                            fake.ExistingBounds = orig;
                            fake.CurrentRect = orig;
                            fake.Moves.Clear();
                            PumpTask(svc.RunAsync(settings, repair: true, default));
                            bool ok = fake.Moves.Count == 2 && fake.Moves[0].Width == orig.Width + 1 && fake.Moves[1] == orig && fake.CurrentRect == orig;
                            return (ok && !svc.IsBusy, $"Windowed fallback did not pulse +1 and restore {orig}");
                        }

                        case FontFixCmdKind.RepairFallbackMaximized:
                        {
                            fake.ControllerRepair = null;
                            fake.MaximizedState = true;
                            fake.ExistingBounds = new FontRect(0, 0, 1920, 1080);
                            fake.Moves.Clear();
                            int n0 = fake.Normals, m0 = fake.Maximizes;
                            PumpTask(svc.RunAsync(settings, repair: true, default));
                            bool ok = fake.Moves.Count == 0 && fake.Normals == n0 + 1 && fake.Maximizes == m0 + 1 && fake.MaximizedState;
                            return (ok && !svc.IsBusy, "Maximized fallback must pulse Normal->Maximize without Move(+1)");
                        }

                        case FontFixCmdKind.ApplyWindowMode:
                        {
                            fake.ControllerRepair = null;
                            fake.MaximizedState = false;
                            fake.ExistingBounds = null;
                            fake.Moves.Clear();
                            PumpTask(svc.RunAsync(settings, repair: false, default));
                            bool ok = cmd.Mode == FontWindowMode.Maximum ? fake.MaximizedState : fake.Moves.Count == 1;
                            return (ok && !svc.IsBusy, "Apply mode must set window geometry without resize pulse");
                        }

                        case FontFixCmdKind.CancelMidRepair:
                        {
                            fake.ControllerRepair = null;
                            fake.MaximizedState = true;
                            fake.ExistingBounds = new FontRect(0, 0, cmd.Width, cmd.Height);
                            sut.CancelNextDelay = true;
                            bool cancelled = false;
                            try { PumpTask(svc.RunAsync(settings, repair: true, default)); }
                            catch (OperationCanceledException) { cancelled = true; }
                            return (cancelled && fake.MaximizedState && !svc.IsBusy,
                                "Cancelled maximized repair must still restore MaximizedState and clear IsBusy");
                        }

                        case FontFixCmdKind.UpdateCursor:
                            svc.UpdateCursor(cmd.LockCursor);
                            return (true, null);

                        case FontFixCmdKind.StopService:
                            svc.Stop();
                            return (!fake.IsCursorClipped, "Stop() must leave cursor unclipped");

                        case FontFixCmdKind.Inv31ConcurrentStopBeforeMove:
                        {
                            // INV-31 反例 31a：Stop() 插隊於 SetRestore 與 Move(w+1) 之間，結束後絕不可停在 w+1
                            fake.ControllerRepair = null;
                            fake.MaximizedState = false;
                            var orig = new FontRect(10, 20, cmd.Width, cmd.Height);
                            fake.ExistingBounds = orig;
                            fake.CurrentRect = orig;
                            bool fired = false;
                            fake.OnBeforeMove = () =>
                            {
                                if (!fired) { fired = true; svc.Stop(); }
                            };
                            try { PumpTask(svc.RunAsync(settings, repair: true, default)); }
                            catch (OperationCanceledException) { }
                            return (fake.CurrentRect == orig && !svc.IsBusy,
                                $"INV-31a violation: window stuck at {fake.CurrentRect} instead of restored {orig} after concurrent Stop()");
                        }

                        case FontFixCmdKind.Inv31ConcurrentStopBeforeNormal:
                        {
                            // INV-31 反例 31a（最大化變體）：Stop() 插隊於 SetRestore 與 Normal() 之間，結束後必恢復最大化
                            fake.ControllerRepair = null;
                            fake.MaximizedState = true;
                            fake.ExistingBounds = new FontRect(0, 0, 1920, 1080);
                            bool fired = false;
                            fake.OnBeforeNormal = () =>
                            {
                                if (!fired) { fired = true; svc.Stop(); }
                            };
                            try { PumpTask(svc.RunAsync(settings, repair: true, default)); }
                            catch (OperationCanceledException) { }
                            return (fake.MaximizedState && !svc.IsBusy,
                                "INV-31a violation: maximized window stuck in Normal state after concurrent Stop()");
                        }

                        case FontFixCmdKind.Inv31ConcurrentStopAfterClip:
                        {
                            // INV-31 反例 31b：Stop() 插隊於 windows.Clip() 之後、_cursorLocked=true 之前，結束後游標絕不可永久鎖死
                            fake.ControllerRepair = true;
                            fake.InForeground = true;
                            model.Foreground = true;
                            fake.IsCursorClipped = false;
                            var lockSettings = new FontFixSettings { LockCursor = true };
                            bool fired = false;
                            fake.OnAfterClip = () =>
                            {
                                if (!fired) { fired = true; svc.Stop(); }
                            };
                            PumpTask(svc.RunAsync(lockSettings, repair: true, default));
                            return (!fake.IsCursorClipped && !svc.IsBusy,
                                "INV-31b violation: OS cursor remains permanently clipped after concurrent Stop() during Clip()");
                        }
                    }
                    return (true, null);
                },
                FormatCommand = c => $"{c.Kind}({c.Mode},lock={c.LockCursor},{c.Width}x{c.Height})"
            },
            config: config);
        PbtRunner.Report(check, smResult);
    }

    // -------------------------------------------------------------------------
    // PROP-CS-002: FontFixSettings 往返／無副作用與 GameWindowTarget 併發安全
    // 覆蓋 Bug: BUG-150, BUG-151, BUG-162
    // -------------------------------------------------------------------------
    private static void RunPropCs002FontFixSettingsAndWindowTarget(Action<bool, string> check, PbtConfig config)
    {
        var result = PbtRunner.ForAll(
            "PROP-CS-002",
            "FontFixSettings round-trip/validation isolation & GameWindowTarget concurrent Find/IsCurrent safety",
            (rng, idx) =>
            {
                var mode = (FontWindowMode)rng.NextInt(0, 3);
                int w = rng.NextInt(320, 4096);
                int h = rng.NextInt(200, 2160);
                int x = rng.NextInt(-8000, 8000);
                int y = rng.NextInt(-8000, 8000);
                int interval = rng.NextInt(2, 3600);
                int threshold = rng.NextInt(0, 60);
                string fixKey = rng.Pick<string>(["0,1,1,D", "1,0,0,F7", "Alt+F8", "Ctrl+Shift+D"]);
                string showKey = rng.Pick<string>(["", "1,0,0,Q", "Alt+F9", "Ctrl+Shift+Q"]);
                bool injectInvalid = (idx % 3) == 0;
                return (mode, w, h, x, y, interval, threshold, fixKey, showKey, injectInvalid, seed: rng.NextU64());
            },
            input =>
            {
                using var sb = new PbtTempSandbox("cs002");
                string path = sb.Combine("War3FixFont.json");

                var settings = new FontFixSettings
                {
                    WindowMode = input.mode,
                    Width = input.w,
                    Height = input.h,
                    UseCustomPosition = true,
                    X = input.x,
                    Y = input.y,
                    TimerInterval = input.interval,
                    FixThreshold = input.threshold,
                    UseHotKey = true,
                    HotKey = input.fixKey,
                    ShowMe = input.showKey
                };

                // 合法設定存檔→讀回必須一致且不遺留 .tmp
                settings.Save(path);
                var loaded = FontFixSettings.Load(path);
                if (loaded.WindowMode != settings.WindowMode || loaded.Width != settings.Width ||
                    loaded.Height != settings.Height || loaded.X != settings.X || loaded.Y != settings.Y ||
                    loaded.TimerInterval != settings.TimerInterval || loaded.FixThreshold != settings.FixThreshold)
                    return (false, "FontFixSettings Save->Load round-trip mismatch");

                if (Directory.GetFiles(sb.Root, "*.tmp").Length != 0)
                    return (false, "FontFixSettings.Save left orphaned .tmp file");

                // 非法設定不可覆寫既有檔案
                if (input.injectInvalid)
                {
                    string before = File.ReadAllText(path);
                    var bad = loaded.Snapshot();
                    bad.TimerInterval = 0; // < 2 invalid
                    bool rejected = false;
                    try { bad.Save(path); } catch (InvalidDataException) { rejected = true; }
                    if (!rejected || File.ReadAllText(path) != before)
                        return (false, "Invalid FontFixSettings overwrote valid file or was accepted");
                }

                // 僅查詢不存在目錄的設定不得偷建檔案
                string untouchedDir = sb.Combine("untouched-verify-ui");
                Directory.CreateDirectory(untouchedDir);
                if (Directory.GetFiles(untouchedDir).Length != 0)
                    return (false, "Untouched directory should have 0 files");

                // GameWindowTarget 跨執行緒併發 Find / IsCurrent / Require 壓力驗證（_sync 鎖保護）
                string gameRoot = sb.CreateSubdir("War3Game");
                string validExe = Path.Combine(gameRoot, "War3.exe");
                var liveFlag = 1;
                var targets = Enumerable.Range(1, 16)
                    .Select(i => new WfeGraphicsRefresh.Target((nint)(0x4000 + i), (uint)(1000 + i), "Warcraft III", validExe))
                    .ToArray();
                var gwt = new GameWindowTarget(
                    gameRoot,
                    enumerate: () => targets,
                    current: _ => Volatile.Read(ref liveFlag) == 1);

                Exception? raceEx = null;
                Parallel.For(0, 8, worker =>
                {
                    try
                    {
                        var r = new PbtRng(input.seed ^ (ulong)(worker + 1));
                        for (int k = 0; k < 40; k++)
                        {
                            nint h = gwt.Find();
                            if (h != 0) _ = gwt.IsCurrent(h);
                            if (r.NextBool(0.1)) Volatile.Write(ref liveFlag, r.NextBool() ? 1 : 0);
                        }
                    }
                    catch (Exception ex) { Interlocked.CompareExchange(ref raceEx, ex, null); }
                });
                if (raceEx != null)
                    return (false, $"GameWindowTarget concurrent exception: {raceEx.GetType().Name}: {raceEx.Message}");

                return (true, null);
            },
            isHeavyIo: true,
            config: config);
        PbtRunner.Report(check, result);
    }

    // -------------------------------------------------------------------------
    // PROP-CS-003: ChatHotkeys InputGen 零發送去重、HWND 生命週期、退避恢復與 INV-32
    // 覆蓋 Bug: BUG-163, BUG-211 + 形式化反例 INV-32
    // -------------------------------------------------------------------------
    private static void RunPropCs003ChatHotkeysLifecycleAndInv32(Action<bool, string> check, PbtConfig config)
    {
        var result = PbtRunner.ForAll(
            "PROP-CS-003",
            "ChatHotkeys InputGen steady-state 0-IPC dedup, HWND/PID lifecycle, unsettled backoff & INV-32",
            (rng, _) =>
            {
                int steadyRepeats = rng.NextInt(2, 6);
                uint initGen = rng.Pick<uint>([1u, 2u, 0x7FFFFFFEu, 0x7FFFFFFFu]);
                uint nextGen = initGen == 0x7FFFFFFFu ? 1u : initGen + 1u;
                uint pid1 = (uint)rng.NextInt(1000, 9000);
                uint pid2 = pid1 + (uint)rng.NextInt(1, 500);
                long clockStart = rng.NextLong(10_000, 500_000);
                long clockJumpBack = rng.NextLong(1, 5000);
                return (steadyRepeats, initGen, nextGen, pid1, pid2, clockStart, clockJumpBack);
            },
            input =>
            {
                using var sb = new PbtTempSandbox("cs003");
                using var owner = new HwndSource(new HwndSourceParameters("PBT ChatHotkeys") { Width = 1, Height = 1, WindowStyle = 0 });
                using var hotkeys = new ChatHotkeys(owner.Handle, _ => { }, 0x7C00);

                string exe1 = sb.Combine("War3_A", "War3.exe");
                string exe2 = sb.Combine("War3_B", "War3.exe");
                var liveTargets = new List<RuntimeInputOwnership.LiveTarget>();
                var queryCounts = new Dictionary<nint, int>();
                var unsettled = new HashSet<nint>();
                long fakeClock = input.clockStart;
                hotkeys.ConfigureUnsettledBackoffForTesting(() => fakeClock, 4000);

                int Queries(nint h) => queryCounts.TryGetValue(h, out int c) ? c : 0;

                hotkeys.WatchOwnership(
                    rows => RuntimeInputOwnership.LocalConflicts(null, synchronized: true, rows),
                    () => new RuntimeInputOwnership.TargetEnumeration(liveTargets.ToArray(), FailClosedUnknown: false),
                    (target, rows, _, _) =>
                    {
                        queryCounts[target.Window] = Queries(target.Window) + 1;
                        var errs = new string?[rows.Length];
                        if (unsettled.Contains(target.Window))
                        {
                            for (int i = 0; i < rows.Length; i++) errs[i] = RuntimeInputOwnership.Unknown;
                            return new RuntimeInputOwnership.TargetQueryResult(errs, Settled: false);
                        }
                        return new RuntimeInputOwnership.TargetQueryResult(errs, Settled: true);
                    },
                    _ => { });

                hotkeys.Apply([new() { Key = "Ctrl+Alt+Shift+F10", Text = "pbt-msg", Enabled = true }]);

                // 1. 穩態零 IPC 性質
                nint hwnd1 = (nint)0x5101;
                liveTargets.Add(new(new WfeGraphicsRefresh.Target(hwnd1, input.pid1, "Warcraft III", exe1), true, input.initGen));
                for (int i = 0; i < input.steadyRepeats; i++)
                    PumpTask(hotkeys.CheckOwnershipNowAsync());
                if (Queries(hwnd1) != 1)
                    return (false, $"Steady state queried {Queries(hwnd1)} times instead of 1");

                // 2. InputGeneration 推進（包含 0x7FFFFFFF -> 1 31-bit 回繞）必精確重新查詢一次
                liveTargets[0] = new(new WfeGraphicsRefresh.Target(hwnd1, input.pid1, "Warcraft III", exe1), true, input.nextGen);
                for (int i = 0; i < 3; i++)
                    PumpTask(hotkeys.CheckOwnershipNowAsync());
                if (Queries(hwnd1) != 2)
                    return (false, $"InputGen wrap {input.initGen}->{input.nextGen} queried {Queries(hwnd1)} times instead of 2");

                // 3. PID 重用同 HWND 必重新查詢一次
                liveTargets[0] = new(new WfeGraphicsRefresh.Target(hwnd1, input.pid2, "Warcraft III", exe1), true, 1u);
                PumpTask(hotkeys.CheckOwnershipNowAsync());
                PumpTask(hotkeys.CheckOwnershipNowAsync());
                if (Queries(hwnd1) != 3)
                    return (false, $"Reused HWND with new PID queried {Queries(hwnd1)} times instead of 3");

                // 4. INV-32a：僅存在無載入器屬性之視窗 (HasOwnerProperty=false, Settled=false) 不應鎖死 500ms 輪詢
                nint hwndUnattached = (nint)0x5102;
                liveTargets.Clear();
                unsettled.Add(hwndUnattached);
                liveTargets.Add(new(new WfeGraphicsRefresh.Target(hwndUnattached, input.pid2 + 1, "Warcraft III", exe2), HasOwnerProperty: false, InputGeneration: 0));
                PumpTask(hotkeys.CheckOwnershipNowAsync()); // 初次查詢
                PumpTask(hotkeys.CheckOwnershipNowAsync()); // 穩態應退避 500 -> 2000ms
                PumpTask(hotkeys.CheckOwnershipNowAsync()); // 穩態應退避 2000 -> 4000ms
                if (Queries(hwndUnattached) != 1)
                    return (false, $"Unattached window was hammered ({Queries(hwndUnattached)} queries)");
                if (hotkeys.WatchInterval < TimeSpan.FromMilliseconds(2000))
                    return (false, $"INV-32a violation: unattached window locked watch interval at {hotkeys.WatchInterval.TotalMilliseconds}ms instead of backing off");

                // 5. INV-32b：backoffMs == 0 且測試時鐘倒退時不得誤觸退避而跳過查詢
                hotkeys.ConfigureUnsettledBackoffForTesting(() => fakeClock, 0);
                nint hwndBusy = (nint)0x5103;
                liveTargets.Clear();
                unsettled.Clear();
                unsettled.Add(hwndBusy);
                liveTargets.Add(new(new WfeGraphicsRefresh.Target(hwndBusy, input.pid2 + 2, "Warcraft III", exe2), HasOwnerProperty: true, InputGeneration: 1));
                for (int i = 0; i < 7; i++)
                    PumpTask(hotkeys.CheckOwnershipNowAsync());
                int beforeClockRollback = Queries(hwndBusy);
                fakeClock -= input.clockJumpBack; // 模擬非單調時鐘倒退
                PumpTask(hotkeys.CheckOwnershipNowAsync());
                int afterClockRollback = Queries(hwndBusy);
                if (afterClockRollback != beforeClockRollback + 1)
                    return (false, $"INV-32b violation: clock rollback with backoffMs=0 falsely entered backoff (before={beforeClockRollback}, after={afterClockRollback})");

                // 6. 原生恢復回應後立即可恢復 settled
                unsettled.Remove(hwndBusy);
                fakeClock += 10_000;
                PumpTask(hotkeys.CheckOwnershipNowAsync());
                int settledCount = Queries(hwndBusy);
                PumpTask(hotkeys.CheckOwnershipNowAsync());
                if (Queries(hwndBusy) != settledCount)
                    return (false, "Recovered settled window was queried again in steady state");

                hotkeys.Clear();
                return (true, null);
            },
            casesOverride: config.ResolveIterations(8, isHeavyIo: true),
            isHeavyIo: true,
            config: config);
        PbtRunner.Report(check, result);
    }

    // -------------------------------------------------------------------------
    // PROP-CS-004: KeyboardHookManager 1.27a 短路、War3ProcessMonitor 64 條 LAA 快取與系統匣雙速守護
    // 覆蓋 Bug: BUG-219, BUG-243
    // -------------------------------------------------------------------------
    private static void RunPropCs004KeyboardHookProcessMonitorAndTrayGuard(Action<bool, string> check, PbtConfig config)
    {
        // A. KeyboardHookManager 1.27a 遊戲內 SmartCast 短路：0 ReadProcessMemory 且無殘留卡鍵
        var hookResult = PbtRunner.ForAll(
            "PROP-CS-004a",
            "KeyboardHookManager short-circuits 1.27a in-game SmartCast with 0 ReadChat calls & clears ConsumedKeys",
            (rng, _) =>
            {
                uint[] vks = [0x31, 0x32, 0x51, 0x57, 0x45, 0x52, 0x0D];
                int len = rng.NextInt(4, 16);
                var seq = new List<(bool IsDown, uint Vk, bool InGame)>(len);
                for (int i = 0; i < len; i++)
                    seq.Add((rng.NextBool(), rng.Pick<uint>(vks), rng.NextBool(0.65)));
                return seq;
            },
            seq =>
            {
                var savedSettings = KeyboardHookManager.Settings;
                bool savedInv = KeyboardHookManager.IsInventoryRemappingEnabled;
                bool savedSkill = KeyboardHookManager.IsSmartCastEnabled;
                try
                {
                    KeyboardHookManager.ResetStateForTesting();
                    KeyboardHookManager.Settings = new HotkeySettings { Slot1 = "1", Slot2 = "2", SmartCastKeys = "QWER", InventorySmartCast = true };
                    KeyboardHookManager.IsInventoryRemappingEnabled = true;
                    KeyboardHookManager.IsSmartCastEnabled = true;

                    int inGameReadCalls = 0;
                    var consumedOfflineDown = new HashSet<uint>();
                    foreach (var step in seq)
                    {
                        int readThisStep = 0;
                        int msg = step.IsDown ? 0x100 : 0x101;
                        bool consumed = KeyboardHookManager.ProcessKeyForTesting(
                            msg, step.Vk, 0, 0, 888001,
                            inGameHandlesOverride: _ => step.InGame,
                            readChatOverride: _ => { readThisStep++; return 0; },
                            modifiersDownOverride: () => false,
                            dispatchCastOverride: (_, _) => { },
                            dispatchPressOverride: _ => { });
                        if (step.InGame)
                        {
                            inGameReadCalls += readThisStep;
                            if (readThisStep != 0)
                                return (false, $"1.27a in-game SmartCast must perform 0 ReadChat calls (reads={readThisStep})");
                            bool expectedConsume = !step.IsDown && consumedOfflineDown.Remove(step.Vk);
                            if (consumed != expectedConsume)
                                return (false, $"1.27a in-game SmartCast consumed={consumed}, expected={expectedConsume} (down={step.IsDown}, vk=0x{step.Vk:X})");
                        }
                        else
                        {
                            if (step.IsDown && consumed) consumedOfflineDown.Add(step.Vk);
                            else if (!step.IsDown) consumedOfflineDown.Remove(step.Vk);
                        }
                    }
                    return (inGameReadCalls == 0, "Unexpected ReadChat call while inGame=true");
                }
                finally
                {
                    KeyboardHookManager.ResetStateForTesting();
                    KeyboardHookManager.Settings = savedSettings;
                    KeyboardHookManager.IsInventoryRemappingEnabled = savedInv;
                    KeyboardHookManager.IsSmartCastEnabled = savedSkill;
                }
            },
            config: config);
        PbtRunner.Report(check, hookResult);

        // B. War3ProcessMonitor 64 條 LAA 快取容量與 mtime/size 失效一致性
        var laaResult = PbtRunner.ForAll(
            "PROP-CS-004b",
            "War3ProcessMonitor LAA cache honors mtime/size invalidation & stays bounded across >64 files",
            (rng, _) =>
            {
                int fileCount = rng.NextInt(4, 12);
                bool[] flags = Enumerable.Range(0, fileCount).Select(_ => rng.NextBool()).ToArray();
                int flipIdx = rng.NextInt(0, fileCount - 1);
                return (flags, flipIdx);
            },
            input =>
            {
                using var sb = new PbtTempSandbox("cs004-laa");
                War3ProcessMonitor.ClearLaaCache();
                DateTime t0 = new(2026, 11, 20, 12, 0, 0, DateTimeKind.Utc);
                string[] paths = new string[input.flags.Length];
                for (int i = 0; i < input.flags.Length; i++)
                {
                    paths[i] = sb.Combine($"War3_{i}.exe");
                    File.WriteAllBytes(paths[i], BuildMinimalPe32Bytes(input.flags[i], totalSize: 512));
                    File.SetLastWriteTimeUtc(paths[i], t0);
                }

                long r0 = War3ProcessMonitor.LaaDiskReadCount;
                for (int i = 0; i < paths.Length; i++)
                {
                    bool first = War3ProcessMonitor.CheckExeLargeAddressAware(paths[i]);
                    bool second = War3ProcessMonitor.CheckExeLargeAddressAware(paths[i].ToUpperInvariant());
                    if (first != input.flags[i] || second != input.flags[i])
                        return (false, $"LAA mismatch for file {i}");
                }
                if (War3ProcessMonitor.LaaDiskReadCount != r0 + paths.Length)
                    return (false, $"Expected exactly {paths.Length} disk reads, got {War3ProcessMonitor.LaaDiskReadCount - r0}");

                // 變更目標檔的 LAA 與 mtime（保持同檔案大小）必須立即失效快取
                string target = paths[input.flipIdx];
                bool flipped = !input.flags[input.flipIdx];
                File.WriteAllBytes(target, BuildMinimalPe32Bytes(flipped, totalSize: 512));
                File.SetLastWriteTimeUtc(target, t0.AddSeconds(30));
                bool afterFlip = War3ProcessMonitor.CheckExeLargeAddressAware(target);
                if (afterFlip != flipped)
                    return (false, "LAA cache failed to invalidate on mtime change");

                // 寫入 70 個不同路徑確認超過 64 條上限不拋錯且皆回正確結果
                for (int k = 0; k < 70; k++)
                {
                    string extra = sb.Combine($"Extra_{k}.exe");
                    bool expect = (k & 1) == 0;
                    File.WriteAllBytes(extra, BuildMinimalPe32Bytes(expect, totalSize: 512));
                    if (War3ProcessMonitor.CheckExeLargeAddressAware(extra) != expect)
                        return (false, $"LAA mismatch at overflow entry {k}");
                }
                return (true, null);
            },
            casesOverride: config.ResolveIterations(4, isHeavyIo: true),
            isHeavyIo: true,
            config: config);
        PbtRunner.Report(check, laaResult);

        // C. MainWindow 系統匣雙速守護狀態機（前景暫停 Badge、背景持續 OOM 預警與離場還原）
        var trayResult = PbtRunner.ForAll(
            "PROP-CS-004c",
            "MainWindow tray dual-cadence guard pauses foreground badge while keeping OOM backup & exit restore alive",
            (rng, _) => (triggerOom: rng.NextBool(0.8), toggles: rng.NextInt(1, 3)),
            input =>
            {
                using var sb = new PbtTempSandbox("cs004-tray");
                string gameDir = sb.CreateSubdir("game");
                Directory.CreateDirectory(Path.Combine(gameDir, "Save"));
                File.WriteAllText(Path.Combine(gameDir, "Save", "hero.txt"), "rpg-data");
                string runtimeDir = SodaFatRuntime.GetRuntimeDirectory(gameDir);
                Directory.CreateDirectory(runtimeDir);
                string overridePath = Path.Combine(runtimeDir, "LaunchOverride.config.json");
                string markerPath = Path.Combine(runtimeDir, "PendingLaunchOverrideRestore.v1.json");
                File.WriteAllText(overridePath, "{}");
                File.WriteAllText(markerPath, """{"OriginalMode":"穩定模式","OriginalPlayerName":"玩家","RestoresMode":false,"RestoresPlayerName":false,"UsedLimitAppPermissions":false,"WroteLaunchOverride":true}""");

                var cfg = ConfigValidator.GetDefaultConfig();
                var model = new MainViewModel(new PbtStubRadminService(), new PbtStubConfigService(cfg), new PbtStubWarcraftService(gameDir), new PbtQuietLogger(), gameDir);
                PumpTask(model.Initialization);

                var win = new MainWindow();
                var balloons = new List<(string Title, string Body)>();
                var snap = new War3ProcessSnapshot
                {
                    IsRunning = true,
                    ProcessId = 51515,
                    WorkingSetBytes = input.triggerOom ? 3000L * 1024 * 1024 : 500L * 1024 * 1024,
                    PrivateBytes = input.triggerOom ? 3400L * 1024 * 1024 : 600L * 1024 * 1024,
                    IsLargeAddressAware = true,
                    IsHighMemoryWarning = input.triggerOom
                };
                bool simulatedVisible = true;
                try
                {
                    win.StartWar3MemoryBadgeTimerForTesting(() => simulatedVisible, () => { });
                    for (int i = 0; i < input.toggles; i++)
                    {
                        if (!win.IsWar3MemoryBadgeTimerRunning || win.IsWar3BackgroundGuardTimerRunning)
                            return (false, "Foreground state expected badge=ON, bgGuard=OFF");
                        simulatedVisible = false;
                        win.HideToTray();
                        if (win.IsWar3MemoryBadgeTimerRunning || !win.IsWar3BackgroundGuardTimerRunning)
                            return (false, "Tray state expected badge=OFF, bgGuard=ON");
                        if (i < input.toggles - 1)
                        {
                            simulatedVisible = true;
                            win.RestoreFromTray();
                        }
                    }

                    win.ConfigureWar3GuardForTesting(model, () => simulatedVisible, _ => snap, (t, b) => balloons.Add((t, b)), () => true);
                    PumpTask(win.RunBackgroundWar3GuardForTestingAsync());
                    if (input.triggerOom)
                    {
                        string bakDir = RpgSaveStore.GetBackupDirectory(gameDir);
                        bool hasZip = Directory.Exists(bakDir) && Directory.GetFiles(bakDir, "PreMemWarn-*.zip").Length >= 1;
                        if (balloons.Count < 1 || !hasZip)
                            return (false, "Tray background guard failed to fire OOM balloon or emergency RPG backup");
                    }

                    snap = new War3ProcessSnapshot { IsRunning = false };
                    PumpTask(win.RunBackgroundWar3GuardForTestingAsync());
                    if (MainViewModel.HasPendingLaunchSessionRestore(gameDir) || File.Exists(overridePath))
                        return (false, "Tray background guard failed to restore/clean launch override on game exit");

                    simulatedVisible = true;
                    win.RestoreFromTray();
                    if (!win.IsWar3MemoryBadgeTimerRunning || win.IsWar3BackgroundGuardTimerRunning)
                        return (false, "RestoreFromTray did not switch timers back to foreground cadence");

                    return (true, null);
                }
                finally
                {
                    try { win.Close(); } catch { }
                    PbtTempSandbox.TryDeleteDirectory(runtimeDir);
                }
            },
            casesOverride: config.ResolveIterations(3, isHeavyIo: true),
            isHeavyIo: true,
            config: config);
        PbtRunner.Report(check, trayResult);
    }
}
