using System.IO;
using System.Text;

namespace war3launcherWPF.Services;

public sealed class WfeLocalisationLabels
{
    public string Damage { get; set; } = "傷害:";
    public string Armour { get; set; } = "防禦:";
    public string AttackReload { get; set; } = "攻擊間隔:";
    public string SpeedBonus { get; set; } = "攻速加成:";
    public string MagicResist { get; set; } = "魔法抗性:";
    public string Vision { get; set; } = "視野:";
    internal Dictionary<string, string> ExtraEntries { get; } = new(StringComparer.OrdinalIgnoreCase);

    public WfeLocalisationLabels Copy()
    {
        var copy = new WfeLocalisationLabels
        {
            Damage = Damage, Armour = Armour, AttackReload = AttackReload,
            SpeedBonus = SpeedBonus, MagicResist = MagicResist, Vision = Vision
        };
        foreach (var kv in ExtraEntries) copy.ExtraEntries[kv.Key] = kv.Value;
        return copy;
    }
}

public static class WfeLocalisationStore
{
    private static readonly (string Key, string ZhTw, string ZhCn, string EnUs)[] DefaultRows =
    [
        ("INDEX", "索引:", "索引:", "Index:"),
        ("ATTACK_RELOAD", "攻擊間隔:", "攻击间隔:", "Attack Cooldown:"),
        ("SPEED_BONUS", "攻速加成:", "攻速加成:", "Attack Speed:"),
        ("MAGIC_RESIST", "魔法抗性:", "魔法抗性:", "Magic Resistance:"),
        ("VISION", "視野:", "视野:", "Vision:"),
        ("COOLDOWN", "冷卻時間:", "冷却时间:", "Cooldown:"),
        ("READY", "準備就緒！", "准备就绪！", "Ready!"),
        ("NO_MANA", "法力不足！", "法力不足！", "No Mana!"),
        ("DURATION", "持續時間:", "持续时间:", "Duration:"),
        ("DAMAGE", "傷害:", "伤害:", "Damage:"),
        ("ARMOUR", "防禦:", "护甲:", "Armor:"),
        ("STRENGTH", "力量:", "力量:", "Strength:"),
        ("AGILITY", "敏捷:", "敏捷:", "Agility:"),
        ("INTELLIGENCE", "智力:", "智力:", "Intelligence:"),
        ("GOLD", "金幣:", "金币:", "Gold:"),
        ("LUMBER", "木材:", "木材:", "Lumber:"),
        ("FOOD", "食物:", "人口:", "Food:"),
        ("GOLD_INCOME_RATE", "金幣收入率:", "金币收入率:", "Gold Income Rate:"),
        ("LUMBER_INCOME_RATE", "木材收入率:", "木材收入率:", "Lumber Income Rate:"),
        ("TIME", "時間:", "时间:", "Time:"),
        ("HEALTH", "生命:", "生命:", "Health:"),
        ("MANA", "法力:", "魔法:", "Mana:")
    ];

    private static readonly (string Key, string Name, Func<WfeLocalisationLabels, string> Get, Action<WfeLocalisationLabels, string> Set)[] LabelFields =
    [
        ("DAMAGE", "傷害標籤", l => l.Damage, (l, v) => l.Damage = v),
        ("ARMOUR", "防禦標籤", l => l.Armour, (l, v) => l.Armour = v),
        ("ATTACK_RELOAD", "攻擊間隔標籤", l => l.AttackReload, (l, v) => l.AttackReload = v),
        ("SPEED_BONUS", "攻速加成標籤", l => l.SpeedBonus, (l, v) => l.SpeedBonus = v),
        ("MAGIC_RESIST", "魔法抗性標籤", l => l.MagicResist, (l, v) => l.MagicResist = v),
        ("VISION", "視野標籤", l => l.Vision, (l, v) => l.Vision = v)
    ];

    private static readonly string[] KeyOrder = DefaultRows.Select(r => r.Key).ToArray();
    private static readonly Dictionary<string, string> ZhTwDefaults = DefaultRows.ToDictionary(r => r.Key, r => r.ZhTw, StringComparer.OrdinalIgnoreCase);
    private static readonly Dictionary<string, string> ZhCnDefaults = DefaultRows.ToDictionary(r => r.Key, r => r.ZhCn, StringComparer.OrdinalIgnoreCase);
    private static readonly Dictionary<string, string> EnUsDefaults = DefaultRows.ToDictionary(r => r.Key, r => r.EnUs, StringComparer.OrdinalIgnoreCase);

    public static WfeLocalisationLabels Preset(string language)
    {
        var dict = language switch { "zh-CN" => ZhCnDefaults, "en-US" => EnUsDefaults, _ => ZhTwDefaults };
        string Pick(string key) => dict.TryGetValue(key, out var val) ? val : ZhTwDefaults[key];
        var labels = new WfeLocalisationLabels();
        foreach (var (key, _, _, set) in LabelFields) set(labels, Pick(key));
        foreach (string key in KeyOrder) labels.ExtraEntries[key] = Pick(key);
        return labels;
    }

