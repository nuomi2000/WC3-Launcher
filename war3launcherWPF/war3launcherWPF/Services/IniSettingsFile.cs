using System.IO;
using System.Text;
using System.Text.RegularExpressions;

namespace war3launcherWPF.Services;

// Lossless for untouched lines, including unknown options, comments, BOM and line endings.
public sealed class IniSettingsFile
{
    public static readonly object Gate = new();
    private readonly List<string> _lines;
    private readonly string _newline;
    private readonly Encoding _encoding;
    private readonly byte[] _preamble;
    private readonly Dictionary<string, (int Line, string Value)> _values = new(StringComparer.OrdinalIgnoreCase);
    private static readonly Regex InlineCommentRegex = new(@"\s+[;#].*$", RegexOptions.Compiled);
    private static readonly Regex LineAssignmentRegex = new(@"^(\s*[^=]+?\s*=\s*)(.*?)(\s+[;#].*)?$", RegexOptions.Compiled);

    private static string Id(string section, string key) => section + "\0" + key;

    private IniSettingsFile(byte[] bytes)
    {
        ReadOnlySpan<byte> span = bytes;
        var (offset, enc) = span.StartsWith(new byte[] { 0xEF, 0xBB, 0xBF }) ? (3, (Encoding)new UTF8Encoding(false, true))
            : span.StartsWith(new byte[] { 0xFF, 0xFE }) ? (2, new UnicodeEncoding(false, false, true))
            : span.StartsWith(new byte[] { 0xFE, 0xFF }) ? (2, new UnicodeEncoding(true, false, true))
            : (0, new UTF8Encoding(false, true));
        (_encoding, _preamble) = (enc, bytes[..offset]);
        string text = _encoding.GetString(bytes, offset, bytes.Length - offset);
        _newline = text.Contains("\r\n") ? "\r\n" : "\n";
        _lines = text.Replace("\r\n", "\n").Split('\n').ToList();
        Index();
    }

    public static IniSettingsFile Read(string path) => new(File.ReadAllBytes(path));
    internal static IniSettingsFile FromBytes(byte[] bytes) => new(bytes);
    public static IniSettingsFile Parse(string text) => new(Encoding.UTF8.GetBytes(text));

    private void Index()
    {
        _values.Clear();
        string section = "";
        for (int i = 0; i < _lines.Count; i++)
        {
            string line = _lines[i].Trim();
            if (line.Length == 0 || line[0] is ';' or '#') continue;
            if (line.StartsWith('[') && line.EndsWith(']')) { section = line[1..^1].Trim(); continue; }
            int equal = line.IndexOf('=');
            if (equal <= 0 || section.Length == 0) throw new InvalidDataException($"設定檔第 {i + 1} 行格式無效，未寫入任何變更。");
            string key = line[..equal].Trim(), value = InlineCommentRegex.Replace(line[(equal + 1)..], "").Trim();
            if (!_values.TryAdd(Id(section, key), (i, value))) throw new InvalidDataException($"設定檔含重複項目：[{section}] {key}");
        }
    }

    public string? Get(string section, string key) => _values.TryGetValue(Id(section, key), out var value) ? value.Value : null;

    // Chat text is literal: remove only the writer's one separator space after '='.
    internal string? GetLiteral(string section, string key)
    {
        if (!_values.TryGetValue(Id(section, key), out var entry)) return null;
        string line = _lines[entry.Line], value = line[(line.IndexOf('=') + 1)..];
        return value.StartsWith(' ') ? value[1..] : value;
    }

    public void Set(string section, string key, string value)
    {
        if (value.IndexOfAny(['\r', '\n', '\0']) >= 0) throw new InvalidDataException("設定值不可包含換行或空字元。");
        string id = Id(section, key), cleaned = InlineCommentRegex.Replace(value, "").Trim();
        if (_values.TryGetValue(id, out var entry))
        {
            var match = LineAssignmentRegex.Match(_lines[entry.Line]);
            _lines[entry.Line] = match.Groups[1].Value + value + match.Groups[3].Value;
            _values[id] = (entry.Line, cleaned);
            return;
        }
        int header = _lines.FindIndex(line => string.Equals(line.Trim(), $"[{section}]", StringComparison.OrdinalIgnoreCase));
        int next = header >= 0 ? _lines.FindIndex(header + 1, line => line.TrimStart().StartsWith('[')) : -1;
        if (header < 0) _lines.Add($"[{section}]");
        if (next < 0) { _lines.Add($"{key} = {value}"); _values[id] = (_lines.Count - 1, cleaned); }
        else { _lines.Insert(next, $"{key} = {value}"); Index(); }
    }

    public byte[] ToBytes() => _preamble.Concat(_encoding.GetBytes(string.Join(_newline, _lines))).ToArray();

    public static void Replace(string path, byte[] bytes)
    {
        string fullPath = Path.GetFullPath(path);
        MapArchiveEditor.RejectExportLinks(fullPath);
        if (Path.GetDirectoryName(fullPath) is { Length: > 0 } dir)
        {
            Directory.CreateDirectory(dir);
            MapArchiveEditor.RejectExportLinks(fullPath);
        }
        string temp = fullPath + "." + Guid.NewGuid().ToString("N") + ".tmp";
        MapArchiveEditor.RejectExportLinks(temp);
        try
        {
            File.WriteAllBytes(temp, bytes);
            MapArchiveEditor.RejectExportLinks(fullPath);
            File.Move(temp, fullPath, true);
        }
        finally { SafeArchiveIo.SafeDelete(temp); }
    }
}
