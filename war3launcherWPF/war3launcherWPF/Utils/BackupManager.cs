using System.Diagnostics;
using System.Globalization;
using System.IO;
using war3launcherWPF.Services;

namespace war3launcherWPF.Utils;

public static class BackupManager
{
    /// <summary>Optional sink; WPF apps have no console, so messages go to the app logger.</summary>
    public static Action<string>? Logger { get; set; }

    private static void Log(string message) { if (Logger != null) Logger(message); else Debug.WriteLine(message); }

    private static void TryDelete(string file)
    {
        try { MapArchiveEditor.RejectExportLinks(file, allowCloudAncestors: true); File.Delete(file); Log($"已刪除舊備份檔案: {file}"); }
        catch (Exception ex) { Log($"刪除舊備份檔案失敗: {file}, 錯誤: {ex.Message}"); }
    }

    /// <summary>移動現有的備份檔案到 Backups 資料夾。</summary>
    public static void MoveExistingBackups(string configFilePath)
    {
        try
        {
            if (Path.GetDirectoryName(configFilePath) is not { Length: > 0 } configDir) return;
            string backupDir = Path.Combine(configDir, "Backups");
            MapArchiveEditor.RejectExportLinks(backupDir, allowCloudAncestors: true);
            Directory.CreateDirectory(backupDir);

            // GetFiles is non-recursive, so files already inside Backups are never matched.
            foreach (string backupFile in Directory.GetFiles(configDir, "config.json.backup.*"))
            {
                try
                {
                    MapArchiveEditor.RejectExportLinks(backupFile, allowCloudAncestors: true);
                    string fileName = Path.GetFileName(backupFile), newPath = Path.Combine(backupDir, fileName);
                    if (File.Exists(newPath))
                        newPath = Path.Combine(backupDir, $"{Path.GetFileNameWithoutExtension(fileName)}_{DateTime.Now:yyyyMMdd_HHmmss}{Path.GetExtension(fileName)}");
                    MapArchiveEditor.RejectExportLinks(newPath, allowCloudAncestors: true);
                    File.Move(backupFile, newPath);
                    Log($"已移動備份檔案: {backupFile} -> {newPath}");
                }
                catch (Exception ex) { Log($"移動備份檔案失敗: {backupFile}, 錯誤: {ex.Message}"); }
            }
        }
        catch (Exception ex) { Log($"處理備份檔案時發生錯誤: {ex.Message}"); }
    }

    private static DateTime? BackupTime(string name)
    {
        string stamp = name[(name.StartsWith("config.backup.", StringComparison.OrdinalIgnoreCase) ? "config.backup." : "config.json.backup.").Length..];
        if (stamp.Length >= 23 && DateTime.TryParseExact(stamp[..23], "yyyyMMdd_HHmmss_fffffff", CultureInfo.InvariantCulture, DateTimeStyles.None, out var precise))
            return precise;
        return stamp.Length >= 15 && DateTime.TryParseExact(stamp[..15], "yyyyMMdd_HHmmss", CultureInfo.InvariantCulture, DateTimeStyles.None, out var seconds)
            ? seconds : null;
    }

    /// <summary>清理舊的備份檔案。</summary>
    public static void CleanupOldBackups(string backupDir, int keepCount = 10)
    {
        try
        {
            if (!Directory.Exists(backupDir)) return;
            MapArchiveEditor.RejectExportLinks(backupDir, allowCloudAncestors: true);
            // Both generations share a single limit; never use filesystem times.
            var backups = Directory.GetFiles(backupDir, "config.backup.*.json")
                .Concat(Directory.GetFiles(backupDir, "config.json.backup.*"))
                .Select(path => (Path: path, Time: BackupTime(Path.GetFileName(path))))
                .Where(item => item.Time.HasValue)
                .OrderByDescending(item => item.Time)
                .ThenByDescending(item => Path.GetFileName(item.Path), StringComparer.Ordinal);
            foreach (var item in backups.Skip(Math.Max(0, keepCount))) TryDelete(item.Path);
        }
        catch (Exception ex) { Log($"清理舊備份檔案時發生錯誤: {ex.Message}"); }
    }
}
