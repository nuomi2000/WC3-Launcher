using System.IO;
using System.Text;
using System.Text.Json;
using System.Security.AccessControl;
using System.Security.Principal;
using System.Reflection;
using war3launcherWPF.Config;
using war3launcherWPF.Services;
using war3launcherWPF.Services.Interfaces;

internal static class SharedSettingsBoundaryTests
{
    private const int NativeMaximumBytes = 1024 * 1024;
    private static readonly JsonSerializerOptions JsonOptions = new() { WriteIndented = true };

    internal static void Run(string fixture, Action<bool, string> check)
    {
        string root = Path.Combine(fixture, "shared-settings-boundaries");
        Directory.CreateDirectory(root);
        FontRepairConflicts(root, check);
        SerializedBudget(root, check);
        CombinedSaveBudget(root, check);
        ImportedBudget(root, check);
        AwaitedSaveSnapshots(root, check);
        AwaitedResetSnapshots(root, check);
        LargeFontRepairConflict(root, check);
        UnreadableFontRepair(root, check);
        InaccessibleFontRepair(root, check);
        FontLockDuringGate(root, check);
        InvalidFontRepair(root, check);
    }

    private static AppConfig Configuration()
    {
        var config = ConfigValidator.GetDefaultConfig();
        config.Name = "boundary-player";
        config.SharedFeatures = new() { MigrationVersion = 2 };
        config.SharedChat = new();
        return config;
    }

    private static FontFixSettings RepairSettings() => new()
    {
        HotKey = "Ctrl+Alt+F8", ShowMe = "Ctrl+Alt+F9",
        AutoApplyWindow = false, LockCursor = false
    };

    private static void FontRepairConflicts(string parent, Action<bool, string> check)
    {
        foreach (bool windowsChat in new[] { false, true })
        {
            string root = Path.Combine(parent, windowsChat ? "chat-repair-conflict" : "main-repair-conflict");
            Directory.CreateDirectory(root);
            string path = Path.Combine(root, "config.json"), repairPath = Path.Combine(root, "War3FixFont.json");
            RepairSettings().Save(repairPath);
            var log = new RecordingLog();
            var service = new ConfigService(log, path);
            var config = Configuration();
            service.SaveConfigAsync(config).GetAwaiter().GetResult();
            byte[] before = File.ReadAllBytes(path), repairBefore = File.ReadAllBytes(repairPath);
            if (windowsChat)
                config.SharedChat!.Bindings.Add(new() { Backend = 0, Enabled = true, Key = "Ctrl+Alt+F8", Text = "message" });
            else
            {
                config.Cheat = true;
                config.Wfe.UtilityMouseLockKey = "Ctrl+Alt+F8";
            }
            bool rejected = Rejected(() => ConfigurationSaveService.SaveAsync(root, null!, service, config));
            check(rejected && File.ReadAllBytes(path).SequenceEqual(before) && File.ReadAllBytes(repairPath).SequenceEqual(repairBefore),
                windowsChat ? "chat saving rejects a new collision with the saved text-repair shortcut without changing either file"
                    : "main settings saving rejects a new WFE collision with the saved text-repair shortcut without changing either file");
            check(config.SharedChat!.Bindings.All(row => row.Enabled && row.Key == "Ctrl+Alt+F8") &&
                (windowsChat || config.Cheat && config.Wfe.UtilityMouseLockKey == "Ctrl+Alt+F8"),
                "rejecting a new text-repair collision retains the user's draft bindings and master switches");

            // Existing conflicts must be readable, unlike a newly introduced saved collision.
            File.WriteAllBytes(path, Serialize(config));
            log.Warnings.Clear();
            var loaded = new ConfigService(log, path).LoadConfigAsync().GetAwaiter().GetResult();
            check(File.ReadAllBytes(path).SequenceEqual(Serialize(config)) && loaded.Name == config.Name &&
                (windowsChat ? loaded.SharedChat!.Bindings.Single().Key == "Ctrl+Alt+F8" && loaded.SharedChat.Bindings.Single().Enabled
                    : loaded.Cheat && loaded.Wfe.UtilityMouseLockKey == "Ctrl+Alt+F8") &&
                log.Warnings.Any(message => message.Contains("快捷鍵", StringComparison.Ordinal) || message.Contains("疊字", StringComparison.Ordinal)),
                "loading an old text-repair collision preserves its original bytes and enabled settings and reports the overlap");
        }

        var own = Configuration();
        var repair = RepairSettings();
        ChatBinding[] bindings = [new() { Key = repair.FixKeyText, Enabled = true }, new() { Key = repair.ShowKeyText, Enabled = true }];
        check(SharedHotkeyOwnership.WindowsConflict(own, bindings, true) == null,
            "text-repair's own save validation does not treat its existing repair and show-page keys as foreign owners");
    }

