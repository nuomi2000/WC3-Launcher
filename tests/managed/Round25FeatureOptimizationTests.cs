using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;
using Microsoft.Win32;
using war3launcherWPF;
using war3launcherWPF.Config;
using war3launcherWPF.Services;
using war3launcherWPF.Services.Interfaces;
using war3launcherWPF.ViewModels;

internal static class Round25FeatureOptimizationTests
{
    public static void Run(string fixture, Action<bool, string> check)
    {
        string root = Path.Combine(fixture, "round25-features-optimizations");
        Directory.CreateDirectory(root);

        var prevSync = SynchronizationContext.Current;
        SynchronizationContext.SetSynchronizationContext(
            new DispatcherSynchronizationContext(Dispatcher.CurrentDispatcher));
        try
        {
            TestF1PerMapLaunchBindingAndModRestore(root, check);
            TestF2CustomKeysServiceAndHotkeyTab(root, check);
            TestF3ReplayApmTimelineOutcomeAndBattleReport(root, check);
            TestF4RpgSaveMapGroupsScopedMigrateAndSingleMapPack(root, check);
            TestF5MapEditorScriptOutlineAndRegexSearch(check);
            TestF6AndO2AutoClipboardAndPreMemWarnSnapshot(root, check);
            TestO1MapManagerDifferentialRefresh(root, check);
            TestO4ChatCategoriesFilterAndLauncherVariables(root, check);
            TestO5EnvironmentHealthPeBitnessAndPrivacyScrub(root, check);
            TestRound25QuickSearchKeywords(check);
            TestCodeReviewSecurityAndIntegrityFixes(root, check);
        }
        finally
        {
            SynchronizationContext.SetSynchronizationContext(prevSync);
        }
    }

    private static void TestF1PerMapLaunchBindingAndModRestore(string root, Action<bool, string> check)
    {
        string? prevMapStore = MapUserProfileStore.OverrideStorePath;
        string? prevLauncherStore = LauncherProfileStore.OverrideStorePath;
        string? prevModStore = ModProfileStore.OverrideStorePath;
        string f1Dir = Path.Combine(root, "f1-map-binding");
        string gameDir = Path.Combine(f1Dir, "game");
        try
        {
            Directory.CreateDirectory(f1Dir);
            MapUserProfileStore.OverrideStorePath = Path.Combine(f1Dir, "MapProfiles.v1.json");
            LauncherProfileStore.OverrideStorePath = Path.Combine(f1Dir, "LauncherProfiles.v1.json");
            ModProfileStore.OverrideStorePath = Path.Combine(f1Dir, "ModProfiles.v1.json");

            string extDir = Path.Combine(gameDir, "Extensions");
            Directory.CreateDirectory(extDir);
            string mapPath = Path.Combine(gameDir, "Maps", "Download", "吞食天地_專屬存檔圖.w3x");
            Directory.CreateDirectory(Path.GetDirectoryName(mapPath)!);
            File.WriteAllBytes(mapPath, new byte[2048]);

            // Create two mods: ModelA enabled, ModelB disabled globally
            string modAEnabled = Path.Combine(extDir, "ModelA.mpq");
            string modBDisabled = Path.Combine(extDir, "ModelB.mpq.disabled");
            File.WriteAllBytes(modAEnabled, [1, 2, 3, 4]);
            File.WriteAllBytes(modBDisabled, [5, 6, 7, 8]);

            // Save a ModProfile where ModelA is disabled and ModelB is enabled
            File.Move(modAEnabled, modAEnabled + ".disabled");
            File.Move(modBDisabled, Path.Combine(extDir, "ModelB.mpq"));
            ModProfileStore.SaveProfile("RPG高畫質模型包", gameDir);
            // Revert to global baseline (ModelA enabled, ModelB disabled)
            File.Move(modAEnabled + ".disabled", modAEnabled);
            File.Move(Path.Combine(extDir, "ModelB.mpq"), modBDisabled);

            // Save a NamedLauncherProfile
            var rpgProfileCfg = ConfigValidator.GetDefaultConfig();
            rpgProfileCfg.Name = "設定方案預設ID";
            rpgProfileCfg.PlatformLocalValues = true;
            LauncherProfileStore.SaveProfile("RPG平台方案", rpgProfileCfg);

            // Bind per-map override
            var binding = new MapLaunchBinding
            {
                PlayerName = "  專屬存檔角色ID  ",
                LauncherProfileName = "RPG平台方案",
                ModProfileName = "RPG高畫質模型包",
                CameraDistance = 2850
            };
            MapUserProfileStore.SetLaunchBinding(mapPath, binding);

            var loaded = MapUserProfileStore.GetLaunchBinding(mapPath);
            check(loaded != null &&
                  loaded.PlayerName == "專屬存檔角色ID" &&
                  loaded.LauncherProfileName == "RPG平台方案" &&
                  loaded.ModProfileName == "RPG高畫質模型包" &&
                  loaded.CameraDistance == 2850 &&
                  MapUserProfileStore.HasLaunchBinding(mapPath),
                "F1: MapUserProfileStore persists and normalizes MapLaunchBinding per map.");

            var globalCfg = ConfigValidator.GetDefaultConfig();
            globalCfg.Name = "全域玩家ID";
            globalCfg.PlatformLocalValues = false;
            var effectiveCfg = MainViewModel.BuildEffectiveLaunchOverrideConfig(globalCfg, null, loaded);
            check(effectiveCfg.Name == "專屬存檔角色ID" &&
                  effectiveCfg.PlatformLocalValues &&
                  effectiveCfg.Wfe.CameraModifiable &&
                  Math.Abs(effectiveCfg.Wfe.CameraDefaultDistance - 2850) < 0.01 &&
                  globalCfg.Name == "全域玩家ID" &&
                  !globalCfg.PlatformLocalValues,
                "F1: BuildEffectiveLaunchOverrideConfig applies per-map ID, named launcher profile, and camera distance without mutating global config.");

            // Temporary mod profile apply & automatic baseline restore
            bool appliedTemp = ModProfileStore.ApplyTemporaryForLaunch("RPG高畫質模型包", gameDir);
            bool switchedDuringGame = File.Exists(modAEnabled + ".disabled") && File.Exists(Path.Combine(extDir, "ModelB.mpq"));
            bool restoredAfterGame = ModProfileStore.RestoreTemporaryIfAny(gameDir);
            bool backToGlobalMods = File.Exists(modAEnabled) && File.Exists(modBDisabled) && !File.Exists(ModProfileStore.GetPendingRestorePath(gameDir));
            check(appliedTemp && switchedDuringGame && restoredAfterGame && backToGlobalMods,
                "F1: ModProfileStore.ApplyTemporaryForLaunch and RestoreTemporaryIfAny apply map mod profile and cleanly restore global mod states.");

            // Verify .wc3profile.zip cross-drive remapping preserves LaunchBindings
            string bundleZip = Path.Combine(f1Dir, "test-migrate.wc3profile.zip");
            File.WriteAllText(Path.Combine(gameDir, "config.json"), ConfigurationJson.Serialize(globalCfg), Encoding.UTF8);
            ProfileMigrationService.ExportBundle(gameDir, bundleZip);

            string newDriveGame = Path.Combine(f1Dir, "relocated-game");
            Directory.CreateDirectory(newDriveGame);
            MapUserProfileStore.OverrideStorePath = Path.Combine(f1Dir, "RelocatedMapProfiles.v1.json");
            ProfileMigrationService.ImportBundle(bundleZip, newDriveGame, new ProfileImportOptions());

            string relocatedMapPath = Path.Combine(newDriveGame, "Maps", "Download", "吞食天地_專屬存檔圖.w3x");
            var remappedBind = MapUserProfileStore.GetLaunchBinding(relocatedMapPath);
            check(remappedBind != null && remappedBind.PlayerName == "專屬存檔角色ID" && remappedBind.CameraDistance == 2850,
                "F1: ProfileMigrationService remaps MapLaunchBinding paths across relocated game directories.");
        }
        finally
        {
            MapUserProfileStore.OverrideStorePath = prevMapStore;
            LauncherProfileStore.OverrideStorePath = prevLauncherStore;
            ModProfileStore.OverrideStorePath = prevModStore;
            try
            {
                string rt = SodaFatRuntime.GetRuntimeDirectory(gameDir);
                if (Directory.Exists(rt)) Directory.Delete(rt, recursive: true);
            }
            catch { }
        }
    }

