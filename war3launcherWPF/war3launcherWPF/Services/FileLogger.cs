using System.Diagnostics;
using System.IO;
using war3launcherWPF.Services.Interfaces;

namespace war3launcherWPF.Services;

public class FileLogger : ILogger
{
    private readonly string _logDirectory;
    private readonly object _lockObject = new();
    private int _errorCount;
    private const int RetentionDays = 14;

    public int ErrorCount => _errorCount;
    public bool DebugEnabled { get; set; } = Environment.GetEnvironmentVariable("WC3_LAUNCHER_DEBUG") == "1";

    public FileLogger() { _logDirectory = ResolveWritableLogDirectory(); DeleteExpiredLogs(_logDirectory); }

    internal static string ResolveWritableLogDirectory()
    {
        foreach (string candidate in (string[])[
            Path.Combine(GameDirectory.Current, "Logs"),
            Path.Combine(AppDomain.CurrentDomain.BaseDirectory, "Logs"),
            Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "WC3", "SodaFat", "Logs"),
            Path.Combine(Path.GetTempPath(), "WC3", "SodaFat", "Logs")
        ])
        {
            try
            {
                string fullCandidate = Path.GetFullPath(candidate);
                MapArchiveEditor.RejectExportLinks(fullCandidate);
                Directory.CreateDirectory(fullCandidate);
                MapArchiveEditor.RejectExportLinks(fullCandidate);
                string probe = Path.Combine(fullCandidate, ".write-probe-" + Guid.NewGuid().ToString("N"));
                MapArchiveEditor.RejectExportLinks(probe);
                using (new FileStream(probe, FileMode.CreateNew, FileAccess.Write, FileShare.None, 1, FileOptions.DeleteOnClose)) { }
                return fullCandidate;
            }
            catch { }
        }
        return string.Empty;
    }

    private static void DeleteExpiredLogs(string directory)
    {
        if (string.IsNullOrWhiteSpace(directory)) return;
        try
        {
            MapArchiveEditor.RejectExportLinks(directory);
            var cutoff = DateTime.Now.AddDays(-RetentionDays);
            foreach (string file in Directory.EnumerateFiles(directory, "app_*.log"))
            {
                try { MapArchiveEditor.RejectExportLinks(file); if (File.GetLastWriteTime(file) < cutoff) File.Delete(file); }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
            }
        }
        catch (Exception ex) { Debug.WriteLine(ex); }
    }

    public void LogInformation(string message) => WriteLog("INFO", message);
    public void LogWarning(string message) => WriteLog("WARN", message);
    public void LogDebug(string message) { if (DebugEnabled) WriteLog("DEBUG", message); }

    public void LogError(string message, Exception? exception = null)
    {
        Interlocked.Increment(ref _errorCount);
        WriteLog("ERROR", exception != null ? $"{message} - Exception: {exception.Message}\nStackTrace: {exception.StackTrace}" : message);
    }

    private void WriteLog(string level, string message)
    {
        string logEntry = $"[{DateTime.Now:yyyy-MM-dd HH:mm:ss}] [{level}] {message}";
        lock (_lockObject)
        {
            try
            {
                if (string.IsNullOrWhiteSpace(_logDirectory)) return;
                // 依當前日期決定檔名：跨午夜後自動換檔，不再寫進前一天的檔案。
                string logPath = Path.Combine(_logDirectory, $"app_{DateTime.Now:yyyyMMdd}.log");
                MapArchiveEditor.RejectExportLinks(logPath);
                File.AppendAllText(logPath, logEntry + Environment.NewLine);
            }
            catch { }
        }
    }
}
