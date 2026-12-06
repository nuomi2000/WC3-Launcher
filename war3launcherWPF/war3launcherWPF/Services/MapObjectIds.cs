using System.Buffers.Binary;
using System.Globalization;
using System.IO;
using System.Net;
using System.Text;
using System.Text.RegularExpressions;

namespace war3launcherWPF.Services;

public sealed record MapObjectIdEntry(string Kind, string Id, string BaseId, string Name,
    string HeroTitle, string Description, uint Locale, string Sources)
{
    public uint DecimalId => MapObjectIds.RawcodeNumber(Id);
    public string HexId => $"0x{DecimalId:X8}";
    public string JassId => "'" + Id + "'";
}
public sealed record MapObjectIdResult(IReadOnlyList<MapObjectIdEntry> Entries, IReadOnlyList<string> Warnings, int FilesRead);

// Only map resources are read. No game process, original extractor, or external
// Storm.dll is involved. Malformed values never contribute half-parsed levels.
public static class MapObjectIds
{
    private const int MaxObjects = 100_000, MaxFile = 16 * 1024 * 1024, MaxTotal = 64 * 1024 * 1024;
    private static readonly TimeSpan RegexTimeout = TimeSpan.FromSeconds(2);
    private sealed record Source(string Path, uint Locale, byte[] Bytes);
    private sealed class ObjectRow
    {
        public string Id = "", Parent = "", Kind = "";
        public uint Locale;
        public Dictionary<string, SortedDictionary<int, string>> Fields = new(StringComparer.OrdinalIgnoreCase);
        public SortedSet<string> Sources = new(StringComparer.OrdinalIgnoreCase);
    }
    private static string? Kind(string path)
    {
        path = path.Replace('/', '\\').ToLowerInvariant();
        string file = path.Split('\\').Last();
        if (Regex.IsMatch(file, @"^war3map(?:skin)?\.w3[utabdhq]$"))
            return file[^1] switch { 'u' => "單位", 't' => "物品", 'a' => "技能", 'b' => "破壞物", 'd' => "裝飾物", 'h' => "特效", 'q' => "科技", _ => null };
        if (!path.StartsWith(@"units\") && !path.StartsWith(@"doodads\")) return null;
        if (file.EndsWith(".slk"))
            return file switch {
                "unitui.slk" or "unitdata.slk" or "unitbalance.slk" or "unitabilities.slk" or "unitweapons.slk" => "單位",
                "itemdata.slk" => "物品", "abilitydata.slk" => "技能", "abilitybuffdata.slk" => "特效",
                "destructabledata.slk" => "破壞物", "doodads.slk" => "裝飾物", "upgradedata.slk" => "科技", _ => null
            };
        if (!file.EndsWith(".txt") || !(file.Contains("strings") || file.Contains("func"))) return null;
        if (file.Contains("buff")) return "特效";
        if (file.Contains("ability")) return "技能";
        if (file.Contains("upgrade")) return "科技";
        if (file.Contains("destruct")) return "破壞物";
        if (file.Contains("unit")) return "單位";
        if (file.StartsWith("item")) return "物品";
        return path.StartsWith(@"doodads\") ? "裝飾物" : null;
    }
    public static MapObjectIdResult Extract(MapArchiveEditor editor, CancellationToken cancellation = default, int legacyCodePage = 0)
    {
        var sources = new List<Source>(); var warnings = new List<string>(); int total = 0;
        editor.ScanEntries((entry, read) => {
            if (entry.Name.Equals("war3map.wts", StringComparison.OrdinalIgnoreCase) || Kind(entry.Name) != null) {
                if (sources.Count >= 256 || entry.Size > MaxFile || total + (long)entry.Size > MaxTotal) {
                    warnings.Add(entry.Name + "：超過 ID 分析的資料大小限制。"); return;
                }
                try { byte[] data = read(); total += data.Length; sources.Add(new(entry.Name, entry.Locale, data)); }
                catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException) { warnings.Add(entry.Name + "：" + ex.Message); }
            }
        }, cancellation, MaxFile);
        return ExtractSources(sources, warnings, cancellation, legacyCodePage);
    }
    // Also useful for object data exported from a map; all limits still apply.
    public static MapObjectIdResult ExtractFiles(IEnumerable<(string Name, uint Locale, byte[] Data)> files, CancellationToken cancellation = default, int legacyCodePage = 0)
    {
        var sources = new List<Source>(); long total = 0;
        foreach (var file in files) {
            cancellation.ThrowIfCancellationRequested(); total += file.Data.Length;
            if (sources.Count >= 256 || file.Data.Length > MaxFile || total > MaxTotal) throw new InvalidDataException("ID 分析資料過大。");
            if (Kind(file.Name) != null || file.Name.Equals("war3map.wts", StringComparison.OrdinalIgnoreCase))
                sources.Add(new(file.Name, file.Locale, file.Data));
        }
        return ExtractSources(sources, new(), cancellation, legacyCodePage);
    }
    private static MapObjectIdResult ExtractSources(List<Source> sources, List<string> warnings, CancellationToken cancellation, int legacyCodePage)
    {
        var strings = new Dictionary<uint, Dictionary<string, string>>();
        var objects = new Dictionary<(string Kind, uint Locale, string Id), ObjectRow>();
        var effects = new HashSet<string>(StringComparer.Ordinal);
        var abilities = new HashSet<string>(StringComparer.Ordinal);
        void RememberTypes(List<ObjectRow> rows, string kind, bool profile) {
            foreach (var row in rows) {
                cancellation.ThrowIfCancellationRequested();
                string type = row.Kind.Length > 0 ? row.Kind : kind;
                var ids = type == "特效" ? effects : type == "技能" && !profile ? abilities : null;
                if (ids == null) continue;
                // Hints cannot grow beyond the existing object limit. Rows still
                // undergo the normal per-source and merged-object checks below.
                if (ids.Count < MaxObjects) ids.Add(row.Id);
                if (row.Parent.Length > 0 && ids.Count < MaxObjects) ids.Add(row.Parent);
            }
        }
        // Ability Func/Strings files mix abilities and effects. Discover native
        // effect fields and binary parents before parsing generic display fields,
        // so file order and localized profiles cannot turn buffs into abilities.
        foreach (var source in sources.Where(s => Kind(s.Path) is "特效" || Kind(s.Path) == "技能" && !s.Path.EndsWith(".slk", StringComparison.OrdinalIgnoreCase))) {
            cancellation.ThrowIfCancellationRequested();
            try { RememberTypes(ReadSource(source, Kind(source.Path)!, cancellation, legacyCodePage, _ => { }), Kind(source.Path)!,
                    source.Path.EndsWith(".txt", StringComparison.OrdinalIgnoreCase)); }
            catch (Exception ex) when (ex is IOException or InvalidDataException or ArgumentException or FormatException or OverflowException or RegexMatchTimeoutException) {
                // The normal scan emits the source warning once; failed reads do
                // not contribute partial type hints or partially merged rows.
            }
        }
        foreach (var source in sources.Where(s => s.Path.Equals("war3map.wts", StringComparison.OrdinalIgnoreCase))) {
            cancellation.ThrowIfCancellationRequested();
            try { strings[source.Locale] = ReadWts(Decode(source.Bytes, legacyCodePage)); }
            catch (Exception ex) when (ex is IOException or InvalidDataException or ArgumentException) { warnings.Add(source.Path + "：" + ex.Message); }
        }
        // Profiles override SLK display strings; binary modifications override both.
        foreach (var source in sources.Where(s => Kind(s.Path) != null).OrderBy(s => Priority(s.Path)).ThenBy(s => s.Path, StringComparer.OrdinalIgnoreCase)) {
            cancellation.ThrowIfCancellationRequested();
            try {
                string kind = Kind(source.Path)!;
                var rows = ReadSource(source, kind, cancellation, legacyCodePage, message => warnings.Add(source.Path + "：" + message),
                    id => kind == "技能" && effects.Contains(id) && !abilities.Contains(id) ? "特效" : kind);
                if (source.Path.EndsWith(".slk", StringComparison.OrdinalIgnoreCase)) RememberTypes(rows, kind, false);
                if (objects.Count + rows.Select(row => (row.Kind.Length > 0 ? row.Kind : kind, source.Locale, row.Id)).Distinct().Count(key => !objects.ContainsKey(key)) > MaxObjects)
                    throw new InvalidDataException("物件數量超過 10 萬筆。");
                foreach (var row in rows) {
                    string rowKind = row.Kind.Length > 0 ? row.Kind : kind;
                    var key = (rowKind, source.Locale, row.Id);
                    if (!objects.TryGetValue(key, out var target)) {
                        if (objects.Count >= MaxObjects) throw new InvalidDataException("物件數量超過 10 萬筆。");
                        target = new() { Id = row.Id, Kind = rowKind, Locale = source.Locale }; objects.Add(key, target);
                    }
                    if (row.Parent.Length > 0) target.Parent = row.Parent;
                    foreach (var field in row.Fields) {
                        if (!target.Fields.TryGetValue(field.Key, out var levels)) target.Fields.Add(field.Key, levels = new());
                        foreach (var level in field.Value) levels[level.Key] = level.Value;
                    }
                    target.Sources.Add(source.Path);
                }
            }
            catch (Exception ex) when (ex is IOException or InvalidDataException or ArgumentException or FormatException or OverflowException or RegexMatchTimeoutException) { warnings.Add(source.Path + "：" + ex.Message); }
        }
        string Resolve(ObjectRow row, string field, string? fallback = null) {
            var seen = new HashSet<(uint Locale, string Id)>(); ObjectRow? current = row;
            var resolved = new SortedDictionary<int, string>();
            void AddLevels(ObjectRow? source) {
                if (source != null && source.Fields.TryGetValue(field, out var levels))
                    foreach (var level in levels) resolved.TryAdd(level.Key, level.Value);
            }
            for (int depth = 0; current != null && depth < 64 && seen.Add((current.Locale, current.Id)); depth++) {
                ObjectRow? neutralRow = null;
                if (current.Locale != 0) objects.TryGetValue((row.Kind, 0, current.Id), out neutralRow);
                // Override only explicitly supplied levels, including empty strings.
                // Missing levels can still come from the neutral row or base chain.
                AddLevels(current); AddLevels(neutralRow);
                // A neutral profile can supply fields without a base ID. Do not
                // discard the localized binary object's known inheritance chain.
                string parent = current.Parent.Length > 0 ? current.Parent : neutralRow?.Parent ?? "";
                if (parent.Length == 0 || parent == current.Id) break;
                if (!objects.TryGetValue((row.Kind, row.Locale, parent), out current))
                    objects.TryGetValue((row.Kind, 0, parent), out current);
            }
            // An effect without EditorName/fnam can use its displayed Bufftip.
            // An explicit empty name is still an override, never a fallback.
            if (resolved.Count == 0 && fallback != null) return Resolve(row, fallback);
            return string.Join("\n", resolved.Values.Select(value => {
                string text = value;
                if (text.StartsWith("TRIGSTR_", StringComparison.Ordinal) && uint.TryParse(text[8..], out uint stringId))
                    text = "TRIGSTR_" + stringId.ToString("D3", CultureInfo.InvariantCulture);
                if (strings.TryGetValue(row.Locale, out var local) && local.TryGetValue(text, out var translated)) text = translated;
                else if (strings.TryGetValue(0, out var neutral) && neutral.TryGetValue(text, out translated)) text = translated;
                return Clean(text);
            }).Distinct());
        }
        var entries = objects.Values.Select(row => new MapObjectIdEntry(row.Kind, row.Id, row.Parent, Resolve(row, "name", row.Kind == "特效" ? "tip" : null),
            Resolve(row, "title"), Resolve(row, "description") is { Length: > 0 } description ? description : Resolve(row, "tip"),
            row.Locale, string.Join("; ", row.Sources))).OrderBy(row => row.Kind).ThenBy(row => row.Id, StringComparer.Ordinal).ThenBy(row => row.Locale).ToArray();
        return new(entries, warnings, sources.Count);
    }
    private static List<ObjectRow> ReadSource(Source source, string kind, CancellationToken cancellation, int legacyCodePage,
        Action<string> warning, Func<string, string>? profileKind = null) =>
        source.Path.EndsWith(".slk", StringComparison.OrdinalIgnoreCase) ? ReadSlk(Decode(source.Bytes, legacyCodePage), cancellation, kind is "技能" or "特效") :
        source.Path.EndsWith(".txt", StringComparison.OrdinalIgnoreCase) ? ReadProfile(Decode(source.Bytes, legacyCodePage), kind, cancellation, warning, profileKind) :
        ReadObjects(source.Bytes, source.Path[^1] is 'a' or 'A' or 'd' or 'D' or 'q' or 'Q', cancellation, legacyCodePage);
    private static int Priority(string path) => path.EndsWith(".slk", StringComparison.OrdinalIgnoreCase) ? 0 : path.EndsWith(".txt", StringComparison.OrdinalIgnoreCase) ? 1 : 2;
    private static string Decode(byte[] data, int legacyCodePage)
    {
        if (legacyCodePage == 0 || data.AsSpan().StartsWith(new byte[] { 0xFF, 0xFE }) || data.AsSpan().StartsWith(new byte[] { 0xFE, 0xFF }))
            return MapTextDocument.Decode(data).Text;
        return DecodeSpan(data, legacyCodePage);
    }
    private static string Decode(ReadOnlySpan<byte> data, int legacyCodePage)
    {
        if (legacyCodePage == 0 || data.StartsWith(new byte[] { 0xFF, 0xFE }) || data.StartsWith(new byte[] { 0xFE, 0xFF }))
            return MapTextDocument.Decode(data.ToArray()).Text;
        return DecodeSpan(data, legacyCodePage);
    }
    private static string DecodeSpan(ReadOnlySpan<byte> data, int legacyCodePage)
    {
        string text;
        try { text = new UTF8Encoding(false, true).GetString(data); }
        catch (DecoderFallbackException) {
            Encoding.RegisterProvider(CodePagesEncodingProvider.Instance);
            text = Encoding.GetEncoding(legacyCodePage, EncoderFallback.ExceptionFallback, DecoderFallback.ExceptionFallback).GetString(data);
        }
        if (text.Contains('\0')) throw new InvalidDataException("文字包含二進位內容。");
        return text.TrimStart('\uFEFF');
    }
    private static bool ValidId(string id) => id.Length == 4 && id.All(c => c is >= ' ' and <= '~' && c != '\'' && c != '\\');
    public static uint RawcodeNumber(string id)
    {
        if (!ValidId(id)) throw new ArgumentException("物件 ID 必須是四個可列印的 ASCII 字元。", nameof(id));
        return ((uint)id[0] << 24) | ((uint)id[1] << 16) | ((uint)id[2] << 8) | id[3];
    }
    private static readonly Regex ColorCodeRegex = new(@"\|c[0-9a-fA-F]{8}|\|r", RegexOptions.Compiled | RegexOptions.CultureInvariant, RegexTimeout);
    private static string Clean(string value) => !value.Contains('|') ? value : ColorCodeRegex.Replace(value, "").Replace("|n", "\n");
    private static string? DisplayField(string field) => field.ToLowerInvariant() switch {
        "name" or "editorname" or "unam" or "inam" or "anam" or "fnam" or "dnam" or "bnam" or "gnam" => "name",
        "propernames" or "upro" => "title",
        "ubertip" or "buffubertip" or "description" or "utub" or "iube" or "ides" or "aub1" or "arut" or "fube" or "gub1" => "description",
        "tip" or "bufftip" or "utip" or "itip" or "atp1" or "aret" or "ftip" or "gtp1" => "tip", _ => null
    };
    private static void Field(ObjectRow row, string field, string value, int level = 0)
    {
        // SLK/profile level suffixes (Ubertip1, Tip2, ...).
        ReadOnlySpan<char> bareSpan = field.AsSpan().TrimEnd("0123456789");
        string bare = bareSpan.Length == field.Length ? field : bareSpan.ToString();
        string? name = DisplayField(field) ?? DisplayField(bare);
        if (name == null) return;
        if (DisplayField(field) == null && int.TryParse(field.AsSpan(bare.Length), out int suffix)) level = suffix;
        if (!row.Fields.TryGetValue(name, out var levels)) row.Fields.Add(name, levels = new());
        levels[level] = value;
    }
    private static List<ObjectRow> ReadObjects(byte[] bytes, bool extended, CancellationToken cancellation, int legacyCodePage)
    {
        using var stream = new MemoryStream(bytes, false); using var reader = new BinaryReader(stream);
        int version = reader.ReadInt32();
        if (version is not (2 or 3)) throw new InvalidDataException("不支援的物件資料版本：" + version);
        int Count(int minimumBytes) {
            int count = reader.ReadInt32();
            if (count < 0 || count > MaxObjects || count > (stream.Length - stream.Position) / minimumBytes)
                throw new InvalidDataException("物件資料的數量或長度無效。");
            return count;
        }
        string Id() => Encoding.Latin1.GetString(reader.ReadBytes(4) is { Length: 4 } id ? id : throw new EndOfStreamException());
        string Text() {
            long start = stream.Position; int length = 0;
            while (stream.Position < stream.Length) {
                if (reader.ReadByte() == 0) { return Decode(bytes.AsSpan((int)start, length), legacyCodePage); }
                if (++length > 65536) throw new InvalidDataException("物件文字過長。");
            }
            throw new EndOfStreamException("物件文字缺少結尾。");
        }
        var result = new List<ObjectRow>();
        for (int table = 0; table < 2; table++) {
            int count = Count(12);
            for (int i = 0; i < count; i++) {
                cancellation.ThrowIfCancellationRequested();
                string parent = Id(), id = Id();
                if (id == "\0\0\0\0") id = parent;
                if (!ValidId(id) || !ValidId(parent)) throw new InvalidDataException("物件 ID 無效。");
                var row = new ObjectRow { Id = id, Parent = parent };
                if (version == 3) { int unknown = Count(4); stream.Position += unknown * 4L; }
                int modifications = Count(extended ? 20 : 12);
                for (int m = 0; m < modifications; m++) {
                    cancellation.ThrowIfCancellationRequested();
                    string field = Id(); int type = reader.ReadInt32(), level = 0;
                    if (extended) { level = reader.ReadInt32(); _ = reader.ReadInt32(); }
                    switch (type) {
                        case 0: case 1: case 2: _ = reader.ReadInt32(); break;
                        case 3: Field(row, field, Text(), level); break;
                        default: throw new InvalidDataException("物件欄位類型無效。");
                    }
                    string end = Id();
                    if (end != "\0\0\0\0" && end != parent && end != id) throw new InvalidDataException("物件欄位結尾無效。");
                }
                result.Add(row);
                if (result.Count > MaxObjects) throw new InvalidDataException("物件數量超過限制。");
            }
        }
        if (stream.Position != stream.Length) throw new InvalidDataException("物件資料有未識別的尾端內容。");
        return result;
    }
    private static List<string> ProfileLevels(string value, CancellationToken cancellation)
    {
        var levels = new List<string>(); int position = 0;
        while (true) {
            cancellation.ThrowIfCancellationRequested();
            if (levels.Count >= MaxObjects) throw new InvalidDataException("物件文字的等級數量超過限制。");
            while (position < value.Length && char.IsWhiteSpace(value[position])) position++;
            string level;
            if (position < value.Length && value[position] == '"') {
                position++; var decoded = new StringBuilder(); bool closed = false;
                while (position < value.Length) {
                    cancellation.ThrowIfCancellationRequested();
                    char ch = value[position++];
                    if (ch == '\\' && position < value.Length && value[position] is '"' or '\\') {
                        char next = value[position++];
                        // Only quotes are unescaped. Keep literal path separators,
                        // including pairs of backslashes before a closing quote.
                        if (next == '\\') decoded.Append('\\');
                        decoded.Append(next);
                    } else if (ch == '"') {
                        if (position < value.Length && value[position] == '"') { decoded.Append('"'); position++; }
                        else { closed = true; break; }
                    } else decoded.Append(ch);
                }
                if (!closed) throw new InvalidDataException("物件等級文字包含未結束的引號。");
                level = decoded.ToString();
                while (position < value.Length && char.IsWhiteSpace(value[position])) position++;
                if (position < value.Length && value[position] != ',') throw new InvalidDataException("物件等級文字的引號後缺少逗號。");
            } else {
                int start = position;
                while (position < value.Length && value[position] != ',') position++;
                level = value[start..position].Trim();
            }
            levels.Add(level);
            if (position == value.Length) return levels;
            position++; // Keep explicit empty levels, including a trailing comma.
        }
    }
    private static List<ObjectRow> ReadProfile(string text, string kind, CancellationToken cancellation, Action<string> warning,
        Func<string, string>? profileKind = null)
    {
        var result = new List<ObjectRow>(); ObjectRow? row = null;
        int invalidFields = 0; string? firstWarning = null;
        var fields = new List<(string Field, string Value)>();
        void FinishRow() {
            if (row != null) {
                // Classify the whole section before reading arrays, even when
                // its identifying buff field follows generic Tip/Ubertip.
                if (kind == "技能" && fields.Any(f => f.Field.ToLowerInvariant() is "bufftip" or "buffubertip" or "buffart" or "editorname")) row.Kind = "特效";
                foreach (var (field, raw) in fields) {
                    cancellation.ThrowIfCancellationRequested(); string value = raw;
                    // Ability/upgrade Tip and Ubertip are 1-based level arrays.
                    // Names, titles, effects and numbered fields are scalar.
                    if ((row.Kind is "技能" or "科技") && (field.ToLowerInvariant() is "tip" or "ubertip")) {
                        try {
                            var levels = ProfileLevels(value, cancellation);
                            for (int i = 0; i < levels.Count; i++) Field(row, field, levels[i], i + 1);
                        } catch (InvalidDataException ex) {
                            // Reject the whole field, retaining other valid data.
                            invalidFields++; firstWarning ??= $"[{row.Id}] {field}：{ex.Message}";
                        }
                    } else {
                        if (value.Length >= 2 && value[0] == '"' && value[^1] == '"') value = value[1..^1].Replace("\\\"", "\"");
                        Field(row, field, value);
                    }
                }
            }
            fields.Clear();
        }
        using var reader = new StringReader(text); string? line;
        while ((line = reader.ReadLine()) != null) {
            cancellation.ThrowIfCancellationRequested(); line = line.Trim();
            if (line.Length == 0 || line.StartsWith("//") || line.StartsWith(';')) continue;
            if (line.StartsWith('[') && line.EndsWith(']')) {
                FinishRow();
                string id = line[1..^1]; row = ValidId(id) ? new() { Id = id, Kind = profileKind?.Invoke(id) ?? kind } : null;
                if (row != null) { if (result.Count >= MaxObjects) throw new InvalidDataException("物件數量超過限制。"); result.Add(row); }
            } else if (row != null && line.IndexOf('=') is var equal && equal > 0) {
                fields.Add((line[..equal].Trim(), line[(equal + 1)..].Trim()));
            }
        }
        FinishRow();
        if (firstWarning != null) warning(firstWarning + $" 已略過 {invalidFields} 個無效欄位。");
        return result;
    }
    private static IEnumerable<string> Tokens(string line)
    {
        // A literal semicolon in a SYLK value is escaped as two semicolons.
        var token = new StringBuilder();
        for (int i = 0; i < line.Length; i++) {
            if (line[i] == ';') {
                if (i + 1 < line.Length && line[i + 1] == ';') { token.Append(';'); i++; }
                else { yield return token.ToString(); token.Clear(); }
            } else token.Append(line[i]);
        }
        yield return token.ToString();
    }
    private static List<ObjectRow> ReadSlk(string text, CancellationToken cancellation, bool aliasPrimaryKey)
    {
        var cells = new Dictionary<int, Dictionary<int, string>>(); int x = 1, y = 1, count = 0;
        using var reader = new StringReader(text); string? line = reader.ReadLine();
        if (line == null || !line.StartsWith("ID;")) throw new InvalidDataException("SLK 標頭無效。");
        while ((line = reader.ReadLine()) != null) {
            cancellation.ThrowIfCancellationRequested();
            var tokens = Tokens(line).ToArray(); if (tokens[0] != "C") continue;
            string? value = null;
            foreach (string token in tokens.Skip(1)) {
                if (token.StartsWith('X')) x = int.Parse(token[1..], CultureInfo.InvariantCulture);
                else if (token.StartsWith('Y')) y = int.Parse(token[1..], CultureInfo.InvariantCulture);
                else if (token.StartsWith('K')) value = token[1..];
            }
            if (x < 1 || x > 512 || y < 1 || y > MaxObjects + 1 || ++count > 1_000_000) throw new InvalidDataException("SLK 座標或資料量過大。");
            if (value == null) continue;
            if (value.Length >= 2 && value[0] == '"' && value[^1] == '"') value = value[1..^1].Replace("\"\"", "\"");
            if (!cells.TryGetValue(y, out var row)) cells.Add(y, row = new());
            row[x] = value;
        }
        if (!cells.TryGetValue(1, out var header)) throw new InvalidDataException("SLK 缺少欄位標題。");
        int idColumn = aliasPrimaryKey ? header.FirstOrDefault(h => h.Value.Equals("alias", StringComparison.OrdinalIgnoreCase)).Key : 0;
        if (idColumn == 0) idColumn = header.FirstOrDefault(h => h.Value.Equals("ID", StringComparison.OrdinalIgnoreCase) ||
            h.Value.EndsWith("ID", StringComparison.OrdinalIgnoreCase)).Key;
        if (idColumn == 0) throw new InvalidDataException("SLK 缺少物件 ID 欄位。");
        var result = new List<ObjectRow>();
        foreach (var cellsRow in cells.Where(row => row.Key != 1).OrderBy(row => row.Key)) {
            if (!cellsRow.Value.TryGetValue(idColumn, out string? id) || !ValidId(id)) continue;
            var row = new ObjectRow { Id = id };
            foreach (var cell in cellsRow.Value) if (header.TryGetValue(cell.Key, out var field)) Field(row, field, cell.Value);
            result.Add(row);
        }
        return result;
    }
    private static Dictionary<string, string> ReadWts(string text)
    {
        using var stream = new MemoryStream(Encoding.UTF8.GetBytes(text), false);
        var parsed = MapTriggerStrings.Read(stream);
        if (parsed.Strings.Count > MaxObjects) throw new InvalidDataException("WTS 字串數量過大。");
        return parsed.Strings.ToDictionary(value => "TRIGSTR_" + value.Key.ToString("D3", CultureInfo.InvariantCulture),
            value => (value.Value ?? "").Replace("\r\n", "\n"), StringComparer.Ordinal);
    }
    public static string Csv(IEnumerable<MapObjectIdEntry> entries)
    {
        static string Cell(string value) {
            if (value.TrimStart().StartsWith('=') || value.TrimStart().StartsWith('+') || value.TrimStart().StartsWith('-') || value.TrimStart().StartsWith('@')) value = "'" + value;
            return "\"" + value.Replace("\"", "\"\"") + "\"";
        }
        var output = new StringBuilder("類型,ID,十進位ID,十六進位ID,基底ID,名稱,英雄稱謂,簡介,語系,來源\r\n");
        foreach (var entry in entries) output.AppendLine(string.Join(",", new[] { entry.Kind, entry.Id, entry.DecimalId.ToString(CultureInfo.InvariantCulture), entry.HexId,
            entry.BaseId, entry.Name, entry.HeroTitle, entry.Description, entry.Locale.ToString(CultureInfo.InvariantCulture), entry.Sources }.Select(Cell)));
        return output.ToString();
    }
    public static string Html(IEnumerable<MapObjectIdEntry> entries, string mapName)
    {
        static string E(string value) => WebUtility.HtmlEncode(value);
        var output = new StringBuilder("<!doctype html><html lang=\"zh-Hant\"><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width\"><title>魔獸物件 ID</title><style>body{font:14px 'Segoe UI',sans-serif;background:#f5f7fb;color:#182338;margin:32px}h1{font-size:25px}input{padding:10px;border:1px solid #ccd4e2;border-radius:6px;width:320px;max-width:90%}table{border-collapse:collapse;width:100%;margin-top:18px;background:white}th,td{padding:10px;text-align:left;border-bottom:1px solid #e4e9f0}th{background:#eaf1fb;position:sticky;top:0}td{white-space:pre-wrap}code{font:14px Consolas,monospace}</style><h1>魔獸物件 ID</h1><p>");
        output.Append(E(mapName)).Append("</p><input id=\"search\" placeholder=\"搜尋 ID、名稱、稱謂或簡介\" aria-label=\"搜尋物件\"><table><thead><tr><th>類型</th><th>ID</th><th>名稱</th><th>英雄稱謂</th><th>簡介</th><th>十進位 ID</th><th>基底 ID</th><th>語系</th></tr></thead><tbody>");
        foreach (var entry in entries) {
            output.Append("<tr>");
            foreach (string value in new[] { entry.Kind, entry.Id, entry.Name, entry.HeroTitle, entry.Description, entry.DecimalId.ToString(CultureInfo.InvariantCulture), entry.BaseId, entry.Locale.ToString(CultureInfo.InvariantCulture) })
                output.Append("<td>").Append(E(value)).Append("</td>");
            output.Append("</tr>");
        }
        return output.Append("</tbody></table><script>document.getElementById('search').addEventListener('input',function(){const q=this.value.toLowerCase();document.querySelectorAll('tbody tr').forEach(r=>r.hidden=!r.textContent.toLowerCase().includes(q));});</script></html>").ToString();
    }
}