    private static void SerializedBudget(string parent, Action<bool, string> check)
    {
        string root = Path.Combine(parent, "serialized-budget");
        Directory.CreateDirectory(root);
        string path = Path.Combine(root, "config.json");
        var service = new ConfigService(new RecordingLog(), path);
        var config = Configuration();
        var row = new SharedChatBinding { Backend = 0, Enabled = false, Text = "中\"\\\n" };
        config.SharedChat!.Bindings.Add(row);
        row.Text += new string('x', NativeMaximumBytes - Serialize(config).Length);
        check(Serialize(config).Length == NativeMaximumBytes && Encoding.UTF8.GetByteCount(row.Text) < NativeMaximumBytes,
            "the JSON boundary fixture counts UTF-8 output including escapes, indentation and every non-chat setting");
        service.SaveConfigAsync(config).GetAwaiter().GetResult();
        byte[] before = File.ReadAllBytes(path);
        check(before.Length == NativeMaximumBytes, "an exactly 1 MiB configuration remains saveable for the native reader");
        var beforeFiles = Snapshot(root);
        row.Text += "x";
        bool rejected = Rejected(() => service.SaveConfigAsync(config));
        check(rejected && Same(beforeFiles, Snapshot(root)),
            "a configuration exceeding the native limit by one encoded byte is rejected before any persistent write or backup");
        var loaded = service.LoadConfigAsync().GetAwaiter().GetResult();
        check(Serialize(loaded).SequenceEqual(before) && row.Text.Length == loaded.SharedChat!.Bindings.Single().Text.Length + 1,
            "an oversized save preserves the committed cache and leaves the complete oversize chat draft available for editing");
    }

    private static void CombinedSaveBudget(string parent, Action<bool, string> check)
    {
        string root = Path.Combine(parent, "combined-budget");
        string launch = Path.Combine(root, "war3launch", "bin", "EverConfig.cfg");
        Directory.CreateDirectory(Path.GetDirectoryName(launch)!);
        File.WriteAllText(launch, WarcraftService.DefaultEverConfig);
        var service = new ConfigService(new RecordingLog(), Path.Combine(root, "config.json"));
        var warcraft = new CountingWarcraft(new RecordingLog());
        var config = Configuration();
        config.Wfe.LegacyConfig = true;
        ConfigurationSaveService.SaveAsync(root, warcraft, service, config).GetAwaiter().GetResult();
        var before = Snapshot(root);
        int calls = warcraft.Updates;
        config.Name = "must-stay-in-draft";
        config.SharedFeatures!.MouseLock = true;
        config.SharedChat!.Bindings.Add(new() { Backend = 0, Text = new string('x', NativeMaximumBytes), Enabled = false });
        bool rejected = Rejected(() => ConfigurationSaveService.SaveAsync(root, warcraft, service, config));
        check(rejected && warcraft.Updates == calls && Same(before, Snapshot(root)),
            "combined save rejects oversized JSON before touching launch preferences, player name, exported INI, backups or JSON");
        check(service.LoadConfigAsync().GetAwaiter().GetResult().Name == "boundary-player" && config.Name == "must-stay-in-draft",
            "combined budget failure keeps the original cache and full candidate settings independently recoverable");
    }

