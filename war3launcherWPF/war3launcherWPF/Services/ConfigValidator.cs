using System.Globalization;
using System.IO;
using war3launcherWPF.Config;
using war3launcherWPF.Constants;

namespace war3launcherWPF.Services;

public static class ConfigValidator
{
    private static readonly char[] PeerIpSeparators = ['\r', '\n', ',', ';'];

    public static string NormalizePlayerName(string? name) =>
        string.IsNullOrWhiteSpace(name) || name.AsSpan().Trim().Equals(AppConstants.DefaultPlaceholderText, StringComparison.Ordinal) ? "玩家" : name;

    public static ValidationResult ValidateConfig(AppConfig config, bool checkSharedKeys = true)
    {
        var errors = new List<string>();
        void Check(object? section, string? error, string nullMsg)
        {
            if (section == null) errors.Add(nullMsg);
            else if (error != null) errors.Add(error);
        }

        if (config.SharedFeatures?.ValidationError is string sharedError) errors.Add(sharedError);
        try
        {
            config.SharedChat?.Validate();
            if (checkSharedKeys && config.Wfe is { ValidationError: null } && config.Fullscreen is { ValidationError: null } &&
                config.MapReveal is { ValidationError: null } && config.Hotkeys is { ValidationError: null } && config.UnitInfo != null &&
                SharedHotkeyOwnership.Conflict(config) is string keysError)
                errors.Add(keysError);
        }
        catch (InvalidDataException error) { errors.Add(error.Message); }

        if (string.IsNullOrWhiteSpace(config.Name)) errors.Add("用戶名不能為空");
        else if (config.Name.Length > 50) errors.Add("用戶名不能超過50個字符");
        else try { _ = WarcraftPlayerName.Encode(config.Name); } catch (InvalidDataException error) { errors.Add(error.Message); }

        if (string.IsNullOrWhiteSpace(config.Mode)) errors.Add("模式不能為空");
        else if (config.Mode != AppConstants.PerformanceMode && config.Mode != AppConstants.StableMode && config.Mode != AppConstants.CompatibilityMode)
            errors.Add($"無效的模式: {config.Mode}");

        foreach (var (section, error, nullMsg) in new (object?, string?, string)[]
        {
            (config.Wfe, config.Wfe?.ValidationError, "遊戲輔助設定不能為空。"),
            (config.StormBreaker, config.StormBreaker?.ValidationError, "記憶體優化設定不能為空。"),
            (config.WarcraftHelper, config.WarcraftHelper?.ValidationError, "遊戲優化設定不能為空。"),
            (config.UnitInfo, config.UnitInfo?.ValidationError, "單位信息框設定不能為空。"),
            (config.Hotkeys, config.Hotkeys?.ValidationError, "按鍵設定不能為空。"),
            (config.PlatformSimulation, config.PlatformSimulation?.ValidationError, "平台參數模擬設定不能為空。"),
            (config.TradeDisplay, config.TradeDisplay?.ValidationError, "交易顯示設定不能為空。"),
            (config.Fullscreen, config.Fullscreen?.ValidationError, "全螢幕切換設定不能為空。")
        }) Check(section, error, nullMsg);

        if (checkSharedKeys && config.Fullscreen?.HotkeyConflict(config.FullScreenSwitcher, config.Inv, config.Hotkeys) is string shortcutError)
            errors.Add(shortcutError);
        Check(config.MapReveal, config.MapReveal?.ValidationError, "開圖設定不能為空。");
        if (checkSharedKeys && config.MapReveal?.HotkeyConflict(config.MapHack, config.Inv, config.Hotkeys, config.FullScreenSwitcher, config.Fullscreen) is string mapKeyError)
            errors.Add(mapKeyError);

        if (!string.IsNullOrEmpty(config.ReloadSettingsKey))
        {
            var reloadKey = WfeCommandBinding.Parse(config.ReloadSettingsKey);
            if (config.ReloadSettingsKey.Length > 40 || reloadKey.Code is <= 0 or > 255 or 0x10 or 0x11 or 0x12 or 1 or 2 or 4 or 5 or 6)
                errors.Add("重載設定快捷鍵無效，請使用有效的鍵盤按鍵或組合鍵。");
        }
        if (ValidateLanPeerIps(config.LanPeerIps) is string lanPeerError) errors.Add(lanPeerError);

        if (string.IsNullOrWhiteSpace(config.FontOption)) errors.Add("字體選項不能為空");
        else if (!CustomFontStore.IsBuiltIn(config.FontOption) && !CustomFontStore.IsValidName(config.FontOption))
            errors.Add($"無效的字體選項: {config.FontOption}");

        return new() { IsValid = errors.Count == 0, Errors = errors };
    }

    public static bool TryParseIpv4Endpoint(string? text, out string normalizedIp, out int port)
    {
        normalizedIp = string.Empty;
        port = 6112;
        if (string.IsNullOrWhiteSpace(text)) return false;
        string s = text.Trim();
        if (s.Length > 64) return false;
        int colon = s.IndexOf(':');
        if (colon >= 0 && (!int.TryParse(s[(colon + 1)..].Trim(), NumberStyles.None, CultureInfo.InvariantCulture, out port) || port is < 1 or > 65535))
            return false;
        string[] octets = (colon >= 0 ? s[..colon].Trim() : s).Split('.');
        if (octets.Length != 4) return false;
        Span<byte> b = stackalloc byte[4];
        for (int i = 0; i < 4; i++)
            if (octets[i].Length is 0 or > 3 || !byte.TryParse(octets[i], NumberStyles.None, CultureInfo.InvariantCulture, out b[i]))
                return false;
        if ((b[0] | b[1] | b[2] | b[3]) == 0) return false;
        normalizedIp = $"{b[0]}.{b[1]}.{b[2]}.{b[3]}";
        return true;
    }

    public static List<string>? NormalizeLanPeerIpsText(string? rawText)
    {
        if (string.IsNullOrWhiteSpace(rawText)) return null;
        var result = new List<string>();
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (string token in rawText.Split(PeerIpSeparators, StringSplitOptions.RemoveEmptyEntries))
        {
            string trimmed = token.Trim();
            if (trimmed.Length == 0) continue;
            if (TryParseIpv4Endpoint(trimmed, out string ip, out int port))
            {
                string canonical = port == 6112 ? ip : $"{ip}:{port}";
                if (seen.Add(canonical)) result.Add(canonical);
            }
            else result.Add(trimmed);
        }
        return result.Count == 0 ? null : result;
    }

    public static string? ValidateLanPeerIps(IReadOnlyList<string>? peerIps)
    {
        if (peerIps == null || peerIps.Count == 0) return null;
        if (peerIps.Count > 64) return "直連房間 IP 清單最多支援 64 筆位址。";
        foreach (string? raw in peerIps)
        {
            if (raw == null) return "直連房間 IP 清單不可包含空白或空值項目。";
            foreach (string part in raw.Split(PeerIpSeparators, StringSplitOptions.RemoveEmptyEntries))
                if (part.Trim() is { Length: > 0 } item && !TryParseIpv4Endpoint(item, out _, out _))
                    return $"無效的直連房間 IP 格式：{item}（請輸入有效的 IPv4 位址，例如 26.12.34.56 或 26.12.34.56:6112）。";
        }
        return null;
    }

    public static AppConfig GetDefaultConfig() => new()
    {
        Name = AppConstants.DefaultPlaceholderText,
        Mode = AppConstants.StableMode,
        FontOption = AppConstants.UnicodeFont
    };
}

public class ValidationResult
{
    public bool IsValid { get; set; }
    public List<string> Errors { get; set; } = new();
}
