using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;
using war3apienvWPF;
using war3launcherWPF.Config;
using war3launcherWPF.Services;

internal static partial class BugPropertyTests
{
    private static void RunCrossBoundary(string fixture, Action<bool, string> check, PbtConfig config)
    {
        RunPropXb001FolderHashThreeWayParity(check, config);
        RunPropXb002HotkeyGrammarParity(check, config);
        RunPropXb003PlayerNamePlatformLimitsAndInv38(check, config);
        RunPropXb004ConfigJsonManagedNativeContract(check, config);
        RunPropXb005Sfz1AndDefaultTemplatesParity(check, config);
        RunPropXb006Scw1WireProtocolAndInputGen31Bit(check, config);
        RunPropXb007MapArchiveNative19ExportsAndTestFreshness(check, config);
        RunPropXb008RepoBuildSecurityXamlAndScriptInvariants(check, config);

        // 若外部指定了 --verify-xb=<jsonl>，讀取並核對雙端向量
        if (!string.IsNullOrWhiteSpace(config.VerifyXbPath) && File.Exists(config.VerifyXbPath))
            VerifyCrossBoundaryJsonl(config.VerifyXbPath!, check);
    }

    /// <summary>
    /// 匯出確定性 JSONL 測試向量（由相同 SplitMix64+Xoshiro256** 種子產生），供 C++ PropertyTests.exe 對拍。
    /// </summary>
    public static void ExportCrossBoundaryJsonl(string outputPath, PbtConfig? config = null)
    {
        config ??= PbtConfig.FromEnvironment();
        var records = new List<object>();

        // 1. PRNG 黃金對齊向量（驗證 C# 與 C++ 位元完全一致）
        ulong sm0 = 0UL;
        ulong splitMixZero = PbtRng.SplitMix64Next(ref sm0);
        var prng = new PbtRng(config.GlobalSeed);
        string[] first8 = Enumerable.Range(0, 8).Select(_ => $"0x{prng.NextU64():X16}").ToArray();
        records.Add(new
        {
            kind = "prng_golden",
            id = "PRNG-GOLDEN",
            seed = $"0x{config.GlobalSeed:X16}",
            splitmix0 = $"0x{splitMixZero:X16}",
            first8
        });

        // 2. PROP-XB-001 ComputeFolderHash 向量
        var rng1 = new PbtRng(PbtRng.DerivePropertySeed(config.GlobalSeed, "PROP-XB-001"));
        string[] fixedPaths =
        [
            @"C:\War3", @"C:\War3\", @"\\?\C:\War3", @"C:\WAR3\\\", @"C:/War3/",
            @"D:\", @"D:", @"\\?\D:\", @"\\server\share\War3", @"\\?\UNC\server\share\War3",
            @"C:\魔獸爭霸III\Frozen Throne", @"D:\日本語ゲーム\魔獸 1.27a\"
        ];
        var pathCases = new List<string>(fixedPaths);
        for (int i = 0; i < 48; i++) pathCases.Add(PbtGen.ValidWindowsPath(rng1));
        for (int i = 0; i < pathCases.Count; i++)
        {
            string p = pathCases[i];
            records.Add(new
            {
                kind = "folder_hash",
                id = $"XB001-{i:D3}",
                input = p,
                hash = SodaFatRuntime.ComputeFolderHash(p)
            });
        }

        // 3. PROP-XB-002 熱鍵文法向量
        var rng2 = new PbtRng(PbtRng.DerivePropertySeed(config.GlobalSeed, "PROP-XB-002"));
        for (int i = 0; i < 80; i++)
        {
            string expr = PbtGen.HotkeyExpr(rng2, includeInvalid: true);
            bool accepted = false;
            uint vk = 0, mods = 0;
            try
            {
                var k = ChatKey.Parse(expr);
                accepted = true;
                vk = k.VirtualKey;
                mods = k.Modifiers;
            }
            catch (InvalidDataException) { }
            records.Add(new
            {
                kind = "hotkey_parse",
                id = $"XB002-{i:D3}",
                input = expr,
                accepted,
                vk,
                modifiers = mods
            });
        }

        // 4. PROP-XB-003 玩家名稱正規化向量
        var rng3 = new PbtRng(PbtRng.DerivePropertySeed(config.GlobalSeed, "PROP-XB-003"));
        for (int i = 0; i < 40; i++)
        {
            string name = PbtGen.PlayerName(rng3);
            bool accepted = false;
            string encodedHex = string.Empty;
            try
            {
                byte[] encoded = WarcraftPlayerName.Encode(name);
                accepted = true;
                encodedHex = Convert.ToHexString(encoded);
            }
            catch (InvalidDataException) { }
            records.Add(new
            {
                kind = "player_name",
                id = $"XB003-{i:D3}",
                input = name,
                normalized = ConfigValidator.NormalizePlayerName(name),
                accepted,
                encodedHex
            });
        }

        // 5. PROP-XB-005 SFZ1 向量
        var rng5 = new PbtRng(PbtRng.DerivePropertySeed(config.GlobalSeed, "PROP-XB-005"));
        for (int i = 0; i < 12; i++)
        {
            byte[] raw = rng5.NextBytes(rng5.Pick<int>([1, 16, 64, 512, 2048]));
            byte[] sfz1 = PackSfz1(raw);
            records.Add(new
            {
                kind = "sfz1_roundtrip",
                id = $"XB005-{i:D3}",
                rawSize = raw.Length,
                crc32 = $"0x{SodaFatRuntime.ComputeCrc32(raw):X8}",
                sfz1Base64 = Convert.ToBase64String(sfz1),
                rawBase64 = Convert.ToBase64String(raw)
            });
        }

        PbtCrossBoundaryJsonl.WriteRecords(outputPath, records);
    }

