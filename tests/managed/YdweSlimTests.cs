using System.IO;
using war3apienvWPF;

internal static class YdweSlimTests
{
    public static void Run(string fixture, Action<bool, string> check)
    {
        var entries = YdweSlimMigration.Entries;
        string[] required =
        [
            "bin/YDWEConfig.exe", "bin/ydbase.dll", "bin/EverConfig.cfg",
            "bin/scriptrunner.dll",
            "plugin/warcraft3/", "share/patch/"
        ];
        string[] retiredGuiFiles =
        [
            "bin/DuiLib.dll", "bin/logo.ico", "bin/skin.zip", "bin/YDWEConfig.exe.manifest",
            "bin/d3d8proxy.dll", "plugin/warcraft3/yd_virtual_mpq.dll",
            "bin/luacore.dll", "bin/SlkLib.dll", "bin/msvcp140.dll", "bin/vcruntime140.dll",
            "plugin/YDTaskbarSupport.dll", "plugin/YDTaskbarSupport.lua", "plugin/YDTaskbarSupport.plcfg",
            "plugin/YDTrigger.plcfg", "plugin/YDWeHelper.plcfg"
        ];
        check(retiredGuiFiles.All(r => entries.Contains(r, StringComparer.OrdinalIgnoreCase)),
            "YDWE slim list retires unused DuiLib GUI and editor plugin config files");
        check(entries.Count > 20 && !entries.Any(e => required.Any(r =>
            r.StartsWith(e.TrimEnd('/') + "/", StringComparison.OrdinalIgnoreCase) || string.Equals(e.TrimEnd('/'), r.TrimEnd('/'), StringComparison.OrdinalIgnoreCase))),
            "YDWE slim list never removes launch-path files (YDWEConfig, loader deps, plugin/warcraft3, share/patch)");
        check(entries.All(e => !e.Contains("..") && !Path.IsPathRooted(e)), "YDWE slim list contains only relative paths");

        string root = Path.Combine(fixture, "ydwe-slim");
        string launch = Path.Combine(root, "war3launch");
        void Write(string relative) { string p = Path.Combine(launch, relative); Directory.CreateDirectory(Path.GetDirectoryName(p)!); File.WriteAllText(p, relative); }
        foreach (string f in new[] { "bin/YDWEConfig.exe", "bin/worldedit.exe", "bin/modules/a.dll", "share/script/x.lua", "share/patch/127/Game.dll", "plugin/warcraft3/yd_loader.dll", "plugin/YDTrigger.dll", "plugin/ydhost/h.exe" }) Write(f);
        var first = YdweSlimMigration.Backup(root);
        string? backup = first.BackupPath;
        bool moved = backup != null && File.Exists(Path.Combine(backup, "war3launch", "bin", "worldedit.exe")) && File.Exists(Path.Combine(backup, "war3launch", "bin", "modules", "a.dll"))
            && File.Exists(Path.Combine(backup, "war3launch", "plugin", "ydhost", "h.exe")) && !File.Exists(Path.Combine(launch, "bin", "worldedit.exe")) && !Directory.Exists(Path.Combine(launch, "share", "script"));
        bool kept = File.Exists(Path.Combine(launch, "bin", "YDWEConfig.exe")) && File.Exists(Path.Combine(launch, "share", "patch", "127", "Game.dll")) && File.Exists(Path.Combine(launch, "plugin", "warcraft3", "yd_loader.dll"));
        check(moved && kept && first.Failures.Count == 0, "installer moves unused YDWE editor files to Backups and keeps launch files and user patches");
        check(YdweSlimMigration.Backup(root) is { BackupPath: null, Failures.Count: 0 }, "YDWE slim migration is idempotent");

        Write("bin/worldedit.exe"); Write("YDWE.exe");
        check(YdweSlimMigration.Backup(root).BackupPath == null && File.Exists(Path.Combine(launch, "bin", "worldedit.exe")), "YDWE slim migration skips installs with a full YDWE editor");

        string escapeRoot = Path.Combine(fixture, "ydwe-slim-2");
        Directory.CreateDirectory(Path.Combine(escapeRoot, "war3launch"));
        File.WriteAllText(Path.Combine(escapeRoot, "escape.txt"), "keep");
        var escape = YdweSlimMigration.Backup(escapeRoot, ["../escape.txt"]);
        check(escape.BackupPath == null && escape.Failures.Count == 1 && File.Exists(Path.Combine(escapeRoot, "escape.txt")), "YDWE slim migration rejects paths outside war3launch without throwing");

        string lockedRoot = Path.Combine(fixture, "ydwe-slim-3");
        launch = Path.Combine(lockedRoot, "war3launch");
        foreach (string f in new[] { "bin/worldedit.exe", "bin/mb.dll" }) Write(f);
        YdweSlimResult locked;
        using (new FileStream(Path.Combine(launch, "bin", "worldedit.exe"), FileMode.Open, FileAccess.Read, FileShare.None))
            locked = YdweSlimMigration.Backup(lockedRoot);
        check(locked.Failures.Count == 1 && locked.Failures[0].StartsWith("bin/worldedit.exe") && locked.BackupPath != null
            && File.Exists(Path.Combine(locked.BackupPath, "war3launch", "bin", "mb.dll")) && File.Exists(Path.Combine(launch, "bin", "worldedit.exe")),
            "YDWE slim migration skips locked files, reports them and keeps moving the rest");

        check(!war3launcherWPF.Services.AdvancedOptions.VisibleGroups(false).Intersect(war3launcherWPF.Services.AdvancedOptions.EditorGroups).Any()
            && war3launcherWPF.Services.AdvancedOptions.VisibleGroups(true).Length == war3launcherWPF.Services.AdvancedOptions.Groups.Length,
            "advanced settings hide editor-only groups without YDWE.exe");

        string repoRoot = Path.GetFullPath(Path.Combine(AppContext.BaseDirectory, "../../../../.."));
        string ydweExeSrc = Path.Combine(repoRoot, "runtime/japi-2.0.9/bin/YDWEConfig.exe");
        string ydbaseSrc = Path.Combine(repoRoot, "runtime/japi-2.0.9/bin/ydbase.dll");
        string ydLoaderSrc = Path.Combine(repoRoot, "runtime/japi-2.0.9/plugin/warcraft3/yd_loader.dll");
        byte[] ydweBytes = File.ReadAllBytes(ydweExeSrc);
        check(!System.Text.Encoding.ASCII.GetString(ydweBytes).Contains("DuiLib.dll", StringComparison.OrdinalIgnoreCase),
            "rewritten YDWEConfig.exe has no dependency on DuiLib.dll");
        byte[] ydLoaderBytes = File.ReadAllBytes(ydLoaderSrc);
        string ydLoaderAscii = System.Text.Encoding.ASCII.GetString(ydLoaderBytes);
        check(ydLoaderAscii.Contains("Direct3DCreate8", StringComparison.Ordinal)
            && ydLoaderAscii.Contains("IsConfigParsed", StringComparison.Ordinal)
            && !ydLoaderAscii.Contains("msvcp140.dll", StringComparison.OrdinalIgnoreCase)
            && !ydLoaderAscii.Contains("vcruntime140.dll", StringComparison.OrdinalIgnoreCase)
            && !File.Exists(Path.Combine(repoRoot, "runtime/japi-2.0.9/bin/d3d8proxy.dll"))
            && !File.Exists(Path.Combine(repoRoot, "runtime/japi-2.0.9/plugin/warcraft3/yd_virtual_mpq.dll")),
            "rewritten yd_loader.dll embeds Direct3D8to9 and virtual_mpq with static CRT and retires standalone d3d8proxy.dll and yd_virtual_mpq.dll");

        string ydJassApiSrc = Path.Combine(repoRoot, "runtime/japi-2.0.9/plugin/warcraft3/yd_jass_api.dll");
        string ydLuaEngineSrc = Path.Combine(repoRoot, "runtime/japi-2.0.9/plugin/warcraft3/yd_lua_engine.dll");
        string scriptRunnerSrc = Path.Combine(repoRoot, "runtime/japi-2.0.9/bin/scriptrunner.dll");
        string ydJassApiAscii = System.Text.Encoding.ASCII.GetString(File.ReadAllBytes(ydJassApiSrc));
        string ydLuaEngineAscii = System.Text.Encoding.ASCII.GetString(File.ReadAllBytes(ydLuaEngineSrc));
        string scriptRunnerAscii = System.Text.Encoding.ASCII.GetString(File.ReadAllBytes(scriptRunnerSrc));
        check(ydJassApiAscii.Contains("AddJApi", StringComparison.Ordinal)
            && !ydJassApiAscii.Contains("msvcp140.dll", StringComparison.OrdinalIgnoreCase)
            && !ydJassApiAscii.Contains("vcruntime140.dll", StringComparison.OrdinalIgnoreCase)
            && ydLuaEngineAscii.Contains("EXExecuteScript", StringComparison.Ordinal)
            && ydLuaEngineAscii.Contains("jass.slk", StringComparison.Ordinal)
            && !ydLuaEngineAscii.Contains("luacore.dll", StringComparison.OrdinalIgnoreCase)
            && !ydLuaEngineAscii.Contains("SlkLib.dll", StringComparison.OrdinalIgnoreCase)
            && !ydLuaEngineAscii.Contains("msvcp140.dll", StringComparison.OrdinalIgnoreCase)
            && !ydLuaEngineAscii.Contains("vcruntime140.dll", StringComparison.OrdinalIgnoreCase)
            && scriptRunnerAscii.Contains("CreateScriptRunner", StringComparison.Ordinal)
            && scriptRunnerAscii.Contains("luaopen_cjson_safe", StringComparison.Ordinal)
            && !scriptRunnerAscii.Contains("msvcp140.dll", StringComparison.OrdinalIgnoreCase)
            && !scriptRunnerAscii.Contains("vcruntime140.dll", StringComparison.OrdinalIgnoreCase)
            && !File.Exists(Path.Combine(repoRoot, "runtime/japi-2.0.9/bin/luacore.dll"))
            && !File.Exists(Path.Combine(repoRoot, "runtime/japi-2.0.9/bin/SlkLib.dll")),
            "rewritten yd_jass_api.dll, yd_lua_engine.dll, and scriptrunner.dll embed Lua 5.3.6 and SlkLib with static CRT and retire standalone luacore.dll and SlkLib.dll");

        string kkapiSrc = Path.Combine(repoRoot, "runtime/japi-2.0.9/plugin/warcraft3/kkapi.dll");
        string kkapiLocalSrc = Path.Combine(repoRoot, "runtime/japi-2.0.9/plugin/warcraft3/kkapi_local_plugin.dll");
        string ydbaseAscii = System.Text.Encoding.ASCII.GetString(File.ReadAllBytes(ydbaseSrc));
        string kkapiAscii = System.Text.Encoding.ASCII.GetString(File.ReadAllBytes(kkapiSrc));
        string kkapiLocalAscii = System.Text.Encoding.ASCII.GetString(File.ReadAllBytes(kkapiLocalSrc));
        check(!ydbaseAscii.Contains("msvcp140.dll", StringComparison.OrdinalIgnoreCase)
            && !ydbaseAscii.Contains("vcruntime140.dll", StringComparison.OrdinalIgnoreCase)
            && !kkapiAscii.Contains("msvcp140.dll", StringComparison.OrdinalIgnoreCase)
            && !kkapiAscii.Contains("vcruntime140.dll", StringComparison.OrdinalIgnoreCase)
            && !kkapiLocalAscii.Contains("msvcp140.dll", StringComparison.OrdinalIgnoreCase)
            && !kkapiLocalAscii.Contains("vcruntime140.dll", StringComparison.OrdinalIgnoreCase)
            && !File.Exists(Path.Combine(repoRoot, "runtime/japi-2.0.9/bin/msvcp140.dll"))
            && !File.Exists(Path.Combine(repoRoot, "runtime/japi-2.0.9/bin/vcruntime140.dll")),
            "rewritten ydbase.dll, kkapi.dll, and kkapi_local_plugin.dll use static /MT CRT and retire msvcp140.dll and vcruntime140.dll");

        string launchSim = Path.Combine(fixture, "ydwe-launch-sim");
        string simYdweRoot = Path.Combine(launchSim, "war3launch");
        string simBin = Path.Combine(simYdweRoot, "bin");
        string simPlugin = Path.Combine(simYdweRoot, "plugin", "warcraft3");
        string simPatch = Path.Combine(simYdweRoot, "share", "patch", "127a");
        Directory.CreateDirectory(simBin);
        Directory.CreateDirectory(simPlugin);
        Directory.CreateDirectory(simPatch);
        string simYdwe = Path.Combine(simBin, "YDWEConfig.exe");
        string simWar3 = Path.Combine(launchSim, "war3.exe");
        File.Copy(ydweExeSrc, simYdwe, true);
        File.Copy(ydweExeSrc, simWar3, true);
        File.Copy(ydbaseSrc, Path.Combine(simBin, "ydbase.dll"), true);
        File.Copy(ydLoaderSrc, Path.Combine(simPlugin, "yd_loader.dll"), true);
        File.WriteAllText(Path.Combine(simBin, "EverConfig.cfg"),
            "[MapTest]\r\nLaunchRenderingEngine = OpenGL\r\nLaunchWindowed = 1\r\nLaunchFullWindowed = 1\r\nLaunchFastLoad = 1\r\nEnableMlScript = 1\r\nMlScriptFolder = jass\r\nVirtualPath = vmod\r\n[War3Patch]\r\nOption = 2\r\nDirName = 127a\r\n");
        string replayInput = Path.Combine(launchSim, "demo.w3g");
        File.WriteAllText(replayInput, "replay-payload");
        string captureFile = Path.Combine(launchSim, "captured.txt");
        var psi = new System.Diagnostics.ProcessStartInfo(simYdwe, $"-launchwar3 -loadfile \"{replayInput}\" -testflag")
        {
            WorkingDirectory = simBin,
            UseShellExecute = false
        };
        psi.Environment["WC3_LAUNCH_CAPTURE_FILE"] = captureFile;
        using (var proc = System.Diagnostics.Process.Start(psi)!)
            proc.WaitForExit(10000);
        for (int i = 0; i < 50 && !File.Exists(captureFile); i++)
            System.Threading.Thread.Sleep(50);
        string captured = File.Exists(captureFile) ? File.ReadAllText(captureFile) : "";
        string expectedScriptFolder = Path.Combine(simYdweRoot, "jass");
        bool hasResolvedScriptArg = captured.Contains($"-scriptrunnerfolder \"{expectedScriptFolder}\"")
            || captured.Contains($"-scriptrunnerfolder {expectedScriptFolder}");
        check(captured.Contains($"\"{simWar3}\" -window -opengl") && captured.Contains("-fastload")
            && hasResolvedScriptArg
            && captured.Contains("-vpath vmod") && captured.Contains("-loadfile \"replay\\LastReplay.w3g\"")
            && captured.Contains($"-kkwe \"{simYdweRoot}\"")
            && captured.Contains("-testflag") && captured.Contains("SCRIPTRUNNER=" + expectedScriptFolder)
            && captured.Contains("KKWE=" + simPatch)
            && captured.Contains("YDLOADER=1")
            && captured.Contains("YDLOADER_CFG=1")
            && File.Exists(Path.Combine(launchSim, "replay", "LastReplay.w3g"))
            && File.ReadAllText(Path.Combine(launchSim, "replay", "LastReplay.w3g")) == "replay-payload",
            "rewritten YDWEConfig.exe passes -kkwe and -scriptrunnerfolder, injects yd_loader.dll which parses EverConfig.cfg, and copies .w3g replay");

        string mapInput = Path.Combine(launchSim, "demo_long_name_map.w3x");
        File.WriteAllText(mapInput, "map-payload");
        string captureMapFile = Path.Combine(launchSim, "captured-map.txt");
        var psiMap = new System.Diagnostics.ProcessStartInfo(simYdwe, $"-launchwar3 -loadfile \"{mapInput}\"")
        {
            WorkingDirectory = simBin,
            UseShellExecute = false
        };
        psiMap.Environment["WC3_LAUNCH_CAPTURE_FILE"] = captureMapFile;
        using (var proc = System.Diagnostics.Process.Start(psiMap)!)
            proc.WaitForExit(10000);
        for (int i = 0; i < 50 && !File.Exists(captureMapFile); i++)
            System.Threading.Thread.Sleep(50);
        string capturedMap = File.Exists(captureMapFile) ? File.ReadAllText(captureMapFile) : "";
        check(capturedMap.Contains(".w3x\"") && !capturedMap.Contains("demo_long_name_map.w3x"),
            "rewritten YDWEConfig.exe copies .w3x map to Test Map copy location and passes relative -loadfile path");

        // Round 16 (R16-03 & R16-04): YDWEConfig.exe + yd_loader.dll handle UTF-8 BOM, inline ;/# comments, and rooted/drive-qualified MlScriptFolder
        string absScriptDir = Path.Combine(fixture, "abs-mlscript-folder");
        Directory.CreateDirectory(absScriptDir);
        var utf8WithBom = new System.Text.UTF8Encoding(encoderShouldEmitUTF8Identifier: true);
        File.WriteAllText(Path.Combine(simBin, "EverConfig.cfg"),
            $"[MapTest] ; section comment\r\nLaunchRenderingEngine = OpenGL ; engine comment\r\nLaunchWindowed = 1 # hash comment\r\nEnableMlScript = 1 ; enable ml\r\nMlScriptFolder = {absScriptDir} ; absolute path\r\n",
            utf8WithBom);
        File.WriteAllText(Path.Combine(simPlugin, "config.cfg"),
            "[Enable] ; plugin header\r\nyd_jass_debug.dll = 0 ; keep disabled\r\n",
            utf8WithBom);
        string captureBomFile = Path.Combine(launchSim, "captured-bom-abs.txt");
        var psiBom = new System.Diagnostics.ProcessStartInfo(simYdwe, "-launchwar3")
        {
            WorkingDirectory = simBin,
            UseShellExecute = false
        };
        psiBom.Environment["WC3_LAUNCH_CAPTURE_FILE"] = captureBomFile;
        using (var proc = System.Diagnostics.Process.Start(psiBom)!)
            proc.WaitForExit(10000);
        for (int i = 0; i < 50 && (!File.Exists(captureBomFile) || new FileInfo(captureBomFile).Length == 0); i++)
            System.Threading.Thread.Sleep(50);
        string capturedBom = File.Exists(captureBomFile) ? File.ReadAllText(captureBomFile) : "";
        string expectedScriptArg = absScriptDir.Contains(' ') ? $"\"{absScriptDir}\"" : absScriptDir;
        check(capturedBom.Contains("-window -opengl", StringComparison.Ordinal)
            && capturedBom.Contains($"-scriptrunnerfolder {expectedScriptArg}", StringComparison.Ordinal)
            && capturedBom.Contains("SCRIPTRUNNER=" + absScriptDir, StringComparison.Ordinal)
            && !capturedBom.Contains(simYdweRoot + "\\" + absScriptDir, StringComparison.Ordinal)
            && capturedBom.Contains("YDLOADER_CFG=1", StringComparison.Ordinal),
            "Round 16 YDWEConfig.exe and yd_loader.dll strip UTF-8 BOM + inline INI comments and preserve drive-qualified MlScriptFolder");

        // Round 17 (R17-02): YDWEConfig.exe resolves relative -loadfile against caller's original CWD before SetCurrentDirectoryW(war3Dir)
        string externalCallerCwd = Path.Combine(fixture, "r17-external-cwd");
        Directory.CreateDirectory(Path.Combine(externalCallerCwd, "sub"));
        string relCallerMap = Path.Combine(externalCallerCwd, "sub", "from_caller_cwd.w3x");
        File.WriteAllText(relCallerMap, "r17-caller-cwd-map-payload");
        string captureRelCwdFile = Path.Combine(launchSim, "captured-r17-relcwd.txt");
        var psiRelCwd = new System.Diagnostics.ProcessStartInfo(simYdwe, "-launchwar3 -loadfile \"sub\\from_caller_cwd.w3x\"")
        {
            WorkingDirectory = externalCallerCwd,
            UseShellExecute = false
        };
        psiRelCwd.Environment["WC3_LAUNCH_CAPTURE_FILE"] = captureRelCwdFile;
        using (var proc = System.Diagnostics.Process.Start(psiRelCwd)!)
            proc.WaitForExit(10000);
        for (int i = 0; i < 50 && (!File.Exists(captureRelCwdFile) || new FileInfo(captureRelCwdFile).Length == 0); i++)
            System.Threading.Thread.Sleep(50);
        string capturedRelCwd = File.Exists(captureRelCwdFile) ? File.ReadAllText(captureRelCwdFile) : "";
        string copiedTestMap = Path.Combine(launchSim, "Maps", "Test", "WorldEditTestMap.w3x");
        check(capturedRelCwd.Contains(".w3x\"", StringComparison.Ordinal)
            && !capturedRelCwd.Contains("from_caller_cwd.w3x", StringComparison.Ordinal)
            && File.Exists(copiedTestMap)
            && File.ReadAllText(copiedTestMap) == "r17-caller-cwd-map-payload",
            "Round 17 YDWEConfig.exe resolves relative -loadfile against caller CWD before switching to war3Dir");

        // Round 18 (R18-03): YDWEConfig.exe resolves single-leading-slash war3-relative -loadfile (\Maps\...) against war3Dir
        string r18RootSlashMap = Path.Combine(launchSim, "Maps", "Download", "r18_root_slash.w3x");
        Directory.CreateDirectory(Path.GetDirectoryName(r18RootSlashMap)!);
        File.WriteAllText(r18RootSlashMap, "r18-war3-root-slash-payload");
        string captureRootSlashFile = Path.Combine(fixture, "ydwe_r18_root_slash_args.txt");
        if (File.Exists(copiedTestMap)) File.Delete(copiedTestMap);
        var psiRootSlash = new System.Diagnostics.ProcessStartInfo(simYdwe, @"-launchwar3 -loadfile \Maps\Download\r18_root_slash.w3x")
        {
            WorkingDirectory = externalCallerCwd,
            UseShellExecute = false
        };
        psiRootSlash.Environment["WC3_LAUNCH_CAPTURE_FILE"] = captureRootSlashFile;
        using (var proc = System.Diagnostics.Process.Start(psiRootSlash)!)
            proc.WaitForExit(10000);
        for (int i = 0; i < 50 && (!File.Exists(captureRootSlashFile) || new FileInfo(captureRootSlashFile).Length == 0); i++)
            System.Threading.Thread.Sleep(50);
        check(File.Exists(copiedTestMap)
            && File.ReadAllText(copiedTestMap) == "r18-war3-root-slash-payload",
            "Round 18 YDWEConfig.exe resolves single-leading-slash -loadfile \\Maps\\... against war3Dir");

        string builtMix = Path.Combine(repoRoot, "artifacts/native/Release/dllloader.dll");
        if (File.Exists(builtMix))
        {
            string embeddedGame = Path.Combine(fixture, "embedded-sodafat-game");
            Directory.CreateDirectory(embeddedGame);
            File.Copy(builtMix, Path.Combine(embeddedGame, "SodaFat.mix"), true);
            string extractedRoot = war3launcherWPF.Services.SodaFatRuntime.ResolveLaunchRoot(embeddedGame);
            check(!Directory.Exists(Path.Combine(embeddedGame, "war3launch"))
                && File.Exists(Path.Combine(extractedRoot, "bin", "YDWEConfig.exe"))
                && File.Exists(Path.Combine(extractedRoot, "bin", "ydbase.dll"))
                && File.Exists(Path.Combine(extractedRoot, "bin", "scriptrunner.dll"))
                && File.Exists(Path.Combine(extractedRoot, "plugin", "warcraft3", "yd_loader.dll"))
                && File.Exists(Path.Combine(extractedRoot, "plugin", "warcraft3", "yd_jass_api.dll"))
                && File.Exists(Path.Combine(extractedRoot, "plugin", "warcraft3", "yd_lua_engine.dll"))
                && File.Exists(Path.Combine(extractedRoot, "plugin", "warcraft3", "kkapi.dll"))
                && File.Exists(Path.Combine(extractedRoot, "plugin", "warcraft3", "kkapi_local_plugin.dll"))
                && File.Exists(Path.Combine(extractedRoot, "bin", "EverConfig.cfg"))
                && File.Exists(Path.Combine(extractedRoot, "plugin", "warcraft3", "config.cfg")),
                "SodaFat.mix embeds all 8 war3launch JAPI/KKAPI binaries and extracts them to LocalAppData without creating war3launch in the game folder");

            string extractedJassApi = Path.Combine(extractedRoot, "plugin", "warcraft3", "yd_jass_api.dll");
            byte[] originalJassApiBytes = File.ReadAllBytes(extractedJassApi);
            byte[] mutatedJassApiBytes = (byte[])originalJassApiBytes.Clone();
            mutatedJassApiBytes[^1] ^= 0xFF;
            File.WriteAllBytes(extractedJassApi, mutatedJassApiBytes);
            war3launcherWPF.Services.SodaFatRuntime.EnsureExtracted(embeddedGame);
            check(File.ReadAllBytes(extractedJassApi).AsSpan().SequenceEqual(originalJassApiBytes),
                "SodaFatRuntime.EnsureExtracted overwrites stale same-size runtime DLLs when content differs");

            var japiManifest = System.Text.Json.JsonSerializer.Deserialize<JapiRuntimeInstallation.RuntimeManifest>(
                File.ReadAllText(Path.Combine(repoRoot, "runtime/japi-2.0.9/JapiRuntime.json")))!;
            bool allEmbeddedMatchManifest = japiManifest.Files.All(mf =>
            {
                string extractedFile = Path.Combine(extractedRoot, mf.Path.Replace('/', Path.DirectorySeparatorChar));
                if (!File.Exists(extractedFile)) return false;
                byte[] bytes = File.ReadAllBytes(extractedFile);
                return bytes.LongLength == mf.Bytes &&
                       string.Equals(Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(bytes)), mf.SHA256, StringComparison.OrdinalIgnoreCase);
            });
            check(allEmbeddedMatchManifest,
                "All 8 binaries embedded in SodaFat.mix match runtime/japi-2.0.9/JapiRuntime.json byte length and SHA256");

            string embeddedEverCfg = war3launcherWPF.Services.SodaFatRuntime.ResolveEverConfigPath(embeddedGame);
            File.WriteAllText(embeddedEverCfg, "[MapTest]\r\nLaunchRenderingEngine = Direct3D 9\r\nUserName = Tester\r\n");
            war3launcherWPF.Services.SodaFatRuntime.EnsureExtracted(embeddedGame);
            string retainedEverCfgText = File.ReadAllText(embeddedEverCfg);
            check(retainedEverCfgText.Contains("Direct3D 9", StringComparison.Ordinal) &&
                  retainedEverCfgText.Contains("UserName = Tester", StringComparison.Ordinal) &&
                  !Directory.Exists(Path.Combine(embeddedGame, "war3launch")),
                "Second-launch EnsureExtracted preserves custom EverConfig.cfg in LocalAppData without recreating war3launch in game root");

            string activeMix = Path.Combine(embeddedGame, "SodaFat.mix");
            string disabledMix = Path.Combine(embeddedGame, "SodaFat.mix.disabled");
            File.Move(activeMix, disabledMix);
            Directory.CreateDirectory(Path.Combine(embeddedGame, "war3launch", "bin"));
            File.WriteAllText(Path.Combine(embeddedGame, "war3launch", "bin", "EverConfig.cfg"), "[MapTest]\r\n");
            check(war3launcherWPF.Services.SodaFatRuntime.UsesEmbeddedRuntime(embeddedGame) &&
                  war3launcherWPF.Services.SodaFatRuntime.ResolveEverConfigPath(embeddedGame) == embeddedEverCfg &&
                  !Directory.Exists(Path.Combine(embeddedGame, "war3launch")),
                "Disabling SodaFat.mix or leaving an orphan war3launch/bin/EverConfig.cfg never bricks UsesEmbeddedRuntime");
            File.Move(disabledMix, activeMix);
        }
    }
}

