using System.Diagnostics;
using System.IO;
using war3apienvWPF;

internal static class GameProcessGuardTests
{
    public static void Run(string fixture, Action<bool, string> check)
    {
        string root = Path.Combine(fixture, "process-guard");
        string selected = Path.Combine(root, "選擇的遊戲");
        string other = Path.Combine(root, "另一份遊戲");
        Directory.CreateDirectory(selected);
        Directory.CreateDirectory(other);
        string source = Path.Combine(root, "Dummy.cs");
        File.WriteAllText(source, "using System; using System.Threading; public static class Dummy { public static void Main(string[] args) { if(args.Length > 0) Thread.Sleep(30000); } }");
        string executable = Path.Combine(other, "War3.exe");
        string compiler = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.Windows), "Microsoft.NET", "Framework", "v4.0.30319", "csc.exe");
        using (var compile = Start(compiler, "/nologo", "/target:winexe", "/platform:x86", "/out:" + executable, source))
            if (!compile.WaitForExit(10000) || compile.ExitCode != 0) throw new InvalidOperationException("Dummy fixture compiler failed.");
        File.WriteAllText(Path.Combine(selected, "War3.exe"), "fixture game file, never executed");
        File.WriteAllText(Path.Combine(selected, "SodaFat.mix"), "addon");

        // Keep the OS handle of a terminated fixture open, as a launcher may do.
        // Only this harmless fixture runs; no Warcraft executable is launched.
        using (var exited = Start(executable))
        {
            var retainedHandle = exited.SafeHandle;
            if (!exited.WaitForExit(5000)) throw new InvalidOperationException("Exit fixture did not exit.");
            var listed = Process.GetProcessesByName("War3");
            try
            {
                Console.WriteLine($"Exited fixture PID={exited.Id}, HasExited={exited.HasExited}, still in name enumeration={listed.Any(p => p.Id == exited.Id)}");
            }
            finally { foreach (var process in listed) process.Dispose(); }
            bool allowed = CanProceed(selected, out string? error);
            if (error != null) Console.WriteLine(error);
            check(allowed, "terminated War3 with retained handle must not block restoration");
            check(GameProcessGuard.InspectCandidate(exited.Id, selected) == null,
                "explicit stale PID from an exited-process snapshot is ignored");
            GC.KeepAlive(retainedHandle);
        }
        using (var live = Start(executable, "wait"))
        {
            try
            {
                _ = live.SafeHandle;
                check(!live.HasExited, "unrelated process fixture is alive");
                bool allowed = CanProceed(selected, out string? error);
                if (error != null) Console.WriteLine(error);
                check(allowed, "live War3 from a different folder must not block the selected game");
                check(GameProcessGuard.InspectCandidate(Environment.ProcessId, selected) == null,
                    "a reused candidate PID with a different executable name is ignored");
                if (allowed)
                {
                    string backup = RestorationService.Restore(selected, true);
                    check(File.ReadAllText(Path.Combine(backup, "SodaFat.mix")) == "addon" &&
                        File.Exists(Path.Combine(selected, "War3.exe")), "restoration completes for idle selected game while another folder has War3");
                }
            }
            finally { Stop(live); }
        }

        File.Copy(executable, Path.Combine(selected, "War3.exe"), overwrite: true);
        foreach (string relative in new[] { "War3.exe", "WorldEdit.exe", "魔獸啟動器.exe", "war3launch/bin/YDWEConfig.exe" })
        {
            string path = Path.GetFullPath(Path.Combine(selected, relative));
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            if (!path.Equals(Path.Combine(selected, "War3.exe"))) File.Copy(executable, path, overwrite: true);
            using var live = Start(path, "wait");
            try
            {
                _ = live.SafeHandle;
                check(!CanProceed(selected, out string? error) && error != null &&
                    error.Contains($"PID {live.Id}") && error.Contains(path),
                    "live process inside selected game blocks with its actual PID and executable path");
                int backupsBefore = Directory.Exists(Path.Combine(selected, "Backups")) ?
                    Directory.GetDirectories(Path.Combine(selected, "Backups")).Length : 0;
                bool blocked = false;
                File.WriteAllText(Path.Combine(selected, "SodaFat.mix"), "must stay");
                try { RestorationService.Restore(selected, true); }
                catch (InvalidOperationException ex) { blocked = ex.Message.Contains($"PID {live.Id}"); }
                int backupsAfter = Directory.Exists(Path.Combine(selected, "Backups")) ?
                    Directory.GetDirectories(Path.Combine(selected, "Backups")).Length : 0;
                check(blocked && backupsBefore == backupsAfter && File.ReadAllText(Path.Combine(selected, "SodaFat.mix")) == "must stay",
                    "restoration service rejects active game before creating a backup or moving files");
            }
            finally { Stop(live); }
            check(CanProceed(selected, out _), "process exit immediately permits another restoration attempt");
        }
        // The folder-prefix case is not containment (game vs game2).
        string similar = selected + "2";
        Directory.CreateDirectory(similar);
        File.Copy(executable, Path.Combine(similar, "War3.exe"));
        using (var live = Start(Path.Combine(similar, "War3.exe"), "wait"))
        {
            try { check(CanProceed(selected, out _), "sibling folder sharing the selected directory prefix is unrelated"); }
            finally { Stop(live); }
        }
        // A 32-bit installer must also query a 64-bit candidate without MainModule.
        string x64 = Path.Combine(selected, "World Editor.exe");
        using (var compile = Start(compiler, "/nologo", "/target:winexe", "/platform:x64", "/out:" + x64, source))
            if (!compile.WaitForExit(10000) || compile.ExitCode != 0) throw new InvalidOperationException("x64 fixture compiler failed.");
        using (var live = Start(x64, "wait"))
        {
            try { check(!CanProceed(selected, out string? error) && error != null && error.Contains(x64),
                "native image query identifies a 64-bit editor candidate"); }
            finally { Stop(live); }
        }
        // Elevated ProgramData runtime cache processes must also be detected by GameProcessGuard.
        string fakeProgramData = Path.Combine(root, "fake-programdata");
        string? elevatedRuntimeDir = LegacyMemoryOptimizationMigration.GetProtectedElevatedRuntimeDirectory(selected, fakeProgramData);
        string elevatedYdwe = Path.Combine(elevatedRuntimeDir!, "bin", "YDWEConfig.exe");
        Directory.CreateDirectory(Path.GetDirectoryName(elevatedYdwe)!);
        File.Copy(executable, elevatedYdwe, overwrite: true);
        using (var elevatedLive = Start(elevatedYdwe, "wait"))
        {
            try
            {
                var found = GameProcessGuard.FindRunning(selected, fakeProgramData);
                var inspected = GameProcessGuard.InspectCandidate(elevatedLive.Id, selected, fakeProgramData);
                check(found != null && found.Id == elevatedLive.Id &&
                      inspected != null && inspected.Id == elevatedLive.Id,
                    "GameProcessGuard detects running runtime processes under ProgramData protected elevated cache");
            }
            finally { Stop(elevatedLive); }
        }

        foreach (string relative in new[] { "Maps/player.w3x", "Save/player.w3z", "Replay/player.w3g" })
        {
            string path = Path.Combine(selected, relative);
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            File.WriteAllText(path, "player data");
        }
        string finalBackup = RestorationService.Restore(selected, true);
        check(File.ReadAllText(Path.Combine(finalBackup, "SodaFat.mix")) == "must stay" &&
            new[] { "Maps/player.w3x", "Save/player.w3z", "Replay/player.w3g" }.All(p =>
                File.ReadAllText(Path.Combine(selected, p)) == "player data"),
            "restoration after process exit backs up add-ons and preserves maps saves and replays");
    }

    private static bool CanProceed(string game, out string? error)
    {
        try { PathGuard.EnsureGameNotRunning(game); error = null; return true; }
        catch (InvalidOperationException ex) { error = ex.Message; return false; }
    }

    private static Process Start(string executable, params string[] args)
    {
        var info = new ProcessStartInfo(executable) { UseShellExecute = false, CreateNoWindow = true, WindowStyle = ProcessWindowStyle.Hidden };
        foreach (string argument in args) info.ArgumentList.Add(argument);
        return Process.Start(info) ?? throw new InvalidOperationException("Fixture could not start.");
    }

    private static void Stop(Process process)
    {
        if (!process.HasExited) process.Kill();
        if (!process.WaitForExit(5000)) throw new InvalidOperationException("Fixture could not stop.");
    }
}
