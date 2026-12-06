using System.IO;
using System.Text;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;
using Microsoft.Win32;
using war3launcherWPF.Config;
using war3launcherWPF.Constants;
using war3launcherWPF.Services;
using war3launcherWPF.Services.Interfaces;
using war3launcherWPF.ViewModels;

internal static class Review20261006FollowupTests
{
    public static void Run(string fixture, Action<bool, string> check)
    {
        AbilityLevels(fixture, check);
        FontFiles(fixture, check);
        FontRollback(fixture, check);
        FontConcurrency(fixture, check);
    }
    private static void FontRollback(string fixture, Action<bool, string> check)
    {
        foreach (string kind in new[] { "complete", "activation-failure", "absent-failure", "external-edit", "locked-rollback", "readonly" }) {
            string game = Path.Combine(fixture, "font-rollback-" + kind), fonts = Path.Combine(game, "Fonts"), source = Path.Combine(game, "source.ttf");
            Directory.CreateDirectory(fonts); byte[] before = Enumerable.Repeat((byte)0x33, 8192).ToArray(), after = Enumerable.Repeat((byte)0x44, 4096).ToArray();
            File.WriteAllBytes(source, after); bool absent = kind == "absent-failure";
            if (!absent) foreach (string name in AppConstants.GameFontFileNames) File.WriteAllBytes(Path.Combine(fonts, name), before);
            string protectedFile = Path.Combine(fonts, AppConstants.GameFontFileNames[2]);
            if (kind == "readonly") File.SetAttributes(protectedFile, FileAttributes.ReadOnly);
            FileStream? held = null; Exception? failure = null; bool activated = false;
            try {
                FontInstallationService.InstallAsync(source, fonts, () => {
                    activated = true;
                    check(AppConstants.GameFontFileNames.All(n => File.ReadAllBytes(Path.Combine(fonts, n)).SequenceEqual(after)),
                        "followup F3 activation starts only after all aliases commit: " + kind);
                    if (kind == "external-edit") File.WriteAllText(protectedFile, "EXTERNAL FONT EDIT");
                    if (kind == "locked-rollback") held = new FileStream(protectedFile, FileMode.Open, FileAccess.Read, FileShare.Read);
                    if (kind != "complete") throw new IOException("Fixture activation failure");
                }).GetAwaiter().GetResult();
            } catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { failure = ex; }
            finally { held?.Dispose(); if (kind == "readonly") File.SetAttributes(protectedFile, FileAttributes.Normal); }
            check((failure == null) == (kind == "complete") && activated == (kind != "readonly"), "followup F3 batch reports complete or failed activation: " + kind);
            if (kind == "external-edit") check(File.ReadAllText(protectedFile) == "EXTERNAL FONT EDIT", "followup F3 rollback preserves an external font edit");
            foreach (string name in AppConstants.GameFontFileNames) {
                string path = Path.Combine(fonts, name);
                if (path == protectedFile && kind is "external-edit" or "locked-rollback") continue;
                check(absent ? !File.Exists(path) : File.ReadAllBytes(path).SequenceEqual(kind == "complete" ? after : before),
                    "followup F3 rollback restores original content or absence: " + kind + "/" + name);
            }
            string[] backups = Directory.Exists(Path.Combine(game, "Backups")) ? Directory.GetDirectories(Path.Combine(game, "Backups"), "Fonts-*") : [];
            if (kind != "readonly") {
                var manifest = JsonSerializer.Deserialize<Dictionary<string, string?>>(File.ReadAllText(Path.Combine(backups.Single(), "manifest.json")))!;
                check(manifest.Count == 6 && Directory.GetFiles(backups.Single(), "*.font").Length == (absent ? 0 : 1),
                    "followup F3 backups describe every alias and store identical originals once: " + kind);
                check(absent ? manifest.Values.All(v => v == null) : manifest.Values.All(v => File.ReadAllBytes(Path.Combine(backups.Single(), v!)).SequenceEqual(before)),
                    "followup F3 complete original font set is recoverable from backup: " + kind);
            }
            if (kind is "external-edit" or "locked-rollback") check(failure!.Message.Contains(backups.Single()), "followup F3 incomplete rollback identifies its recovery backup: " + kind);
            check(Directory.GetDirectories(fonts, ".font-install-*").Length == 0, "followup F3 success and failure clean operation-owned staging files: " + kind);
        }
    }
    private static void FontConcurrency(string fixture, Action<bool, string> check)
    {
        string game = Path.Combine(fixture, "font-concurrency"), fonts = Path.Combine(game, "Fonts"); Directory.CreateDirectory(fonts);
        string a = Path.Combine(game, "a.ttf"), b = Path.Combine(game, "b.ttf");
        byte[] firstBytes = Enumerable.Repeat((byte)0x51, 4096).ToArray(), secondBytes = Enumerable.Repeat((byte)0x52, 8192).ToArray();
        File.WriteAllBytes(a, firstBytes); File.WriteAllBytes(b, secondBytes);
        var entered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously); var release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        Task first = FontInstallationService.InstallAsync(a, fonts, () => { entered.SetResult(); release.Task.GetAwaiter().GetResult(); });
        try {
            Task.WhenAny(entered.Task, first).WaitAsync(TimeSpan.FromSeconds(10)).GetAwaiter().GetResult();
            if (!entered.Task.IsCompleted) { first.GetAwaiter().GetResult(); throw new InvalidOperationException("Fixture activation was not reached"); }
            Task second = FontInstallationService.InstallAsync(b, fonts, () => { });
            check(!second.IsCompleted && AppConstants.GameFontFileNames.All(n => File.ReadAllBytes(Path.Combine(fonts, n)).SequenceEqual(firstBytes)),
                "followup F3 repeated font installation waits for the first batch's activation");
            release.SetResult(); Task.WhenAll(first, second).GetAwaiter().GetResult();
            check(AppConstants.GameFontFileNames.All(n => File.ReadAllBytes(Path.Combine(fonts, n)).SequenceEqual(secondBytes)),
                "followup F3 serialized font batches leave the entire latest selection");
        } finally { release.TrySetResult(); }
    }
    private static void AbilityLevels(string fixture, Action<bool, string> check)
    {
        foreach (bool original in new[] { true, false }) foreach (bool blank in new[] { false, true }) {
            string id = original ? "A000" : "A001";
            var sources = new[] {
                Text("Units\\HumanAbilityStrings.txt", "[A000]\nName=Base\nUbertip1=First\nUbertip2=Second\n"),
                ("war3map.w3a", 0u, Ability("A000", id, original, ("aub1", 1, blank ? "" : "Changed")))
            };
            string path = Path.Combine(fixture, $"levels-{original}-{blank}.mpq"); MapArchiveEditor.CreateArchive(path);
            using (var setup = new MapArchiveEditor(path) { ReadOnly = false }) foreach (var source in sources) setup.WriteEntry(source.Item1, source.Item3, source.Item2);
            byte[] before = File.ReadAllBytes(path);
            string[] backupsBefore = Directory.GetFiles(fixture, Path.GetFileName(path) + ".sebak*").Order().ToArray();
            using var editor = new MapArchiveEditor(path);
            foreach (var result in new[] { MapObjectIds.ExtractFiles(sources), MapObjectIds.Extract(editor) }) {
                string description = result.Entries.Single(e => e.Id == id).Description;
                check(result.Warnings.Count == 0 && description == (blank ? "\nSecond" : "Changed\nSecond"),
                    $"followup F1 partial ability levels preserve unmodified levels and explicit blanks: original={original}, blank={blank}");
                var selected = result.Entries.Where(e => e.Id == id);
                check(MapObjectIds.Html(selected, "map").Contains("Second") && MapObjectIds.Csv(selected).Contains("Second"),
                    "followup F1 exports retain the unmodified ability level");
            }
            check(File.ReadAllBytes(path).SequenceEqual(before) && backupsBefore.SequenceEqual(Directory.GetFiles(fixture, Path.GetFileName(path) + ".sebak*").Order()) && editor.ReadOnly,
                "followup F1 extracting merged levels is read-only");
        }
        var localized = MapObjectIds.ExtractFiles(new[] {
            Text("Units\\HumanAbilityStrings.txt", "[A000]\nName=Base\nUbertip1=TRIGSTR_001\nUbertip2=TRIGSTR_002\n"),
            ("war3map.w3a", 1028u, Ability("A000", "A001", false, ("aub1", 1, "TRIGSTR_003"))),
            Text("war3map.wts", "STRING 1\n{\nNeutral first\n}\nSTRING 2\n{\nNeutral second\n}\n"),
            Text("war3map.wts", "STRING 2\n{\nLocal second\n}\nSTRING 3\n{\nLocal changed\n}\n", 1028)
        });
        check(localized.Entries.Single(e => e.Id == "A001").Description == "Local changed\nLocal second",
            "followup F1 each inherited level uses the original object's localized WTS");
        var chain = MapObjectIds.ExtractFiles(new[] {
            Text("Units\\HumanAbilityStrings.txt", "[A000]\nName=Base\nUbertip1=First\nUbertip2=Second\nUbertip3=Third\n"),
            ("war3map.w3a", 0u, Ability("A000", "A001", false, ("aub1", 1, "Child first"))),
            ("war3mapskin.w3a", 0u, Ability("A001", "A002", false, ("aub1", 2, "Skin second")))
        });
        check(chain.Entries.Single(e => e.Id == "A002").Description == "Child first\nSkin second\nThird",
            "followup F1 skin and multi-generation inheritance merge per level in order");
    }
    private static void FontFiles(string fixture, Action<bool, string> check)
    {
        foreach (bool locked in new[] { false, true }) {
            string game = Path.Combine(fixture, "font-batch-" + locked), source = Path.Combine(game, "source"), fonts = Path.Combine(game, "Fonts");
            Directory.CreateDirectory(source); Directory.CreateDirectory(fonts);
            byte[] before = Enumerable.Repeat((byte)0x11, 4096).ToArray(), after = Enumerable.Repeat((byte)0x22, 8192).ToArray();
            File.WriteAllBytes(Path.Combine(source, "source.ttf"), after);
            foreach (string name in AppConstants.GameFontFileNames) File.WriteAllBytes(Path.Combine(fonts, name), before);
            string registry = @"Software\WC3-RegressionTests\FontBatch-" + Guid.NewGuid().ToString("N"); bool failed = false;
            try {
                using (var held = locked ? new FileStream(Path.Combine(fonts, AppConstants.GameFontFileNames[2]), FileMode.Open, FileAccess.Read, FileShare.Read) : null)
                    try { new WarcraftService(new QuietLog(), registry).CopyFontFilesAsync(source, fonts, "source.ttf").GetAwaiter().GetResult(); } catch (IOException) { failed = true; }
                check(failed == locked && AppConstants.GameFontFileNames.All(n => File.ReadAllBytes(Path.Combine(fonts, n)).SequenceEqual(locked ? before : after)),
                    "followup F3 font batch either installs all six aliases or preserves all six: locked=" + locked);
                using var key = Registry.CurrentUser.OpenSubKey(registry);
                check(locked ? key == null : key?.GetValue("Allow Local Files") is int value && value == 1,
                    "followup F3 local file activation follows successful complete font batch: locked=" + locked);
            } finally { Registry.CurrentUser.DeleteSubKeyTree(registry, false); }
        }
    }
    public static void SaveUi(string fixture, Action<bool, string> check)
    {
        bool ownsApp = Application.Current == null; var app = Application.Current ?? new Application { ShutdownMode = ShutdownMode.OnExplicitShutdown };
        var previous = SynchronizationContext.Current; SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext(app.Dispatcher));
        var messages = new List<string>(); bool active = true;
        EventManager.RegisterClassHandler(typeof(Window), FrameworkElement.LoadedEvent, new RoutedEventHandler((sender, _) => {
            if (active && sender is Window w && w.GetType().FullName == "WC3.SharedUI.ConfirmationDialog") {
                w.Opacity = 0; w.ShowInTaskbar = false; messages.Add(((TextBlock)w.FindName("headingText")).Text);
                w.Dispatcher.BeginInvoke(w.Close);
            }
        }));
        var logger = new QuietLog(); ErrorHandler.Initialize(logger);
        try {
            foreach (string kind in new[] { "success", "json-locked", "ini-locked", "invalid-name", "invalid-control-name", "no-ini", "external-ini", "rollback-locked" }) {
                messages.Clear(); string game = Path.Combine(fixture, "normal-save-" + kind); Directory.CreateDirectory(game);
                string json = Path.Combine(game, "config.json"), ever = Path.Combine(game, AppConstants.EverConfigPath);
                Directory.CreateDirectory(Path.GetDirectoryName(ever)!);
                byte[] originalIni = Encoding.Unicode.GetPreamble().Concat(Encoding.Unicode.GetBytes("[MapTest]\r\nUserName = Original\r\nLaunchRenderingEngine = OpenGL\r\n[Custom]\r\nKeep = unchanged\r\n")).ToArray();
                bool hasIni = kind != "no-ini"; if (hasIni) File.WriteAllBytes(ever, originalIni);
                var real = new ConfigService(logger, json); var original = ConfigValidator.GetDefaultConfig(); original.Name = "Original";
                Pump(real.SaveConfigAsync(original)); byte[] originalJson = File.ReadAllBytes(json);
                using var failure = new FailureConfig(real, () => {
                    if (kind == "external-ini") File.WriteAllText(ever, "EXTERNAL EDIT, KEEP");
                    return kind == "rollback-locked" ? new FileStream(ever, FileMode.Open, FileAccess.Read, FileShare.Read) : null;
                });
                IConfigService configs = kind is "external-ini" or "rollback-locked" ? failure : real;
                var model = new MainViewModel(new NoVpn(), configs, new WarcraftService(logger), logger, game); Pump(model.Initialization);
                model.ModeIndex = 1; model.UserName = kind switch { "invalid-name" => new string('X', 51), "invalid-control-name" => "Team\0User", _ => "Changed" };
                string? lockedPath = kind switch { "json-locked" => json, "ini-locked" => ever, _ => null };
                using (var held = lockedPath == null ? null : new FileStream(lockedPath, FileMode.Open, FileAccess.Read, FileShare.Read)) Pump(model.SaveConfigAsync());
                failure.Release(); bool success = kind is "success" or "no-ini";
                check(success ? messages.Contains("保存成功") && !messages.Contains("錯誤") : messages.Contains("錯誤") && !messages.Contains("保存成功"),
                    "followup F2 normal save reports its actual outcome: " + kind);
                var saved = JsonSerializer.Deserialize<AppConfig>(File.ReadAllText(json))!;
                check(success ? saved.Name == "Changed" && saved.Mode == RendererModes.Mode(1) : File.ReadAllBytes(json).SequenceEqual(originalJson),
                    "followup F2 failed normal save preserves committed JSON: " + kind);
                if (kind == "external-ini") check(File.ReadAllText(ever) == "EXTERNAL EDIT, KEEP", "followup F2 rollback preserves external edits");
                else if (kind == "rollback-locked") {
                    string[] backups = Directory.Exists(Path.Combine(game, "Backups")) ? Directory.GetDirectories(Path.Combine(game, "Backups"), "SettingsSave-*") : [];
                    check(backups.Length == 1 && File.ReadAllBytes(Path.Combine(backups[0], "EverConfig.cfg")).SequenceEqual(originalIni),
                        "followup F2 failed rollback leaves an exact recoverable INI backup");
                } else check(success ? !hasIni && !File.Exists(ever) || hasIni && IniSettingsFile.Read(ever).Get("MapTest", "UserName") == "" : File.ReadAllBytes(ever).SequenceEqual(originalIni),
                    "followup F2 normal save is consistent or restores original INI bytes: " + kind);
                if (!success && kind is not ("external-ini" or "rollback-locked")) {
                    var reopened = new MainViewModel(new NoVpn(), new ConfigService(logger, json), new WarcraftService(logger), logger, game); Pump(reopened.Initialization);
                    check(reopened.UserName == "Original" && reopened.ModeIndex == 0,
                        "followup F2 reopened launcher uses the original name and renderer after rejection: " + kind);
                }
            }
            SaveConcurrency(fixture, logger, check);
        } finally { active = false; SynchronizationContext.SetSynchronizationContext(previous); if (ownsApp) app.Shutdown(); }
    }
    private static void SaveConcurrency(string fixture, ILogger logger, Action<bool, string> check)
    {
        foreach (bool reset in new[] { false, true }) {
            string game = Path.Combine(fixture, "save-concurrency-" + reset); Directory.CreateDirectory(game);
            string json = Path.Combine(game, "config.json"), ever = Path.Combine(game, AppConstants.EverConfigPath);
            Directory.CreateDirectory(Path.GetDirectoryName(ever)!);
            File.WriteAllText(ever, "[MapTest]\nUserName=Original\nLaunchRenderingEngine=OpenGL\n");
            var real = new ConfigService(logger, json); var original = ConfigValidator.GetDefaultConfig(); original.Name = "Original"; Pump(real.SaveConfigAsync(original));
            var blocking = new BlockingConfig(real);
            var a = new MainViewModel(new NoVpn(), blocking, new WarcraftService(logger), logger, game); Pump(a.Initialization);
            var b = new MainViewModel(new NoVpn(), blocking, new WarcraftService(logger), logger, game); Pump(b.Initialization);
            a.UserName = "First"; a.ModeIndex = 1; b.UserName = "Second"; b.ModeIndex = 2;
            Task first = a.SaveConfigAsync();
            try {
                Pump(Task.WhenAny(blocking.Entered.Task, first));
                if (!blocking.Entered.Task.IsCompleted) throw new InvalidOperationException("Fixture did not reach JSON save");
                Task second = reset ? b.RestoreConfigAsync() : b.SaveConfigAsync();
                check(!second.IsCompleted && IniSettingsFile.Read(ever).Get("MapTest", "LaunchRenderingEngine") == RendererModes.Engine(1),
                    "followup F2 saves and resets share a commit gate: reset=" + reset);
                blocking.Release.SetResult(); Pump(Task.WhenAll(first, second));
                var saved = JsonSerializer.Deserialize<AppConfig>(File.ReadAllText(json))!;
                check(IniSettingsFile.Read(ever).Get("MapTest", "UserName") == "" &&
                    IniSettingsFile.Read(ever).Get("MapTest", "LaunchRenderingEngine") == RendererModes.Engine(RendererModes.FromMode(saved.Mode)) &&
                    saved.Name == (reset ? "玩家" : "Second"), "followup F2 queued operations leave matching committed INI/JSON: reset=" + reset);
            } finally { blocking.Release.TrySetResult(); }
        }
    }
    private static (string, uint, byte[]) Text(string name, string text, uint locale = 0) => (name, locale, Encoding.UTF8.GetBytes(text));
    private static byte[] Ability(string parent, string id, bool original, params (string Field, int Level, string Value)[] fields)
    {
        if (!original) return MapObjectIdTests.ObjectFile(parent, id, true, 2, fields);
        using var output = new MemoryStream(); using var writer = new BinaryWriter(output, Encoding.UTF8, true);
        writer.Write(2); writer.Write(1); writer.Write(Encoding.ASCII.GetBytes(parent)); writer.Write(0); writer.Write(fields.Length);
        foreach (var field in fields) { writer.Write(Encoding.ASCII.GetBytes(field.Field)); writer.Write(3); writer.Write(field.Level); writer.Write(0); writer.Write(Encoding.UTF8.GetBytes(field.Value)); writer.Write((byte)0); writer.Write(Encoding.ASCII.GetBytes(parent)); }
        writer.Write(0); return output.ToArray();
    }
    private static void Pump(Task task)
    {
        if (!task.IsCompleted) { var frame = new DispatcherFrame(); task.ContinueWith(_ => Dispatcher.CurrentDispatcher.BeginInvoke(() => frame.Continue = false), TaskScheduler.FromCurrentSynchronizationContext()); Dispatcher.PushFrame(frame); }
        task.GetAwaiter().GetResult();
    }
    private sealed class FailureConfig(IConfigService real, Func<IDisposable?> fail) : IConfigService, IDisposable
    {
        private IDisposable? held;
        public Task<AppConfig> LoadConfigAsync() => real.LoadConfigAsync(); public Task<AppConfig> GetDefaultConfigAsync() => real.GetDefaultConfigAsync(); public Task<bool> ValidateConfigAsync(AppConfig c) => real.ValidateConfigAsync(c);
        public Task SaveConfigAsync(AppConfig c) { held = fail(); return Task.FromException(new IOException("Fixture JSON save failure")); }
        public void Release() { held?.Dispose(); held = null; } public void Dispose() => Release();
    }
    private sealed class BlockingConfig(IConfigService real) : IConfigService
    {
        private int writes;
        public TaskCompletionSource Entered { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);
        public TaskCompletionSource Release { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);
        public Task<AppConfig> LoadConfigAsync() => real.LoadConfigAsync(); public Task<AppConfig> GetDefaultConfigAsync() => real.GetDefaultConfigAsync(); public Task<bool> ValidateConfigAsync(AppConfig c) => real.ValidateConfigAsync(c);
        public async Task SaveConfigAsync(AppConfig c) { if (Interlocked.Increment(ref writes) == 1) { Entered.SetResult(); await Release.Task; } await real.SaveConfigAsync(c); }
    }
    private sealed class NoVpn : IRadminService { public Task<RadminStatus> GetStatusAsync() => Task.FromResult(new RadminStatus()); public Task StartAsync() => Task.CompletedTask; public Task StopAsync() => Task.CompletedTask; }
    private sealed class QuietLog : ILogger { public void LogInformation(string m) { } public void LogWarning(string m) { } public void LogError(string m, Exception? e = null) { } public void LogDebug(string m) { } }
}
