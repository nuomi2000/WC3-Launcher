using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Reflection;
using System.Security.Principal;
using System.Text;
using System.Text.Json;
using System.Threading.Tasks;
using war3launcherWPF.Config;
using war3launcherWPF.Constants;
using war3launcherWPF.Services;
using war3launcherWPF.Services.Interfaces;
using war3launcherWPF.ViewModels;

internal static class Round27CodeReviewTests
{
    public static void Run(string fixture, Action<bool, string> check)
    {
        string root = Path.Combine(fixture, "round27-review");
        Directory.CreateDirectory(root);

        TestLb01ProtectedAdminDirectoryAndFileHardening(root, check);
        TestLb02NormalLaunchNoFalsePendingRestoreAndUserSaveSync(root, check);
        TestLb03LiveReloadConcurrencyDoesNotClobberManualSave(root, check);
        TestUi07SaveStandalonePreferenceAsync(root, check);
        TestLb04FontBackupLocationWithTrailingSlash(root, check);
        TestLb05MapCleanerRejectsOutsideMapsAndNonMapFiles(root, check);
        TestLb06RpgSingleMapImportBackslashDirAndRollback(root, check);
        TestLb07Lb08ProcessAndMonitorHelpers(check);
        TestLb09FontFixAndChatSettingsLimitsAndParentDir(root, check);
        TestLb10ProfileMigrationSkipsCorruptNamedProfile(root, check);
        TestLb11ReplayMetadataCacheFlushRetryAndConcurrency(root, check);
        TestLb12RpgIniReadLimitAndPruneProtectsNewlyCreated(root, check);
        TestLb13StageMapAtomicityAndMapProfileSaveErrorTracking(root, check);
        TestVr03FolderHashExtendedPrefixesAndDriveRoot(check);
        TestVr05Sfz1FailClosedValidation(check);
        TestVr06ChatKeyStrictParityWithNative(check);
    }

    private static void TestLb01ProtectedAdminDirectoryAndFileHardening(string root, Action<bool, string> check)
    {
        var adminSid = new SecurityIdentifier(WellKnownSidType.BuiltinAdministratorsSid, null);
        var systemSid = new SecurityIdentifier(WellKnownSidType.LocalSystemSid, null);
        var usersSid = new SecurityIdentifier(WellKnownSidType.BuiltinUsersSid, null);

        bool ownerCheckOk = MapArchiveNative.IsTrustedAdminOwner(adminSid) &&
                            MapArchiveNative.IsTrustedAdminOwner(systemSid) &&
                            !MapArchiveNative.IsTrustedAdminOwner(usersSid) &&
                            !MapArchiveNative.IsTrustedAdminOwner(null);

        string protectedDir = Path.Combine(root, "lb01-protected-dir");
        bool dirCallOk = false;
        try
        {
            MapArchiveNative.EnsureProtectedAdminDirectory(protectedDir);
            string testFile = Path.Combine(protectedDir, "sample.bin");
            File.WriteAllBytes(testFile, [1, 2, 3, 4]);
            MapArchiveNative.EnsureProtectedAdminFile(testFile);
            dirCallOk = Directory.Exists(protectedDir) && File.Exists(testFile);
        }
        catch
        {
            dirCallOk = false;
        }

        check(ownerCheckOk && dirCallOk,
            "Round 27 LB-01 MapArchiveNative validates trusted admin/SYSTEM ownership and hardens protected directories & files without breaking non-elevated callers");
    }

    private static void TestLb02NormalLaunchNoFalsePendingRestoreAndUserSaveSync(string root, Action<bool, string> check)
    {
        string gameDir = Path.Combine(root, "lb02-normal-launch-" + Guid.NewGuid().ToString("N")[..6]);
        Directory.CreateDirectory(gameDir);
        string runtimeDir = SodaFatRuntime.GetRuntimeDirectory(gameDir);
        try
        {
            File.WriteAllBytes(Path.Combine(gameDir, "SodaFat.mix"), new byte[128]);
            SodaFatRuntime.EnsureExtracted(gameDir);

            var initial = ConfigValidator.GetDefaultConfig();
            initial.Name = "BasePlayer";
            initial.Mode = "穩定模式";
            initial.LimitAppPermissions = false;

            var memCfg = new InMemoryConfigService(initial);
            var warcraft = new RecordingWarcraft(gameDir);
            var vm = new MainViewModel(new DummyVpn(), memCfg, warcraft, new QuietLogger(), gameDir);
            Pump(vm.Initialization);

            // 1. WriteOrClearLaunchOverride reports wroteOverride == false when no override is configured
            string pathNoOverride = vm.WriteOrClearLaunchOverride(initial, null, null, out bool wroteNone);
            bool clearedBeforeOverride = !wroteNone && !File.Exists(pathNoOverride);
            string pathWithOverride = vm.WriteOrClearLaunchOverride(initial, FeatureScenarioPreset.SoloFull, null, out bool wrotePreset);
            bool overrideFlagAccurate = clearedBeforeOverride && wrotePreset && File.Exists(pathWithOverride);
            vm.WriteOrClearLaunchOverride(initial, null, null, out _);

            // 2. Plain StartGameAsync must NOT create PendingLaunchOverrideRestore.v1.json
            Pump(vm.StartGameAsync());
            bool noMarkerAfterNormalLaunch = !MainViewModel.HasPendingLaunchSessionRestore(gameDir);

            // 3. Map-bound launch writes marker, and user saving a new player name during game prevents rollback to old name
            string fakeMap = Path.Combine(gameDir, "Maps", "TestMap.w3x");
            Directory.CreateDirectory(Path.GetDirectoryName(fakeMap)!);
            File.WriteAllBytes(fakeMap, [1, 2, 3]);
            var binding = new MapLaunchBinding { PlayerName = "MapOverrideName" };
            Pump(vm.StartGameAsync(fakeMap, null, binding));
            bool markerRecordedOnOverride = MainViewModel.HasPendingLaunchSessionRestore(gameDir);

            // Simulate user saving a new name while game is running
            MainViewModel.SyncPendingLaunchSessionAfterUserSave(gameDir, initial.Mode, "UserEditedInGame", modeCommitted: false);
            warcraft.ResetCounts();
            bool restored = MainViewModel.RestorePendingLaunchSessionAsync(gameDir, warcraft).GetAwaiter().GetResult();
            bool preservedUserEditedName = restored &&
                                           warcraft.RegistryUpdateCount == 0 &&
                                           !MainViewModel.HasPendingLaunchSessionRestore(gameDir);

            check(overrideFlagAccurate && noMarkerAfterNormalLaunch && markerRecordedOnOverride && preservedUserEditedName,
                "Round 27 LB-02 normal launches do not create stale pending restore markers and mid-game user name edits are not reverted on game exit");
        }
        finally
        {
            try { if (Directory.Exists(runtimeDir)) Directory.Delete(runtimeDir, recursive: true); } catch { }
        }
    }

