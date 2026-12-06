using System.Collections.ObjectModel;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace war3launcherWPF.Config;

public sealed class WfeChatBinding
{
    public string Key { get; set; } = "";
    public string Message { get; set; } = "";
    public WfeChatBinding Copy() => new() { Key = Key, Message = Message };
}

public sealed class WfeSettings : IJsonOnDeserializing, IJsonOnDeserialized
{
    private static bool IsHexColor(string? c) => c is { Length: 8 } && c.All(Uri.IsHexDigit);
    private static bool InRange(double v, double min, double max) => double.IsFinite(v) && v >= min && v <= max;
    private static bool IsFiniteFloat(double v) => double.IsFinite(v) && Math.Abs(v) <= float.MaxValue;

    public string RangeAttackKey { get; set; } = "";
    public string RangeAttackHoverKey { get; set; } = "";
    public string RangeSightKey { get; set; } = "";
    public string RangeSpellKey { get; set; } = "";
    public string RangeSpellHoverKey { get; set; } = "";
    public bool RangeCustomColors { get; set; }
    public string RangeAttackColor { get; set; } = "FF00FFFF";
    public string RangeSightColor { get; set; } = "FF00FFFF";
    public string RangeSpellColor { get; set; } = "FF00FFFF";

    private string[] RangeKeys => [RangeAttackKey, RangeAttackHoverKey, RangeSightKey, RangeSpellKey, RangeSpellHoverKey];
    private string[] UnitKeys => [UnitSaveKey, UnitSelectKey, UnitAutoSelectKey, UnitClearSelectionKey];
    private string[] UtilityKeys => [UtilityMouseLockKey, UtilityPauseKey, UtilityClearMessagesKey, UtilityClearChatKey,
        UtilityToggleMultiboardKey, UtilityShowHideMultiboardKey, UtilityWindowModeKey, UtilityWideScreenKey, UtilityInterfaceKey];
    private string[] CameraKeys => [CameraOverrideKey, CameraRestoreKey, CameraDistanceKey, CameraHeightKey, CameraInclineKey, CameraRotationKey];

    private IEnumerable<string?> NonCameraCoreKeys(bool includeUtility = true)
    {
        IEnumerable<string?> keys = UnitKeys.Concat([SelfCastKey, AutocastToggleKey]).Concat((CommandBindings ?? []).Select(b => b?.Key));
        if (includeUtility) keys = keys.Concat(UtilityKeys);
        if (HeroHotkeys) keys = keys.Concat((HeroBindings ?? []).Select(b => b?.Key));
        if (QuickChat) keys = keys.Concat((QuickChatBindings ?? []).Select(b => b?.Key));
        return keys;
    }

    private string? RangeError()
    {
        foreach (string text in RangeKeys)
        {
            if (text == null || text.Length > 40 || (text.Length != 0 && WfeCommandBinding.Parse(text).Code is 0 or > 255))
                return "範圍指示器需使用可按住的鍵盤／滑鼠按鍵；留白停用。";
            if (text.Length == 0) continue;
            var key = WfeCommandBinding.Parse(text);
            if (key.Code is 0x10 or 0x11 or 0x12) continue;
            if (HeroHotkeys && key.Modifiers == 0 && key.Code is >= 0x70 and <= 0x76)
                return "範圍指示器按鍵與英雄快捷鍵重複。";
            if (NonCameraCoreKeys().Concat(CameraKeys).Any(other => WfeCommandBinding.Parse(other) == key))
                return "範圍指示器按鍵與其他功能重複，請選擇其他按鍵。";
        }
        if (!IsHexColor(RangeAttackColor) || !IsHexColor(RangeSightColor) || !IsHexColor(RangeSpellColor))
            return "範圍指示器顏色需為 8 位 ARGB 十六進制。";
        return null;
    }

