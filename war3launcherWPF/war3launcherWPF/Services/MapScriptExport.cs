using System.IO;

namespace war3launcherWPF.Services;

internal static class MapScriptExport
{
    internal static void Write(Stream source, string destination, string? mapPath = null)
    {
        if (!source.CanRead) throw new InvalidDataException("war3map.j 檔案無法讀取。");
        long expected = source.CanSeek ? source.Length - source.Position : -1;
        if (expected == 0) throw new InvalidDataException("war3map.j 檔案為空。");
        MapFileExport.Write(destination, mapPath, output => {
            byte[] buffer = new byte[81920];
            long copied = 0; int count;
            while ((count = source.Read(buffer, 0, buffer.Length)) > 0) {
                output.Write(buffer, 0, count); copied += count;
            }
            if (copied == 0 || (expected >= 0 && copied != expected))
                throw new InvalidDataException("war3map.j 資料不完整，匯出已取消。");
        });
    }
}