    private static void TestLb03LiveReloadConcurrencyDoesNotClobberManualSave(string root, Action<bool, string> check)
    {
        string gameDir = Path.Combine(root, "lb03-live-race-" + Guid.NewGuid().ToString("N")[..6]);
        Directory.CreateDirectory(gameDir);

        var initial = ConfigValidator.GetDefaultConfig();
        initial.Name = "InitialName";
        initial.Cheat = false;
        initial.Inv = false;

        var gateConfig = new GatedMemoryConfigService(initial);
        var vm = new MainViewModel(new DummyVpn(), gateConfig, new RecordingWarcraft(gameDir), new QuietLogger(), gameDir);
        Pump(vm.Initialization);

        // Start a manual save enabling cold switch Cheat=true and pause it while holding _settingsSaveGate.
        gateConfig.ArmGateForNextSave();
        vm.CheatEnabled = true;
        Task manualSaveTask = vm.SaveSharedSettingsAsync();
        Pump(gateConfig.SaveEnteredGate.Task);

        // While manual save holds _settingsSaveGate, queue a live reload for hot UserName change.
        vm.UserName = "QueuedHotName";
        WfeGraphicsRefresh.Target[] liveTargets = [new(1, 1, "Warcraft III", Path.Combine(gameDir, "War3.exe"))];
        Task<bool> liveReloadTask = vm.ApplyLiveReloadIfRunningAsync(
            () => liveTargets,
            (_, _) => 0x48520001u,
            _ => true,
            _ => Task.CompletedTask);

        // Release manual save and drain both tasks.
        gateConfig.ReleaseGate();
        Pump(manualSaveTask);
        Pump(liveReloadTask);

        bool coldSwitchPreserved = gateConfig.Current.Cheat;
        bool staleLiveReloadAborted = !liveReloadTask.Result;

        check(coldSwitchPreserved && staleLiveReloadAborted && gateConfig.Saves == 1,
            "Round 27 LB-03 queued live reload aborts on generation change instead of overwriting newly committed cold master switches");
    }

    private static void TestUi07SaveStandalonePreferenceAsync(string root, Action<bool, string> check)
    {
        string gameDir = Path.Combine(root, "ui07-standalone-" + Guid.NewGuid().ToString("N")[..6]);
        Directory.CreateDirectory(gameDir);
        string cfgPath = Path.Combine(gameDir, "config.json");

        var initial = ConfigValidator.GetDefaultConfig();
        initial.Name = "StandaloneUser";
        initial.Cheat = false;
        initial.ReloadSettingsKey = "Ctrl+F5";
        initial.AutoConvertScreenshotsToPng = false;
        initial.AutoCopyScreenshotsToClipboard = false;
        initial.AutoBackupRpgSaves = false;
        File.WriteAllText(cfgPath, ConfigurationJson.Serialize(initial), new UTF8Encoding(false));

        var configService = new ConfigService(new QuietLogger(), cfgPath);
        var vm = new MainViewModel(new DummyVpn(), configService, new RecordingWarcraft(gameDir), new QuietLogger(), gameDir);
        Pump(vm.Initialization);

        // Dirty unrelated draft settings (including an invalid key that full SaveConfigAsync would reject).
        vm.CheatEnabled = true;
        vm.ReloadSettingsKey = "LButton";

        Pump(vm.SaveStandalonePreferenceAsync(c => c.AutoConvertScreenshotsToPng = true));
        Pump(vm.SaveStandalonePreferenceAsync(c =>
        {
            c.AutoCopyScreenshotsToClipboard = true;
            c.AutoBackupRpgSaves = true;
        }));

        var persisted = JsonSerializer.Deserialize<AppConfig>(File.ReadAllText(cfgPath));
        bool standaloneSavedCleanly = persisted != null &&
                                      persisted.AutoConvertScreenshotsToPng &&
                                      persisted.AutoCopyScreenshotsToClipboard &&
                                      persisted.AutoBackupRpgSaves &&
                                      !persisted.Cheat &&
                                      persisted.ReloadSettingsKey == "Ctrl+F5" &&
                                      vm.AutoConvertScreenshotsToPng &&
                                      vm.AutoCopyScreenshotsToClipboard &&
                                      vm.AutoBackupRpgSaves;

        // Failed delegate must propagate and leave persisted state intact.
        bool propagatedFailure = false;
        try
        {
            Pump(vm.SaveStandalonePreferenceAsync(_ => throw new InvalidOperationException("simulated preference failure")));
        }
        catch (InvalidOperationException)
        {
            propagatedFailure = true;
        }

        check(standaloneSavedCleanly && propagatedFailure,
            "Round 27 UI-07 SaveStandalonePreferenceAsync persists standalone tool preferences without committing unrelated drafts or failing on other pages' invalid drafts");
    }

