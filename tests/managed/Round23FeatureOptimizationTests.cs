using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Net;
using System.Net.Sockets;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Controls;
using System.Windows.Threading;
using war3apienvWPF;
using war3launcherWPF;
using war3launcherWPF.Config;
using war3launcherWPF.Services;
using war3launcherWPF.Services.Interfaces;
using war3launcherWPF.Utils;
using war3launcherWPF.ViewModels;

internal static class Round23FeatureOptimizationTests
{
    public static void Run(string fixture, Action<bool, string> check)
    {
        string root = Path.Combine(fixture, "round23-features-optimizations");
        Directory.CreateDirectory(root);

        var prevSync = SynchronizationContext.Current;
        SynchronizationContext.SetSynchronizationContext(
            new DispatcherSynchronizationContext(Dispatcher.CurrentDispatcher));
        try
        {
            TestScreenshotServiceAndPage(root, check);
            TestLanRoomScannerAndMemoryMonitor(root, check);
            TestMapNotesAndQuickChatBridge(root, check);
            TestModProfilesAndConflictScanner(root, check);
            TestNamedLauncherProfilesAndTrayMenu(root, check);
            TestNativeScmQuery(check);
            TestQuickSearchCatalogCoverage(check);
            TestMapWatcherAndVirtualization(root, check);
            TestReplayApmLeaveTimeAndCache(root, check);
            TestFontSamplePreview(root, check);
            TestEnvironmentHealthAndInstallerSha256Skip(root, check);
        }
        finally
        {
            SynchronizationContext.SetSynchronizationContext(prevSync);
        }
    }

    private static void TestScreenshotServiceAndPage(string root, Action<bool, string> check)
    {
        string gameDir = Path.Combine(root, "shots-game");
        string shotsDir = Path.Combine(gameDir, "Screenshots");
        Directory.CreateDirectory(shotsDir);

        string tga24 = Path.Combine(shotsDir, "WC3ScrnShot_01.tga");
        string tgaRle32 = Path.Combine(shotsDir, "WC3ScrnShot_02.tga");
        File.WriteAllBytes(tga24, BuildUncompressed24BitTga(16, 12));
        File.WriteAllBytes(tgaRle32, BuildRle32BitTga(12, 8));

        var list = ScreenshotService.ListScreenshots(gameDir);
        check(list.Count == 2 && list.All(x => x.IsTga),
            "Round 23 ScreenshotService.ListScreenshots enumerates TGA screenshots");

        var thumb = ScreenshotService.DecodeImage(tga24, maxPixelDimension: 64);
        var fullRle = ScreenshotService.DecodeImage(tgaRle32, maxPixelDimension: 0);
        check(thumb != null && thumb.PixelWidth == 16 && thumb.PixelHeight == 12 &&
              fullRle != null && fullRle.PixelWidth == 12 && fullRle.PixelHeight == 8,
            "Round 23 ScreenshotService.DecodeImage decodes both uncompressed 24-bit and RLE 32-bit TGA files");

        string png01 = ScreenshotService.ConvertTgaToPng(tga24, overwriteExisting: true, deleteOriginalTga: false);
        check(File.Exists(png01) && new FileInfo(png01).Length > 32,
            "Round 23 ScreenshotService.ConvertTgaToPng writes valid PNG alongside TGA");

        var batchResult = ScreenshotService.BatchConvertAllTgaToPng(gameDir, deleteOriginalTga: false);
        check(batchResult.Converted == 1 && batchResult.SkippedExisting == 1 && File.Exists(Path.ChangeExtension(tgaRle32, ".png")),
            "Round 23 ScreenshotService.BatchConvertAllTgaToPng converts remaining unconverted TGAs only");

        // Auto-convert FileSystemWatcher test
        string? autoPngPath = null;
        using (var watcher = ScreenshotService.StartAutoConvertWatcher(gameDir, converted => autoPngPath = converted))
        {
            string liveTga = Path.Combine(shotsDir, "WC3ScrnShot_LiveAuto.tga");
            File.WriteAllBytes(liveTga, BuildUncompressed24BitTga(8, 8));
            var sw = Stopwatch.StartNew();
            while (autoPngPath == null && sw.ElapsedMilliseconds < 3500)
                Thread.Sleep(50);
        }
        check(!string.IsNullOrEmpty(autoPngPath) && File.Exists(autoPngPath!),
            "Round 23 ScreenshotService.StartAutoConvertWatcher converts newly dropped TGA to PNG in background");

        // AppConfig.AutoConvertScreenshotsToPng roundtrip + ScreenshotManagerPage UI
        var cfg = ConfigValidator.GetDefaultConfig();
        cfg.AutoConvertScreenshotsToPng = true;
        var parsedCfg = ConfigurationJson.Deserialize(ConfigurationJson.Serialize(cfg))!;
        check(parsedCfg.AutoConvertScreenshotsToPng,
            "Round 23 AppConfig.AutoConvertScreenshotsToPng persists across JSON round-trip");

        var vm = new MainViewModel(new DummyVpn(), new MemCfg(cfg), new DummyGame(gameDir), new SilentLogger(), gameDir);
        Pump(vm.Initialization);
        using var page = new ScreenshotManagerPage { DataContext = vm, BasePathOverride = gameDir };
        Pump(page.RefreshScreenshotsAsync());
        check(page.shotListView.Items.Count >= 5 && vm.AutoConvertScreenshotsToPng,
            "Round 23 ScreenshotManagerPage loads TGA/PNG gallery items and binds AutoConvertScreenshotsToPng");
    }

