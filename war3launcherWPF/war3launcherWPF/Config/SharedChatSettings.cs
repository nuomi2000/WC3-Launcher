using System.Collections.ObjectModel;
using System.IO;
using System.Text;
using System.Text.Json.Serialization;
using System.Text.RegularExpressions;
using war3launcherWPF.Services;

namespace war3launcherWPF.Config;

public sealed class SharedChatBinding : ChatBinding
{
    // 0: launcher multiline/clipboard; 1: in-game WFE chat; 2: unit template.
    public int Backend { get; set; }
    private string? _category;
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public string? Category { get => _category; set => SetProperty(ref _category, string.IsNullOrWhiteSpace(value) ? null : value.Trim()); }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public string? OriginalKey { get; set; }
    [JsonIgnore] public string SourceLabel => Backend switch { 1 => "遊戲內發話（需開啟遊戲輔助）", 2 => "懸停單位資訊（需開啟資源顯示）", _ => "啟動器發話（支援多行）" };
    public SharedChatBinding Copy() => new() { Name = Name, Key = Key, Text = Text, Enabled = Enabled, Backend = Backend, Category = Category, OriginalKey = OriginalKey };

    private static readonly Regex LauncherVarRegex = new(
        @"\{(time|date|player|map)\}",
        RegexOptions.IgnoreCase | RegexOptions.CultureInvariant | RegexOptions.Compiled);

    public static string ExpandLauncherVariables(string? text, string? playerName = null, string? recentMapName = null, DateTime? nowOverride = null)
    {
        if (string.IsNullOrEmpty(text) || !text.Contains('{')) return text ?? string.Empty;
        DateTime dt = nowOverride ?? DateTime.Now;
        string? resolvedPlayer = null, resolvedMap = null;

        return LauncherVarRegex.Replace(text, match => match.Groups[1].Value.ToLowerInvariant() switch
        {
            "time" => dt.ToString("HH:mm"),
            "date" => dt.ToString("yyyy-MM-dd"),
            "player" => resolvedPlayer ??= string.IsNullOrWhiteSpace(playerName) || playerName.AsSpan().Trim().Equals("填入ID", StringComparison.Ordinal) ? "玩家" : playerName.Trim(),
            "map" => resolvedMap ??= ResolveRecentMap(recentMapName),
            _ => match.Value
        });
    }

    private static string ResolveRecentMap(string? recentMapName)
    {
        if (!string.IsNullOrWhiteSpace(recentMapName)) return recentMapName;
        var latest = MapUserProfileStore.GetRecentMaps().FirstOrDefault();
        string? candidate = latest != null && !string.IsNullOrWhiteSpace(latest.FilePath) ? Path.GetFileNameWithoutExtension(latest.FilePath) : null;
        return string.IsNullOrWhiteSpace(candidate) ? "未知地圖" : candidate;
    }
}

public sealed class SharedChatSettings
{
    public ChatConfig Config { get; set; } = new();
    public bool NativeSendToAll { get; set; } = true;
    public ObservableCollection<SharedChatBinding> Bindings { get; set; } = [];

    public SharedChatSettings Copy() => new()
    {
        Config = Config?.Copy() ?? new(),
        NativeSendToAll = NativeSendToAll,
        Bindings = Bindings == null ? null! : new ObservableCollection<SharedChatBinding>(Bindings.Select(b => b?.Copy()!))
    };

    public void Validate()
    {
        if (Config == null || Bindings == null || Bindings.Count > 512)
            throw new InvalidDataException("快捷發話清單不完整或超過 512 組。");
        Config.Validate();
        int units = 0, native = 0;
        foreach (var row in Bindings)
        {
            if (row == null || row.Key == null || row.Text == null || row.Name == null || row.Backend is < 0 or > 2)
                throw new InvalidDataException("快捷發話內容不完整。");
            if (row.Backend == 2 && ++units > 1) throw new InvalidDataException("單位資訊模板只能設定一組。");
            if (row.Backend == 1 && ++native > 256) throw new InvalidDataException("遊戲內發話最多 256 組。");
            if (!row.Enabled) continue;
            if (row.Backend == 0)
            {
                ChatKey.Parse(row.Key);
                if (row.Text.Contains('\0')) throw new InvalidDataException("發話文字不能含空字元。");
            }
            else
            {
                var key = WfeCommandBinding.Parse(row.Key);
                if (key.Code == 0 || key.Code is 0x10 or 0x11 or 0x12 || row.Key.Length > 40 || (row.Backend == 2 && (key.Code <= 6 || key.Code > 255)))
                    throw new InvalidDataException("遊戲內發話按鍵無效。");
                if (row.Text.Length == 0 || (row.Backend == 1 && row.Text.Length > 120) || (row.Backend == 2 && Encoding.UTF8.GetByteCount(row.Text) > 200) || row.Text.IndexOfAny(['\r', '\n', '\0']) >= 0)
                    throw new InvalidDataException("遊戲內訊息需為單行、最多 120 字；單位模板最多 200 UTF-8 位元組。");
            }
        }
    }

    public WfeSettings ProjectWfe(WfeSettings original)
    {
        var result = original.Copy();
        result.QuickChatSendToAll = NativeSendToAll;
        result.QuickChatBindings = new(Bindings.Where(b => b.Backend == 1 && b.Enabled).Select(b => new WfeChatBinding { Key = b.Key, Message = b.Text }));
        return result;
    }

    public IEnumerable<SharedChatBinding> Active(AppConfig config) =>
        Bindings.Where(b => b.Enabled && (b.Backend == 0 || (b.Backend == 1 && config.Cheat && config.Wfe.QuickChat) || (b.Backend == 2 && config.ShowUnitInfo)));
}