    private static void ImportedBudget(string parent, Action<bool, string> check)
    {
        string root = Path.Combine(parent, "imported-budget");
        Directory.CreateDirectory(root);
        string path = Path.Combine(root, "config.json"), chatPath = Path.Combine(root, ChatSettings.FileName);
        var config = Configuration();
        config.SharedChat = null;
        byte[] before = Serialize(config);
        File.WriteAllBytes(path, before);
        var old = new ChatState();
        foreach (var row in old.Hotkeys) row.Enabled = false;
        old.Hotkeys[0].Text = new string('x', NativeMaximumBytes - 2048);
        ChatSettings.Save(chatPath, old);
        byte[] oldBytes = File.ReadAllBytes(chatPath);
        check(oldBytes.Length <= NativeMaximumBytes, "the legacy chat import itself fits its existing bounded input contract");
        var service = new ConfigService(new RecordingLog(), path);
        var loaded = service.LoadConfigAsync().GetAwaiter().GetResult();
        check(loaded.Name == config.Name && loaded.SharedChat?.Bindings.First().Text == old.Hotkeys[0].Text &&
            service.LastMigrationSaveWarning != null && service.LastCorruptConfigCopy == null &&
            File.ReadAllBytes(path).SequenceEqual(before) && File.ReadAllBytes(chatPath).SequenceEqual(oldBytes),
            "an oversized automatic combined import retains the valid loaded settings and both source files and reports a save warning, not corruption");
    }

    private static void AwaitedSaveSnapshots(string parent, Action<bool, string> check)
    {
        foreach (string boundary in new[] { "ever-update", "save-gate", "validation" })
        {
            string root = Path.Combine(parent, "snapshot-" + boundary);
            string launch = Path.Combine(root, "war3launch", "bin", "EverConfig.cfg");
            string path = Path.Combine(root, "config.json"), profile = Path.Combine(root, "Profiles", "WFEConfig.ini");
            Directory.CreateDirectory(Path.GetDirectoryName(launch)!);
            File.WriteAllText(launch, WarcraftService.DefaultEverConfig);
            var service = new ConfigService(new RecordingLog(), path);
            var config = Configuration();
            config.Name = "submitted-snapshot";
            config.Mode = RendererModes.Mode(0);
            config.Wfe.LegacyConfig = true;
            config.Wfe.DamageTextSize = 15;
            config.SharedFeatures!.MouseLock = false;
            config.SharedChat!.Bindings.Add(new() { Backend = 0, Enabled = false, Text = "submitted text" });
            byte[] submitted = Serialize(config);
            var pause = new SavePause();
            var warcraft = new PausingWarcraft(new RecordingLog(), boundary == "ever-update" ? pause : null);
            IConfigService saving = boundary == "validation" ? new PausingConfig(service, pause) : service;
            bool ownsGate = boundary == "save-gate";
            if (ownsGate) ConfigurationSaveService.Gate.Wait();
            Task operation = ConfigurationSaveService.SaveAsync(root, warcraft, saving, config);
            byte[] edited;
            try
            {
                if (!ownsGate) pause.WaitUntilEntered();
                // Change both top-level fields and mutable nested rows while the
                // service is awaiting. The submitted document must stay owned by
                // the save, and later UI edits must stay owned by its caller.
                config.Name = "newer-unsaved-draft";
                config.Mode = RendererModes.Mode(1);
                config.Cheat = !config.Cheat;
                config.Wfe.DamageTextSize = 17;
                config.SharedFeatures.MouseLock = true;
                config.SharedChat.Bindings[0].Text = ownsGate ? new string('x', NativeMaximumBytes) : "new draft text";
                config.SharedChat.Bindings.Add(new() { Backend = 0, Enabled = false, Text = "new draft row" });
                edited = Serialize(config);
            }
            finally
            {
                if (ownsGate) ConfigurationSaveService.Gate.Release();
                pause.Resume();
            }
            Exception? failure = CompletionFailure(operation);
            check(failure == null && File.Exists(path) && File.ReadAllBytes(path).SequenceEqual(submitted),
                "combined save owns the complete submitted JSON across the " + boundary + " await, including a later oversized draft");
            bool sameOutputs = false;
            if (File.Exists(path) && File.Exists(profile))
            {
                var launchSettings = IniSettingsFile.Read(launch);
                var exported = WfeLegacyImport.ReadProfile(profile);
                sameOutputs = warcraft.NameAtUpdate == "submitted-snapshot" && launchSettings.Get("MapTest", "UserName") == "" &&
                    launchSettings.Get("MapTest", "LaunchRenderingEngine") == RendererModes.Engine(0) &&
                    exported.DamageTextSize == 15 && !exported.MouseLock;
            }
            check(failure == null && sameOutputs,
                "launch preferences and exported WFE INI commit the same original snapshot after the " + boundary + " await");
            check(Serialize(config).SequenceEqual(edited) && config.Name == "newer-unsaved-draft" &&
                config.Wfe.DamageTextSize == 17 && config.SharedChat.Bindings.Count == 2,
                "completing a " + boundary + " save neither replaces nor mutates the user's newer nested draft");
        }
    }

