using Microsoft.Win32;

namespace war3apienvWPF;

public static class GameInstallationRegistry
{
    public static void Apply(string installPath, string registryPath = @"Software\Blizzard Entertainment\Warcraft III")
    {
        using var key = Registry.CurrentUser.CreateSubKey(registryPath, true);
        key.SetValue("InstallPath", installPath, RegistryValueKind.String);
        // Enable Allow Local Files so Warcraft III can load local font and UI overrides.
        key.SetValue("Allow Local Files", 1, RegistryValueKind.DWord);
    }
}