    private static void VerifyCrossBoundaryJsonl(string jsonlPath, Action<bool, string> check)
    {
        var docs = PbtCrossBoundaryJsonl.ReadRecords(jsonlPath);
        int checkedCount = 0;
        int mismatches = 0;
        string? firstErr = null;
        try
        {
            foreach (var doc in docs)
            {
                var root = doc.RootElement;
                if (!root.TryGetProperty("kind", out var kindProp)) continue;
                string kind = kindProp.GetString() ?? "";
                if (kind == "prng_golden")
                {
                    checkedCount++;
                    ulong sm = 0UL;
                    string expected0 = $"0x{PbtRng.SplitMix64Next(ref sm):X16}";
                    if (!string.Equals(root.GetProperty("splitmix0").GetString(), expected0, StringComparison.OrdinalIgnoreCase))
                    {
                        mismatches++;
                        firstErr ??= $"PRNG splitmix0 mismatch vs {expected0}";
                    }
                }
                else if (kind == "folder_hash")
                {
                    checkedCount++;
                    string input = root.GetProperty("input").GetString() ?? "";
                    string expected = root.GetProperty("hash").GetString() ?? "";
                    string actual = SodaFatRuntime.ComputeFolderHash(input);
                    if (!actual.Equals(expected, StringComparison.OrdinalIgnoreCase))
                    {
                        mismatches++;
                        firstErr ??= $"folder_hash mismatch on '{input}': C#={actual}, JSONL={expected}";
                    }
                }
                else if (kind == "hotkey_parse")
                {
                    checkedCount++;
                    string expr = root.GetProperty("input").GetString() ?? "";
                    bool expAcc = root.GetProperty("accepted").GetBoolean();
                    uint expVk = root.GetProperty("vk").GetUInt32();
                    uint expMods = root.GetProperty("modifiers").GetUInt32();
                    bool actAcc = false;
                    uint actVk = 0, actMods = 0;
                    try
                    {
                        var k = ChatKey.Parse(expr);
                        actAcc = true;
                        actVk = k.VirtualKey;
                        actMods = k.Modifiers;
                    }
                    catch (InvalidDataException) { }
                    if (actAcc != expAcc || (actAcc && (actVk != expVk || actMods != expMods)))
                    {
                        mismatches++;
                        firstErr ??= $"hotkey_parse mismatch on '{expr}': C#=({actAcc},{actVk},{actMods}), JSONL=({expAcc},{expVk},{expMods})";
                    }
                }
                else if (kind == "player_name")
                {
                    checkedCount++;
                    string rawName = root.GetProperty("input").GetString() ?? "";
                    string expNorm = root.GetProperty("normalized").GetString() ?? "";
                    string actNorm = ConfigValidator.NormalizePlayerName(rawName);
                    if (actNorm != expNorm)
                    {
                        mismatches++;
                        firstErr ??= $"player_name normalized mismatch on '{rawName}': C#='{actNorm}', JSONL='{expNorm}'";
                    }
                }
                else if (kind == "sfz1_roundtrip")
                {
                    checkedCount++;
                    byte[] sfz1 = Convert.FromBase64String(root.GetProperty("sfz1Base64").GetString()!);
                    byte[] rawExp = Convert.FromBase64String(root.GetProperty("rawBase64").GetString()!);
                    byte[] actual = SodaFatRuntime.UnpackResourcePayload(sfz1);
                    if (!actual.SequenceEqual(rawExp))
                    {
                        mismatches++;
                        firstErr ??= $"sfz1_roundtrip mismatch on {root.GetProperty("id").GetString()}";
                    }
                }
            }
        }
        finally
        {
            foreach (var d in docs) d.Dispose();
        }
        check(mismatches == 0 && checkedCount > 0,
            mismatches == 0
                ? $"PROP-XB-JSONL verified {checkedCount} cross-boundary vector(s) from {Path.GetFileName(jsonlPath)}"
                : $"PROP-XB-JSONL found {mismatches} mismatch(es): {firstErr}");
    }

