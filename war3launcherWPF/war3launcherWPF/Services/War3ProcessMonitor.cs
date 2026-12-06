using System.Buffers.Binary;
using System.Diagnostics;
using System.IO;
using static war3launcherWPF.Utils.Win32Native;

namespace war3launcherWPF.Services;

public sealed class War3ProcessSnapshot
{
    public bool IsRunning { get; init; }
    public int ProcessId { get; init; }
    public long WorkingSetBytes { get; init; }
    public long PrivateBytes { get; init; }
    public bool IsLargeAddressAware { get; init; }
    public TimeSpan Uptime { get; init; }
    public bool IsHighMemoryWarning { get; init; }

    public double WorkingSetMb => WorkingSetBytes / (1024.0 * 1024.0);
    public double PrivateMb => PrivateBytes / (1024.0 * 1024.0);
    public double PeakTrackedGb => Math.Max(WorkingSetBytes, PrivateBytes) / (1024.0 * 1024.0 * 1024.0);

    public string SummaryDisplay => !IsRunning
        ? "目前未偵測到執行中的 War3.exe"
        : $"執行中 (PID {ProcessId}) · 工作集 {WorkingSetMb:F0} MB ／ 提交 {PrivateMb:F0} MB · " +
          (IsLargeAddressAware ? "4GB LAA 已啟用" : "2GB 上限（未啟用 LAA）") +
          $" · 已運行 {(Uptime.TotalHours >= 1 ? $"{(int)Uptime.TotalHours}h {Uptime.Minutes:D2}m" : $"{Uptime.Minutes}m {Uptime.Seconds:D2}s")}" +
          (IsHighMemoryWarning ? " · ⚠ 接近 32 位元記憶體上限，建議本局結束後重開魔獸" : "");

    public string CompactBadgeText => !IsRunning ? "未運行"
        : IsHighMemoryWarning ? $"⚠ War3 {PrivateMb:F0} MB" : $"War3 {WorkingSetMb:F0} MB";
}

public static class War3ProcessMonitor
{
    private const ushort ImageFileLargeAddressAware = 0x0020;
    private const uint StillActive = 259;
    private const int MaxLaaCacheEntries = 64;

    private readonly record struct LaaCacheEntry(long FileLength, long LastWriteTimeUtcTicks, bool IsLargeAddressAware);
    private static readonly object LaaCacheGate = new();
    private static readonly Dictionary<string, LaaCacheEntry> LaaCache = new(StringComparer.OrdinalIgnoreCase);
    private static long _laaDiskReadCount;

    internal static long LaaDiskReadCount => Interlocked.Read(ref _laaDiskReadCount);
    internal static void ClearLaaCache() { lock (LaaCacheGate) LaaCache.Clear(); }

    private static bool TryInspectProcess(Process p, out bool hasExited, out string? imagePath)
    {
        hasExited = false;
        imagePath = null;
        nint hProc = 0;
        try
        {
            if ((hProc = OpenProcess(ProcessQueryLimitedInfo, false, unchecked((uint)p.Id))) != 0)
            {
                if (GetExitCodeProcess(hProc, out uint exitCode) && exitCode != StillActive) { hasExited = true; return true; }
                if (!string.IsNullOrEmpty(imagePath = TryGetProcessImagePath(hProc))) return true;
            }
        }
        catch { }
        finally { if (hProc != 0) CloseHandle(hProc); }

        try { if (p.HasExited) { hasExited = true; return true; } } catch { }
        try { return !string.IsNullOrWhiteSpace(imagePath = p.MainModule?.FileName); }
        catch { return false; }
    }

    public static bool CheckExeLargeAddressAware(string? exePath)
    {
        if (string.IsNullOrWhiteSpace(exePath)) return false;
        string fullPath;
        long fileLength, lastWriteTicks;
        try
        {
            var info = new FileInfo(fullPath = Path.GetFullPath(exePath));
            if (!info.Exists) { lock (LaaCacheGate) LaaCache.Remove(fullPath); return false; }
            (fileLength, lastWriteTicks) = (info.Length, info.LastWriteTimeUtc.Ticks);
        }
        catch { return false; }

        lock (LaaCacheGate)
            if (LaaCache.TryGetValue(fullPath, out var cached) && cached.FileLength == fileLength && cached.LastWriteTimeUtcTicks == lastWriteTicks)
                return cached.IsLargeAddressAware;

        if (!TryReadExeLargeAddressAwareFromDisk(fullPath, fileLength, out bool isLaa, out bool cacheable)) return false;
        if (cacheable)
            lock (LaaCacheGate)
            {
                if (LaaCache.Count >= MaxLaaCacheEntries && !LaaCache.ContainsKey(fullPath)) LaaCache.Clear();
                LaaCache[fullPath] = new(fileLength, lastWriteTicks, isLaa);
            }
        return isLaa;
    }

