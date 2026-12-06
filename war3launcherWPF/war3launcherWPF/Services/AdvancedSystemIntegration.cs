using System.IO;
using Microsoft.Win32;
using WC3.SharedUI;

namespace war3launcherWPF.Services;

public static class AdvancedSystemIntegration
{
    private const string WarcraftKey = @"Software\Blizzard Entertainment\Warcraft III";
    public static string EditorPath(string gamePath) => Path.Combine(gamePath, "war3launch", "YDWE.exe");

    public static bool ReadLocalFiles()
    {
        using var key = Registry.CurrentUser.OpenSubKey(WarcraftKey);
        return Convert.ToInt32(key?.GetValue("Allow Local Files", 1)) != 0;
    }

    public static void SetLocalFiles(bool enabled)
    {
        using var key = Registry.CurrentUser.CreateSubKey(WarcraftKey);
        key.SetValue("Allow Local Files", enabled ? 1 : 0, RegistryValueKind.DWord);
    }

    private static string RequireEditor(string gamePath)
    {
        string fullGamePath = Path.GetFullPath(gamePath), editor = EditorPath(fullGamePath);
        MapArchiveEditor.RejectExportLinks(fullGamePath);
        MapArchiveEditor.RejectExportLinks(editor);
        if (!File.Exists(editor)) throw new FileNotFoundException("找不到完整的 YDWE.exe 編輯器。", editor);
        if (editor.Contains('"')) throw new InvalidDataException("編輯器路徑不可包含雙引號字元。");
        return editor;
    }

    public static void RegisterMapEditor(string gamePath)
    {
        string editor = RequireEditor(gamePath);
        const string progId = "WC3Launcher.YDWEMap";
        using (var type = Registry.CurrentUser.CreateSubKey(@"Software\Classes\" + progId))
        {
            type.SetValue("", "YDWE 地圖編輯器");
            using var command = type.CreateSubKey(@"shell\open\command");
            command.SetValue("", $"\"{editor}\" -loadfile \"%1\"");
        }
        foreach (string ext in (string[])[".w3x", ".w3m"])
        {
            using var choices = Registry.CurrentUser.CreateSubKey(@"Software\Classes\" + ext + @"\OpenWithProgids");
            choices.SetValue(progId, Array.Empty<byte>(), RegistryValueKind.None);
        }
        ShellLinkHelper.NotifyAssocChanged();
    }

    public static void CreateShortcut(string gamePath)
    {
        string editor = RequireEditor(gamePath);
        string desktopDir = Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory);
        if (string.IsNullOrWhiteSpace(desktopDir)) throw new IOException("無法解析桌面資料夾路徑。");
        string path = Path.GetFullPath(Path.Combine(desktopDir, "YDWE 地圖編輯器.lnk"));
        MapArchiveEditor.RejectExportLinks(path, allowCloudAncestors: true);
        if (File.Exists(path) || Directory.Exists(path)) throw new IOException("桌面已有同名捷徑，請先重新命名既有捷徑。");
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        MapArchiveEditor.RejectExportLinks(path, allowCloudAncestors: true);
        ShellLinkHelper.Write(path, editor, "YDWE 地圖編輯器", Path.GetDirectoryName(editor) ?? "");
    }
}
