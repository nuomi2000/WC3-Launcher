using System.Globalization;
using System.IO;
using System.Text;
using System.Text.RegularExpressions;

namespace war3launcherWPF.Services;

public enum MapPlatformMode { Official, Platform11, Lan, RemoveFeedback }

public sealed record MapPlatformOptions
{
    public MapPlatformMode Mode { get; init; }
    public int MapLevel { get; init; } = 99;
    public int ExtraInteger { get; init; } = 99;
    public string GuildName { get; init; } = "Offline";
    public int GuildRole { get; init; } = 0;
    public bool RewriteAllStoredIntegers { get; init; }
    public bool RemovePlayerDefeatCalls { get; init; }
}

public sealed record MapPlatformChange(int Line, string Function, string Description);
public sealed record MapPlatformPreview(string Text, IReadOnlyList<MapPlatformChange> Changes);

// Reimplements the three embedded Lua transformations as local JASS edits.
// Offsets come from masked code, never from comments or string contents.
public static class MapPlatformCompatibility
{
    private const string Id = @"[A-Za-z_][A-Za-z_0-9]*";
    private static readonly Regex Native = Pattern(@"^[ \t]*(?:constant[ \t]+)?(?<keyword>native)[ \t]+(?<name>" + Id + @")[ \t]+takes[ \t]+(?<args>.+?)[ \t]+returns[ \t]+(?<type>" + Id + @")[ \t]*$");
    private static readonly Regex Function = Pattern(@"^[ \t]*(?:constant[ \t]+)?function[ \t]+(?<name>" + Id + @")[ \t]+takes[ \t]+(?<args>.+?)[ \t]+returns[ \t]+(?<type>" + Id + @")[ \t]*$");
    private static readonly Regex StoredReturn = Pattern(@"^[ \t]*return[ \t]+(?<call>HaveStoredInteger|GetStoredInteger)[ \t]*\(");
    private static readonly Regex DefeatCall = Pattern(@"^[ \t]*call[ \t]+(?<call>RemovePlayer|CustomDefeatBJ)[ \t]*\(");
    private static readonly Regex Type = Pattern(@"^[ \t]*type[ \t]+(?<name>" + Id + @")[ \t]+extends[ \t]+(?<base>" + Id + @")[ \t]*$");
    private static readonly Regex DeclarationStart = Pattern(@"^(?:constant[ \t]+)?(?:native|function)\b");
    private static readonly Regex ArgumentDeclaration = Pattern(@"^[ \t]*(?<type>" + Id + @")[ \t]+(?<name>" + Id + @")[ \t]*$");
    private static readonly Regex Literal = Pattern("\"(?:[^\"\\\\\\r\\n]|\\\\.)*\"");
    private static readonly string StatusSimplifiedLatin1 = Encoding.Latin1.GetString(Encoding.UTF8.GetBytes("状态"));
    private static readonly string StatusTraditionalLatin1 = Encoding.Latin1.GetString(Encoding.UTF8.GetBytes("狀態"));
    private static Regex Pattern(string value) => new(value, RegexOptions.CultureInvariant | RegexOptions.Compiled, TimeSpan.FromSeconds(2));
    private readonly record struct Line(int Offset, int OriginalLength, int CodeLength, int Number);
    private sealed record Edit(int Offset, int Length, string Text);
    private sealed record Declaration(Line Line, Match Match);
    private static readonly IReadOnlyDictionary<string, string> OfficialTypes = new Dictionary<string, string>(StringComparer.Ordinal)
    {
        ["DzAPI_Map_GetMapLevel"] = "integer", ["DzAPI_Map_HasMallItem"] = "boolean",
        ["RequestExtraBooleanData"] = "boolean", ["RequestExtraIntegerData"] = "integer",
        ["DzAPI_Map_GetGuildName"] = "string", ["DzAPI_Map_GetGuildRole"] = "integer",
        ["DzAPI_Map_IsRPGLobby"] = "boolean", ["DzAPI_Map_GetServerValueErrorCode"] = "integer"
    };
    private static readonly IReadOnlyDictionary<string, (string Type, string Arguments, string Value)> FeedbackApis =
        new Dictionary<string, (string, string, string)>(StringComparer.Ordinal)
        {
            ["DzAPI_Map_SaveServerValue"] = ("boolean", "player,string,string", "true"),
            ["DzAPI_Map_GetServerValue"] = ("string", "player,string", "null"),
            ["DzAPI_Map_Stat_SetStat"] = ("nothing", "player,string,string", "")
        };
    // Handle descendants declared by Warcraft III 1.27 common.j.
    private const string HandleTypes = "handle agent event player widget unit destructable item ability buff force group trigger triggercondition triggeraction timer location region rect boolexpr sound conditionfunc filterfunc unitpool itempool race alliancetype racepreference gamestate igamestate fgamestate playerstate playerscore playergameresult unitstate aidifficulty eventid gameevent playerevent playerunitevent unitevent limitop widgetevent dialogevent unittype gamespeed gamedifficulty gametype mapflag mapvisibility mapsetting mapdensity mapcontrol playerslotstate volumegroup camerafield camerasetup playercolor placement startlocprio raritycontrol blendmode texmapflags effect effecttype weathereffect terraindeformation fogstate fogmodifier dialog button quest questitem defeatcondition timerdialog leaderboard multiboard multiboarditem trackable gamecache version itemtype texttag attacktype damagetype weapontype soundtype lightning pathingtype image ubersplat hashtable";

