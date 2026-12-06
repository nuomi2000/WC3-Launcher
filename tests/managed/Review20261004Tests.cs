using System.Globalization;
using System.IO;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using war3apienvWPF;
using war3launcherWPF.Config;
using war3launcherWPF.Services;
using war3launcherWPF.Services.Interfaces;
using war3launcherWPF.ViewModels;

internal static class Review20261004Tests
{
    public static void Run(string fixture, Action<bool, string> check)
    {
        MixedBom(check);
        LocaleExport(fixture, check);
        AliasResize(fixture, check);
        LegacyConfig(fixture, check);
        PackageFiles(fixture, check);
    }

    private static void MixedBom(Action<bool, string> check)
    {
        byte[] bytes = new byte[] { 0xEF, 0xBB, 0xBF }.Concat(Encoding.ASCII.GetBytes("call BJDebugMsg(\""))
            .Concat(new byte[] { 0x80, 0xCC, 0x94, 0xC8, 0x25 }).Concat(Encoding.ASCII.GetBytes("\")\r\n")).ToArray();
        try {
            var document = MapTextDocument.Decode(bytes);
            check(document.Encode(document.Text).SequenceEqual(bytes), "F3 mixed UTF-8 BOM script round-trips without losing the BOM or any payload byte");
            const string edit = "// edited\r\n";
            check(document.Encode(document.Text + edit).SequenceEqual(bytes.Concat(Encoding.ASCII.GetBytes(edit))),
                "F3 ASCII edits preserve mixed BOM script bytes");
            bool rejects = false;
            try { document.Encode(document.Text + "中文"); } catch (EncoderFallbackException) { rejects = true; }
            check(rejects, "F3 raw-byte BOM mode rejects lossy Unicode edits");
        } catch (DecoderFallbackException) {
            check(false, "F3 mixed UTF-8 BOM script round-trips without losing the BOM or any payload byte");
        }
        bool binary = false;
        try { MapTextDocument.Decode(bytes.Concat(new byte[] { 0 }).ToArray()); }
        catch (InvalidDataException) { binary = true; }
        catch (DecoderFallbackException) { }
        check(binary, "F3 BOM mixed-byte fallback still refuses binary NULs");
    }

    private static void LocaleExport(string fixture, Action<bool, string> check)
    {
        string path = Path.Combine(fixture, "review-locale.mpq");
        MapArchiveEditor.CreateArchive(path);
        using var editor = new MapArchiveEditor(path) { ReadOnly = false };
        editor.WriteEntry("a.txt", Encoding.ASCII.GetBytes("LOCALIZED"), 0x409);
        editor.WriteEntry("a.locale-409.txt", Encoding.ASCII.GetBytes("NEUTRAL"));
        var entries = editor.GetEntries().Where(e => !e.Name.StartsWith('(')).ToArray();
        foreach (bool reverse in new[] { false, true }) {
            string output = Path.Combine(fixture, "review-export-" + reverse);
            editor.ExtractEntries(reverse ? entries.Reverse() : entries, output);
            var content = Directory.GetFiles(output).Select(File.ReadAllText).ToArray();
            check(content.Length == 2 && content.Contains("LOCALIZED") && content.Contains("NEUTRAL"),
                "F2 locale exports retain both resources independently of enumeration order: " + reverse);
            editor.ExtractEntries(entries, output);
            content = Directory.GetFiles(output).Select(File.ReadAllText).ToArray();
            check(content.Length == 4 && content.Count(c => c == "NEUTRAL") == 2 && content.Count(c => c == "LOCALIZED") == 2,
                "F2 repeated exports preserve files already in the output folder");
            check(!Directory.GetFiles(output).Any(f => f.EndsWith(".exporting", StringComparison.Ordinal)), "F2 exports leave no temporary payload");
            using var canceled = new CancellationTokenSource(); canceled.Cancel();
            bool stopped = false;
            try { editor.ExtractEntries(entries, output, canceled.Token); } catch (OperationCanceledException) { stopped = true; }
            check(stopped && Directory.GetFiles(output).Length == 4, "F2 canceled export writes no additional resource");
        }
        string longName = new string('x', 200) + ".txt";
        editor.WriteEntry(longName, Encoding.ASCII.GetBytes("LONG NAME"));
        string longOutput = Path.Combine(fixture, "review-long-export");
        editor.ExtractEntries(editor.GetEntries().Where(e => e.Name == longName), longOutput);
        check(File.ReadAllText(Path.Combine(longOutput, longName)) == "LONG NAME", "F2 staging supports long resource names without extending their final filename");
    }