    private static void TestF2CustomKeysServiceAndHotkeyTab(string root, Action<bool, string> check)
    {
        string f2Dir = Path.Combine(root, "f2-customkeys");
        Directory.CreateDirectory(f2Dir);
        string regSandbox = @"Software\WC3TestSandbox_R25_" + Guid.NewGuid().ToString("N");

        try
        {
            var moba = CustomKeyGridLayout.CreateMobaQwerPreset();
            var fullGrid = CustomKeyGridLayout.CreateFullLeftGridPreset();
            check(moba.Validate() == null && fullGrid.Validate() == null,
                "F2: Built-in MOBA QWER and 4x3 Left-Grid presets have 12 distinct conflict-free A-Z keys.");

            var dupLayout = moba.Clone();
            dupLayout.SetKey(0, 2, "A"); // Collides with Attack (3,0) = A
            check(dupLayout.Validate() != null,
                "F2: CustomKeyGridLayout.Validate rejects duplicate keys that would collide with Attack/Move.");

            // Seed pre-existing CustomKeys.txt to verify backup creation
            string targetFile = CustomKeysService.GetCustomKeysPath(f2Dir);
            File.WriteAllText(targetFile, "// Old user customkeys\r\n[CmdAttack]\r\nHotkey=Z\r\n", Encoding.UTF8);

            var (writtenPath, bakPath, sectionCount) = CustomKeysService.SaveToGameDirectory(
                f2Dir,
                moba,
                includeButtonPositions: true,
                setRegistryEnabled: true,
                registrySubKeyOverride: regSandbox);

            byte[] rawBytes = File.ReadAllBytes(writtenPath);
            bool hasUtf8Bom = rawBytes.Length >= 3 && rawBytes[0] == 0xEF && rawBytes[1] == 0xBB && rawBytes[2] == 0xBF;
            string content = File.ReadAllText(writtenPath, Encoding.UTF8);
            var status = CustomKeysService.InspectStatus(f2Dir, regSandbox);
            check(bakPath != null && File.Exists(bakPath) &&
                  !hasUtf8Bom &&
                  sectionCount >= 130 &&
                  status.FileExists && status.RegistryEnabled && status.BackupCount == 1 &&
                  content.Contains("[AHhb]", StringComparison.Ordinal) &&
                  content.Contains("[ANia]", StringComparison.Ordinal) &&
                  content.Contains("[Apg2]", StringComparison.Ordinal) &&
                  content.Contains("[ANs1]", StringComparison.Ordinal) &&
                  content.Contains("Hotkey=Q", StringComparison.Ordinal) &&
                  content.Contains("Researchhotkey=Q", StringComparison.Ordinal) &&
                  content.Contains("Researchbuttonpos=3,0", StringComparison.Ordinal) &&
                  !content.Contains("Researchbuttonpos=3,2", StringComparison.Ordinal) &&
                  content.Contains("[CmdAttack]\r\nHotkey=A", StringComparison.Ordinal),
                "F2: SaveToGameDirectory backs up existing CustomKeys.txt, writes UTF-8 without BOM, includes TFT rawcodes & non-colliding Researchbuttonpos, and sets Gameplay\\CustomKeys=1.");

            var parsedBack = CustomKeysService.TryReadGridFromExistingFile(f2Dir);
            check(parsedBack != null &&
                  parsedBack.GetKey(0, 2) == "Q" &&
                  parsedBack.GetKey(1, 2) == "W" &&
                  parsedBack.GetKey(2, 2) == "E" &&
                  parsedBack.GetKey(3, 2) == "R" &&
                  parsedBack.GetKey(3, 0) == "A",
                "F2: TryReadGridFromExistingFile round-trips QWER and command-row hotkeys from CustomKeys.txt.");

            bool restored = CustomKeysService.RestoreLatestBackupOrDisable(f2Dir, disableRegistry: true, registrySubKeyOverride: regSandbox);
            var afterRestore = CustomKeysService.InspectStatus(f2Dir, regSandbox);
            check(restored && !afterRestore.RegistryEnabled && File.ReadAllText(targetFile).Contains("Hotkey=Z", StringComparison.Ordinal),
                "F2: RestoreLatestBackupOrDisable disables Gameplay\\CustomKeys and restores previous CustomKeys.txt backup.");

            string emptyViewDir = Path.Combine(f2Dir, "view-only-game");
            Directory.CreateDirectory(emptyViewDir);
            string prevGameDir = GameDirectory.Current;
            GameDirectory.OverrideForProcess(emptyViewDir);
            try
            {
                var hotkeyPage = new HotkeySettingsPage();
                hotkeyPage.OpenTab(3);
                hotkeyPage.UpdateLayout();
                check(hotkeyPage.hotkeyTabControl.Items.Count == 4 &&
                      hotkeyPage.ReadCustomKeysGridFromUi().GetKey(0, 2) == "Q" &&
                      !File.Exists(CustomKeysService.GetCustomKeysPath(emptyViewDir)),
                    "F2: HotkeySettingsPage hosts 4th '原生 CustomKeys (QWER)' tab without writing files on view.");
            }
            finally
            {
                GameDirectory.OverrideForProcess(prevGameDir);
            }
        }
        finally
        {
            try { Registry.CurrentUser.DeleteSubKeyTree(regSandbox, throwOnMissingSubKey: false); } catch { }
        }
    }