    private static byte[] BuildUncompressed24BitTga(int width, int height)
    {
        using var ms = new MemoryStream();
        Span<byte> hdr = stackalloc byte[18];
        hdr[2] = 2; // uncompressed true-color
        BinaryPrimitives.WriteUInt16LittleEndian(hdr.Slice(12, 2), (ushort)width);
        BinaryPrimitives.WriteUInt16LittleEndian(hdr.Slice(14, 2), (ushort)height);
        hdr[16] = 24;
        hdr[17] = 0x20; // top-left origin
        ms.Write(hdr);
        for (int y = 0; y < height; y++)
        {
            for (int x = 0; x < width; x++)
            {
                ms.WriteByte((byte)((x * 16) & 0xFF)); // B
                ms.WriteByte((byte)((y * 20) & 0xFF)); // G
                ms.WriteByte(0xCC);                    // R
            }
        }
        return ms.ToArray();
    }

    private static byte[] BuildRle32BitTga(int width, int height)
    {
        using var ms = new MemoryStream();
        Span<byte> hdr = stackalloc byte[18];
        hdr[2] = 10; // RLE true-color
        BinaryPrimitives.WriteUInt16LittleEndian(hdr.Slice(12, 2), (ushort)width);
        BinaryPrimitives.WriteUInt16LittleEndian(hdr.Slice(14, 2), (ushort)height);
        hdr[16] = 32;
        ms.Write(hdr);
        int totalPixels = width * height;
        while (totalPixels > 0)
        {
            int run = Math.Min(totalPixels, 64);
            ms.WriteByte((byte)(0x80 | (run - 1)));
            ms.Write([0x40, 0x80, 0xE0, 0xFF]);
            totalPixels -= run;
        }
        return ms.ToArray();
    }

    private static void TestLanRoomScannerAndMemoryMonitor(string root, Action<bool, string> check)
    {
        byte[] pkt = LanRoomScanner.BuildGameInfoPacketForTest(
            "|cffffcc00台灣RPG專房|r",
            @"Maps\Download\守衛劍閣_v2.w3x",
            "HostPlayerTW",
            version: 27,
            hostCounter: 7,
            slotsTotal: 8,
            slotsOpen: 5,
            gamePort: 6113,
            upTimeSec: 45);

        bool parsedOk = LanRoomScanner.TryParseGameInfoPacket(
            pkt,
            new IPEndPoint(IPAddress.Parse("26.18.42.9"), 6113),
            latencyMs: 14,
            out var room);

        check(parsedOk && room != null &&
              room.CleanRoomName == "台灣RPG專房" &&
              room.CleanMapName == "守衛劍閣_v2" &&
              room.HostCreator == "HostPlayerTW" &&
              room.SlotsUsed == 3 && room.SlotsTotal == 8 &&
              room.EndpointDisplay == "26.18.42.9:6113" &&
              room.VersionDisplay == "1.27",
            "Round 23 LanRoomScanner.TryParseGameInfoPacket decodes W3GS_GAMEINFO room, StatString map/creator, slots, and port");

        // Live loopback UDP mock War3 host responder
        using var mockHost = new UdpClient(new IPEndPoint(IPAddress.Loopback, 0));
        int mockPort = ((IPEndPoint)mockHost.Client.LocalEndPoint!).Port;
        using var cts = new CancellationTokenSource(TimeSpan.FromSeconds(4));
        var responderTask = Task.Run(async () =>
        {
            var received = await mockHost.ReceiveAsync(cts.Token);
            if (received.Buffer.Length >= 16 && received.Buffer[0] == 0xF7 && received.Buffer[1] == 0x2F)
            {
                byte[] reply = LanRoomScanner.BuildGameInfoPacketForTest(
                    "Loopback測試房",
                    @"Maps\TestArena.w3x",
                    "LocalHost",
                    version: 27,
                    hostCounter: 99,
                    slotsTotal: 6,
                    slotsOpen: 4,
                    gamePort: (ushort)mockPort);
                await mockHost.SendAsync(reply, received.RemoteEndPoint, cts.Token);
            }
        }, cts.Token);

        var discovered = LanRoomScanner.ScanEndpointsAsync(
            [new IPEndPoint(IPAddress.Loopback, mockPort)],
            timeoutMs: 350,
            ct: cts.Token).GetAwaiter().GetResult();
        responderTask.GetAwaiter().GetResult();

        check(discovered.Count == 1 &&
              discovered[0].CleanRoomName == "Loopback測試房" &&
              discovered[0].CleanMapName == "TestArena" &&
              discovered[0].SourceIp == "127.0.0.1",
            "Round 23 LanRoomScanner.ScanEndpointsAsync probes UDP endpoint and collects live W3GS_GAMEINFO reply");

        // PE LAA header check + War3ProcessMonitor
        string exeLaaOn = Path.Combine(root, "War3_LaaOn.exe");
        string exeLaaOff = Path.Combine(root, "War3_LaaOff.exe");
        File.WriteAllBytes(exeLaaOn, BuildMinimalPeHeader(largeAddressAware: true));
        File.WriteAllBytes(exeLaaOff, BuildMinimalPeHeader(largeAddressAware: false));

        check(War3ProcessMonitor.CheckExeLargeAddressAware(exeLaaOn) &&
              !War3ProcessMonitor.CheckExeLargeAddressAware(exeLaaOff),
            "Round 23 War3ProcessMonitor.CheckExeLargeAddressAware distinguishes 4GB LAA flag (0x0020) in PE header");

        var memPage = new MemorySettingsPage();
        Pump(memPage.RefreshProcessMemoryAsync());
        check(!string.IsNullOrWhiteSpace(memPage.war3MemoryStatusText.Text),
            "Round 23 MemorySettingsPage.RefreshProcessMemoryAsync updates War3 memory watermark UI cleanly");
    }

    private static byte[] BuildMinimalPeHeader(bool largeAddressAware)
    {
        byte[] buf = new byte[512];
        buf[0] = (byte)'M';
        buf[1] = (byte)'Z';
        int peOffset = 0x80;
        BinaryPrimitives.WriteInt32LittleEndian(buf.AsSpan(0x3C, 4), peOffset);
        buf[peOffset + 0] = (byte)'P';
        buf[peOffset + 1] = (byte)'E';
        buf[peOffset + 2] = 0;
        buf[peOffset + 3] = 0;
        ushort chars = (ushort)(0x0102 | (largeAddressAware ? 0x0020 : 0x0000));
        BinaryPrimitives.WriteUInt16LittleEndian(buf.AsSpan(peOffset + 22, 2), chars);
        return buf;
    }

