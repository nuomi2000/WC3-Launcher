using System.Buffers.Binary;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using war3apienvWPF;
using war3launcherWPF;
using war3launcherWPF.Config;
using war3launcherWPF.Services;
using war3launcherWPF.Services.Interfaces;
using war3launcherWPF.ViewModels;

internal static class Round26CodeReviewTests
{
    [DllImport("imagehlp.dll", CharSet = CharSet.Unicode)]
    private static extern uint MapFileAndCheckSumW(string filename, out uint headerSum, out uint checkSum);

    public static void Run(string fixture, Action<bool, string> check)
    {
        string root = Path.Combine(fixture, "round26-review");
        Directory.CreateDirectory(root);

        TestP04ZeroByteEncryptedMpqRename(root, check);
        TestP119ModProfileDoubleDotAndRollback(root, check);
        TestP120RpgSaveAdsRollbackAndCorruptBackup(root, check);
        TestP123CaptureEffectiveWfeExplicitQuickChatOptOut(root, check);
        TestP125LargeAddressAwareChecksumAndForceIntegrity(root, check);
        TestP126BackupInstalledThemesRollbackAndReadOnlyDir(root, check);
        TestP219ReplayInvalidPathAndCacheV2(root, check);
        TestP221ProfileMigrationOver50Profiles(root, check);
        TestP222MapCleanerSebakTimestampFormat(root, check);
        TestP223EnvironmentHealthReadOnlyNoExtraction(root, check);
        TestP226CustomFontReservedDeviceNames(check);
        TestP230MapEditorRegexSearchIndexZero(check);
        TestSodaFatRuntimeAndWakeDefense(root, check);
    }

    private static void TestP04ZeroByteEncryptedMpqRename(string root, Action<bool, string> check)
    {
        string dir = Path.Combine(root, "p04-mpq");
        Directory.CreateDirectory(dir);
        string mapPath = Path.Combine(dir, "ZeroEnc.w3x");

        byte[] w3i = W3iMapInfo.CreateMinimal("R26 ZeroEnc", "Author", "Desc", "1-2", 2);
        using (var fs = File.Create(mapPath))
        {
            MapMpqArchive.Create(fs, new[]
            {
                new MpqFileSpec("war3map.w3i", w3i),
                new MpqFileSpec("empty_secret.txt", Array.Empty<byte>(), MpqFileFlags.Exists | MpqFileFlags.Encrypted),
                new MpqFileSpec("empty_fixkey.txt", Array.Empty<byte>(), MpqFileFlags.Exists | MpqFileFlags.Encrypted | MpqFileFlags.BlockOffsetAdjustedKey),
                new MpqFileSpec("(listfile)", Encoding.UTF8.GetBytes("war3map.w3i\r\nempty_secret.txt\r\nempty_fixkey.txt\r\n"))
            });
        }

        // Verify both 0-byte MPQ entries genuinely carry MPQ_FILE_ENCRYPTED (0x00010000) / FIX_KEY (0x00020000)
        // before renaming through StormLib's RecryptFileData path.
        bool preEncryptedOk = false;
        bool preFixKeyOk = false;
        bool renamedSecretOk = false;
        bool renamedFixKeyOk = false;
        int readSecretLen = -1;
        int readFixKeyLen = -1;
        using (var editor = new MapArchiveEditor(mapPath) { ReadOnly = false })
        {
            var secretEntry = editor.GetEntries().FirstOrDefault(e =>
                e.Name.Equals("empty_secret.txt", StringComparison.OrdinalIgnoreCase));
            var fixKeyEntry = editor.GetEntries().FirstOrDefault(e =>
                e.Name.Equals("empty_fixkey.txt", StringComparison.OrdinalIgnoreCase));

            preEncryptedOk = secretEntry != null && secretEntry.Size == 0 && (secretEntry.Flags & 0x00010000u) != 0;
            preFixKeyOk = fixKeyEntry != null && fixKeyEntry.Size == 0 &&
                          (fixKeyEntry.Flags & 0x00010000u) != 0 && (fixKeyEntry.Flags & 0x00020000u) != 0;

            if (secretEntry != null)
            {
                editor.RenameEntry(secretEntry, "renamed_empty.txt");
                var afterSecret = editor.GetEntries().FirstOrDefault(e =>
                    e.Name.Equals("renamed_empty.txt", StringComparison.OrdinalIgnoreCase));
                renamedSecretOk = afterSecret != null && (afterSecret.Flags & 0x00010000u) != 0;
                readSecretLen = editor.ReadEntry("renamed_empty.txt").Length;
            }

            if (fixKeyEntry != null)
            {
                var refreshedFixKey = editor.GetEntries().FirstOrDefault(e =>
                    e.Name.Equals("empty_fixkey.txt", StringComparison.OrdinalIgnoreCase));
                if (refreshedFixKey != null)
                {
                    editor.RenameEntry(refreshedFixKey, "renamed_fixkey.txt");
                    var afterFixKey = editor.GetEntries().FirstOrDefault(e =>
                        e.Name.Equals("renamed_fixkey.txt", StringComparison.OrdinalIgnoreCase));
                    renamedFixKeyOk = afterFixKey != null && (afterFixKey.Flags & 0x00010000u) != 0;
                    readFixKeyLen = editor.ReadEntry("renamed_fixkey.txt").Length;
                }
            }
        }

        check(preEncryptedOk && preFixKeyOk && renamedSecretOk && renamedFixKeyOk && readSecretLen == 0 && readFixKeyLen == 0,
            "Round 26 P0-4 / VR-02 MapArchiveNative safely renames genuine 0-byte encrypted & FixKey MPQ entries without heap corruption");
    }

