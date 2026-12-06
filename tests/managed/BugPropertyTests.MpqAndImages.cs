using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
using war3launcherWPF;
using war3launcherWPF.Services;
using war3launcherWPF.ViewModels;

internal static partial class BugPropertyTests
{
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern bool CreateHardLinkW(string lpFileName, string lpExistingFileName, IntPtr lpSecurityAttributes);

    private static void RunMpqAndImages(string fixture, Action<bool, string> check, PbtConfig config)
    {
        var prevSync = SynchronizationContext.Current;
        SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext(Dispatcher.CurrentDispatcher));
        try
        {
            RunPropCs005MpqRenameEncryptedAndZeroByte(check, config);
            RunPropCs006MpqCrudStateMachineAndBounds(check, config);
            RunPropCs007MalformedMpqMutationFuzz(check, config);
            RunPropCs008SharedBlockAliasesLocaleAndBatchCollision(check, config);
            RunPropCs009AttributesMd5SignCompactAndPtchPrefix(check, config);
            RunPropCs010ManagedMpqFullTableAndProtectedFallback(check, config);
            RunPropCs011MapFileExportHardlinkMultilocaleAndRegPack(check, config);
            RunPropCs012ImageToolsRoundTripAdversarialAndCrossThread(check, config);
            RunPropCs013MapTextScriptTriggerStringsAndReadOnlyAnalysis(check, config);
            RunPropCs014OptimisticDraftAnchorAndLargeBinaryIsolation(check, config);
        }
        finally
        {
            SynchronizationContext.SetSynchronizationContext(prevSync);
        }
    }

    // -------------------------------------------------------------------------
    // PROP-CS-005: MapArchiveNative::MpqRename 0-Byte 加密檔、FIX_KEY 與內容守恆
    // 覆蓋 Bug: BUG-187
    // -------------------------------------------------------------------------
    private static void RunPropCs005MpqRenameEncryptedAndZeroByte(Action<bool, string> check, PbtConfig config)
    {
        var result = PbtRunner.ForAll(
            "PROP-CS-005",
            "MapArchiveNative MpqRename 0-byte encrypted/FIX_KEY & non-empty recrypt byte conservation",
            (rng, idx) =>
            {
                int payloadLen = idx == 0 ? 0 : (rng.NextBool(0.4) ? 0 : rng.NextInt(1, 4096));
                byte[] payload = rng.NextBytes(payloadLen);
                bool fixKey = idx == 0 || rng.NextBool(0.6);
                bool singleUnit = rng.NextBool(0.4);
                bool compress = payloadLen > 0 && rng.NextBool(0.6);
                string srcName = rng.NextBool() ? $"dir_{idx}\\secret_{idx}.bin" : $"secret_{idx}.txt";
                string dstName = rng.NextBool() ? $"renamed_{idx}.bin" : $"nested\\moved_{idx}.dat";
                return (payload, fixKey, singleUnit, compress, srcName, dstName);
            },
            input =>
            {
                using var sb = new PbtTempSandbox("cs005");
                string mapPath = sb.Combine("test.w3x");
                MpqFileFlags flags = MpqFileFlags.Exists | MpqFileFlags.Encrypted;
                if (input.fixKey) flags |= MpqFileFlags.BlockOffsetAdjustedKey;
                if (input.singleUnit) flags |= MpqFileFlags.SingleUnit;
                if (input.compress) flags |= MpqFileFlags.CompressedMulti;

                byte[] w3i = W3iMapInfo.CreateMinimal("PBT-005", "Author", "Desc", "1-2", 2);
                using (var fs = File.Create(mapPath))
                {
                    MapMpqArchive.Create(fs,
                    [
                        new MpqFileSpec("war3map.w3i", w3i),
                        new MpqFileSpec(input.srcName, input.payload, flags),
                        new MpqFileSpec("(listfile)", Encoding.UTF8.GetBytes($"war3map.w3i\r\n{input.srcName}\r\n"))
                    ], hashTableSize: 16);
                }

                byte[] expectedHash = SHA256.HashData(input.payload);
                using var editor = new MapArchiveEditor(mapPath) { ReadOnly = false };
                var entry = editor.GetEntries().FirstOrDefault(e => e.Name.Equals(input.srcName, StringComparison.OrdinalIgnoreCase));
                if (entry == null) return (false, $"Source entry {input.srcName} missing before rename");

                editor.RenameEntry(entry, input.dstName);
                var after = editor.GetEntries().FirstOrDefault(e => e.Name.Equals(input.dstName, StringComparison.OrdinalIgnoreCase));
                if (after == null) return (false, $"Renamed entry {input.dstName} not found");

                byte[] readBack = editor.ReadEntry(input.dstName);
                if (!SHA256.HashData(readBack).SequenceEqual(expectedHash))
                    return (false, $"Content SHA-256 changed after encrypted rename ({input.payload.Length}B -> {readBack.Length}B)");

                // 驗證失敗改名為無效名稱時，原檔與內容不損壞
                byte[] beforeBad = File.ReadAllBytes(mapPath);
                bool rejected = false;
                try { editor.RenameEntry(after, "..\\bad.txt"); }
                catch (InvalidDataException) { rejected = true; }
                if (!rejected || !File.ReadAllBytes(mapPath).SequenceEqual(beforeBad))
                    return (false, "Invalid rename modified archive");

                return (true, null);
            },
            casesOverride: config.ResolveIterations(6, isHeavyIo: true),
            isHeavyIo: true,
            config: config);
        PbtRunner.Report(check, result);
    }

    // -------------------------------------------------------------------------
    // PROP-CS-006: MapArchiveEditor CRUD 狀態機模型對拍、參數邊界與 512 磁區排除
    // 覆蓋 Bug: BUG-188, BUG-192, BUG-204
    // -------------------------------------------------------------------------
    private enum MpqOpKind { Add, Replace, Rename, CaseRename, Delete, SetMaxFiles, ExtractVerify }
    private sealed record MpqOp(MpqOpKind Kind, string Name, string NewName, uint Locale, byte[] Data, uint MaxFiles);

    private sealed class MpqCrudModel
    {
        public Dictionary<(string NormName, uint Locale), (string DisplayName, byte[] Data)> Files { get; } = new();
        public uint MaxFiles = 64;
    }

    private sealed class MpqCrudSut : IDisposable
    {
        public PbtTempSandbox Sandbox { get; } = new("cs006-sm");
        public string ArchivePath { get; }
        public MapArchiveEditor Editor { get; }

        public MpqCrudSut()
        {
            ArchivePath = Sandbox.Combine("crud.mpq");
            string initFile = Sandbox.Combine("init.txt");
            File.WriteAllBytes(initFile, "init"u8.ToArray());
            MapArchiveEditor.CreateArchive(ArchivePath, version: 0, maxFiles: 64, sector: 4096, files: [(initFile, "init.txt")]);
            Editor = new MapArchiveEditor(ArchivePath) { ReadOnly = false };
        }

        public void Dispose()
        {
            Editor.Dispose();
            Sandbox.Dispose();
        }
    }

    private static void RunPropCs006MpqCrudStateMachineAndBounds(Action<bool, string> check, PbtConfig config)
    {
        // A. 邊界參數與 MapEditorPage 磁區選項（絕不含 512）
        var boundsResult = PbtRunner.ForAll(
            "PROP-CS-006a",
            "MapArchiveNative/Editor rejects invalid maxFiles/sectorSize/pseudo-names & UI omits 512 sector",
            (rng, _) =>
            {
                uint badCount = rng.Pick<uint>([0u, 1u, 2u, 3u, 1_048_577u, uint.MaxValue]);
                uint badSector = rng.Pick<uint>([0u, 256u, 512u, 1500u, 3000u, 8_388_608u]);
                return (badCount, badSector);
            },
            input =>
            {
                using var sb = new PbtTempSandbox("cs006-bounds");
                bool rejectedCount = false;
                try { MapArchiveEditor.CreateArchive(sb.Combine("c.mpq"), 0, input.badCount, 4096); }
                catch (ArgumentOutOfRangeException) { rejectedCount = true; }

                bool rejectedSector = false;
                try { MapArchiveEditor.CreateArchive(sb.Combine("s.mpq"), 0, 16, input.badSector); }
                catch (ArgumentOutOfRangeException) { rejectedSector = true; }

                // 無效 handle 呼叫 MpqInfo 必安全回錯而非崩潰
                uint badHandleErr = MapArchiveNative.Info(new MapArchiveNative.ArchiveHandle(), 5u, null, 0, out _);
                if (!rejectedCount || !rejectedSector || badHandleErr == 0)
                    return (false, $"Bounds check failed: count={rejectedCount}, sector={rejectedSector}, badHandle={badHandleErr}");

                return (true, null);
            },
            casesOverride: config.ResolveIterations(8, isHeavyIo: true),
            isHeavyIo: true,
            config: config);
        PbtRunner.Report(check, boundsResult);

        // UI 磁區大小清單一次性確認不含 512
        bool sectorUiOk;
        using (var page = new MapEditorPage())
        {
            var sectorBox = (ComboBox)page.FindName("sectorBox");
            var values = sectorBox.Items.OfType<ComboBoxItem>().Select(i => i.Content?.ToString() ?? "").ToArray();
            sectorUiOk = !values.Contains("512") && values.All(v => uint.TryParse(v, out uint n) && n >= 1024 && (n & (n - 1)) == 0);
        }
        check(sectorUiOk, "PROP-CS-006b MapEditorPage sectorBox strictly omits 512 and lists valid power-of-two >=1024 sectors");

        // B. 狀態機 CRUD 模型對拍
        var smResult = PbtRunner.RunStateMachine(
            "PROP-CS-006",
            "MapArchiveEditor CRUD state machine matches reference dictionary model across locales & renames",
            new PbtStateMachineSpec<MpqCrudModel, MpqCrudSut, MpqOp>
            {
                InitModel = () =>
                {
                    var m = new MpqCrudModel();
                    m.Files[("INIT.TXT", 0u)] = ("init.txt", "init"u8.ToArray());
                    return m;
                },
                InitSut = () => new MpqCrudSut(),
                CleanupSut = s => s.Dispose(),
                MinSteps = 5,
                MaxSteps = 12,
                GenCommand = (rng, _, step) =>
                {
                    string[] names = ["alpha.txt", "Sub\\Beta.dat", "war3map.j", "資源\\中文.txt", "gamma.bin"];
                    uint locale = rng.Pick<uint>([0u, 0x0409u, 0x0804u]);
                    string name = rng.Pick<string>(names);
                    string newName = $"renamed_{step}.txt";
                    byte[] data = rng.NextBytes(rng.NextInt(0, 512));
                    var kind = (MpqOpKind)rng.NextInt(0, 6);
                    uint maxFiles = rng.Pick<uint>([128u, 256u, 512u]);
                    return new MpqOp(kind, name, newName, locale, data, maxFiles);
                },
                ApplyAndCheck = (model, sut, op) =>
                {
                    var ed = sut.Editor;
                    string norm = op.Name.ToUpperInvariant();
                    switch (op.Kind)
                    {
                        case MpqOpKind.Add:
                        case MpqOpKind.Replace:
                            ed.WriteEntry(op.Name, op.Data, op.Locale, force: true);
                            model.Files[(norm, op.Locale)] = (op.Name, op.Data);
                            break;

                        case MpqOpKind.Rename:
                        {
                            if (!model.Files.TryGetValue((norm, op.Locale), out var existing)) break;
                            string newNorm = op.NewName.ToUpperInvariant();
                            if (model.Files.ContainsKey((newNorm, op.Locale))) break;
                            var entry = ed.GetEntries().FirstOrDefault(e => e.Name.Equals(existing.DisplayName, StringComparison.OrdinalIgnoreCase) && e.Locale == op.Locale);
                            if (entry == null) return (false, $"Missing entry {existing.DisplayName} (loc={op.Locale}) for rename");
                            ed.RenameEntry(entry, op.NewName);
                            model.Files.Remove((norm, op.Locale));
                            model.Files[(newNorm, op.Locale)] = (op.NewName, existing.Data);
                            break;
                        }

                        case MpqOpKind.CaseRename:
                        {
                            if (!model.Files.TryGetValue((norm, op.Locale), out var existing)) break;
                            string swapped = existing.DisplayName.Any(char.IsLower) ? existing.DisplayName.ToUpperInvariant() : existing.DisplayName.ToLowerInvariant();
                            ed.WriteEntry(swapped, existing.Data, op.Locale, force: true);
                            model.Files[(norm, op.Locale)] = (swapped, existing.Data);
                            break;
                        }

                        case MpqOpKind.Delete:
                        {
                            if (model.Files.Count <= 1 || !model.Files.TryGetValue((norm, op.Locale), out var existing)) break;
                            var entry = ed.GetEntries().FirstOrDefault(e => e.Name.Equals(existing.DisplayName, StringComparison.OrdinalIgnoreCase) && e.Locale == op.Locale);
                            if (entry == null) return (false, $"Missing entry {existing.DisplayName} for delete");
                            ed.DeleteEntries([entry]);
                            model.Files.Remove((norm, op.Locale));
                            break;
                        }

                        case MpqOpKind.SetMaxFiles:
                            if (op.MaxFiles > model.MaxFiles)
                            {
                                ed.SetMaxFiles(op.MaxFiles);
                                model.MaxFiles = op.MaxFiles;
                            }
                            break;

                        case MpqOpKind.ExtractVerify:
                        {
                            foreach (var kv in model.Files)
                            {
                                byte[] actual = ed.ReadEntry(kv.Value.DisplayName, kv.Key.Locale);
                                if (!actual.SequenceEqual(kv.Value.Data))
                                    return (false, $"ReadEntry mismatch for {kv.Value.DisplayName} (loc={kv.Key.Locale})");
                            }
                            break;
                        }
                    }
                    return (true, null);
                },
                Invariant = (model, sut) =>
                {
                    var entries = sut.Editor.GetEntries().Where(e => !e.InternalName).ToList();
                    foreach (var kv in model.Files)
                    {
                        var found = entries.FirstOrDefault(e => e.Name.Equals(kv.Value.DisplayName, StringComparison.OrdinalIgnoreCase) && e.Locale == kv.Key.Locale);
                        if (found == null)
                            return (false, $"Invariant lost entry {kv.Value.DisplayName} (loc={kv.Key.Locale})");
                        if (found.Size != (uint)kv.Value.Data.Length)
                            return (false, $"Size mismatch for {kv.Value.DisplayName}: expected {kv.Value.Data.Length}, got {found.Size}");
                    }
                    return (true, null);
                },
                FormatCommand = c => $"{c.Kind}({c.Name},loc={c.Locale},{c.Data.Length}B)"
            },
            casesOverride: config.ResolveIterations(5, isHeavyIo: true),
            isHeavyIo: true,
            config: config);
        PbtRunner.Report(check, smResult);
    }

    // -------------------------------------------------------------------------
    // PROP-CS-007: 畸形 MPQ v1..v4 / HET / BET / UserData / SQP / MPK 二進位突變
    // 覆蓋 Bug: BUG-189
    // -------------------------------------------------------------------------
    private static void RunPropCs007MalformedMpqMutationFuzz(Action<bool, string> check, PbtConfig config)
    {
        var result = PbtRunner.ForAll(
            "PROP-CS-007",
            "MapArchiveNative handles hostile mutated MPQ v1..v4/HET/BET/UserData/SQP/SECTOR_CRC without native crash",
            (rng, idx) =>
            {
                int variant = idx % 5;
                uint version = (uint)(idx % 4);
                byte[] seedPayload = rng.NextBytes(rng.NextInt(16, 1024));
                int mutCount = rng.NextInt(1, 6);
                return (variant, version, seedPayload, mutCount, subSeed: rng.NextU64());
            },
            input =>
            {
                using var sb = new PbtTempSandbox("cs007");
                var subRng = new PbtRng(input.subSeed);

                if (input.variant == 0)
                {
                    // 單磁區 MPQ_FILE_SECTOR_CRC 壓縮與緊縮不可損毀資料
                    string crcMap = sb.Combine("crc.mpq");
                    using (var fs = File.Create(crcMap))
                    {
                        MapMpqArchive.Create(fs,
                        [
                            new MpqFileSpec("sector.bin", input.seedPayload, MpqFileFlags.Exists | MpqFileFlags.CompressedMulti | MpqFileFlags.SectorCrc),
                            new MpqFileSpec("(listfile)", Encoding.UTF8.GetBytes("sector.bin\r\n"))
                        ], hashTableSize: 16);
                    }
                    using var ed = new MapArchiveEditor(crcMap) { ReadOnly = false };
                    ed.CompactArchive();
                    byte[] read = ed.ReadEntry("sector.bin");
                    return (read.SequenceEqual(input.seedPayload), "Single-sector SECTOR_CRC data corrupted after compact");
                }

                // 構造有效 v1..v4 MPQ 後注入結構化畸形突變
                string validPath = sb.Combine("seed.mpq");
                string dataFile = sb.Combine("d.bin");
                File.WriteAllBytes(dataFile, input.seedPayload);
                MapArchiveEditor.CreateArchive(validPath, version: input.version, maxFiles: 16, sector: 4096, files: [(dataFile, "d.bin")]);
                byte[] bytes = File.ReadAllBytes(validPath);

                if (input.variant == 1 && bytes.Length >= 32)
                {
                    // 膨脹 dwArchiveSize > EOF 測試 SFileVerify 無號下溢防護
                    BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(8, 4), (uint)bytes.Length + 0x100000u);
                }
                else if (input.variant == 2)
                {
                    // 注入畸形 MPQ UserData (dwHeaderOffs 超界或重疊)
                    byte[] ud = new byte[512 + bytes.Length];
                    "MPQ\x1B"u8.CopyTo(ud.AsSpan(0, 4));
                    BinaryPrimitives.WriteUInt32LittleEndian(ud.AsSpan(4, 4), 256u);
                    BinaryPrimitives.WriteUInt32LittleEndian(ud.AsSpan(8, 4), subRng.Pick<uint>([0u, 12u, 0xFFFF0000u, 512u]));
                    BinaryPrimitives.WriteUInt32LittleEndian(ud.AsSpan(12, 4), subRng.Pick<uint>([0u, 1024u, uint.MaxValue]));
                    bytes.CopyTo(ud, 512);
                    bytes = ud;
                }
                else if (input.variant == 3)
                {
                    // 截斷 HET/BET 區域或隨機位元翻轉
                    bytes = PbtGen.MutateBytes(subRng, bytes, input.mutCount);
                }
                else
                {
                    // 偽造 SQP/MPK 標頭或極短截斷標頭
                    byte[] hostile = subRng.NextBytes(subRng.NextInt(12, 128));
                    if (hostile.Length >= 4)
                        (subRng.NextBool() ? "MPQ\x1A"u8 : "MPK\x1A"u8).CopyTo(hostile.AsSpan(0, 4));
                    bytes = hostile;
                }

                string hostilePath = sb.Combine("hostile.mpq");
                File.WriteAllBytes(hostilePath, bytes);
                try
                {
                    using var ed = new MapArchiveEditor(hostilePath);
                    _ = ed.GetEntries();
                    _ = ed.VerifySignature();
                }
                catch (Exception ex) when (ex is IOException or InvalidDataException or InvalidOperationException or ArgumentException)
                {
                    // 預期內之受控拒絕
                }
                return (true, null);
            },
            casesOverride: config.ResolveIterations(10, isHeavyIo: true),
            isHeavyIo: true,
            config: config);
        PbtRunner.Report(check, result);
    }

    // -------------------------------------------------------------------------
    // PROP-CS-008: 共用區塊別名、多語系隔離與批次寫入正規化碰撞
    // 覆蓋 Bug: BUG-190, BUG-195
    // -------------------------------------------------------------------------
    private static void RunPropCs008SharedBlockAliasesLocaleAndBatchCollision(Action<bool, string> check, PbtConfig config)
    {
        var result = PbtRunner.ForAll(
            "PROP-CS-008",
            "MPQ multi-locale isolation & batch AddFiles case/slash duplicate collision rejection",
            (rng, _) =>
            {
                byte[] enData = rng.NextBytes(rng.NextInt(8, 256));
                byte[] zhData = rng.NextBytes(rng.NextInt(8, 256));
                byte[] neutralData = rng.NextBytes(rng.NextInt(8, 256));
                string baseName = $"Units\\Text_{PbtGen.AsciiIdentifier(rng, 2, 6)}.txt";
                return (enData, zhData, neutralData, baseName);
            },
            input =>
            {
                using var sb = new PbtTempSandbox("cs008");
                string mpqPath = sb.Combine("locales.mpq");
                string f0 = sb.Combine("f0.bin");
                File.WriteAllBytes(f0, input.neutralData);
                MapArchiveEditor.CreateArchive(mpqPath, 0, 64, 4096, [(f0, input.baseName)]);

                using var ed = new MapArchiveEditor(mpqPath) { ReadOnly = false };
                ed.WriteEntry(input.baseName, input.enData, locale: 0x0409u, force: true);
                ed.WriteEntry(input.baseName, input.zhData, locale: 0x0804u, force: true);

                // 刪除 enUS (0x0409) 絕不可破壞 neutral (0) 與 zhCN (0x0804)
                var enEntry = ed.GetEntries().Single(e => e.Name.Equals(input.baseName, StringComparison.OrdinalIgnoreCase) && e.Locale == 0x0409u);
                ed.DeleteEntries([enEntry]);

                if (!ed.ReadEntry(input.baseName, 0u).SequenceEqual(input.neutralData))
                    return (false, "Deleting 0x0409 corrupted neutral locale entry");
                if (!ed.ReadEntry(input.baseName, 0x0804u).SequenceEqual(input.zhData))
                    return (false, "Deleting 0x0409 corrupted 0x0804 locale entry");

                // 批次 AddFiles 含僅大小寫／斜線不同之重複鍵必須拒絕且完全不修改 MPQ
                byte[] snapshot = File.ReadAllBytes(mpqPath);
                string aFile = sb.Combine("a.bin");
                string bFile = sb.Combine("b.bin");
                File.WriteAllBytes(aFile, "one"u8.ToArray());
                File.WriteAllBytes(bFile, "two"u8.ToArray());
                bool collisionRejected = false;
                try
                {
                    ed.AddFiles([(aFile, "Folder/DupName.txt"), (bFile, "folder\\dupname.txt")]);
                }
                catch (InvalidDataException)
                {
                    collisionRejected = true;
                }
                if (!collisionRejected || !File.ReadAllBytes(mpqPath).SequenceEqual(snapshot))
                    return (false, "Batch AddFiles allowed slash/case collision or mutated archive");

                return (true, null);
            },
            casesOverride: config.ResolveIterations(6, isHeavyIo: true),
            isHeavyIo: true,
            config: config);
        PbtRunner.Report(check, result);
    }

    // -------------------------------------------------------------------------
    // PROP-CS-009: MpqAttributes 0-Byte 空檔 MD5、MpqSign、PTCH 前綴與 Compact 交易性
    // 覆蓋 Bug: BUG-191
    // -------------------------------------------------------------------------
    private static void RunPropCs009AttributesMd5SignCompactAndPtchPrefix(Action<bool, string> check, PbtConfig config)
    {
        byte[] emptyMd5 = [0xD4, 0x1D, 0x8C, 0xD9, 0x8F, 0x00, 0xB2, 0x04, 0xE9, 0x80, 0x09, 0x98, 0xEC, 0xF8, 0x42, 0x7E];

        var result = PbtRunner.ForAll(
            "PROP-CS-009",
            "MpqAttributes 0B empty MD5, PTCH-prefixed regular data preservation, MpqSign & Compact atomicity",
            (rng, idx) =>
            {
                byte[] tail = rng.NextBytes(rng.NextInt(4, 256));
                byte[] ptchData = new byte[4 + tail.Length];
                "PTCH"u8.CopyTo(ptchData.AsSpan(0, 4));
                tail.CopyTo(ptchData, 4);
                string emptyName = $"empty_{idx}.txt";
                string ptchName = $"data_{idx}.bin";
                return (ptchData, emptyName, ptchName);
            },
            input =>
            {
                using var sb = new PbtTempSandbox("cs009");
                string mpqPath = sb.Combine("attr.mpq");
                string fEmpty = sb.Combine("empty.txt");
                string fPtch = sb.Combine("ptch.bin");
                File.WriteAllBytes(fEmpty, Array.Empty<byte>());
                File.WriteAllBytes(fPtch, input.ptchData);
                MapArchiveEditor.CreateArchive(mpqPath, 0, 64, 4096, [(fEmpty, input.emptyName), (fPtch, input.ptchName)]);

                using var ed = new MapArchiveEditor(mpqPath) { ReadOnly = false };
                ed.UpdateAttributes();
                byte[] attrs = ed.ReadEntry("(attributes)");
                // 驗證 (attributes) 內確實包含 0B 檔案的 RFC 1321 標準空串 MD5
                bool hasEmptyMd5 = false;
                for (int i = 0; i + 16 <= attrs.Length; i++)
                {
                    if (attrs.AsSpan(i, 16).SequenceEqual(emptyMd5)) { hasEmptyMd5 = true; break; }
                }
                if (!hasEmptyMd5)
                    return (false, "(attributes) missing RFC 1321 empty-file MD5 for 0-byte named file");

                // 驗證以 "PTCH" 開頭的一般資料在 Compact 與簽章後位元組完全不變
                ed.AddWeakSignature();
                uint sigStatus = ed.VerifySignature();
                if (sigStatus != 2)
                    return (false, $"Expected weak signature verified (2), got {sigStatus}");

                ed.CompactArchive();
                if (!ed.ReadEntry(input.ptchName).SequenceEqual(input.ptchData))
                    return (false, "PTCH-prefixed regular data was altered after CompactArchive");
                if (ed.ReadEntry(input.emptyName).Length != 0)
                    return (false, "0-byte entry length changed after CompactArchive");
                if (Directory.GetFiles(sb.Root, "*.compact*").Length != 0)
                    return (false, "Orphan .compact file left behind");

                return (true, null);
            },
            casesOverride: config.ResolveIterations(5, isHeavyIo: true),
            isHeavyIo: true,
            config: config);
        PbtRunner.Report(check, result);
    }

    // -------------------------------------------------------------------------
    // PROP-CS-010: 託管 MapMpqArchive 滿表防護、畸形容錯與受保護地圖降級顯示
    // 覆蓋 Bug: BUG-194, BUG-202
    // -------------------------------------------------------------------------
    private static void RunPropCs010ManagedMpqFullTableAndProtectedFallback(Action<bool, string> check, PbtConfig config)
    {
        var result = PbtRunner.ForAll(
            "PROP-CS-010",
            "Managed MapMpqArchive guarantees free hash terminator slot, bounds hostile input & degrades protected maps",
            (rng, _) =>
            {
                int count = rng.Pick<int>([1, 2, 3, 4, 7, 8, 15, 16]);
                var files = new List<(string Name, byte[] Data)>(count);
                for (int i = 0; i < count; i++)
                    files.Add(($"file_{i}.dat", rng.NextBytes(rng.NextInt(0, 128))));
                uint badHashTableSize = rng.Pick<uint>([3u, 5u, 13u, 17u]);
                return (files, badHashTableSize);
            },
            input =>
            {
                // 1) Create 後查詢不存在的檔名必須有限步終止（驗證 files.Count < hashTableSize 保留終止槽）
                using var ms = new MemoryStream();
                var specs = input.files.Select(f => new MpqFileSpec(f.Name, f.Data)).ToList();
                MapMpqArchive.Create(ms, specs, leaveOpen: true);
                ms.Position = 0;
                using (var archive = MapMpqArchive.Open(ms))
                {
                    bool missingThrew = false;
                    try
                    {
                        using var missing = archive.OpenFile("definitely_missing_name_xyz.bin");
                    }
                    catch (FileNotFoundException)
                    {
                        missingThrew = true;
                    }
                    if (!missingThrew)
                        return (false, "Non-existent file did not terminate with FileNotFoundException");
                    foreach (var f in input.files)
                    {
                        using var s = archive.OpenFile(f.Name);
                        using var copy = new MemoryStream();
                        s.CopyTo(copy);
                        if (!copy.ToArray().SequenceEqual(f.Data))
                            return (false, $"Managed MPQ round-trip mismatch on {f.Name}");
                    }
                }

                // 2) 含合法 MPQ\x1A 但混淆 hashTableSize 的受保護地圖必降級可見，而非從清單消失
                using var sb = new PbtTempSandbox("cs010");
                string gameDir = sb.CreateSubdir("game");
                string mapsDir = sb.CreateSubdir("game", "Maps");
                string protPath = Path.Combine(mapsDir, "Prot.w3x");
                byte[] prot = new byte[2048];
                "HM3W"u8.CopyTo(prot.AsSpan(0, 4));
                "MPQ\x1A"u8.CopyTo(prot.AsSpan(0x200, 4));
                BinaryPrimitives.WriteUInt32LittleEndian(prot.AsSpan(0x204, 4), 32u);
                BinaryPrimitives.WriteUInt32LittleEndian(prot.AsSpan(0x208, 4), 1024u);
                BinaryPrimitives.WriteUInt16LittleEndian(prot.AsSpan(0x20E, 2), 3);
                BinaryPrimitives.WriteUInt32LittleEndian(prot.AsSpan(0x210, 4), 0x7FFFFu);
                BinaryPrimitives.WriteUInt32LittleEndian(prot.AsSpan(0x214, 4), 0x7FFFFu);
                BinaryPrimitives.WriteUInt32LittleEndian(prot.AsSpan(0x218, 4), input.badHashTableSize);
                BinaryPrimitives.WriteUInt32LittleEndian(prot.AsSpan(0x21C, 4), input.badHashTableSize);
                File.WriteAllBytes(protPath, prot);

                if (!MapMpqArchive.HasMpqHeader(protPath))
                    return (false, "HasMpqHeader missed protected map signature");

                using var vm = new MapManagerViewModel(new PbtQuietLogger(), new PbtStubWarcraftService(gameDir));
                PumpTask(vm.Initialization);
                var info = vm.ReadMapInfoCore(protPath);
                if (info == null || !info.IsProtected)
                    return (false, "Protected map vanished instead of degrading to protected MapInfo");

                return (true, null);
            },
            casesOverride: config.ResolveIterations(5, isHeavyIo: true),
            isHeavyIo: true,
            config: config);
        PbtRunner.Report(check, result);
    }

    // -------------------------------------------------------------------------
    // PROP-CS-011: MapFileExport 防原圖／Hardlink 覆寫、多語系單射匯出與 .reg 保護
    // 覆蓋 Bug: BUG-196, BUG-203
    // -------------------------------------------------------------------------
    private static void RunPropCs011MapFileExportHardlinkMultilocaleAndRegPack(Action<bool, string> check, PbtConfig config)
    {
        var result = PbtRunner.ForAll(
            "PROP-CS-011",
            "MapFileExport blocks source/hardlink overwrite, multi-locale export is injective & .reg is never silently clobbered",
            (rng, idx) =>
            {
                byte[] d0 = rng.NextBytes(rng.NextInt(4, 128));
                byte[] dEn = rng.NextBytes(rng.NextInt(4, 128));
                byte[] dZh = rng.NextBytes(rng.NextInt(4, 128));
                string fileName = $"res_{idx}.txt";
                return (d0, dEn, dZh, fileName);
            },
            input =>
            {
                using var sb = new PbtTempSandbox("cs011");
                string mpqPath = sb.Combine("source.w3x");
                string tmpSrc = sb.Combine("init.bin");
                File.WriteAllBytes(tmpSrc, input.d0);
                MapArchiveEditor.CreateArchive(mpqPath, 0, 32, 4096, [(tmpSrc, input.fileName)]);
                byte[] origMpqBytes = File.ReadAllBytes(mpqPath);

                // 1) 禁止覆寫原地圖路徑
                bool rejectedDirect = false;
                try { MapFileExport.WriteBytes(mpqPath, "evil"u8.ToArray(), mpqPath); }
                catch (IOException) { rejectedDirect = true; }
                if (!rejectedDirect || !File.ReadAllBytes(mpqPath).SequenceEqual(origMpqBytes))
                    return (false, "MapFileExport allowed direct overwrite of source map");

                // 2) 禁止覆寫原地圖的 NTFS Hardlink 別名
                string hardlink = sb.Combine("hardlink_alias.w3x");
                if (CreateHardLinkW(hardlink, mpqPath, IntPtr.Zero))
                {
                    bool rejectedLink = false;
                    try { MapFileExport.WriteBytes(hardlink, "evil2"u8.ToArray(), mpqPath); }
                    catch (IOException) { rejectedLink = true; }
                    if (!rejectedLink || !File.ReadAllBytes(mpqPath).SequenceEqual(origMpqBytes))
                        return (false, "MapFileExport allowed overwrite via NTFS hardlink alias");
                }

                // 3) 多語系批次匯出單射性（不互相覆蓋、亦不覆蓋既有檔案）
                using (var ed = new MapArchiveEditor(mpqPath) { ReadOnly = false })
                {
                    ed.WriteEntry(input.fileName, input.dEn, locale: 0x0409u, force: true);
                    ed.WriteEntry(input.fileName, input.dZh, locale: 0x0804u, force: true);

                    string outDir = sb.CreateSubdir("export");
                    string preExisting = Path.Combine(outDir, Path.GetFileNameWithoutExtension(input.fileName) + ".locale-409" + Path.GetExtension(input.fileName));
                    File.WriteAllText(preExisting, "KEEP-ME");

                    var matching = ed.GetEntries().Where(e => e.Name.Equals(input.fileName, StringComparison.OrdinalIgnoreCase)).ToList();
                    ed.ExtractEntries(matching, outDir);

                    if (File.ReadAllText(preExisting) != "KEEP-ME")
                        return (false, "ExtractEntries overwrote pre-existing .locale file");

                    string[] exported = Directory.GetFiles(outDir);
                    if (exported.Length != matching.Count + 1)
                        return (false, $"Expected {matching.Count + 1} files in export dir, got {exported.Length}");
                    if (Directory.GetFiles(outDir, "*.exporting").Length != 0)
                        return (false, "Temp .exporting file leaked");
                }

                // 4) MapResourcePack 同名 .reg 存在時拒絕覆蓋
                string packPath = sb.Combine("mypack.mpq");
                string regPath = sb.Combine("mypack.reg");
                File.WriteAllText(regPath, "EXISTING-REG");
                bool regProtected = false;
                try { MapResourcePack.CreateArchive(packPath, registry: true); }
                catch (IOException) { regProtected = true; }
                if (!regProtected || File.ReadAllText(regPath) != "EXISTING-REG" || File.Exists(packPath))
                    return (false, "MapResourcePack overwrote existing .reg or created partial pack");

                return (true, null);
            },
            casesOverride: config.ResolveIterations(5, isHeavyIo: true),
            isHeavyIo: true,
            config: config);
        PbtRunner.Report(check, result);
    }

    // -------------------------------------------------------------------------
    // PROP-CS-012: MapImageTools BLP1/BLP2/TGA 往返、對抗式突變與跨執行緒凍結編碼
    // 覆蓋 Bug: BUG-197, BUG-198, BUG-199
    // -------------------------------------------------------------------------
    private static void RunPropCs012ImageToolsRoundTripAdversarialAndCrossThread(Action<bool, string> check, PbtConfig config)
    {
        var result = PbtRunner.ForAll(
            "PROP-CS-012",
            "MapImageTools TGA/PNG/BLP round-trip, 148B BLP2, hostile overflow/RST rejection & frozen cross-thread encode",
            (rng, idx) =>
            {
                int w = rng.Pick<int>([1, 2, 3, 4, 7, 8, 16, 24]);
                int h = rng.Pick<int>([1, 2, 3, 5, 8, 16, 20]);
                byte[] pixels = rng.NextBytes(w * h * 4);
                int hostileKind = idx % 5;
                return (w, h, pixels, hostileKind, subSeed: rng.NextU64());
            },
            input =>
            {
                // 1) TGA & PNG 無損往返 + 背景工作執行緒編碼已凍結影像（BUG-198）
                var bmp = BitmapSource.Create(input.w, input.h, 96, 96, PixelFormats.Bgra32, null, input.pixels, input.w * 4);
                bmp.Freeze();

                byte[] tgaBytes = Task.Run(() => MapImageTools.Encode(bmp, ".tga")).GetAwaiter().GetResult();
                var tgaDecoded = MapImageTools.Decode(tgaBytes, ".tga");
                byte[] tgaBack = new byte[input.w * input.h * 4];
                new FormatConvertedBitmap(tgaDecoded, PixelFormats.Bgra32, null, 0).CopyPixels(tgaBack, input.w * 4, 0);
                if (!tgaBack.SequenceEqual(input.pixels))
                    return (false, $"TGA lossless round-trip pixel mismatch ({input.w}x{input.h})");

                byte[] pngBytes = Task.Run(() => MapImageTools.Encode(bmp, ".png")).GetAwaiter().GetResult();
                var pngDecoded = MapImageTools.Decode(pngBytes, ".png");
                if (pngDecoded.PixelWidth != input.w || pngDecoded.PixelHeight != input.h)
                    return (false, "PNG round-trip dimension mismatch");

                // 2) BLP1 編解碼往返（含非 2 的冪與 mipmap）
                byte[] blpBytes = MapImageTools.Encode(bmp, ".blp", jpegQuality: 90, mipmaps: true);
                var blpDecoded = MapImageTools.Decode(blpBytes, ".blp", 0);
                if (blpDecoded.PixelWidth != input.w || blpDecoded.PixelHeight != input.h)
                    return (false, "BLP1 round-trip dimension mismatch");

                // 3) 對抗式畸形輸入：僅可拋 InvalidDataException，絕不拋 StackOverflow / EndOfStream / Overflow
                byte[] hostile;
                string ext;
                if (input.hostileKind == 0)
                {
                    // 32-bit 溢位：headerSize(156) + 4 + jpegHeaderSize(uint.MaxValue - 10)
                    hostile = (byte[])blpBytes.Clone();
                    BinaryPrimitives.WriteUInt32LittleEndian(hostile.AsSpan(156, 4), uint.MaxValue - 10u);
                    ext = ".blp";
                }
                else if (input.hostileKind == 1)
                {
                    // 截斷 TGA（歷史上拋 EndOfStreamException 而未轉譯為 InvalidDataException）
                    hostile = tgaBytes.AsSpan(0, Math.Max(18, tgaBytes.Length - 2)).ToArray();
                    ext = ".tga";
                }
                else if (input.hostileKind == 2)
                {
                    // 合法 148-byte BLP2 標頭但資料截斷：驗證標頭長度檢查不誤拒 148B BLP2 結構
                    hostile = new byte[148];
                    "BLP2"u8.CopyTo(hostile.AsSpan(0, 4));
                    BinaryPrimitives.WriteUInt32LittleEndian(hostile.AsSpan(4, 4), 1u); // type=1
                    BinaryPrimitives.WriteInt32LittleEndian(hostile.AsSpan(12, 4), 4);
                    BinaryPrimitives.WriteInt32LittleEndian(hostile.AsSpan(16, 4), 4);
                    ext = ".blp";
                }
                else if (input.hostileKind == 3)
                {
                    // 超大尺寸 width * height > int.MaxValue 溢位防護
                    hostile = new byte[32];
                    hostile[2] = 2; // uncompressed RGB TGA
                    BinaryPrimitives.WriteUInt16LittleEndian(hostile.AsSpan(12, 2), 65535);
                    BinaryPrimitives.WriteUInt16LittleEndian(hostile.AsSpan(14, 2), 65535);
                    hostile[16] = 32;
                    ext = ".tga";
                }
                else
                {
                    // 大量連續 JPEG Restart Markers (0xFFD0..0xFFD7) 防 NextBit 遞迴爆棧
                    var subRng = new PbtRng(input.subSeed);
                    hostile = new byte[2048];
                    "BLP1"u8.CopyTo(hostile.AsSpan(0, 4));
                    BinaryPrimitives.WriteInt32LittleEndian(hostile.AsSpan(12, 4), 8);
                    BinaryPrimitives.WriteInt32LittleEndian(hostile.AsSpan(16, 4), 8);
                    BinaryPrimitives.WriteUInt32LittleEndian(hostile.AsSpan(28, 4), 200u);
                    BinaryPrimitives.WriteUInt32LittleEndian(hostile.AsSpan(92, 4), 1600u);
                    BinaryPrimitives.WriteUInt32LittleEndian(hostile.AsSpan(156, 4), 40u);
                    for (int i = 200; i + 1 < 1800; i += 2)
                    {
                        hostile[i] = 0xFF;
                        hostile[i + 1] = (byte)(0xD0 + (i % 8));
                    }
                    ext = ".blp";
                }

                try
                {
                    _ = MapImageTools.Decode(hostile, ext);
                }
                catch (InvalidDataException)
                {
                    // 預期行為
                }
                catch (Exception ex)
                {
                    return (false, $"Hostile {ext} kind={input.hostileKind} threw {ex.GetType().Name} instead of InvalidDataException: {ex.Message}");
                }

                return (true, null);
            },
            casesOverride: config.ResolveIterations(15, isHeavyIo: false),
            config: config);
        PbtRunner.Report(check, result);
    }

    // -------------------------------------------------------------------------
    // PROP-CS-013: MapTextDocument 混合編碼保真、Scripts\war3map.j 回退、WTS 與唯讀分析
    // 覆蓋 Bug: BUG-200, BUG-201, BUG-234
    // -------------------------------------------------------------------------
    private static void RunPropCs013MapTextScriptTriggerStringsAndReadOnlyAnalysis(Action<bool, string> check, PbtConfig config)
    {
        var result = PbtRunner.ForAll(
            "PROP-CS-013",
            "MapTextDocument BOM+mixed-bytes preservation, Scripts\\war3map.j fallback, WTS & read-only MapResourceAnalysis",
            (rng, idx) =>
            {
                // UTF-8 BOM + ASCII + 刻意插入非法 UTF-8 位元組 (0xB0, 0xA1 等 Big5/GBK 混合)
                byte[] mixed = [0xEF, 0xBB, 0xBF, .. Encoding.ASCII.GetBytes($"// line {idx}\n"), 0xB0, 0xA1, 0xFF, 0xFE, (byte)'\n'];
                string assetName = $"Custom\\Asset_{idx}.blp";
                string wtsVal = $"多行文字_{idx}\n第二行";
                return (mixed, assetName, wtsVal, id: (uint)rng.NextInt(1, 500));
            },
            input =>
            {
                // 1) UTF-8 BOM + 混合無效位元組必回退原始位元組模式且不拋錯、Encode 100% 還原
                var doc = MapTextDocument.Decode(input.mixed);
                if (!doc.Encode(doc.Text).SequenceEqual(input.mixed))
                    return (false, "MapTextDocument failed lossless round-trip for BOM + mixed invalid UTF-8 bytes");

                // 2a) MapTriggerStrings 對重複 STRING <id> 必嚴格拒絕（BUG-201 fail-closed）
                string dupWtsText = $"STRING {input.id}\r\n{{\r\nFirst_{input.id}\r\n}}\r\n\r\nSTRING {input.id}\r\n{{\r\n{input.wtsVal}\r\n}}\r\n";
                using (var dupMs = new MemoryStream(Encoding.UTF8.GetPreamble().Concat(Encoding.UTF8.GetBytes(dupWtsText)).ToArray()))
                {
                    bool dupRejected = false;
                    try { _ = MapTriggerStrings.Read(dupMs); }
                    catch (InvalidDataException) { dupRejected = true; }
                    if (!dupRejected)
                        return (false, $"MapTriggerStrings accepted duplicate STRING {input.id} instead of throwing InvalidDataException");
                }

                // 2b) 唯一 STRING <id>（含 UTF-8 BOM 與多行內容）必正確 Localize
                string validWtsText = $"STRING {input.id}\r\n{{\r\n{input.wtsVal}\r\n}}\r\n\r\nSTRING {input.id + 1}\r\n{{\r\nSecond_{input.id}\r\n}}\r\n";
                using (var wtsMs = new MemoryStream(Encoding.UTF8.GetPreamble().Concat(Encoding.UTF8.GetBytes(validWtsText)).ToArray()))
                {
                    var ts = MapTriggerStrings.Read(wtsMs);
                    string? loc = $"TRIGSTR_{input.id:D3}".Localize(ts);
                    string firstLine = input.wtsVal.Split('\n')[0];
                    if (string.IsNullOrEmpty(loc) || !loc.Contains(firstLine, StringComparison.Ordinal))
                        return (false, $"MapTriggerStrings failed to localize TRIGSTR_{input.id:D3}: got '{loc}'");
                }

                // 3) 僅含 Scripts\war3map.j 之無 (listfile) MPQ：ScriptSource 回退成功且 MapResourceAnalysis 嚴格唯讀
                using var sb = new PbtTempSandbox("cs013");
                string mpqPath = sb.Combine("scripts_only.w3x");
                string jass = $"function main takes nothing returns nothing\ncall Preload(\"{input.assetName.Replace("\\", "\\\\")}\")\nendfunction\n";
                using (var fs = File.Create(mpqPath))
                {
                    MapMpqArchive.Create(fs,
                    [
                        new MpqFileSpec("Scripts\\war3map.j", Encoding.UTF8.GetBytes(jass)),
                        new MpqFileSpec(input.assetName, "BLP-FAKE"u8.ToArray())
                    ], hashTableSize: 16);
                }

                byte[] hashBefore = SHA256.HashData(File.ReadAllBytes(mpqPath));
                DateTime mtimeBefore = File.GetLastWriteTimeUtc(mpqPath);
                string[] filesBefore = Directory.GetFiles(sb.Root);

                using (var ed = new MapArchiveEditor(mpqPath))
                {
                    string scriptText = MapScriptSource.ReadText(ed);
                    if (!scriptText.Contains("Preload", StringComparison.Ordinal))
                        return (false, "MapScriptSource failed fallback to Scripts\\war3map.j");

                    var analysis = MapResourceAnalysis.Analyze(ed, CancellationToken.None);
                    if (analysis.NewNames < 1 || !ed.GetEntries().Any(e => e.Name.Equals(input.assetName, StringComparison.OrdinalIgnoreCase)))
                        return (false, "MapResourceAnalysis failed to discover referenced asset");

                    // 取消 token 必即時中止
                    using var cts = new CancellationTokenSource();
                    cts.Cancel();
                    bool cancelled = false;
                    try { MapResourceAnalysis.Analyze(ed, cts.Token); }
                    catch (OperationCanceledException) { cancelled = true; }
                    if (!cancelled) return (false, "MapResourceAnalysis ignored cancelled CancellationToken");
                }

                byte[] hashAfter = SHA256.HashData(File.ReadAllBytes(mpqPath));
                DateTime mtimeAfter = File.GetLastWriteTimeUtc(mpqPath);
                string[] filesAfter = Directory.GetFiles(sb.Root);
                if (!hashBefore.SequenceEqual(hashAfter) || mtimeBefore != mtimeAfter || !filesBefore.SequenceEqual(filesAfter))
                    return (false, "MapResourceAnalysis modified source map or left sidecar files");

                return (true, null);
            },
            casesOverride: config.ResolveIterations(5, isHeavyIo: true),
            isHeavyIo: true,
            config: config);
        PbtRunner.Report(check, result);
    }

    // -------------------------------------------------------------------------
    // PROP-CS-014: MapArchiveEditor 樂觀鎖草稿版本錨點與含 NUL 二進位預覽隔離
    // 覆蓋 Bug: BUG-205
    // -------------------------------------------------------------------------
    private static void RunPropCs014OptimisticDraftAnchorAndLargeBinaryIsolation(Action<bool, string> check, PbtConfig config)
    {
        var result = PbtRunner.ForAll(
            "PROP-CS-014",
            "MapArchiveEditor WriteEntryIfUnchanged optimistic lock rejects stale drafts & ProbeEntryVersion isolates NUL/oversize binaries",
            (rng, idx) =>
            {
                byte[] v0 = Encoding.UTF8.GetBytes($"// draft v0 {idx}\n" + PbtGen.AsciiIdentifier(rng, 4, 24));
                byte[] v1 = Encoding.UTF8.GetBytes($"// newer v1 {idx}\n" + PbtGen.AsciiIdentifier(rng, 4, 24));
                byte[] staleDraft = Encoding.UTF8.GetBytes($"// stale draft {idx}");
                byte[] nulBinary = new byte[rng.NextInt(16, 256)];
                for (int i = 0; i < nulBinary.Length; i++) nulBinary[i] = (i % 3 == 0) ? (byte)0x00 : (byte)rng.NextInt(1, 255);
                return (v0, v1, staleDraft, nulBinary);
            },
            input =>
            {
                using var sb = new PbtTempSandbox("cs014");
                string mpqPath = sb.Combine("draft.mpq");
                string src = sb.Combine("war3map.j");
                File.WriteAllBytes(src, input.v0);
                MapArchiveEditor.CreateArchive(mpqPath, 0, 32, 4096, [(src, "war3map.j")]);

                using var ed = new MapArchiveEditor(mpqPath) { ReadOnly = false };
                byte[]? anchor = ed.ReadEntryVersion("war3map.j", 0u);
                if (anchor == null || !anchor.SequenceEqual(input.v0))
                    return (false, "Initial ReadEntryVersion mismatch");

                // 先以同一個 editor 提交較新版本 v1
                ed.WriteEntry("war3map.j", input.v1, 0u, force: true);

                // 舊草稿持 v0 錨點嘗試提交：必須遭樂觀鎖拒絕，且內容維持 v1
                bool rejectedStale = false;
                try { ed.WriteEntryIfUnchanged("war3map.j", input.staleDraft, anchor, 0u, force: true); }
                catch (IOException) { rejectedStale = true; }
                if (!rejectedStale || !ed.ReadEntry("war3map.j").SequenceEqual(input.v1))
                    return (false, "Stale draft overwrote newer entry");

                // 持正確 v1 錨點提交含 NUL 二進位檔必成功，且小預覽上限探測回報 TooLarge 而不汙染已提交資料
                ed.WriteEntryIfUnchanged("war3map.j", input.nulBinary, input.v1, 0u, force: true);
                var probeSmallLimit = ed.ProbeEntryVersion("war3map.j", 0u, limit: Math.Max(1, input.nulBinary.Length - 1));
                var probeFull = ed.ProbeEntryVersion("war3map.j", 0u, limit: input.nulBinary.Length + 64);
                if (!probeSmallLimit.Exists || !probeSmallLimit.TooLarge || probeSmallLimit.Bytes != null)
                    return (false, "ProbeEntryVersion failed to flag oversized entry cleanly");
                if (!probeFull.Exists || probeFull.TooLarge || probeFull.Bytes == null || !probeFull.Bytes.SequenceEqual(input.nulBinary))
                    return (false, "Committed NUL binary was corrupted or unreadable");

                return (true, null);
            },
            casesOverride: config.ResolveIterations(5, isHeavyIo: true),
            isHeavyIo: true,
            config: config);
        PbtRunner.Report(check, result);
    }
}