    private static void TestMapNotesAndQuickChatBridge(string root, Action<bool, string> check)
    {
        string? prevStore = MapUserProfileStore.OverrideStorePath;
        try
        {
            string storeFile = Path.Combine(root, "map-notes-profile.json");
            MapUserProfileStore.OverrideStorePath = storeFile;

            string mapPath = Path.Combine(root, "SecretHero_v1.w3x");
            File.WriteAllBytes(mapPath, [1, 2, 3]);

            MapUserProfileStore.SetFavorite(mapPath, true);
            MapUserProfileStore.SetLaunchPreset(mapPath, FeatureScenarioPreset.SoloFull);
            MapUserProfileStore.SetMapNote(mapPath, "起手先買鞋\n輸入 -random 抽隱藏");

            check(MapUserProfileStore.HasMapNote(mapPath) &&
                  MapUserProfileStore.GetMapNote(mapPath).Contains("-random", StringComparison.Ordinal),
                "Round 23 MapUserProfileStore.SetMapNote/GetMapNote stores per-map memo text");

            bool appendedFirst = MapUserProfileStore.AppendCodeToMapNote(mapPath, "-superhero", "劍聖");
            bool appendedDuplicate = MapUserProfileStore.AppendCodeToMapNote(mapPath, "-superhero", "劍聖");

            // Force reload from disk
            MapUserProfileStore.OverrideStorePath = storeFile;
            string reloadedNote = MapUserProfileStore.GetMapNote(mapPath);
            check(appendedFirst && !appendedDuplicate &&
                  reloadedNote.Contains("-superhero  （劍聖）", StringComparison.Ordinal) &&
                  MapUserProfileStore.IsFavorite(mapPath) &&
                  MapUserProfileStore.GetLaunchPreset(mapPath) == FeatureScenarioPreset.SoloFull,
                "Round 23 MapUserProfileStore.AppendCodeToMapNote deduplicates codes and preserves Favorites/LaunchPresets");

            check(MapManager.ExtractCleanCodeFromNoteText("-superhero  （劍聖）\n第二行備忘") == "-superhero",
                "Round 23 MapManager.ExtractCleanCodeFromNoteText strips trigger variable annotation cleanly");

            // ChatPage quick-chat bridge
            var cfg = ConfigValidator.GetDefaultConfig();
            string chatGameDir = Path.Combine(root, "chat-game");
            Directory.CreateDirectory(chatGameDir);
            var vm = new MainViewModel(new DummyVpn(), new MemCfg(cfg), new DummyGame(chatGameDir), new SilentLogger(), chatGameDir);
            Pump(vm.Initialization);
            using var chatPage = new ChatPage { Model = vm };
            chatPage.AppendQuickChatText("劍聖隱藏碼", "-superhero");
            chatPage.AppendQuickChatText("劍聖隱藏碼", "-superhero"); // duplicate must not add twice
            check(chatPage.messageBox.Text == "-superhero" &&
                  vm.SharedChat != null &&
                  vm.SharedChat.Bindings.Count(b => b.Text == "-superhero") == 1,
                "Round 23 ChatPage.AppendQuickChatText populates messageBox and deduplicates SharedChat.Bindings");
        }
        finally
        {
            MapUserProfileStore.OverrideStorePath = prevStore;
        }
    }

    private static void TestModProfilesAndConflictScanner(string root, Action<bool, string> check)
    {
        string? prevStore = ModProfileStore.OverrideStorePath;
        try
        {
            ModProfileStore.OverrideStorePath = Path.Combine(root, "mod-profiles.json");
            string modGameDir = Path.Combine(root, "mods-game");
            string extDir = Path.Combine(modGameDir, "Extensions");
            Directory.CreateDirectory(extDir);

            // Protected core file SodaFat.mix
            string coreMix = Path.Combine(modGameDir, "SodaFat.mix");
            File.WriteAllBytes(coreMix, [0x4D, 0x5A, 0x90, 0x00]);

            // Create two real MPQ model packs with an overlapping internal file path
            string packA = Path.Combine(extDir, "A_BaseModels.mpq");
            string packB = Path.Combine(extDir, "B_HDModels.mpq");
            WriteSimpleMpq(packA, ("Units\\Human\\Footman.mdx", "footman-v1"), ("UI\\FrameA.blp", "frame-a"));
            WriteSimpleMpq(packB, ("Units\\Human\\Footman.mdx", "footman-v2-hd"), ("UI\\FrameB.blp", "frame-b"));

            var conflictReport = ModConflictScanner.ScanEnabledArchives(modGameDir);
            check(conflictReport.ScannedArchiveCount == 2 &&
                  conflictReport.Conflicts.Count == 1 &&
                  conflictReport.Conflicts[0].InternalPath == @"Units\Human\Footman.mdx" &&
                  conflictReport.Conflicts[0].WinningArchive == @"Extensions\B_HDModels.mpq" &&
                  conflictReport.Conflicts[0].OverriddenArchives.Contains(@"Extensions\A_BaseModels.mpq"),
                "Round 23 ModConflictScanner.ScanEnabledArchives detects MPQ internal path override order accurately");

            // Save "HD全開" profile (both enabled)
            var savedHd = ModProfileStore.SaveProfile("HD全開", modGameDir);
            check(savedHd.ModStates.Count == 2 && !savedHd.ModStates.Keys.Any(k => k.Contains("SodaFat.mix", StringComparison.OrdinalIgnoreCase)),
                "Round 23 ModProfileStore.SaveProfile records mod states while excluding protected SodaFat.mix");

            // Disable B_HDModels.mpq and save "精簡模式"
            File.Move(packB, packB + ".disabled");
            ModProfileStore.SaveProfile("精簡模式", modGameDir);

            var cleanReport = ModConflictScanner.ScanEnabledArchives(modGameDir);
            check(cleanReport.Conflicts.Count == 0,
                "Round 23 ModConflictScanner ignores .disabled archives");

            // Re-apply "HD全開" and verify B_HDModels.mpq is restored & SodaFat.mix remains untouched
            var applied = ModProfileStore.ApplyProfile("HD全開", modGameDir);
            check(applied.EnabledCount == 1 && applied.DisabledCount == 0 &&
                  File.Exists(packB) && !File.Exists(packB + ".disabled") && File.Exists(coreMix),
                "Round 23 ModProfileStore.ApplyProfile toggles .disabled files to match saved profile");

            var modsViewer = new ModsViewer { InstallPathOverride = modGameDir };
            modsViewer.RefreshModProfilesList("HD全開");
            var uiScan = PumpResult(modsViewer.RunConflictScanAsync());
            check(modsViewer.modProfileCombo.Items.Count == 2 && uiScan.Conflicts.Count == 1,
                "Round 23 ModsViewer binds ModProfileStore combo and runs conflict scan");
        }
        finally
        {
            ModProfileStore.OverrideStorePath = prevStore;
        }
    }

