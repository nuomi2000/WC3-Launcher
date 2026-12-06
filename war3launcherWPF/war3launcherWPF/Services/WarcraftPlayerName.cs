using System.IO;
using System.Text;

namespace war3launcherWPF.Services;

internal static class WarcraftPlayerName
{
    internal static byte[] Encode(string? userName)
    {
        string name = ConfigValidator.NormalizePlayerName(userName);
        if (name.IndexOfAny(['\0', '\r', '\n']) >= 0)
            throw new InvalidDataException("玩家名稱不可包含換行或空字元。");
        try { return new UTF8Encoding(false, true).GetBytes(name + "\0"); }
        catch (EncoderFallbackException error)
        {
            throw new InvalidDataException("玩家名稱含無效的 Unicode 字元。", error);
        }
    }

    internal static void PrepareLaunch(IniSettingsFile config, string? userName)
    {
        _ = Encode(userName);
        // The bundled YDWEConfig writes nonempty overrides as UTF-8 REG_BINARY
        // without a terminator. Preserve the complete value written by us.
        config.Set("MapTest", "UserName", "");
    }
}
