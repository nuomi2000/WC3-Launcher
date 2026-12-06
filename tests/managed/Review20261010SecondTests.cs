using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using war3launcherWPF.Services;
using war3launcherWPF.ViewModels;

internal static class Review20261010SecondTests
{
    public static void Run(string fixture, Action<bool, string> check)
    {
        foreach (bool table in new[] { false, true }) {
            string map = Path.Combine(fixture, table ? "Oct10-table-export.w3x" : "Oct10-list-export.w3x");
            MapArchiveEditor.CreateArchive(map);
            using (var setup = new MapArchiveEditor(map) { ReadOnly = false })
                setup.WriteEntry("war3map.j", Encoding.ASCII.GetBytes("function main takes nothing returns nothing\r\nendfunction\r\n"));
            byte[] original = File.ReadAllBytes(map);
            using var editor = new MapArchiveEditor(map);
            bool rejected = false;
            try { if (table) editor.ExportTable(map, false); else editor.ExportListfile(map); }
            catch (IOException) { rejected = true; }
            check(rejected && editor.ReadOnly && File.ReadAllBytes(map).SequenceEqual(original),
                "Oct10 second " + (table ? "table" : "list") + " export rejects the open map and preserves its bytes in read-only mode");
            if (rejected) {
                string output = map + ".txt";
                if (table) editor.ExportTable(output, false); else editor.ExportListfile(output);
                check(File.ReadAllText(output).Contains(table ? "FilePosition" : "war3map.j") &&
                    File.ReadAllBytes(map).SequenceEqual(original),
                    "Oct10 second read-only " + (table ? "table" : "list") + " export still writes a separate complete file");
                if (table) {
                    editor.ExportTable(output, true);
                    check(File.ReadAllText(output).StartsWith("Index,NameHashA", StringComparison.Ordinal) &&
                        File.ReadAllBytes(output).AsSpan().StartsWith(Encoding.UTF8.GetPreamble()),
                        "Oct10 second hash table export preserves the CSV header and UTF-8 BOM");
                }
            }
        }
        AtomicExports(fixture, check);
        ScriptPaths(fixture, check);
    }

    private static void AtomicExports(string fixture, Action<bool, string> check)
    {
        string map = Path.Combine(fixture, "Oct10-text-export.w3x");
        MapArchiveEditor.CreateArchive(map);
        byte[] original = File.ReadAllBytes(map);
        foreach (string alias in new[] { map, map.ToUpperInvariant(), Path.Combine(fixture, "..", Path.GetFileName(fixture), Path.GetFileName(map)) }) {
            bool rejected = false;
            try { MapFileExport.WriteBytes(alias, Encoding.UTF8.GetBytes("exported text"), map); }
            catch (IOException) { rejected = true; }
            check(rejected && File.ReadAllBytes(map).SequenceEqual(original), "Oct10 second text export rejects the source map path: " + alias);
        }
        string hardLink = map + ".alias";
        if (!CreateHardLinkW(hardLink, map, 0)) throw new IOException("Cannot create the NTFS hard-link fixture: " + Marshal.GetLastWin32Error());
        bool linkRejected = false;
        try { MapFileExport.WriteBytes(hardLink, [1, 2, 3], map); } catch (IOException) { linkRejected = true; }
        check(linkRejected && File.ReadAllBytes(map).SequenceEqual(original), "Oct10 second source map hard-link aliases are rejected");

        string output = Path.Combine(fixture, "Oct10-existing-export.txt");
        File.WriteAllText(output, "existing export");
        bool failed = false;
        try { MapFileExport.WriteLines(output, FailedLines(), new UTF8Encoding(false), map); } catch (IOException) { failed = true; }
        check(failed && File.ReadAllText(output) == "existing export" && Directory.GetFiles(fixture, "*.exporting").Length == 0,
            "Oct10 second a list enumeration failure preserves the existing output and removes its stage");
        failed = false;
        try { MapFileExport.Write(output, map, stream => { stream.Write([1, 2, 3]); throw new IOException("fixture renderer failed"); }); }
        catch (IOException) { failed = true; }
        check(failed && File.ReadAllText(output) == "existing export" && Directory.GetFiles(fixture, "*.exporting").Length == 0,
            "Oct10 second a partial renderer failure preserves the existing output");

        string changedDestination = Path.Combine(fixture, "Oct10-changed-destination.txt");
        failed = false;
        try { MapFileExport.Write(changedDestination, map, stream => {
            stream.Write([1, 2, 3]);
            if (!CreateHardLinkW(changedDestination, map, 0)) throw new InvalidOperationException("Cannot create submission fixture");
        }); } catch (IOException) { failed = true; }
        check(failed && File.ReadAllBytes(map).SequenceEqual(original) && File.ReadAllBytes(changedDestination).SequenceEqual(original) &&
            Directory.GetFiles(fixture, "*.exporting").Length == 0,
            "Oct10 second export rechecks map identity before committing the staged file");

        byte[] text = Encoding.Unicode.GetPreamble().Concat(Encoding.Unicode.GetBytes("中文\r\n")).ToArray();
        MapFileExport.WriteBytes(output, text, map);
        check(File.ReadAllBytes(output).SequenceEqual(text), "Oct10 second successful text export preserves encoding and BOM bytes");
        MapFileExport.WriteBytes(output, [], map);
        check(new FileInfo(output).Length == 0, "Oct10 second empty text export remains supported");
        using (var locked = new FileStream(output, FileMode.Open, FileAccess.ReadWrite, FileShare.None)) {
            failed = false;
            try { MapFileExport.WriteBytes(output, text, map); } catch (IOException) { failed = true; }
            check(failed && locked.Length == 0, "Oct10 second a locked destination is preserved when export fails");
        }
    }

