using System.ComponentModel;
using System.Runtime.CompilerServices;
using System.Text;
using System.Text.Json.Serialization;

namespace war3launcherWPF.Config;

/// <summary>Shared JSON contract for the built-in unit information panel.</summary>
public sealed class UnitInfoSettings : INotifyPropertyChanged, IJsonOnDeserialized
{
    public event PropertyChangedEventHandler? PropertyChanged;
    private bool _versionWasRead;
    private int _version = 3, _style, _position = 2, _fontSize = 16, _opacity = 88;
    private bool _debug, _allUnits = true, _showBars = true, _pause;
    private string _food = "FFFF7F50", _gold = "FFFFFF00", _lumber = "FF00FF00", _level = "FFFF0000";
    private string _life = "FF00FF00", _mana = "FF2DFFFF", _debugColor = "FF80DEEA";
    private string _chat = "{owner} 的 {name} Lv{level} 生命 {life}/{maxlife} 魔法 {mana}/{maxmana}";

    private void Set<T>(ref T field, T value, [CallerMemberName] string? name = null)
    {
        if (EqualityComparer<T>.Default.Equals(field, value)) return;
        field = value;
        PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(name));
    }
    public int PresentationVersion { get => _version; set { _versionWasRead = true; Set(ref _version, value); } }
    public int Style { get => _style; set => Set(ref _style, value); }
    public int Position { get => _position; set => Set(ref _position, value); }
    public int FontSize { get => _fontSize; set => Set(ref _fontSize, value); }
    public int BackgroundOpacity { get => _opacity; set => Set(ref _opacity, value); }
    public bool ShowBars { get => _showBars; set => Set(ref _showBars, value); }
    public bool Debug { get => _debug; set => Set(ref _debug, value); }
    public bool AllUnits { get => _allUnits; set => Set(ref _allUnits, value); }
    public string FoodColor { get => _food; set => Set(ref _food, value); }
    public string GoldColor { get => _gold; set => Set(ref _gold, value); }
    public string LumberColor { get => _lumber; set => Set(ref _lumber, value); }
    public string LevelColor { get => _level; set => Set(ref _level, value); }
    public string LifeColor { get => _life; set => Set(ref _life, value); }
    public string ManaColor { get => _mana; set => Set(ref _mana, value); }
    public string DebugColor { get => _debugColor; set => Set(ref _debugColor, value); }
    public string ChatText { get => _chat; set => Set(ref _chat, value); }
    public bool DisableSinglePlayerPause { get => _pause; set => Set(ref _pause, value); }

    void IJsonOnDeserialized.OnDeserialized()
    {
        if (!_versionWasRead || PresentationVersion == 1)
        {
            if (Style is >= 0 and <= 2) Style = Style == 2 ? 1 : 0;
        }
        if (!_versionWasRead || PresentationVersion is 1 or 2) { Position = 2; PresentationVersion = 3; }
    }

    private static bool IsColor(string? value) => value is { Length: 8 } && value.All(Uri.IsHexDigit);
    [JsonIgnore]
    public string? ValidationError
    {
        get
        {
            if (PresentationVersion != 3 || Style is < 0 or > 2) return "單位資訊框樣式無效。";
            if (Position is < 0 or > 2) return "單位資訊框位置無效。";
            if (FontSize is < 12 or > 24) return "單位資訊框字體大小需介於 12–24。";
            if (BackgroundOpacity is < 25 or > 100) return "單位資訊框背景不透明度需介於 25–100%。";
            foreach (var (name, value) in new[] { ("人口", FoodColor), ("金錢", GoldColor), ("木材", LumberColor), ("等級", LevelColor),
                         ("生命", LifeColor), ("魔法", ManaColor), ("除錯", DebugColor) })
                if (!IsColor(value)) return $"單位資訊框「{name}」顏色需為 8 位十六進位 AARRGGBB（例如 FFFFFF00）。";
            if (ChatText == null || Encoding.UTF8.GetByteCount(ChatText) > 200) return "單位資訊框聊天文字最多 200 位元組（約 66 個中文字）。";
            return null;
        }
    }
    public UnitInfoSettings Copy()
    {
        var copy = (UnitInfoSettings)MemberwiseClone();
        copy.PropertyChanged = null;
        return copy;
    }
}
