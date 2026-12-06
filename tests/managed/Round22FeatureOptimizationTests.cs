using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Net;
using System.Text;
using System.Text.Json;
using System.Threading.Tasks;
using System.Windows.Controls;
using System.Windows.Documents;
using System.Windows.Threading;
using war3launcherWPF;
using war3launcherWPF.Config;
using war3launcherWPF.Services;
using war3launcherWPF.Services.Interfaces;
using war3launcherWPF.Utils;
using war3launcherWPF.ViewModels;

internal static class Round22FeatureOptimizationTests
{
    public static void Run(string fixture, Action<bool, string> check)
    {
        string root = Path.Combine(fixture, "round22-features-optimizations");
        Directory.CreateDirectory(root);

        var prevSync = System.Threading.SynchronizationContext.Current;
        System.Threading.SynchronizationContext.SetSynchronizationContext(
            new DispatcherSynchronizationContext(Dispatcher.CurrentDispatcher));
        try
        {
            TestSfz1ResourceUnpack(check);
            TestReplayParserAndNwgExport(root, check);
            TestRpgSaveStoreMigrationAndZip(root, check);
            TestLanDiagnosticsAndValidation(check);
            TestMapCacheProfileAndPerMapLaunchOverride(root, check);
            TestWarcraftColorTextFormatting(check);
            TestDiagnosticBundleCrashLogsAndNewPages(root, check);
        }
        finally
        {
            System.Threading.SynchronizationContext.SetSynchronizationContext(prevSync);
        }
    }

    private static void TestSfz1ResourceUnpack(Action<bool, string> check)
    {
        byte[] raw = Encoding.UTF8.GetBytes(string.Concat(Enumerable.Repeat("WC3-SodaFat-SFZ1-Payload-Test-1234567890|", 250)));
        using var compMs = new MemoryStream();
        compMs.Write("SFZ1"u8);
        Span<byte> hdr = stackalloc byte[8];
        BinaryPrimitives.WriteUInt32LittleEndian(hdr[..4], (uint)raw.Length);
        BinaryPrimitives.WriteUInt32LittleEndian(hdr.Slice(4, 4), SodaFatRuntime.ComputeCrc32(raw));
        compMs.Write(hdr);
        using (var ds = new DeflateStream(compMs, CompressionLevel.SmallestSize, leaveOpen: true))
        {
            ds.Write(raw, 0, raw.Length);
        }
        byte[] sfz1 = compMs.ToArray();

        check(sfz1.Length < raw.Length / 4, "Round 22 SFZ1 compresses repetitive payload significantly");
        check(SodaFatRuntime.TryParseSfz1Header(sfz1, out uint parsedLen, out uint parsedCrc) &&
              parsedLen == (uint)raw.Length &&
              parsedCrc == SodaFatRuntime.ComputeCrc32(raw),
            "Round 22 SodaFatRuntime.TryParseSfz1Header parses length and CRC32");

        byte[] unpacked = SodaFatRuntime.UnpackResourcePayload(sfz1);
        check(unpacked.AsSpan().SequenceEqual(raw),
            "Round 22 SodaFatRuntime.UnpackResourcePayload round-trips SFZ1 payload byte-for-byte");

        byte[] plainPeLike = [0x4D, 0x5A, 0x90, 0x00, 0x03, 0x00, 0x00, 0x00];
        check(ReferenceEquals(plainPeLike, SodaFatRuntime.UnpackResourcePayload(plainPeLike)),
            "Round 22 SodaFatRuntime.UnpackResourcePayload passes raw non-SFZ1 resource through untouched");

        byte[] tampered = (byte[])sfz1.Clone();
        tampered[8] ^= 0xFF; // flip CRC32 byte
        bool crcRejected = false;
        try { _ = SodaFatRuntime.UnpackResourcePayload(tampered); }
        catch (InvalidDataException) { crcRejected = true; }
        check(crcRejected, "Round 22 SodaFatRuntime.UnpackResourcePayload rejects tampered SFZ1 CRC32");
    }

