using System.Buffers.Binary;
using System.IO;
using System.Text;
using war3launcherWPF.Services;

internal static class MapObjectIdTests
{
    public static byte[] ObjectFile(string parent, string id, bool extended, int version, params (string Field, int Level, string Value)[] fields)
    {
        using var output = new MemoryStream(); using var writer = new BinaryWriter(output, Encoding.UTF8, true);
        writer.Write(version); writer.Write(0); writer.Write(1);
        writer.Write(Encoding.ASCII.GetBytes(parent)); writer.Write(Encoding.ASCII.GetBytes(id));
        if (version == 3) { writer.Write(2); writer.Write(17); writer.Write(0); }
        writer.Write(fields.Length);
        foreach (var field in fields) {
            writer.Write(Encoding.ASCII.GetBytes(field.Field)); writer.Write(3);
            if (extended) { writer.Write(field.Level); writer.Write(0); }
            writer.Write(Encoding.UTF8.GetBytes(field.Value)); writer.Write((byte)0);
            writer.Write(Encoding.ASCII.GetBytes(id));
        }
        return output.ToArray();
    }
    public static void Run(string fixture, Action<bool, string> check)
    {
        MapEditorExportTests.Run(fixture, check);
        static (string, uint, byte[]) Text(string path, string value, uint locale = 0) => (path, locale, Encoding.UTF8.GetBytes(value));
        var files = new List<(string, uint, byte[])> {
            Text("Units\\ItemData.slk", "ID;PWXL;N;E\nB;X2;Y2\nC;X1;Y1;K\"itemID\"\nC;X2;K\"Name\"\nC;X1;Y2;K\"I001\"\nC;X2;K\"原始名稱\"\nE\n"),
            Text("Units\\ItemStrings.txt", "[I001]\nName=\"|cffff0000神器[第一階];測試|r\"\nUbertip=\"攻擊+50|n附加效果\"\n[I002]\nName=第二件\n"),
            Text("Units\\HumanUnitStrings.txt", "[H001]\nName=英雄\nPropernames=稱謂一,稱謂二[方括號]\n"),
            Text("Units\\HumanAbilityStrings.txt", "[A001]\nName=基礎技能\nUbertip1=等級一\nUbertip2=等級二\n"),
            Text("war3map.wts", "STRING 5\n// editor comment\n{\n技能中文名稱\n}\nSTRING 6\n{\n多行\n說明 [x]\n}\n"),
            ("war3map.w3a", 0, ObjectFile("A001", "A002", true, 2, ("anam",0,"TRIGSTR_0005"), ("aub1",1,"TRIGSTR_006"), ("aub1",2,"第二級簡介"))),
            ("war3map.w3u", 0, ObjectFile("H001", "H002", false, 3, ("unam",0,"新增英雄"), ("upro",0,"新稱謂"))),
            ("war3map.w3t", 0, ObjectFile("I001", "I003", false, 2, ("unam",0,"自訂物品"))),
            ("war3map.w3h", 0, ObjectFile("Bfoo", "B001", false, 2, ("fnam",0,"狀態效果"))),
            ("war3map.w3d", 0, ObjectFile("Dfoo", "D001", true, 2, ("dnam",0,"裝飾"))),
            ("war3map.w3b", 0, ObjectFile("bfoo", "b001", false, 2, ("bnam",0,"破壞物"))),
            ("war3map.w3q", 0, ObjectFile("Rfoo", "R001", true, 2, ("gnam",1,"科技"))),
            Text("Units\\UnitMetaData.slk", "not objects"),
            Text("Unrelated\\ItemStrings.txt", "[FAKE]\nName=不可加入"),
            Text("war3map.j", "call CreateUnit(Player(0),'FAKE',0,0,0)")
        };
        var result = MapObjectIds.ExtractFiles(files);
        MapObjectIdEntry Find(string id) => result.Entries.Single(row => row.Id == id);
        check(result.Warnings.Count == 0 && result.Entries.Count == 11, "ID extractor merges SLK, profiles and all seven binary object classes without unrelated metadata/script rows");
        check(Find("I001").Name == "神器[第一階];測試" && Find("I001").Description == "攻擊+50\n附加效果", "profile overrides SLK display text and preserves brackets/semicolons while removing Warcraft color markup");
        check(Find("H001").HeroTitle == "稱謂一,稱謂二[方括號]", "hero proper names preserve multiple titles and brackets");
        check(Find("A001").Description == "等級一\n等級二", "ability profile includes descriptions for multiple levels");
        check(Find("A002").Name == "技能中文名稱" && Find("A002").Description == "多行\n說明 [x]\n第二級簡介", "binary ability levels resolve WTS references including extra leading zeroes");
        check(Find("H002").Name == "新增英雄" && Find("H002").HeroTitle == "新稱謂", "Reforged v3 unknown integer array is skipped without desynchronizing object fields");
        check(Find("I003").Description == Find("I001").Description && Find("I003").BaseId == "I001", "custom objects inherit available parent descriptions without losing base rawcode");
        check(Find("B001").Kind == "特效" && Find("D001").Kind == "裝飾物" && Find("b001").Kind == "破壞物" && Find("R001").Kind == "科技", "buff, doodad, destructable and upgrade classifications and extended records are correct");
        check(MapObjectIds.RawcodeNumber("hfoo") == 1751543663u && Find("A002").HexId == "0x41303032" && Find("A002").JassId == "'A002'", "rawcode integer uses JASS big-endian order and exact four-character copy format");
        var same = MapObjectIds.ExtractFiles(new[] {
            Text("Units\\ItemStrings.txt", "[i001]\nName=小寫\n[I001]\nName=大寫\n"),
            Text("Units\\ItemStrings.txt", "[I001]\nName=在地名稱\n", 1028),
            Text("war3map.wts", "STRING 1\n{\n本地技能\n}\n", 1028),
            ("war3map.w3a", 1028u, ObjectFile("AHbz","A003",true,2,("anam",0,"TRIGSTR_001")))
        });
        check(same.Entries.Count == 4 && same.Entries.Count(e => e.Id == "I001") == 2 && same.Entries.Single(e => e.Id == "i001").Name == "小寫", "case-sensitive rawcodes and localized variants remain separate");
        check(same.Entries.Single(e => e.Id == "A003").Name == "本地技能", "WTS resolution uses the object's matching MPQ locale");
        var fallback = MapObjectIds.ExtractFiles(new[] {
            Text("Units\\HumanUnitStrings.txt", "[H001]\nName=中性名稱\nUbertip=中性簡介\n"),
            Text("Units\\HumanUnitStrings.txt", "[H001]\nName=本地名稱\n", 1028)
        });
        check(fallback.Entries.Single(e => e.Locale == 1028).Name == "本地名稱" && fallback.Entries.Single(e => e.Locale == 1028).Description == "中性簡介",
            "localized objects inherit missing fields from the same neutral-locale ID");
        Encoding.RegisterProvider(CodePagesEncodingProvider.Instance);
        foreach (int codePage in new[] { 54936, 950 }) {
            var encoded = MapObjectIds.ExtractFiles(new[] { ("Units\\ItemStrings.txt", 0u,
                Encoding.GetEncoding(codePage).GetBytes("[I500]\nName=中文名稱\n")) }, legacyCodePage: codePage);
            check(encoded.Entries.Single().Name == "中文名稱", "legacy Chinese profile encoding can be selected explicitly: " + codePage);
        }
        var layered = MapObjectIds.ExtractFiles(new[] {
            Text("Units\\ItemStrings.txt", "[I000]\nName=父物品\nUbertip=父簡介\n"),
            ("war3map.w3t", 0u, ObjectFile("I000","I001",false,2)),
            ("war3mapskin.w3t", 0u, ObjectFile("I001","I002",false,2,("unam",0,"")))
        });
        check(layered.Entries.Single(e => e.Id == "I002").Name == "" && layered.Entries.Single(e => e.Id == "I002").Description == "父簡介", "skin objects inherit multiple parent generations but explicit empty text does not resurrect a base name");
        var cycle = MapObjectIds.ExtractFiles(new[] {
            ("war3map.w3u", 0u, ObjectFile("H002","H001",false,2)),
            ("war3mapskin.w3u", 0u, ObjectFile("H001","H002",false,2))
        });
        check(cycle.Entries.Count == 2 && cycle.Entries.All(e => e.Name == ""), "cyclic base IDs terminate and leave unavailable text empty");
        var valid = Text("Units\\ItemStrings.txt", "[I010]\nName=有效\n");
        byte[] truncated = ObjectFile("hfoo","h001",false,2,("unam",0,"測試")); Array.Resize(ref truncated, truncated.Length - 2);
        byte[] invalidId = ObjectFile("hfoo","h001",false,2); invalidId[16] = 0xff;
        foreach (var bad in new[] {
            ("war3map.w3u", 0u, truncated),
            ("war3map.w3u", 0u, invalidId),
            ("war3map.w3t", 0u, new byte[] { 2,0,0,0,255,255,255,127 }),
            Text("Units\\UnitUI.slk", "ID;PWXL;N;E\nC;X999999999;Y1;K\"unitID\"\n"),
            Text("Units\\AbilityData.slk", "ID;PWXL;N;E\nC;Xx;Y1;K\"ID\"\n"),
            Text("war3map.wts", "STRING 1\n{\nfirst\n}\nSTRING 1\n{\nsecond\n}\n"),
            Text("war3map.wts", "STRING 1\n{\nmissing end")
        }) {
            var partial = MapObjectIds.ExtractFiles(new[] { valid, bad });
            check(partial.Entries.Count == 1 && partial.Entries[0].Name == "有效" && partial.Warnings.Count == 1, "malformed resource reports a warning and preserves valid sources: " + bad.Item1);
        }
        var escaped = MapObjectIds.ExtractFiles(new[] { Text("Units\\ItemData.slk",
            "ID;PWXL;N;E\nC;X1;Y1;K\"itemID\"\nC;X2;K\"Name\"\nC;X1;Y2;K\"I100\"\nC;X2;K\"測試;;字元\"\"引號\"\"\nE\n") });
        check(escaped.Entries.Single().Name == "測試;字元\"引號\"", "SYLK escaped semicolon and doubled quote are decoded as display text");
        var hostile = Find("I001") with { Name = "<script>alert(1)</script>", HeroTitle = "=HYPERLINK(\"bad\")", Description = "\"quoted\"\nnext" };
        string html = MapObjectIds.Html(new[] { hostile }, "<img src=x onerror=alert(1)>");
        check(!html.Contains("<script>alert") && !html.Contains("<img src=x") && html.Contains("&lt;script&gt;") && html.Contains("charset=\"utf-8\""), "HTML report escapes map name and all untrusted object text and declares Unicode");
        string csv = MapObjectIds.Csv(new[] { hostile });
        check(csv.Contains("'=HYPERLINK") && csv.Contains("\"\"quoted\"\"") && csv.Contains("\nnext"), "CSV report prevents spreadsheet formulas and preserves quotes and multiline descriptions");
        using (var cts = new CancellationTokenSource()) {
            cts.Cancel(); bool canceled = false;
            try { MapObjectIds.ExtractFiles(files, cts.Token); } catch (OperationCanceledException) { canceled = true; }
            check(canceled, "ID extraction observes cancellation before returning any results");
        }
        string root = Path.Combine(fixture, "ID提取"); Directory.CreateDirectory(root);
        var imports = files.Where(f => f.Item1 != "war3map.j" && !f.Item1.Contains("Unrelated")).Select((f,i) => {
            string local = Path.Combine(root, i + ".bin"); File.WriteAllBytes(local,f.Item3); return (local,f.Item1);
        }).ToArray();
        string map = Path.Combine(root,"中文地圖.mpq");
        MapArchiveEditor.CreateArchive(map, files:imports); byte[] before = File.ReadAllBytes(map);
        using var editor = new MapArchiveEditor(map);
        var archiveResult = MapObjectIds.Extract(editor);
        check(archiveResult.Entries.Count == result.Entries.Count && archiveResult.Warnings.Count == 0 && archiveResult.Entries.Single(e => e.Id == "H002").Name == "新增英雄", "ID extraction reads real MPQ resources in a Unicode path through the embedded native core");
        check(before.SequenceEqual(File.ReadAllBytes(map)) && !File.Exists(map + ".sebak") && editor.ReadOnly, "ID analysis neither mutates the map nor creates a backup in read-only mode");
        // Validate production SYLK/profile syntax against representative Warcraft SLK/TXT tables.
        var unitSlk = new StringBuilder("ID;PWXL;N;E\nB;X3;Y602;D0\nC;X1;Y1;K\"unitID\"\nC;X2;K\"sortUI\"\nC;X3;K\"file\"\nC;X1;Y2;K\"Hblm\"\nC;X2;K\"h1\"\nC;X3;K\"units\\human\\HeroBloodElf\\HeroBloodElf\"\n");
        for (int i = 0; i < 600; i++) unitSlk.Append($"C;X1;Y{i + 3};K\"u{i:D3}\"\nC;X2;K\"u\"\nC;X3;K\"unit\"\n");
        unitSlk.Append("E\n");
        var itemSlk = new StringBuilder("ID;PWXL;N;E\nB;X2;Y451;D0\nC;X1;Y1;K\"itemID\"\nC;X2;K\"class\"\n");
        for (int i = 0; i < 450; i++) itemSlk.Append($"C;X1;Y{i + 2};K\"i{i:D3}\"\nC;X2;K\"Permanent\"\n");
        itemSlk.Append("E\n");
        var production = MapObjectIds.ExtractFiles(new[] {
            Text("Units\\UnitUI.slk", unitSlk.ToString()),
            Text("Units\\HumanUnitStrings.txt", "[Hblm]\nName=血魔法師\nPropernames=凱爾薩斯,埃爾林\nUbertip=\"神秘的英雄，擅長控制火焰與魔法。\"\n"),
            Text("Units\\ItemData.slk", itemSlk.ToString()),
            Text("Units\\ItemStrings.txt", "[i000]\nName=攻擊之爪\nUbertip=\"增加英雄攻擊力。\"\n")
        });
        check(production.Warnings.Count == 0 && production.Entries.Count > 1000 && production.Entries.Any(e => e.Id == "Hblm" && e.HeroTitle.Length > 0), "real Warcraft SYLK and Chinese profile assets parse with hero names and over 1000 IDs");
    }
}