    private static bool TryReadExeLargeAddressAwareFromDisk(string fullPath, long expectedLength, out bool isLargeAddressAware, out bool cacheable)
    {
        isLargeAddressAware = cacheable = false;
        try
        {
            Interlocked.Increment(ref _laaDiskReadCount);
            using var fs = new FileStream(fullPath, FileMode.Open, FileAccess.Read, FileShare.ReadWrite);
            long actualLength = fs.Length;
            cacheable = actualLength == expectedLength;
            Span<byte> mz = stackalloc byte[64], pe = stackalloc byte[24];
            if (actualLength < 0x100 || fs.ReadAtLeast(mz, 64, false) < 64 || mz[0] != 'M' || mz[1] != 'Z') return true;
            int peOffset = BinaryPrimitives.ReadInt32LittleEndian(mz.Slice(0x3C, 4));
            if (peOffset < 0x40 || (long)peOffset + 24L > actualLength) return true;
            fs.Position = peOffset;
            if (fs.ReadAtLeast(pe, 24, false) < 24 || pe[0] != 'P' || pe[1] != 'E' || pe[2] != 0 || pe[3] != 0) return true;
            isLargeAddressAware = (BinaryPrimitives.ReadUInt16LittleEndian(pe.Slice(22, 2)) & ImageFileLargeAddressAware) != 0;
            return true;
        }
        catch { return false; }
    }

    private static Process? FindMatchingProcess(Process[] candidates, string? normalizedBase, out string? resolvedExePath)
    {
        Process? chosen = null;
        resolvedExePath = null;
        foreach (var p in candidates)
        {
            try
            {
                TryInspectProcess(p, out bool hasExited, out string? modPath);
                if (hasExited) continue;
                if (normalizedBase != null && !string.IsNullOrWhiteSpace(modPath))
                {
                    string dir = Path.GetDirectoryName(modPath) ?? string.Empty;
                    if (string.Equals(Path.GetFullPath(dir).TrimEnd('\\', '/'), normalizedBase, StringComparison.OrdinalIgnoreCase))
                    {
                        resolvedExePath = modPath;
                        return p;
                    }
                    continue;
                }
                if (chosen == null && normalizedBase == null) (chosen, resolvedExePath) = (p, modPath);
            }
            catch { if (normalizedBase == null) chosen ??= p; }
        }
        return chosen;
    }

    public static War3ProcessSnapshot QueryRunningWar3(string? basePath = null)
    {
        string? defaultExe = string.IsNullOrWhiteSpace(basePath) ? null
            : File.Exists(Path.Combine(basePath, "War3.exe")) ? Path.Combine(basePath, "War3.exe") : Path.Combine(basePath, "Warcraft III.exe");
        War3ProcessSnapshot NotRunning() => new() { IsRunning = false, IsLargeAddressAware = CheckExeLargeAddressAware(defaultExe) };

        var procs = new List<Process>();
        try
        {
            string? normalizedBase = string.IsNullOrWhiteSpace(basePath) ? null : Path.GetFullPath(basePath).TrimEnd('\\', '/');
            Process? chosen = null;
            string? resolvedExePath = null;
            foreach (string name in (string[])["War3", "Warcraft III"])
            {
                Process[] list;
                try { list = Process.GetProcessesByName(name); } catch { return NotRunning(); }
                procs.AddRange(list);
                if ((chosen = FindMatchingProcess(list, normalizedBase, out resolvedExePath)) != null) break;
            }
            if (chosen == null) return NotRunning();

            long ws = 0, priv = 0;
            TimeSpan uptime = TimeSpan.Zero;
            int pid = chosen.Id;
            try { ws = chosen.WorkingSet64; } catch { }
            try { priv = chosen.PrivateMemorySize64; } catch { }
            try { DateTime start = chosen.StartTime; if (DateTime.Now > start) uptime = DateTime.Now - start; } catch { }

            bool isLaa = CheckExeLargeAddressAware(!string.IsNullOrWhiteSpace(resolvedExePath) ? resolvedExePath : defaultExe);
            return new()
            {
                IsRunning = true, ProcessId = pid, WorkingSetBytes = ws, PrivateBytes = priv,
                IsLargeAddressAware = isLaa, Uptime = uptime,
                IsHighMemoryWarning = Math.Max(ws, priv) >= (isLaa ? 2_900L : 1_550L) * 1024 * 1024
            };
        }
        finally { foreach (var p in procs) try { p.Dispose(); } catch { } }
    }
}
