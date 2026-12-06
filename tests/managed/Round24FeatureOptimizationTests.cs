using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Net;
using System.Net.Sockets;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;
using war3launcherWPF;
using war3launcherWPF.Config;
using war3launcherWPF.Services;
using war3launcherWPF.ViewModels;

internal static class Round24FeatureOptimizationTests
{
    public static void Run(string fixture, Action<bool, string> check)
    {
        string root = Path.Combine(fixture, "round24-features-optimizations");
        Directory.CreateDirectory(root);

        var prevSync = SynchronizationContext.Current;
        SynchronizationContext.SetSynchronizationContext(
            new DispatcherSynchronizationContext(Dispatcher.CurrentDispatcher));
        try
        {
            TestF1CrashLogAnalyzerAndUi(root, check);
            TestF2MapCleanerServiceAndWindow(root, check);
            TestF3RpgSaveDiffAndAutoBackupWatcher(root, check);
            TestF4ReplayMapStageSmartRenameAndChatFilter(root, check);
            TestF5War3OptionsQuickPresetsAndOptExpander(check);
            TestF6ProfileMigrationBundleAndCrossDriveRemap(root, check);
            TestO1O2ListVirtualizationSortingAndPreviewCache(root, check);
            TestO3LanPeerLatencyProbe(check);
            TestO5InstallerDiskSpaceAndModeSummary(root, check);
            TestRound24QuickSearchKeywords(check);
        }
        finally
        {
            SynchronizationContext.SetSynchronizationContext(prevSync);
        }
    }

    private static void TestF1CrashLogAnalyzerAndUi(string root, Action<bool, string> check)
    {
        string gameDir = Path.Combine(root, "f1-crash");
        string logsDir = Path.Combine(gameDir, "Logs");
        string errorsDir = Path.Combine(gameDir, "Errors");
        Directory.CreateDirectory(logsDir);
        Directory.CreateDirectory(errorsDir);

        string jassCrash = Path.Combine(logsDir, "Crash-20261115-120000.log");
        File.WriteAllText(jassCrash,
            "例外代碼：0xC00000FD — STACK_OVERFLOW\r\n" +
            "例外位址：Game.dll+0x3A12F0\r\n" +
            "目前地圖：Maps\\Download\\守衛劍閣v1.28.w3x\r\n" +
            "當前函式：Trig_DamageLoop_Actions\r\n",
            Encoding.UTF8);
        File.SetLastWriteTimeUtc(jassCrash, DateTime.UtcNow.AddMinutes(-1));

        string oomErr = Path.Combine(errorsDir, "2026-11-15 11.30.00 Error.txt");
        File.WriteAllText(oomErr,
            "Exception: 0xC0000005 (ACCESS_VIOLATION)\r\n" +
            "Not enough storage is available to process this command.\r\n" +
            "Process 1234 in module Storm.dll\r\n",
            Encoding.UTF8);
        File.SetLastWriteTimeUtc(oomErr, DateTime.UtcNow.AddMinutes(-5));

        string assetErr = Path.Combine(errorsDir, "2026-11-15 10.00.00 Error.txt");
        File.WriteAllText(assetErr,
            "Exception: 0xC0000005\r\nFailed to load corrupt model Units\\Hero\\Boss.mdx in Storm.dll\r\n",
            Encoding.UTF8);
        File.SetLastWriteTimeUtc(assetErr, DateTime.UtcNow.AddMinutes(-10));

        var scanned = CrashLogAnalyzerService.ScanCrashLogs(gameDir);
        check(scanned.Count == 3, "F1: ScanCrashLogs discovers Logs\\Crash-*.log and Errors\\*.txt sorted newest-first.");
        check(scanned[0].PlainDiagnosisTitle.Contains("堆疊溢位") && scanned[0].JassLocation.Contains("Trig_DamageLoop_Actions"),
            "F1: Stack overflow crash log classifies JASS trigger recursion and extracts function name.");
        check(scanned[1].PlainDiagnosisTitle.Contains("記憶體耗盡"),
            "F1: Out-of-memory error text classifies 32-bit OOM root cause.");
        check(scanned[2].PlainDiagnosisTitle.Contains("Boss.mdx"),
            "F1: Corrupt MDX/BLP asset failure identifies offending asset path.");

        string clipSummary = CrashLogAnalyzerService.FormatClipboardSummary(scanned[0]);
        check(clipSummary.Contains("守衛劍閣") && clipSummary.Contains("Trig_DamageLoop_Actions"),
            "F1: FormatClipboardSummary formats human-readable diagnostic summary.");

        var advPage = new AdvancedSettingsPage(gameDir);
        var combo = (ComboBox)advPage.FindName("crashLogComboBox");
        check(combo != null && combo.Items.Count == 3, "F1: AdvancedSettingsPage populates crash diagnostic selector.");

        int deleted = CrashLogAnalyzerService.CleanupOldCrashLogs(gameDir, keepNewestCount: 1);
        check(deleted == 2 && CrashLogAnalyzerService.ScanCrashLogs(gameDir).Count == 1,
            "F1: CleanupOldCrashLogs removes older crash logs while keeping newest 1.");
    }