    public bool InterfaceHeroOverheadTip { get; set; } = true;
    public bool InterfaceModification { get; set; }
    public bool InterfaceUpgraded { get; set; }
    public bool InterfaceUpperMenuBar { get; set; } = true;
    public bool InterfaceResourceBar { get; set; } = true;
    public bool InterfaceMinimap { get; set; } = true;
    public bool InterfacePeonBar { get; set; } = true;
    public bool InterfaceTimeOfDay { get; set; } = true;
    public bool InterfaceHeroBar { get; set; } = true;
    public bool InterfaceMinimapButtons { get; set; } = true;
    public bool InterfacePortrait { get; set; } = true;
    public bool InterfaceTooltip { get; set; } = true;
    public bool InterfaceMouseTooltip { get; set; } = true;
    public bool InterfaceConsole { get; set; } = true;
    public bool InterfaceInventoryCover { get; set; } = true;
    public bool InterfaceBlackBars { get; set; } = true;
    public bool InterfaceInfoBar { get; set; } = true;
    public bool InterfaceAbilityBar { get; set; } = true;
    public bool InterfaceItemBar { get; set; } = true;
    public bool InterfaceLeaderboard { get; set; } = true;
    public bool InterfaceMultiboard { get; set; } = true;
    public bool InterfaceAllyAbilityBar { get; set; }
    public bool InterfaceReplayPanel { get; set; } = true;
    public bool InterfaceSlimCursor { get; set; }
    public bool InterfaceAutoAspectRatio { get; set; }
    public int InterfaceAspectRatio { get; set; }

    public bool CameraModifiable { get; set; }
    public double CameraDefaultDistance { get; set; } = 1650;
    public double CameraDefaultHeight { get; set; }
    public double CameraDefaultIncline { get; set; } = 304;
    public double CameraDefaultRotation { get; set; } = 90;
    public double CameraDistanceStep { get; set; } = 50;
    public double CameraHeightStep { get; set; } = 50;
    public double CameraInclineStep { get; set; } = 10;
    public double CameraRotationStep { get; set; } = 10;
    public double CameraFarZ { get; set; } = 5000;
    public double CameraFogZ { get; set; } = 20000;
    public double CameraDistanceMin { get; set; } = 250;
    public double CameraDistanceMax { get; set; } = 8000;
    public double CameraHeightMin { get; set; } = -150;
    public double CameraHeightMax { get; set; } = 2000;
    public string CameraOverrideKey { get; set; } = "";
    public string CameraRestoreKey { get; set; } = "";
    public string CameraDistanceKey { get; set; } = "";
    public string CameraHeightKey { get; set; } = "";
    public string CameraInclineKey { get; set; } = "";
    public string CameraRotationKey { get; set; } = "";

    private string? CameraError()
    {
        string[] keys = CameraKeys;
        for (int i = 0; i < keys.Length; ++i)
        {
            string text = keys[i];
            if (text == null || text.Length > 40 || (text.Length != 0 && WfeCommandBinding.Parse(text).Code == 0))
                return "鏡頭按鍵無效。";
            if (text.Length == 0) continue;
            var key = WfeCommandBinding.Parse(text);
            if ((i < 2 && key.Code is 0x10 or 0x11 or 0x12) || (i >= 2 && key.Code > 255))
                return "接管／還原需完整按鍵；調整鍵需使用可按住的按鍵。";
            if (keys.Take(i).Any(other => WfeCommandBinding.Parse(other) == key))
                return "鏡頭按鍵不可重複。";
            if (i >= 2) continue;
            if ((HeroHotkeys && key.Modifiers == 0 && key.Code is >= 0x70 and <= 0x76) ||
                NonCameraCoreKeys().Any(other => WfeCommandBinding.Parse(other) == key))
                return "鏡頭接管／還原按鍵與其他功能重複。";
        }
        return null;
    }

