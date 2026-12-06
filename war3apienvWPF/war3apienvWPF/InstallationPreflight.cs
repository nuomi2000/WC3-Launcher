namespace war3apienvWPF;

public static class InstallationPreflight
{
    public static void Validate(string packageDirectory, string gameDirectory, string? theme)
    {
        string package = PathGuard.Full(packageDirectory), game = PathGuard.Full(gameDirectory);
        if (PathGuard.Overlaps(package, game))
            throw new InvalidOperationException("安裝包與遊戲目錄不可相同或互相包含，請先將安裝包移到獨立資料夾。");
        foreach (string name in new[] { "root", "resource" })
            if (!Directory.Exists(Path.Combine(package, name)))
                throw new DirectoryNotFoundException($"安裝包不完整，缺少 {name}。");
        foreach (string name in new[] { "root/魔獸啟動器.exe", "root/SodaFat.mix", "resource/themes.json" })
            if (!File.Exists(Path.Combine(package, name)))
                throw new FileNotFoundException($"安裝包不完整，缺少 {name}。");
        if (string.IsNullOrWhiteSpace(theme) || theme != Path.GetFileName(theme) || theme is "." or "..")
            throw new InvalidOperationException("請選擇有效主題。");
        string resDir = Path.Combine(package, "resource");
        if (theme == "u0") { FileCopyService.ValidateResourceThemesForBackup(resDir); return; }
        string themeDir = Path.Combine(resDir, theme);
        if (!Directory.Exists(themeDir)) throw new DirectoryNotFoundException($"安裝包缺少主題 {theme}。");
        FileCopyService.ValidateThemeManifest(themeDir);
    }
}
