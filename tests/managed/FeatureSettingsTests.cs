using System.IO;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using war3launcherWPF;
using war3launcherWPF.Config;
using war3launcherWPF.Services;
using war3launcherWPF.Services.Interfaces;
using war3launcherWPF.ViewModels;

internal static class FeatureSettingsTests
{
    public static void Run(string fixture, Action<bool, string> check)
    {
        var config = ConfigValidator.GetDefaultConfig();
        check(config.PlatformSimulation.MapLevel == 99 && config.PlatformSimulation.RankMode == "random" &&
            config.PlatformSimulation.RankMinimum == 1 && config.PlatformSimulation.RankMaximum == 3 &&
            config.TradeDisplay.DurationSeconds == 8 && config.TradeDisplay.PlayerColors &&
            config.Fullscreen.Shortcut == "AltEnter" && config.Fullscreen.WindowedPercent == 75 && !config.Fullscreen.UseWorkArea,
            "editable feature defaults preserve existing platform, trade and fullscreen behavior");
        string old = JsonSerializer.Serialize(config);
        var oldJson = System.Text.Json.Nodes.JsonNode.Parse(old)!.AsObject();
        oldJson.Remove("PlatformSimulation"); oldJson.Remove("TradeDisplay"); oldJson.Remove("Fullscreen");
        oldJson["FontOptimization"] = true;
        var migrated = JsonSerializer.Deserialize<AppConfig>(oldJson.ToJsonString())!;
        check(ConfigValidator.ValidateConfig(migrated).IsValid && migrated.PlatformSimulation.MapLevel == 99 &&
            migrated.TradeDisplay.DurationSeconds == 8 && migrated.Fullscreen.WindowedPercent == 75 &&
            !JsonSerializer.Serialize(migrated).Contains("FontOptimization") && typeof(AppConfig).GetProperty("FontOptimization") == null,
            "old configs receive editable defaults and discard the removed font-optimization flag");

        config.Name = "Fixture player";
        config.PlatformSimulation = new() { RedVip = false, MapLevel = 7, RankMode = "fixed", FixedRank = 22,
            LegacyBilling = true, LegacyItemCount = 3, LegacyItemKeys = "10055580\nSP英雄" };
        config.TradeDisplay = new() { Prefix = "交易😺", DurationSeconds = 17, PlayerColors = false, ShowWood = false, HideZeroAmounts = true };
        config.Fullscreen = new() { Shortcut = "F11", UseWorkArea = true, WindowedPercent = 60 };
        config.Wfe = new() { MouseLock = true, CooldownRefreshMs = 250, ManaBarColor = "FF55AAFF" };
        config.MapReveal = new() { ToggleKey = "F7", CameraStep = 300, EnemyPings = false, FogMode = 1 };
        string directory = Path.Combine(fixture, "feature-settings"); Directory.CreateDirectory(directory);
        var service = new ConfigService(new NullLogger(), Path.Combine(directory, "config.json"));
        service.SaveConfigAsync(config).GetAwaiter().GetResult();
        var loaded = new ConfigService(new NullLogger(), Path.Combine(directory, "config.json")).LoadConfigAsync().GetAwaiter().GetResult();
        check(!loaded.PlatformSimulation.RedVip && loaded.PlatformSimulation.MapLevel == 7 && loaded.PlatformSimulation.FixedRank == 22 &&
            loaded.PlatformSimulation.LegacyBilling && loaded.PlatformSimulation.LegacyItemCount == 3 && loaded.PlatformSimulation.LegacyItemKeys == "10055580\nSP英雄" &&
            loaded.TradeDisplay.Prefix == "交易😺" && loaded.TradeDisplay.DurationSeconds == 17 && !loaded.TradeDisplay.ShowWood &&
            loaded.Fullscreen.Shortcut == "F11" && loaded.Fullscreen.UseWorkArea && loaded.Fullscreen.WindowedPercent == 60,
            "all editable feature values round-trip through a fresh config service including Unicode text");
        check(!migrated.PlatformSimulation.LegacyBilling && migrated.PlatformSimulation.LegacyItemCount == 1 && migrated.PlatformSimulation.LegacyItemKeys == "",
            "old configurations keep legacy billing off and receive safe commodity defaults");
        foreach (var bad in new PlatformSimulationSettings[] {
            new() { LegacyItemCount = 0 }, new() { LegacyItemCount = 10000 }, new() { LegacyItemKeys = null! },
            new() { LegacyItemKeys = "id\0" }, new() { LegacyItemKeys = "bad\u007fkey" }, new() { LegacyItemKeys = "x\ud800" },
            new() { LegacyItemKeys = new string('a',65) }, new() { LegacyItemKeys = string.Join('\n',Enumerable.Repeat("id",129)) },
            new() { LegacyItemKeys = string.Join('\n',Enumerable.Repeat(new string('字',64),32)) }
        }) check(bad.ValidationError != null, "legacy billing settings reject invalid quantities, malformed Unicode and oversized ID lists");
        check(new PlatformSimulationSettings { LegacyItemCount = 9999, LegacyItemKeys = " 10055580\r\n\tSP英雄 \n" }.ValidationError == null,
            "legacy billing accepts maximum quantity and normalized Unicode commodity IDs");

        var snapshot = new SnapshotService(loaded);
        var model = new MainViewModel(new RadminStub(), snapshot, null!, new NullLogger(), directory);
        model.Initialization.GetAwaiter().GetResult();
        check(model.PlatformSimulation.MapLevel == 7 && model.PlatformSimulation.LegacyBilling && model.PlatformSimulation.LegacyItemCount == 3 &&
            model.PlatformSimulation.LegacyItemKeys == "10055580\nSP英雄" && model.TradeDisplay.DurationSeconds == 17 && model.Fullscreen.Shortcut == "F11",
            "launcher initialization reads all three detailed feature objects");
        check(model.MapReveal.ToggleKey == "F7" && model.MapReveal.CameraStep == 300 && !model.MapReveal.EnemyPings && model.MapReveal.FogMode == 1,
            "launcher initialization reads the built-in map reveal details");
        model.PlatformSimulation.RankMode = "random"; model.PlatformSimulation.RankMinimum = 4; model.PlatformSimulation.RankMaximum = 9;
        model.TradeDisplay.DurationSeconds = 11; model.Fullscreen.WindowedPercent = 80;
        check(model.Wfe.MouseLock && model.Wfe.CooldownRefreshMs == 250, "view model loads editable WFE settings");
        model.Wfe.CooldownRefreshMs = 300;
        model.MapReveal.CameraStep = 400;
        model.SaveConfigAsync().GetAwaiter().GetResult();
        check(snapshot.Current.PlatformSimulation.RankMinimum == 4 && snapshot.Current.PlatformSimulation.RankMaximum == 9 &&
            snapshot.Current.PlatformSimulation.LegacyBilling && snapshot.Current.PlatformSimulation.LegacyItemCount == 3 &&
            snapshot.Current.TradeDisplay.DurationSeconds == 11 && snapshot.Current.Fullscreen.WindowedPercent == 80,
            "MainViewModel save passes edited details into the persisted game config");
        model.TradeDisplay.Prefix = "changed after save";
        model.Wfe.CooldownRefreshMs = 500;
        check(snapshot.Current.Wfe.CooldownRefreshMs == 300, "saving WFE settings produces an independent config snapshot");
        model.MapReveal.CameraStep = 500;
        model.PlatformSimulation.LegacyItemKeys = "new-key"; model.PlatformSimulation.LegacyItemCount = 5;
        check(snapshot.Current.PlatformSimulation.LegacyItemKeys == "10055580\nSP英雄" && snapshot.Current.PlatformSimulation.LegacyItemCount == 3,
            "saved commodity settings stay independent of further UI edits");
        check(snapshot.Current.MapReveal.CameraStep == 400 && snapshot.Current.MapReveal.ToggleKey == "F7",
            "MainViewModel saves an independent map reveal snapshot before further edits");
        check(snapshot.Current.TradeDisplay.Prefix == "交易😺", "saved feature snapshots do not change when the user keeps editing");

        model.PlatformLocalValuesEnabled = true; model.ShowTradeEnabled = true; model.FullScreenSwitcherEnabled = true;
        foreach (var feature in Enum.GetValues<GameFeature>()) {
            var page = new GameFeatureSettingsPage(feature) { DataContext = model };
            ((Button)page.FindName("defaultsButton")).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            check(feature switch {
                GameFeature.Platform => model.PlatformSimulation.MapLevel == 99 && model.PlatformSimulation.RankMinimum == 1 &&
                    model.TradeDisplay.DurationSeconds == 11 && model.Fullscreen.WindowedPercent == 80,
                GameFeature.Trade => model.TradeDisplay.Prefix == "[汽水好胖]" && model.TradeDisplay.DurationSeconds == 8 && model.Fullscreen.WindowedPercent == 80,
                GameFeature.Fullscreen => model.Fullscreen.Shortcut == "AltEnter" && model.Fullscreen.WindowedPercent == 75,
                _ => model.MapReveal.ToggleKey == "F5" && model.MapReveal.CameraStep == 100
            }, "restoring a feature page resets only that page's detailed options");
        }
        check(model.PlatformLocalValuesEnabled && model.ShowTradeEnabled && model.FullScreenSwitcherEnabled,
            "per-page defaults preserve the feature enable switches");

        foreach (var bad in new PlatformSimulationSettings[] {
            new() { MapLevel = -1 }, new() { MapLevel = 10000 }, new() { RankMode = "invalid" },
            new() { RankMinimum = 10, RankMaximum = 3 }, new() { RankMaximum = 1000001 }, new() { FixedRank = 0 }
        }) check(bad.ValidationError != null, "platform editable values reject invalid ranges and modes");
        foreach (var bad in new TradeDisplaySettings[] {
            new() { DurationSeconds = 0 }, new() { DurationSeconds = 61 }, new() { ShowGold = false, ShowWood = false },
            new() { Prefix = new string('x', 33) }, new() { Prefix = "bad\ntext" }, new() { Prefix = "|cffFF0000" }, new() { Prefix = "x\ud800" }
        }) check(bad.ValidationError != null, "trade editable values reject invalid duration, empty resource selection and unsafe text");
        foreach (var bad in new FullScreenSettings[] { new() { Shortcut = "invalid" }, new() { Shortcut = "CtrlEnter" }, new() { WindowedPercent = 39 }, new() { WindowedPercent = 101 } })
            check(bad.ValidationError != null, "fullscreen editable values reject invalid shortcuts and window ratios");
        foreach (var shortcut in new[] { "F11", "F12" }) {
            var conflict = ConfigValidator.GetDefaultConfig();
            conflict.Fullscreen.Shortcut = shortcut;
            conflict.Hotkeys.Slot1 = " " + shortcut.ToLowerInvariant() + " ";
            conflict.FullScreenSwitcher = conflict.Inv = true;
            check(!ConfigValidator.ValidateConfig(conflict).IsValid,
                "fullscreen and inventory cannot consume the same function key when both features are enabled");
            conflict.FullScreenSwitcher = false;
            check(ConfigValidator.ValidateConfig(conflict).IsValid, "a disabled fullscreen switcher does not reserve an inventory key");
            conflict.FullScreenSwitcher = true; conflict.Inv = false;
            check(ConfigValidator.ValidateConfig(conflict).IsValid, "disabled inventory remapping does not conflict with the fullscreen shortcut");
        }
        config.Fullscreen = new() { WindowedPercent = 39 };
        bool rejected = false;
        try { service.SaveConfigAsync(config).GetAwaiter().GetResult(); } catch (ArgumentException) { rejected = true; }
        check(rejected && service.LoadConfigAsync().GetAwaiter().GetResult().Fullscreen.WindowedPercent == 60,
            "invalid detailed settings cannot overwrite the last valid configuration");
    }
    private sealed class SnapshotService(AppConfig initial) : IConfigService
    {
        public AppConfig Current { get; private set; } = initial;
        public Task<AppConfig> LoadConfigAsync() => Task.FromResult(Current);
        public Task SaveConfigAsync(AppConfig config) { Current = JsonSerializer.Deserialize<AppConfig>(JsonSerializer.Serialize(config))!; return Task.CompletedTask; }
        public Task<AppConfig> GetDefaultConfigAsync() => Task.FromResult(ConfigValidator.GetDefaultConfig());
        public Task<bool> ValidateConfigAsync(AppConfig config) => Task.FromResult(ConfigValidator.ValidateConfig(config).IsValid);
    }
    private sealed class RadminStub : IRadminService
    {
        public Task<RadminStatus> GetStatusAsync() => Task.FromResult(new RadminStatus());
        public Task StartAsync() => Task.CompletedTask;
        public Task StopAsync() => Task.CompletedTask;
    }
    private sealed class NullLogger : ILogger
    {
        public void LogInformation(string message) {}
        public void LogWarning(string message) {}
        public void LogError(string message, Exception? exception = null) {}
        public void LogDebug(string message) {}
    }
}