    private static void TestF3ReplayApmTimelineOutcomeAndBattleReport(string root, Action<bool, string> check)
    {
        string f3Dir = Path.Combine(root, "f3-replay");
        Directory.CreateDirectory(f3Dir);
        string w3gPath = Path.Combine(f3Dir, "GrandFinal.w3g");
        File.WriteAllBytes(w3gPath, BuildTwoMinuteMatchReplay());

        var summary = ReplayParser.TryParse(w3gPath, includeChat: true, includeActions: true);
        check(summary != null && summary.Players.Count == 2,
            "F3: ReplayParser parses synthetic 2-minute 1v1 replay.");

        var winner = summary!.Players.Single(p => p.PlayerId == 1);
        var loser = summary.Players.Single(p => p.PlayerId == 2);

        // Minute 0 (0..60s): Winner performs 3 ability + 2 hotkey + 1 selection = 6 actions; Minute 1 (60..120s): 10 ability actions => PeakApm == 10, Total == 16, Avg APM == 8
        check(winner.MinuteApms.Count == 2 &&
              winner.MinuteApms[0] == 6 &&
              winner.MinuteApms[1] == 10 &&
              winner.PeakApm == 10 &&
              winner.AbilityActions == 13 &&
              winner.HotkeyActions == 2 &&
              winner.SelectionActions == 1 &&
              winner.LeaveTimeText == "完賽",
            $"F3: ReplayParser computes per-minute APM buckets, PeakApm, and action breakdown (Min0={winner.MinuteApms.ElementAtOrDefault(0)}, Min1={winner.MinuteApms.ElementAtOrDefault(1)}, Peak={winner.PeakApm}).");

        check(summary.InferredWinningTeam == 0 &&
              summary.OutcomeSummary.Contains("隊伍 1", StringComparison.Ordinal) &&
              winner.OutcomeDisplay.Contains("勝方推斷", StringComparison.Ordinal) &&
              loser.OutcomeDisplay.Contains("先離場", StringComparison.Ordinal),
            "F3: ReplayParser infers winning team when opposing team leaves early while preserving LeaveTimeText compatibility.");

        string reportMd = summary.FormatBattleReportMarkdown();
        check(reportMd.Contains("對戰戰報", StringComparison.Ordinal) &&
              reportMd.Contains("Moon", StringComparison.Ordinal) &&
              reportMd.Contains("-save", StringComparison.Ordinal) &&
              reportMd.Contains("施法", StringComparison.Ordinal),
            "F3: FormatBattleReportMarkdown generates Markdown table with player APM, breakdown, outcome, and key commands.");

        string? prevReplayCache = ReplayMetadataCacheStore.OverrideCachePath;
        try
        {
            ReplayMetadataCacheStore.OverrideCachePath = Path.Combine(f3Dir, "ReplayCache.v1.json");
            var page = new ReplayManagerPage { BasePathOverride = f3Dir };
            Directory.CreateDirectory(Path.Combine(f3Dir, "Replay"));
            File.Copy(w3gPath, Path.Combine(f3Dir, "Replay", "GrandFinal.w3g"), overwrite: true);
            Pump(page.RefreshReplaysAsync());
            page.replayListView.SelectedIndex = 0;
            WaitUntil(() => page.copyBattleReportButton.IsEnabled && page.apmChartCanvas.Children.Count > 0, 3000);
            check(page.copyBattleReportButton.IsEnabled && page.apmChartCanvas.Children.Count > 0,
                "F3: ReplayManagerPage enables copyBattleReportButton after async parse and renders APM curve chart.");

            // Truncated 0x22 record must still finalize player APMs instead of returning 0
            string truncPath = Path.Combine(f3Dir, "Truncated.w3g");
            File.WriteAllBytes(truncPath, BuildTwoMinuteMatchReplay(appendTruncated0x22: true));
            var truncSummary = ReplayParser.TryParse(truncPath, includeChat: true, includeActions: true);
            var truncWinner = truncSummary?.Players.SingleOrDefault(p => p.PlayerId == 1);
            check(truncSummary != null && truncWinner != null && truncWinner.Apm > 0 && truncWinner.PeakApm == 10,
                "F3: ReplayParser finalizes APM and duration even when a trailing record (0x22) is truncated.");

            // >60m chat timestamp formatting & Markdown escaping
            var longChat = new ReplayChatEntry { TimeMs = (65 * 60 + 5) * 1000, Sender = "A|B", Message = "hi `code`" };
            check(longChat.Timestamp == "1:05:05",
                "F3: ReplayChatEntry.Timestamp formats matches over 60 minutes with H:MM:SS.");
        }
        finally
        {
            ReplayMetadataCacheStore.OverrideCachePath = prevReplayCache;
        }
    }

