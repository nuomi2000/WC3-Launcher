using System.IO;
using System.Text;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;
using war3launcherWPF;
using war3launcherWPF.Services;

internal static class Review20261007Tests
{
    public static void Run(string fixture, Action<bool, string> check)
    {
        var assets = NativeAssets();
        foreach (var result in ExtractBoth(fixture, "native-alias", assets[..2], check)) {
            check(result.FilesRead == 2 && result.Warnings.Count == 0, "Oct7 F1 original ability/effect alias SLKs parse without warnings");
            check(result.Entries.Count == 1036, "Oct7 F1 original alias SLKs retain all 1036 object IDs");
            check(result.Entries.Any(e => e.Id == "ANdr" && e.Kind == "技能") && result.Entries.Any(e => e.Id == "AHdr" && e.Kind == "技能"),
                "Oct7 F1 distinct alias ANdr and implementation code AHdr are not collapsed");
            check(result.Entries.Any(e => e.Id == "Bmlt" && e.Kind == "特效"), "Oct7 F1 ability buff SLK supplies effect IDs");
        }
        var mixed = new[] { assets[2], Text("war3map.w3h", Effect("Bmlt", "B001", ("fart", "Textures\\changed.blp"))) };
        foreach (var result in ExtractBoth(fixture, "native-mixed", mixed, check)) {
            var parent = Find(result, "Bmlt", "特效"); var child = Find(result, "B001", "特效");
            check(result.Warnings.Count == 0 && result.Entries.Count == 88, "Oct7 F2 original mixed profile and w3h parse without losing rows");
            check(parent?.Name == "空中锁镣" && parent.Description.Contains("无法移动或攻击"), "Oct7 F2 original Bufftip and Buffubertip appear on the effect");
            check(child?.Name == parent?.Name && child?.Description == parent?.Description && child?.Name.Length > 0,
                "Oct7 F2 derived w3h effect inherits the supplied mixed profile text");
            check(!result.Entries.Any(e => e.Id == "Bmlt" && e.Kind == "技能"), "Oct7 F2 effect does not leave a duplicate blank ability row");
            var ability = Find(result, "AHdr", "技能");
            check(ability?.Name == "魔法吸吮" && ability.Description.Contains("<AHdr,Dur1>") && ability.Description.Contains("<AHdr,Dur3>"),
                "Oct7 F2 ordinary ability name and three-level description stay intact");
            check(MapObjectIds.Csv(result.Entries).Contains("空中锁镣") && MapObjectIds.Html(result.Entries, "test").Contains("无法移动或攻击"),
                "Oct7 F2 CSV and HTML include real effect display text");
        }
        Inheritance(fixture, check);
        var legacy = MapObjectIds.ExtractFiles(new[] { Text("Units\\UnitUI.slk", "ID;PWXL;N;E\nC;X1;Y1;K\"unitID\"\nC;X2;K\"alias\"\nC;X3;K\"Name\"\nC;X1;Y2;K\"hfoo\"\nC;X2;K\"other\"\nC;X3;K\"Footman\"\nE\n"),
            Text("Units\\AbilityData.slk", "ID;PWXL;N;E\nC;X1;Y1;K\"abilityID\"\nC;X2;K\"Name\"\nC;X1;Y2;K\"a001\"\nC;X2;K\"Legacy\"\nE\n") });
        check(Find(legacy, "hfoo", "單位")?.Name == "Footman" && Find(legacy, "a001", "技能")?.Name == "Legacy" && legacy.Warnings.Count == 0,
            "Oct7 F1 existing unitID/abilityID schemas keep their primary keys");
        var broken = MapObjectIds.ExtractFiles(new[] { Text("Units\\HumanAbilityStrings.txt", "[b001]\nBufftip=Valid\nBuffubertip=Valid description\n"), Text("war3map.w3h", new byte[] { 2, 0, 0, 0 }) });
        check(broken.Warnings.Count == 1 && broken.Warnings[0].StartsWith("war3map.w3h") && Find(broken, "b001", "特效")?.Name == "Valid",
            "Oct7 F2 malformed type-hint source warns once while valid effects remain available");
        using var cancellation = new CancellationTokenSource(); cancellation.Cancel(); bool canceled = false;
        try { MapObjectIds.ExtractFiles(assets, cancellation.Token); } catch (OperationCanceledException) { canceled = true; }
        check(canceled, "Oct7 type discovery respects cancellation");
    }

