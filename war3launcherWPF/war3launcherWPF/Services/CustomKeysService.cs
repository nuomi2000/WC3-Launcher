using System.IO;
using System.Text;
using Microsoft.Win32;
using static war3launcherWPF.Services.SafeArchiveIo;

namespace war3launcherWPF.Services;

public sealed class CustomKeyGridLayout
{
    public string[] Slots { get; init; } = new string[12];

    public string GetKey(int x, int y) => Slots[Math.Clamp(y, 0, 2) * 4 + Math.Clamp(x, 0, 3)] ?? string.Empty;

    public void SetKey(int x, int y, string key) =>
        Slots[Math.Clamp(y, 0, 2) * 4 + Math.Clamp(x, 0, 3)] = (key ?? string.Empty).Trim().ToUpperInvariant();

    public CustomKeyGridLayout Clone()
    {
        var copy = new string[12];
        Array.Copy(Slots, copy, Math.Min(Slots.Length, 12));
        return new() { Slots = copy };
    }

    public string? Validate()
    {
        if (Slots == null || Slots.Length != 12) return "指令面板必須包含完整的 12 格按鍵設定。";
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        for (int i = 0; i < 12; i++)
        {
            string k = (Slots[i] ?? string.Empty).Trim().ToUpperInvariant();
            if (k.Length != 1 || k[0] < 'A' || k[0] > 'Z')
                return $"第 {(i / 4) + 1} 列第 {(i % 4) + 1} 格請輸入單一英文字母（A–Z）。";
            if (!seen.Add(k))
                return $"按鍵「{k}」在 4×3 指令面板中重複出現，會導致攻擊／移動與技能熱鍵衝突。";
        }
        return null;
    }

    public static CustomKeyGridLayout CreateMobaQwerPreset() =>
        new() { Slots = ["M", "S", "H", "A", "P", "D", "F", "G", "Q", "W", "E", "R"] };

    public static CustomKeyGridLayout CreateFullLeftGridPreset() =>
        new() { Slots = ["Q", "W", "E", "R", "A", "S", "D", "F", "Z", "X", "C", "V"] };
}

public sealed record CustomKeysStatus(
    bool FileExists, string FilePath, long FileSizeBytes, int SectionCount, bool RegistryEnabled, int BackupCount);

public static class CustomKeysService
{
    public const string FileName = "CustomKeys.txt";
    public const string DefaultGameplayRegistrySubKey = @"Software\Blizzard Entertainment\Warcraft III\Gameplay";

    private sealed record AbilitySlotEntry(string RawCode, int X, int Y, bool HasUnhotkey = false, bool HasResearch = false, string? Comment = null);
    private static readonly AbilitySlotEntry[] StandardEntries = BuildStandardEntries();