    private static void TestF4RpgSaveMapGroupsScopedMigrateAndSingleMapPack(string root, Action<bool, string> check)
    {
        string srcGame = Path.Combine(root, "f4-rpg-src");
        Directory.CreateDirectory(srcGame);

        string iniPath = RpgSaveStore.GetIniPath(srcGame);
        File.WriteAllText(iniPath,
            "[DzAPI]\r\n" +
            "SSV-0-MapAlpha_Hero=Lv99\r\n" +
            "SPA-0-MapAlpha_Vip=1\r\n" +
            "SSV-0-MapBeta_Hero=Lv50\r\n" +
            "[CustomLegend]\r\n" +
            "SSV-0-Stage=12\r\n",
            new UTF8Encoding(false));

        string alphaSaveFile = Path.Combine(srcGame, "Save", "MapAlpha", "slot1.txt");
        string betaSaveFile = Path.Combine(srcGame, "Save", "MapBeta", "slot1.txt");
        Directory.CreateDirectory(Path.GetDirectoryName(alphaSaveFile)!);
        Directory.CreateDirectory(Path.GetDirectoryName(betaSaveFile)!);
        File.WriteAllText(alphaSaveFile, "AlphaSavePayload");
        File.WriteAllText(betaSaveFile, "BetaSavePayload");

        var all = RpgSaveStore.LoadAll(srcGame);
        var groups = RpgSaveStore.ListMapGroups(all);
        check(groups.Contains("DzAPI:MapAlpha") &&
              groups.Contains("DzAPI:MapBeta") &&
              groups.Contains("CustomLegend") &&
              groups.Contains("MapAlpha"),
            "F4: RpgSaveStore.ExtractMapGroup classifies Save subfolders, custom INI sections, and DzAPI key prefixes.");

        // Scoped Slot Migration: migrate ONLY DzAPI:MapAlpha from Slot 0 -> Slot 2
        int migrated = RpgSaveStore.MigratePlayerSlot(srcGame, fromSlot: 0, toSlot: 2, overwriteExisting: true, mapGroupFilter: "DzAPI:MapAlpha");
        var afterMigrate = RpgSaveStore.LoadAll(srcGame);
        check(migrated == 2 &&
              afterMigrate.Any(e => e.Key == "SSV-2-MapAlpha_Hero" && e.Value == "Lv99") &&
              !afterMigrate.Any(e => e.Key == "SSV-2-MapBeta_Hero"),
            "F4: MigratePlayerSlot with mapGroupFilter migrates only the selected map's keys without polluting other maps.");

        // Export single-map save pack for CustomLegend + Save\MapAlpha
        string packZip = Path.Combine(root, "CustomLegend.rpgmap.zip");
        var (iniCnt, fileCnt) = RpgSaveStore.ExportSingleMapSavePack(srcGame, "CustomLegend", packZip);
        string folderPackZip = Path.Combine(root, "MapAlphaFolder.rpgmap.zip");
        var (iniCnt2, fileCnt2) = RpgSaveStore.ExportSingleMapSavePack(srcGame, "MapAlpha", folderPackZip);
        check(iniCnt == 1 && fileCnt == 0 && iniCnt2 == 0 && fileCnt2 == 1,
            "F4: ExportSingleMapSavePack packages only the selected map group's INI entries or Save files.");

        // Non-destructive merge import into another game directory that already has UnrelatedMap saves
        string dstGame = Path.Combine(root, "f4-rpg-dst");
        Directory.CreateDirectory(dstGame);
        File.WriteAllText(RpgSaveStore.GetIniPath(dstGame), "[DzAPI]\r\nSSV-0-Unrelated_Gold=88888\r\n", new UTF8Encoding(false));
        Directory.CreateDirectory(Path.Combine(dstGame, "Save", "UnrelatedMap"));
        File.WriteAllText(Path.Combine(dstGame, "Save", "UnrelatedMap", "keep.txt"), "KeepMe");

        var (mergedKeys, _) = RpgSaveStore.ImportSingleMapSavePack(dstGame, packZip, overwriteExisting: true);
        var (_, extractedFiles) = RpgSaveStore.ImportSingleMapSavePack(dstGame, folderPackZip, overwriteExisting: true);
        var dstAll = RpgSaveStore.LoadAll(dstGame);
        check(mergedKeys == 1 && extractedFiles == 1 &&
              dstAll.Any(e => e.Key == "SSV-0-Unrelated_Gold" && e.Value == "88888") &&
              dstAll.Any(e => e.Section == "CustomLegend" && e.Key == "SSV-0-Stage" && e.Value == "12") &&
              File.Exists(Path.Combine(dstGame, "Save", "MapAlpha", "slot1.txt")) &&
              File.Exists(Path.Combine(dstGame, "Save", "UnrelatedMap", "keep.txt")),
            "F4: ImportSingleMapSavePack non-destructively merges INI keys and Save files while preserving all other maps' progress.");

        // Zip-Slip guard test
        string evilZip = Path.Combine(root, "evil-slip.rpgmap.zip");
        using (var fs = new FileStream(evilZip, FileMode.Create))
        using (var za = new ZipArchive(fs, ZipArchiveMode.Create))
        {
            var e = za.CreateEntry("Save/../../evil.exe");
            using var s = new StreamWriter(e.Open());
            s.Write("nope");
        }
        bool rejectedSlip = false;
        try { RpgSaveStore.ImportSingleMapSavePack(dstGame, evilZip); }
        catch (InvalidDataException) { rejectedSlip = true; }
        check(rejectedSlip, "F4: ImportSingleMapSavePack rejects Zip-Slip path traversal entries.");
    }

    private static void TestF5MapEditorScriptOutlineAndRegexSearch(Action<bool, string> check)
    {
        string sampleScript =
            "// Header comment\r\n" +
            "globals\r\n" +
            "    integer udg_Wave = 1\r\n" +
            "endglobals\r\n" +
            "constant function GetHeroMaxLv takes nothing returns integer\r\n" +
            "    return 100\r\n" +
            "endfunction\r\n" +
            "function Trig_BossSpawn_Actions takes nothing returns nothing\r\n" +
            "    call DisplayTextToPlayer(Player(0), 0, 0, \"SecretCode: -vip888\")\r\n" +
            "endfunction\r\n";

        var outline = MapEditorPage.ExtractScriptOutline(sampleScript);
        check(outline.Count == 3 &&
              outline[0].Name == "globals" && outline[0].LineNumber == 2 &&
              outline[1].Name == "GetHeroMaxLv" && outline[1].LineNumber == 5 &&
              outline[2].Name == "Trig_BossSpawn_Actions" && outline[2].LineNumber == 8,
            "F5: MapEditorPage.ExtractScriptOutline locates globals, constant functions, and JASS functions with exact 1-based line numbers.");

        var editorPage = new MapEditorPage();
        editorPage.textEditor.Text = sampleScript;
        editorPage.RefreshScriptOutline();

        int regexHit = editorPage.FindInTextEditor(@"SecretCode:\s+-[a-z0-9]+", forward: true, useRegex: true);
        int invalidRegex = editorPage.FindInTextEditor(@"[unclosed", forward: true, useRegex: true);
        check(regexHit > 0 &&
              editorPage.textEditor.SelectedText == "SecretCode: -vip888" &&
              invalidRegex == -1,
            "F5: MapEditorPage.FindInTextEditor supports case-insensitive Regex search and handles malformed patterns safely.");
    }

    private static void TestF6AndO2AutoClipboardAndPreMemWarnSnapshot(string root, Action<bool, string> check)
    {
        var cfg = ConfigValidator.GetDefaultConfig();
        cfg.AutoConvertScreenshotsToPng = true;
        cfg.AutoCopyScreenshotsToClipboard = true;
        string json = ConfigurationJson.Serialize(cfg);
        var roundTrip = ConfigurationJson.Deserialize(json);
        check(roundTrip != null && roundTrip.AutoConvertScreenshotsToPng && roundTrip.AutoCopyScreenshotsToClipboard,
            "F6: AppConfig.AutoCopyScreenshotsToClipboard round-trips through ConfigurationJson.");

        string gameDir = Path.Combine(root, "o2-premem");
        Directory.CreateDirectory(gameDir);
        File.WriteAllText(RpgSaveStore.GetIniPath(gameDir), "[DzAPI]\r\nSSV-0-Boss=Cleared\r\n", new UTF8Encoding(false));

        for (int i = 0; i < 4; i++)
        {
            string? created = RpgSaveStore.TryCreatePreMemoryWarningSnapshot(gameDir, maxRetained: 2);
            if (created != null)
                File.SetLastWriteTimeUtc(created, DateTime.UtcNow.AddSeconds(i));
            Thread.Sleep(15);
        }

        var preWarnFiles = Directory.GetFiles(RpgSaveStore.GetBackupDirectory(gameDir), "PreMemWarn-*.zip");
        check(preWarnFiles.Length == 2,
            $"O2: TryCreatePreMemoryWarningSnapshot creates unique snapshots and enforces exact maxRetained=2 cap (got {preWarnFiles.Length}).");
    }

