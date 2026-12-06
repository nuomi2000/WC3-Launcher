using System.ComponentModel;
using System.Diagnostics;
using System.Security.Principal;
using System.Windows;
using static war3apienvWPF.ManifestFileMigrator;

namespace war3apienvWPF;

public partial class App : Application
{
    internal static bool IsVerifyUiMode { get; private set; }
    private static bool s_isHandlingUiException;

    private static void CleanupAndExit(object? error)
    {
        war3apienvWPF.MainWindow.CleanupActiveVerifyTempDir();
        Console.Error.WriteLine(error);
        Environment.Exit(2);
    }

    private static void ShowOffscreen(Window w, bool close = false)
    {
        (w.WindowStartupLocation, w.Left, w.Top, w.ShowInTaskbar) = (WindowStartupLocation.Manual, -10000, -10000, false);
        w.Show();
        w.UpdateLayout();
        if (close) w.Close();
    }

    protected override async void OnStartup(StartupEventArgs e)
    {
        base.OnStartup(e);
        IsVerifyUiMode = e.Args.Any(a => Eq(a, "--verify-ui"));
        AttachGlobalExceptionHandlers();
        if (!IsVerifyUiMode)
        {
            using var id = WindowsIdentity.GetCurrent();
            if (!new WindowsPrincipal(id).IsInRole(WindowsBuiltInRole.Administrator)) { RestartCurrentProcessAsAdministrator(); return; }
            (MainWindow = new MainWindow()).Show();
            return;
        }
        try
        {
            var win = new MainWindow();
            MainWindow = win;
            ShowOffscreen(win);
            await win.WaitForInitializationAsync();
            win.UpdateLayout();
            await win.VerifyFullInstallerPipelineAsync(e.Args.Any(a => Eq(a, "--require-payload")));
            ShowOffscreen(WC3.SharedUI.ConfirmationDialog.CreateMessage("UI 驗證", "測試對話框與捲軸模板", MessageBoxButton.YesNoCancel), true);
            win.Close();
            Shutdown(0);
        }
        catch (Exception ex) { CleanupAndExit(ex); }
    }

    private static void LogUnhandled(string source, object? error)
    {
        try
        {
            string baseDir = PathGuard.Full(InstallerPaths.BaseDirectory);
            PathGuard.RejectLinkedAncestorsAllowCloud(baseDir);
            string path = Path.Combine(baseDir, "install-error.log");
            if (!IsNonCloudLink(path)) File.AppendAllText(path, $"[{DateTime.Now:yyyy-MM-dd HH:mm:ss}] {source}: {error}{Environment.NewLine}");
        }
        catch { }
    }

    private void AttachGlobalExceptionHandlers()
    {
        DispatcherUnhandledException += (_, args) =>
        {
            if (IsVerifyUiMode) CleanupAndExit(args.Exception);
            if (s_isHandlingUiException) { args.Handled = true; Environment.Exit(1); return; }
            s_isHandlingUiException = true;
            try
            {
                LogUnhandled("UI 執行緒未處理例外", args.Exception);
                string msg = $"發生未預期的錯誤：{args.Exception.Message}\n詳細資訊已寫入 install-error.log。";
                try { WC3.SharedUI.AppDialog.Show(msg); }
                catch { try { MessageBox.Show(msg, "錯誤", MessageBoxButton.OK, MessageBoxImage.Error); } catch { } }
                args.Handled = true;
            }
            finally { s_isHandlingUiException = false; }
        };
        TaskScheduler.UnobservedTaskException += (_, args) => { LogUnhandled("背景工作未觀察例外", args.Exception); args.SetObserved(); };
        AppDomain.CurrentDomain.UnhandledException += (_, args) =>
        {
            if (IsVerifyUiMode) CleanupAndExit(args.ExceptionObject);
            LogUnhandled(args.IsTerminating ? "未處理例外（即將終止）" : "未處理例外", args.ExceptionObject);
        };
    }

    private void RestartCurrentProcessAsAdministrator()
    {
        using var current = Process.GetCurrentProcess();
        string? exePath = Environment.ProcessPath ?? current.MainModule?.FileName;
        if (exePath == null) { WC3.SharedUI.AppDialog.Show("無法獲取應用程式的路徑。"); Shutdown(); return; }

        var psi = new ProcessStartInfo(exePath) { Verb = "runas", UseShellExecute = true, ErrorDialog = false };
        foreach (string arg in Environment.GetCommandLineArgs().Skip(1)) psi.ArgumentList.Add(arg);
        try { StartProcessWithSharingRetryAsync(psi, 10, 250).GetAwaiter().GetResult(); }
        catch (Win32Exception ex)
        {
            WC3.SharedUI.AppDialog.Show(ex.NativeErrorCode is 32 or 110
                ? "檔案目前正被系統防毒或解壓縮程式掃描中，請稍候 2 秒再重新開啟。"
                : "該應用需要管理員權限才能運行。");
        }
        Shutdown();
    }
}
