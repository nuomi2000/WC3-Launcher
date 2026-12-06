using System.Globalization;
using System.IO;
using System.Security.Cryptography;
using System.Text.Json;
using System.Threading;
using war3launcherWPF.Config;
using war3launcherWPF.Constants;
using war3launcherWPF.Services.Interfaces;
using war3launcherWPF.Utils;

namespace war3launcherWPF.Services;

public class ConfigService : IConfigService
{
    private readonly string _configFilePath;
    private readonly ILogger _logger;
    private readonly SemaphoreSlim _gate = new(1, 1);
    private readonly JsonSerializerOptions _jsonOptions = new() { WriteIndented = true };
    // Serialized data prevents callers from mutating the cache through returned objects.
    private string? _cachedJson;
    private DateTime _cachedWriteTime;

    private string ConfigDir => Path.GetDirectoryName(_configFilePath)!;
    private string BackupDir => Path.Combine(ConfigDir, "Backups");

    public ConfigService(ILogger logger, string? configFilePath = null)
    {
        _logger = logger;
        _configFilePath = Path.GetFullPath(configFilePath ?? Path.Combine(GameDirectory.Current, AppConstants.ConfigFileName));
        BackupManager.Logger ??= _logger.LogInformation;
        BackupManager.MoveExistingBackups(_configFilePath);
    }

    public async Task<AppConfig> LoadConfigAsync()
    {
        await _gate.WaitAsync().ConfigureAwait(false);
        LastCorruptConfigCopy = LastMigrationSaveWarning = null;
        try
        {
            MapArchiveEditor.RejectExportLinks(_configFilePath);
            if (!File.Exists(_configFilePath))
            {
                var config = ConfigValidator.GetDefaultConfig();
                ImportLegacyHelper(config);
                ImportLegacyMapReveal(config);
                ImportLegacyWfe(config);
                ApplySharedMigrations(config);
                WarnFontRepairConflict(config);
                await SaveImportedConfigAsync(config).ConfigureAwait(false);
                return config;
            }

            var fileInfo = new FileInfo(_configFilePath);
            if (fileInfo.Length > ConfigurationJson.MaximumBytes)
                throw new InvalidDataException("配置檔案超過大小上限");

            var writeTime = fileInfo.LastWriteTimeUtc;
            string json = _cachedJson != null && writeTime == _cachedWriteTime
                ? _cachedJson
                : await File.ReadAllTextAsync(_configFilePath).ConfigureAwait(false);
            var loaded = JsonSerializer.Deserialize<AppConfig>(json, _jsonOptions)
                ?? throw new InvalidDataException("配置內容無效");

            // Normalize old key names before INI import, so the import sees their actual keys.
            bool migratedHotkeys = MigrateLegacyHotkeys(loaded), imported = migratedHotkeys, usingDefaultMapReveal;
            using (var document = JsonDocument.Parse(json))
            {
                var root = document.RootElement;
                imported |= !root.TryGetProperty("WarcraftHelper", out _) && ImportLegacyHelper(loaded);
                bool missingMapReveal = !root.TryGetProperty("MapReveal", out _);
                bool importedMapReveal = missingMapReveal && ImportLegacyMapReveal(loaded);
                imported |= importedMapReveal;
                usingDefaultMapReveal = missingMapReveal && !importedMapReveal;
                imported |= !root.TryGetProperty("Wfe", out _) && ImportLegacyWfe(loaded);
            }

            if (usingDefaultMapReveal) imported |= RepairDefaultMapRevealHotkeys(loaded);
            if (migratedHotkeys) RepairMigratedHotkeyConflicts(loaded);
            imported |= ApplySharedMigrations(loaded);
            if (!ConfigValidator.ValidateConfig(loaded, false).IsValid)
                throw new InvalidDataException("配置內容無效");

            // Existing cross-module collisions are not corrupt JSON; preserve user file until resolved.
            string? overlap = SharedHotkeyOwnership.Conflict(loaded);
            if (overlap != null) _logger.LogWarning(overlap);
            WarnFontRepairConflict(loaded);

            if (imported && overlap == null)
            {
                await SaveImportedConfigAsync(loaded).ConfigureAwait(false);
                return loaded;
            }

            (_cachedJson, _cachedWriteTime) = (json, writeTime);
            return loaded;
        }
        catch (Exception ex)
        {
            _logger.LogError("載入配置失敗，保留原始檔案並使用預設配置", ex);
            PreserveCorruptConfig();
            return ConfigValidator.GetDefaultConfig();
        }
        finally { _gate.Release(); }
    }

