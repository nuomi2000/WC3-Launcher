using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Controls;
using war3apienvWPF;
using war3launcherWPF;
using war3launcherWPF.Config;
using war3launcherWPF.Services;
using war3launcherWPF.Services.Interfaces;

internal static class MapRevealSettingsTests
{
    public static void Run(string fixture, Action<bool, string> check)
    {
        string root = Path.Combine(fixture, "map-reveal");
        Directory.CreateDirectory(Path.Combine(root, "Mods"));
        var config = ConfigValidator.GetDefaultConfig();
        check(!config.MapHack && config.MapReveal.StartEnabled && config.MapReveal.ClickableUnits &&
            config.MapReveal.ToggleKey == "F5" && config.MapReveal.FogKey == "F6" && config.MapReveal.CameraStep == 100,
            "the map reveal master switch remains off and details match the old plugin defaults");
        string ini = Path.Combine(root, "Mods", "Soda.ini");
        File.WriteAllText(ini, "[NeoN]\nToggleMaphackHotkey=118\nToggleFogHotkey=117\nIncreaseDistanceHotkey=107\nDecreaseDistanceHotkey=109\n" +
            "[Maphack]\nClickableUnits=False\nEnemyPings=False\nEnableTrade=True\nDotaAHBypass=False\n");
        var legacy = JsonNode.Parse(JsonSerializer.Serialize(config))!.AsObject();
        legacy.Remove("MapReveal");
        string path = Path.Combine(root, "config.json");
        File.WriteAllText(path, legacy.ToJsonString());
        var service = new ConfigService(new Logger(), path);
        var imported = service.LoadConfigAsync().GetAwaiter().GetResult();
        check(!imported.MapReveal.ClickableUnits && !imported.MapReveal.EnemyPings && !imported.MapReveal.DotaAHBypass &&
            imported.MapReveal.EnableTrade && imported.MapReveal.ToggleKey == "F7" && imported.MapReveal.IncreaseKey == "NumPlus" &&
            imported.MapReveal.DecreaseKey == "NumMinus" && File.Exists(ini),
            "legacy Soda.ini options and virtual-key codes import without deleting the original settings");
        File.WriteAllText(ini, "[Maphack]\nClickableUnits=True\n");
        check(!new ConfigService(new Logger(), path).LoadConfigAsync().GetAwaiter().GetResult().MapReveal.ClickableUnits,
            "a saved MapReveal section is not overwritten by a later legacy INI import");
        imported.MapHack = true;
        imported.MapReveal.CameraStep = 300; imported.MapReveal.FogMode = 1;
        service.SaveConfigAsync(imported).GetAwaiter().GetResult();
        var saved = new ConfigService(new Logger(), path).LoadConfigAsync().GetAwaiter().GetResult();
        check(saved.MapHack && saved.MapReveal.CameraStep == 300 && saved.MapReveal.FogMode == 1 && !saved.MapReveal.EnemyPings,
            "map reveal detailed settings and master switch survive a fresh config service");
        foreach (var bad in new MapRevealSettings[] { new() { CameraStep = 49 }, new() { CameraStep = 1001 },
            new() { FogMode = -1 }, new() { ToggleKey = "bad" }, new() { FogKey = "F5" } })
            check(bad.ValidationError != null, "map reveal validation rejects invalid ranges and duplicate shortcuts");
        imported.Hotkeys.Slot1 = "F7"; imported.Inv = true;
        check(!ConfigValidator.ValidateConfig(imported).IsValid, "inventory and active map reveal cannot consume the same key");
        imported.MapHack = false;
        check(ConfigValidator.ValidateConfig(imported).IsValid, "disabled map reveal does not reserve the inventory key");
        imported.Inv = false; imported.MapHack = true; imported.FullScreenSwitcher = true;
        imported.Fullscreen.Shortcut = imported.MapReveal.ToggleKey = "F11";
        check(!ConfigValidator.ValidateConfig(imported).IsValid, "fullscreen and active map reveal cannot consume the same key");
        var page = new GameFeatureSettingsPage(GameFeature.MapReveal);
        check(((FrameworkElement)page.FindName("mapRevealSection")).Visibility == Visibility.Visible &&
            ((FrameworkElement)page.FindName("fullscreenSection")).Visibility == Visibility.Collapsed &&
            ((ComboBox)page.FindName("mapToggleKeyBox")).Items.Count == 16,
            "the map reveal page shows its own controls and all supported shortcut choices");
        File.WriteAllText(Path.Combine(root, "Mods", "SodaFat.dll"), "old map reveal");
        File.WriteAllText(Path.Combine(root, "SodaFat.mix"), "built-in loader");
        File.WriteAllText(Path.Combine(root, "Mods", "unrelated.dll"), "keep");
        string backup = LegacyMemoryOptimizationMigration.BackupMapReveal(root)!;
        check(!File.Exists(Path.Combine(root, "Mods", "SodaFat.dll")) && File.Exists(Path.Combine(backup, "Mods", "SodaFat.dll")) &&
            File.Exists(ini) && File.Exists(Path.Combine(root, "SodaFat.mix")) && File.Exists(Path.Combine(root, "Mods", "unrelated.dll")),
            "upgrade backs up the old DLL while keeping INI import, built-in loader and unrelated plugins");
        check(LegacyMemoryOptimizationMigration.BackupMapReveal(root) == null &&
            LegacyMemoryOptimizationMigration.IsObsoletePluginFile("sodafat.DLL"),
            "map reveal migration is idempotent and old-version removal recognizes the replaced DLL");
    }
    private sealed class Logger : ILogger {
        public void LogInformation(string message) {} public void LogWarning(string message) {}
        public void LogError(string message, Exception? exception = null) {} public void LogDebug(string message) {}
    }
}
