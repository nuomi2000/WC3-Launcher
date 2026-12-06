using System.IO;
using System.Windows.Media;
using war3launcherWPF.Constants;

namespace war3launcherWPF.Services;

public static class FontPreviewHelper
{
    public const string SamplePreviewText = "魔獸爭霸 III · 暴擊 +99999 · Lv.100 ABC";
    private const string DefaultFallbackSpec = "Microsoft JhengHei UI, Segoe UI";

    public static FontFamily ResolveFontFamily(string? fontNameOrFilePath)
    {
        if (string.IsNullOrWhiteSpace(fontNameOrFilePath)) return new(DefaultFallbackSpec);
        string trimmed = fontNameOrFilePath.Trim();
        if (trimmed.Any(char.IsControl) || trimmed.Length > 260) return new(DefaultFallbackSpec);
        try
        {
            if (File.Exists(trimmed) && Path.GetExtension(trimmed).ToLowerInvariant() is ".ttf" or ".otf" or ".ttc")
            {
                string fullPath = Path.GetFullPath(trimmed), fileName = Path.GetFileName(fullPath);
                if (Path.GetDirectoryName(fullPath) is { Length: > 0 } dir && fileName.Length > 0)
                {
                    var dirUri = new Uri(dir.EndsWith(Path.DirectorySeparatorChar) ? dir : dir + Path.DirectorySeparatorChar, UriKind.Absolute);
                    if (Fonts.GetFontFamilies(dirUri, "./" + Uri.EscapeDataString(fileName)).FirstOrDefault() is { } loaded) return loaded;
                }
            }
            string cleanFamily = trimmed.Replace("#", string.Empty).Trim();
            return new(cleanFamily.Length == 0 ? DefaultFallbackSpec : $"{cleanFamily}, {DefaultFallbackSpec}");
        }
        catch { return new(DefaultFallbackSpec); }
    }

    public static (FontFamily Family, string Label) ResolveActiveGameFont(string? basePath, string? selectedFontName)
    {
        string root = string.IsNullOrWhiteSpace(basePath) ? GameDirectory.Current : basePath;
        string displayName = string.IsNullOrWhiteSpace(selectedFontName) ? AppConstants.UnicodeFont : selectedFontName.Trim();
        try
        {
            if (CustomFontStore.Find(root, displayName) is string customPath && File.Exists(customPath))
                return (ResolveFontFamily(customPath), $"{displayName}（自訂字體：{Path.GetFileName(customPath)}）");
            string[] candidates =
            [
                Path.Combine(root, "Fonts", "dfst-m3u.ttf"), Path.Combine(root, "Fonts", "FZXH1JW.TTF"),
                Path.Combine(root, "Fonts", displayName == AppConstants.WenQuanYiFont ? "zhtw" : "Unicode", "source.ttf")
            ];
            if (candidates.FirstOrDefault(File.Exists) is string existing)
                return (ResolveFontFamily(existing), $"{displayName}（{Path.GetFileName(existing)}）");
        }
        catch { }
        return (ResolveFontFamily(null), $"{AppConstants.UnicodeFont}（SodaFat.mix 內置萬國字體）");
    }
}
