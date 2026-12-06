using System.IO;

namespace war3launcherWPF.Services;

internal static class MapScriptSource
{
    internal static bool IsScript(string name)
    {
        if (string.IsNullOrEmpty(name)) return false;
        string normalized = name.Replace('/', '\\');
        return normalized.Equals("war3map.j", StringComparison.OrdinalIgnoreCase) ||
               normalized.Equals(@"Scripts\war3map.j", StringComparison.OrdinalIgnoreCase);
    }

    internal static MapArchiveEntry? FindEntry(IEnumerable<MapArchiveEntry> entries) => entries.Where(e => IsScript(e.Name))
        .OrderBy(e => e.Name.Equals("war3map.j", StringComparison.OrdinalIgnoreCase) ? 0 : 1)
        .ThenBy(e => e.Locale == 0 ? 0 : 1).ThenBy(e => e.Locale).FirstOrDefault();

    internal static byte[] Read(MapArchiveEditor editor)
    {
        var entry = FindEntry(editor.GetEntries()) ?? throw new FileNotFoundException("地圖中沒有找到 war3map.j 或 Scripts\\war3map.j。");
        return editor.ReadEntry(entry.Name, entry.Locale);
    }

    internal static string ReadText(MapArchiveEditor editor) => MapTextDocument.Decode(Read(editor)).Text;
}
