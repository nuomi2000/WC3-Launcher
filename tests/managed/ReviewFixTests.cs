using System.IO;
using war3apienvWPF;
using war3launcherWPF.Services;
using war3launcherWPF.Utils;

// Regression tests for the 2026-09-28 code-review fixes.
internal static class ReviewFixTests
{
    private sealed class NullLogger : war3launcherWPF.Services.Interfaces.ILogger
    {
        public void LogInformation(string message) { }
        public void LogWarning(string message) { }
        public void LogError(string message, Exception? exception = null) { }
        public void LogDebug(string message) { }
    }

    public static void Run(string fixture, Action<bool, string> check)
    {
        // RestoreConfig writes UTF-8 without BOM so "[FeatureToggle]" stays the first INI section.
        string root = Path.Combine(fixture, "restore-bom");
        Directory.CreateDirectory(root);
        new WarcraftService(new NullLogger()).RestoreConfigAsync(root).GetAwaiter().GetResult();
        byte[] ever = File.ReadAllBytes(Path.Combine(root, war3launcherWPF.Constants.AppConstants.EverConfigPath));
        byte[] plugin = File.ReadAllBytes(Path.Combine(root, @"war3launch\plugin\warcraft3\config.cfg"));
        check(ever.Length > 0 && ever[0] == (byte)'[' && plugin[0] == (byte)'[', "restored INI files have no UTF-8 BOM");
        check(Directory.GetFiles(root, "*.tmp", SearchOption.AllDirectories).Length == 0, "restored INI files leave no temporary files");
        // Reset defaults must match the EverConfig.cfg shipped in the package.
        string? shipped = null;
        for (var dir = new DirectoryInfo(AppContext.BaseDirectory); dir != null && shipped == null; dir = dir.Parent)
        {
            string candidate = Path.Combine(dir.FullName, "FULLPACK", war3launcherWPF.Constants.AppConstants.EverConfigPath);
            if (File.Exists(candidate)) shipped = candidate;
        }
        static string Normalize(string text) => text.TrimStart('\uFEFF').Replace("\r\n", "\n").TrimEnd();
        string everText = Normalize(System.Text.Encoding.UTF8.GetString(ever));
        string pluginText = Normalize(System.Text.Encoding.UTF8.GetString(plugin));
        if (shipped != null)
        {
            check(Normalize(File.ReadAllText(shipped)) == everText,
                "reset EverConfig defaults match the packaged FULLPACK EverConfig.cfg");
        }
        else
        {
            check(everText == Normalize(WarcraftService.DefaultEverConfig) &&
                  everText.Contains("[FeatureToggle]", StringComparison.Ordinal) &&
                  everText.Contains("[MapSave]", StringComparison.Ordinal),
                "reset EverConfig defaults match WarcraftService.DefaultEverConfig");
        }

        // Same guarantee for the plugin config: the code constant and the FULLPACK template must not drift.
        string? shippedPlugin = null;
        for (var dir = new DirectoryInfo(AppContext.BaseDirectory); dir != null && shippedPlugin == null; dir = dir.Parent)
        {
            string candidate = Path.Combine(dir.FullName, "FULLPACK", @"war3launch\plugin\warcraft3\config.cfg");
            if (File.Exists(candidate)) shippedPlugin = candidate;
        }
        if (shippedPlugin != null)
        {
            check(Normalize(File.ReadAllText(shippedPlugin)) == pluginText,
                "reset plugin config defaults match the packaged FULLPACK config.cfg");
        }
        else
        {
            check(pluginText == Normalize(WarcraftService.DefaultPluginConfig) &&
                  pluginText.Contains("[Enable]", StringComparison.Ordinal) &&
                  pluginText.Contains("kkapi.dll = 1", StringComparison.Ordinal),
                "reset plugin config defaults match WarcraftService.DefaultPluginConfig");
        }

        // Legacy backups are moved even when the install path itself contains "Backups".
        string install = Path.Combine(fixture, "Backups-install");
        Directory.CreateDirectory(install);
        File.WriteAllText(Path.Combine(install, "config.json.backup.1"), "old");
        BackupManager.MoveExistingBackups(Path.Combine(install, "config.json"));
        check(File.Exists(Path.Combine(install, "Backups", "config.json.backup.1")), "legacy backups move when install path contains Backups");

        // Rotation uses the timestamp in the name, not file creation time; legacy files are rotated too.
        string backups = Path.Combine(install, "Backups");
        for (int i = 0; i < 12; i++)
        {
            string file = Path.Combine(backups, $"config.backup.20260101_0000{i:00}_0000000.{i:x32}.json");
            File.WriteAllText(file, i.ToString());
            File.SetCreationTime(file, DateTime.Now.AddDays(-i)); // Newest name gets the oldest creation time.
        }
        for (int i = 0; i < 12; i++) File.WriteAllText(Path.Combine(backups, $"config.json.backup.20200101_0000{i:00}"), "old");
        BackupManager.CleanupOldBackups(backups, 10);
        var kept = Directory.GetFiles(backups, "config.backup.*.json").Select(Path.GetFileName).ToArray();
        check(kept.Length == 10 && kept.Any(n => n!.Contains("_000011_")) && !kept.Any(n => n!.Contains("_000000_")),
            "backup rotation keeps the newest names regardless of creation time");
        check(Directory.GetFiles(backups, "config.json.backup.*").Length == 1 && File.Exists(Path.Combine(backups,"config.json.backup.1")), "legacy dated backups share the new-format limit while the unknown migrated name is preserved");

        // Shared path containment rules.
        check(PathGuard.IsWithin(@"C:\Game\Maps", @"C:\Game\") && PathGuard.IsWithin(@"c:\game", @"C:\Game") &&
            !PathGuard.IsWithin(@"C:\Game2", @"C:\Game") && PathGuard.IsWithin(@"D:\x", @"D:\"),
            "path guard handles trailing separators, case and sibling prefixes");
        check(PathGuard.Overlaps(@"C:\Pack", @"C:\Pack\Game") && !PathGuard.Overlaps(@"C:\Pack", @"C:\Game"), "path guard detects overlap");
    }
}