    public bool FastMenu { get; set; } = true;
    public bool EnforceHotkeys { get; set; }
    public bool LegacyConfig { get; set; }
    public bool MouseLock { get; set; }
    public bool DisablePause { get; set; }
    public bool RemoveBlpLimit { get; set; } = true;
    public bool LoadingNotification { get; set; } = true;
    public bool RepeatRightClick { get; set; }
    public int RightClickDelayMs { get; set; } = 5;
    public bool DetailedAttack { get; set; } = true;
    public bool ExtendedAttack { get; set; } = true;
    public bool DetailedDefense { get; set; } = true;
    public bool ExtendedDefense { get; set; } = true;
    public bool MagicResistance { get; set; } = true;
    public bool HealthManaText { get; set; } = true;
    public bool HealthRegen { get; set; } = true;
    public bool ManaRegen { get; set; } = true;
    public bool CompactNumbers { get; set; }
    public bool PercentNumbers { get; set; }
    public bool ManaBar { get; set; } = true;
    public bool ManaHeroesOnly { get; set; }
    public string ManaBarColor { get; set; } = "FF0000FF";
    public bool Cooldowns { get; set; } = true;
    public bool CooldownIndicator { get; set; } = true;
    public bool CooldownOverrideIndicator { get; set; }
    public bool CooldownMinutes { get; set; }
    public int CooldownRefreshMs { get; set; } = 100;
    public double CooldownTextSize { get; set; } = 2.0;
    public string CooldownTextColor { get; set; } = "FFFFFFFF";
    public bool BuffDuration { get; set; } = true;
    public bool AuraDuration { get; set; } = true;
    public int BuffRefreshMs { get; set; } = 100;
    public bool BuffIndicator { get; set; } = true;
    public bool BuffFade { get; set; } = true;
    public bool BuffUpgradedBar { get; set; }
    public double BuffTextSize { get; set; } = 1.3;
    public bool DamageNumbers { get; set; } = true;
    public bool DamageHeroesOnly { get; set; }
    public bool DamageOwn { get; set; } = true;
    public bool DamageAllies { get; set; } = true;
    public bool DamageEnemies { get; set; } = true;
    public double DamageTextSize { get; set; } = 11.0;
    public double DamageDurationSeconds { get; set; } = 2.0;
    public string PhysicalDamageColor { get; set; } = "FFFF0000";
    public string MagicalDamageColor { get; set; } = "FF0000FF";
    public bool AutoCast { get; set; } = true;
    public int AutoCastMouseDelayMs { get; set; } = 20;
    public bool RemoveMapSizeLimit { get; set; } = true;
    public bool Graphics { get; set; } = true;
    public bool FpsDisplay { get; set; } = true;
    public bool FpsInLobby { get; set; } = true;
    public bool FrameBufferUnlocked { get; set; } = true;
    public bool AdvancedFps { get; set; } = true;
    public bool DirectX9 { get; set; } = true;
    public bool VSync { get; set; }
    public bool GraphicsAutoUpdate { get; set; } = true;
    public int GraphicsFpsLimit { get; set; }
    public int GraphicsRefreshRate { get; set; }
    public bool CustomBars { get; set; } = true;
    public bool ExtendedBars { get; set; } = true;
    public bool HealthBar { get; set; } = true;
    public bool HealthBarColors { get; set; } = true;
    public bool HealthBarPlayerColors { get; set; } = true;
    public bool ManaBarColors { get; set; }
    public bool Buffs { get; set; } = true;
    public bool DelayReduction { get; set; } = true;
    public bool QuickChat { get; set; } = true;

    private bool _readingChat, _readChatRows;
    private string _legacyChatKey = "NumPad6", _legacyChatMessage = "汽水好胖";
    private ObservableCollection<WfeChatBinding> _quickChatBindings = [new() { Key = "NumPad6", Message = "汽水好胖" }];

    public string QuickChatKey { get => QuickChatBindings?.FirstOrDefault()?.Key ?? ""; set { if (_readingChat) _legacyChatKey = value; else FirstChat().Key = value; } }
    public string QuickChatMessage { get => QuickChatBindings?.FirstOrDefault()?.Message ?? ""; set { if (_readingChat) _legacyChatMessage = value; else FirstChat().Message = value; } }
    public bool QuickChatSendToAll { get; set; } = true;
    public ObservableCollection<WfeChatBinding> QuickChatBindings { get => _quickChatBindings; set { _quickChatBindings = value; if (_readingChat) _readChatRows = true; } }
    [JsonIgnore] public IEnumerable<WfeChatBinding> AdditionalChatBindings => QuickChatBindings?.Skip(1) ?? [];

