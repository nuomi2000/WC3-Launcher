using System;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;

namespace SharedUI;

internal static class RuntimePathHash
{
    internal static readonly Encoding Utf8NoBom = new UTF8Encoding(encoderShouldEmitUTF8Identifier: false);

    internal const string LauncherDefaultEverConfig =
        "[FeatureToggle]\nEnableManualNewId = 0\nEnableShowInternalAttributeId = 0\nEnableTriggerCopyEncodingAutoConversion = 1\n" +
        "[Font]\nFontEnable = 0\nFontName = \nFontSize = 12\n[HostTest]\nOption = 0\n[MapSave]\nOption = 0\n" +
        "[MapTest]\nEnableHost = 0\nEnableMapSlk = 0\nEnableMlScript = 0\nLaunchDisableSecurityAccess = 0\nLaunchFastLoad = 0\n" +
        "LaunchFixedRatioWindowed = 0\nLaunchFullWindowed = 1\nLaunchLockingMouse = 1\nLaunchRenderingEngine = OpenGL\n" +
        "LaunchWideScreenSupport = 1\nLaunchWindowed = 1\nMlScriptFolder =  \nUserName = \nVirtualMpq =  \n" +
        "[PJass]\nOption = 0\n[ScriptCompiler]\nEnableCJass = 0\nEnableJassHelper = 1\nEnableJassHelperDebug = 0\n" +
        "EnableJassHelperOptimization = 0\nEnableJassHelperScriptOnly = 0\n[ScriptInjection]\nOption = 0\n" +
        "[ThirdPartyPlugin]\nEnableDarkMode = 0\nEnableDotNetSupport = 0\nEnableMapHelper = 0\nEnableTesh = 1\nEnableYDTrigger = 1\n" +
        "[War3Patch]\nOption = 0";

    internal const string NativeDefaultEverConfig =
        "[MapTest]\nLaunchRenderingEngine = Direct3D 8\nLaunchWindowed = 1\nLaunchFullWindowed = 0\n" +
        "LaunchWideScreenSupport = 1\nLaunchLockingMouse = 0\nLaunchFixedRatioWindowed = 0\nLaunchDisableSecurityAccess = 1";

    internal const string LauncherDefaultPluginConfig =
        "[Enable]\nkkapi.dll = 1\nkkapi_local_plugin.dll = 1\nyd_jass_api.dll = 1\nyd_jass_debug.dll = 0\n" +
        "yd_leak_monitor.dll = 1\nyd_lua_engine.dll = 1\nyd_mutil_warcraft3.dll = 1\nyd_size_limit.dll = 1\nyd_virtual_mpq.dll = 1";

    internal const string NativeDefaultPluginConfig =
        "[Enable]\nyd_jass_api.dll = 1\nyd_jass_debug.dll = 0\nyd_lua_engine.dll = 1\nkkapi.dll = 1\nkkapi_local_plugin.dll = 1";