    private static void LargeFontRepairConflict(string parent, Action<bool, string> check)
    {
        string root = Path.Combine(parent, "large-font-repair-conflict");
        Directory.CreateDirectory(root);
        string path = Path.Combine(root, "config.json"), repairPath = Path.Combine(root, "War3FixFont.json");
        File.WriteAllText(repairPath, JsonSerializer.Serialize(new
        {
            UseHotKey = true, HotKey = "Ctrl+Alt+F8", ShowMe = "Ctrl+Alt+F9",
            AutoApplyWindow = false, LockCursor = false, Padding = new string('x', NativeMaximumBytes)
        }));
        byte[] repairBefore = File.ReadAllBytes(repairPath);
        var repair = FontFixSettings.Load(repairPath);
        check(repairBefore.Length > NativeMaximumBytes && repair.UseHotKey && repair.FixKeyText == "Ctrl+Alt+F8",
            "a valid large font-repair document still loads its enabled shortcut through the actual activation loader");
        var config = Configuration();
        var service = new ConfigService(new RecordingLog(), path);
        service.SaveConfigAsync(config).GetAwaiter().GetResult();
        var before = Snapshot(root);
        config.SharedChat!.Bindings.Add(new() { Backend = 0, Enabled = true, Key = "Ctrl+Alt+F8", Text = "new message" });
        byte[] draft = Serialize(config);
        bool rejected = Rejected(() => ConfigurationSaveService.SaveAsync(root, null!, service, config));
        check(rejected && Same(before, Snapshot(root)),
            "a new shared shortcut conflicting with an activatable large font-repair document is rejected before any write");
        check(Serialize(config).SequenceEqual(draft) && File.ReadAllBytes(repairPath).SequenceEqual(repairBefore) &&
            FontFixSettings.Load(repairPath).FixKeyText == "Ctrl+Alt+F8",
            "large font conflict validation preserves both the new draft and the independently enabled repair shortcut");
    }