    private static byte[] BuildSyntheticW3gBytes()
    {
        using var payload = new MemoryStream();
        // 4-byte prelude
        payload.Write([0x10, 0x01, 0x00, 0x00]);
        // Host player record (0x00): pid=1, name="HostHero", extraSize=1, extra=0
        payload.WriteByte(0x00);
        payload.WriteByte(0x01);
        payload.Write(Encoding.UTF8.GetBytes("HostHero\0"));
        payload.WriteByte(0x01);
        payload.WriteByte(0x00);

        // Room name + null separator
        payload.Write(Encoding.UTF8.GetBytes("台灣測試房\0"));
        payload.WriteByte(0x00);

        // StatString: 13 setting bytes + mapPath\0 + creator\0
        var statRaw = new List<byte>();
        for (int i = 0; i < 13; i++) statRaw.Add(0x01);
        statRaw.AddRange(Encoding.UTF8.GetBytes(@"Maps\Download\守衛劍閣_v1.27.w3x"));
        statRaw.Add(0x00);
        statRaw.AddRange(Encoding.UTF8.GetBytes("MapMaker"));
        statRaw.Add(0x00);
        byte[] encodedStat = EncodeStatString(statRaw);
        payload.Write(encodedStat);
        payload.WriteByte(0x00);

        // PlayerCount (4) + GameType (4) + LanguageID (4)
        Span<byte> u32 = stackalloc byte[4];
        BinaryPrimitives.WriteUInt32LittleEndian(u32, 2);
        payload.Write(u32);
        BinaryPrimitives.WriteUInt32LittleEndian(u32, 0x09);
        payload.Write(u32);
        BinaryPrimitives.WriteUInt32LittleEndian(u32, 0x00);
        payload.Write(u32);

        // Additional player 0x16: pid=2, name="AllyTwo", extraSize=1, extra=0 + 4 trailing bytes
        payload.WriteByte(0x16);
        payload.WriteByte(0x02);
        payload.Write(Encoding.UTF8.GetBytes("AllyTwo\0"));
        payload.WriteByte(0x01);
        payload.WriteByte(0x00);
        payload.Write([0x00, 0x00, 0x00, 0x00]);

        // 0x19 GameStartRecord: byteCount = 1 + 2*9 + 6 = 25
        payload.WriteByte(0x19);
        Span<byte> u16 = stackalloc byte[2];
        BinaryPrimitives.WriteUInt16LittleEndian(u16, 25);
        payload.Write(u16);
        payload.WriteByte(2); // 2 slots
        // Slot 0: pid=1, dl=100, status=2(occupied), comp=0, team=0, color=0, race=0x01(Human), ai=1, hc=100
        payload.Write([1, 100, 2, 0, 0, 0, 0x01, 1, 100]);
        // Slot 1: pid=2, dl=100, status=2(occupied), comp=0, team=1, color=1, race=0x04(NightElf), ai=1, hc=100
        payload.Write([2, 100, 2, 0, 1, 1, 0x04, 1, 100]);
        // RandomSeed(4) + SelectMode(1) + StartSpotCount(1)
        payload.Write([0x78, 0x56, 0x34, 0x12, 0x00, 0x02]);

        // 0x1A, 0x1B, 0x1C start blocks
        payload.Write([0x1A, 1, 0, 0, 0]);
        payload.Write([0x1B, 1, 0, 0, 0]);
        payload.Write([0x1C, 1, 0, 0, 0]);

        // 0x1F TimeSlot: n=2, dt=45000 ms
        payload.WriteByte(0x1F);
        BinaryPrimitives.WriteUInt16LittleEndian(u16, 2);
        payload.Write(u16);
        BinaryPrimitives.WriteUInt16LittleEndian(u16, 45000);
        payload.Write(u16);

        // 0x20 PlayerChatMessage: pid=2, flags=0x20 (in-game), mode=0 (All), msg="GGWP 測試訊息\0"
        byte[] msgBytes = Encoding.UTF8.GetBytes("GGWP 測試訊息\0");
        ushort chatByteCount = (ushort)(1 + 4 + msgBytes.Length);
        payload.WriteByte(0x20);
        payload.WriteByte(0x02);
        BinaryPrimitives.WriteUInt16LittleEndian(u16, chatByteCount);
        payload.Write(u16);
        payload.WriteByte(0x20);
        BinaryPrimitives.WriteUInt32LittleEndian(u32, 0); // All
        payload.Write(u32);
        payload.Write(msgBytes);

        // Second 0x1F TimeSlot: n=2, dt=20000 ms (total 65000 ms)
        payload.WriteByte(0x1F);
        BinaryPrimitives.WriteUInt16LittleEndian(u16, 2);
        payload.Write(u16);
        BinaryPrimitives.WriteUInt16LittleEndian(u16, 20000);
        payload.Write(u16);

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
        BinaryPrimitives.WriteUInt32LittleEndian(hdr.AsSpan(28, 4), 0x44u); // headerSize = 68
        BinaryPrimitives.WriteUInt32LittleEndian(hdr.AsSpan(32, 4), (uint)(8 + compBlock.Length));
        BinaryPrimitives.WriteUInt32LittleEndian(hdr.AsSpan(36, 4), 1u); // headerVersion = 1
        BinaryPrimitives.WriteUInt32LittleEndian(hdr.AsSpan(40, 4), (uint)rawBlock.Length);
        BinaryPrimitives.WriteUInt32LittleEndian(hdr.AsSpan(44, 4), 1u); // 1 block
        "PX3W"u8.CopyTo(hdr.AsSpan(48, 4)); // TFT
        BinaryPrimitives.WriteUInt32LittleEndian(hdr.AsSpan(52, 4), 27u); // 1.27
        BinaryPrimitives.WriteUInt16LittleEndian(hdr.AsSpan(56, 2), 52240); // 1.27a
        BinaryPrimitives.WriteUInt32LittleEndian(hdr.AsSpan(60, 4), 65000u); // 65s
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
            byte mask = 1; // bit 0 non-zero so mask byte itself is never 0x00
            int maskPos = result.Count;
            result.Add(0);
            int chunk = Math.Min(7, raw.Count - i);
            for (int j = 0; j < chunk; j++)
            {
                byte b = raw[i + j];
                int bit = j + 1;
                if ((b % 2) == 0)
                {
                    result.Add((byte)(b + 1));
                }
                else
                {
                    mask |= (byte)(1 << bit);
                    result.Add(b);
                }
            }
            result[maskPos] = mask;
        }
        return result.ToArray();
    }

    private static void TestReplayParserAndNwgExport(string root, Action<bool, string> check)
    {
        string replayDir = Path.Combine(root, "Replays", "WHReplay");
        Directory.CreateDirectory(replayDir);
        string w3gPath = Path.Combine(replayDir, "2026_11_15_12_00_00_守衛劍閣_v1.27.w3g");
        byte[] w3gBytes = BuildSyntheticW3gBytes();
        File.WriteAllBytes(w3gPath, w3gBytes);

        var parsed = ReplayParser.TryParse(w3gPath, includeChat: true);
        check(parsed != null &&
              !parsed.IsNwg &&
              parsed.IsArchived &&
              parsed.VersionText == "1.27a" &&
              parsed.DurationText == "01:05" &&
              parsed.RoomName == "台灣測試房" &&
              parsed.MapName == "守衛劍閣_v1.27" &&
              parsed.Players.Count == 2 &&
              parsed.Players[0].Name == "HostHero" && parsed.Players[0].Race == "人類" &&
              parsed.Players[1].Name == "AllyTwo" && parsed.Players[1].Race == "夜精靈" &&
              parsed.ChatLog.Count == 1 &&
              parsed.ChatLog[0].Sender == "AllyTwo" &&
              parsed.ChatLog[0].Message == "GGWP 測試訊息",
            "Round 22 ReplayParser.TryParse extracts version, duration, room, StatString map, players, races, and chat log");

        // Wrap with a 64-byte NetEase .nwg prefix
        string nwgPath = Path.Combine(replayDir, "platform_wrapped.nwg");
        byte[] nwgBytes = new byte[64 + w3gBytes.Length];
        "NWG_HEADER_PREFIX_TEST"u8.CopyTo(nwgBytes);
        Buffer.BlockCopy(w3gBytes, 0, nwgBytes, 64, w3gBytes.Length);
        File.WriteAllBytes(nwgPath, nwgBytes);

        var parsedNwg = ReplayParser.TryParse(nwgPath, includeChat: true);
        check(parsedNwg != null && parsedNwg.IsNwg && parsedNwg.HeaderOffset == 64 && parsedNwg.MapName == "守衛劍閣_v1.27",
            "Round 22 ReplayParser.TryParse locates embedded W3G header inside .nwg wrapper");

        string exportedW3g = Path.Combine(replayDir, "converted.w3g");
        ReplayParser.ExportNwgToW3g(nwgPath, exportedW3g);
        byte[] exportedBytes = File.ReadAllBytes(exportedW3g);
        check(exportedBytes.AsSpan().SequenceEqual(w3gBytes),
            "Round 22 ReplayParser.ExportNwgToW3g strips .nwg prefix and writes exact standard .w3g bytes");
    }

    private static void TestRpgSaveStoreMigrationAndZip(string root, Action<bool, string> check)
    {
        string gameDir = Path.Combine(root, "RpgGame");
        Directory.CreateDirectory(gameDir);

        RpgSaveStore.SetIniValue(gameDir, "SSV-0-HeroLv", "99");
        RpgSaveStore.SetIniValue(gameDir, "SPA-0-Vip", "1");
        RpgSaveStore.SetIniValue(gameDir, "SAE-0-BossClear", "12");
        RpgSaveStore.SetIniValue(gameDir, "GlobalKey", "Hello中文");

        string iniPath = RpgSaveStore.GetIniPath(gameDir);
        byte[] iniBytes = File.ReadAllBytes(iniPath);
        check(!(iniBytes.Length >= 3 && iniBytes[0] == 0xEF && iniBytes[1] == 0xBB && iniBytes[2] == 0xBF) &&
              File.Exists(iniPath + ".bak"),
            "Round 22 RpgSaveStore writes dz_w3_plugin.ini as UTF-8 without BOM and creates .bak backup");

        int migrated = RpgSaveStore.MigratePlayerSlot(gameDir, fromSlot: 0, toSlot: 1, overwriteExisting: true);
        var entries = RpgSaveStore.LoadAll(gameDir);
        check(migrated == 3 &&
              entries.Any(e => e.Key == "SSV-1-HeroLv" && e.Value == "99" && e.PlayerSlot == 1) &&
              entries.Any(e => e.Key == "SPA-1-Vip" && e.Value == "1" && e.PlayerSlot == 1) &&
              entries.Any(e => e.Key == "SAE-1-BossClear" && e.Value == "12" && e.PlayerSlot == 1) &&
              entries.Any(e => e.Key == "SSV-0-HeroLv" && e.Value == "99" && e.PlayerSlot == 0),
            "Round 22 RpgSaveStore.MigratePlayerSlot copies 1樓 (slot 0) SSV/SPA/SAE keys to 2樓 (slot 1) without deleting source");

        string localSaveFile = Path.Combine(gameDir, "Save", "TestRpg", "savecode.txt");
        Directory.CreateDirectory(Path.GetDirectoryName(localSaveFile)!);
        File.WriteAllText(localSaveFile, "Code: ABCD-1234", Encoding.UTF8);

        string zipPath = RpgSaveStore.CreateSnapshotZip(gameDir);
        check(File.Exists(zipPath), "Round 22 RpgSaveStore.CreateSnapshotZip writes backup archive under Backups/RpgSaves");

        File.Delete(iniPath);
        Directory.Delete(Path.Combine(gameDir, "Save"), recursive: true);

        int restored = RpgSaveStore.RestoreSnapshotZip(gameDir, zipPath);
        check(restored == 2 &&
              File.Exists(iniPath) &&
              File.Exists(localSaveFile) &&
              RpgSaveStore.TryReadLocalSaveTextPreview(localSaveFile)?.Contains("ABCD-1234", StringComparison.Ordinal) == true,
            "Round 22 RpgSaveStore.RestoreSnapshotZip restores dz_w3_plugin.ini and Save/* tree");

        // Zip-slip path traversal rejection
        string evilZip = Path.Combine(root, "evil-save.zip");
        using (var fs = new FileStream(evilZip, FileMode.Create, FileAccess.Write))
        using (var za = new ZipArchive(fs, ZipArchiveMode.Create))
        {
            var e = za.CreateEntry("Save/../../outside.txt");
            using var s = new StreamWriter(e.Open());
            s.Write("pwn");
        }
        bool zipSlipRejected = false;
        try { RpgSaveStore.RestoreSnapshotZip(gameDir, evilZip); }
        catch (InvalidDataException) { zipSlipRejected = true; }
        check(zipSlipRejected && !File.Exists(Path.Combine(root, "outside.txt")),
            "Round 22 RpgSaveStore.RestoreSnapshotZip rejects zip-slip path traversal entries");
    }

    private static void TestLanDiagnosticsAndValidation(Action<bool, string> check)
    {
        IPAddress bcast26 = RadminService.ComputeDirectedBroadcast(IPAddress.Parse("26.45.67.89"), IPAddress.Parse("255.0.0.0"));
        IPAddress bcastLan = RadminService.ComputeDirectedBroadcast(IPAddress.Parse("192.168.50.12"), IPAddress.Parse("255.255.255.0"));
        check(bcast26.Equals(IPAddress.Parse("26.255.255.255")) &&
              bcastLan.Equals(IPAddress.Parse("192.168.50.255")),
            "Round 22 RadminService.ComputeDirectedBroadcast computes /8 Radmin and /24 LAN directed broadcasts");

        string kRadmin = RadminService.ClassifyAdapterKind("Ethernet 3", "Famatech Radmin VPN Ethernet Adapter", IPAddress.Parse("26.1.2.3"), out bool vpn1, out int p1);
        string kTailscale = RadminService.ClassifyAdapterKind("Tailscale", "Tailscale Tunnel", IPAddress.Parse("100.64.0.10"), out bool vpn2, out int p2);
        string kZeroTier = RadminService.ClassifyAdapterKind("ZeroTier One [abcdef]", "ZeroTier Virtual Port", IPAddress.Parse("10.147.17.5"), out bool vpn3, out int p3);
        string kPhysical = RadminService.ClassifyAdapterKind("Wi-Fi", "Intel Wi-Fi 6E AX211", IPAddress.Parse("192.168.1.20"), out bool vpn4, out int p4);

        check(kRadmin == "Radmin VPN" && vpn1 && p1 == 0 &&
              kTailscale == "Tailscale" && vpn2 && p2 == 1 &&
              kZeroTier == "ZeroTier" && vpn3 && p3 == 2 &&
              kPhysical == "實體區域網路" && !vpn4 && p4 > p3,
            "Round 22 RadminService.ClassifyAdapterKind prioritizes Radmin VPN, Tailscale, ZeroTier over physical NICs");

        var normalized = ConfigValidator.NormalizeLanPeerIpsText(" 26.12.34.56:6112 \r\n 100.64.0.10:6113 ; 26.12.34.56 ");
        check(normalized != null &&
              normalized.Count == 2 &&
              normalized[0] == "26.12.34.56" &&
              normalized[1] == "100.64.0.10:6113" &&
              ConfigValidator.ValidateLanPeerIps(normalized) == null,
            "Round 22 ConfigValidator.NormalizeLanPeerIpsText deduplicates and canonicalizes peer IPv4 endpoints");

        check(ConfigValidator.ValidateLanPeerIps(["0.0.0.0"]) != null &&
              ConfigValidator.ValidateLanPeerIps(["999.1.2.3"]) != null &&
              ConfigValidator.ValidateLanPeerIps(["26.1.2.3:70000"]) != null &&
              ConfigValidator.ValidateLanPeerIps(["not-an-ip"]) != null,
            "Round 22 ConfigValidator.ValidateLanPeerIps rejects invalid IPv4 addresses and out-of-range ports");
    }

    private static void TestMapCacheProfileAndPerMapLaunchOverride(string root, Action<bool, string> check)
    {
        string prevCache = MapMetadataCacheStore.OverrideCachePath ?? string.Empty;
        string prevProfile = MapUserProfileStore.OverrideStorePath ?? string.Empty;
        try
        {
            string cachePath = Path.Combine(root, "cache", "MapMetadataCache.v1.json");
            string profilePath = Path.Combine(root, "cache", "MapProfiles.v1.json");
            MapMetadataCacheStore.OverrideCachePath = cachePath;
            MapUserProfileStore.OverrideStorePath = profilePath;

            byte[] sampleScript = Encoding.UTF8.GetBytes(
                "call DzAPI_Map_GetServerValue(p, \"k\")\ncall EXExecuteScript(\"(require'jass.common')\")\nexec-lua: main\n");
            var flags = MapMetadataCacheStore.AnalyzeScriptBytes(sampleScript);
            check(flags is { HasDzApi: true, HasYdweJapi: true, HasLua: true, HasCloudScript: true },
                "Round 22 MapMetadataCacheStore.AnalyzeScriptBytes detects DzAPI, YDWE JAPI, Lua, and Platform Save markers");

            string fakeMap = Path.Combine(root, "Maps", "TestMap.w3x");
            Directory.CreateDirectory(Path.GetDirectoryName(fakeMap)!);
            File.WriteAllBytes(fakeMap, [1, 2, 3, 4]);
            var fi = new FileInfo(fakeMap);

            MapMetadataCacheStore.Put(fakeMap, new CachedMapMetadata
            {
                FileSizeBytes = fi.Length,
                LastWriteTimeUtcTicks = fi.LastWriteTimeUtc.Ticks,
                MapName = "|cffffcc00測試地圖|r",
                Author = "Tester",
                HasDzApi = true,
                HasCloudScript = true
            });
            MapMetadataCacheStore.FlushIfDirty();
            MapMetadataCacheStore.OverrideCachePath = cachePath; // force reload from disk

            check(MapMetadataCacheStore.TryGet(fakeMap, fi.Length, fi.LastWriteTimeUtc.Ticks, out var cached) &&
                  cached != null && cached.MapName == "|cffffcc00測試地圖|r" && cached.HasDzApi && cached.HasCloudScript &&
                  !MapMetadataCacheStore.TryGet(fakeMap, fi.Length + 1, fi.LastWriteTimeUtc.Ticks, out _),
                "Round 22 MapMetadataCacheStore persists incremental metadata and invalidates on size/timestamp change");

            bool favOn = MapUserProfileStore.ToggleFavorite(fakeMap);
            MapUserProfileStore.RecordRecentPlayed(fakeMap);
            MapUserProfileStore.SetLaunchPreset(fakeMap, FeatureScenarioPreset.SoloFull);
            MapUserProfileStore.OverrideStorePath = profilePath; // force reload from disk

            check(favOn &&
                  MapUserProfileStore.IsFavorite(fakeMap) &&
                  MapUserProfileStore.IsRecent(fakeMap, out _) &&
                  MapUserProfileStore.GetLaunchPreset(fakeMap) == FeatureScenarioPreset.SoloFull,
                "Round 22 MapUserProfileStore persists favorites, recent played maps, and per-map launch preset");

            // Non-destructive LaunchOverride.config.json verification
            string gameDir = Path.Combine(root, "PerMapGame");
            Directory.CreateDirectory(gameDir);
            var globalCfg = ConfigValidator.GetDefaultConfig();
            globalCfg.Name = "GlobalPlayer";
            globalCfg.MapHack = false;
            globalCfg.PlatformLocalValues = false;
            string globalCfgPath = Path.Combine(gameDir, "config.json");
            File.WriteAllText(globalCfgPath, ConfigurationJson.Serialize(globalCfg), new UTF8Encoding(false));
            byte[] globalBefore = File.ReadAllBytes(globalCfgPath);

            var vm = new MainViewModel(new DummyVpn(), new MemCfg(globalCfg), new DummyGame(gameDir), new SilentLogger(), gameDir);
            Pump(vm.Initialization);

            string overridePath = vm.WriteOrClearLaunchOverride(globalCfg, FeatureScenarioPreset.SoloFull);
            var overrideCfg = JsonSerializer.Deserialize<AppConfig>(File.ReadAllText(overridePath));
            check(File.Exists(overridePath) &&
                  overrideCfg != null &&
                  overrideCfg.Cheat && overrideCfg.MapHack && overrideCfg.PlatformLocalValues &&
                  overrideCfg.Name == "GlobalPlayer" &&
                  globalBefore.AsSpan().SequenceEqual(File.ReadAllBytes(globalCfgPath)),
                "Round 22 WriteOrClearLaunchOverride writes per-map SoloFull LaunchOverride.config.json without mutating game config.json");

            vm.WriteOrClearLaunchOverride(globalCfg, null);
            check(!File.Exists(overridePath) &&
                  globalBefore.AsSpan().SequenceEqual(File.ReadAllBytes(globalCfgPath)),
                "Round 22 WriteOrClearLaunchOverride(null) cleans up LaunchOverride.config.json");
        }
        finally
        {
            MapMetadataCacheStore.OverrideCachePath = string.IsNullOrEmpty(prevCache) ? null : prevCache;
            MapUserProfileStore.OverrideStorePath = string.IsNullOrEmpty(prevProfile) ? null : prevProfile;
        }
    }

    private static void TestWarcraftColorTextFormatting(Action<bool, string> check)
    {
        string raw = "|cffffcc00黃金標題|r|n普通文字";
        check(WarcraftColorText.StripCodes(raw) == "黃金標題 普通文字" &&
              WarcraftColorText.StripCodes(raw, preserveNewlines: true) == "黃金標題\n普通文字",
            "Round 22 WarcraftColorText.StripCodes strips |cAARRGGBB, |r, and converts |n to space or newline");

        var tb = new TextBlock();
        WarcraftColorText.PopulateInlines(tb, raw);
        check(tb.Inlines.Count >= 3 && tb.Inlines.OfType<LineBreak>().Any(),
            "Round 22 WarcraftColorText.PopulateInlines populates colored Run and LineBreak inlines");
    }

    private static void TestDiagnosticBundleCrashLogsAndNewPages(string root, Action<bool, string> check)
    {
        string gameDir = Path.Combine(root, "DiagGame");
        string logsDir = Path.Combine(gameDir, "Logs");
        Directory.CreateDirectory(logsDir);

        DateTime baseTime = DateTime.UtcNow.AddMinutes(-30);
        // Create 2 older Crash-*.log files and 6 newer dllloader-*.log files
        string crash1 = Path.Combine(logsDir, "Crash-20261115_100000_1234.log");
        string crash2 = Path.Combine(logsDir, "Crash-20261115_100500_1234.log");
        File.WriteAllText(crash1, "=== 魔獸爭霸 III 異常崩潰診斷報告 ===\r\n");
        File.WriteAllText(crash2, "=== 魔獸爭霸 III 異常崩潰診斷報告 #2 ===\r\n");
        File.SetLastWriteTimeUtc(crash1, baseTime);
        File.SetLastWriteTimeUtc(crash2, baseTime.AddMinutes(1));

        for (int i = 0; i < 6; i++)
        {
            string regLog = Path.Combine(logsDir, $"dllloader-20261115_110{i}00.log");
            File.WriteAllText(regLog, "normal loader log");
            File.SetLastWriteTimeUtc(regLog, baseTime.AddMinutes(10 + i));
        }

        var cfg = ConfigValidator.GetDefaultConfig();
        cfg.LanBroadcastEnhance = true;
        cfg.LanPeerIps = ["26.18.42.9"];
        var vm = new MainViewModel(new DummyVpn(), new MemCfg(cfg), new DummyGame(gameDir), new SilentLogger(), gameDir);
        Pump(vm.Initialization);

        string diagZip = Path.Combine(root, "diag-bundle.zip");
        Pump(vm.ExportDiagnosticBundleAsync(diagZip));

        using (var za = ZipFile.OpenRead(diagZip))
        {
            var names = za.Entries.Select(e => e.FullName).ToHashSet(StringComparer.OrdinalIgnoreCase);
            using var summaryReader = new StreamReader(za.GetEntry("diagnostic-summary.txt")!.Open(), Encoding.UTF8);
            string summaryText = summaryReader.ReadToEnd();
            check(names.Contains("Logs/Crash-20261115_100000_1234.log") &&
                  names.Contains("Logs/Crash-20261115_100500_1234.log") &&
                  summaryText.Contains("最近崩潰紀錄", StringComparison.Ordinal) &&
                  summaryText.Contains("局域網廣播強化", StringComparison.Ordinal),
                "Round 22 ExportDiagnosticBundleAsync preserves Crash-*.log files even when >5 newer regular logs exist");
        }

        // Instantiate and validate new WPF pages on STA thread
        var replayPage = new ReplayManagerPage { DataContext = vm };
        var rpgPage = new RpgSaveManagerPage { DataContext = vm };
        var lanPage = new LanAssistantPage { DataContext = vm };

        lanPage.lanPeerIpsBox.Text = "26.12.34.56\r\n100.64.0.10:6112";
        bool validOk = !lanPage.HasInvalidInput;
        lanPage.lanPeerIpsBox.Text = "invalid_ip_value";
        bool invalidCaught = lanPage.HasInvalidInput && !string.IsNullOrEmpty(lanPage.ValidationError);

        check(replayPage != null && rpgPage != null && validOk && invalidCaught,
            "Round 22 ReplayManagerPage, RpgSaveManagerPage, and LanAssistantPage instantiate cleanly and validate peer IPs");
    }

    private static void Pump(Task task)
    {
        var watch = Stopwatch.StartNew();
        while (!task.IsCompleted)
        {
            if (watch.ElapsedMilliseconds > 15000)
                throw new TimeoutException("Round22 WPF fixture timeout");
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

    private sealed class SilentLogger : ILogger
    {
        public void LogInformation(string message) { }
        public void LogWarning(string message) { }
        public void LogDebug(string message) { }
        public void LogError(string message, Exception? exception = null) { }
    }

    private sealed class MemCfg(AppConfig cfg) : IConfigService
    {
        public Task<AppConfig> LoadConfigAsync() => Task.FromResult(cfg.Copy());
        public Task SaveConfigAsync(AppConfig config) => Task.CompletedTask;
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
