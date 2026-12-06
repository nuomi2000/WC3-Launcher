using System.IO;
using System.Text;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using war3launcherWPF.Services;

internal static class MapEditorTests
{
    public static void Run(string fixture, Action<bool, string> check)
    {
        string root = Path.Combine(fixture, "地圖編輯"); Directory.CreateDirectory(root);
        string source = Path.Combine(root, "source.txt");
        string script = "globals\ninteger n = 1\nendglobals\nfunction main takes nothing returns nothing\nlocal integer x = 0\ncall BJDebugMsg(\"hello\")\nendfunction\n";
        File.WriteAllText(source, script, new UTF8Encoding(false));
        for (uint version = 0; version < 4; version++) {
            string path = Path.Combine(root, $"version-{version}.mpq");
            MapArchiveEditor.CreateArchive(path, version, files: new[] { (source, "war3map.j"), (source, "資源\\中文.txt") });
            var archive = new MapArchiveEditor(path);
            check(archive.GetSummary().Version == version && archive.GetEntries().Any(e => e.Name == "資源\\中文.txt"),
                $"MPQ {version + 1}.0 create/open/enumerate Unicode names via native core");
            check(archive.ReadEntry("war3map.j").SequenceEqual(File.ReadAllBytes(source)), "native file bytes round-trip version " + version);
        }
        string map = Path.Combine(root, "測試.w3x"); string tempMpq = Path.Combine(root, "version-0.mpq");
        byte[] header = new byte[512]; Encoding.ASCII.GetBytes("HM3W").CopyTo(header, 0);
        Encoding.UTF8.GetBytes("原圖").CopyTo(header, 8); int titleEnd = 8 + Encoding.UTF8.GetByteCount("原圖");
        BitConverter.GetBytes(123u).CopyTo(header, titleEnd + 1); BitConverter.GetBytes(12u).CopyTo(header, titleEnd + 5);
        File.WriteAllBytes(map, header.Concat(File.ReadAllBytes(tempMpq)).ToArray());
        var editor = new MapArchiveEditor(map); byte[] original = File.ReadAllBytes(map);
        bool readOnly = false; try { editor.WriteEntry("war3map.j", Encoding.UTF8.GetBytes("modified")); } catch (InvalidOperationException) { readOnly = true; }
        check(readOnly && File.ReadAllBytes(map).SequenceEqual(original) && !File.Exists(map + ".sebak"), "readonly editor never changes or backs up original");
        editor.ReadOnly = false; editor.SetMapName("新的中文地圖名稱");
        check(editor.GetSummary().MapName == "新的中文地圖名稱" && File.ReadAllBytes(map + ".sebak").SequenceEqual(original), "outer header rename retains exact original in .sebak");
        byte[] modifiedHeader = File.ReadAllBytes(map); int newEnd = 8 + Encoding.UTF8.GetByteCount("新的中文地圖名稱");
        check(BitConverter.ToUInt32(modifiedHeader, newEnd + 1) == 123 && BitConverter.ToUInt32(modifiedHeader, newEnd + 5) == 12 &&
              editor.ReadEntry("war3map.j").SequenceEqual(File.ReadAllBytes(source)), "map header flags/player count and embedded MPQ survive name change");
        editor.WriteEntry("新資料\\測試.txt", Encoding.UTF8.GetBytes("測試資源"));
        check(editor.ReadEntry("新資料\\測試.txt").SequenceEqual(Encoding.UTF8.GetBytes("測試資源")) && editor.LastBackup != map + ".sebak", "add resource uses distinct backup for each successful edit");
        var entry = editor.GetEntries().Single(e => e.Name == "新資料\\測試.txt");
        editor.RenameEntry(entry, "新資料\\已改名.txt");
        check(!editor.GetEntries().Any(e => e.Name == entry.Name) && Encoding.UTF8.GetString(editor.ReadEntry("新資料\\已改名.txt")) == "測試資源", "rename retains file bytes");
        editor.WriteEntry("war3map.j", Encoding.UTF8.GetBytes(script + "// changed\n"), force: true);
        check(Encoding.UTF8.GetString(editor.ReadEntry("war3map.j")).EndsWith("// changed\n"), "forced replacement validates saved contents");
        byte[] beforeFailure = File.ReadAllBytes(map); string? backupBefore = editor.LastBackup;
        bool rolledBack = false;
        try { editor.AddFiles(new[] { (source, "should-not-exist.txt"), (Path.Combine(root, "missing"), "missing.txt") }); } catch (IOException) { rolledBack = true; }
        check(rolledBack && File.ReadAllBytes(map).SequenceEqual(beforeFailure) && editor.LastBackup == backupBefore && !Directory.EnumerateFiles(root, "*.editing-*").Any(),
            "failed batch fully rolls back, removes working copy and does not touch baseline");
        bool traversal = false; try { MapArchiveEditor.ExtractionPath(root, "..\\outside.txt"); } catch (InvalidDataException) { traversal = true; }
        check(traversal, "MPQ extraction rejects directory traversal");
        string extracted = Path.Combine(root, "export");
        editor.ExtractEntries(editor.GetEntries(), extracted);
        check(File.ReadAllText(Path.Combine(extracted, "新資料", "已改名.txt")) == "測試資源", "export preserves directories and Unicode paths");
        check(editor.GetTable(true).Count > 0 && editor.GetTable(false).Count > 0, "hash and block tables expose real archive metadata");
        editor.ExportTable(Path.Combine(root, "hash.csv"), true);
        check(File.ReadAllText(Path.Combine(root, "hash.csv")).StartsWith("Index,NameHashA"), "CSV exports named hash table columns");
        editor.SetMaxFiles(8192); editor.UpdateAttributes();
        check(editor.GetSummary().MaxFiles == 8192 && editor.GetEntries().Any(e => e.Name == "(attributes)"), "max file capacity and generated attributes persist");
        editor.AddWeakSignature();
        check(editor.VerifySignature() == 2, "generated weak signature verifies");
        editor.DeleteEntries(editor.GetEntries().Where(e => e.Name == "新資料\\已改名.txt"));
        check(!editor.GetEntries().Any(e => e.Name == "新資料\\已改名.txt"), "delete removes selected archive entry");
        var expected = editor.GetEntries().Where(e => !e.Name.StartsWith('(')).ToDictionary(e => e.Name, e => editor.ReadEntry(e.Name));
        editor.Recompress(CancellationToken.None);
        check(expected.All(pair => editor.ReadEntry(pair.Key).SequenceEqual(pair.Value)) && MapOuterHeader.ReadName(map) == "新的中文地圖名稱", "recompression and compaction preserve every resource and outer header");
        beforeFailure = File.ReadAllBytes(map);
        using (var cancelled = new CancellationTokenSource()) {
            cancelled.Cancel(); bool didCancel = false;
            try { editor.Recompress(cancelled.Token); } catch (OperationCanceledException) { didCancel = true; }
            check(didCancel && beforeFailure.SequenceEqual(File.ReadAllBytes(map)), "cancelled recompression never commits partial archive");
        }
        var staleEditor = new MapArchiveEditor(map) { ReadOnly = false };
        editor.WriteEntry("concurrent.txt", Encoding.UTF8.GetBytes("external"));
        bool conflict = false; try { staleEditor.WriteEntry("war3map.j", Array.Empty<byte>()); } catch (IOException) { conflict = true; }
        check(conflict && editor.GetEntries().Any(e => e.Name == "concurrent.txt"), "stale editor refuses to overwrite another editor's changes");
        bool badArchive = false; string bad = Path.Combine(root, "bad.mpq"); File.WriteAllBytes(bad, new byte[100]);
        try { _ = new MapArchiveEditor(bad); } catch (IOException) { badArchive = true; }
        check(badArchive && new FileInfo(bad).Length == 100, "malformed archive fails without modifying source");
        VerifyUnknownNames(root, check);

        (string Text, int Expected)[] vectors = { ("helloworld", 1839003400), ("verylongteststring1234567890", 1092661835), ("debug", -1510899478), ("ac3w2w7", 836025351), ("aa", -244676034) };
        foreach (var vector in vectors) check(MapScriptTools.StringHash(vector.Text) == vector.Expected, "JASS StringHash independent vector: " + vector.Text);
        check(MapScriptTools.StringHash("a/b") == MapScriptTools.StringHash("A\\B") &&
            MapScriptTools.IteratedHash("0xFF", 2, true) == MapScriptTools.StringHash(MapScriptTools.StringHash("255").ToString()),
            "StringHash normalizes case/path and supports hex input / iterations");
        check(MapScriptTools.GuessHash(-244676034, Array.Empty<string>(), "ab", 2, 1, CancellationToken.None).Contains("aa"), "bounded reverse hash finds verified candidate");
        using (var cancelled = new CancellationTokenSource()) {
            cancelled.Cancel(); bool didCancel = false;
            try { MapScriptTools.GuessHash(0, new[] { "a" }, "ab", 8, 1, cancelled.Token); } catch (OperationCanceledException) { didCancel = true; }
            check(didCancel, "reverse hash cancellation stops actual computation");
        }
        string injected = MapScriptTools.Inject("// function main takes nothing returns nothing\n" + script, "integer injected = 2", "function Added takes nothing returns nothing\nendfunction", "call Added()");
        check(injected.IndexOf("integer injected") < injected.IndexOf("endglobals") && injected.IndexOf("call Added()") > injected.IndexOf("local integer x") && injected.IndexOf("function Added") < injected.IndexOf("function main", 80),
            "JASS injection ignores comments and respects globals/functions/local declaration order");
        bool duplicate = false; try { MapScriptTools.Inject(script, "", "function main takes nothing returns nothing\nendfunction", ""); } catch (InvalidDataException) { duplicate = true; }
        check(duplicate, "duplicate injected function is rejected");
        duplicate = false; try { MapScriptTools.Inject(script, "integer n = 9", "", ""); } catch (InvalidDataException) { duplicate = true; }
        check(duplicate, "duplicate injected global is rejected");
        var utf16 = Encoding.Unicode.GetPreamble().Concat(Encoding.Unicode.GetBytes("中文\n")).ToArray(); var document = MapTextDocument.Decode(utf16);
        check(document.Text == "中文\n" && document.Encode(document.Text).SequenceEqual(utf16), "text editor retains Unicode encoding and BOM");
        MapTextDocumentTests.Run(check);
        byte[] pixels = { 0, 0, 255, 255, 0, 255, 0, 128, 255, 0, 0, 64, 255, 255, 255, 0 };
        var image = BitmapSource.Create(2, 2, 96, 96, PixelFormats.Bgra32, null, pixels, 8); image.Freeze();
        foreach (string extension in new[] { ".png", ".bmp", ".jpg", ".tiff", ".tga", ".blp" }) {
            byte[] encoded = MapImageTools.Encode(image, extension); var decoded = MapImageTools.Decode(encoded, extension);
            check(decoded.PixelWidth == 2 && decoded.PixelHeight == 2, "image conversion round-trip: " + extension);
            if (extension is ".png" or ".tga") { byte[] roundtrip = new byte[16]; new FormatConvertedBitmap(decoded, PixelFormats.Bgra32, null, 0).CopyPixels(roundtrip, 8, 0);
                check(roundtrip.SequenceEqual(pixels), "lossless image conversion preserves BGRA alpha: " + extension); }
        }
        byte[] blp = MapImageTools.Encode(image, ".blp"); check(MapImageTools.Decode(blp, ".blp", 1).PixelWidth == 1, "BLP encoder generates full mipmap chain");
        bool badBlp = false; BitConverter.GetBytes(uint.MaxValue).CopyTo(blp, 28);
        try { MapImageTools.Decode(blp, ".blp"); } catch (InvalidDataException) { badBlp = true; }
        check(badBlp, "BLP bounds validation rejects invalid mip offsets before decoder allocation");
        byte[] tga = MapImageTools.Encode(image, ".tga"); tga[2] = 3;
        bool badTga = false; try { MapImageTools.Decode(tga, ".tga"); } catch (InvalidDataException) { badTga = true; }
        check(badTga, "TGA rejects incompatible grayscale pixel depth");
        MapResourcePack.WriteLocalFilesRegistry(Path.Combine(root, "resources.mpq"));
        check(File.ReadAllText(Path.Combine(root, "resources.reg")).Contains("\"Allow Local Files\"=dword:00000001"), "resource pack .reg matches SE's registry output");
        string captureRoot = Path.Combine(root, "game"); Directory.CreateDirectory(captureRoot);
        using (var capture = new MapFileCapture(captureRoot)) {
            capture.Start(); bool marker = File.Exists(Path.Combine(captureRoot, ".sodafat-map-capture"));
            File.WriteAllText(Path.Combine(captureRoot, "Logs", "MapFileCapture-123.txt"), "war3map.j\nwar3map.j\n..\\bad.txt\n中文\\圖片.blp\n", new UTF8Encoding(false));
            File.SetLastWriteTimeUtc(Path.Combine(captureRoot, "Logs", "MapFileCapture-123.txt"), DateTime.UtcNow.AddSeconds(-1));
            string list = capture.Stop(); check(marker && !File.Exists(Path.Combine(captureRoot, ".sodafat-map-capture")) && File.ReadAllLines(list).Length == 2,
                "runtime capture heartbeat / stop / dedup / filename validation");
        }
    }

