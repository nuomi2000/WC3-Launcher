using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Security.Cryptography;
using System.Security.Principal;
using System.Text;
using System.Windows;
using Microsoft.Win32;
using war3launcherWPF.Constants;
using war3launcherWPF.Services;
using war3launcherWPF.Services.Interfaces;

namespace war3launcherWPF;

public partial class App : Application
{
    private static readonly string[] ExternalMapExtensions = [".w3x", ".w3m", ".w3n", ".mpq"];

    internal static bool IsVerifyUiMode { get; private set; }
    private static string? s_verifySandbox, s_verifyRegistryPath;
    private static readonly object PendingOpenMapFileGate = new();
    private readonly object _pendingExternalMapGate = new();
    private ILogger? _logger;
    private bool _isHandlingUiException;
    private Mutex? _singleInstanceMutex;
    private EventWaitHandle? _wakeEvent;
    private ManualResetEventSlim? _wakeStopEvent;
    private Thread? _wakeThread;
    private string? _pendingExternalMapPath;

    private static void TryQuiet(Action action) { try { action(); } catch { } }
    private static void RejectLinks(string path) => MapArchiveEditor.RejectExportLinks(path, allowCloudAncestors: true);
    private static void ShowError(string message) => WC3.SharedUI.AppDialog.Show(message, "錯誤", MessageBoxButton.OK, MessageBoxImage.Error);
    private static bool IsExternalMapExtension(string path) => ExternalMapExtensions.Contains(Path.GetExtension(path), StringComparer.OrdinalIgnoreCase);
    private static string GetPendingOpenMapPath(string basePath) => Path.Combine(SodaFatRuntime.GetRuntimeDirectory(basePath), "PendingOpenMap.txt");

    private static bool IsAllowedExternalMapPath(string? candidate)
    {
        if (string.IsNullOrWhiteSpace(candidate) || candidate.Length > 1024) return false;
        try { if (!IsExternalMapExtension(candidate) || !File.Exists(candidate)) return false; RejectLinks(candidate); return true; }
        catch { return false; }
    }

    internal static string? TryReadAndClearPendingOpenMap(string basePath)
    {
        lock (PendingOpenMapFileGate)
        {
            try
            {
                string path = GetPendingOpenMapPath(basePath);
                if (!File.Exists(path)) return null;
                RejectLinks(path);
                string? openMap = new FileInfo(path).Length is > 0 and <= 4096 ? File.ReadAllText(path, Encoding.UTF8).Trim() : null;
                TryQuiet(() => File.Delete(path));
                return IsAllowedExternalMapPath(openMap) ? openMap : null;
            }
            catch { return null; }
        }
    }

    private static void WritePendingOpenMap(string basePath, string pendingMapArg) => TryQuiet(() =>
    {
        string runtimeDir = SodaFatRuntime.GetRuntimeDirectory(basePath);
        RejectLinks(runtimeDir);
        Directory.CreateDirectory(runtimeDir);
        RejectLinks(runtimeDir);
        string target = GetPendingOpenMapPath(basePath), tmp = $"{target}.{Guid.NewGuid():N}.tmp";
        RejectLinks(target);
        try { File.WriteAllText(tmp, pendingMapArg, AtomicJsonStore.Utf8NoBom); File.Move(tmp, target, true); }
        finally { if (File.Exists(tmp)) TryQuiet(() => File.Delete(tmp)); }
    });

