using System.IO;
using System.Text.Json;
using war3launcherWPF.Config;
using war3launcherWPF.Services;
internal static class UnitInfoTests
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
        string directory = Path.Combine(fixture, "unitinfo");
        Directory.CreateDirectory(directory);
        string path = Path.Combine(directory, "config.json");
        var service = new ConfigService(new NullLogger(), path);
        var config = ConfigValidator.GetDefaultConfig();
        var s = config.UnitInfo;
        check(s.PresentationVersion == 3 && s.Position == 2 && s.Style == 0 && s.AllUnits && !s.Debug && !s.DisableSinglePlayerPause && s.FoodColor == "FFFF7F50" && s.ManaColor == "FF2DFFFF" &&
            s.ValidationError == null, "unit info defaults match the original ShowUnitInfo colours");
        var old = System.Text.Json.Nodes.JsonNode.Parse(JsonSerializer.Serialize(config))!.AsObject();
        old.Remove("UnitInfo");
        File.WriteAllText(path, old.ToJsonString());
        check(service.LoadConfigAsync().GetAwaiter().GetResult().UnitInfo.LifeColor == "FF00FF00", "configs without UnitInfo load defaults");
        config.UnitInfo.Style = 2; config.UnitInfo.ChatText = "{name} 測試"; config.UnitInfo.DisableSinglePlayerPause = true;
        service.SaveConfigAsync(config).GetAwaiter().GetResult();
        var json = JsonDocument.Parse(File.ReadAllText(path)).RootElement.GetProperty("UnitInfo");
        check(json.GetProperty("Style").GetInt32() == 2 && json.GetProperty("DisableSinglePlayerPause").GetBoolean() &&
            !json.TryGetProperty("ValidationError", out _), "UnitInfo is written to the loader config with native key names");
        var loaded = service.LoadConfigAsync().GetAwaiter().GetResult();
        check(loaded.UnitInfo.ChatText == "{name} 測試", "chat text round trips");
        var copy = loaded.UnitInfo.Copy(); copy.Style = 1;
        check(loaded.UnitInfo.Style == 2, "copy is independent");
        foreach (var bad in new[] { "FFFF00", "GGFFFFFF", "", "FFFFFF000" }) {
            loaded.UnitInfo.GoldColor = bad;
            check(loaded.UnitInfo.ValidationError != null && !ConfigValidator.ValidateConfig(loaded).IsValid, "invalid colour rejected before saving");
        }
        loaded.UnitInfo.GoldColor = "ffffff00";
        check(loaded.UnitInfo.ValidationError == null, "lower-case hex colour accepted");
        loaded.UnitInfo.ChatText = new string('中', 67);
        check(loaded.UnitInfo.ValidationError != null, "chat text over 200 UTF-8 bytes rejected");
        loaded.UnitInfo.ChatText = new string('中', 66);
        loaded.UnitInfo.Style = 3;
        check(loaded.UnitInfo.ValidationError != null, "out-of-range style rejected");
        var modern = new UnitInfoSettings { Style = 2, Position = 1, FontSize = 20, BackgroundOpacity = 65, ShowBars = false };
        var roundTrip = JsonSerializer.Deserialize<UnitInfoSettings>(JsonSerializer.Serialize(modern))!;
        check(roundTrip.PresentationVersion == 3 && roundTrip.Style == 2 && roundTrip.Position == 1 &&
            roundTrip.FontSize == 20 && roundTrip.BackgroundOpacity == 65 && !roundTrip.ShowBars,
            "presentation settings round trip without applying legacy migration");
        foreach (int style in new[] { 0, 1, 2 }) {
            var migrated = JsonSerializer.Deserialize<UnitInfoSettings>($"{{\"Style\":{style},\"GoldColor\":\"FF112233\"}}")!;
            check(migrated.Style == (style == 2 ? 1 : 0) && migrated.Position == 2 &&
                migrated.PresentationVersion == 3 && migrated.GoldColor == "FF112233",
                "old style moves into the native unit name frame and keeps custom colours");
        }
        var v2 = JsonSerializer.Deserialize<UnitInfoSettings>("{\"PresentationVersion\":2,\"Style\":2,\"Position\":1,\"AllUnits\":false,\"ChatText\":\"hello\"}")!;
        check(v2.PresentationVersion == 3 && v2.Position == 2 && v2.Style == 2 && !v2.AllUnits && v2.ChatText == "hello",
            "v2 positions migrate once without altering style, unit filter or chat text");
        foreach (int position in new[] { 0, 1, 2 }) {
            var saved = JsonSerializer.Deserialize<UnitInfoSettings>(JsonSerializer.Serialize(new UnitInfoSettings { Position = position }))!;
            check(saved.Position == position && saved.ValidationError == null, "v3 preserves all explicit position choices");
        }
        int notifications = 0;
        modern.PropertyChanged += (_, _) => notifications++;
        modern.FontSize = 18;
        var detached = modern.Copy(); detached.FontSize = 22;
        check(notifications == 1 && modern.FontSize == 18, "preview is notified and copied settings do not inherit event handlers");
        foreach (var invalid in new[] {
            new UnitInfoSettings { Position = 3 }, new UnitInfoSettings { FontSize = 11 },
            new UnitInfoSettings { FontSize = 25 }, new UnitInfoSettings { BackgroundOpacity = 24 },
            new UnitInfoSettings { BackgroundOpacity = 101 }, new UnitInfoSettings { PresentationVersion = 4 } })
            check(invalid.ValidationError != null, "invalid presentation setting is rejected");
        check(UnitInfoDisplayFormatter.Number(123456, 1) == "12.35萬" &&
            UnitInfoDisplayFormatter.Number(100000000, 1) == "1.00億" &&
            UnitInfoDisplayFormatter.Number(9999.995, 1) == "1.00萬" &&
            UnitInfoDisplayFormatter.Number(99999999.5, 1) == "1.00億" &&
            UnitInfoDisplayFormatter.Number(420.4, 0) == "420.40" &&
            UnitInfoDisplayFormatter.Number(0.125, 2) == "0.125", "preview number formats match the native presentation");
        check(UnitInfoDisplayFormatter.Number(double.NaN, 0) == "—" &&
            UnitInfoDisplayFormatter.Number(double.PositiveInfinity, 1) == "—" &&
            UnitInfoDisplayFormatter.Number(1e38, 0) == "1.000e+38", "preview bounds non-finite and extreme values");
        check(ConfigValidator.GetDefaultConfig().LimitAppPermissions && new AppConfig().LimitAppPermissions, "limit permissions is on by default");
        var legacy = System.Text.Json.Nodes.JsonNode.Parse(JsonSerializer.Serialize(ConfigValidator.GetDefaultConfig()))!.AsObject();
        legacy["LimitAppPermissions"] = false; legacy.Remove("UnitInfo");
        File.WriteAllText(path, legacy.ToJsonString());
        check(!service.LoadConfigAsync().GetAwaiter().GetResult().LimitAppPermissions, "an explicit user choice to disable limit permissions is preserved");
        check(war3launcherWPF.MainWindow.LimitPermissionsWarning.Contains("管理員"), "disable confirmation explains the administrator-privilege risk");
    }
}