    private static void TestP119ModProfileDoubleDotAndRollback(string root, Action<bool, string> check)
    {
        // 1. Filename containing ".." inside a segment is valid; ".." path traversal segment is rejected.
        check(ModProfileStore.IsAllowedModRelativePath("Extensions/Hero..v2.mpq") &&
              ModProfileStore.IsAllowedModRelativePath("Mods/My..Skin.mpq") &&
              !ModProfileStore.IsAllowedModRelativePath("Extensions/../War3.exe") &&
              !ModProfileStore.IsAllowedModRelativePath("../evil.mpq") &&
              !ModProfileStore.IsAllowedModRelativePath("Extensions/.."),
            "Round 26 P1-19 ModProfileStore allows filenames containing '..' while blocking '..' traversal segments");

        // 2. ApplyStatesSnapshot rolls back earlier renames if a later target is locked.
        string gameDir = Path.Combine(root, "p119-rollback");
        string extDir = Path.Combine(gameDir, "Extensions");
        Directory.CreateDirectory(extDir);
        string modA = Path.Combine(extDir, "A_First.mpq");
        string modB = Path.Combine(extDir, "B_Second.mpq");
        File.WriteAllBytes(modA, Encoding.UTF8.GetBytes("modA"));
        File.WriteAllBytes(modB, Encoding.UTF8.GetBytes("modB"));

        var desired = new Dictionary<string, bool>(StringComparer.OrdinalIgnoreCase)
        {
            ["Extensions/A_First.mpq"] = false,
            ["Extensions/B_Second.mpq"] = false
        };

        bool threwOnLock = false;
        using (var lockB = new FileStream(modB, FileMode.Open, FileAccess.Read, FileShare.None))
        {
            try
            {
                ModProfileStore.ApplyStatesSnapshot(desired, gameDir);
            }
            catch (IOException)
            {
                threwOnLock = true;
            }
        }

        check(threwOnLock && File.Exists(modA) && !File.Exists(modA + ".disabled") && File.Exists(modB),
            "Round 26 P1-19 ModProfileStore.ApplyStatesSnapshot rolls back already-toggled mods on mid-batch failure");

        // 3. Corrupt JSON store creates .corrupt backup instead of silently discarding
        string? prevOverride = ModProfileStore.OverrideStorePath;
        string corruptStore = Path.Combine(root, "p119-corrupt-mods.json");
        File.WriteAllText(corruptStore, "{ broken json !!!", Encoding.UTF8);
        try
        {
            ModProfileStore.OverrideStorePath = corruptStore;
            var list = ModProfileStore.ListProfiles();
            bool backedUp = Directory.GetFiles(root, "p119-corrupt-mods.json.corrupt-*").Length > 0;
            check(list.Count == 0 && backedUp,
                "Round 26 P1-22 ModProfileStore backs up corrupt store file as .corrupt-* before recovering");
        }
        finally
        {
            ModProfileStore.OverrideStorePath = prevOverride;
        }
    }

