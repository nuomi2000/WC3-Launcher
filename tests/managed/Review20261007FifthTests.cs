using System.IO;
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

internal static class Review20261007FifthTests
{
    // Derive old-schema cases from captured WPF output; these F5/F6 variants are not historical captures.
    private static JsonObject Source(string key, bool missing = true)
    {
        var node = JsonNode.Parse(File.ReadAllText(Path.Combine(AppContext.BaseDirectory, "fixtures", "legacy-hotkeys", "F01.json")))!.AsObject();
        node["Hotkeys"]!["Slot1"] = key;
        node["Hotkeys"]!["InventorySmartCast"] = false; node["Hotkeys"]!["SmartCastDelayMs"] = 20;
        if (missing) node.Remove("MapReveal");
        else { node["MapReveal"]!["ToggleKey"] = "F8"; node["MapReveal"]!["FogKey"] = "F9"; }
        return node;
    }
    private const string SafeIni = "[NeoN]\nToggleMaphackHotkey=119\nToggleFogHotkey=120\nIncreaseDistanceHotkey=187\nDecreaseDistanceHotkey=189\n[Maphack]\nClickableUnits=false\nEnemyPings=false\nEnableTrade=true\nDotaAHBypass=false\n";
    private static string Setup(string root, JsonObject node, string? ini = SafeIni)
    {
        Directory.CreateDirectory(Path.Combine(root, "Mods"));
        if (ini != null) File.WriteAllText(Path.Combine(root, "Mods", "Soda.ini"), ini);
        string path = Path.Combine(root, "config.json"); File.WriteAllText(path, node.ToJsonString()); return path;
    }
    private static AppConfig Expected(JsonObject node, string slot)
    {
        var result = JsonSerializer.Deserialize<AppConfig>(node.ToJsonString())!;
        result.Hotkeys.Slot1 = slot;
        result.MapReveal = new MapRevealSettings { ToggleKey = "F8", FogKey = "F9", ClickableUnits = false, EnemyPings = false, DotaAHBypass = false };
        return result;
    }
    private static bool Same(AppConfig left, AppConfig right) => JsonNode.DeepEquals(JsonSerializer.SerializeToNode(left), JsonSerializer.SerializeToNode(right));
    public static void Run(string fixture, Action<bool, string> check)
    {
        foreach (string key in new[] { "F+5", "F05", "F+6", "F5" }) foreach (bool locked in new[] { false, true })
        {
            string root = Path.Combine(fixture, "fifth-import-" + key + locked); var node = Source(key);
            string path = Setup(root, node), ini = Path.Combine(root, "Mods", "Soda.ini");
            byte[] before = File.ReadAllBytes(path), iniBefore = File.ReadAllBytes(ini);
            var expected = Expected(node, key == "F+6" ? "F6" : "F5"); var service = new ConfigService(new Log(), path); AppConfig loaded;
            using (var held = locked ? new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read) : null)
            {
                loaded = service.LoadConfigAsync().GetAwaiter().GetResult();
                check(Same(expected, loaded) && ConfigValidator.ValidateConfig(loaded).IsValid,
                    $"Oct7 fifth import resolves actual F8/F9 before preserving all inventory keys and other choices: {key}, lock={locked}");
                check(service.LastCorruptConfigCopy == null && (service.LastMigrationSaveWarning != null) == locked,
                    $"Oct7 fifth usable imported config has only a deferred-storage warning when locked: {key}, lock={locked}");
                check(locked ? before.SequenceEqual(File.ReadAllBytes(path)) : Same(expected, JsonSerializer.Deserialize<AppConfig>(File.ReadAllBytes(path))!),
                    $"Oct7 fifth automatic migration persists actual keys or preserves locked original bytes: {key}, lock={locked}");
                byte[] once = File.ReadAllBytes(path);
                check(Same(expected, service.LoadConfigAsync().GetAwaiter().GetResult()) && once.SequenceEqual(File.ReadAllBytes(path)),
                    $"Oct7 fifth repeated load remains stable with imported keys and cache: {key}, lock={locked}");
            }
            service.SaveConfigAsync(loaded).GetAwaiter().GetResult();
            check(Same(expected, new ConfigService(new Log(), path).LoadConfigAsync().GetAwaiter().GetResult()) && service.LastMigrationSaveWarning == null,
                $"Oct7 fifth save after unlock and fresh reload retain the whole resolved config: {key}, lock={locked}");
            check(iniBefore.SequenceEqual(File.ReadAllBytes(ini)) && Directory.GetFiles(Path.Combine(root, "Backups"), "config.backup.*.json").Any(p => before.SequenceEqual(File.ReadAllBytes(p))),
                $"Oct7 fifth migration keeps legacy INI and exact original JSON backup: {key}, lock={locked}");
        }
        foreach (string kind in new[] { "explicit-safe", "explicit-conflict", "absent-ini", "bad-ini", "conflicting-ini", "canonical-conflict", "invalid-name" })
        {
            bool explicitMap = kind.StartsWith("explicit") || kind == "canonical-conflict";
            var node = Source(kind == "canonical-conflict" ? "F5" : "F+5", !explicitMap);
            if (kind is "explicit-conflict" or "canonical-conflict") { node["MapReveal"]!["ToggleKey"] = "F5"; node["MapReveal"]!["FogKey"] = "F6"; }
            if (kind == "invalid-name") node["Name"] = "";
            string? ini = kind switch { "absent-ini" => null, "bad-ini" => SafeIni.Replace("ClickableUnits=false", "ClickableUnits=invalid"), "conflicting-ini" => SafeIni.Replace("ToggleMaphackHotkey=119", "ToggleMaphackHotkey=116"), _ => SafeIni };
            string root = Path.Combine(fixture, "fifth-control-" + kind), path = Setup(root, node, ini); byte[] original = File.ReadAllBytes(path);
            var log = new Log(); var service = new ConfigService(log, path); var loaded = service.LoadConfigAsync().GetAwaiter().GetResult();
            if(kind=="canonical-conflict")
            {
                bool rejected=false;try{service.SaveConfigAsync(loaded).GetAwaiter().GetResult();}catch(ArgumentException){rejected=true;}
                check(service.LastCorruptConfigCopy==null&&Same(JsonSerializer.Deserialize<AppConfig>(node.ToJsonString())!,loaded)&&beforeUnchanged()&&rejected,
                    "saved canonical collision preserves preferences and original JSON while new saves remain rejected");
                continue;
            }
            if (kind == "invalid-name")
            {
                check(service.LastCorruptConfigCopy != null && beforeUnchanged() && loaded.Name == ConfigValidator.GetDefaultConfig().Name,
                    "Oct7 fifth unrelated invalid fields still reject before automatic persistence: " + kind);
                continue;
            }
            var expected = JsonSerializer.Deserialize<AppConfig>(node.ToJsonString())!; expected.Hotkeys.Slot1 = kind == "explicit-safe" ? "F5" : "1";
            // Missing map defaults are now reconciled locally when legacy import is unavailable.
            if (kind is "absent-ini" or "bad-ini" or "conflicting-ini") {
                expected.Hotkeys.Slot1 = "F5"; expected.MapReveal.ToggleKey = "F1";
            }
            check(Same(expected, loaded) && ConfigValidator.ValidateConfig(loaded).IsValid && service.LastCorruptConfigCopy == null,
                "Oct7 fifth explicit/genuine conflicts remain strict and missing defaults preserve valid inventory keys: " + kind);
            check((kind is "bad-ini" or "conflicting-ini") == log.Warnings.Any(s => s.Contains("Soda.ini")),
                "Oct7 fifth only invalid or conflicting legacy INI is skipped with its own warning: " + kind);
            check(Same(expected, JsonSerializer.Deserialize<AppConfig>(File.ReadAllBytes(path))!), "Oct7 fifth control commits only the validated final configuration: " + kind);
            bool beforeUnchanged() => original.SequenceEqual(File.ReadAllBytes(path));
        }
        string strictRoot = Path.Combine(fixture, "fifth-strict-save"), strictPath = Setup(strictRoot, Source("F+5"));
        var strict = new ConfigService(new Log(), strictPath); var valid = strict.LoadConfigAsync().GetAwaiter().GetResult(); byte[] saved = File.ReadAllBytes(strictPath);
        foreach (string key in new[] { "F+5", "F05" })
        {
            valid.Hotkeys.Slot1 = key; bool rejected = false;
            try { strict.SaveConfigAsync(valid).GetAwaiter().GetResult(); } catch (ArgumentException) { rejected = true; }
            check(rejected && saved.SequenceEqual(File.ReadAllBytes(strictPath)), "Oct7 fifth normal save still rejects new noncanonical input without overwriting: " + key);
        }
    }
    public static void Ui(string fixture, Action<bool, string> check)
    {
        bool ownsApp = Application.Current == null; var app = Application.Current ?? new Application { ShutdownMode = ShutdownMode.OnExplicitShutdown };
        var prior = SynchronizationContext.Current; SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext(app.Dispatcher));
        var timer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(20) };
        timer.Tick += (_, _) => { foreach (Window window in app.Windows.Cast<Window>().ToArray()) window.Close(); }; timer.Start();
        try {
            foreach (string key in new[] { "F+5", "F+6" }) foreach (bool locked in new[] { false, true }) {
                string root = Path.Combine(fixture, "fifth-ui-" + key + locked); var node = Source(key); string path = Setup(root, node);
                var expected = Expected(node, key == "F+5" ? "F5" : "F6"); byte[] original = File.ReadAllBytes(path); var log = new Log(); var service = new ConfigService(log, path);
                var model = new MainViewModel(new NoVpn(), service, new WarcraftService(log, "Software/WC3-FifthFixture-Unused"), log, root);
                using (var held = locked ? new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read) : null) {
                    Pump(model.Initialization, app); var page = new HotkeySettingsPage { DataContext = model };
                    Pump(app.Dispatcher.InvokeAsync(() => { }, DispatcherPriority.ContextIdle).Task, app);
                    var box = Nodes(page).OfType<TextBox>().Single(b => AutomationProperties.GetName(b) == "物品欄左上按鍵");
                    check(box.Text == expected.Hotkeys.Slot1 && model.UserName == "ExistingUser" && model.InvEnabled && model.SkillEnabled && !model.PlatformPlayerNameEnabled,
                        $"Oct7 fifth actual WPF initialization displays imported-safe key and original feature choices: {key}, lock={locked}");
                    check(service.LastCorruptConfigCopy == null && (!locked || original.SequenceEqual(File.ReadAllBytes(path))),
                        $"Oct7 fifth actual WPF locked migration keeps source bytes and does not show corrupt fallback: {key}, lock={locked}");
                }
                Pump(model.SaveConfigAsync(), app);
                check(Same(expected, JsonSerializer.Deserialize<AppConfig>(File.ReadAllBytes(path))!),
                    $"Oct7 fifth ordinary UI save retains imported settings and all six inventory keys: {key}, lock={locked}");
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
        public List<string> Warnings { get; } = [];
        public void LogInformation(string message) { } public void LogWarning(string message) => Warnings.Add(message);
        public void LogError(string message, Exception? error = null) { } public void LogDebug(string message) { }
    }
    private sealed class NoVpn : IRadminService
    {
        public Task<RadminStatus> GetStatusAsync() => Task.FromResult(new RadminStatus { StatusText = "fixture", ButtonText = "fixture" });
        public Task StartAsync() => Task.CompletedTask; public Task StopAsync() => Task.CompletedTask;
    }
}
