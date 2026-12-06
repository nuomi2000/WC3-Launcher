using System.IO;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;
using war3launcherWPF;
using war3launcherWPF.Config;
using war3launcherWPF.Constants;
using war3launcherWPF.Services;
using war3launcherWPF.Services.Interfaces;
using war3launcherWPF.ViewModels;

internal static class Review20261006ThirdTests
{
    public static void Run(string fixture, Action<bool, string> check)
    {
        LegacyImport(fixture, check);
        ProfileLevels(fixture, check);
    }
    private static AppConfig ExistingConfig()
    {
        var config = ConfigValidator.GetDefaultConfig();
        config.Name = "ExistingUser"; config.Mode = AppConstants.PerformanceMode;
        config.Cheat = config.Inv = config.ShowTrade = config.MemoryOptimization = true;
        config.PlatformPlayerName = false;
        return config;
    }
    private static bool Preserved(AppConfig config) => config.Name == "ExistingUser" && config.Mode == AppConstants.PerformanceMode &&
        config.Cheat && config.Inv && config.ShowTrade && config.MemoryOptimization && !config.PlatformPlayerName;
    private static void LegacyImport(string fixture, Action<bool, string> check)
    {
        foreach (string kind in new[] { "absent", "valid", "bad-bool", "bad-key", "bad-number", "duplicate", "conflict", "bad-encoding", "already-migrated" }) {
            string root = Path.Combine(fixture, "third-legacy-" + kind), json = Path.Combine(root, "config.json"), ini = Path.Combine(root, "Mods", "Soda.ini");
            Directory.CreateDirectory(Path.GetDirectoryName(ini)!);
            var original = ExistingConfig(); original.MapReveal.ClickableUnits = false; original.MapReveal.ToggleKey = "F7";
            var node = JsonNode.Parse(JsonSerializer.Serialize(original))!.AsObject();
            if (kind != "already-migrated") node.Remove("MapReveal");
            File.WriteAllText(json, node.ToJsonString()); byte[] before = File.ReadAllBytes(json);
            string text = kind switch {
                "valid" => "[Maphack]\nClickableUnits=False\n[NeoN]\nToggleMaphackHotkey=118\n",
                "bad-key" => "[NeoN]\nToggleMaphackHotkey=999\n",
                "bad-number" => "[NeoN]\nToggleMaphackHotkey=not-a-number\n",
                "duplicate" => "[Maphack]\nClickableUnits=True\nClickableUnits=False\n",
                "conflict" => "[NeoN]\nToggleMaphackHotkey=116\nToggleFogHotkey=116\n",
                _ => "[Maphack]\nClickableUnits=not-a-bool\n"
            };
            if (kind != "absent") File.WriteAllBytes(ini, kind == "bad-encoding" ? new byte[] { 0xEF, 0xBB, 0xBF, 0xFF } : Encoding.UTF8.GetBytes(text));
            byte[]? iniBefore = File.Exists(ini) ? File.ReadAllBytes(ini) : null;
            var logger = new QuietLog(); var service = new ConfigService(logger, json);
            var loaded = service.LoadConfigAsync().GetAwaiter().GetResult();
            bool bad = kind is not ("absent" or "valid" or "already-migrated");
            check(Preserved(loaded), "third F1 legacy import preserves existing name and enabled/disabled choices: " + kind);
            check(service.LastCorruptConfigCopy == null && (!Directory.Exists(Path.Combine(root, "Backups")) || Directory.GetFiles(Path.Combine(root, "Backups"), "config.corrupt.*").Length == 0),
                "third F1 auxiliary INI errors do not mark valid JSON corrupt: " + kind);
            check(iniBefore == null || File.ReadAllBytes(ini).SequenceEqual(iniBefore), "third F1 legacy source remains unchanged: " + kind);
            if (bad) check(File.ReadAllBytes(json).SequenceEqual(before) && logger.Warnings.Any(w => w.Contains("Soda.ini")),
                "third F1 rejected import leaves JSON untouched and records a local warning: " + kind);
            if (kind is "valid" or "already-migrated") check(!loaded.MapReveal.ClickableUnits && loaded.MapReveal.ToggleKey == "F7",
                "third F1 valid import or saved MapReveal retains the chosen values: " + kind);
            service.SaveConfigAsync(loaded).GetAwaiter().GetResult();
            check(Preserved(new ConfigService(logger, json).LoadConfigAsync().GetAwaiter().GetResult()),
                "third F1 subsequent save and reopen preserve existing choices: " + kind);
        }
        string mixed = Path.Combine(fixture, "third-mixed-import"); Directory.CreateDirectory(Path.Combine(mixed, "Mods"));
        var legacy = JsonNode.Parse(JsonSerializer.Serialize(ExistingConfig()))!.AsObject(); legacy.Remove("MapReveal"); legacy.Remove("WarcraftHelper");
        File.WriteAllText(Path.Combine(mixed, "config.json"), legacy.ToJsonString());
        File.WriteAllText(Path.Combine(mixed, "Mods", "Soda.ini"), "[Maphack]\nClickableUnits=invalid\n");
        File.WriteAllText(Path.Combine(mixed, "WarcraftHelper.ini"), "[Options]\nTargetFps=144\n");
        var mixedService = new ConfigService(new QuietLog(), Path.Combine(mixed, "config.json"));
        var mixedLoaded = mixedService.LoadConfigAsync().GetAwaiter().GetResult();
        check(Preserved(mixedLoaded) && mixedLoaded.WarcraftHelper.TargetFps == 144 && mixedService.LastCorruptConfigCopy == null,
            "third F1 failed map reveal import preserves a separate successful helper migration");
        check(JsonSerializer.Deserialize<AppConfig>(File.ReadAllText(Path.Combine(mixed, "config.json")))!.WarcraftHelper.TargetFps == 144,
            "third F1 successful unrelated migration still commits with invalid Soda.ini");
        string newRoot = Path.Combine(fixture, "third-new-invalid"); Directory.CreateDirectory(Path.Combine(newRoot, "Mods"));
        File.WriteAllText(Path.Combine(newRoot, "Mods", "Soda.ini"), "[Maphack]\nClickableUnits=invalid\n");
        var newService = new ConfigService(new QuietLog(), Path.Combine(newRoot, "config.json"));
        var first = newService.LoadConfigAsync().GetAwaiter().GetResult();
        check(File.Exists(Path.Combine(newRoot, "config.json")) && newService.LastCorruptConfigCopy == null && !first.MapHack,
            "third F1 first-run invalid INI still creates usable default JSON");
    }
    private static void ProfileLevels(string fixture, Action<bool, string> check)
    {
        foreach (bool original in new[] { true, false }) foreach (bool blank in new[] { false, true }) {
            string id = original ? "A000" : "A001", expected = (blank ? "" : "Changed") + "\nSecond, <AHdr,DataB2>\nThird";
            var files = new[] { Text("Units\\HumanAbilityStrings.txt", "[A000]\nName=Base, Name\nUbertip=\"First, <AHdr,DataB1>\",\"Second, <AHdr,DataB2>\",Third\n"),
                ("war3map.w3a", 0u, Ability("A000", id, original, 1, blank ? "" : "Changed")) };
            foreach (var result in ExtractBoth(fixture, $"third-levels-{original}-{blank}", files, check)) {
                var row = result.Entries.Single(e => e.Id == id);
                check(result.Warnings.Count == 0 && row.Description == expected && row.Name == "Base, Name",
                    $"third F2 profile array replaces only the explicit binary level: original={original}, blank={blank}");
                check(MapObjectIds.Csv(new[] { row }).Contains("Second, <AHdr,DataB2>") && !MapObjectIds.Html(new[] { row }, "map").Contains("DataB1"),
                    "third F2 reports retain remaining levels without stale first-level text");
            }
        }
        foreach (bool blank in new[] { false, true }) {
            var result = MapObjectIds.ExtractFiles(new[] { Text("Units\\HumanAbilityStrings.txt", "[A000]\nName=Base\nUbertip=First,Second,Third\n"),
                ("war3map.w3a", 0u, Ability("A000", "A001", false, 2, blank ? "" : "Changed middle")),
                ("war3mapskin.w3a", 0u, Ability("A001", "A002", false, 3, "Skin third")) });
            check(result.Warnings.Count == 0 && result.Entries.Single(e => e.Id == "A002").Description == "First\n" + (blank ? "" : "Changed middle") + "\nSkin third",
                "third F2 profile arrays retain order across middle-level blanks, skin and base chain: blank=" + blank);
        }
        foreach (var (value, expected) in new[] {
            ("\"First, inside\", Second ,\"Third\"", "First, inside\nSecond\nThird"),
            ("\"First \\\"quoted\\\", text\",\"Second\"", "First \"quoted\", text\nSecond"),
            ("\"First \"\"quoted\"\", text\",Second", "First \"quoted\", text\nSecond"),
            ("First,,Third", "First\n\nThird"),
            ("\"First\",\"\",Third", "First\n\nThird"),
            ("First,Second,", "First\nSecond\n"),
            ("\"First, <AHdr,DataB1>\"", "First, <AHdr,DataB1>"),
            ("\"Fonts\\\\path\\file\",Second", "Fonts\\\\path\\file\nSecond"),
            ("\"Fonts\\\\\",Second", "Fonts\\\\\nSecond")
        }) {
            var result = MapObjectIds.ExtractFiles(new[] { Text("Units\\HumanAbilityStrings.txt", "[A000]\nName=Scalar, Name\nUbertip=" + value + "\n") });
            check(result.Warnings.Count == 0 && result.Entries.Single().Description == expected && result.Entries.Single().Name == "Scalar, Name",
                "third F2 quoted commas, escapes, blanks and paths round-trip: " + value);
        }
        foreach (string kind in new[] { "HumanAbility", "HumanUpgrade" }) {
            var result = MapObjectIds.ExtractFiles(new[] { Text($"Units\\{kind}Strings.txt", "[A000]\nName=Base\nTip=First,Second,Third\n") });
            check(result.Entries.Single().Description == "First\nSecond\nThird", "third F2 leveled Tip fallback uses individual entries: " + kind);
        }
        var scalar = MapObjectIds.ExtractFiles(new[] { Text("Units\\HumanUnitStrings.txt", "[H000]\nName=Name, With Comma\nPropernames=First,Second\nUbertip=Scalar, Description\n"),
            Text("Units\\ItemStrings.txt", "[I000]\nName=Item\nUbertip=\"Scalar, Description\"\n"),
            Text("Units\\HumanAbilityStrings.txt", "[A000]\nName=Suffix\nUbertip1=First, text\nUbertip2=Second\n") });
        check(scalar.Entries.Single(e => e.Id == "H000").HeroTitle == "First,Second" && scalar.Entries.Single(e => e.Id == "H000").Description == "Scalar, Description" &&
            scalar.Entries.Single(e => e.Id == "I000").Description == "Scalar, Description" && scalar.Entries.Single(e => e.Id == "A000").Description == "First, text\nSecond",
            "third F2 scalar fields, hero titles and numbered levels keep their own comma semantics");
        foreach (bool quoted in new[] { true, false }) {
            string values = quoted ? "\"TRIGSTR_0001\",\"TRIGSTR_002\",\"TRIGSTR_003\"" : "TRIGSTR_0001,TRIGSTR_002,TRIGSTR_003";
            var files = new[] { Text("Units\\HumanAbilityStrings.txt", "[A000]\nName=Base\nUbertip=" + values + "\n"),
                Text("war3map.wts", "STRING 1\n{\nNeutral first\n}\nSTRING 2\n{\nNeutral second\n}\nSTRING 3\n{\nNeutral third\n}\n"),
                Text("war3map.wts", "STRING 2\n{\nLocal second\n}\nSTRING 4\n{\nLocal first\n}\n", 1028),
                ("war3map.w3a", 1028u, Ability("A000", "A001", false, 1, "TRIGSTR_004")) };
            var result = MapObjectIds.ExtractFiles(files);
            check(result.Warnings.Count == 0 && result.Entries.Single(e => e.Id == "A000").Description == "Neutral first\nNeutral second\nNeutral third" &&
                result.Entries.Single(e => e.Id == "A001").Description == "Local first\nLocal second\nNeutral third",
                "third F2 array WTS resolves each level with localized inheritance: quoted=" + quoted);
        }
        foreach (string bad in new[] { "\"unterminated,second", "\"closed\"garbage,second", new string(',', 100001) }) {
            var result = MapObjectIds.ExtractFiles(new[] { Text("Units\\ItemStrings.txt", "[I000]\nName=Valid\n"),
                Text("Units\\HumanAbilityStrings.txt", "[A000]\nName=Valid ability name\nUbertip=" + bad + "\n") });
            check(result.Warnings.Count == 1 && result.Warnings[0].Contains("[A000] Ubertip") && result.Entries.Count == 2 &&
                result.Entries.Single(e => e.Id == "I000").Name == "Valid" && result.Entries.Single(e => e.Id == "A000").Description == "",
                "third F2 malformed or oversized array rejects its whole field and preserves valid rows");
        }
        const string ahdrProfile = "[AHdr]\nName=魔法吸吮\nTip=魔法吸吮(|cffffcc00N|r) - [|cffffcc00等级 1|r],魔法吸吮(|cffffcc00N|r) - [|cffffcc00等级 2|r],魔法吸吮(|cffffcc00N|r) - [|cffffcc00等级 3|r]\nUbertip=\"让魔法能量在血魔法师和目标单位之间转移。能每秒吸取敌人<AHdr,DataB1>点魔法值。|n持续<AHdr,Dur1>秒。\",\"让魔法能量在血魔法师和目标单位之间转移。能每秒吸取敌人<AHdr,DataB2>点魔法值。|n持续<AHdr,Dur2>秒。\",\"让魔法能量在血魔法师和目标单位之间转移。能每秒吸取敌人<AHdr,DataB3>点魔法值。|n持续<AHdr,Dur3>秒。\"\n";
        var real = new[] { Text("Units\\HumanAbilityStrings.txt", ahdrProfile), ("war3map.w3a", 0u, Ability("AHdr", "AHdr", true, 1, "Changed real first")) };
        foreach (var result in ExtractBoth(fixture, "third-real-ability", real, check)) {
            string description = result.Entries.Single(e => e.Id == "AHdr").Description;
            check(result.Warnings.Count == 0 && description.StartsWith("Changed real first\n") && !description.Contains("DataB1") && description.Contains("DataB2") && description.Contains("DataB3") && !description.Contains("\",\""),
                "third F2 immutable Warcraft AHdr array aligns with binary level one");
        }
        foreach (var (fileName, content, brokenId) in new (string, string, string?)[] {
            ("humanabilitystrings.txt", ahdrProfile, null),
            ("campaignabilitystrings.txt", "[AOr3]\nName=重生\nUbertip=\"当被杀害的时候，卡林会自动复活。\",\"\"当被杀害的时候，卡林会自动复活。\"\n[AOwk]\nName=疾步风\nUbertip=使英雄隐形。\n", "AOr3"),
            ("neutralabilitystrings.txt", "[Apig]\nName=永久的献祭\nUbertip=\"烧伤附近的敌人，造成每秒<Apig,DataA1>点伤害。\n[Abun]\nName=货物保持 (兽族地洞)\nUbertip=装载部队。\n", "Apig")
        }) {
            var result = MapObjectIds.ExtractFiles(new[] { Text("Units\\" + fileName, content) });
            check(brokenId == null ? result.Warnings.Count == 0 : result.Warnings.Count == 1 && result.Warnings[0].Contains("[" + brokenId + "] Ubertip") &&
                result.Entries.Any(e => e.Id == brokenId && e.Name.Length > 0) && result.Entries.Any(e => e.Id != brokenId && e.Name.Length > 0 && e.Description.Length > 0),
                "third F2 real Warcraft profiles retain valid objects and identify original quote errors: " + fileName);
        }
    }
    private static IEnumerable<MapObjectIdResult> ExtractBoth(string fixture, string name, (string Name, uint Locale, byte[] Data)[] files, Action<bool, string> check)
    {
        yield return MapObjectIds.ExtractFiles(files);
        string map = Path.Combine(fixture, name + ".w3x"); MapArchiveEditor.CreateArchive(map);
        using (var setup = new MapArchiveEditor(map) { ReadOnly = false }) foreach (var file in files) setup.WriteEntry(file.Name, file.Data, file.Locale);
        byte[] before = File.ReadAllBytes(map); byte[] backup = File.ReadAllBytes(map + ".sebak");
        using var editor = new MapArchiveEditor(map); var result = MapObjectIds.Extract(editor);
        check(editor.ReadOnly && before.SequenceEqual(File.ReadAllBytes(map)) && backup.SequenceEqual(File.ReadAllBytes(map + ".sebak")), "third F2 extraction preserves original map and backup: " + name);
        yield return result;
    }
    public static void Ui(string fixture, Action<bool, string> check)
    {
        bool ownsApp = Application.Current == null; var app = Application.Current ?? new Application { ShutdownMode = ShutdownMode.OnExplicitShutdown };
        var previous = SynchronizationContext.Current; SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext(app.Dispatcher));
        bool active = true; var messages = new List<string>();
        EventManager.RegisterClassHandler(typeof(Window), FrameworkElement.LoadedEvent, new RoutedEventHandler((sender, _) => {
            if (active && sender is Window window && window.GetType().FullName == "WC3.SharedUI.ConfirmationDialog") {
                messages.Add(((TextBlock)window.FindName("headingText")).Text); window.Opacity = 0; window.ShowInTaskbar = false; window.Dispatcher.BeginInvoke(window.Close);
            }
        }));
        var logger = new QuietLog(); ErrorHandler.Initialize(logger);
        try {
            string root = Path.Combine(fixture, "third-ui"); Directory.CreateDirectory(Path.Combine(root, "Mods"));
            string json = Path.Combine(root, "config.json"); var node = JsonNode.Parse(JsonSerializer.Serialize(ExistingConfig()))!.AsObject(); node.Remove("MapReveal");
            File.WriteAllText(json, node.ToJsonString()); File.WriteAllText(Path.Combine(root, "Mods", "Soda.ini"), "[Maphack]\nClickableUnits=invalid\n");
            var model = new MainViewModel(new NoVpn(), new ConfigService(logger, json), new WarcraftService(logger), logger, root); Pump(model.Initialization, app);
            check(model.UserName == "ExistingUser" && model.CheatEnabled && model.InvEnabled && model.ShowTradeEnabled && model.MemoryOptimizationEnabled && !model.PlatformPlayerNameEnabled && !messages.Contains("警告"),
                "third F1 actual launcher UI keeps existing choices instead of showing corrupt defaults");
            Pump(model.SaveConfigAsync(), app);
            check(Preserved(JsonSerializer.Deserialize<AppConfig>(File.ReadAllText(json))!), "third F1 actual UI save preserves choices after rejected legacy INI");
            string map = Path.Combine(root, "ui.w3x"); MapArchiveEditor.CreateArchive(map);
            using (var setup = new MapArchiveEditor(map) { ReadOnly = false }) {
                setup.WriteEntry("Units\\HumanAbilityStrings.txt", Encoding.UTF8.GetBytes("[A000]\nName=Base\nUbertip=\"First, inside\",Second,Third\n"));
                setup.WriteEntry("war3map.w3a", Ability("A000", "A000", true, 1, "Changed"));
            }
            byte[] before = File.ReadAllBytes(map); using var page = new MapEditorPage(); Pump(page.OpenArchiveAsync(map), app); Pump(page.ExtractObjectIdsAsync(), app);
            check(page.ObjectIds.Single().Description == "Changed\nSecond\nThird" && File.ReadAllBytes(map).SequenceEqual(before),
                "third F2 actual map editor page shows merged profile levels without altering map");
        } finally { active = false; SynchronizationContext.SetSynchronizationContext(previous); if (ownsApp) app.Shutdown(); }
    }
    private static void Pump(Task task, Application app)
    {
        if (!task.IsCompleted) { var frame = new DispatcherFrame(); task.ContinueWith(_ => app.Dispatcher.BeginInvoke(new Action(() => frame.Continue = false)), TaskScheduler.Default); Dispatcher.PushFrame(frame); }
        task.GetAwaiter().GetResult();
    }
    private static string Workspace()
    {
        for (var dir = new DirectoryInfo(AppContext.BaseDirectory); dir != null; dir = dir.Parent) if (File.Exists(Path.Combine(dir.FullName, "package.ps1"))) return dir.FullName;
        throw new DirectoryNotFoundException("Warcraft fixture workspace not found");
    }
    private static (string, uint, byte[]) Text(string path, string text, uint locale = 0) => (path, locale, Encoding.UTF8.GetBytes(text));
    private static byte[] Ability(string parent, string id, bool original, int level, string value)
    {
        using var output = new MemoryStream(); using var writer = new BinaryWriter(output, Encoding.UTF8, true);
        writer.Write(2); writer.Write(original ? 1 : 0); if (!original) writer.Write(1);
        writer.Write(Encoding.ASCII.GetBytes(parent)); writer.Write(original ? new byte[4] : Encoding.ASCII.GetBytes(id)); writer.Write(1);
        writer.Write(Encoding.ASCII.GetBytes("aub1")); writer.Write(3); writer.Write(level); writer.Write(0);
        writer.Write(Encoding.UTF8.GetBytes(value)); writer.Write((byte)0); writer.Write(Encoding.ASCII.GetBytes(id));
        if (original) writer.Write(0);
        return output.ToArray();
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