    public static MapPlatformPreview Analyze(MapTextDocument document, MapPlatformOptions options,
        CancellationToken cancellation = default)
    {
        ArgumentNullException.ThrowIfNull(document);
        ArgumentNullException.ThrowIfNull(options);
        if (!Enum.IsDefined(options.Mode)) throw new ArgumentException("平台模式無效。");
        if (document.Text.Length > 16 * 1024 * 1024) throw new InvalidDataException("腳本超過 16 MiB，無法產生預覽。");
        if (options.GuildName == null || options.GuildName.Length > 128 || options.GuildName.Any(char.IsControl))
            throw new ArgumentException("公會名稱最多 128 個字元，不能含換行或控制字元。");
        cancellation.ThrowIfCancellationRequested();
        string source = document.Text;
        char[] mask = System.Buffers.ArrayPool<char>.Shared.Rent(source.Length);
        try
        {
            MapScriptTools.MaskInto(source, mask);
            var lines = ReadLines(source);
            var natives = new List<Declaration>();
            var functions = new List<Declaration>();
            var names = new HashSet<string>(StringComparer.Ordinal);
            bool inFunction = false, inGlobals = false;
            for (int li = 0; li < lines.Length; li++)
            {
                var line = lines[li];
                cancellation.ThrowIfCancellationRequested();
                ReadOnlySpan<char> codeSpan = mask.AsSpan(line.Offset, line.CodeLength).Trim();
                if (codeSpan.IsEmpty) continue;
                char c0 = codeSpan[0];
                if (c0 == 'e')
                {
                    if (codeSpan.SequenceEqual("endfunction")) { if (!inFunction) throw Invalid(line, "多餘的 endfunction"); inFunction = false; continue; }
                    if (codeSpan.SequenceEqual("endglobals")) { if (!inGlobals) throw Invalid(line, "多餘的 endglobals"); inGlobals = false; continue; }
                    continue;
                }
                if (c0 == 'g')
                {
                    if (codeSpan.SequenceEqual("globals")) { if (inFunction || inGlobals || functions.Count > 0) throw Invalid(line, "globals 區塊位置無效"); inGlobals = true; }
                    continue;
                }
                if (c0 is not ('f' or 'n' or 'c')) continue;
                if (!codeSpan.StartsWith("function") && !codeSpan.StartsWith("native") && !codeSpan.StartsWith("constant")) continue;

                string lineCode = new string(mask, line.Offset, line.CodeLength);
                Match native = Native.Match(lineCode);
                Match function = native.Success ? Match.Empty : Function.Match(lineCode);
                if (native.Success || function.Success)
                {
                    if (inFunction || inGlobals) throw Invalid(line, "函式宣告位於另一個區塊內");
                    Match declaration = native.Success ? native : function;
                    if (!names.Add(declaration.Groups["name"].Value)) throw Invalid(line, "函式或 native 重複宣告");
                    if (!ValidArguments(declaration.Groups["args"].Value)) throw Invalid(line, "參數宣告無法識別");
                    if (native.Success) natives.Add(new(line, native));
                    else { functions.Add(new(line, function)); inFunction = true; }
                }
                else if (DeclarationStart.IsMatch(codeSpan.ToString()))
                    throw Invalid(line, "只支援標準單行 JASS 宣告；請先編譯 vJASS/cJASS");
            }
            if (inFunction || inGlobals) throw new InvalidDataException("腳本有未結束的 function 或 globals 區塊。");
            if (functions.Count == 0) throw new InvalidDataException("找不到 JASS 函式；Lua、二進位及未編譯腳本不支援此功能。");
            int firstBreak = source.AsSpan().IndexOfAny('\r', '\n');
            string newline = firstBreak >= 0 && source[firstBreak] == '\r'
                ? (firstBreak + 1 < source.Length && source[firstBreak + 1] == '\n' ? "\r\n" : "\r") : "\n";
            var edits = new List<Edit>();
            var changes = new List<MapPlatformChange>();
            if (options.Mode == MapPlatformMode.Platform11)
                RewritePlatform11(source, mask, lines, functions, options, edits, changes, cancellation);
            else
            {
                if (options.Mode == MapPlatformMode.RemoveFeedback)
                    RewriteFeedbackFunctions(source, mask, lines, functions, newline, edits, changes, cancellation);
                var handles = new HashSet<string>(HandleTypes.Split(' '), StringComparer.Ordinal);
                var typeList = new List<Match>();
                for (int i = 0; i < lines.Length; i++)
                {
                    var ln = lines[i];
                    ReadOnlySpan<char> trimmed = mask.AsSpan(ln.Offset, ln.CodeLength).TrimStart();
                    if (trimmed.StartsWith("type") && (trimmed.Length == 4 || trimmed[4] is ' ' or '\t'))
                    {
                        Match tm = Type.Match(new string(mask, ln.Offset, ln.CodeLength));
                        if (tm.Success) typeList.Add(tm);
                    }
                }
                var types = typeList.ToArray();
                // Resolve aliases iteratively; a cycle/unknown base never becomes a handle.
                for (int remaining = types.Length; remaining > 0; remaining--)
                {
                    bool added = false;
                    foreach (var type in types)
                        if (handles.Contains(type.Groups["base"].Value)) added |= handles.Add(type.Groups["name"].Value);
                    if (!added) break;
                }
                var stubs = new StringBuilder();
                var replaced = new List<string>();
                foreach (var declaration in natives)
                {
                    cancellation.ThrowIfCancellationRequested();
                    string name = declaration.Match.Groups["name"].Value, type = declaration.Match.Groups["type"].Value;
                    if (options.Mode == MapPlatformMode.Official && !OfficialTypes.ContainsKey(name) ||
                        options.Mode == MapPlatformMode.Lan && !ExternalApi(name) ||
                        options.Mode == MapPlatformMode.RemoveFeedback && !FeedbackApis.ContainsKey(name)) continue;
                    if (options.Mode == MapPlatformMode.Official && type != OfficialTypes[name])
                        throw Invalid(declaration.Line, name + " 回傳型別與平台介面不符");
                    if (options.Mode == MapPlatformMode.RemoveFeedback) ValidateFeedbackSignature(declaration);
                    if (declaration.Line.Offset >= functions[0].Line.Offset)
                        throw Invalid(declaration.Line, "native 宣告位於函式之後，無法安全重排");
                    string value = options.Mode == MapPlatformMode.RemoveFeedback ? FeedbackApis[name].Value :
                        options.Mode == MapPlatformMode.Official ? OfficialValue(name, document, options) : type switch
                    {
                        "boolean" => "true", "integer" => Number(options.MapLevel), "real" => "99.0",
                        "nothing" => "", "string" => "null", _ when handles.Contains(type) => "null",
                        _ => throw Invalid(declaration.Line, "不支援的回傳型別：" + type)
                    };
                    string header = source.Substring(declaration.Line.Offset, declaration.Line.CodeLength);
                    Group keyword = declaration.Match.Groups["keyword"];
                    header = header.Remove(keyword.Index, keyword.Length).Insert(keyword.Index, "function");
                    stubs.Append(header).Append(newline);
                    if (options.Mode == MapPlatformMode.RemoveFeedback) stubs.Append(FeedbackBody(value, newline));
                    else {
                        stubs.Append("    return");
                        if (value.Length > 0) stubs.Append(' ').Append(value);
                        stubs.Append(newline);
                    }
                    stubs.Append("endfunction").Append(newline).Append(newline);
                    edits.Add(new(declaration.Line.Offset, declaration.Line.OriginalLength, ""));
                    replaced.Add(name);
                    changes.Add(new(declaration.Line.Number, name, options.Mode == MapPlatformMode.RemoveFeedback
                        ? "去除反饋訊息；native → 本地函式；" + (value.Length == 0 ? "清空函式內容" : "回傳 " + value)
                        : "native → 本地函式；回傳 " + (value.Length == 0 ? "nothing" : value)));
                }
                if (stubs.Length > 0)
                {
                    // JASS requires globals and all declarations before functions.
                    // Global initializers cannot call a stub inserted after globals.
                    bool globals = false;
                    var references = Pattern(@"\b(?:" + string.Join("|", replaced.Select(Regex.Escape)) + @")\b");
                    for (int li = 0; li < lines.Length; li++)
                    {
                        var line = lines[li];
                        ReadOnlySpan<char> trimmed = mask.AsSpan(line.Offset, line.CodeLength).Trim();
                        if (trimmed.SequenceEqual("globals")) { globals = true; continue; }
                        if (trimmed.SequenceEqual("endglobals")) { globals = false; continue; }
                        if (globals && references.IsMatch(new string(mask, line.Offset, line.CodeLength)))
                            throw Invalid(line, "全域變數初始化引用待替換 API；請先手動調整初始化順序");
                    }
                    edits.Add(new(functions[0].Line.Offset, 0, stubs.ToString()));
                }
            }
            cancellation.ThrowIfCancellationRequested();
            string preview;
            if (edits.Count == 0)
            {
                preview = source;
            }
            else
            {
                var result = new StringBuilder(source.Length);
                int position = 0;
                foreach (var edit in edits.OrderBy(e => e.Offset))
                {
                    cancellation.ThrowIfCancellationRequested();
                    if (edit.Offset < position) throw new InvalidDataException("腳本修改範圍重疊，無法產生預覽。");
                    result.Append(source, position, edit.Offset - position).Append(edit.Text);
                    position = edit.Offset + edit.Length;
                }
                result.Append(source, position, source.Length - position);
                preview = result.ToString();
            }
            // Validate encoding before touching the UI draft. Original bytes stay intact.
            _ = document.Encode(preview);
            return new(preview, changes.OrderBy(c => c.Line).ToArray());
        }
        finally
        {
            System.Buffers.ArrayPool<char>.Shared.Return(mask);
        }
    }