    private static void AwaitedResetSnapshots(string parent, Action<bool, string> check)
    {
        foreach (bool waitingForGate in new[] { false, true })
        {
            string boundary = waitingForGate ? "save-gate" : "restore-update";
            string root = Path.Combine(parent, "reset-snapshot-" + boundary);
            Directory.CreateDirectory(root);
            string path = Path.Combine(root, "config.json"), launch = Path.Combine(root, "war3launch", "bin", "EverConfig.cfg");
            var config = Configuration();
            config.Name = "submitted-reset";
            config.Mode = RendererModes.Mode(0);
            config.Wfe.DamageTextSize = 15;
            config.SharedFeatures!.MouseLock = false;
            config.SharedChat!.Bindings.Add(new() { Backend = 0, Enabled = false, Text = "submitted text" });
            byte[] submitted = Serialize(config);
            var pause = new SavePause();
            var service = new ConfigService(new RecordingLog(), path);
            var warcraft = new PausingWarcraft(new RecordingLog(), waitingForGate ? null : pause, true);
            if (waitingForGate) ConfigurationSaveService.Gate.Wait();
            Task operation = ConfigurationResetService.RestoreAsync(root, warcraft, service, config);
            byte[] edited;
            try
            {
                if (!waitingForGate) pause.WaitUntilEntered();
                config.Name = "newer-reset-draft";
                config.Mode = RendererModes.Mode(1);
                config.Wfe.DamageTextSize = 17;
                config.SharedFeatures.MouseLock = true;
                config.SharedChat.Bindings[0].Text = waitingForGate ? new string('x', NativeMaximumBytes) : "new draft text";
                edited = Serialize(config);
            }
            finally
            {
                if (waitingForGate) ConfigurationSaveService.Gate.Release();
                pause.Resume();
            }
            Exception? failure = CompletionFailure(operation);
            check(failure == null && File.Exists(path) && File.ReadAllBytes(path).SequenceEqual(submitted),
                "reset owns its submitted defaults across the " + boundary + " await instead of committing later draft edits");
            bool sameLaunch = warcraft.NameAtUpdate == "submitted-reset" && File.Exists(launch) && IniSettingsFile.Read(launch).Get("MapTest", "UserName") == "" &&
                IniSettingsFile.Read(launch).Get("MapTest", "LaunchRenderingEngine") == RendererModes.Engine(0);
            check(failure == null && sameLaunch,
                "reset launch preferences and JSON agree on the original snapshot after the " + boundary + " await");
            check(Serialize(config).SequenceEqual(edited),
                "reset preserves the caller's newer nested draft after the " + boundary + " await");
        }
    }

    private static void UnreadableFontRepair(string parent, Action<bool, string> check)
    {
        foreach (string route in new[] { "direct", "main", "chat" })
        {
            string root = Path.Combine(parent, "locked-font-" + route);
            string launch = Path.Combine(root, "war3launch", "bin", "EverConfig.cfg");
            Directory.CreateDirectory(Path.GetDirectoryName(launch)!);
            File.WriteAllText(launch, WarcraftService.DefaultEverConfig);
            string path = Path.Combine(root, "config.json"), repairPath = Path.Combine(root, "War3FixFont.json");
            RepairSettings().Save(repairPath);
            var log = new RecordingLog();
            var service = new ConfigService(log, path);
            var warcraft = new CountingWarcraft(log);
            var config = Configuration();
            config.Wfe.LegacyConfig = true;
            ConfigurationSaveService.SaveAsync(root, warcraft, service, config).GetAwaiter().GetResult();
            var before = Snapshot(root);
            int calls = warcraft.Updates;
            config.Name = "uncommitted-locked-font";
            if (route == "chat")
                config.SharedChat!.Bindings.Add(new() { Backend = 0, Enabled = true, Key = "Ctrl+Alt+F8", Text = "message" });
            else { config.Cheat = true; config.Wfe.UtilityMouseLockKey = "Ctrl+Alt+F8"; }
            byte[] draft = Serialize(config);
            Task Save() => route == "direct" ? service.SaveConfigAsync(config) : ConfigurationSaveService.SaveAsync(root, warcraft, service, config);
            bool rejected;
            using (var locked = new FileStream(repairPath, FileMode.Open, FileAccess.Read, FileShare.None))
            {
                log.Warnings.Clear();
                var loaded = service.LoadConfigAsync().GetAwaiter().GetResult();
                check(loaded.Name == "boundary-player" && !loaded.Cheat && service.LastCorruptConfigCopy == null &&
                    File.ReadAllBytes(path).SequenceEqual(before["config.json"]) && log.Warnings.Any(message => message.Contains("疊字", StringComparison.Ordinal)),
                    route + " load retains the valid main preferences and warns about a temporarily unreadable independent repair file without declaring corruption");
                rejected = Rejected(Save);
            }
            check(rejected && warcraft.Updates == calls && Same(before, Snapshot(root)),
                route + " save rejects unknown repair shortcut ownership before changing JSON launch preferences profiles or backups");
            check(Serialize(config).SequenceEqual(draft),
                route + " unreadable-repair rejection retains every new draft key message and master switch");
            check(Rejected(Save) && Same(before, Snapshot(root)) && FontFixSettings.Load(repairPath).FixKeyText == "Ctrl+Alt+F8",
                route + " save still rejects the actual new collision once the unchanged repair file becomes readable");
            if (route == "chat") config.SharedChat!.Bindings[0].Key = "Ctrl+Alt+F10";
            else config.Wfe.UtilityMouseLockKey = "Ctrl+Alt+F10";
            Save().GetAwaiter().GetResult();
            var saved = JsonSerializer.Deserialize<AppConfig>(File.ReadAllBytes(path))!;
            check(saved.Name == config.Name && saved.Cheat == config.Cheat &&
                File.ReadAllBytes(repairPath).SequenceEqual(before["War3FixFont.json"]) &&
                (route == "chat" ? saved.SharedChat!.Bindings.Single().Key == "Ctrl+Alt+F10" : saved.Wfe.UtilityMouseLockKey == "Ctrl+Alt+F10"),
                route + " saving recovers after the file is readable and the user chooses a nonconflicting key without changing repair preferences");
        }
    }