    private WfeChatBinding FirstChat()
    {
        QuickChatBindings ??= [];
        if (QuickChatBindings.Count == 0) QuickChatBindings.Add(new());
        return QuickChatBindings[0];
    }

    void IJsonOnDeserializing.OnDeserializing() { _readingChat = true; _readChatRows = false; _legacyChatKey = "NumPad6"; _legacyChatMessage = "汽水好胖"; }
    void IJsonOnDeserialized.OnDeserialized()
    {
        if (_legacyChatKey == null || _legacyChatMessage == null) throw new JsonException("快捷發話的舊版欄位不能為空值。");
        if (!_readChatRows) _quickChatBindings = [new() { Key = _legacyChatKey, Message = _legacyChatMessage }];
        _readingChat = false;
    }

    private string? ChatBindingsError()
    {
        if (QuickChatBindings == null || QuickChatBindings.Count > 256) return "快捷發話最多可設定 256 組。";
        var used = new HashSet<(int Code, int Modifiers)>();
        foreach (var row in QuickChatBindings)
        {
            if (row == null || row.Key == null || row.Message == null) return "快捷發話的按鍵與內容不能為空值。";
            if (row.Key.Length == 0 && row.Message.Length == 0) continue;
            var key = WfeCommandBinding.Parse(row.Key);
            if (row.Key.Length > 40 || key.Code == 0 || key.Code is 0x10 or 0x11 or 0x12)
                return "快捷發話按鍵無效；可使用鍵盤、滑鼠、滾輪與組合鍵。";
            if ((QuickChat && row.Message.Length == 0) || row.Message.Length > 120 || row.Message.IndexOfAny(['\r', '\n', '\0']) >= 0)
                return "快捷發話內容需為 1–120 字，不能含換行。";
            if (!used.Add(key)) return "快捷發話不能重複使用相同按鍵組合。";
            if (QuickChat)
            {
                if (HeroHotkeys && key.Modifiers == 0 && key.Code is >= 0x70 and <= 0x76) return "F1–F7 已由英雄快捷鍵使用。";
                IEnumerable<string?> others = (CommandBindings ?? []).Select(b => b?.Key).Concat(UnitKeys).Concat(UtilityKeys).Concat([SelfCastKey, AutocastToggleKey]);
                if (HeroHotkeys) others = others.Concat((HeroBindings ?? []).Select(b => b?.Key));
                if (others.Any(other => key == WfeCommandBinding.Parse(other ?? "")))
                    return "快捷發話與其他操作使用相同按鍵組合，請更換按鍵或輔助鍵。";
            }
        }
        return null;
    }

    public double PhysicalDamageOffset { get; set; } = -100.0;
    public double MagicalDamageOffset { get; set; } = 50.0;
    public double DamageHeight { get; set; } = 25.0;
    public double DamageAngle { get; set; } = 90.0;
    public double DamageSpeed { get; set; } = 100.0;
    public int LanDelayMs { get; set; } = 30;
    public int BattleNetDelayMs { get; set; } = 30;
    public int GameStartDelaySeconds { get; set; } = 6;
    public bool CooldownDisplayTime { get; set; } = true;
    public string CooldownShadowColor { get; set; } = "FF000000";
    public bool TruncateDigits { get; set; }
    public string HealthTextColor { get; set; } = "00000000";
    public string ManaTextColor { get; set; } = "FF0000FF";
    public double HealthBarHeight { get; set; } = 0.004;
    public double ManaBarHeight { get; set; } = 0.004;
    public string OwnHealthBarColor { get; set; } = "FF00FF00";
    public string AllyHealthBarColor { get; set; } = "FF00FF00";
    public string EnemyHealthBarColor { get; set; } = "FF00FF00";
    public string AggressiveHealthBarColor { get; set; } = "FF00FF00";
    public string PassiveHealthBarColor { get; set; } = "FF00FF00";

