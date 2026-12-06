using System.ComponentModel;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text;
using Microsoft.Win32.SafeHandles;
using static war3apienvWPF.ManifestFileMigrator;
using static war3apienvWPF.LegacyMemoryOptimizationMigration;

namespace war3apienvWPF;

internal static class GameProcessGuard
{
    private static readonly HashSet<string> NameSet = CiSet(
        ["War3", "Warcraft III", "Frozen Throne", "WorldEdit", "World Editor", "YDWE", "YDWEConfig", "魔獸啟動器", "魔兽启动器", "war3launcherWPF"]);
    internal sealed record RunningProcess(int Id, string ImagePath);
    private const uint QueryLimitedInformation = 0x1000, Synchronize = 0x100000, WaitObject = 0, WaitTimeout = 258;

    internal static RunningProcess? FindRunning(string gameDirectory) => FindRunning(gameDirectory, null);

    internal static RunningProcess? FindRunning(string gameDirectory, string? programDataOverride)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(gameDirectory);
        string[] roots = ResolveMonitoredRoots(gameDirectory, programDataOverride);
        var candidates = Process.GetProcesses();
        try
        {
            foreach (var c in candidates)
            {
                if (c.Id == Environment.ProcessId) continue;
                string procName;
                try { procName = c.ProcessName; } catch { continue; }
                if (NameSet.Contains(procName) && InspectCandidateWithRoots(c.Id, roots) is { } running) return running;
            }
        }
        finally { foreach (var c in candidates) c.Dispose(); }
        return null;
    }

    internal static RunningProcess? InspectCandidate(int id, string gameDirectory) => InspectCandidate(id, gameDirectory, null);

    internal static RunningProcess? InspectCandidate(int id, string gameDirectory, string? programDataOverride) =>
        InspectCandidateWithRoots(id, ResolveMonitoredRoots(gameDirectory, programDataOverride));

    private static string[] ResolveMonitoredRoots(string gameDirectory, string? programDataOverride)
    {
        string fullGame = PathGuard.Full(gameDirectory);
        string embedded = PathGuard.Full(GetEmbeddedRuntimeDirectory(fullGame));
        string? elevated = GetProtectedElevatedRuntimeDirectory(fullGame, programDataOverride);
        return string.IsNullOrWhiteSpace(elevated)
            ? [LongPath(fullGame), LongPath(embedded)]
            : [LongPath(fullGame), LongPath(embedded), LongPath(PathGuard.Full(elevated))];
    }

    private static bool CheckAliveOrThrow(SafeProcessHandle handle, int id) =>
        WaitForSingleObject(handle, 0) switch
        {
            WaitObject => false,
            WaitTimeout => true,
            _ => throw QueryFailure(id, Marshal.GetLastWin32Error())
        };

    private static RunningProcess? InspectCandidateWithRoots(int id, string[] roots)
    {
        using var handle = OpenProcess(QueryLimitedInformation | Synchronize, false, id);
        if (handle.IsInvalid)
            return Marshal.GetLastWin32Error() switch { 87 or 1168 => null, int err => throw QueryFailure(id, err) };
        if (!CheckAliveOrThrow(handle, id)) return null;

        var image = new StringBuilder(32768);
        uint length = (uint)image.Capacity;
        if (!QueryFullProcessImageName(handle, 0, image, ref length))
        {
            int error = Marshal.GetLastWin32Error();
            return WaitForSingleObject(handle, 0) == WaitObject ? null : throw QueryFailure(id, error);
        }
        string path = LongPath(PathGuard.Full(image.ToString()));
        return NameSet.Contains(Path.GetFileNameWithoutExtension(path)) && roots.Any(r => PathGuard.IsWithin(path, r)) && CheckAliveOrThrow(handle, id)
            ? new RunningProcess(id, path) : null;
    }

    internal static void EnsureStopped(string gameDirectory)
    {
        if (FindRunning(gameDirectory) is { } r)
            throw new InvalidOperationException(
                $"選定的遊戲目錄仍有程序正在執行：{Path.GetFileName(r.ImagePath)}（PID {r.Id}）。\n執行檔：{r.ImagePath}\n請關閉這個程序後再繼續。");
    }

    private static IOException QueryFailure(int id, int error) =>
        new($"無法核對候選程序（PID {id}）的狀態與遊戲目錄。\nWindows 錯誤 {error}：{new Win32Exception(error).Message}");

    private static string LongPath(string path)
    {
        if (path.StartsWith(@"\\?\UNC\", StringComparison.OrdinalIgnoreCase)) path = @"\\" + path[8..];
        else if (path.StartsWith(@"\\?\", StringComparison.OrdinalIgnoreCase)) path = path[4..];
        var buffer = new StringBuilder(32768);
        uint length = GetLongPathName(path, buffer, (uint)buffer.Capacity);
        return PathGuard.Full(length > 0 && length < buffer.Capacity ? buffer.ToString() : path);
    }

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern SafeProcessHandle OpenProcess(uint desiredAccess, [MarshalAs(UnmanagedType.Bool)] bool inheritHandle, int processId);
    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern uint WaitForSingleObject(SafeProcessHandle handle, uint milliseconds);
    [DllImport("kernel32.dll", EntryPoint = "QueryFullProcessImageNameW", CharSet = CharSet.Unicode, SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool QueryFullProcessImageName(SafeProcessHandle process, uint flags, StringBuilder imagePath, ref uint size);
    [DllImport("kernel32.dll", EntryPoint = "GetLongPathNameW", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern uint GetLongPathName(string shortPath, StringBuilder longPath, uint size);
}