    private static void TestF2MapCleanerServiceAndWindow(string root, Action<bool, string> check)
    {
        string gameDir = Path.Combine(root, "f2-mapclean");
        string mapsDir = Path.Combine(gameDir, "Maps");
        string dlDir = Path.Combine(mapsDir, "Download");
        string rpgDir = Path.Combine(mapsDir, "RPG");
        Directory.CreateDirectory(dlDir);
        Directory.CreateDirectory(rpgDir);

        byte[] mapPayloadA = Encoding.ASCII.GetBytes("HM3W-EXACT-DUP-PAYLOAD-1234567890");
        string canonicalA = Path.Combine(rpgDir, "神之墓地v3.0.w3x");
        string dupCopyA = Path.Combine(dlDir, "神之墓地v3.0 (1).w3x");
        File.WriteAllBytes(canonicalA, mapPayloadA);
        File.WriteAllBytes(dupCopyA, mapPayloadA);

        string olderVer = Path.Combine(rpgDir, "神之墓地v2.4b.w3x");
        string olderFav = Path.Combine(rpgDir, "神之墓地v1.9.w3x");
        File.WriteAllBytes(olderVer, Encoding.ASCII.GetBytes("HM3W-OLD-2.4B"));
        File.WriteAllBytes(olderFav, Encoding.ASCII.GetBytes("HM3W-OLD-1.9-FAVORITE"));

        string orphanSebak = Path.Combine(dlDir, "DeletedMap.w3x.20261101_120000.sebak");
        string liveMap = Path.Combine(dlDir, "ActiveMap.w3x");
        string liveSebak = Path.Combine(dlDir, "ActiveMap.w3x.sebak");
        File.WriteAllBytes(orphanSebak, Encoding.ASCII.GetBytes("ORPHAN-SEBAK"));
        File.WriteAllBytes(liveMap, Encoding.ASCII.GetBytes("LIVE-MAP"));
        File.WriteAllBytes(liveSebak, Encoding.ASCII.GetBytes("LIVE-SEBAK"));

        var scan = MapCleanerService.ScanMapsDirectory(mapsDir,
            p => string.Equals(Path.GetFullPath(p), Path.GetFullPath(olderFav), StringComparison.OrdinalIgnoreCase));

        check(scan.ExactDuplicateCount == 1 && scan.Candidates.Any(c => c.Kind == MapCleanupKind.ExactDuplicate && c.FilePath == dupCopyA),
            "F2: SHA-256 duplicate detector marks Download (1) copy while keeping curated RPG folder copy.");
        check(scan.OlderVersionCount == 2 &&
              scan.Candidates.Single(c => c.FilePath == olderVer).IsSelected == false &&
              scan.Candidates.Single(c => c.FilePath == olderFav).IsFavorite,
            "F2: Semantic version parser groups series versions, leaves older versions unchecked by default, and flags favorites.");
        check(scan.OrphanedBackupCount == 1 && scan.Candidates.Any(c => c.Kind == MapCleanupKind.OrphanedBackup && c.FilePath == orphanSebak),
            "F2: Orphaned .sebak detector flags only backups whose parent map no longer exists.");

        var toQuarantine = scan.Candidates.Where(c => c.Kind is MapCleanupKind.ExactDuplicate or MapCleanupKind.OrphanedBackup).ToList();
        var (processed, freedBytes, backupDir) = MapCleanerService.ExecuteCleanup(toQuarantine, gameDir, moveToBackupQuarantine: true);
        check(processed == 2 && freedBytes > 0 && !string.IsNullOrEmpty(backupDir) && Directory.Exists(backupDir!),
            "F2: ExecuteCleanup safely moves selected candidates into Backups\\CleanedMaps quarantine.");
        check(!File.Exists(dupCopyA) && File.Exists(canonicalA) && File.Exists(liveSebak),
            "F2: Canonical map and non-orphaned .sebak remain untouched.");

        var cleanerWin = new MapCleanerWindow(gameDir);
        check(cleanerWin.Title.Contains("瘦身"), "F2: MapCleanerWindow constructs cleanly with Theme resources.");
    }

