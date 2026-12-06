using System.Globalization;
using System.IO;
using System.Text;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;
using war3launcherWPF.Config;
using war3launcherWPF.Constants;
using war3launcherWPF.Services;
using war3launcherWPF.Services.Interfaces;
using war3launcherWPF.ViewModels;

internal static class Review20261006Tests
{
    public static void Run(string fixture, Action<bool, string> check)
    {
        ObjectTypes(fixture, check);
        LocalizedParents(fixture, check);
        SharedEdits(fixture, check);
    }
    private static void ObjectTypes(string fixture, Action<bool, string> check)
    {
        foreach (bool skin in new[] { false, true }) {
            string prefix = skin ? "war3mapSkin" : "war3map";
            var sources = new[] {
                Text("Units\\DestructableData.slk", "ID;PWXL;N;E\nC;X1;Y1;K\"destructableID\"\nC;X2;K\"Name\"\nC;X1;Y2;K\"LTlt\"\nC;X2;K\"Base Tree\"\nE\n"),
                Text("Units\\AbilityBuffData.slk", "ID;PWXL;N;E\nC;X1;Y1;K\"buffID\"\nC;X2;K\"Name\"\nC;X3;K\"Ubertip\"\nC;X1;Y2;K\"Bcrs\"\nC;X2;K\"Base Curse\"\nC;X3;K\"Inherited Buff Description\"\nE\n"),
                (prefix + ".w3b", 0u, Object("LTlt", "b001", ("bnam", "Custom Tree"))),
                (prefix + ".w3h", 0u, Object("Bcrs", "B001", ("fnam", "Custom Curse")))
            };
            string path = Path.Combine(fixture, "object-types-" + skin + ".mpq"); MapArchiveEditor.CreateArchive(path);
            using (var setup = new MapArchiveEditor(path) { ReadOnly = false }) foreach (var source in sources) setup.WriteEntry(source.Item1, source.Item3, source.Item2);
            byte[] before = File.ReadAllBytes(path);
            using var editor = new MapArchiveEditor(path);
            foreach (var result in new[] { MapObjectIds.ExtractFiles(sources), MapObjectIds.Extract(editor) }) {
                var tree = result.Entries.Single(e => e.Id == "b001"); var buff = result.Entries.Single(e => e.Id == "B001");
                check(result.Warnings.Count == 0 && tree.Kind == "破壞物" && buff.Kind == "特效",
                    "20261006 F1 correct War3Net destructable/buff classifications: skin=" + skin);
                check(buff.Description == "Inherited Buff Description" && tree.BaseId == "LTlt",
                    "20261006 F1 binary and SLK rows share their correct parent category: skin=" + skin);
            }
            check(File.ReadAllBytes(path).SequenceEqual(before), "20261006 F1 extraction leaves archive unchanged: skin=" + skin);
        }
    }
    private static void LocalizedParents(string fixture, Action<bool, string> check)
    {
        foreach (uint locale in new[] { 1028u, 2052u }) {
            var sources = new[] {
                Text("Units\\ItemStrings.txt", "[I000]\nName=Base Item\nUbertip=Base Description\n[I001]\nName=Neutral Custom Item\n"),
                ("war3map.w3t", locale, Object("I000", "I001", ("unam", "Localized Custom Item")))
            };
            string path = Path.Combine(fixture, "localized-parent-" + locale + ".mpq"); MapArchiveEditor.CreateArchive(path);
            using (var setup = new MapArchiveEditor(path) { ReadOnly = false }) foreach (var source in sources) setup.WriteEntry(source.Item1, source.Item3, source.Item2);
            using var editor = new MapArchiveEditor(path);
            foreach (var result in new[] { MapObjectIds.ExtractFiles(sources), MapObjectIds.Extract(editor) }) {
                var child = result.Entries.Single(e => e.Id == "I001" && e.Locale == locale);
                check(result.Warnings.Count == 0 && child.Description == "Base Description" && child.Name == "Localized Custom Item" && child.BaseId == "I000",
                    "20261006 F2 partial neutral row cannot hide the localized parent: " + locale);
            }
            var empty = MapObjectIds.ExtractFiles(new[] { sources[0], ("war3map.w3t", locale, Object("I000", "I001", ("utub", ""))) });
            check(empty.Entries.Single(e => e.Id == "I001" && e.Locale == locale).Description == "", "20261006 F2 explicit empty text still overrides inheritance: " + locale);
            var neutralOverride = MapObjectIds.ExtractFiles(new[] { Text("Units\\ItemStrings.txt", "[I000]\nUbertip=Base\n[I001]\nUbertip=Neutral Override\n"), sources[1] });
            check(neutralOverride.Entries.Single(e => e.Id == "I001" && e.Locale == locale).Description == "Neutral Override", "20261006 F2 neutral same-ID field precedes parent fields: " + locale);
            var cycle = MapObjectIds.ExtractFiles(new[] { sources[0], ("war3map.w3t", locale, Object("I002", "I001")), ("war3mapSkin.w3t", locale, Object("I001", "I002")) });
            check(cycle.Entries.Where(e => e.Locale == locale).All(e => e.Description == ""), "20261006 F2 localized parent cycles terminate: " + locale);
        }
    }
    private static void SharedEdits(string fixture, Action<bool, string> check)
    {
        foreach (var mode in new[] { (Localized: false, Encrypted: false), (Localized: true, Encrypted: false), (Localized: true, Encrypted: true) })
        foreach (string operation in new[] { "write", "force", "rename", "batch", "pseudo" }) {
            string path = Path.Combine(fixture, $"shared-edit-{mode.Localized}-{mode.Encrypted}-{operation}.mpq"); MapArchiveEditor.CreateArchive(path);
            string alias = mode.Localized ? "shared.txt" : "alias.txt"; uint locale = mode.Localized ? 2052u : 0u;
            MapArchiveEntry chosen;
            uint sharedBlock;
            using (var setup = new MapArchiveEditor(path) { ReadOnly = false }) {
                setup.WriteEntry("shared.txt", Encoding.ASCII.GetBytes(new string('A', 9000)));
                setup.WriteEntry(alias, Encoding.ASCII.GetBytes("ORPHAN"), locale);
                setup.WriteEntry("safe.txt", Encoding.ASCII.GetBytes("SAFE"));
                var entries = setup.GetEntries();
                chosen = entries.Single(e => e.Name == alias && e.Locale == locale);
                sharedBlock = entries.Single(e => e.Name == "shared.txt" && e.Locale == 0).BlockIndex;
                PatchAlias(setup, path, chosen, sharedBlock, mode.Encrypted);
            }
            using var editor = new MapArchiveEditor(path) { ReadOnly = false };
            byte[] before = File.ReadAllBytes(path), payload = editor.ReadEntry("shared.txt");
            check(editor.ReadEntry(alias, locale).SequenceEqual(payload), "20261006 F3 fixture shared mappings both readable: " + Path.GetFileName(path));
            bool rejected = false;
            try {
                if (operation == "rename") editor.RenameEntry(chosen, "renamed.txt");
                else if (operation == "batch") {
                    string a = Path.Combine(fixture, "safe-input.txt"), b = Path.Combine(fixture, "alias-input.txt");
                    File.WriteAllText(a, "UPDATED SAFE"); File.WriteAllText(b, "UPDATED SHARED");
                    editor.AddFiles(new[] { (a, "safe.txt"), (b, alias) }, locale: locale);
                } else editor.WriteEntry(operation == "pseudo" ? $"File{sharedBlock:D8}.xxx" : alias, Encoding.ASCII.GetBytes("UPDATED SHARED"), locale, force: operation == "force");
            } catch (IOException ex) { rejected = ex.Message.Contains("共用區塊"); }
            check(rejected, "20261006 F3 shared replacement/rename is explicitly refused: " + Path.GetFileName(path));
            bool intact = false;
            try { intact = editor.ReadEntry("shared.txt").SequenceEqual(payload) && editor.ReadEntry(alias, locale).SequenceEqual(payload) && Encoding.ASCII.GetString(editor.ReadEntry("safe.txt")) == "SAFE"; } catch (IOException) { }
            check(intact && File.ReadAllBytes(path).SequenceEqual(before) && editor.LastBackup == null,
                "20261006 F3 rejected transaction retains every mapping and source bytes: " + Path.GetFileName(path));
            check(!Directory.GetFiles(fixture, Path.GetFileName(path) + ".editing-*").Any(), "20261006 F3 rejected edits leave no staging file: " + Path.GetFileName(path));
            if (!intact || !rejected) continue;
            editor.WriteEntry("unrelated.txt", Encoding.ASCII.GetBytes("NEW"));
            editor.WriteEntry("shared.txt", Encoding.ASCII.GetBytes("NEW LOCALE"), 1028);
            editor.WriteEntry("unrelated.txt", Encoding.ASCII.GetBytes("REPLACED"));
            editor.RenameEntry(editor.GetEntries().Single(e => e.Name == "unrelated.txt"), "ordinary.txt");
            check(Encoding.ASCII.GetString(editor.ReadEntry("ordinary.txt")) == "REPLACED" && Encoding.ASCII.GetString(editor.ReadEntry("shared.txt", 1028)) == "NEW LOCALE" &&
                editor.ReadEntry("shared.txt").SequenceEqual(payload) && editor.ReadEntry(alias, locale).SequenceEqual(payload), "20261006 F3 unrelated edits and a fresh locale remain permitted beside aliases: " + Path.GetFileName(path));
        }
    }
    public static void ResetUi(string fixture, Action<bool, string> check)
    {
        bool ownsApp = Application.Current == null; var app = Application.Current ?? new Application { ShutdownMode = ShutdownMode.OnExplicitShutdown };
        var previousContext = SynchronizationContext.Current; SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext(app.Dispatcher));
        var messages = new List<string>(); bool active = true;
        EventManager.RegisterClassHandler(typeof(Window), FrameworkElement.LoadedEvent, new RoutedEventHandler((sender, _) => {
            if (active && sender is Window window && window.GetType().FullName == "WC3.SharedUI.ConfirmationDialog") {
                window.Opacity = 0; window.ShowInTaskbar = false;
                messages.Add(((TextBlock)window.FindName("headingText")).Text + ": " + ((TextBlock)window.FindName("messageText")).Text);
                window.Dispatcher.BeginInvoke(window.Close);
            }
        }));
        var logger = new NullLogger(); ErrorHandler.Initialize(logger);
        try {
            foreach (string blocked in new[] { "none", "json", "ever", "plugin", "absent-json", "external-plugin", "rollback-locked-ever" }) {
                messages.Clear(); string game = Path.Combine(fixture, "reset-" + blocked); Directory.CreateDirectory(game);
                string json = Path.Combine(game, "config.json"), ever = Path.Combine(game, AppConstants.EverConfigPath), plugin = Path.Combine(game, "war3launch", "plugin", "warcraft3", "config.cfg");
                Directory.CreateDirectory(Path.GetDirectoryName(ever)!); Directory.CreateDirectory(Path.GetDirectoryName(plugin)!);
                bool absent = blocked == "absent-json";
                byte[] everBytes = Encoding.Unicode.GetPreamble().Concat(Encoding.Unicode.GetBytes("[MapTest]\r\nUserName = Original\r\nLaunchRenderingEngine = Direct3D 8\r\n[Custom]\r\nKeep = unchanged\r\n")).ToArray();
                byte[] pluginBytes = Encoding.UTF8.GetBytes("[Enable]\nyd_jass_debug.dll = 0\ncustom.dll = 1\n");
                if (!absent) { File.WriteAllBytes(ever, everBytes); File.WriteAllBytes(plugin, pluginBytes); }
                var service = new ConfigService(logger, json); var original = ConfigValidator.GetDefaultConfig(); original.Name = "Original"; original.Cheat = true; original.Mode = RendererModes.Mode(2);
                service.SaveConfigAsync(original).GetAwaiter().GetResult(); byte[] jsonBytes = File.ReadAllBytes(json);
                using var failure = new SaveFailure(service, () => {
                    if (blocked == "external-plugin") File.WriteAllText(plugin, "EXTERNAL EDIT, KEEP ME");
                    return blocked == "rollback-locked-ever" ? new FileStream(ever, FileMode.Open, FileAccess.Read, FileShare.Read) : null;
                });
                bool injectedFailure = blocked is "external-plugin" or "rollback-locked-ever";
                var model = new MainViewModel(new NoVpn(), injectedFailure ? failure : service, new WarcraftService(logger), logger, game); Pump(model.Initialization);
                string initialName = model.UserName; bool initialCheat = model.CheatEnabled; int initialMode = model.ModeIndex;
                string? lockedPath = blocked switch { "json" or "absent-json" => json, "ever" => ever, "plugin" => plugin, _ => null };
                using (var held = lockedPath == null ? null : new FileStream(lockedPath, FileMode.Open, FileAccess.Read, FileShare.Read)) Pump(model.RestoreConfigAsync());
                failure.Release();
                var saved = JsonSerializer.Deserialize<AppConfig>(File.ReadAllText(json))!;
                bool success = messages.Any(m => m.StartsWith("操作成功:")), error = messages.Any(m => m.StartsWith("錯誤:"));
                if (blocked == "none") {
                    check(success && !error && saved.Name != "Original" && !saved.Cheat && !model.CheatEnabled && ConfigValidator.NormalizePlayerName(model.UserName) == saved.Name,
                        "20261006 F4 successful reset commits defaults before success and synchronizes the UI");
                    check(IniSettingsFile.Read(ever).Get("MapTest", "UserName") == "" && IniSettingsFile.Read(plugin).Get("Enable", "yd_jass_debug.dll") == "0",
                        "20261006 F4 successful reset synchronizes JSON/INI and keeps JASS debug disabled");
                } else {
                    check(error && !success, "20261006 F4 failed reset never reports success: " + blocked);
                    check(File.ReadAllBytes(json).SequenceEqual(jsonBytes) && model.UserName == initialName && model.CheatEnabled == initialCheat && model.ModeIndex == initialMode,
                        "20261006 F4 failed reset retains committed JSON and original UI: " + blocked);
                    if (injectedFailure) {
                        check(blocked == "external-plugin" ? File.ReadAllText(plugin) == "EXTERNAL EDIT, KEEP ME" && File.ReadAllBytes(ever).SequenceEqual(everBytes) : File.ReadAllBytes(plugin).SequenceEqual(pluginBytes),
                            "20261006 F4 rollback preserves external edits and still restores other targets: " + blocked);
                        var backups = Directory.GetDirectories(Path.Combine(game, "Backups"), "SettingsReset-*");
                        check(messages.Any(m => m.Contains("原設定備份")) && backups.Length == 1 && File.ReadAllBytes(Path.Combine(backups[0], "EverConfig.cfg")).SequenceEqual(everBytes) &&
                            File.ReadAllBytes(Path.Combine(backups[0], "plugin-config.cfg")).SequenceEqual(pluginBytes), "20261006 F4 failed rollback reports a complete recoverable INI backup: " + blocked);
                    } else check(absent ? !File.Exists(ever) && !File.Exists(plugin) : File.ReadAllBytes(ever).SequenceEqual(everBytes) && File.ReadAllBytes(plugin).SequenceEqual(pluginBytes),
                        "20261006 F4 failed reset rolls back both INIs including encoding/existence: " + blocked);
                }
            }
        } finally { active = false; SynchronizationContext.SetSynchronizationContext(previousContext); if (ownsApp) app.Shutdown(); }
    }
    private static void Pump(Task task)
    {
        if (task.IsCompleted) { task.GetAwaiter().GetResult(); return; }
        var frame = new DispatcherFrame(); task.ContinueWith(_ => Dispatcher.CurrentDispatcher.BeginInvoke(() => frame.Continue = false), TaskScheduler.FromCurrentSynchronizationContext());
        Dispatcher.PushFrame(frame); task.GetAwaiter().GetResult();
    }
    private static (string, uint, byte[]) Text(string name, string value) => (name, 0, Encoding.UTF8.GetBytes(value));
    private static byte[] Object(string parent, string id, params (string Field, string Value)[] fields) => MapObjectIdTests.ObjectFile(parent, id, false, 2, fields.Select(f => (f.Field, 0, f.Value)).ToArray());
    private static void PatchAlias(MapArchiveEditor editor, string path, MapArchiveEntry alias, uint block, bool encrypted)
    {
        uint Parse(string value) => uint.Parse(value[2..], NumberStyles.HexNumber);
        byte[] Table(bool hash) => editor.GetTable(hash).SelectMany(row => new[] { row.Column1, row.Column2, row.Column3, row.Column4 }.SelectMany(cell => BitConverter.GetBytes(Parse(cell)))).ToArray();
        byte[] archive = File.ReadAllBytes(path), hashes = Table(true); BitConverter.GetBytes(block).CopyTo(hashes, checked((int)alias.HashIndex * 16 + 12));
        Encrypt(hashes, 0xC3AF3770).CopyTo(archive, checked((int)BitConverter.ToUInt32(archive, 16)));
        if (encrypted) {
            byte[] blocks = Table(false); int at = checked((int)block * 16), offset = checked((int)BitConverter.ToUInt32(blocks, at)), size = checked((int)BitConverter.ToUInt32(blocks, at + 8));
            int sectors = (size + 4095) / 4096; uint key = Hash("shared.txt");
            int[] offsets = Enumerable.Range(0, sectors + 1).Select(i => checked((int)BitConverter.ToUInt32(archive, offset + i * 4))).ToArray();
            for (int i = 0; i < sectors; i++) Encrypt(archive.AsSpan(offset + offsets[i], offsets[i + 1] - offsets[i]).ToArray(), key + (uint)i).CopyTo(archive, offset + offsets[i]);
            Encrypt(archive.AsSpan(offset, (sectors + 1) * 4).ToArray(), key - 1).CopyTo(archive, offset);
            BitConverter.GetBytes(BitConverter.ToUInt32(blocks, at + 12) | 0x00010000u).CopyTo(blocks, at + 12);
            Encrypt(blocks, 0xEC83B3A3).CopyTo(archive, checked((int)BitConverter.ToUInt32(archive, 20)));
        }
        File.WriteAllBytes(path, archive);
    }
    private static uint[] Crypt()
    {
        uint[] table = new uint[0x500]; uint seed = 0x00100001;
        unchecked { for (uint i = 0; i < 0x100; i++) for (uint j = 0; j < 5; j++) { seed = (seed * 125 + 3) % 0x2AAAAB; uint high = (seed & 0xFFFF) << 16; seed = (seed * 125 + 3) % 0x2AAAAB; table[i + j * 0x100] = high | (seed & 0xFFFF); } }
        return table;
    }
    private static uint Hash(string name)
    {
        uint[] table = Crypt(); uint key = 0x7FED7FED, state = 0xEEEEEEEE;
        unchecked { foreach (byte c in Encoding.ASCII.GetBytes(name.ToUpperInvariant())) { key = table[0x300 + c] ^ (key + state); state = c + key + state + (state << 5) + 3; } }
        return key;
    }
    private static byte[] Encrypt(byte[] input, uint key)
    {
        uint[] table = Crypt(); byte[] output = (byte[])input.Clone(); uint state = 0xEEEEEEEE;
        unchecked { for (int i = 0; i + 4 <= input.Length; i += 4) { uint plain = BitConverter.ToUInt32(input, i); state += table[0x400 + (key & 0xFF)]; BitConverter.GetBytes(plain ^ (key + state)).CopyTo(output, i); key = ((~key << 21) + 0x11111111) | (key >> 11); state = plain + state + (state << 5) + 3; } }
        return output;
    }
    private sealed class NoVpn : IRadminService
    {
        public Task<RadminStatus> GetStatusAsync() => Task.FromResult(new RadminStatus());
        public Task StartAsync() => Task.CompletedTask;
        public Task StopAsync() => Task.CompletedTask;
    }
    private sealed class SaveFailure(IConfigService real, Func<IDisposable?> fail) : IConfigService, IDisposable
    {
        private IDisposable? held;
        public Task<AppConfig> LoadConfigAsync() => real.LoadConfigAsync();
        public Task<AppConfig> GetDefaultConfigAsync() => real.GetDefaultConfigAsync();
        public Task<bool> ValidateConfigAsync(AppConfig config) => real.ValidateConfigAsync(config);
        public Task SaveConfigAsync(AppConfig config) { held = fail(); return Task.FromException(new IOException("Fixture main-config failure")); }
        public void Release() { held?.Dispose(); held = null; }
        public void Dispose() => Release();
    }
    private sealed class NullLogger : ILogger
    {
        public void LogInformation(string message) { }
        public void LogWarning(string message) { }
        public void LogError(string message, Exception? exception = null) { }
        public void LogDebug(string message) { }
    }
}