    private static void Inheritance(string fixture, Action<bool, string> check)
    {
        var files = new[] {
            Text("Units\\HumanAbilityFunc.txt", "[x001]\nEditorName=Editor name\n[x002]\nName=Binary typed effect\nUbertip=Binary type description\n[X002]\nName=Case-sensitive ability\n[Z001]\nName=SLK typed effect\n[Z002]\nName=Shared ID ability\n"),
            Text("Units\\HumanAbilityStrings.txt", "[x001]\nBufftip=Tooltip title\nBuffubertip=Base description, not a level array\n[a001]\nName=Real ability\nUbertip=One,Two\n[Z002]\nUbertip=Effect, literal comma\nBuffart=effect.blp\n"),
            Text("Units\\HumanAbilityStrings.txt", "[x001]\nBuffubertip=TRIGSTR_009\n", 1028),
            Text("Units\\AbilityBuffData.slk", Slk("alias", "Z001", "Z002")),
            Text("Units\\AbilityData.slk", Slk("alias", "Z002")),
            Text("war3map.w3h", Effect("x002", "B010", ("fart", "type.blp"))),
            Text("war3mapskin.w3h", Effect("x001", "B011", ("fart", "skin.blp"))),
            Text("war3map.w3h", Effect("x001", "B011", ("fart", "local.blp")), 1028),
            Text("Units\\HumanBuffStrings.txt", "[q001]\nName=Typed buff profile\nUbertip=Typed description\n"),
            Text("Units\\HumanAbilityFunc.txt", "[q001]\nName=Shared profile effect\n", 1028),
            Text("war3map.wts", "STRING 9\n{\n本地狀態說明\n}\n", 1028),
            Text("war3map.w3h", Effect("x001", "B012", ("fnam", "")), 1033)
        };
        foreach (bool reversed in new[] { false, true }) foreach (var result in ExtractBoth(fixture, "effect-inherit-" + reversed, reversed ? files.Reverse().ToArray() : files, check)) {
            check(result.Warnings.Count == 0, "Oct7 effect type/field merge accepts valid profiles, SLKs and binary data: " + reversed);
            check(Find(result, "x001", "特效")?.Name == "Editor name", "Oct7 native EditorName takes precedence over tooltip fallback: " + reversed);
            check(Find(result, "x001", "特效")?.Description == "Base description, not a level array", "Oct7 Buffubertip remains a scalar with literal commas: " + reversed);
            check(Find(result, "B010", "特效")?.Name == "Binary typed effect" && Find(result, "B010", "特效")?.Description == "Binary type description",
                "Oct7 binary effect parent types generic profile rows without a rawcode-prefix guess: " + reversed);
            check(Find(result, "X002", "技能")?.Name == "Case-sensitive ability" && !result.Entries.Any(e => e.Id == "x002" && e.Kind == "技能"),
                "Oct7 effect type discovery preserves case-distinct IDs: " + reversed);
            check(Find(result, "Z001", "特效")?.Name == "SLK typed effect", "Oct7 alias SLK types generic mixed profile rows: " + reversed);
            check(Find(result, "Z002", "技能")?.Name == "Shared ID ability" && Find(result, "Z002", "特效") != null,
                "Oct7 same rawcode in explicit ability/effect data retains both object kinds: " + reversed);
            check(Find(result, "Z002", "特效")?.Description == "Effect, literal comma", "Oct7 effect marker following Ubertip does not split ambiguous same-ID text into levels: " + reversed);
            check(Find(result, "B011", "特效")?.Name == "Editor name" && Find(result, "B011", "特效", 1028)?.Description == "本地狀態說明",
                "Oct7 skin, local WTS and neutral parent text merge through effect inheritance: " + reversed);
            check(Find(result, "q001", "特效", 1028)?.Name == "Shared profile effect", "Oct7 explicit buff profiles supply type hints across locales: " + reversed);
            check(Find(result, "B012", "特效", 1033)?.Name == "", "Oct7 explicit blank effect name does not fall back to tooltip: " + reversed);
            check(Find(result, "a001", "技能")?.Description == "One\nTwo", "Oct7 mixed effect support leaves normal ability level arrays intact: " + reversed);
        }
    }

