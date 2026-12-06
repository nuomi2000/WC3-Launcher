using System.IO;
using war3apienvWPF;

internal static class InstallationPreflightTests
{
    public static void Run(string fixture, Action<bool, string> check)
    {
        string package = Path.Combine(fixture, "preflight-package");
        string game = Path.Combine(fixture, "preflight-game");
        Directory.CreateDirectory(game);
        string[] requiredDirectories = ["root", "resource"];
        string[] requiredFiles = ["root/魔獸啟動器.exe", "root/SodaFat.mix", "resource/themes.json"];
        foreach (string directory in requiredDirectories)
            Directory.CreateDirectory(Path.Combine(package, directory));
        foreach (string file in requiredFiles)
        {
            Directory.CreateDirectory(Path.GetDirectoryName(Path.Combine(package, file))!);
            File.WriteAllText(Path.Combine(package, file), "fixture");
        }

        ExpectValid(package, game, "u0", check, "a complete package without Mods passes installation preflight");
        check(!Directory.Exists(Path.Combine(package, "Mods")) && Directory.GetFileSystemEntries(game).Length == 0,
            "preflight does not modify the package or game folder");
        Directory.CreateDirectory(Path.Combine(package, "resource", "u1"));
        ExpectValid(package, game, "u1", check, "a themed package without Mods passes installation preflight");
        ExpectError(package, game, "missing-theme", typeof(DirectoryNotFoundException), "安裝包缺少主題 missing-theme。", check);
        ExpectError(package, game, "../u1", typeof(InvalidOperationException), "請選擇有效主題。", check);

        Directory.CreateDirectory(Path.Combine(package, "Mods"));
        ExpectValid(package, game, "u0", check, "older packages with an empty Mods folder still pass installation preflight");
        File.WriteAllText(Path.Combine(package, "Mods", "custom.dll"), "custom plugin");
        ExpectValid(package, game, "u0", check, "older packages with real Mods payloads still pass installation preflight");
        check(File.ReadAllText(Path.Combine(package, "Mods", "custom.dll")) == "custom plugin",
            "preflight preserves existing plugin payloads");

        foreach (string directory in requiredDirectories)
        {
            string path = Path.Combine(package, directory);
            string moved = Path.Combine(fixture, "missing-" + directory);
            Directory.Move(path, moved);
            try
            {
                ExpectError(package, game, "u0", typeof(DirectoryNotFoundException), $"安裝包不完整，缺少 {directory}。", check);
            }
            finally { Directory.Move(moved, path); }
        }
        foreach (string file in requiredFiles)
        {
            string path = Path.Combine(package, file);
            string moved = path + ".test-backup";
            File.Move(path, moved);
            try
            {
                ExpectError(package, game, "u0", typeof(FileNotFoundException), $"安裝包不完整，缺少 {file}。", check);
            }
            finally { File.Move(moved, path); }
        }
    }

    public static void Probe(string package, string fixture, Action<bool, string> check) =>
        ExpectValid(package, Path.Combine(fixture, "package-probe-game"), "u0", check,
            "real packaged payload passes installation preflight: " + Path.GetFileName(package));

    private static void ExpectValid(string package, string game, string theme, Action<bool, string> check, string name)
    {
        try
        {
            InstallationPreflight.Validate(package, game, theme);
            check(true, name);
        }
        catch (Exception ex) { check(false, name + ": " + ex.Message); }
    }

    private static void ExpectError(string package, string game, string theme, Type type, string message, Action<bool, string> check)
    {
        Exception? error = null;
        try { InstallationPreflight.Validate(package, game, theme); }
        catch (Exception ex) { error = ex; }
        check(error?.GetType() == type && error.Message == message, "preflight still rejects invalid payloads: " + message);
    }
}