    private static void TestF3RpgSaveDiffAndAutoBackupWatcher(string root, Action<bool, string> check)
    {
        string gameDir = Path.Combine(root, "f3-rpgsave");
        Directory.CreateDirectory(gameDir);

        RpgSaveStore.SetIniValue(gameDir, "SSV-0-Gold", "1000");
        RpgSaveStore.SetIniValue(gameDir, "SSV-0-OldItem", "Sword");
        string saveFile = Path.Combine(RpgSaveStore.GetSaveFolderPath(gameDir), "HeroA", "progress.txt");
        Directory.CreateDirectory(Path.GetDirectoryName(saveFile)!);
        File.WriteAllText(saveFile, "Stage=1", Encoding.UTF8);

        string manualSnap = RpgSaveStore.CreateSnapshotZip(gameDir);
        check(File.Exists(manualSnap), "F3: Baseline manual RPG snapshot zip created.");

        // Mutate current state: modify Gold, remove OldItem, add NewSkill, modify local Save file
        RpgSaveStore.SetIniValue(gameDir, "SSV-0-Gold", "9999");
        RpgSaveStore.DeleteIniKey(gameDir, "SSV-0-OldItem");
        RpgSaveStore.SetIniValue(gameDir, "SSV-0-NewSkill", "Fireball");
        File.WriteAllText(saveFile, "Stage=2", Encoding.UTF8);

        var diff = RpgSaveSnapshotDiffService.CompareSnapshotWithCurrent(gameDir, manualSnap);
        check(diff.AddedCount == 1 && diff.RemovedCount == 1 && diff.ModifiedCount == 2,
            $"F3: Snapshot diff accurately detects +1 added, -1 removed, and 2 modified entries (got +{diff.AddedCount}/-{diff.RemovedCount}/~{diff.ModifiedCount}).");

        // Rolling auto-backup watcher retention (keep max 3 AutoRpgSave-*.zip without touching manual RpgSave-*.zip)
        using (var watcher = new RpgSaveAutoBackupWatcher(gameDir, maxRetainedAutoSnapshots: 3, debounceMs: 150))
        {
            for (int i = 1; i <= 5; i++)
            {
                RpgSaveStore.SetIniValue(gameDir, "SSV-0-Wave", i.ToString());
                string? autoZip = watcher.TryCaptureRollingSnapshot();
                check(!string.IsNullOrEmpty(autoZip) && File.Exists(autoZip!), $"F3: Rolling auto-backup #{i} captured on state change.");
                Thread.Sleep(15);
            }
            // Unchanged fingerprint should not create duplicate snapshot
            check(watcher.TryCaptureRollingSnapshot() == null, "F3: Identical state fingerprint skips redundant auto-backup.");
        }

        var allSnaps = RpgSaveSnapshotDiffService.ListSnapshots(gameDir);
        int autoCount = allSnaps.Count(f => f.Name.StartsWith(RpgSaveAutoBackupWatcher.AutoSnapshotPrefix, StringComparison.OrdinalIgnoreCase));
        check(autoCount == 3 && File.Exists(manualSnap),
            "F3: Rolling retention trims AutoRpgSave-*.zip to 3 while preserving manual RpgSave-*.zip.");
    }

