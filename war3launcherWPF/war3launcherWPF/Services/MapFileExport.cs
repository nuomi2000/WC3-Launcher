using System.ComponentModel;
using System.IO;
using System.Runtime.InteropServices;
using System.Runtime.InteropServices.ComTypes;
using System.Text;
using Microsoft.Win32.SafeHandles;

namespace war3launcherWPF.Services;

// Exports are independent files. Never truncate an existing destination while
// rendering content, and never let an export replace its source map.
internal static class MapFileExport
{
    internal static void Write(string destination, string? mapPath, Action<Stream> write) =>
        WriteFromMaps(destination, mapPath == null ? [] : [mapPath], write);

    internal static void WriteFromMaps(string destination, IEnumerable<string> mapPaths, Action<Stream> write)
    {
        destination = Path.GetFullPath(destination);
        string[] sources = mapPaths.Select(Path.GetFullPath).Distinct(StringComparer.OrdinalIgnoreCase).ToArray();
        RejectDestination(destination, sources);
        string temp = Path.Combine(Path.GetDirectoryName(destination)!, Guid.NewGuid().ToString("N") + ".exporting");
        bool owned = false;
        try
        {
            using (var output = new FileStream(temp, FileMode.CreateNew, FileAccess.Write, FileShare.None))
            {
                owned = true;
                write(output);
                output.Flush(true);
            }
            RejectDestination(destination, sources);
            File.Move(temp, destination, true);
        }
        finally { if (owned) SafeArchiveIo.SafeDelete(temp); }
    }

    internal static void WriteBytes(string destination, byte[] bytes, string? mapPath) =>
        Write(destination, mapPath, output => output.Write(bytes));

    internal static void WriteText(string destination, string text, Encoding encoding, string? mapPath) =>
        Write(destination, mapPath, output => { using var writer = new StreamWriter(output, encoding, leaveOpen: true); writer.Write(text); });

    internal static void WriteLines(string destination, IEnumerable<string> lines, Encoding encoding, string? mapPath) =>
        WriteLinesFromMaps(destination, lines, encoding, mapPath == null ? [] : [mapPath]);

    internal static void WriteLinesFromMaps(string destination, IEnumerable<string> lines, Encoding encoding, IEnumerable<string> mapPaths) =>
        WriteFromMaps(destination, mapPaths, output =>
        {
            using var writer = new StreamWriter(output, encoding, leaveOpen: true);
            foreach (string line in lines) writer.WriteLine(line);
        });

    private static void RejectDestination(string destination, IReadOnlyList<string> mapPaths)
    {
        if (mapPaths.Any(p => destination.Equals(p, StringComparison.OrdinalIgnoreCase)))
            throw new IOException("匯出位置不能是原始地圖檔案。");
        MapArchiveEditor.RejectExportLinks(destination, allowCloudAncestors: true);
        if (mapPaths.Count == 0 || !File.Exists(destination)) return;
        // Also recognize short DOS paths, trailing-dot aliases and hard links.
        using var target = File.OpenHandle(destination, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
        var targetId = Identity(target);
        foreach (string mapPath in mapPaths)
        {
            if (!File.Exists(mapPath)) continue;
            SafeFileHandle map;
            try { map = File.OpenHandle(mapPath, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete); }
            catch (Exception ex) when (ex is FileNotFoundException or DirectoryNotFoundException) { continue; }
            using (map)
            {
                var mapId = Identity(map);
                if (targetId.Volume == mapId.Volume && targetId.IndexHigh == mapId.IndexHigh && targetId.IndexLow == mapId.IndexLow)
                    throw new IOException("匯出位置不能是原始地圖檔案或它的別名。");
            }
        }
    }

    private static FileInformation Identity(SafeFileHandle handle) =>
        GetFileInformationByHandle(handle, out var info) ? info : throw new Win32Exception(Marshal.GetLastWin32Error());

    [StructLayout(LayoutKind.Sequential)]
    private struct FileInformation
    {
        public uint Attributes;
        public FILETIME Creation, Access, Write;
        public uint Volume, SizeHigh, SizeLow, Links, IndexHigh, IndexLow;
    }

    [DllImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GetFileInformationByHandle(SafeFileHandle handle, out FileInformation information);
}