    private static IEnumerable<string> FailedLines()
    {
        yield return "partial output";
        throw new IOException("fixture enumeration failed");
    }

    private static void ScriptPaths(string fixture, Action<bool, string> check)
    {
        string map = Path.Combine(fixture, "Oct10-nested-script.w3x");
        MapArchiveEditor.CreateArchive(map);
        string jass = "function main takes nothing returns nothing\r\ncall TriggerRegisterPlayerChatEvent(t,Player(0),\"secret\",true)\r\nendfunction\r\n";
        byte[] bytes = Encoding.Unicode.GetPreamble().Concat(Encoding.Unicode.GetBytes(jass)).ToArray();
        using (var setup = new MapArchiveEditor(map) { ReadOnly = false }) setup.WriteEntry(@"Scripts\war3map.j", bytes, 2052);
        byte[] original = File.ReadAllBytes(map);
        using var editor = new MapArchiveEditor(map);
        check(MapScriptSource.FindEntry(editor.GetEntries()) is { Name: @"Scripts\war3map.j", Locale: 2052 } &&
            MapScriptSource.Read(editor).SequenceEqual(bytes), "Oct10 second nested localized JASS is resolved and read without re-encoding");
        using (var script = new MemoryStream(MapScriptSource.Read(editor), writable: false)) {
            string output = Path.Combine(fixture, "Oct10-nested-export.j");
            MapScriptExport.Write(script, output, map);
            check(File.ReadAllBytes(output).SequenceEqual(bytes) && File.ReadAllBytes(map).SequenceEqual(original),
                "Oct10 second legacy JASS extraction preserves nested localized script bytes and the source map");
        }
        var codes = MapManagerViewModel.ExtractHiddenHeroCodes(MapScriptSource.ReadText(editor));
        check(codes.Count == 1 && codes[0].Password == "secret" && codes[0].PlayerNumber == 0,
            "Oct10 second legacy hidden hero analysis decodes nested UTF-16 script before extracting chat codes");
        MapArchiveEntry Entry(string name, uint locale) => new(name, 1, 1, 0, 0, 0, locale);
        var root = Entry("war3map.j", 2052); var neutral = Entry("WAR3MAP.J", 0); var nested = Entry(@"Scripts\war3map.j", 0);
        check(MapScriptSource.FindEntry([nested, root]) == root && MapScriptSource.FindEntry([root, nested, neutral]) == neutral &&
            MapScriptSource.FindEntry([Entry("war3map.j", 2052), Entry("war3map.j", 1028)])?.Locale == 1028,
            "Oct10 second editor and legacy tools share root-first then neutral-locale script selection");
        string missing = Path.Combine(fixture, "Oct10-no-script.w3x");
        MapArchiveEditor.CreateArchive(missing);
        using var noScript = new MapArchiveEditor(missing);
        bool rejected = false;
        try { MapScriptSource.Read(noScript); } catch (FileNotFoundException) { rejected = true; }
        check(rejected, "Oct10 second a missing script fails explicitly instead of exporting an empty file");
    }

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool CreateHardLinkW(string fileName, string existingFileName, nint reserved);
}
