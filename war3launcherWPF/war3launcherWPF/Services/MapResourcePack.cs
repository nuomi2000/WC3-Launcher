using System.IO;
using System.Text;

namespace war3launcherWPF.Services;

public static class MapResourcePack
{
    private static bool IsNonCloudLink(string path) =>
        (File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0 && !MapArchiveEditor.IsCloudSyncReparsePoint(path);

    public static (string LocalPath, string ArchiveName)[] FolderFiles(string folder)
    {
        string root = Path.GetFullPath(folder);
        if (!Directory.Exists(root)) throw new DirectoryNotFoundException("請選擇來源資料夾。");
        if (IsNonCloudLink(root)) throw new IOException("來源資料夾不可為目錄連結；請選擇實際資料夾。");

        var results = new List<(string LocalPath, string ArchiveName)>();
        var pending = new Stack<string>([root]);
        while (pending.TryPop(out string? dir))
        {
            foreach (string file in Directory.EnumerateFiles(dir))
                if (!IsNonCloudLink(file)) results.Add((file, MapArchiveEditor.NormalizeName(Path.GetRelativePath(root, file))));
            string[] subDirs = Directory.EnumerateDirectories(dir).ToArray();
            for (int i = subDirs.Length - 1; i >= 0; i--)
                if (!IsNonCloudLink(subDirs[i])) pending.Push(subDirs[i]);
        }
        return results.ToArray();
    }

    private static string RegistryPath(string packPath)
    {
        string pack = Path.GetFullPath(packPath), registry = Path.ChangeExtension(pack, ".reg");
        if (pack.Equals(registry, StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException("MPQ 與配套 .reg 不可使用相同路徑，請使用 .mpq 副檔名。");
        return registry;
    }

    public static void ValidateOutputPaths(string packPath, bool registry)
    {
        string pack = Path.GetFullPath(packPath);
        MapArchiveEditor.RejectExportLinks(pack, allowCloudAncestors: true);
        if (Path.Exists(pack)) throw new IOException("MPQ 輸出路徑已存在，請選擇尚未使用的檔名。");
        if (!registry) return;
        string regPath = RegistryPath(pack);
        MapArchiveEditor.RejectExportLinks(regPath, allowCloudAncestors: true);
        if (Path.Exists(regPath)) throw new IOException("同名配套 .reg 已存在，原檔會保留。請選擇其他 MPQ 檔名。");
    }

    /// <summary>Checks both outputs before creating a pack; companion files never overwrite existing content.</summary>
    public static void CreateArchive(string packPath, uint version = 0, uint maxFiles = 4096, uint sector = 4096,
        IEnumerable<(string LocalPath, string ArchiveName)>? files = null, CancellationToken cancellation = default, bool registry = false)
    {
        ValidateOutputPaths(packPath, registry);
        cancellation.ThrowIfCancellationRequested();
        MapArchiveEditor.CreateArchive(packPath, version, maxFiles, sector, files, cancellation);
        if (!registry) return;
        try { WriteLocalFilesRegistry(packPath); }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            throw new IOException($"MPQ 已建立：{Path.GetFullPath(packPath)}\n配套 .reg 未能產生；既有檔案未覆寫。\n{ex.Message}", ex);
        }
    }

    public static void WriteLocalFilesRegistry(string packPath)
    {
        string regPath = RegistryPath(packPath);
        MapArchiveEditor.RejectExportLinks(regPath, allowCloudAncestors: true);
        const string reg = "Windows Registry Editor Version 5.00\r\n\r\n[HKEY_CURRENT_USER\\Software\\Blizzard Entertainment\\Warcraft III]\r\n\"Allow Local Files\"=dword:00000001\r\n";
        using var stream = new FileStream(regPath, FileMode.CreateNew, FileAccess.Write, FileShare.None);
        using var writer = new StreamWriter(stream, new UnicodeEncoding(false, true));
        writer.Write(reg);
    }
}