    private static void TestP120RpgSaveAdsRollbackAndCorruptBackup(string root, Action<bool, string> check)
    {
        string gameDir = Path.Combine(root, "p120-rpg");
        Directory.CreateDirectory(gameDir);

        // 1. Batch upsert via MigratePlayerSlot (120 keys) preserves order & comments cleanly
        string iniPath = RpgSaveStore.GetIniPath(gameDir);
        var sb = new StringBuilder();
        sb.AppendLine("; header comment");
        sb.AppendLine("[default]");
        for (int i = 0; i < 120; i++)
            sb.AppendLine($"ssv-0-MAPA_KEY{i:D3}=VAL_{i}");
        File.WriteAllText(iniPath, sb.ToString(), new UTF8Encoding(false));

        int migrated = RpgSaveStore.MigratePlayerSlot(gameDir, fromSlot: 0, toSlot: 1, overwriteExisting: true);
        string updatedIni = File.ReadAllText(iniPath, Encoding.UTF8);
        check(migrated == 120 &&
              updatedIni.Contains("; header comment", StringComparison.Ordinal) &&
              updatedIni.Contains("ssv-1-MAPA_KEY000=VAL_0", StringComparison.Ordinal) &&
              updatedIni.Contains("ssv-1-MAPA_KEY119=VAL_119", StringComparison.Ordinal),
            "Round 26 P1-20 RpgSaveStore batch upsert migrates 120 keys in O(N) while preserving comments");

        // 2. RestoreSnapshotZip rejects Alternate Data Stream ':' in Save entry paths
        string adsZip = Path.Combine(root, "p120-ads.zip");
        using (var archive = ZipFile.Open(adsZip, ZipArchiveMode.Create))
        {
            var e = archive.CreateEntry("Save/evil.txt:hidden");
            using var w = new StreamWriter(e.Open(), Encoding.UTF8);
            w.Write("ads");
        }
        bool rejectedAds = false;
        try { RpgSaveStore.RestoreSnapshotZip(gameDir, adsZip); }
        catch (InvalidDataException) { rejectedAds = true; }
        check(rejectedAds,
            "Round 26 P1-20 RpgSaveStore.RestoreSnapshotZip rejects NTFS Alternate Data Stream ':' paths");

        // 3. RestoreSnapshotZip rolls back already-extracted files if a later entry fails
        string rollbackGame = Path.Combine(root, "p120-restore-rb");
        string saveDir = Path.Combine(rollbackGame, "Save");
        Directory.CreateDirectory(saveDir);
        string fileA = Path.Combine(saveDir, "a.w3v");
        string fileB = Path.Combine(saveDir, "b.w3v");
        File.WriteAllText(fileA, "ORIGINAL_A", Encoding.UTF8);
        File.WriteAllText(fileB, "ORIGINAL_B", Encoding.UTF8);

        string rbZip = Path.Combine(root, "p120-rb.zip");
        using (var archive = ZipFile.Open(rbZip, ZipArchiveMode.Create))
        {
            using (var w = new StreamWriter(archive.CreateEntry("Save/a.w3v").Open(), Encoding.UTF8)) w.Write("NEW_A");
            using (var w = new StreamWriter(archive.CreateEntry("Save/b.w3v").Open(), Encoding.UTF8)) w.Write("NEW_B");
        }

        bool restoreFailed = false;
        using (var lockB = new FileStream(fileB, FileMode.Open, FileAccess.Read, FileShare.None))
        {
            try { RpgSaveStore.RestoreSnapshotZip(rollbackGame, rbZip); }
            catch (IOException) { restoreFailed = true; }
        }
        check(restoreFailed && File.ReadAllText(fileA, Encoding.UTF8) == "ORIGINAL_A" &&
              File.ReadAllText(fileB, Encoding.UTF8) == "ORIGINAL_B",
            "Round 26 P1-20 RpgSaveStore.RestoreSnapshotZip rolls back overwritten Save files when a later file fails");
    }

    private static void TestP123CaptureEffectiveWfeExplicitQuickChatOptOut(string root, Action<bool, string> check)
    {
        string dir = Path.Combine(root, "p123-quickchat");
        Directory.CreateDirectory(dir);
        var cfg = ConfigValidator.GetDefaultConfig();
        cfg.Cheat = true;
        cfg.Wfe.QuickChat = false;
        cfg.SharedChat = new SharedChatSettings
        {
            Bindings =
            [
                new SharedChatBinding { Backend = 0, Enabled = true, Key = "F6", Text = "Hello" }
            ]
        };
        var cfgService = new InMemoryConfigService(cfg);
        var vm = new MainViewModel(new DummyVpn(), cfgService, new DummyWarcraft(dir), new QuietLogger(), dir);
        Pump(vm.Initialization);

        // Saving an unrelated setting while Wfe.QuickChat is explicitly false must keep QuickChat == false
        vm.Wfe.LanDelayMs = 45;
        Pump(vm.SaveSharedSettingsAsync());
        check(!cfgService.Current.Wfe.QuickChat,
            "Round 26 P1-23 CaptureEffectiveWfe preserves explicit Wfe.QuickChat=false opt-out even with pre-existing enabled SharedChat rows");
    }

