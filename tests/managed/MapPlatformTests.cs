using System.IO;
using System.Text;
using war3launcherWPF.Services;

internal static class MapPlatformTests
{
    public const string FeedbackScript = """
        globals
        string untouched = "function DzAPI_Map_GetServerValue takes player p,string k returns string"
        endglobals
        function DzAPI_Map_SaveServerValue takes player whichPlayer,string key,string value returns boolean
        local integer token = 5
        if key == "skip" then
        call BJDebugMsg("save feedback")
        return false
        endif
        return false
        endfunction
        function DzAPI_Map_GetServerValue takes player whichPlayer,string key returns string
        local string data = "remote"
        call BJDebugMsg("get feedback")
        return data
        endfunction
        function DzAPI_Map_Stat_SetStat takes player whichPlayer,string key,string value returns nothing
        call BJDebugMsg("stat feedback")
        endfunction
        // function DzAPI_Map_Stat_SetStat takes player whichPlayer,string key,string value returns nothing
        function DzAPI_Map_SaveServerValueExtra takes nothing returns boolean
        return false
        endfunction
        function main takes nothing returns nothing
        local boolean saved = DzAPI_Map_SaveServerValue(Player(0), "key", "value")
        local string data = DzAPI_Map_GetServerValue(Player(0), "key")
        call DzAPI_Map_Stat_SetStat(Player(0), "key", "value")
        call BJDebugMsg("unchanged")
        endfunction
        """ + "\n";
    public const string FeedbackDeclarations = """
        native DzAPI_Map_SaveServerValue takes player whichPlayer,string key,string value returns boolean
        native DzAPI_Map_GetServerValue takes player whichPlayer,string key returns string
        native DzAPI_Map_Stat_SetStat takes player whichPlayer,string key,string value returns nothing
        """ + "\n";
    private const string FeedbackNativeScript = FeedbackDeclarations + """
        native DzAPI_Map_GetMapLevel takes player p returns integer
        globals
        integer marker = 0
        endglobals
        function main takes nothing returns nothing
        local boolean saved = DzAPI_Map_SaveServerValue(Player(0), "key", "value")
        local string data = DzAPI_Map_GetServerValue(Player(0), "key")
        call DzAPI_Map_Stat_SetStat(Player(0), "key", "value")
        endfunction
        """ + "\n";
    public const string OfficialScript = """
        // native DzAPI_Map_GetMapLevel takes nothing returns integer
        native DzAPI_Map_GetMapLevel takes player p returns integer // level
        constant native DzAPI_Map_HasMallItem takes player p, string key returns boolean
        native RequestExtraBooleanData takes integer id returns boolean
        native RequestExtraIntegerData takes integer id returns integer
        native DzAPI_Map_GetGuildName takes player p returns string
        native DzAPI_Map_GetGuildRole takes player p returns integer
        native DzAPI_Map_IsRPGLobby takes nothing returns boolean
        native DzAPI_Map_GetServerValueErrorCode takes nothing returns integer
        native UnrelatedApi takes nothing returns integer
        globals
        string text = "native DzAPI_Map_GetMapLevel takes nothing returns integer"
        integer value = 1
        endglobals
        function Caller takes nothing returns integer
        return DzAPI_Map_GetMapLevel(Player(0))
        endfunction
        function main takes nothing returns nothing
        local integer i = Caller()
        endfunction
        """ + "\n";
    private const string ElevenScript = """
        globals
        gamecache cache = null
        endglobals
        function YDWERPGBillingGetLevel takes nothing returns integer
        return GetStoredInteger(cache, "map", "level") // retain
        endfunction
        function YDWERPGBillingHasStatus takes nothing returns boolean
        return HaveStoredInteger(cache, "map", "paid")
        endfunction
        function Status takes nothing returns boolean
        return HaveStoredInteger(cache, "map", "状态")
        endfunction
        function SaveCount takes nothing returns integer
        return GetStoredInteger(cache, "map", "count")
        endfunction
        function NoStatus takes nothing returns boolean
        return HaveStoredInteger(cache, "map", "normal") // "状态" only a comment
        endfunction
        function main takes nothing returns nothing
        // call RemovePlayer(Player(0), PLAYER_GAME_RESULT_DEFEAT)
        call BJDebugMsg("call RemovePlayer(Player(0), PLAYER_GAME_RESULT_DEFEAT)")
        call RemovePlayer(Player(0), PLAYER_GAME_RESULT_DEFEAT)
        call CustomDefeatBJ(Player(0), "reason // and ) in a string")
        endfunction
        """ + "\n";
    private const string LanScript = """
        type localhandle extends handle
        native DzBool takes nothing returns boolean
        native EXInt takes nothing returns integer
        native RequestReal takes nothing returns real
        native DzString takes nothing returns string
        native DzHandle takes nothing returns localhandle
        native EXUnit takes nothing returns unit
        native DzAbility takes nothing returns ability
        native DzNothing takes nothing returns nothing
        native OtherEXName takes nothing returns integer
        native Other takes integer DzParameter returns integer
        globals
        integer marker = 0
        endglobals
        function main takes nothing returns nothing
        local boolean b = DzBool()
        local integer i = EXInt()
        local real r = RequestReal()
        local string s = DzString()
        local localhandle h = DzHandle()
        local unit u = EXUnit()
        local ability a = DzAbility()
        call DzNothing()
        endfunction
        """ + "\n";