    private static void AliasResize(string fixture, Action<bool, string> check)
    {
        string path = Path.Combine(fixture, "review-alias.mpq");
        MapArchiveEditor.CreateArchive(path);
        using (var editor = new MapArchiveEditor(path) { ReadOnly = false }) {
            editor.WriteEntry("known.txt", Encoding.ASCII.GetBytes("SHARED PAYLOAD"));
            editor.WriteEntry("alias.txt", Encoding.ASCII.GetBytes("ORPHANED PAYLOAD"));
            var entries = editor.GetEntries();
            var known = entries.Single(e => e.Name == "known.txt");
            var alias = entries.Single(e => e.Name == "alias.txt");
            byte[] bytes = File.ReadAllBytes(path);
            byte[] table = editor.GetTable(true).SelectMany(row => new[] { row.Column1, row.Column2, row.Column3, row.Column4 }
                .SelectMany(cell => BitConverter.GetBytes(uint.Parse(cell[2..], NumberStyles.HexNumber)))).ToArray();
            BitConverter.GetBytes(known.BlockIndex).CopyTo(table, (int)alias.HashIndex * 16 + 12);
            EncryptTable(table, 0xC3AF3770).CopyTo(bytes, (int)BitConverter.ToUInt32(bytes, 16));
            File.WriteAllBytes(path, bytes);
        }
        using (var editor = new MapArchiveEditor(path) { ReadOnly = false }) {
            byte[] before = File.ReadAllBytes(path);
            editor.SetMaxFiles(editor.GetSummary().MaxFiles);
            check(File.ReadAllBytes(path).SequenceEqual(before), "F1 confirming the current capacity does not rebuild a protected alias index");
            string? previousBackup = editor.LastBackup;
            check(Encoding.ASCII.GetString(editor.ReadEntry("known.txt")) == "SHARED PAYLOAD" &&
                Encoding.ASCII.GetString(editor.ReadEntry("alias.txt")) == "SHARED PAYLOAD", "F1 alias fixture is valid and both names resolve before resize");
            bool refused = false;
            try { editor.SetMaxFiles(16384); } catch (IOException) { refused = true; }
            check(refused && File.ReadAllBytes(path).SequenceEqual(before) && editor.LastBackup == previousBackup,
                "F1 unsafe alias index resize is rejected without committing or changing the original map");
            try {
                check(Encoding.ASCII.GetString(editor.ReadEntry("known.txt")) == "SHARED PAYLOAD" &&
                    Encoding.ASCII.GetString(editor.ReadEntry("alias.txt")) == "SHARED PAYLOAD", "F1 both alias mappings remain readable after rejected resize");
            } catch (IOException) { check(false, "F1 both alias mappings remain readable after rejected resize"); }
            check(!Directory.GetFiles(fixture, "review-alias.mpq.editing-*").Any(), "F1 rejected resize cleans its transaction copy");
        }
        string ordinary = Path.Combine(fixture, "review-normal.mpq");
        MapArchiveEditor.CreateArchive(ordinary);
        using var normal = new MapArchiveEditor(ordinary) { ReadOnly = false };
        normal.WriteEntry("a.txt", Encoding.ASCII.GetBytes("NORMAL"));
        normal.SetMaxFiles(16384);
        check(normal.GetSummary().MaxFiles == 16384 && Encoding.ASCII.GetString(normal.ReadEntry("a.txt")) == "NORMAL",
            "F1 ordinary MPQ capacity resize still works");
    }