    public static void Ui(string fixture, Action<bool, string> check)
    {
        bool ownsApp = Application.Current == null;
        var app = Application.Current ?? new Application { ShutdownMode = ShutdownMode.OnExplicitShutdown };
        var previous = SynchronizationContext.Current;
        SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext(app.Dispatcher));
        try {
            var files = NativeAssets().Append(Text("war3map.w3h", Effect("Bmlt", "B001", ("fart", "changed.blp")))).ToArray();
            string map = WriteMap(fixture, "oct7-actual-ui", files); byte[] before = File.ReadAllBytes(map), backup = File.ReadAllBytes(map + ".sebak");
            using (var page = new MapEditorPage()) {
                Pump(page.OpenArchiveAsync(map), app); Pump(page.ExtractObjectIdsAsync(), app);
                // The original profile also supplies six effects absent from
                // these SLKs; they must be retained alongside derived B001.
                check(page.ObjectIds.Count == 1043 && ((TextBox)page.FindName("idWarningsText")).Text == "" &&
                    new[] { "BHbh", "BHtb", "BNhe", "Bdbb", "Bdbl", "Bdbm" }.All(id => page.ObjectIds.Any(e => e.Id == id && e.Kind == "特效")),
                    "Oct7 actual UI displays alias SLKs, additional profile effects and derived effect without warnings");
                var kinds = (ComboBox)page.FindName("idKindBox");
                kinds.SelectedItem = kinds.Items.Cast<ComboBoxItem>().Single(i => (string)i.Content == "特效");
                check(page.IdsView.Cast<MapObjectIdEntry>().Any(e => e.Id == "Bmlt") && page.IdsView.Cast<MapObjectIdEntry>().Any(e => e.Id == "B001") &&
                    !page.IdsView.Cast<MapObjectIdEntry>().Any(e => e.Id == "AHdr"), "Oct7 actual effect filter includes native and derived effects while excluding abilities");
                ((TextBox)page.FindName("idSearch")).Text = "B001";
                var selected = page.IdsView.Cast<MapObjectIdEntry>().SingleOrDefault();
                check(selected?.Name == "空中锁镣" && selected.Description.Contains("无法移动或攻击"), "Oct7 actual ID search retains inherited effect text");
                ((DataGrid)page.FindName("idsGrid")).SelectedItem = selected;
                check(((TextBox)page.FindName("idDetailsBox")).Text.Contains("空中锁镣") && ((TextBox)page.FindName("idDetailsBox")).Text.Contains("Bmlt"),
                    "Oct7 actual details show inherited effect title and base ID");
            }
            check(before.SequenceEqual(File.ReadAllBytes(map)) && backup.SequenceEqual(File.ReadAllBytes(map + ".sebak")), "Oct7 actual UI extraction, filtering and selection preserve map and backup bytes");
        } finally { SynchronizationContext.SetSynchronizationContext(previous); if (ownsApp) app.Shutdown(); }
    }
    private static IEnumerable<MapObjectIdResult> ExtractBoth(string fixture, string name, (string Name, uint Locale, byte[] Data)[] files, Action<bool, string> check)
    {
        yield return MapObjectIds.ExtractFiles(files);
        string map = WriteMap(fixture, name, files); byte[] before = File.ReadAllBytes(map), backup = File.ReadAllBytes(map + ".sebak");
        using var editor = new MapArchiveEditor(map); var result = MapObjectIds.Extract(editor);
        check(editor.ReadOnly && before.SequenceEqual(File.ReadAllBytes(map)) && backup.SequenceEqual(File.ReadAllBytes(map + ".sebak")), "Oct7 real MPQ extraction preserves map and backup: " + name);
        yield return result;
    }
    private static string WriteMap(string fixture, string name, (string Name, uint Locale, byte[] Data)[] files)
    {
        string map = Path.Combine(fixture, name + ".w3x"); MapArchiveEditor.CreateArchive(map);
        using var setup = new MapArchiveEditor(map) { ReadOnly = false };
        foreach (var file in files) setup.WriteEntry(file.Name, file.Data, file.Locale);
        return map;
    }
    private static (string Name, uint Locale, byte[] Data)[] NativeAssets()
    {
        var abilitySlk = new StringBuilder("ID;PWXL;N;E\nB;X2;Y558;D0\nC;X1;Y1;K\"alias\"\nC;X2;K\"code\"\nC;X1;Y2;K\"AHdr\"\nC;X2;K\"AHdr\"\nC;X1;Y3;K\"ANdr\"\nC;X2;K\"AHdr\"\n");
        int row = 4;
        for (int i = 100; i <= 178; i++, row++) abilitySlk.Append($"C;X1;Y{row};K\"A{i}\"\nC;X2;K\"A{i}\"\n");
        for (int i = 200; i <= 675; i++, row++) abilitySlk.Append($"C;X1;Y{row};K\"A{i}\"\nC;X2;K\"A{i}\"\n");
        abilitySlk.Append("E\n");

        var buffSlk = new StringBuilder("ID;PWXL;N;E\nB;X2;Y480;D0\nC;X1;Y1;K\"alias\"\nC;X2;K\"code\"\nC;X1;Y2;K\"Bmlt\"\nC;X2;K\"Bmlt\"\n");
        for (int i = 100; i <= 577; i++) buffSlk.Append($"C;X1;Y{i - 97};K\"B{i}\"\nC;X2;K\"B{i}\"\n");
        buffSlk.Append("E\n");

        var profile = new StringBuilder();
        profile.Append("[Bmlt]\nBufftip=空中锁镣\nBuffubertip=\"该单位已受空中锁镣禁锢，无法移动或攻击，并且不断受到伤害。\"\n");
        profile.Append("[AHdr]\nName=魔法吸吮\nTip=魔法吸吮(|cffffcc00N|r) - [|cffffcc00等级 1|r],魔法吸吮(|cffffcc00N|r) - [|cffffcc00等级 2|r],魔法吸吮(|cffffcc00N|r) - [|cffffcc00等级 3|r]\n");
        profile.Append("Ubertip=\"让魔法能量在血魔法师和目标单位之间转移。能每秒吸取敌人<AHdr,DataB1>点魔法值。|n持续<AHdr,Dur1>秒。\",\"让魔法能量在血魔法师和目标单位之间转移。能每秒吸取敌人<AHdr,DataB2>点魔法值。|n持续<AHdr,Dur2>秒。\",\"让魔法能量在血魔法师和目标单位之间转移。能每秒吸取敌人<AHdr,DataB3>点魔法值。|n持续<AHdr,Dur3>秒。\"\n");
        foreach (string id in new[] { "BHbh", "BHtb", "BNhe", "Bdbb", "Bdbl", "Bdbm" })
            profile.Append($"[{id}]\nBufftip={id}\nBuffubertip=狀態說明\n");
        for (int i = 100; i <= 178; i++)
            profile.Append($"[A{i}]\nName=技能{i}\nUbertip=說明{i}\n");

        return new[] {
            Text("Units\\AbilityData.slk", abilitySlk.ToString()),
            Text("Units\\AbilityBuffData.slk", buffSlk.ToString()),
            Text("Units\\humanabilitystrings.txt", profile.ToString())
        };
    }
    private static MapObjectIdEntry? Find(MapObjectIdResult result, string id, string kind, uint locale = 0) => result.Entries.SingleOrDefault(e => e.Id == id && e.Kind == kind && e.Locale == locale);
    private static (string, uint, byte[]) Text(string name, string text, uint locale = 0) => (name, locale, Encoding.UTF8.GetBytes(text));
    private static (string, uint, byte[]) Text(string name, byte[] data, uint locale = 0) => (name, locale, data);
    private static string Slk(string header, params string[] ids) => "ID;PWXL;N;E\nC;X1;Y1;K\"" + header + "\"\n" + string.Join("", ids.Select((id, i) => $"C;X1;Y{i + 2};K\"{id}\"\n")) + "E\n";
    private static byte[] Effect(string parent, string id, params (string Field, string Value)[] modifications)
    {
        using var bytes = new MemoryStream(); using var writer = new BinaryWriter(bytes, Encoding.UTF8, true);
        writer.Write(2); writer.Write(0); writer.Write(1); writer.Write(Encoding.ASCII.GetBytes(parent)); writer.Write(Encoding.ASCII.GetBytes(id)); writer.Write(modifications.Length);
        foreach (var modification in modifications) { writer.Write(Encoding.ASCII.GetBytes(modification.Field)); writer.Write(3); writer.Write(Encoding.UTF8.GetBytes(modification.Value)); writer.Write((byte)0); writer.Write(Encoding.ASCII.GetBytes(id)); }
        return bytes.ToArray();
    }
    private static void Pump(Task task, Application app)
    {
        if (!task.IsCompleted) { var frame = new DispatcherFrame(); task.ContinueWith(_ => app.Dispatcher.BeginInvoke(new Action(() => frame.Continue = false)), TaskScheduler.Default); Dispatcher.PushFrame(frame); }
        task.GetAwaiter().GetResult();
    }
}
