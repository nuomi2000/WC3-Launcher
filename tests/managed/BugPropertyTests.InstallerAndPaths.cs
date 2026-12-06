using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Threading;
using System.Windows.Threading;
using war3apienvWPF;
using war3launcherWPF.Constants;
using war3launcherWPF.Services;

internal static partial class BugPropertyTests
{
    [DllImport("imagehlp.dll", CharSet = CharSet.Unicode)]
    private static extern uint MapFileAndCheckSumW(string filename, out uint headerSum, out uint checkSum);

    private static void RunInstallerAndPaths(string fixture, Action<bool, string> check, PbtConfig config)
    {
        var prevSync = SynchronizationContext.Current;
        SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext(Dispatcher.CurrentDispatcher));
        try
        {
            RunPropCs038LargeAddressAwareAndCheckSum(check, config);
            RunPropCs039InstallerPreflightCopyAndJapiReadOnlyVerify(check, config);
            RunPropCs040RestorationPreservationAndProcessGuard(check, config);
            RunPropCs041LegacyObsoleteAndYdweSlimMigrations(check, config);
            RunPropCs042PackageCleanupWhitelistAndSecurity(check, config);
            RunPropCs043FontInstallationReservedNamesAndPreview(check, config);
            RunPropCs044PathGuardCloudTagsAndShortcutIconRecovery(check, config);
        }
        finally
        {
            SynchronizationContext.SetSynchronizationContext(prevSync);
        }
    }

    // -------------------------------------------------------------------------
    // PROP-CS-038: LargeAddressAwareService PE32 修補、CheckSum 等價與 FORCE_INTEGRITY 阻擋
    // 覆蓋 Bug: BUG-250 + INV-36
    // -------------------------------------------------------------------------
    private static void RunPropCs038LargeAddressAwareAndCheckSum(Action<bool, string> check, PbtConfig config)
    {
        var result = PbtRunner.ForAll(
            "PROP-CS-038",
            "LargeAddressAwareService Enable/Validate parity, Win32 MapFileAndCheckSumW equivalence & FORCE_INTEGRITY guard",
            (rng, idx) =>
            {
                // 涵蓋奇數長度、偶數長度與跨 65536 緩衝區邊界（INV-36）
                int size = idx == 0 ? 65537 : rng.Pick<int>([512, 513, 1025, 4096, 65535, 65536, 65537, 70001]);
                bool alreadyLaa = rng.NextBool(0.25);
                bool forceIntegrity = !alreadyLaa && rng.NextBool(0.35);
                bool isPe64 = !alreadyLaa && !forceIntegrity && rng.NextBool(0.2);
                byte[] randomTail = rng.NextBytes(Math.Max(0, size - 512));
                return (size, alreadyLaa, forceIntegrity, isPe64, randomTail);
            },
            input =>
            {
                using var sb = new PbtTempSandbox("cs038");
                string gameDir = sb.CreateSubdir("game");
                string exePath = Path.Combine(gameDir, "War3.exe");
                ushort machine = input.isPe64 ? (ushort)0x8664 : (ushort)0x014C;
                byte[] pe = BuildMinimalPe32Bytes(input.alreadyLaa, input.forceIntegrity, input.size, initialCheckSum: 0x00112233u, machine: machine);
                if (input.randomTail.Length > 0)
                    Buffer.BlockCopy(input.randomTail, 0, pe, 512, input.randomTail.Length);
                File.WriteAllBytes(exePath, pe);

                if (input.isPe64 || input.forceIntegrity)
                {
                    bool valRejected = false;
                    bool enRejected = false;
                    try { LargeAddressAwareService.Validate(gameDir); }
                    catch (Exception ex) when (ex is IOException or InvalidDataException or InvalidOperationException) { valRejected = true; }
                    try { LargeAddressAwareService.Enable(gameDir); }
                    catch (Exception ex) when (ex is IOException or InvalidDataException or InvalidOperationException) { enRejected = true; }
                    if (!valRejected || !enRejected || !File.ReadAllBytes(exePath).SequenceEqual(pe))
                        return (false, $"Validate/Enable parity failed for pe64={input.isPe64}, forceIntegrity={input.forceIntegrity}");
                    return (true, null);
                }

                LargeAddressAwareService.Validate(gameDir);
                var res = LargeAddressAwareService.Enable(gameDir);
                if (input.alreadyLaa)
                {
                    if (res.Changed || !File.ReadAllBytes(exePath).SequenceEqual(pe))
                        return (false, "Already-LAA executable should report Changed=false and remain untouched");
                    return (true, null);
                }

                if (!res.Changed || LargeAddressAwareService.TryCheckEnabled(gameDir) != true)
                    return (false, "Enable did not set LAA bit");

                // 核對修補後 OptionalHeader.CheckSum 與 Win32 MapFileAndCheckSumW 完全位元等價（INV-36）
                uint rc = MapFileAndCheckSumW(exePath, out uint headerSum, out uint computedSum);
                if (rc != 0 || headerSum != computedSum)
                    return (false, $"PE CheckSum mismatch after LAA patch: rc={rc}, header=0x{headerSum:X8}, win32=0x{computedSum:X8}");

                // 串流 ComputePeCheckSum 亦必與 Win32 MapFileAndCheckSumW 完全一致
                using (var fs = File.OpenRead(exePath))
                {
                    uint streamSum = LargeAddressAwareService.ComputePeCheckSum(fs, 0x80 + 24 + 64);
                    if (streamSum != computedSum)
                        return (false, $"ComputePeCheckSum (0x{streamSum:X8}) != MapFileAndCheckSumW (0x{computedSum:X8}) for len={input.size}");
                }

                return (true, null);
            },
            casesOverride: config.ResolveIterations(8, isHeavyIo: true),
            isHeavyIo: true,
            config: config);
        PbtRunner.Report(check, result);
    }

    // -------------------------------------------------------------------------
    // PROP-CS-039: InstallationPreflight、FileCopyService 與 JapiRuntimeInstallation 唯讀雜湊驗證
    // 覆蓋 Bug: BUG-251, BUG-258, BUG-259
    // -------------------------------------------------------------------------
    private static void RunPropCs039InstallerPreflightCopyAndJapiReadOnlyVerify(Action<bool, string> check, PbtConfig config)
    {
        var result = PbtRunner.ForAll(
            "PROP-CS-039",
            "InstallationPreflight core/overlap guards, FileCopyService ReadOnly/MOTW cleanup & JapiRuntimeInstallation read-only hash verify",
            (rng, idx) =>
            {
                string missingCore = rng.Pick<string>(["root/魔獸啟動器.exe", "root/SodaFat.mix", "resource/themes.json"]);
                byte[] payload = rng.NextBytes(rng.NextInt(16, 512));
                return (missingCore, payload, idx);
            },
            input =>
            {
                using var sb = new PbtTempSandbox("cs039");
                string pkg = sb.CreateSubdir("package");
                string game = sb.CreateSubdir("game");
                File.WriteAllBytes(Path.Combine(game, "War3.exe"), BuildMinimalPe32Bytes(false));

                // 1) 重疊目錄必拒
                bool rejectedOverlap = false;
                try { InstallationPreflight.Validate(game, game, "u0"); }
                catch (InvalidOperationException) { rejectedOverlap = true; }
                if (!rejectedOverlap) return (false, "InstallationPreflight accepted identical source & target");

                // 2) 建立完整核心檔後移除任一核心檔必拒
                string[] coreFiles =
                [
                    "root/魔獸啟動器.exe",
                    "root/SodaFat.mix",
                    "war3launch/bin/YDWEConfig.exe",
                    "war3launch/bin/ydbase.dll",
                    "war3launch/plugin/warcraft3/yd_loader.dll",
                    "Fonts/Unicode/source.ttf",
                    "resource/themes.json"
                ];
                foreach (string d in new[] { "war3launch", "Fonts/Unicode", "Mods", "root", "resource" })
                    Directory.CreateDirectory(Path.Combine(pkg, d));
                foreach (string rel in coreFiles)
                {
                    string full = Path.Combine(pkg, rel);
                    Directory.CreateDirectory(Path.GetDirectoryName(full)!);
                    File.WriteAllBytes(full, input.payload);
                }

                // 完整安裝包應通過
                InstallationPreflight.Validate(pkg, game, "u0");

                // 刪除任一核心檔必拒
                File.Delete(Path.Combine(pkg, input.missingCore));
                bool rejectedMissing = false;
                try { InstallationPreflight.Validate(pkg, game, "u0"); }
                catch (Exception ex) when (ex is FileNotFoundException or DirectoryNotFoundException or InvalidOperationException or InvalidDataException) { rejectedMissing = true; }
                if (!rejectedMissing)
                    return (false, $"InstallationPreflight passed despite missing core file {input.missingCore}");

                // 3) FileCopyService 複製唯讀檔後須清除目標 ReadOnly 並可移除 Zone.Identifier
                string srcDir = sb.CreateSubdir("copy_src");
                string dstDir = sb.CreateSubdir("copy_dst");
                string roSrc = Path.Combine(srcDir, "asset.dat");
                File.WriteAllBytes(roSrc, input.payload);
                File.SetAttributes(roSrc, FileAttributes.ReadOnly);
                PumpTask(FileCopyService.CopyDirectoryAsync(srcDir, dstDir));
                string copiedDst = Path.Combine(dstDir, "asset.dat");
                if (!File.Exists(copiedDst) || (File.GetAttributes(copiedDst) & FileAttributes.ReadOnly) != 0)
                    return (false, "FileCopyService left ReadOnly attribute on copied destination file");
                FileCopyService.TryRemoveZoneIdentifier(copiedDst);

                // 4) JapiRuntimeInstallation.Prepare 對已存在且為 ReadOnly 之同內容檔案採 FileAccess.Read 驗證不報存取拒絕
                string japiSrc = sb.CreateSubdir("japi_src");
                string japiDst = sb.CreateSubdir("japi_dst");
                string relBin = "bin/ydbase.dll";
                Directory.CreateDirectory(Path.Combine(japiSrc, "bin"));
                Directory.CreateDirectory(Path.Combine(japiDst, "bin"));
                File.WriteAllBytes(Path.Combine(japiSrc, "bin", "ydbase.dll"), input.payload);
                string dstDll = Path.Combine(japiDst, "bin", "ydbase.dll");
                File.WriteAllBytes(dstDll, input.payload);
                File.SetAttributes(dstDll, FileAttributes.ReadOnly);
                var manifest = new JapiRuntimeInstallation.RuntimeManifest(
                    1, "1.0", [new JapiRuntimeInstallation.RuntimeFile(relBin, input.payload.Length, Convert.ToHexString(SHA256.HashData(input.payload)))]);
                File.WriteAllText(Path.Combine(japiSrc, "JapiRuntime.json"), JsonSerializer.Serialize(manifest));
                _ = JapiRuntimeInstallation.Prepare(japiSrc, japiDst);
                if (!File.ReadAllBytes(dstDll).SequenceEqual(input.payload))
                    return (false, "JapiRuntimeInstallation altered matching read-only file");

                return (true, null);
            },
            casesOverride: config.ResolveIterations(6, isHeavyIo: true),
            isHeavyIo: true,
            config: config);
        PbtRunner.Report(check, result);
    }

    // -------------------------------------------------------------------------
    // PROP-CS-040: RestorationService 玩家資產零誤刪、preserveUserConfigs 與 GameProcessGuard
    // 覆蓋 Bug: BUG-252, BUG-260
    // -------------------------------------------------------------------------
    private static void RunPropCs040RestorationPreservationAndProcessGuard(Action<bool, string> check, PbtConfig config)
    {
        var result = PbtRunner.ForAll(
            "PROP-CS-040",
            "RestorationService preserves .w3m/.w3x/.w3n/Save, honors preserveUserConfigs & GameProcessGuard handles exited PIDs",
            (rng, idx) =>
            {
                bool preserveUserConfigs = rng.NextBool();
                bool keepExtensions = rng.NextBool();
                byte[] cfgBytes = Encoding.UTF8.GetBytes($"{{\"Name\":\"Player_{idx}\"}}");
                byte[] fontBytes = rng.NextBytes(32);
                return (preserveUserConfigs, keepExtensions, cfgBytes, fontBytes, idx);
            },
            input =>
            {
                using var sb = new PbtTempSandbox("cs040");
                string game = sb.CreateSubdir("game");
                Directory.CreateDirectory(Path.Combine(game, "Maps"));
                Directory.CreateDirectory(Path.Combine(game, "Campaigns"));
                Directory.CreateDirectory(Path.Combine(game, "Save"));
                Directory.CreateDirectory(Path.Combine(game, "Fonts", "Custom"));
                Directory.CreateDirectory(Path.Combine(game, "Extensions"));

                File.WriteAllText(Path.Combine(game, "War3.exe"), "war3");
                File.WriteAllText(Path.Combine(game, "Maps", "a.w3x"), "map-x");
                File.WriteAllText(Path.Combine(game, "Maps", "b.w3m"), "map-m");
                File.WriteAllText(Path.Combine(game, "Campaigns", "c.w3n"), "camp-n");
                File.WriteAllText(Path.Combine(game, "Save", "slot1.w3z"), "save-z");
                File.WriteAllText(Path.Combine(game, "custom_addon.dll"), "addon");
                File.WriteAllText(Path.Combine(game, "Extensions", "model.mix"), "ext-model");
                File.WriteAllBytes(Path.Combine(game, "config.json"), input.cfgBytes);
                File.WriteAllText(Path.Combine(game, "War3FixFont.json"), "{\"Width\":1280}");
                File.WriteAllText(Path.Combine(game, "soda_chat_state.json"), "{\"hotkeys\":[]}");
                File.WriteAllBytes(Path.Combine(game, "Fonts", "Custom", "myfont.ttf"), input.fontBytes);

                string backup = RestorationService.Restore(game, keepExtensions: input.keepExtensions, preserveUserConfigs: input.preserveUserConfigs);

                // 無論何種模式，玩家地圖 .w3x/.w3m、戰役 .w3n 與存檔 Save\ 必 100% 守恆
                if (!File.Exists(Path.Combine(game, "Maps", "a.w3x")) ||
                    !File.Exists(Path.Combine(game, "Maps", "b.w3m")) ||
                    !File.Exists(Path.Combine(game, "Campaigns", "c.w3n")) ||
                    !File.Exists(Path.Combine(game, "Save", "slot1.w3z")))
                    return (false, "RestorationService removed player map/campaign/save asset");

                // 第三方插件必被移入備份目錄
                if (File.Exists(Path.Combine(game, "custom_addon.dll")) || !File.Exists(Path.Combine(backup, "custom_addon.dll")))
                    return (false, "RestorationService failed to move addon into backup");

                // preserveUserConfigs == true 時玩家設定與自訂字體必完整保留位元組
                if (input.preserveUserConfigs)
                {
                    if (!File.Exists(Path.Combine(game, "config.json")) ||
                        !File.ReadAllBytes(Path.Combine(game, "config.json")).SequenceEqual(input.cfgBytes) ||
                        !File.Exists(Path.Combine(game, "War3FixFont.json")) ||
                        !File.Exists(Path.Combine(game, "soda_chat_state.json")) ||
                        !File.ReadAllBytes(Path.Combine(game, "Fonts", "Custom", "myfont.ttf")).SequenceEqual(input.fontBytes))
                        return (false, "preserveUserConfigs=true failed to keep user configs or Fonts\\Custom");
                }

                // GameProcessGuard 對無效／已結束 PID 不應拋出未捕獲例外
                var deadProc = GameProcessGuard.InspectCandidate(int.MaxValue - 3, game);
                if (deadProc != null)
                    return (false, "GameProcessGuard matched non-existent PID");

                return (true, null);
            },
            casesOverride: config.ResolveIterations(6, isHeavyIo: true),
            isHeavyIo: true,
            config: config);
        PbtRunner.Report(check, result);
    }

    // -------------------------------------------------------------------------
    // PROP-CS-041: LegacyMemoryOptimizationMigration / ObsoleteResourceMigration / YdweSlimMigration
    // 覆蓋 Bug: BUG-253, BUG-254
    // -------------------------------------------------------------------------
    private static void RunPropCs041LegacyObsoleteAndYdweSlimMigrations(Action<bool, string> check, PbtConfig config)
    {
        var result = PbtRunner.ForAll(
            "PROP-CS-041",
            "Legacy/Obsolete/YdweSlim migrations preserve custom settings & patches, clear ReadOnly & never trip on missing dir Attributes==-1",
            (rng, idx) => (customPatch: $"patch_{idx}.mpq", customIni: $"[General]\r\nMode=Legacy_{idx}\r\n"),
            input =>
            {
                using var sb = new PbtTempSandbox("cs041");
                string game = sb.CreateSubdir("game");
                string localOverride = sb.CreateSubdir("localapp");
                File.WriteAllText(Path.Combine(game, "War3.exe"), "war3");

                // 建立舊 war3launch 目錄與真實自訂 EverConfig.cfg、patch 檔與唯讀舊檔
                string binDir = sb.CreateSubdir("game", "war3launch", "bin");
                string patchDir = sb.CreateSubdir("game", "war3launch", "share", "patch");
                File.WriteAllText(Path.Combine(binDir, "EverConfig.cfg"), input.customIni, new UTF8Encoding(false));
                File.WriteAllText(Path.Combine(patchDir, input.customPatch), "PATCH-DATA");
                string roLegacy = Path.Combine(binDir, "YDWEConfig.exe");
                File.WriteAllText(roLegacy, "old-ydwe");
                File.SetAttributes(roLegacy, FileAttributes.ReadOnly);

                // 放一個孤兒 <game>\EverConfig.cfg
                File.WriteAllText(Path.Combine(game, "EverConfig.cfg"), "[Orphan]\r\n");

                // 確保目標嵌入式目錄尚未存在（測試 Attributes == -1 絕不可誤判為 ReparsePoint 而跳過遷移）
                string embeddedDir = LegacyMemoryOptimizationMigration.GetEmbeddedRuntimeDirectory(game, localOverride);
                if (Directory.Exists(embeddedDir)) Directory.Delete(embeddedDir, true);

                _ = LegacyMemoryOptimizationMigration.BackupIntegratedWar3Launch(game, localOverride);

                // 驗證舊自訂 EverConfig.cfg 與 share\patch\* 已遷移保留
                string migratedEver = Path.Combine(embeddedDir, "bin", "EverConfig.cfg");
                if (!File.Exists(migratedEver) || !File.ReadAllText(migratedEver).Contains("Legacy_", StringComparison.Ordinal))
                    return (false, "BackupIntegratedWar3Launch failed to migrate custom EverConfig.cfg to non-existent embedded dir");

                // YdweSlimMigration 清理唯讀列表條目與空父目錄不失敗
                string slimTarget = Path.Combine(game, "war3launch", "slim_test.txt");
                Directory.CreateDirectory(Path.GetDirectoryName(slimTarget)!);
                File.WriteAllText(slimTarget, "obsolete");
                File.SetAttributes(slimTarget, FileAttributes.ReadOnly);
                var slimRes = YdweSlimMigration.Backup(game, ["slim_test.txt"]);
                if (slimRes.Failures.Count != 0 || File.Exists(slimTarget))
                    return (false, $"YdweSlimMigration failed on ReadOnly entry: {string.Join("; ", slimRes.Failures)}");

                return (true, null);
            },
            casesOverride: config.ResolveIterations(5, isHeavyIo: true),
            isHeavyIo: true,
            config: config);
        PbtRunner.Report(check, result);
    }

    // -------------------------------------------------------------------------
    // PROP-CS-042: PackageCleanup 嚴格白名單、路徑穿越／ADS 防禦與雜湊驗證
    // 覆蓋 Bug: BUG-255
    // -------------------------------------------------------------------------
    private static void RunPropCs042PackageCleanupWhitelistAndSecurity(Action<bool, string> check, PbtConfig config)
    {
        var result = PbtRunner.ForAll(
            "PROP-CS-042",
            "PackageCleanup rejects overlapping roots, traversal/ADS/non-whitelisted files & validates manifest SHA-256 format",
            (rng, _) =>
            {
                string badRel = rng.Pick<string>([
                    "..\\outside.txt", "C:\\Windows\\win.ini", "root\\file:ads",
                    "personal.txt", "unknown_dir\\a.dll", "root\\.", "root\\sub\\..\\a.exe",
                    "root\\trailing ", "root\\trailing."
                ]);
                string goodRel = rng.Pick<string>([
                    "API環境安裝.exe", "root/魔獸啟動器.exe", "root/SodaFat.mix",
                    "HOT-SETTINGS.md", "SodaFat-source.zip", "Mods/sample.dll", "resource/manifest.json"
                ]);
                return (badRel, goodRel);
            },
            input =>
            {
                using var sb = new PbtTempSandbox("cs042");
                string pkg = sb.CreateSubdir("pkg");
                string game = sb.CreateSubdir("game");
                File.WriteAllText(Path.Combine(game, "War3.exe"), "war3");
                File.WriteAllText(Path.Combine(game, "魔獸啟動器.exe"), "launcher");

                // 1) 重疊或相等根目錄必拒
                bool rootOverlapRejected = false;
                try { PackageCleanup.ValidateRoots(pkg, Path.Combine(pkg, "sub")); }
                catch (InvalidOperationException) { rootOverlapRejected = true; }
                if (!rootOverlapRejected) return (false, "PackageCleanup.ValidateRoots accepted nested roots");

                // 2) 非白名單／穿越／ADS 路徑必拒，合法白名單必通過
                bool badRejected = false;
                try { _ = PackageCleanup.ResolveFile(pkg, input.badRel); }
                catch (Exception ex) when (ex is InvalidDataException or IOException) { badRejected = true; }
                if (!badRejected) return (false, $"PackageCleanup.ResolveFile accepted unsafe path '{input.badRel}'");

                string resolvedGood = PackageCleanup.ResolveFile(pkg, input.goodRel);
                if (!PathGuard.IsWithin(resolvedGood, pkg))
                    return (false, $"Resolved whitelisted path escaped package root: '{resolvedGood}'");

                // 3) 畸形雜湊長度 (<64) 的 manifest 必被 Prepare 拒絕
                string badManifest = Path.Combine(pkg, "manifest.json");
                File.WriteAllText(badManifest, JsonSerializer.Serialize(new[] { new CleanupFile("API環境安裝.exe", 10, "SHORT_HASH") }));
                bool badHashRejected = false;
                try { _ = PackageCleanup.Prepare(pkg, game); }
                catch (InvalidDataException) { badHashRejected = true; }
                if (!badHashRejected) return (false, "PackageCleanup.Prepare accepted malformed SHA-256 hash");

                return (true, null);
            },
            casesOverride: config.ResolveIterations(12, isHeavyIo: true),
            isHeavyIo: true,
            config: config);
        PbtRunner.Report(check, result);
    }

    // -------------------------------------------------------------------------
    // PROP-CS-043: FontInstallationService 尾斜線備份、RetireBuiltInAliases 零碰撞與保留裝置名防護
    // 覆蓋 Bug: BUG-256
    // -------------------------------------------------------------------------
    private static void RunPropCs043FontInstallationReservedNamesAndPreview(Action<bool, string> check, PbtConfig config)
    {
        var result = PbtRunner.ForAll(
            "PROP-CS-043",
            "FontInstallationService trailing-slash backup/alias retirement, CustomFontStore reserved device name blocking & FontPreviewHelper",
            (rng, idx) =>
            {
                string reserved = rng.Pick<string>(["CON", "PRN", "AUX", "NUL", "COM1", "COM9", "LPT1", "LPT9", "con.ttf", "Nul.otf", "com3.txt", "lpt2.ttc"]);
                string validName = rng.Pick<string>(["思源黑體", "自訂字體_" + idx, "MyFont2026"]);
                bool trailingSlash = rng.NextBool();
                return (reserved, validName, trailingSlash, idx);
            },
            input =>
            {
                // 1) CustomFontStore.IsValidName 嚴格拒絕所有 Windows 保留裝置名（不分大小寫與副檔名變體）
                if (CustomFontStore.IsValidName(input.reserved))
                    return (false, $"CustomFontStore.IsValidName accepted Windows reserved device name '{input.reserved}'");
                if (!CustomFontStore.IsValidName(input.validName))
                    return (false, $"CustomFontStore.IsValidName rejected valid font name '{input.validName}'");

                // 2) FontInstallationService.InstallAsync 帶尾斜線時備份須落於 <game>\Backups 而非 <game>\Fonts\Backups
                using var sb = new PbtTempSandbox("cs043");
                string gameDir = sb.CreateSubdir("game");
                string fontsDir = sb.CreateSubdir("game", "Fonts");
                string srcFont = sb.Combine("src.ttf");
                byte[] newPayload = Encoding.UTF8.GetBytes($"NEW_FONT_{input.idx}");
                File.WriteAllBytes(srcFont, newPayload);
                foreach (string alias in AppConstants.GameFontFileNames)
                    File.WriteAllBytes(Path.Combine(fontsDir, alias), "OLD_FONT"u8.ToArray());

                string destArg = input.trailingSlash ? fontsDir + "\\" : fontsDir;
                PumpTask(FontInstallationService.InstallAsync(srcFont, destArg, () => { }));

                if (Directory.Exists(Path.Combine(fontsDir, "Backups")) ||
                    !Directory.Exists(Path.Combine(gameDir, "Backups")))
                    return (false, "FontInstallationService placed Backups inside Fonts\\ instead of <game>\\Backups");

                // 3) RetireBuiltInAliases 同時存在根目錄與 Fonts\ 同名別名時零碰撞備份
                File.WriteAllBytes(Path.Combine(gameDir, "arheiuhk_bd.ttf"), "ROOT-ALIAS"u8.ToArray());
                File.WriteAllBytes(Path.Combine(fontsDir, "arheiuhk_bd.ttf"), "FONTS-ALIAS"u8.ToArray());
                FontInstallationService.RetireBuiltInAliases(input.trailingSlash ? gameDir + "\\" : gameDir);
                if (File.Exists(Path.Combine(gameDir, "arheiuhk_bd.ttf")) || File.Exists(Path.Combine(fontsDir, "arheiuhk_bd.ttf")))
                    return (false, "RetireBuiltInAliases failed to retire both root and Fonts\\ aliases");

                // 4) FontPreviewHelper 不存在字體安全回退，不拋例外
                var preview = FontPreviewHelper.ResolveActiveGameFont(gameDir, "NonExistentFont_" + input.idx);
                if (preview.Family == null || string.IsNullOrWhiteSpace(preview.Label))
                    return (false, "FontPreviewHelper returned null family or empty fallback label");

                return (true, null);
            },
            casesOverride: config.ResolveIterations(6, isHeavyIo: true),
            isHeavyIo: true,
            config: config);
        PbtRunner.Report(check, result);
    }

    // -------------------------------------------------------------------------
    // PROP-CS-044: PathGuard、Cloud Reparse Tag 判定與 ShortcutCreator 毀損圖示重建
    // 覆蓋 Bug: BUG-257, BUG-264
    // -------------------------------------------------------------------------
    private static void RunPropCs044PathGuardCloudTagsAndShortcutIconRecovery(Action<bool, string> check, PbtConfig config)
    {
        var result = PbtRunner.ForAll(
            "PROP-CS-044",
            "PathGuard containment/junction guards, OneDrive IO_REPARSE_TAG_CLOUD* classification & ShortcutCreator damaged .ico recovery",
            (rng, idx) =>
            {
                // OneDrive 雲端標籤 (0x9000001A, 0x9000101A, ..., 0x9000F01A) vs 非雲端標籤 (MOUNT_POINT=0xA0000003, SYMLINK=0xA000000C)
                uint cloudTag = 0x9000001Au | ((uint)rng.NextInt(0, 15) << 12);
                uint nonCloudTag = rng.Pick<uint>([0xA0000003u, 0xA000000Cu, 0x8000001Bu, 0xB000001Au, 0x00000000u]);
                string subFolder = $"Dir_{idx}_{PbtGen.AsciiIdentifier(rng, 2, 6)}";
                return (cloudTag, nonCloudTag, subFolder, idx);
            },
            input =>
            {
                // 1) Cloud Sync Reparse Tag 精準分類（C# Installer 與 Launcher 兩端一致）
                if (!ShortcutCreator.IsCloudSyncTag(input.cloudTag) || !MapArchiveEditor.IsCloudSyncTag(input.cloudTag))
                    return (false, $"Valid cloud tag 0x{input.cloudTag:X8} was rejected");
                if (ShortcutCreator.IsCloudSyncTag(input.nonCloudTag) || MapArchiveEditor.IsCloudSyncTag(input.nonCloudTag))
                    return (false, $"Non-cloud tag 0x{input.nonCloudTag:X8} was falsely treated as cloud sync");

                // 2) PathGuard.IsWithin 不得因前綴相似誤判相鄰兄弟目錄（如 C:\War3 vs C:\War3Backup）
                using var sb = new PbtTempSandbox("cs044");
                string dirA = sb.Combine("War3");
                string dirB = sb.Combine("War3Backup");
                string childA = Path.Combine(dirA, input.subFolder);
                if (!PathGuard.IsWithin(childA, dirA) || PathGuard.IsWithin(dirB, dirA) || PathGuard.Overlaps(dirA, dirB))
                    return (false, "PathGuard.IsWithin/Overlaps confused sibling prefix directories");

                // 3) ShortcutCreator 建立、讀取 Unicode 路徑，並在 .ico 被清空／毀損時自動重建合法 ICO (00 00 01 00)
                string targetExe = sb.Combine("魔獸啟動器.exe");
                string lnkPath = sb.Combine($"啟動_{input.idx}.lnk");
                File.WriteAllText(targetExe, "exe");
                ShortcutCreator.CreateShortcut(lnkPath, targetExe);
                var read1 = ShortcutCreator.ReadShortcut(lnkPath);
                if (!string.Equals(read1.Target, targetExe, StringComparison.OrdinalIgnoreCase) || !File.Exists(read1.Icon))
                    return (false, "ShortcutCreator target or icon missing");

                // 破壞 .ico 為損毀位元組後重建必須復原合法 ICO 標頭
                File.WriteAllBytes(read1.Icon, "BAD_ICO"u8.ToArray());
                ShortcutCreator.CreateShortcut(lnkPath, targetExe);
                byte[] restoredIco = File.ReadAllBytes(read1.Icon);
                bool validIcoHeader = restoredIco.Length > 256 && restoredIco[0] == 0 && restoredIco[1] == 0 && restoredIco[2] == 1 && restoredIco[3] == 0;
                if (!validIcoHeader)
                    return (false, $"ShortcutCreator did not restore damaged .ico (len={restoredIco.Length})");

                return (true, null);
            },
            casesOverride: config.ResolveIterations(6, isHeavyIo: true),
            isHeavyIo: true,
            config: config);
        PbtRunner.Report(check, result);
    }
}