    private static void TestP125LargeAddressAwareChecksumAndForceIntegrity(string root, Action<bool, string> check)
    {
        byte[] reference = LoadReferenceExecutable();
        int pe = BinaryPrimitives.ReadInt32LittleEndian(reference.AsSpan(0x3c));
        int flagsOffset = pe + 22;
        int checkSumOffset = pe + 24 + 64;
        int dllCharOffset = pe + 24 + 70;

        // 1. Non-zero PE CheckSum matches Windows imagehlp MapFileAndCheckSumW bit-for-bit after LAA enable
        string dir1 = Path.Combine(root, "p125-cs");
        Directory.CreateDirectory(dir1);
        byte[] exe1 = (byte[])reference.Clone();
        ushort oldFlags = (ushort)(BinaryPrimitives.ReadUInt16LittleEndian(exe1.AsSpan(flagsOffset)) & ~0x20);
        BinaryPrimitives.WriteUInt16LittleEndian(exe1.AsSpan(flagsOffset), oldFlags);
        string exe1Path = Path.Combine(dir1, "War3.exe");
        File.WriteAllBytes(exe1Path, exe1);

        var res1 = LargeAddressAwareService.Enable(dir1);
        uint mapRet = MapFileAndCheckSumW(exe1Path, out uint headerSum, out uint computedSum);
        check(res1.Changed && mapRet == 0 && headerSum != 0 && headerSum == computedSum,
            "Round 26 P1-25 LargeAddressAwareService updates OptionalHeader.CheckSum matching imagehlp MapFileAndCheckSumW");

        // 2. Zero PE CheckSum remains 0 after LAA enable
        string dir2 = Path.Combine(root, "p125-zero-cs");
        Directory.CreateDirectory(dir2);
        byte[] exe2 = (byte[])exe1.Clone();
        BinaryPrimitives.WriteUInt32LittleEndian(exe2.AsSpan(checkSumOffset), 0u);
        string exe2Path = Path.Combine(dir2, "War3.exe");
        File.WriteAllBytes(exe2Path, exe2);
        var res2 = LargeAddressAwareService.Enable(dir2);
        byte[] updated2 = File.ReadAllBytes(exe2Path);
        check(res2.Changed && BinaryPrimitives.ReadUInt32LittleEndian(updated2.AsSpan(checkSumOffset)) == 0u,
            "Round 26 P1-25 LargeAddressAwareService keeps zero OptionalHeader.CheckSum as 0");

        // 3. IMAGE_DLLCHARACTERISTICS_FORCE_INTEGRITY (0x0080) is rejected unchanged with no backup
        string dir3 = Path.Combine(root, "p125-force-int");
        Directory.CreateDirectory(dir3);
        byte[] exe3 = (byte[])exe1.Clone();
        ushort dllChar = BinaryPrimitives.ReadUInt16LittleEndian(exe3.AsSpan(dllCharOffset));
        BinaryPrimitives.WriteUInt16LittleEndian(exe3.AsSpan(dllCharOffset), (ushort)(dllChar | 0x0080));
        string exe3Path = Path.Combine(dir3, "War3.exe");
        File.WriteAllBytes(exe3Path, exe3);

        bool validateRejected = false, enableRejected = false;
        try { LargeAddressAwareService.Validate(dir3); } catch (IOException) { validateRejected = true; }
        try { LargeAddressAwareService.Enable(dir3); } catch (IOException) { enableRejected = true; }
        check(validateRejected && enableRejected &&
              File.ReadAllBytes(exe3Path).SequenceEqual(exe3) &&
              !Directory.Exists(Path.Combine(dir3, "Backups")),
            "Round 26 P1-25 LargeAddressAwareService rejects FORCE_INTEGRITY executables without modifying or creating backups");
    }

    private static void TestP126BackupInstalledThemesRollbackAndReadOnlyDir(string root, Action<bool, string> check)
    {
        string resRoot = Path.Combine(root, "p126-res");
        string themeDir = Path.Combine(resRoot, "u1", "UI", "Custom");
        Directory.CreateDirectory(themeDir);
        File.WriteAllText(Path.Combine(themeDir, "a.blp"), "a");
        File.WriteAllText(Path.Combine(themeDir, "b.blp"), "b");

        string gameDir = Path.Combine(root, "p126-game");
        string gameUi = Path.Combine(gameDir, "UI", "Custom");
        Directory.CreateDirectory(gameUi);
        string gA = Path.Combine(gameUi, "a.blp");
        string gB = Path.Combine(gameUi, "b.blp");
        File.WriteAllText(gA, "game-a");
        File.WriteAllText(gB, "game-b");

        // Lock b.blp so moving it fails -> a.blp must roll back to gameDir
        bool threw = false;
        using (var lockB = new FileStream(gB, FileMode.Open, FileAccess.Read, FileShare.None))
        {
            try
            {
                FileCopyService.BackupInstalledThemesAsync(resRoot, gameDir).GetAwaiter().GetResult();
            }
            catch (IOException)
            {
                threw = true;
            }
        }
        check(threw && File.Exists(gA) && File.Exists(gB),
            "Round 26 P1-26 FileCopyService.BackupInstalledThemesAsync rolls back moved theme files on mid-backup failure");

        // Unlocked with ReadOnly attribute on parent folder succeeds cleanly
        var dirInfo = new DirectoryInfo(gameUi);
        dirInfo.Attributes |= FileAttributes.ReadOnly;
        try
        {
            FileCopyService.BackupInstalledThemesAsync(resRoot, gameDir).GetAwaiter().GetResult();
            check(!File.Exists(gA) && !File.Exists(gB),
                "Round 26 P1-26 FileCopyService.BackupInstalledThemesAsync succeeds even with ReadOnly theme directories");
        }
        finally
        {
            if (Directory.Exists(gameUi))
                new DirectoryInfo(gameUi).Attributes &= ~FileAttributes.ReadOnly;
        }
    }