    private WfeCommandBinding[] _commandBindings = Enumerable.Range(0, 42).Select(i => new WfeCommandBinding { Slot = WfeCommandBinding.Label(i) }).ToArray();
    public WfeCommandBinding[] CommandBindings
    {
        get => _commandBindings;
        set { _commandBindings = value; if (value != null) for (int i = 0; i < value.Length && i < 42; ++i) if (value[i] != null) value[i].Slot = WfeCommandBinding.Label(i); }
    }

    public string UnitSaveKey { get; set; } = "";
    public string UtilityInterfaceKey { get; set; } = "";
    public string UtilityWideScreenKey { get; set; } = "";
    public string UtilityWindowModeKey { get; set; } = "";
    public string UtilityMouseLockKey { get; set; } = "";
    public string UtilityPauseKey { get; set; } = "";
    public string UtilityClearMessagesKey { get; set; } = "";
    public string UtilityClearChatKey { get; set; } = "";
    public string UtilityToggleMultiboardKey { get; set; } = "";
    public string UtilityShowHideMultiboardKey { get; set; } = "";

    private string? UtilityKeysError()
    {
        var used = new HashSet<(int Code, int Modifiers)>();
        foreach (string text in UtilityKeys)
        {
            if (text == null || text.Length > 40) return "工具快捷鍵無效。";
            if (text.Length == 0) continue;
            var key = WfeCommandBinding.Parse(text);
            if (key.Code == 0) return "工具快捷鍵無效；留白可停用該操作。";
            if (!used.Add(key)) return "工具操作之間不可使用相同快捷鍵。";
            if (HeroHotkeys && key.Modifiers == 0 && key.Code is >= 0x70 and <= 0x76) return "英雄快捷鍵啟用時，F1–F7 由英雄列使用。";
            if (NonCameraCoreKeys(includeUtility: false).Any(other => key == WfeCommandBinding.Parse(other ?? "")))
                return "工具快捷鍵與其他已啟用的操作重複，請使用不同按鍵或輔助鍵。";
        }
        return null;
    }

    public string UnitSelectKey { get; set; } = "";
    public string UnitAutoSelectKey { get; set; } = "";
    public string UnitClearSelectionKey { get; set; } = "";
    public int UnitCameraMode { get; set; }

    private string? UnitKeysError()
    {
        var used = new HashSet<(int Code, int Modifiers)>();
        foreach (string text in UnitKeys)
        {
            if (text == null || text.Length > 40) return "單位快捷鍵無效。";
            if (text.Length == 0) continue;
            var key = WfeCommandBinding.Parse(text);
            if (key.Code == 0) return "單位快捷鍵無效；留白可停用該操作。";
            if (!used.Add(key)) return "單位操作之間不可使用相同快捷鍵。";
        }
        return null;
    }

    public bool HeroHotkeys { get; set; }
    public int HeroCameraTimeoutMs { get; set; } = 1000;
    public int HeroCameraMode { get; set; }
    private WfeHeroBinding[] _heroBindings = Enumerable.Range(1, 7).Select(i => new WfeHeroBinding { Key = "F" + i, Slot = "英雄 " + i }).ToArray();
    public WfeHeroBinding[] HeroBindings
    {
        get => _heroBindings;
        set { _heroBindings = value; if (value != null) for (int i = 0; i < value.Length && i < 7; ++i) if (value[i] != null) value[i].Slot = "英雄 " + (i + 1); }
    }
    public bool HotkeysHeroesOnly { get; set; }
    public string SelfCastKey { get; set; } = "";
    public string AutocastToggleKey { get; set; } = "";

    [JsonIgnore] public IEnumerable<WfeCommandBinding> AbilityBindings => CommandBindings.Take(12);
    [JsonIgnore] public IEnumerable<WfeCommandBinding> ItemBindings => CommandBindings.Skip(12).Take(6);
    [JsonIgnore] public IEnumerable<WfeCommandBinding> SpellbookBindings => CommandBindings.Skip(18).Take(12);
    [JsonIgnore] public IEnumerable<WfeCommandBinding> ShopBindings => CommandBindings.Skip(30).Take(12);

