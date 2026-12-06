using System.IO;
using war3launcherWPF.Config;
using war3launcherWPF.Constants;
using war3launcherWPF.Services;
internal static class CustomFontTests
{
    private sealed class NullLogger : war3launcherWPF.Services.Interfaces.ILogger
    {
        public void LogInformation(string message) { }
        public void LogWarning(string message) { }
        public void LogError(string message, Exception? exception = null) { }
        public void LogDebug(string message) { }
    }
    private static string WriteFont(string dir, string name, byte[] header)
    {
        string path = Path.Combine(dir, name);
        var data = new byte[64]; header.CopyTo(data, 0);
        File.WriteAllBytes(path, data);
        return path;
    }
    public static void Run(string fixture, Action<bool, string> check)
    {
        string root = Path.Combine(fixture, "fonts"), src = Path.Combine(root, "src");
        Directory.CreateDirectory(src);
        check(CustomFontStore.List(root).Count == 0, "no custom fonts before any are added");
        check(!CustomFontStore.BuiltInFonts.Contains("方正藝黑") && CustomFontStore.BuiltInFonts.Length == 2, "方正藝黑 removed from built-in fonts");
        string ttf = WriteFont(src, "思源黑體.ttf", [0, 1, 0, 0]);
        string otf = WriteFont(src, "Noto Sans.otf", [(byte)'O', (byte)'T', (byte)'T', (byte)'O']);
        string bad = WriteFont(src, "fake.ttf", [(byte)'M', (byte)'Z', 0, 0]);
        string name = CustomFontStore.Add(root, ttf);
        check(name == "思源黑體" && File.Exists(Path.Combine(root, AppConstants.CustomFontsFolder, "思源黑體.ttf")), "TrueType font copied into Fonts\\Custom");
        check(CustomFontStore.Add(root, ttf) == "思源黑體 (2)", "name collisions get a numeric suffix instead of overwriting");
        string otfName = CustomFontStore.Add(root, otf);
        check(CustomFontStore.Find(root, otfName)?.EndsWith(".otf") == true, "OpenType font keeps its extension");
        bool rejected = false;
        try { CustomFontStore.Add(root, bad); } catch (InvalidDataException) { rejected = true; }
        check(rejected && CustomFontStore.List(root).Count == 3, "non-font files are rejected");
        string unsupported = WriteFont(src, "not-a-font.bin", [0, 1, 0, 0]);
        rejected = false;
        try { CustomFontStore.Add(root, unsupported); } catch (InvalidDataException) { rejected = true; }
        check(rejected && CustomFontStore.List(root).Count == 3, "unsupported extension is rejected even with a font signature");
        check(File.ReadAllBytes(ttf).SequenceEqual(File.ReadAllBytes(CustomFontStore.Find(root, name)!)),
            "imported font retains source contents without changing the original");
        string customPath = CustomFontStore.Find(root, name)!;
        string gameFonts = Path.Combine(root, "Fonts");
        string registryPath = @"Software\WC3-RegressionTests\Fonts-" + Guid.NewGuid().ToString("N");
        try {
            new WarcraftService(new NullLogger(), registryPath).CopyFontFilesAsync(Path.GetDirectoryName(customPath)!, gameFonts, Path.GetFileName(customPath))
                .GetAwaiter().GetResult();
            using var key = Microsoft.Win32.Registry.CurrentUser.OpenSubKey(registryPath)!;
            check(key.GetValue("Allow Local Files") is int value && value == 1, "applying a custom font enables local game font loading");
        } finally { Microsoft.Win32.Registry.CurrentUser.DeleteSubKeyTree(registryPath, false); }
        check(AppConstants.GameFontFileNames.All(alias => File.ReadAllBytes(Path.Combine(gameFonts, alias)).SequenceEqual(File.ReadAllBytes(ttf))),
            "applying a custom font updates every game font alias with identical contents");
        check(CustomFontStore.Find(root, "萬國碼") == null && CustomFontStore.Find(root, "..\\x") == null, "built-in and path-like names never resolve to custom files");
        check(CustomFontStore.Remove(root, "思源黑體 (2)") && !CustomFontStore.List(root).Contains("思源黑體 (2)"), "custom font can be removed");
        var config = ConfigValidator.GetDefaultConfig();
        config.FontOption = "思源黑體";
        check(ConfigValidator.ValidateConfig(config).IsValid, "custom font names pass config validation");
        string configPath = Path.Combine(root, "config.json");
        var configService = new ConfigService(new NullLogger(), configPath);
        configService.SaveConfigAsync(config).GetAwaiter().GetResult();
        check(new ConfigService(new NullLogger(), configPath).LoadConfigAsync().GetAwaiter().GetResult().FontOption == name &&
            CustomFontStore.List(root).Contains(name), "custom font file and selection survive reopening the configuration");
        config.FontOption = "方正藝黑";
        check(ConfigValidator.ValidateConfig(config).IsValid, "legacy 方正藝黑 configs still load (and fall back at runtime)");
        foreach (var invalid in new[] { "..\\evil", "a/b", " spaced", new string('x', 65) }) {
            config.FontOption = invalid;
            check(!ConfigValidator.ValidateConfig(config).IsValid, "unsafe font names are rejected");
        }
    }
}
