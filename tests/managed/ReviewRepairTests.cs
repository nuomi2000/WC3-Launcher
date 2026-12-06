using System.Diagnostics;
using System.IO;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;
using war3apienvWPF;
using war3launcherWPF.Services;
using war3launcherWPF.Services.Interfaces;
using war3launcherWPF.ViewModels;

internal static class ReviewRepairTests
{
    private sealed class NullLogger : ILogger
    {
        public void LogInformation(string message) { }
        public void LogWarning(string message) { }
        public void LogError(string message, Exception? exception = null) { }
        public void LogDebug(string message) { }
    }

    public static void Run(string fixture, Action<bool, string> check)
    {
        MapParsing(fixture, check);
        ChatRecovery(check);
        LegacyUpgrade(fixture, check);
    }

    private static void MapParsing(string fixture, Action<bool, string> check)
    {
        const string valid = "\uFEFF// generated\r\nSTRING 001\r\n// editor comment\r\n{\r\n 雨夜\r\n第二行\r\n\r\n}\r\n\r\nSTRING 2\r\n{\r\n作者\r\n}\r\n";
        using var source = new MemoryStream(Encoding.UTF8.GetBytes(valid));
        var parsed = MapTriggerStrings.Read(source);
        var expected = new[] { (1u, $" 雨夜{Environment.NewLine}第二行{Environment.NewLine}"), (2u, "作者") };
        check(parsed.Strings.Select(s => (s.Key, s.Value)).SequenceEqual(expected) &&
              "TRIGSTR_001".Localize(parsed) == expected[0].Item2 &&
              "TRIGSTR_2".Localize(parsed) == "作者",
            "bounded WTS reader preserves UTF-8, comments and multiline localized values");
        foreach (string malformed in new[] { "STRING 1\n{\nunclosed", "STRING 1", "STRING x\n{\na\n}",
            "STRING 1\nwrong\na\n}", "STRING 1\n{\na\n}\nSTRING 1\n{\nb\n}", "unexpected" })
        {
            bool rejected = false;
            try { using var stream = new MemoryStream(Encoding.UTF8.GetBytes(malformed)); MapTriggerStrings.Read(stream); }
            catch (InvalidDataException) { rejected = true; }
            check(rejected, "malformed WTS rejects without looping: " + malformed.Split('\n')[0]);
        }
        bool oversized = false;
        try { using var stream = new MemoryStream(new byte[MapTriggerStrings.MaxBytes + 1]); MapTriggerStrings.Read(stream); }
        catch (InvalidDataException) { oversized = true; }
        check(oversized, "WTS decompressed input is bounded before parsing");

        string path = Path.Combine(fixture, "hang-case123.w3x");
        File.Copy(Path.Combine(AppContext.BaseDirectory, "fixtures", "hang-case123.w3x"), path);
        var model = (MapManagerViewModel)RuntimeHelpers.GetUninitializedObject(typeof(MapManagerViewModel));
        typeof(MapManagerViewModel).GetField("_errorLogPath", BindingFlags.Instance | BindingFlags.NonPublic)!.SetValue(model,
            Path.Combine(fixture, "map-errors.log"));
        var read = typeof(MapManagerViewModel).GetMethod("ReadMapInfoAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
        for (int i = 0; i < 3; i++)
        {
            var task = (Task<MapInfoViewModel?>)read.Invoke(model, [path])!;
            if (!task.Wait(TimeSpan.FromSeconds(2))) throw new TimeoutException("Production map parser still hangs on hang-case123.");
            check(task.Result?.MapType == "損壞/無法解析地圖", "production map parser promptly returns damaged-map fallback, refresh " + i);
            using var exclusive = File.Open(path, FileMode.Open, FileAccess.Read, FileShare.None);
            check(exclusive.Length > 0, "production map parser releases archive handles, refresh " + i);
        }
    }

    private static void ChatRecovery(Action<bool, string> check)
    {
        using var process = Process.GetCurrentProcess();
        using var memory = new GameMemoryService(new NullLogger());
        const BindingFlags flags = BindingFlags.Instance | BindingFlags.NonPublic;
        var type = typeof(GameMemoryService);
        var handle = type.GetField("_chatHandle", flags)!;
        var address = type.GetField("_chatAddress", flags)!;
        var pid = type.GetField("_chatProcessId", flags)!;
        var sync = type.GetField("_chatLock", flags)!.GetValue(memory)!;
        nint buffer = Marshal.AllocHGlobal(4);
        Marshal.WriteInt32(buffer, 0);
        int attempts = 0, allowResolution = 0;
        using var first = new ManualResetEventSlim();
        try
        {
            using var warmup = new ChatStateWarmup(target =>
            {
                Interlocked.Increment(ref attempts);
                lock (sync)
                {
                    // Model Game.dll becoming available after initial resolution/read failure.
                    // The real fast path and recovery scheduler run unchanged.
                    if (Volatile.Read(ref allowResolution) != 0 && (nint)handle.GetValue(memory)! == 0)
                    {
                        handle.SetValue(memory, OpenProcess(0x0410, false, target));
                        pid.SetValue(memory, target); address.SetValue(memory, buffer);
                    }
                    memory.ReadChatState(target);
                }
                first.Set();
            }, 25);
            warmup.SetProcess(process.Id);
            check(first.Wait(2000) && memory.TryReadChatStateFast(process.Id) == -1,
                "initial failed warmup safely pauses launcher actions");
            Volatile.Write(ref allowResolution, 1);
            check(SpinWait.SpinUntil(() => memory.TryReadChatStateFast(process.Id) == 0, 2000) && attempts >= 2,
                "background retry resolves delayed chat memory without another foreground event");
            Volatile.Write(ref allowResolution, 0);
            lock (sync) address.SetValue(memory, nint.Zero);
            check(memory.TryReadChatStateFast(process.Id) == -1, "one transient read failure invalidates the cached handle");
            Volatile.Write(ref allowResolution, 1);
            check(SpinWait.SpinUntil(() => memory.TryReadChatStateFast(process.Id) == 0, 2000),
                "background retry recovers the fast path after a transient read failure");
            // Wait for any in-flight reader before freeing its fixture buffer.
            Volatile.Write(ref allowResolution, 0);
            warmup.Dispose();
            memory.Dispose();
            check(memory.ReadChatState(process.Id) == -1, "disposed memory service cannot reopen handles from a late probe");
        }
        finally { lock (sync) Marshal.FreeHGlobal(buffer); }

        using var started = new ManualResetEventSlim();
        using var release = new ManualResetEventSlim();
        using var latest = new ManualResetEventSlim();
        int active = 0, overlapping = 0, resolved = 0;
        using var serial = new ChatStateWarmup(target =>
        {
            if (Interlocked.Increment(ref active) != 1) Interlocked.Exchange(ref overlapping, 1);
            try
            {
                if (target == 101) { started.Set(); release.Wait(2000); }
                Volatile.Write(ref resolved, target);
                if (target == 202) latest.Set();
            }
            finally { Interlocked.Decrement(ref active); }
        }, 25);
        serial.SetProcess(101);
        bool began = started.Wait(2000);
        serial.SetProcess(202);
        release.Set();
        check(began && latest.Wait(2000) && Volatile.Read(ref resolved) == 202 && Volatile.Read(ref overlapping) == 0,
            "foreground change serializes probes and the newest PID wins");
        serial.SetProcess(0);
        serial.Dispose();
    }

    private static void LegacyUpgrade(string fixture, Action<bool, string> check)
    {
        string game = Path.Combine(fixture, "builtin-upgrade");
        foreach (string folder in new[] { "", "Mods", "Extensions" })
        {
            Directory.CreateDirectory(Path.Combine(game, folder));
            foreach (string name in new[] { "JassDebug.dll", "ShowUnitInfo.dll", "SodaFatPlatformName.dll", "FontOptimization.dll" })
                File.WriteAllText(Path.Combine(game, folder, name), "original " + folder + name);
        }
        File.WriteAllText(Path.Combine(game, "Extensions", "other.dll"), "keep");
        string backup = LegacyMemoryOptimizationMigration.BackupBuiltInReplacements(game)!;
        check(new[] { "", "Mods", "Extensions" }.All(folder => new[] { "JassDebug.dll", "ShowUnitInfo.dll", "SodaFatPlatformName.dll", "FontOptimization.dll" }.All(name =>
            !File.Exists(Path.Combine(game, folder, name)) && File.ReadAllText(Path.Combine(backup, folder, name)) == "original " + folder + name)),
            "builtin upgrade backs up replaced modules and removed font optimization in every module folder");
        check(File.Exists(Path.Combine(game, "Extensions", "other.dll")) && LegacyMemoryOptimizationMigration.BackupBuiltInReplacements(game) == null,
            "builtin upgrade preserves unrelated plugins and is repeatable");
        File.WriteAllText(Path.Combine(game, "War3.exe"), "fixture");
        File.WriteAllText(Path.Combine(game, "Extensions", "jassdebug.DLL"), "crash");
        File.WriteAllText(Path.Combine(game, "Extensions", "ShowUnitInfo.dll"), "unit");
        File.WriteAllText(Path.Combine(game, "Extensions", "sodafatplatformname.DLL"), "name");
        File.WriteAllText(Path.Combine(game, "Extensions", "fontoptimization.DLL"), "font");
        string restored = RestorationService.Restore(game, true);
        check(File.Exists(Path.Combine(restored, "Extensions", "jassdebug.DLL")) &&
            File.Exists(Path.Combine(restored, "Extensions", "ShowUnitInfo.dll")) &&
            File.Exists(Path.Combine(restored, "Extensions", "sodafatplatformname.DLL")) &&
            File.Exists(Path.Combine(restored, "Extensions", "fontoptimization.DLL")) &&
            !File.Exists(Path.Combine(game, "Extensions", "jassdebug.DLL")) &&
            !File.Exists(Path.Combine(game, "Extensions", "ShowUnitInfo.dll")) &&
            !File.Exists(Path.Combine(game, "Extensions", "sodafatplatformname.DLL")) &&
            !File.Exists(Path.Combine(game, "Extensions", "fontoptimization.DLL")) && File.Exists(Path.Combine(game, "Extensions", "other.dll")),
            "keep-Extensions restoration removes obsolete replacements and retains unrelated plugins");
    }

    [DllImport("kernel32.dll")] private static extern nint OpenProcess(uint access, bool inherit, int pid);
}
