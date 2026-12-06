using System.Diagnostics;
using System.IO;
using System.Security.Cryptography;
using System.Text.Json;
using war3launcherWPF.Constants;
using static war3launcherWPF.Services.SafeArchiveIo;

namespace war3launcherWPF.Services;

// Stages a complete font set before replacing any alias. Backups deduplicate identical existing aliases.
internal static class FontInstallationService
{
    private static readonly SemaphoreSlim Gate = new(1, 1);
    private sealed record Target(string Path, string? OriginalHash, string? BackupPath, string StagedPath);

    public static async Task InstallAsync(string source, string destination, Action activate)
    {
        await Gate.WaitAsync().ConfigureAwait(false);
        try { await Task.Run(() => Install(source, destination, activate)).ConfigureAwait(false); }
        finally { Gate.Release(); }
    }

    private static void Install(string source, string destination, Action activate)
    {
        source = Path.GetFullPath(source);
        destination = Path.TrimEndingDirectorySeparator(Path.GetFullPath(destination));
        if (!File.Exists(source)) throw new FileNotFoundException("找不到來源字體檔案。", source);
        if ((File.GetAttributes(source) & FileAttributes.ReparsePoint) != 0 && !MapArchiveEditor.IsCloudSyncReparsePoint(source))
            throw new IOException("來源字體檔案不可為符號連結：" + source);

        EnsureSafeDirectory(destination);
        foreach (string name in AppConstants.GameFontFileNames)
        {
            string path = Path.Combine(destination, name);
            MapArchiveEditor.RejectExportLinks(path, allowCloudAncestors: true);
            if (Directory.Exists(path)) throw new IOException("字體目標是資料夾：" + path);
            if (File.Exists(path)) using (new FileStream(path, FileMode.Open, FileAccess.ReadWrite, FileShare.Read)) { }
        }

        string id = Guid.NewGuid().ToString("N");
        string staging = Path.Combine(destination, ".font-install-" + id);
        string backup = Path.Combine(Path.GetDirectoryName(destination) ?? destination, "Backups", "Fonts-" + id);
        MapArchiveEditor.RejectExportLinks(backup, allowCloudAncestors: true);
        var targets = new List<Target>();
        var committed = new List<Target>();
        try
        {
            Directory.CreateDirectory(staging);
            Directory.CreateDirectory(backup);
            string stagedSource = Path.Combine(staging, "source.font");
            File.Copy(source, stagedSource);
            ClearReadOnly(stagedSource);
            string installedHash = Hash(stagedSource)!;

            foreach (string name in AppConstants.GameFontFileNames)
            {
                string path = Path.Combine(destination, name), stage = Path.Combine(staging, name);
                MapArchiveEditor.RejectExportLinks(path, allowCloudAncestors: true);
                string? originalHash = null, saved = null;
                if (File.Exists(path))
                {
                    using var original = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read);
                    originalHash = Convert.ToHexString(SHA256.HashData(original));
                    saved = Path.Combine(backup, originalHash + ".font");
                    if (!File.Exists(saved)) { original.Position = 0; using var output = File.Create(saved); original.CopyTo(output); }
                }
                File.Copy(stagedSource, stage);
                targets.Add(new(path, originalHash, saved, stage));
            }
            File.WriteAllText(Path.Combine(backup, "manifest.json"), JsonSerializer.Serialize(
                targets.ToDictionary(t => Path.GetFileName(t.Path), t => t.BackupPath == null ? null : Path.GetFileName(t.BackupPath)),
                ConfigurationJson.Options));
            try
            {
                foreach (var target in targets)
                {
                    MapArchiveEditor.RejectExportLinks(target.Path, allowCloudAncestors: true);
                    if (Hash(target.Path) != target.OriginalHash) throw new IOException("字體已被其他操作修改，已取消套用：" + target.Path);
                    File.Move(target.StagedPath, target.Path, true);
                    committed.Add(target);
                }
                activate();
            }
            catch (Exception failure)
            {
                var rollbackErrors = new List<Exception>();
                foreach (var target in committed.AsEnumerable().Reverse())
                {
                    try
                    {
                        MapArchiveEditor.RejectExportLinks(target.Path, allowCloudAncestors: true);
                        if (Hash(target.Path) != installedHash) throw new IOException("字體已被其他操作修改，沒有覆蓋：" + target.Path);
                        if (target.BackupPath == null) File.Delete(target.Path);
                        else { File.Copy(target.BackupPath, target.StagedPath, true); File.Move(target.StagedPath, target.Path, true); }
                    }
                    catch (Exception error) { rollbackErrors.Add(error); }
                }
                if (rollbackErrors.Count > 0)
                    throw new IOException("字體套用失敗，部分字體無法自動回復。原始內容及六個名稱的對應清單位於：\n" + backup,
                        new AggregateException(rollbackErrors.Prepend(failure)));
                throw;
            }
        }
        finally
        {
            try
            {
                if (Directory.Exists(staging))
                {
                    foreach (string name in AppConstants.GameFontFileNames.Append("source.font"))
                        SafeDelete(Path.Combine(staging, name));
                    Directory.Delete(staging);
                }
            }
            catch (Exception error) when (error is IOException or UnauthorizedAccessException) { Debug.WriteLine(error); }
        }
    }

    internal static void RetireBuiltInAliases(string basePath)
    {
        if (string.IsNullOrWhiteSpace(basePath)) return;
        string fullBase = Path.GetFullPath(basePath), backupsRoot = Path.Combine(fullBase, "Backups");
        try { MapArchiveEditor.RejectExportLinks(backupsRoot, allowCloudAncestors: true); }
        catch { return; }

        string[] aliasNames = AppConstants.GameFontFileNames
            .Concat(["nimrodmt.ttf", "arialn.ttf", "arheiuhk_bd.ttf", "edosz.ttf", ".wc3font"])
            .Distinct(StringComparer.OrdinalIgnoreCase).ToArray();
        string? backupDir = null;

        void RetireFrom(string srcDir, string? dstSubFolder)
        {
            foreach (string name in aliasNames)
            {
                string srcPath = Path.Combine(srcDir, name);
                if (!File.Exists(srcPath)) continue;
                try
                {
                    if ((File.GetAttributes(srcPath) & FileAttributes.ReparsePoint) != 0) continue;
                    backupDir ??= Path.Combine(backupsRoot, "Fonts-BuiltInRestore-" + Guid.NewGuid().ToString("N")[..8]);
                    string dstDir = dstSubFolder == null ? backupDir : Path.Combine(backupDir, dstSubFolder);
                    string dstPath = Path.Combine(dstDir, name);
                    MapArchiveEditor.RejectExportLinks(dstPath, allowCloudAncestors: true);
                    Directory.CreateDirectory(dstDir);
                    MapArchiveEditor.RejectExportLinks(dstPath, allowCloudAncestors: true);
                    ClearReadOnly(srcPath);
                    File.Move(srcPath, dstPath, overwrite: true);
                }
                catch { }
            }
        }

        string fontsDir = Path.Combine(fullBase, "Fonts");
        if (Directory.Exists(fontsDir))
        {
            try
            {
                MapArchiveEditor.RejectExportLinks(fontsDir, allowCloudAncestors: true);
                RetireFrom(fontsDir, "Fonts");
                if (Directory.Exists(fontsDir) && !Directory.EnumerateFileSystemEntries(fontsDir).Any()) Directory.Delete(fontsDir, false);
            }
            catch { }
        }
        RetireFrom(fullBase, null);
    }

    private static string? Hash(string path)
    {
        if (!File.Exists(path)) return null;
        using var stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read);
        return Convert.ToHexString(SHA256.HashData(stream));
    }
}