    private static void WriteSimpleMpq(string path, params (string Name, string Content)[] files)
    {
        var specs = new List<MpqFileSpec>();
        var listLines = new StringBuilder();
        foreach (var (name, content) in files)
        {
            specs.Add(new MpqFileSpec(name, Encoding.UTF8.GetBytes(content)));
            listLines.Append(name).Append("\r\n");
        }
        specs.Add(new MpqFileSpec("(listfile)", Encoding.UTF8.GetBytes(listLines.ToString())));
        using var fs = File.Create(path);
        MapMpqArchive.Create(fs, specs);
    }

    private static void TestNamedLauncherProfilesAndTrayMenu(string root, Action<bool, string> check)
    {
        string? prevStore = LauncherProfileStore.OverrideStorePath;
        try
        {
            LauncherProfileStore.OverrideStorePath = Path.Combine(root, "launcher-profiles.json");
            string profGameDir = Path.Combine(root, "profiles-game");
            Directory.CreateDirectory(Path.Combine(profGameDir, "war3launch", "config"));
            Directory.CreateDirectory(Path.Combine(profGameDir, "war3launch", "plugin", "warcraft3"));
            File.WriteAllText(Path.Combine(profGameDir, "war3launch", "config", "EverConfig.cfg"), "[MapTest]\r\nLaunchRenderingEngine=OpenGL\r\n");
            File.WriteAllText(Path.Combine(profGameDir, "war3launch", "plugin", "warcraft3", "config.cfg"), "[Enable]\r\n");

            var cfgLadder = ConfigValidator.GetDefaultConfig();
            cfgLadder.Name = "LadderPro";
            cfgLadder.MapHack = false;
            cfgLadder.WarcraftHelper.TargetFps = 180;
            LauncherProfileStore.SaveProfile("天梯_純淨", cfgLadder);

            var cfgRpg = ConfigValidator.GetDefaultConfig();
            cfgRpg.Name = "RpgMaster";
            cfgRpg.MapHack = true;
            cfgRpg.PlatformLocalValues = true;
            cfgRpg.WarcraftHelper.TargetFps = 240;
            LauncherProfileStore.SaveProfile("單機_RPG", cfgRpg);

            var names = LauncherProfileStore.ListProfileNames();
            check(names.Count == 2 && names.Contains("天梯_純淨") && names.Contains("單機_RPG"),
                "Round 23 LauncherProfileStore.ListProfileNames returns saved named profiles");

            var memCfg = new MemCfg(cfgLadder);
            var vm = new MainViewModel(new DummyVpn(), memCfg, new DummyGame(profGameDir), new SilentLogger(), profGameDir);
            Pump(vm.Initialization);

            Pump(vm.ApplyNamedProfileAsync("單機_RPG"));
            check(vm.UserName == "RpgMaster" && vm.MapHackEnabled && vm.PlatformLocalValuesEnabled && vm.WarcraftHelper.TargetFps == 240,
                "Round 23 MainViewModel.ApplyNamedProfileAsync applies full named AppConfig snapshot");

            // SystemTrayIcon dynamic menu test
            var dummyWin = new System.Windows.Window();
            string? launchedMap = null;
            string? selectedProfile = null;
            string? openedFolder = null;
            using (var tray = new SystemTrayIcon(dummyWin, "魔獸啟動器"))
            {
                tray.QueryRecentMaps = () => [("守衛劍閣_v1", @"C:\Maps\Guard_v1.w3x")];
                tray.QueryNamedProfiles = LauncherProfileStore.ListProfileNames;
                tray.LaunchMapRequested += p => launchedMap = p;
                tray.ApplyNamedProfileRequested += n => selectedProfile = n;
                tray.OpenQuickFolderRequested += k => openedFolder = k;
                tray.RebuildMenu();

                var subMenus = tray.Menu.Items.OfType<MenuItem>().ToList();
                var recentSub = subMenus.Single(m => (string)m.Header == "最近遊玩地圖");
                var profSub = subMenus.Single(m => (string)m.Header == "套用設定方案");
                var folderSub = subMenus.Single(m => (string)m.Header == "快速開啟資料夾");

                ((MenuItem)recentSub.Items[0]).RaiseEvent(new System.Windows.RoutedEventArgs(MenuItem.ClickEvent));
                ((MenuItem)profSub.Items.Cast<MenuItem>().Single(i => ((string)i.Header).Contains("單機__RPG", StringComparison.Ordinal)))
                    .RaiseEvent(new System.Windows.RoutedEventArgs(MenuItem.ClickEvent));
                ((MenuItem)folderSub.Items.Cast<MenuItem>().Single(i => ((string)i.Header).Contains("Screenshots", StringComparison.Ordinal)))
                    .RaiseEvent(new System.Windows.RoutedEventArgs(MenuItem.ClickEvent));
            }
            dummyWin.Close();

            check(launchedMap == @"C:\Maps\Guard_v1.w3x" &&
                  selectedProfile == "單機_RPG" &&
                  openedFolder == "Screenshots" &&
                  LauncherProfileStore.DeleteProfile("天梯_純淨") &&
                  LauncherProfileStore.ListProfileNames().Count == 1,
                "Round 23 SystemTrayIcon dynamic submenus fire map launch, named profile switch, and quick folder actions");
        }
        finally
        {
            LauncherProfileStore.OverrideStorePath = prevStore;
        }
    }