    private static void RewriteFeedbackFunctions(string source, char[] mask, Line[] lines, List<Declaration> functions, string newline,
        List<Edit> edits, List<MapPlatformChange> changes, CancellationToken cancellation)
    {
        var targets = functions.Where(d => FeedbackApis.ContainsKey(d.Match.Groups["name"].Value))
            .ToDictionary(d => d.Line.Offset);
        Declaration? current = null;
        for (int li = 0; li < lines.Length; li++)
        {
            var line = lines[li];
            cancellation.ThrowIfCancellationRequested();
            if (targets.TryGetValue(line.Offset, out var declaration)) { ValidateFeedbackSignature(declaration); current = declaration; continue; }
            if (current == null || !mask.AsSpan(line.Offset, line.CodeLength).Trim().SequenceEqual("endfunction")) continue;
            string name = current.Match.Groups["name"].Value, value = FeedbackApis[name].Value;
            int start = current.Line.Offset + current.Line.OriginalLength, length = line.Offset - start;
            ReadOnlySpan<char> origSpan = source.AsSpan(current.Line.Offset, current.Line.OriginalLength);
            string ending = origSpan.EndsWith("\r\n", StringComparison.Ordinal) ? "\r\n" :
                origSpan.EndsWith("\r", StringComparison.Ordinal) ? "\r" : origSpan.EndsWith("\n", StringComparison.Ordinal) ? "\n" : newline;
            string body = FeedbackBody(value, ending);
            if (!source.AsSpan(start, length).SequenceEqual(body.AsSpan()))
            {
                edits.Add(new(start, length, body));
                changes.Add(new(current.Line.Number, name, "去除反饋訊息；" + (value.Length == 0 ? "清空函式內容" : "回傳 " + value)));
            }
            current = null;
        }
    }
    private static string FeedbackBody(string value, string newline) => value.Length == 0 ? newline : "    return " + value + newline;
    private static void ValidateFeedbackSignature(Declaration declaration)
    {
        string name = declaration.Match.Groups["name"].Value;
        var expected = FeedbackApis[name];
        string arguments = string.Join(",", declaration.Match.Groups["args"].Value.Split(',')
            .Select(a => a.Trim().Split(new[] { ' ', '\t' }, StringSplitOptions.RemoveEmptyEntries)[0]));
        if (declaration.Match.Groups["type"].Value != expected.Type || arguments != expected.Arguments)
            throw Invalid(declaration.Line, name + " 的參數或回傳型別與介面不符");
    }

