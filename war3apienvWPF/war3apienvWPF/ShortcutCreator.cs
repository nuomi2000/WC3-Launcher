using System.Runtime.InteropServices;
using System.Security.Cryptography;
using war3apienvWPF;
using WC3.SharedUI;
using static war3apienvWPF.ManifestFileMigrator;

public static class ShortcutCreator
{
    public static (string Target, string Icon) ReadShortcut(string path) => ShellLinkHelper.Read(path);

    public static void CreateShortcut(string shortcutPath, string targetPath, string description = "", string workingDirectory = "", string arguments = "")
    {
        string fullTarget = Path.GetFullPath(targetPath), fullShortcut = Path.GetFullPath(shortcutPath);
        PathGuard.RejectLinkedAncestors(fullTarget);
        RejectLinksInPath(fullTarget, "捷徑目標路徑不可為連結檔案。");
        RejectLinksInPath(fullShortcut, "捷徑路徑不可為連結檔案。", true);
        if (Path.GetDirectoryName(fullShortcut) is { Length: > 0 } shortcutDir) Directory.CreateDirectory(shortcutDir);
        RejectLinksInPath(fullShortcut, "捷徑路徑不可為連結檔案。", true);

        using var resource = typeof(ShortcutCreator).Assembly.GetManifestResourceStream("WC3.AppIcon.ico")
            ?? throw new IOException("找不到捷徑圖示資源。");
        using var buffer = new MemoryStream();
        resource.CopyTo(buffer);
        byte[] icon = buffer.ToArray();

        string iconDir = Path.Combine(Path.GetDirectoryName(fullTarget)!, "LauncherAssets");
        RejectLinksInPath(iconDir, "捷徑圖示目錄不可為連結資料夾。");
        Directory.CreateDirectory(iconDir);
        string iconPath = Path.Combine(iconDir, $"Launcher-{Convert.ToHexString(SHA256.HashData(icon))[..16]}.ico");
        RejectLinksInPath(iconPath, "捷徑圖示路徑不可為連結檔案。");
        if (!File.Exists(iconPath) || !File.ReadAllBytes(iconPath).AsSpan().SequenceEqual(icon))
        {
            ClearReadOnlyIfPresent(iconPath);
            File.WriteAllBytes(iconPath, icon);
        }

        ClearReadOnlyIfPresent(fullShortcut, true);
        ShellLinkHelper.Write(fullShortcut, fullTarget, description, string.IsNullOrEmpty(workingDirectory) ? "" : Path.GetFullPath(workingDirectory), arguments, iconPath);
        ShellLinkHelper.NotifyItemUpdated(fullShortcut);
    }

    internal static void RejectLinksInPath(string path, string message, bool allowCloudAncestors = false) =>
        RejectLinksInAncestors(path, _ => new IOException(message), allowCloudAncestors);

    internal static bool IsCloudSyncTag(uint reparseTag) =>
        (reparseTag & 0x20000000U) == 0 && (reparseTag & 0xFFFF0FFFU) == 0x9000001AU;

    internal static bool IsCloudSyncReparsePoint(string targetPath)
    {
        IntPtr handle = FindFirstFileW(Path.TrimEndingDirectorySeparator(targetPath), out WIN32_FIND_DATAW data);
        if (handle == new IntPtr(-1) || handle == IntPtr.Zero) return false;
        try { return (data.dwFileAttributes & 0x400U) != 0 && IsCloudSyncTag(data.dwReserved0); }
        finally { FindClose(handle); }
    }

    private static void ClearReadOnlyIfPresent(string path, bool allowCloudSync = false)
    {
        if (IsReparsePointEntry(path) && !(allowCloudSync && IsCloudSyncReparsePoint(path)))
            throw new IOException("目標路徑不可為連結檔案。");
        ClearReadOnlyIfExists(path);
    }

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct WIN32_FIND_DATAW
    {
        public uint dwFileAttributes, ftCreationTimeLow, ftCreationTimeHigh, ftLastAccessTimeLow, ftLastAccessTimeHigh,
            ftLastWriteTimeLow, ftLastWriteTimeHigh, nFileSizeHigh, nFileSizeLow, dwReserved0, dwReserved1;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 260)] public string cFileName;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 14)] public string cAlternateFileName;
    }

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern IntPtr FindFirstFileW(string lpFileName, out WIN32_FIND_DATAW lpFindFileData);
    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool FindClose(IntPtr hFindFile);
}
