using System.IO;
using System.Text;
using System.Security.Cryptography;
using war3apienvWPF;
using war3launcherWPF.Services;

internal static class Review20261010Tests
{
    public static void Run(string fixture, Action<bool, string> check)
    {
        string root = Path.Combine(fixture, "Oct10-file-preservation");
        string source = Path.Combine(root, "package", "Extensions");
        string target = Path.Combine(root, "game", "Extensions");
        Directory.CreateDirectory(Path.Combine(source, "nested"));
        Directory.CreateDirectory(Path.Combine(target, "nested"));
        File.WriteAllText(Path.Combine(source, "nested", "same.mix"), "package version");
        File.WriteAllText(Path.Combine(target, "nested", "same.mix"), "player model");
        File.WriteAllText(Path.Combine(source, "new.mix"), "new package model");
        FileCopyService.InstallExtensionsAsync(source, target).GetAwaiter().GetResult();
        check(File.ReadAllText(Path.Combine(target, "nested", "same.mix")) == "player model",
            "Oct10 upgrading preserves an existing nested model when a package supplies the same name");
        check(File.ReadAllText(Path.Combine(target, "new.mix")) == "new package model",
            "Oct10 preserving model collisions still installs new package models");
        File.WriteAllText(Path.Combine(target, "new.mix"), "player changed the installed model");
        FileCopyService.InstallExtensionsAsync(source, target).GetAwaiter().GetResult();
        check(File.ReadAllText(Path.Combine(target, "new.mix")) == "player changed the installed model",
            "Oct10 reinstalling preserves edits to previously packaged models");

        string fonts = Path.Combine(root, "game", "Fonts");
        string unicode = Path.Combine(root, "package", "Unicode.ttf");
        Directory.CreateDirectory(fonts);
        File.WriteAllText(unicode, "default Unicode font");
        string[] aliases = ["dffn_b31.ttf", "DFHeiMd.ttf", "dfst-m3u.ttf", "FRIZQT__.ttf", "NIM_____.ttf", "tt5500m_.ttf"];
        foreach (string alias in aliases) File.WriteAllText(Path.Combine(fonts, alias), "selected custom font");
        FileCopyService.CopyFontFilesAsync(unicode, fonts).GetAwaiter().GetResult();
        check(aliases.All(alias => File.ReadAllText(Path.Combine(fonts, alias)) == "selected custom font"),
            "Oct10 upgrading preserves all six existing game font aliases");
        File.Delete(Path.Combine(fonts, aliases[0]));
        FileCopyService.CopyFontFilesAsync(unicode, fonts).GetAwaiter().GetResult();
        check(File.ReadAllText(Path.Combine(fonts, aliases[0])) == "default Unicode font" &&
            aliases.Skip(1).All(alias => File.ReadAllText(Path.Combine(fonts, alias)) == "selected custom font"),
            "Oct10 installation fills missing font aliases without overwriting existing ones");
        string packagedFonts = Path.Combine(root, "package", "Fonts");
        Directory.CreateDirectory(Path.Combine(packagedFonts, "Unicode"));
        File.WriteAllText(Path.Combine(packagedFonts, "Unicode", "source.ttf"), "updated font choice");
        foreach (string alias in aliases) File.WriteAllText(Path.Combine(packagedFonts, alias), "old package active font");
        FileCopyService.CopyFontResourcesAsync(packagedFonts, fonts).GetAwaiter().GetResult();
        check(aliases.Skip(1).All(alias => File.ReadAllText(Path.Combine(fonts, alias)) == "selected custom font") &&
            File.ReadAllText(Path.Combine(fonts, "Unicode", "source.ttf")) == "updated font choice",
            "Oct10 older font packages cannot replace active aliases while font choice resources still update");
        MapResources(fixture, check);
        ScriptExport(fixture, check);
    }

