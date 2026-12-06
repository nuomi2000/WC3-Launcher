using System.Diagnostics;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using static war3apienvWPF.ManifestFileMigrator;

namespace war3apienvWPF;

public sealed record CleanupFile(string Path, long Bytes, string SHA256);
public sealed record CleanupPlan(string Package, string Game, CleanupFile[] Files);

public static class PackageCleanup
{
    private static readonly string[] PayloadDirectories = ["root", "war3launch", "Fonts", "Mods", "Extensions", "resource", "licenses"];
    private static readonly string[] PayloadFiles =
    [
        "API環境安裝.exe", "WORKSPACE-README.md", "安裝說明.txt", "manifest.json",
        "HOT-SETTINGS.md", "MAP-EDITOR.md", "NATIVE-SOURCE.md", "PLATFORM-PLAYER-NAME.md", "SodaFat-source.zip"
    ];

    private static void NoLinks(string path, bool allowCloud = false) =>
        RejectLinksInAncestors(path, _ => new IOException("安裝清理不支援連結或重新導向的目錄。"), allowCloud);

    public static void ValidateRoots(string package, string game)
    {
        (package, game) = (PathGuard.Full(package), PathGuard.Full(game));
        if (package == Path.GetPathRoot(package) || PathGuard.Overlaps(package, game))
            throw new InvalidOperationException("安裝包與遊戲目錄不可相同、互相包含或位於磁碟根目錄。");
        NoLinks(package, true);
        NoLinks(game);
    }

    public static string ResolveFile(string root, string relative)
    {
        if (string.IsNullOrWhiteSpace(relative) || Path.IsPathRooted(relative) || relative.Contains(':'))
            throw new InvalidDataException("安裝清單包含無效路徑。");
        string[] parts = relative.Replace('/', '\\').Split('\\');
        if (parts.Any(p => p is "" or "." or ".." || p.EndsWith(' ') || p.EndsWith('.')))
            throw new InvalidDataException("安裝清單包含無效路徑。");
        if (!(parts.Length == 1 ? PayloadFiles : PayloadDirectories).Contains(parts[0], StringComparer.OrdinalIgnoreCase))
            throw new InvalidDataException("安裝清單包含安裝資源以外的檔案。");

        string fullRoot = PathGuard.Full(root), path = PathGuard.Full(Path.Combine(root, relative));
        if (!PathGuard.IsWithin(path, fullRoot) || Eq(path, fullRoot)) throw new InvalidDataException("清理路徑超出安裝包。");
        NoLinks(path, true);
        return path;
    }

    public static CleanupPlan Prepare(string package, string game)
    {
        (package, game) = (PathGuard.Full(package), PathGuard.Full(game));
        ValidateRoots(package, game);
        if (!File.Exists(Path.Combine(game, "War3.exe")) || !File.Exists(Path.Combine(game, "魔獸啟動器.exe")))
            throw new IOException("找不到完成安裝的遊戲與啟動器，保留安裝檔。");

        string manifestRel = File.Exists(Path.Combine(package, "resource", "manifest.json")) ? "resource/manifest.json" : "manifest.json";
        byte[] manifest = File.ReadAllBytes(ResolveFile(package, manifestRel));
        var entries = JsonSerializer.Deserialize<CleanupFile[]>(Encoding.UTF8.GetString(manifest).TrimStart('\uFEFF'))
            ?? throw new InvalidDataException("安裝清單為空。");
        if (entries.Length is 0 or > 50000) throw new InvalidDataException("安裝清單數量無效。");

        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var files = new List<CleanupFile>(entries.Length + 1);
        foreach (var e in entries)
        {
            if (!seen.Add(ResolveFile(package, e.Path)) || e.Bytes < 0 || e.SHA256 is not { Length: 64 } || !e.SHA256.All(Uri.IsHexDigit))
                throw new InvalidDataException("安裝清單格式無效。");
            files.Add(e);
        }
        if (!seen.Contains(PathGuard.Full(Path.Combine(package, "API環境安裝.exe"))) ||
            !seen.Contains(PathGuard.Full(Path.Combine(package, "root", "魔獸啟動器.exe"))))
            throw new InvalidDataException("清單缺少安裝器或啟動器。");

        files.Add(new(manifestRel, manifest.Length, Convert.ToHexString(SHA256.HashData(manifest))));
        return new(package, game, files.ToArray());
    }

    public static ProcessStartInfo CreateStartInfo(CleanupPlan plan, int parentId, long parentStartTicks, string reportDirectory)
    {
        ValidateRoots(plan.Package, plan.Game);
        foreach (var file in plan.Files) ResolveFile(plan.Package, file.Path);
        Directory.CreateDirectory(reportDirectory);
        string planPath = Path.Combine(reportDirectory, "plan.json");
        byte[] bytes = JsonSerializer.SerializeToUtf8Bytes(plan);
        File.WriteAllBytes(planPath, bytes);

        using var reader = new StreamReader(typeof(PackageCleanup).Assembly.GetManifestResourceStream("war3apienvWPF.InstallerCleanup.ps1")!);
        string prefix =
            $"$planPath = [Text.Encoding]::UTF8.GetString([Convert]::FromBase64String('{Convert.ToBase64String(Encoding.UTF8.GetBytes(planPath))}'))\n" +
            $"$planHash = '{Convert.ToHexString(SHA256.HashData(bytes))}'\n$parentId = {parentId}\n$parentTicks = {parentStartTicks}\n";

        string psDir = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.System), "WindowsPowerShell", "v1.0");
        var start = new ProcessStartInfo(Path.Combine(psDir, "powershell.exe"))
        {
            UseShellExecute = false, CreateNoWindow = true, WindowStyle = ProcessWindowStyle.Hidden, WorkingDirectory = reportDirectory,
            ArgumentList = { "-NoProfile", "-NonInteractive", "-EncodedCommand", Convert.ToBase64String(Encoding.Unicode.GetBytes(prefix + reader.ReadToEnd())) }
        };
        start.Environment["PSModulePath"] = Path.Combine(psDir, "Modules");
        return start;
    }

    public static string Schedule(CleanupPlan plan)
    {
        using var current = Process.GetCurrentProcess();
        string report = Path.Combine(Path.GetTempPath(), $"WC3-install-cleanup-{Guid.NewGuid():N}");
        using var helper = Process.Start(CreateStartInfo(plan, current.Id, current.StartTime.ToUniversalTime().Ticks, report))
            ?? throw new IOException("無法啟動安裝清理程序。");
        return report;
    }
}
