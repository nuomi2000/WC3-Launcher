using System.IO;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Threading;
using war3launcherWPF;
using war3launcherWPF.Config;
using war3launcherWPF.Services;
using war3launcherWPF.Services.Interfaces;
using war3launcherWPF.ViewModels;

internal static class Review20261007SixthTests
{
    // Old-schema variants derive from a captured WPF save; these are not historical F5/F6 captures.
    private static JsonObject Source(string key = "F5")
    {
        var node = JsonNode.Parse(File.ReadAllText(Path.Combine(AppContext.BaseDirectory, "fixtures", "legacy-hotkeys", "F01.json")))!.AsObject();
        node.Remove("MapReveal"); node["Hotkeys"]!["Slot1"] = key;
        node["Hotkeys"]!["InventorySmartCast"] = false; node["Hotkeys"]!["SmartCastDelayMs"] = 20;
        return node;
    }
    private const string SafeIni = "[NeoN]\nToggleMaphackHotkey=119\nToggleFogHotkey=120\nIncreaseDistanceHotkey=187\nDecreaseDistanceHotkey=189\n[Maphack]\nClickableUnits=false\nEnemyPings=false\nEnableTrade=true\nDotaAHBypass=false\n";
    private static byte[]? Ini(string kind) => kind switch {
        "absent" => null, "empty" => [], "bad-encoding" => [0xEF, 0xBB, 0xBF, 0xFF],
        "safe" => Encoding.UTF8.GetBytes(SafeIni),
        "bad-key" => Encoding.UTF8.GetBytes(SafeIni.Replace("ToggleFogHotkey=120", "ToggleFogHotkey=invalid")),
        "duplicate" => Encoding.UTF8.GetBytes(SafeIni + "ClickableUnits=true\n"),
        "conflicting" => Encoding.UTF8.GetBytes(SafeIni.Replace("ToggleMaphackHotkey=119", "ToggleMaphackHotkey=116")),
        _ => Encoding.UTF8.GetBytes(SafeIni.Replace("ClickableUnits=false", "ClickableUnits=invalid"))
    };
    private static string Setup(string root, JsonObject node, string kind)
    {
        Directory.CreateDirectory(Path.Combine(root, "Mods"));
        if (Ini(kind) is byte[] bytes) File.WriteAllBytes(Path.Combine(root, "Mods", "Soda.ini"), bytes);
        string path = Path.Combine(root, "config.json"); File.WriteAllText(path, node.ToJsonString()); return path;
    }
    private static AppConfig Expected(JsonObject node)
    {
        var result = JsonSerializer.Deserialize<AppConfig>(node.ToJsonString())!;
        if (result.Hotkeys.Slot1 == "F+5") result.Hotkeys.Slot1 = "F5";
        if (result.Hotkeys.Slot1 == "F+6") result.Hotkeys.Slot1 = "F6";
        return result;
    }
    private static bool OtherSettingsSame(AppConfig expected, AppConfig actual)
    {
        var a = JsonSerializer.SerializeToNode(expected)!.AsObject(); a.Remove("MapReveal");
        var b = JsonSerializer.SerializeToNode(actual)!.AsObject(); b.Remove("MapReveal"); return JsonNode.DeepEquals(a, b);
    }
    private static bool Same(AppConfig a, AppConfig b) => JsonNode.DeepEquals(JsonSerializer.SerializeToNode(a), JsonSerializer.SerializeToNode(b));
    private static bool OriginalBackedUp(string root, byte[] before) => Directory.GetFiles(Path.Combine(root, "Backups"), "config.backup.*.json").Any(p => before.SequenceEqual(File.ReadAllBytes(p)));
    public static void Run(string fixture, Action<bool, string> check)
    {
        foreach (string key in new[] { "F5", "F6", "F+5", "F+6" }) foreach (bool locked in new[] { false, true })
            Recovery(Path.Combine(fixture, "sixth-recovery-" + key + locked), Source(key), "bad-bool", locked, check);
        foreach (string kind in new[] { "bad-key", "duplicate", "bad-encoding", "empty", "absent", "conflicting" })
            Recovery(Path.Combine(fixture, "sixth-ini-" + kind), Source(), kind, false, check);
        foreach (string kind in new[] { "both", "six-functions", "ascii-whitespace" }) {
            var node = Source();
            if (kind == "both") node["Hotkeys"]!["Slot2"] = "F6";
            if (kind == "six-functions") {
                for (int i = 1; i <= 6; i++) node["Hotkeys"]!["Slot" + i] = "F" + i;
                node["FullScreenSwitcher"] = true; node["Fullscreen"]!["Shortcut"] = "F11";
            }
            if (kind == "ascii-whitespace") node["Hotkeys"]!["Slot1"] = " \tf5\r\n";
            Recovery(Path.Combine(fixture, "sixth-layout-" + kind), node, "bad-bool", false, check);
        }
        foreach (string kind in new[] { "readonly", "blocked-backups" }) {
            string root = Path.Combine(fixture, "sixth-storage-" + kind), path = Setup(root, Source(), "bad-bool"); byte[] before = File.ReadAllBytes(path);
            if (kind == "readonly") File.SetAttributes(path, FileAttributes.ReadOnly); else File.WriteAllText(Path.Combine(root, "Backups"), "fixture blocker");
            var service = new ConfigService(new Log(), path); AppConfig loaded;
            try {
                loaded = service.LoadConfigAsync().GetAwaiter().GetResult();
                check(OtherSettingsSame(Expected(Source()), loaded) && ConfigValidator.ValidateConfig(loaded).IsValid && service.LastCorruptConfigCopy == null,
                    "Oct7 sixth fallback repair remains usable when storage fails: " + kind);
                check(service.LastMigrationSaveWarning != null && before.SequenceEqual(File.ReadAllBytes(path)) && Same(loaded, service.LoadConfigAsync().GetAwaiter().GetResult()),
                    "Oct7 sixth blocked automatic write preserves original bytes and stable loaded choices: " + kind);
            } finally {
                if (kind == "readonly") {
                    File.SetAttributes(path, FileAttributes.Normal);
                    // File.Copy preserves the readonly flag on this fixture's failed-save
                    // backup. Clear it only here so disposal can remove our temporary data.
                    foreach (string backup in Directory.GetFiles(Path.Combine(root, "Backups"), "config.backup.*.json"))
                        File.SetAttributes(backup, File.GetAttributes(backup) & ~FileAttributes.ReadOnly);
                } else File.Delete(Path.Combine(root, "Backups"));
            }
            service.SaveConfigAsync(loaded).GetAwaiter().GetResult();
            check(Same(loaded, new ConfigService(new Log(), path).LoadConfigAsync().GetAwaiter().GetResult()) && service.LastMigrationSaveWarning == null && OriginalBackedUp(root, before),
                "Oct7 sixth storage retry persists repair with exact original backup: " + kind);
        }
        Controls(fixture, check);
    }
    private static void Recovery(string root, JsonObject node, string kind, bool locked, Action<bool, string> check)
    {
        string path = Setup(root, node, kind); byte[] before = File.ReadAllBytes(path); var expected = Expected(node);
        var log = new Log(); var service = new ConfigService(log, path); AppConfig loaded; string label = Path.GetFileName(root);
        using (var held = locked ? new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read) : null) {
            loaded = service.LoadConfigAsync().GetAwaiter().GetResult();
            check(OtherSettingsSame(expected, loaded) && ConfigValidator.ValidateConfig(loaded).IsValid,
                "Oct7 sixth failed missing-block import preserves every saved non-map setting and all inventory keys: " + label);
            check(service.LastCorruptConfigCopy == null && (service.LastMigrationSaveWarning != null) == locked,
                "Oct7 sixth rejected legacy INI never marks otherwise usable source corrupt: " + label);
            var map = JsonSerializer.SerializeToNode(loaded.MapReveal)!.AsObject(); map.Remove("ToggleKey"); map.Remove("FogKey");
            var defaults = JsonSerializer.SerializeToNode(new MapRevealSettings())!.AsObject(); defaults.Remove("ToggleKey"); defaults.Remove("FogKey");
            check(JsonNode.DeepEquals(map, defaults) && loaded.MapReveal.HotkeyConflict(loaded.MapHack, loaded.Inv, loaded.Hotkeys, loaded.FullScreenSwitcher, loaded.Fullscreen) == null,
                "Oct7 sixth repair changes only conflicting unsaved default map keys, never partial invalid INI values: " + label);
            byte[] once = File.ReadAllBytes(path);
            check(Same(loaded, service.LoadConfigAsync().GetAwaiter().GetResult()) && once.SequenceEqual(File.ReadAllBytes(path)) && (!locked || before.SequenceEqual(once)),
                "Oct7 sixth repeated load/cache and locked original bytes remain stable: " + label);
        }
        service.SaveConfigAsync(loaded).GetAwaiter().GetResult();
        check(Same(loaded, new ConfigService(new Log(), path).LoadConfigAsync().GetAwaiter().GetResult()) && OriginalBackedUp(root, before),
            "Oct7 sixth ordinary save/reload keeps repair and exact original JSON backup: " + label);
        check(Ini(kind) is not byte[] originalIni || originalIni.SequenceEqual(File.ReadAllBytes(Path.Combine(root, "Mods", "Soda.ini"))),
            "Oct7 sixth legacy source INI is preserved byte-for-byte: " + label);
    }
    private static void Controls(string fixture, Action<bool, string> check)
    {
        foreach (string kind in new[] { "valid-import", "explicit-safe", "map-disabled", "inventory-disabled", "no-conflict" }) {
            var node = Source(kind == "no-conflict" ? "F7" : "F5");
            if (kind == "explicit-safe") node["MapReveal"] = JsonSerializer.SerializeToNode(new MapRevealSettings { ToggleKey = "F8", FogKey = "F9", ClickableUnits = false });
            if (kind == "map-disabled") node["MapHack"] = false;
            if (kind == "inventory-disabled") node["Inv"] = false;
            string root = Path.Combine(fixture, "sixth-positive-" + kind), path = Setup(root, node, kind == "valid-import" ? "safe" : "bad-bool"); byte[] before = File.ReadAllBytes(path);
            var service = new ConfigService(new Log(), path); var loaded = service.LoadConfigAsync().GetAwaiter().GetResult();
            check(OtherSettingsSame(Expected(node), loaded) && service.LastCorruptConfigCopy == null && ConfigValidator.ValidateConfig(loaded).IsValid,
                "Oct7 sixth supported positive controls preserve settings: " + kind);
            check(kind == "valid-import" ? loaded.MapReveal.ToggleKey == "F8" && loaded.MapReveal.FogKey == "F9" && !loaded.MapReveal.ClickableUnits :
                before.SequenceEqual(File.ReadAllBytes(path)) && loaded.MapReveal.ToggleKey == (kind == "explicit-safe" ? "F8" : "F5"),
                "Oct7 sixth successful import and explicit/disabled/nonconflicting settings avoid unnecessary repair: " + kind);
        }
        foreach (string kind in new[] { "explicit-map-conflict", "fullscreen-conflict", "null-map", "invalid-name" }) {
            var node = Source(kind == "fullscreen-conflict" ? "F11" : "F5");
            if (kind == "explicit-map-conflict") node["MapReveal"] = JsonSerializer.SerializeToNode(new MapRevealSettings());
            if (kind == "fullscreen-conflict") { node["FullScreenSwitcher"] = true; node["Fullscreen"]!["Shortcut"] = "F11"; }
            if (kind == "null-map") node["MapReveal"] = null;
            if (kind == "invalid-name") node["Name"] = "";
            string root = Path.Combine(fixture, "sixth-negative-" + kind), path = Setup(root, node, "bad-bool"); byte[] before = File.ReadAllBytes(path);
            var service = new ConfigService(new Log(), path); var loaded = service.LoadConfigAsync().GetAwaiter().GetResult();
            if(kind is "explicit-map-conflict" or "fullscreen-conflict") {
                bool rejected=false;try{service.SaveConfigAsync(loaded).GetAwaiter().GetResult();}catch(ArgumentException){rejected=true;}
                check(service.LastCorruptConfigCopy==null&&Same(Expected(node),loaded)&&before.SequenceEqual(File.ReadAllBytes(path))&&rejected,
                    "saved cross-feature collision preserves all preferences without automatic writes and remains rejected on save: "+kind);
                continue;
            }
            check(service.LastCorruptConfigCopy != null && loaded.Name == ConfigValidator.GetDefaultConfig().Name && before.SequenceEqual(File.ReadAllBytes(path)),
                "Oct7 sixth genuine saved conflicts and other invalid JSON still reject without automatic writes: " + kind);
        }
        string strictRoot = Path.Combine(fixture, "sixth-strict-save"), strictPath = Setup(strictRoot, Source(), "bad-bool");
        var strict = new ConfigService(new Log(), strictPath); var usable = strict.LoadConfigAsync().GetAwaiter().GetResult(); byte[] saved = File.ReadAllBytes(strictPath);
        foreach (string kind in new[] { "new-format", "new-conflict" }) {
            var invalid = JsonSerializer.Deserialize<AppConfig>(JsonSerializer.Serialize(usable))!;
            if (kind == "new-format") invalid.Hotkeys.Slot1 = "F+5"; else invalid.MapReveal.ToggleKey = "F5";
            bool rejected = false; try { strict.SaveConfigAsync(invalid).GetAwaiter().GetResult(); } catch (ArgumentException) { rejected = true; }
            check(rejected && saved.SequenceEqual(File.ReadAllBytes(strictPath)), "Oct7 sixth local default repair never relaxes strict normal-save validation: " + kind);
        }
    }
    public static void Ui(string fixture, Action<bool, string> check)
    {
        bool ownsApp = Application.Current == null; var app = Application.Current ?? new Application { ShutdownMode = ShutdownMode.OnExplicitShutdown };
        var prior = SynchronizationContext.Current; SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext(app.Dispatcher));
        var timer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(20) };
        timer.Tick += (_, _) => { foreach (Window window in app.Windows.Cast<Window>().ToArray()) window.Close(); }; timer.Start();
        try {
            foreach (string key in new[] { "F5", "F6" }) foreach (bool locked in new[] { false, true }) {
                var node = Source(key); string root = Path.Combine(fixture, "sixth-ui-" + key + locked), path = Setup(root, node, "bad-bool"); byte[] before = File.ReadAllBytes(path);
                var log = new Log(); var service = new ConfigService(log, path); MainViewModel model; TextBox box;
                using (var held = locked ? new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read) : null) {
                    model = new MainViewModel(new NoVpn(), service, new FixtureWarcraft(root), log, root); Pump(model.Initialization, app);
                    var page = new HotkeySettingsPage { DataContext = model }; Pump(app.Dispatcher.InvokeAsync(() => { }, DispatcherPriority.ContextIdle).Task, app);
                    box = Nodes(page).OfType<TextBox>().Single(b => AutomationProperties.GetName(b) == "物品欄左上按鍵");
                    check(model.UserName == "ExistingUser" && model.InvEnabled && model.SkillEnabled && model.MapHackEnabled && !model.PlatformPlayerNameEnabled && box.Text == key,
                        $"Oct7 sixth actual WPF rejected INI retains player, switches and bound inventory key: {key}, lock={locked}");
                    check(service.LastCorruptConfigCopy == null && (!locked || before.SequenceEqual(File.ReadAllBytes(path))),
                        $"Oct7 sixth actual WPF shows usable settings instead of corrupt fallback, locked source unchanged: {key}, lock={locked}");
                }
                Pump(model.SaveConfigAsync(), app);
                check(OtherSettingsSame(Expected(node), JsonSerializer.Deserialize<AppConfig>(File.ReadAllBytes(path))!) && OriginalBackedUp(root, before),
                    $"Oct7 sixth actual ordinary UI save preserves choices and original backup: {key}, lock={locked}");
                byte[] valid = File.ReadAllBytes(path); box.Text = "F+5"; box.GetBindingExpression(TextBox.TextProperty)!.UpdateSource(); Pump(model.SaveConfigAsync(), app);
                check(valid.SequenceEqual(File.ReadAllBytes(path)), $"Oct7 sixth UI still rejects new noncanonical key without writing: {key}, lock={locked}");
            }
        } finally { timer.Stop(); SynchronizationContext.SetSynchronizationContext(prior); if (ownsApp) app.Shutdown(); }
    }
    private static IEnumerable<DependencyObject> Nodes(DependencyObject parent)
    {
        yield return parent;
        foreach (object child in LogicalTreeHelper.GetChildren(parent)) if (child is DependencyObject node) foreach (var item in Nodes(node)) yield return item;
    }
    private static void Pump(Task task, Application app)
    {
        if (!task.IsCompleted) { var frame = new DispatcherFrame(); task.ContinueWith(_ => app.Dispatcher.BeginInvoke(new Action(() => frame.Continue = false)), TaskScheduler.Default); Dispatcher.PushFrame(frame); }
        task.GetAwaiter().GetResult();
    }
    private sealed class Log : ILogger
    {
        public void LogInformation(string message) { } public void LogWarning(string message) { }
        public void LogError(string message, Exception? error = null) { } public void LogDebug(string message) { }
    }
    private sealed class NoVpn : IRadminService
    {
        public Task<RadminStatus> GetStatusAsync() => Task.FromResult(new RadminStatus { StatusText = "fixture", ButtonText = "fixture" });
        public Task StartAsync() => Task.CompletedTask; public Task StopAsync() => Task.CompletedTask;
    }
    private sealed class FixtureWarcraft(string root) : IWarcraftService
    {
        public Task<string> GetInstallPathAsync() => Task.FromResult(root);
        public Task UpdateRegistryAsync(string path, string name) => throw new NotSupportedException();
        public Task UpdateEverConfigAsync(string path, string mode, string? name = null) => throw new NotSupportedException();
        public Task RestoreConfigAsync(string path) => throw new NotSupportedException();
        public Task StartProcessAsync(string path, string file, string args) => throw new NotSupportedException();
        public Task CopyFontFilesAsync(string source, string destination, string font) => throw new NotSupportedException();
    }
}