    public static string? Validate(WfeLocalisationLabels? labels)
    {
        if (labels == null) return "提示標籤設定不能為空。";
        foreach (var (_, name, get, _) in LabelFields)
        {
            string val = get(labels);
            if (string.IsNullOrWhiteSpace(val)) return $"{name}不能為空。";
            if (val.IndexOfAny(['\r', '\n', '\0']) >= 0) return $"{name}包含無效的控制字元。";
            if (Encoding.UTF8.GetByteCount(val.Trim()) > 128) return $"{name}長度不能超過 128 UTF-8 位元組。";
        }
        return null;
    }

    public static WfeLocalisationLabels Load(string? gameDirectory)
    {
        var result = Preset("zh-TW");
        if (string.IsNullOrWhiteSpace(gameDirectory)) return result;

        foreach (string relative in (string[])[Path.Combine("Mods", "Localisation.ini"), "Localisation.ini"])
        {
            string fullPath = Path.Combine(gameDirectory, relative);
            try
            {
                if (relative.StartsWith("Mods", StringComparison.OrdinalIgnoreCase))
                {
                    string modsDir = Path.Combine(gameDirectory, "Mods");
                    if (Directory.Exists(modsDir) && (File.GetAttributes(modsDir) & FileAttributes.ReparsePoint) != 0) continue;
                }
                if (!File.Exists(fullPath) ||
                    (File.GetAttributes(fullPath) & (FileAttributes.ReparsePoint | FileAttributes.Directory)) != 0 ||
                    new FileInfo(fullPath).Length is <= 0 or > 65536)
                    continue;

                string text = new UTF8Encoding(false, throwOnInvalidBytes: true).GetString(File.ReadAllBytes(fullPath)).TrimStart('\uFEFF');
                if (text.Contains('\0')) continue;

                var parsed = ParseIni(text);
                if (parsed.Count == 0) continue;
                foreach (var kv in parsed) result.ExtraEntries[kv.Key] = kv.Value;
                foreach (var (key, _, _, set) in LabelFields)
                    if (parsed.TryGetValue(key, out var val)) set(result, val);
                return result;
            }
            catch { }
        }
        return result;
    }

    public static void Save(string gameDirectory, WfeLocalisationLabels labels)
    {
        if (string.IsNullOrWhiteSpace(gameDirectory)) throw new InvalidDataException("遊戲資料夾路徑無效。");
        if (Validate(labels) is string error) throw new InvalidDataException(error);

        string modsDir = Path.Combine(gameDirectory, "Mods");
        MapArchiveEditor.RejectExportLinks(modsDir);
        Directory.CreateDirectory(modsDir);
        MapArchiveEditor.RejectExportLinks(modsDir);

        string targetPath = Path.Combine(modsDir, "Localisation.ini");
        MapArchiveEditor.RejectExportLinks(targetPath);

        var merged = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        foreach (string key in KeyOrder)
            merged[key] = labels.ExtraEntries.TryGetValue(key, out var existing) && !string.IsNullOrWhiteSpace(existing)
                ? existing : ZhTwDefaults[key];
        foreach (var (key, _, get, _) in LabelFields) merged[key] = get(labels).Trim();

        var sb = new StringBuilder("[LOCALISATION]\r\n");
        foreach (string key in KeyOrder) sb.Append(key).Append(" = ").Append(merged[key]).Append("\r\n");

        string tempPath = Path.Combine(modsDir, $".Localisation.{Guid.NewGuid():N}.tmp");
        MapArchiveEditor.RejectExportLinks(tempPath);
        try
        {
            File.WriteAllText(tempPath, sb.ToString(), new UTF8Encoding(false));
            MapArchiveEditor.RejectExportLinks(targetPath);
            File.Move(tempPath, targetPath, overwrite: true);
        }
        finally { SafeArchiveIo.SafeDelete(tempPath); }
    }

    private static Dictionary<string, string> ParseIni(string text)
    {
        var result = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        bool inSection = false;
        using var reader = new StringReader(text);
        while (reader.ReadLine() is string rawLine)
        {
            string line = rawLine.Trim();
            if (line.Length == 0 || line[0] is ';' or '#') continue;
            if (line[0] == '[') { inSection = string.Equals(line, "[LOCALISATION]", StringComparison.OrdinalIgnoreCase); continue; }
            int eq = line.IndexOf('=');
            if (!inSection || eq <= 0) continue;
            string key = line[..eq].Trim().ToUpperInvariant(), val = line[(eq + 1)..].Trim();
            if (key.Length > 0 && val.Length > 0 && Encoding.UTF8.GetByteCount(val) <= 128) result[key] = val;
        }
        return result;
    }
}
