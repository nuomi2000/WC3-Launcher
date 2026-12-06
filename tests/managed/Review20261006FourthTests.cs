using System.IO;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;
using war3launcherWPF.Config;
using war3launcherWPF.Constants;
using war3launcherWPF.Services;
using war3launcherWPF.Services.Interfaces;
using war3launcherWPF.Utils;
using war3launcherWPF.ViewModels;

internal static class Review20261006FourthTests
{
    public static void Run(string fixture, Action<bool, string> check)
    {
        Migration(fixture, check);
        RegistryOutput(fixture, check);
        PackCreation(fixture, check);
    }
    private static bool Preserved(AppConfig config) => config.Name == "ExistingUser" && config.Mode == AppConstants.PerformanceMode &&
        config.Cheat && config.Inv && config.ShowTrade && config.MemoryOptimization && !config.PlatformPlayerName;
    private static string Setup(string root, string imports)
    {
        Directory.CreateDirectory(Path.Combine(root, "Mods", "Profiles"));
        var config = ConfigValidator.GetDefaultConfig(); config.Name = "ExistingUser"; config.Mode = AppConstants.PerformanceMode;
        config.Cheat = config.Inv = config.ShowTrade = config.MemoryOptimization = true; config.PlatformPlayerName = false;
        var json = JsonNode.Parse(JsonSerializer.Serialize(config))!.AsObject();
        if (imports is "map" or "all") {
            json.Remove("MapReveal"); File.WriteAllText(Path.Combine(root, "Mods", "Soda.ini"), "[Maphack]\nClickableUnits=false\n[NeoN]\nToggleMaphackHotkey=118\n");
        }
        if (imports is "helper" or "all") {
            json.Remove("WarcraftHelper"); File.WriteAllText(Path.Combine(root, "WarcraftHelper.ini"), "[Options]\nTargetFps=144\n");
        }
        if (imports is "wfe" or "all") {
            json.Remove("Wfe"); File.WriteAllText(Path.Combine(root, "Mods", "Profiles", "WFEConfig.ini"), "[FUNCTIONS]\nFASTMENU=true\n");
        }
        string path = Path.Combine(root, "config.json"); File.WriteAllText(path, json.ToJsonString()); return path;
    }
    private static bool Imported(AppConfig config, string imports) =>
        (!(imports is "map" or "all") || !config.MapReveal.ClickableUnits && config.MapReveal.ToggleKey == "F7") &&
        (!(imports is "helper" or "all") || config.WarcraftHelper.TargetFps == 144) &&
        (!(imports is "wfe" or "all") || config.Wfe.FastMenu);
    private static string? MigrationWarning(ConfigService service) => service.LastMigrationSaveWarning;
    private static void Migration(string fixture, Action<bool, string> check)
    {
        foreach (string imports in new[] { "map", "helper", "wfe", "all", "none" }) foreach (bool locked in new[] { false, true }) {
            string root = Path.Combine(fixture, $"fourth-migration-{imports}-{locked}"), path = Setup(root, imports);
            byte[] before = File.ReadAllBytes(path); var logger = new QuietLog(); var service = new ConfigService(logger, path);
            var sources = Directory.GetFiles(Path.Combine(root, "Mods"), "*.ini", SearchOption.AllDirectories)
                .Concat(Directory.GetFiles(root, "*.ini")).ToDictionary(p => p, File.ReadAllBytes);
            AppConfig loaded;
            using (var held = locked ? new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read) : null) {
                loaded = service.LoadConfigAsync().GetAwaiter().GetResult();
                check(Preserved(loaded) && Imported(loaded, imports), $"fourth F1 loaded name, choices and successful imports survive: {imports}, lock={locked}");
                check(service.LastCorruptConfigCopy == null && Directory.GetFiles(Path.Combine(root, "Backups"), "config.corrupt.*").Length == 0,
                    $"fourth F1 valid JSON never marked corrupt by migration commit failure: {imports}, lock={locked}");
                if (locked) check(File.ReadAllBytes(path).SequenceEqual(before), $"fourth F1 blocked commit retains original JSON bytes: {imports}");
                check(sources.All(p => File.ReadAllBytes(p.Key).SequenceEqual(p.Value)), $"fourth F1 original legacy INIs unchanged: {imports}, lock={locked}");
                bool failed = locked && imports != "none";
                check((MigrationWarning(service) != null) == failed && (!failed || logger.Warnings.Any(w => w.Contains("稍後") && w.Contains("保留"))),
                    $"fourth F1 migration warning distinguishes failed commit from corrupt JSON: {imports}, lock={locked}");
                var again = service.LoadConfigAsync().GetAwaiter().GetResult();
                check(Preserved(again) && Imported(again, imports), $"fourth F1 repeated load retains imports without changing existing choices: {imports}, lock={locked}");
            }
            service.SaveConfigAsync(loaded).GetAwaiter().GetResult();
            check(MigrationWarning(service) == null && Preserved(JsonSerializer.Deserialize<AppConfig>(File.ReadAllText(path))!) &&
                Imported(new ConfigService(logger, path).LoadConfigAsync().GetAwaiter().GetResult(), imports),
                $"fourth F1 save after unlocking commits preserved choices and clears warning: {imports}");
        }
        string backupRoot = Path.Combine(fixture, "fourth-backup-failure"), backupJson = Setup(backupRoot, "all");
        File.WriteAllText(Path.Combine(backupRoot, "Backups"), "Existing backup path content");
        byte[] backupBefore = File.ReadAllBytes(backupJson); var backupService = new ConfigService(new QuietLog(), backupJson);
        var backupLoaded = backupService.LoadConfigAsync().GetAwaiter().GetResult();
        check(Preserved(backupLoaded) && Imported(backupLoaded, "all") && backupService.LastCorruptConfigCopy == null && MigrationWarning(backupService) != null,
            "fourth F1 backup destination failure retains valid JSON and all imported modules");
        check(File.ReadAllBytes(backupJson).SequenceEqual(backupBefore) && File.ReadAllText(Path.Combine(backupRoot, "Backups")) == "Existing backup path content",
            "fourth F1 backup destination failure preserves both existing files");
        File.Delete(Path.Combine(backupRoot, "Backups")); backupService.SaveConfigAsync(backupLoaded).GetAwaiter().GetResult();
        check(Preserved(backupService.LoadConfigAsync().GetAwaiter().GetResult()) && MigrationWarning(backupService) == null,
            "fourth F1 retry succeeds after backup destination is repaired");
        string firstRoot = Path.Combine(fixture, "fourth-first-run"); string firstJson = Setup(firstRoot, "all"); File.Delete(firstJson); Directory.CreateDirectory(firstJson);
        var firstService = new ConfigService(new QuietLog(), firstJson); var firstLoaded = firstService.LoadConfigAsync().GetAwaiter().GetResult();
        check(Imported(firstLoaded, "all") && MigrationWarning(firstService) != null && firstService.LastCorruptConfigCopy == null,
            "fourth F1 first-run creation failure retains successful legacy imports");
        Directory.Delete(firstJson); firstService.SaveConfigAsync(firstLoaded).GetAwaiter().GetResult();
        check(Imported(firstService.LoadConfigAsync().GetAwaiter().GetResult(), "all") && MigrationWarning(firstService) == null,
            "fourth F1 first-run imports remain available for a later successful save");
        string corruptRoot = Path.Combine(fixture, "fourth-corrupt-control"); Directory.CreateDirectory(corruptRoot);
        string corruptJson = Path.Combine(corruptRoot, "config.json"); File.WriteAllText(corruptJson, "{not json");
        var corruptService = new ConfigService(new QuietLog(), corruptJson); corruptService.LoadConfigAsync().GetAwaiter().GetResult();
        check(corruptService.LastCorruptConfigCopy != null && MigrationWarning(corruptService) == null && File.ReadAllText(corruptJson) == "{not json",
            "fourth F1 genuine corrupt JSON still gets its own preservation and fallback");
    }
    private static void RegistryOutput(string fixture, Action<bool, string> check)
    {
        string root = Path.Combine(fixture, "fourth-registry"); Directory.CreateDirectory(root);
        string source = Path.Combine(root, "source.txt"); File.WriteAllText(source, "resource bytes");
        string pack = Path.Combine(root, "resources.mpq"), reg = Path.ChangeExtension(pack, ".reg");
        MapArchiveEditor.CreateArchive(pack, files: new[] { (source, "resource.txt") }); byte[] mpq = File.ReadAllBytes(pack);
        File.WriteAllText(reg, "Windows Registry Editor Version 5.00\n[HKEY_CURRENT_USER\\Software\\PreserveMe]\n\"Value\"=\"keep\"\n", Encoding.Unicode);
        byte[] before = File.ReadAllBytes(reg); bool refused = false;
        try { MapResourcePack.WriteLocalFilesRegistry(pack); } catch (IOException) { refused = true; }
        check(refused && File.ReadAllBytes(reg).SequenceEqual(before), "fourth F2 helper refuses existing REG and preserves exact custom bytes");
        check(File.ReadAllBytes(pack).SequenceEqual(mpq), "fourth F2 rejected REG output never changes the existing MPQ");
        string normal = Path.Combine(root, "normal.mpq"); MapArchiveEditor.CreateArchive(normal);
        MapResourcePack.WriteLocalFilesRegistry(normal); byte[] generated = File.ReadAllBytes(Path.ChangeExtension(normal, ".reg"));
        check(generated.AsSpan().StartsWith(new byte[] { 0xff, 0xfe }) && Encoding.Unicode.GetString(generated).Contains("\"Allow Local Files\"=dword:00000001"),
            "fourth F2 new REG keeps UTF16 BOM and expected Warcraft registry contents");
        string same = Path.Combine(root, "same.reg"); MapArchiveEditor.CreateArchive(same); byte[] sameBefore = File.ReadAllBytes(same);
        bool sameRefused = false; try { MapResourcePack.WriteLocalFilesRegistry(same); } catch (Exception ex) when (ex is IOException or InvalidDataException) { sameRefused = true; }
        check(sameRefused && File.ReadAllBytes(same).SequenceEqual(sameBefore), "fourth F2 REG-named MPQ cannot be overwritten by its own companion output");
        check(File.ReadAllText(source) == "resource bytes", "fourth F2 original source resource remains unchanged");
    }
    private static void PackCreation(string fixture, Action<bool, string> check)
    {
        string root = Path.Combine(fixture, "fourth-packs"); Directory.CreateDirectory(root);
        string source = Path.Combine(root, "source.txt"); File.WriteAllText(source, "完整資源 bytes", new UTF8Encoding(false)); byte[] sourceBytes = File.ReadAllBytes(source);
        foreach (string kind in new[] { "reg-file", "reg-directory", "mpq-file", "mpq-directory", "same-path" }) {
            string pack = Path.Combine(root, kind + (kind == "same-path" ? ".reg" : ".mpq")), reg = Path.ChangeExtension(pack, ".reg");
            if (kind == "reg-file") File.WriteAllText(reg, "Original registry text");
            if (kind == "reg-directory") Directory.CreateDirectory(reg);
            if (kind == "mpq-file") File.WriteAllText(pack, "Original MPQ path bytes");
            if (kind == "mpq-directory") Directory.CreateDirectory(pack);
            bool refused = false;
            try { MapResourcePack.CreateArchive(pack, files: new[] { (source, "source.txt") }, registry: true); }
            catch (Exception ex) when (ex is IOException or InvalidDataException) { refused = true; }
            check(refused && (kind.StartsWith("mpq-") ? !Path.Exists(reg) : !Path.Exists(pack)),
                "fourth F2 common pack entry refuses collision before creating either new output: " + kind);
            check(kind switch {
                "reg-file" => File.ReadAllText(reg) == "Original registry text", "reg-directory" => Directory.Exists(reg) && !Directory.EnumerateFileSystemEntries(reg).Any(),
                "mpq-file" => File.ReadAllText(pack) == "Original MPQ path bytes", "mpq-directory" => Directory.Exists(pack) && !Directory.EnumerateFileSystemEntries(pack).Any(),
                _ => !Path.Exists(pack)
            }, "fourth F2 preflight preserves existing files and directories: " + kind);
            check(!Directory.GetFiles(root, Path.GetFileName(pack) + ".creating-*").Any(), "fourth F2 rejected outputs leave no temporary MPQ: " + kind);
        }
        foreach (uint version in new uint[] { 0, 1, 2, 3 }) {
            string pack = Path.Combine(root, "normal-" + version + ".mpq");
            MapResourcePack.CreateArchive(pack, version, files: new[] { (source, "source.txt") }, registry: true);
            using var reader = new MapArchiveEditor(pack);
            check(reader.GetSummary().Version == version && reader.ReadEntry("source.txt").SequenceEqual(sourceBytes),
                "fourth F2 successful common entry builds a readable resource pack: version=" + version);
            byte[] reg = File.ReadAllBytes(Path.ChangeExtension(pack, ".reg"));
            check(reg.AsSpan().StartsWith(new byte[] { 0xff, 0xfe }) && Encoding.Unicode.GetString(reg).Contains("\"Allow Local Files\"=dword:00000001"),
                "fourth F2 successful common entry creates its Unicode REG: version=" + version);
        }
        string noReg = Path.Combine(root, "no-reg.mpq"), untouchedReg = Path.ChangeExtension(noReg, ".reg"); File.WriteAllText(untouchedReg, "Keep unrelated sidecar");
        MapResourcePack.CreateArchive(noReg, files: new[] { (source, "source.txt") });
        using (var reader = new MapArchiveEditor(noReg)) check(reader.ReadEntry("source.txt").SequenceEqual(sourceBytes) && File.ReadAllText(untouchedReg) == "Keep unrelated sidecar",
            "fourth F2 disabling REG allows a new MPQ while preserving an existing companion file");
        string canceled = Path.Combine(root, "canceled.mpq"); bool canceledError = false;
        try { MapResourcePack.CreateArchive(canceled, files: new[] { (source, "source.txt") }, cancellation: new CancellationToken(true), registry: true); }
        catch (OperationCanceledException) { canceledError = true; }
        check(canceledError && !Path.Exists(canceled) && !Path.Exists(Path.ChangeExtension(canceled, ".reg")),
            "fourth F2 cancellation before creation leaves neither output");
        string broken = Path.Combine(root, "missing-source.mpq"); bool missing = false;
        try { MapResourcePack.CreateArchive(broken, files: new[] { (Path.Combine(root, "absent.txt"), "source.txt") }, registry: true); }
        catch (IOException) { missing = true; }
        check(missing && !Path.Exists(broken) && !Path.Exists(Path.ChangeExtension(broken, ".reg")) && !Directory.GetFiles(root, Path.GetFileName(broken) + ".creating-*").Any(),
            "fourth F2 failed resource import leaves neither output or temporary MPQ");
        string late = Path.Combine(root, "late-reg.mpq"), lateReg = Path.ChangeExtension(late, ".reg"); string? lateError = null;
        IEnumerable<(string, string)> LateRegistryWriter() {
            File.WriteAllText(lateReg, "Concurrent registry owner"); yield return (source, "source.txt");
        }
        try { MapResourcePack.CreateArchive(late, files: LateRegistryWriter(), registry: true); } catch (IOException ex) { lateError = ex.Message; }
        using (var reader = new MapArchiveEditor(late)) {
            check(lateError?.Contains("MPQ 已建立") == true && lateError.Contains(Path.GetFullPath(late)) && reader.ReadEntry("source.txt").SequenceEqual(sourceBytes),
                "fourth F2 sidecar race reports the completed MPQ accurately");
        }
        check(File.ReadAllText(lateReg) == "Concurrent registry owner", "fourth F2 sidecar created after preflight is never overwritten");
        check(File.ReadAllBytes(source).SequenceEqual(sourceBytes), "fourth F2 all pack creation paths preserve original resource bytes");
    }
    public static void Ui(string fixture, Action<bool, string> check)
    {
        bool ownsApp = Application.Current == null; var app = Application.Current ?? new Application { ShutdownMode = ShutdownMode.OnExplicitShutdown };
        var previous = SynchronizationContext.Current; SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext(app.Dispatcher));
        bool active = true; var dialogs = new List<string>();
        EventManager.RegisterClassHandler(typeof(Window), FrameworkElement.LoadedEvent, new RoutedEventHandler((sender, _) => {
            if (active && sender is Window window && window.GetType().FullName == "WC3.SharedUI.ConfirmationDialog") {
                dialogs.Add(((TextBlock)window.FindName("messageText")).Text); window.Opacity = 0; window.ShowInTaskbar = false; window.Dispatcher.BeginInvoke(window.Close);
            }
        }));
        var logger = new QuietLog(); ErrorHandler.Initialize(logger);
        try {
            foreach (bool locked in new[] { false, true }) {
                string root = Path.Combine(fixture, "fourth-ui-" + locked), path = Setup(root, "all"); byte[] before = File.ReadAllBytes(path);
                var service = new ConfigService(logger, path); MainViewModel model; int count = dialogs.Count;
                using (var held = locked ? new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read) : null) {
                    model = new MainViewModel(new NoVpn(), service, new WarcraftService(logger), logger, root); Pump(model.Initialization, app);
                    check(model.UserName == "ExistingUser" && model.ModeIndex == 1 && model.CheatEnabled && model.InvEnabled && model.ShowTradeEnabled && model.MemoryOptimizationEnabled && !model.PlatformPlayerNameEnabled,
                        "fourth F1 actual UI preserves enabled and disabled states during initialization: lock=" + locked);
                    check(Imported(new AppConfig { MapReveal = model.MapReveal, WarcraftHelper = model.WarcraftHelper, Wfe = model.Wfe }, "all"),
                        "fourth F1 actual UI keeps all successfully imported module options: lock=" + locked);
                    check(locked ? File.ReadAllBytes(path).SequenceEqual(before) && dialogs.Skip(count).Any(m => m.Contains("稍後") && m.Contains("保留")) &&
                        dialogs.Skip(count).All(m => !m.Contains("設定檔無法讀取")) : dialogs.Count == count,
                        "fourth F1 actual UI warns about retrying save without claiming JSON is corrupt: lock=" + locked);
                }
                Pump(model.SaveConfigAsync(), app); var saved = JsonSerializer.Deserialize<AppConfig>(File.ReadAllText(path))!;
                check(Preserved(saved) && Imported(saved, "all") && MigrationWarning(service) == null,
                    "fourth F1 actual UI save after unlocking commits original player choices: lock=" + locked);
            }
        } finally { active = false; SynchronizationContext.SetSynchronizationContext(previous); if (ownsApp) app.Shutdown(); }
    }
    private static void Pump(Task task, Application app)
    {
        if (!task.IsCompleted) { var frame = new DispatcherFrame(); task.ContinueWith(_ => app.Dispatcher.BeginInvoke(new Action(() => frame.Continue = false)), TaskScheduler.Default); Dispatcher.PushFrame(frame); }
        task.GetAwaiter().GetResult();
    }
    private sealed class QuietLog : ILogger
    {
        public List<string> Warnings { get; } = [];
        public void LogInformation(string message) { } public void LogWarning(string message) => Warnings.Add(message);
        public void LogError(string message, Exception? exception = null) { } public void LogDebug(string message) { }
    }
    private sealed class NoVpn : IRadminService
    {
        public Task<RadminStatus> GetStatusAsync() => Task.FromResult(new RadminStatus());
        public Task StartAsync() => Task.CompletedTask; public Task StopAsync() => Task.CompletedTask;
    }
}
