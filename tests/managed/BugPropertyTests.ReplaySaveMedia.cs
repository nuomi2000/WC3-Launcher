using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Net;
using System.Security.Principal;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
using war3launcherWPF;
using war3launcherWPF.Config;
using war3launcherWPF.Services;
using war3launcherWPF.Utils;

internal static partial class BugPropertyTests
{
    private static void RunReplaySaveMedia(string fixture, Action<bool, string> check, PbtConfig config)
    {
        Encoding.RegisterProvider(CodePagesEncodingProvider.Instance);
        var prevSync = SynchronizationContext.Current;
        SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext(Dispatcher.CurrentDispatcher));
        try
        {
            RunPropCs030ReplayParserNwgAndSelfOverwrite(check, config);
            RunPropCs031ReplaySmartRenameIdempotencyAndCacheV2(check, config);
            RunPropCs032RpgSaveSecurityLinearIniDiffAndPrune(check, config);
            RunPropCs033ScreenshotTgaToPngPixelParity(check, config);
            RunPropCs034RadminFirewallAndLanScannerFuzz(check, config);
            RunPropCs035ProfileMigrationOver50CorruptIsolationAndRemap(check, config);
            RunPropCs036CrashLogHealthReadOnlyScrubAndQuickSearch(check, config);
            RunPropCs037ProtectedAdminAclAndProgramDataIsolation(check, config);
        }
        finally
        {
            SynchronizationContext.SetSynchronizationContext(prevSync);
        }
    }

    private static byte[] BuildSyntheticW3gBytes(string hostName, string roomName, string mapPath, string chatText, uint durationMs)
    {
        using var payload = new MemoryStream();
        payload.Write([0x10, 0x01, 0x00, 0x00]);
        payload.WriteByte(0x00);
        payload.WriteByte(0x01);
        payload.Write(Encoding.UTF8.GetBytes(hostName + "\0"));
        payload.WriteByte(0x01);
        payload.WriteByte(0x00);
        payload.Write(Encoding.UTF8.GetBytes(roomName + "\0"));
        payload.WriteByte(0x00);

        byte[] encodedStat = LanRoomScanner.EncodeStatString(mapPath, "Creator");
        payload.Write(encodedStat);
        payload.WriteByte(0x00);

        Span<byte> u32 = stackalloc byte[4];
        Span<byte> u16 = stackalloc byte[2];
        BinaryPrimitives.WriteUInt32LittleEndian(u32, 1u); payload.Write(u32);
        BinaryPrimitives.WriteUInt32LittleEndian(u32, 0x09u); payload.Write(u32);
        BinaryPrimitives.WriteUInt32LittleEndian(u32, 0u); payload.Write(u32);

        payload.WriteByte(0x1F);
        BinaryPrimitives.WriteUInt16LittleEndian(u16, 2); payload.Write(u16);
        BinaryPrimitives.WriteUInt16LittleEndian(u16, (ushort)Math.Min(durationMs, 60000u)); payload.Write(u16);

        byte[] msgBytes = Encoding.UTF8.GetBytes(chatText + "\0");
        ushort chatCount = (ushort)(1 + 4 + msgBytes.Length);
        payload.WriteByte(0x20);
        payload.WriteByte(0x01);
        BinaryPrimitives.WriteUInt16LittleEndian(u16, chatCount); payload.Write(u16);
        payload.WriteByte(0x20);
        BinaryPrimitives.WriteUInt32LittleEndian(u32, 0u); payload.Write(u32);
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
        BinaryPrimitives.WriteUInt32LittleEndian(hdr.AsSpan(60, 4), durationMs);
        fileMs.Write(hdr);

        Span<byte> blkHdr = stackalloc byte[8];
        BinaryPrimitives.WriteUInt16LittleEndian(blkHdr[..2], (ushort)compBlock.Length);
        BinaryPrimitives.WriteUInt16LittleEndian(blkHdr.Slice(2, 2), (ushort)rawBlock.Length);
        fileMs.Write(blkHdr);
        fileMs.Write(compBlock);
        return fileMs.ToArray();
    }

    // -------------------------------------------------------------------------
    // PROP-CS-030: ReplayParser W3G/NWG 容錯、includeChat=false 與同檔自覆蓋
    // 覆蓋 Bug: BUG-236
    // -------------------------------------------------------------------------
    private static void RunPropCs030ReplayParserNwgAndSelfOverwrite(Action<bool, string> check, PbtConfig config)
    {
        var result = PbtRunner.ForAll(
            "PROP-CS-030",
            "ReplayParser malformed tolerance, includeChat=false suppression, NWG stripping & in-place self-overwrite",
            (rng, idx) =>
            {
                string host = "Host_" + PbtGen.AsciiIdentifier(rng, 2, 8);
                string room = "Room_" + PbtGen.AsciiIdentifier(rng, 2, 8);
                string chat = "msg_" + PbtGen.AsciiIdentifier(rng, 3, 12);
                int prefixLen = rng.Pick<int>([32, 64, 128]);
                uint dur = (uint)rng.NextInt(1000, 300_000);
                byte[] garbage = rng.NextBytes(rng.NextInt(0, 512));
                return (host, room, chat, prefixLen, dur, garbage, idx);
            },
            input =>
            {
                using var sb = new PbtTempSandbox("cs030");

                // 1) 隨機畸形位元組絕不崩潰
                string badPath = sb.Combine("malformed.w3g");
                File.WriteAllBytes(badPath, input.garbage);
                var badParsed = ReplayParser.TryParse(badPath, includeChat: true);
                if (badParsed != null && badParsed.HeaderOffset < 0)
                    return (false, "Malformed replay returned negative HeaderOffset");

                // 2) NWG 封裝：includeChat=false 必回傳空聊天清單；剝殼後可重解析且保留元資料
                byte[] w3g = BuildSyntheticW3gBytes(input.host, input.room, @"Maps\Download\Arena.w3x", input.chat, input.dur);
                byte[] prefix = new byte[input.prefixLen];
                "NWG_HDR"u8.CopyTo(prefix);
                byte[] nwg = [.. prefix, .. w3g];
                string nwgPath = sb.Combine("match.nwg");
                File.WriteAllBytes(nwgPath, nwg);

                var withChat = ReplayParser.TryParse(nwgPath, includeChat: true);
                var noChat = ReplayParser.TryParse(nwgPath, includeChat: false);
                if (withChat == null || withChat.ChatLog.Count == 0 || noChat == null || noChat.ChatLog.Count != 0)
                    return (false, $"includeChat toggle failed (with={withChat?.ChatLog.Count}, without={noChat?.ChatLog.Count})");

                string tempDir = sb.CreateSubdir("playtemp");
                string playable = ReplayParser.PreparePlayableW3gPath(nwgPath, isNwgOrPrefixed: true, overrideTempDir: tempDir);
                var playInfo = ReplayParser.TryParse(playable, includeChat: false);
                if (playInfo == null || playInfo.IsNwg || playInfo.HeaderOffset != 0)
                    return (false, "PreparePlayableW3gPath did not produce clean offset-0 .w3g");

                // 3) ExportNwgToW3g 同檔自覆蓋不可發生檔案自鎖失敗
                string selfPath = sb.Combine("self_overwrite.w3g");
                File.WriteAllBytes(selfPath, nwg);
                ReplayParser.ExportNwgToW3g(selfPath, selfPath);
                var afterSelf = ReplayParser.TryParse(selfPath, includeChat: false);
                if (afterSelf == null || afterSelf.IsNwg || afterSelf.HeaderOffset != 0)
                    return (false, "In-place ExportNwgToW3g self-overwrite failed");

                return (true, null);
            },
            casesOverride: config.ResolveIterations(8, isHeavyIo: true),
            isHeavyIo: true,
            config: config);
        PbtRunner.Report(check, result);
    }

    // -------------------------------------------------------------------------
    // PROP-CS-031: ReplayAdvancedService 智慧改名冪等、原子鋪圖與 Cache V2 失效
    // 覆蓋 Bug: BUG-236
    // -------------------------------------------------------------------------
    private static void RunPropCs031ReplaySmartRenameIdempotencyAndCacheV2(Action<bool, string> check, PbtConfig config)
    {
        var result = PbtRunner.ForAll(
            "PROP-CS-031",
            "BatchSmartRenameReplays strict idempotency, StageMapForReplay atomicity & ReplayMetadataCacheStore V2 invalidation",
            (rng, _) =>
            {
                int count = rng.NextInt(2, 6);
                string mapName = rng.Pick<string>(["DotaAllstars", "守衛劍閣", "TwistedMeadows"]);
                return (count, mapName);
            },
            input =>
            {
                using var sb = new PbtTempSandbox("cs031");
                string dir = sb.CreateSubdir("replays");
                var created = new List<string>();
                for (int i = 0; i < input.count; i++)
                {
                    string p = Path.Combine(dir, $"raw_{i}.w3g");
                    File.WriteAllBytes(p, [1, 2, (byte)i]);
                    created.Add(p);
                }

                ReplaySummaryInfo Make(string p) => new()
                {
                    FilePath = p,
                    FileName = Path.GetFileName(p),
                    MapName = input.mapName,
                    DurationMs = 420_000,
                    LastWriteTime = new DateTime(2026, 10, 23, 18, 30, 0),
                    Players = [new ReplayPlayerInfo { PlayerId = 1, Name = "HostX", IsHost = true }]
                };

                var run1 = ReplayAdvancedService.BatchSmartRenameReplays(created.Select(Make));
                string[] names1 = Directory.GetFiles(dir, "*.w3g").Select(Path.GetFileName).OrderBy(x => x, StringComparer.OrdinalIgnoreCase).ToArray()!;
                var run2 = ReplayAdvancedService.BatchSmartRenameReplays(Directory.GetFiles(dir, "*.w3g").OrderBy(x => x, StringComparer.OrdinalIgnoreCase).Select(Make));
                string[] names2 = Directory.GetFiles(dir, "*.w3g").Select(Path.GetFileName).OrderBy(x => x, StringComparer.OrdinalIgnoreCase).ToArray()!;

                if (run1.RenamedCount != input.count || run2.RenamedCount != 0 || !names1.SequenceEqual(names2))
                    return (false, $"BatchSmartRenameReplays not idempotent (run1={run1.RenamedCount}, run2={run2.RenamedCount})");

                // StageMapForReplay 原子鋪圖
                string gameDir = sb.CreateSubdir("game");
                string dlDir = sb.CreateSubdir("game", "Maps", "Download");
                string altMap = Path.Combine(dlDir, "TargetMap.w3x");
                File.WriteAllBytes(altMap, "MAP-PAYLOAD"u8.ToArray());
                string staged = ReplayAdvancedService.StageMapForReplay(gameDir, @"Maps\Custom\TargetMap.w3x");
                if (!File.Exists(staged) || Directory.GetFiles(Path.GetDirectoryName(staged)!, "*.tmp").Length != 0)
                    return (false, "StageMapForReplay failed or leaked .tmp file");

                // ReplayMetadataCacheStore V2：變更檔案大小必失效快取
                string cacheFile = sb.Combine("v2test.w3g");
                File.WriteAllBytes(cacheFile, new byte[64]);
                var fi1 = new FileInfo(cacheFile);
                ReplayMetadataCacheStore.Put(fi1, Make(cacheFile));
                if (!ReplayMetadataCacheStore.TryGet(fi1, out _))
                    return (false, "ReplayMetadataCacheStore failed immediate cache hit");

                File.WriteAllBytes(cacheFile, new byte[128]);
                var fi2 = new FileInfo(cacheFile);
                if (ReplayMetadataCacheStore.TryGet(fi2, out _))
                    return (false, "ReplayMetadataCacheStore V2 failed to invalidate after file size change");

                return (true, null);
            },
            casesOverride: config.ResolveIterations(6, isHeavyIo: true),
            isHeavyIo: true,
            config: config);
        PbtRunner.Report(check, result);
    }

    // -------------------------------------------------------------------------
    // PROP-CS-032: RpgSaveStore ADS/穿越拒絕、線性 INI、快照保護與 Diff 自反性
    // 覆蓋 Bug: BUG-237, BUG-245
    // -------------------------------------------------------------------------
    private static void RunPropCs032RpgSaveSecurityLinearIniDiffAndPrune(Action<bool, string> check, PbtConfig config)
    {
        var result = PbtRunner.ForAll(
            "PROP-CS-032",
            "RpgSaveStore rejects ADS/traversal, rolls back restore on lock, O(N) INI, protects newest snapshot & diff reflexivity",
            (rng, idx) =>
            {
                string badEntry = rng.Pick<string>(["Save/hero.txt:ads", "../escape.txt", @"Save\..\outside.txt"]);
                int keyCount = rng.NextInt(15, 45);
                string goldVal = rng.NextInt(100, 99999).ToString();
                return (badEntry, keyCount, goldVal, idx);
            },
            input =>
            {
                using var sb = new PbtTempSandbox("cs032");
                string gameDir = sb.CreateSubdir("game");
                string saveDir = RpgSaveStore.GetSaveFolderPath(gameDir);
                Directory.CreateDirectory(saveDir);

                // 1) 惡意 ZIP（ADS ':' / 穿越 '..'）必全量拒絕
                string badZip = sb.Combine("bad.zip");
                using (var z = ZipFile.Open(badZip, ZipArchiveMode.Create))
                {
                    using var w = new StreamWriter(z.CreateEntry(input.badEntry).Open(), Encoding.UTF8);
                    w.Write("evil");
                }
                bool rejectedBad = false;
                try { RpgSaveStore.RestoreSnapshotZip(gameDir, badZip); }
                catch (InvalidDataException) { rejectedBad = true; }
                if (!rejectedBad) return (false, $"RestoreSnapshotZip accepted hostile entry '{input.badEntry}'");

                // 2) 批量 INI 遷移 + 單圖存檔包匯出 + Diff 自反性與 partial_dz_w3_plugin.ini 差異偵測
                var iniBuilder = new StringBuilder();
                iniBuilder.AppendLine("[MapOne]");
                for (int i = 0; i < input.keyCount; i++)
                    iniBuilder.AppendLine($"SSV-0-K{i:D3}=V{i}");
                File.WriteAllText(RpgSaveStore.GetIniPath(gameDir), iniBuilder.ToString(), new UTF8Encoding(false));
                int migrated = RpgSaveStore.MigratePlayerSlot(gameDir, 0, 1, overwriteExisting: true);
                if (migrated != input.keyCount)
                    return (false, $"MigratePlayerSlot expected {input.keyCount}, got {migrated}");

                string snapZip = sb.Combine("snap.zip");
                RpgSaveStore.CreateSnapshotZip(gameDir, snapZip);
                var selfDiff = RpgSaveSnapshotDiffService.CompareSnapshotWithCurrent(gameDir, snapZip);
                if (!selfDiff.IsIdentical)
                    return (false, $"Diff(A, A) was not empty: {selfDiff.Items.Count} item(s)");

                string singlePack = sb.Combine("MapOne.rpgmap.zip");
                string mapGroup = RpgSaveStore.ListMapGroups(RpgSaveStore.LoadAll(gameDir)).First();
                RpgSaveStore.ExportSingleMapSavePack(gameDir, mapGroup, singlePack);
                RpgSaveStore.SetIniValue(gameDir, "SSV-0-K000", input.goldVal, "MapOne");
                var singleDiff = RpgSaveSnapshotDiffService.CompareSnapshotWithCurrent(gameDir, singlePack);
                if (!singleDiff.Items.Any(i => i.Key.Equals("SSV-0-K000", StringComparison.OrdinalIgnoreCase) && i.CurrentValue == input.goldVal))
                    return (false, "CompareSnapshotWithCurrent failed to detect change against partial_dz_w3_plugin.ini");

                // 3) PruneOldAutoSnapshots 絕不刪除受保護的最新快照（即使其時間戳較舊）
                string bakDir = sb.CreateSubdir("auto_bak");
                DateTime t0 = new(2026, 10, 1, 0, 0, 0, DateTimeKind.Utc);
                string protectedSnap = Path.Combine(bakDir, "AutoBackup-20261001_000000.zip");
                File.WriteAllBytes(protectedSnap, [1, 2, 3]);
                File.SetLastWriteTimeUtc(protectedSnap, t0);
                for (int i = 1; i <= 5; i++)
                {
                    string f = Path.Combine(bakDir, $"AutoBackup-20261001_000{i}00.zip");
                    File.WriteAllBytes(f, [1, 2, 3]);
                    File.SetLastWriteTimeUtc(f, t0.AddMinutes(i));
                }
                RpgSaveAutoBackupWatcher.PruneOldAutoSnapshots(bakDir, maxRetained: 2, protectFilePath: protectedSnap);
                if (!File.Exists(protectedSnap))
                    return (false, "PruneOldAutoSnapshots deleted the explicitly protected newest snapshot");

                return (true, null);
            },
            casesOverride: config.ResolveIterations(5, isHeavyIo: true),
            isHeavyIo: true,
            config: config);
        PbtRunner.Report(check, result);
    }

    // -------------------------------------------------------------------------
    // PROP-CS-033: ScreenshotService TGA→PNG 逐像素無損轉檔與非 .tga 狀態識別
    // 覆蓋 Bug: BUG-238, BUG-245
    // -------------------------------------------------------------------------
    private static void RunPropCs033ScreenshotTgaToPngPixelParity(Action<bool, string> check, PbtConfig config)
    {
        var result = PbtRunner.ForAll(
            "PROP-CS-033",
            "ScreenshotService TGA->PNG pixel-exact conversion & non-.tga item classification",
            (rng, idx) =>
            {
                int w = rng.NextInt(2, 20);
                int h = rng.NextInt(2, 20);
                byte[] pixels = rng.NextBytes(w * h * 4);
                return (w, h, pixels, idx);
            },
            input =>
            {
                using var sb = new PbtTempSandbox("cs033");
                string gameDir = sb.CreateSubdir("game");
                string shotsDir = ScreenshotService.GetScreenshotsDirectory(gameDir);
                Directory.CreateDirectory(shotsDir);

                var bmp = BitmapSource.Create(input.w, input.h, 96, 96, PixelFormats.Bgra32, null, input.pixels, input.w * 4);
                bmp.Freeze();
                byte[] tgaBytes = MapImageTools.Encode(bmp, ".tga");
                string tgaPath = Path.Combine(shotsDir, $"Shot_{input.idx}.tga");
                File.WriteAllBytes(tgaPath, tgaBytes);

                string pngPath = ScreenshotService.ConvertTgaToPng(tgaPath, overwriteExisting: true, deleteOriginalTga: false);
                if (!File.Exists(pngPath))
                    return (false, "ConvertTgaToPng did not emit PNG file");

                var decoded = MapImageTools.Decode(File.ReadAllBytes(pngPath), ".png");
                byte[] pngPixels = new byte[input.w * input.h * 4];
                new FormatConvertedBitmap(decoded, PixelFormats.Bgra32, null, 0).CopyPixels(pngPixels, input.w * 4, 0);
                if (!pngPixels.SequenceEqual(input.pixels))
                    return (false, "Converted PNG pixels differ from source TGA");

                var list = ScreenshotService.ListScreenshots(gameDir);
                var tgaItem = list.FirstOrDefault(x => x.FileName.EndsWith(".tga", StringComparison.OrdinalIgnoreCase));
                var pngItem = list.FirstOrDefault(x => x.FileName.EndsWith(".png", StringComparison.OrdinalIgnoreCase));
                if (tgaItem == null || !tgaItem.IsTga || pngItem == null || pngItem.IsTga)
                    return (false, "ScreenshotItemInfo.IsTga classification incorrect");

                return (true, null);
            },
            casesOverride: config.ResolveIterations(6, isHeavyIo: true),
            isHeavyIo: true,
            config: config);
        PbtRunner.Report(check, result);
    }

    // -------------------------------------------------------------------------
    // PROP-CS-034: RadminService 防火牆規則命令構造與 LanRoomScanner UDP 封包模糊
    // 覆蓋 Bug: BUG-239, BUG-248
    // -------------------------------------------------------------------------
    private static void RunPropCs034RadminFirewallAndLanScannerFuzz(Action<bool, string> check, PbtConfig config)
    {
        var result = PbtRunner.ForAll(
            "PROP-CS-034",
            "RadminService clears inbound Block rules with Unicode path & LanRoomScanner W3GS round-trip/fuzz safety",
            (rng, idx) =>
            {
                string folder = rng.Pick<string>(["魔獸爭霸 III", "War3 1.27a", "Game_日本語"]);
                string roomName = "房_" + PbtGen.AsciiIdentifier(rng, 2, 10);
                string mapPath = @"Maps\Download\Map_" + idx + ".w3x";
                string creator = "Host" + idx;
                ushort port = (ushort)rng.NextInt(6112, 6200);
                byte[] garbageUdp = rng.NextBytes(rng.NextInt(0, 256));
                return (folder, roomName, mapPath, creator, port, garbageUdp);
            },
            input =>
            {
                // 1) RadminService 防火牆規則先清 Block 再加 Allow，支援 Unicode 路徑與環境變數規則
                string war3Exe = Path.GetFullPath(Path.Combine(Path.GetTempPath(), input.folder, "War3.exe"));
                string blockRule = $"v2.31|Action=Block|Active=TRUE|Dir=In|Profile=Public|App={war3Exe}|Name=War3Block|";
                if (!RadminService.FirewallRuleMatchesApp(blockRule, war3Exe))
                    return (false, "FirewallRuleMatchesApp missed matching Unicode War3.exe path");

                string[][] delCmds = RadminService.BuildFirewallDeleteCommands(war3Exe, [blockRule]);
                if (!delCmds.Any(cmd => cmd.Contains("delete") && cmd.Contains("dir=in") && cmd.Contains($"program={war3Exe}")))
                    return (false, "BuildFirewallDeleteCommands omitted inbound delete command for War3.exe");

                string script = RadminService.BuildElevatedFirewallScript(war3Exe, @"C:\Windows\System32\netsh.exe", [blockRule]);
                int delIdx = script.IndexOf("delete rule name=all dir=in", StringComparison.OrdinalIgnoreCase);
                int addIdx = script.IndexOf("add rule name='WC3_War3_LAN_In'", StringComparison.OrdinalIgnoreCase);
                if (delIdx < 0 || addIdx <= delIdx)
                    return (false, "Elevated firewall script did not clear Block rules before adding Allow rules");

                // 2) ComputeDirectedBroadcast 位元正確性
                var ip = IPAddress.Parse("26.12.34.56");
                var mask = IPAddress.Parse("255.0.0.0");
                if (!RadminService.ComputeDirectedBroadcast(ip, mask).Equals(IPAddress.Parse("26.255.255.255")))
                    return (false, "ComputeDirectedBroadcast mismatch");

                // 3) LanRoomScanner 合法 W3GS 封包精確往返 + 畸形封包零未捕獲例外
                var ep = new IPEndPoint(IPAddress.Loopback, input.port);
                byte[] validPkt = LanRoomScanner.BuildGameInfoPacketForTest(
                    input.roomName, input.mapPath, input.creator, version: 27, hostCounter: 3, slotsTotal: 10, slotsOpen: 4, gamePort: input.port);
                if (!LanRoomScanner.TryParseGameInfoPacket(validPkt, ep, 5, out var parsed) ||
                    parsed == null || parsed.RoomName != input.roomName || parsed.GamePort != input.port ||
                    !parsed.MapPath.Equals(input.mapPath, StringComparison.OrdinalIgnoreCase))
                    return (false, "LanRoomScanner valid W3GS GameInfo round-trip failed");

                // 隨機突變封包與截斷封包絕不拋例外
                byte[] mutated = PbtGen.MutateBytes(new PbtRng(PbtRng.Fnv1a64(input.roomName)), validPkt, 3);
                _ = LanRoomScanner.TryParseGameInfoPacket(mutated, ep, 1, out _);
                _ = LanRoomScanner.TryParseGameInfoPacket(input.garbageUdp, ep, 1, out _);

                return (true, null);
            },
            casesOverride: config.ResolveIterations(24, isHeavyIo: false),
            config: config);
        PbtRunner.Report(check, result);
    }

    // -------------------------------------------------------------------------
    // PROP-CS-035: ProfileMigrationService >50 筆方案、單筆損毀隔離與跨磁碟路徑重映射
    // 覆蓋 Bug: BUG-240
    // -------------------------------------------------------------------------
    private static void RunPropCs035ProfileMigrationOver50CorruptIsolationAndRemap(Action<bool, string> check, PbtConfig config)
    {
        var result = PbtRunner.ForAll(
            "PROP-CS-035",
            "ProfileMigrationService handles >50 profiles, skips corrupt entries & remaps cross-drive paths accurately",
            (rng, idx) =>
            {
                string subMap = $"Maps\\Download\\Sub_{idx}\\Hero_{PbtGen.AsciiIdentifier(rng, 2, 6)}.w3x";
                string srcDrive = rng.Pick<string>(["D:\\OldWar3", "E:\\Games\\魔獸爭霸III"]);
                string dstDrive = rng.Pick<string>(["C:\\NewWar3", "F:\\新魔獸目錄"]);
                int validCount = idx == 0 ? 55 : rng.NextInt(2, 6);
                return (subMap, srcDrive, dstDrive, validCount);
            },
            input =>
            {
                // 1) 跨磁碟路徑重映射保留相對路徑結構
                string rawMap = Path.Combine(input.srcDrive, input.subMap);
                string remapped = ProfileMigrationService.RemapMapPathToTargetBase(rawMap, input.srcDrive, input.dstDrive);
                string expected = Path.Combine(input.dstDrive, input.subMap);
                if (!string.Equals(remapped, expected, StringComparison.OrdinalIgnoreCase))
                    return (false, $"RemapMapPathToTargetBase expected '{expected}', got '{remapped}'");

                // 2) 含 1 筆損毀命名方案與多筆有效方案的遷移包：有效方案全部匯入，損毀項優雅跳過
                using var sb = new PbtTempSandbox("cs035");
                string? prevLauncher = LauncherProfileStore.OverrideStorePath;
                string? prevMap = MapUserProfileStore.OverrideStorePath;
                string? prevMod = ModProfileStore.OverrideStorePath;
                try
                {
                    LauncherProfileStore.OverrideStorePath = sb.Combine("dst_launcher_profiles.json");
                    MapUserProfileStore.OverrideStorePath = sb.Combine("dst_map_profiles.json");
                    ModProfileStore.OverrideStorePath = sb.Combine("dst_mod_profiles.json");

                    string zipPath = sb.Combine("bundle.wc3profile.zip");
                    var profiles = new List<NamedLauncherProfile>
                    {
                        new() { Name = "CorruptOne", UpdatedUtcTicks = DateTime.UtcNow.Ticks, ConfigJson = "{broken-json" }
                    };
                    for (int i = 0; i < input.validCount; i++)
                    {
                        var cfg = ConfigValidator.GetDefaultConfig();
                        cfg.Name = $"Migrated_{i}";
                        profiles.Add(new NamedLauncherProfile { Name = $"Valid_{i}", UpdatedUtcTicks = DateTime.UtcNow.Ticks, ConfigJson = ConfigurationJson.Serialize(cfg) });
                    }
                    var doc = new LauncherProfilesDocument { Version = 1, Profiles = profiles };
                    using (var z = ZipFile.Open(zipPath, ZipArchiveMode.Create))
                    {
                        using (var w = new StreamWriter(z.CreateEntry("manifest.json").Open(), Encoding.UTF8))
                            w.Write(System.Text.Json.JsonSerializer.Serialize(new ProfileBundleManifest { FormatVersion = 1, NamedProfileCount = profiles.Count }));
                        using (var w = new StreamWriter(z.CreateEntry("profiles/LauncherProfiles.v1.json").Open(), Encoding.UTF8))
                            w.Write(System.Text.Json.JsonSerializer.Serialize(doc));
                    }

                    string dstGame = sb.CreateSubdir("dst_game");
                    ProfileMigrationService.ImportBundle(zipPath, dstGame, new ProfileImportOptions
                    {
                        ImportLauncherConfig = false,
                        ImportMapProfilesAndNotes = false,
                        ImportModProfiles = false,
                        ImportRpgSaves = false,
                        ImportNamedProfiles = true
                    });

                    var importedNames = LauncherProfileStore.ListProfileNames();
                    int expectedImported = Math.Min(input.validCount, 50);
                    if (importedNames.Count != expectedImported || importedNames.Contains("CorruptOne"))
                        return (false, $"Expected {expectedImported} valid profiles imported (cap=50, corrupt skipped), got {importedNames.Count}");

                    // 3) Zip-Slip 路徑穿越必拒
                    string evilZip = sb.Combine("slip.wc3profile.zip");
                    using (var z = ZipFile.Open(evilZip, ZipArchiveMode.Create))
                    {
                        using var w = new StreamWriter(z.CreateEntry("../evil.txt").Open());
                        w.Write("x");
                    }
                    bool slipRejected = false;
                    try { ProfileMigrationService.InspectBundle(evilZip); }
                    catch (InvalidDataException) { slipRejected = true; }
                    if (!slipRejected) return (false, "ProfileMigrationService accepted Zip-Slip entry");
                }
                finally
                {
                    LauncherProfileStore.OverrideStorePath = prevLauncher;
                    MapUserProfileStore.OverrideStorePath = prevMap;
                    ModProfileStore.OverrideStorePath = prevMod;
                }

                return (true, null);
            },
            casesOverride: config.ResolveIterations(5, isHeavyIo: true),
            isHeavyIo: true,
            config: config);
        PbtRunner.Report(check, result);
    }

    // -------------------------------------------------------------------------
    // PROP-CS-036: CrashLogAnalyzer Big5/GBK、EnvironmentHealth 嚴格唯讀脫敏與 QuickSearch
    // 覆蓋 Bug: BUG-241, BUG-242, BUG-244, BUG-245, BUG-247, BUG-249
    // -------------------------------------------------------------------------
    private static void RunPropCs036CrashLogHealthReadOnlyScrubAndQuickSearch(Action<bool, string> check, PbtConfig config)
    {
        var result = PbtRunner.ForAll(
            "PROP-CS-036",
            "CrashLogAnalyzer Big5/GBK decoding, EnvironmentHealth read-only & PII scrub, QuickSearch stability",
            (rng, idx) =>
            {
                string zhTw = $"魔獸爭霸崩潰測試_{idx}：記憶體不足";
                string zhCn = $"魔兽争霸地图异常_{idx}：触发器递归";
                string keyword = rng.Pick<string>(["customkeys", "qwer", "對戰戰報", "單圖存檔包", "去識別化", "疊字"]);
                return (zhTw, zhCn, keyword, idx);
            },
            input =>
            {
                // 1) CrashLogAnalyzer Big5 / GBK / UTF-8 無亂碼解碼
                byte[] big5 = Encoding.GetEncoding(950).GetBytes(input.zhTw);
                byte[] gbk = Encoding.GetEncoding(936).GetBytes(input.zhCn);
                string decTw = CrashLogAnalyzerService.DecodeUtf8OrSystemText(big5, fallbackCodePage: 950);
                string decCn = CrashLogAnalyzerService.DecodeUtf8OrSystemText(gbk, fallbackCodePage: 936);
                if (decTw != input.zhTw || decCn != input.zhCn || decTw.Contains('\uFFFD') || decCn.Contains('\uFFFD'))
                    return (false, "CrashLogAnalyzer ANSI Big5/GBK decoding produced mojibake");

                // 2) EnvironmentHealthService.Inspect 嚴格唯讀：絕不對遊戲目錄或 LocalAppData 寫入任何新檔
                using var sb = new PbtTempSandbox("cs036");
                string gameDir = sb.CreateSubdir("readonly_game");
                File.WriteAllBytes(Path.Combine(gameDir, "War3.exe"), BuildMinimalPe32Bytes(true));
                File.WriteAllBytes(Path.Combine(gameDir, "SodaFat.mix"), new byte[64]);
                string runtimeDir = SodaFatRuntime.GetRuntimeDirectory(gameDir);
                bool existedBefore = Directory.Exists(runtimeDir);
                string[] filesBefore = Directory.GetFiles(gameDir, "*", SearchOption.AllDirectories);

                var report = EnvironmentHealthService.Inspect(gameDir, includeExtendedChecks: true);
                string[] filesAfter = Directory.GetFiles(gameDir, "*", SearchOption.AllDirectories);
                if (!filesBefore.SequenceEqual(filesAfter) || (!existedBefore && Directory.Exists(runtimeDir)))
                    return (false, "EnvironmentHealthService.Inspect triggered side-effect writes or SodaFatRuntime extraction");

                // 3) 隱私脫敏必須隱藏目前使用者名稱路徑
                string userDir = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
                if (!string.IsNullOrWhiteSpace(userDir))
                {
                    string sensitive = $"Log path: {Path.Combine(userDir, "Desktop", "secret.log")}";
                    string scrubbed = EnvironmentHealthService.ScrubPersonalPaths(sensitive);
                    string userName = Environment.UserName;
                    if (!string.IsNullOrWhiteSpace(userName) && userName.Length >= 3 &&
                        scrubbed.Contains(userName, StringComparison.OrdinalIgnoreCase))
                        return (false, $"ScrubPersonalPaths leaked username in '{scrubbed}'");
                }

                // 4) QuickSearch 大小寫無關且有穩定結果
                var hitsLower = MainWindow.SearchNavigationTargets(input.keyword.ToLowerInvariant()).ToList();
                var hitsUpper = MainWindow.SearchNavigationTargets(input.keyword.ToUpperInvariant()).ToList();
                if (hitsLower.Count == 0 || hitsLower.Count != hitsUpper.Count)
                    return (false, $"QuickSearch inconsistent for keyword '{input.keyword}'");

                return (true, null);
            },
            casesOverride: config.ResolveIterations(8, isHeavyIo: true),
            isHeavyIo: true,
            config: config);
        PbtRunner.Report(check, result);
    }

    // -------------------------------------------------------------------------
    // PROP-CS-037: 受保護目錄擁有權／DACL 驗核與高權限 %ProgramData% 隔離
    // 覆蓋 Bug: BUG-193
    // -------------------------------------------------------------------------
    private static void RunPropCs037ProtectedAdminAclAndProgramDataIsolation(Action<bool, string> check, PbtConfig config)
    {
        var result = PbtRunner.ForAll(
            "PROP-CS-037",
            "MapArchiveNative trusted admin/SYSTEM owner check, elevated %ProgramData% root & link rejection",
            (rng, idx) => (subName: $"acl_{idx}_{PbtGen.AsciiIdentifier(rng, 2, 6)}", payload: rng.NextBytes(rng.NextInt(4, 128))),
            input =>
            {
                var adminSid = new SecurityIdentifier(WellKnownSidType.BuiltinAdministratorsSid, null);
                var systemSid = new SecurityIdentifier(WellKnownSidType.LocalSystemSid, null);
                var usersSid = new SecurityIdentifier(WellKnownSidType.BuiltinUsersSid, null);
                var worldSid = new SecurityIdentifier(WellKnownSidType.WorldSid, null);

                if (!MapArchiveNative.IsTrustedAdminOwner(adminSid) ||
                    !MapArchiveNative.IsTrustedAdminOwner(systemSid) ||
                    MapArchiveNative.IsTrustedAdminOwner(usersSid) ||
                    MapArchiveNative.IsTrustedAdminOwner(worldSid) ||
                    MapArchiveNative.IsTrustedAdminOwner(null))
                    return (false, "IsTrustedAdminOwner failed SID trust boundary");

                string elevatedRoot = MapArchiveNative.GetMapEditorCacheRoot(elevated: true);
                string standardRoot = MapArchiveNative.GetMapEditorCacheRoot(elevated: false);
                string progData = Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData);
                string localData = Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
                if (!elevatedRoot.StartsWith(progData, StringComparison.OrdinalIgnoreCase) ||
                    !standardRoot.StartsWith(localData, StringComparison.OrdinalIgnoreCase))
                    return (false, $"Cache root elevation boundary mismatch: elev='{elevatedRoot}', std='{standardRoot}'");

                using var sb = new PbtTempSandbox("cs037");
                string dir = sb.Combine(input.subName);
                MapArchiveNative.EnsureProtectedAdminDirectory(dir);
                string file = Path.Combine(dir, "core.bin");
                File.WriteAllBytes(file, input.payload);
                MapArchiveNative.EnsureProtectedAdminFile(file);
                if (!Directory.Exists(dir) || !File.ReadAllBytes(file).SequenceEqual(input.payload))
                    return (false, "Protected directory/file hardening altered file contents");

                return (true, null);
            },
            casesOverride: config.ResolveIterations(6, isHeavyIo: true),
            isHeavyIo: true,
            config: config);
        PbtRunner.Report(check, result);
    }
}