    private static void TestO1MapManagerDifferentialRefresh(string root, Action<bool, string> check)
    {
        string? prevCache = MapMetadataCacheStore.OverrideCachePath;
        try
        {
            string o1Dir = Path.Combine(root, "o1-diff-maps");
            string mapsDir = Path.Combine(o1Dir, "Maps");
            Directory.CreateDirectory(mapsDir);
            MapMetadataCacheStore.OverrideCachePath = Path.Combine(o1Dir, "MapCache.v1.json");

            string dummyJass = Path.Combine(o1Dir, "seed.j");
            File.WriteAllText(dummyJass, "function main takes nothing returns nothing\r\nendfunction\r\n");

            string map1 = Path.Combine(mapsDir, "Arena1.w3x");
            string map2 = Path.Combine(mapsDir, "Arena2.w3x");
            MapResourcePack.CreateArchive(map1, 0, 128, 4096, [(dummyJass, "war3map.j")], CancellationToken.None, false);
            MapResourcePack.CreateArchive(map2, 0, 128, 4096, [(dummyJass, "war3map.j")], CancellationToken.None, false);

            using var vm = new MapManagerViewModel(new QuietLogger(), new FixedPathWarcraftService(o1Dir));
            Pump(vm.Initialization);
            int initialCount = vm.AllMaps.Count;
            var firstInstanceRef = vm.AllMaps.First(m => m.FileName == "Arena1.w3x");

            // Warm refresh with zero disk changes -> 0 parsed, 2 reused in-place!
            vm.RefreshListCommand.Execute(null);
            WaitUntil(() => !vm.IsLoading);
            bool zeroRescan = vm.LastRefreshParsedCount == 0 &&
                              vm.LastRefreshReusedCount == 2 &&
                              ReferenceEquals(firstInstanceRef, vm.AllMaps.First(m => m.FileName == "Arena1.w3x"));

            // Add 1 new map and delete Arena2.w3x -> 1 parsed, 1 reused!
            File.Delete(map2);
            string map3 = Path.Combine(mapsDir, "Arena3.w3x");
            MapResourcePack.CreateArchive(map3, 0, 128, 4096, [(dummyJass, "war3map.j")], CancellationToken.None, false);
            vm.RefreshListCommand.Execute(null);
            WaitUntil(() => !vm.IsLoading);

            check(initialCount == 2 &&
                  zeroRescan &&
                  vm.AllMaps.Count == 2 &&
                  vm.LastRefreshParsedCount == 1 &&
                  vm.LastRefreshReusedCount == 1 &&
                  vm.AllMaps.Any(m => m.FileName == "Arena3.w3x") &&
                  !vm.AllMaps.Any(m => m.FileName == "Arena2.w3x"),
                "O1: MapManagerViewModel differential refresh reuses unchanged MapInfoViewModels in-place and parses only added/modified maps.");
        }
        finally
        {
            MapMetadataCacheStore.OverrideCachePath = prevCache;
        }
    }

    private static void TestO4ChatCategoriesFilterAndLauncherVariables(string root, Action<bool, string> check)
    {
        var dt = new DateTime(2026, 11, 18, 21, 35, 0);
        string expanded = SharedChatBinding.ExpandLauncherVariables(
            "[{time}] {player} 正在遊玩 {map} ({date}) · 血量 {life}/{maxlife}",
            playerName: "汽水好胖",
            recentMapName: "守衛劍閣",
            nowOverride: dt);

        check(expanded == "[21:35] 汽水好胖 正在遊玩 守衛劍閣 (2026-11-18) · 血量 {life}/{maxlife}",
            "O4: SharedChatBinding.ExpandLauncherVariables expands {time}/{date}/{player}/{map} while preserving native unit tokens.");

        using var chatPage = new ChatPage();
        var state = new SharedChatSettings();
        state.Bindings.Add(new SharedChatBinding { Backend = 0, Category = "地圖密碼", Name = "劍閣隱藏", Key = "Ctrl+F1", Text = "-vip999", Enabled = true });
        state.Bindings.Add(new SharedChatBinding { Backend = 1, Category = "戰術", Name = "集火提示", Key = "Alt+1", Text = "集火敵方英雄！", Enabled = true });
        chatPage.LoadSettings(state);

        chatPage.chatCategoryFilterBox.SelectedIndex = 3; // 地圖密碼／攻略
        chatPage.ApplyBindingsViewFilter();
        var view = System.Windows.Data.CollectionViewSource.GetDefaultView(state.Bindings);
        int passwordCount = view.Cast<object>().Count();

        chatPage.ResetChatFilter();
        int restoredCount = view.Cast<object>().Count();

        check(passwordCount == 1 && restoredCount == 2 && state.Bindings.Count == 2,
            "O4: ChatPage filters SharedChatSettings.Bindings by category/keyword via ICollectionView without mutating underlying collection.");
    }