    private static void TestF4ReplayMapStageSmartRenameAndChatFilter(string root, Action<bool, string> check)
    {
        string gameDir = Path.Combine(root, "f4-replay");
        string altMapDir = Path.Combine(gameDir, "Maps", "MyCollection");
        string replayDir = Path.Combine(gameDir, "Replay");
        Directory.CreateDirectory(altMapDir);
        Directory.CreateDirectory(replayDir);

        string altMapPath = Path.Combine(altMapDir, "EchoIsles_Fix.w3x");
        File.WriteAllBytes(altMapPath, Encoding.ASCII.GetBytes("HM3W-ECHO-ISLES"));

        string expectedRel = @"Maps\Download\EchoIsles_Fix.w3x";
        var availBefore = ReplayAdvancedService.CheckMapAvailability(gameDir, expectedRel);
        check(availBefore.Status == ReplayMapStatusKind.FoundElsewhereInMaps && availBefore.CanAutoStage,
            "F4: CheckMapAvailability finds same-named map in alternate Maps subfolder.");

        string stagedPath = ReplayAdvancedService.StageMapForReplay(gameDir, expectedRel);
        var availAfter = ReplayAdvancedService.CheckMapAvailability(gameDir, expectedRel);
        check(File.Exists(stagedPath) && availAfter.Status == ReplayMapStatusKind.PresentExact,
            "F4: StageMapForReplay copies map to exact replay path so Warcraft III can play replay.");

        check(ReplayAdvancedService.CheckMapAvailability(gameDir, @"..\..\Windows\System32\cmd.exe").Status == ReplayMapStatusKind.UnknownMapPath,
            "F4: Path traversal in replay map path is rejected.");

        // Smart rename skipping LastReplay.w3g
        string lastRep = Path.Combine(replayDir, "LastReplay.w3g");
        string rawRep = Path.Combine(replayDir, "AutoSave001.w3g");
        File.WriteAllBytes(lastRep, new byte[] { 1, 2, 3 });
        File.WriteAllBytes(rawRep, new byte[] { 4, 5, 6 });

        var summaries = new[]
        {
            new ReplaySummaryInfo
            {
                FilePath = lastRep,
                FileName = "LastReplay.w3g",
                MapName = "|cffffcc00仙之俠道|r",
                DurationMs = 1800_000,
                LastWriteTime = new DateTime(2026, 11, 15, 16, 30, 0),
                Players = [new ReplayPlayerInfo { Name = "HostLeo", IsHost = true }]
            },
            new ReplaySummaryInfo
            {
                FilePath = rawRep,
                FileName = "AutoSave001.w3g",
                MapName = "|cffffcc00仙之俠道|r",
                DurationMs = 1800_000,
                LastWriteTime = new DateTime(2026, 11, 15, 16, 30, 0),
                Players = [new ReplayPlayerInfo { Name = "HostLeo", IsHost = true }]
            }
        };

        var (renamed, skipped) = ReplayAdvancedService.BatchSmartRenameReplays(summaries);
        check(renamed == 1 && skipped == 1 && File.Exists(lastRep) && !File.Exists(rawRep),
            "F4: BatchSmartRenameReplays renames archived replay with date/map/host/duration and preserves LastReplay.w3g.");

        var chats = new List<ReplayChatEntry>
        {
            new() { TimeMs = 12_000, Sender = "P1", Channel = "全體", Message = "大家好" },
            new() { TimeMs = 25_000, Sender = "P1", Channel = "全體", Message = "-random" },
            new() { TimeMs = 70_000, Sender = "P2", Channel = "盟友", Message = "vip88888" }
        };
        var onlyCmds = ReplayAdvancedService.FilterChatMessages(chats, null, commandsAndCodesOnly: true);
        check(onlyCmds.Count == 2 && onlyCmds.All(c => c.Message != "大家好"),
            "F4: FilterChatMessages isolates slash/dash commands and secret hero/VIP codes.");
    }