    private static void TestNativeScmQuery(Action<bool, string> check)
    {
        var sw = Stopwatch.StartNew();
        int eventLogState = RadminService.QueryServiceStateNative("EventLog");
        int missingState = RadminService.QueryServiceStateNative("WC3_NonExistent_Svc_" + Guid.NewGuid().ToString("N"));
        sw.Stop();

        check(eventLogState == 4 && missingState == -1 && sw.ElapsedMilliseconds < 500,
            $"Round 23 RadminService.QueryServiceStateNative fast Registry+SCM check completes in {sw.ElapsedMilliseconds}ms");
    }

    private static void TestQuickSearchCatalogCoverage(Action<bool, string> check)
    {
        (string Query, string ExpectedTarget)[] cases =
        [
            ("截圖", "Screenshots"),
            ("TGA", "Screenshots"),
            ("房間雷達", "LanAssistant"),
            ("記憶體水位", "Memory"),
            ("地圖備忘", "Maps"),
            ("模組方案", "Mods"),
            ("mpq衝突", "Mods"),
            ("設定方案", "Settings"),
            ("APM", "Replays"),
            ("環境自檢", "Advanced"),
            ("字體預覽", "FontFix")
        ];

        bool allMatched = true;
        foreach (var (q, expected) in cases)
        {
            var hits = war3launcherWPF.MainWindow.SearchNavigationTargets(q);
            if (!hits.Any(h => h.TargetKey == expected))
            {
                allMatched = false;
                break;
            }
        }
        check(allMatched,
            "Round 23 MainWindow.SearchNavigationTargets covers all Round 23 pages and feature keywords");
    }

    private static void TestMapWatcherAndVirtualization(string root, Action<bool, string> check)
    {
        string? prevCache = MapMetadataCacheStore.OverrideCachePath;
        try
        {
            MapMetadataCacheStore.OverrideCachePath = Path.Combine(root, "watcher-map-cache.json");
            string watchGameDir = Path.Combine(root, "watcher-game");
            string mapsDir = Path.Combine(watchGameDir, "Maps");
            Directory.CreateDirectory(mapsDir);

            using var vm = new MapManagerViewModel(new SilentLogger(), new DummyGame(watchGameDir));
            Pump(vm.Initialization);
            check(vm.AllMaps.Count == 0, "Round 23 MapManagerViewModel starts with 0 maps in empty directory");

            vm.StartDirectoryWatcher(mapsDir, debounceMs: 120);

            string liveMap = Path.Combine(mapsDir, "LiveDroppedMap.w3x");
            byte[] w3i = W3iMapInfo.CreateMinimal("即時監控測試圖", "Tester", "Watcher Test", "1-4", 2);
            var jassBuilder = new StringBuilder();
            for (int i = 0; i < 160; i++)
            {
                uint mix = (uint)(i + 1) * 2654435761u ^ ((uint)i << 13);
                jassBuilder.AppendLine($"// line-{i:D4}-{mix:X8}-{(mix * 1597334677u):X8}");
            }
            byte[] jassBytes = Encoding.UTF8.GetBytes(jassBuilder.ToString());
            using (var fs = File.Create(liveMap))
            {
                MapMpqArchive.Create(fs,
                [
                    new MpqFileSpec("war3map.w3i", w3i),
                    new MpqFileSpec("war3map.j", jassBytes),
                    new MpqFileSpec("(listfile)", Encoding.UTF8.GetBytes("war3map.w3i\r\nwar3map.j\r\n"))
                ]);
            }

            WaitDispatcherUntil(() => vm.AllMaps.Count == 1 && vm.FilteredMaps.Count == 1, timeoutMs: 3500);
            bool addedIncrementally = vm.AllMaps.Count == 1 &&
                                      WarcraftColorText.StripCodes(vm.AllMaps[0].MapName) == "即時監控測試圖";

            File.Delete(liveMap);
            WaitDispatcherUntil(() => vm.AllMaps.Count == 0 && vm.FilteredMaps.Count == 0, timeoutMs: 3500);
            bool removedIncrementally = vm.AllMaps.Count == 0 && vm.FilteredMaps.Count == 0;

            using var mapPage = new MapManager();
            bool recyclingEnabled =
                VirtualizingPanel.GetIsVirtualizing(mapPage.mapListView) &&
                VirtualizingPanel.GetVirtualizationMode(mapPage.mapListView) == VirtualizationMode.Recycling;

            check(addedIncrementally && removedIncrementally && recyclingEnabled,
                "Round 23 MapManagerViewModel FileSystemWatcher incrementally adds/removes maps and MapManager uses Recycling virtualization");
        }
        finally
        {
            MapMetadataCacheStore.OverrideCachePath = prevCache;
        }
    }