    private static AbilitySlotEntry[] BuildStandardEntries()
    {
        var list = new List<AbilitySlotEntry>(160);
        // Common commands: "Code:X,Y:Comment" (trailing '!' on Code sets HasUnhotkey).
        foreach (string item in (string[])[
            "CmdMove:0,0:移動", "CmdStop:1,0:停止", "CmdHoldPos:2,0:駐守位置", "CmdAttack:3,0:攻擊",
            "CmdPatrol:0,1:巡邏", "CmdAttackGround:2,1:攻擊地面", "CmdSelectSkill:3,1:英雄學習技能選單",
            "CmdBuild:0,2:通用建造", "CmdBuildHuman:0,2:人類建造", "CmdBuildOrc:0,2:獸族建造",
            "CmdBuildNightElf:0,2:夜精靈建造", "CmdBuildUndead:0,2:不死族召喚建築",
            "Ahar!:3,1:採集／歸還資源", "Ahrl!:3,1:食屍鬼採集", "Arep!:1,1:修理"
        ])
        {
            string[] p = item.Split(':');
            bool un = p[0].EndsWith('!');
            list.Add(new(un ? p[0][..^1] : p[0], p[1][0] - '0', p[1][2] - '0', HasUnhotkey: un, Comment: p[2]));
        }

        void Hero(string name, params string[] skills)
        {
            for (int i = 0; i < skills.Length; i++)
            {
                string[] p = skills[i].Split(':');
                int at = p[0].IndexOf('@');
                int x = at >= 0 ? p[0][at + 1] - '0' : i;
                string head = at >= 0 ? p[0][..at] : p[0];
                bool un = head.EndsWith('!');
                list.Add(new(un ? head[..^1] : head, x, 2, HasUnhotkey: un, HasResearch: true, Comment: $"{name} - {p[1]}"));
            }
        }

        void AddTinker(string baseCode, string? upgPrefix, int x, bool un, string label)
        {
            list.Add(new(baseCode, x, 2, HasUnhotkey: un, HasResearch: true, Comment: $"地精修補匠 - {label}"));
            if (upgPrefix != null)
                for (int lv = 1; lv <= 3; lv++)
                    list.Add(new($"{upgPrefix}{lv}", x, 2, HasUnhotkey: un, Comment: $"地精修補匠 - {label} (工程升級 Lv{lv})"));
        }

        void Unit(string name, params string[] spells)
        {
            foreach (string s in spells)
            {
                string[] p = s.Split(':');
                bool un = p[0].EndsWith('!');
                list.Add(new(un ? p[0][..^1] : p[0], p[1][0] - '0', 2, HasUnhotkey: un, Comment: $"{name} - {p[2]}"));
            }
        }

        Hero("聖騎士", "AHhb:聖光術", "AHds!:神聖護甲", "AHad:專注光環", "AHre:復活術");
        Hero("大法師", "AHbz:暴風雪", "AHwe:召喚水元素", "AHab:輝煌光環", "AHmt:群體傳送");
        Hero("山丘之王", "AHtb:風暴之錘", "AHtc:雷霆一擊", "AHbh:重擊", "AHav!:天神下凡");
        Hero("血法師", "AHfs:烈焰風暴", "AHbn:放逐", "AHdr:法力虹吸", "AHpx:召喚鳳凰");
        Hero("劍聖", "AOwk:疾風步", "AOmi:鏡像", "AOcr:致命一擊", "AOww:劍刃風暴");
        Hero("先知", "AOcl:閃電鏈", "AOfs:透視", "AOsf:野性之魂", "AOeq:地震");
        Hero("牛頭人酋長", "AOsh:震盪波", "AOws:戰爭踐踏", "AOae:耐久光環", "AOre:重生");
        Hero("暗影獵手", "AOhw:治療波", "AOhx:妖術", "AOsw:毒蛇守衛", "AOvd:巫毒");
        Hero("死亡騎士", "AUdc:死亡纏繞", "AUdp:死亡契約", "AUau:邪惡光環", "AUan:操縱死屍");
        Hero("巫妖", "AUfn:霜凍新星", "AUfu!:霜凍護甲", "AUdr:黑暗儀式", "AUdd:死亡凋零");
        Hero("恐懼魔王", "AUcs:腐臭蜂群", "AUsl:睡眠", "AUav:吸血光環", "AUin:地獄火");
        Hero("地穴領主", "AUim:穿刺", "AUts:尖刺甲殼", "AUcb!:腐屍甲蟲", "AUls:蝗蟲群");
        Hero("惡魔獵人", "AEmb:法力燃燒", "AEim!:獻祭", "AEev:閃避", "AEme:變身");
        Hero("叢林守護者", "AEer:糾纏根鬚", "AEfn:自然之力", "AEah:荊棘光環", "AEtq:寧靜");
        Hero("月之女祭司", "AEst:偵察", "AEfa!:灼熱之箭", "AEar:強擊光環", "AEsf:群星墜落");
        Hero("守望者", "AEfk:刀扇", "AEbl:閃爍", "AEsh:暗影突襲", "AEsv:復仇之魂");
        Hero("納迦女海巫", "ANfl:叉狀閃電", "ANfa!:冰霜之箭", "ANms!:法力護盾", "ANto:龍捲風");
        Hero("黑暗遊俠", "ANsi:沉默", "ANba!:黑暗之箭", "ANdr:生命汲取", "ANch:魅惑");
        Hero("熊貓酒仙", "ANbf:火焰呼吸", "ANdh:醉酒雲霧", "ANdb:醉拳", "ANef:火土風暴");
        Hero("馴獸師", "ANsg:召喚戰熊", "ANsq:召喚豪豬", "ANsw:召喚戰鷹", "ANst:驚嚇奔踏");
        Hero("深淵領主", "ANrf:火焰雨", "ANht:恐懼嚎叫", "ANca:分裂攻擊", "ANdo:末日審判");
        AddTinker("ANsy", "ANs", 0, false, "口袋工廠");
        AddTinker("ANcs", "ANc", 1, false, "導彈群");
        AddTinker("ANeg", null, 2, false, "工程升級");
        AddTinker("ANrg", "ANg", 3, true, "機器地精");
        Hero("火焰領主", "ANso@0:靈魂燃燒", "ANlm@1:召喚熔岩怪", "ANic!@2:燃燒之灰 (被動)", "ANia!@2:燃燒之灰 (箭矢自動施法)", "ANvc@3:火山爆發");
        Hero("煉金術士", "ANhs:治療噴霧", "ANab:酸性炸彈", "ANcr:化學狂暴", "ANtm:點金術");

        Unit("步兵", "Adef!:0:舉盾防禦");
        Unit("牧師", "Ahea!:0:治療", "Adis:1:驅散魔法", "Ainf!:2:心靈之火");
        Unit("女巫", "Aslo!:0:減速", "Aivs:1:隱形術", "Aply:2:變形術");
        Unit("破法者", "Asps!:0:竊取魔法");
        Unit("狼騎兵", "Aens:0:誘捕網");
        Unit("薩滿", "Aprg:0:淨化 (RoC)", "Apg2:0:淨化 (TFT)", "Alsh:1:閃電護盾", "Ablo!:2:嗜血術");
        Unit("巫醫", "Aeye:0:偵察守衛", "Asta:1:靜止陷阱", "Ahwd:2:治療守衛");
        Unit("死靈法師", "Arai!:0:復活死屍", "Auhf:1:邪惡狂熱", "Acri:2:殘廢");
        Unit("女妖", "Acrs!:0:詛咒", "Aams:1:反魔法外殼 (RoC)", "Aam2:1:反魔法外殼 (TFT)", "Apos:2:佔據 (RoC)", "Aps2:2:佔據 (TFT)");
        Unit("樹妖", "Aadm!:0:驅逐魔法");
        Unit("利爪德魯伊", "Aroa:0:咆哮", "Arej:1:回春術", "Abrf!:3:熊形態");
        Unit("猛禽德魯伊", "Afae!:0:精靈之火", "Acyc:1:颶風術", "Arav!:3:烏鴉形態");
        return list.ToArray();
    }