    private static void TestLb04FontBackupLocationWithTrailingSlash(string root, Action<bool, string> check)
    {
        string gameDir = Path.Combine(root, "lb04-fonts");
        string fontsDir = Path.Combine(gameDir, "Fonts");
        string srcDir = Path.Combine(root, "lb04-src");
        Directory.CreateDirectory(fontsDir);
        Directory.CreateDirectory(srcDir);

        string sourceFont = Path.Combine(srcDir, "custom.ttf");
        File.WriteAllBytes(sourceFont, Encoding.UTF8.GetBytes("NEW-FONT-PAYLOAD"));
        foreach (string alias in AppConstants.GameFontFileNames)
            File.WriteAllBytes(Path.Combine(fontsDir, alias), Encoding.UTF8.GetBytes("OLD-FONT-PAYLOAD"));

        // Deliberately pass a trailing backslash as MainViewModel previously did.
        FontInstallationService.InstallAsync(sourceFont, fontsDir + "\\", () => { }).GetAwaiter().GetResult();

        string misplacedBackups = Path.Combine(fontsDir, "Backups");
        string expectedBackups = Path.Combine(gameDir, "Backups");
        bool hasExpectedBackup = Directory.Exists(expectedBackups) &&
                                 Directory.EnumerateDirectories(expectedBackups, "Fonts-*").Any();

        check(!Directory.Exists(misplacedBackups) && hasExpectedBackup,
            "Round 27 LB-04 FontInstallationService strips trailing directory separators so backups land in <game>\\Backups rather than <game>\\Fonts\\Backups");
    }

    private static void TestLb05MapCleanerRejectsOutsideMapsAndNonMapFiles(string root, Action<bool, string> check)
    {
        string gameDir = Path.Combine(root, "lb05-cleaner");
        string mapsDir = Path.Combine(gameDir, "Maps");
        string mapsOtherDir = Path.Combine(gameDir, "MapsOther");
        Directory.CreateDirectory(mapsDir);
        Directory.CreateDirectory(mapsOtherDir);

        string war3Exe = Path.Combine(gameDir, "War3.exe");
        string prefixTrickMap = Path.Combine(mapsOtherDir, "sneaky.w3x");
        string nonMapInMaps = Path.Combine(mapsDir, "notes.txt");
        string validMap = Path.Combine(mapsDir, "duplicate.w3x");
        File.WriteAllBytes(war3Exe, [1, 2, 3]);
        File.WriteAllBytes(prefixTrickMap, [4, 5, 6]);
        File.WriteAllBytes(nonMapInMaps, [7, 8, 9]);
        File.WriteAllBytes(validMap, [10, 11, 12]);

        static MapCleanupCandidate MakeCandidate(string fullPath) => new()
        {
            Kind = MapCleanupKind.ExactDuplicate,
            FilePath = fullPath,
            RelativePath = Path.GetFileName(fullPath),
            FileName = Path.GetFileName(fullPath),
            FileSizeBytes = 3,
            LastWriteTime = DateTime.Now,
            Reason = "test"
        };

        bool rejectedWar3 = Rejects<InvalidDataException>(() =>
            MapCleanerService.ExecuteCleanup([MakeCandidate(war3Exe)], gameDir, moveToBackupQuarantine: false));
        bool rejectedPrefixTrick = Rejects<InvalidDataException>(() =>
            MapCleanerService.ExecuteCleanup([MakeCandidate(prefixTrickMap)], gameDir, moveToBackupQuarantine: true));
        bool rejectedNonMap = Rejects<InvalidDataException>(() =>
            MapCleanerService.ExecuteCleanup([MakeCandidate(nonMapInMaps)], gameDir, moveToBackupQuarantine: false));

        var (processed, _, backupDir) = MapCleanerService.ExecuteCleanup([MakeCandidate(validMap)], gameDir, moveToBackupQuarantine: true);

        check(rejectedWar3 && rejectedPrefixTrick && rejectedNonMap &&
              File.Exists(war3Exe) && File.Exists(prefixTrickMap) && File.Exists(nonMapInMaps) &&
              processed == 1 && !File.Exists(validMap) && backupDir != null && File.Exists(Path.Combine(backupDir, "duplicate.w3x")),
            "Round 27 LB-05 MapCleanerService.ExecuteCleanup confines cleanup strictly inside Maps\\ and enforces map/.sebak filename whitelist");
    }