    private static void InvalidFontRepair(string parent, Action<bool, string> check)
    {
        int index = 0;
        foreach (string invalid in new[] { "{", "null", "{\"TimerInterval\":0}", "{\"HotKey\":\"not-a-key\"}" })
        {
            string root = Path.Combine(parent, "invalid-font-" + index++);
            Directory.CreateDirectory(root);
            string path = Path.Combine(root, "config.json"), repairPath = Path.Combine(root, "War3FixFont.json");
            var log = new RecordingLog();
            var service = new ConfigService(log, path);
            var config = Configuration();
            service.SaveConfigAsync(config).GetAwaiter().GetResult();
            File.WriteAllText(repairPath, invalid);
            byte[] repairBefore = File.ReadAllBytes(repairPath), before = File.ReadAllBytes(path);
            var loaded = service.LoadConfigAsync().GetAwaiter().GetResult();
            check(loaded.Name == config.Name && service.LastCorruptConfigCopy == null && File.ReadAllBytes(path).SequenceEqual(before) &&
                File.ReadAllBytes(repairPath).SequenceEqual(repairBefore) && log.Warnings.Any(message => message.Contains("疊字", StringComparison.Ordinal)),
                "a genuinely invalid repair document cannot corrupt or replace a valid main configuration: " + invalid);
            config.Name = "valid-main-despite-invalid-repair";
            bool saved = CompletionFailure(service.SaveConfigAsync(config)) == null &&
                CompletionFailure(ConfigurationSaveService.SaveAsync(root, null!, service, config)) == null;
            check(saved && JsonSerializer.Deserialize<AppConfig>(File.ReadAllBytes(path))!.Name == config.Name &&
                File.ReadAllBytes(repairPath).SequenceEqual(repairBefore),
                "direct and combined saves retain their existing permissive policy for a formally invalid inactive repair document: " + invalid);
        }
    }

