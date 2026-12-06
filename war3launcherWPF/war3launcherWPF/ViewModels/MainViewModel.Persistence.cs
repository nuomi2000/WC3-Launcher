using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Text.Json;
using System.Windows.Media;
using war3launcherWPF.Config;
using war3launcherWPF.Constants;
using war3launcherWPF.Services;
using war3launcherWPF.Utils;

namespace war3launcherWPF.ViewModels;

public partial class MainViewModel
{
    private static readonly HashSet<string> DiagnosticExtensions = new(StringComparer.OrdinalIgnoreCase) { ".log", ".txt", ".dmp" };

    private async Task<T> RunUnderSaveGateAsync<T>(Func<Task<T>> action)
    {
        await _settingsSaveGate.WaitAsync();
        try { return await action(); }
        finally { _settingsSaveGate.Release(); }
    }

    private Task RunUnderSaveGateAsync(Func<Task> action) => RunUnderSaveGateAsync(async () => { await action(); return 0; });

    private async Task WithLoadingStateAsync(Func<Task> action)
    {
        bool prev = IsLoading;
        IsLoading = true;
        try { await action(); }
        finally { IsLoading = prev; }
    }

    private async Task<bool> SaveConfigCoreAsync(
        bool showFeedback, AppConfig? request = null, string? requestedProfile = null,
        Func<IEnumerable<WfeGraphicsRefresh.Target>>? enumerate = null, Func<nint, int, uint>? send = null,
        Func<WfeGraphicsRefresh.Target, bool>? current = null, Func<int, Task>? delay = null,
        bool notifySharedSaved = true, bool syncChatToWfe = true,
        bool hotSettingsOnly = false, long? expectedCommitGeneration = null)
    {
        try
        {
            var rawConfig = request ?? CaptureConfiguration();
            var profile = requestedProfile ?? WfeExportProfileId;
            return await RunUnderSaveGateAsync(async () =>
            {
                AppConfig config = rawConfig;
                if (hotSettingsOnly)
                {
                    if ((expectedCommitGeneration.HasValue && Interlocked.Read(ref _configCommitGeneration) != expectedCommitGeneration.Value) ||
                        !HasUnsavedSettings(rawConfig) || !CanLiveReload(rawConfig))
                        return false;
                    config = HotSettingsProjection(rawConfig, _savedInputConfiguration);
                }

                _logger.LogInformation($"開始保存配置 - 用戶名: '{UserName}', 模式: {ModeIndex}");
                string nameToSave = config.Name ?? throw new InvalidDataException("設定快照缺少玩家名稱。");
                await ConfigurationSaveService.SaveSelectedProfileAsync(_basePath, _warcraftService, _configService, config, profile);
                _savedInputConfiguration = config.Copy();
                if (!hotSettingsOnly) Interlocked.Increment(ref _configCommitGeneration);
                SyncPendingLaunchSessionAfterUserSave(_basePath, config.Mode, nameToSave, !hotSettingsOnly);

                if (syncChatToWfe && config.SharedChat?.Bindings != null && config.Wfe != null && (Wfe.QuickChat || config.Wfe.QuickChat))
                    CopyQuickChat(Wfe, config.Wfe);

                await UpdateRunningSettingsAsync(enumerate, send, current, delay);
                if (showFeedback) RuntimeSettingsStatus = $"{RuntimeSettingsStatus}（已於 {DateTime.Now:HH:mm:ss} 保存）";
                if (notifySharedSaved) SharedSettingsSaved?.Invoke();

                bool userNameChanged = nameToSave != _lastSavedUserName;
                if (showFeedback) _lastSavedUserName = nameToSave;
                _logger.LogInformation($"配置保存成功，用戶名變動: {userNameChanged}");
                if (showFeedback && userNameChanged)
                    ErrorHandler.ShowInformation(string.Format(AppConstants.ConfigSaveSuccessMessage, nameToSave), AppConstants.ConfigSaveSuccessTitle);
                return true;
            });
        }
        catch (Exception ex)
        {
            _logger.LogError("保存配置時發生錯誤", ex);
            if (!showFeedback) throw;
            ErrorHandler.HandleException(ex, "保存配置");
            return false;
        }
    }