    private static string ResolveBaseDir(string basePath) =>
        string.IsNullOrWhiteSpace(basePath) ? GameDirectory.Current : Path.GetFullPath(basePath);

    private static string ResolveSubKey(string? overrideKey) =>
        string.IsNullOrWhiteSpace(overrideKey) ? DefaultGameplayRegistrySubKey : overrideKey;

    public static string GetCustomKeysPath(string basePath) => Path.Combine(ResolveBaseDir(basePath), FileName);
    public static string GetBackupDirectory(string basePath) => Path.Combine(ResolveBaseDir(basePath), "Backups", "CustomKeys");

    public static CustomKeysStatus InspectStatus(string basePath, string? registrySubKeyOverride = null)
    {
        string filePath = GetCustomKeysPath(basePath), bakDir = GetBackupDirectory(basePath);
        bool exists = File.Exists(filePath);
        long size = 0;
        int sections = 0, backupCount = 0;
        if (exists)
        {
            try
            {
                size = new FileInfo(filePath).Length;
                if (size is > 0 and <= 4 * 1024 * 1024)
                    sections = File.ReadLines(filePath).Select(l => l.Trim()).Count(t => t.Length >= 3 && t[0] == '[' && t[^1] == ']');
            }
            catch { }
        }
        if (Directory.Exists(bakDir))
            try { backupCount = Directory.EnumerateFiles(bakDir, "*.txt").Count(); } catch { }
        return new(exists, filePath, size, sections, ReadRegistryCustomKeysEnabled(registrySubKeyOverride), backupCount);
    }