    private static void TestLb06RpgSingleMapImportBackslashDirAndRollback(string root, Action<bool, string> check)
    {
        string gameDir = Path.Combine(root, "lb06-rpg");
        string saveDir = Path.Combine(gameDir, "Save");
        Directory.CreateDirectory(saveDir);

        string iniPath = RpgSaveStore.GetIniPath(gameDir);
        string existingSave = Path.Combine(saveDir, "keep.txt");
        File.WriteAllText(iniPath, "[DzAPI]\r\nSSV-0-Orig=keep_me\r\n", new UTF8Encoding(false));
        File.WriteAllText(existingSave, "ORIGINAL_SAVE_BYTES", new UTF8Encoding(false));

        // 1. Valid single-map pack containing Windows-style backslash directory entry "Save\"
        string backslashZip = Path.Combine(root, "lb06-backslash-dir.zip");
        using (var fs = File.Create(backslashZip))
        using (var zip = new ZipArchive(fs, ZipArchiveMode.Create))
        {
            zip.CreateEntry(@"Save\");
            zip.CreateEntry(@"Save\Hero\");
            var e = zip.CreateEntry(@"Save\Hero\slot1.txt");
            using var w = new StreamWriter(e.Open(), new UTF8Encoding(false));
            w.Write("HERO_SLOT_DATA");
        }
        var (_, extracted) = RpgSaveStore.ImportSingleMapSavePack(gameDir, backslashZip, overwriteExisting: true);
        bool backslashDirImported = extracted == 1 &&
                                    File.ReadAllText(Path.Combine(saveDir, "Hero", "slot1.txt")) == "HERO_SLOT_DATA";

        // 2. Mid-import failure rolls back both INI mutations and overwritten Save\ files
        byte[] iniBeforeFail = File.ReadAllBytes(iniPath);
        byte[] saveBeforeFail = File.ReadAllBytes(existingSave);
        string failingZip = Path.Combine(root, "lb06-mid-fail.zip");
        using (var fs = File.Create(failingZip))
        using (var zip = new ZipArchive(fs, ZipArchiveMode.Create))
        {
            var eIni = zip.CreateEntry("partial_dz_w3_plugin.ini");
            using (var w = new StreamWriter(eIni.Open(), new UTF8Encoding(false)))
                w.Write("[DzAPI]\r\nSSV-0-NewKey=mutated\r\n");

            var eSave = zip.CreateEntry("Save/keep.txt");
            using (var w = new StreamWriter(eSave.Open(), new UTF8Encoding(false)))
                w.Write("MUTATED_BEFORE_ERROR");

            var eBad = zip.CreateEntry("Save/../../evil.txt");
            using (var w = new StreamWriter(eBad.Open(), new UTF8Encoding(false)))
                w.Write("boom");
        }

        bool threwOnFail = Rejects<InvalidDataException>(() =>
            RpgSaveStore.ImportSingleMapSavePack(gameDir, failingZip, overwriteExisting: true));
        bool rolledBackCleanly = threwOnFail &&
                                 File.ReadAllBytes(iniPath).SequenceEqual(iniBeforeFail) &&
                                 File.ReadAllBytes(existingSave).SequenceEqual(saveBeforeFail) &&
                                 !Directory.EnumerateFiles(saveDir, "*.rb-*.tmp").Any();

        check(backslashDirImported && rolledBackCleanly,
            "Round 27 LB-06 RpgSaveStore.ImportSingleMapSavePack accepts Windows backslash directory entries and atomically rolls back INI & Save files on mid-import failure");
    }

    private static void TestLb07Lb08ProcessAndMonitorHelpers(Action<bool, string> check)
    {
        // LB-08: Verify TryInspectProcess via QueryFullProcessImageNameW resolves current process executable path cleanly.
        var inspectMethod = typeof(War3ProcessMonitor).GetMethod("TryInspectProcess", BindingFlags.Static | BindingFlags.NonPublic);
        bool limitedQueryOk = false;
        if (inspectMethod != null)
        {
            using var self = System.Diagnostics.Process.GetCurrentProcess();
            object?[] invokeArgs = [self, false, null];
            bool ok = (bool)inspectMethod.Invoke(null, invokeArgs)!;
            bool hasExited = (bool)invokeArgs[1]!;
            string? imagePath = invokeArgs[2] as string;
            limitedQueryOk = ok && !hasExited && !string.IsNullOrWhiteSpace(imagePath) &&
                             imagePath.EndsWith(".exe", StringComparison.OrdinalIgnoreCase);
        }

        var missingSnap = War3ProcessMonitor.QueryRunningWar3(@"Z:\__nonexistent_wc3_dir_lb08__");
        check(limitedQueryOk && !missingSnap.IsRunning,
            "Round 27 LB-08 War3ProcessMonitor inspects process image path via PROCESS_QUERY_LIMITED_INFORMATION without requiring PROCESS_VM_READ");
    }

    private static void TestLb09FontFixAndChatSettingsLimitsAndParentDir(string root, Action<bool, string> check)
    {
        string nestedFontPath = Path.Combine(root, "lb09-nested-a", "sub", "War3FixFont.json");
        string nestedChatPath = Path.Combine(root, "lb09-nested-b", "sub", "soda_chat_state.json");

        var fontCfg = new FontFixSettings();
        fontCfg.Save(nestedFontPath);
        // Re-write with UTF-8 BOM to confirm BOM-safe Load
        File.WriteAllText(nestedFontPath, File.ReadAllText(nestedFontPath), new UTF8Encoding(encoderShouldEmitUTF8Identifier: true));
        var fontLoaded = FontFixSettings.Load(nestedFontPath);

        var chatState = new ChatState();
        ChatSettings.Save(nestedChatPath, chatState);
        File.WriteAllText(nestedChatPath, File.ReadAllText(nestedChatPath), new UTF8Encoding(encoderShouldEmitUTF8Identifier: true));
        var chatLoaded = ChatSettings.Load(nestedChatPath);

        string hugeFontPath = Path.Combine(root, "lb09-huge-font.json");
        string hugeChatPath = Path.Combine(root, "lb09-huge-chat.json");
        File.WriteAllBytes(hugeFontPath, new byte[(8 * 1024 * 1024) + 16]);
        File.WriteAllBytes(hugeChatPath, new byte[(1024 * 1024) + 16]);

        bool rejectedOversize = Rejects<InvalidDataException>(() => FontFixSettings.Load(hugeFontPath)) &&
                                Rejects<InvalidDataException>(() => ChatSettings.Load(hugeChatPath));

        check(fontLoaded.UseHotKey == fontCfg.UseHotKey && chatLoaded.Hotkeys.Count == chatState.Hotkeys.Count && rejectedOversize,
            "Round 27 LB-09 FontFixSettings & ChatSettings auto-create parent directories, handle UTF-8 BOM, and reject oversized inputs (>8 MiB / >1 MiB)");
    }

    private static void TestLb10ProfileMigrationSkipsCorruptNamedProfile(string root, Action<bool, string> check)
    {
        string? prevProfileOverride = LauncherProfileStore.OverrideStorePath;
        try
        {
            string dstGame = Path.Combine(root, "lb10-dst-game");
            Directory.CreateDirectory(dstGame);
            LauncherProfileStore.OverrideStorePath = Path.Combine(root, "lb10-profiles.v1.json");

            string bundleZip = Path.Combine(root, "lb10-bundle.zip");
            var validCfg = ConfigValidator.GetDefaultConfig();
            validCfg.Name = "GoodProfilePlayer";

            string namedProfilesJson = JsonSerializer.Serialize(new
            {
                Version = 1,
                Profiles = new object[]
                {
                    new { Name = "CorruptOne", UpdatedUtcTicks = DateTime.UtcNow.Ticks, ConfigJson = "{ not valid json !!!" },
                    new { Name = "ValidOne", UpdatedUtcTicks = DateTime.UtcNow.Ticks, ConfigJson = ConfigurationJson.Serialize(validCfg) }
                }
            });

            using (var fs = File.Create(bundleZip))
            using (var zip = new ZipArchive(fs, ZipArchiveMode.Create))
            {
                void AddText(string name, string text)
                {
                    var entry = zip.CreateEntry(name);
                    using var w = new StreamWriter(entry.Open(), new UTF8Encoding(false));
                    w.Write(text);
                }
                AddText("manifest.json", JsonSerializer.Serialize(new ProfileBundleManifest { FormatVersion = 1, SourceBasePath = dstGame, HasRpgSaves = true }));
                AddText("profiles/LauncherProfiles.v1.json", namedProfilesJson);
                AddText("saves/dz_w3_plugin.ini", "[DzAPI]\r\nSSV-0-AfterProfiles=restored_ok\r\n");
            }

            var (restored, _) = ProfileMigrationService.ImportBundle(bundleZip, dstGame, new ProfileImportOptions
            {
                ImportLauncherConfig = false,
                ImportNamedProfiles = true,
                ImportMapProfilesAndNotes = false,
                ImportModProfiles = false,
                ImportRpgSaves = true
            });

            bool validImported = LauncherProfileStore.ListProfileNames().Contains("ValidOne");
            bool summaryNotedSkipped = restored.Any(s => s.Contains("略過", StringComparison.Ordinal));
            bool subsequentRpgRestored = File.Exists(RpgSaveStore.GetIniPath(dstGame)) &&
                                         File.ReadAllText(RpgSaveStore.GetIniPath(dstGame)).Contains("restored_ok", StringComparison.Ordinal);

            check(validImported && summaryNotedSkipped && subsequentRpgRestored,
                "Round 27 LB-10 ProfileMigrationService.ImportBundle skips corrupt named profiles without aborting subsequent bundle sections");
        }
        finally
        {
            LauncherProfileStore.OverrideStorePath = prevProfileOverride;
        }
    }

    private static void TestLb11ReplayMetadataCacheFlushRetryAndConcurrency(string root, Action<bool, string> check)
    {
        string? prevCache = ReplayMetadataCacheStore.OverrideCachePath;
        try
        {
            string cachePath = Path.Combine(root, "lb11-replay-cache.json");
            ReplayMetadataCacheStore.OverrideCachePath = cachePath;

            string dummyReplay = Path.Combine(root, "lb11-demo.w3g");
            File.WriteAllBytes(dummyReplay, Encoding.UTF8.GetBytes("Warcraft III recorded game"));
            var fi = new FileInfo(dummyReplay);
            var summary = new ReplaySummaryInfo
            {
                FilePath = fi.FullName,
                FileName = fi.Name,
                RoomName = "LB11 Room",
                MapName = "LB11 Map",
                VersionText = "1.27"
            };

            // Simulate transient write failure by occupying the destination path with a directory.
            Directory.CreateDirectory(cachePath);
            ReplayMetadataCacheStore.Put(fi, summary);
            ReplayMetadataCacheStore.FlushIfDirty(); // Must fail gracefully and preserve _dirty=true
            Directory.Delete(cachePath);

            // Second flush must succeed because _dirty was restored on failure.
            ReplayMetadataCacheStore.FlushIfDirty();
            bool flushedAfterRetry = File.Exists(cachePath);

            // Reload from disk to verify persistence.
            ReplayMetadataCacheStore.OverrideCachePath = cachePath;
            bool reloadedOk = ReplayMetadataCacheStore.TryGet(fi, out var loaded) &&
                              loaded != null &&
                              loaded.RoomName == "LB11 Room";

            // Parallel concurrent Put + FlushIfDirty stress test
            var tasks = Enumerable.Range(0, 6).Select(i => Task.Run(() =>
            {
                for (int j = 0; j < 10; j++)
                {
                    var localSummary = new ReplaySummaryInfo
                    {
                        FilePath = fi.FullName,
                        FileName = fi.Name,
                        RoomName = $"Concurrent-{i}-{j}",
                        MapName = "LB11 Map",
                        VersionText = "1.27"
                    };
                    ReplayMetadataCacheStore.Put(fi, localSummary);
                    ReplayMetadataCacheStore.FlushIfDirty();
                }
            })).ToArray();
            Task.WaitAll(tasks);
            using var parsedDoc = JsonDocument.Parse(File.ReadAllText(cachePath));
            bool validJsonAfterConcurrency = parsedDoc.RootElement.ValueKind == JsonValueKind.Object;

            check(flushedAfterRetry && reloadedOk && validJsonAfterConcurrency,
                "Round 27 LB-11 ReplayMetadataCacheStore retries after transient flush failure and serializes concurrent flushes");
        }
        finally
        {
            ReplayMetadataCacheStore.OverrideCachePath = prevCache;
        }
    }

    private static void TestLb12RpgIniReadLimitAndPruneProtectsNewlyCreated(string root, Action<bool, string> check)
    {
        // 1. Oversized dz_w3_plugin.ini (>8 MB) is rejected
        string oversizedGame = Path.Combine(root, "lb12-oversized-ini");
        Directory.CreateDirectory(oversizedGame);
        File.WriteAllBytes(RpgSaveStore.GetIniPath(oversizedGame), new byte[(8 * 1024 * 1024) + 64]);
        bool rejectedHugeIni = Rejects<InvalidDataException>(() => RpgSaveStore.LoadAll(oversizedGame));

        // 2. PruneOldAutoSnapshots preserves explicitly protected newly created snapshot even if its timestamp is backdated
        string backupDir = Path.Combine(root, "lb12-prune");
        Directory.CreateDirectory(backupDir);
        string oldA = Path.Combine(backupDir, RpgSaveAutoBackupWatcher.AutoSnapshotPrefix + "20261020_100000.zip");
        string oldB = Path.Combine(backupDir, RpgSaveAutoBackupWatcher.AutoSnapshotPrefix + "20261020_110000.zip");
        string backdatedNew = Path.Combine(backupDir, RpgSaveAutoBackupWatcher.AutoSnapshotPrefix + "20261001_000000.zip");
        File.WriteAllBytes(oldA, [1]);
        File.WriteAllBytes(oldB, [2]);
        File.WriteAllBytes(backdatedNew, [3]);
        File.SetLastWriteTimeUtc(oldA, new DateTime(2026, 10, 20, 10, 0, 0, DateTimeKind.Utc));
        File.SetLastWriteTimeUtc(oldB, new DateTime(2026, 10, 20, 11, 0, 0, DateTimeKind.Utc));
        File.SetLastWriteTimeUtc(backdatedNew, new DateTime(2026, 10, 1, 0, 0, 0, DateTimeKind.Utc));

        int removed = RpgSaveAutoBackupWatcher.PruneOldAutoSnapshots(backupDir, maxRetained: 2, protectFilePath: backdatedNew);
        bool protectedPreserved = removed == 1 && File.Exists(backdatedNew) && File.Exists(oldB) && !File.Exists(oldA);

        check(rejectedHugeIni && protectedPreserved,
            "Round 27 LB-12 RpgSaveStore enforces 8 MB INI read ceiling and PruneOldAutoSnapshots protects newly created snapshots against clock rollback");
    }

    private static void TestLb13StageMapAtomicityAndMapProfileSaveErrorTracking(string root, Action<bool, string> check)
    {
        // 1. ReplayAdvancedService.StageMapForReplay stages cleanly via temp + atomic move leaving no .tmp
        string gameDir = Path.Combine(root, "lb13-stage-game");
        string srcMapDir = Path.Combine(gameDir, "Maps", "Download");
        Directory.CreateDirectory(srcMapDir);
        File.WriteAllBytes(Path.Combine(srcMapDir, "Arena.w3x"), Encoding.UTF8.GetBytes("MAP_BYTES_LB13"));

        string staged = ReplayAdvancedService.StageMapForReplay(gameDir, @"Maps\Custom\Arena.w3x");
        string stagedDir = Path.GetDirectoryName(staged)!;
        bool stagedAtomically = File.Exists(staged) &&
                                File.ReadAllText(staged) == "MAP_BYTES_LB13" &&
                                !Directory.EnumerateFiles(stagedDir, "*.tmp").Any();

        // 2. MapUserProfileStore throws & rolls back in-memory mutations on persistence failures (P1 #13)
        string? prevProfile = MapUserProfileStore.OverrideStorePath;
        try
        {
            string blockedStore = Path.Combine(root, "lb13-blocked-store.json");
            MapUserProfileStore.OverrideStorePath = blockedStore;
            string mapA = Path.Combine(gameDir, "Maps", "Arena.w3x");
            string mapB = Path.Combine(gameDir, "Maps", "Blocked.w3x");
            MapUserProfileStore.SetFavorite(mapA, true);

            // Replace target path with a directory to force IOException/UnauthorizedAccessException on write.
            File.Delete(blockedStore);
            Directory.CreateDirectory(blockedStore);
            bool threwOnWrite = false;
            try
            {
                MapUserProfileStore.SetFavorite(mapB, true);
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
            {
                threwOnWrite = true;
            }
            bool rolledBackAndRecorded = threwOnWrite &&
                                         !MapUserProfileStore.IsFavorite(mapB) &&
                                         MapUserProfileStore.IsFavorite(mapA) &&
                                         !string.IsNullOrWhiteSpace(MapUserProfileStore.LastSaveError);

            Directory.Delete(blockedStore);
            MapUserProfileStore.SetFavorite(mapB, true);
            bool recoveredOk = MapUserProfileStore.IsFavorite(mapB) &&
                               MapUserProfileStore.LastSaveError == null &&
                               File.Exists(blockedStore);

            check(stagedAtomically && rolledBackAndRecorded && recoveredOk,
                "Round 27 LB-13 StageMapForReplay stages maps atomically and MapUserProfileStore throws & rolls back persistence failures");
        }
        finally
        {
            MapUserProfileStore.OverrideStorePath = prevProfile;
        }
    }

    private static void TestVr03FolderHashExtendedPrefixesAndDriveRoot(Action<bool, string> check)
    {
        string hStd = SodaFatRuntime.ComputeFolderHash(@"C:\Games\WC3");
        string hExt = SodaFatRuntime.ComputeFolderHash(@"\\?\C:\Games\WC3");
        string hExtSlash = SodaFatRuntime.ComputeFolderHash(@"\\?\C:\Games\WC3\");
        string hUnc = SodaFatRuntime.ComputeFolderHash(@"\\server\share\WC3\");
        string hExtUnc = SodaFatRuntime.ComputeFolderHash(@"\\?\UNC\server\share\WC3\");
        string hRoot = SodaFatRuntime.ComputeFolderHash(@"C:\");
        string hExtRoot = SodaFatRuntime.ComputeFolderHash(@"\\?\C:\");
        string normRoot = SodaFatRuntime.NormalizeGameBasePath(@"C:\");

        check(hStd == hExt && hStd == hExtSlash &&
              hUnc == hExtUnc &&
              hRoot == hExtRoot &&
              normRoot == @"C:\",
            "Round 27 VR-03 SodaFatRuntime strips \\\\?\\ and \\\\?\\UNC\\ prefixes and preserves drive root slash in folder hashes");
    }

    private static void TestVr05Sfz1FailClosedValidation(Action<bool, string> check)
    {
        // Truncated SFZ1 header (<12 bytes)
        byte[] truncated = [(byte)'S', (byte)'F', (byte)'Z', (byte)'1', 1, 0, 0, 0];

        // Zero rawSize SFZ1 header
        byte[] zeroSize = new byte[16];
        zeroSize[0] = (byte)'S'; zeroSize[1] = (byte)'F'; zeroSize[2] = (byte)'Z'; zeroSize[3] = (byte)'1';
        BinaryPrimitives.WriteUInt32LittleEndian(zeroSize.AsSpan(4, 4), 0u);

        // Oversized rawSize SFZ1 header (>64 MiB)
        byte[] oversized = new byte[16];
        oversized[0] = (byte)'S'; oversized[1] = (byte)'F'; oversized[2] = (byte)'Z'; oversized[3] = (byte)'1';
        BinaryPrimitives.WriteUInt32LittleEndian(oversized.AsSpan(4, 4), 100u * 1024u * 1024u);

        // Non-SFZ1 raw payload remains untouched
        byte[] plainPayload = Encoding.ASCII.GetBytes("MZ-RAW-PAYLOAD");

        bool failClosed = Rejects<InvalidDataException>(() => SodaFatRuntime.UnpackResourcePayload(truncated)) &&
                          Rejects<InvalidDataException>(() => SodaFatRuntime.UnpackResourcePayload(zeroSize)) &&
                          Rejects<InvalidDataException>(() => SodaFatRuntime.UnpackResourcePayload(oversized)) &&
                          !SodaFatRuntime.TryParseSfz1Header(zeroSize, out _, out _) &&
                          SodaFatRuntime.UnpackResourcePayload(plainPayload).SequenceEqual(plainPayload);

        check(failClosed,
            "Round 27 VR-05 SodaFatRuntime fails closed with InvalidDataException on truncated, zero-size, or oversized SFZ1 headers instead of writing raw compressed bytes");
    }

    private static void TestVr06ChatKeyStrictParityWithNative(Action<bool, string> check)
    {
        bool rejectsInvalid =
            Rejects<InvalidDataException>(() => ChatKey.Parse("F01")) &&
            Rejects<InvalidDataException>(() => ChatKey.Parse("Ctrl+F09")) &&
            Rejects<InvalidDataException>(() => ChatKey.Parse("F+1")) &&
            Rejects<InvalidDataException>(() => ChatKey.Parse("F00")) &&
            Rejects<InvalidDataException>(() => ChatKey.Parse("Ctrl+Ctrl+F1")) &&
            Rejects<InvalidDataException>(() => ChatKey.Parse("Alt+alt+Q")) &&
            Rejects<InvalidDataException>(() => ChatKey.Parse("F1+Ctrl")) &&
            Rejects<InvalidDataException>(() => ChatKey.Parse("Q+Alt")) &&
            Rejects<InvalidDataException>(() => ChatKey.Parse("Ctrl++F1")) &&
            Rejects<InvalidDataException>(() => ChatKey.Parse(""));

        bool acceptsValid =
            ChatKey.Parse("Ctrl+Shift+F12") == new ChatKey(6, 0x7B) &&
            ChatKey.Parse("Alt+Q") == new ChatKey(1, 'Q') &&
            ChatKey.Parse("Win+F1") == new ChatKey(8, 0x70) &&
            ChatKey.Parse("Enter") == new ChatKey(0, 0x0D) &&
            ChatKey.Parse("Escape") == new ChatKey(0, 0x1B) &&
            ChatKey.Parse("Space") == new ChatKey(0, 0x20);

        check(rejectsInvalid && acceptsValid,
            "Round 27 VR-06 ChatKey.Parse aligns strictly with native HotSettingsKeys by rejecting leading-zero F keys, duplicate modifiers, and trailing modifiers");
    }

    private static bool Rejects<TException>(Action action) where TException : Exception
    {
        try
        {
            action();
            return false;
        }
        catch (TException)
        {
            return true;
        }
        catch
        {
            return false;
        }
    }

    private static void Pump(Task task)
    {
        while (!task.IsCompleted)
        {
            var frame = new System.Windows.Threading.DispatcherFrame();
            var timer = new System.Windows.Threading.DispatcherTimer(
                TimeSpan.FromMilliseconds(10),
                System.Windows.Threading.DispatcherPriority.Background,
                (_, _) => frame.Continue = false,
                System.Windows.Threading.Dispatcher.CurrentDispatcher);
            System.Windows.Threading.Dispatcher.PushFrame(frame);
            timer.Stop();
        }
        task.GetAwaiter().GetResult();
    }

    private sealed class InMemoryConfigService(AppConfig initial) : IConfigService
    {
        public AppConfig Current { get; private set; } = initial.Copy();
        public Task<AppConfig> LoadConfigAsync() => Task.FromResult(Current.Copy());
        public Task SaveConfigAsync(AppConfig config) { Current = config.Copy(); return Task.CompletedTask; }
        public Task<AppConfig> GetDefaultConfigAsync() => Task.FromResult(ConfigValidator.GetDefaultConfig());
        public Task<bool> ValidateConfigAsync(AppConfig config) => Task.FromResult(true);
    }

    private sealed class GatedMemoryConfigService(AppConfig initial) : IConfigService
    {
        public AppConfig Current { get; private set; } = initial.Copy();
        public int Saves { get; private set; }
        public TaskCompletionSource SaveEnteredGate { get; private set; } = new(TaskCreationOptions.RunContinuationsAsynchronously);
        private TaskCompletionSource? _releaseGate;
        private int _armed;

        public void ArmGateForNextSave()
        {
            SaveEnteredGate = new(TaskCreationOptions.RunContinuationsAsynchronously);
            System.Threading.Volatile.Write(ref _releaseGate, new(TaskCreationOptions.RunContinuationsAsynchronously));
            System.Threading.Interlocked.Exchange(ref _armed, 1);
        }

        public void ReleaseGate() =>
            System.Threading.Interlocked.Exchange(ref _releaseGate, null)?.TrySetResult();

        public Task<AppConfig> LoadConfigAsync() => Task.FromResult(Current.Copy());

        public async Task SaveConfigAsync(AppConfig config)
        {
            if (System.Threading.Interlocked.Exchange(ref _armed, 0) == 1)
            {
                var gate = System.Threading.Volatile.Read(ref _releaseGate);
                if (gate != null)
                {
                    SaveEnteredGate.TrySetResult();
                    await gate.Task;
                }
            }
            Current = config.Copy();
            Saves++;
        }

        public Task<AppConfig> GetDefaultConfigAsync() => Task.FromResult(ConfigValidator.GetDefaultConfig());
        public Task<bool> ValidateConfigAsync(AppConfig config) => Task.FromResult(true);
    }

    private sealed class DummyVpn : IRadminService
    {
        public Task<RadminStatus> GetStatusAsync() => Task.FromResult(new RadminStatus());
        public Task StartAsync() => Task.CompletedTask;
        public Task StopAsync() => Task.CompletedTask;
    }

    private sealed class RecordingWarcraft(string basePath) : IWarcraftService
    {
        public int RegistryUpdateCount { get; private set; }
        public string? LastRegistryName { get; private set; }
        public void ResetCounts() { RegistryUpdateCount = 0; LastRegistryName = null; }
        public Task<string> GetInstallPathAsync() => Task.FromResult(basePath);
        public Task UpdateEverConfigAsync(string a, string b, string? c = null) => Task.CompletedTask;
        public Task UpdateRegistryAsync(string a, string b)
        {
            RegistryUpdateCount++;
            LastRegistryName = b;
            return Task.CompletedTask;
        }
        public Task StartProcessAsync(string a, string b, string c) => Task.CompletedTask;
        public Task RestoreConfigAsync(string a) => Task.CompletedTask;
        public Task CopyFontFilesAsync(string a, string b, string c) => Task.CompletedTask;
    }

    private sealed class QuietLogger : ILogger
    {
        public void LogInformation(string message) { }
        public void LogWarning(string message) { }
        public void LogError(string message, Exception? exception = null) { }
        public void LogDebug(string message) { }
    }
}