    private static void TestF5War3OptionsQuickPresetsAndOptExpander(Action<bool, string> check)
    {
        string tempRegKey = @"Software\WC3-RegressionTests\Round24Options-" + Guid.NewGuid().ToString("N");
        try
        {
            var panel = new War3OptionsPanel(tempRegKey)
            {
                ExcludedNames = "maxfps,refreshrate,autosaveReplay,healthbars,herobar,multiboardon"
            };
            panel.Reload();

            panel.ApplyQuickPreset("RpgLowMem");
            check(panel.Options.Single(o => o.Name == "particles").Value == 0 &&
                  panel.Options.Single(o => o.Name == "lights").Value == 0 &&
                  panel.Options.Single(o => o.Name == "unitshadows").Value == 0 &&
                  ((Button)panel.FindName("saveButton")).IsEnabled,
                "F5: RpgLowMem preset stages low-memory video settings and enables Save.");

            // Verify Registry was NOT mutated before clicking Save
            using (var checkReg = Microsoft.Win32.Registry.CurrentUser.OpenSubKey(tempRegKey))
            {
                check(checkReg == null, "F5: Applying quick preset does not write Registry before user clicks Save.");
            }

            panel.ApplyQuickPreset("ToggleMute");
            check(panel.Options.Single(o => o.Name == "sfx").Value == 0 &&
                  panel.Options.Single(o => o.Name == "music").Value == 0,
                "F5: ToggleMute preset stages muted audio flags.");

            panel.ApplyQuickPreset("HighQuality");
            check(panel.Options.Single(o => o.Name == "particles").Value == 2 &&
                  panel.Options.Single(o => o.Name == "unitshadows").Value == 1,
                "F5: HighQuality preset restores max quality flags.");

            var roPanel = new War3OptionsPanel(tempRegKey) { IncludedNames = "maxfps,refreshrate", BaseValuesOnly = true };
            check(((WrapPanel)roPanel.FindName("presetPanel")).Visibility == Visibility.Collapsed,
                "F5: Read-only/scoped War3OptionsPanel hides quick preset bar.");

            var optPage = new GameOptimizationPage();
            var expander = optPage.FindName("nativeWar3OptionsExpander") as Expander;
            check(expander != null && !expander.IsExpanded,
                "F5: GameOptimizationPage embeds collapsible native War3OptionsPanel expander.");
        }
        finally
        {
            Microsoft.Win32.Registry.CurrentUser.DeleteSubKeyTree(tempRegKey, throwOnMissingSubKey: false);
        }
    }

