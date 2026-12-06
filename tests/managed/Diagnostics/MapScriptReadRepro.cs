using System.IO;
using System.Security.Cryptography;
using System.Diagnostics;
using System.Reflection;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
using war3launcherWPF.Services;

internal static class MapScriptReadRepro
{
    // Opt-in diagnostics for user-supplied maps. Never rewrites or bundles the input map.
    public static void Run(string map, string fixture, Action<bool, string> check)
    {
        byte[] fingerprint = SHA256.HashData(File.ReadAllBytes(map));
        Console.WriteLine("Culture: " + System.Globalization.CultureInfo.CurrentCulture.Name);
        using var editor = new MapArchiveEditor(map);
        Console.WriteLine("Archive: " + editor.GetSummary().Description);
        var entries = editor.GetEntries();
        Console.WriteLine("Entries: " + entries.Count);
        byte[] raw = editor.ReadEntry("war3map.j", limit:16 * 1024 * 1024);
        Console.WriteLine("Script first 8 bytes: " + Convert.ToHexString(raw.AsSpan(0, Math.Min(8, raw.Length))));
        System.Text.Encoding.RegisterProvider(System.Text.CodePagesEncodingProvider.Instance);
        foreach (int codePage in new[] { 65001, 950, 936, 54936, 1252, 28591 })
        {
            try {
                var encoding = System.Text.Encoding.GetEncoding(codePage,
                    System.Text.EncoderFallback.ExceptionFallback, System.Text.DecoderFallback.ExceptionFallback);
                string text = encoding.GetString(raw);
                Console.WriteLine($"Code page {codePage}: decoded, exact round trip={encoding.GetBytes(text).SequenceEqual(raw)}");
            } catch (System.Text.DecoderFallbackException ex) { Console.WriteLine($"Code page {codePage}: {ex.Message}"); }
        }
        foreach (var entry in entries.Where(entry => entry.Name.Contains("war3map", StringComparison.OrdinalIgnoreCase) && entry.Extension == ".j"))
            Console.WriteLine($"Script entry: {entry.Name} locale={entry.Locale:X} size={entry.Size} flags={entry.Flags:X8} block={entry.BlockIndex} hash={entry.HashIndex}");
        bool readRoot = false, extractRoot = false;
        byte[]? rootBytes = null;
        foreach (string name in new[] { "war3map.j", "scripts\\war3map.j" }) {
            try {
                byte[] bytes = editor.ReadEntry(name, limit:16 * 1024 * 1024);
                string script = MapTextDocument.Decode(bytes).Text;
                Console.WriteLine($"Read {name}: bytes={bytes.Length} text={script.Length}");
                var lines = script.Split('\n');
                Console.WriteLine($"Lines={lines.Length}, longest={lines.Max(line => line.Length)}, NULs={script.Count(c => c == '\0')}, main={script.Contains("function main takes")}, config={script.Contains("function config takes")}");
                if (name == "war3map.j") { readRoot = bytes.Length > 0; rootBytes = bytes; }
            } catch (Exception ex) { Console.WriteLine($"Read {name}: {ex.GetType().Name}: {ex.Message}"); }
            try {
                var entry = entries.FirstOrDefault(entry => entry.Name.Equals(name, StringComparison.OrdinalIgnoreCase)) ??
                    new MapArchiveEntry(name,0,0,0,0,0,0);
                string output = Path.Combine(fixture, "map-script-export");
                editor.ExtractEntries(new[] { entry }, output);
                Console.WriteLine($"Extract {name}: {new FileInfo(MapArchiveEditor.ExtractionPath(output,name)).Length} bytes");
                if (name == "war3map.j") extractRoot = rootBytes != null &&
                    File.ReadAllBytes(MapArchiveEditor.ExtractionPath(output, name)).SequenceEqual(rootBytes);
            } catch (Exception ex) { Console.WriteLine($"Extract {name}: {ex.GetType().Name}: {ex.Message}"); }
        }
        check(readRoot, "reported map's war3map.j can be previewed through the production editor");
        check(extractRoot, "exported war3map.j exactly matches the complete bytes read by the production editor");
        check(SHA256.HashData(File.ReadAllBytes(map)).SequenceEqual(fingerprint), "diagnosis keeps the user's map byte-for-byte unchanged");
    }

