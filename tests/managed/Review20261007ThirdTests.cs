using System.IO;
using System.Reflection;
using System.Text;
using System.Text.Json;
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

internal static class Review20261007ThirdTests
{
    public static void Run(string fixture, Action<bool, string> check)
    {
        HotkeyParity(fixture, check);
        CsvRoundTrip(fixture, check);
    }

    private static AppConfig Settings()
    {
        var config = ConfigValidator.GetDefaultConfig();
        config.Name = "FixtureUser"; config.Cheat = true; config.Inv = true; config.Skill = true;
        config.MapHack = true; config.ShowUnitInfo = true; config.PlatformPlayerName = false;
        config.Hotkeys.Slot1 = "F1";
        return config;
    }

    // The native suite reads these actual managed-save outputs and compares its full config parser.
    private static void HotkeyParity(string fixture, Action<bool, string> check)
    {
        string parityRoot = Path.Combine(AppContext.BaseDirectory, "hotkey-parity");
        if (Directory.Exists(parityRoot))
        {
            try { Directory.Delete(parityRoot, recursive: true); } catch { }
        }
        string output = Path.Combine(parityRoot, Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(output);
        var cases = new List<object>();
        (string Kind, string Input, bool Valid)[] inputs = [
            ("slot", "F1", true), ("slot", "F9", true), ("slot", "F10", true), ("slot", "F12", true),
            ("slot", "f1", true), ("slot", " \tf12\r\n", true), ("slot", "q", true), ("slot", "7", true),
            ("slot", "F01", false), ("slot", "F+1", false), ("slot", "F 1", false), ("slot", "F00", false), ("slot", "F13", false),
            ("slot", "\u00a0F1\u00a0", false), ("slot", "\vF1\f", false), ("slot", "\u017f", false),
            ("cast", "QWER", true), ("cast", "qwer", true), ("cast", "", true), ("cast", "Q1", false), ("cast", "\u017f", false)
        ];
        MethodInfo save = typeof(ConfigService).Assembly.GetType("war3launcherWPF.Services.ConfigurationSaveService")!
            .GetMethod("SaveAsync", BindingFlags.Public | BindingFlags.Static)!;
        for (int i = 0; i < inputs.Length; i++) {
            var sample = inputs[i]; string root = Path.Combine(fixture, "third-key-" + i); Directory.CreateDirectory(root);
            string path = Path.Combine(root, "config.json"); var service = new ConfigService(new Log(), path);
            service.SaveConfigAsync(Settings()).GetAwaiter().GetResult(); byte[] original = File.ReadAllBytes(path);
            var config = Settings(); if (sample.Kind == "slot") config.Hotkeys.Slot1 = sample.Input; else config.Hotkeys.SmartCastKeys = sample.Input;
            check((config.Hotkeys.ValidationError == null) == sample.Valid, "Oct7 third managed/native key grammar case " + i);
            bool accepted = false;
            try { ((Task)save.Invoke(null, new object[] { root, new FixtureWarcraft(root), service, config })!).GetAwaiter().GetResult(); accepted = true; }
            catch (InvalidDataException) { }
            check(accepted == sample.Valid && (accepted || original.SequenceEqual(File.ReadAllBytes(path))),
                "Oct7 third ordinary save rejects invalid keys before modifying existing settings case " + i);
            string nativePath = Path.Combine(output, "case-" + i + ".json");
            if (accepted) {
                File.Copy(path, nativePath);
                var loaded = service.LoadConfigAsync().GetAwaiter().GetResult();
                check(loaded.Cheat && loaded.Inv && loaded.Skill && loaded.MapHack && !loaded.PlatformPlayerName &&
                    loaded.Hotkeys.Slot1 == config.Hotkeys.Slot1 && loaded.Hotkeys.SmartCastKeys == config.Hotkeys.SmartCastKeys,
                    "Oct7 third accepted managed save preserves configured switches and keys case " + i);
            } else File.WriteAllText(nativePath, JsonSerializer.Serialize(config), new UTF8Encoding(false));
            cases.Add(new { Path = nativePath, sample.Kind, sample.Input, sample.Valid, Accepted = accepted,
                VirtualKey = HotkeySettings.ToVirtualKey(config.Hotkeys.Slot1) });
        }
        File.WriteAllText(Path.Combine(AppContext.BaseDirectory, "hotkey-parity.json"), JsonSerializer.Serialize(cases), new UTF8Encoding(false));
    }

    private static void CsvRoundTrip(string fixture, Action<bool, string> check)
    {
        var vm = new MapManagerViewModel(new Log(), new FixtureWarcraft(fixture)); vm.Initialization.GetAwaiter().GetResult();
        MethodInfo producer = typeof(MapManagerViewModel).GetMethod("ReadMapInfoCore", BindingFlags.Instance | BindingFlags.NonPublic)!;
        MethodInfo export = typeof(MapManagerViewModel).GetMethod("ExportMapInfoToFile", BindingFlags.Instance | BindingFlags.NonPublic)!;
        (string Name, string Author)[] samples = [
            ("Plain map", "Maker"), ("Alpha,Beta", "Maker"), ("Alpha\",\"Injected", "Maker"),
            ("地圖\"測試\"", "作者\"姓名\""), ("Line one\r\nLine two", "Maker,\"Two\""), ("", "")
        ];
        for (int i = 0; i < samples.Length; i++) {
            var sample = samples[i]; string map = Path.Combine(fixture, "third-csv-" + i + ".w3x"); MapArchiveEditor.CreateArchive(map);
            using (var setup = new MapArchiveEditor(map) { ReadOnly = false }) setup.WriteEntry("war3map.w3i", MapInfo(sample.Name, sample.Author));
            byte[] original = File.ReadAllBytes(map), backup = File.ReadAllBytes(map + ".sebak");
            var info = (MapInfoViewModel)producer.Invoke(vm, new object[] { map })!;
            check(info.MapName == sample.Name && info.Author == sample.Author, "Oct7 third actual MPQ map-info producer retains CSV text case " + i);
            vm.AllMaps.Clear(); vm.AllMaps.Add(info); string path = Path.Combine(fixture, "third-csv-" + i + ".csv"); export.Invoke(vm, new object[] { path });
            bool matched = false;
            try {
                using var reader = new TextFieldParser(path) { HasFieldsEnclosedInQuotes = true, TrimWhiteSpace = false }; reader.SetDelimiters(",");
                string[]? header = reader.ReadFields(), row = reader.ReadFields();
                string[] expected = [info.FileName, info.MapName, info.Author, info.MapType, info.PlayerCount, info.FileSize, info.ModifiedDate, info.FilePath];
                matched = header?.Length == 8 && row != null && row.SequenceEqual(expected) && reader.EndOfData;
            } catch (MalformedLineException) { }
            check(matched, "Oct7 third actual CSV export round-trips every field including quotes and newlines case " + i);
            using var exclusive = new FileStream(map, FileMode.Open, FileAccess.ReadWrite, FileShare.None);
            byte[] after = new byte[exclusive.Length]; exclusive.ReadExactly(after);
            check(original.SequenceEqual(after) && backup.SequenceEqual(File.ReadAllBytes(map + ".sebak")),
                "Oct7 third export preserves MPQ and backup bytes and releases producer handle case " + i);
        }
    }

    private static byte[] MapInfo(string name, string author) => W3iMapInfo.CreateMinimal(name, author);

    public static void Ui(string fixture, Action<bool, string> check)
    {
        bool ownsApp = Application.Current == null; var app = Application.Current ?? new Application { ShutdownMode = ShutdownMode.OnExplicitShutdown };
        var previous = SynchronizationContext.Current; SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext(app.Dispatcher));
        var closeDialogs = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(20) };
        closeDialogs.Tick += (_, _) => { foreach (Window window in app.Windows.Cast<Window>().ToArray()) if (window.GetType().FullName == "WC3.SharedUI.ConfirmationDialog") window.Close(); };
        closeDialogs.Start();
        try {
            foreach (string key in new[] { "F01", "F+1", "F12" }) {
                string root = Path.Combine(fixture, "third-ui-" + key); Directory.CreateDirectory(root);
                string path = Path.Combine(root, "config.json"); var service = new ConfigService(new Log(), path); Pump(service.SaveConfigAsync(Settings()), app);
                var model = new MainViewModel(new NoVpn(), service, new WarcraftService(new Log(), "Software/WC3-ThirdFixture-Unused"), new Log(), root);
                Pump(model.Initialization, app); var page = new HotkeySettingsPage { DataContext = model };
                Pump(app.Dispatcher.InvokeAsync(() => { }, DispatcherPriority.ContextIdle).Task, app);
                var box = Nodes(page).OfType<TextBox>().Single(b => AutomationProperties.GetName(b) == "物品欄左上按鍵");
                box.Text = key; box.GetBindingExpression(TextBox.TextProperty)!.UpdateSource();
                bool valid = key == "F12";
                check(model.Hotkeys.Slot1 == key && (model.Hotkeys.ValidationError == null) == valid, "Oct7 third actual UI validates the editable slot " + key);
                byte[] before = File.ReadAllBytes(path); Pump(model.SaveConfigAsync(), app);
                using var saved = JsonDocument.Parse(File.ReadAllText(path)); var json = saved.RootElement;
                check(json.GetProperty("Cheat").GetBoolean() && json.GetProperty("Inv").GetBoolean() && !json.GetProperty("PlatformPlayerName").GetBoolean() &&
                    (valid ? json.GetProperty("Hotkeys").GetProperty("Slot1").GetString() == key : before.SequenceEqual(File.ReadAllBytes(path))),
                    "Oct7 third actual UI save preserves other features and refuses noncanonical key " + key);
            }
        } finally { closeDialogs.Stop(); SynchronizationContext.SetSynchronizationContext(previous); if (ownsApp) app.Shutdown(); }
    }
    private static IEnumerable<DependencyObject> Nodes(DependencyObject root)
    {
        yield return root;
        foreach (object child in LogicalTreeHelper.GetChildren(root)) if (child is DependencyObject node) foreach (var item in Nodes(node)) yield return item;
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
