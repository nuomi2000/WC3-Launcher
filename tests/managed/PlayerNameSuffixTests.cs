using System.IO;
using System.Runtime.InteropServices;
using System.Security.Principal;
using System.Text;
using Microsoft.Win32;
using Microsoft.Win32.SafeHandles;
using war3launcherWPF.Constants;
using war3launcherWPF.Services;
using war3launcherWPF.Services.Interfaces;

internal static class PlayerNameSuffixTests
{
    public static void Run(string fixture, Action<bool, string> check)
    {
        string root = Path.Combine(fixture, "player-name-suffix");
        string iniPath = Path.Combine(root, AppConstants.EverConfigPath);
        Directory.CreateDirectory(Path.GetDirectoryName(iniPath)!);
        string registryPath = @"Software\WC3-RegressionTests\" + Guid.NewGuid().ToString("N");
        try
        {
            var service = new WarcraftService(new NullLogger(), registryPath);
            using (var legacy = Registry.CurrentUser.CreateSubKey(registryPath + @"\String"))
                legacy.SetValue("userlocal", "舊版玩家名稱", RegistryValueKind.String);
            // Keep a stale name and a comment to catch incomplete migration/clearing.
            File.WriteAllText(iniPath, "[MapTest]\nUserName = PreviousLongName ; keep comment\nLaunchRenderingEngine = OpenGL\n");
            foreach (string input in new[] { "Player-123", "玩家 測試", "短名", "A", "", "   ", "填入ID", "玩家🙂", "Team ;User", "Name #1", " 玩家 " })
            {
                string expected = ConfigValidator.NormalizePlayerName(input);
                service.UpdateEverConfigAsync(root, AppConstants.CompatibilityMode, input).GetAwaiter().GetResult();
                service.UpdateRegistryAsync(root, input).GetAwaiter().GetResult();
                using var key = Registry.CurrentUser.OpenSubKey(registryPath + @"\String", writable: true)!;
                ReplayYdweNameWrite(iniPath, key);
                string actual = ReadNativeName(key, 0x58);
                check(actual == expected, $"native player name has no suffix: expected [{expected}], actual [{Short(actual)}]");
                check(ReadNativeName(key, 0x51) == expected, "name does not depend on old contents of the read buffer");
                var bytes = key.GetValue("userlocal") as byte[];
                check(bytes != null && bytes.SequenceEqual(Encoding.UTF8.GetBytes(expected + "\0")),
                    "registry contains exactly the UTF-8 player name and one terminator");
            }

            byte[] savedIni = File.ReadAllBytes(iniPath);
            using var savedKey = Registry.CurrentUser.OpenSubKey(registryPath + @"\String")!;
            byte[] savedName = (byte[])savedKey.GetValue("userlocal")!;
            foreach (string invalid in new[] { "Name\0Suffix", "Name\nSuffix", "Name\rSuffix", "Name\uD800" })
            {
                bool rejectedIni = false, rejectedRegistry = false;
                try { service.UpdateEverConfigAsync(root, AppConstants.StableMode, invalid).GetAwaiter().GetResult(); }
                catch (Exception error) when (error is InvalidDataException or EncoderFallbackException) { rejectedIni = true; }
                try { service.UpdateRegistryAsync(root, invalid).GetAwaiter().GetResult(); }
                catch (Exception error) when (error is InvalidDataException or EncoderFallbackException) { rejectedRegistry = true; }
                check(rejectedIni && rejectedRegistry && File.ReadAllBytes(iniPath).SequenceEqual(savedIni) &&
                    ((byte[])savedKey.GetValue("userlocal")!).SequenceEqual(savedName), "invalid name cannot partly replace committed launch settings");
            }

            using var identity = WindowsIdentity.GetCurrent(TokenAccessLevels.Query | TokenAccessLevels.Duplicate);
            bool impersonated = false;
            ProcessService.PrepareLaunch(identity.AccessToken, () =>
            {
                using var current = WindowsIdentity.GetCurrent();
                impersonated = current.ImpersonationLevel != TokenImpersonationLevel.None;
                service.UpdateRegistryAsync(root, "一般權限玩家").GetAwaiter().GetResult();
            });
            check(impersonated && ReadNativeName(savedKey, 0x58) == "一般權限玩家", "asynchronous registry preparation works under the launch user's token");
            bool preparationFailed = false;
            try { ProcessService.PrepareLaunch(identity.AccessToken, () => throw new IOException("fixture")); }
            catch (IOException) { preparationFailed = true; }
            using var restored = WindowsIdentity.GetCurrent();
            check(preparationFailed && restored.ImpersonationLevel == TokenImpersonationLevel.None,
                "failed user preparation propagates and restores the original identity");
        }
        finally { Registry.CurrentUser.DeleteSubKeyTree(registryPath, false); }
    }

    // Read-only analysis of the pinned YDWEConfig.exe (992ccd99...) identified:
    // 0x40A36B skips an empty UserName; 0x40A4E3 uses string.size(), not size()+1;
    // 0x40A5E4/0x40A5F1 writes those raw bytes as REG_BINARY via RegSetValueExA.
    // Replay that boundary only. Never run YDWE, the game, or vendor DllMain in tests.
    internal static void ReplayYdweNameWrite(string iniPath, RegistryKey key)
    {
        string name = IniSettingsFile.Read(iniPath).Get("MapTest", "UserName") ?? "";
        if (name.Length == 0) return;
        byte[] data = Encoding.UTF8.GetBytes(name);
        int result = RegSetValueExA(key.Handle, "userlocal", 0, 3, data, (uint)data.Length);
        if (result != 0) throw new System.ComponentModel.Win32Exception(result);
    }

    // Exercise the actual Win32 ANSI read with a nonzero scratch buffer. This
    // models a C-string consumer without assuming freshly zeroed stack memory.
    internal static string ReadNativeName(RegistryKey key, byte filler)
    {
        byte[] data = Enumerable.Repeat(filler, 4096).ToArray();
        data[^1] = 0;
        uint length = (uint)data.Length;
        int result = RegQueryValueExA(key.Handle, "userlocal", 0, out _, data, ref length);
        if (result != 0) throw new System.ComponentModel.Win32Exception(result);
        return Encoding.UTF8.GetString(data, 0, Array.IndexOf(data, (byte)0));
    }

    private static string Short(string value) => value.Length <= 80 ? value : value[..80] + "…";
    [DllImport("advapi32.dll", ExactSpelling = true, CharSet = CharSet.Ansi)]
    private static extern int RegSetValueExA(SafeRegistryHandle key, string name, uint reserved, uint type, byte[] data, uint length);
    [DllImport("advapi32.dll", ExactSpelling = true, CharSet = CharSet.Ansi)]
    private static extern int RegQueryValueExA(SafeRegistryHandle key, string name, nint reserved, out uint type, [Out] byte[] data, ref uint length);

    private sealed class NullLogger : ILogger
    {
        public void LogInformation(string message) { }
        public void LogWarning(string message) { }
        public void LogError(string message, Exception? exception = null) { }
        public void LogDebug(string message) { }
    }
}
