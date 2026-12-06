using System.IO;
using war3launcherWPF.Constants;

namespace war3launcherWPF.Services;

/// <summary>使用者自行加入的字體，存放於 &lt;遊戲&gt;\Fonts\Custom\&lt;名稱&gt;.ttf|.otf。</summary>
public static class CustomFontStore
{
    public const long MaxFontBytes = 64L * 1024 * 1024;
    private static readonly string[] Extensions = [".ttf", ".otf"];
    public static readonly string[] BuiltInFonts = [AppConstants.UnicodeFont, AppConstants.WenQuanYiFont];

    private static readonly HashSet<string> ReservedWindowsDeviceNames = new(StringComparer.OrdinalIgnoreCase)
    {
        "CON", "PRN", "AUX", "NUL",
        "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
        "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"
    };

    public static string Folder(string basePath) => Path.Combine(basePath, AppConstants.CustomFontsFolder);
    public static bool IsBuiltIn(string? name) => name != null && BuiltInFonts.Contains(name);

    /// <summary>設定檔中的字體名稱只允許安全的檔名（不含路徑與 Windows 保留裝置名稱）。</summary>
    public static bool IsValidName(string? name)
    {
        if (string.IsNullOrWhiteSpace(name) || name.Length > 64 || name.Trim() != name ||
            name is "." or ".." || name.EndsWith('.') || name.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0)
            return false;
        int firstDot = name.IndexOf('.');
        return !ReservedWindowsDeviceNames.Contains((firstDot >= 0 ? name[..firstDot] : name).TrimEnd());
    }

    public static IReadOnlyList<string> List(string basePath)
    {
        string folder = Folder(basePath);
        if (!Directory.Exists(folder)) return [];
        return Directory.EnumerateFiles(folder)
            .Where(f => Extensions.Contains(Path.GetExtension(f).ToLowerInvariant()))
            .Select(Path.GetFileNameWithoutExtension)
            .Where(n => IsValidName(n) && !IsBuiltIn(n)).Select(n => n!)
            .Distinct(StringComparer.OrdinalIgnoreCase).OrderBy(n => n, StringComparer.CurrentCulture).ToList();
    }

    public static string? Find(string basePath, string name) =>
        !IsValidName(name) || IsBuiltIn(name) ? null
            : Extensions.Select(e => Path.Combine(Folder(basePath), name + e)).FirstOrDefault(File.Exists);

    /// <summary>TrueType / OpenType 檔頭檢查，避免把任意檔案當字體套用到遊戲。</summary>
    public static bool LooksLikeFont(string path)
    {
        var info = new FileInfo(path);
        if (!info.Exists || info.Length is < 12 or > MaxFontBytes) return false;
        Span<byte> head = stackalloc byte[4];
        using var stream = File.OpenRead(path);
        return stream.Read(head) == 4 &&
            ((uint)(head[0] << 24 | head[1] << 16 | head[2] << 8 | head[3]) is 0x00010000 or 0x4F54544F or 0x74727565);
    }

    /// <summary>複製字體到自訂資料夾並回傳顯示名稱；名稱衝突時自動加上序號。</summary>
    public static string Add(string basePath, string sourcePath)
    {
        string srcExt = Path.GetExtension(sourcePath).ToLowerInvariant();
        if (!Extensions.Contains(srcExt) || !LooksLikeFont(sourcePath))
            throw new InvalidDataException("不是有效的 TrueType／OpenType 字體（.ttf／.otf），或檔案超過 64 MB。");
        if ((File.GetAttributes(sourcePath) & FileAttributes.ReparsePoint) != 0 && !MapArchiveEditor.IsCloudSyncReparsePoint(sourcePath))
            throw new IOException("來源字體檔案不可為符號連結：" + sourcePath);

        string folder = Folder(basePath);
        MapArchiveEditor.RejectExportLinks(folder);
        string baseName = new string(Path.GetFileNameWithoutExtension(sourcePath)
            .Select(c => Path.GetInvalidFileNameChars().Contains(c) ? '_' : c).ToArray()).Trim();
        if (baseName.Length > 56) baseName = baseName[..56].Trim();
        if (!IsValidName(baseName)) baseName = "自訂字體";

        var existing = new HashSet<string>(List(basePath).Concat(BuiltInFonts), StringComparer.OrdinalIgnoreCase);
        string name = baseName;
        for (int i = 2; existing.Contains(name); i++) name = $"{baseName} ({i})";
        Directory.CreateDirectory(folder);
        string destPath = Path.Combine(folder, name + (srcExt == ".otf" ? ".otf" : ".ttf"));
        MapArchiveEditor.RejectExportLinks(destPath);
        File.Copy(sourcePath, destPath, overwrite: false);
        SafeArchiveIo.ClearReadOnly(destPath);
        return name;
    }

    public static bool Remove(string basePath, string name)
    {
        if (!IsValidName(name) || IsBuiltIn(name)) return false;
        string folder = Folder(basePath);
        MapArchiveEditor.RejectExportLinks(folder);
        bool removed = false;
        foreach (string path in Extensions.Select(e => Path.Combine(folder, name + e)).Where(File.Exists))
        {
            MapArchiveEditor.RejectExportLinks(path);
            SafeArchiveIo.ClearReadOnly(path);
            File.Delete(path);
            removed = true;
        }
        return removed;
    }
}
