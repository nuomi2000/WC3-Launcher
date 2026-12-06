using System.IO;
using System.Text.Json;
using war3apienvWPF;
using war3launcherWPF.Services;
using war3launcherWPF.Services.Interfaces;

internal static class Program
{
    [STAThread]
    private static int Main(string[] args)
    {
        if (args.Length == 2 && args[0] == "--render-ui") return UiPreview.Run(args[1]);
        int failures = 0;
        void Check(bool passed, string name)
        {
            Console.WriteLine($"{(passed ? "PASS" : "FAIL")} {name}");
            if (!passed) failures++;
        }

        // All file operations are confined to a new disposable fixture.
        string fixture = Path.Combine(Path.GetTempPath(), "WC3-tests-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(fixture);
        try
        {
            if (args.Length == 2 && args[0] == "--filter")
            {
                RunFiltered(args[1], fixture, Check);
                return failures == 0 ? 0 : 1;
            }
            if (args.Length >= 1 && args.Any(a =>
                a.Equals("--pbt", StringComparison.OrdinalIgnoreCase) ||
                a.Equals("--bug-properties", StringComparison.OrdinalIgnoreCase) ||
                a.Equals("--export-xb", StringComparison.OrdinalIgnoreCase) ||
                a.Equals("--verify-xb", StringComparison.OrdinalIgnoreCase) ||
                a.StartsWith("--export-xb=", StringComparison.OrdinalIgnoreCase) ||
                a.StartsWith("--verify-xb=", StringComparison.OrdinalIgnoreCase)))
            {
                BugPropertyTests.RunFromArgs(args, fixture, Check);
                return failures == 0 ? 0 : 1;
            }
            if(args.Length==1&&args[0]=="--whole-fixes-20261023"){
                WholeProjectFixTests20261023.Run(fixture,Check);
                return failures==0?0:1;
            }
            if(args.Length==1&&args[0]=="--review-fixes-20261022"){
                ReviewFixTests20261022.Run(fixture,Check);return failures==0?0:1;
            }
            if(args.Length==1&&args[0]=="--followup-fixes"){
                FollowupFixTests.Run(fixture,Check);return failures==0?0:1;
            }
            if(args.Length==1&&args[0]=="--project-fixes"){
                BackupRetentionTests.Run(fixture,Check);PlayerNameLaunchTests.QueuedLaunch(fixture,Check);PackageCleanupTests.Run(fixture,Check);return failures==0?0:1;
            }
            if(args.Length==1&&args[0]=="--hot-settings"){
                RuntimeSettingsReloadTests.Run(fixture,Check);return failures==0?0:1;
            }
            if (args.Length == 1 && args[0] == "--player-name")
            {
                PlayerNameSuffixTests.Run(fixture, Check);
                PlayerNameLaunchTests.Run(fixture, Check);
                return failures == 0 ? 0 : 1;
            }
            if(args.Length==1&&args[0]=="--feature-consolidation"){
                FontFixTests.Run(fixture,Check);SharedFeatureTests.Run(Check);SharedFeatureTests.Migration(fixture,Check);SharedFeatureTests.Save(fixture,Check);SharedChatTests.Run(fixture,Check);GameWindowStatusTests.Run(fixture,Check);return failures==0?0:1;
            }
            if(args.Length==1&&args[0]=="--wfe-camera-defaults"){
                WfeSettingsTests.RunCameraDefaults(fixture,Check);return failures==0?0:1;
            }
            if(args.Length==1&&args[0]=="--wfe-camera-native-profile"){
                WfeSettingsTests.CheckNativeCameraDefaults(Check);return failures==0?0:1;
            }
            if(args.Length==1&&args[0]=="--config-snapshot-save"){
                ConfigSnapshotSaveTests.Run(fixture,Check);return failures==0?0:1;
            }
            if(args.Length==1&&args[0]=="--wfe-profile-export"){
                WfeProfileExportTests.Run(fixture,Check);return failures==0?0:1;
            }
            if (args.Length == 1 && args[0] == "--wfe-graphics-refresh")
            {
                WfeGraphicsRefreshTests.Run(Check);
                return failures == 0 ? 0 : 1;
            }
            if (args.Length == 1 && args[0] == "--review-20261010-second")
            {
                Review20261010SecondTests.Run(fixture, Check);
                return failures == 0 ? 0 : 1;
            }
            if (args.Length == 1 && args[0] == "--review-20261010")
            {
                Review20261010Tests.Run(fixture, Check);
                return failures == 0 ? 0 : 1;
            }
            if (args.Length == 1 && args[0] == "--review-20261007-sixth")
            {
                Review20261007SixthTests.Run(fixture, Check);
                Review20261007SixthTests.Ui(fixture, Check);
                return failures == 0 ? 0 : 1;
            }
            if (args.Length == 1 && args[0] == "--review-20261007-fifth")
            {
                Review20261007FifthTests.Run(fixture, Check);
                Review20261007FifthTests.Ui(fixture, Check);
                return failures == 0 ? 0 : 1;
            }
            if (args.Length == 1 && args[0] == "--review-20261007-fourth")
            {
                Review20261007FourthTests.Run(fixture, Check);
                Review20261007FourthTests.Ui(fixture, Check);
                return failures == 0 ? 0 : 1;
            }
            if (args.Length == 1 && args[0] == "--review-20261007-third")
            {
                Review20261007ThirdTests.Run(fixture, Check);
                Review20261007ThirdTests.Ui(fixture, Check);
                return failures == 0 ? 0 : 1;
            }
            if (args.Length == 1 && args[0] == "--review-20261007-second")
            {
                Review20261007SecondTests.Run(fixture, Check);
                Review20261007SecondTests.Ui(fixture, Check);
                return failures == 0 ? 0 : 1;
            }
            if (args.Length == 1 && args[0] == "--review-20261007")
            {
                Review20261007Tests.Run(fixture, Check);
                Review20261007Tests.Ui(fixture, Check);
                return failures == 0 ? 0 : 1;
            }
            if (args.Length == 1 && args[0] == "--review-20261006-fourth")
            {
                Review20261006FourthTests.Run(fixture, Check);
                Review20261006FourthTests.Ui(fixture, Check);
                return failures == 0 ? 0 : 1;
            }
            if (args.Length == 1 && args[0] == "--review-20261006-third")
            {
                Review20261006ThirdTests.Run(fixture, Check);
                Review20261006ThirdTests.Ui(fixture, Check);
                return failures == 0 ? 0 : 1;
            }
            if (args.Length == 1 && args[0] == "--review-20261006-followup")
            {
                Review20261006FollowupTests.Run(fixture, Check);
                Review20261006FollowupTests.SaveUi(fixture, Check);
                return failures == 0 ? 0 : 1;
            }
            if (args.Length == 1 && args[0] == "--review-20261006")
            {
                Review20261006Tests.Run(fixture, Check);
                Review20261006Tests.ResetUi(fixture, Check);
                return failures == 0 ? 0 : 1;
            }
            if (args.Length == 1 && args[0] == "--review-20261005")
            {
                Review20261005Tests.Run(fixture, Check);
                return failures == 0 ? 0 : 1;
            }
            if (args.Length == 1 && args[0] == "--review-20261004")
            {
                Review20261004Tests.Run(fixture, Check);
                return failures == 0 ? 0 : 1;
            }
            if (args.Length == 1 && args[0] == "--game-process-guard")
            {
                GameProcessGuardTests.Run(fixture, Check);
                return failures == 0 ? 0 : 1;
            }
            if (args.Length == 1 && args[0] == "--map-text")
            {
                MapTextDocumentTests.Run(Check);
                return failures == 0 ? 0 : 1;
            }
            if (args.Length == 1 && args[0] == "--font-installation")
            {
                FontInstallationTests.Run(fixture, Check);
                return failures == 0 ? 0 : 1;
            }
            if (args.Length == 1 && args[0] == "--japi-runtime")
            {
                JapiRuntimeTests.Run(fixture, Check);
                return failures == 0 ? 0 : 1;
            }
            if (args.Length == 1 && args[0] == "--large-address-aware")
            {
                LargeAddressAwareTests.Run(fixture, Check);
                return failures == 0 ? 0 : 1;
            }
            if (args.Length == 1 && args[0] == "--installation-preflight")
            {
                InstallationPreflightTests.Run(fixture, Check);
                return failures == 0 ? 0 : 1;
            }
            if (args.Length == 2 && args[0] == "--probe-installation-package")
            {
                InstallationPreflightTests.Probe(args[1], fixture, Check);
                return failures == 0 ? 0 : 1;
            }
            if (args.Length == 3 && args[0] == "--probe-map-script-culture")
            {
                System.Globalization.CultureInfo.CurrentCulture = System.Globalization.CultureInfo.GetCultureInfo(args[2]);
                MapScriptReadRepro.Run(args[1], fixture, Check);
                return failures == 0 ? 0 : 1;
            }
            if (args.Length is 3 or 4 && args[0] == "--probe-map-script-ui")
            {
                if (args.Length == 4) System.Globalization.CultureInfo.CurrentCulture = System.Globalization.CultureInfo.GetCultureInfo(args[3]);
                MapScriptReadRepro.RunUi(args[1], args[2], Check);
                return failures == 0 ? 0 : 1;
            }
            if (args.Length is 2 or 3 && args[0] == "--probe-map-script")
            {
                MapScriptReadRepro.Run(args[1], args.Length == 3 ? args[2] : fixture, Check);
                return failures == 0 ? 0 : 1;
            }
            if (args.Length == 1 && args[0] == "--review-repairs")
            {
                ReviewRepairTests.Run(fixture, Check);
                return failures == 0 ? 0 : 1;
            }
            if (args.Length == 1 && args[0] == "--map-editor")
            {
                MapEditorTests.Run(fixture, Check);
                return failures == 0 ? 0 : 1;
            }
            if (args.Length is 1 or 2 && args[0] == "--map-platform")
            {
                MapPlatformTests.Run(fixture, Check, args.Length == 2 ? args[1] : null);
                return failures == 0 ? 0 : 1;
            }
            if (args.Length is 3 or 4 && args[0] == "--probe-map-platform")
            {
                if (args.Length == 4) System.Globalization.CultureInfo.CurrentCulture = System.Globalization.CultureInfo.GetCultureInfo(args[3]);
                MapPlatformTests.Probe(args[1], args[2], Check);
                return failures == 0 ? 0 : 1;
            }
            if (args.Length == 1 && args[0] == "--map-ids")
            {
                MapObjectIdTests.Run(fixture, Check);
                return failures == 0 ? 0 : 1;
            }
            if (args.Length == 1 && args[0] == "--id-converter")
            {
                MapObjectIdConverterTests.Run(Check);
                return failures == 0 ? 0 : 1;
            }
            if (args.Length == 2 && args[0] == "--benchmark-cleanup")
            {
                File.WriteAllText(Path.Combine(fixture, "War3.exe"), "fixture");
                File.WriteAllText(Path.Combine(fixture, "魔獸啟動器.exe"), "fixture");
                var timer = System.Diagnostics.Stopwatch.StartNew();
                var plan = PackageCleanup.Prepare(args[1], fixture);
                Console.WriteLine($"Cleanup preparation: {timer.Elapsed.TotalMilliseconds:F0} ms, {plan.Files.Length} entries");
                return 0;
            }
            string registryPath = @"Software\WC3-RegressionTests\" + Guid.NewGuid().ToString("N");
            try
            {
                var warcraft = new WarcraftService(new NullLogger(), registryPath);
                using (var oldKey = Microsoft.Win32.Registry.CurrentUser.CreateSubKey(registryPath + @"\String"))
                    oldKey.SetValue("userlocal", new byte[] { 1, 2, 3 }, Microsoft.Win32.RegistryValueKind.Binary);
                foreach (string name in new[] { "玩家 測試", "Player-123", "", "   ", "填入ID" })
                {
                    warcraft.UpdateRegistryAsync(fixture, name).GetAwaiter().GetResult();
                    using var key = Microsoft.Win32.Registry.CurrentUser.OpenSubKey(registryPath + @"\String")!;
                    string expectedName = string.IsNullOrWhiteSpace(name) || name == "填入ID" ? "玩家" : name;
                    Check(key.GetValueKind("userlocal") == Microsoft.Win32.RegistryValueKind.Binary &&
                        key.GetValue("userlocal") is byte[] bytes && bytes.SequenceEqual(System.Text.Encoding.UTF8.GetBytes(expectedName + "\0")),
                        "player name is terminated UTF-8 compatible with native reads: " + name);
                }
            }
            finally { Microsoft.Win32.Registry.CurrentUser.DeleteSubKeyTree(registryPath, false); }
            string game = Path.Combine(fixture, "game");
            Directory.CreateDirectory(Path.Combine(game, "Maps"));
            Directory.CreateDirectory(Path.Combine(game, "Save"));
            File.WriteAllText(Path.Combine(game, "War3.exe"), "fixture");
            File.WriteAllText(Path.Combine(game, "Maps", "campaign.w3m"), "map");
            File.WriteAllText(Path.Combine(game, "Save", "slot.w3z"), "save");
            File.WriteAllText(Path.Combine(game, "custom.dll"), "mod");
            Directory.CreateDirectory(Path.Combine(game, "Extensions"));
            File.WriteAllText(Path.Combine(game, "Extensions", "sample.dll"), "extension");
            File.WriteAllText(Path.Combine(game, "Extensions", "WarcraftHelper.dll"), "old helper");
            Directory.CreateDirectory(Path.Combine(game, "Mods", "maps"));
            File.WriteAllText(Path.Combine(game, "Mods", "maps", "kept.w3x"), "map");
            File.WriteAllText(Path.Combine(game, "Mods", "d3d9.dll"), "old wrapper");
            File.WriteAllText(Path.Combine(game, "Mods", "SodaSoFat.ini"), "old ini");
            File.WriteAllText(Path.Combine(game, "Mods", "other.dll"), "other");
            Directory.CreateDirectory(Path.Combine(game, "custom-maps", "nested"));
            File.WriteAllText(Path.Combine(game, "custom-maps", "nested", "map.W3M"), "classic");
            var backup = RestorationService.Restore(game, true);
            Check(File.Exists(Path.Combine(game, "Maps", "campaign.w3m")), "restoration preserves classic maps");
            Check(File.Exists(Path.Combine(game, "Save", "slot.w3z")), "restoration preserves saved games");
            Check(Directory.GetFiles(game, "custom.dll", SearchOption.AllDirectories).Length == 1,
                "removed mods remain recoverable");
            Check(File.Exists(Path.Combine(backup, "custom.dll")) && !File.Exists(Path.Combine(game, "custom.dll")),
                "mods move out of the active game directory");
            Check(File.Exists(Path.Combine(game, "custom-maps", "nested", "map.W3M")), "nested classic maps are preserved");
            Check(File.Exists(Path.Combine(game, "Extensions", "sample.dll")), "keep extensions option is respected");
            Check(File.Exists(Path.Combine(backup, "Extensions", "WarcraftHelper.dll")) && !File.Exists(Path.Combine(game, "Extensions", "WarcraftHelper.dll")),
                "kept extensions still lose the obsolete WarcraftHelper");
            Check(File.Exists(Path.Combine(game, "Mods", "maps", "kept.w3x")) && File.Exists(Path.Combine(game, "Mods", "other.dll")) &&
                File.Exists(Path.Combine(backup, "Mods", "d3d9.dll")) && File.Exists(Path.Combine(backup, "Mods", "SodaSoFat.ini")) &&
                !File.Exists(Path.Combine(game, "Mods", "d3d9.dll")) && !File.Exists(Path.Combine(game, "Mods", "SodaSoFat.ini")),
                "Mods kept for user maps still loses old helper leftovers d3d9.dll and SodaSoFat.ini");
            var secondBackup = RestorationService.Restore(game, false);
            Check(File.Exists(Path.Combine(secondBackup, "Extensions", "sample.dll")), "extensions can be backed up on the next run");
            Check(File.Exists(Path.Combine(backup, "custom.dll")), "repeated restoration preserves earlier backups");

            bool Rejects(Action action)
            {
                try { action(); return false; }
                catch (Exception ex) when (ex is InvalidOperationException or IOException or ArgumentException or UnauthorizedAccessException) { return true; }
            }
            Check(Rejects(() => RestorationService.Restore(fixture, false)), "restoration rejects non-game folders");
            Check(Rejects(() => InstallationPreflight.Validate(game, game, "u0")), "installer rejects the source as destination");
            Check(Rejects(() => InstallationPreflight.Validate(game, Path.Combine(game, "child"), "u0")), "installer rejects nested destinations");
            Check(Rejects(() => InstallationPreflight.Validate(game, fixture, "u0")), "installer rejects destinations containing the package");

            string extensionPackage = Path.Combine(fixture, "package-without-extensions");
            foreach (string directory in new[] { "war3launch", "Fonts/Unicode", "Mods", "root", "resource" })
                Directory.CreateDirectory(Path.Combine(extensionPackage, directory));
            foreach (string file in new[] { "root/魔獸啟動器.exe", "root/SodaFat.mix", "war3launch/bin/YDWEConfig.exe",
                "war3launch/bin/ydbase.dll", "war3launch/plugin/warcraft3/yd_loader.dll", "Fonts/Unicode/source.ttf", "resource/themes.json" })
            {
                Directory.CreateDirectory(Path.GetDirectoryName(Path.Combine(extensionPackage, file))!);
                File.WriteAllText(Path.Combine(extensionPackage, file), "fixture");
            }
            InstallationPreflight.Validate(extensionPackage, game, "u0");
            string extensionSource = Path.Combine(extensionPackage, "Extensions");
            string extensionTarget = Path.Combine(game, "Extensions");
            string extensionHint = Path.Combine(extensionTarget, "在這裡放入你的模型包.txt");
            FileCopyService.InstallExtensionsAsync(extensionSource, extensionTarget).GetAwaiter().GetResult();
            Check(!Directory.Exists(extensionSource) && File.ReadAllText(extensionHint) == "",
                "a package without Extensions passes preflight and generates its own model-pack folder and hint");
            File.WriteAllText(Path.Combine(extensionTarget, "player.mix"), "player model pack");
            File.WriteAllText(extensionHint, "player's own notes");
            FileCopyService.InstallExtensionsAsync(extensionSource, extensionTarget).GetAwaiter().GetResult();
            Check(File.ReadAllText(extensionHint) == "player's own notes" &&
                File.ReadAllText(Path.Combine(extensionTarget, "player.mix")) == "player model pack",
                "repeat installation preserves the player's model pack and edited hint");
            Directory.CreateDirectory(Path.Combine(extensionSource, "nested"));
            File.WriteAllText(Path.Combine(extensionSource, "在這裡放入你的模型包.txt"), "old package hint");
            File.WriteAllText(Path.Combine(extensionSource, "nested", "package.mix"), "packaged model");
            FileCopyService.InstallExtensionsAsync(extensionSource, extensionTarget).GetAwaiter().GetResult();
            Check(File.ReadAllText(Path.Combine(extensionTarget, "nested", "package.mix")) == "packaged model" &&
                File.ReadAllText(extensionHint) == "player's own notes" &&
                File.ReadAllText(Path.Combine(extensionTarget, "player.mix")) == "player model pack",
                "older packages still install real nested models without copying their hint over the player's notes");

            var service = new ConfigService(new NullLogger(), Path.Combine(fixture, "config.json"));
            var config = ConfigValidator.GetDefaultConfig();
            service.SaveConfigAsync(config).GetAwaiter().GetResult();
            config.Name = "not-saved";
            Check(service.LoadConfigAsync().GetAwaiter().GetResult().Name != "not-saved", "saved cache does not alias caller objects");
            var loaded = service.LoadConfigAsync().GetAwaiter().GetResult();
            loaded.Name = "also-not-saved";
            Check(service.LoadConfigAsync().GetAwaiter().GetResult().Name != "also-not-saved", "loaded settings are independent snapshots");
            var writes = Enumerable.Range(0, 24).Select(index =>
            {
                var item = ConfigValidator.GetDefaultConfig();
                item.Name = $"Player-{index}";
                return service.SaveConfigAsync(item);
            });
            Task.WhenAll(writes).GetAwaiter().GetResult();
            string path = Path.Combine(fixture, "config.json");
            using (var json = JsonDocument.Parse(File.ReadAllText(path)))
                Check(json.RootElement.GetProperty("Name").GetString()!.StartsWith("Player-"), "concurrent saves produce complete JSON");
            Check(Directory.GetFiles(Path.Combine(fixture, "Backups"), "config.backup.*.json").Length == 10,
                "rapid saves retain ten distinct backups");
            string saved = File.ReadAllText(path);
            var invalid = ConfigValidator.GetDefaultConfig();
            invalid.Name = "";
            Check(Rejects(() => service.SaveConfigAsync(invalid).GetAwaiter().GetResult()) && File.ReadAllText(path) == saved,
                "invalid settings cannot overwrite the saved file");
            using (var locked = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read))
                Check(Rejects(() => service.SaveConfigAsync(ConfigValidator.GetDefaultConfig()).GetAwaiter().GetResult()),
                    "locked destination reports save failure");
            Check(File.ReadAllText(path) == saved && Directory.GetFiles(fixture, ".config-*.tmp").Length == 0,
                "failed replacement preserves original settings and cleans temporary files");
            File.WriteAllText(path, "{broken");
            service.ClearCache();
            Check(service.LoadConfigAsync().GetAwaiter().GetResult().Name == ConfigValidator.GetDefaultConfig().Name &&
                File.ReadAllText(path) == "{broken", "corrupt settings fall back without erasing the original");
            Check(service.LastCorruptConfigCopy is string corrupt && File.ReadAllText(corrupt) == "{broken" &&
                Path.GetFileName(corrupt).StartsWith("config.corrupt."), "corrupt settings are preserved outside backup rotation");
            service.LoadConfigAsync().GetAwaiter().GetResult();
            Check(Directory.GetFiles(Path.Combine(fixture, "Backups"), "config.corrupt.*").Length == 1,
                "repeated load failures preserve the same corrupt content only once");
            ReviewFixTests.Run(fixture, Check);
            ReviewRepairTests.Run(fixture, Check);
            Review20261004Tests.Run(fixture, Check);
            War3OptionsTests.Run(Check);
            YdweSlimTests.Run(fixture, Check);
            ObsoleteResourceTests.Run(fixture, Check);
            GameProcessGuardTests.Run(fixture, Check);
            OptimizationTests.Run(fixture, Check);
            using (var memory = new GameMemoryService(new NullLogger()))
            {
                Check(memory.FindValueAtOffset("WC3-missing-" + Guid.NewGuid().ToString("N"), "Game.dll", "0xBDAA14") != 0,
                    "unreadable chat state must not be treated as chat closed");
                using var ownProcess = System.Diagnostics.Process.GetCurrentProcess();
                Check(memory.ReadChatState(ownProcess.Id) == -1, "chat probe rejects processes without the expected game module");
                var read = typeof(GameMemoryService).GetMethod("ReadValueFromAbsoluteAddress", System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic)!;
                nint address = System.Runtime.InteropServices.Marshal.AllocHGlobal(4);
                try
                {
                    System.Runtime.InteropServices.Marshal.WriteInt32(address, 1);
                    Check((int)read.Invoke(memory, [ownProcess.Handle, address])! == 1, "memory reader handles native byte counts in the test process");
                    Check((int)read.Invoke(memory, [ownProcess.Handle, nint.Zero])! == -1, "invalid memory address remains unknown rather than closed");
                }
                finally { System.Runtime.InteropServices.Marshal.FreeHGlobal(address); }
            }
            string shortcutTarget = Path.Combine(fixture, "魔獸啟動器.exe");
            File.WriteAllText(shortcutTarget, "fixture");
            string shortcutPath = Path.Combine(fixture, "魔獸啟動器.lnk");
            ShortcutCreator.CreateShortcut(shortcutPath, shortcutTarget);
            var shortcut = ShortcutCreator.ReadShortcut(shortcutPath);
            Check(shortcut.Icon.EndsWith(".ico", StringComparison.OrdinalIgnoreCase) && File.Exists(shortcut.Icon),
                "desktop shortcut uses a separate versioned icon instead of cached EXE icon");
            Check(shortcut.Target == shortcutTarget, "desktop shortcut retains the Unicode launcher path");
            File.WriteAllText(shortcut.Icon, "damaged icon");
            ShortcutCreator.CreateShortcut(shortcutPath, shortcutTarget);
            var rewrittenShortcut = ShortcutCreator.ReadShortcut(shortcutPath);
            Check(rewrittenShortcut.Icon == shortcut.Icon && File.ReadAllBytes(shortcut.Icon).Length > 1000,
                "recreating the desktop shortcut restores a damaged icon and keeps a stable versioned path");
            ChatTests.Run(fixture, Check);
            ChatInputGuardTests.Run(Check);
            StormBreakerTests.Run(fixture, Check);
            WarcraftHelperTests.Run(fixture, Check);
            UnitInfoTests.Run(fixture, Check);
            PlatformPlayerNameSettingsTests.Run(fixture, Check);
            FeatureSettingsTests.Run(fixture, Check);
            WfeSettingsTests.Run(fixture, Check);
            WfeProfileTests.Run(fixture, Check);
            WfeProfileExportTests.Run(fixture, Check);
            ConfigSnapshotSaveTests.Run(fixture, Check);
            RuntimeSettingsReloadTests.Run(fixture,Check);
            WfeGraphicsRefreshTests.Run(Check);
            GameWindowStatusTests.Run(fixture,Check);
            MapRevealSettingsTests.Run(fixture, Check);
            HotkeyTests.Run(fixture, Check);
            CustomFontTests.Run(fixture, Check);
            FontInstallationTests.Run(fixture, Check);
            JapiRuntimeTests.Run(fixture, Check);
            LargeAddressAwareTests.Run(fixture, Check);
            FontFixTests.Run(fixture, Check);
            SharedFeatureTests.Run(Check);
            SharedFeatureTests.Migration(fixture,Check);
            SharedFeatureTests.Save(fixture,Check);
            FollowupFixTests.Run(fixture,Check);
            ReviewFixTests20261022.Run(fixture,Check);
            WholeProjectFixTests20261023.Run(fixture,Check);
            Round22FeatureOptimizationTests.Run(fixture, Check);
            Round23FeatureOptimizationTests.Run(fixture, Check);
            Round24FeatureOptimizationTests.Run(fixture, Check);
            Round25FeatureOptimizationTests.Run(fixture, Check);
            Round26CodeReviewTests.Run(fixture, Check);
            Round27CodeReviewTests.Run(fixture, Check);
            LauncherPerfFixTests.Run(fixture, Check);
            ToolsAuditFixTests.Run(fixture, Check);
            SharedChatTests.Run(fixture,Check);
            AdvancedSettingsTests.Run(fixture, Check);
            PlayerNameLaunchTests.Run(fixture, Check);
            PlayerNameSuffixTests.Run(fixture, Check);
            BackupRetentionTests.Run(fixture,Check);PlayerNameLaunchTests.QueuedLaunch(fixture,Check);
            PackageCleanupTests.Run(fixture, Check);
            InstallationPreflightTests.Run(fixture, Check);
            MpqFuzzTests.Run(fixture, Check);
            MapEditorTests.Run(fixture, Check);
            MapPlatformTests.Run(fixture, Check);
            MapObjectIdTests.Run(fixture, Check);
            MapObjectIdConverterTests.Run(Check);
            Review20261007SixthTests.Run(fixture, Check);
            Review20261010Tests.Run(fixture, Check);
            Review20261010SecondTests.Run(fixture, Check);
            Review20261007FifthTests.Run(fixture, Check);
            Review20261007FourthTests.Run(fixture, Check);
            Review20261007ThirdTests.Run(fixture, Check);
            Review20261007SecondTests.Run(fixture, Check);
            Review20261007Tests.Run(fixture, Check);
            Review20261006FourthTests.Run(fixture, Check);
            Review20261006ThirdTests.Run(fixture, Check);
            Review20261006FollowupTests.Run(fixture, Check);
            Review20261006Tests.Run(fixture, Check);
            BugPropertyTests.Run(fixture, Check);
            Review20261005Tests.Run(fixture, Check);
        }
        finally { Directory.Delete(fixture, true); }
        return failures == 0 ? 0 : 1;
    }

