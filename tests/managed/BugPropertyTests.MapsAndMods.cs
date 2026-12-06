using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Text;
using System.Threading;
using System.Windows.Threading;
using war3launcherWPF;
using war3launcherWPF.Config;
using war3launcherWPF.Services;
using war3launcherWPF.ViewModels;

internal static partial class BugPropertyTests
{
    private static void RunMapsAndMods(string fixture, Action<bool, string> check, PbtConfig config)
    {
        var prevSync = SynchronizationContext.Current;
        SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext(Dispatcher.CurrentDispatcher));
        try
        {
            RunPropCs023MapObjectIdsClassificationAndInheritance(check, config);
            RunPropCs024MapObjectIdConverterBijection(check, config);
            RunPropCs025MapManagerCsvEnumerationAndMetadataCache(check, config);
            RunPropCs026MapEditorZeroWidthRegexAndScriptOutline(check, config);
            RunPropCs027MapCleanerWhitelistSebakAndFaultTolerance(check, config);
            RunPropCs028MapUserProfilePlaceholderAndRollback(check, config);
            RunPropCs029ModProfileDoubleDotRollbackAndConflictScan(check, config);
        }
        finally
        {
            SynchronizationContext.SetSynchronizationContext(prevSync);
        }
    }

    private static byte[] BuildW3ObjectBinary(string parent, string id, bool extended, int version, params (string Field, int Level, string Value)[] fields)
    {
        using var ms = new MemoryStream();
        using var w = new BinaryWriter(ms, Encoding.UTF8, leaveOpen: true);
        w.Write(version);
        w.Write(0); // original table count
        w.Write(1); // custom table count
        w.Write(Encoding.ASCII.GetBytes(parent));
        w.Write(Encoding.ASCII.GetBytes(id));
        if (version == 3) { w.Write(1); w.Write(0); }
        w.Write(fields.Length);
        foreach (var f in fields)
        {
            w.Write(Encoding.ASCII.GetBytes(f.Field));
            w.Write(3); // string type
            if (extended) { w.Write(f.Level); w.Write(0); }
            w.Write(Encoding.UTF8.GetBytes(f.Value));
            w.Write((byte)0);
            w.Write(Encoding.ASCII.GetBytes(id));
        }
        return ms.ToArray();
    }

    // -------------------------------------------------------------------------
    // PROP-CS-023: MapObjectIds .w3b/.w3h 分類、SLK alias 主鍵與多級 WTS 繼承
    // 覆蓋 Bug: BUG-223
    // -------------------------------------------------------------------------
    private static void RunPropCs023MapObjectIdsClassificationAndInheritance(Action<bool, string> check, PbtConfig config)
    {
        var result = PbtRunner.ForAll(
            "PROP-CS-023",
            "MapObjectIds .w3b/.w3h classification, SLK alias primary key, multi-level WTS & cyclic inheritance termination",
            (rng, idx) =>
            {
                string suffix = $"{(idx % 90 + 10):D2}";
                string destId = "b0" + suffix;
                string buffId = "B0" + suffix;
                string abilId = "A0" + suffix;
                string slkId = "U0" + suffix;
                string lv1Text = "一級效果_" + PbtGen.AsciiIdentifier(rng, 2, 6);
                string lv2Text = "二級效果_" + PbtGen.AsciiIdentifier(rng, 2, 6);
                return (destId, buffId, abilId, slkId, lv1Text, lv2Text);
            },
            input =>
            {
                static (string, uint, byte[]) Txt(string name, string content, uint locale = 0)
                    => (name, locale, Encoding.UTF8.GetBytes(content));

                var files = new List<(string, uint, byte[])>
                {
                    // SLK 使用原版 'alias' 主鍵欄（技能/特效 SLK，如 AbilityData.slk，歷史上漏識 alias 主鍵）
                    Txt("Units\\AbilityData.slk", $"ID;PWXL;N;E\nB;X2;Y2\nC;X1;Y1;K\"alias\"\nC;X2;K\"Name\"\nC;X1;Y2;K\"{input.slkId}\"\nC;X2;K\"原版技能\"\nE\n"),
                    // 單位 SLK 使用 unitID 主鍵欄
                    Txt("Units\\UnitData.slk", "ID;PWXL;N;E\nB;X2;Y2\nC;X1;Y1;K\"unitID\"\nC;X2;K\"Name\"\nC;X1;Y2;K\"hpea\"\nC;X2;K\"農民\"\nE\n"),
                    // 中性與本地語系同 ID 繼承鏈
                    Txt("Units\\HumanUnitStrings.txt", "[H001]\nName=中性名\nUbertip=中性簡介\n", 0),
                    Txt("Units\\HumanUnitStrings.txt", "[H001]\nName=本地名\n", 1028),
                    // 混合技能＋Buff Profile
                    Txt("Units\\HumanAbilityStrings.txt", "[A000]\nName=基底技能\nUbertip1=基底L1\nUbertip2=基底L2\n"),
                    Txt("war3map.wts", $"STRING 1\n{{\n{input.lv1Text}\n}}\nSTRING 2\n{{\n{input.lv2Text}\n}}\n"),
                    ("war3map.w3b", 0u, BuildW3ObjectBinary("bfoo", input.destId, false, 2, ("bnam", 0, "破壞物測試"))),
                    ("war3map.w3h", 0u, BuildW3ObjectBinary("Bfoo", input.buffId, false, 2, ("fnam", 0, "狀態測試"))),
                    ("war3map.w3a", 0u, BuildW3ObjectBinary("A000", input.abilId, true, 2, ("anam", 0, "多級技能"), ("aub1", 1, "TRIGSTR_001"), ("aub1", 2, "TRIGSTR_002"))),
                    // 環形繼承必須有限步終止
                    ("war3map.w3u", 0u, BuildW3ObjectBinary("X002", "X001", false, 2)),
                    ("war3mapskin.w3u", 0u, BuildW3ObjectBinary("X001", "X002", false, 2))
                };

                var extracted = MapObjectIds.ExtractFiles(files);
                var dest = extracted.Entries.FirstOrDefault(e => e.Id == input.destId);
                var buff = extracted.Entries.FirstOrDefault(e => e.Id == input.buffId);
                var abil = extracted.Entries.FirstOrDefault(e => e.Id == input.abilId);
                var slk = extracted.Entries.FirstOrDefault(e => e.Id == input.slkId);
                var locUnit = extracted.Entries.FirstOrDefault(e => e.Id == "H001" && e.Locale == 1028);

                if (dest == null || dest.Kind != "破壞物")
                    return (false, $".w3b expected Kind='破壞物', got '{dest?.Kind ?? "<null>"}'");
                if (buff == null || buff.Kind != "特效")
                    return (false, $".w3h expected Kind='特效', got '{buff?.Kind ?? "<null>"}'");
                if (slk == null)
                    return (false, $"SLK entry with 'alias' key '{input.slkId}' was missed");
                if (locUnit == null || locUnit.Name != "本地名" || locUnit.Description != "中性簡介")
                    return (false, "Localized object failed to inherit missing neutral-locale field");
                if (abil == null || !abil.Description.Contains(input.lv1Text, StringComparison.Ordinal) || !abil.Description.Contains(input.lv2Text, StringComparison.Ordinal))
                    return (false, $"Multi-level WTS ability description mismatch: '{abil?.Description}'");

                return (true, null);
            },
            casesOverride: config.ResolveIterations(20, isHeavyIo: false),
            config: config);
        PbtRunner.Report(check, result);
    }

    // -------------------------------------------------------------------------
    // PROP-CS-024: MapObjectIdConverter 4-Byte Rawcode ↔ Int/UInt/Hex/JASS 雙射往返
    // 覆蓋 Bug: BUG-224
    // -------------------------------------------------------------------------
    private static void RunPropCs024MapObjectIdConverterBijection(Action<bool, string> check, PbtConfig config)
    {
        var result = PbtRunner.ForAll(
            "PROP-CS-024",
            "MapObjectIdConverter 32-bit bijection across rawcode/signed/unsigned/hex/JASS & strict malformed rejection",
            (rng, _) =>
            {
                uint value = PbtGen.BiasedUInt32(rng);
                string badRaw = rng.Pick<string>(["", "abc", "abcde", "中文字元", "'abc'", @"\x00\xGG\x00\x00"]);
                string badDec = rng.Pick<string>(["", "-2147483649", "4294967296", "1.5", "0x1234", "1,000"]);
                string badHex = rng.Pick<string>(["", "0x", "100000000", "-1", "0xGGGG", "123456789"]);
                return (value, badRaw, badDec, badHex);
            },
            input =>
            {
                var fromHex = MapObjectIdConverter.FromHex(input.value.ToString("X8", CultureInfo.InvariantCulture));
                var fromUnsigned = MapObjectIdConverter.FromDecimal(fromHex.DecimalText);
                var fromSigned = MapObjectIdConverter.FromDecimal(fromHex.SignedText);
                var fromRaw = MapObjectIdConverter.FromRawcode(fromHex.RawcodeText);

                if (fromHex.Value != input.value || fromUnsigned.Value != input.value ||
                    fromSigned.Value != input.value || fromRaw.Value != input.value)
                    return (false, $"Bijection failed for 0x{input.value:X8}");

                // 若含單引號 (0x27) 或反斜線 (0x5C) 或非列印位元組，絕不可輸出為可列印 JASS 引號字面量
                byte b0 = (byte)(input.value >> 24), b1 = (byte)(input.value >> 16), b2 = (byte)(input.value >> 8), b3 = (byte)input.value;
                bool hasUnsafe = new[] { b0, b1, b2, b3 }.Any(b => b < 0x20 || b > 0x7E || b == (byte)'\'' || b == (byte)'\\');
                if (hasUnsafe && fromHex.HasPrintableId)
                    return (false, $"Unsafe rawcode 0x{input.value:X8} falsely marked HasPrintableId");
                if (!hasUnsafe && (!fromHex.HasPrintableId || MapObjectIdConverter.FromRawcode(fromHex.JassLiteral).Value != input.value))
                    return (false, $"Printable JASS literal round-trip failed for 0x{input.value:X8}");

                // 非法語法必拒
                static bool Rejects(Func<MapIdConversion> fn)
                {
                    try { _ = fn(); return false; } catch (ArgumentException) { return true; }
                }
                if (!Rejects(() => MapObjectIdConverter.FromRawcode(input.badRaw)) ||
                    !Rejects(() => MapObjectIdConverter.FromDecimal(input.badDec)) ||
                    !Rejects(() => MapObjectIdConverter.FromHex(input.badHex)))
                    return (false, $"Failed to reject invalid inputs: raw='{input.badRaw}', dec='{input.badDec}', hex='{input.badHex}'");

                return (true, null);
            },
            shrinker: x => PbtShrink.UInt32(x.value).Select(v => (v, x.badRaw, x.badDec, x.badHex)),
            format: x => $"0x{x.value:X8}",
            casesOverride: config.ResolveIterations(80, isHeavyIo: false),
            config: config);
        PbtRunner.Report(check, result);
    }

    // -------------------------------------------------------------------------
    // PROP-CS-025: MapManagerViewModel CSV 跳脫、.w3m/.w3x 枚舉與 AnalyzeScriptBytes 快取
    // 覆蓋 Bug: BUG-225, BUG-235
    // -------------------------------------------------------------------------
    private static void RunPropCs025MapManagerCsvEnumerationAndMetadataCache(Action<bool, string> check, PbtConfig config)
    {
        var result = PbtRunner.ForAll(
            "PROP-CS-025",
            "MapManagerViewModel .w3m/.w3x listing, RFC-4180 CSV escaping & AnalyzeScriptBytes parity",
            (rng, idx) =>
            {
                bool hasDz = rng.NextBool();
                bool hasYdwe = rng.NextBool();
                bool hasLua = rng.NextBool();
                string weirdTitle = $"地圖\"測試\",第{idx}版\n換行";
                string weirdAuthor = $"=CMD|\"作者\",{idx}";
                return (hasDz, hasYdwe, hasLua, weirdTitle, weirdAuthor, idx);
            },
            input =>
            {
                // 1) AnalyzeScriptBytes 精準辨識 DzAPI / YDWE JAPI / Lua
                var sbScript = new StringBuilder();
                sbScript.AppendLine("function main takes nothing returns nothing");
                if (input.hasDz) sbScript.AppendLine("call DzAPI_Map_GetMapLevel(Player(0))");
                if (input.hasYdwe) sbScript.AppendLine("call EXExecuteScript(\"print(1)\")");
                if (input.hasLua) sbScript.AppendLine("call Cheat(\"exec-lua:main\")");
                sbScript.AppendLine("endfunction");
                var analyzed = MapMetadataCacheStore.AnalyzeScriptBytes(Encoding.UTF8.GetBytes(sbScript.ToString()));
                if (analyzed.HasDzApi != input.hasDz)
                    return (false, $"AnalyzeScriptBytes HasDzApi mismatch (exp={input.hasDz}, got={analyzed.HasDzApi})");

                // 2) CSV 匯出必正確跳脫雙引號／逗號／換行並防範公式注入
                var entry = new MapObjectIdEntry("單位", "H001", "Hpal", input.weirdTitle, input.weirdAuthor, "介紹\"引號\",逗號", 0u, "war3map.w3u");
                string csv = MapObjectIds.Csv([entry]);
                if (!csv.Contains("\"\"", StringComparison.Ordinal) || csv.Contains(",=CMD", StringComparison.Ordinal))
                    return (false, $"CSV escaping/formula neutralization failed: {csv}");

                // 3) .w3m 與 .w3x 同時被 MapManagerViewModel 枚舉
                using var sb = new PbtTempSandbox("cs025");
                string gameDir = sb.CreateSubdir("game");
                string mapsDir = sb.CreateSubdir("game", "Maps");
                byte[] w3i = W3iMapInfo.CreateMinimal($"Map_{input.idx}", "Tester", "Desc", "1-4", 4);
                string m1 = Path.Combine(mapsDir, "Classic.w3m");
                string m2 = Path.Combine(mapsDir, "Expansion.w3x");
                foreach (string mp in new[] { m1, m2 })
                {
                    using var fs = File.Create(mp);
                    MapMpqArchive.Create(fs,
                    [
                        new MpqFileSpec("war3map.w3i", w3i),
                        new MpqFileSpec("war3map.j", Encoding.UTF8.GetBytes(sbScript.ToString())),
                        new MpqFileSpec("pad.bin", new byte[1024], MpqFileFlags.Exists)
                    ], hashTableSize: 16);
                }

                string? prevCache = MapMetadataCacheStore.OverrideCachePath;
                try
                {
                    MapMetadataCacheStore.OverrideCachePath = sb.Combine("map_cache.json");
                    using var vm = new MapManagerViewModel(new PbtQuietLogger(), new PbtStubWarcraftService(gameDir));
                    PumpTask(vm.Initialization);
                    bool hasW3m = vm.AllMaps.Any(m => m.FileName.Equals("Classic.w3m", StringComparison.OrdinalIgnoreCase));
                    bool hasW3x = vm.AllMaps.Any(m => m.FileName.Equals("Expansion.w3x", StringComparison.OrdinalIgnoreCase));
                    if (!hasW3m || !hasW3x)
                        return (false, $"MapManagerViewModel missed .w3m or .w3x (w3m={hasW3m}, w3x={hasW3x})");
                }
                finally { MapMetadataCacheStore.OverrideCachePath = prevCache; }

                return (true, null);
            },
            casesOverride: config.ResolveIterations(5, isHeavyIo: true),
            isHeavyIo: true,
            config: config);
        PbtRunner.Report(check, result);
    }

    // -------------------------------------------------------------------------
    // PROP-CS-026: MapEditorPage 零寬正向／反向正則必定終止與大綱偏移邊界
    // 覆蓋 Bug: BUG-226, BUG-230, BUG-231
    // -------------------------------------------------------------------------
    private static void RunPropCs026MapEditorZeroWidthRegexAndScriptOutline(Action<bool, string> check, PbtConfig config)
    {
        var result = PbtRunner.ForAll(
            "PROP-CS-026",
            "MapEditorPage forward/reverse zero-width regex always advances/terminates & script outline stays in bounds",
            (rng, _) =>
            {
                int lineCount = rng.NextInt(1, 10);
                var lines = new List<string>(lineCount);
                for (int i = 0; i < lineCount; i++)
                {
                    lines.Add(rng.NextInt(0, 3) switch
                    {
                        0 => $"function Fn_{i} takes nothing returns nothing",
                        1 => $"    local integer v{i} = {i}",
                        2 => "endfunction",
                        _ => PbtGen.AsciiIdentifier(rng, 0, 12)
                    });
                }
                string text = string.Join("\n", lines);
                string pattern = rng.Pick<string>(["^", "$", "\\b", "(?=function|end)", ".*", "a*"]);
                return (text, pattern);
            },
            input =>
            {
                // 1) 正向與反向零寬正則搜尋：必於有限步回到起點或遍歷所有位置，絕不卡死在同一 (index, len) 上
                int textLen = input.text.Length;
                foreach (bool forward in new[] { true, false })
                {
                    int curIdx = forward ? 0 : textLen;
                    int curLen = 0;
                    int lastZwIdx = -1;
                    string? lastZwPat = null;
                    int maxSteps = Math.Min(textLen + 6, 80);
                    var visitedStates = new HashSet<(int Index, int Length)>();
                    int wrappedOrRepeated = 0;

                    for (int step = 0; step < maxSteps; step++)
                    {
                        var hit = MapEditorPage.FindRegexPosition(input.text, input.pattern, curIdx, curLen, forward, lastZwIdx, lastZwPat);
                        if (hit.Index < 0) break;
                        if (hit.Index > textLen || hit.Index + hit.Length > textLen)
                            return (false, $"Regex hit out of bounds: {hit} for len={textLen}");
                        if (hit.Length == 0 && curLen == 0 && hit.Index == curIdx && step > 0 && visitedStates.Count > 1)
                            return (false, $"Zero-width regex stuck at index {hit.Index} (forward={forward}, pat='{input.pattern}')");
                        if (!visitedStates.Add((hit.Index, hit.Length)))
                        {
                            wrappedOrRepeated++;
                            if (wrappedOrRepeated >= 2) break; // 成功繞行一圈
                        }
                        curIdx = hit.Index;
                        curLen = hit.Length;
                        lastZwIdx = hit.Length == 0 ? hit.Index : -1;
                        lastZwPat = hit.Length == 0 ? input.pattern : null;
                    }
                }

                // 2) ExtractScriptOutline 回傳之所有項目的 LineNumber 必於合法行號範圍內
                var outline = MapEditorPage.ExtractScriptOutline(input.text);
                int totalLines = input.text.Split('\n').Length;
                foreach (var item in outline)
                {
                    if (item.LineNumber < 1 || item.LineNumber > totalLines || string.IsNullOrEmpty(item.Name))
                        return (false, $"Outline entry '{item.Name}' out of range: line={item.LineNumber}/{totalLines}");
                }

                // 3) StringHash 大小寫與斜線等價性
                string s = "Units\\Human\\" + PbtGen.AsciiIdentifier(new PbtRng(PbtRng.Fnv1a64(input.text)), 2, 8);
                if (MapScriptTools.StringHash(s) != MapScriptTools.StringHash(s.Replace('\\', '/').ToUpperInvariant()))
                    return (false, "MapScriptTools.StringHash violated slash/case equivalence");

                return (true, null);
            },
            casesOverride: config.ResolveIterations(32, isHeavyIo: false),
            config: config);
        PbtRunner.Report(check, result);
    }

    // -------------------------------------------------------------------------
    // PROP-CS-027: MapCleanerService Maps\ 白名單、.sebak.* 辨識與單檔鎖定容錯
    // 覆蓋 Bug: BUG-227, BUG-235
    // -------------------------------------------------------------------------
    private static void RunPropCs027MapCleanerWhitelistSebakAndFaultTolerance(Action<bool, string> check, PbtConfig config)
    {
        var result = PbtRunner.ForAll(
            "PROP-CS-027",
            "MapCleanerService enforces Maps\\ & extension whitelists, recognizes .sebak.* & tolerates per-file locks",
            (rng, idx) =>
            {
                int mapCount = rng.NextInt(2, 5);
                int lockedIndex = rng.NextInt(0, mapCount - 1);
                string timestamp = $"202611{(idx % 20 + 10):D2}-120000";
                return (mapCount, lockedIndex, timestamp);
            },
            input =>
            {
                using var sb = new PbtTempSandbox("cs027");
                string gameDir = sb.CreateSubdir("game");
                string mapsDir = sb.CreateSubdir("game", "Maps");
                string dlDir = sb.CreateSubdir("game", "Maps", "Download");

                // 1) 辨識時間戳 .sebak.<timestamp> 孤兒備份
                string orphanSebak = Path.Combine(dlDir, $"Ghost.w3x.sebak.{input.timestamp}");
                File.WriteAllBytes(orphanSebak, "ORPHAN"u8.ToArray());
                var scan = MapCleanerService.ScanMapsDirectory(mapsDir);
                if (!scan.Candidates.Any(c => c.Kind == MapCleanupKind.OrphanedBackup && c.FilePath.Equals(orphanSebak, StringComparison.OrdinalIgnoreCase)))
                    return (false, $"ScanMapsDirectory missed timestamped orphan backup {Path.GetFileName(orphanSebak)}");

                // 2) 白名單防護：拒絕 Maps\ 外部檔與非地圖/非備份副檔名 (.exe/.dll)
                string outsideExe = Path.Combine(gameDir, "War3.exe");
                string insideDll = Path.Combine(mapsDir, "evil.dll");
                File.WriteAllBytes(outsideExe, "EXE"u8.ToArray());
                File.WriteAllBytes(insideDll, "DLL"u8.ToArray());

                static MapCleanupCandidate Cand(string p) => new()
                {
                    Kind = MapCleanupKind.ExactDuplicate,
                    FilePath = p,
                    RelativePath = Path.GetFileName(p),
                    FileName = Path.GetFileName(p),
                    FileSizeBytes = 128,
                    LastWriteTime = DateTime.Now,
                    Reason = "test"
                };

                bool outsideRejected = false;
                try { _ = MapCleanerService.ExecuteCleanupBatch([Cand(outsideExe)], gameDir, moveToBackupQuarantine: true); }
                catch (InvalidDataException) { outsideRejected = true; }

                bool dllRejected = false;
                try { _ = MapCleanerService.ExecuteCleanupBatch([Cand(insideDll)], gameDir, moveToBackupQuarantine: true); }
                catch (InvalidDataException) { dllRejected = true; }

                if (!outsideRejected || !dllRejected || !File.Exists(outsideExe) || !File.Exists(insideDll))
                    return (false, $"MapCleanerService failed to reject outside-Maps ({outsideRejected}) or .dll ({dllRejected})");

                // 3) 逐檔鎖定容錯：僅鎖定 1 檔時，其餘合法檔必全數隔離成功並精確回報 1 筆失敗
                var maps = new string[input.mapCount];
                for (int i = 0; i < input.mapCount; i++)
                {
                    maps[i] = Path.Combine(mapsDir, $"dup_{i}.w3x");
                    File.WriteAllBytes(maps[i], new byte[1024]);
                }

                MapCleanupExecutionResult batch;
                using (var _ = new FileStream(maps[input.lockedIndex], FileMode.Open, FileAccess.ReadWrite, FileShare.None))
                {
                    batch = MapCleanerService.ExecuteCleanupBatch(maps.Select(Cand), gameDir, moveToBackupQuarantine: true);
                }
                if (batch.ProcessedCount != input.mapCount - 1 || batch.Failures.Count != 1 || !File.Exists(maps[input.lockedIndex]))
                    return (false, $"Fault tolerance mismatch: processed={batch.ProcessedCount}/{input.mapCount - 1}, failures={batch.Failures.Count}");

                return (true, null);
            },
            casesOverride: config.ResolveIterations(6, isHeavyIo: true),
            isHeavyIo: true,
            config: config);
        PbtRunner.Report(check, result);
    }

    // -------------------------------------------------------------------------
    // PROP-CS-028: MapUserProfileStore 佔位符歸 null、寫入失敗回滾與單圖綁定往返
    // 覆蓋 Bug: BUG-228, BUG-232
    // -------------------------------------------------------------------------
    private static void RunPropCs028MapUserProfilePlaceholderAndRollback(Action<bool, string> check, PbtConfig config)
    {
        var result = PbtRunner.ForAll(
            "PROP-CS-028",
            "MapUserProfileStore normalizes blank/'填入ID' to null, rolls back memory on write failure & isolates global config",
            (rng, idx) =>
            {
                string placeholder = rng.Pick<string>(["", " ", "   ", "填入ID", " 填入ID ", "\t填入ID\t"]);
                string realName = "Role_" + PbtGen.AsciiIdentifier(rng, 2, 8);
                int camDist = rng.NextInt(1500, 3500);
                string note = "Note_" + idx;
                return (placeholder, realName, camDist, note);
            },
            input =>
            {
                // 1) 空白與「填入ID」必正規化為 null
                var bNull = new MapLaunchBinding { PlayerName = input.placeholder }.Normalize();
                if (bNull.PlayerName != null || !bNull.IsEmpty)
                    return (false, $"Placeholder '{input.placeholder}' did not normalize to null");

                var bReal = new MapLaunchBinding { PlayerName = "  " + input.realName + "  ", CameraDistance = input.camDist }.Normalize();
                if (bReal.PlayerName != input.realName || bReal.CameraDistance != input.camDist)
                    return (false, "Valid MapLaunchBinding did not normalize properly");

                // 2) BuildEffectiveLaunchOverrideConfig 不得改動全域原始物件
                var globalCfg = ConfigValidator.GetDefaultConfig();
                globalCfg.Name = "GlobalOriginal";
                var effective = MainViewModel.BuildEffectiveLaunchOverrideConfig(globalCfg, null, bReal);
                if (effective.Name != input.realName || globalCfg.Name != "GlobalOriginal")
                    return (false, "BuildEffectiveLaunchOverrideConfig mutated global config or missed binding");

                // 3) 儲存失敗時記憶體狀態必 100% 回滾且拋出例外
                using var sb = new PbtTempSandbox("cs028");
                string? prevStore = MapUserProfileStore.OverrideStorePath;
                string storePath = sb.Combine("map_profiles.json");
                string mapA = sb.Combine("Maps", "A.w3x");
                string mapB = sb.Combine("Maps", "B.w3x");
                try
                {
                    MapUserProfileStore.OverrideStorePath = storePath;
                    MapUserProfileStore.SetFavorite(mapA, true);
                    MapUserProfileStore.SetMapNote(mapA, input.note);

                    // 改為目錄阻擋寫入
                    File.Delete(storePath);
                    Directory.CreateDirectory(storePath);

                    bool threw = false;
                    try { MapUserProfileStore.ToggleFavorite(mapB); }
                    catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { threw = true; }

                    if (!threw || MapUserProfileStore.IsFavorite(mapB) || !MapUserProfileStore.IsFavorite(mapA) ||
                        MapUserProfileStore.GetMapNote(mapA) != input.note)
                        return (false, "MapUserProfileStore failed to throw or roll back memory state on write failure");
                }
                finally
                {
                    MapUserProfileStore.OverrideStorePath = prevStore;
                }
                return (true, null);
            },
            casesOverride: config.ResolveIterations(8, isHeavyIo: true),
            isHeavyIo: true,
            config: config);
        PbtRunner.Report(check, result);
    }

    // -------------------------------------------------------------------------
    // PROP-CS-029: ModProfileStore 合法雙點檔名、鎖檔交易回滾與 ModConflictScanner
    // 覆蓋 Bug: BUG-229, BUG-230, BUG-232
    // -------------------------------------------------------------------------
    private static void RunPropCs029ModProfileDoubleDotRollbackAndConflictScan(Action<bool, string> check, PbtConfig config)
    {
        var result = PbtRunner.ForAll(
            "PROP-CS-029",
            "ModProfileStore allows '..' inside filenames while rejecting traversal, rolls back on lock & ModConflictScanner detects MPQ/MIX overlap",
            (rng, idx) =>
            {
                string safeDoubleDot = rng.Pick<string>([$"Extensions/Hero..v{idx}.mpq", $"Mods/Pack..{idx}.mix", $"Extensions/a..b..c.mpq"]);
                string badTraversal = rng.Pick<string>(["Extensions/../War3.exe", "../evil.mpq", "Mods/..\\bad.mix", "Extensions/.."]);
                string sharedResource = $"Units\\SharedModel_{idx}.mdx";
                return (safeDoubleDot, badTraversal, sharedResource);
            },
            input =>
            {
                // 1) 路徑語意：合法檔名含連續點號允許，區段 ".." 穿越拒絕
                if (!ModProfileStore.IsAllowedModRelativePath(input.safeDoubleDot))
                    return (false, $"Legitimate filename with '..' rejected: {input.safeDoubleDot}");
                if (ModProfileStore.IsAllowedModRelativePath(input.badTraversal))
                    return (false, $"Path traversal segment accepted: {input.badTraversal}");

                using var sb = new PbtTempSandbox("cs029");
                string gameDir = sb.CreateSubdir("game");
                string extDir = sb.CreateSubdir("game", "Extensions");
                string modsDir = sb.CreateSubdir("game", "Mods");

                // 2) ModConflictScanner 同時掃描 .mpq 與 .mix 並精準偵測共享內部路徑衝突
                string f1 = sb.Combine("r1.bin");
                string f2 = sb.Combine("r2.bin");
                File.WriteAllBytes(f1, "MODEL-A"u8.ToArray());
                File.WriteAllBytes(f2, "MODEL-B"u8.ToArray());
                string modA = Path.Combine(extDir, "ModA.mpq");
                string modB = Path.Combine(modsDir, "ModB.mix");
                MapArchiveEditor.CreateArchive(modA, 0, 16, 4096, [(f1, input.sharedResource)]);
                MapArchiveEditor.CreateArchive(modB, 0, 16, 4096, [(f2, input.sharedResource)]);

                var report = ModConflictScanner.ScanEnabledArchives(gameDir);
                bool foundConflict = report.Conflicts.Any(c =>
                    c.InternalPath.Equals(input.sharedResource, StringComparison.OrdinalIgnoreCase));
                if (!foundConflict)
                    return (false, $"ModConflictScanner missed conflict on {input.sharedResource} across .mpq and .mix");

                // 3) ApplyStatesSnapshot 中途遇鎖檔必須 100% 交易回滾（不留半套 .disabled 狀態）
                var desired = new Dictionary<string, bool>(StringComparer.OrdinalIgnoreCase)
                {
                    ["Extensions/ModA.mpq"] = false,
                    ["Mods/ModB.mix"] = false
                };
                bool threw = false;
                using (var lockB = new FileStream(modB, FileMode.Open, FileAccess.Read, FileShare.None))
                {
                    try { ModProfileStore.ApplyStatesSnapshot(desired, gameDir); }
                    catch (IOException) { threw = true; }
                }
                if (!threw || !File.Exists(modA) || File.Exists(modA + ".disabled") || !File.Exists(modB))
                    return (false, "ModProfileStore.ApplyStatesSnapshot left half-applied state after lock failure");

                return (true, null);
            },
            casesOverride: config.ResolveIterations(5, isHeavyIo: true),
            isHeavyIo: true,
            config: config);
        PbtRunner.Report(check, result);
    }
}
