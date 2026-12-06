using System;
using System.Threading.Tasks;
using war3launcherWPF.Services;

namespace war3launcherWPF.Utils;

/// <summary>
/// The only sanctioned async-void entry point for WPF event handlers: any exception escaping the
/// awaited work is logged and shown instead of terminating the process.
/// </summary>
public static class UiTask
{
    public static async void Run(Func<Task> action, string operation)
    {
        try { await action(); }
        catch (Exception ex) { ErrorHandler.HandleException(ex, operation); }
    }
}
