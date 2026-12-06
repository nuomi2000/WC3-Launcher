using System.IO;
using System.Reflection;
using System.Text;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
using war3launcherWPF;
using war3launcherWPF.Services;

internal static class Review20261007SecondTests
{
    public static void Run(string fixture, Action<bool, string> check)
    {
        foreach (int height in new[] { 1, 2, 4 }) {
            byte[] data = RawBlp(1, height);
            BitmapSource? image = null;
            try { image = MapImageTools.Decode(data, ".BLP"); } catch (InvalidDataException) { }
            check(image?.PixelWidth == 1 && image.PixelHeight == height && image.IsFrozen,
                "Oct7 second valid raw BLP2 loads including the 152-byte image: " + height);
            bool roundTrip = false;
            if (image != null) {
                byte[] originalPixels = new byte[height * 4]; image.CopyPixels(originalPixels, 4, 0);
                var png = MapImageTools.Decode(MapImageTools.Encode(image, ".png"), ".png");
                var normalized = new FormatConvertedBitmap(png, PixelFormats.Bgra32, null, 0);
                byte[] exportedPixels = new byte[height * 4]; normalized.CopyPixels(exportedPixels, 4, 0);
                roundTrip = originalPixels.SequenceEqual(exportedPixels);
            }
            check(roundTrip, "Oct7 second valid raw BLP2 remains convertible without pixel loss: " + height);
        }
        byte[] small = RawBlp(1, 1);
        Reject(Array.Empty<byte>(), "empty header", check);
        Reject(small[..3], "truncated magic", check);
        Reject(small[..147], "truncated BLP2 header", check);
        byte[] blp1Header = new byte[155]; Encoding.ASCII.GetBytes("BLP1").CopyTo(blp1Header, 0);
        Reject(blp1Header, "truncated BLP1 header", check);
        Reject(small[..151], "truncated BLP2 mip payload", check);
        byte[] invalidOffset = (byte[])small.Clone(); BitConverter.GetBytes(uint.MaxValue).CopyTo(invalidOffset, 20);
        Reject(invalidOffset, "overflowing BLP2 mip offset", check);
        byte[] oversized = (byte[])small.Clone(); BitConverter.GetBytes(8193).CopyTo(oversized, 12);
        Reject(oversized, "oversized BLP2 dimensions", check);
        bool badMip = false; try { MapImageTools.Decode(small, ".blp", 1); } catch (ArgumentOutOfRangeException) { badMip = true; } catch (InvalidDataException ex) when (ex.Message.Contains("Mip")) { badMip = true; } catch (InvalidDataException) { }
        check(badMip, "Oct7 second absent BLP2 mip is rejected by mip validation rather than header validation");

        var control = BitmapSource.Create(2, 2, 96, 96, PixelFormats.Bgra32, null,
            Enumerable.Repeat(new byte[] { 20, 40, 60, 255 }, 4).SelectMany(p => p).ToArray(), 8);
        byte[] blp1 = MapImageTools.Encode(control, ".blp");
        check(Encoding.ASCII.GetString(blp1, 0, 4) == "BLP1" && MapImageTools.Decode(blp1, ".blp").PixelWidth == 2,
            "Oct7 second existing BLP1 JPEG conversion remains supported");
        check(MapImageTools.Decode(blp1, ".blp", 1).PixelWidth == 1, "Oct7 second existing BLP1 mip chain remains supported");
        Reject(blp1[..159], "truncated BLP1 JPEG header", check);
    }

    public static void Ui(string fixture, Action<bool, string> check)
    {
        bool ownsApp = Application.Current == null;
        var app = Application.Current ?? new Application { ShutdownMode = ShutdownMode.OnExplicitShutdown };
        var previous = SynchronizationContext.Current;
        SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext(app.Dispatcher));
        try {
            string map = Path.Combine(fixture, "oct7-second-images.w3x"); MapArchiveEditor.CreateArchive(map);
            using (var setup = new MapArchiveEditor(map) { ReadOnly = false }) {
                setup.WriteEntry("Textures\\tiny.blp", RawBlp(1, 1));
                setup.WriteEntry("Textures\\control.blp", RawBlp(1, 2));
            }
            byte[] before = File.ReadAllBytes(map), backup = File.ReadAllBytes(map + ".sebak");
            using (var page = new MapEditorPage()) {
                Pump(page.OpenArchiveAsync(map), app);
                using var editor = new MapArchiveEditor(map);
                foreach (var entry in editor.GetEntries().Where(e => e.Extension == ".blp").OrderBy(e => e.Size)) {
                    bool loaded = false;
                    try {
                        typeof(MapEditorPage).GetMethod("SetImage", BindingFlags.Instance | BindingFlags.NonPublic)!
                            .Invoke(page, new object[] { editor.ReadEntry(entry.Name, entry.Locale), entry.Extension, entry.Name });
                        loaded = true;
                    } catch (TargetInvocationException ex) when (ex.InnerException is InvalidDataException) { }
                    int expectedHeight = entry.Name.Contains("tiny") ? 1 : 2;
                    check(loaded && ((TextBlock)page.FindName("imageInfoText")).Text.Contains(entry.Name + " · 1 × " + expectedHeight),
                        "Oct7 second actual MPQ image consumer displays valid BLP2 dimensions and resource name: " + expectedHeight);
                    var image = ((Image)page.FindName("imagePreview")).Source as BitmapSource;
                    check(loaded && image?.PixelWidth == 1 && image.PixelHeight == expectedHeight,
                        "Oct7 second actual WPF image preview receives the decoded BLP2: " + expectedHeight);
                }
            }
            check(before.SequenceEqual(File.ReadAllBytes(map)) && backup.SequenceEqual(File.ReadAllBytes(map + ".sebak")),
                "Oct7 second actual image preview preserves MPQ and backup bytes");
        } finally { SynchronizationContext.SetSynchronizationContext(previous); if (ownsApp) app.Shutdown(); }
    }
    private static void Reject(byte[] data, string label, Action<bool, string> check)
    {
        bool rejected = false; try { MapImageTools.Decode(data, ".blp"); } catch (InvalidDataException) { rejected = true; }
        check(rejected, "Oct7 second BLP validation retains rejection of " + label);
    }
    private static byte[] RawBlp(int width, int height)
    {
        using var stream = new MemoryStream(); using var writer = new BinaryWriter(stream, Encoding.ASCII, true);
        writer.Write(Encoding.ASCII.GetBytes("BLP2")); writer.Write(1);
        writer.Write(new byte[] { 3, 8, 0, 1 }); writer.Write(width); writer.Write(height);
        for (int i = 0; i < 16; i++) writer.Write(i == 0 ? 148 : 0);
        for (int i = 0; i < 16; i++) writer.Write(i == 0 ? width * height * 4 : 0);
        for (int i = 0; i < width * height; i++) writer.Write(new byte[] { 25, 70, 150, 255 });
        return stream.ToArray();
    }
    private static void Pump(Task task, Application app)
    {
        if (!task.IsCompleted) { var frame = new DispatcherFrame(); task.ContinueWith(_ => app.Dispatcher.BeginInvoke(new Action(() => frame.Continue = false)), TaskScheduler.Default); Dispatcher.PushFrame(frame); }
        task.GetAwaiter().GetResult();
    }
}