    public static void RunUi(string map, string output, Action<bool, string> check)
    {
        byte[] fingerprint = SHA256.HashData(File.ReadAllBytes(map));
        Console.WriteLine("UI culture: " + System.Globalization.CultureInfo.CurrentCulture.Name);
        Directory.CreateDirectory(output);
        var application = new Application { ShutdownMode = ShutdownMode.OnExplicitShutdown };
        var previousContext = SynchronizationContext.Current;
        SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext());
        var maps = new war3launcherWPF.MapManager();
        var window = new Window { Content = maps };
        try
        {
            void Await(Task task)
            {
                var frame = new DispatcherFrame();
                _ = task.ContinueWith(_ => maps.Dispatcher.BeginInvoke(new Action(() => frame.Continue = false)));
                Dispatcher.PushFrame(frame);
                task.GetAwaiter().GetResult();
            }
            var timer = Stopwatch.StartNew();
            Await(maps.OpenEditorAsync(map));
            Console.WriteLine($"Open UI: {timer.Elapsed.TotalMilliseconds:F0} ms");
            var editor = ((Grid)maps.FindName("editorHost")).Children.OfType<war3launcherWPF.MapEditorPage>().Single();
            var tabs = (TabControl)editor.FindName("editorTabs");
            tabs.SelectedIndex = 1;
            timer.Restart();
            var load = typeof(war3launcherWPF.MapEditorPage).GetMethod("LoadTextAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
            Await((Task)load.Invoke(editor, new object[] { "war3map.j", (uint)0 })!);
            Console.WriteLine($"Load UI: {timer.Elapsed.TotalMilliseconds:F0} ms");
            using var archive = new MapArchiveEditor(map);
            byte[] scriptBytes = archive.ReadEntry("war3map.j", limit:16 * 1024 * 1024);
            string expected = MapTextDocument.Decode(scriptBytes).Text;
            var text = (TextBox)editor.FindName("textEditor");
            check(text.Text == expected && text.Text.Length > 0 && !editor.IsBusy, "real map manager and script editor display the complete reported script");
            var encode = typeof(war3launcherWPF.MapEditorPage).GetMethod("EncodeText", BindingFlags.Instance | BindingFlags.NonPublic)!;
            check(((byte[])encode.Invoke(editor, null)!).SequenceEqual(scriptBytes), "actual text export path preserves every original script byte");
            timer.Restart();
            maps.Measure(new Size(1120, 760));
            maps.Arrange(new Rect(0, 0, 1120, 760));
            maps.UpdateLayout();
            maps.Dispatcher.Invoke(() => { }, DispatcherPriority.ContextIdle);
            maps.UpdateLayout();
            var bitmap = new RenderTargetBitmap(1120, 760, 96, 96, PixelFormats.Pbgra32);
            bitmap.Render(maps);
            var encoder = new PngBitmapEncoder();
            encoder.Frames.Add(BitmapFrame.Create(bitmap));
            using (var stream = File.Create(Path.Combine(output, "test-map-script.png"))) encoder.Save(stream);
            Console.WriteLine($"Layout/render UI: {timer.Elapsed.TotalMilliseconds:F0} ms, lines={text.LineCount}");
            check(text.ActualHeight > 0 && text.ActualWidth > 0 && text.LineCount > 1, "script preview is visible in the actual WPF layout");
            foreach (var entry in editor.Entries.Where(entry => entry.Name.Equals("war3map.j", StringComparison.OrdinalIgnoreCase)))
            {
                ((DataGrid)editor.FindName("filesGrid")).SelectedItem = entry;
                var preview = typeof(war3launcherWPF.MapEditorPage).GetMethod("PreviewSelectedAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
                Await((Task)preview.Invoke(editor, null)!);
                check(text.Text == expected, $"selecting script row at block {entry.BlockIndex} displays the playable script");
            }
            editor.Dispose();
            check(SHA256.HashData(File.ReadAllBytes(map)).SequenceEqual(fingerprint), "UI script preview keeps the user's map byte-for-byte unchanged");
        }
        finally
        {
            window.Close();
            SynchronizationContext.SetSynchronizationContext(previousContext);
            application.Shutdown();
        }
    }
}