    private static void RunFiltered(string keyword, string fixture, Action<bool, string> check)
    {
        var suites = new (string Name, Action Run)[]
        {
            ("ReviewFixTests", () => ReviewFixTests.Run(fixture, check)),
            ("ReviewRepairTests", () => ReviewRepairTests.Run(fixture, check)),
            ("Review20261004Tests", () => Review20261004Tests.Run(fixture, check)),
            ("War3OptionsTests", () => War3OptionsTests.Run(check)),
            ("YdweSlimTests", () => YdweSlimTests.Run(fixture, check)),
            ("ObsoleteResourceTests", () => ObsoleteResourceTests.Run(fixture, check)),
            ("GameProcessGuardTests", () => GameProcessGuardTests.Run(fixture, check)),
            ("OptimizationTests", () => OptimizationTests.Run(fixture, check)),
            ("ChatTests", () => ChatTests.Run(fixture, check)),
            ("ChatInputGuardTests", () => ChatInputGuardTests.Run(check)),
            ("StormBreakerTests", () => StormBreakerTests.Run(fixture, check)),
            ("WarcraftHelperTests", () => WarcraftHelperTests.Run(fixture, check)),
            ("UnitInfoTests", () => UnitInfoTests.Run(fixture, check)),
            ("PlatformPlayerNameSettingsTests", () => PlatformPlayerNameSettingsTests.Run(fixture, check)),
            ("FeatureSettingsTests", () => FeatureSettingsTests.Run(fixture, check)),
            ("WfeSettingsTests", () => WfeSettingsTests.Run(fixture, check)),
            ("WfeProfileTests", () => WfeProfileTests.Run(fixture, check)),
            ("WfeProfileExportTests", () => WfeProfileExportTests.Run(fixture, check)),
            ("ConfigSnapshotSaveTests", () => ConfigSnapshotSaveTests.Run(fixture, check)),
            ("RuntimeSettingsReloadTests", () => RuntimeSettingsReloadTests.Run(fixture, check)),
            ("WfeGraphicsRefreshTests", () => WfeGraphicsRefreshTests.Run(check)),
            ("GameWindowStatusTests", () => GameWindowStatusTests.Run(fixture, check)),
            ("MapRevealSettingsTests", () => MapRevealSettingsTests.Run(fixture, check)),
            ("HotkeyTests", () => HotkeyTests.Run(fixture, check)),
            ("CustomFontTests", () => CustomFontTests.Run(fixture, check)),
            ("FontInstallationTests", () => FontInstallationTests.Run(fixture, check)),
            ("JapiRuntimeTests", () => JapiRuntimeTests.Run(fixture, check)),
            ("LargeAddressAwareTests", () => LargeAddressAwareTests.Run(fixture, check)),
            ("FontFixTests", () => FontFixTests.Run(fixture, check)),
            ("SharedFeatureTests", () => { SharedFeatureTests.Run(check); SharedFeatureTests.Migration(fixture, check); SharedFeatureTests.Save(fixture, check); }),
            ("FollowupFixTests", () => FollowupFixTests.Run(fixture, check)),
            ("ReviewFixTests20261022", () => ReviewFixTests20261022.Run(fixture, check)),
            ("WholeProjectFixTests20261023", () => WholeProjectFixTests20261023.Run(fixture, check)),
            ("Round22FeatureOptimizationTests", () => Round22FeatureOptimizationTests.Run(fixture, check)),
            ("Round23FeatureOptimizationTests", () => Round23FeatureOptimizationTests.Run(fixture, check)),
            ("Round24FeatureOptimizationTests", () => Round24FeatureOptimizationTests.Run(fixture, check)),
            ("Round25FeatureOptimizationTests", () => Round25FeatureOptimizationTests.Run(fixture, check)),
            ("Round26CodeReviewTests", () => Round26CodeReviewTests.Run(fixture, check)),
            ("Round27CodeReviewTests", () => Round27CodeReviewTests.Run(fixture, check)),
            ("LauncherPerfFixTests", () => LauncherPerfFixTests.Run(fixture, check)),
            ("ToolsAuditFixTests", () => ToolsAuditFixTests.Run(fixture, check)),
            ("SharedChatTests", () => SharedChatTests.Run(fixture, check)),
            ("AdvancedSettingsTests", () => AdvancedSettingsTests.Run(fixture, check)),
            ("PlayerNameLaunchTests", () => { PlayerNameLaunchTests.Run(fixture, check); PlayerNameLaunchTests.QueuedLaunch(fixture, check); }),
            ("PlayerNameSuffixTests", () => PlayerNameSuffixTests.Run(fixture, check)),
            ("BackupRetentionTests", () => BackupRetentionTests.Run(fixture, check)),
            ("PackageCleanupTests", () => PackageCleanupTests.Run(fixture, check)),
            ("InstallationPreflightTests", () => InstallationPreflightTests.Run(fixture, check)),
            ("MpqFuzzTests", () => MpqFuzzTests.Run(fixture, check)),
            ("MapEditorTests", () => MapEditorTests.Run(fixture, check)),
            ("MapPlatformTests", () => MapPlatformTests.Run(fixture, check)),
            ("MapObjectIdTests", () => MapObjectIdTests.Run(fixture, check)),
            ("MapObjectIdConverterTests", () => MapObjectIdConverterTests.Run(check)),
            ("Review20261007SixthTests", () => Review20261007SixthTests.Run(fixture, check)),
            ("Review20261010Tests", () => Review20261010Tests.Run(fixture, check)),
            ("Review20261010SecondTests", () => Review20261010SecondTests.Run(fixture, check)),
            ("Review20261007FifthTests", () => Review20261007FifthTests.Run(fixture, check)),
            ("Review20261007FourthTests", () => Review20261007FourthTests.Run(fixture, check)),
            ("Review20261007ThirdTests", () => Review20261007ThirdTests.Run(fixture, check)),
            ("Review20261007SecondTests", () => Review20261007SecondTests.Run(fixture, check)),
            ("Review20261007Tests", () => Review20261007Tests.Run(fixture, check)),
            ("Review20261006FourthTests", () => Review20261006FourthTests.Run(fixture, check)),
            ("Review20261006ThirdTests", () => Review20261006ThirdTests.Run(fixture, check)),
            ("Review20261006FollowupTests", () => Review20261006FollowupTests.Run(fixture, check)),
            ("Review20261006Tests", () => Review20261006Tests.Run(fixture, check)),
            ("Review20261005Tests", () => Review20261005Tests.Run(fixture, check)),
            ("BugPropertyTests", () => BugPropertyTests.Run(fixture, check))
        };
        int matched = 0;
        foreach (var suite in suites)
        {
            if (suite.Name.Contains(keyword, StringComparison.OrdinalIgnoreCase))
            {
                matched++;
                suite.Run();
            }
        }
        check(matched > 0, $"--filter '{keyword}' matched {matched} test suite(s)");
    }

    private sealed class NullLogger : ILogger
    {
        public void LogInformation(string message) { }
        public void LogWarning(string message) { }
        public void LogError(string message, Exception? exception = null) { }
        public void LogDebug(string message) { }
    }
}
