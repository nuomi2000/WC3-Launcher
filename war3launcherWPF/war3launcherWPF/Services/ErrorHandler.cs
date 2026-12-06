using System.Diagnostics;
using System.Windows;
using war3launcherWPF.Services.Interfaces;

namespace war3launcherWPF.Services;

public static class ErrorHandler
{
    private static ILogger? _logger;
    public static void Initialize(ILogger logger) => _logger = logger;

    private static void SafeRun(Action action) { try { action(); } catch (Exception ex) { Debug.WriteLine(ex); } }

    private static void TryShowDialog(string message, string title, MessageBoxImage icon) =>
        SafeRun(() => { if (!App.IsVerifyUiMode) WC3.SharedUI.AppDialog.Show(message, title, MessageBoxButton.OK, icon); });

    public static void HandleException(Exception ex, string operation, bool showMessageBox = true)
    {
        SafeRun(() => _logger?.LogError($"操作 '{operation}' 時發生錯誤", ex));
        if (showMessageBox)
            TryShowDialog(string.IsNullOrEmpty(ex.Message) ? $"執行 {operation} 時發生未知錯誤" : ex.Message, "錯誤", MessageBoxImage.Error);
    }

    public static void HandleWarning(string message, bool showMessageBox = true)
    {
        SafeRun(() => _logger?.LogWarning(message));
        if (showMessageBox) TryShowDialog(message, "警告", MessageBoxImage.Warning);
    }

    public static void ShowInformation(string message, string title = "資訊")
    {
        SafeRun(() => _logger?.LogInformation($"{title}: {message}"));
        TryShowDialog(message, title, MessageBoxImage.Information);
    }

    public static bool ShowConfirmation(string message, string title = "確認")
    {
        SafeRun(() => _logger?.LogInformation($"顯示確認對話框: {title} - {message}"));
        try { return WC3.SharedUI.AppDialog.Show(message, title, MessageBoxButton.YesNo, MessageBoxImage.Question) == MessageBoxResult.Yes; }
        catch (Exception ex) { Debug.WriteLine(ex); return false; }
    }
}
