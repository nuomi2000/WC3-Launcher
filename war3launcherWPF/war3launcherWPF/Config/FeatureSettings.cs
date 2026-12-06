using System.Text.Json.Serialization;

namespace war3launcherWPF.Config;

public sealed class PlatformSimulationSettings
{
    public bool RedVip { get; set; } = true;
    public bool BlueVip { get; set; } = true;
    public bool MallItems { get; set; } = true;
    public bool LegacyBilling { get; set; }
    public int LegacyItemCount { get; set; } = 1;
    public string LegacyItemKeys { get; set; } = "";
    public bool MapLevelEnabled { get; set; } = true;
    public int MapLevel { get; set; } = 99;
    public string RankMode { get; set; } = "random";
    public int RankMinimum { get; set; } = 1;
    public int RankMaximum { get; set; } = 3;
    public int FixedRank { get; set; } = 1;
    [JsonIgnore]
    public string? ValidationError =>
        MapLevel is < 0 or > 9999 ? "地圖等級需為 0–9999 的整數。" :
        RankMode is not ("off" or "random" or "fixed") ? "請選擇有效的排名模式。" :
        RankMinimum < 1 || RankMaximum > 1000000 || RankMinimum > RankMaximum ? "隨機排名需為 1–1000000，且下限不能大於上限。" :
        FixedRank is < 1 or > 1000000 ? "固定排名需為 1–1000000 的整數。" :
        LegacyItemCount is < 1 or > 9999 ? "舊平台商品數量需為 1–9999 的整數。" :
        !ValidItemKeys() ? "商品 ID 每行一項，最多 128 項、每項 64 字元，總計 4096 UTF-8 位元組；不能包含控制字元。" : null;
    private bool ValidItemKeys()
    {
        if (LegacyItemKeys == null || LegacyItemKeys.Contains('\0')) return false;
        try { if (new System.Text.UTF8Encoding(false, true).GetByteCount(LegacyItemKeys) > 4096) return false; }
        catch (System.Text.EncoderFallbackException) { return false; }
        var keys = LegacyItemKeys.Split('\n').Select(key => key.Trim(' ', '\t', '\r')).Where(key => key.Length > 0).ToArray();
        return keys.Length <= 128 && keys.All(key => key.Length <= 64 && !key.Any(char.IsControl));
    }
    public PlatformSimulationSettings Copy() => (PlatformSimulationSettings)MemberwiseClone();
}

public sealed class TradeDisplaySettings
{
    public int DurationSeconds { get; set; } = 8;
    public bool PlayerColors { get; set; } = true;
    public bool ShowGold { get; set; } = true;
    public bool ShowWood { get; set; } = true;
    public bool HideZeroAmounts { get; set; }
    public string Prefix { get; set; } = "[汽水好胖]";
    [JsonIgnore]
    public string? ValidationError =>
        DurationSeconds is < 1 or > 60 ? "交易訊息顯示時間需為 1–60 秒。" :
        !ShowGold && !ShowWood ? "交易訊息需至少顯示金錢或木材。" :
        Prefix == null || Prefix.Length > 32 || Prefix.Any(c => char.IsControl(c) || c == '|') ? "前綴最多 32 個字元，不能包含控制字元或 |。" :
        !ValidUnicode(Prefix) ? "前綴包含無效的 Unicode 字元。" : null;
    private static bool ValidUnicode(string value)
    {
        try { new System.Text.UTF8Encoding(false, true).GetByteCount(value); return true; }
        catch (System.Text.EncoderFallbackException) { return false; }
    }
    public TradeDisplaySettings Copy() => (TradeDisplaySettings)MemberwiseClone();
}

public sealed class FullScreenSettings
{
    public string Shortcut { get; set; } = "AltEnter";
    public bool UseWorkArea { get; set; }
    public int WindowedPercent { get; set; } = 75;
    [JsonIgnore]
    public string? ValidationError =>
        Shortcut is not ("AltEnter" or "F11" or "F12") ? "請選擇有效的全螢幕快捷鍵。" :
        WindowedPercent is < 40 or > 100 ? "首次返回視窗的大小需為 40–100%。" : null;
    public string? HotkeyConflict(bool fullscreenEnabled, bool inventoryEnabled, HotkeySettings? hotkeys)
    {
        int key = Shortcut switch { "F11" => 0x7A, "F12" => 0x7B, _ => 0 };
        return fullscreenEnabled && inventoryEnabled && key != 0 && hotkeys?.Slots.Any(slot => HotkeySettings.ToVirtualKey(slot) == key) == true
            ? $"全螢幕快捷鍵 {Shortcut} 與物品欄改鍵重複，請更換其中一個按鍵。" : null;
    }
    public FullScreenSettings Copy() => (FullScreenSettings)MemberwiseClone();
}
