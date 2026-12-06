using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Reflection;
using System.Security.Cryptography;
using System.Text;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;
using war3apienvWPF;
using war3launcherWPF.Services;
using war3launcherWPF;

internal static class Review20261005Tests
{
    public static void Run(string fixture, Action<bool, string> check)
    {
        RestorationLinks(fixture, check);
        ExportLinks(fixture, check);
        InternalAliases(fixture, check);
        Attributes(fixture, check);
        SharedDeletion(fixture, check);
        CampaignRestoration(fixture, check);
        ScriptShortcuts(fixture, check); // Application shutdown must be last.
    }
    private static void SharedDeletion(string fixture, Action<bool, string> check)
    {
        foreach (bool locales in new[] { false, true }) {
            string path = Path.Combine(fixture, "shared-deletion-" + locales + ".mpq"); MapArchiveEditor.CreateArchive(path);
            MapArchiveEntry chosen;
            using (var setup = new MapArchiveEditor(path) { ReadOnly = false }) {
                setup.WriteEntry("shared.txt", Encoding.ASCII.GetBytes("SHARED PAYLOAD"));
                setup.WriteEntry(locales ? "shared.txt" : "alias.txt", Encoding.ASCII.GetBytes("ORPHAN PAYLOAD"), locales ? 2052u : 0u);
                setup.WriteEntry("safe.txt", Encoding.ASCII.GetBytes("SAFE PAYLOAD"));
                var entries = setup.GetEntries();
                var shared = entries.Single(e => e.Name == "shared.txt" && e.Locale == 0);
                var alias = entries.Single(e => locales ? e.Name == "shared.txt" && e.Locale == 2052 : e.Name == "alias.txt");
                chosen = alias with { BlockIndex = shared.BlockIndex };
                PatchAlias(setup, path, alias, shared.BlockIndex);
            }
            using var editor = new MapArchiveEditor(path) { ReadOnly = false };
            string aliasName = locales ? "shared.txt" : "alias.txt"; uint locale = locales ? 2052u : 0u;
            var safe = editor.GetEntries().Single(e => e.Name == "safe.txt");
            byte[] original = File.ReadAllBytes(path), payload = editor.ReadEntry("shared.txt");
            check(editor.ReadEntry(aliasName, locale).SequenceEqual(payload), "F1 shared deletion fixture resolves both mappings: " + locales);
            check(Rejected(() => editor.DeleteEntries(new[] { chosen })), "F1 deleting one shared mapping is refused: " + locales);
            check(File.ReadAllBytes(path).SequenceEqual(original) && editor.LastBackup == null,
                "F1 rejected shared deletion keeps the source bytes and commits no backup: " + locales);
            check(Rejected(() => editor.DeleteEntries(new[] { safe, chosen })), "F1 unsafe shared deletion rolls back an earlier ordinary deletion in the same batch: " + locales);
            bool preserved = false;
            try { preserved = editor.ReadEntry("shared.txt").SequenceEqual(payload) && editor.ReadEntry(aliasName, locale).SequenceEqual(payload) &&
                    Encoding.ASCII.GetString(editor.ReadEntry("safe.txt")) == "SAFE PAYLOAD"; } catch (IOException) { }
            check(preserved && File.ReadAllBytes(path).SequenceEqual(original) && editor.LastBackup == null,
                "F1 both shared mappings and the unrelated resource survive rejected batches: " + locales);
            check(!Directory.GetFiles(fixture, Path.GetFileName(path) + ".editing-*").Any(), "F1 rejected shared deletion cleans transaction copies: " + locales);
            if (!preserved) continue; // Do not let the intentionally broken pre-fix case abort the other controls.
            editor.DeleteEntries(new[] { safe });
            check(editor.ReadEntry("shared.txt").SequenceEqual(payload) && editor.ReadEntry(aliasName, locale).SequenceEqual(payload) &&
                editor.LastBackup != null && File.ReadAllBytes(editor.LastBackup).SequenceEqual(original),
                "F1 deleting an unshared resource still succeeds beside protected mappings: " + locales);
        }
    }
    private static void CampaignRestoration(string fixture, Action<bool, string> check)
    {
        foreach (bool keepExtensions in new[] { false, true }) {
            string game = Path.Combine(fixture, "campaign-restore-" + keepExtensions); Directory.CreateDirectory(game);
            File.WriteAllText(Path.Combine(game, "War3.exe"), "inert marker, never executed");
            string nested = Path.Combine(game, "CustomCampaigns", "nested"); Directory.CreateDirectory(nested);
            var preserved = new[] { "classic.w3m", "expansion.w3x", "campaign.w3n", "UPPER.W3N", Path.Combine("CustomCampaigns", "nested", "other.w3n") };
            foreach (string relative in preserved) File.WriteAllText(Path.Combine(game, relative), "USER DATA: " + relative);
            File.WriteAllText(Path.Combine(game, "SodaFat.mix"), "obsolete addon");
            File.WriteAllText(Path.Combine(game, "not-map.w3n.txt"), "ordinary addon");
            string backup = RestorationService.Restore(game, keepExtensions);
            foreach (string relative in preserved)
                check(File.Exists(Path.Combine(game, relative)) && File.ReadAllText(Path.Combine(game, relative)) == "USER DATA: " + relative &&
                    !File.Exists(Path.Combine(backup, relative)), "F2 restoration keeps map/campaign bytes in place: " + relative + " / " + keepExtensions);
            check(File.ReadAllText(Path.Combine(backup, "SodaFat.mix")) == "obsolete addon" && File.Exists(Path.Combine(backup, "not-map.w3n.txt")),
                "F2 retaining campaigns does not prevent normal addon removal: " + keepExtensions);
        }
    }
    private static bool Rejected(Action action)
    {
        try { action(); return false; }
        catch (Exception e) when (e is IOException or InvalidOperationException or UnauthorizedAccessException) { Console.WriteLine("Expected rejection: " + e.Message); return true; }
    }
    private static void Junction(string link, string target)
    {
        // Both paths are generated beneath this test's disposable fixture.
        string script = Path.Combine(Path.GetDirectoryName(link)!, "junction.ps1");
        File.WriteAllText(script, "param($link,$target)\n$ErrorActionPreference='Stop'\nNew-Item -ItemType Junction -Path $link -Target $target | Out-Null\n");
        var start = new ProcessStartInfo("powershell.exe") { UseShellExecute = false, CreateNoWindow = true, RedirectStandardError = true, RedirectStandardOutput = true };
        foreach (string arg in new[] { "-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass", "-File", script, link, target }) start.ArgumentList.Add(arg);
        using var process = Process.Start(start)!;
        if (!process.WaitForExit(10000) || process.ExitCode != 0) throw new IOException("Fixture junction creation failed: " + process.StandardError.ReadToEnd());
    }
    private static void RestorationLinks(string fixture, Action<bool, string> check)
    {
        string root = Path.Combine(fixture, "restore-links");
        string game = Path.Combine(root, "actual", "Game"); Directory.CreateDirectory(game);
        File.WriteAllText(Path.Combine(game, "War3.exe"), "inert marker, never executed");
        File.WriteAllText(Path.Combine(game, "SodaFat.mix"), "addon");
        string link = Path.Combine(root, "alias"); Junction(link, Path.Combine(root, "actual"));
        try {
            string selected = Path.Combine(link, "Game");
            check(File.Exists(Path.Combine(selected, "War3.exe")), "N2 junction fixture resolves the real game marker");
            check(Rejected(() => PathGuard.EnsureGameNotRunning(selected)), "N2 process guard rejects a linked ancestor of the selected game");
            bool linkRejected = false;
            try { RestorationService.Restore(selected, true); }
            catch (InvalidOperationException e) { linkRejected = e.Message.Contains("目錄連結"); }
            check(linkRejected, "N2 restoration rejects a parent junction explicitly before moving files");
            check(File.Exists(Path.Combine(game, "SodaFat.mix")) && !Directory.Exists(Path.Combine(game, "Backups")),
                "N2 rejected restoration leaves the addon and creates no backup directory");
        } finally { Directory.Delete(link); } // Delete only our junction, never recurse through it.
        File.WriteAllText(Path.Combine(game, "SodaFat.mix"), "addon");
        string backup = RestorationService.Restore(game, true);
        check(File.ReadAllText(Path.Combine(backup, "SodaFat.mix")) == "addon" && File.Exists(Path.Combine(game, "War3.exe")),
            "N2 physical game folders retain normal recoverable restoration");
    }
    private static void ExportLinks(string fixture, Action<bool, string> check)
    {
        string root = Path.Combine(fixture, "export-links"); Directory.CreateDirectory(root);
        string path = Path.Combine(root, "map.mpq"); MapArchiveEditor.CreateArchive(path);
        using var editor = new MapArchiveEditor(path) { ReadOnly = false };
        editor.WriteEntry("a-safe.txt", Encoding.ASCII.GetBytes("SAFE"));
        editor.WriteEntry("linked\\resource.txt", Encoding.ASCII.GetBytes("ESCAPE"));
        string export = Path.Combine(root, "export"), outside = Path.Combine(root, "outside");
        Directory.CreateDirectory(export); Directory.CreateDirectory(outside);
        File.WriteAllText(Path.Combine(outside, "kept.txt"), "KEPT");
        string link = Path.Combine(export, "linked"); Junction(link, outside);
        try {
            var entries = editor.GetEntries().Where(e => !e.Name.StartsWith('('));
            check(Rejected(() => editor.ExtractEntries(entries, export)), "N3 export rejects linked resource ancestors during batch planning");
            check(!File.Exists(Path.Combine(outside, "resource.txt")) && File.ReadAllText(Path.Combine(outside, "kept.txt")) == "KEPT",
                "N3 export cannot write outside its selected physical directory");
            check(!File.Exists(Path.Combine(export, "a-safe.txt")) && Directory.GetFiles(export, "*.exporting").Length == 0,
                "N3 rejected batch writes no earlier resource or staging payload");
        } finally { Directory.Delete(link); }
        link = Path.Combine(root, "root-alias"); Junction(link, export);
        try {
            check(Rejected(() => editor.ExtractEntries(editor.GetEntries().Where(e => e.Name == "a-safe.txt"), link)), "N3 export rejects a linked selected root");
        } finally { Directory.Delete(link); }
        editor.ExtractEntries(editor.GetEntries().Where(e => !e.Name.StartsWith('(')), export);
        check(File.ReadAllText(Path.Combine(export, "linked", "resource.txt")) == "ESCAPE", "N3 normal nested exports still succeed");
    }
    private static void InternalAliases(string fixture, Action<bool, string> check)
    {
        foreach (string operation in new[] { "add", "rewrite", "forced", "recompress", "attributes", "delete", "rename", "compact", "sign" }) {
            string path = Path.Combine(fixture, "internal-alias-" + operation + ".mpq"); MapArchiveEditor.CreateArchive(path);
            using (var setup = new MapArchiveEditor(path) { ReadOnly = false }) {
                setup.WriteEntry("alias.txt", Encoding.ASCII.GetBytes("alias.txt\r\nkeep.txt\r\n"));
                setup.WriteEntry("keep.txt", Encoding.ASCII.GetBytes("KNOWN RESOURCE"));
                var entries = setup.GetEntries();
                PatchAlias(setup, path, entries.Single(e => e.Name == "(listfile)"), entries.Single(e => e.Name == "alias.txt").BlockIndex);
            }
            using var editor = new MapArchiveEditor(path) { ReadOnly = false };
            byte[] source = File.ReadAllBytes(path), payload = editor.ReadEntry("alias.txt");
            var keep = editor.GetEntries().Single(e => e.Name == "keep.txt");
            bool rejected = Rejected(() => {
                switch (operation) {
                    case "add": editor.WriteEntry("new.txt", Encoding.ASCII.GetBytes("NEW")); break;
                    case "rewrite": editor.WriteEntry("keep.txt", Encoding.ASCII.GetBytes("CHANGED")); break;
                    case "forced": editor.WriteEntry("keep.txt", Encoding.ASCII.GetBytes("CHANGED"), force: true); break;
                    case "recompress": editor.Recompress(CancellationToken.None); break;
                    case "attributes": editor.UpdateAttributes(); break;
                    case "delete": editor.DeleteEntries(new[] { keep }); break;
                    case "rename": editor.RenameEntry(keep, "renamed.txt"); break;
                    case "compact": editor.CompactArchive(); break;
                    case "sign": editor.AddWeakSignature(); break;
                }
            });
            bool dangerous = operation is not ("compact" or "sign");
            check(rejected == dangerous, "F1 internal block aliases are guarded only for invalidating edits: " + operation);
            check(!dangerous || (File.ReadAllBytes(path).SequenceEqual(source) && editor.LastBackup == null),
                "F1 rejected edit preserves the source bytes and makes no committed backup: " + operation);
            bool readable = false;
            try { readable = editor.ReadEntry("alias.txt").SequenceEqual(payload); } catch (IOException) { }
            check(readable, "F1 original shared resource remains readable: " + operation);
            check(Directory.GetFiles(fixture, Path.GetFileName(path) + ".editing-*").Length == 0, "F1 no transaction copy survives: " + operation);
        }
        string ordinary = Path.Combine(fixture, "ordinary-alias.mpq"); MapArchiveEditor.CreateArchive(ordinary);
        using (var setup = new MapArchiveEditor(ordinary) { ReadOnly = false }) {
            setup.WriteEntry("known.txt", Encoding.ASCII.GetBytes("SHARED")); setup.WriteEntry("alias.txt", Encoding.ASCII.GetBytes("ORPHAN"));
            var entries = setup.GetEntries();
            PatchAlias(setup, ordinary, entries.Single(e => e.Name == "alias.txt"), entries.Single(e => e.Name == "known.txt").BlockIndex);
        }
        using var safe = new MapArchiveEditor(ordinary) { ReadOnly = false };
        safe.WriteEntry("unrelated.txt", Encoding.ASCII.GetBytes("NEW"));
        check(Encoding.ASCII.GetString(safe.ReadEntry("known.txt")) == "SHARED" && safe.ReadEntry("alias.txt").SequenceEqual(safe.ReadEntry("known.txt")),
            "F1 unrelated edits remain allowed for ordinary shared resource blocks");
    }
    private static void Attributes(string fixture, Action<bool, string> check)
    {
        foreach (int damagedSector in new[] { 0, 1, 2 }) {
            string path = Path.Combine(fixture, "attributes-corrupt-" + damagedSector + ".mpq"); MapArchiveEditor.CreateArchive(path);
            using (var setup = new MapArchiveEditor(path) { ReadOnly = false }) {
                setup.WriteEntry("damaged.txt", Encoding.ASCII.GetBytes(new string('A', 9000)));
                var entry = setup.GetEntries().Single(e => e.Name == "damaged.txt");
                var block = setup.GetTable(false).Single(e => e.Index == entry.BlockIndex);
                int position = checked((int)Hex(block.Column1));
                byte[] bytes = File.ReadAllBytes(path);
                int sector = checked((int)BitConverter.ToUInt32(bytes, position + damagedSector * 4));
                bytes[position + sector] = 0xFF; File.WriteAllBytes(path, bytes);
            }
            using var editor = new MapArchiveEditor(path) { ReadOnly = false };
            byte[] source = File.ReadAllBytes(path);
            check(Rejected(() => editor.ReadEntry("damaged.txt")), "F3 fixture payload really fails to read: sector " + damagedSector);
            check(Rejected(editor.UpdateAttributes), "F3 attributes refuses incomplete payload reads: sector " + damagedSector);
            check(File.ReadAllBytes(path).SequenceEqual(source) && editor.LastBackup == null &&
                Directory.GetFiles(fixture, Path.GetFileName(path) + ".editing-*").Length == 0,
                "F3 failed attributes retains original bytes without a commit or staging file: sector " + damagedSector);
        }
        string good = Path.Combine(fixture, "attributes-good.mpq"); MapArchiveEditor.CreateArchive(good);
        using var normal = new MapArchiveEditor(good) { ReadOnly = false };
        byte[] data = Enumerable.Range(0, 9017).Select(i => (byte)(i * 73)).ToArray();
        normal.WriteEntry("full.bin", data); normal.WriteEntry("empty.bin", Array.Empty<byte>()); normal.UpdateAttributes();
        byte[] attributes = normal.ReadEntry("(attributes)"); int count = normal.GetTable(false).Count;
        foreach (var entry in normal.GetEntries().Where(e => e.Name is "full.bin" or "empty.bin")) {
            byte[] expected = entry.Name == "full.bin" ? data : Array.Empty<byte>();
            int index = checked((int)entry.BlockIndex);
            check(attributes.AsSpan(8 + count * 12 + index * 16, 16).SequenceEqual(MD5.HashData(expected)), "F3 attributes MD5 covers the entire payload: " + entry.Name);
            check(BitConverter.ToUInt32(attributes, 8 + index * 4) == Crc32(expected), "F3 attributes CRC32 covers the entire payload: " + entry.Name);
        }
    }
    private static uint Crc32(byte[] bytes)
    {
        uint crc = uint.MaxValue;
        foreach (byte value in bytes) { crc ^= value; for (int bit = 0; bit < 8; bit++) crc = (crc >> 1) ^ ((crc & 1) != 0 ? 0xEDB88320u : 0); }
        return ~crc;
    }
    private static uint Hex(string text) => uint.Parse(text[2..], NumberStyles.HexNumber);
    private static void PatchAlias(MapArchiveEditor editor, string path, MapArchiveEntry alias, uint block)
    {
        byte[] archive = File.ReadAllBytes(path);
        int offset = checked((int)BitConverter.ToUInt32(archive, 16));
        byte[] table = editor.GetTable(true).SelectMany(row => new[] { row.Column1, row.Column2, row.Column3, row.Column4 }.SelectMany(cell => BitConverter.GetBytes(Hex(cell)))).ToArray();
        BitConverter.GetBytes(block).CopyTo(table, checked((int)alias.HashIndex * 16 + 12));
        uint[] crypt = new uint[0x500]; uint seed = 0x00100001;
        unchecked {
            for (uint i = 0; i < 0x100; i++) for (uint j = 0; j < 5; j++) {
                seed = (seed * 125 + 3) % 0x2AAAAB; uint high = (seed & 0xFFFF) << 16;
                seed = (seed * 125 + 3) % 0x2AAAAB; crypt[i + j * 0x100] = high | (seed & 0xFFFF);
            }
            uint key = 0xC3AF3770, state = 0xEEEEEEEE;
            for (int i = 0; i < table.Length; i += 4) {
                uint plain = BitConverter.ToUInt32(table, i); state += crypt[0x400 + (key & 0xFF)];
                BitConverter.GetBytes(plain ^ (key + state)).CopyTo(archive, offset + i);
                key = ((~key << 21) + 0x11111111) | (key >> 11); state = plain + state + (state << 5) + 3;
            }
        }
        File.WriteAllBytes(path, archive);
    }
    private static void ScriptShortcuts(string fixture, Action<bool, string> check)
    {
        var app = new Application { ShutdownMode = ShutdownMode.OnExplicitShutdown };
        SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext(app.Dispatcher));
        Review20261006Tests.ResetUi(fixture, check);
        Review20261006FollowupTests.SaveUi(fixture, check);
        Review20261006ThirdTests.Ui(fixture, check);
        Review20261006FourthTests.Ui(fixture, check);
        Review20261007Tests.Ui(fixture, check);
        Review20261007SecondTests.Ui(fixture, check);
        Review20261007ThirdTests.Ui(fixture, check);
        Review20261007FourthTests.Ui(fixture, check);
        Review20261007FifthTests.Ui(fixture, check);
        Review20261007SixthTests.Ui(fixture, check);
        int dialogs = 0;
        EventManager.RegisterClassHandler(typeof(Window), FrameworkElement.LoadedEvent, new RoutedEventHandler((sender, _) => {
            if (sender is Window window && window.GetType().FullName == "WC3.SharedUI.ConfirmationDialog") {
                dialogs++; window.Opacity = 0; window.ShowInTaskbar = false; window.Dispatcher.BeginInvoke(window.Close);
            }
        }));
        try {
            foreach (string name in new[] { "war3map.j", "Scripts\\war3map.j" }) {
                string path = Path.Combine(fixture, name.Replace('\\', '-') + ".mpq"); MapArchiveEditor.CreateArchive(path);
                byte[] bytes = new byte[] { 0xEF, 0xBB, 0xBF }.Concat(Encoding.UTF8.GetBytes("globals\r\nendglobals\r\nfunction main takes nothing returns nothing\r\n// 測試\r\nendfunction\r\n")).ToArray();
                using (var setup = new MapArchiveEditor(path) { ReadOnly = false }) setup.WriteEntry(name, bytes, 0x804);
                using var page = new MapEditorPage(); // Never show the page or launch game services.
                Pump(page.OpenArchiveAsync(path));
                Invoke(page, "LoadJass_Click");
                var text = (TextBox)page.FindName("textEditor");
                check(text.Text.Contains("// 測試") && Field<MapArchiveEntry?>(page, "_textEntry")?.Locale == 0x804,
                    "F2 actual JASS shortcut loads the script with its non-neutral locale: " + name);
                ((TextBox)page.FindName("functionsEditor")).Text = "function LocalFixture takes nothing returns nothing\nendfunction";
                ((TextBox)page.FindName("mainEditor")).Text = "call LocalFixture()";
                byte[] source = File.ReadAllBytes(path);
                Invoke(page, "InjectPreview_Click");
                check(text.Text.Contains("call LocalFixture()") && Field<MapArchiveEntry?>(page, "_textEntry")?.Locale == 0x804,
                    "F2 actual injection preview retains the script locale: " + name);
                check(File.ReadAllBytes(path).SequenceEqual(source), "F2 preview does not save to the map: " + name);
                ((CheckBox)page.FindName("readOnlyBox")).IsChecked = false;
                Invoke(page, "SaveText_Click");
                using var verify = new MapArchiveEditor(path);
                byte[] saved = verify.ReadEntry(name, 0x804);
                check(saved.AsSpan().StartsWith(new byte[] { 0xEF, 0xBB, 0xBF }) && Encoding.UTF8.GetString(saved).Contains("call LocalFixture()") &&
                    verify.GetEntries().Count(e => e.Name == name) == 1, "F2 save updates the same locale and preserves UTF-8 BOM: " + name);
            }
            check(dialogs == 0, "F2 script shortcuts complete without error or confirmation dialogs");
        } finally { app.Shutdown(); SynchronizationContext.SetSynchronizationContext(null); }
    }
    private static T Field<T>(object instance, string name) => (T)instance.GetType().GetField(name, BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(instance)!;
    private static void Invoke(MapEditorPage page, string name)
    {
        page.GetType().GetMethod(name, BindingFlags.Instance | BindingFlags.NonPublic)!.Invoke(page, new object[] { page, new RoutedEventArgs() });
        var task = new TaskCompletionSource();
        var timer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(10) };
        var watch = Stopwatch.StartNew();
        timer.Tick += (_, _) => { if (!page.IsBusy || watch.Elapsed > TimeSpan.FromSeconds(10)) { timer.Stop(); task.SetResult(); } };
        timer.Start(); Pump(task.Task);
        if (page.IsBusy) throw new TimeoutException("UI fixture remained busy.");
    }
    private static void Pump(Task task)
    {
        if (task.IsCompleted) { task.GetAwaiter().GetResult(); return; }
        var frame = new DispatcherFrame();
        task.ContinueWith(_ => Dispatcher.CurrentDispatcher.BeginInvoke(() => frame.Continue = false), TaskScheduler.FromCurrentSynchronizationContext());
        Dispatcher.PushFrame(frame); task.GetAwaiter().GetResult();
    }
}