    private bool ApplySharedMigrations(AppConfig config) =>
        SharedFeatureMigration.Apply(config, ConfigDir, _logger.LogWarning) |
        SharedChatMigration.Apply(config, ConfigDir, _logger.LogWarning, requireLegacySource: true);

    /// <summary>Path of the last preserved unreadable config, for UI notification. Null when none.</summary>
    public string? LastCorruptConfigCopy { get; private set; }

    /// <summary>A storage failure after a valid load/import; the loaded settings remain usable.</summary>
    public string? LastMigrationSaveWarning { get; private set; }

    private bool MigrateLegacyHotkeys(AppConfig config)
    {
        if (config.Hotkeys != null && config.Hotkeys.ValidationError == null) return false;
        var defaults = new HotkeySettings();
        var repaired = config.Hotkeys?.Copy() ?? defaults.Copy();
        string[] slots = repaired.Slots.Select(NormalizeLegacyKey).ToArray();
        (repaired.Slot1, repaired.Slot2, repaired.Slot3, repaired.Slot4, repaired.Slot5, repaired.Slot6) =
            (slots[0], slots[1], slots[2], slots[3], slots[4], slots[5]);
        if (repaired.SmartCastKeys == null || repaired.SmartCastKeys.Any(c => !char.IsAsciiLetter(c)))
        {
            string? normalized = repaired.SmartCastKeys?.ToUpperInvariant();
            repaired.SmartCastKeys = normalized != null && normalized.All(char.IsAsciiLetterUpper) ? normalized : defaults.SmartCastKeys;
        }
        if (repaired.SmartCastDelayMs is < 0 or > 100) repaired.SmartCastDelayMs = defaults.SmartCastDelayMs;
        if (repaired.ValidationError != null) ResetMigratedInventoryKeys(repaired);
        config.Hotkeys = repaired;
        _logger.LogInformation("已轉換舊版按鍵設定；玩家名稱與原有功能開關保留。");
        return true;
    }

    private void RepairMigratedHotkeyConflicts(AppConfig config)
    {
        if (config.Fullscreen?.HotkeyConflict(config.FullScreenSwitcher, config.Inv, config.Hotkeys) != null ||
            config.MapReveal?.HotkeyConflict(config.MapHack, config.Inv, config.Hotkeys, config.FullScreenSwitcher, config.Fullscreen) != null)
            ResetMigratedInventoryKeys(config.Hotkeys);
    }

    private bool RepairDefaultMapRevealHotkeys(AppConfig config)
    {
        if (!config.MapHack || config.MapReveal == null) return false;
        var settings = config.MapReveal;
        var blocked = new HashSet<int>();
        if (config.Inv && config.Hotkeys != null) blocked.UnionWith(config.Hotkeys.Slots.Select(HotkeySettings.ToVirtualKey));
        int fsKey = config.FullScreenSwitcher ? config.Fullscreen?.Shortcut switch { "F11" => 0x7A, "F12" => 0x7B, _ => 0 } : 0;
        if (fsKey != 0) blocked.Add(fsKey);

        var reserved = new HashSet<int>(blocked);
        reserved.UnionWith(settings.Keys);
        string AvailableKey(string key)
        {
            if (!blocked.Contains(MapRevealSettings.ToVirtualKey(key))) return key;
            string replacement = Enumerable.Range(1, 12).Select(i => $"F{i}")
                .First(c => !reserved.Contains(MapRevealSettings.ToVirtualKey(c)));
            reserved.Add(MapRevealSettings.ToVirtualKey(replacement));
            return replacement;
        }

        string toggle = AvailableKey(settings.ToggleKey), fog = AvailableKey(settings.FogKey);
        if (toggle == settings.ToggleKey && fog == settings.FogKey) return false;
        (settings.ToggleKey, settings.FogKey) = (toggle, fog);
        _logger.LogWarning($"舊設定缺少可用的開圖選項，預設開圖快捷鍵已調整為 {toggle}／{fog}；玩家名稱、物品欄按鍵與原有功能開關保留。");
        return true;
    }

