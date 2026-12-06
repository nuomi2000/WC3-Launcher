using System.IO;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Text;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
using war3launcherWPF;
using war3launcherWPF.Services;
using war3launcherWPF.Services.Interfaces;
using war3launcherWPF.ViewModels;

internal static class MapEditorExportTests
{
    public static void Run(string fixture, Action<bool, string> check)
    {
        string root = Path.Combine(fixture, "map-editor-export-buttons");
        Directory.CreateDirectory(root);
        var previous = SynchronizationContext.Current;
        SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext());
        // RunAsync reports expected export rejections through the real app
        // dialog. Close only this test's dialogs after they have loaded.
        bool active = true;
        var dialogType = typeof(MapEditorPage).Assembly.GetType("WC3.SharedUI.ConfirmationDialog", throwOnError: true)!;
        EventManager.RegisterClassHandler(typeof(Window), FrameworkElement.LoadedEvent, new RoutedEventHandler((sender, _) => {
            if (active && sender is Window dialog && dialogType.IsInstanceOfType(dialog))
                dialog.Dispatcher.BeginInvoke(new Action(dialog.Close));
        }));
        try {
            foreach (bool image in new[] { false, true }) {
                string kind = image ? "image" : "ids";
                string directory = Path.Combine(root, kind); Directory.CreateDirectory(directory);
                using var page = CreatePage(directory, out string map);
                byte[] original = File.ReadAllBytes(map);
                string alias = Path.Combine(directory, image ? "map-alias.png" : "map-alias.csv");
                if (!CreateHardLinkW(alias, map, 0))
                    throw new IOException("Cannot create the self-owned export hard-link fixture: " + Marshal.GetLastWin32Error());
                ClickExport(page, image, alias);
                check(original.SequenceEqual(File.ReadAllBytes(map)) && original.SequenceEqual(File.ReadAllBytes(alias)) &&
                    ((CheckBox)page.FindName("readOnlyBox")).IsChecked == true && !File.Exists(map + ".sebak"),
                    "Oct16 actual " + kind + " export button rejects a source-map hard link without changing the read-only map");

                // A failed source-alias check must still leave the page able to
                // write a normal destination without changing its opened map.
                string output = Path.Combine(directory, image ? "export.png" : "export.csv");
                ClickExport(page, image, output);
                bool complete = File.Exists(output) && (image ? ImageMatches(File.ReadAllBytes(output)) :
                    File.ReadAllBytes(output).AsSpan().StartsWith(Encoding.UTF8.GetPreamble()) && File.ReadAllText(output).Contains("匯出物品"));
                check(complete, "Oct16 actual " + kind + " export button writes its complete separate output with the expected format: " + Status(page));
                if (!complete) continue;
                byte[] beforeFailure = File.ReadAllBytes(output);
                using (var locked = new FileStream(output, FileMode.Open, FileAccess.ReadWrite, FileShare.None)) {
                    ClickExport(page, image, output);
                    check(locked.Length == beforeFailure.Length,
                        "Oct16 actual " + kind + " export button cannot truncate a locked destination");
                }
                check(beforeFailure.SequenceEqual(File.ReadAllBytes(output)) && !Directory.EnumerateFiles(directory, "*.exporting").Any(),
                    "Oct16 actual " + kind + " export failure preserves the previous destination and removes its stage");
            }
            AtomicFailure(root, check);
            MapCatalogue(root, check);
        }
        finally { active = false; SynchronizationContext.SetSynchronizationContext(previous); }
    }

    private static MapEditorPage CreatePage(string root, out string map)
    {
        string objects = Path.Combine(root, "objects.bin"), texture = Path.Combine(root, "texture.png");
        File.WriteAllBytes(objects, MapObjectIdTests.ObjectFile("I000", "I001", false, 2, ("unam", 0, "匯出物品")));
        byte[] pixels = [0, 0, 255, 255, 0, 255, 0, 128, 255, 0, 0, 64, 255, 255, 255, 0];
        var bitmap = BitmapSource.Create(2, 2, 96, 96, PixelFormats.Bgra32, null, pixels, 8); bitmap.Freeze();
        File.WriteAllBytes(texture, MapImageTools.Encode(bitmap, ".png"));
        map = Path.Combine(root, "source.w3x");
        MapArchiveEditor.CreateArchive(map, files: [(objects, "war3map.w3t"), (texture, "Textures\\fixture.png")]);
        var page = new MapEditorPage();
        Pump(page.OpenArchiveAsync(map), page.Dispatcher);
        Pump(page.ExtractObjectIdsAsync(), page.Dispatcher);
        if (page.ObjectIds.Count == 0) throw new InvalidDataException("The export fixture must contain an extractable object.");
        // Open/analysis continuations can finish before queued WPF bindings.
        // Set selection only after the real file grid has received its items.
        Pump(page.Dispatcher.InvokeAsync(() => { }, DispatcherPriority.ContextIdle).Task, page.Dispatcher);
        var grid = (DataGrid)page.FindName("filesGrid");
        var entry = page.Entries.Single(e => e.Name == "Textures\\fixture.png");
        if (!grid.Items.Contains(entry)) throw new InvalidOperationException("The self-owned image resource is not bound to the file grid.");
        grid.SelectedItem = entry;
        Click(page, "圖片", "讀取選取圖片");
        if (((Image)page.FindName("imagePreview")).Source is not BitmapSource)
            throw new InvalidOperationException("The image fixture was not loaded; alias checks would be inconclusive: " + Status(page));
        return page;
    }

    private static string Status(MapEditorPage page) => ((TextBlock)page.FindName("editorStatusText")).Text;

    private static bool ImageMatches(byte[] bytes)
    {
        var bitmap = MapImageTools.Decode(bytes, ".png");
        byte[] actual = new byte[16];
        new FormatConvertedBitmap(bitmap, PixelFormats.Bgra32, null, 0).CopyPixels(actual, 8, 0);
        return bitmap.PixelWidth == 2 && bitmap.PixelHeight == 2 &&
            actual.SequenceEqual(new byte[] { 0, 0, 255, 255, 0, 255, 0, 128, 255, 0, 0, 64, 255, 255, 255, 0 });
    }

    private static void ClickExport(MapEditorPage page, bool image, string destination)
    {
        page.ExportDestinationSelector = (_, _) => destination;
        Click(page, image ? "圖片" : "物件 ID", image ? "轉換並匯出…" : "匯出列表…");
    }

    private static void Click(MapEditorPage page, string tabHeader, string label)
    {
        // Analysis also has an "匯出列表…" button. Scope the real click to
        // the requested tool tab so it cannot select the analysis exporter.
        var tabs = (TabControl)page.FindName("editorTabs");
        var tab = tabs.Items.Cast<TabItem>().Single(item => Equals(item.Header, tabHeader));
        tabs.SelectedItem = tab;
        Nodes(tab).OfType<Button>().Single(button => Equals(button.Content, label))
            .RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        if (!page.IsBusy) return;
        var frame = new DispatcherFrame();
        var deadline = DateTime.UtcNow.AddSeconds(20);
        bool timedOut = false;
        var timer = new DispatcherTimer(DispatcherPriority.Background) { Interval = TimeSpan.FromMilliseconds(10) };
        timer.Tick += (_, _) => {
            timedOut = DateTime.UtcNow >= deadline;
            if (!page.IsBusy || timedOut) frame.Continue = false;
        };
        timer.Start();
        try { Dispatcher.PushFrame(frame); }
        finally { timer.Stop(); }
        if (timedOut) throw new TimeoutException("The self-owned map export UI did not finish.");
    }

    private static void Pump(Task task, Dispatcher dispatcher)
    {
        if (!task.IsCompleted) {
            var frame = new DispatcherFrame();
            _ = task.ContinueWith(_ => dispatcher.BeginInvoke(new Action(() => frame.Continue = false)), TaskScheduler.Default);
            Dispatcher.PushFrame(frame);
        }
        task.GetAwaiter().GetResult();
    }

    private static IEnumerable<DependencyObject> Nodes(DependencyObject parent)
    {
        yield return parent;
        foreach (object child in LogicalTreeHelper.GetChildren(parent))
            if (child is DependencyObject node) foreach (var descendant in Nodes(node)) yield return descendant;
    }

    private static void AtomicFailure(string root, Action<bool, string> check)
    {
        string map = Path.Combine(root, "atomic-source.w3x"), output = Path.Combine(root, "atomic-output.txt");
        File.WriteAllBytes(map, [77, 80, 81, 26]); File.WriteAllText(output, "previous complete export");
        bool failed = false;
        try { MapFileExport.Write(output, map, stream => { stream.Write([1, 2, 3]); throw new IOException("Self-owned fixture renderer failed after partial output."); }); }
        catch (IOException) { failed = true; }
        check(failed && File.ReadAllText(output) == "previous complete export" && !Directory.EnumerateFiles(root, "*.exporting").Any(),
            "Oct16 partial export rendering preserves the complete prior file and cleans its owned stage");
    }

    private static void MapCatalogue(string fixture, Action<bool, string> check)
    {
        string root = Path.Combine(fixture, "catalogue"); Directory.CreateDirectory(root);
        var model = new MapManagerViewModel(new Log(), new FixtureWarcraft(root));
        Pump(model.Initialization, Dispatcher.CurrentDispatcher);
        string[] maps = [Path.Combine(root, "first.w3x"), Path.Combine(root, "second.w3m")];
        foreach (string map in maps) {
            MapArchiveEditor.CreateArchive(map);
            model.AllMaps.Add(new MapInfoViewModel { FilePath = map, FileName = Path.GetFileName(map), MapName = "Catalogue fixture" });
        }
        var originals = maps.ToDictionary(path => path, File.ReadAllBytes);
        var export = typeof(MapManagerViewModel).GetMethod("ExportMapInfoToFile", BindingFlags.Instance | BindingFlags.NonPublic)!;
        string alias = Path.Combine(root, "second-alias.csv");
        if (!CreateHardLinkW(alias, maps[1], 0)) throw new IOException("Cannot create the catalogue source hard-link fixture.");
        foreach (string destination in new[] { maps[0], alias }) {
            bool rejected = false;
            try { export.Invoke(model, [destination]); }
            catch (TargetInvocationException error) when (error.InnerException is IOException) { rejected = true; }
            check(rejected && originals.All(file => file.Value.SequenceEqual(File.ReadAllBytes(file.Key))),
                "Oct16 actual map catalogue exporter rejects every source map and aliases to later entries");
        }
        string output = Path.Combine(root, "catalogue.csv"); export.Invoke(model, [output]);
        check(File.ReadAllLines(output).Length == 3 && File.ReadAllText(output).Contains("second.w3m") &&
            originals.All(file => file.Value.SequenceEqual(File.ReadAllBytes(file.Key))),
            "Oct16 map catalogue exports a complete independent report while protecting all source maps");
        string changed = Path.Combine(root, "changed-during-render.csv"); bool conflict = false;
        try { MapFileExport.WriteFromMaps(changed, maps, stream => {
            stream.Write([1, 2, 3]);
            if (!CreateHardLinkW(changed, maps[1], 0)) throw new InvalidOperationException("Cannot create submission-time catalogue alias.");
        }); }
        catch (IOException) { conflict = true; }
        check(conflict && originals.All(file => file.Value.SequenceEqual(File.ReadAllBytes(file.Key))) &&
            File.ReadAllBytes(changed).SequenceEqual(originals[maps[1]]) && !Directory.EnumerateFiles(root, "*.exporting").Any(),
            "Oct16 multi-map export rechecks every source identity before submitting its complete stage");
    }

    private sealed class Log : ILogger
    {
        public void LogInformation(string message) { } public void LogWarning(string message) { }
        public void LogDebug(string message) { } public void LogError(string message, Exception? exception = null) { }
    }

    private sealed class FixtureWarcraft(string root) : IWarcraftService
    {
        public Task<string> GetInstallPathAsync() => Task.FromResult(root);
        public Task UpdateRegistryAsync(string path, string name) => throw new NotSupportedException();
        public Task UpdateEverConfigAsync(string path, string mode, string? name = null) => throw new NotSupportedException();
        public Task RestoreConfigAsync(string path) => throw new NotSupportedException();
        public Task StartProcessAsync(string path, string file, string args) => throw new NotSupportedException();
        public Task CopyFontFilesAsync(string source, string target, string font) => throw new NotSupportedException();
    }

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool CreateHardLinkW(string fileName, string existingFileName, nint reserved);
}