    private static void TestP219ReplayInvalidPathAndCacheV2(string root, Action<bool, string> check)
    {
        string gameDir = Path.Combine(root, "p219-replay");
        Directory.CreateDirectory(Path.Combine(gameDir, "Maps"));

        // 1. CheckMapAvailability does not throw on illegal path/filename characters in replay MapPath
        bool noThrow = false;
        ReplayMapAvailability? avail1 = null;
        ReplayMapAvailability? avail2 = null;
        try
        {
            avail1 = ReplayAdvancedService.CheckMapAvailability(gameDir, "Maps\\Download\\Bad|Name.w3x");
            avail2 = ReplayAdvancedService.CheckMapAvailability(gameDir, "Maps\\Download\\Bad<1>?.w3x");
            noThrow = avail1 != null && avail2 != null;
        }
        catch { noThrow = false; }
        check(noThrow && avail1!.Status == ReplayMapStatusKind.UnknownMapPath && avail2!.Status == ReplayMapStatusKind.UnknownMapPath,
            "Round 26 P2-19 ReplayAdvancedService.CheckMapAvailability rejects illegal path/filename characters safely");

        // 2. ReplayMetadataCacheStore v2 round-trips rich player/outcome/APM fields
        string? prevCache = ReplayMetadataCacheStore.OverrideCachePath;
        string cacheFile = Path.Combine(root, "p219-cache.json");
        string dummyRep = Path.Combine(root, "p219-sample.w3g");
        File.WriteAllBytes(dummyRep, new byte[128]);
        var fi = new FileInfo(dummyRep);
        try
        {
            ReplayMetadataCacheStore.OverrideCachePath = cacheFile;
            var original = new ReplaySummaryInfo
            {
                FilePath = dummyRep,
                FileName = fi.Name,
                VersionText = "1.27a",
                PatchNumber = 27,
                BuildNumber = 6059,
                DurationMs = 600_000,
                HeaderOffset = 16,
                MapName = "DotA",
                MapPath = @"Maps\Download\DotA.w3x",
                InferredWinningTeam = 1,
                OutcomeSummary = "隊伍 2 獲勝",
                Players =
                [
                    new ReplayPlayerInfo
                    {
                        PlayerId = 1,
                        Name = "HeroOne",
                        Team = 1,
                        Race = "人族",
                        IsHost = true,
                        ActionCount = 450,
                        Apm = 120,
                        PeakApm = 190,
                        MinuteApms = [100, 140, 190],
                        AbilityActions = 80,
                        SelectionActions = 150,
                        HotkeyActions = 90,
                        OtherActions = 130,
                        LeaveTimeMs = 595_000,
                        LeaveResult = 9,
                        OutcomeTag = "勝"
                    }
                ]
            };
            ReplayMetadataCacheStore.Put(fi, original);
            ReplayMetadataCacheStore.FlushIfDirty();

            // Reload fresh from disk by toggling override path
            ReplayMetadataCacheStore.OverrideCachePath = Path.Combine(root, "p219-other.json");
            ReplayMetadataCacheStore.OverrideCachePath = cacheFile;
            bool hit = ReplayMetadataCacheStore.TryGet(fi, out var loaded);
            var p = loaded?.Players.FirstOrDefault();
            check(hit && loaded != null && loaded.HeaderOffset == 16 &&
                  loaded.InferredWinningTeam == 1 && loaded.OutcomeSummary == "隊伍 2 獲勝" &&
                  p != null && p.PeakApm == 190 && p.MinuteApms.SequenceEqual([100, 140, 190]) &&
                  p.AbilityActions == 80 && p.LeaveTimeMs == 595_000 && p.OutcomeTag == "勝",
                "Round 26 P2-19 ReplayMetadataCacheStore schema v2 persists and reloads APM curve, action breakdown, and outcome fields");
        }
        finally
        {
            ReplayMetadataCacheStore.OverrideCachePath = prevCache;
        }
    }