    private static void TestF6ProfileMigrationBundleAndCrossDriveRemap(string root, Action<bool, string> check)
    {
        string prevLauncherStore = LauncherProfileStore.OverrideStorePath ?? string.Empty;
        string prevMapStore = MapUserProfileStore.OverrideStorePath ?? string.Empty;
        string prevModStore = ModProfileStore.OverrideStorePath ?? string.Empty;

        try
        {
            string srcStoreDir = Path.Combine(root, "f6-src-stores");
            string dstStoreDir = Path.Combine(root, "f6-dst-stores");
            Directory.CreateDirectory(srcStoreDir);
            Directory.CreateDirectory(dstStoreDir);

            string srcGame = Path.Combine(root, "f6-src-game");
            string dstGame = Path.Combine(root, "f6-dst-game");
            Directory.CreateDirectory(Path.Combine(srcGame, "Maps", "RPG"));
            Directory.CreateDirectory(Path.Combine(dstGame, "Maps", "RPG"));

            LauncherProfileStore.OverrideStorePath = Path.Combine(srcStoreDir, "LauncherProfiles.v1.json");
            MapUserProfileStore.OverrideStorePath = Path.Combine(srcStoreDir, "MapProfiles.v1.json");
            ModProfileStore.OverrideStorePath = Path.Combine(srcStoreDir, "ModProfiles.v1.json");

            var srcCfg = ConfigValidator.GetDefaultConfig();
            srcCfg.Name = "MigratedHero";
            srcCfg.AutoBackupRpgSaves = true;
            File.WriteAllText(Path.Combine(srcGame, "config.json"), ConfigurationJson.Serialize(srcCfg), Encoding.UTF8);

            LauncherProfileStore.SaveProfile("RPG專注方案", srcCfg);
            string srcMapFile = Path.Combine(srcGame, "Maps", "RPG", "世界RPG_v1.0.w3x");
            MapUserProfileStore.ToggleFavorite(srcMapFile);
            MapUserProfileStore.SetLaunchPreset(srcMapFile, FeatureScenarioPreset.SoloFull);
            MapUserProfileStore.SetMapNote(srcMapFile, "-load ABCDEF123");

            Directory.CreateDirectory(Path.Combine(srcGame, "Extensions"));
            File.WriteAllBytes(Path.Combine(srcGame, "Extensions", "HDPack.mpq"), new byte[] { 1, 2, 3 });
            ModProfileStore.SaveProfile("高清組合", srcGame);
            RpgSaveStore.SetIniValue(srcGame, "SSV-0-Rank", "SSR");

            string bundleZip = Path.Combine(root, "test-bundle.wc3profile.zip");
            var exportedManifest = ProfileMigrationService.ExportBundle(srcGame, bundleZip);
            check(exportedManifest.HasLauncherConfig && exportedManifest.NamedProfileCount == 1 &&
                  exportedManifest.MapFavoriteCount == 1 && exportedManifest.MapNoteCount == 1 &&
                  exportedManifest.ModProfileCount == 1 && exportedManifest.HasRpgSaves,
                "F6: ExportBundle packages config, named profiles, map notes/favorites, mod profiles, and RPG saves.");

            var inspected = ProfileMigrationService.InspectBundle(bundleZip);
            check(inspected.NamedProfileCount == 1 && inspected.MapNoteCount == 1,
                "F6: InspectBundle reads manifest accurately.");

            // Switch stores to clean destination machine paths & pre-create an existing config.json to verify backup
            LauncherProfileStore.OverrideStorePath = Path.Combine(dstStoreDir, "LauncherProfiles.v1.json");
            MapUserProfileStore.OverrideStorePath = Path.Combine(dstStoreDir, "MapProfiles.v1.json");
            ModProfileStore.OverrideStorePath = Path.Combine(dstStoreDir, "ModProfiles.v1.json");
            File.WriteAllText(Path.Combine(dstGame, "config.json"), ConfigurationJson.Serialize(ConfigValidator.GetDefaultConfig()), Encoding.UTF8);

            var (restored, backupDir) = ProfileMigrationService.ImportBundle(bundleZip, dstGame, new ProfileImportOptions());
            string dstMapFile = Path.Combine(dstGame, "Maps", "RPG", "世界RPG_v1.0.w3x");
            check(restored.Count == 5 && !string.IsNullOrEmpty(backupDir) && Directory.Exists(backupDir!),
                "F6: ImportBundle restores all 5 sections and backs up pre-existing config.json.");
            check(MapUserProfileStore.IsFavorite(dstMapFile) &&
                  MapUserProfileStore.GetLaunchPreset(dstMapFile) == FeatureScenarioPreset.SoloFull &&
                  MapUserProfileStore.GetMapNote(dstMapFile) == "-load ABCDEF123",
                "F6: Cross-directory map path remapping preserves favorites, launch presets, and secret code notes.");
            check(LauncherProfileStore.ListProfileNames().Contains("RPG專注方案") &&
                  ModProfileStore.ListProfiles().Any(p => p.Name == "高清組合"),
                "F6: Named launcher profiles and Mod profiles merge cleanly on destination.");

            string crossDrive = ProfileMigrationService.RemapMapPathToTargetBase(
                @"E:\OldGames\Warcraft III\Maps\Download\Hero.w3x",
                @"E:\OldGames\Warcraft III",
                @"D:\WC3New");
            check(string.Equals(crossDrive, @"D:\WC3New\Maps\Download\Hero.w3x", StringComparison.OrdinalIgnoreCase),
                "F6: RemapMapPathToTargetBase remaps cross-drive Maps subpath.");

            // Zip-Slip rejection test
            string evilZip = Path.Combine(root, "evil.wc3profile.zip");
            using (var fs = File.Create(evilZip))
            using (var za = new ZipArchive(fs, ZipArchiveMode.Create))
            {
                var e = za.CreateEntry("../outside.txt");
                using var w = new StreamWriter(e.Open());
                w.Write("boom");
            }
            bool rejectedEvil = false;
            try { ProfileMigrationService.InspectBundle(evilZip); }
            catch (InvalidDataException) { rejectedEvil = true; }
            check(rejectedEvil, "F6: Malicious Zip-Slip entry in .wc3profile.zip is rejected.");
        }
        finally
        {
            LauncherProfileStore.OverrideStorePath = string.IsNullOrEmpty(prevLauncherStore) ? null : prevLauncherStore;
            MapUserProfileStore.OverrideStorePath = string.IsNullOrEmpty(prevMapStore) ? null : prevMapStore;
            ModProfileStore.OverrideStorePath = string.IsNullOrEmpty(prevModStore) ? null : prevModStore;
        }
    }