    public static bool ReadRegistryCustomKeysEnabled(string? registrySubKeyOverride = null)
    {
        try
        {
            using var key = Registry.CurrentUser.OpenSubKey(ResolveSubKey(registrySubKeyOverride), writable: false);
            return key?.GetValue("CustomKeys") switch
            {
                int i => i != 0,
                uint u => u != 0,
                string s => s == "1" || s.Equals("true", StringComparison.OrdinalIgnoreCase),
                _ => false
            };
        }
        catch { return false; }
    }

    public static void WriteRegistryCustomKeysEnabled(bool enabled, string? registrySubKeyOverride = null)
    {
        using var key = Registry.CurrentUser.CreateSubKey(ResolveSubKey(registrySubKeyOverride), writable: true);
        key?.SetValue("CustomKeys", enabled ? 1 : 0, RegistryValueKind.DWord);
    }

    public static string GenerateCustomKeysContent(CustomKeyGridLayout layout, bool includeButtonPositions = false)
    {
        ArgumentNullException.ThrowIfNull(layout);
        if (layout.Validate() is string err) throw new InvalidDataException(err);

        var sb = new StringBuilder(16384);
        sb.AppendLine("// ============================================================================");
        sb.AppendLine("// Warcraft III 1.27a CustomKeys.txt — 由魔獸啟動器視覺化改鍵產生器自動建立");
        sb.AppendLine($"// 產生時間：{DateTime.Now:yyyy-MM-dd HH:mm:ss}");
        string[] rowNames = ["上列 (Y=0)", "中列 (Y=1)", "下列 (Y=2)"];
        for (int y = 0; y < 3; y++)
            sb.AppendLine($"// {rowNames[y]}: {layout.GetKey(0, y)} / {layout.GetKey(1, y)} / {layout.GetKey(2, y)} / {layout.GetKey(3, y)}");
        sb.AppendLine("// 僅覆寫熱鍵綁定，完整保留玩家既有中英文語言包技能說明文字。");
        sb.AppendLine("// ============================================================================");
        sb.AppendLine();

        foreach (var e in StandardEntries)
        {
            string key = layout.GetKey(e.X, e.Y);
            if (!string.IsNullOrEmpty(e.Comment)) sb.AppendLine($"// {e.Comment}");
            sb.AppendLine($"[{e.RawCode}]").AppendLine($"Hotkey={key}");
            if (e.HasUnhotkey)
            {
                sb.AppendLine($"Unhotkey={key}");
                if (includeButtonPositions) sb.AppendLine($"Unbuttonpos={e.X},{e.Y}");
            }
            if (e.HasResearch)
            {
                sb.AppendLine($"Researchhotkey={key}");
                if (includeButtonPositions) sb.AppendLine($"Researchbuttonpos={e.X},0");
            }
            if (includeButtonPositions) sb.AppendLine($"Buttonpos={e.X},{e.Y}");
            sb.AppendLine();
        }
        return sb.ToString();
    }