    private sealed class Messages : IProgress<string>
    {
        public readonly List<string> Items = new();
        public void Report(string value) => Items.Add(value);
    }
    private static void MapResources(string fixture, Action<bool, string> check)
    {
        string name = "(custom).bin";
        string path = Path.Combine(fixture, "Oct10-bracket-resource.mpq");
        MapArchiveEditor.CreateArchive(path);
        using (var editor = new MapArchiveEditor(path) { ReadOnly = false }) {
            byte[] data = Enumerable.Range(0, 9017).Select(i => (byte)(i * 73)).ToArray();
            editor.WriteEntry(name, data);
            editor.UpdateAttributes();
            var entry = editor.GetEntries().Single(e => e.Name == name);
            int count = editor.GetTable(false).Count;
            byte[] attributes = editor.ReadEntry("(attributes)");
            check(attributes.AsSpan(8 + count * 12 + checked((int)entry.BlockIndex) * 16, 16).SequenceEqual(MD5.HashData(data)),
                "Oct10 checksums include ordinary resource names beginning with a parenthesis");
            var progress = new Messages();
            editor.Recompress(default, progress);
            check(progress.Items.Any(s => s.Contains(name)) && editor.ReadEntry(name).SequenceEqual(data),
                "Oct10 recompression processes bracket-named custom resources and preserves their payload");
        }
        string corrupt = Path.Combine(fixture, "Oct10-corrupt-bracket-resource.mpq");
        MapArchiveEditor.CreateArchive(corrupt);
        using (var setup = new MapArchiveEditor(corrupt) { ReadOnly = false }) {
            setup.WriteEntry(name, Encoding.ASCII.GetBytes(new string('A', 9000)));
            var entry = setup.GetEntries().Single(e => e.Name == name);
            var block = setup.GetTable(false).Single(e => e.Index == entry.BlockIndex);
            int position = Convert.ToInt32(block.Column1[2..], 16);
            byte[] bytes = File.ReadAllBytes(corrupt);
            int sector = checked((int)BitConverter.ToUInt32(bytes, position));
            bytes[position + sector] = 0xFF;
            File.WriteAllBytes(corrupt, bytes);
        }
        using var damaged = new MapArchiveEditor(corrupt) { ReadOnly = false };
        byte[] original = File.ReadAllBytes(corrupt);
        bool rejected = false;
        try { damaged.UpdateAttributes(); } catch (IOException) { rejected = true; }
        check(rejected && File.ReadAllBytes(corrupt).SequenceEqual(original) && damaged.LastBackup == null,
            "Oct10 corrupt bracket-named resources abort checksum updates without modifying the map");
    }
    private sealed class FailingStream : MemoryStream
    {
        private bool read;
        public FailingStream() : base(Encoding.UTF8.GetBytes(new string('J', 10000))) { }
        public override int Read(byte[] buffer, int offset, int count)
        {
            if (read) throw new IOException("fixture read failure");
            read = true;
            return base.Read(buffer, offset, Math.Min(count, 17));
        }
        public override void CopyTo(Stream destination, int bufferSize)
        {
            byte[] buffer = new byte[bufferSize];
            int count;
            while ((count = Read(buffer, 0, buffer.Length)) > 0) destination.Write(buffer, 0, count);
        }
    }
    private sealed class ShortStream : MemoryStream
    {
        private bool read;
        public ShortStream() : base(Encoding.UTF8.GetBytes(new string('J', 10000))) { }
        public override int Read(byte[] buffer, int offset, int count)
        {
            if (read) return 0;
            read = true;
            return base.Read(buffer, offset, Math.Min(count, 17));
        }
    }
    private static void ScriptExport(string fixture, Action<bool, string> check)
    {
        string path = Path.Combine(fixture, "Oct10-existing-script.j");
        foreach (Stream source in new Stream[] { new MemoryStream(), new FailingStream(), new ShortStream() }) {
            using (source) {
                File.WriteAllText(path, "existing script");
                bool rejected = false;
                try { MapScriptExport.Write(source, path); } catch (Exception ex) when (ex is IOException or InvalidDataException) { rejected = true; }
                check(rejected && File.ReadAllText(path) == "existing script" && Directory.GetFiles(fixture, "*.exporting").Length == 0,
                    "Oct10 unsuccessful script export preserves the existing destination: " + source.GetType().Name);
            }
        }
        using var complete = new MemoryStream(Encoding.UTF8.GetBytes("complete exported script"));
        MapScriptExport.Write(complete, path);
        check(File.ReadAllText(path) == "complete exported script", "Oct10 successful script export replaces the destination after the full read");
        bool mapRejected = false;
        complete.Position = 0;
        try { MapScriptExport.Write(complete, path, path); } catch (IOException) { mapRejected = true; }
        check(mapRejected && File.ReadAllText(path) == "complete exported script", "Oct10 script export cannot overwrite the selected map itself");
    }
}
