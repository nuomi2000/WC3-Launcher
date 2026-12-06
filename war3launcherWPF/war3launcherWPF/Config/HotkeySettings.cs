using System;
using System.Linq;
using System.Text.Json.Serialization;

namespace war3launcherWPF.Config;
/// <summary>物品欄改鍵與智能施法的設定（由啟動器的鍵盤鉤子使用，不寫入遊戲）。</summary>
public sealed class HotkeySettings
{
    public const string AllLetters = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    // 物品欄 1–6 格（左上、右上、左中、右中、左下、右下）對應的按鍵。
    public string Slot1 { get; set; } = "1";
    public string Slot2 { get; set; } = "2";
    public string Slot3 { get; set; } = "3";
    public string Slot4 { get; set; } = "4";
    public string Slot5 { get; set; } = "5";
    public string Slot6 { get; set; } = "6";
    /// <summary>智能施法啟用時，物品也以智能施法方式使用。</summary>
    public bool InventorySmartCast { get; set; } = true;
    /// <summary>觸發智能施法的字母鍵。</summary>
    public string SmartCastKeys { get; set; } = AllLetters;
    /// <summary>智能施法每一步之間的延遲（毫秒）。</summary>
    public int SmartCastDelayMs { get; set; } = 8;

    [JsonIgnore] public string[] Slots => [Slot1, Slot2, Slot3, Slot4, Slot5, Slot6];

    /// <summary>支援 A–Z、0–9、F1–F12；回傳虛擬鍵碼，無效則為 0。</summary>
    public static int ToVirtualKey(string? name)
    {
        if (name == null) return 0;
        // Match the native parser's ASCII whitespace and key names before changing case.
        name = name.Trim(' ', '\t', '\r', '\n');
        if (name.Any(c => c > 0x7f)) return 0;
        name = name.ToUpperInvariant();
        if (name.Length == 1 && (name[0] is >= 'A' and <= 'Z' or >= '0' and <= '9')) return name[0];
        if (name.Length == 2 && name[0] == 'F' && name[1] is >= '1' and <= '9') return 0x6F + name[1] - '0';
        if (name.Length == 3 && name[0] == 'F' && name[1] == '1' && name[2] is >= '0' and <= '2') return 0x79 + name[2] - '0';
        return 0;
    }

    [JsonIgnore]
    public string? ValidationError
    {
        get
        {
            var slots = Slots;
            for (int i = 0; i < slots.Length; i++)
                if (ToVirtualKey(slots[i]) == 0) return $"物品欄第 {i + 1} 格按鍵無效，請使用 A–Z、0–9 或 F1–F12。";
            if (slots.Select(ToVirtualKey).Distinct().Count() != slots.Length) return "物品欄六格的按鍵不可重複。";
            if (SmartCastKeys == null || SmartCastKeys.Any(c => c is not (>= 'A' and <= 'Z' or >= 'a' and <= 'z')))
                return "智能施法按鍵只能包含英文字母 A–Z。";
            if (SmartCastDelayMs is < 0 or > 100) return "智能施法步驟延遲需為 0–100 毫秒。";
            return null;
        }
    }
    public HotkeySettings Copy() => (HotkeySettings)MemberwiseClone();
}