    private static void TestP221ProfileMigrationOver50Profiles(string root, Action<bool, string> check)
    {
        string gameDir = Path.Combine(root, "p221-game");
        Directory.CreateDirectory(gameDir);
        string? prevProfileStore = LauncherProfileStore.OverrideStorePath;
        string targetStore = Path.Combine(root, "p221-profiles.json");
        try
        {
            LauncherProfileStore.OverrideStorePath = targetStore;
            string zipPath = Path.Combine(root, "p221-over50.wc3profile.zip");
            string defaultCfgJson = ConfigurationJson.Serialize(ConfigValidator.GetDefaultConfig());
            var docObj = new
            {
                Version = 1,
                Profiles = Enumerable.Range(0, 55).Select(i => new NamedLauncherProfile
                {
                    Name = $"Profile_{i:D2}",
                    UpdatedUtcTicks = DateTime.UtcNow.Ticks,
                    ConfigJson = defaultCfgJson
                }).ToList()
            };

            using (var archive = ZipFile.Open(zipPath, ZipArchiveMode.Create))
            {
                using (var w = new StreamWriter(archive.CreateEntry("manifest.json").Open(), Encoding.UTF8))
                    w.Write(JsonSerializer.Serialize(new ProfileBundleManifest
                    {
                        FormatVersion = 1,
                        SourceBasePath = gameDir,
                        NamedProfileCount = 55
                    }));
                using (var w = new StreamWriter(archive.CreateEntry("profiles/LauncherProfiles.v1.json").Open(), Encoding.UTF8))
                    w.Write(JsonSerializer.Serialize(docObj));
            }

            var (sections, _) = ProfileMigrationService.ImportBundle(zipPath, gameDir, new ProfileImportOptions
            {
                ImportLauncherConfig = false,
                ImportNamedProfiles = true,
                ImportMapProfilesAndNotes = false,
                ImportModProfiles = false,
                ImportRpgSaves = false
            });
            int importedCount = LauncherProfileStore.ListProfileNames().Count;
            check(importedCount == 50 &&
                  sections.Any(s => s.Contains("5 組超過 50 組上限已略過", StringComparison.Ordinal)),
                "Round 26 P2-21 ProfileMigrationService caps >50 named profiles cleanly with skip summary instead of aborting");
        }
        finally
        {
            LauncherProfileStore.OverrideStorePath = prevProfileStore;
        }
    }

    private static void TestP222MapCleanerSebakTimestampFormat(string root, Action<bool, string> check)
    {
        string mapsDir = Path.Combine(root, "p222-maps");
        Directory.CreateDirectory(mapsDir);

        string liveMap = Path.Combine(mapsDir, "Live.w3x");
        File.WriteAllBytes(liveMap, new byte[2048]);
        string liveSebak = Path.Combine(mapsDir, "Live.w3x.sebak.20261120_120000");
        File.WriteAllBytes(liveSebak, new byte[2048]);

        string orphanSebak = Path.Combine(mapsDir, "DeletedMap.w3x.sebak.20261120_120001");
        File.WriteAllBytes(orphanSebak, new byte[2048]);

        var scan = MapCleanerService.ScanMapsDirectory(mapsDir, _ => false);
        check(scan.OrphanedBackupCount == 1 &&
              scan.Candidates.Any(c => c.Kind == MapCleanupKind.OrphanedBackup && c.FilePath == orphanSebak) &&
              scan.Candidates.All(c => c.FilePath != liveSebak),
            "Round 26 P2-22 MapCleanerService detects MapArchiveEditor *.w3x.sebak.<timestamp> orphaned backups while keeping live backups");
    }

    private static void TestP223EnvironmentHealthReadOnlyNoExtraction(string root, Action<bool, string> check)
    {
        string gameDir = Path.Combine(root, "p223-health-" + Guid.NewGuid().ToString("N")[..8]);
        Directory.CreateDirectory(gameDir);

        string runtimeDir = SodaFatRuntime.GetRuntimeDirectory(gameDir);
        if (Directory.Exists(runtimeDir)) Directory.Delete(runtimeDir, recursive: true);

        // Place valid-looking SodaFat.mix (>64KB with MZ header) without running extraction
        byte[] fakeMix = new byte[80 * 1024];
        fakeMix[0] = (byte)'M';
        fakeMix[1] = (byte)'Z';
        File.WriteAllBytes(Path.Combine(gameDir, "SodaFat.mix"), fakeMix);

        var report = EnvironmentHealthService.InspectExtended(gameDir);
        var launchItem = report.Items.Single(i => i.Category.Contains("war3launch", StringComparison.Ordinal));
        check(!Directory.Exists(runtimeDir) && launchItem.IsHealthy,
            "Round 26 P2-23 EnvironmentHealthService.InspectExtended is strictly read-only and never extracts SodaFat.mix");
    }

