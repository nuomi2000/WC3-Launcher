using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Text;

namespace war3launcherWPF.Services;

// A short-lived heartbeat activates the collector compiled into SodaFat.mix.
// If the launcher closes or crashes, collection stops within 15 seconds.
public sealed class MapFileCapture : IDisposable
{
    private readonly string _root, _marker;
    private Timer? _timer;
    private FileStream? _lease;
    private DateTime _started;
    private DateTime? _stoppedAt;
    private HashSet<string> _previousLogs = new(StringComparer.OrdinalIgnoreCase);

    public MapFileCapture(string gameRoot) { _root = Path.GetFullPath(gameRoot); _marker = Path.Combine(_root, ".sodafat-map-capture"); }

    public void Start()
    {
        if (_timer != null) return;
        MapArchiveEditor.RejectExportLinks(_root);
        string logs = Path.Combine(_root, "Logs"), lockPath = _marker + ".lock";
        MapArchiveEditor.RejectExportLinks(logs);
        Directory.CreateDirectory(logs);
        MapArchiveEditor.RejectExportLinks(logs);
        MapArchiveEditor.RejectExportLinks(lockPath);
        MapArchiveEditor.RejectExportLinks(_marker);
        _previousLogs = Directory.EnumerateFiles(logs, "MapFileCapture-*.txt").ToHashSet(StringComparer.OrdinalIgnoreCase);
        _started = DateTime.UtcNow;
        _stoppedAt = null;
        _lease = new FileStream(lockPath, FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None);
        try
        {
            Heartbeat();
            _timer = new Timer(_ => { try { Heartbeat(); } catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { } }, null, 3000, 3000);
        }
        catch { _lease.Dispose(); _lease = null; throw; }
    }

    private void Heartbeat()
    {
        MapArchiveEditor.RejectExportLinks(_marker);
        File.WriteAllText(_marker, "SodaFat map filename capture\n", AtomicJsonStore.Utf8NoBom);
    }

    private void StopTimer() { _timer?.DisposeAsync().AsTask().GetAwaiter().GetResult(); _timer = null; }

    private static bool IsAliveWarcraftProcess(int pid)
    {
        try
        {
            using var p = Process.GetProcessById(pid);
            return !p.HasExited && (p.ProcessName.Equals("war3", StringComparison.OrdinalIgnoreCase) ||
                p.ProcessName.Equals("Warcraft III", StringComparison.OrdinalIgnoreCase) ||
                p.ProcessName.Equals("Frozen Throne", StringComparison.OrdinalIgnoreCase));
        }
        catch (Exception ex) when (ex is ArgumentException or InvalidOperationException or Win32Exception) { return false; }
    }

    public string Stop()
    {
        StopTimer();
        DateTime stopped = _stoppedAt ??= DateTime.UtcNow;
        MapArchiveEditor.RejectExportLinks(_marker);
        if (File.Exists(_marker)) File.Delete(_marker);

        var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        string logs = Path.Combine(_root, "Logs");
        MapArchiveEditor.RejectExportLinks(logs);
        if (Directory.Exists(logs))
            foreach (string path in Directory.EnumerateFiles(logs, "MapFileCapture-*.txt", SafeArchiveIo.SafeEnumFlat))
            {
                MapArchiveEditor.RejectExportLinks(path, allowCloudAncestors: true);
                if (_previousLogs.Contains(path) && File.GetLastWriteTimeUtc(path) < _started || new FileInfo(path).Length > 32 * 1024 * 1024)
                    continue;
                if (int.TryParse(Path.GetFileNameWithoutExtension(path).Split('-').Last(), out int pid) && IsAliveWarcraftProcess(pid))
                {
                    string ack = Path.ChangeExtension(path, ".stopped");
                    var timeout = Stopwatch.StartNew();
                    while ((!File.Exists(ack) || File.GetLastWriteTimeUtc(ack) < stopped) && timeout.ElapsedMilliseconds < 2000) Thread.Sleep(25);
                    if (!File.Exists(ack) || File.GetLastWriteTimeUtc(ack) < stopped)
                        throw new IOException("遊戲擷取器尚未完成最後一批檔名寫入，請稍後再次按「停止並匯入」。");
                }
                using var stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite);
                using var reader = new StreamReader(stream, Encoding.UTF8);
                while (reader.ReadLine() is { } name) try { names.Add(MapArchiveEditor.NormalizeName(name)); } catch (InvalidDataException) { }
            }

        Directory.CreateDirectory(logs);
        string result = Path.Combine(logs, $"MapCapture-{DateTime.Now:yyyyMMdd-HHmmss}-{Guid.NewGuid().ToString("N")[..6]}.list.txt");
        MapArchiveEditor.RejectExportLinks(result);
        File.WriteAllLines(result, names.OrderBy(n => n, StringComparer.OrdinalIgnoreCase), AtomicJsonStore.Utf8NoBom);
        _lease?.Dispose();
        _lease = null;
        return result;
    }

    public void Dispose()
    {
        try
        {
            StopTimer();
            if (_lease != null) { MapArchiveEditor.RejectExportLinks(_marker); if (File.Exists(_marker)) File.Delete(_marker); }
        }
        catch (IOException) { }
        finally { _lease?.Dispose(); _lease = null; }
    }
}