    private static void RewritePlatform11(string source, char[] mask, Line[] lines, List<Declaration> functions, MapPlatformOptions options,
        List<Edit> edits, List<MapPlatformChange> changes, CancellationToken cancellation)
    {
        var headers = functions.ToDictionary(d => d.Line.Offset);
        string name = "", type = "";
        for (int li = 0; li < lines.Length; li++)
        {
            var line = lines[li];
            cancellation.ThrowIfCancellationRequested();
            if (headers.TryGetValue(line.Offset, out var function))
            {
                name = function.Match.Groups["name"].Value; type = function.Match.Groups["type"].Value; continue;
            }
            ReadOnlySpan<char> codeSpan = mask.AsSpan(line.Offset, line.CodeLength);
            ReadOnlySpan<char> trimmed = codeSpan.Trim();
            if (trimmed.SequenceEqual("endfunction")) { name = type = ""; continue; }
            if (name.Length == 0 || trimmed.IsEmpty) continue;
            char c0 = trimmed[0];
            if (c0 == 'r' && trimmed.StartsWith("return"))
            {
                string lineCode = new string(mask, line.Offset, line.CodeLength);
                var match = StoredReturn.Match(lineCode);
                if (match.Success)
                {
                    string call = match.Groups["call"].Value;
                    bool replace = call == "GetStoredInteger" && type == "integer" &&
                        (options.RewriteAllStoredIntegers || name.StartsWith("YDWERPGBilling", StringComparison.Ordinal)) ||
                        call == "HaveStoredInteger" && type == "boolean" &&
                        (name == "YDWERPGBillingHasStatus" || ContainsStatusLiteral(source.Substring(line.Offset, CodeEnd(codeSpan))));
                    if (replace)
                    {
                        int end = CodeEnd(codeSpan);
                        int start = codeSpan.IndexOf("return", StringComparison.Ordinal) + 6;
                        RequireClosedCall(line, codeSpan, match.Length - 1);
                        string value = call == "GetStoredInteger" ? Number(options.MapLevel) : "true";
                        edits.Add(new(line.Offset + start, end - start, " " + value + " "));
                        changes.Add(new(line.Number, name, call + " 回傳 → " + value));
                    }
                }
            }
            else if (options.RemovePlayerDefeatCalls && c0 == 'c' && trimmed.StartsWith("call"))
            {
                string lineCode = new string(mask, line.Offset, line.CodeLength);
                var match = DefeatCall.Match(lineCode);
                if (match.Success)
                {
                    int close = RequireClosedCall(line, codeSpan, match.Length - 1);
                    if (!codeSpan[(close + 1)..].Trim().IsEmpty) throw Invalid(line, "移除玩家呼叫後含額外程式碼");
                    edits.Add(new(line.Offset, line.OriginalLength, ""));
                    changes.Add(new(line.Number, name, "移除 " + match.Groups["call"].Value + " 呼叫"));
                }
            }
        }
    }
    private static int CodeEnd(ReadOnlySpan<char> code)
    {
        int end = code.Length;
        while (end > 0 && char.IsWhiteSpace(code[end - 1])) end--;
        return end;
    }
    private static int RequireClosedCall(Line line, ReadOnlySpan<char> code, int opening)
    {
        int depth = 0;
        for (int i = opening; i < code.Length; i++)
        {
            if (code[i] == '(') depth++;
            else if (code[i] == ')' && --depth == 0) return i;
        }
        throw Invalid(line, "呼叫的括號不完整，無法產生預覽");
    }
    private static bool ContainsStatusLiteral(string source)
    {
        // The original rule checks UTF-8 Chinese bytes, even in an otherwise GBK file.
        // Accept decoded Chinese and the original rule's byte-preserving UTF-8.
        foreach (Match literal in Literal.Matches(source))
        {
            string value = literal.Value;
            if (value.Contains("状态", StringComparison.Ordinal) || value.Contains("狀態", StringComparison.Ordinal) ||
                value.Contains(StatusSimplifiedLatin1, StringComparison.Ordinal) ||
                value.Contains(StatusTraditionalLatin1, StringComparison.Ordinal)) return true;
        }
        return false;
    }
    private static string OfficialValue(string name, MapTextDocument document, MapPlatformOptions options) => name switch
    {
        "DzAPI_Map_GetMapLevel" => Number(options.MapLevel),
        "RequestExtraIntegerData" => Number(options.ExtraInteger),
        "DzAPI_Map_GetGuildName" => Quote(options.GuildName, document),
        "DzAPI_Map_GetGuildRole" => Number(options.GuildRole),
        "DzAPI_Map_GetServerValueErrorCode" => "0",
        _ => "true"
    };
    private static string Quote(string value, MapTextDocument document)
    {
        if (document.Encoding.CodePage == 28591) value = Encoding.Latin1.GetString(new UTF8Encoding(false, true).GetBytes(value));
        return "\"" + value.Replace("\\", "\\\\", StringComparison.Ordinal).Replace("\"", "\\\"", StringComparison.Ordinal) + "\"";
    }
    private static bool ExternalApi(string name) => name.StartsWith("Dz", StringComparison.Ordinal) ||
        name.StartsWith("EX", StringComparison.Ordinal) || name.StartsWith("Request", StringComparison.Ordinal);
    private static string Number(int value) => value == int.MinValue ? "(-2147483647 - 1)" : value.ToString(CultureInfo.InvariantCulture);
    private static bool ValidArguments(string args)
    {
        if (args.Trim() == "nothing") return true;
        var names = new HashSet<string>(StringComparer.Ordinal);
        foreach (string argument in args.Split(','))
        {
            var match = ArgumentDeclaration.Match(argument);
            if (!match.Success || match.Groups["type"].Value == "nothing" || !names.Add(match.Groups["name"].Value)) return false;
        }
        return true;
    }
    private static InvalidDataException Invalid(Line line, string reason) => new($"第 {line.Number} 行：{reason}。原地圖尚未修改。");
    private static Line[] ReadLines(string source)
    {
        var list = new List<Line>(Math.Max(64, source.Length / 40));
        ReadOnlySpan<char> span = source.AsSpan();
        int offset = 0, number = 1;
        while (offset < span.Length)
        {
            int rel = span[offset..].IndexOfAny('\r', '\n');
            int end = rel < 0 ? span.Length : offset + rel;
            int after = end;
            if (after < span.Length)
            {
                after++;
                if (span[end] == '\r' && after < span.Length && span[after] == '\n') after++;
            }
            list.Add(new Line(offset, after - offset, end - offset, number++));
            offset = after;
        }
        return list.ToArray();
    }
}