    private bool TryAcquireSingleInstance(string basePath, string? pendingMapArg)
    {
        string normalized = Path.GetFullPath(basePath).TrimEnd('\\', '/').ToUpperInvariant();
        string tag = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(normalized)))[..12], wakeName = @"Local\WC3LauncherWake_" + tag;
        var mutex = new Mutex(true, @"Local\WC3Launcher_" + tag, out bool createdNew);
        if (!createdNew)
        {
            mutex.Dispose();
            if (!string.IsNullOrWhiteSpace(pendingMapArg)) WritePendingOpenMap(basePath, pendingMapArg);
            TryQuiet(() => { if (EventWaitHandle.TryOpenExisting(wakeName, out var e)) using (e) e.Set(); });
            return false;
        }
        _singleInstanceMutex = mutex;
        TryQuiet(() => { _wakeEvent = new EventWaitHandle(false, EventResetMode.AutoReset, wakeName); _wakeStopEvent = new ManualResetEventSlim(false); });
        return true;
    }

    private void StartWakeListener(string basePath)
    {
        if (_wakeEvent == null || _wakeStopEvent == null || _wakeThread != null) return;
        (_wakeThread = new Thread(() =>
        {
            WaitHandle[] handles = [_wakeEvent, _wakeStopEvent.WaitHandle];
            while (true)
            {
                int signaled;
                try { signaled = WaitHandle.WaitAny(handles); } catch { break; }
                if (signaled != 0) break;
                if (TryReadAndClearPendingOpenMap(basePath) is { Length: > 0 } openMap) lock (_pendingExternalMapGate) _pendingExternalMapPath = openMap;
                TryQuiet(() => _ = Dispatcher.InvokeAsync(HandleWakeOnUiAsync));
            }
        }) { IsBackground = true, Name = "WC3LauncherWakeListener" }).Start();
    }

    private async Task HandleWakeOnUiAsync()
    {
        try
        {
            if (MainWindow is not MainWindow mw) return;
            mw.RestoreFromTray();
            mw.Topmost = true;
            mw.Topmost = false;
            string? toOpen;
            lock (_pendingExternalMapGate) { toOpen = _pendingExternalMapPath; _pendingExternalMapPath = null; }
            if (!string.IsNullOrWhiteSpace(toOpen) && IsAllowedExternalMapPath(toOpen))
                await mw.OpenMapInEditorFromExternalAsync(toOpen);
        }
        catch (Exception ex) { _logger?.LogError("處理單實例喚醒開啟地圖失敗", ex); }
    }

    private static void SetVerifyStoreOverrides(string? dir)
    {
        if (dir != null) Directory.CreateDirectory(dir);
        string? P(string name) => dir == null ? null : Path.Combine(dir, name);
        TryQuiet(() => LauncherProfileStore.OverrideStorePath = P("LauncherProfiles.v1.json"));
        TryQuiet(() => MapUserProfileStore.OverrideStorePath = P("MapUserProfiles.v1.json"));
        TryQuiet(() => ModProfileStore.OverrideStorePath = P("ModProfiles.v1.json"));
        TryQuiet(() => MapMetadataCacheStore.OverrideCachePath = P("MapMetadataCache.v1.json"));
        TryQuiet(() => ReplayMetadataCacheStore.OverrideCachePath = P("ReplayMetadataCache.v1.json"));
    }

    private static void SetupVerifySandbox()
    {
        s_verifySandbox = Path.Combine(Path.GetTempPath(), $"wc3-verify-launcher-{Guid.NewGuid():N}");
        s_verifyRegistryPath = $@"Software\WC3VerifyUiSandbox\{Guid.NewGuid():N}";
        (string Sub, string File, string Body)[] seeds =
        [
            (@"war3launch\bin", "EverConfig.cfg", WarcraftService.DefaultEverConfig),
            (@"war3launch\plugin\warcraft3", "config.cfg", WarcraftService.DefaultPluginConfig)
        ];
        foreach (var (sub, file, body) in seeds)
        {
            string dir = Path.Combine(s_verifySandbox, sub);
            Directory.CreateDirectory(dir);
            File.WriteAllText(Path.Combine(dir, file), body, AtomicJsonStore.Utf8NoBom);
        }
        SetVerifyStoreOverrides(Path.Combine(s_verifySandbox, "_verify_stores"));
        GameDirectory.OverrideForProcess(s_verifySandbox);
    }

    private static void ExitVerifyOnError(object error) { CleanupVerifySandbox(); Console.Error.WriteLine(error); Environment.Exit(2); }

    protected override async void OnStartup(StartupEventArgs e)
    {
        try
        {
            IsVerifyUiMode = e.Args.Any(a => string.Equals(a, "--verify-ui", StringComparison.OrdinalIgnoreCase));
            RegisterGlobalExceptionHandlers();
            if (!IsVerifyUiMode && !IsAdministrator()) { RestartAsAdministrator(); return; }
            if (IsVerifyUiMode) SetupVerifySandbox();

            _logger = new FileLogger();
            ErrorHandler.Initialize(_logger);
            _logger.LogInformation("應用程式啟動");

            if (IsVerifyUiMode)
            {
                try
                {
                    ServiceContainer.Initialize(_logger, s_verifySandbox, s_verifyRegistryPath);
                    var w = new MainWindow { WindowStartupLocation = WindowStartupLocation.Manual, Left = -10000, Top = -10000, ShowInTaskbar = false };
                    w.Show();
                    w.UpdateLayout();
                    await w.VerifyAllUiComponentsAsync();
                    w.Close();
                    Shutdown(0);
                    return;
                }
                finally { CleanupVerifySandbox(); }
            }

            string? mapArg = e.Args.FirstOrDefault(arg => File.Exists(arg) && IsExternalMapExtension(arg));
            if (!TryAcquireSingleInstance(GameDirectory.Current, mapArg)) { Shutdown(0); return; }

            ServiceContainer.Initialize(_logger);
            _logger.LogInformation("管理員權限驗證成功");
            var mainWindow = new MainWindow();
            mainWindow.Show();
            string? earlyMap = TryReadAndClearPendingOpenMap(GameDirectory.Current);
            StartWakeListener(GameDirectory.Current);
            if (!string.IsNullOrWhiteSpace(earlyMap))
                await mainWindow.OpenMapInEditorFromExternalAsync(earlyMap);
        }
        catch (Exception ex) { if (IsVerifyUiMode) ExitVerifyOnError(ex); ShowError($"應用程式啟動失敗: {ex.Message}"); Shutdown(); }
    }

    private static void CleanupVerifySandbox()
    {
        string? sandbox = Interlocked.Exchange(ref s_verifySandbox, null), regPath = Interlocked.Exchange(ref s_verifyRegistryPath, null);
        SetVerifyStoreOverrides(null);
        TryQuiet(ServiceContainer.Cleanup);
        if (!string.IsNullOrWhiteSpace(regPath))
            TryQuiet(() =>
            {
                Registry.CurrentUser.DeleteSubKeyTree(regPath, false);
                using var parent = Registry.CurrentUser.OpenSubKey(@"Software\WC3VerifyUiSandbox");
                if (parent is { SubKeyCount: 0, ValueCount: 0 }) { parent.Close(); Registry.CurrentUser.DeleteSubKey(@"Software\WC3VerifyUiSandbox", false); }
            });
        if (!string.IsNullOrWhiteSpace(sandbox))
            foreach (string dir in new[] { SodaFatRuntime.GetRuntimeDirectory(sandbox), sandbox })
                TryQuiet(() => { if (Directory.Exists(dir)) Directory.Delete(dir, true); });
    }

    private bool IsAdministrator()
    {
        try { using var id = WindowsIdentity.GetCurrent(); return new WindowsPrincipal(id).IsInRole(WindowsBuiltInRole.Administrator); }
        catch (Exception ex) { _logger?.LogError("檢查管理員權限時發生錯誤", ex); return false; }
    }

    private void RestartAsAdministrator()
    {
        try
        {
            using var current = Process.GetCurrentProcess();
            string? exePath = Environment.ProcessPath ?? current.MainModule?.FileName;
            if (string.IsNullOrWhiteSpace(exePath)) { _logger?.LogError("無法獲取應用程式的主模塊"); ShowError(AppConstants.CannotGetMainModuleMessage); return; }
            var startInfo = new ProcessStartInfo(exePath) { Verb = "runas", UseShellExecute = true, ErrorDialog = false };
            foreach (string arg in Environment.GetCommandLineArgs().Skip(1)) startInfo.ArgumentList.Add(arg);
            for (int attempt = 1; ; attempt++)
                try { Process.Start(startInfo); break; }
                catch (Win32Exception ex) when (attempt < 10 && ex.NativeErrorCode is 32 or 110) { Thread.Sleep(250); }
            _logger?.LogInformation("已嘗試以管理員身份重啟應用程式");
        }
        catch (Win32Exception ex)
        {
            _logger?.LogError("重啟為管理員時發生錯誤", ex);
            ShowError(ex.NativeErrorCode is 32 or 110 ? "檔案目前正被系統防毒或解壓縮程式掃描中，請稍候 2 秒再重新開啟。" : AppConstants.AdminRightsRequiredMessage);
        }
        catch (Exception ex) { _logger?.LogError("重啟應用程式時發生未知錯誤", ex); ShowError($"重啟應用程式時發生錯誤: {ex.Message}"); }
        finally { Current.Shutdown(); }
    }

    private void RegisterGlobalExceptionHandlers()
    {
        DispatcherUnhandledException += (_, args) =>
        {
            if (IsVerifyUiMode) ExitVerifyOnError(args.Exception);
            if (_isHandlingUiException) { args.Handled = true; Environment.Exit(1); return; }
            _isHandlingUiException = true;
            try
            {
                _logger?.LogError("UI 執行緒未處理例外", args.Exception);
                string msg = $"發生未預期的錯誤：{args.Exception.Message}\n詳細資訊已寫入 Logs 目錄。";
                try { ShowError(msg); } catch { TryQuiet(() => MessageBox.Show(msg, "錯誤", MessageBoxButton.OK, MessageBoxImage.Error)); }
                args.Handled = true;
            }
            finally { _isHandlingUiException = false; }
        };
        TaskScheduler.UnobservedTaskException += (_, args) => { _logger?.LogError("背景工作未觀察例外", args.Exception); args.SetObserved(); };
        AppDomain.CurrentDomain.UnhandledException += (_, args) =>
        {
            if (IsVerifyUiMode) ExitVerifyOnError(args.ExceptionObject);
            if (args.ExceptionObject is Exception ex) _logger?.LogError(args.IsTerminating ? "未處理例外（應用程式即將終止）" : "未處理例外", ex);
            else _logger?.LogError("未處理例外：" + args.ExceptionObject);
        };
    }

    protected override void OnExit(ExitEventArgs e)
    {
        TryQuiet(() => _wakeStopEvent?.Set());
        TryQuiet(() => _wakeThread?.Join(500));
        TryQuiet(() => _singleInstanceMutex?.ReleaseMutex());
        foreach (IDisposable? d in new IDisposable?[] { _wakeEvent, _wakeStopEvent, _singleInstanceMutex }) TryQuiet(() => d?.Dispose());
        (_wakeThread, _wakeEvent, _wakeStopEvent, _singleInstanceMutex) = (null, null, null, null);
        ServiceContainer.Cleanup();
        _logger?.LogInformation("應用程式退出");
        base.OnExit(e);
    }
}
