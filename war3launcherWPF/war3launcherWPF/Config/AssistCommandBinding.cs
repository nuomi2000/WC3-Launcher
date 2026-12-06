using System.ComponentModel;
using System.Text.Json.Serialization;

namespace war3launcherWPF.Config;

public sealed class WfeCommandBinding : INotifyPropertyChanged
{
    private string _key = "";
    private bool _smartCast;
    public event PropertyChangedEventHandler? PropertyChanged;
    public string Key
    {
        get => _key;
        set { if (_key == value) return; _key = value; PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(nameof(Key))); }
    }
    public bool SmartCast
    {
        get => _smartCast;
        set { if (_smartCast == value) return; _smartCast = value; PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(nameof(SmartCast))); }
    }
    [JsonIgnore] public string Slot { get; internal set; } = "";
    public WfeCommandBinding Copy() => new() { _key = _key, _smartCast = _smartCast, Slot = Slot };

    internal static string Name(int i)
    {
        string prefix = i < 12 ? "A" : i < 18 ? "I" : i < 30 ? "SA" : "NS";
        int index = i < 12 ? i : i < 18 ? i - 12 : i < 30 ? i - 18 : i - 30;
        int columns = i is >= 12 and < 18 ? 2 : 4;
        return $"{prefix}_X{index % columns}Y{index / columns}";
    }
    internal static string Label(int i) {
        int index=i<12?i:i<18?i-12:i<30?i-18:i-30;
        int columns=i is >=12 and <18?2:4;
        return $"第 {index/columns+1} 列 · 第 {index%columns+1} 格";
    }
    public static (int Code, int Modifiers) Parse(string? text)
    {
        if (string.IsNullOrWhiteSpace(text) || text.Any(c => c > 127 || c is '\r' or '\n' or '\0')) return default;
        string[] parts = text.Replace(" ", "").Replace("\t", "").ToUpperInvariant().Split('+');
        int modifiers = 0;
        foreach (string part in parts.SkipLast(1)) {
            int mask = part == "CTRL" ? 1 : part == "ALT" ? 2 : part == "SHIFT" ? 4 : 0;
            if (mask == 0 || (modifiers & mask) != 0) return default;
            modifiers |= mask;
        }
        string key = parts[^1];
        int code = HotkeySettings.ToVirtualKey(key);
        if (key.Length == 7 && key.StartsWith("NUMPAD", StringComparison.Ordinal) && key[6] is >= '0' and <= '9') code = 0x60 + (key[6] - '0');
        code = key switch {
            "SPACE" => 0x20, "TAB" => 9, "HOME" => 0x24, "END" => 0x23, "INSERT" => 0x2D, "DELETE" => 0x2E,
            "PAGEUP" => 0x21, "PAGEDOWN" => 0x22, "UP" => 0x26, "DOWN" => 0x28, "LEFT" => 0x25, "RIGHT" => 0x27,
            "CTRL" => 0x11, "ALT" => 0x12, "SHIFT" => 0x10, "BACKSPACE" => 8,
            "LBUTTON" => 1, "RBUTTON" => 2, "MBUTTON" => 4, "XBUTTON1" => 5, "XBUTTON2" => 6,
            "WHEELUP" => 0x60000, "WHEELDOWN" => 0x70000, _ => code
        };
        return code == 0 || modifiers!=0 && code is 0x10 or 0x11 or 0x12 ? default : (code, modifiers);
    }
    internal static string? Validate(WfeCommandBinding[]? bindings)
    {
        if (bindings == null || bindings.Length != 42 || bindings.Any(b => b?.Key == null)) return "格位熱鍵必須包含完整的 42 格。";
        System.Span<(int Code, int Modifiers)> parsed = stackalloc (int, int)[bindings.Length];
        for (int i = 0; i < bindings.Length; ++i) {
            string text = bindings[i].Key;
            if (text.Length == 0) continue;
            var key = Parse(text);
            if (key.Code == 0 || text.Length > 40) return $"{Name(i)} 熱鍵無效。";
            parsed[i] = key;
            for (int j = 0; j < i; ++j) {
                bool sameGroup = i < 12 && j < 12 || i is >= 18 and < 30 && j is >= 18 and < 30 || i >= 30 && j >= 30;
                bool inventory = i is >= 12 and < 18 || j is >= 12 and < 18;
                if ((sameGroup || inventory) && key == parsed[j]) return "同一命令頁與物品欄的格位熱鍵不可重複。";
            }
        }
        return null;
    }
}
