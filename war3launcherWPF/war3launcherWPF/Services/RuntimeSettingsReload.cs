using System.IO;
using static war3launcherWPF.Utils.Win32Native;

namespace war3launcherWPF.Services;

internal static class RuntimeSettingsReload
{
    private const uint Applied = 0x48520001, Busy = 0x48520002, Queued = 0x48520005;

    internal sealed record Result(int Applied, int Pending, int Failed, int RestartRequired = 0)
    {
        public string Message => Applied + Pending + Failed + RestartRequired == 0
            ? "已保存；下次啟動時使用這些設定。"
            : $"已保存；{Applied} 個遊戲已更新功能內設定、改鍵與智能施法開關。" +
              (Pending > 0 ? $" {Pending} 個遊戲的背景設定仍在更新，稍後可再保存確認。" : "") +
              (RestartRequired > 0 ? $" {RestartRequired} 個遊戲需要重新啟動以套用部分設定。" : "") +
              " 其他主開關於下次啟動生效。" +
              (Failed > 0 ? $" {Failed} 個遊戲未能套用，請稍後重試或重開遊戲；詳見遊戲 Logs。" : "");
    }

    internal static bool HasRunningGame(string basePath,
        Func<IEnumerable<WfeGraphicsRefresh.Target>>? enumerate = null, Func<WfeGraphicsRefresh.Target, bool>? current = null)
    {
        if (string.IsNullOrWhiteSpace(basePath)) return false;
        string root;
        try { root = Path.TrimEndingDirectorySeparator(Path.GetFullPath(basePath)); }
        catch (Exception ex) when (ex is ArgumentException or NotSupportedException or PathTooLongException) { return false; }
        var checkCurrent = current ?? WfeGraphicsRefresh.IsCurrent;
        return (enumerate ?? WfeGraphicsRefresh.Enumerate)().Any(t => WfeGraphicsRefresh.MatchesInstall(t, root) && checkCurrent(t));
    }

    internal static Task<Result> ApplyAsync(string basePath,
        Func<IEnumerable<WfeGraphicsRefresh.Target>>? enumerate = null, Func<nint, int, uint>? send = null,
        Func<WfeGraphicsRefresh.Target, bool>? current = null, Func<int, Task>? delay = null) => Task.Run(async () =>
    {
        string root = Path.TrimEndingDirectorySeparator(Path.GetFullPath(basePath));
        var checkCurrent = current ?? WfeGraphicsRefresh.IsCurrent;
        var sendCommand = send ?? Send;
        var wait = delay ?? Task.Delay;
        int applied = 0, pending = 0, failed = 0, restart = 0;
        var seen = new HashSet<uint>();
        foreach (var target in (enumerate ?? WfeGraphicsRefresh.Enumerate)())
        {
            if (!WfeGraphicsRefresh.MatchesInstall(target, root) || !seen.Add(target.ProcessId)) continue;
            if (seen.Count > 16) break;
            uint result = 0;
            for (int attempt = 0; attempt < 8 && checkCurrent(target); ++attempt)
            {
                if ((result = sendCommand(target.Window, 6)) != Busy) break;
                await wait(50).ConfigureAwait(false);
            }
            for (int attempt = 0; result == Queued && attempt < 100; ++attempt)
            {
                await wait(50).ConfigureAwait(false);
                if (!checkCurrent(target)) { result = 0; break; }
                result = sendCommand(target.Window, 7);
            }
            if (result == Applied) ++applied;
            else if (result == 0x48520004) ++restart;
            else if (result == Queued) ++pending;
            else ++failed;
        }
        return new Result(applied, pending, failed, restart);
    });

    internal static uint Send(nint window, int command = 6) =>
        NativeGameWindowControls.Owns(window) &&
        TrySendWindowCommand(window, NativeGameWindowControls.Protocol, command, 0, 1000, out nuint result) &&
        result <= uint.MaxValue ? (uint)result : 0;
}