    private static void TestP226CustomFontReservedDeviceNames(Action<bool, string> check)
    {
        check(!CustomFontStore.IsValidName("CON") &&
              !CustomFontStore.IsValidName("prn") &&
              !CustomFontStore.IsValidName("AUX") &&
              !CustomFontStore.IsValidName("NUL") &&
              !CustomFontStore.IsValidName("COM1") &&
              !CustomFontStore.IsValidName("lpt9") &&
              !CustomFontStore.IsValidName("con.ttf") &&
              !CustomFontStore.IsValidName("Font.") &&
              CustomFontStore.IsValidName("微軟正黑體") &&
              CustomFontStore.IsValidName("NotoSans.v2"),
            "Round 26 P2-26 CustomFontStore.IsValidName rejects Windows reserved device names and trailing dots");
    }

    private static void TestP230MapEditorRegexSearchIndexZero(Action<bool, string> check)
    {
        using var page = new MapEditorPage();
        var textBox = (System.Windows.Controls.TextBox)page.FindName("textEditor")!;
        textBox.Text = "function main takes nothing returns nothing\nfunction helper takes nothing returns nothing\n";
        textBox.Select(0, 0);

        int firstIdx = page.FindInTextEditor("^function", forward: true, useRegex: true);
        int secondIdx = page.FindInTextEditor("^function", forward: true, useRegex: true);

        // Zero-width regex "^" at index 0 should find 0 first, then advance to line 2 instead of looping at 0
        textBox.Select(0, 0);
        int zw1 = page.FindInTextEditor("^", forward: true, useRegex: true);
        int zw2 = page.FindInTextEditor("^", forward: true, useRegex: true);

        check(firstIdx == 0 && secondIdx > 0 && zw1 == 0 && zw2 > 0,
            "Round 26 P2-30 MapEditorPage forward regex search finds index-0 matches and advances on zero-width regexes");
    }