    private static void VerifyUnknownNames(string root, Action<bool, string> check)
    {
        string path = Path.Combine(root, "missing-list.mpq");
        byte[] original = Encoding.UTF8.GetBytes(string.Concat(Enumerable.Repeat("hidden asset content\n", 900)));
        string[] names = { "CustomAssets\\unknown-a.blp", "CustomAssets\\unknown-b.blp", "CustomAssets\\unknown-c.blp" };
        using var script = new MemoryStream(Encoding.UTF8.GetBytes("call Preload(\"CustomAssets\\\\unknown-a.blp\")\n"));
        using var one = new MemoryStream(original);
        using var two = new MemoryStream(original.Concat(new byte[] { 1 }).ToArray());
        using var three = new MemoryStream(original.Concat(new byte[] { 2, 3 }).ToArray());
        var files = new[] { MpqFileSpec.New(script, "war3map.j", true), MpqFileSpec.New(one, names[0], true), MpqFileSpec.New(two, names[1], true), MpqFileSpec.New(three, names[2], true) };
        files[1].TargetFlags = MpqFileFlags.Exists | MpqFileFlags.CompressedMulti;
        files[2].TargetFlags = MpqFileFlags.Exists | MpqFileFlags.CompressedMulti | MpqFileFlags.Encrypted;
        files[3].TargetFlags = MpqFileFlags.Exists | MpqFileFlags.CompressedMulti | MpqFileFlags.Encrypted | MpqFileFlags.BlockOffsetAdjustedKey;
        using (var output = File.Create(path))
            MapMpqArchive.Create(output, files, hashTableSize: 16, leaveOpen: true);
        using var editor = new MapArchiveEditor(path) { ReadOnly = false };
        check(editor.GetEntries().Count(e => e.UnknownName) == 3, "missing listfile retains every unknown unencrypted/encrypted/fixed-key resource");
        var expected = names.ToDictionary(n => n, n => editor.ReadEntry(n));
        // Open by name above belongs to ephemeral handles; enumeration must still
        // show unknown names when recompression starts.
        editor.Recompress(CancellationToken.None);
        check(expected.All(e => editor.ReadEntry(e.Key).SequenceEqual(e.Value)), "unknown-resource recompression preserves original hashes and recovered encryption keys");
        var unknown = editor.GetEntries().First(e => e.UnknownName && e.Size == original.Length);
        editor.WriteEntry(unknown.Name, Encoding.UTF8.GetBytes("replacement"), force: true);
        check(Encoding.UTF8.GetString(editor.ReadEntry(names[0])) == "replacement", "forced pseudo-name replacement keeps original game lookup hash");
        var result = MapResourceAnalysis.Analyze(editor, CancellationToken.None);
        check(result.NewNames >= 1 && editor.GetEntries().Any(e => e.Name == names[0]) && File.Exists(result.Listfile), "script resource analysis restores absent listfile names without changing archive");
        string external = Path.Combine(root, "external-list.txt");
        File.WriteAllText(external, names[1], Encoding.Unicode);
        string snapshot = editor.ImportListfile(external); File.Delete(external);
        check(editor.GetEntries().Any(e => e.Name == names[1]), "Unicode listfile is snapshotted independently of the user's file");
        editor.Dispose(); check(!File.Exists(snapshot) && !File.Exists(result.Listfile), "editor disposes all owned analysis and listfile snapshots");
        string fake = Path.Combine(root, "fake-version.mpq"); File.Copy(path, fake);
        byte[] bytes = File.ReadAllBytes(fake); bytes[12] = 0xFF; bytes[13] = 0x7F; File.WriteAllBytes(fake, bytes);
        using var compatible = new MapArchiveEditor(fake, forceVersion1: true);
        check(Encoding.UTF8.GetString(compatible.ReadEntry(names[0])) == "replacement", "MPQ 1.0 compatibility mode ignores a forged version field");
        string chain = Path.Combine(root, "encrypted-resource-chain.mpq");
        using var chainScript = new MemoryStream(Encoding.UTF8.GetBytes("call Preload(\"Assets\\\\secret.txt\")\n"));
        using var secret = new MemoryStream(Encoding.UTF8.GetBytes("Assets\\nested.blp\0"));
        using var nested = new MemoryStream(Encoding.UTF8.GetBytes("nested image payload"));
        var chainFiles = new[] { MpqFileSpec.New(chainScript, "war3map.j", true), MpqFileSpec.New(secret, "Assets\\secret.txt", true), MpqFileSpec.New(nested, "Assets\\nested.blp", true) };
        chainFiles[1].TargetFlags = MpqFileFlags.Exists | MpqFileFlags.SingleUnit | MpqFileFlags.Encrypted;
        using (var output = File.Create(chain))
            MapMpqArchive.Create(output, chainFiles, hashTableSize: 16, leaveOpen: true);
        using var chainEditor = new MapArchiveEditor(chain);
        byte[] chainBaseline = File.ReadAllBytes(chain);
        chainEditor.ReadOnly = false; bool unknownKey = false;
        try { chainEditor.Recompress(CancellationToken.None); } catch (IOException) { unknownKey = true; }
        check(unknownKey && File.ReadAllBytes(chain).SequenceEqual(chainBaseline) && !File.Exists(chain + ".sebak"),
            "unknown single-unit key cancels recompression and preserves the complete original");
        var chainResult = MapResourceAnalysis.Analyze(chainEditor, CancellationToken.None);
        check(chainResult.NewNames == 2 && chainResult.UnreadableFiles == 0 && chainEditor.GetEntries().Any(e => e.Name == "Assets\\nested.blp"),
            "analysis retries an unknown encrypted resource after recovering its name and follows nested references");
    }
}
