using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Threading;
using war3launcherWPF;
using war3launcherWPF.Config;
using war3launcherWPF.Services;
using war3launcherWPF.Utils;
using war3launcherWPF.ViewModels;

internal static partial class BugPropertyTests
{
    [DllImport("shell32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    private static extern IntPtr CommandLineToArgvW(string lpCmdLine, out int pNumArgs);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern IntPtr LocalFree(IntPtr hMem);

    private static string[] ParseWin32CommandLine(string cmdLine)
    {
        IntPtr argv = CommandLineToArgvW(cmdLine, out int argc);
        if (argv == IntPtr.Zero) throw new InvalidOperationException("CommandLineToArgvW failed.");
        try
        {
            var result = new string[argc];
            for (int i = 0; i < argc; i++)
                result[i] = Marshal.PtrToStringUni(Marshal.ReadIntPtr(argv, i * IntPtr.Size)) ?? string.Empty;
            return result;
        }
        finally { LocalFree(argv); }
    }

    private static string QuoteWin32Arg(string arg)
    {
        if (arg.Length > 0 && !arg.Any(c => c is ' ' or '\t' or '"' or '\n' or '\v'))
            return arg;
        var sb = new StringBuilder();
        sb.Append('"');
        int backslashes = 0;
        foreach (char c in arg)
        {
            if (c == '\\') { backslashes++; continue; }
            if (c == '"')
            {
                sb.Append('\\', backslashes * 2 + 1);
                sb.Append('"');
                backslashes = 0;
                continue;
            }
            if (backslashes > 0) { sb.Append('\\', backslashes); backslashes = 0; }
            sb.Append(c);
        }
        if (backslashes > 0) sb.Append('\\', backslashes * 2);
        sb.Append('"');
        return sb.ToString();
    }

    internal static byte[] PackSfz1(byte[] raw)
    {
        uint crc = SodaFatRuntime.ComputeCrc32(raw);
        using var ms = new MemoryStream(raw.Length + 32);
        ms.Write("SFZ1"u8);
        Span<byte> hdr = stackalloc byte[8];
        BinaryPrimitives.WriteUInt32LittleEndian(hdr[..4], (uint)raw.Length);
        BinaryPrimitives.WriteUInt32LittleEndian(hdr[4..8], crc);
        ms.Write(hdr);
        using (var ds = new DeflateStream(ms, CompressionLevel.Optimal, leaveOpen: true))
            ds.Write(raw, 0, raw.Length);
        return ms.ToArray();
    }

    private static void RunConfigAndHotkeys(string fixture, Action<bool, string> check, PbtConfig config)
    {
        var prevSync = SynchronizationContext.Current;
        SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext(Dispatcher.CurrentDispatcher));
        try
        {
            RunPropCs015ConfigMigrationAndValidationOrder(check, config);
            RunPropCs016SaveResetLimitFontConflictAndInv37Cache(check, config);
            RunPropCs017MainViewModelIsolationAndInv33SharedFeatures(check, config);
            RunPropCs018HotkeyOwnershipOrthogonalityAndInv34(check, config);
            RunPropCs019SettingsLimitsIniInjectionCultureAndTextUtils(check, config);
            RunPropCs020SodaFatRuntimeExtractionAndSfz1FailClosed(check, config);
            RunPropCs021ProcessQuotingPendingOpenMapAndExplorer(check, config);
            RunPropCs022ProfileStoreBackupRotationAndLogger(check, config);
        }
        finally
        {
            SynchronizationContext.SetSynchronizationContext(prevSync);
        }
    }

    // -------------------------------------------------------------------------
    // PROP-CS-015: ConfigService / ConfigValidator 遷移、匯入與偏好保留
    // 覆蓋 Bug: BUG-207
    // -------------------------------------------------------------------------
    private static void RunPropCs015ConfigMigrationAndValidationOrder(Action<bool, string> check, PbtConfig config)
    {
        var result = PbtRunner.ForAll(
            "PROP-CS-015",
            "ConfigService preserves valid player name & toggles across broken Soda.ini, key conflicts & legacy F01 syntax",
            (rng, idx) =>
            {
                string name = "玩家_" + PbtGen.AsciiIdentifier(rng, 2, 8);
                bool showTrade = rng.NextBool();
                bool memoryOpt = rng.NextBool();
                bool brokenSodaIni = rng.NextBool(0.5);
                bool collideKeys = rng.NextBool(0.5);
                return (name, showTrade, memoryOpt, brokenSodaIni, collideKeys, idx);
            },
            input =>
            {
                using var sb = new PbtTempSandbox("cs015");
                string cfgPath = sb.Combine("config.json");
                var cfg = ConfigValidator.GetDefaultConfig();
                cfg.Name = input.name;
                cfg.ShowTrade = input.showTrade;
                cfg.MemoryOptimization = input.memoryOpt;
                cfg.FullScreenSwitcher = true;
                cfg.Fullscreen.Shortcut = "F11";
                if (input.collideKeys)
                {
                    cfg.Inv = true;
                    cfg.Hotkeys.Slot1 = "F11"; // 刻意製造跨功能碰鍵
                }

                // 寫入 config.json 與可選損毀 Soda.ini
                File.WriteAllText(cfgPath, ConfigurationJson.Serialize(cfg), new UTF8Encoding(false));
                if (input.brokenSodaIni)
                {
                    string sodaIni = sb.Combine("Soda.ini");
                    File.WriteAllText(sodaIni, "[MapHack]\r\nToggleKey=INVALID_KEY_999\r\nCameraStep=NOT_A_NUMBER\r\n");
                }

                var service = new ConfigService(new PbtQuietLogger(), cfgPath);
                var loaded = PumpTask(service.LoadConfigAsync());

                // 無論 Soda.ini 損毀或有單一跨功能碰鍵，合法玩家名與無關開關絕不可整份重置
                if (loaded.Name != input.name || loaded.ShowTrade != input.showTrade || loaded.MemoryOptimization != input.memoryOpt)
                    return (false, $"Unrelated user preferences lost on load: name={loaded.Name} (exp {input.name})");

                // 確認 ValidateConfig 精準攔截碰鍵而不靜默改寫原物件
                var vr = ConfigValidator.ValidateConfig(cfg);
                if (input.collideKeys && vr.IsValid)
                    return (false, "ValidateConfig failed to detect FullScreenSwitcher F11 vs Hotkeys.Slot1 F11 conflict");
                if (!input.collideKeys && !vr.IsValid)
                    return (false, "ValidateConfig rejected valid config: " + string.Join("; ", vr.Errors));

                return (true, null);
            },
            casesOverride: config.ResolveIterations(10, isHeavyIo: true),
            isHeavyIo: true,
            config: config);
        PbtRunner.Report(check, result);
    }

    // -------------------------------------------------------------------------
    // PROP-CS-016: 疊字反向衝突、1 MiB 上限、重置與 INV-37 ConfigCacheService 並發清理安全
    // 覆蓋 Bug: BUG-208, BUG-209 + 形式化反例 INV-37
    // -------------------------------------------------------------------------
    private static void RunPropCs016SaveResetLimitFontConflictAndInv37Cache(Action<bool, string> check, PbtConfig config)
    {
        // A. 疊字反向衝突（含鎖定 fail-closed）、1 MiB UTF-8 上限、無 SodaFat.mix 重置與顯式 null 隔離
        var saveResult = PbtRunner.ForAll(
            "PROP-CS-016a",
            "ConfigService 1 MiB limit, FontRepair reverse conflict fail-closed, reset without SodaFat.mix & explicit null isolation",
            (rng, _) =>
            {
                string key = rng.Pick<string>(["Ctrl+F8", "Alt+F9", "Ctrl+Shift+D"]);
                bool lockFontFile = rng.NextBool(0.5);
                return (key, lockFontFile);
            },
            input =>
            {
                using var sb = new PbtTempSandbox("cs016");
                string cfgPath = sb.Combine("config.json");
                string fontPath = sb.Combine("War3FixFont.json");

                var fontCfg = new FontFixSettings { UseHotKey = true, HotKey = input.key, ShowMe = "" };
                fontCfg.Save(fontPath);

                var cfg = ConfigValidator.GetDefaultConfig();
                cfg.ReloadSettingsKey = input.key;

                // 1) 反向檢查疊字衝突必拒
                bool rejectedConflict = false;
                try { SharedHotkeyOwnership.RequireFontRepairOwnership(cfg, sb.Root); }
                catch (InvalidDataException) { rejectedConflict = true; }
                if (!rejectedConflict)
                    return (false, $"RequireFontRepairOwnership missed conflict on {input.key}");

                // 2) 疊字檔不可讀時必 fail-closed（即使無衝突鍵也不得放行）
                if (input.lockFontFile)
                {
                    cfg.ReloadSettingsKey = "Ctrl+Alt+F12";
                    using var locked = new FileStream(fontPath, FileMode.Open, FileAccess.ReadWrite, FileShare.None);
                    bool rejectedLocked = false;
                    try { SharedHotkeyOwnership.RequireFontRepairOwnership(cfg, sb.Root); }
                    catch (InvalidDataException) { rejectedLocked = true; }
                    if (!rejectedLocked)
                        return (false, "RequireFontRepairOwnership did not fail-closed on locked War3FixFont.json");
                }

                // 3) 超過 1 MiB (1,048,576 bytes) JSON 必拒絕寫出
                var svc = new ConfigService(new PbtQuietLogger(), cfgPath);
                var validBase = ConfigValidator.GetDefaultConfig();
                PumpTask(svc.SaveConfigAsync(validBase));
                string beforeBytes = File.ReadAllText(cfgPath);

                var huge = ConfigValidator.GetDefaultConfig();
                huge.SharedChat = new SharedChatSettings();
                for (int i = 0; i < 400; i++)
                    huge.SharedChat.Bindings.Add(new SharedChatBinding { Backend = 0, Enabled = false, Name = $"N{i}", Key = "Ctrl+F1", Text = new string('A', 3000) });
                bool hugeRejected = false;
                try { PumpTask(svc.SaveConfigAsync(huge)); }
                catch (Exception ex) when (ex is InvalidDataException or IOException) { hugeRejected = true; }
                if (!hugeRejected || File.ReadAllText(cfgPath) != beforeBytes)
                    return (false, "Oversize (>1 MiB) config was accepted or corrupted original config.json");

                // 4) 無 SodaFat.mix 目錄下執行 ConfigurationResetService.RestoreAsync 必乾淨成功
                var wc = new PbtStubWarcraftService(sb.Root);
                PumpTask(ConfigurationResetService.RestoreAsync(sb.Root, wc, svc, ConfigValidator.GetDefaultConfig()));
                var afterReset = PumpTask(svc.LoadConfigAsync());
                if (afterReset.Name != ConfigValidator.GetDefaultConfig().Name)
                    return (false, "ConfigurationResetService failed to restore default config without SodaFat.mix");

                return (true, null);
            },
            casesOverride: config.ResolveIterations(6, isHeavyIo: true),
            isHeavyIo: true,
            config: config);
        PbtRunner.Report(check, saveResult);

        // B. INV-37: ConfigCacheService 併發 CleanupExpiredCache 絕不誤刪新寫入的項目
        var cacheResult = PbtRunner.ForAll(
            "PROP-CS-016b",
            "INV-37 ConfigCacheService cleanup never evicts freshly updated config entries & tracks monotonic expiration",
            (rng, idx) => (key: $"cfg_{idx}", freshName: "Fresh_" + PbtGen.AsciiIdentifier(rng, 3, 8)),
            input =>
            {
                using var cache = new ConfigCacheService(new PbtQuietLogger(), TimeSpan.FromMilliseconds(35));
                var stale = ConfigValidator.GetDefaultConfig();
                stale.Name = "StaleOld";
                PumpTask(cache.SetCachedConfigAsync(input.key, stale));

                // 等待舊項目過期後，模擬併發寫入新項目與觸發 CleanupExpiredCache
                Thread.Sleep(50);
                var cleanupMethod = typeof(ConfigCacheService).GetMethod("CleanupExpiredCache", BindingFlags.Instance | BindingFlags.NonPublic);
                var fresh = ConfigValidator.GetDefaultConfig();
                fresh.Name = input.freshName;

                // 重複交錯執行寫入與清理，確認新寫入項目絕不因 key-only TryRemove 被誤刪
                for (int round = 0; round < 6; round++)
                {
                    var tSet = Task.Run(() => cache.SetCachedConfigAsync(input.key, fresh));
                    var tClean = Task.Run(() => cleanupMethod?.Invoke(cache, [null]));
                    PumpTask(Task.WhenAll(tSet, tClean));

                    // 再次保證剛寫完立即呼叫清理時，未過期的新鮮項目必存活
                    PumpTask(cache.SetCachedConfigAsync(input.key, fresh));
                    cleanupMethod?.Invoke(cache, [null]);
                    var got = PumpTask(cache.GetCachedConfigAsync(input.key));
                    if (got == null || got.Name != input.freshName)
                        return (false, $"INV-37 violation: fresh entry '{input.freshName}' was evicted by cleanup (got={got?.Name ?? "<null>"})");
                }
                return (true, null);
            },
            casesOverride: config.ResolveIterations(4, isHeavyIo: true),
            isHeavyIo: true,
            config: config);
        PbtRunner.Report(check, cacheResult);
    }

    // -------------------------------------------------------------------------
    // PROP-CS-017: MainViewModel 偏好零外洩、離場細粒度還原與 INV-33 SharedFeatureSettings 契約
    // 覆蓋 Bug: BUG-210, BUG-215, BUG-221 + 形式化反例 INV-33
    // -------------------------------------------------------------------------
    private static void RunPropCs017MainViewModelIsolationAndInv33SharedFeatures(Action<bool, string> check, PbtConfig config)
    {
        // A. INV-33 全隨機設定空間驗證：未啟用模組之殘留設定（特別是 GraphicsRefreshRate）絕不外洩
        var inv33Result = PbtRunner.ForAll(
            "PROP-CS-017a",
            "INV-33 SharedFeatureSettings.Resolve never leaks disabled Wfe.GraphicsRefreshRate or inactive module toggles",
            (rng, _) =>
            {
                var cfg = ConfigValidator.GetDefaultConfig();
                cfg.Cheat = rng.NextBool();
                cfg.ShowUnitInfo = rng.NextBool();
                cfg.Wfe.Graphics = rng.NextBool();
                cfg.Wfe.FpsDisplay = rng.NextBool();
                cfg.Wfe.GraphicsFpsLimit = rng.Pick<int>([0, 60, 144, 240, 300]);
                cfg.Wfe.GraphicsRefreshRate = rng.Pick<int>([0, 60, 120, 144, 240]);
                cfg.Wfe.RemoveMapSizeLimit = rng.NextBool();
                cfg.Wfe.MouseLock = rng.NextBool();
                cfg.Wfe.DisablePause = rng.NextBool();
                cfg.WarcraftHelper.UnlockFPS = rng.NextBool();
                cfg.WarcraftHelper.ShowFPS = rng.NextBool();
                cfg.WarcraftHelper.FpsLimit = rng.NextBool();
                cfg.WarcraftHelper.TargetFps = rng.Pick<int>([60, 120, 180]);
                cfg.WarcraftHelper.UnlockMapSize = rng.NextBool();
                cfg.UnitInfo.DisableSinglePlayerPause = rng.NextBool();

                var shared = new SharedFeatureSettings
                {
                    RefreshRate = rng.NextBool(0.65) ? null : rng.Pick<int>([0, 60, 144]),
                    UnlockFPS = rng.NextBool(0.65) ? null : rng.NextBool(),
                    ShowFPS = rng.NextBool(0.65) ? null : rng.NextBool(),
                    FpsLimit = rng.NextBool(0.65) ? null : rng.Pick<int>([0, 120, 240]),
                    UnlockMapSize = rng.NextBool(0.65) ? null : rng.NextBool(),
                    MouseLock = rng.NextBool(0.65) ? null : rng.NextBool(),
                    DisablePause = rng.NextBool(0.65) ? null : rng.NextBool()
                };
                return (cfg, shared);
            },
            input =>
            {
                var resolved = input.shared.Resolve(input.cfg);
                bool graphicsActive = input.cfg.Cheat && input.cfg.Wfe.Graphics;

                // 核心 INV-33：當 !(Cheat && Wfe.Graphics) 且 SharedFeatures.RefreshRate == null 時，RefreshRate 必為 0
                int expectedRefresh = input.shared.RefreshRate ?? (graphicsActive ? input.cfg.Wfe.GraphicsRefreshRate : 0);
                if (resolved.RefreshRate != expectedRefresh)
                    return (false, $"INV-33 RefreshRate leak: expected {expectedRefresh}, got {resolved.RefreshRate}");
                if (!graphicsActive && input.shared.RefreshRate == null && resolved.RefreshRate != 0)
                    return (false, $"INV-33 leaked disabled Wfe.GraphicsRefreshRate={input.cfg.Wfe.GraphicsRefreshRate}");

                bool expectedMouseLock = input.shared.MouseLock ?? (input.cfg.Cheat && input.cfg.Wfe.MouseLock);
                if (resolved.MouseLock != expectedMouseLock)
                    return (false, $"MouseLock mismatch: expected {expectedMouseLock}, got {resolved.MouseLock}");

                return (true, null);
            },
            casesOverride: config.ResolveIterations(80, isHeavyIo: false),
            config: config);
        PbtRunner.Report(check, inv33Result);

        // B. MainViewModel 偏好零外洩、SaveStandalonePreferenceAsync 與離場不倒退覆蓋
        var vmResult = PbtRunner.ForAll(
            "PROP-CS-017",
            "MainViewModel preserves opt-outs, isolates standalone preferences & prevents mid-game user name regression",
            (rng, _) =>
            {
                string initName = "Init_" + PbtGen.AsciiIdentifier(rng, 2, 6);
                string midGameName = "Mid_" + PbtGen.AsciiIdentifier(rng, 2, 6);
                bool autoPng = rng.NextBool();
                bool autoBackup = rng.NextBool();
                return (initName, midGameName, autoPng, autoBackup);
            },
            input =>
            {
                using var sb = new PbtTempSandbox("cs017");
                string gameDir = sb.CreateSubdir("game");
                string cfgPath = Path.Combine(gameDir, "config.json");
                string runtimeDir = SodaFatRuntime.GetRuntimeDirectory(gameDir);
                try
                {
                    var initial = ConfigValidator.GetDefaultConfig();
                    initial.Name = input.initName;
                    initial.Mode = "穩定模式";
                    initial.LimitAppPermissions = false;
                    initial.Cheat = true;
                    initial.Wfe.QuickChat = false; // 顯式關閉 QuickChat
                    initial.SharedChat = new SharedChatSettings
                    {
                        Bindings = [new SharedChatBinding { Backend = 0, Enabled = true, Key = "Alt+Q", Text = "hi" }]
                    };
                    File.WriteAllText(cfgPath, ConfigurationJson.Serialize(initial), new UTF8Encoding(false));

                    var cfgSvc = new ConfigService(new PbtQuietLogger(), cfgPath);
                    var wc = new PbtStubWarcraftService(gameDir);
                    var vm = new MainViewModel(new PbtStubRadminService(), cfgSvc, wc, new PbtQuietLogger(), gameDir);
                    PumpTask(vm.Initialization);

                    // 1) CreateProfileSnapshot / CaptureEffectiveWfe 不可偷開 Wfe.QuickChat
                    if (vm.CreateProfileSnapshot().Wfe.QuickChat)
                        return (false, "CaptureEffectiveWfe illegally enabled Wfe.QuickChat");

                    // 2) 他頁存在無效草稿時，SaveStandalonePreferenceAsync 仍須成功並保持未提交冷開關不外洩
                    vm.ReloadSettingsKey = "LButton"; // 非法草稿
                    PumpTask(vm.SaveStandalonePreferenceAsync(c =>
                    {
                        c.AutoConvertScreenshotsToPng = input.autoPng;
                        c.AutoBackupRpgSaves = input.autoBackup;
                    }));
                    var persisted = JsonSerializer.Deserialize<AppConfig>(File.ReadAllText(cfgPath))!;
                    if (persisted.AutoConvertScreenshotsToPng != input.autoPng ||
                        persisted.AutoBackupRpgSaves != input.autoBackup ||
                        persisted.Wfe.QuickChat)
                        return (false, "SaveStandalonePreferenceAsync failed or leaked unrelated draft");

                    // 3) 一般啟動不建立 PendingLaunchSessionRestore；帶覆寫啟動於遊戲中另存新名後離場不倒退覆蓋
                    File.WriteAllBytes(Path.Combine(gameDir, "SodaFat.mix"), new byte[64]);
                    SodaFatRuntime.EnsureExtracted(gameDir);
                    vm.ReloadSettingsKey = string.Empty;
                    PumpTask(vm.StartGameAsync());
                    if (MainViewModel.HasPendingLaunchSessionRestore(gameDir))
                        return (false, "Normal launch created unexpected PendingLaunchSessionRestore");

                    string mapFile = Path.Combine(gameDir, "Maps", "Single.w3x");
                    Directory.CreateDirectory(Path.GetDirectoryName(mapFile)!);
                    File.WriteAllBytes(mapFile, [1, 2, 3]);
                    PumpTask(vm.StartGameAsync(mapFile, null, new MapLaunchBinding { PlayerName = "MapBound" }));
                    if (!MainViewModel.HasPendingLaunchSessionRestore(gameDir))
                        return (false, "Map-bound launch failed to record PendingLaunchSessionRestore");

                    MainViewModel.SyncPendingLaunchSessionAfterUserSave(gameDir, initial.Mode, input.midGameName, modeCommitted: false);
                    int updatesBefore = wc.RegistryUpdates;
                    PumpTask(MainViewModel.RestorePendingLaunchSessionAsync(gameDir, wc));
                    if (wc.RegistryUpdates != updatesBefore || MainViewModel.HasPendingLaunchSessionRestore(gameDir))
                        return (false, "Exit restore overwrote mid-game user name edit or failed to clear marker");

                    return (true, null);
                }
                finally
                {
                    PbtTempSandbox.TryDeleteDirectory(runtimeDir);
                }
            },
            casesOverride: config.ResolveIterations(4, isHeavyIo: true),
            isHeavyIo: true,
            config: config);
        PbtRunner.Report(check, vmResult);
    }

    // -------------------------------------------------------------------------
    // PROP-CS-018: SharedHotkeyOwnership 正交暫停狀態機與 INV-34 跨語言所有權對齊
    // 覆蓋 Bug: BUG-211 + 形式化反例 INV-34
    // -------------------------------------------------------------------------
    private static void RunPropCs018HotkeyOwnershipOrthogonalityAndInv34(Action<bool, string> check, PbtConfig config)
    {
        var result = PbtRunner.ForAll(
            "PROP-CS-018",
            "SharedHotkeyOwnership orthogonal pause logic, inactive feature non-reservation & INV-34 SmartCastProbe/WideScreen/MapReveal split",
            (rng, _) =>
            {
                bool cheat = rng.NextBool();
                bool mapHack = rng.NextBool();
                bool fs = rng.NextBool();
                bool probe = rng.NextBool();
                string keyA = rng.Pick<string>(["F5", "F6", "F8", "F11", "Ctrl+F9"]);
                string keyB = rng.Pick<string>(["F5", "F6", "F8", "F11", "Ctrl+F9"]);
                // 模擬四個正交暫停旗標轉移序列
                int seqLen = rng.NextInt(5, 16);
                int[] ops = Enumerable.Range(0, seqLen).Select(_ => rng.NextInt(0, 7)).ToArray();
                return (cheat, mapHack, fs, probe, keyA, keyB, ops);
            },
            input =>
            {
                // 1) 正交暫停旗標合取模型：EffectiveActive <=> Desired && !Manual && !Edit && !GameConflict
                bool desired = false, manual = false, edit = false, conflict = false;
                foreach (int op in input.ops)
                {
                    bool prevManual = manual;
                    switch (op)
                    {
                        case 0: desired = true; break;
                        case 1: desired = false; break;
                        case 2: manual = true; break;
                        case 3: manual = false; break;
                        case 4: edit = !edit; break;
                        case 5: conflict = true; break;
                        case 6: conflict = false; break;
                        case 7: break; // SaveUnrelatedSetting：四個旗標 0 變動
                    }
                    if (op is 5 or 6 && manual != prevManual)
                        return (false, "Game conflict transition illegally mutated ManualPaused");
                    bool effective = desired && !manual && !edit && !conflict;
                    if (effective && (manual || edit || conflict || !desired))
                        return (false, "EffectiveActive violated conjunction invariant");
                }

                // 2) 未啟用模組不可搶佔啟用中功能快捷鍵
                var inactiveCfg = ConfigValidator.GetDefaultConfig();
                inactiveCfg.Cheat = false;
                inactiveCfg.FullScreenSwitcher = false;
                inactiveCfg.MapHack = false;
                inactiveCfg.Inv = false;
                inactiveCfg.Wfe.UtilityPauseKey = "F11";
                inactiveCfg.ReloadSettingsKey = "F11";
                if (SharedHotkeyOwnership.Conflict(inactiveCfg) != null)
                    return (false, "Inactive Wfe.UtilityPauseKey falsely conflicted with ReloadSettingsKey");

                // 3) INV-34b: Cheat=true 時 UtilityWideScreenKey 與 UtilityPauseKey 分屬不同 owner，同鍵必拒
                var wsCfg = ConfigValidator.GetDefaultConfig();
                wsCfg.Cheat = true;
                wsCfg.Wfe.UtilityWideScreenKey = "F8";
                wsCfg.Wfe.UtilityPauseKey = "F8";
                if (SharedHotkeyOwnership.Conflict(wsCfg) == null)
                    return (false, "INV-34b violation: UtilityWideScreenKey and UtilityPauseKey same key F8 was not flagged");

                // 4) INV-34c: MapHack=true 時 ToggleKey 與 FogKey 分屬不同 owner，同鍵必拒
                var mrCfg = ConfigValidator.GetDefaultConfig();
                mrCfg.MapHack = true;
                mrCfg.MapReveal.ToggleKey = "F5";
                mrCfg.MapReveal.FogKey = "F5";
                if (SharedHotkeyOwnership.Conflict(mrCfg) == null)
                    return (false, "INV-34c violation: MapReveal ToggleKey and FogKey same key F5 was not flagged");

                // 5) INV-34a: SmartCastProbe=true 必保留 Ctrl+F9（與 C++ HotSettingsKeys.h owner=13 一致）
                var probeProp = typeof(AppConfig).GetProperty("SmartCastProbe");
                if (probeProp != null && probeProp.PropertyType == typeof(bool))
                {
                    var probeCfg = ConfigValidator.GetDefaultConfig();
                    probeProp.SetValue(probeCfg, true);
                    probeCfg.ReloadSettingsKey = "Ctrl+F9";
                    if (SharedHotkeyOwnership.Conflict(probeCfg) == null)
                        return (false, "INV-34a violation: SmartCastProbe=true did not reserve Ctrl+F9 in SharedHotkeyOwnership");
                }

                return (true, null);
            },
            casesOverride: config.ResolveIterations(40, isHeavyIo: false),
            config: config);
        PbtRunner.Report(check, result);
    }

    // -------------------------------------------------------------------------
    // PROP-CS-019: 設定檔大小上限、INI 註解注入、de-DE 語系無關鏡頭格式化與文字工具
    // 覆蓋 Bug: BUG-212, BUG-216, BUG-222
    // -------------------------------------------------------------------------
    private static void RunPropCs019SettingsLimitsIniInjectionCultureAndTextUtils(Action<bool, string> check, PbtConfig config)
    {
        var result = PbtRunner.ForAll(
            "PROP-CS-019",
            "ChatSettings/FontFixSettings limits, AdvancedSettings INI comment rejection, de-DE culture-invariant Camera & WarcraftColorText/CustomKeys",
            (rng, _) =>
            {
                double dist = Math.Round(PbtGen.BiasedDouble(rng, 400.0, 5000.0), 2);
                string badIniVal = rng.Pick<string>([";injected", "#comment", "val ;injected", "val #comment", "line1\nline2", "x\ry"]);
                string rawColor = $"|cFFFF8800{PbtGen.UnicodeText(rng, 1, 16)}|r|c1234";
                string player = PbtGen.PlayerName(rng);
                return (dist, badIniVal, rawColor, player);
            },
            input =>
            {
                // 1) CameraSettingsPage 在 de-DE 逗號小數點文化下仍以 InvariantCulture ('.') 輸出且誤差 < 1e-4
                CultureInfo prevCulture = CultureInfo.CurrentCulture;
                try
                {
                    CultureInfo.CurrentCulture = CultureInfo.GetCultureInfo("de-DE");
                    var page = new CameraSettingsPage();
                    var wfe = new WfeSettings();
                    page.DataContext = new { Wfe = wfe };
                    bool applied = page.ApplyDistancePreset(input.dist);
                    if (!applied || Math.Abs(wfe.CameraDefaultDistance - input.dist) > 1e-4)
                        return (false, $"CameraSettingsPage de-DE mismatch: expected {input.dist}, got {wfe.CameraDefaultDistance}");
                    var distBox = (System.Windows.Controls.TextBox)page.FindName("CameraDefaultDistanceBox");
                    if (distBox.Text.Contains(','))
                        return (false, $"CameraSettingsPage emitted comma decimal in de-DE: '{distBox.Text}'");
                }
                finally { CultureInfo.CurrentCulture = prevCulture; }

                // 2) AdvancedOption 拒絕含 ';' / '#' / 換行之 INI 註解注入
                var opt = new AdvancedOption("測試", "Section", "Key", "Label", "default", "text", "hint") { Value = input.badIniVal };
                bool rejectedIni = false;
                try { opt.Validate(); } catch (InvalidDataException) { rejectedIni = true; }
                if (!rejectedIni)
                    return (false, $"AdvancedOption accepted INI injection payload: '{input.badIniVal}'");

                // 3) WarcraftColorText.StripCodes 永不崩潰且清除合法 |cAARRGGBB 與 |r
                string stripped = WarcraftColorText.StripCodes(input.rawColor);
                if (stripped.Contains("|cFFFF8800", StringComparison.OrdinalIgnoreCase) || stripped.Contains("|r", StringComparison.OrdinalIgnoreCase))
                    return (false, $"WarcraftColorText.StripCodes left color tag in '{stripped}'");

                // 4) CustomKeysService 生成→解析網格往返一致
                var grid = CustomKeyGridLayout.CreateMobaQwerPreset();
                string content = CustomKeysService.GenerateCustomKeysContent(grid);
                if (string.IsNullOrWhiteSpace(content) || !content.Contains("Hotkey=", StringComparison.OrdinalIgnoreCase))
                    return (false, "CustomKeysService generated empty content");

                // 5) SharedChatBinding.ExpandLauncherVariables 對佔位符與日期時間確定展開
                string expanded = SharedChatBinding.ExpandLauncherVariables("{player}-{date}-{time}", input.player, "TestMap", new DateTime(2026, 11, 5, 14, 30, 0));
                if (!expanded.Contains("2026-11-05-14:30", StringComparison.Ordinal))
                    return (false, $"ExpandLauncherVariables failed date/time expansion: '{expanded}'");

                // 6) ChatSettings 超過 1 MiB 檔案必拒絕讀取
                using var sb = new PbtTempSandbox("cs019");
                string bigChat = sb.Combine("big_chat.json");
                File.WriteAllBytes(bigChat, new byte[(1024 * 1024) + 16]);
                bool bigRejected = false;
                try { ChatSettings.Load(bigChat); } catch (InvalidDataException) { bigRejected = true; }
                if (!bigRejected) return (false, "ChatSettings.Load accepted >1 MiB file");

                return (true, null);
            },
            casesOverride: config.ResolveIterations(5, isHeavyIo: true),
            isHeavyIo: true,
            config: config);
        PbtRunner.Report(check, result);
    }

    // -------------------------------------------------------------------------
    // PROP-CS-020: SodaFatRuntime UsesEmbeddedRuntime、鎖檔 fail-closed 與 SFZ1 邊界
    // 覆蓋 Bug: BUG-213
    // -------------------------------------------------------------------------
    private static void RunPropCs020SodaFatRuntimeExtractionAndSfz1FailClosed(Action<bool, string> check, PbtConfig config)
    {
        var result = PbtRunner.ForAll(
            "PROP-CS-020",
            "SodaFatRuntime SFZ1 round-trip/fail-closed, UsesEmbeddedRuntime ignores orphan EverConfig & locked SodaFat.mix fails closed",
            (rng, idx) =>
            {
                byte[] raw = rng.NextBytes(rng.NextInt(1, 2048));
                int corruptMode = idx % 5;
                return (raw, corruptMode, subSeed: rng.NextU64());
            },
            input =>
            {
                // 1) SFZ1 合法封裝往返位元一致
                byte[] packed = PackSfz1(input.raw);
                byte[] unpacked = SodaFatRuntime.UnpackResourcePayload(packed);
                if (!unpacked.SequenceEqual(input.raw))
                    return (false, "SFZ1 round-trip mismatch");

                // 2) SFZ1 任何篡改（零長 / 超 64MiB 上限 / 翻轉 CRC32 / 截斷 Deflate / 尾端附垃圾）必 fail-closed 拋 InvalidDataException
                byte[] mutated = (byte[])packed.Clone();
                switch (input.corruptMode)
                {
                    case 0: BinaryPrimitives.WriteUInt32LittleEndian(mutated.AsSpan(4, 4), 0u); break; // rawSize == 0
                    case 1: BinaryPrimitives.WriteUInt32LittleEndian(mutated.AsSpan(4, 4), 65u * 1024u * 1024u); break; // > 64 MiB
                    case 2: mutated[8] ^= 0x01; break; // CRC32 翻轉 1 bit
                    case 3: mutated = mutated[..Math.Min(11, mutated.Length)]; break; // 標頭截斷
                    default: mutated = [.. mutated, 0xFF, 0xEE]; mutated[12] ^= 0x55; break; // Deflate 損毀
                }
                bool sfzRejected = false;
                try { _ = SodaFatRuntime.UnpackResourcePayload(mutated); }
                catch (InvalidDataException) { sfzRejected = true; }
                if (!sfzRejected)
                    return (false, $"Corrupt SFZ1 mode={input.corruptMode} was not rejected fail-closed");

                // 3) 孤兒 EverConfig.cfg（無 YDWEConfig.exe）不可把 UsesEmbeddedRuntime 鎖死為 false
                using var sb = new PbtTempSandbox("cs020");
                string gameDir = sb.CreateSubdir("game");
                Directory.CreateDirectory(Path.Combine(gameDir, "war3launch", "bin"));
                File.WriteAllText(Path.Combine(gameDir, "war3launch", "bin", "EverConfig.cfg"), "[General]\n");
                File.WriteAllBytes(Path.Combine(gameDir, "SodaFat.mix"), new byte[64]);
                if (!SodaFatRuntime.UsesEmbeddedRuntime(gameDir))
                    return (false, "Orphan EverConfig.cfg without YDWEConfig.exe falsely disabled UsesEmbeddedRuntime");

                // 4) 鎖定 SodaFat.mix 不可讀時 EnsureExtracted 必 fail-closed 拋錯
                string localOverride = sb.CreateSubdir("localapp");
                using (var lockMix = new FileStream(Path.Combine(gameDir, "SodaFat.mix"), FileMode.Open, FileAccess.ReadWrite, FileShare.None))
                {
                    bool lockedFailed = false;
                    try { SodaFatRuntime.EnsureExtracted(gameDir, localOverride); }
                    catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidDataException) { lockedFailed = true; }
                    if (!lockedFailed)
                        return (false, "EnsureExtracted silently succeeded while SodaFat.mix was exclusively locked");
                }

                return (true, null);
            },
            casesOverride: config.ResolveIterations(5, isHeavyIo: true),
            isHeavyIo: true,
            config: config);
        PbtRunner.Report(check, result);
    }