    private static void LegacyConfig(string fixture, Action<bool, string> check)
    {
        string folder = Path.Combine(fixture, "review-legacy-config"); Directory.CreateDirectory(folder);
        string path = Path.Combine(folder, "config.json");
        foreach (bool enabled in new[] { true, false }) {
            var config = ConfigValidator.GetDefaultConfig(); config.Name = "Fixture player";
            string json = JsonSerializer.Serialize(config);
            File.WriteAllText(path, json[..^1] + ",\"LegacyExtensionLoading\":" + (enabled ? "true" : "false") + "}");
            var service = new ConfigService(new NullLogger(), path);
            service.SaveConfigAsync(service.LoadConfigAsync().GetAwaiter().GetResult()).GetAwaiter().GetResult();
            check(HasLegacy(path, enabled), "F4 ConfigService preserves the explicit legacy extension mode: " + enabled);
            var model = new MainViewModel(new NoVpn(), service, null!, new NullLogger(), folder);
            model.Initialization.GetAwaiter().GetResult();
            model.ShowTradeEnabled = !model.ShowTradeEnabled;
            model.SaveConfigAsync().GetAwaiter().GetResult();
            check(HasLegacy(path, enabled), "F4 MainViewModel preserves legacy mode while saving other settings: " + enabled);
        }
        static bool HasLegacy(string path, bool expected) {
            using var doc = JsonDocument.Parse(File.ReadAllText(path));
            return doc.RootElement.TryGetProperty("LegacyExtensionLoading", out var value) && value.GetBoolean() == expected;
        }
    }

    private static void PackageFiles(string fixture, Action<bool, string> check)
    {
        string package = Path.Combine(fixture, "review-package"), game = Path.Combine(fixture, "review-game");
        Directory.CreateDirectory(package); Directory.CreateDirectory(game);
        File.WriteAllText(Path.Combine(game, "War3.exe"), "inert game marker");
        File.WriteAllText(Path.Combine(game, "魔獸啟動器.exe"), "installed marker");
        string[] docs = ["MAP-EDITOR.md", "NATIVE-SOURCE.md", "PLATFORM-PLAYER-NAME.md", "SodaFat-source.zip"];
        var files = new List<CleanupFile>();
        foreach (string name in docs.Concat(new[] { "API環境安裝.exe", "root/魔獸啟動器.exe" })) {
            string path = Path.Combine(package, name); Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            File.WriteAllText(path, "inert package marker");
            files.Add(new(name, new FileInfo(path).Length, Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(path)))));
        }
        File.WriteAllText(Path.Combine(package, "manifest.json"), JsonSerializer.Serialize(files));
        try { check(PackageCleanup.Prepare(package, game).Files.Length == 7, "F5 current package documents and source ZIP are accepted by cleanup preflight"); }
        catch (InvalidDataException) { check(false, "F5 current package documents and source ZIP are accepted by cleanup preflight"); }
        foreach (string directory in new[] { "war3launch", "Fonts/Unicode", "resource" }) Directory.CreateDirectory(Path.Combine(package, directory));
        File.WriteAllText(Path.Combine(package, "Fonts/Unicode/source.ttf"), "font marker");
        File.WriteAllText(Path.Combine(package, "resource/themes.json"), "theme marker");
        bool rejected = false;
        try { InstallationPreflight.Validate(package, game, "u0"); }
        catch (FileNotFoundException) { rejected = true; }
        check(rejected, "F6 incomplete package missing built-in loader and launch executable fails before installation");
    }

    private static byte[] EncryptTable(byte[] input, uint key)
    {
        uint[] crypt = new uint[0x500]; uint seed = 0x00100001;
        unchecked {
            for (uint i = 0; i < 0x100; i++) for (uint j = 0; j < 5; j++) {
                seed = (seed * 125 + 3) % 0x2AAAAB; uint high = (seed & 0xFFFF) << 16;
                seed = (seed * 125 + 3) % 0x2AAAAB; crypt[i + j * 0x100] = high | (seed & 0xFFFF);
            }
            byte[] output = new byte[input.Length]; uint state = 0xEEEEEEEE;
            for (int i = 0; i < input.Length; i += 4) {
                uint plain = BitConverter.ToUInt32(input, i); state += crypt[0x400 + (key & 0xFF)];
                BitConverter.GetBytes(plain ^ (key + state)).CopyTo(output, i);
                key = ((~key << 21) + 0x11111111) | (key >> 11); state = plain + state + (state << 5) + 3;
            }
            return output;
        }
    }
    private sealed class NoVpn : IRadminService
    {
        public Task<RadminStatus> GetStatusAsync() => Task.FromResult(new RadminStatus());
        public Task StartAsync() => Task.CompletedTask;
        public Task StopAsync() => Task.CompletedTask;
    }
    private sealed class NullLogger : ILogger
    {
        public void LogInformation(string message) { }
        public void LogWarning(string message) { }
        public void LogError(string message, Exception? exception = null) { }
        public void LogDebug(string message) { }
    }
}