    public Task SaveStandalonePreferenceAsync(Action<AppConfig> applyPreference)
    {
        ArgumentNullException.ThrowIfNull(applyPreference);
        return RunUnderSaveGateAsync(async () =>
        {
            var b = _savedInputConfiguration?.Copy() ?? (await _configService.LoadConfigAsync()).Copy();
            applyPreference(b);
            if (_configService is ConfigService cs) await cs.SaveStandaloneConfigAsync(b);
            else await _configService.SaveConfigAsync(b);
            _savedInputConfiguration = b.Copy();
            Interlocked.Increment(ref _configCommitGeneration);
            AutoConvertScreenshotsToPng = b.AutoConvertScreenshotsToPng;
            AutoCopyScreenshotsToClipboard = b.AutoCopyScreenshotsToClipboard;
            AutoBackupRpgSaves = b.AutoBackupRpgSaves;
            MinimizeToTray = b.MinimizeToTray;
        });
    }

    public Task RestoreConfigAsync() => RunUnderSaveGateAsync(async () =>
    {
        try
        {
            var cfg = ConfigValidator.GetDefaultConfig();
            cfg.SharedFeatures = SharedFeatureSettings.Defaults();
            SharedChatMigration.Apply(cfg, _basePath, null, false);
            cfg.Name = ConfigValidator.NormalizePlayerName(cfg.Name);

            await ConfigurationResetService.RestoreAsync(_basePath, _warcraftService, _configService, cfg);
            if (!File.Exists(Path.Combine(_basePath, "Fonts", "Unicode", "source.ttf")))
                FontInstallationService.RetireBuiltInAliases(_basePath);

            ApplyConfig(cfg);
            SyncPendingLaunchSessionAfterUserSave(_basePath, cfg.Mode, cfg.Name, true);
            _lastSavedUserName = cfg.Name;
            await UpdateRunningSettingsAsync();
            SharedSettingsSaved?.Invoke();
            ErrorHandler.ShowInformation(AppConstants.ConfigRestoreSuccessMessage, AppConstants.ConfigRestoreSuccessTitle);
        }
        catch (Exception ex) { ErrorHandler.HandleException(ex, "恢復配置"); }
    });

    public void OpenCreatorProfile()
    {
        try { using var _ = Process.Start(new ProcessStartInfo("https://steamcommunity.com/id/alun8/") { UseShellExecute = true }); }
        catch (Exception ex) { ErrorHandler.HandleException(ex, "開啟汽水好胖的 Steam 個人檔案"); }
    }