    private void ResetMigratedInventoryKeys(HotkeySettings settings)
    {
        var d = new HotkeySettings();
        (settings.Slot1, settings.Slot2, settings.Slot3, settings.Slot4, settings.Slot5, settings.Slot6) =
            (d.Slot1, d.Slot2, d.Slot3, d.Slot4, d.Slot5, d.Slot6);
        _logger.LogWarning("舊物品欄按鍵無法安全轉換，已恢復按鍵 1–6；玩家名稱、功能開關及其他設定保留。");
    }

    private static string NormalizeLegacyKey(string? key)
    {
        if (HotkeySettings.ToVirtualKey(key) != 0) return key!;
        string normalized = key?.Trim().ToUpperInvariant() ?? "";
        if (HotkeySettings.ToVirtualKey(normalized) != 0) return normalized;
        return normalized.StartsWith('F') &&
            int.TryParse(normalized.AsSpan(1), NumberStyles.Integer, CultureInfo.InvariantCulture, out int n) && n is >= 1 and <= 12
            ? $"F{n}" : normalized;
    }

    private async Task SaveImportedConfigAsync(AppConfig config)
    {
        try { await SaveCoreAsync(ConfigurationJson.Serialize(config)).ConfigureAwait(false); }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            LastMigrationSaveWarning = "已保留玩家名稱、原有功能開關及已轉換或匯入的設定，但目前無法保存至 config.json。\n" +
                "請解除檔案鎖定或修正存取權限後，稍後按「儲存」重試。\n\n" + ex.Message;
            _logger.LogWarning(LastMigrationSaveWarning);
        }
    }

    private void WarnFontRepairConflict(AppConfig config)
    {
        if (SharedHotkeyOwnership.FontRepairConflict(config, ConfigDir, _logger.LogWarning) is string overlap)
            _logger.LogWarning(overlap);
    }

    // Keeps an unreadable config outside the 10-file backup rotation.
    private void PreserveCorruptConfig()
    {
        try
        {
            if (!File.Exists(_configFilePath) || (File.GetAttributes(_configFilePath) & FileAttributes.ReparsePoint) != 0) return;
            MapArchiveEditor.RejectExportLinks(_configFilePath);
            if (new FileInfo(_configFilePath).Length > ConfigurationJson.MaximumBytes)
            {
                _logger.LogWarning("無法讀取的設定檔超過大小上限，已略過另存複製：" + _configFilePath);
                return;
            }
            string directory = BackupDir;
            MapArchiveEditor.RejectExportLinks(directory);
            Directory.CreateDirectory(directory);
            MapArchiveEditor.RejectExportLinks(directory);
            byte[] bytes = File.ReadAllBytes(_configFilePath);
            string hash = Convert.ToHexString(SHA256.HashData(bytes))[..12];
            if (Directory.GetFiles(directory, $"config.corrupt.*.{hash}.json").FirstOrDefault() is string existing)
            {
                LastCorruptConfigCopy = existing;
                return;
            }
            string target = Path.Combine(directory, $"config.corrupt.{DateTime.UtcNow:yyyyMMdd_HHmmss}.{hash}.json");
            File.WriteAllBytes(target, bytes);
            LastCorruptConfigCopy = target;
            _logger.LogWarning($"無法讀取的設定已另存（不會被自動清理）：{target}");
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            _logger.LogWarning("無法另存損壞的設定檔：" + ex.Message);
        }
    }

    private bool RunLegacyImport(Func<bool> action, string warnPrefix)
    {
        try { return action(); }
        catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException or ArgumentException)
        {
            _logger.LogWarning(warnPrefix + ex.Message);
            return false;
        }
    }

    private static bool ParseLegacyBool(string value, string errorMessage) => value.Trim().ToLowerInvariant() switch
    {
        "true" or "yes" or "on" or "1" => true,
        "false" or "no" or "off" or "0" => false,
        _ => throw new InvalidDataException(errorMessage)
    };

    private bool ImportLegacyWfe(AppConfig config) => RunLegacyImport(() =>
    {
        if (WfeLegacyImport.Read(ConfigDir) is not { } settings) return false;
        config.Wfe = settings;
        _logger.LogInformation("已匯入舊版遊戲輔助設定及啟用狀態，原始設定檔保留；FPS／地圖大小限制由載入器協調，改鍵沿用原有功能。");
        return true;
    }, "舊版遊戲輔助設定無法匯入，保留原檔並使用預設值：");

    private bool ImportLegacyMapReveal(AppConfig config)
    {
        string path = Path.Combine(ConfigDir, "Mods", "Soda.ini");
        return File.Exists(path) && RunLegacyImport(() =>
        {
            var ini = IniSettingsFile.Read(path);
            var settings = new MapRevealSettings();
            foreach (string name in new[] { "ClickableUnits", "EnemyPings", "EnableTrade", "DotaAHBypass" })
                if (ini.Get("Maphack", name) is string value)
                    typeof(MapRevealSettings).GetProperty(name)!.SetValue(settings, ParseLegacyBool(value, "Soda.ini 布林值無效"));

            string[] supportedKeys = ["Plus", "Minus", "NumPlus", "NumMinus", .. Enumerable.Range(1, 12).Select(i => $"F{i}")];
            foreach (var (legacy, current) in new[] {
                ("ToggleMaphackHotkey", "ToggleKey"), ("ToggleFogHotkey", "FogKey"),
                ("IncreaseDistanceHotkey", "IncreaseKey"), ("DecreaseDistanceHotkey", "DecreaseKey") })
            {
                if (ini.Get("NeoN", legacy) is not string value) continue;
                if (!int.TryParse(value, out int key)) throw new InvalidDataException("Soda.ini 快捷鍵無效");
                string name = supportedKeys.FirstOrDefault(k => MapRevealSettings.ToVirtualKey(k) == key)
                    ?? throw new InvalidDataException("Soda.ini 快捷鍵不在支援範圍");
                typeof(MapRevealSettings).GetProperty(current)!.SetValue(settings, name);
            }
            if (settings.ValidationError != null ||
                settings.HotkeyConflict(config.MapHack, config.Inv, config.Hotkeys, config.FullScreenSwitcher, config.Fullscreen) != null)
                throw new InvalidDataException("Soda.ini 的設定或快捷鍵有衝突");
            config.MapReveal = settings;
            _logger.LogInformation("已匯入 Mods/Soda.ini；原始設定檔保留。");
            return true;
        }, "Soda.ini 無法匯入，保留原檔並使用預設開圖設定：");
    }

    private bool ImportLegacyHelper(AppConfig config)
    {
        string path = Path.Combine(ConfigDir, "WarcraftHelper.ini");
        return File.Exists(path) && RunLegacyImport(() =>
        {
            var ini = IniSettingsFile.Read(path);
            var settings = new WarcraftHelperSettings();
            foreach (var prop in typeof(WarcraftHelperSettings).GetProperties().Where(p => p.PropertyType == typeof(bool)))
                if (ini.Get("Options", prop.Name) is string value)
                    prop.SetValue(settings, ParseLegacyBool(value, "舊版遊戲優化 INI 布林值無效"));
            if (ini.Get("Options", "TargetFps") is string fps)
                settings.TargetFps = int.TryParse(fps, out int parsed) ? parsed : throw new InvalidDataException("舊版遊戲優化 INI FPS 無效");
            if (settings.ValidationError != null) throw new InvalidDataException(settings.ValidationError);
            config.WarcraftHelper = settings;
            _logger.LogInformation("已匯入舊版遊戲優化 INI；原始 INI 保留供備份。");
            return true;
        }, "無法匯入舊版遊戲優化 INI，使用預設遊戲優化設定：");
    }

    public async Task SaveConfigAsync(AppConfig config)
    {
        ArgumentNullException.ThrowIfNull(config);
        string json = ConfigurationJson.Serialize(config);
        var snapshot = JsonSerializer.Deserialize<AppConfig>(json, _jsonOptions)!;
        SharedHotkeyOwnership.RequireFontRepairOwnership(snapshot, ConfigDir);
        if (!await ValidateConfigAsync(snapshot).ConfigureAwait(false))
            throw new ArgumentException("配置驗證失敗", nameof(config));
        await SaveUnderGateAsync(json, "保存配置失敗，原始配置已保留",
            () => SharedHotkeyOwnership.RequireFontRepairOwnership(snapshot, ConfigDir)).ConfigureAwait(false);
    }

    internal async Task SaveStandaloneConfigAsync(AppConfig config)
    {
        ArgumentNullException.ThrowIfNull(config);
        await SaveUnderGateAsync(ConfigurationJson.Serialize(config), "保存獨立工具偏好失敗，原始配置已保留").ConfigureAwait(false);
    }

    private async Task SaveUnderGateAsync(string json, string errorLog, Action? preSaveCheck = null)
    {
        await _gate.WaitAsync().ConfigureAwait(false);
        try { preSaveCheck?.Invoke(); await SaveCoreAsync(json).ConfigureAwait(false); }
        catch (Exception ex) { _logger.LogError(errorLog, ex); throw; }
        finally { _gate.Release(); }
    }

    private async Task SaveCoreAsync(string json)
    {
        ConfigurationJson.ValidateSize(json);
        MapArchiveEditor.RejectExportLinks(_configFilePath);
        MapArchiveEditor.RejectExportLinks(BackupDir);
        Directory.CreateDirectory(ConfigDir);
        string temporaryPath = Path.Combine(ConfigDir, $".config-{Guid.NewGuid():N}.tmp");
        try
        {
            await File.WriteAllTextAsync(temporaryPath, json).ConfigureAwait(false);
            if (File.Exists(_configFilePath))
            {
                Directory.CreateDirectory(BackupDir);
                string backupPath = Path.Combine(BackupDir,
                    $"config.backup.{DateTime.UtcNow:yyyyMMdd_HHmmss_fffffff}.{Guid.NewGuid():N}.json");
                try
                {
                    // ReplaceFile preserves the old file instance for native readers sharing delete access.
                    File.Replace(temporaryPath, _configFilePath, backupPath);
                }
                catch (IOException failure) when ((failure.HResult & 0xffff) is 1176 or 1177)
                {
                    try { if (!File.Exists(_configFilePath) && File.Exists(backupPath)) File.Copy(backupPath, _configFilePath, false); }
                    catch (Exception rollback)
                    {
                        throw new IOException("設定保存失敗，原設定備份位於：\n" + backupPath, new AggregateException(failure, rollback));
                    }
                    throw;
                }
            }
            else File.Move(temporaryPath, _configFilePath);

            LastMigrationSaveWarning = null;
            (_cachedJson, _cachedWriteTime) = (json, File.GetLastWriteTimeUtc(_configFilePath));
            BackupManager.CleanupOldBackups(BackupDir, 10);
            _logger.LogInformation($"配置已保存: {_configFilePath}");
        }
        finally { SafeArchiveIo.SafeDelete(temporaryPath); }
    }

    public Task<AppConfig> GetDefaultConfigAsync() => Task.FromResult(ConfigValidator.GetDefaultConfig());

    public Task<bool> ValidateConfigAsync(AppConfig config)
    {
        var result = ConfigValidator.ValidateConfig(config);
        if (result.IsValid)
        {
            try { _ = ConfigurationJson.Serialize(config); }
            catch (IOException error) { result.Errors.Add(error.Message); }
            if (SharedHotkeyOwnership.FontRepairConflict(config, ConfigDir, _logger.LogWarning) is string overlap)
                result.Errors.Add(overlap);
            result.IsValid = result.Errors.Count == 0;
        }
        foreach (var error in result.Errors) _logger.LogWarning($"配置驗證錯誤: {error}");
        return Task.FromResult(result.IsValid);
    }

    // Reference assignment is atomic; blocking on the async gate here could freeze the UI thread.
    public void ClearCache() => Volatile.Write(ref _cachedJson, null);
}