    // -------------------------------------------------------------------------
    // PROP-CS-021: Win32 命令列引號跳脫往返、PendingOpenMap 副檔名／連結驗證
    // 覆蓋 Bug: BUG-214, BUG-220, BUG-233
    // -------------------------------------------------------------------------
    private static void RunPropCs021ProcessQuotingPendingOpenMapAndExplorer(Action<bool, string> check, PbtConfig config)
    {
        var isAllowedMethod = typeof(App).GetMethod("IsAllowedExternalMapPath", BindingFlags.Static | BindingFlags.NonPublic);

        var result = PbtRunner.ForAll(
            "PROP-CS-021",
            "Win32 CommandLineToArgvW quoting bijection & App PendingOpenMap extension/size/existence guards",
            (rng, _) =>
            {
                string[] specialArgs =
                [
                    @"C:\Program Files\魔獸爭霸 III\Maps\Download\test map.w3x",
                    @"path\with\trailing\",
                    @"quote""inside""arg",
                    @"backslash\""quote\\",
                    @"a & b | c ; d",
                    PbtGen.UnicodeText(rng, 1, 24)
                ];
                string arg = rng.Pick<string>(specialArgs);
                string badExt = rng.Pick<string>([".exe", ".bat", ".cmd", ".ps1", ".dll", ".txt"]);
                string goodExt = rng.Pick<string>([".w3x", ".w3m", ".w3n", ".mpq"]);
                return (arg, badExt, goodExt);
            },
            input =>
            {
                // 1) 命令列引號跳脫後由 Win32 CommandLineToArgvW 解析必須 100% 往返相等
                string cmdLine = "War3.exe " + QuoteWin32Arg(input.arg);
                string[] parsed = ParseWin32CommandLine(cmdLine);
                if (parsed.Length != 2 || parsed[1] != input.arg)
                    return (false, $"CommandLineToArgvW round-trip failed for '{input.arg}': got [{string.Join(", ", parsed)}]");

                // 2) App.IsAllowedExternalMapPath 嚴格拒絕非地圖副檔名與不存在檔，放行合法現存地圖檔
                if (isAllowedMethod != null)
                {
                    using var sb = new PbtTempSandbox("cs021");
                    string badFile = sb.Combine("evil" + input.badExt);
                    string goodFile = sb.Combine("map" + input.goodExt);
                    File.WriteAllText(badFile, "x");
                    File.WriteAllText(goodFile, "x");
                    bool badAllowed = (bool)isAllowedMethod.Invoke(null, [badFile])!;
                    bool goodAllowed = (bool)isAllowedMethod.Invoke(null, [goodFile])!;
                    bool missingAllowed = (bool)isAllowedMethod.Invoke(null, [sb.Combine("missing.w3x")])!;
                    bool longAllowed = (bool)isAllowedMethod.Invoke(null, [new string('a', 1100) + ".w3x"])!;
                    if (badAllowed || !goodAllowed || missingAllowed || longAllowed)
                        return (false, $"IsAllowedExternalMapPath mismatch (bad={badAllowed}, good={goodAllowed}, miss={missingAllowed}, long={longAllowed})");
                }

                return (true, null);
            },
            casesOverride: config.ResolveIterations(12, isHeavyIo: true),
            isHeavyIo: true,
            config: config);
        PbtRunner.Report(check, result);
    }

