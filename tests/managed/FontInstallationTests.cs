using System.IO;
using System.Security.Cryptography;
using Microsoft.Win32;
using war3apienvWPF;
using war3launcherWPF.Services;
using war3launcherWPF.Services.Interfaces;

internal static class FontInstallationTests
{
    public static void Run(string fixture, Action<bool, string> check)
    {
        string root = Path.Combine(fixture, "本地字體安裝");
        string payload = Path.Combine(root, "舊安裝包", "root");
        string game = Path.Combine(root, "魔獸遊戲");
        string fontSource = Path.Combine(root, "萬國碼.ttf");
        Directory.CreateDirectory(payload);
        Directory.CreateDirectory(game);
        File.WriteAllText(Path.Combine(payload, "war3patch.MPQ"), "old font-modified archive");
        File.WriteAllText(Path.Combine(payload, "魔獸啟動器.exe"), "new launcher");
        File.WriteAllText(Path.Combine(payload, "SodaFat.mix"), "new built-in features");
        string patch = Path.Combine(game, "War3Patch.mpq");
        File.WriteAllText(patch, "player's original patch must survive installation");
        byte[] patchHash = SHA256.HashData(File.ReadAllBytes(patch));
        byte[] font = Enumerable.Range(0, 8192).Select(index => (byte)(index % 251)).ToArray();
        File.WriteAllBytes(fontSource, font);
        string[] aliases = ["dffn_b31.ttf", "DFHeiMd.ttf", "dfst-m3u.ttf", "FRIZQT__.TTF", "NIM_____.ttf", "tt5500m_.ttf"];

        FileCopyService.CopyCoreFilesAsync(payload, game).GetAwaiter().GetResult();
        check(SHA256.HashData(File.ReadAllBytes(patch)).SequenceEqual(patchHash),
            "upgrading from an older font package preserves the player's patch byte for byte");
        check(File.ReadAllText(Path.Combine(game, "魔獸啟動器.exe")) == "new launcher" &&
            File.ReadAllText(Path.Combine(game, "SodaFat.mix")) == "new built-in features",
            "preserving the patch still installs the launcher and built-in features");
        string fonts = Path.Combine(game, "Fonts");
        FileCopyService.CopyFontFilesAsync(fontSource, fonts).GetAwaiter().GetResult();
        check(aliases.All(alias => File.ReadAllBytes(Path.Combine(fonts, alias)).SequenceEqual(font)),
            "installer writes the same font to all six aliases used by unifont_v2");
        check(SHA256.HashData(File.ReadAllBytes(patch)).SequenceEqual(patchHash),
            "installing local font aliases never modifies the game patch");

        string noPatch = Path.Combine(root, "沒有補丁的遊戲");
        FileCopyService.CopyCoreFilesAsync(payload, noPatch).GetAwaiter().GetResult();
        check(!File.Exists(Path.Combine(noPatch, "War3Patch.mpq")) && File.Exists(Path.Combine(noPatch, "SodaFat.mix")),
            "an older payload cannot insert its font-modified patch when the target has none");
        File.Delete(Path.Combine(payload, "war3patch.MPQ"));
        FileCopyService.CopyCoreFilesAsync(payload, game).GetAwaiter().GetResult();
        check(SHA256.HashData(File.ReadAllBytes(patch)).SequenceEqual(patchHash),
            "new payloads without a patch install successfully and preserve the existing archive");

        string registryPath = @"Software\WC3-RegressionTests\FontInstallation-" + Guid.NewGuid().ToString("N");
        try
        {
            using (var oldKey = Registry.CurrentUser.CreateSubKey(registryPath, true))
            {
                oldKey.SetValue("Allow Local Files", 0, RegistryValueKind.DWord);
                oldKey.SetValue("OtherOption", 42, RegistryValueKind.DWord);
                using var player = oldKey.CreateSubKey("String", true);
                player.SetValue("userlocal", "既有玩家", RegistryValueKind.String);
            }
            GameInstallationRegistry.Apply(game, registryPath);
            using (var installedKey = Registry.CurrentUser.OpenSubKey(registryPath)!)
            {
                check(installedKey.GetValue("Allow Local Files") is int enabled && enabled == 1 &&
                    installedKey.GetValueKind("Allow Local Files") == RegistryValueKind.DWord,
                    "installation enables local files with the exact DWORD used by unifont_v2");
                check(installedKey.GetValue("InstallPath") as string == game &&
                    installedKey.GetValueKind("InstallPath") == RegistryValueKind.String,
                    "installation retains the Unicode game location as REG_SZ");
                using var player = installedKey.OpenSubKey("String")!;
                check(installedKey.GetValue("OtherOption") is int option && option == 42 &&
                    player.GetValue("userlocal") as string == "既有玩家",
                    "font installation preserves unrelated registry values and the player's name");
            }

            var launcher = new WarcraftService(new NullLogger(), registryPath);
            using (var key = Registry.CurrentUser.OpenSubKey(registryPath, true)!)
                key.SetValue("Allow Local Files", 0, RegistryValueKind.DWord);
            launcher.UpdateRegistryAsync(game, "玩家測試").GetAwaiter().GetResult();
            using (var key = Registry.CurrentUser.OpenSubKey(registryPath)!)
                check(key.GetValue("Allow Local Files") is int disabled && disabled == 0,
                    "ordinary launch keeps an explicit advanced setting that disables local files");

            bool missingRejected = false;
            try { launcher.CopyFontFilesAsync(root, fonts, "missing.ttf").GetAwaiter().GetResult(); }
            catch (FileNotFoundException) { missingRejected = true; }
            using (var key = Registry.CurrentUser.OpenSubKey(registryPath)!)
                check(missingRejected && key.GetValue("Allow Local Files") is int disabled && disabled == 0 &&
                    aliases.All(alias => File.ReadAllBytes(Path.Combine(fonts, alias)).SequenceEqual(font)),
                    "a missing font fails without changing the installed fonts or enabling local files");

            launcher.CopyFontFilesAsync(root, fonts, Path.GetFileName(fontSource)).GetAwaiter().GetResult();
            using (var key = Registry.CurrentUser.OpenSubKey(registryPath)!)
                check(key.GetValue("Allow Local Files") is int enabled && enabled == 1 &&
                    key.GetValueKind("Allow Local Files") == RegistryValueKind.DWord,
                    "explicitly applying a launcher font enables local loading after copying succeeds");
            check(aliases.All(alias => File.ReadAllBytes(Path.Combine(fonts, alias)).SequenceEqual(font)) &&
                SHA256.HashData(File.ReadAllBytes(patch)).SequenceEqual(patchHash),
                "launcher font changes update six aliases while preserving the patch byte for byte");
        }
        finally { Registry.CurrentUser.DeleteSubKeyTree(registryPath, false); }
    }

    private sealed class NullLogger : ILogger
    {
        public void LogInformation(string message) { }
        public void LogWarning(string message) { }
        public void LogError(string message, Exception? exception = null) { }
        public void LogDebug(string message) { }
    }
}