    private static void TestSodaFatRuntimeAndWakeDefense(string root, Action<bool, string> check)
    {
        string defenseDir = Path.Combine(root, "sodafat-defense");
        Directory.CreateDirectory(defenseDir);

        // 1. ReadProtectedSyncConfigBytes accepts valid configs, rejects oversized configs, and rejects junction links
        string normalCfg = Path.Combine(defenseDir, "EverConfig.cfg");
        byte[] expectedBytes = Encoding.UTF8.GetBytes("[MapTest]\nLaunchWindowed = 1\n");
        File.WriteAllBytes(normalCfg, expectedBytes);
        byte[]? readBack = SodaFatRuntime.ReadProtectedSyncConfigBytes(normalCfg);
        check(readBack != null && readBack.SequenceEqual(expectedBytes),
            "SodaFatRuntime.ReadProtectedSyncConfigBytes reads valid regular config files");

        string oversizedCfg = Path.Combine(defenseDir, "Oversized.cfg");
        File.WriteAllBytes(oversizedCfg, new byte[SodaFatRuntime.MaxResidualConfigBytes + 1]);
        bool oversizedRejected = false;
        try { _ = SodaFatRuntime.ReadProtectedSyncConfigBytes(oversizedCfg); }
        catch (InvalidDataException) { oversizedRejected = true; }
        check(oversizedRejected,
            "SodaFatRuntime.ReadProtectedSyncConfigBytes rejects config files exceeding MaxResidualConfigBytes");

        string externalTarget = Path.Combine(defenseDir, "ext-target");
        Directory.CreateDirectory(externalTarget);
        string targetSecret = Path.Combine(externalTarget, "EverConfig.cfg");
        File.WriteAllText(targetSecret, "[Secret]\nValue = 1\n", Encoding.UTF8);

        string protectedDir = Path.Combine(defenseDir, "protected-bin");
        Directory.CreateDirectory(protectedDir);
        string keptFile = Path.Combine(protectedDir, "YDWEConfig.exe");
        string strayDll = Path.Combine(protectedDir, "stray.dll");
        File.WriteAllText(keptFile, "ok", Encoding.UTF8);
        File.WriteAllText(strayDll, "bad", Encoding.UTF8);

        string junctionLink = Path.Combine(protectedDir, "link-bin");
        using (var proc = Process.Start(new ProcessStartInfo("cmd.exe", $"/c mklink /J \"{junctionLink}\" \"{externalTarget}\"")
        {
            CreateNoWindow = true,
            UseShellExecute = false,
            RedirectStandardOutput = true,
            RedirectStandardError = true
        }))
        {
            proc?.WaitForExit(5000);
        }

        if (Directory.Exists(junctionLink))
        {
            bool linkRejected = false;
            try { _ = SodaFatRuntime.ReadProtectedSyncConfigBytes(Path.Combine(junctionLink, "EverConfig.cfg")); }
            catch (IOException) { linkRejected = true; }
            check(linkRejected,
                "SodaFatRuntime.ReadProtectedSyncConfigBytes rejects config paths traversing a reparse point");

            // Mark the junction itself read-only and verify CleanUnexpectedFilesInProtectedDirectory removes it safely without harming the target
            File.SetAttributes(junctionLink, File.GetAttributes(junctionLink) | FileAttributes.ReadOnly);
            bool junctionWasReadOnly = (File.GetAttributes(junctionLink) & FileAttributes.ReadOnly) != 0;
            try
            {
                SodaFatRuntime.CleanUnexpectedFilesInProtectedDirectory(protectedDir, new HashSet<string>(StringComparer.OrdinalIgnoreCase) { "YDWEConfig.exe" });
                check(junctionWasReadOnly &&
                      !Directory.Exists(junctionLink) &&
                      File.Exists(targetSecret) &&
                      File.Exists(keptFile) &&
                      !File.Exists(strayDll),
                    "SodaFatRuntime.CleanUnexpectedFilesInProtectedDirectory safely removes read-only reparse points and stray DLLs while preserving target and allowed files");
            }
            finally
            {
                if (Directory.Exists(junctionLink))
                {
                    File.SetAttributes(junctionLink, File.GetAttributes(junctionLink) & ~FileAttributes.ReadOnly);
                    Directory.Delete(junctionLink, false);
                }
            }
        }
        else
        {
            check(false, "Failed to create test directory junction via mklink /J");
        }

        // 2. App.TryReadAndClearPendingOpenMap serializes concurrent wake/startup reads so one external map opens at most once
        string wakeGame = Path.Combine(defenseDir, "wake-game-" + Guid.NewGuid().ToString("N")[..8]);
        Directory.CreateDirectory(wakeGame);
        string sampleMap = Path.Combine(wakeGame, "TestMap.w3x");
        File.WriteAllBytes(sampleMap, new byte[64]);
        string wakeRuntime = SodaFatRuntime.GetRuntimeDirectory(wakeGame);
        try
        {
            Directory.CreateDirectory(wakeRuntime);
            string pendingPath = Path.Combine(wakeRuntime, "PendingOpenMap.txt");
            File.WriteAllText(pendingPath, sampleMap, new UTF8Encoding(false));

            using var barrier = new Barrier(8);
            var tasks = Enumerable.Range(0, 8).Select(_ => Task.Run(() =>
            {
                barrier.SignalAndWait();
                return war3launcherWPF.App.TryReadAndClearPendingOpenMap(wakeGame);
            })).ToArray();
            Task.WaitAll(tasks);

            string[] winners = tasks.Select(t => t.Result).Where(r => !string.IsNullOrWhiteSpace(r)).ToArray()!;
            check(winners.Length == 1 && winners[0] == sampleMap && !File.Exists(pendingPath),
                "App.TryReadAndClearPendingOpenMap consumes PendingOpenMap.txt exactly once under concurrent reads");
        }
        finally
        {
            if (Directory.Exists(wakeRuntime)) Directory.Delete(wakeRuntime, recursive: true);
        }
    }

    private static byte[] LoadReferenceExecutable()
    {
        for (var d = new DirectoryInfo(AppContext.BaseDirectory); d is not null; d = d.Parent)
        {
            foreach (string rel in new[] { "FULLPACK/root/War3.exe", "runtime/japi-2.0.9/bin/YDWEConfig.exe", "artifacts/native/Release/YDWEConfig.exe" })
            {
                string candidate = Path.Combine(d.FullName, rel);
                if (!File.Exists(candidate)) continue;
                byte[] bytes = File.ReadAllBytes(candidate);
                int pe = BinaryPrimitives.ReadInt32LittleEndian(bytes.AsSpan(0x3c));
                int checkSumOffset = pe + 24 + 64;
                if (BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(checkSumOffset)) == 0u)
                {
                    using var ms = new MemoryStream(bytes, writable: false);
                    uint sum = LargeAddressAwareService.ComputePeCheckSum(ms, checkSumOffset);
                    BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(checkSumOffset), sum);
                }
                return bytes;
            }
        }
        throw new IOException("Workspace root not found.");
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

    private sealed class DummyVpn : IRadminService
    {
        public Task<RadminStatus> GetStatusAsync() => Task.FromResult(new RadminStatus());
        public Task StartAsync() => Task.CompletedTask;
        public Task StopAsync() => Task.CompletedTask;
    }

    private sealed class DummyWarcraft(string basePath) : IWarcraftService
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
