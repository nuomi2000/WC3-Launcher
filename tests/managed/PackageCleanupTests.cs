using System.Diagnostics;
using System.IO;
using System.Security.Cryptography;
using System.Text.Json;
using war3apienvWPF;

internal static class PackageCleanupTests
{
    public static void Run(string fixture, Action<bool, string> check)
    {
        bool Rejects(Action action) { try { action(); return false; } catch { return true; } }
        string package = Path.Combine(fixture, "cleanup package ' $test [1]");
        string game = Path.Combine(fixture, "installed game");
        Directory.CreateDirectory(package); Directory.CreateDirectory(game);
        File.WriteAllText(Path.Combine(game, "War3.exe"), "game");
        File.WriteAllText(Path.Combine(game, "魔獸啟動器.exe"), "installed");
        check(Rejects(() => PackageCleanup.ValidateRoots(package, package)) && Rejects(() => PackageCleanup.ValidateRoots(package, Path.Combine(package, "game"))) && Rejects(() => PackageCleanup.ValidateRoots(game, fixture)), "cleanup rejects equal and overlapping roots");
        check(Rejects(() => PackageCleanup.ResolveFile(package, "..\\outside.txt")) && Rejects(() => PackageCleanup.ResolveFile(package, "C:\\outside.txt")) && Rejects(() => PackageCleanup.ResolveFile(package, "root\\file:stream")), "cleanup rejects traversal absolute paths and alternate streams");
        check(Rejects(() => PackageCleanup.ResolveFile(package, "notes.txt")), "cleanup rejects unrelated top-level files");
        check(Rejects(() => PackageCleanup.Prepare(package, game)), "cleanup without manifest preserves package");
        var files = new List<CleanupFile>();
        string[] addedArtifacts = ["HOT-SETTINGS.md", "MAP-EDITOR.md", "NATIVE-SOURCE.md", "PLATFORM-PLAYER-NAME.md", "SodaFat-source.zip"];
        foreach (string relative in new[] { "API環境安裝.exe", "root/魔獸啟動器.exe", "Mods/modified.dll", "Mods/[literal] ' $test.dll", "Fonts/old.txt" }.Concat(addedArtifacts))
        {
            string target = Path.Combine(package, relative);
            Directory.CreateDirectory(Path.GetDirectoryName(target)!);
            File.WriteAllText(target, "original payload");
            files.Add(new(relative, new FileInfo(target).Length, Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(target)))));
        }
        string manifest = Path.Combine(package, "manifest.json");
        File.WriteAllText(manifest, JsonSerializer.Serialize(files));
        File.WriteAllText(Path.Combine(package, "personal.txt"), "keep user file");
        File.WriteAllText(Path.Combine(package, "Mods", "personal.dll"), "keep extra mod");
        File.WriteAllText(Path.Combine(package, "Fonts", "old.txt"), "modified before prompt");
        using (var locked = new FileStream(Path.Combine(package, "API環境安裝.exe"), FileMode.Open, FileAccess.Read, FileShare.None))
            check(!Rejects(() => PackageCleanup.Prepare(package, game)), "cleanup preparation never reads payload contents before consent");
        var plan = PackageCleanup.Prepare(package, game);
        check(plan.Files.Length == 11 && plan.Files.Any(f => f.Path == "Fonts/old.txt"), "cleanup prepares manifest candidates without scanning payload contents");
        File.WriteAllText(Path.Combine(package, "Mods", "modified.dll"), "modified payload");
        string report = Path.Combine(fixture, "cleanup report");
        var start = PackageCleanup.CreateStartInfo(plan, 0, 0, report);
        check(start.CreateNoWindow && start.WindowStyle == ProcessWindowStyle.Hidden && start.ArgumentList.Contains("-EncodedCommand"), "cleanup helper runs hidden with separately encoded paths");
        using (var process = Process.Start(start)!)
        {
            if (!process.WaitForExit(15000)) { process.Kill(); throw new Exception("Cleanup fixture timed out."); }
            check(process.ExitCode == 0, "cleanup helper exits successfully in disposable fixture");
        }
        string log = File.Exists(Path.Combine(report, "result.txt")) ? File.ReadAllText(Path.Combine(report, "result.txt")) : "missing report";
        check(!File.Exists(Path.Combine(package, "API環境安裝.exe")) && !File.Exists(Path.Combine(package, "root", "魔獸啟動器.exe")) && !File.Exists(Path.Combine(package, "Mods", "[literal] ' $test.dll")), "cleanup deletes only listed unchanged files with literal paths: " + (log.Contains("Cleanup finished") ? "completed" : log));
        check(File.Exists(Path.Combine(package, "personal.txt")) && File.Exists(Path.Combine(package, "Mods", "personal.dll")) && File.Exists(Path.Combine(package, "Mods", "modified.dll")) && File.Exists(Path.Combine(package, "Fonts", "old.txt")), "cleanup preserves extra files and changes before or after consent");
        check(File.ReadAllText(Path.Combine(game, "War3.exe")) == "game" && File.ReadAllText(Path.Combine(game, "魔獸啟動器.exe")) == "installed", "cleanup leaves installed game intact");
        check(addedArtifacts.All(name => !File.Exists(Path.Combine(package, name))), "F5 cleanup helper deletes unchanged documents and source ZIP from current packages");
        check(Directory.Exists(package) && !Directory.Exists(Path.Combine(package, "root")) && File.Exists(Path.Combine(report, "result.txt")), "cleanup removes only empty payload folders and leaves a report");
        string minimal = Path.Combine(fixture, "minimal-package");
        var minimalFiles = new List<CleanupFile>();
        foreach (string relative in new[] { "API環境安裝.exe", "root/魔獸啟動器.exe", "root/SodaFat.mix", "安裝說明.txt" }) { string target = Path.Combine(minimal, relative); Directory.CreateDirectory(Path.GetDirectoryName(target)!); File.WriteAllText(target, "payload"); minimalFiles.Add(new(relative, new FileInfo(target).Length, Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(target))))); }
        Directory.CreateDirectory(Path.Combine(minimal, "resource"));
        File.WriteAllText(Path.Combine(minimal, "resource", "manifest.json"), JsonSerializer.Serialize(minimalFiles));
        var minimalPlan = PackageCleanup.Prepare(minimal, game);
        check(minimalPlan.Files.Length == 5 && minimalPlan.Files.Any(f => f.Path == "resource/manifest.json"), "minimal package cleanup resolves resource/manifest.json without top-level developer docs");
    }
}