    private static void TestO5EnvironmentHealthPeBitnessAndPrivacyScrub(string root, Action<bool, string> check)
    {
        string o5Dir = Path.Combine(root, "o5-health");
        Directory.CreateDirectory(o5Dir);

        File.WriteAllBytes(Path.Combine(o5Dir, "War3.exe"), BuildMinimalPe(machine: 0x014C, laa: true));
        File.WriteAllBytes(Path.Combine(o5Dir, "Game.dll"), BuildMinimalPe(machine: 0x014C, laa: false));
        byte[] mpq = new byte[2048];
        File.WriteAllBytes(Path.Combine(o5Dir, "war3.mpq"), mpq);
        File.WriteAllBytes(Path.Combine(o5Dir, "War3x.mpq"), mpq);
        File.WriteAllBytes(Path.Combine(o5Dir, "War3Patch.mpq"), mpq);
        byte[] soda = new byte[80 * 1024];
        soda[0] = (byte)'M'; soda[1] = (byte)'Z';
        File.WriteAllBytes(Path.Combine(o5Dir, "SodaFat.mix"), soda);

        // Place an accidental 64-bit (x64 = 0x8664) msvcr120.dll in the 32-bit game folder!
        string badVcDll = Path.Combine(o5Dir, "msvcr120.dll");
        File.WriteAllBytes(badVcDll, BuildMinimalPe(machine: 0x8664, laa: true));

        check(EnvironmentHealthService.CheckPeMachine(Path.Combine(o5Dir, "War3.exe")) == "x86" &&
              EnvironmentHealthService.CheckPeMachine(badVcDll) == "x64",
            "O5: EnvironmentHealthService.CheckPeMachine distinguishes x86 (0x014C) and x64 (0x8664) PE headers.");

        // Default Inspect(basePath) keeps 5 items for backward compatibility; InspectExtended returns 7 items and flags x64 msvcr120.dll
        var coreReport = EnvironmentHealthService.Inspect(o5Dir);
        var extReport = EnvironmentHealthService.InspectExtended(o5Dir);
        var vcItem = extReport.Items.Single(i => i.Category.Contains("VC++", StringComparison.Ordinal));
        check(coreReport.Items.Count == 5 &&
              extReport.Items.Count == 7 &&
              !vcItem.IsHealthy &&
              vcItem.StatusText.Contains("0xC000007B", StringComparison.Ordinal),
            "O5: InspectExtended detects wrong-architecture x64 VC++ DLLs in 32-bit Warcraft III folder.");

        // Fix msvcr120.dll & msvcp120.dll to x86
        File.WriteAllBytes(badVcDll, BuildMinimalPe(machine: 0x014C, laa: false));
        File.WriteAllBytes(Path.Combine(o5Dir, "msvcp120.dll"), BuildMinimalPe(machine: 0x014C, laa: false));
        var extFixed = EnvironmentHealthService.InspectExtended(o5Dir);
        check(extFixed.Items.Single(i => i.Category.Contains("VC++", StringComparison.Ordinal)).IsHealthy,
            "O5: InspectExtended marks VC++ 2013 check healthy when valid 32-bit x86 DLLs are present.");

        string rawPersonal = $@"C:\Users\{Environment.UserName}\Desktop\SampleApp\Logs\Crash.log and D:/Users/OtherAccountName/War3";
        string scrubbed = EnvironmentHealthService.ScrubPersonalPaths(rawPersonal);
        string scrubbedInline = EnvironmentHealthService.ScrubPersonalPaths(@"D:\Users\Bob；啟動遊戲時將自動更新");
        string fullReport = EnvironmentHealthService.BuildPrivacySafeDiagnosticReport(o5Dir);
        check(!scrubbed.Contains(Environment.UserName, StringComparison.OrdinalIgnoreCase) &&
              !scrubbed.Contains("OtherAccountName", StringComparison.OrdinalIgnoreCase) &&
              scrubbed.Contains("<USER>", StringComparison.Ordinal) &&
              scrubbedInline == @"D:\Users\<USER>；啟動遊戲時將自動更新" &&
              !fullReport.Contains($@"\{Environment.UserName}\", StringComparison.OrdinalIgnoreCase),
            "O5: ScrubPersonalPaths and BuildPrivacySafeDiagnosticReport redact Windows account names without swallowing trailing Chinese punctuation.");
    }

    private static void TestCodeReviewSecurityAndIntegrityFixes(string root, Action<bool, string> check)
    {
        // 1. ModProfileStore whitelist blocks core game files & traversal
        check(!ModProfileStore.IsAllowedModRelativePath("War3.exe") &&
              !ModProfileStore.IsAllowedModRelativePath("Game.dll") &&
              !ModProfileStore.IsAllowedModRelativePath("war3.mpq") &&
              !ModProfileStore.IsAllowedModRelativePath("SodaFat.mix") &&
              !ModProfileStore.IsAllowedModRelativePath("../evil.dll") &&
              ModProfileStore.IsAllowedModRelativePath("Extensions/HDPack.mpq") &&
              ModProfileStore.IsAllowedModRelativePath("Mods/Custom.dll"),
            "ReviewFix: ModProfileStore.IsAllowedModRelativePath rejects core game binaries/archives and allows Extensions/Mods plugins.");

        // 2. SharedChatBinding.ExpandLauncherVariables is single-pass (no double-expansion injection)
        string singlePass = SharedChatBinding.ExpandLauncherVariables("{player} -> {map}", playerName: "Hero{map}", recentMapName: "DotA");
        check(singlePass == "Hero{map} -> DotA",
            "ReviewFix: ExpandLauncherVariables performs single-pass substitution without re-expanding user values.");

        // 3. MapEditorPage.ExtractScriptOutline handles block comments, vJass modifiers, and ignores Lua table keys
        string complexScript =
            "/* function CommentedOutC takes nothing returns nothing */\r\n" +
            "--[[ function CommentedOutLua() ]]\r\n" +
            "library MyLib\r\n" +
            "private function SecretFn takes nothing returns nothing\r\n" +
            "    local t = { [\"notSection\"] = 1 }\r\n" +
            "endfunction\r\n" +
            "[RealIniSection]\r\n";
        var complexOutline = MapEditorPage.ExtractScriptOutline(complexScript);
        check(complexOutline.Count == 3 &&
              complexOutline.Any(i => i.Name == "MyLib") &&
              complexOutline.Any(i => i.Name == "SecretFn") &&
              complexOutline.Any(i => i.Name == "RealIniSection") &&
              !complexOutline.Any(i => i.Name.Contains("CommentedOut", StringComparison.Ordinal)) &&
              !complexOutline.Any(i => i.Name.Contains("notSection", StringComparison.Ordinal)),
            "ReviewFix: ExtractScriptOutline skips block comments and Lua table entries while indexing library/private functions and INI sections.");

        // 4. Zip-Bomb protection in ProfileMigrationService & RpgSaveSnapshotDiffService
        string bombZip = Path.Combine(root, "zip-bomb.zip");
        using (var fs = File.Create(bombZip))
        using (var za = new ZipArchive(fs, ZipArchiveMode.Create))
        {
            byte[] zeros = new byte[1024 * 1024]; // 1 MB of zeros compresses to ~1 KB
            for (int eIdx = 0; eIdx < 70; eIdx++) // 70 MB total (> 64 MB limit)
            {
                var entry = za.CreateEntry($"Save/chunk_{eIdx}.bin", CompressionLevel.SmallestSize);
                using var es = entry.Open();
                es.Write(zeros, 0, zeros.Length);
            }
        }
        bool profileBombRejected = false;
        try { ProfileMigrationService.InspectBundle(bombZip); }
        catch (InvalidDataException) { profileBombRejected = true; }
        check(profileBombRejected, "ReviewFix: ProfileMigrationService rejects Zip-Bomb archives exceeding uncompressed budget.");

        string oversizedSingleZip = Path.Combine(root, "single-bomb.zip");
        using (var fs = File.Create(oversizedSingleZip))
        using (var za = new ZipArchive(fs, ZipArchiveMode.Create))
        {
            var entry = za.CreateEntry("Save/huge.bin", CompressionLevel.SmallestSize);
            byte[] zeros = new byte[1024 * 1024];
            using var es = entry.Open();
            for (int mb = 0; mb < 66; mb++) es.Write(zeros, 0, zeros.Length); // 66 MB > 64 MB single-entry limit
        }
        bool diffBombRejected = false;
        try { RpgSaveSnapshotDiffService.CompareSnapshotWithCurrent(root, oversizedSingleZip); }
        catch (InvalidDataException) { diffBombRejected = true; }
        check(diffBombRejected, "ReviewFix: RpgSaveSnapshotDiffService rejects single Zip entries exceeding 64 MB cap.");

        // 5. RestorationService preserves player RPG saves (dz_w3_plugin.ini) and native CustomKeys.txt
        string restoreGame = Path.Combine(root, "restore-preserve-rpg");
        Directory.CreateDirectory(restoreGame);
        File.WriteAllText(Path.Combine(restoreGame, "War3.exe"), "game");
        File.WriteAllText(Path.Combine(restoreGame, "dz_w3_plugin.ini"), "[DzAPI]\r\nSSV-0-Gold=999\r\n");
        File.WriteAllText(Path.Combine(restoreGame, "CustomKeys.txt"), "[CmdAttack]\r\nHotkey=A\r\n");
        File.WriteAllText(Path.Combine(restoreGame, "ExtraAddon.dll"), "addon");
        string backupDir = war3apienvWPF.RestorationService.Restore(restoreGame, keepExtensions: true);
        check(File.Exists(Path.Combine(restoreGame, "dz_w3_plugin.ini")) &&
              File.Exists(Path.Combine(restoreGame, "CustomKeys.txt")) &&
              !File.Exists(Path.Combine(restoreGame, "ExtraAddon.dll")) &&
              File.Exists(Path.Combine(backupDir, "ExtraAddon.dll")),
            "ReviewFix: RestorationService preserves dz_w3_plugin.ini and CustomKeys.txt while moving add-ons to backup.");
    }

    private static void TestRound25QuickSearchKeywords(Action<bool, string> check)
    {
        check(MainWindow.SearchNavigationTargets("customkeys").Any(x => x.TargetKey == "Hotkeys:CustomKeys") &&
              MainWindow.SearchNavigationTargets("qwer").Any(x => x.TargetKey == "Hotkeys:CustomKeys") &&
              MainWindow.SearchNavigationTargets("對戰戰報").Any(x => x.TargetKey == "Replays") &&
              MainWindow.SearchNavigationTargets("單圖存檔包").Any(x => x.TargetKey == "RpgSaves") &&
              MainWindow.SearchNavigationTargets("專屬綁定").Any(x => x.TargetKey == "Maps") &&
              MainWindow.SearchNavigationTargets("去識別化").Any(x => x.TargetKey == "Advanced"),
            "Round 25: Ctrl+K QuickSearchCatalog resolves CustomKeys/QWER, battle report, single-map save pack, per-map binding, and privacy-safe diagnostics.");
    }

    private static byte[] BuildMinimalPe(ushort machine, bool laa)
    {
        byte[] buf = new byte[512];
        buf[0] = (byte)'M';
        buf[1] = (byte)'Z';
        BinaryPrimitives.WriteInt32LittleEndian(buf.AsSpan(0x3C, 4), 0x80);
        buf[0x80] = (byte)'P';
        buf[0x81] = (byte)'E';
        BinaryPrimitives.WriteUInt16LittleEndian(buf.AsSpan(0x84, 2), machine);
        ushort chars = (ushort)(0x0102 | (laa ? 0x0020 : 0));
        BinaryPrimitives.WriteUInt16LittleEndian(buf.AsSpan(0x80 + 22, 2), chars);
        return buf;
    }

    private static byte[] BuildTwoMinuteMatchReplay(bool appendTruncated0x22 = false)
    {
        using var payload = new MemoryStream();
        payload.Write([0x10, 0x01, 0x00, 0x00]);

        // Host Player 1 (Moon, Night Elf, Team 0)
        payload.WriteByte(0x00);
        payload.WriteByte(0x01);
        payload.Write(Encoding.UTF8.GetBytes("Moon\0"));
        payload.WriteByte(0x01);
        payload.WriteByte(0x00);

        payload.Write(Encoding.UTF8.GetBytes("巔峰決賽房\0"));
        payload.WriteByte(0x00);

        byte[] encodedStat = LanRoomScanner.EncodeStatString(@"Maps\TwistedMeadows.w3x", "Blizzard");
        payload.Write(encodedStat);
        payload.WriteByte(0x00);

        Span<byte> u32 = stackalloc byte[4];
        Span<byte> u16 = stackalloc byte[2];
        BinaryPrimitives.WriteUInt32LittleEndian(u32, 2); payload.Write(u32);
        BinaryPrimitives.WriteUInt32LittleEndian(u32, 0x09); payload.Write(u32);
        BinaryPrimitives.WriteUInt32LittleEndian(u32, 0); payload.Write(u32);

        // Player 2 (Grubby, Orc, Team 1)
        payload.WriteByte(0x16);
        payload.WriteByte(0x02);
        payload.Write(Encoding.UTF8.GetBytes("Grubby\0"));
        payload.WriteByte(0x01);
        payload.WriteByte(0x00);
        payload.Write([0, 0, 0, 0]);

        // 0x19 GameStartRecord (2 slots: pid 1 on team 0 NightElf 0x04, pid 2 on team 1 Orc 0x02)
        payload.WriteByte(0x19);
        BinaryPrimitives.WriteUInt16LittleEndian(u16, 25); payload.Write(u16);
        payload.WriteByte(2);
        payload.Write([1, 100, 2, 0, 0, 0, 0x04, 1, 100]);
        payload.Write([2, 100, 2, 0, 1, 1, 0x02, 1, 100]);
        payload.Write([0x11, 0x22, 0x33, 0x44, 0x00, 0x02]);

        payload.Write([0x1A, 1, 0, 0, 0]);
        payload.Write([0x1B, 1, 0, 0, 0]);
        payload.Write([0x1C, 1, 0, 0, 0]);

        // TimeSlot 1 at dt = 30,000 ms (Minute 0 bucket):
        // Player 1: 3x Ability (0x10), 1x AssignGroup (0x17), 1x SelectGroup (0x18), 1x Select (0x16) = 6 actions
        using (var p1Min0 = new MemoryStream())
        using (var p2Min0 = new MemoryStream())
        using (var ts1 = new MemoryStream())
        {
            for (int i = 0; i < 3; i++) { p1Min0.WriteByte(0x10); p1Min0.Write(new byte[14]); }
            p1Min0.WriteByte(0x17); p1Min0.WriteByte(0x01); p1Min0.Write([0x01, 0x00]); p1Min0.Write(new byte[8]);
            p1Min0.WriteByte(0x18); p1Min0.Write([0x01, 0x00]);
            p1Min0.WriteByte(0x16); p1Min0.WriteByte(0x01); p1Min0.Write([0x01, 0x00]); p1Min0.Write(new byte[8]);

            for (int i = 0; i < 4; i++) { p2Min0.WriteByte(0x10); p2Min0.Write(new byte[14]); }

            byte[] b1 = p1Min0.ToArray();
            byte[] b2 = p2Min0.ToArray();
            BinaryPrimitives.WriteUInt16LittleEndian(u16, 30000); ts1.Write(u16);
            ts1.WriteByte(0x01); BinaryPrimitives.WriteUInt16LittleEndian(u16, (ushort)b1.Length); ts1.Write(u16); ts1.Write(b1);
            ts1.WriteByte(0x02); BinaryPrimitives.WriteUInt16LittleEndian(u16, (ushort)b2.Length); ts1.Write(u16); ts1.Write(b2);

            byte[] tsBytes = ts1.ToArray();
            payload.WriteByte(0x1F);
            BinaryPrimitives.WriteUInt16LittleEndian(u16, (ushort)tsBytes.Length); payload.Write(u16);
            payload.Write(tsBytes);
        }

        // Chat message "-save" from Player 1
        byte[] msgBytes = Encoding.UTF8.GetBytes("-save\0");
        payload.WriteByte(0x20);
        payload.WriteByte(0x01); // pid 1
        BinaryPrimitives.WriteUInt16LittleEndian(u16, (ushort)(1 + 4 + msgBytes.Length));
        payload.Write(u16);
        payload.WriteByte(0x20);
        payload.Write([0, 0, 0, 0]); // All chat
        payload.Write(msgBytes);

        // Advance +35,000 ms -> elapsed = 65,000 ms (Minute 1 bucket): Player 1 does 10x Ability (0x10)
        using (var p1Min1 = new MemoryStream())
        using (var ts2 = new MemoryStream())
        {
            for (int i = 0; i < 10; i++) { p1Min1.WriteByte(0x10); p1Min1.Write(new byte[14]); }
            byte[] b1 = p1Min1.ToArray();
            BinaryPrimitives.WriteUInt16LittleEndian(u16, 35000); ts2.Write(u16);
            ts2.WriteByte(0x01); BinaryPrimitives.WriteUInt16LittleEndian(u16, (ushort)b1.Length); ts2.Write(u16); ts2.Write(b1);

            byte[] tsBytes = ts2.ToArray();
            payload.WriteByte(0x1F);
            BinaryPrimitives.WriteUInt16LittleEndian(u16, (ushort)tsBytes.Length); payload.Write(u16);
            payload.Write(tsBytes);
        }

        // Player 2 leaves early at 65,000 ms
        payload.WriteByte(0x17);
        payload.Write([0x01, 0x00, 0x00, 0x00]);
        payload.WriteByte(0x02);
        payload.Write(new byte[8]);

        // Final TimeSlot +55,000 ms -> total 120,000 ms (2:00)
        payload.WriteByte(0x1F);
        BinaryPrimitives.WriteUInt16LittleEndian(u16, 2); payload.Write(u16);
        BinaryPrimitives.WriteUInt16LittleEndian(u16, 55000); payload.Write(u16);

        if (appendTruncated0x22)
        {
            // Malformed/truncated checksum record right at EOF
            payload.WriteByte(0x22);
            payload.WriteByte(0x04);
            payload.WriteByte(0xAA);
        }

        byte[] rawBlock = payload.ToArray();
        using var zlibMs = new MemoryStream();
        using (var zs = new ZLibStream(zlibMs, CompressionLevel.Optimal, leaveOpen: true))
            zs.Write(rawBlock, 0, rawBlock.Length);
        byte[] compBlock = zlibMs.ToArray();

        using var fileMs = new MemoryStream();
        byte[] hdr = new byte[68];
        "Warcraft III recorded game\x1A\x00"u8.CopyTo(hdr.AsSpan(0, 28));
        BinaryPrimitives.WriteUInt32LittleEndian(hdr.AsSpan(28, 4), 0x44u);
        BinaryPrimitives.WriteUInt32LittleEndian(hdr.AsSpan(32, 4), (uint)(8 + compBlock.Length));
        BinaryPrimitives.WriteUInt32LittleEndian(hdr.AsSpan(36, 4), 1u);
        BinaryPrimitives.WriteUInt32LittleEndian(hdr.AsSpan(40, 4), (uint)rawBlock.Length);
        BinaryPrimitives.WriteUInt32LittleEndian(hdr.AsSpan(44, 4), 1u);
        "PX3W"u8.CopyTo(hdr.AsSpan(48, 4));
        BinaryPrimitives.WriteUInt32LittleEndian(hdr.AsSpan(52, 4), 27u);
        BinaryPrimitives.WriteUInt16LittleEndian(hdr.AsSpan(56, 2), 52240);
        BinaryPrimitives.WriteUInt32LittleEndian(hdr.AsSpan(60, 4), 120000u);
        fileMs.Write(hdr);

        Span<byte> blkHdr = stackalloc byte[8];
        BinaryPrimitives.WriteUInt16LittleEndian(blkHdr[..2], (ushort)compBlock.Length);
        BinaryPrimitives.WriteUInt16LittleEndian(blkHdr.Slice(2, 2), (ushort)rawBlock.Length);
        fileMs.Write(blkHdr);
        fileMs.Write(compBlock);
        return fileMs.ToArray();
    }

    private static void Pump(Task task)
    {
        var frame = new DispatcherFrame();
        task.ContinueWith(_ => frame.Continue = false, TaskScheduler.Default);
        Dispatcher.PushFrame(frame);
        task.GetAwaiter().GetResult();
    }

    private static void WaitUntil(Func<bool> condition, int timeoutMs = 5000)
    {
        var sw = System.Diagnostics.Stopwatch.StartNew();
        while (!condition() && sw.ElapsedMilliseconds < timeoutMs)
        {
            Dispatcher.CurrentDispatcher.Invoke(DispatcherPriority.Background, static () => { });
            Thread.Sleep(15);
        }
    }

    private sealed class QuietLogger : ILogger
    {
        public void LogInformation(string message) { }
        public void LogWarning(string message) { }
        public void LogError(string message, Exception? exception = null) { }
        public void LogDebug(string message) { }
    }

    private sealed class FixedPathWarcraftService(string path) : IWarcraftService
    {
        public Task<string> GetInstallPathAsync() => Task.FromResult(path);
        public Task UpdateRegistryAsync(string basePath, string userName) => Task.CompletedTask;
        public Task UpdateEverConfigAsync(string basePath, string selectedMode, string? userName = null) => Task.CompletedTask;
        public Task RestoreConfigAsync(string basePath) => Task.CompletedTask;
        public Task StartProcessAsync(string basePath, string fileName, string arguments) => Task.CompletedTask;
        public Task CopyFontFilesAsync(string sourcePath, string destinationPath, string sourceFont) => Task.CompletedTask;
    }
}