    private static void InaccessibleFontRepair(string parent, Action<bool, string> check)
    {
        string root = Path.Combine(parent, "inaccessible-font");
        Directory.CreateDirectory(root);
        string path = Path.Combine(root, "config.json"), repairPath = Path.Combine(root, "War3FixFont.json");
        RepairSettings().Save(repairPath);
        var log = new RecordingLog();
        var service = new ConfigService(log, path);
        var config = Configuration();
        service.SaveConfigAsync(config).GetAwaiter().GetResult();
        var before = Snapshot(root);
        config.Name = "inaccessible-font-draft";
        config.Cheat = true;
        config.Wfe.UtilityMouseLockKey = "Ctrl+Alt+F8";
        byte[] draft = Serialize(config);
        var info = new FileInfo(repairPath);
        byte[] original = info.GetAccessControl(AccessControlSections.Access).GetSecurityDescriptorBinaryForm();
        var denied = info.GetAccessControl(AccessControlSections.Access);
        using var identity = WindowsIdentity.GetCurrent();
        denied.AddAccessRule(new FileSystemAccessRule(identity.User!, FileSystemRights.ReadData | FileSystemRights.ReadAttributes, AccessControlType.Deny));
        bool directRejected = false, combinedRejected = false;
        try
        {
            info.SetAccessControl(denied);
            bool inaccessible = false;
            try { _ = File.ReadAllText(repairPath); } catch (UnauthorizedAccessException) { inaccessible = true; }
            check(inaccessible, "the independent repair permission fixture produces an actual UnauthorizedAccessException without changing its content");
            var loaded = service.LoadConfigAsync().GetAwaiter().GetResult();
            check(loaded.Name == "boundary-player" && !loaded.Cheat && service.LastCorruptConfigCopy == null &&
                log.Warnings.Any(message => message.Contains("疊字", StringComparison.Ordinal)),
                "loading valid main settings warns about inaccessible independent ownership instead of declaring main corruption");
            directRejected = Rejected(() => service.SaveConfigAsync(config));
            combinedRejected = Rejected(() => ConfigurationSaveService.SaveAsync(root, null!, service, config));
        }
        finally
        {
            var restored = new FileSecurity();
            restored.SetSecurityDescriptorBinaryForm(original, AccessControlSections.Access);
            info.SetAccessControl(restored);
        }
        check(directRejected && combinedRejected && Same(before, Snapshot(root)),
            "direct and combined saves reject inaccessible repair ownership before modifying any persistent file");
        check(Serialize(config).SequenceEqual(draft) && FontFixSettings.Load(repairPath).FixKeyText == "Ctrl+Alt+F8",
            "permission failure preserves the entire draft and the recoverable independent repair preferences");
    }

    private static void FontLockDuringGate(string parent, Action<bool, string> check)
    {
        foreach (bool direct in new[] { false, true })
        {
            string root = Path.Combine(parent, "font-lock-after-validation-" + direct);
            string launch = Path.Combine(root, "war3launch", "bin", "EverConfig.cfg");
            Directory.CreateDirectory(Path.GetDirectoryName(launch)!);
            File.WriteAllText(launch, WarcraftService.DefaultEverConfig);
            string path = Path.Combine(root, "config.json"), repairPath = Path.Combine(root, "War3FixFont.json");
            RepairSettings().Save(repairPath);
            var service = new ConfigService(new RecordingLog(), path);
            var warcraft = new CountingWarcraft(new RecordingLog());
            var config = Configuration();
            config.Wfe.LegacyConfig = true;
            ConfigurationSaveService.SaveAsync(root, warcraft, service, config).GetAwaiter().GetResult();
            var before = Snapshot(root);
            int calls = warcraft.Updates;
            config.Name = "draft-after-gate-lock";
            SemaphoreSlim gate = direct ? (SemaphoreSlim)typeof(ConfigService).GetField("_gate", BindingFlags.NonPublic | BindingFlags.Instance)!.GetValue(service)!
                : ConfigurationSaveService.Gate;
            gate.Wait();
            Task pending;
            try { pending = direct ? service.SaveConfigAsync(config) : ConfigurationSaveService.SaveAsync(root, warcraft, service, config); }
            catch { gate.Release(); throw; }
            Exception? failure;
            using (var locked = new FileStream(repairPath, FileMode.Open, FileAccess.Read, FileShare.None))
            {
                gate.Release();
                failure = CompletionFailure(pending);
            }
            check(failure != null && warcraft.Updates == calls && Same(before, Snapshot(root)) && config.Name == "draft-after-gate-lock",
                (direct ? "direct" : "combined") + " save rechecks unreadable independent ownership after its gate wait before any persistent modification");
        }
    }

    private static Exception? CompletionFailure(Task operation)
    {
        try { operation.GetAwaiter().GetResult(); return null; }
        catch (Exception error) { return error; }
    }

    private sealed class SavePause
    {
        private readonly TaskCompletionSource _entered = new(TaskCreationOptions.RunContinuationsAsynchronously);
        private readonly TaskCompletionSource _resume = new(TaskCreationOptions.RunContinuationsAsynchronously);
        internal Task Enter() { _entered.TrySetResult(); return _resume.Task; }
        internal void WaitUntilEntered()
        {
            if (!_entered.Task.Wait(TimeSpan.FromSeconds(10))) throw new TimeoutException("save fixture did not enter the controlled await");
        }
        internal void Resume() => _resume.TrySetResult();
    }