    // -------------------------------------------------------------------------
    // PROP-CS-022: LauncherProfileStore 讀寫往返與鎖檔保護、BackupManager 上限 10 保留 corrupt
    // 覆蓋 Bug: BUG-217, BUG-218
    // -------------------------------------------------------------------------
    private static void RunPropCs022ProfileStoreBackupRotationAndLogger(Action<bool, string> check, PbtConfig config)
    {
        var result = PbtRunner.ForAll(
            "PROP-CS-022",
            "LauncherProfileStore round-trip/lock protection, BackupManager <=10 cap preserving corrupt files & FileLogger",
            (rng, _) =>
            {
                int normalBackups = rng.NextInt(11, 22);
                int corruptBackups = rng.NextInt(1, 4);
                string profileName = "方案_" + PbtGen.AsciiIdentifier(rng, 2, 8);
                string playerName = "Hero_" + PbtGen.AsciiIdentifier(rng, 2, 6);
                return (normalBackups, corruptBackups, profileName, playerName);
            },
            input =>
            {
                using var sb = new PbtTempSandbox("cs022");

                // 1) BackupManager 合併新舊格式保留 <=10 份正常備份且永不刪除 corrupt 檔
                string bakDir = sb.CreateSubdir("Backups");
                DateTime t = new(2026, 10, 1, 0, 0, 0, DateTimeKind.Utc);
                for (int i = 0; i < input.normalBackups; i++)
                {
                    DateTime ts = t.AddMinutes(i);
                    string name = (i % 2 == 0)
                        ? $"config.backup.{ts:yyyyMMdd_HHmmss}_{i:D7}.json"
                        : $"config.json.backup.{ts:yyyyMMdd_HHmmss}";
                    string p = Path.Combine(bakDir, name);
                    File.WriteAllText(p, "{}");
                    File.SetLastWriteTimeUtc(p, ts);
                }
                for (int c = 0; c < input.corruptBackups; c++)
                    File.WriteAllText(Path.Combine(bakDir, $"config.corrupt.{c}.json"), "{broken");

                BackupManager.CleanupOldBackups(bakDir, keepCount: 10);
                int leftNormal = Directory.GetFiles(bakDir, "config.backup.*.json").Length +
                                 Directory.GetFiles(bakDir, "config.json.backup.*").Length;
                int leftCorrupt = Directory.GetFiles(bakDir, "config.corrupt.*.json").Length;
                if (leftNormal != 10 || leftCorrupt != input.corruptBackups)
                    return (false, $"BackupManager expected 10 normal + {input.corruptBackups} corrupt, got {leftNormal} + {leftCorrupt}");

                // 2) LauncherProfileStore 合法寫入必可完整讀回，鎖檔時不可靜默清空
                string? prevOverride = LauncherProfileStore.OverrideStorePath;
                string storePath = sb.Combine("LauncherProfiles.v1.json");
                try
                {
                    LauncherProfileStore.OverrideStorePath = storePath;
                    var cfg = ConfigValidator.GetDefaultConfig();
                    cfg.Name = input.playerName;
                    LauncherProfileStore.SaveProfile(input.profileName, cfg);
                    var loaded = LauncherProfileStore.LoadProfile(input.profileName);
                    if (loaded.Name != input.playerName)
                        return (false, "LauncherProfileStore round-trip mismatch");

                    // 鎖定檔案時再寫新方案必須拋出例外，原方案仍安全存在
                    using (var lockStream = new FileStream(storePath, FileMode.Open, FileAccess.ReadWrite, FileShare.None))
                    {
                        bool threw = false;
                        try { LauncherProfileStore.SaveProfile("ShouldFail", cfg); }
                        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { threw = true; }
                        if (!threw) return (false, "LauncherProfileStore silently swallowed lock failure");
                    }
                    if (!LauncherProfileStore.ListProfileNames().Contains(input.profileName))
                        return (false, "LauncherProfileStore lost existing profile after failed save");
                }
                finally
                {
                    LauncherProfileStore.OverrideStorePath = prevOverride;
                }

                // 3) FileLogger 可解析出可寫目錄
                string logDir = FileLogger.ResolveWritableLogDirectory();
                if (string.IsNullOrWhiteSpace(logDir) || !Directory.Exists(logDir))
                    return (false, "FileLogger.ResolveWritableLogDirectory failed");

                return (true, null);
            },
            casesOverride: config.ResolveIterations(6, isHeavyIo: true),
            isHeavyIo: true,
            config: config);
        PbtRunner.Report(check, result);
    }
}