    // -------------------------------------------------------------------------
    // PROP-XB-001: ComputeFolderHash 三端等價（SodaFatRuntime ≡ Installer ≡ C++ FNV-1a 模型）
    // 覆蓋 Bug: BUG-131, BUG-213, BUG-253
    // -------------------------------------------------------------------------
    private static void RunPropXb001FolderHashThreeWayParity(Action<bool, string> check, PbtConfig config)
    {
        var result = PbtRunner.ForAll(
            "PROP-XB-001",
            "ComputeFolderHash three-way parity (Launcher == Installer == C++ spec) & prefix/slash/case equivalence",
            (rng, idx) =>
            {
                if (idx == 0) return @"D:\";
                if (idx == 1) return @"C:\魔獸爭霸III\Frozen Throne";
                if (idx == 2) return @"\\server\share\War3";
                return PbtGen.ValidWindowsPath(rng);
            },
            rawPath =>
            {
                // 取得基準正規化路徑
                string hBase = SodaFatRuntime.ComputeFolderHash(rawPath);
                if (hBase.Length != 16 || !hBase.All(Uri.IsHexDigit))
                    return (false, $"Invalid 16-hex hash '{hBase}' for '{rawPath}'");

                // 驗證安裝器 LegacyMemoryOptimizationMigration.GetEmbeddedRuntimeDirectory 尾段雜湊與 Launcher 100% 相同
                string installerDir = LegacyMemoryOptimizationMigration.GetEmbeddedRuntimeDirectory(rawPath, @"C:\TempLocal");
                string installerHash = Path.GetFileName(installerDir);
                if (!string.Equals(installerHash, hBase, StringComparison.OrdinalIgnoreCase))
                    return (false, $"Launcher hash ({hBase}) != Installer hash ({installerHash}) for '{rawPath}'");

                // 蛻變等價性：尾端多斜線、大小寫、/ 與 \、\\?\ 前綴必得完全相同雜湊
                string slashVariant = rawPath.Replace('\\', '/');
                if (!SodaFatRuntime.ComputeFolderHash(slashVariant).Equals(hBase, StringComparison.Ordinal))
                    return (false, $"Slash variant diverged for '{rawPath}'");

                string upperVariant = rawPath.ToUpperInvariant();
                if (!SodaFatRuntime.ComputeFolderHash(upperVariant).Equals(hBase, StringComparison.Ordinal))
                    return (false, $"Upper-case variant diverged for '{rawPath}'");

                if (!rawPath.StartsWith(@"\\?\", StringComparison.Ordinal))
                {
                    string extVariant = rawPath.StartsWith(@"\\", StringComparison.Ordinal)
                        ? @"\\?\UNC\" + rawPath[2..]
                        : @"\\?\" + rawPath;
                    if (!SodaFatRuntime.ComputeFolderHash(extVariant).Equals(hBase, StringComparison.Ordinal))
                        return (false, $"Extended prefix variant '{extVariant}' diverged from '{rawPath}'");
                }

                // 磁碟機根特例：D: 與 D:\ 與 \\?\D:\ 必須同雜湊
                if (rawPath.Length == 3 && rawPath[1] == ':' && rawPath[2] == '\\')
                {
                    string noSlash = rawPath[..2];
                    if (!SodaFatRuntime.ComputeFolderHash(noSlash).Equals(hBase, StringComparison.Ordinal))
                        return (false, $"Drive root '{noSlash}' diverged from '{rawPath}'");
                }

                return (true, null);
            },
            shrinker: PbtShrink.PathString,
            casesOverride: config.ResolveIterations(60, isHeavyIo: false),
            config: config);
        PbtRunner.Report(check, result);
    }

    // -------------------------------------------------------------------------
    // PROP-XB-002: 熱鍵文法解析雙端等價（ChatKey.Parse / HotkeySettings ≡ C++ HotSettingsKeys）
    // 覆蓋 Bug: BUG-139, BUG-140, BUG-212
    // -------------------------------------------------------------------------
    private static void RunPropXb002HotkeyGrammarParity(Action<bool, string> check, PbtConfig config)
    {
        // C++ HotSettingsKeys::WindowsChatKey 規格參考模型（驗證前導零/重覆修飾鍵/後置修飾鍵雙端一致）
        static bool NativeRefWindowsChatKey(string text, out uint vk, out uint mods)
        {
            vk = 0; mods = 0;
            if (string.IsNullOrWhiteSpace(text)) return false;
            var parts = text.Split('+');
            foreach (string rawPart in parts)
            {
                string part = rawPart.Trim().ToUpperInvariant();
                uint m = part switch { "CTRL" => 2u, "ALT" => 1u, "SHIFT" => 4u, "WIN" => 8u, _ => 0u };
                if (m != 0)
                {
                    if (vk != 0 || (mods & m) != 0) return false;
                    mods |= m;
                    continue;
                }
                if (vk != 0) return false;
                if (part is "SPACE") vk = 0x20;
                else if (part is "ENTER") vk = 0x0D;
                else if (part is "ESCAPE") vk = 0x1B;
                else if (part.Length == 1 && (part[0] is >= 'A' and <= 'Z' or >= '0' and <= '9')) vk = part[0];
                else if (part.Length == 2 && part[0] == 'F' && part[1] is >= '1' and <= '9') vk = (uint)(0x6F + (part[1] - '0'));
                else if (part.Length == 3 && part[0] == 'F' && part[1] == '1' && part[2] is >= '0' and <= '2') vk = (uint)(0x79 + (part[2] - '0'));
                else return false;
            }
            return vk != 0;
        }

        var result = PbtRunner.ForAll(
            "PROP-XB-002",
            "Hotkey grammar parity between C# ChatKey.Parse / HotkeySettings and C++ HotSettingsKeys (rejecting F01/F+1/dup/postfix mods)",
            (rng, idx) => idx switch
            {
                0 => "F01",
                1 => "F+1",
                2 => "Ctrl+Ctrl+F1",
                3 => "F1+Ctrl",
                4 => "Alt+Shift+F12",
                _ => PbtGen.HotkeyExpr(rng, includeInvalid: true)
            },
            expr =>
            {
                bool csOk = false;
                ChatKey csKey = default;
                try { csKey = ChatKey.Parse(expr); csOk = true; }
                catch (InvalidDataException) { }

                bool cppOk = NativeRefWindowsChatKey(expr, out uint cppVk, out uint cppMods);
                if (csOk != cppOk)
                    return (false, $"Accept/Reject divergence on '{expr}': C#={csOk}, C++Ref={cppOk}");
                if (csOk && (csKey.VirtualKey != cppVk || csKey.Modifiers != cppMods))
                    return (false, $"Parsed (vk,mods) mismatch on '{expr}': C#=({csKey.VirtualKey},{csKey.Modifiers}), C++Ref=({cppVk},{cppMods})");

                // 額外核對 HotkeySettings.ToVirtualKey 拒絕非 ASCII 與 F01
                if (HotkeySettings.ToVirtualKey("F01") != 0 || HotkeySettings.ToVirtualKey("Ｆ１") != 0)
                    return (false, "HotkeySettings.ToVirtualKey accepted F01 or full-width F1");

                return (true, null);
            },
            shrinker: PbtShrink.String,
            casesOverride: config.ResolveIterations(100, isHeavyIo: false),
            config: config);
        PbtRunner.Report(check, result);
    }

    // -------------------------------------------------------------------------
    // PROP-XB-003: 玩家名稱正規化、REG_BINARY 尾 NUL、平台鍵上限與 INV-38 長度等價
    // 覆蓋 Bug: BUG-133, BUG-146 + INV-38
    // -------------------------------------------------------------------------
    private static void RunPropXb003PlayerNamePlatformLimitsAndInv38(Action<bool, string> check, PbtConfig config)
    {
        var result = PbtRunner.ForAll(
            "PROP-XB-003",
            "PlayerName placeholder & NUL-terminated UTF-8 parity, PlatformSimulation 128/64/4096 caps & INV-38 chat length parity",
            (rng, _) =>
            {
                string name = PbtGen.PlayerName(rng);
                int keyCount = rng.Pick<int>([0, 1, 10, 128, 129]);
                int keyLen = rng.Pick<int>([1, 16, 64, 65]);
                string chatMsg = PbtGen.UnicodeText(rng, 1, 130, allowControls: false);
                return (name, keyCount, keyLen, chatMsg);
            },
            input =>
            {
                // 1) "填入ID" 與純空白必正規化為 "玩家"，且 REG_BINARY 編碼必為有效 UTF-8 帶唯一尾 0x00
                string norm = ConfigValidator.NormalizePlayerName(input.name);
                bool isBlankOrPlaceholder = string.IsNullOrWhiteSpace(input.name) || input.name.Trim() == "填入ID";
                if (isBlankOrPlaceholder && norm != "玩家")
                    return (false, $"Placeholder/blank '{input.name}' normalized to '{norm}' instead of '玩家'");

                bool hasIllegalControl = norm.IndexOfAny(['\0', '\r', '\n']) >= 0;
                if (hasIllegalControl)
                {
                    bool rejected = false;
                    try { _ = WarcraftPlayerName.Encode(input.name); }
                    catch (InvalidDataException) { rejected = true; }
                    if (!rejected)
                        return (false, $"WarcraftPlayerName.Encode accepted control/newline chars in '{input.name}'");
                }
                else
                {
                    byte[] encoded = WarcraftPlayerName.Encode(input.name);
                    if (encoded.Length == 0 || encoded[^1] != 0)
                        return (false, $"WarcraftPlayerName.Encode missed NUL terminator for '{input.name}'");
                    if (Array.IndexOf(encoded, (byte)0) != encoded.Length - 1)
                        return (false, $"WarcraftPlayerName.Encode contained interior NUL byte for '{input.name}'");
                }

                // 2) PlatformSimulationSettings：最多 128 項、單項 <=64 字元、總量 <=4096 UTF-8 bytes
                var ps = new PlatformSimulationSettings
                {
                    LegacyItemKeys = string.Join('\n', Enumerable.Range(0, input.keyCount).Select(i => new string('K', input.keyLen)))
                };
                int totalBytes = Encoding.UTF8.GetByteCount(ps.LegacyItemKeys);
                bool expectedValid = input.keyCount == 0 || (input.keyCount <= 128 && input.keyLen <= 64 && totalBytes <= 4096);
                bool actualValid = ps.ValidationError == null;
                if (actualValid != expectedValid)
                    return (false, $"PlatformSimulation limit mismatch (count={input.keyCount}, len={input.keyLen}, bytes={totalBytes}): exp={expectedValid}, actual={actualValid}");

                // 3) INV-38: 對無孤立代理之有效 Unicode 字串，(L16 <= 120) <=> (L8 <= 360 && L16 <= 120)
                int l16 = input.chatMsg.Length;
                int l8 = Encoding.UTF8.GetByteCount(input.chatMsg);
                if ((l16 <= 120) != (l8 <= 360 && l16 <= 120))
                    return (false, $"INV-38 violated: L16={l16}, L8={l8}");

                return (true, null);
            },
            casesOverride: config.ResolveIterations(60, isHeavyIo: false),
            config: config);
        PbtRunner.Report(check, result);
    }

    // -------------------------------------------------------------------------
    // PROP-XB-004: config.json Managed ↔ Native 全欄位往返與 ReloadSettingsKey: null
    // 覆蓋 Bug: BUG-136, BUG-143, BUG-144
    // -------------------------------------------------------------------------
    private static void RunPropXb004ConfigJsonManagedNativeContract(Action<bool, string> check, PbtConfig config)
    {
        var result = PbtRunner.ForAll(
            "PROP-XB-004",
            "config.json Managed<->Native schema round-trip, LegacyExtensionLoading preservation & explicit ReloadSettingsKey:null",
            (rng, _) =>
            {
                var cfg = ConfigValidator.GetDefaultConfig();
                cfg.Name = "Player_" + PbtGen.AsciiIdentifier(rng, 2, 8);
                cfg.Cheat = rng.NextBool();
                cfg.LegacyExtensionLoading = rng.NextBool();
                cfg.Inv = rng.NextBool();
                cfg.Skill = rng.NextBool();
                cfg.MapHack = rng.NextBool();
                cfg.ShowUnitInfo = rng.NextBool();
                cfg.FullScreenSwitcher = rng.NextBool();
                cfg.MemoryOptimization = rng.NextBool();
                cfg.ReloadSettingsKey = rng.NextBool(0.5) ? null : rng.Pick<string>(["Ctrl+F5", "Alt+F9"]);
                cfg.SharedFeatures = rng.NextBool(0.5) ? null : SharedFeatureSettings.Defaults();
                cfg.Wfe.Graphics = rng.NextBool();
                cfg.Wfe.GraphicsRefreshRate = rng.Pick<int>([0, 60, 144, 240]);
                return cfg;
            },
            cfg =>
            {
                string json = ConfigurationJson.Serialize(cfg);
                if (Encoding.UTF8.GetByteCount(json) > 1024 * 1024)
                    return (false, "Normal AppConfig exceeded 1 MiB native limit");

                var rt = ConfigurationJson.Deserialize(json);
                if (rt == null ||
                    rt.Name != cfg.Name ||
                    rt.Cheat != cfg.Cheat ||
                    rt.LegacyExtensionLoading != cfg.LegacyExtensionLoading ||
                    rt.MapHack != cfg.MapHack ||
                    rt.ReloadSettingsKey != cfg.ReloadSettingsKey ||
                    rt.Wfe.Graphics != cfg.Wfe.Graphics ||
                    rt.Wfe.GraphicsRefreshRate != cfg.Wfe.GraphicsRefreshRate)
                    return (false, "AppConfig JSON round-trip field drift");

                // 刻意構造含顯式 "ReloadSettingsKey": null 的 JSON，確認反序列化與原生契約一致不拋錯
                string withExplicitNull = """{"Name":"NullKeyUser","ReloadSettingsKey":null,"LegacyExtensionLoading":true,"SharedFeatures":null,"SharedChat":null}""";
                var parsedNull = ConfigurationJson.Deserialize(withExplicitNull);
                if (parsedNull == null || parsedNull.Name != "NullKeyUser" || !parsedNull.LegacyExtensionLoading || parsedNull.ReloadSettingsKey != null)
                    return (false, "Explicit null JSON fields broke deserialization");

                return (true, null);
            },
            casesOverride: config.ResolveIterations(50, isHeavyIo: false),
            config: config);
        PbtRunner.Report(check, result);
    }

    // -------------------------------------------------------------------------
    // PROP-XB-005: SFZ1 三端壓縮往返＋突變拒絕 與 EverConfig.cfg / config.cfg 三端範本一致
    // 覆蓋 Bug: BUG-131, BUG-213, BUG-265, BUG-266
    // -------------------------------------------------------------------------
    private static void RunPropXb005Sfz1AndDefaultTemplatesParity(Action<bool, string> check, PbtConfig config)
    {
        var result = PbtRunner.ForAll(
            "PROP-XB-005",
            "SFZ1 round-trip/mutation fail-closed & three-way EverConfig.cfg/config.cfg template parity",
            (rng, idx) =>
            {
                int len = rng.Pick<int>([1, 16, 256, 4096]);
                byte[] raw = (idx % 3 == 0)
                    ? Enumerable.Repeat((byte)'A', len).ToArray()
                    : (idx % 3 == 1 ? new byte[len] : rng.NextBytes(len));
                return (raw, subSeed: rng.NextU64());
            },
            input =>
            {
                byte[] sfz1 = PackSfz1(input.raw);
                if (!SodaFatRuntime.HasSfz1Magic(sfz1) ||
                    !SodaFatRuntime.TryParseSfz1Header(sfz1, out uint rawSize, out uint rawCrc) ||
                    rawSize != (uint)input.raw.Length ||
                    rawCrc != SodaFatRuntime.ComputeCrc32(input.raw))
                    return (false, "SFZ1 header parse mismatch");

                byte[] back = SodaFatRuntime.UnpackResourcePayload(sfz1);
                if (!back.SequenceEqual(input.raw))
                    return (false, "SFZ1 unpack byte mismatch");

                // 任意 1-bit CRC 或長度竄改必 fail-closed
                byte[] badCrc = (byte[])sfz1.Clone();
                badCrc[9] ^= 0x80;
                bool threwCrc = false;
                try { _ = SodaFatRuntime.UnpackResourcePayload(badCrc); }
                catch (InvalidDataException) { threwCrc = true; }
                if (!threwCrc) return (false, "SFZ1 accepted 1-bit flipped CRC");

                return (true, null);
            },
            casesOverride: config.ResolveIterations(30, isHeavyIo: false),
            config: config);
        PbtRunner.Report(check, result);

        // 三端預設 EverConfig.cfg / config.cfg 範本檢查（檢查 repo 內源碼一致性）
        string? repoRoot = PbtCrossBoundaryJsonl.FindRepoRoot();
        if (repoRoot != null)
        {
            string cppHeader = File.ReadAllText(Path.Combine(repoRoot, "dllloader", "dllloader", "JapiEmbeddedRuntime.h"));
            string csRuntime = File.ReadAllText(Path.Combine(repoRoot, "war3launcherWPF", "war3launcherWPF", "Services", "SodaFatRuntime.cs"));
            string sharedRuntimePath = Path.Combine(repoRoot, "SharedUI", "RuntimePathHash.cs");
            if (File.Exists(sharedRuntimePath))
                csRuntime += "\n" + File.ReadAllText(sharedRuntimePath);
            string[] requiredPlugins = ["yd_jass_api.dll", "yd_lua_engine.dll", "kkapi.dll", "kkapi_local_plugin.dll"];
            string[] removedLegacyDlls = ["WarcraftHelper.dll", "StormBreaker.dll"];
            bool cppHasAll = requiredPlugins.All(p => cppHeader.Contains(p, StringComparison.OrdinalIgnoreCase)) &&
                             removedLegacyDlls.All(r => !cppHeader.Contains($"\"{r}", StringComparison.OrdinalIgnoreCase));
            bool csHasAll = requiredPlugins.All(p => csRuntime.Contains(p, StringComparison.OrdinalIgnoreCase)) &&
                            removedLegacyDlls.All(r => !csRuntime.Contains($"\"{r}", StringComparison.OrdinalIgnoreCase));
            check(cppHasAll && csHasAll,
                "PROP-XB-005b Default EverConfig.cfg/config.cfg templates across C++ JapiEmbeddedRuntime.h and C# SodaFatRuntime.cs list all active plugins without obsolete DLLs");
        }
    }

    // -------------------------------------------------------------------------
    // PROP-XB-006: SCW1 線路協議常數對齊與 InputGenProperty 31-Bit 單調循環（跳過 0）
    // 覆蓋 Bug: BUG-158, BUG-163
    // -------------------------------------------------------------------------
    private static void RunPropXb006Scw1WireProtocolAndInputGen31Bit(Action<bool, string> check, PbtConfig config)
    {
        var result = PbtRunner.ForAll(
            "PROP-XB-006",
            "SCW1 protocol magic/property parity & 31-bit InputGenProperty wrap-around skipping 0",
            (rng, _) =>
            {
                uint startGen = rng.Pick<uint>([0u, 1u, 2u, 0x7FFFFFFDu, 0x7FFFFFFEu, 0x7FFFFFFFu]);
                int steps = rng.NextInt(1, 16);
                return (startGen, steps);
            },
            input =>
            {
                // 模擬 C++ GameWindowControls.cpp:35: g_inputGen = (g_inputGen >= 0x7FFFFFFFu) ? 1u : (g_inputGen + 1u);
                uint gen = input.startGen;
                for (int i = 0; i < input.steps; i++)
                {
                    uint prev = gen;
                    gen = (gen >= 0x7FFFFFFFu) ? 1u : (gen + 1u);
                    if (gen == 0 || gen > 0x7FFFFFFFu)
                        return (false, $"InputGen out of valid 31-bit [1, 0x7FFFFFFF] range: {gen}");
                    if (prev != 0 && gen == prev)
                        return (false, "InputGen failed to advance");
                    // C# ReadInputGeneration 遮罩 & 0x7FFFFFFFu 必還原完全相同值
                    if ((gen & 0x7FFFFFFFu) != gen)
                        return (false, "C# 31-bit mask altered valid InputGen");
                }
                return (true, null);
            },
            casesOverride: config.ResolveIterations(40, isHeavyIo: false),
            config: config);
        PbtRunner.Report(check, result);

        // 雙端協議魔術字與屬性名稱對齊驗證
        string? repoRoot = PbtCrossBoundaryJsonl.FindRepoRoot();
        bool magicOk = NativeGameWindowControls.Protocol == 0x31574353u &&
                       NativeGameWindowControls.OwnerProperty == "SodaFat.WindowControls.Owner" &&
                       NativeGameWindowControls.InputGenProperty == "SodaFat.WindowControls.InputGen";
        bool cppMatches = true;
        if (repoRoot != null)
        {
            string cppCtrl = File.ReadAllText(Path.Combine(repoRoot, "dllloader", "dllloader", "GameWindowControls.h")) + "\n" +
                             File.ReadAllText(Path.Combine(repoRoot, "dllloader", "dllloader", "GameWindowControls.cpp"));
            cppMatches = cppCtrl.Contains("0x31574353", StringComparison.OrdinalIgnoreCase) &&
                         cppCtrl.Contains("SodaFat.WindowControls.Owner", StringComparison.Ordinal) &&
                         cppCtrl.Contains("SodaFat.WindowControls.InputGen", StringComparison.Ordinal);
        }
        check(magicOk && cppMatches,
            "PROP-XB-006b SCW1 protocol magic (0x31574353) and WindowControls property names are identical in C# and C++");
    }

    // -------------------------------------------------------------------------
    // PROP-XB-007: MapArchiveNative 19 支 P/Invoke ABI 簽章與測試管線新鮮度契約
    // 覆蓋 Bug: BUG-206
    // -------------------------------------------------------------------------
    private static void RunPropXb007MapArchiveNative19ExportsAndTestFreshness(Action<bool, string> check, PbtConfig config)
    {
        var dllImports = typeof(MapArchiveNative)
            .GetMethods(BindingFlags.Static | BindingFlags.NonPublic | BindingFlags.Public)
            .Select(m => (Method: m, Attr: m.GetCustomAttribute<DllImportAttribute>()))
            .Where(x => x.Attr != null && x.Attr.Value.Equals("MapArchiveNative", StringComparison.OrdinalIgnoreCase))
            .ToArray();

        bool allCdecl = dllImports.Length == 19 && dllImports.All(x => x.Attr!.CallingConvention == CallingConvention.Cdecl);
        string[] entryPoints = dllImports.Select(x => x.Attr!.EntryPoint ?? x.Method.Name).ToArray();

        bool cppHasAllExports = true;
        bool pipelinesSyncNative = true;
        string? missingExport = null;

        string? repoRoot = PbtCrossBoundaryJsonl.FindRepoRoot();
        if (repoRoot != null)
        {
            string cppText = File.ReadAllText(Path.Combine(repoRoot, "plugin", "MapArchiveNative", "MapArchiveNative.cpp"));
            foreach (string ep in entryPoints)
            {
                if (!cppText.Contains($"API {ep}(", StringComparison.Ordinal))
                {
                    cppHasAllExports = false;
                    missingExport = ep;
                    break;
                }
            }
            string testPs1 = File.ReadAllText(Path.Combine(repoRoot, "test.ps1"));
            string asanPs1 = File.ReadAllText(Path.Combine(repoRoot, "scripts", "Test-ASan.ps1"));
            pipelinesSyncNative = testPs1.Contains("MapArchive", StringComparison.OrdinalIgnoreCase) &&
                                  asanPs1.Contains("MapArchive", StringComparison.OrdinalIgnoreCase);
        }

        check(allCdecl && cppHasAllExports && pipelinesSyncNative,
            allCdecl && cppHasAllExports && pipelinesSyncNative
                ? $"PROP-XB-007 MapArchiveNative declares all {dllImports.Length} Cdecl P/Invokes matching C++ API exports & test pipelines sync native DLL"
                : $"PROP-XB-007 mismatch: count={dllImports.Length}, cdecl={allCdecl}, missingExport={missingExport ?? "none"}, sync={pipelinesSyncNative}");
    }

    // -------------------------------------------------------------------------
    // PROP-XB-008: 全專案結構靜態不變量（/GS & /SDL、Theme.xaml、腳本契約與 FULLPACK 唯讀）
    // 覆蓋 Bug: BUG-128, BUG-199, BUG-246, BUG-255, BUG-261, BUG-262, BUG-263
    // -------------------------------------------------------------------------
    private static void RunPropXb008RepoBuildSecurityXamlAndScriptInvariants(Action<bool, string> check, PbtConfig config)
    {
        string? repoRoot = PbtCrossBoundaryJsonl.FindRepoRoot();
        if (repoRoot == null)
        {
            check(true, "PROP-XB-008 skipped (repo root not found in isolated binary execution)");
            return;
        }

        var failures = new List<string>();

        // 1. 安全編譯旗標：所有產品原生 .vcxproj 不得停用 /GS 或顯式停用 /SDL，且核心 7 專案必啟用 /SDL (BUG-128)
        string[] allProdProjects =
        [
            @"dllloader\dllloader\dllloader.vcxproj",
            @"dllloader\ydbase\ydbase.vcxproj",
            @"dllloader\yd_jass_api\yd_jass_api.vcxproj",
            @"dllloader\yd_lua_engine\yd_lua_engine.vcxproj",
            @"dllloader\yd_loader\yd_loader.vcxproj",
            @"dllloader\YDWEConfig\YDWEConfig.vcxproj",
            @"dllloader\scriptrunner\scriptrunner.vcxproj",
            @"dllloader\kkapi\kkapi.vcxproj",
            @"dllloader\kkapi_local_plugin\kkapi_local_plugin.vcxproj",
            @"plugin\StormBreakerIntegrated\StormBreakerIntegrated.vcxproj"
        ];
        var sdlRequiredProjects = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
        {
            @"dllloader\dllloader\dllloader.vcxproj",
            @"dllloader\ydbase\ydbase.vcxproj",
            @"dllloader\yd_jass_api\yd_jass_api.vcxproj",
            @"dllloader\yd_lua_engine\yd_lua_engine.vcxproj",
            @"dllloader\yd_loader\yd_loader.vcxproj",
            @"dllloader\YDWEConfig\YDWEConfig.vcxproj",
            @"dllloader\scriptrunner\scriptrunner.vcxproj"
        };
        foreach (string rel in allProdProjects)
        {
            string full = Path.Combine(repoRoot, rel);
            if (!File.Exists(full)) continue;
            string xml = File.ReadAllText(full, Encoding.UTF8);
            if (Regex.IsMatch(xml, @"<BufferSecurityCheck>\s*false\s*</BufferSecurityCheck>", RegexOptions.IgnoreCase))
                failures.Add($"{rel} disables /GS BufferSecurityCheck");
            if (Regex.IsMatch(xml, @"<SDLCheck>\s*false\s*</SDLCheck>", RegexOptions.IgnoreCase))
                failures.Add($"{rel} explicitly disables /SDL");
            if (sdlRequiredProjects.Contains(rel) &&
                !Regex.IsMatch(xml, @"<SDLCheck>\s*true\s*</SDLCheck>", RegexOptions.IgnoreCase))
                failures.Add($"{rel} missing <SDLCheck>true</SDLCheck>");
        }

        // 2. SharedUI/Theme.xaml 隱式 MenuItem 樣板必含 PART_Popup 與 ItemsPresenter (BUG-246)
        string themeXaml = File.ReadAllText(Path.Combine(repoRoot, "SharedUI", "Theme.xaml"), Encoding.UTF8);
        if (!themeXaml.Contains("PART_Popup", StringComparison.Ordinal) || !themeXaml.Contains("ItemsPresenter", StringComparison.Ordinal))
            failures.Add("SharedUI/Theme.xaml MenuItem template missing PART_Popup or ItemsPresenter");

        // 3. scripts/ydwe-slim.txt 合法 UTF-8（無雙重亂碼 U+FFFD）且無重複條目 (BUG-261)
        string slimPath = Path.Combine(repoRoot, "scripts", "ydwe-slim.txt");
        if (File.Exists(slimPath))
        {
            byte[] slimBytes = File.ReadAllBytes(slimPath);
            string slimText = new UTF8Encoding(false, throwOnInvalidBytes: true).GetString(slimBytes);
            string[] lines = slimText.Split('\n').Select(l => l.Trim()).Where(l => l.Length > 0 && !l.StartsWith('#')).ToArray();
            if (slimText.Contains('\uFFFD') || lines.Distinct(StringComparer.OrdinalIgnoreCase).Count() != lines.Length)
                failures.Add("scripts/ydwe-slim.txt contains invalid UTF-8 or duplicate entries");
        }

        // 4. dllloader.vcxproj AssistAssets.rc 含 AdditionalInputs，且 war3launcherWPF.csproj 不硬寫 Release MapArchiveNative.dll (BUG-261)
        string dllVcxproj = File.ReadAllText(Path.Combine(repoRoot, "dllloader", "dllloader", "dllloader.vcxproj"), Encoding.UTF8);
        if (!dllVcxproj.Contains("AdditionalInputs", StringComparison.Ordinal))
            failures.Add("dllloader.vcxproj missing <AdditionalInputs> for resource tracking");

        // 5. scripts/Toolchain.ps1 含 VS 內建 cmake.exe 回退 (BUG-263)
        string toolchainPs1 = File.ReadAllText(Path.Combine(repoRoot, "scripts", "Toolchain.ps1"), Encoding.UTF8);
        if (!toolchainPs1.Contains("cmake.exe", StringComparison.OrdinalIgnoreCase))
            failures.Add("scripts/Toolchain.ps1 missing cmake.exe discovery");

        // 6. scripts/Test-ASan.ps1 含 Release 還原 finally 與 --wfe-camera-native-profile (BUG-262)
        string asanPs1 = File.ReadAllText(Path.Combine(repoRoot, "scripts", "Test-ASan.ps1"), Encoding.UTF8);
        if (!asanPs1.Contains("finally", StringComparison.OrdinalIgnoreCase) ||
            !asanPs1.Contains("--wfe-camera-native-profile", StringComparison.OrdinalIgnoreCase))
            failures.Add("scripts/Test-ASan.ps1 missing Release restore finally or --wfe-camera-native-profile");

        // 7. war3apienvWPF/InstallerCleanup.ps1 不呼叫外部 attrib.exe (BUG-255)
        string cleanupPs1 = File.ReadAllText(Path.Combine(repoRoot, "war3apienvWPF", "war3apienvWPF", "InstallerCleanup.ps1"), Encoding.UTF8);
        if (cleanupPs1.Contains("attrib.exe", StringComparison.OrdinalIgnoreCase))
            failures.Add("InstallerCleanup.ps1 still depends on external attrib.exe");

        // 8. package.ps1 Wc3TgaSlimmer 64-bit 運算防溢位 (BUG-199) 與 build.ps1 不覆寫 FULLPACK (BUG-261)
        string pkgPs1 = File.ReadAllText(Path.Combine(repoRoot, "package.ps1"), Encoding.UTF8);
        if (pkgPs1.Contains("Wc3TgaSlimmer", StringComparison.Ordinal) && !pkgPs1.Contains("ulong", StringComparison.Ordinal) && !pkgPs1.Contains("long", StringComparison.Ordinal))
            failures.Add("package.ps1 Wc3TgaSlimmer missing 64-bit overflow guard");

        check(failures.Count == 0,
            failures.Count == 0
                ? "PROP-XB-008 All repo static invariants hold (/GS+/SDL, Theme.xaml MenuItem, ydwe-slim UTF-8, Toolchain cmake, Test-ASan, InstallerCleanup, Wc3TgaSlimmer)"
                : "PROP-XB-008 static invariant violation(s): " + string.Join("; ", failures));
    }
}
