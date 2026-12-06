using System.IO;
using System.Text.Json;
using war3launcherWPF.Config;
using war3launcherWPF.Services;
using war3apienvWPF;

internal static class StormBreakerTests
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
        string path = Path.Combine(fixture, "storm-settings.json");
        var service = new ConfigService(new NullLogger(), path);
        var config = ConfigValidator.GetDefaultConfig();
        var defaults = config.StormBreaker;
        check(defaults.NativeSmallRepair == "search" && defaults.ControlPanelIntervalSeconds == 60 &&
            !defaults.DisableControlPanel && !defaults.DisableDebugConsole && !defaults.MemoryMonitor &&
            !defaults.Telemetry && defaults.Profiler == "off" && !defaults.MemorySafety,
            "memory settings match all upstream defaults");
        var old = System.Text.Json.Nodes.JsonNode.Parse(JsonSerializer.Serialize(config))!.AsObject();
        old.Remove("StormBreaker");
        old["MemoryOptimizationMode"] = "1";
        old["MemoryOptimization"] = true;
        old["Name"] = "既有玩家";
        File.WriteAllText(path, old.ToJsonString());
        config = service.LoadConfigAsync().GetAwaiter().GetResult();
        check(config.MemoryOptimization && config.Name == "既有玩家" && config.StormBreaker.NativeSmallRepair == "search",
            "old pathfinding config upgrades without losing player name or enabled state");
        config.StormBreaker = new StormBreakerSettings {
            NativeSmallRepair = "coalesce", ControlPanelIntervalSeconds = 125, DisableControlPanel = true,
            DisableDebugConsole = true, MemoryMonitor = true, Telemetry = true, Profiler = "full", MemorySafety = true
        };
        service.SaveConfigAsync(config).GetAwaiter().GetResult();
        string saved = JsonSerializer.Serialize(config.StormBreaker);
        config.StormBreaker.Profiler = "off";
        var loaded = service.LoadConfigAsync().GetAwaiter().GetResult();
        check(JsonSerializer.Serialize(loaded.StormBreaker) == saved, "all memory settings round trip with detached cache snapshots");
        loaded.StormBreaker.NativeSmallRepair = "off";
        check(service.LoadConfigAsync().GetAwaiter().GetResult().StormBreaker.NativeSmallRepair == "coalesce",
            "editing returned memory settings cannot mutate cached settings");
        check(!File.ReadAllText(path).Contains("MemoryOptimizationMode") && !saved.Contains("ValidationError"),
            "saved config removes pathfinding field and omits UI validation metadata");
        foreach (int interval in new[] { 4, 3601, int.MaxValue })
        {
            loaded.StormBreaker.ControlPanelIntervalSeconds = interval;
            check(!ConfigValidator.ValidateConfig(loaded).IsValid, "out-of-range memory interval rejected");
        }
        loaded.StormBreaker.ControlPanelIntervalSeconds = 60;
        foreach (string repair in new[] { "off", "search", "coalesce" })
        foreach (string profiler in new[] { "off", "sampled", "full" })
        {
            loaded.StormBreaker.NativeSmallRepair = repair; loaded.StormBreaker.Profiler = profiler;
            check(ConfigValidator.ValidateConfig(loaded).IsValid, "supported repair and profiler combination: " + repair + "/" + profiler);
        }
        loaded.StormBreaker.Profiler = "bad";
        check(!ConfigValidator.ValidateConfig(loaded).IsValid, "unsupported profiler rejected");

        string game = Path.Combine(fixture, "memory-upgrade");
        Directory.CreateDirectory(Path.Combine(game, "Mods"));
        Directory.CreateDirectory(Path.Combine(game, "Extensions"));
        File.WriteAllText(Path.Combine(game, "Mods", "StormBreaker.dll"), "old standard");
        File.WriteAllText(Path.Combine(game, "Mods", "StormBreaker.PathCapUnlock.dll"), "old pathfinding");
        File.WriteAllText(Path.Combine(game, "StormBreaker.asi"), "standalone");
        File.WriteAllText(Path.Combine(game, "Extensions", "StormBreaker.asi"), "extension");
        File.WriteAllText(Path.Combine(game, "Mods", "other.dll"), "keep");
        string backup = LegacyMemoryOptimizationMigration.Backup(game)!;
        check(File.ReadAllText(Path.Combine(backup, "Mods", "StormBreaker.dll")) == "old standard" &&
            File.ReadAllText(Path.Combine(backup, "Mods", "StormBreaker.PathCapUnlock.dll")) == "old pathfinding" &&
            File.Exists(Path.Combine(backup, "StormBreaker.asi")) && File.Exists(Path.Combine(backup, "Extensions", "StormBreaker.asi")),
            "upgrade keeps recoverable backups of old and standalone optimizers");
        check(!File.Exists(Path.Combine(game, "StormBreaker.asi")) && !File.Exists(Path.Combine(game, "Extensions", "StormBreaker.asi")) &&
            File.Exists(Path.Combine(game, "Mods", "other.dll")) && LegacyMemoryOptimizationMigration.Backup(game) == null,
            "upgrade prevents duplicate loading, retains unrelated mods and supports repeated installation");
        foreach (string location in new[] { "", "Mods", "Extensions" })
            File.WriteAllText(Path.Combine(game, location, "ShowTrade.dll"), "old trade " + location);
        File.WriteAllText(Path.Combine(game, "Extensions", "x.dll"), "unrelated generic name");
        string tradeBackup = LegacyMemoryOptimizationMigration.BackupTradeDisplay(game)!;
        check(new[] { "", "Mods", "Extensions" }.All(location =>
            !File.Exists(Path.Combine(game, location, "ShowTrade.dll")) &&
            File.ReadAllText(Path.Combine(tradeBackup, location, "ShowTrade.dll")) == "old trade " + location),
            "trade upgrade moves all known standalone copies to recoverable backups");
        check(File.Exists(Path.Combine(game, "Extensions", "x.dll")) &&
            File.Exists(Path.Combine(game, "Mods", "other.dll")) && LegacyMemoryOptimizationMigration.BackupTradeDisplay(game) == null,
            "trade upgrade keeps unrelated plugins and is repeatable");
        foreach (string location in new[] { "", "Mods", "Extensions" })
            File.WriteAllText(Path.Combine(game, location, "FullScreenSwitcher.dll"), "old fullscreen " + location);
        string screenBackup = LegacyMemoryOptimizationMigration.BackupFullScreenSwitcher(game)!;
        check(new[] { "", "Mods", "Extensions" }.All(location =>
            !File.Exists(Path.Combine(game, location, "FullScreenSwitcher.dll")) &&
            File.ReadAllText(Path.Combine(screenBackup, location, "FullScreenSwitcher.dll")) == "old fullscreen " + location),
            "fullscreen upgrade backs up old copies from root Mods and Extensions");
        check(File.Exists(Path.Combine(game, "Mods", "other.dll")) &&
            LegacyMemoryOptimizationMigration.BackupFullScreenSwitcher(game) == null,
            "fullscreen upgrade preserves other plugins and is repeatable");
    }
}