    [JsonIgnore]
    public string? ValidationError =>
        RangeError() ??
        (InterfaceAspectRatio is < 0 or > 4 ? "介面比例必須選擇原版預設、4:3、16:9、21:9 或 32:9。" : null) ??
        UtilityKeysError() ??
        UnitKeysError() ??
        CameraError() ??
        (!IsFiniteFloat(CameraDefaultDistance) ? "鏡頭預設距離必須為可用的有限數值。" :
        !IsFiniteFloat(CameraDefaultHeight) ? "鏡頭預設高度必須為可用的有限數值。" :
        !IsFiniteFloat(CameraDefaultIncline) ? "鏡頭預設傾角必須為可用的有限數值。" :
        !IsFiniteFloat(CameraDefaultRotation) ? "鏡頭預設旋轉必須為可用的有限數值。" :
        !InRange(CameraDistanceStep, 0.01, 10000) ? "鏡頭距離調整步長超出有效範圍（0.01–10000）。" :
        !InRange(CameraHeightStep, 0.01, 10000) ? "鏡頭高度調整步長超出有效範圍（0.01–10000）。" :
        !InRange(CameraInclineStep, 0.01, 360) ? "鏡頭傾角調整步長超出有效範圍（0.01–360）。" :
        !InRange(CameraRotationStep, 0.01, 360) ? "鏡頭旋轉調整步長超出有效範圍（0.01–360）。" :
        !InRange(CameraFarZ, 100, 1000000) ? "鏡頭最遠裁切距離 FarZ 超出有效範圍（100–1000000）。" :
        !InRange(CameraFogZ, 100, 1000000) ? "鏡頭霧效距離 FogZ 超出有效範圍（100–1000000）。" :
        !InRange(CameraDistanceMin, 1, 100000) ? "鏡頭距離最小值超出有效範圍（1–100000）。" :
        !InRange(CameraDistanceMax, 1, 100000) ? "鏡頭距離最大值超出有效範圍（1–100000）。" :
        !InRange(CameraHeightMin, -100000, 100000) ? "鏡頭高度最小值超出有效範圍（-100000–100000）。" :
        !InRange(CameraHeightMax, -100000, 100000) ? "鏡頭高度最大值超出有效範圍（-100000–100000）。" :
        CameraDistanceMin > CameraDistanceMax || CameraHeightMin > CameraHeightMax ? "鏡頭最小值不可大於最大值。" :
        UnitCameraMode is < 0 or > 2 ? "單位鏡頭模式需為關閉、按鍵或持續移動。" : null) ??
        WfeHeroBinding.Validate(HeroBindings) ??
        (HeroCameraTimeoutMs is < 0 or > 60000 ? "連按英雄鍵間隔需為 0–60000 毫秒。" :
        HeroCameraMode is < 0 or > 2 ? "英雄鏡頭模式需為連按、單按或按住。" : null) ??
        WfeCommandBinding.Validate(CommandBindings) ??
        (!ModifierValid(SelfCastKey) || !ModifierValid(AutocastToggleKey) ? "施法輔助鍵需為可按住的單一鍵盤或滑鼠按鍵；留白為停用。" :
        SelfCastKey.Length != 0 && AutocastToggleKey.Length != 0 && WfeCommandBinding.Parse(SelfCastKey).Code == WfeCommandBinding.Parse(AutocastToggleKey).Code ? "自身施法與自動施法切換不可使用同一輔助鍵。" :
        !InRange(HealthBarHeight, 0.001, 0.05) ? "血條高度需為 0.001–0.05。" :
        !InRange(ManaBarHeight, 0.001, 0.05) ? "魔力條高度需為 0.001–0.05。" :
        !IsHexColor(OwnHealthBarColor) ? "自己的血條顏色需為 8 位 ARGB 十六進制。" :
        !IsHexColor(AllyHealthBarColor) ? "盟友血條顏色需為 8 位 ARGB 十六進制。" :
        !IsHexColor(EnemyHealthBarColor) ? "敵方血條顏色需為 8 位 ARGB 十六進制。" :
        !IsHexColor(AggressiveHealthBarColor) ? "中立敵對血條顏色需為 8 位 ARGB 十六進制。" :
        !IsHexColor(PassiveHealthBarColor) ? "中立被動血條顏色需為 8 位 ARGB 十六進制。" :
        !IsHexColor(HealthTextColor) ? "生命文字顏色（00000000 為隨血量變色）需為 8 位十六進制。" :
        !IsHexColor(ManaTextColor) ? "魔力文字顏色（ARGB）需為 8 位十六進制。" :
        !InRange(PhysicalDamageOffset, -2000, 2000) ? "物理傷害水平偏移需為 -2000–2000。" :
        !InRange(MagicalDamageOffset, -2000, 2000) ? "魔法傷害水平偏移需為 -2000–2000。" :
        !InRange(DamageHeight, -1000, 5000) ? "傷害文字高度需為 -1000–5000。" :
        !InRange(DamageAngle, 0, 360) ? "傷害文字移動角度需為 0–360。" :
        !InRange(DamageSpeed, 0, 2000) ? "傷害文字移動速度需為 0–2000。" :
        LanDelayMs is < 0 or > 1000 ? "區域網路延遲（毫秒）需為 0–1000。" :
        BattleNetDelayMs is < 0 or > 1000 ? "Battle.net 延遲（毫秒）需為 0–1000。" :
        GameStartDelaySeconds is < 0 or > 300 ? "開始遊戲倒數（秒）需為 0–300。" :
        !IsHexColor(CooldownShadowColor) ? "冷卻文字陰影顏色（ARGB）需為 8 位十六進制。" :
        AutoCastMouseDelayMs is < 1 or > 1000 ? "自動施法滑鼠延遲需為 1–1000 毫秒。" :
        GraphicsFpsLimit is < 0 or > 1000 ? "FPS 上限需為 0–1000；0 為不限。" :
        GraphicsRefreshRate is < 0 or > 1000 ? "刷新率需為 0–1000 Hz；0 使用原生模式。" : null) ??
        ChatBindingsError() ??
        (RightClickDelayMs is < 1 or > 1000 ? "右鍵連點間隔（毫秒）需為 1–1000。" :
        !IsHexColor(ManaBarColor) ? "魔力條顏色（ARGB）需為 8 位十六進制，例如 FF008CFF。" :
        CooldownRefreshMs is < 50 or > 1000 ? "冷卻更新間隔（毫秒）需為 50–1000。" :
        !InRange(CooldownTextSize, 0.5, 4) ? "冷卻字體大小需為 0.5–4。" :
        !IsHexColor(CooldownTextColor) ? "冷卻文字顏色（ARGB）需為 8 位十六進制，例如 FF008CFF。" :
        !InRange(BuffTextSize, 0.5, 4) ? "狀態時間文字大小需為 0.5–4。" :
        BuffRefreshMs is < 5 or > 1000 ? "狀態更新間隔（毫秒）需為 5–1000。" :
        !InRange(DamageTextSize, 6, 30) ? "傷害字體大小需為 6–30。" :
        !InRange(DamageDurationSeconds, 0.5, 10) ? "傷害文字停留時間（秒）需為 0.5–10。" :
        !IsHexColor(PhysicalDamageColor) ? "物理傷害顏色（ARGB）需為 8 位十六進制，例如 FF008CFF。" :
        !IsHexColor(MagicalDamageColor) ? "魔法傷害顏色（ARGB）需為 8 位十六進制，例如 FF008CFF。" :
        null);

    private static bool ModifierValid(string? key) =>
        key != null && (key.Length == 0 || (key.Length <= 40 && WfeCommandBinding.Parse(key) is { Code: > 0 and < 256, Modifiers: 0 }));

    public WfeSettings Copy()
    {
        var copy = (WfeSettings)MemberwiseClone();
        copy.CommandBindings = CommandBindings?.Select(b => b?.Copy()!).ToArray()!;
        copy.HeroBindings = HeroBindings?.Select(b => b?.Copy()!).ToArray()!;
        copy.QuickChatBindings = QuickChatBindings == null ? null! : new(QuickChatBindings.Select(b => b?.Copy()!));
        return copy;
    }
}
