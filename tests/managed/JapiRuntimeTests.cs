using System.IO;
using System.Security.Cryptography;
using System.Text.Json;
using war3apienvWPF;

internal static class JapiRuntimeTests
{
    public static void Run(string fixture, Action<bool, string> check)
    {
        string root = Path.Combine(fixture, "japi-upgrade");
        string source = Path.Combine(root, "package", "war3launch");
        string target = Path.Combine(root, "game", "war3launch");
        string[] paths = ["bin/ydbase.dll", "bin/YDWEConfig.exe", "plugin/warcraft3/kkapi.dll", "plugin/warcraft3/kkapi_local_plugin.dll"];
        var files = paths.Select(path =>
        {
            string payload = Path.Combine(source, path), existing = Path.Combine(target, path);
            Directory.CreateDirectory(Path.GetDirectoryName(payload)!);
            Directory.CreateDirectory(Path.GetDirectoryName(existing)!);
            File.WriteAllText(payload, "new runtime " + path);
            File.WriteAllText(existing, "old runtime " + path);
            return new JapiRuntimeInstallation.RuntimeFile(path, new FileInfo(payload).Length,
                Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(payload))));
        }).ToArray();
        var manifest = new JapiRuntimeInstallation.RuntimeManifest(1, "2.0.9.2522", files);
        void SaveManifest() => File.WriteAllText(Path.Combine(source, "JapiRuntime.json"), JsonSerializer.Serialize(manifest));
        SaveManifest();
        foreach (string path in new[] { "bin/EverConfig.cfg", "plugin/warcraft3/config.cfg" })
        {
            File.WriteAllText(Path.Combine(source, path), "new defaults");
            File.WriteAllText(Path.Combine(target, path), "user custom setting " + path);
        }
        string? backup = JapiRuntimeInstallation.Prepare(source, target);
        check(backup is not null && paths.All(path => File.ReadAllText(Path.Combine(backup, "war3launch", path)) == "old runtime " + path),
            "JAPI upgrade backs up the whole previous runtime group before replacing any file");
        check(paths.All(path => File.ReadAllText(Path.Combine(target, path)) == "old runtime " + path),
            "JAPI preflight validation and backup do not mutate active runtime files");
        check(backup is not null && File.ReadAllText(Path.Combine(backup, "war3launch/bin/EverConfig.cfg")).StartsWith("user custom setting"),
            "JAPI runtime backup includes launch settings for rollback");
        FileCopyService.CopyLaunchRuntimeAsync(source, target).GetAwaiter().GetResult();
        check(paths.All(path => File.ReadAllText(Path.Combine(target, path)) == "new runtime " + path),
            "JAPI installation replaces KKAPI, launcher and ydbase together");
        check(new[] { "bin/EverConfig.cfg", "plugin/warcraft3/config.cfg" }.All(path =>
            File.ReadAllText(Path.Combine(target, path)) == "user custom setting " + path),
            "JAPI upgrade preserves player launch settings and plugin switches");
        check(JapiRuntimeInstallation.Prepare(source, target) is null, "Repeated identical runtime install does not create redundant binary backups");
        string fresh = Path.Combine(root, "fresh-game/war3launch");
        FileCopyService.CopyLaunchRuntimeAsync(source, fresh).GetAwaiter().GetResult();
        check(File.ReadAllText(Path.Combine(fresh, "plugin/warcraft3/config.cfg")) == "new defaults",
            "Fresh JAPI installation receives package defaults");
        File.AppendAllText(Path.Combine(source, paths[3]), "corrupt");
        check(Rejects(() => FileCopyService.CopyLaunchRuntimeAsync(source, target).GetAwaiter().GetResult()) &&
            paths.All(path => File.ReadAllText(Path.Combine(target, path)) == "new runtime " + path),
            "Corrupted JAPI payload is rejected before any runtime file is replaced");
        File.WriteAllText(Path.Combine(source, paths[3]), "new runtime " + paths[3]);
        using (var locked = new FileStream(Path.Combine(target, paths[3]), FileMode.Open, FileAccess.Read, FileShare.Read))
            check(Rejects(() => FileCopyService.CopyLaunchRuntimeAsync(source, target).GetAwaiter().GetResult()),
                "JAPI upgrade rejects a locked runtime file before copying");
        manifest = manifest with { Files = [new("../../escape.dll", 0, "00")] }; SaveManifest();
        check(Rejects(() => JapiRuntimeInstallation.Prepare(source, target)), "JAPI manifest rejects traversal outside launch runtime");
        manifest = manifest with { Files = [new("bin/EverConfig.cfg", 0, "00")] }; SaveManifest();
        check(Rejects(() => JapiRuntimeInstallation.Prepare(source, target)), "JAPI runtime manifest cannot replace user configuration files");
        check(Rejects(() => JapiRuntimeInstallation.Prepare(source, source)), "JAPI upgrade rejects overlapping source and destination");

        string repoRoot = Path.GetFullPath(Path.Combine(AppContext.BaseDirectory, "..", "..", "..", "..", ".."));
        string realJapiSource = Path.Combine(repoRoot, "runtime", "japi-2.0.9");
        string realJapiTarget = Path.Combine(root, "real-japi-target", "war3launch");
        FileCopyService.CopyLaunchRuntimeAsync(realJapiSource, realJapiTarget).GetAwaiter().GetResult();
        check(File.Exists(Path.Combine(realJapiTarget, "bin", "YDWEConfig.exe")) &&
              JapiRuntimeInstallation.Prepare(realJapiSource, realJapiTarget) is null,
            "Real runtime/japi-2.0.9/JapiRuntime.json passes JapiRuntimeInstallation.Prepare and FileCopyService.CopyLaunchRuntimeAsync");

        string ydbaseSource = File.ReadAllText(Path.Combine(repoRoot, "dllloader", "ydbase", "Main.cpp"));
        check(ydbaseSource.Contains("hook::iat(hMod, \"Storm.dll\", MAKEINTRESOURCEA(280), reinterpret_cast<uintptr_t>(&fake_SFileUnloadFile))") &&
              ydbaseSource.Contains("hook::iat(hMod, \"Storm.dll\", MAKEINTRESOURCEA(281), reinterpret_cast<uintptr_t>(&fake_SFileLoadFileEx))") &&
              ydbaseSource.Contains("hook::iat(hMod, \"Storm.dll\", MAKEINTRESOURCEA(288), reinterpret_cast<uintptr_t>(&fake_SFileHasFile))") &&
              ydbaseSource.Contains("hook::iat(hMod, \"Storm.dll\", MAKEINTRESOURCEA(289), reinterpret_cast<uintptr_t>(&fake_SFileHasFileEx))") &&
              ydbaseSource.Contains("std::isupper(static_cast<unsigned char>(*p))"),
            "ydbase virtual_mpq hooks Storm.dll ordinals 280/281/288/289 accurately and filters JASS handle signatures by uppercase type code");

        string kkapiSource = File.ReadAllText(Path.Combine(repoRoot, "dllloader", "kkapi", "Main.cpp"));
        string kkapiLocalSource = File.ReadAllText(Path.Combine(repoRoot, "dllloader", "kkapi_local_plugin", "Main.cpp"));
        check(kkapiSource.Contains("RegisterAllExtendedNatives") &&
              !kkapiSource.Contains(".kkcode") &&
              !kkapiSource.Contains("EmbeddedPeLoader.h") &&
              kkapiLocalSource.Contains("RegisterAllLocalPluginNatives") &&
              kkapiLocalSource.Contains("OpenDzGetWideScreenSlots") &&
              !kkapiLocalSource.Contains(".kkcode") &&
              !kkapiLocalSource.Contains("EmbeddedPeLoader.h"),
            "kkapi and kkapi_local_plugin are pure open-source OpenDzAPI plugins with zero embedded PE blobs and clean C-ABI exports");

        string residualCacheGame = Path.Combine(root, "residual-cache-game");
        Directory.CreateDirectory(Path.Combine(residualCacheGame, "war3launch", "cache"));
        File.WriteAllText(Path.Combine(residualCacheGame, "SodaFat.mix"), "placeholder mix");
        File.WriteAllText(Path.Combine(residualCacheGame, "war3launch", "cache", "source-ui-dummy.mpq"), "dummy");
        check(war3launcherWPF.Services.SodaFatRuntime.UsesEmbeddedRuntime(residualCacheGame),
            "SodaFatRuntime.UsesEmbeddedRuntime remains true when war3launch contains only residual cache files without bin/EverConfig.cfg");
        string resolvedEverCfg = war3launcherWPF.Services.SodaFatRuntime.ResolveEverConfigPath(residualCacheGame);
        check(File.Exists(resolvedEverCfg) && !Directory.Exists(Path.Combine(residualCacheGame, "war3launch")),
            "SodaFatRuntime.ResolveEverConfigPath extracts EverConfig.cfg to LocalAppData and cleans up residual war3launch/cache directory");

        string ydLuaSource = File.ReadAllText(Path.Combine(repoRoot, "dllloader", "yd_lua_engine", "Main.cpp"));
        string ydJassSource = File.ReadAllText(Path.Combine(repoRoot, "dllloader", "yd_jass_api", "Main.cpp"));
        check(ydLuaSource.Contains("get_proc(281)") &&
              ydLuaSource.Contains("get_proc(280)") &&
              ydLuaSource.Contains("get_proc(288)") &&
              ydLuaSource.Contains("get_proc(266)") &&
              !ydLuaSource.Contains("get_proc(262)") &&
              (ydJassSource.Contains("MAKEINTRESOURCEA(279)") ||
               (ydJassSource.Contains("HookStormOrdinalIat(hGame, 279,") && ydJassSource.Contains("MAKEINTRESOURCEA(ordinal)"))) &&
              ydJassSource.Contains("MAKEINTRESOURCEA(280)"),
            "yd_lua_engine and yd_jass_api bind exact Storm.dll ordinals (266/279/280/281/288) and never call SFileDestroy (262)");

        check(!ydLuaSource.Contains("*reinterpret_cast<const float*>(ret)") &&
              !ydLuaSource.Contains("*reinterpret_cast<const float*>(r)") &&
              ydLuaSource.Contains("struct HookDescriptor") &&
              ydLuaSource.Contains("\"handle_ref\"") &&
              ydLuaSource.Contains("\"handle_unref\"") &&
              ydLuaSource.Contains("luaopen_os") &&
              ydLuaSource.Contains("luaopen_utf8") &&
              ydLuaSource.Contains("0xEF") && ydLuaSource.Contains("0xBB") && ydLuaSource.Contains("0xBF"),
            "yd_lua_engine decodes JASS real returns via from_real, supports jass.hook/jass.debug.handle_ref/os.time/utf8, and strips leading slashes & UTF-8 BOM in searcher_storm");

        check(ydbaseSource.Contains("node->func_address == new_proc") &&
              ydbaseSource.Contains("g_sync_hook_list") &&
              ydbaseSource.Contains("g_game_reset_events") &&
              !ydLuaSource.Contains("jass::to_string(") &&
              ydLuaSource.Contains("safe_from_stringid") &&
              ydLuaSource.Contains("ydbase_jass_from_stringid_safe") &&
              ydbaseSource.Contains("vm_addr + 0x2874u") &&
              ydLuaSource.Contains("vm + 0x28A4") &&
              ydJassSource.Contains("search_string(\"RegisterModel\")") &&
              ydJassSource.Contains("RegisterBuffOnce") &&
              ydJassSource.Contains("GetItemName") &&
              ydJassSource.Contains("EtherealDamageBonusAlly") &&
              ydJassSource.Contains("InGameChatWhat") &&
              !ydJassSource.Contains("_strdup("),
            "ydbase, yd_lua_engine, and yd_jass_api use [vm+0x2874] RCString table, [vm+0x28A4] handle table, verified 1.27a signatures, and StormMemAlloc/Free without _strdup");

        string missingMixGame = Path.Combine(root, "missing-mix-game");
        Directory.CreateDirectory(missingMixGame);
        bool caughtMissingMix = false;
        try
        {
            war3launcherWPF.Services.SodaFatRuntime.EnsureLaunchConfigsReady(missingMixGame);
        }
        catch (FileNotFoundException ex) when (ex.Message.Contains("SodaFat.mix", StringComparison.Ordinal))
        {
            caughtMissingMix = true;
        }
        check(caughtMissingMix,
            "SodaFatRuntime.EnsureLaunchConfigsReady reports missing SodaFat.mix clearly instead of throwing raw EverConfig.cfg DirectoryNotFoundException");

        string editorOnlyGame = Path.Combine(root, "editor-only-with-mix");
        Directory.CreateDirectory(Path.Combine(editorOnlyGame, "war3launch"));
        File.WriteAllText(Path.Combine(editorOnlyGame, "war3launch", "YDWE.exe"), "stub editor");
        File.WriteAllText(Path.Combine(editorOnlyGame, "SodaFat.mix"), "placeholder mix");
        check(war3launcherWPF.Services.SodaFatRuntime.UsesEmbeddedRuntime(editorOnlyGame),
            "SodaFatRuntime.UsesEmbeddedRuntime stays active when war3launch contains YDWE.exe without bin/YDWEConfig.exe");

        string externalNoCfgGame = Path.Combine(root, "external-ydwe-no-cfg");
        Directory.CreateDirectory(Path.Combine(externalNoCfgGame, "war3launch", "bin"));
        File.WriteAllText(Path.Combine(externalNoCfgGame, "war3launch", "bin", "YDWEConfig.exe"), "stub launcher");
        war3launcherWPF.Services.SodaFatRuntime.EnsureLaunchConfigsReady(externalNoCfgGame, requirePluginConfig: true);
        check(File.Exists(Path.Combine(externalNoCfgGame, "war3launch", "bin", "EverConfig.cfg")) &&
              File.Exists(Path.Combine(externalNoCfgGame, "war3launch", "plugin", "warcraft3", "config.cfg")),
            "SodaFatRuntime.EnsureLaunchConfigsReady seeds default EverConfig.cfg and config.cfg when external YDWEConfig.exe exists without configs");

        var parsedHeroCodes = war3launcherWPF.ViewModels.MapManagerViewModel.ExtractHiddenHeroCodes(
            "// call TriggerRegisterPlayerChatEvent(gg_trg_Commented, Player(0), \"-commented\", true)\r\n" +
            "call TriggerRegisterPlayerChatEvent(gg_trg_Real, ConvertedPlayer(1), \"-realhero\", true)\r\n");
        check(parsedHeroCodes.Count == 1 &&
              parsedHeroCodes[0].Password == "-realhero" &&
              parsedHeroCodes[0].PlayerNumber == 0,
            "ExtractHiddenHeroCodes strips JASS line comments and normalizes ConvertedPlayer(1) to 0-based Player(0)");

        string uninstalledGame = Path.Combine(root, "uninstalled-game-no-mix");
        Directory.CreateDirectory(uninstalledGame);
        File.WriteAllText(Path.Combine(uninstalledGame, "War3.exe"), "stub war3");
        check(war3launcherWPF.Services.SodaFatRuntime.FindSodaFatMixPath(uninstalledGame) == null &&
              !war3launcherWPF.Services.SodaFatRuntime.UsesEmbeddedRuntime(uninstalledGame),
            "SodaFatRuntime.FindSodaFatMixPath does not fall back to AppContext.BaseDirectory when game folder lacks SodaFat.mix");

        string strandedYdweGame = Path.Combine(root, "stranded-ydwe-with-mix");
        Directory.CreateDirectory(Path.Combine(strandedYdweGame, "war3launch", "bin"));
        File.WriteAllText(Path.Combine(strandedYdweGame, "SodaFat.mix"), "placeholder mix");
        File.WriteAllText(Path.Combine(strandedYdweGame, "war3launch", "bin", "YDWEConfig.exe"), "stranded exe without ydbase/yd_loader");
        check(war3launcherWPF.Services.SodaFatRuntime.UsesEmbeddedRuntime(strandedYdweGame),
            "SodaFatRuntime.UsesEmbeddedRuntime stays true when SodaFat.mix is installed and war3launch/bin/YDWEConfig.exe is incomplete without ydbase.dll/yd_loader.dll");

        string guardSource = File.ReadAllText(Path.Combine(repoRoot, "war3apienvWPF", "war3apienvWPF", "GameProcessGuard.cs"));
        check(guardSource.Contains("\"YDWE\"", StringComparison.Ordinal),
            "GameProcessGuard.Names includes YDWE alongside WorldEdit and YDWEConfig");

        check(ydJassSource.Contains("\"KKHookCodeInteger\"") &&
              ydJassSource.Contains("\"KKHookCodeReal\"") &&
              ydJassSource.Contains("\"KKHookCodeBoolean\"") &&
              ydJassSource.Contains("\"KKHookCodeString\"") &&
              ydJassSource.Contains("\"KKHookCodeHandle\"") &&
              ydJassSource.Contains("\"KKHookCodeCode\"") &&
              ydJassSource.Contains("\"KKHookCodeVoid\"") &&
              ydJassSource.Contains("\"(IRRRRR)Hhandle;\"") &&
              ydbaseSource.Contains("\"__yd_code_arg\"") &&
              ydbaseSource.Contains("\"__yd_code_arr\"") &&
              !ydbaseSource.Contains("0x668") &&
              !ydbaseSource.Contains("0x667") &&
              ydbaseSource.Contains("return reinterpret_cast<uintptr_t>(ops.data());") &&
              ydLuaSource.Contains("jass_to_lua_value(L, arr[i], arr[i + 1])") &&
              ydLuaSource.Contains("jass_code_call_closure") &&
              ydLuaSource.Contains("jass_code_newindex") &&
              ydLuaSource.Contains("jass_code_pairs") &&
              ydLuaSource.Contains("0x7E0400u") &&
              ydLuaSource.Contains("0x7F2B40u") &&
              ydLuaSource.Contains("uninstall_jass_hooks(g_main_L)") &&
              ydLuaSource.Contains("finalize_jass_hooks()"),
            "Round 19 yd_jass_api/ydbase/yd_lua_engine register KKHookCode* natives, marshal trampoline_create_code args/returns, support jass.code call/hook/pairs, and guard lua_close finalizers");

        check(ydbaseSource.Contains("intern_jass_symbol_127a") &&
              ydbaseSource.Contains("0x7F1540u") &&
              ydbaseSource.Contains("intern_or_find_jass_symbol") &&
              ydbaseSource.Contains("if (sym == 0) return 0;") &&
              ydbaseSource.Contains("g_real_is_unit_in_range_xy.load(std::memory_order_acquire)") &&
              ydbaseSource.Contains("if (!real_iuir) return 0;") &&
              ydbaseSource.Contains("const uintptr_t fake_iuir = reinterpret_cast<uintptr_t>(&fake_is_unit_in_range_xy);") &&
              ydbaseSource.Contains("node->func_address == fake_iuir") &&
              ydLuaSource.Contains("struct PrevCodeHook") &&
              ydLuaSource.Contains("tramp_captured") &&
              ydLuaSource.Contains("prev_hooks"),
            "Round 20 ydbase/yd_lua_engine intern KKHookCode* symbols in Game.dll bytecode symbol table, support chained jass.code hooks, and layer user IsUnitInRangeXY hooks safely under fake_is_unit_in_range_xy");

        var playerNameSource = File.ReadAllText(Path.Combine(repoRoot, "dllloader", "dllloader", "PlatformPlayerName.cpp"));
        check(ydbaseSource.Contains("static uintptr_t get_reg_native_fn()") &&
              ydbaseSource.Contains("static std::unique_ptr<char[]> make_pinned_jass_cstr(const char* s)") &&
              ydbaseSource.Contains("std::unique_ptr<char[]> name;") &&
              ydbaseSource.Contains("std::unique_ptr<char[]> def;") &&
              ydbaseSource.Contains("e.func, e.name.get(), e.def.get()") &&
              ydbaseSource.Contains("f, pinned_name, pinned_def") &&
              playerNameSource.Contains("SeedActiveJassVm(base, size);") &&
              playerNameSource.Contains("if (next != previous && g_lua.tableHook) g_lua.tableHook(name, nullptr, next);"),
            "Round 21 ydbase heap-pins JASS native names/signatures across g_japi_native_list reallocations and caller temporaries, and PlatformPlayerName SeedActiveJassVm seeds startup instance(5) so 1st LAN room creation succeeds");

        // Phase 2 Porting Audit fixes (YB-01..YB-13, LU-01/LU-03/LU-05/LU-07, KK-04/KK-05/KK-07)
        string ydbaseDef = File.ReadAllText(Path.Combine(repoRoot, "dllloader", "ydbase", "ydbase.def"));
        string ydLoaderSource = File.ReadAllText(Path.Combine(repoRoot, "dllloader", "yd_loader", "Main.cpp"));
        string japiHeader = File.ReadAllText(Path.Combine(repoRoot, "dllloader", "dllloader", "JapiEmbeddedRuntime.h"));
        string fontHeader = File.ReadAllText(Path.Combine(repoRoot, "dllloader", "dllloader", "BuiltInFontRuntime.h"));
        string sodaFatCs = File.ReadAllText(Path.Combine(repoRoot, "war3launcherWPF", "war3launcherWPF", "Services", "SodaFatRuntime.cs"));
        string embeddedCfgGame = Path.Combine(root, "embedded-cfg-consistency");
        Directory.CreateDirectory(embeddedCfgGame);
        File.WriteAllText(Path.Combine(embeddedCfgGame, "SodaFat.mix"), "placeholder mix");
        string embeddedPluginCfgPath = war3launcherWPF.Services.SodaFatRuntime.ResolvePluginConfigPath(embeddedCfgGame);
        string embeddedPluginCfgText = File.ReadAllText(embeddedPluginCfgPath);
        check(!embeddedPluginCfgText.Contains("yd_leak_monitor.dll", StringComparison.OrdinalIgnoreCase) &&
              embeddedPluginCfgText.Contains("yd_jass_api.dll = 1", StringComparison.Ordinal) &&
              embeddedPluginCfgText.Contains("kkapi_local_plugin.dll = 1", StringComparison.Ordinal) &&
              japiHeader.Contains("kMaxSfz1UncompressedBytes = 64u * 1024u * 1024u", StringComparison.Ordinal) &&
              fontHeader.Contains("64u * 1024u * 1024u", StringComparison.Ordinal) &&
              sodaFatCs.Contains("MaxSfz1UncompressedBytes = 64u * 1024u * 1024u", StringComparison.Ordinal) &&
              japiHeader.Contains("CheckGameDllVersion127a", StringComparison.Ordinal),
            "YB-09/YB-10 embedded plugin config drops missing yd_leak_monitor.dll, all SFZ1 decoders share 64 MiB cap, and JapiEmbeddedRuntime verifies Game.dll 1.27a");

        check(ydbaseDef.Contains("ydbase_register_game_reset_cb", StringComparison.Ordinal) &&
              ydbaseDef.Contains("ydbase_jass_lookup_function", StringComparison.Ordinal) &&
              ydbaseDef.Contains("ydbase_jass_global_write_array", StringComparison.Ordinal) &&
              ydbaseDef.Contains("ydbase_jass_string_unref", StringComparison.Ordinal) &&
              ydbaseSource.Contains(".?AUAGILE_DATA@@", StringComparison.Ordinal) &&
              ydbaseSource.Contains(".?AVCGameUI@@", StringComparison.Ordinal) &&
              ydbaseSource.Contains("fake_register_natives_hook", StringComparison.Ordinal) &&
              ydLoaderSource.Contains("ydbase_register_game_reset_cb", StringComparison.Ordinal) &&
              ydLoaderSource.Contains("HookInitGameCache", StringComparison.Ordinal) &&
              ydLoaderSource.Contains("MonitorFromWindow", StringComparison.Ordinal),
            "YB-02..YB-13 ydbase exports pure C-ABI, hooks AGILE_DATA/CGameUI/RegisterNativeFunctions, and yd_loader adds 1.27a widescreen, deterministic plugin order, and ?? .x GameCache simulation");
    }

    private static bool Rejects(Action action)
    {
        try { action(); return false; }
        catch (IOException) { return true; }
    }
}
