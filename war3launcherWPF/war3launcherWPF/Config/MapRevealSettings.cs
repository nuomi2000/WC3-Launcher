using System.Text.Json.Serialization;

namespace war3launcherWPF.Config;

public sealed class MapRevealSettings
{
    public bool StartEnabled { get; set; } = true;
    public bool RevealUnits { get; set; } = true;
    public bool ClickableUnits { get; set; } = true;
    public bool EnemyPings { get; set; } = true;
    public bool EnableTrade { get; set; } = true;
    public bool DotaAHBypass { get; set; } = true;
    public bool CameraEnabled { get; set; } = true;
    public bool ShowMessages { get; set; } = true;
    public int FogMode { get; set; }
    public int CameraStep { get; set; } = 100;
    public string ToggleKey { get; set; } = "F5";
    public string FogKey { get; set; } = "F6";
    public string IncreaseKey { get; set; } = "Plus";
    public string DecreaseKey { get; set; } = "Minus";
    public static int ToVirtualKey(string? key) => key switch {
        "Plus" => 0xBB, "Minus" => 0xBD, "NumPlus" => 0x6B, "NumMinus" => 0x6D,
        _ => Enumerable.Range(1, 12).FirstOrDefault(i => key == "F" + i) is int f && f > 0 ? 0x6F + f : 0
    };
    [JsonIgnore] public int[] Keys => CameraEnabled
        ? [ToVirtualKey(ToggleKey), ToVirtualKey(FogKey), ToVirtualKey(IncreaseKey), ToVirtualKey(DecreaseKey)]
        : [ToVirtualKey(ToggleKey), ToVirtualKey(FogKey)];
    [JsonIgnore] public string? ValidationError =>
        FogMode is < 0 or > 1 ? "請選擇有效的迷霧模式。" :
        CameraStep is < 50 or > 1000 ? "鏡頭調整幅度需為 50–1000 的整數。" :
        new[] { ToggleKey, FogKey, IncreaseKey, DecreaseKey }.Any(key => ToVirtualKey(key) == 0) ? "請選擇有效的開圖快捷鍵。" :
        Keys.Distinct().Count() != Keys.Length ? "開圖功能的快捷鍵不能重複。" : null;
    public string? HotkeyConflict(bool enabled, bool inventory, HotkeySettings? hotkeys, bool fullscreen, FullScreenSettings? screen)
    {
        if (!enabled) return null;
        if (inventory && hotkeys?.Slots.Any(slot => Keys.Contains(HotkeySettings.ToVirtualKey(slot))) == true)
            return "開圖快捷鍵與物品欄改鍵重複，請更換其中一個按鍵。";
        int screenKey = screen?.Shortcut switch { "F11" => 0x7A, "F12" => 0x7B, _ => 0 };
        return fullscreen && screenKey != 0 && Keys.Contains(screenKey)
            ? "開圖快捷鍵與全螢幕快捷鍵重複，請更換其中一個按鍵。" : null;
    }
    public MapRevealSettings Copy() => (MapRevealSettings)MemberwiseClone();
}
