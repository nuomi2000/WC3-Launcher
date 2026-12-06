using System.IO;
using System.Reflection;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Threading;
using Microsoft.VisualBasic.FileIO;
using war3launcherWPF;
using war3launcherWPF.Config;
using war3launcherWPF.Services;
using war3launcherWPF.Services.Interfaces;
using war3launcherWPF.ViewModels;

internal static class Review20261007FourthTests
{
    private static string Legacy(string key) => Path.Combine(AppContext.BaseDirectory, "fixtures", "legacy-hotkeys", key + ".json");
    private static bool OtherSettingsMatch(AppConfig left, AppConfig right)
    {
        var a = JsonSerializer.SerializeToNode(left)!.AsObject(); a.Remove("Hotkeys");
        var b = JsonSerializer.SerializeToNode(right)!.AsObject(); b.Remove("Hotkeys");
        return JsonNode.DeepEquals(a, b);
    }
    private static string CopyLegacy(string root, string key)
    {
        Directory.CreateDirectory(root); string path = Path.Combine(root, "config.json");
        File.Copy(Legacy(key), path); return path;
    }
    public static void Run(string fixture, Action<bool, string> check)
    {
        foreach (string key in new[] { "F1", "F01", "F+1" }) foreach (bool locked in new[] { false, true })
        {
            string root = Path.Combine(fixture, "fourth-hotkeys-" + key + locked), path = CopyLegacy(root, key);
            byte[] before = File.ReadAllBytes(path); var source = JsonSerializer.Deserialize<AppConfig>(before)!;
            var service = new ConfigService(new Log(), path); bool migrated = key != "F1"; AppConfig loaded;
            using (var held = locked ? new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read) : null)
            {
                loaded = service.LoadConfigAsync().GetAwaiter().GetResult();
                check(OtherSettingsMatch(source, loaded) && loaded.Hotkeys.Slot1 == "F1" && loaded.Hotkeys.ValidationError == null,
                    $"Oct7 fourth prior actual WPF output preserves every other setting: {key}, lock={locked}");
                check(service.LastCorruptConfigCopy == null && (service.LastMigrationSaveWarning != null) == (locked && migrated),
                    $"Oct7 fourth hotkey upgrade uses migration warning rather than corrupt fallback: {key}, lock={locked}");
                if (locked || !migrated) check(before.SequenceEqual(File.ReadAllBytes(path)),
                    $"Oct7 fourth blocked or unnecessary migration leaves original bytes intact: {key}, lock={locked}");
                else check(JsonSerializer.Deserialize<AppConfig>(File.ReadAllBytes(path))!.Hotkeys.Slot1 == "F1" &&
                    Directory.GetFiles(Path.Combine(root, "Backups"), "config.backup.*.json").Any(p => before.SequenceEqual(File.ReadAllBytes(p))),
                    "Oct7 fourth migration commits canonical keys with original byte backup: " + key);
                byte[] once = File.ReadAllBytes(path);
                var again = service.LoadConfigAsync().GetAwaiter().GetResult();
                check(OtherSettingsMatch(source, again) && again.Hotkeys.Slot1 == "F1" && once.SequenceEqual(File.ReadAllBytes(path)),
                    $"Oct7 fourth repeated load is stable and never resets choices: {key}, lock={locked}");
            }
            service.SaveConfigAsync(loaded).GetAwaiter().GetResult();
            var saved = new ConfigService(new Log(), path).LoadConfigAsync().GetAwaiter().GetResult();
            check(OtherSettingsMatch(source, saved) && saved.Hotkeys.Slot1 == "F1" && service.LastMigrationSaveWarning == null,
                $"Oct7 fourth ordinary save and fresh reload retain original choices: {key}, lock={locked}");
        }
        foreach (string kind in new[] { "whitespace", "unknown", "duplicate", "conflict", "cast", "null" })
        {
            var source = JsonSerializer.Deserialize<AppConfig>(File.ReadAllBytes(Legacy("F1")))!;
            source.Hotkeys.InventorySmartCast = false; source.Hotkeys.SmartCastDelayMs = 20;
            switch (kind) {
                case "whitespace": source.Hotkeys.Slot1 = "\u00A0f+1\u00A0"; break;
                case "unknown": source.Hotkeys.Slot1 = "Ctrl"; break;
                case "duplicate": source.Hotkeys.Slot1 = "F01"; source.Hotkeys.Slot2 = "F1"; break;
                case "conflict": source.Hotkeys.Slot1 = "F+5"; break;
                case "cast": source.Hotkeys.SmartCastKeys = "!"; break;
                case "null": source.Hotkeys = null!; break;
            }
            string root = Path.Combine(fixture, "fourth-repair-" + kind); Directory.CreateDirectory(root);
            string path = Path.Combine(root, "config.json"); File.WriteAllText(path, JsonSerializer.Serialize(source));
            var service = new ConfigService(new Log(), path); var loaded = service.LoadConfigAsync().GetAwaiter().GetResult();
            check(OtherSettingsMatch(source, loaded) && ConfigValidator.ValidateConfig(loaded).IsValid && service.LastCorruptConfigCopy == null,
                "Oct7 fourth unsafe hotkey repair affects only hotkeys and avoids conflicts: " + kind);
            if (kind != "null") check(!loaded.Hotkeys.InventorySmartCast && loaded.Hotkeys.SmartCastDelayMs == 20,
                "Oct7 fourth hotkey repair preserves valid behavior and delay: " + kind);
        }
        foreach (string bad in new[] { "{broken", File.ReadAllText(Legacy("F01")).Replace("ExistingUser", "") })
        {
            string root = Path.Combine(fixture, "fourth-invalid-" + Guid.NewGuid().ToString("N")); Directory.CreateDirectory(root);
            string path = Path.Combine(root, "config.json"); File.WriteAllText(path, bad);
            var service = new ConfigService(new Log(), path); var loaded = service.LoadConfigAsync().GetAwaiter().GetResult();
            check(service.LastCorruptConfigCopy != null && loaded.Name == ConfigValidator.GetDefaultConfig().Name && File.ReadAllText(path) == bad,
                "Oct7 fourth unrelated invalid settings retain original corrupt preservation and fallback");
        }
        Catalog(fixture, check);
    }
    private static void Catalog(string fixture, Action<bool, string> check)
    {
        string root = Path.Combine(fixture, "fourth-map-catalog"), maps = Path.Combine(root, "Maps", "nested"); Directory.CreateDirectory(maps);
        string first = Path.Combine(maps, "expansion.w3x"); MapArchiveEditor.CreateArchive(first);
        var producer = typeof(Review20261007ThirdTests).GetMethod("MapInfo", BindingFlags.Static | BindingFlags.NonPublic)!;
        using (var editor = new MapArchiveEditor(first) { ReadOnly = false })
            editor.WriteEntry("war3map.w3i", (byte[])producer.Invoke(null, ["Catalog control map", "Fixture author"])!);
        foreach (string name in new[] { "classic.w3m", "upper.W3M", "upper.W3X", "ignored.w3m.txt", "ignored.mpq" }) File.Copy(first, Path.Combine(maps, name));
        var originals = Directory.GetFiles(maps).ToDictionary(p => p, File.ReadAllBytes);
        var vm = new MapManagerViewModel(new Log(), new FixtureWarcraft(root)); vm.Initialization.GetAwaiter().GetResult();
        string[] expected = ["expansion.w3x", "classic.w3m", "upper.W3M", "upper.W3X"];
        check(vm.AllMaps.Select(m => m.FileName).Order().SequenceEqual(expected.Order()) && vm.AllMaps.All(m => m.MapName == "Catalog control map"),
            "Oct7 fourth actual catalog includes nested classic/expansion maps case-insensitively without duplicates");
        vm.SearchText = "classic.w3m";
        check(vm.FilteredMaps.Count == 1 && vm.FilteredMaps[0].FileName == "classic.w3m", "Oct7 fourth classic map participates in actual search");
        string output = Path.Combine(root, "catalog.csv");
        typeof(MapManagerViewModel).GetMethod("ExportMapInfoToFile", BindingFlags.Instance | BindingFlags.NonPublic)!.Invoke(vm, [output]);
        using (var csv = new TextFieldParser(output) { HasFieldsEnclosedInQuotes = true, TrimWhiteSpace = false }) {
            csv.SetDelimiters(","); csv.ReadFields(); var rows = new List<string[]>();
            while (!csv.EndOfData) rows.Add(csv.ReadFields()!);
            check(rows.All(row => row.Length == 8) && rows.Select(row => row[0]).Order().SequenceEqual(expected.Order()),
                "Oct7 fourth actual full-list CSV export includes classic maps and excludes lookalikes");
        }
        check(originals.All(p => p.Value.SequenceEqual(File.ReadAllBytes(p.Key))), "Oct7 fourth scan/search/export preserves original MPQ and backup bytes");
    }
    public static void Ui(string fixture, Action<bool, string> check)
    {
        bool ownsApp = Application.Current == null; var app = Application.Current ?? new Application { ShutdownMode = ShutdownMode.OnExplicitShutdown };
        var prior = SynchronizationContext.Current; SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext(app.Dispatcher));
        var timer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(20) };
        timer.Tick += (_, _) => { foreach (Window window in app.Windows.Cast<Window>().ToArray()) window.Close(); }; timer.Start();
        try {
            foreach (string key in new[] { "F1", "F01", "F+1" }) {
                string root = Path.Combine(fixture, "fourth-ui-" + key), path = CopyLegacy(root, key);
                var source = JsonSerializer.Deserialize<AppConfig>(File.ReadAllBytes(path))!; var log = new Log();
                var model = new MainViewModel(new NoVpn(), new ConfigService(log, path), new WarcraftService(log, "Software/WC3-FourthFixture-Unused"), log, root);
                Pump(model.Initialization, app); var page = new HotkeySettingsPage { DataContext = model };
                Pump(app.Dispatcher.InvokeAsync(() => { }, DispatcherPriority.ContextIdle).Task, app);
                var box = Nodes(page).OfType<TextBox>().Single(b => AutomationProperties.GetName(b) == "物品欄左上按鍵");
                check(model.UserName == "ExistingUser" && model.InvEnabled && model.SkillEnabled && !model.PlatformPlayerNameEnabled && box.Text == "F1",
                    "Oct7 fourth actual WPF upgrade exposes original player and enabled/disabled choices: " + key);
                Pump(model.SaveConfigAsync(), app);
                check(OtherSettingsMatch(source, JsonSerializer.Deserialize<AppConfig>(File.ReadAllBytes(path))!),
                    "Oct7 fourth actual ordinary UI save retains all non-hotkey settings: " + key);
                byte[] valid = File.ReadAllBytes(path); box.Text = "F01"; box.GetBindingExpression(TextBox.TextProperty)!.UpdateSource();
                Pump(model.SaveConfigAsync(), app);
                check(valid.SequenceEqual(File.ReadAllBytes(path)), "Oct7 fourth migration does not relax validation for new UI input: " + key);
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