    private static void TestO1O2ListVirtualizationSortingAndPreviewCache(string root, Action<bool, string> check)
    {
        var replayPage = new ReplayManagerPage();
        var replayLv = (ListView)replayPage.FindName("replayListView");
        check(VirtualizingPanel.GetIsVirtualizing(replayLv) && ScrollViewer.GetCanContentScroll(replayLv),
            "O1: ReplayManagerPage ListView enables recycling UI virtualization and content scrolling.");

        var rpgPage = new RpgSaveManagerPage();
        var rpgLv = (ListView)rpgPage.FindName("saveListView");
        check(VirtualizingPanel.GetIsVirtualizing(rpgLv) && ScrollViewer.GetCanContentScroll(rpgLv),
            "O1: RpgSaveManagerPage ListView enables recycling UI virtualization and content scrolling.");

        var modsPage = new ModsViewer();
        var modsLv = (ListView)modsPage.FindName("listView1");
        check(VirtualizingPanel.GetIsVirtualizing(modsLv) && ScrollViewer.GetCanContentScroll(modsLv),
            "O1: ModsViewer ListView enables recycling UI virtualization and content scrolling.");

        string shotGame = Path.Combine(root, "o1-shots");
        string shotsDir = Path.Combine(shotGame, "Screenshots");
        Directory.CreateDirectory(shotsDir);

        // Create 28 tiny valid 2x2 uncompressed 24-bit TGA files to test bounded 24-entry LRU preview cache
        byte[] tgaHeaderAndPixels = new byte[18 + 12];
        tgaHeaderAndPixels[2] = 2; // uncompressed true-color
        tgaHeaderAndPixels[12] = 2; // width = 2
        tgaHeaderAndPixels[14] = 2; // height = 2
        tgaHeaderAndPixels[16] = 24; // 24 bpp
        for (int i = 0; i < 28; i++)
        {
            tgaHeaderAndPixels[18] = (byte)i;
            File.WriteAllBytes(Path.Combine(shotsDir, $"Shot_{i:D2}.tga"), tgaHeaderAndPixels);
        }

        using var shotPage = new ScreenshotManagerPage { BasePathOverride = shotGame };
        var shotLv = (ListView)shotPage.FindName("shotListView");
        check(VirtualizingPanel.GetIsVirtualizing(shotLv) && ScrollViewer.GetCanContentScroll(shotLv),
            "O1: ScreenshotManagerPage ListView enables recycling UI virtualization and content scrolling.");

        var detailTitle = (TextBlock)shotPage.FindName("shotDetailTitleText");
        var detailDim = (TextBlock)shotPage.FindName("shotDetailDimText");
        PumpAsync(() => shotPage.RefreshScreenshotsAsync());
        for (int i = 0; i < 28; i++)
        {
            shotLv.SelectedIndex = i;
            var expectedName = ((ScreenshotItemInfo)shotLv.SelectedItem).FileName;
            WaitUntil(() =>
                string.Equals(detailTitle.Text, expectedName, StringComparison.Ordinal) &&
                detailDim.Text.StartsWith("預覽尺寸：", StringComparison.Ordinal), 2500);
        }
        check(shotPage.PreviewCacheCount == 24 &&
              detailDim.Text.StartsWith("預覽尺寸：", StringComparison.Ordinal),
            $"O1: ScreenshotManagerPage LRU preview cache decodes all 28 images and stays bounded at 24 entries (got {shotPage.PreviewCacheCount}).");
    }

    private static void TestO3LanPeerLatencyProbe(Action<bool, string> check)
    {
        using var mockHost = new UdpClient(new IPEndPoint(IPAddress.Loopback, 0));
        int port = ((IPEndPoint)mockHost.Client.LocalEndPoint!).Port;
        using var cts = new CancellationTokenSource(TimeSpan.FromSeconds(4));

        var responder = Task.Run(async () =>
        {
            var req = await mockHost.ReceiveAsync(cts.Token);
            byte[] reply = LanRoomScanner.BuildGameInfoPacketForTest(
                roomName: "直連延遲測試房",
                mapPath: @"Maps\Download\DotA.w3x",
                hostCreator: "Tester",
                gamePort: (ushort)port);
            await mockHost.SendAsync(reply, req.RemoteEndPoint, cts.Token);
        });

        var results = PumpAsyncResult(() =>
            LanRoomScanner.ProbePeerEndpointsAsync([$"127.0.0.1:{port}", "invalid-endpoint"], timeoutMs: 900, cts.Token));
        responder.GetAwaiter().GetResult();

        check(results.Count == 2 &&
              results[0].IsValidEndpoint &&
              results[0].W3gsRoomFound &&
              results[0].ActiveRoomName == "直連延遲測試房" &&
              !results[1].IsValidEndpoint,
            "O3: ProbePeerEndpointsAsync reports active W3GS room + RTT ms and flags invalid peer syntax.");
    }