    private static void TestReplayApmLeaveTimeAndCache(string root, Action<bool, string> check)
    {
        string? prevCache = ReplayMetadataCacheStore.OverrideCachePath;
        try
        {
            string cachePath = Path.Combine(root, "replay-meta-cache.json");
            ReplayMetadataCacheStore.OverrideCachePath = cachePath;

            string replayDir = Path.Combine(root, "Replay");
            Directory.CreateDirectory(replayDir);
            string w3gFile = Path.Combine(replayDir, "ApmTestGame.w3g");
            File.WriteAllBytes(w3gFile, BuildW3gWithActionsAndLeave());

            var itemsFirst = ReplayManagerPage.ScanReplayDirectory(replayDir);
            check(itemsFirst.Count == 1 && File.Exists(cachePath),
                "Round 23 ReplayManagerPage.ScanReplayDirectory parses replay and flushes ReplayMetadataCacheStore");

            var p1 = itemsFirst[0].Summary.Players.Single(p => p.PlayerId == 1);
            var p2 = itemsFirst[0].Summary.Players.Single(p => p.PlayerId == 2);

            // Player 1: 6 discrete actions (0x10, 0x11, 0x16, 0x17, 0x18, 0x66; 0x1A & 0x6B ignored) over 120s (2 min) => 3 APM, finished ("完賽")
            // Player 2: 4 discrete actions (0x10 x 4) before leaving at 60,000ms (1 min) => 4 APM, LeaveTimeMs == 60000 ("01:00")
            check(p1.ActionCount == 6 && p1.Apm == 3 && p1.LeaveTimeMs == null && p1.LeaveTimeText == "完賽" &&
                  p2.ActionCount == 4 && p2.Apm == 4 && p2.LeaveTimeMs == 60000u && p2.LeaveTimeText == "01:00",
                $"Round 23 ReplayParser computes accurate player APM and LeaveTimeMs (P1={p1.ActionCount}/{p1.Apm}APM/{p1.LeaveTimeText}, P2={p2.ActionCount}/{p2.Apm}APM/{p2.LeaveTimeText})");

            var fi = new FileInfo(w3gFile);
            bool hitCache = ReplayMetadataCacheStore.TryGet(fi, out var cachedSummary) &&
                            cachedSummary != null &&
                            cachedSummary.Players.Count == 2 &&
                            cachedSummary.Players.Single(p => p.PlayerId == 1).Apm == 3;

            // Touch mtime -> cache must invalidate
            File.SetLastWriteTimeUtc(w3gFile, fi.LastWriteTimeUtc.AddSeconds(10));
            bool invalidatedOnTouch = !ReplayMetadataCacheStore.TryGet(new FileInfo(w3gFile), out _);

            check(hitCache && invalidatedOnTouch,
                "Round 23 ReplayMetadataCacheStore serves cached summary on hit and invalidates when mtime changes");
        }
        finally
        {
            ReplayMetadataCacheStore.OverrideCachePath = prevCache;
        }
    }

    private static byte[] BuildW3gWithActionsAndLeave()
    {
        using var payload = new MemoryStream();
        payload.Write([0x10, 0x01, 0x00, 0x00]);

        // Host player 1
        payload.WriteByte(0x00);
        payload.WriteByte(0x01);
        payload.Write(Encoding.UTF8.GetBytes("HostAPM\0"));
        payload.WriteByte(0x01);
        payload.WriteByte(0x00);

        // Room name + null
        payload.Write(Encoding.UTF8.GetBytes("APM統計房\0"));
        payload.WriteByte(0x00);

        // Encoded StatString
        byte[] encodedStat = LanRoomScanner.EncodeStatString(@"Maps\EchoIsles.w3x", "Blizzard");
        payload.Write(encodedStat);
        payload.WriteByte(0x00);

        Span<byte> u32 = stackalloc byte[4];
        Span<byte> u16 = stackalloc byte[2];
        BinaryPrimitives.WriteUInt32LittleEndian(u32, 2); payload.Write(u32);
        BinaryPrimitives.WriteUInt32LittleEndian(u32, 0x09); payload.Write(u32);
        BinaryPrimitives.WriteUInt32LittleEndian(u32, 0); payload.Write(u32);

        // Player 2 (0x16)
        payload.WriteByte(0x16);
        payload.WriteByte(0x02);
        payload.Write(Encoding.UTF8.GetBytes("EarlyLeaver\0"));
        payload.WriteByte(0x01);
        payload.WriteByte(0x00);
        payload.Write([0, 0, 0, 0]);

        // 0x19 GameStartRecord
        payload.WriteByte(0x19);
        BinaryPrimitives.WriteUInt16LittleEndian(u16, 25); payload.Write(u16);
        payload.WriteByte(2);
        payload.Write([1, 100, 2, 0, 0, 0, 0x01, 1, 100]);
        payload.Write([2, 100, 2, 0, 1, 1, 0x02, 1, 100]);
        payload.Write([0x11, 0x22, 0x33, 0x44, 0x00, 0x02]);

        payload.Write([0x1A, 1, 0, 0, 0]);
        payload.Write([0x1B, 1, 0, 0, 0]);
        payload.Write([0x1C, 1, 0, 0, 0]);

        // Build TimeSlot 1 (dt = 60000 ms):
        // Player 1 command block:
        //   0x10 (Ability, 14B payload) -> +1
        //   0x11 (AbilityPoint, 22B payload) -> +1
        //   0x16 (Select, count=1 -> 1+2+8 = 11B payload: mode(1)+count(2)+1*8) -> +1
        //   0x1A (PreSubselection, 0B payload) -> +0 (ignored!)
        //   0x17 (AssignGroup, group=1, count=1 -> 1+2+8 = 11B payload) -> +1
        //   0x18 (SelectGroup, 2B payload) -> +1
        //   0x66 (HeroSkillSubmenu, 0B payload) -> +1
        //   0x6B (SyncStoredInteger: "f\0" + "m\0" + "k\0" + 4B value) -> +0 (ignored!)
        using var p1Cmds = new MemoryStream();
        p1Cmds.WriteByte(0x10); p1Cmds.Write(new byte[14]);
        p1Cmds.WriteByte(0x11); p1Cmds.Write(new byte[22]);
        p1Cmds.WriteByte(0x16); p1Cmds.WriteByte(0x01); p1Cmds.Write([0x01, 0x00]); p1Cmds.Write(new byte[8]);
        p1Cmds.WriteByte(0x1A);
        p1Cmds.WriteByte(0x17); p1Cmds.WriteByte(0x01); p1Cmds.Write([0x01, 0x00]); p1Cmds.Write(new byte[8]);
        p1Cmds.WriteByte(0x18); p1Cmds.Write([0x01, 0x00]);
        p1Cmds.WriteByte(0x66);
        p1Cmds.WriteByte(0x6B);
        p1Cmds.Write("f\0m\0k\0"u8);
        p1Cmds.Write([1, 0, 0, 0]);
        byte[] p1Bytes = p1Cmds.ToArray();

        // Player 2 command block: 4 x 0x10 (Ability, 14B payload) -> +4
        using var p2Cmds = new MemoryStream();
        for (int i = 0; i < 4; i++)
        {
            p2Cmds.WriteByte(0x10);
            p2Cmds.Write(new byte[14]);
        }
        byte[] p2Bytes = p2Cmds.ToArray();

        using var ts1Body = new MemoryStream();
        BinaryPrimitives.WriteUInt16LittleEndian(u16, 60000); ts1Body.Write(u16);
        ts1Body.WriteByte(0x01);
        BinaryPrimitives.WriteUInt16LittleEndian(u16, (ushort)p1Bytes.Length); ts1Body.Write(u16);
        ts1Body.Write(p1Bytes);
        ts1Body.WriteByte(0x02);
        BinaryPrimitives.WriteUInt16LittleEndian(u16, (ushort)p2Bytes.Length); ts1Body.Write(u16);
        ts1Body.Write(p2Bytes);
        byte[] ts1Bytes = ts1Body.ToArray();

        payload.WriteByte(0x1F);
        BinaryPrimitives.WriteUInt16LittleEndian(u16, (ushort)ts1Bytes.Length);
        payload.Write(u16);
        payload.Write(ts1Bytes);

        // Player 2 leaves at 60,000 ms (0x17 LeaveGame: reason(4) + pid(1) + result(4) + unk(4) = 13 bytes)
        payload.WriteByte(0x17);
        payload.Write([0x01, 0x00, 0x00, 0x00]); // reason
        payload.WriteByte(0x02);                 // PlayerId = 2
        payload.Write(new byte[8]);              // result + unk

        // TimeSlot 2: +60,000 ms (total 120,000 ms = 2:00)
        payload.WriteByte(0x1F);
        BinaryPrimitives.WriteUInt16LittleEndian(u16, 2); payload.Write(u16);
        BinaryPrimitives.WriteUInt16LittleEndian(u16, 60000); payload.Write(u16);

        byte[] rawBlock = payload.ToArray();
        using var zlibMs = new MemoryStream();
        using (var zs = new ZLibStream(zlibMs, CompressionLevel.Optimal, leaveOpen: true))
        {
            zs.Write(rawBlock, 0, rawBlock.Length);
        }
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

    private static void TestFontSamplePreview(string root, Action<bool, string> check)
    {
        var consolas = FontPreviewHelper.ResolveFontFamily("Consolas");
        var invalidFallback = FontPreviewHelper.ResolveFontFamily("NonExistentFont_\r\nInvalid");
        string sysArial = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.Fonts), "arial.ttf");
        var fileLoaded = File.Exists(sysArial) ? FontPreviewHelper.ResolveFontFamily(sysArial) : FontPreviewHelper.ResolveFontFamily("Arial");

