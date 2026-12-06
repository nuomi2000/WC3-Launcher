using System.IO;
using System.Text.Json;
using war3launcherWPF.Config;
using war3launcherWPF.Services;
using war3launcherWPF.Utils;
internal static class HotkeyTests
{
    public static void Run(string fixture, Action<bool, string> check)
    {
        var d = ConfigValidator.GetDefaultConfig().Hotkeys;
        check(string.Join("", d.Slots) == "123456" && d.InventorySmartCast && d.SmartCastKeys == HotkeySettings.AllLetters &&
            d.SmartCastDelayMs == 8 && d.ValidationError == null, "hotkey defaults reproduce the previous fixed behaviour");
        byte[] expected = [0x67, 0x68, 0x64, 0x65, 0x61, 0x62];
        check(Enumerable.Range(0, 6).All(i => KeyboardHookManager.MapInventoryKey(d, 0x31 + i) == expected[i]) &&
            KeyboardHookManager.MapInventoryKey(d, 0x37) == 0, "default inventory keys 1-6 map to numpad 7,8,4,5,1,2");
        var custom = d.Copy(); custom.Slot1 = "q"; custom.Slot6 = "F2";
        check(KeyboardHookManager.MapInventoryKey(custom, 'Q') == 0x67 && KeyboardHookManager.MapInventoryKey(custom, 0x71) == 0x62 &&
            KeyboardHookManager.MapInventoryKey(custom, 0x31) == 0 && custom.ValidationError == null, "custom letter and function keys remap slots");
        check(d.Slot1 == "1", "copy is independent");
        custom.SmartCastKeys = "qwer";
        check(KeyboardHookManager.IsSmartCastKey(custom, 'W') && !KeyboardHookManager.IsSmartCastKey(custom, 'A') &&
            !KeyboardHookManager.IsSmartCastKey(custom, 0x31), "smart cast only fires for configured letters");
        foreach (var bad in new[] { "", "Ctrl", "F13", "F0", "!" }) { var s = d.Copy(); s.Slot3 = bad; check(s.ValidationError != null, "invalid slot key rejected"); }
        var dup = d.Copy(); dup.Slot2 = "1";
        check(dup.ValidationError != null && !ConfigValidator.ValidateConfig(WithHotkeys(dup)).IsValid && ConfigValidator.ValidateConfig(WithHotkeys(d.Copy())).IsValid, "duplicate slot keys rejected");
        var s2 = d.Copy(); s2.SmartCastKeys = "Q1"; check(s2.ValidationError != null, "non-letter smart cast keys rejected");
        s2 = d.Copy(); s2.SmartCastDelayMs = 101; check(s2.ValidationError != null, "delay above 100 ms rejected");
        s2.SmartCastDelayMs = 0; check(s2.ValidationError == null, "zero delay accepted");
        string dir = Path.Combine(fixture, "hotkeys"); Directory.CreateDirectory(dir);
        string path = Path.Combine(dir, "config.json");
        var service = new ConfigService(new NullLogger(), path);
        var config = ConfigValidator.GetDefaultConfig(); config.Hotkeys.Slot1 = "Z"; config.Hotkeys.SmartCastDelayMs = 20;
        service.SaveConfigAsync(config).GetAwaiter().GetResult();
        var loaded = service.LoadConfigAsync().GetAwaiter().GetResult();
        check(loaded.Hotkeys.Slot1 == "Z" && loaded.Hotkeys.SmartCastDelayMs == 20 && !File.ReadAllText(path).Contains("Slots"), "hotkey settings round trip");
        var old = System.Text.Json.Nodes.JsonNode.Parse(File.ReadAllText(path))!.AsObject(); old.Remove("Hotkeys");
        File.WriteAllText(path, old.ToJsonString());
        check(service.LoadConfigAsync().GetAwaiter().GetResult().Hotkeys.Slot1 == "1", "configs without Hotkeys load defaults");
        check(KeyboardHookManager.InGameMarkerName(1234) == "Local\\War3LauncherInGameSmartCast_1234", "launcher and dllloader agree on the in-game marker name");
    }
    private static AppConfig WithHotkeys(HotkeySettings h) { var c = ConfigValidator.GetDefaultConfig(); c.Hotkeys = h; return c; }
    private sealed class NullLogger : war3launcherWPF.Services.Interfaces.ILogger
    {
        public void LogInformation(string message) { }
        public void LogWarning(string message) { }
        public void LogError(string message, Exception? exception = null) { }
        public void LogDebug(string message) { }
    }
}