    private static void TestO5InstallerDiskSpaceAndModeSummary(string root, Action<bool, string> check)
    {
        string freshGame = Path.Combine(root, "o5-fresh");
        Directory.CreateDirectory(freshGame);
        File.WriteAllBytes(Path.Combine(freshGame, "War3.exe"), new byte[] { 0x4D, 0x5A });
        File.WriteAllBytes(Path.Combine(freshGame, "Game.dll"), new byte[] { 0x4D, 0x5A });

        string freshInfo = war3apienvWPF.MainWindow.InspectGameEnvironment(freshGame);
        check(freshInfo.Contains("API 環境：尚未安裝") &&
              freshInfo.Contains("模式：全新安裝") &&
              freshInfo.Contains("備份點：無") &&
              freshInfo.Contains("可用空間："),
            "O5: Installer preflight reports fresh-install mode and available free disk space while keeping existing contract substrings.");

        File.WriteAllBytes(Path.Combine(freshGame, "SodaFat.mix"), new byte[] { 1, 2, 3 });
        File.WriteAllBytes(Path.Combine(freshGame, "魔獸啟動器.exe"), new byte[] { 1, 2, 3 });
        string upgradeInfo = war3apienvWPF.MainWindow.InspectGameEnvironment(freshGame);
        check(upgradeInfo.Contains("API 環境：已安裝") &&
              upgradeInfo.Contains("覆蓋升級"),
            "O5: Installer preflight distinguishes in-place upgrade mode when API environment is already present.");

        string lowDiskMsg = war3apienvWPF.MainWindow.FormatDiskFreeSpaceSegment(120L * 1024 * 1024);
        check(lowDiskMsg.Contains("建議至少 350 MB"), "O5: Low free disk space warning triggers below 350 MB threshold.");
    }

    private static void TestRound24QuickSearchKeywords(Action<bool, string> check)
    {
        check(MainWindow.SearchNavigationTargets("崩潰診斷").Any(x => x.TargetKey == "Advanced"),
            "Search: '崩潰診斷' routes to Advanced settings.");
        check(MainWindow.SearchNavigationTargets("wc3profile").Any(x => x.TargetKey == "Advanced"),
            "Search: 'wc3profile' routes to Advanced settings.");
        check(MainWindow.SearchNavigationTargets("重複地圖").Any(x => x.TargetKey == "Maps"),
            "Search: '重複地圖' routes to Maps manager.");
        check(MainWindow.SearchNavigationTargets("差異比對").Any(x => x.TargetKey == "RpgSaves"),
            "Search: '差異比對' routes to RPG Saves manager.");
        check(MainWindow.SearchNavigationTargets("批次命名").Any(x => x.TargetKey == "Replays"),
            "Search: '批次命名' routes to Replay manager.");
        check(MainWindow.SearchNavigationTargets("省記憶體").Any(x => x.TargetKey == "Optimization"),
            "Search: '省記憶體' routes to Optimization page.");
    }

    private static void PumpAsync(Func<Task> action)
    {
        var task = action();
        var frame = new DispatcherFrame();
        task.ContinueWith(_ => frame.Continue = false, TaskScheduler.Default);
        Dispatcher.PushFrame(frame);
        task.GetAwaiter().GetResult();
    }

    private static T PumpAsyncResult<T>(Func<Task<T>> action)
    {
        var task = action();
        var frame = new DispatcherFrame();
        task.ContinueWith(_ => frame.Continue = false, TaskScheduler.Default);
        Dispatcher.PushFrame(frame);
        return task.GetAwaiter().GetResult();
    }

    private static void WaitUntil(Func<bool> condition, int timeoutMs)
    {
        var deadline = DateTime.UtcNow.AddMilliseconds(timeoutMs);
        while (!condition() && DateTime.UtcNow < deadline)
        {
            Dispatcher.CurrentDispatcher.Invoke(DispatcherPriority.Background, new Action(() => { }));
            Thread.Sleep(15);
        }
    }
}