    public static (string WrittenPath, string? BackupPath, int SectionCount) SaveToGameDirectory(
        string basePath, CustomKeyGridLayout layout, bool includeButtonPositions = false,
        bool? setRegistryEnabled = null, string? registrySubKeyOverride = null)
    {
        if (string.IsNullOrWhiteSpace(basePath)) throw new ArgumentException("遊戲目錄無效。", nameof(basePath));
        string content = GenerateCustomKeysContent(layout, includeButtonPositions);
        string targetPath = GetCustomKeysPath(basePath);
        MapArchiveEditor.RejectExportLinks(targetPath, allowCloudAncestors: true);

        string? backupPath = null;
        if (File.Exists(targetPath))
        {
            string bakDir = GetBackupDirectory(basePath);
            EnsureSafeDirectory(bakDir);
            backupPath = Path.Combine(bakDir, $"CustomKeys-{DateTime.Now:yyyyMMdd-HHmmss}-{Guid.NewGuid().ToString("N")[..6]}.txt");
            File.Copy(targetPath, backupPath, overwrite: true);
        }

        AtomicWriteUtf8(targetPath, content);
        if (setRegistryEnabled.HasValue) WriteRegistryCustomKeysEnabled(setRegistryEnabled.Value, registrySubKeyOverride);
        return (targetPath, backupPath, StandardEntries.Length);
    }

    public static CustomKeyGridLayout? TryReadGridFromExistingFile(string basePath)
    {
        string path = GetCustomKeysPath(basePath);
        if (!File.Exists(path)) return null;
        try
        {
            if (new FileInfo(path).Length is <= 0 or > 4 * 1024 * 1024) return null;
            var codeToHotkey = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
            string currentSection = string.Empty;
            foreach (string rawLine in File.ReadLines(path))
            {
                string t = rawLine.Trim();
                if (t.Length == 0 || t.StartsWith("//", StringComparison.Ordinal) || t[0] == ';') continue;
                if (t.Length >= 3 && t[0] == '[' && t[^1] == ']') { currentSection = t[1..^1].Trim(); continue; }
                if (currentSection.Length > 0 && t.StartsWith("Hotkey=", StringComparison.OrdinalIgnoreCase))
                {
                    string val = t["Hotkey=".Length..].Split(',')[0].Trim().ToUpperInvariant();
                    if (val.Length == 1 && val[0] is >= 'A' and <= 'Z') codeToHotkey[currentSection] = val;
                }
            }
            if (codeToHotkey.Count == 0) return null;

            var layout = CustomKeyGridLayout.CreateMobaQwerPreset();
            string[] probes = ["CmdMove", "CmdStop", "CmdHoldPos", "CmdAttack", "CmdPatrol", "Arep", "CmdAttackGround", "CmdSelectSkill", "AHhb", "AHds", "AHad", "AHre"];
            for (int i = 0; i < probes.Length; i++)
                if (codeToHotkey.TryGetValue(probes[i], out string? k)) layout.SetKey(i % 4, i / 4, k);
            return layout;
        }
        catch { return null; }
    }

    public static bool RestoreLatestBackupOrDisable(string basePath, bool disableRegistry = true, string? registrySubKeyOverride = null)
    {
        string targetPath = GetCustomKeysPath(basePath), bakDir = GetBackupDirectory(basePath);
        bool restored = false;
        if (Directory.Exists(bakDir))
        {
            MapArchiveEditor.RejectExportLinks(bakDir, allowCloudAncestors: true);
            if (new DirectoryInfo(bakDir).EnumerateFiles("*.txt", SafeEnumFlat).OrderByDescending(f => f.LastWriteTimeUtc).FirstOrDefault() is { } latest)
            {
                MapArchiveEditor.RejectExportLinks(latest.FullName, allowCloudAncestors: true);
                AtomicWrite(targetPath, tmp => File.Copy(latest.FullName, tmp, overwrite: true));
                restored = true;
            }
        }
        if (disableRegistry) WriteRegistryCustomKeysEnabled(false, registrySubKeyOverride);
        return restored;
    }
}
