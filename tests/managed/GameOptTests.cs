using System.IO;
using System.Text.Json;
using war3launcherWPF.Config;
using war3launcherWPF.Services;
using war3apienvWPF;
internal static class WarcraftHelperTests
{
    private sealed class NullLogger : war3launcherWPF.Services.Interfaces.ILogger
    {
        public void LogInformation(string message) { }
        public void LogWarning(string message) { }
        public void LogError(string message, Exception? exception = null) { }
        public void LogDebug(string message) { }
    }
    public static void Run(string fixture, Action<bool, string> check)
    {
        string directory = Path.Combine(fixture, "helper");
        Directory.CreateDirectory(directory);
        string path = Path.Combine(directory, "config.json"), ini = Path.Combine(directory, "WarcraftHelper.ini");
        var service = new ConfigService(new NullLogger(), path);
        var config = ConfigValidator.GetDefaultConfig();
        var settings = config.WarcraftHelper;
        check(settings.UnlockFPS && settings.ShowFPS && settings.WideScreen && !settings.AutoFullScreen && settings.UnlockMapSize &&
            !settings.ShowHPBar && settings.AutoSaveReplay && settings.FpsLimit && settings.TargetFps == 300, "helper defaults match upstream distributed INI");
        var old = System.Text.Json.Nodes.JsonNode.Parse(JsonSerializer.Serialize(config))!.AsObject();
        old.Remove("WarcraftHelper"); old["Name"] = "既有玩家";
        File.WriteAllText(path, old.ToJsonString());
        string contents = "[Options]\nUnlockFPS=false\nShowFPS=false\nWideScreen=false\nAutoFullScreen=true\nUnlockMapSize=false\nShowHPBar=true\nAutoSaveReplay=false\nFpsLimit=false\nTargetFps=144\n";
        File.WriteAllText(ini, contents);
        config = service.LoadConfigAsync().GetAwaiter().GetResult(); settings = config.WarcraftHelper;
        check(config.Name == "既有玩家" && !settings.UnlockFPS && !settings.ShowFPS && !settings.WideScreen && settings.AutoFullScreen &&
            !settings.UnlockMapSize && settings.ShowHPBar && !settings.AutoSaveReplay && !settings.FpsLimit && settings.TargetFps == 144,
            "legacy INI imports all nine options without losing other settings");
        check(File.ReadAllText(ini) == contents && File.ReadAllText(path).Contains("WarcraftHelper"), "INI remains untouched and imported settings are persisted");
        string expected = JsonSerializer.Serialize(settings);
        File.WriteAllText(ini, "[Options]\nTargetFps=60");
        settings.TargetFps = 999;
        var loaded = service.LoadConfigAsync().GetAwaiter().GetResult();
        check(JsonSerializer.Serialize(loaded.WarcraftHelper) == expected, "JSON takes precedence over INI and loaded snapshots are independent");
        foreach (int fps in new[] { 19, 1001, int.MaxValue }) {
            loaded.WarcraftHelper.TargetFps = fps;
            check(!ConfigValidator.ValidateConfig(loaded).IsValid, "invalid FPS rejected before saving");
        }
        foreach (int fps in new[] { 20, 1000 }) {
            loaded.WarcraftHelper.TargetFps = fps;
            service.SaveConfigAsync(loaded).GetAwaiter().GetResult();
            check(service.LoadConfigAsync().GetAwaiter().GetResult().WarcraftHelper.TargetFps == fps, "FPS boundary round trips");
        }
        string before = File.ReadAllText(path);
        loaded.WarcraftHelper = null!;
        check(!ConfigValidator.ValidateConfig(loaded).IsValid && File.ReadAllText(path) == before, "null helper settings rejected without changing disk");
        File.Delete(path);
        File.WriteAllText(ini, contents);
        check(new ConfigService(new NullLogger(), path).LoadConfigAsync().GetAwaiter().GetResult().WarcraftHelper.TargetFps == 144,
            "INI imports when launcher JSON does not yet exist");
        File.WriteAllText(path, old.ToJsonString());
        File.WriteAllText(ini, "[Options]\nTargetFps=broken");
        var malformed = new ConfigService(new NullLogger(), path).LoadConfigAsync().GetAwaiter().GetResult();
        check(malformed.Name == "既有玩家" && malformed.WarcraftHelper.TargetFps == 300 && File.ReadAllText(ini).Contains("broken"),
            "invalid legacy helper settings preserve player settings and original INI");
        File.WriteAllText(ini, contents);
        foreach (string location in new[] { "", "Mods", "Extensions" }) {
            Directory.CreateDirectory(Path.Combine(directory, location));
            File.WriteAllText(Path.Combine(directory, location, "WarcraftHelper.dll"), "old " + location);
        }
        File.WriteAllText(Path.Combine(directory, "Mods", "keep.dll"), "keep");
        File.WriteAllText(Path.Combine(directory, "Mods", "d3d9.dll"), "old wrapper");
        File.WriteAllText(Path.Combine(directory, "Mods", "SodaSoFat.ini"), "old ini");
        File.WriteAllText(Path.Combine(directory, "d3d9.dll"), "player wrapper");
        string backup = LegacyMemoryOptimizationMigration.BackupWarcraftHelper(directory)!;
        check(!File.Exists(Path.Combine(directory, "Mods", "d3d9.dll")) && !File.Exists(Path.Combine(directory, "Mods", "SodaSoFat.ini")) &&
            File.ReadAllText(Path.Combine(backup, "Mods", "d3d9.dll")) == "old wrapper" && File.ReadAllText(Path.Combine(backup, "Mods", "SodaSoFat.ini")) == "old ini",
            "old helper leftovers d3d9.dll and SodaSoFat.ini move to the same backup");
        check(File.ReadAllText(Path.Combine(directory, "d3d9.dll")) == "player wrapper", "d3d9.dll in the game root is left untouched");
        check(new[] { "", "Mods", "Extensions" }.All(location => !File.Exists(Path.Combine(directory, location, "WarcraftHelper.dll")) &&
            File.ReadAllText(Path.Combine(backup, location, "WarcraftHelper.dll")) == "old " + location), "old helper copies move to recoverable backups");
        check(File.Exists(Path.Combine(directory, "Mods", "keep.dll")) && File.ReadAllText(ini) == contents &&
            LegacyMemoryOptimizationMigration.BackupWarcraftHelper(directory) == null, "helper upgrade is repeatable and preserves unrelated plugins and INI");
    }
}
