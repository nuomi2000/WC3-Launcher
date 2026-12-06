using System.IO;
using System.Reflection;
using System.Windows.Threading;
using war3apienvWPF;
using war3launcherWPF.Config;
using war3launcherWPF.Services;
using war3launcherWPF.Services.Interfaces;
using war3launcherWPF.ViewModels;

internal static class OptimizationTests
{
    public static void Run(string fixture, Action<bool, string> check)
    {
        string source = Path.Combine(fixture, "copy-source");
        string target = Path.Combine(fixture, "copy-target");
        Directory.CreateDirectory(Path.Combine(source, "nested", "empty"));
        File.WriteAllText(Path.Combine(source, "root.txt"), "new content");
        File.WriteAllBytes(Path.Combine(source, "nested", "data.bin"), Enumerable.Range(0, 256).Select(i => (byte)i).ToArray());
        Directory.CreateDirectory(target);
        File.WriteAllText(Path.Combine(target, "root.txt"), "old content");
        FileCopyService.CopyDirectoryAsync(source, target).GetAwaiter().GetResult();
        check(File.ReadAllText(Path.Combine(target, "root.txt")) == "new content", "copy overwrites existing files");
        check(File.ReadAllBytes(Path.Combine(source, "nested", "data.bin")).SequenceEqual(
            File.ReadAllBytes(Path.Combine(target, "nested", "data.bin"))), "recursive copy preserves file contents");
        check(Directory.Exists(Path.Combine(target, "nested", "empty")), "recursive copy preserves empty directories");
        string flat = Path.Combine(fixture, "flat-copy");
        FileCopyService.CopyDirectoryAsync(source, flat, recursive: false).GetAwaiter().GetResult();
        check(File.Exists(Path.Combine(flat, "root.txt")) && !Directory.Exists(Path.Combine(flat, "nested")),
            "root payload copy does not include subdirectories");
        try
        {
            FileCopyService.CopyDirectoryAsync(source, Path.Combine(source, "child")).GetAwaiter().GetResult();
            check(false, "copy rejects overlapping directories");
        }
        catch (IOException) { check(!Directory.Exists(Path.Combine(source, "child")), "copy rejects overlapping directories"); }
        string canceledTarget = Path.Combine(fixture, "canceled-copy");
        try
        {
            FileCopyService.CopyDirectoryAsync(source, canceledTarget, cancellationToken: new CancellationToken(true)).GetAwaiter().GetResult();
            check(false, "canceled copy does not write files");
        }
        catch (OperationCanceledException) { check(!Directory.Exists(canceledTarget), "canceled copy does not write files"); }
        string fonts = Path.Combine(fixture, "fonts");
        FileCopyService.CopyFontFilesAsync(Path.Combine(source, "root.txt"), fonts).GetAwaiter().GetResult();
        check(Directory.GetFiles(fonts).Length == 6 && Directory.GetFiles(fonts).All(p => File.ReadAllText(p) == "new content"),
            "all six font aliases retain identical contents");

        CheckUiInitialization(check);

        var logger = new TestLogger();
        var monitor = new PerformanceMonitorService(logger);
        monitor.Dispose();
        monitor.Dispose();
        typeof(PerformanceMonitorService).GetMethod("MonitorPerformance", BindingFlags.NonPublic | BindingFlags.Instance)!
            .Invoke(monitor, [null]);
        check(logger.Errors == 0, "queued monitoring callbacks do not access disposed process handles");
    }

    private static void CheckUiInitialization(Action<bool, string> check)
    {
        var dispatcher = Dispatcher.CurrentDispatcher;
        var previousContext = SynchronizationContext.Current;
        SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext(dispatcher));
        try
        {
            int uiThread = Environment.CurrentManagedThreadId;
            var configService = new DeferredConfigService();
            var vpn = new TestRadminService();
            var model = new MainViewModel(vpn, configService, null!, new TestLogger(), "unused");
            check(!model.Initialization.IsCompleted, "initialization waits for persisted settings");
            var threads = new List<int>();
            model.PropertyChanged += (_, _) => threads.Add(Environment.CurrentManagedThreadId);
            var config = ConfigValidator.GetDefaultConfig();
            config.Name = "Persisted player";
            var frame = new DispatcherFrame();
            var timeout = new DispatcherTimer { Interval = TimeSpan.FromSeconds(5) };
            timeout.Tick += (_, _) => frame.Continue = false;
            timeout.Start();
            _ = model.Initialization.ContinueWith(_ => dispatcher.BeginInvoke(new Action(() => frame.Continue = false)), TaskScheduler.Default);
            _ = Task.Run(() => configService.Completion.SetResult(config));
            Dispatcher.PushFrame(frame);
            timeout.Stop();
            check(model.Initialization.IsCompletedSuccessfully && model.UserName == "Persisted player" && !model.IsLoading,
                "awaited initialization exposes loaded settings");
            check(threads.Count > 0 && threads.All(thread => thread == uiThread), "initialization property changes stay on the UI thread");
            check(vpn.ReadCount == 1, "initialization queries VPN status once");
        }
        finally { SynchronizationContext.SetSynchronizationContext(previousContext); }
    }

    private sealed class DeferredConfigService : IConfigService
    {
        public TaskCompletionSource<AppConfig> Completion { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);
        public Task<AppConfig> LoadConfigAsync() => Completion.Task;
        public Task SaveConfigAsync(AppConfig config) => Task.CompletedTask;
        public Task<AppConfig> GetDefaultConfigAsync() => Task.FromResult(ConfigValidator.GetDefaultConfig());
        public Task<bool> ValidateConfigAsync(AppConfig config) => Task.FromResult(true);
    }

    private sealed class TestRadminService : IRadminService
    {
        public int ReadCount { get; private set; }
        public Task<RadminStatus> GetStatusAsync() { ReadCount++; return Task.FromResult(new RadminStatus()); }
        public Task StartAsync() => Task.CompletedTask;
        public Task StopAsync() => Task.CompletedTask;
    }

    private sealed class TestLogger : ILogger
    {
        public int Errors { get; private set; }
        public void LogInformation(string message) { }
        public void LogWarning(string message) { }
        public void LogError(string message, Exception? exception = null) { Errors++; }
        public void LogDebug(string message) { }
    }
}
