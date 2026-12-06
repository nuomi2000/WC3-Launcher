using System.IO;
using System.Text;
using System.Text.RegularExpressions;

namespace war3launcherWPF.Services;

public sealed record MapAnalysisResult(int NewNames, int ScannedFiles, int UnreadableFiles, string Listfile);
public static class MapResourceAnalysis
{
    private static readonly Regex Paths = new(@"[\p{L}\p{N}_ .\-\\/]{1,220}\.(?:blp|tga|bmp|png|jpe?g|tiff?|mdx|mdl|wav|mp3|ogg|j|lua|fdf|toc|slk|txt|w3[a-z]|doo)", RegexOptions.IgnoreCase | RegexOptions.CultureInvariant, TimeSpan.FromSeconds(2));
    public static MapAnalysisResult Analyze(MapArchiveEditor editor, CancellationToken cancellation, IProgress<string>? progress = null)
    {
        int before = editor.GetEntries().Count(e => !e.UnknownName); int scanned = 0;
        var failed = new HashSet<(uint, uint)>();
        var candidates = new HashSet<string>(StringComparer.OrdinalIgnoreCase); var visited = new HashSet<(uint, uint)>();
        var attempts = new HashSet<(uint, uint, string)>();
        for (int pass = 0; pass < 8; pass++) {
            int namesBefore = candidates.Count;
            editor.ScanEntries((entry, read) => {
                cancellation.ThrowIfCancellationRequested();
                if (entry.Name.StartsWith('(') || visited.Contains((entry.BlockIndex, entry.Locale)) || !attempts.Add((entry.BlockIndex, entry.Locale, entry.Name))) return;
                if (entry.Size > 16 * 1024 * 1024) { failed.Add((entry.BlockIndex, entry.Locale)); return; }
                try {
                    byte[] data = read(); scanned++; visited.Add((entry.BlockIndex, entry.Locale)); failed.Remove((entry.BlockIndex, entry.Locale));
                    // Strings in MDX, object data and imports are NUL-terminated. JASS
                    // escaped path separators also normalize to a single backslash.
                    string text = Encoding.UTF8.GetString(data);
                    foreach (Match match in Paths.Matches(text)) {
                        string path = match.Value.Trim().Replace("\\\\", "\\");
                        // Quotes or NULs delimit strings; for source lines, discard the
                        // prefix up to the last double quote or assignment separator.
                        foreach (string candidate in Expand(path)) {
                            if (candidates.Count >= 250_000) break;
                            try { candidates.Add(MapArchiveEditor.NormalizeName(candidate)); } catch (InvalidDataException) { }
                        }
                    }
                } catch (Exception ex) when (ex is IOException or InvalidDataException or RegexMatchTimeoutException) { failed.Add((entry.BlockIndex, entry.Locale)); }
                if (scanned % 20 == 0) progress?.Report($"已分析 {scanned:N0} 個檔案，找到 {candidates.Count:N0} 個候選名稱");
            }, cancellation, 16 * 1024 * 1024);
            if (candidates.Count == namesBefore) break;
            editor.SetAnalysisListfile(candidates);
        }
        string snapshot = editor.SetAnalysisListfile(candidates);
        int after = editor.GetEntries().Count(e => !e.UnknownName);
        return new(Math.Max(0, after - before), scanned, failed.Count, snapshot);
    }
    private static IEnumerable<string> Expand(string path)
    {
        yield return path;
        // Import tables may contain a path immediately following a control byte.
        int index = path.IndexOf(' '); if (index >= 0) yield return path[(index + 1)..];
        if (path.EndsWith(".mdl", StringComparison.OrdinalIgnoreCase)) yield return path[..^4] + ".mdx";
        if (path.EndsWith(".mdx", StringComparison.OrdinalIgnoreCase)) yield return path[..^4] + "_portrait.mdx";
        string name = Path.GetFileName(path);
        yield return "war3mapImported\\" + name;
        if (path.StartsWith("ReplaceableTextures\\CommandButtons\\BTN", StringComparison.OrdinalIgnoreCase))
            yield return "ReplaceableTextures\\CommandButtonsDisabled\\DIS" + name;
    }
}