    public static void Run(string fixture, Action<bool, string> check, string? syntaxOutput = null)
    {
        static MapTextDocument Document(string source) => MapTextDocument.Decode(new UTF8Encoding(false, true).GetBytes(source));
        static bool Reject(string source, MapPlatformOptions options)
        {
            try { MapPlatformCompatibility.Analyze(Document(source), options); return false; }
            catch (Exception ex) when (ex is ArgumentException or InvalidDataException) { return true; }
        }
        var options = new MapPlatformOptions { MapLevel = 42, ExtraInteger = 17, GuildName = "Guild \"A\" \\ B", GuildRole = 3 };
        var original = Document(OfficialScript);
        var official = MapPlatformCompatibility.Analyze(original, options);
        check(official.Changes.Count == 8, "platform official replaces exactly eight known native declarations");
        check(official.Text.Contains("return 42") && official.Text.Contains("return 17") && official.Text.Contains("return 3") &&
            official.Text.Contains(@"return ""Guild \""A\"" \\ B"""), "platform parameters and guild JASS string escaping");
        check(official.Text.IndexOf("endglobals", StringComparison.Ordinal) < official.Text.IndexOf("function DzAPI_Map_GetMapLevel", StringComparison.Ordinal) &&
            official.Text.IndexOf("function DzAPI_Map_GetMapLevel", StringComparison.Ordinal) < official.Text.IndexOf("function Caller", StringComparison.Ordinal),
            "platform stubs follow globals and precede every existing caller");
        check(official.Text.Contains("native UnrelatedApi") && official.Text.Contains("// native DzAPI_Map_GetMapLevel") &&
            official.Text.Contains("string text = \"native DzAPI_Map_GetMapLevel") && official.Text.Contains("returns integer // level"),
            "platform retains unrelated natives, comments and strings");
        check(official.Text.Contains("constant function DzAPI_Map_HasMallItem"), "platform preserves constant declarations");
        check(official.Changes[0].Line == 2 && official.Changes[0].Function == "DzAPI_Map_GetMapLevel", "platform reports original source lines and exact names");
        var twice = MapPlatformCompatibility.Analyze(Document(official.Text), options);
        check(twice.Changes.Count == 0 && twice.Text == official.Text, "platform conversion is idempotent");
        var crlf = MapPlatformCompatibility.Analyze(Document(OfficialScript.Replace("\n", "\r\n")), options);
        check(!crlf.Text.Replace("\r\n", "").Contains('\n'), "platform preserves CRLF line endings");
        var cr = MapPlatformCompatibility.Analyze(Document(OfficialScript.Replace("\n", "\r")), options);
        check(cr.Changes.Count == 8 && !cr.Text.Contains('\n'), "platform supports CR-only protected map statement separators");
        var mixedLines = MapPlatformCompatibility.Analyze(Document(OfficialScript.Replace("endglobals\n", "endglobals\r")
            .Replace("integer value = 1\n", "integer value = 1\r\n")), options);
        check(mixedLines.Changes.Count == 8 && mixedLines.Text.Contains("integer value = 1\r\nendglobals\r"),
            "platform retains mixed CR/LF/CRLF separators in original content");
        var noChange = MapPlatformCompatibility.Analyze(Document("function main takes nothing returns nothing\nendfunction"), options);
        check(noChange.Changes.Count == 0 && noChange.Text.EndsWith("endfunction"), "platform no match retains all bytes including absent final newline");
        var signed = MapPlatformCompatibility.Analyze(original, options with { MapLevel = int.MinValue, ExtraInteger = int.MaxValue });
        check(signed.Text.Contains("return (-2147483647 - 1)") && signed.Text.Contains("return 2147483647"), "platform preserves signed JASS integer limits");
        var bom = new MapTextDocument(original.Text, new UTF8Encoding(true, true), true);
        check(bom.Encode(MapPlatformCompatibility.Analyze(bom, options).Text).AsSpan().StartsWith(new byte[] { 239, 187, 191 }),
            "platform preserves original BOM");
        Encoding.RegisterProvider(CodePagesEncodingProvider.Instance);
        var latin = Encoding.GetEncoding(28591, EncoderFallback.ExceptionFallback, DecoderFallback.ExceptionFallback);
        var mixed = new MapTextDocument(OfficialScript + "// original bytes: " + latin.GetString(new byte[] { 0xCC, 0x94, 0xFE, 0x81 }) + "\n", latin, false);
        var mixedPlan = MapPlatformCompatibility.Analyze(mixed, options with { GuildName = "汽水公會" });
        byte[] mixedBytes = mixed.Encode(mixedPlan.Text);
        check(mixedBytes.AsSpan().IndexOf(new byte[] { 0xCC, 0x94, 0xFE, 0x81 }) >= 0 &&
            mixedBytes.AsSpan().IndexOf(Encoding.UTF8.GetBytes("汽水公會")) >= 0,
            "platform mixed-byte script preserves original bytes and inserts UTF8 guild literal");
        var ascii = new MapTextDocument(OfficialScript, Encoding.GetEncoding(20127, EncoderFallback.ExceptionFallback, DecoderFallback.ExceptionFallback), false);
        bool lossy = false;
        try { MapPlatformCompatibility.Analyze(ascii, options with { GuildName = "公會" }); } catch (EncoderFallbackException) { lossy = true; }
        check(lossy, "platform refuses lossy source encoding before exposing draft");
        check(Reject(OfficialScript, options with { GuildName = "bad\nname" }) &&
            Reject(OfficialScript, options with { GuildName = new string('x', 129) }), "platform rejects guild control characters and excessive length");
        check(Reject(OfficialScript, options with { Mode = (MapPlatformMode)99 }), "platform rejects unknown mode");
        check(Reject(OfficialScript.Replace("returns integer // level", "returns boolean // level"), options), "platform rejects known API return type mismatch");
        check(Reject(OfficialScript + "native DzAPI_Map_GetMapLevel takes nothing returns integer\n", options), "platform rejects duplicate function/native names");
        check(Reject(OfficialScript.Replace("integer value = 1", "integer value = DzAPI_Map_GetMapLevel(Player(0))"), options),
            "platform refuses global initializer referring to moved native");
        check(Reject(OfficialScript.Replace("function main", "native DzAPI_Map_GetMapLevel takes nothing returns integer\nfunction main"), options),
            "platform refuses unsafe declaration order");
        check(Reject(OfficialScript.Replace("takes player p returns integer", "takes player p, player p returns integer"), options), "platform rejects duplicate parameter names");
        check(Reject("function main takes\nnothing returns nothing\nendfunction\n", options), "platform rejects multiline/preprocessor declaration");
        check(Reject("function main takes nothing returns nothing\n", options), "platform rejects unclosed function");
        check(Reject("globals\ninteger n = 0\n", options), "platform rejects unclosed globals");
        check(Reject("function main takes nothing returns nothing\ncall BJDebugMsg(\"broken)\nendfunction\n", options), "platform rejects unclosed quoted literal");
        check(Reject("function main takes nothing returns nothing\nendfunction\nglobals\ninteger n = 0\nendglobals\n", options), "platform rejects globals after functions");
        using (var cancelled = new CancellationTokenSource())
        {
            cancelled.Cancel(); bool stopped = false;
            try { MapPlatformCompatibility.Analyze(original, options, cancelled.Token); } catch (OperationCanceledException) { stopped = true; }
            check(stopped, "platform cancellation stops before any edit");
        }
        var elevenOptions = options with { Mode = MapPlatformMode.Platform11 };
        var eleven = MapPlatformCompatibility.Analyze(Document(ElevenScript), elevenOptions);
        check(eleven.Changes.Count == 3 && eleven.Text.Contains("return 42  // retain"), "platform11 targets billing level and status returns");
        check(eleven.Text.Contains("return GetStoredInteger(cache, \"map\", \"count\")") &&
            eleven.Text.Contains("return HaveStoredInteger(cache, \"map\", \"normal\")") &&
            eleven.Text.Contains("call CustomDefeatBJ(Player(0)"), "platform11 default preserves unrelated saved values and defeat handling");
        var elevenFull = MapPlatformCompatibility.Analyze(Document(ElevenScript),
            elevenOptions with { RewriteAllStoredIntegers = true, RemovePlayerDefeatCalls = true });
        check(elevenFull.Changes.Count == 6 && !elevenFull.Text.Contains("return GetStoredInteger"), "platform11 opt-in original global integer rules");
        check(!elevenFull.Text.Contains("\ncall RemovePlayer(") && !elevenFull.Text.Contains("\ncall CustomDefeatBJ(") &&
            elevenFull.Text.Contains("// call RemovePlayer(") && elevenFull.Text.Contains("call BJDebugMsg(\"call RemovePlayer("),
            "platform11 removes actual defeat calls and preserves lookalikes");
        check(MapPlatformCompatibility.Analyze(Document(elevenFull.Text), elevenOptions with { RewriteAllStoredIntegers = true, RemovePlayerDefeatCalls = true }).Changes.Count == 0,
            "platform11 full conversion is idempotent");
        check(Reject(ElevenScript.Replace("return GetStoredInteger(cache, \"map\", \"level\")", "return GetStoredInteger(cache, \"map\", \"level\""), elevenOptions),
            "platform11 rejects incomplete call rather than hiding invalid code");
        string rawEleven = ElevenScript.Replace("状态", latin.GetString(Encoding.UTF8.GetBytes("状态")));
        check(MapPlatformCompatibility.Analyze(new(rawEleven, latin, false), elevenOptions).Changes.Count == 3,
            "platform11 finds original embedded UTF8 status bytes in raw-byte mode");
        var lanOptions = options with { Mode = MapPlatformMode.Lan };
        var lan = MapPlatformCompatibility.Analyze(Document(LanScript), lanOptions);
        check(lan.Changes.Count == 8 && lan.Text.Contains("return 99.0") && lan.Text.Contains("return null") && lan.Text.Contains("    return\n"),
            "platform LAN stubs boolean integer real string handle unit ability and nothing");
        check(lan.Text.Contains("native OtherEXName") && lan.Text.Contains("native Other takes integer DzParameter"), "platform LAN matches API names rather than parameter text/substrings");
        check(Reject(LanScript.Replace("returns localhandle", "returns unknown_type"), lanOptions), "platform LAN rejects unresolved return types");
        string alias = LanScript.Replace("type localhandle extends handle", "type localhandle extends anotherhandle\ntype anotherhandle extends handle");
        check(MapPlatformCompatibility.Analyze(Document(alias), lanOptions).Changes.Count == 8, "platform LAN resolves custom handle alias chains");
        check(MapPlatformCompatibility.Analyze(Document(lan.Text), lanOptions).Changes.Count == 0, "platform LAN conversion is idempotent");
        var feedbackOptions = options with { Mode = MapPlatformMode.RemoveFeedback };
        var feedback = MapPlatformCompatibility.Analyze(Document(FeedbackScript), feedbackOptions);
        check(feedback.Changes.Count == 3, "remove feedback changes exactly three existing functions");
        check(feedback.Text.Contains("function DzAPI_Map_SaveServerValue takes player whichPlayer,string key,string value returns boolean\n    return true\nendfunction") &&
            feedback.Text.Contains("function DzAPI_Map_GetServerValue takes player whichPlayer,string key returns string\n    return null\nendfunction") &&
            feedback.Text.Contains("function DzAPI_Map_Stat_SetStat takes player whichPlayer,string key,string value returns nothing\n\nendfunction"),
            "remove feedback emits the three requested function bodies and keeps original parameters");
        check(!feedback.Text.Contains("save feedback") && !feedback.Text.Contains("get feedback") && !feedback.Text.Contains("stat feedback") &&
            !feedback.Text.Contains("local integer token"), "remove feedback removes full old bodies including locals and side effects");
        check(feedback.Text.Contains("string untouched = \"function DzAPI_Map_GetServerValue") &&
            feedback.Text.Contains("// function DzAPI_Map_Stat_SetStat") &&
            feedback.Text.Contains("function DzAPI_Map_SaveServerValueExtra takes nothing returns boolean\nreturn false\nendfunction") &&
            feedback.Text.Contains("call BJDebugMsg(\"unchanged\")"), "remove feedback leaves strings comments similar names and callers unchanged");
        check(feedback.Changes.Select(c => c.Line).SequenceEqual(new[] { 4, 12, 17 }) &&
            feedback.Changes.All(c => c.Description.StartsWith("去除反饋訊息")), "remove feedback reports original lines and action name");
        var feedbackTwice = MapPlatformCompatibility.Analyze(Document(feedback.Text), feedbackOptions);
        check(feedbackTwice.Changes.Count == 0 && feedbackTwice.Text == feedback.Text, "remove feedback is idempotent for existing functions");
        var feedbackNative = MapPlatformCompatibility.Analyze(Document(FeedbackNativeScript), feedbackOptions);
        check(feedbackNative.Changes.Count == 3 && feedbackNative.Text.Contains("native DzAPI_Map_GetMapLevel") &&
            feedbackNative.Text.Contains("returns nothing\n\nendfunction") && !feedbackNative.Text.Contains("    return\n"),
            "remove feedback converts native declarations with an empty statistics function");
        check(feedbackNative.Text.IndexOf("endglobals", StringComparison.Ordinal) < feedbackNative.Text.IndexOf("function DzAPI_Map_SaveServerValue", StringComparison.Ordinal) &&
            feedbackNative.Text.IndexOf("function DzAPI_Map_SaveServerValue", StringComparison.Ordinal) < feedbackNative.Text.IndexOf("function main", StringComparison.Ordinal),
            "remove feedback native stubs retain valid JASS declaration order");
        check(MapPlatformCompatibility.Analyze(Document(feedbackNative.Text), feedbackOptions).Changes.Count == 0,
            "remove feedback is idempotent after native conversion");
        string mixedFeedback = FeedbackNativeScript.Replace("native DzAPI_Map_GetServerValue takes player whichPlayer,string key returns string\n", "")
            .Replace("function main", "function DzAPI_Map_GetServerValue takes player whichPlayer,string key returns string\nreturn \"remote\"\nendfunction\nfunction main");
        var feedbackMixed = MapPlatformCompatibility.Analyze(Document(mixedFeedback), feedbackOptions);
        check(feedbackMixed.Changes.Count == 3 && feedbackMixed.Text.Contains("return true") && feedbackMixed.Text.Contains("return null"),
            "remove feedback supports native and function forms in one script without overlapping edits");
        check(Reject(FeedbackScript.Replace("string value returns boolean", "integer value returns boolean"), feedbackOptions) &&
            Reject(FeedbackNativeScript.Replace("string key returns string", "string key returns integer"), feedbackOptions),
            "remove feedback rejects target argument or return type mismatch");
        var feedbackCr = MapPlatformCompatibility.Analyze(Document(FeedbackScript.Replace("\n", "\r")), feedbackOptions);
        check(feedbackCr.Changes.Count == 3 && !feedbackCr.Text.Contains('\n'), "remove feedback preserves CR-only source");
        var feedbackCrlf = MapPlatformCompatibility.Analyze(Document(FeedbackScript.Replace("\n", "\r\n")), feedbackOptions);
        check(feedbackCrlf.Changes.Count == 3 && !feedbackCrlf.Text.Replace("\r\n", "").Contains('\n'), "remove feedback preserves CRLF source");
        var feedbackRaw = new MapTextDocument(FeedbackScript + "// raw: " + latin.GetString(new byte[] { 0xCC, 0x94, 0xFE }) + "\n", latin, false);
        check(feedbackRaw.Encode(MapPlatformCompatibility.Analyze(feedbackRaw, feedbackOptions).Text).AsSpan().IndexOf(new byte[] { 0xCC, 0x94, 0xFE }) >= 0,
            "remove feedback retains unrelated mixed encoding bytes");
        var feedbackUtf16 = new MapTextDocument(FeedbackScript, new UnicodeEncoding(false, true, true), true);
        check(feedbackUtf16.Encode(MapPlatformCompatibility.Analyze(feedbackUtf16, feedbackOptions).Text).AsSpan().StartsWith(new byte[] { 255, 254 }),
            "remove feedback preserves UTF16 BOM");
        check(MapPlatformCompatibility.Analyze(Document(OfficialScript), feedbackOptions).Changes.Count == 0 &&
            MapPlatformCompatibility.Analyze(Document(FeedbackScript.Replace("DzAPI_Map_Stat_SetStat", "DifferentStat")), feedbackOptions).Changes.Count == 2,
            "remove feedback skips absent APIs and never fabricates unrelated declarations");
        VerifyFeedbackArchive(fixture, Document(FeedbackScript), feedback, check);
        VerifyArchive(fixture, original, official, check);
        if (syntaxOutput != null)
        {
            Directory.CreateDirectory(syntaxOutput);
            foreach (var pair in new[] { ("official", official), ("official-int-limits", signed), ("platform11", elevenFull), ("lan", lan),
                ("feedback-functions", feedback), ("feedback-natives", feedbackNative), ("feedback-mixed", feedbackMixed) })
                File.WriteAllText(Path.Combine(syntaxOutput, pair.Item1 + ".j"), pair.Item2.Text, new UTF8Encoding(false));
        }
    }
    private static void VerifyFeedbackArchive(string fixture, MapTextDocument original, MapPlatformPreview preview, Action<bool, string> check)
    {
        string root = Path.Combine(fixture, "feedback-map"); Directory.CreateDirectory(root);
        string script = Path.Combine(root, "source.j"), map = Path.Combine(root, "map.mpq");
        File.WriteAllBytes(script, original.Encode(original.Text));
        MapArchiveEditor.CreateArchive(map, files: new[] { (script, "war3map.j") });
        byte[] before = File.ReadAllBytes(map), changed = original.Encode(preview.Text);
        using var editor = new MapArchiveEditor(map) { ReadOnly = false };
        editor.WriteEntry("war3map.j", changed);
        check(editor.ReadEntry("war3map.j").SequenceEqual(changed) && File.ReadAllBytes(editor.LastBackup!).SequenceEqual(before),
            "remove feedback uses real MPQ commit with exact replacement and original backup");
    }
    private static void VerifyArchive(string fixture, MapTextDocument original, MapPlatformPreview preview, Action<bool, string> check)
    {
        string root = Path.Combine(fixture, "platform-map"); Directory.CreateDirectory(root);
        string script = Path.Combine(root, "source.j"), resource = Path.Combine(root, "untouched.bin"), map = Path.Combine(root, "map.mpq");
        File.WriteAllBytes(script, original.Encode(original.Text)); File.WriteAllBytes(resource, Enumerable.Range(0, 5000).Select(i => (byte)i).ToArray());
        MapArchiveEditor.CreateArchive(map, files: new[] { (script, @"Scripts\war3map.j"), (resource, @"models\untouched.bin") });
        using var editor = new MapArchiveEditor(map);
        byte[] before = File.ReadAllBytes(map), bytes = original.Encode(preview.Text);
        bool refused = false; try { editor.WriteEntry(@"Scripts\war3map.j", bytes); } catch (InvalidOperationException) { refused = true; }
        check(refused && File.ReadAllBytes(map).SequenceEqual(before), "platform preview cannot bypass map readonly guard");
        editor.ReadOnly = false; editor.WriteEntry(@"Scripts\war3map.j", bytes);
        check(editor.ReadEntry(@"Scripts\war3map.j").SequenceEqual(bytes) && File.ReadAllBytes(editor.LastBackup!).SequenceEqual(before),
            "platform commit reads back exact script and keeps original archive backup");
        check(editor.ReadEntry(@"models\untouched.bin").SequenceEqual(File.ReadAllBytes(resource)), "platform commit preserves unrelated resource bytes");
    }

    public static void Probe(string path, string output, Action<bool, string> check)
    {
        Directory.CreateDirectory(output);
        byte[] before = System.Security.Cryptography.SHA256.HashData(File.ReadAllBytes(path));
        using var archive = new MapArchiveEditor(path);
        var script = archive.GetEntries().Where(e => e.Name.Equals("war3map.j", StringComparison.OrdinalIgnoreCase) ||
            e.Name.Equals(@"Scripts\war3map.j", StringComparison.OrdinalIgnoreCase))
            .OrderBy(e => e.Name.Equals("war3map.j", StringComparison.OrdinalIgnoreCase) ? 0 : 1).ThenBy(e => e.Locale).First();
        var document = MapTextDocument.Decode(archive.ReadEntry(script.Name, script.Locale, 16 * 1024 * 1024));
        foreach (MapPlatformMode mode in Enum.GetValues<MapPlatformMode>())
        {
            var timer = System.Diagnostics.Stopwatch.StartNew();
            var preview = MapPlatformCompatibility.Analyze(document, new() { Mode = mode });
            Console.WriteLine($"PROBE {mode}: {preview.Changes.Count} changes, {timer.Elapsed.TotalMilliseconds:F0} ms, {document.EncodingDescription}");
            File.WriteAllBytes(Path.Combine(output, mode + ".j"), document.Encode(preview.Text));
            File.WriteAllText(Path.Combine(output, mode + "-changes.txt"), string.Join("\n", preview.Changes.Select(c => $"{c.Line}: {c.Function} {c.Description}")));
        }
        check(System.Security.Cryptography.SHA256.HashData(File.ReadAllBytes(path)).SequenceEqual(before),
            "platform readonly analysis of actual map preserves original archive SHA256");
    }
}
