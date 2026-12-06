using System.Collections.ObjectModel;
using System.IO;
using System.Text;
using System.Text.Json.Serialization;
using war3launcherWPF.ViewModels;

namespace war3launcherWPF.Services;

public sealed class ChatConfig : BaseViewModel
{
    private double _lineDelay = 0.1;
    [JsonPropertyName("paste_delay")] public double LineDelay { get => _lineDelay; set => SetProperty(ref _lineDelay, value); }
    private double _keyDelay = 0.02;
    [JsonPropertyName("enter_delay")] public double KeyDelay { get => _keyDelay; set => SetProperty(ref _keyDelay, value); }
    private int _maxLineBytes = 80;
    [JsonPropertyName("max_line_length")] public int MaxLineBytes { get => _maxLineBytes; set => SetProperty(ref _maxLineBytes, value); }
    [JsonPropertyName("enable_chat_mode")] public bool OpenChat { get; set; } = true;

    public ChatConfig Copy() => new() { LineDelay = LineDelay, KeyDelay = KeyDelay, MaxLineBytes = MaxLineBytes, OpenChat = OpenChat };

    public void Validate()
    {
        if (!double.IsFinite(LineDelay) || LineDelay is < 0.1 or > 10 ||
            !double.IsFinite(KeyDelay) || KeyDelay is < 0.01 or > 1 ||
            MaxLineBytes is < 0 or > 200)
            throw new InvalidDataException("發送設定超出範圍。");
    }
}

public class ChatBinding : BaseViewModel
{
    private string _name = "新快捷鍵";
    [JsonPropertyName("name")] public string Name { get => _name; set => SetProperty(ref _name, value); }
    private string _key = "Ctrl+F1";
    [JsonPropertyName("key")] public string Key { get => _key; set => SetProperty(ref _key, value); }
    private string _text = "";
    [JsonPropertyName("text")] public string Text { get => _text; set => SetProperty(ref _text, value); }
    private bool _enabled;
    [JsonPropertyName("enabled")] public bool Enabled { get => _enabled; set => SetProperty(ref _enabled, value); }
}

public sealed class ChatState
{
    [JsonPropertyName("config")] public ChatConfig Config { get; set; } = new();
    [JsonPropertyName("hotkeys")] public ObservableCollection<ChatBinding> Hotkeys { get; set; } =
    [
        new() { Name = "回城", Key = "Alt+Q", Text = "HG", Enabled = true },
        new() { Name = "早安", Key = "Alt+W", Text = "汽水好胖", Enabled = true },
        new() { Name = "測試", Key = "Alt+E", Text = "TEST", Enabled = true }
    ];

    public void Validate()
    {
        if (Config == null || Hotkeys == null) throw new InvalidDataException("聊天設定內容不完整。");
        Config.Validate();
        var keys = new HashSet<ChatKey>();
        foreach (var binding in Hotkeys)
        {
            if (binding == null || binding.Name == null || binding.Key == null || binding.Text == null)
                throw new InvalidDataException("快捷鍵內容不完整。");
            if (!binding.Enabled) continue;
            if (!keys.Add(ChatKey.Parse(binding.Key))) throw new InvalidDataException($"快捷鍵重複：{binding.Key}");
        }
    }
}

public readonly record struct ChatKey(uint Modifiers, uint VirtualKey)
{
    private static bool TryParseStrictFunctionKey(string part, out int number)
    {
        number = part.Length == 2 && part[0] == 'F' && part[1] is >= '1' and <= '9' ? part[1] - '0'
            : part.Length == 3 && part[0] == 'F' && part[1] == '1' && part[2] is >= '0' and <= '2' ? 10 + (part[2] - '0')
            : 0;
        return number != 0;
    }

    public static ChatKey Parse(string text)
    {
        if (string.IsNullOrWhiteSpace(text)) throw new InvalidDataException("快捷鍵不可為空。");

        uint modifiers = 0, key = 0;
        foreach (string part in text.Split('+').Select(p => p.Trim().ToUpperInvariant()))
        {
            uint modifier = part switch { "CTRL" => 2u, "ALT" => 1u, "SHIFT" => 4u, "WIN" => 8u, _ => 0u };
            if (modifier != 0)
            {
                if (key != 0) throw new InvalidDataException($"快捷鍵修飾鍵必須位於主鍵之前：{text}");
                if ((modifiers & modifier) != 0) throw new InvalidDataException($"快捷鍵不可包含重複修飾鍵：{text}");
                modifiers |= modifier;
                continue;
            }
            if (key != 0) throw new InvalidDataException($"快捷鍵只能有一個主鍵：{text}");
            key = part switch
            {
                "SPACE" => 0x20, "ENTER" => 0x0D, "ESCAPE" => 0x1B,
                _ when part.Length == 1 && (part[0] is >= 'A' and <= 'Z' or >= '0' and <= '9') => part[0],
                _ when TryParseStrictFunctionKey(part, out int f) => (uint)(0x6F + f),
                _ => throw new InvalidDataException($"不支援的快捷鍵：{text}")
            };
        }
        if (key == 0) throw new InvalidDataException($"缺少快捷鍵主鍵：{text}");
        return new(modifiers, key);
    }
}

public static class ChatSettings
{
    public const string FileName = "soda_chat_state.json";
    private const long MaxFileBytes = 1024 * 1024;

    public static ChatState Load(string path)
    {
        var state = AtomicJsonStore.ReadBoundedJson<ChatState>(
            path, MaxFileBytes, "聊天設定檔超過安全大小上限（1 MB）。", "聊天設定為空。");
        state.Validate();
        return state;
    }

    public static void Save(string path, ChatState state)
    {
        state.Validate();
        AtomicJsonStore.WriteJsonAtomic(Path.GetFullPath(path), state, ConfigurationJson.Options, Encoding.UTF8);
    }

    public static string[] PrepareLines(string text, int maxBytes, out int skipped)
    {
        if (text.Contains('\0')) throw new InvalidDataException("文字不可包含空字元。");
        var lines = text.Replace("\r\n", "\n").Replace('\r', '\n').Split('\n')
            .Select(line => line.Trim()).Where(line => line.Length > 0).ToArray();
        var accepted = lines.Where(line => maxBytes == 0 || Encoding.UTF8.GetByteCount(line) <= maxBytes).ToArray();
        skipped = lines.Length - accepted.Length;
        return accepted;
    }
}