    private sealed class PausingConfig(IConfigService inner, SavePause pause) : IConfigService
    {
        public Task<AppConfig> LoadConfigAsync() => inner.LoadConfigAsync();
        public Task SaveConfigAsync(AppConfig config) => inner.SaveConfigAsync(config);
        public Task<AppConfig> GetDefaultConfigAsync() => inner.GetDefaultConfigAsync();
        public async Task<bool> ValidateConfigAsync(AppConfig config)
        {
            bool valid = await inner.ValidateConfigAsync(config).ConfigureAwait(false);
            await pause.Enter().ConfigureAwait(false);
            return valid;
        }
    }

    private sealed class PausingWarcraft(ILogger log, SavePause? pause, bool pauseRestore = false) : IWarcraftService
    {
        private readonly WarcraftService _inner = new(log);
        public string? NameAtUpdate { get; private set; }
        public async Task UpdateEverConfigAsync(string root, string mode, string? name = null)
        {
            NameAtUpdate = name;
            await _inner.UpdateEverConfigAsync(root, mode, name).ConfigureAwait(false);
            if (pause != null && !pauseRestore) await pause.Enter().ConfigureAwait(false);
        }
        public Task<string> GetInstallPathAsync() => throw new NotSupportedException();
        public Task UpdateRegistryAsync(string root, string name) => throw new NotSupportedException();
        public async Task RestoreConfigAsync(string root)
        {
            await _inner.RestoreConfigAsync(root).ConfigureAwait(false);
            if (pause != null && pauseRestore) await pause.Enter().ConfigureAwait(false);
        }
        public Task StartProcessAsync(string root, string file, string args) => throw new NotSupportedException();
        public Task CopyFontFilesAsync(string source, string target, string font) => throw new NotSupportedException();
    }

    private static byte[] Serialize(AppConfig config) => JsonSerializer.SerializeToUtf8Bytes(config, JsonOptions);
    private static Dictionary<string, byte[]> Snapshot(string root) => Directory.EnumerateFiles(root, "*", SearchOption.AllDirectories)
        .ToDictionary(path => Path.GetRelativePath(root, path), File.ReadAllBytes, StringComparer.OrdinalIgnoreCase);
    private static bool Same(Dictionary<string, byte[]> before, Dictionary<string, byte[]> after) => before.Count == after.Count &&
        before.All(pair => after.TryGetValue(pair.Key, out byte[]? bytes) && pair.Value.SequenceEqual(bytes));
    private static bool Rejected(Func<Task> action)
    {
        try { action().GetAwaiter().GetResult(); return false; }
        catch (Exception error) when (error is IOException or InvalidDataException or ArgumentException) { return true; }
    }
    private sealed class RecordingLog : ILogger
    {
        public List<string> Warnings { get; } = [];
        public void LogInformation(string message) { }
        public void LogWarning(string message) => Warnings.Add(message);
        public void LogError(string message, Exception? exception = null) { }
        public void LogDebug(string message) { }
    }
    private sealed class CountingWarcraft(ILogger log) : IWarcraftService
    {
        private readonly WarcraftService _inner = new(log);
        public int Updates { get; private set; }
        public Task UpdateEverConfigAsync(string basePath, string selectedMode, string? userName = null)
        { Updates++; return _inner.UpdateEverConfigAsync(basePath, selectedMode, userName); }
        public Task<string> GetInstallPathAsync() => throw new NotSupportedException();
        public Task UpdateRegistryAsync(string basePath, string userName) => throw new NotSupportedException();
        public Task RestoreConfigAsync(string basePath) => throw new NotSupportedException();
        public Task StartProcessAsync(string basePath, string fileName, string arguments) => throw new NotSupportedException();
        public Task CopyFontFilesAsync(string sourcePath, string destinationPath, string sourceFont) => throw new NotSupportedException();
    }
}