        check(consolas.Source.Contains("Consolas", StringComparison.OrdinalIgnoreCase) &&
              invalidFallback != null &&
              fileLoaded != null,
            "Round 23 FontPreviewHelper.ResolveFontFamily resolves system font names, TTF files, and safe fallbacks");

        var advPage = new AdvancedSettingsPage(root);
        advPage.Options.Single(o => o.Key == "FontEnable").Value = "1";
        advPage.Options.Single(o => o.Key == "FontName").Value = "Consolas";
        advPage.Options.Single(o => o.Key == "FontSize").Value = "20";

        bool editorPreviewUpdated =
            advPage.editorFontPreviewText.Text == FontPreviewHelper.SamplePreviewText &&
            Math.Abs(advPage.editorFontPreviewText.FontSize - 20) < 0.01 &&
            advPage.editorFontPreviewCaption.Text.Contains("Consolas", StringComparison.Ordinal);

        using var fontFixPage = new FontFixPage();
        fontFixPage.RefreshFontPreview();
        bool fontFixPreviewPopulated =
            fontFixPage.activeGameFontSampleText.Text == FontPreviewHelper.SamplePreviewText &&
            fontFixPage.activeGameFontLabelText.Text.Contains("目前遊戲字體", StringComparison.Ordinal);

        check(editorPreviewUpdated && fontFixPreviewPopulated,
            "Round 23 AdvancedSettingsPage and FontFixPage render live font sample previews");
    }

    private static void TestEnvironmentHealthAndInstallerSha256Skip(string root, Action<bool, string> check)
    {
        string emptyDir = Path.Combine(root, "health-empty");
        Directory.CreateDirectory(emptyDir);
        var badReport = EnvironmentHealthService.Inspect(emptyDir);
        check(!badReport.AllHealthy && badReport.Items.Count == 5 && badReport.Items.Count(i => !i.IsHealthy) >= 4,
            "Round 23 EnvironmentHealthService.Inspect flags missing War3.exe, LAA, MPQs, and SodaFat.mix");

        string goodDir = Path.Combine(root, "health-good");
        Directory.CreateDirectory(goodDir);
        File.WriteAllBytes(Path.Combine(goodDir, "War3.exe"), BuildMinimalPeHeader(largeAddressAware: true));
        File.WriteAllBytes(Path.Combine(goodDir, "Game.dll"), BuildMinimalPeHeader(largeAddressAware: false));
        byte[] dummyMpq = new byte[2048];
        File.WriteAllBytes(Path.Combine(goodDir, "war3.mpq"), dummyMpq);
        File.WriteAllBytes(Path.Combine(goodDir, "War3x.mpq"), dummyMpq);
        File.WriteAllBytes(Path.Combine(goodDir, "War3Patch.mpq"), dummyMpq);
        byte[] sodaMix = new byte[80 * 1024];
        sodaMix[0] = (byte)'M';
        sodaMix[1] = (byte)'Z';
        File.WriteAllBytes(Path.Combine(goodDir, "SodaFat.mix"), sodaMix);

        var goodReport = EnvironmentHealthService.Inspect(goodDir);
        check(goodReport.Items.Take(4).All(i => i.IsHealthy),
            "Round 23 EnvironmentHealthService.Inspect verifies War3/Game.dll, 4GB LAA, core MPQs, and SodaFat.mix");

        // Installer FileCopyService SHA-256 skip test
        string srcDir = Path.Combine(root, "copy-src");
        string dstDir = Path.Combine(root, "copy-dst");
        Directory.CreateDirectory(srcDir);
        Directory.CreateDirectory(dstDir);

        string srcFile = Path.Combine(srcDir, "SodaFat.mix");
        string dstFile = Path.Combine(dstDir, "SodaFat.mix");
        byte[] payloadV1 = Encoding.UTF8.GetBytes(string.Concat(Enumerable.Repeat("IdenticalInstallerPayload-123456|", 400)));
        File.WriteAllBytes(srcFile, payloadV1);
        File.WriteAllBytes(dstFile, payloadV1);

        var sentinelTime = new DateTime(2024, 5, 1, 12, 0, 0, DateTimeKind.Utc);
        File.SetLastWriteTimeUtc(dstFile, sentinelTime);
        File.SetAttributes(dstFile, FileAttributes.ReadOnly);

        FileCopyService.CopyDirectoryAsync(srcDir, dstDir).GetAwaiter().GetResult();
        bool skippedIdentical = File.GetLastWriteTimeUtc(dstFile) == sentinelTime &&
                                FileCopyService.FilesHaveIdenticalContent(srcFile, dstFile);

        // Now modify source bytes -> must clear ReadOnly on dstFile and overwrite it
        byte[] payloadV2 = Encoding.UTF8.GetBytes(string.Concat(Enumerable.Repeat("UpdatedInstallerPayload-999999|", 400)));
        File.WriteAllBytes(srcFile, payloadV2);
        FileCopyService.CopyDirectoryAsync(srcDir, dstDir).GetAwaiter().GetResult();
        bool updatedModified = File.ReadAllBytes(dstFile).AsSpan().SequenceEqual(payloadV2) &&
                               (File.GetAttributes(dstFile) & FileAttributes.ReadOnly) == 0;

        check(skippedIdentical && updatedModified,
            "Round 23 war3apienvWPF.FileCopyService skips byte-identical overwrites via SHA-256 and clears ReadOnly when updating");
    }

    private static void WaitDispatcherUntil(Func<bool> condition, int timeoutMs)
    {
        var sw = Stopwatch.StartNew();
        while (!condition() && sw.ElapsedMilliseconds < timeoutMs)
        {
            var frame = new DispatcherFrame();
            var timer = new DispatcherTimer(
                TimeSpan.FromMilliseconds(25),
                DispatcherPriority.Background,
                (_, _) => frame.Continue = false,
                Dispatcher.CurrentDispatcher);
            Dispatcher.PushFrame(frame);
            timer.Stop();
        }
    }

    private static void Pump(Task task)
    {
        var watch = Stopwatch.StartNew();
        while (!task.IsCompleted)
        {
            if (watch.ElapsedMilliseconds > 15000)
                throw new TimeoutException("Round23 WPF fixture timeout");
            var frame = new DispatcherFrame();
            var timer = new DispatcherTimer(
                TimeSpan.FromMilliseconds(10),
                DispatcherPriority.Background,
                (_, _) => frame.Continue = false,
                Dispatcher.CurrentDispatcher);
            Dispatcher.PushFrame(frame);
            timer.Stop();
        }
        task.GetAwaiter().GetResult();
    }

    private static T PumpResult<T>(Task<T> task)
    {
        Pump(task);
        return task.GetAwaiter().GetResult();
    }

    private sealed class SilentLogger : ILogger
    {
        public void LogInformation(string message) { }
        public void LogWarning(string message) { }
        public void LogDebug(string message) { }
        public void LogError(string message, Exception? exception = null) { }
    }

    private sealed class MemCfg(AppConfig cfg) : IConfigService
    {
        private AppConfig _current = cfg.Copy();
        public Task<AppConfig> LoadConfigAsync() => Task.FromResult(_current.Copy());
        public Task SaveConfigAsync(AppConfig config) { _current = config.Copy(); return Task.CompletedTask; }
        public Task<AppConfig> GetDefaultConfigAsync() => Task.FromResult(ConfigValidator.GetDefaultConfig());
        public Task<bool> ValidateConfigAsync(AppConfig config) => Task.FromResult(true);
    }

    private sealed class DummyVpn : IRadminService
    {
        public Task<RadminStatus> GetStatusAsync() => Task.FromResult(new RadminStatus());
        public Task StartAsync() => Task.CompletedTask;
        public Task StopAsync() => Task.CompletedTask;
    }

    private sealed class DummyGame(string basePath) : IWarcraftService
    {
        public Task<string> GetInstallPathAsync() => Task.FromResult(basePath);
        public Task UpdateRegistryAsync(string path, string playerName) => Task.CompletedTask;
        public Task UpdateEverConfigAsync(string path, string mode, string? playerName = null) => Task.CompletedTask;
        public Task StartProcessAsync(string path, string exeName, string arguments) => Task.CompletedTask;
        public Task RestoreConfigAsync(string path) => Task.CompletedTask;
        public Task CopyFontFilesAsync(string sourcePath, string targetPath, string fileName) => Task.CompletedTask;
    }
}
