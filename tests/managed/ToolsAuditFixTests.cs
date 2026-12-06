using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Controls;
using System.Windows.Threading;
using war3launcherWPF;
using war3launcherWPF.Services;
using war3launcherWPF.Services.Interfaces;
using war3launcherWPF.ViewModels;

internal static class ToolsAuditFixTests
{
    public static void Run(string fixture, Action<bool, string> check)
    {
        string root = Path.Combine(fixture, "tools-audit-fixes");
        Directory.CreateDirectory(root);
        var previousSync = SynchronizationContext.Current;
        SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext());
        try
        {
            TestFirewallBlockRuleClearance(check);
            TestCrashLogAnsiDecoding(check);
            TestMapEditorSectorSizesAndReverseZeroWidthRegex(check);
            TestMapUserProfilePlaceholderAndRollback(root, check);
            TestProtectedMapMpqHeaderDegradation(root, check);
            TestMapCleanerPerFileFaultTolerance(root, check);
            TestMapFileExportExternallyDeletedSource(root, check);
            TestReplayNwgPlayableOverwriteAndIncludeChat(root, check);
            TestBatchSmartRenameIdempotency(root, check);
            TestRpgSaveFileShareDeleteSinglePackDiffAndWatcherRetry(root, check);
            TestModsViewerScansModsMpqAndMix(root, check);
            TestScreenshotAndReplayContextMenuDisabledStates(root, check);
        }
        finally
        {
            SynchronizationContext.SetSynchronizationContext(previousSync);
        }
    }

    private static void TestFirewallBlockRuleClearance(Action<bool, string> check)
    {
        string war3Exe = Path.GetFullPath(Path.Combine(Path.GetTempPath(), "wc3-fw-test", "War3.exe"));
        string envRule = @"v2.31|Action=Block|Active=TRUE|Dir=In|Profile=Public|App=%TEMP%\wc3-fw-test\War3.exe|Name=Warcraft III|";
        string literalRule = $"v2.31|Action=Block|Active=TRUE|Dir=In|Profile=Private|App={war3Exe}|Name=War3Block|";
        string[] rules = [envRule, literalRule];

        bool matchesBoth = RadminService.FirewallRuleMatchesApp(envRule, war3Exe) &&
                           RadminService.FirewallRuleMatchesApp(literalRule, war3Exe);

        string[][] cmds = RadminService.BuildFirewallDeleteCommands(war3Exe, rules);
        bool clearsLiteralInboundWithoutProfileTrap = cmds.Any(cmd =>
            cmd.Contains("delete") &&
            cmd.Contains("name=all") &&
            cmd.Contains("dir=in") &&
            cmd.Contains($"program={war3Exe}") &&
            !cmd.Any(arg => arg.StartsWith("profile=", StringComparison.OrdinalIgnoreCase)));
        bool clearsEnvVarToken = cmds.Any(cmd =>
            cmd.Contains("name=all") &&
            cmd.Contains("dir=in") &&
            cmd.Contains(@"program=%TEMP%\wc3-fw-test\War3.exe"));

        string psScript = RadminService.BuildElevatedFirewallScript(war3Exe, @"C:\Windows\System32\netsh.exe", rules);
        int deleteIdx = psScript.IndexOf("delete rule name=all dir=in", StringComparison.OrdinalIgnoreCase);
        int addIdx = psScript.IndexOf("add rule name='WC3_War3_LAN_In'", StringComparison.OrdinalIgnoreCase);
        bool psClearsBeforeAdd = deleteIdx > 0 && addIdx > deleteIdx;

        check(matchesBoth && clearsLiteralInboundWithoutProfileTrap && clearsEnvVarToken && psClearsBeforeAdd,
            "ToolsAudit P1 #9 RadminService clears all War3.exe inbound Block rules across profiles before adding Allow rules");
    }

    private static void TestCrashLogAnsiDecoding(Action<bool, string> check)
    {
        Encoding.RegisterProvider(CodePagesEncodingProvider.Instance);

        string zhTw = "魔獸爭霸記憶體不足錯誤：War3.exe 存取違規";
        byte[] big5Bytes = Encoding.GetEncoding(950).GetBytes(zhTw);
        string decodedTw = CrashLogAnalyzerService.DecodeUtf8OrSystemText(big5Bytes, fallbackCodePage: 950);

        string zhCn = "魔兽争霸地图脚本触发器异常";
        byte[] gbkBytes = Encoding.GetEncoding(936).GetBytes(zhCn);
        string decodedCn = CrashLogAnalyzerService.DecodeUtf8OrSystemText(gbkBytes, fallbackCodePage: 936);

        byte[] utf8Bom = [.. Encoding.UTF8.GetPreamble(), .. Encoding.UTF8.GetBytes(zhTw)];
        string decodedUtf8 = CrashLogAnalyzerService.DecodeUtf8OrSystemText(utf8Bom, fallbackCodePage: 950);

        check(decodedTw == zhTw && !decodedTw.Contains('\uFFFD') &&
              decodedCn == zhCn && !decodedCn.Contains('\uFFFD') &&
              decodedUtf8 == zhTw,
            "ToolsAudit P1 #10 CrashLogAnalyzerService decodes non-UTF8 ANSI crash logs without mojibake");
    }

    private static void TestMapEditorSectorSizesAndReverseZeroWidthRegex(Action<bool, string> check)
    {
        using var page = new MapEditorPage();
        var sectorBox = (ComboBox)page.FindName("sectorBox");
        var values = sectorBox.Items
            .OfType<ComboBoxItem>()
            .Select(i => i.Content?.ToString() ?? string.Empty)
            .ToArray();
        string selectedVal = (sectorBox.SelectedItem as ComboBoxItem)?.Content?.ToString() ?? string.Empty;
        bool sectorUiOk = !values.Contains("512") &&
                          values.Length >= 5 &&
                          values.All(v => uint.TryParse(v, out uint n) && n >= 1024 && (n & (n - 1)) == 0) &&
                          selectedVal == "4096";

        check(sectorUiOk,
            "ToolsAudit P1 #11 MapEditorPage sectorBox omits invalid 512 sector size and defaults to 4096");

        // P2 #10: reverse zero-width regex (^, $, lookahead) must advance cleanly and wrap instead of sticking.
        string text = "alpha\nbeta\ngamma";
        var r1 = MapEditorPage.FindRegexPosition(text, "^", text.Length, 0, forward: false, lastZeroWidthMatchIndex: -1, lastZeroWidthNeedle: null);
        var r2 = MapEditorPage.FindRegexPosition(text, "^", r1.Index, r1.Length, forward: false, lastZeroWidthMatchIndex: r1.Index, lastZeroWidthNeedle: "^");
        var r3 = MapEditorPage.FindRegexPosition(text, "^", r2.Index, r2.Length, forward: false, lastZeroWidthMatchIndex: r2.Index, lastZeroWidthNeedle: "^");
        var r4 = MapEditorPage.FindRegexPosition(text, "^", r3.Index, r3.Length, forward: false, lastZeroWidthMatchIndex: r3.Index, lastZeroWidthNeedle: "^");

        bool caretCycleOk = r1 == (11, 0) && r2 == (6, 0) && r3 == (0, 0) && r4 == (11, 0);

        var la1 = MapEditorPage.FindRegexPosition(text, "(?=beta|gamma)", text.Length, 0, forward: false, lastZeroWidthMatchIndex: -1, lastZeroWidthNeedle: null);
        var la2 = MapEditorPage.FindRegexPosition(text, "(?=beta|gamma)", la1.Index, la1.Length, forward: false, lastZeroWidthMatchIndex: la1.Index, lastZeroWidthNeedle: "(?=beta|gamma)");
        var la3 = MapEditorPage.FindRegexPosition(text, "(?=beta|gamma)", la2.Index, la2.Length, forward: false, lastZeroWidthMatchIndex: la2.Index, lastZeroWidthNeedle: "(?=beta|gamma)");
        bool lookaheadCycleOk = la1 == (11, 0) && la2 == (6, 0) && la3 == (11, 0);

        check(caretCycleOk && lookaheadCycleOk,
            "ToolsAudit P2 #10 MapEditorPage reverse zero-width regex search advances and wraps without infinite loop");
    }

    private static void TestMapUserProfilePlaceholderAndRollback(string root, Action<bool, string> check)
    {
        var b1 = new MapLaunchBinding { PlayerName = "填入ID" }.Normalize();
        var b2 = new MapLaunchBinding { PlayerName = "  填入ID  " }.Normalize();
        var b3 = new MapLaunchBinding { PlayerName = "   " }.Normalize();
        var b4 = new MapLaunchBinding { PlayerName = "  Hero01  ", CameraDistance = 2400 }.Normalize();

        check(b1.PlayerName == null && b1.IsEmpty &&
              b2.PlayerName == null && b2.IsEmpty &&
              b3.PlayerName == null && b3.IsEmpty &&
              b4.PlayerName == "Hero01" && b4.CameraDistance == 2400,
            "ToolsAudit P1 #12 MapLaunchBinding.Normalize maps blank and placeholder '填入ID' to null instead of '玩家'");

        string? prevStore = MapUserProfileStore.OverrideStorePath;
        string storePath = Path.Combine(root, "profile-rollback.json");
        string mapA = Path.Combine(root, "Maps", "Alpha.w3x");
        string mapB = Path.Combine(root, "Maps", "Beta.w3x");
        string? recentNotifiedPath = null;
        Action<string> recentHandler = p => recentNotifiedPath = p;
        MapUserProfileStore.RecentPlayedRecorded += recentHandler;
        try
        {
            MapUserProfileStore.OverrideStorePath = storePath;
            MapUserProfileStore.SetFavorite(mapA, true);
            MapUserProfileStore.SetMapNote(mapA, "original-note");
            MapUserProfileStore.RecordRecentPlayed(mapA);
            bool recentEventFired = string.Equals(recentNotifiedPath, mapA, StringComparison.OrdinalIgnoreCase);

            // Block writes by replacing the JSON file with a directory.
            File.Delete(storePath);
            Directory.CreateDirectory(storePath);

            bool toggleThrew = false;
            try { MapUserProfileStore.ToggleFavorite(mapB); }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { toggleThrew = true; }

            bool noteThrew = false;
            try { MapUserProfileStore.SetMapNote(mapA, "corrupted-note"); }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { noteThrew = true; }

            bool presetThrew = false;
            try { MapUserProfileStore.SetLaunchPreset(mapA, FeatureScenarioPreset.SoloFull); }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { presetThrew = true; }

            bool bindThrew = false;
            try { MapUserProfileStore.SetLaunchBinding(mapA, new MapLaunchBinding { PlayerName = "Tester" }); }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { bindThrew = true; }

            bool rolledBack = toggleThrew && noteThrew && presetThrew && bindThrew &&
                              !MapUserProfileStore.IsFavorite(mapB) &&
                              MapUserProfileStore.IsFavorite(mapA) &&
                              MapUserProfileStore.GetMapNote(mapA) == "original-note" &&
                              MapUserProfileStore.GetLaunchPreset(mapA) == null &&
                              MapUserProfileStore.GetLaunchBinding(mapA) == null &&
                              !string.IsNullOrWhiteSpace(MapUserProfileStore.LastSaveError);

            check(recentEventFired && rolledBack,
                "ToolsAudit P1 #13 & P2 #12 MapUserProfileStore rolls back all in-memory mutations on write failure and notifies RecentPlayedRecorded");
        }
        finally
        {
            MapUserProfileStore.RecentPlayedRecorded -= recentHandler;
            MapUserProfileStore.OverrideStorePath = prevStore;
        }
    }

    private static void TestProtectedMapMpqHeaderDegradation(string root, Action<bool, string> check)
    {
        string gameDir = Path.Combine(root, "protected-map-game");
        string mapsDir = Path.Combine(gameDir, "Maps");
        Directory.CreateDirectory(mapsDir);

        // Synthetic protected map: valid MPQ\x1A signature at 0x200 with deliberately spoofed non-power-of-two hash table size.
        string protectedPath = Path.Combine(mapsDir, "ProtectedRpg.w3x");
        byte[] protBytes = new byte[2048];
        "HM3W"u8.CopyTo(protBytes.AsSpan(0, 4));
        "MPQ\x1A"u8.CopyTo(protBytes.AsSpan(0x200, 4));
        BinaryPrimitives.WriteUInt32LittleEndian(protBytes.AsSpan(0x204, 4), 32u);     // headerSize
        BinaryPrimitives.WriteUInt32LittleEndian(protBytes.AsSpan(0x208, 4), 1024u);   // archiveSize
        BinaryPrimitives.WriteUInt16LittleEndian(protBytes.AsSpan(0x20C, 2), 0);       // formatVersion
        BinaryPrimitives.WriteUInt16LittleEndian(protBytes.AsSpan(0x20E, 2), 3);       // sectorShift
        BinaryPrimitives.WriteUInt32LittleEndian(protBytes.AsSpan(0x210, 4), 0x7FFFFu);// spoofed hashTablePos
        BinaryPrimitives.WriteUInt32LittleEndian(protBytes.AsSpan(0x214, 4), 0x7FFFFu);// spoofed blockTablePos
        BinaryPrimitives.WriteUInt32LittleEndian(protBytes.AsSpan(0x218, 4), 13u);     // non-power-of-2 hashTableSize
        BinaryPrimitives.WriteUInt32LittleEndian(protBytes.AsSpan(0x21C, 4), 13u);     // blockTableSize
        File.WriteAllBytes(protectedPath, protBytes);

        // Non-MPQ garbage file of >= 2048 bytes should still return null.
        string garbagePath = Path.Combine(mapsDir, "NotAMap.w3x");
        byte[] garbageBytes = new byte[2048];
        Encoding.ASCII.GetBytes("NOT_A_VALID_MPQ_HEADER").CopyTo(garbageBytes, 0);
        File.WriteAllBytes(garbagePath, garbageBytes);

        using var vm = new MapManagerViewModel(new QuietLogger(), new StubWarcraftService(gameDir));
        Pump(vm.Initialization, Dispatcher.CurrentDispatcher);

        bool headerDetected = MapMpqArchive.HasMpqHeader(protectedPath) && !MapMpqArchive.HasMpqHeader(garbagePath);
        var protInfo = vm.ReadMapInfoCore(protectedPath);
        var garbageInfo = vm.ReadMapInfoCore(garbagePath);
        bool listedProtected = vm.AllMaps.Any(m => m.FileName == "ProtectedRpg.w3x" && m.IsProtected) &&
                               !vm.AllMaps.Any(m => m.FileName == "NotAMap.w3x");

        check(headerDetected &&
              protInfo != null &&
              protInfo.IsProtected &&
              protInfo.MapType == "加密/受保護地圖" &&
              garbageInfo == null &&
              listedProtected,
            "ToolsAudit P1 #14 Protected RPG maps with MPQ header degrade to visible protected entry instead of vanishing");
    }

    private static void TestMapCleanerPerFileFaultTolerance(string root, Action<bool, string> check)
    {
        string gameDir = Path.Combine(root, "cleaner-partial");
        string mapsDir = Path.Combine(gameDir, "Maps");
        Directory.CreateDirectory(mapsDir);

        string mapA = Path.Combine(mapsDir, "a.w3x");
        string mapB = Path.Combine(mapsDir, "b_locked.w3x");
        string mapC = Path.Combine(mapsDir, "c.w3x");
        File.WriteAllBytes(mapA, new byte[2048]);
        File.WriteAllBytes(mapB, new byte[2048]);
        File.WriteAllBytes(mapC, new byte[2048]);

        static MapCleanupCandidate MakeCand(string path) => new()
        {
            Kind = MapCleanupKind.ExactDuplicate,
            FilePath = path,
            RelativePath = Path.GetFileName(path),
            FileName = Path.GetFileName(path),
            FileSizeBytes = 2048,
            LastWriteTime = DateTime.Now,
            Reason = "duplicate"
        };

        MapCleanupExecutionResult result;
        using (var _lockB = new FileStream(mapB, FileMode.Open, FileAccess.ReadWrite, FileShare.None))
        {
            result = MapCleanerService.ExecuteCleanupBatch(
                [MakeCand(mapA), MakeCand(mapB), MakeCand(mapC)],
                gameDir,
                moveToBackupQuarantine: true);
        }

        bool ok = result.ProcessedCount == 2 &&
                  result.FreedBytes == 4096 &&
                  result.SucceededPaths.Count == 2 &&
                  result.Failures.Count == 1 &&
                  result.Failures[0].FileName == "b_locked.w3x" &&
                  !string.IsNullOrEmpty(result.BackupDir) &&
                  File.Exists(Path.Combine(result.BackupDir!, "a.w3x")) &&
                  File.Exists(Path.Combine(result.BackupDir!, "c.w3x")) &&
                  !File.Exists(mapA) &&
                  File.Exists(mapB) &&
                  !File.Exists(mapC);

        check(ok,
            "ToolsAudit P1 #15 MapCleanerService.ExecuteCleanupBatch tolerates locked files, reports failures, and still quarantines remaining maps");
    }

    private static void TestMapFileExportExternallyDeletedSource(string root, Action<bool, string> check)
    {
        string dir = Path.Combine(root, "export-deleted-src");
        Directory.CreateDirectory(dir);
        string existingMap = Path.Combine(dir, "alive.w3x");
        string deletedMap = Path.Combine(dir, "deleted-externally.w3x");
        string destCsv = Path.Combine(dir, "report.csv");
        File.WriteAllBytes(existingMap, [77, 80, 81, 26]);
        File.WriteAllText(destCsv, "old report");

        bool exportedOk = false;
        try
        {
            MapFileExport.WriteFromMaps(destCsv, [existingMap, deletedMap], s =>
            {
                byte[] data = Encoding.UTF8.GetBytes("new report");
                s.Write(data, 0, data.Length);
            });
            exportedOk = File.ReadAllText(destCsv) == "new report";
        }
        catch
        {
            exportedOk = false;
        }

        check(exportedOk,
            "ToolsAudit P2 #11 MapFileExport.WriteFromMaps skips externally deleted source maps instead of throwing FileNotFoundException");
    }

    private static void TestReplayNwgPlayableOverwriteAndIncludeChat(string root, Action<bool, string> check)
    {
        string dir = Path.Combine(root, "replay-fixes");
        Directory.CreateDirectory(dir);

        byte[] stdW3g = BuildSyntheticW3gWithChat();
        byte[] nwgPrefix = new byte[64];
        Encoding.ASCII.GetBytes("NWG_WRAPPER_HEADER").CopyTo(nwgPrefix, 0);
        byte[] wrappedBytes = [.. nwgPrefix, .. stdW3g];

        string nwgPath = Path.Combine(dir, "match_platform.nwg");
        File.WriteAllBytes(nwgPath, wrappedBytes);

        // P2 #13: includeChat=false must skip chat parsing in case 0x20.
        var withChat = ReplayParser.TryParse(nwgPath, includeChat: true);
        var withoutChat = ReplayParser.TryParse(nwgPath, includeChat: false);
        bool chatToggleOk = withChat != null && withChat.ChatLog.Count == 1 &&
                            withoutChat != null && withoutChat.ChatLog.Count == 0 &&
                            withoutChat.IsNwg && withoutChat.HeaderOffset == 64;

        // P1 #16: PreparePlayableW3gPath strips .nwg into controlled temp .w3g starting at HeaderOffset 0.
        string tempPlayDir = Path.Combine(dir, "TempPlay");
        string playablePath = ReplayParser.PreparePlayableW3gPath(nwgPath, isNwgOrPrefixed: true, overrideTempDir: tempPlayDir);
        var playableParsed = ReplayParser.TryParse(playablePath, includeChat: false);
        bool playableStrippedOk = playablePath.EndsWith(".w3g", StringComparison.OrdinalIgnoreCase) &&
                                  File.Exists(playablePath) &&
                                  playableParsed != null &&
                                  !playableParsed.IsNwg &&
                                  playableParsed.HeaderOffset == 0;

        // P1 #17: ExportNwgToW3g overwriting source file in-place must close src before File.Move (no self-lock IOException).
        string selfOverwritePath = Path.Combine(dir, "wrapped_as_w3g.w3g");
        File.WriteAllBytes(selfOverwritePath, wrappedBytes);
        bool inPlaceSucceeded = false;
        try
        {
            ReplayParser.ExportNwgToW3g(selfOverwritePath, selfOverwritePath);
            var after = ReplayParser.TryParse(selfOverwritePath, includeChat: false);
            inPlaceSucceeded = after != null && !after.IsNwg && after.HeaderOffset == 0;
        }
        catch
        {
            inPlaceSucceeded = false;
        }

        check(chatToggleOk && playableStrippedOk && inPlaceSucceeded,
            "ToolsAudit P1 #16/#17 & P2 #13 ReplayParser respects includeChat=false, strips NWG for playback, and supports in-place ExportNwgToW3g overwrite");
    }

    private static void TestBatchSmartRenameIdempotency(string root, Action<bool, string> check)
    {
        string dir = Path.Combine(root, "smart-rename-idempotent");
        Directory.CreateDirectory(dir);

        string f1 = Path.Combine(dir, "raw_a.w3g");
        string f2 = Path.Combine(dir, "raw_b.w3g");
        File.WriteAllBytes(f1, [1, 2, 3]);
        File.WriteAllBytes(f2, [4, 5, 6]);

        static ReplaySummaryInfo MakeSummary(string path) => new()
        {
            FilePath = path,
            FileName = Path.GetFileName(path),
            MapName = "DotaTest",
            DurationMs = 600_000,
            LastWriteTime = new DateTime(2026, 10, 23, 20, 0, 0),
            Players = [new ReplayPlayerInfo { PlayerId = 1, Name = "HostA", IsHost = true }]
        };

        var firstRun = ReplayAdvancedService.BatchSmartRenameReplays([MakeSummary(f1), MakeSummary(f2)]);
        string[] afterFirst = Directory.GetFiles(dir, "*.w3g").Select(Path.GetFileName).OrderBy(x => x, StringComparer.OrdinalIgnoreCase).ToArray()!;

        var secondInputs = Directory.GetFiles(dir, "*.w3g").OrderBy(x => x, StringComparer.OrdinalIgnoreCase).Select(MakeSummary).ToList();
        var secondRun = ReplayAdvancedService.BatchSmartRenameReplays(secondInputs);
        string[] afterSecond = Directory.GetFiles(dir, "*.w3g").Select(Path.GetFileName).OrderBy(x => x, StringComparer.OrdinalIgnoreCase).ToArray()!;

        check(firstRun.RenamedCount == 2 && firstRun.SkippedCount == 0 &&
              secondRun.RenamedCount == 0 && secondRun.SkippedCount == 2 &&
              afterFirst.SequenceEqual(afterSecond) &&
              afterSecond.Any(n => n.EndsWith("-1.w3g", StringComparison.OrdinalIgnoreCase)) &&
              !afterSecond.Any(n => n.EndsWith("-2.w3g", StringComparison.OrdinalIgnoreCase)),
            "ToolsAudit P1 #18 BatchSmartRenameReplays is idempotent across repeated runs with numbered suffix collisions");
    }

    private static void TestRpgSaveFileShareDeleteSinglePackDiffAndWatcherRetry(string root, Action<bool, string> check)
    {
        string baseDir = Path.Combine(root, "rpg-audit");
        string saveDir = RpgSaveStore.GetSaveFolderPath(baseDir);
        Directory.CreateDirectory(saveDir);

        RpgSaveStore.SetIniValue(baseDir, "SSV-0-Gold", "100", "MapAlpha");
        RpgSaveStore.SetIniValue(baseDir, "SSV-0-Level", "10", "MapAlpha");
        string localSaveFile = Path.Combine(saveDir, "MapAlpha", "hero.txt");
        Directory.CreateDirectory(Path.GetDirectoryName(localSaveFile)!);
        File.WriteAllText(localSaveFile, "hero-v1");

        // 1. P1 #19: CreateSnapshotZip & ExportSingleMapSavePack tolerate concurrent handle opened with FileShare.ReadWrite | FileShare.Delete.
        string iniPath = RpgSaveStore.GetIniPath(baseDir);
        string snapZip = Path.Combine(root, "rpg-shared-snap.zip");
        string singlePackZip = Path.Combine(root, "MapAlpha.rpgmap.zip");
        string mapGroup = RpgSaveStore.ListMapGroups(RpgSaveStore.LoadAll(baseDir)).First();
        bool sharedReadOk = false;
        using (var _iniHolder = new FileStream(iniPath, FileMode.Open, FileAccess.ReadWrite, FileShare.ReadWrite | FileShare.Delete))
        using (var _saveHolder = new FileStream(localSaveFile, FileMode.Open, FileAccess.ReadWrite, FileShare.ReadWrite | FileShare.Delete))
        {
            RpgSaveStore.CreateSnapshotZip(baseDir, snapZip);
            var packCounts = RpgSaveStore.ExportSingleMapSavePack(baseDir, mapGroup, singlePackZip);
            sharedReadOk = File.Exists(snapZip) && File.Exists(singlePackZip) && packCounts.IniCount >= 2;
        }

        // Concurrent snapshot + INI writes must not suffer IniGate / FileShare.Delete sharing violations.
        bool concurrentOk = true;
        try
        {
            var writerTask = Task.Run(() =>
            {
                for (int i = 0; i < 12; i++)
                    RpgSaveStore.SetIniValue(baseDir, "SSV-0-Level", (10 + i).ToString(), "MapAlpha");
            });
            var snapTask = Task.Run(() =>
            {
                for (int i = 0; i < 8; i++)
                    RpgSaveStore.CreateSnapshotZip(baseDir, Path.Combine(root, $"rpg-conc-{i}.zip"));
            });
            Task.WaitAll(writerTask, snapTask);
        }
        catch
        {
            concurrentOk = false;
        }

        // 2. P2 #16: CompareSnapshotWithCurrent reads partial_dz_w3_plugin.ini inside *.rpgmap.zip.
        RpgSaveStore.SetIniValue(baseDir, "SSV-0-Gold", "999", "MapAlpha");
        var diffReport = RpgSaveSnapshotDiffService.CompareSnapshotWithCurrent(baseDir, singlePackZip);
        bool singlePackDiffOk = diffReport.Items.Any(i =>
            i.DiffKind == RpgSaveDiffKind.ModifiedInCurrent &&
            string.Equals(i.Key, "SSV-0-Gold", StringComparison.OrdinalIgnoreCase) &&
            i.SnapshotValue == "100" &&
            i.CurrentValue == "999");

        // 3. P1 #19: RpgSaveAutoBackupWatcher retries transient IOException locks and captures once unlocked.
        string watchDir = Path.Combine(root, "rpg-watcher-retry");
        string watchSaveDir = RpgSaveStore.GetSaveFolderPath(watchDir);
        Directory.CreateDirectory(watchSaveDir);
        string lockedSave = Path.Combine(watchSaveDir, "slot.txt");
        File.WriteAllText(lockedSave, "initial");

        string? capturedZip = null;
        using var signal = new ManualResetEventSlim(false);
        using var watcher = new RpgSaveAutoBackupWatcher(watchDir, maxRetainedAutoSnapshots: 5, debounceMs: 150, deferInitialFingerprint: false);
        watcher.SnapshotCreated += zip =>
        {
            capturedZip = zip;
            signal.Set();
        };

        using (var exclusiveLock = new FileStream(lockedSave, FileMode.Open, FileAccess.ReadWrite, FileShare.None))
        {
            byte[] updated = Encoding.UTF8.GetBytes("updated-while-locked");
            exclusiveLock.SetLength(0);
            exclusiveLock.Write(updated, 0, updated.Length);
            exclusiveLock.Flush(flushToDisk: true);
            // Also trigger a directory change event while lockedSave remains exclusively held.
            File.WriteAllText(Path.Combine(watchSaveDir, "poke.txt"), "1");

            var deadline = DateTime.UtcNow.AddMilliseconds(1800);
            while (watcher.TransientRetryScheduledCount == 0 && DateTime.UtcNow < deadline)
                Thread.Sleep(40);
        }

        bool retryOccurred = watcher.TransientRetryScheduledCount > 0;
        bool capturedAfterUnlock = signal.Wait(3500) && !string.IsNullOrEmpty(capturedZip) && File.Exists(capturedZip);

        check(sharedReadOk && concurrentOk && singlePackDiffOk && retryOccurred && capturedAfterUnlock,
            "ToolsAudit P1 #19 & P2 #16 RpgSaveStore uses FileShare.Delete + IniGate, Diff reads partial_dz_w3_plugin.ini, and Watcher retries locked saves");
    }

    private static void TestModsViewerScansModsMpqAndMix(string root, Action<bool, string> check)
    {
        string gameDir = Path.Combine(root, "mods-scan-test");
        string modsDir = Path.Combine(gameDir, "Mods");
        Directory.CreateDirectory(modsDir);
        File.WriteAllBytes(Path.Combine(modsDir, "helper.dll"), [1, 2]);
        File.WriteAllBytes(Path.Combine(modsDir, "skin.mpq"), [3, 4]);
        File.WriteAllBytes(Path.Combine(modsDir, "voice.mix"), [5, 6]);

        var viewer = new ModsViewer { InstallPathOverride = gameDir };
        Pump(viewer.RefreshFilesAndProfilesAsync(), Dispatcher.CurrentDispatcher);
        var list = (ListView)viewer.FindName("listView1");
        var names = list.Items.Cast<object>()
            .Select(item => item.GetType().GetProperty("OriginalName")?.GetValue(item)?.ToString() ?? string.Empty)
            .ToHashSet(StringComparer.OrdinalIgnoreCase);

        check(names.Contains("helper.dll") && names.Contains("skin.mpq") && names.Contains("voice.mix"),
            "ToolsAudit P2 #7 ModsViewer scans Mods\\*.mpq and Mods\\*.mix alongside *.dll");
    }

    private static void TestScreenshotAndReplayContextMenuDisabledStates(string root, Action<bool, string> check)
    {
        string shotDir = Path.Combine(root, "shot-menu-test");
        Directory.CreateDirectory(shotDir);
        string pngFile = Path.Combine(shotDir, "a.png");
        string tgaFile = Path.Combine(shotDir, "b.tga");
        File.WriteAllBytes(pngFile, [0x89, 0x50, 0x4E, 0x47]);
        File.WriteAllBytes(tgaFile, new byte[32]);

        using var shotPage = new ScreenshotManagerPage();
        var shotList = (ListView)shotPage.FindName("shotListView");
        var convertMenu = (MenuItem)shotPage.FindName("convertShotPngMenuItem");
        var pngItem = new ScreenshotItemInfo { FilePath = pngFile, FileName = "a.png", Extension = ".png", FileSizeBytes = 4, LastWriteTime = DateTime.Now };
        var tgaItem = new ScreenshotItemInfo { FilePath = tgaFile, FileName = "b.tga", Extension = ".tga", FileSizeBytes = 32, LastWriteTime = DateTime.Now };
        shotList.ItemsSource = new[] { pngItem, tgaItem };

        bool initialDisabled = !convertMenu.IsEnabled;
        shotList.SelectedItem = pngItem;
        bool disabledForPng = !convertMenu.IsEnabled;
        shotList.SelectedItem = tgaItem;
        bool enabledForTga = convertMenu.IsEnabled;

        var replayPage = new ReplayManagerPage { BasePathOverride = root };
        var replayList = (ListView)replayPage.FindName("replayListView");
        var exportMenu = (MenuItem)replayPage.FindName("exportW3gMenuItem");
        var stdItem = new ReplayListItem
        {
            Summary = new ReplaySummaryInfo { FilePath = Path.Combine(root, "s.w3g"), FileName = "s.w3g", IsNwg = false, HeaderOffset = 0 }
        };
        var nwgItem = new ReplayListItem
        {
            Summary = new ReplaySummaryInfo { FilePath = Path.Combine(root, "p.nwg"), FileName = "p.nwg", IsNwg = true, HeaderOffset = 64 }
        };
        replayList.ItemsSource = new[] { stdItem, nwgItem };
        bool replayInitialDisabled = !exportMenu.IsEnabled;
        replayList.SelectedItem = stdItem;
        bool replayDisabledForStd = !exportMenu.IsEnabled;
        replayList.SelectedItem = nwgItem;
        bool replayEnabledForNwg = exportMenu.IsEnabled;

        check(initialDisabled && disabledForPng && enabledForTga &&
              replayInitialDisabled && replayDisabledForStd && replayEnabledForNwg,
            "ToolsAudit P1 #17 & P2 #15 Context menu convert items disable accurately for standard .w3g and non-.tga screenshots");
    }

    private static byte[] BuildSyntheticW3gWithChat()
    {
        using var payload = new MemoryStream();
        payload.Write([0x10, 0x01, 0x00, 0x00]);
        payload.WriteByte(0x00);
        payload.WriteByte(0x01);
        payload.Write(Encoding.UTF8.GetBytes("HostHero\0"));
        payload.WriteByte(0x01);
        payload.WriteByte(0x00);
        payload.Write(Encoding.UTF8.GetBytes("TestRoom\0"));
        payload.WriteByte(0x00);

        var statRaw = new List<byte>();
        for (int i = 0; i < 13; i++) statRaw.Add(0x01);
        statRaw.AddRange(Encoding.UTF8.GetBytes(@"Maps\Download\TestMap.w3x"));
        statRaw.Add(0x00);
        statRaw.AddRange(Encoding.UTF8.GetBytes("Maker"));
        statRaw.Add(0x00);
        payload.Write(EncodeStatString(statRaw));
        payload.WriteByte(0x00);

        Span<byte> u32 = stackalloc byte[4];
        Span<byte> u16 = stackalloc byte[2];
        BinaryPrimitives.WriteUInt32LittleEndian(u32, 1);
        payload.Write(u32);
        BinaryPrimitives.WriteUInt32LittleEndian(u32, 0x09);
        payload.Write(u32);
        BinaryPrimitives.WriteUInt32LittleEndian(u32, 0);
        payload.Write(u32);

        payload.WriteByte(0x1F);
        BinaryPrimitives.WriteUInt16LittleEndian(u16, 2);
        payload.Write(u16);
        BinaryPrimitives.WriteUInt16LittleEndian(u16, 5000);
        payload.Write(u16);

        byte[] msgBytes = Encoding.UTF8.GetBytes("-secretcode\0");
        ushort chatByteCount = (ushort)(1 + 4 + msgBytes.Length);
        payload.WriteByte(0x20);
        payload.WriteByte(0x01);
        BinaryPrimitives.WriteUInt16LittleEndian(u16, chatByteCount);
        payload.Write(u16);
        payload.WriteByte(0x20);
        BinaryPrimitives.WriteUInt32LittleEndian(u32, 0);
        payload.Write(u32);
        payload.Write(msgBytes);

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
        BinaryPrimitives.WriteUInt32LittleEndian(hdr.AsSpan(60, 4), 5000u);
        fileMs.Write(hdr);

        Span<byte> blkHdr = stackalloc byte[8];
        BinaryPrimitives.WriteUInt16LittleEndian(blkHdr[..2], (ushort)compBlock.Length);
        BinaryPrimitives.WriteUInt16LittleEndian(blkHdr.Slice(2, 2), (ushort)rawBlock.Length);
        fileMs.Write(blkHdr);
        fileMs.Write(compBlock);
        return fileMs.ToArray();
    }

    private static byte[] EncodeStatString(IReadOnlyList<byte> raw)
    {
        var result = new List<byte>(raw.Count + (raw.Count / 7) + 2);
        for (int i = 0; i < raw.Count; i += 7)
        {
            byte mask = 1;
            int maskPos = result.Count;
            result.Add(0);
            int chunk = Math.Min(7, raw.Count - i);
            for (int j = 0; j < chunk; j++)
            {
                byte b = raw[i + j];
                if ((b % 2) == 0)
                {
                    result.Add((byte)(b + 1));
                }
                else
                {
                    mask |= (byte)(1 << (j + 1));
                    result.Add(b);
                }
            }
            result[maskPos] = mask;
        }
        return result.ToArray();
    }

    private static void Pump(Task task, Dispatcher dispatcher)
    {
        if (!task.IsCompleted)
        {
            var frame = new DispatcherFrame();
            _ = task.ContinueWith(_ => dispatcher.BeginInvoke(new Action(() => frame.Continue = false)), TaskScheduler.Default);
            Dispatcher.PushFrame(frame);
        }
        task.GetAwaiter().GetResult();
    }

    private sealed class StubWarcraftService(string basePath) : IWarcraftService
    {
        public Task<string> GetInstallPathAsync() => Task.FromResult(basePath);
        public Task UpdateEverConfigAsync(string a, string b, string? c = null) => Task.CompletedTask;
        public Task UpdateRegistryAsync(string a, string b) => Task.CompletedTask;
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