    public async Task SwitchFontAsync()
    {
        try
        {
            _logger.LogInformation($"開始切換字體，當前選擇的字體: '{SelectedFont}'");
            if (string.IsNullOrEmpty(SelectedFont)) { ErrorHandler.HandleWarning(AppConstants.SelectValidFontMessage); return; }

            string targetDir = P("Fonts");
            if (CustomFontStore.Find(_basePath, SelectedFont) is string customFile)
                await _warcraftService.CopyFontFilesAsync(Path.GetDirectoryName(customFile)!, targetDir, Path.GetFileName(customFile));
            else if (SelectedFont is AppConstants.UnicodeFont or AppConstants.WenQuanYiFont)
            {
                string srcDir = _basePath + (SelectedFont == AppConstants.UnicodeFont ? @"\Fonts\Unicode\" : @"\Fonts\zhtw\");
                if (File.Exists(Path.Combine(srcDir, "source.ttf"))) await _warcraftService.CopyFontFilesAsync(srcDir, targetDir, "source.ttf");
                else FontInstallationService.RetireBuiltInAliases(_basePath);
            }
            else { ErrorHandler.HandleWarning(AppConstants.SelectValidFontMessage); return; }

            ErrorHandler.ShowInformation(AppConstants.FontSwitchSuccessMessage, AppConstants.FontSwitchSuccessTitle);
            await SaveConfigAsync();
        }
        catch (Exception ex) { _logger.LogError($"切換字體時發生錯誤: {ex.Message}", ex); ErrorHandler.HandleException(ex, "切換字體"); }
    }

    private void OpenSafeFolder(string targetPath, string actionName, Func<string>? fallbackOnCreateFail = null)
    {
        try
        {
            string resolved = targetPath;
            if (!Directory.Exists(resolved))
                try { MapArchiveEditor.RejectExportLinks(resolved); Directory.CreateDirectory(resolved); }
                catch when (fallbackOnCreateFail != null) { resolved = fallbackOnCreateFail(); }
            MapArchiveEditor.RejectExportLinks(resolved);
            MapArchiveEditor.OpenDirectoryInExplorer(resolved);
        }
        catch (Exception ex) { ErrorHandler.HandleException(ex, actionName); }
    }

    public void OpenExtensionsFolder() => OpenSafeFolder(P("Extensions"), "開啟擴充功能資料夾");
    public void OpenMapsFolder() => OpenSafeFolder(P("Maps"), "開啟地圖資料夾");
    public void OpenLogsFolder() => OpenSafeFolder(P("Logs"), "開啟日誌資料夾", FileLogger.ResolveWritableLogDirectory);
    public void OpenScreenshotsFolder() => OpenSafeFolder(ScreenshotService.GetScreenshotsDirectory(_basePath), "開啟截圖資料夾");

    private void ValidateConfigOrThrow(AppConfig config)
    {
        var v = ConfigValidator.ValidateConfig(config);
        if (!v.IsValid) throw new InvalidDataException(string.Join("\n", v.Errors));
        if ((SharedHotkeyOwnership.Conflict(config) ?? SharedHotkeyOwnership.FontRepairConflict(config, _basePath)) is string conflict)
            throw new InvalidDataException(conflict);
    }

    private async Task CommitImportedConfigAsync(AppConfig imported, string statusSuffix, string logMessage)
    {
        ValidateConfigOrThrow(imported);
        await SaveConfigCoreAsync(false, imported, WfeExportProfileId, notifySharedSaved: false);
        ApplyConfig(imported);
        SharedSettingsSaved?.Invoke();
        _lastSavedUserName = imported.Name ?? string.Empty;
        RuntimeSettingsStatus = $"{RuntimeSettingsStatus}（已於 {DateTime.Now:HH:mm:ss} {statusSuffix}）";
        _logger.LogInformation(logMessage);
    }

    public async Task ExportConfigToFileAsync(string filePath)
    {
        if (Blank(filePath)) throw new ArgumentException("請選擇有效的設定匯出路徑。", nameof(filePath));
        var config = CaptureConfiguration();
        ValidateConfigOrThrow(config);
        string json = ConfigurationJson.Serialize(config), fullPath = Path.GetFullPath(filePath);
        await WriteAtomicFileAsync(fullPath, tmp => File.WriteAllTextAsync(tmp, json, AtomicJsonStore.Utf8NoBom));
        _logger.LogInformation($"已匯出啟動器完整設定至: {fullPath}");
    }

    public async Task ImportConfigFromFileAsync(string filePath)
    {
        if (Blank(filePath) || !File.Exists(filePath)) throw new FileNotFoundException("找不到要匯入的設定檔。", filePath);
        if (new FileInfo(filePath).Length > ConfigurationJson.MaximumBytes) throw new InvalidDataException("設定檔過大，已拒絕載入。");

        string json = await File.ReadAllTextAsync(filePath);
        ConfigurationJson.ValidateSize(json);
        var imported = JsonSerializer.Deserialize<AppConfig>(json) ?? throw new InvalidDataException("設定檔內容為空或格式無效。");
        imported.Name = ConfigValidator.NormalizePlayerName(imported.Name);
        var pre = ConfigValidator.ValidateConfig(imported);
        if (!pre.IsValid) throw new InvalidDataException(string.Join("\n", pre.Errors));

        using (var doc = JsonDocument.Parse(json))
        {
            bool Missing(string prop) => !doc.RootElement.TryGetProperty(prop, out var el) || el.ValueKind == JsonValueKind.Null;
            if (Missing("SharedFeatures")) imported.SharedFeatures ??= new SharedFeatureSettings();
            if (imported.SharedFeatures != null) imported.SharedFeatures.MigrationVersion = Math.Max(imported.SharedFeatures.MigrationVersion, 2);
            if (Missing("SharedChat")) SharedChatMigration.Apply(imported, _basePath, _logger.LogWarning, false);
        }
        await CommitImportedConfigAsync(imported, "匯入設定", $"已從檔案匯入並套用啟動器設定: {filePath}");
    }

    public async Task ExportDiagnosticBundleAsync(string zipFilePath)
    {
        if (Blank(zipFilePath)) throw new ArgumentException("請選擇有效的診斷包匯出路徑。", nameof(zipFilePath));
        var config = CaptureConfiguration();
        string configJson = ConfigurationJson.Serialize(config), fullPath = Path.GetFullPath(zipFilePath);
        await WriteAtomicFileAsync(fullPath, tmp => Task.Run(() => BuildDiagnosticArchive(tmp, config, configJson)));
        _logger.LogInformation($"已匯出診斷報告包至: {fullPath}");
    }

    private void BuildDiagnosticArchive(string archivePath, AppConfig config, string configJson)
    {
        const long maxSingle = 16L * 1024 * 1024, maxTotal = 64L * 1024 * 1024;
        long totalBytes = 0;
        using var fs = new FileStream(archivePath, FileMode.Create, FileAccess.Write, FileShare.None);
        using var archive = new ZipArchive(fs, ZipArchiveMode.Create);

        void WriteText(string name, string content)
        {
            using var w = new StreamWriter(archive.CreateEntry(name, CompressionLevel.Optimal).Open(), AtomicJsonStore.Utf8NoBom);
            w.Write(content);
        }

        static bool IsSafeFolder(string? p)
        {
            if (Blank(p) || !Directory.Exists(p)) return false;
            try { RejectLinks(p!); return true; } catch { return false; }
        }

        static bool IsSafeFile(FileInfo f) => (f.Attributes & FileAttributes.ReparsePoint) == 0 || MapArchiveEditor.IsCloudSyncReparsePoint(f.FullName);

        void TryAddFile(FileInfo file, string entryPath)
        {
            try
            {
                long len = file.Length;
                if (len < 0 || len > maxSingle || totalBytes + len > maxTotal) return;
                using var src = new FileStream(file.FullName, FileMode.Open, FileAccess.Read, FileShare.ReadWrite);
                using var dst = archive.CreateEntry(entryPath, CompressionLevel.Optimal).Open();
                byte[] buf = new byte[65536];
                long copied = 0;
                for (int n; copied < maxSingle && (n = src.Read(buf, 0, (int)Math.Min(buf.Length, maxSingle - copied))) > 0; copied += n)
                    dst.Write(buf, 0, n);
                totalBytes += copied;
            }
            catch { }
        }

        void AddRecentLogs(string folderPath, string prefix, bool includeCrashes)
        {
            if (!IsSafeFolder(folderPath)) return;
            var eligible = new DirectoryInfo(folderPath).EnumerateFiles("*", SearchOption.TopDirectoryOnly)
                .Where(f => IsSafeFile(f) && DiagnosticExtensions.Contains(f.Extension))
                .OrderByDescending(f => f.LastWriteTimeUtc).ToList();
            var selected = includeCrashes
                ? eligible.Take(5).Concat(eligible.Where(f => f.Name.StartsWith("Crash-", StringComparison.OrdinalIgnoreCase)).Take(5))
                    .DistinctBy(f => f.FullName, StringComparer.OrdinalIgnoreCase)
                : eligible.Take(5);
            foreach (var file in selected) TryAddFile(file, prefix + "/" + file.Name);
        }

        WriteText("diagnostic-summary.txt", BuildDiagnosticSummary(config));
        WriteText("config.json", configJson);

        string runtimeDir = SodaFatRuntime.GetRuntimeDirectory(_basePath);
        if (IsSafeFolder(runtimeDir))
        {
            foreach (string rel in new[] { Path.Combine("bin", "EverConfig.cfg"), Path.Combine("plugin", "warcraft3", "config.cfg") })
                if (Path.Combine(runtimeDir, rel) is var full && File.Exists(full) && new FileInfo(full) is var fi && IsSafeFile(fi))
                    TryAddFile(fi, "SodaFatRuntime/" + rel.Replace('\\', '/'));
            AddRecentLogs(Path.Combine(runtimeDir, "logs"), "SodaFatRuntime/logs", false);
        }

        string baseLogs = P("Logs"), activeLogDir = FileLogger.ResolveWritableLogDirectory();
        List<(string Dir, string Prefix)> folders = [(baseLogs, "Logs"), (P("war3launch", "logs"), "war3launch/logs"), (P("Errors"), "Errors")];
        if (!Blank(activeLogDir) && !string.Equals(
                Path.GetFullPath(activeLogDir).TrimEnd('\\'), Path.GetFullPath(baseLogs).TrimEnd('\\'), StringComparison.OrdinalIgnoreCase))
            folders.Add((activeLogDir, "FallbackLogs"));
        foreach (var (dir, prefix) in folders) AddRecentLogs(dir, prefix, true);
    }

    private string BuildDiagnosticSummary(AppConfig c)
    {
        string war3Exe = P("War3.exe"), gameDll = P("Game.dll"), gameVer = "未知";
        if (File.Exists(gameDll)) try { gameVer = FileVersionInfo.GetVersionInfo(gameDll).FileVersion ?? "無版本資訊"; } catch { }

        List<string> lines =
        [
            "=== 魔獸啟動器診斷報告 (WC3 Diagnostic Summary) ===",
            $"產生時間: {DateTime.Now:yyyy-MM-dd HH:mm:ss zzz}",
            $"作業系統: {Environment.OSVersion} (64-bit OS: {Environment.Is64BitOperatingSystem})",
            $"遊戲目錄: {_basePath}",
            $"War3.exe: {(File.Exists(war3Exe) ? $"存在 ({new FileInfo(war3Exe).Length} bytes)" : "不存在")}",
            $"Game.dll: {(File.Exists(gameDll) ? $"存在 (版本: {gameVer})" : "不存在")}",
            $"SodaFat.mix: {(File.Exists(P("SodaFat.mix")) ? "已安裝" : "未安裝")}",
            "", "=== 功能啟用狀態 ===",
            $"遊戲輔助: {c.Cheat}", $"物品欄改鍵: {c.Inv}", $"智能施法: {c.Skill}",
            $"開圖功能: {c.MapHack}", $"顯示資源: {c.ShowUnitInfo}", $"全螢幕切換: {c.FullScreenSwitcher}",
            $"交易顯示: {c.ShowTrade}", $"平台模擬: {c.PlatformLocalValues} (平台名稱: {c.PlatformPlayerName})",
            $"記憶體優化: {c.MemoryOptimization}", $"閃退追蹤: {c.CrashTracking}", $"限制權限: {c.LimitAppPermissions}",
            $"局域網廣播強化: {c.LanBroadcastEnhance} (直連 IP 數: {c.LanPeerIps?.Count ?? 0})"
        ];

        string logsDir = P("Logs");
        if (Directory.Exists(logsDir))
            try
            {
                var crashes = Directory.EnumerateFiles(logsDir, "Crash-*.log", SearchOption.TopDirectoryOnly)
                    .Select(Path.GetFileName).OrderByDescending(x => x, StringComparer.OrdinalIgnoreCase).Take(5).ToArray();
                if (crashes.Length > 0) lines.Add($"最近崩潰紀錄: {string.Join(", ", crashes)}");
            }
            catch { }

        lines.AddRange(["", "=== 已安裝模組清單 (Extensions / Mods) ==="]);
        var opts = new EnumerationOptions { RecurseSubdirectories = false, AttributesToSkip = FileAttributes.ReparsePoint, IgnoreInaccessible = true };
        foreach (string sub in new[] { "Extensions", "Mods" })
            if (P(sub) is var dir && Directory.Exists(dir))
                try { RejectLinks(dir); lines.AddRange(Directory.EnumerateFiles(dir, "*", opts).Select(f => $"[{sub}] {Path.GetFileName(f)}")); }
                catch { }
        return string.Join(Environment.NewLine, lines) + Environment.NewLine;
    }

    public async Task ToggleRadminAsync()
    {
        try
        {
            bool running = (await _radminService.GetStatusAsync()).IsRunning;
            if (ErrorHandler.ShowConfirmation(
                    running ? AppConstants.StopVpnConfirmationMessage : AppConstants.StartVpnConfirmationMessage,
                    running ? AppConstants.StopVpnConfirmationTitle : AppConstants.StartVpnConfirmationTitle))
                await (running ? _radminService.StopAsync() : _radminService.StartAsync());
        }
        catch (Exception ex) { ErrorHandler.HandleException(ex, "切換 Radmin 狀態"); }
        await UpdateRadminStatusAsync();
    }

    public async Task UpdateRadminStatusAsync()
    {
        try
        {
            var status = await _radminService.GetStatusAsync();
            RadminStatusText = status.StatusText;
            RadminStatusColor = status.ColorResource switch
            {
                AppConstants.RunningColorResource => Brushes.Green,
                AppConstants.StoppedColorResource => Brushes.Red,
                _ => Brushes.Gray
            };
            RadminIsRunning = status.IsRunning;
            RadminButtonText = status.ButtonText;
            var vpn = await Task.Run(() => RadminService.GetPreferredVirtualAdapter());
            VirtualIpAddress = vpn?.Ipv4Address ?? string.Empty;
            VirtualIpText = vpn != null ? $"{vpn.Kind}：{vpn.Ipv4Address}" : "未偵測到虛擬 IP";
            HasVirtualIp = vpn != null;
        }
        catch (Exception ex)
        {
            _logger.LogError("更新 Radmin 狀態時發生錯誤", ex);
            RadminStatusText = "讀取失敗";
            RadminStatusColor = Brushes.Gray;
            RadminIsRunning = false;
            RadminButtonText = AppConstants.RadminStartButtonText;
        }
    }

    private async Task InitializeAsync()
    {
        try { IsLoading = true; await LoadConfigAsync(); await UpdateRadminStatusAsync(); }
        catch (Exception ex) { try { _logger?.LogError("初始化應用程式時發生錯誤", ex); ErrorHandler.HandleException(ex, "初始化應用程式"); } catch { } }
        finally { try { IsLoading = false; } catch { } }
    }

    public Task ReloadConfigFromDiskAsync() => WithLoadingStateAsync(async () =>
    {
        if (_configService is ConfigService cs) cs.ClearCache();
        await LoadConfigAsync();
    });

    public Task ReloadAndSyncImportedConfigAsync() => ReloadAndSyncImportedConfigAsync(null, null, null, null);

    internal Task ReloadAndSyncImportedConfigAsync(
        Func<IEnumerable<WfeGraphicsRefresh.Target>>? enumerate = null, Func<nint, int, uint>? send = null,
        Func<WfeGraphicsRefresh.Target, bool>? current = null, Func<int, Task>? delay = null) =>
        WithLoadingStateAsync(() => RunUnderSaveGateAsync(async () =>
        {
            if (_configService is ConfigService cs) cs.ClearCache();
            var config = await _configService.LoadConfigAsync();
            string importedMode = !Blank(config.Mode) ? config.Mode! : RendererModes.Mode(0);
            string importedName = !Blank(config.Name) ? config.Name! : "玩家";

            try
            {
                await SharedLaunchFlags.WithExplicitConfiguration(() => _warcraftService.UpdateEverConfigAsync(_basePath, importedMode, importedName));
                if (SodaFatRuntime.ResolveEverConfigPath(_basePath) is var everPath && File.Exists(everPath))
                    lock (IniSettingsFile.Gate)
                    {
                        byte[] raw = File.ReadAllBytes(everPath);
                        var ini = IniSettingsFile.FromBytes(raw);
                        SharedLaunchFlags.Apply(ini, config.SharedFeatures);
                        if (ini.ToBytes() is var updated && !updated.SequenceEqual(raw)) IniSettingsFile.Replace(everPath, updated);
                    }
            }
            catch (Exception ex) { _logger.LogWarning($"匯入遷移包後同步啟動設定 (EverConfig.cfg) 失敗：{ex.Message}"); }

            try { await _warcraftService.UpdateRegistryAsync(_basePath, importedName); }
            catch (Exception ex) { _logger.LogWarning($"匯入遷移包後更新登錄檔玩家名稱失敗：{ex.Message}"); }

            ApplyConfig(config, true);
            SyncPendingLaunchSessionAfterUserSave(_basePath, importedMode, importedName, true);
            _lastSavedUserName = importedName;
            await UpdateRunningSettingsAsync(enumerate, send, current, delay);
            SharedSettingsSaved?.Invoke();
        }));

    private async Task LoadConfigAsync()
    {
        try
        {
            var config = await _configService.LoadConfigAsync();
            if (_configService is ConfigService { LastCorruptConfigCopy: string corruptCopy })
                ErrorHandler.HandleWarning($"設定檔無法讀取，已暫時使用預設值。\n原始檔已另存於：\n{corruptCopy}\n\n按「保存設定」或「啟動魔獸」會以目前畫面上的設定覆蓋 config.json。");
            else if (_configService is ConfigService { LastMigrationSaveWarning: string warn })
                ErrorHandler.HandleWarning(warn);

            ApplyConfig(config);
            _lastSavedUserName = config.Name ?? "玩家";
        }
        catch (Exception ex) { _logger.LogError("載入配置時發生錯誤", ex); }
    }

    private int ResolveAppliedModeIndex(string? configMode, bool preferConfigMode)
    {
        int modeIndex = RendererModes.FromMode(configMode);
        string everConfig = preferConfigMode ? string.Empty : SodaFatRuntime.ResolveEverConfigPath(_basePath);
        if (string.IsNullOrEmpty(everConfig) || !File.Exists(everConfig)) return modeIndex;
        try { lock (IniSettingsFile.Gate) return RendererModes.FromEngine(IniSettingsFile.Read(everConfig).Get("MapTest", "LaunchRenderingEngine")); }
        catch (Exception ex) { _logger.LogWarning($"無法讀取進階渲染設定，沿用啟動模式：{ex.Message}"); return modeIndex; }
    }

    private void ApplyConfig(AppConfig config, bool preferConfigMode = false)
    {
        if (_savedInputConfiguration == null) _knownInputMasters = InputMasters(config);
        _savedInputConfiguration = config.Copy();
        Interlocked.Increment(ref _configCommitGeneration);

        SetProperties(() =>
        {
            var next = config.Copy();
            next.UnitInfo ??= new UnitInfoSettings();
            next.Hotkeys ??= new HotkeySettings();
            next.FontOption ??= AppConstants.UnicodeFont;

            bool prevInv = _cfg.Inv, prevSkill = _cfg.Skill;
            var prevHotkeys = _cfg.Hotkeys;
            _cfg = next;

            UserName = config.Name ?? AppConstants.DefaultPlaceholderText;
            if (prevInv != _cfg.Inv) KeyboardHookManager.IsInventoryRemappingEnabled = _cfg.Inv;
            if (prevSkill != _cfg.Skill) KeyboardHookManager.IsSmartCastEnabled = _cfg.Skill;
            if (!ReferenceEquals(prevHotkeys, _cfg.Hotkeys)) KeyboardHookManager.Settings = _cfg.Hotkeys;

            Common.Load(config.SharedFeatures);
            ModeIndex = ResolveAppliedModeIndex(config.Mode, preferConfigMode);
            ReloadSettingsKey = config.ReloadSettingsKey ?? string.Empty;
            LanPeerIpsText = config.LanPeerIps is { Count: > 0 } ? string.Join(Environment.NewLine, config.LanPeerIps) : string.Empty;
        });
    }
}
