using System.Security.Cryptography;
using System.Text.Json;
using static war3apienvWPF.ManifestFileMigrator;

namespace war3apienvWPF;

public static class JapiRuntimeInstallation
{
    public sealed record RuntimeFile(string Path, long Bytes, string SHA256);
    public sealed record RuntimeManifest(int SchemaVersion, string RuntimeVersion, RuntimeFile[] Files);

    public static string? Prepare(string source, string destination, CancellationToken cancellationToken = default)
    {
        source = PathGuard.Full(source);
        destination = PathGuard.Full(destination);
        if (PathGuard.Overlaps(source, destination)) throw new IOException("啟動環境來源與目標不可重疊。");
        string manifestPath = Path.Combine(source, "JapiRuntime.json");
        if (!File.Exists(manifestPath)) return null;

        RejectLinkedAncestors(manifestPath, true);
        var manifest = JsonSerializer.Deserialize<RuntimeManifest>(File.ReadAllText(manifestPath))
            ?? throw new IOException("JAPI 啟動環境清單無效。");
        if (manifest.SchemaVersion != 1 || string.IsNullOrWhiteSpace(manifest.RuntimeVersion) || manifest.Files is not { Length: > 0 })
            throw new IOException("JAPI 啟動環境清單格式不支援。");

        var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var existing = new List<(string Source, string Relative, string Hash)>();
        foreach (var file in manifest.Files)
        {
            cancellationToken.ThrowIfCancellationRequested();
            string relative = ValidateRelative(file.Path);
            if (!names.Add(relative)) throw new IOException("JAPI 啟動環境清單含重複路徑。");
            string payload = Path.Combine(source, relative);
            RejectLinkedAncestors(payload, true);
            if (file.Bytes < 0 || !File.Exists(payload) || new FileInfo(payload).Length != file.Bytes || !Eq(ComputeSha256(payload), file.SHA256))
                throw new IOException($"JAPI 啟動環境檔案校驗失敗：{relative}。請重新解壓完整安裝包。");

            string target = Path.Combine(destination, relative);
            RejectLinkedAncestors(target);
            if (File.Exists(target))
            {
                using var stream = new FileStream(target, FileMode.Open, FileAccess.Read, FileShare.None);
                existing.Add((target, relative, Convert.ToHexString(SHA256.HashData(stream))));
            }
        }
        if (existing.Count == 0 || !manifest.Files.Any(f => existing.Any(o => Eq(o.Relative.Replace('\\', '/'), f.Path) && !Eq(o.Hash, f.SHA256))))
            return null;

        string game = Directory.GetParent(destination)?.FullName ?? throw new IOException("遊戲啟動環境路徑無效。");
        string backup = AllocateUniqueBackupDirectory(game, "JAPI-Runtime");
        RejectLinkedAncestors(backup);
        Directory.CreateDirectory(backup);

        foreach (var file in existing)
        {
            cancellationToken.ThrowIfCancellationRequested();
            string target = Path.Combine(backup, "war3launch", file.Relative);
            CopyFileSafely(file.Source, target, false);
            if (ComputeSha256(target) != file.Hash) throw new IOException($"JAPI 原始檔案備份校驗失敗：{file.Relative}");
        }
        foreach (string rel in new[] { "bin/EverConfig.cfg", "plugin/warcraft3/config.cfg", "JapiRuntime.json" })
        {
            string original = Path.Combine(destination, rel);
            RejectLinkedAncestors(original);
            if (File.Exists(original)) CopyFileSafely(original, Path.Combine(backup, "war3launch", rel), false);
        }
        WriteIndentedJson(Path.Combine(backup, "backup.json"), new
        {
            TargetRuntime = manifest.RuntimeVersion,
            Files = existing.Select(f => new { Path = "war3launch/" + f.Relative.Replace('\\', '/'), SHA256 = f.Hash })
        });
        return backup;
    }

    private static string ValidateRelative(string path)
    {
        if (string.IsNullOrEmpty(path) || path.Contains('\\') || Path.IsPathRooted(path) || path.Contains(':') ||
            path.Split('/').Any(part => part is "" or "." or "..") ||
            !(path.StartsWith("bin/", StringComparison.Ordinal) || path.StartsWith("plugin/", StringComparison.Ordinal)) ||
            path.EndsWith(".cfg", StringComparison.OrdinalIgnoreCase))
            throw new IOException("JAPI 清單只允許啟動元件的相對路徑，不能覆蓋設定檔。");
        return NormRel(path);
    }

    private static void RejectLinkedAncestors(string path, bool allowCloudAncestors = false) =>
        RejectLinksInAncestors(path, cur => new IOException($"JAPI 安裝與備份不可跟隨連結：{cur}"), allowCloudAncestors);
}