    internal const string EmbeddedDefaultPluginConfig =
        "[Enable]\r\n" +
        "yd_jass_api.dll = 1\r\n" +
        "yd_jass_debug.dll = 0\r\n" +
        "yd_lua_engine.dll = 1\r\n" +
        "kkapi.dll = 1\r\n" +
        "kkapi_local_plugin.dll = 1\r\n";

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)]
    private static extern int LCMapStringEx(
        string lpLocaleName,
        uint dwMapFlags,
        string lpSrcStr,
        int cchSrc,
        char[]? lpDestStr,
        int cchDest,
        IntPtr lpVersionInformation,
        IntPtr lpReserved,
        IntPtr sortHandle);

    internal static string Win32LowerInvariant(string input)
    {
        if (string.IsNullOrEmpty(input)) return input;
        const uint LCMAP_LOWERCASE = 0x00000100;
        int needed = LCMapStringEx("", LCMAP_LOWERCASE, input, input.Length, null, 0, IntPtr.Zero, IntPtr.Zero, IntPtr.Zero);
        if (needed > 0)
        {
            char[] buf = new char[needed];
            int written = LCMapStringEx("", LCMAP_LOWERCASE, input, input.Length, buf, needed, IntPtr.Zero, IntPtr.Zero, IntPtr.Zero);
            if (written > 0) return new string(buf, 0, written);
        }
        return input.ToLowerInvariant();
    }

    internal static bool IsAsciiDriveLetter(char ch) =>
        (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z');

    internal static bool HasExtendedDevicePrefix(string path) =>
        path.Length >= 4 &&
        path[0] == '\\' && path[1] == '\\' &&
        (path[2] == '?' || path[2] == '.') &&
        (path[3] == '\\' || path[3] == '/');

    internal static string StripExtendedDevicePrefix(string path)
    {
        if (string.IsNullOrEmpty(path) || !HasExtendedDevicePrefix(path))
            return path;
        if (path.Length >= 8 &&
            (path[4] == 'U' || path[4] == 'u') &&
            (path[5] == 'N' || path[5] == 'n') &&
            (path[6] == 'C' || path[6] == 'c') &&
            (path[7] == '\\' || path[7] == '/'))
        {
            return @"\\" + path[8..];
        }
        if (path.Length >= 6 && IsAsciiDriveLetter(path[4]) && path[5] == ':')
        {
            return path[4..];
        }
        return path;
    }

    private static string NormalizeDriveRootPath(string path)
    {
        if (path.Length == 2 && IsAsciiDriveLetter(path[0]) && path[1] == ':')
            return path + "\\";
        if (path.Length == 6 && HasExtendedDevicePrefix(path) && IsAsciiDriveLetter(path[4]) && path[5] == ':')
            return path + "\\";
        return path;
    }

    private static bool IsDriveRootWithSlash(string path) =>
        (path.Length == 3 && IsAsciiDriveLetter(path[0]) && path[1] == ':' && (path[2] == '\\' || path[2] == '/')) ||
        (path.Length == 7 && HasExtendedDevicePrefix(path) && IsAsciiDriveLetter(path[4]) && path[5] == ':' && (path[6] == '\\' || path[6] == '/'));

    internal static string NormalizeGameBasePath(string basePath)
    {
        string normalized = NormalizeDriveRootPath(StripExtendedDevicePrefix(basePath.Trim()));
        normalized = Path.GetFullPath(normalized);
        normalized = NormalizeDriveRootPath(StripExtendedDevicePrefix(normalized)).Replace('/', '\\');
        while (!IsDriveRootWithSlash(normalized) && normalized.Length > 3 && normalized.EndsWith('\\'))
            normalized = normalized[..^1];
        return normalized;
    }

    internal static string ComputeFolderHash(string basePath)
    {
        string normalized = Win32LowerInvariant(NormalizeGameBasePath(basePath));
        ulong hash = 14695981039346656037UL;
        foreach (byte b in Encoding.UTF8.GetBytes(normalized))
        {
            hash ^= b;
            hash *= 1099511628211UL;
        }
        return hash.ToString("x16");
    }

    internal static string GetRuntimeDirectory(string basePath, string? localAppDataOverride = null)
    {
        string localAppData = !string.IsNullOrWhiteSpace(localAppDataOverride)
            ? localAppDataOverride
            : Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
        if (string.IsNullOrWhiteSpace(localAppData))
            localAppData = Path.GetTempPath();
        return Path.Combine(localAppData, "WC3", "SodaFat", "Runtime", ComputeFolderHash(basePath));
    }

    internal static string? GetProtectedElevatedRuntimeDirectory(string basePath, string? programDataOverride = null)
    {
        string programData = !string.IsNullOrWhiteSpace(programDataOverride)
            ? programDataOverride
            : Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData);
        if (string.IsNullOrWhiteSpace(programData))
            return null;
        return GetRuntimeDirectory(basePath, programData);
    }

    internal static string NormalizeIniTemplate(string text) =>
        text.Replace("\r\n", "\n", StringComparison.Ordinal).TrimEnd('\n');

    internal static bool FileMatchesDefaultConfigTemplate(
        string path,
        bool isEverConfig,
        string? extraEverTemplate = null,
        string? extraPluginTemplate = null)
    {
        try
        {
            var info = new FileInfo(path);
            if (!info.Exists || (info.Attributes & FileAttributes.ReparsePoint) != 0 || info.Length <= 0 || info.Length > 4096)
                return false;
            string actual = NormalizeIniTemplate(Utf8NoBom.GetString(File.ReadAllBytes(path)));
            if (isEverConfig)
            {
                return actual == NormalizeIniTemplate(LauncherDefaultEverConfig) ||
                       actual == NormalizeIniTemplate(NativeDefaultEverConfig) ||
                       (extraEverTemplate != null && actual == NormalizeIniTemplate(extraEverTemplate));
            }
            return actual == NormalizeIniTemplate(LauncherDefaultPluginConfig) ||
                   actual == NormalizeIniTemplate(NativeDefaultPluginConfig) ||
                   actual == NormalizeIniTemplate(EmbeddedDefaultPluginConfig) ||
                   (extraPluginTemplate != null && actual == NormalizeIniTemplate(extraPluginTemplate));
        }
        catch
        {
            return false;
        }
    }
}
