using System.IO;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace war3launcherWPF.Services;

public sealed class ScreenshotItemInfo
{
    public required string FilePath { get; init; }
    public required string FileName { get; init; }
    public required string Extension { get; init; }
    public long FileSizeBytes { get; init; }
    public DateTime LastWriteTime { get; init; }
    public bool IsTga => Extension.Equals(".tga", StringComparison.OrdinalIgnoreCase);
    public string FormatBadge => Extension.TrimStart('.').ToUpperInvariant();
    public string FileSizeText => FileSizeBytes >= 1024 * 1024
        ? $"{FileSizeBytes / (1024.0 * 1024.0):F2} MB"
        : $"{Math.Max(1.0, FileSizeBytes / 1024.0):F0} KB";
    public string LastWriteText => LastWriteTime.ToString("yyyy/MM/dd HH:mm:ss");
}

public static class ScreenshotService
{
    private static readonly HashSet<string> SupportedExtensions = new(StringComparer.OrdinalIgnoreCase) { ".tga", ".png", ".jpg", ".jpeg", ".bmp" };

    public static string GetScreenshotsDirectory(string basePath) =>
        Path.Combine(string.IsNullOrWhiteSpace(basePath) ? GameDirectory.Current : basePath, "Screenshots");

    private static string GetPngSiblingPath(string filePath) =>
        Path.Combine(Path.GetDirectoryName(filePath) ?? throw new InvalidOperationException("截圖路徑無效。"),
            Path.GetFileNameWithoutExtension(filePath) + ".png");

    public static List<ScreenshotItemInfo> ListScreenshots(string basePath)
    {
        string dir = GetScreenshotsDirectory(basePath);
        if (!Directory.Exists(dir)) return [];

        MapArchiveEditor.RejectExportLinks(dir, allowCloudAncestors: true);
        return new DirectoryInfo(dir).EnumerateFiles("*", SafeArchiveIo.SafeEnumFlat)
            .Where(fi => SupportedExtensions.Contains(fi.Extension) && fi.Length is > 0 and <= MapArchiveEditor.MaxPreviewBytes)
            .Select(fi => new ScreenshotItemInfo
            {
                FilePath = fi.FullName, FileName = fi.Name, Extension = fi.Extension.ToLowerInvariant(),
                FileSizeBytes = fi.Length, LastWriteTime = fi.LastWriteTime
            })
            .OrderByDescending(x => x.LastWriteTime)
            .ThenByDescending(x => x.FileName, StringComparer.OrdinalIgnoreCase)
            .ToList();
    }

    public static BitmapSource? DecodeImage(string filePath, int maxPixelDimension = 0)
    {
        if (string.IsNullOrWhiteSpace(filePath) || !File.Exists(filePath)) return null;
        MapArchiveEditor.RejectExportLinks(filePath, allowCloudAncestors: true);
        var fi = new FileInfo(filePath);
        if (fi.Length is <= 0 or > MapArchiveEditor.MaxPreviewBytes) return null;

        byte[] bytes;
        using (var fs = new FileStream(filePath, FileMode.Open, FileAccess.Read, FileShare.ReadWrite))
        {
            if (fs.Length is <= 0 or > MapArchiveEditor.MaxPreviewBytes) return null;
            bytes = new byte[fs.Length];
            fs.ReadExactly(bytes);
        }

        BitmapSource full = MapImageTools.Decode(bytes, fi.Extension);
        if (maxPixelDimension <= 0 || (full.PixelWidth <= maxPixelDimension && full.PixelHeight <= maxPixelDimension))
            return full;

        double scale = Math.Min((double)maxPixelDimension / full.PixelWidth, (double)maxPixelDimension / full.PixelHeight);
        var wb = new WriteableBitmap(new TransformedBitmap(full, new ScaleTransform(scale, scale)));
        wb.Freeze();
        return wb;
    }

    public static string ConvertTgaToPng(string tgaFilePath, bool overwriteExisting = false, bool deleteOriginalTga = false)
    {
        if (string.IsNullOrWhiteSpace(tgaFilePath) || !File.Exists(tgaFilePath))
            throw new FileNotFoundException("找不到指定的截圖檔案。", tgaFilePath);

        string fullTga = Path.GetFullPath(tgaFilePath);
        MapArchiveEditor.RejectExportLinks(fullTga, allowCloudAncestors: true);
        string pngPath = GetPngSiblingPath(fullTga);
        MapArchiveEditor.RejectExportLinks(pngPath, allowCloudAncestors: true);

        if (overwriteExisting || !File.Exists(pngPath))
        {
            BitmapSource decoded = DecodeImage(fullTga) ?? throw new InvalidDataException("無法解碼此 TGA 截圖影像。");
            SafeArchiveIo.AtomicWriteBytes(pngPath, MapImageTools.Encode(decoded, ".png"));
        }
        if (deleteOriginalTga && File.Exists(pngPath) && !string.Equals(fullTga, pngPath, StringComparison.OrdinalIgnoreCase))
            DeleteScreenshotFile(fullTga);
        return pngPath;
    }

    public static (int Converted, int SkippedExisting, int Failed) BatchConvertAllTgaToPng(
        string basePath, bool overwriteExisting = false, bool deleteOriginalTga = false, CancellationToken ct = default)
    {
        string dir = GetScreenshotsDirectory(basePath);
        if (!Directory.Exists(dir)) return (0, 0, 0);

        MapArchiveEditor.RejectExportLinks(dir, allowCloudAncestors: true);
        var items = ListScreenshots(basePath).Where(x => x.IsTga).ToList();
        int converted = 0, skipped = 0, failed = 0;

        void ProcessOne(ScreenshotItemInfo item)
        {
            ct.ThrowIfCancellationRequested();
            if (!overwriteExisting && File.Exists(GetPngSiblingPath(item.FilePath)))
            {
                if (deleteOriginalTga) try { DeleteScreenshotFile(item.FilePath); } catch { }
                Interlocked.Increment(ref skipped);
                return;
            }
            try { ConvertTgaToPng(item.FilePath, overwriteExisting, deleteOriginalTga); Interlocked.Increment(ref converted); }
            catch { Interlocked.Increment(ref failed); }
        }

        if (items.Count >= 2)
            Parallel.ForEach(items, new ParallelOptions { CancellationToken = ct, MaxDegreeOfParallelism = Environment.ProcessorCount }, ProcessOne);
        else if (items.Count == 1)
            ProcessOne(items[0]);
        return (converted, skipped, failed);
    }

    public static void DeleteScreenshotFile(string filePath)
    {
        if (string.IsNullOrWhiteSpace(filePath) || !File.Exists(filePath)) return;
        string full = Path.GetFullPath(filePath);
        MapArchiveEditor.RejectExportLinks(full, allowCloudAncestors: true);
        SafeArchiveIo.ClearReadOnly(full);
        File.Delete(full);
    }

    public static IDisposable? StartAutoConvertWatcher(string basePath, Action<string>? onConverted = null)
    {
        if (string.IsNullOrWhiteSpace(basePath)) return null;
        string dir = GetScreenshotsDirectory(basePath);
        try { SafeArchiveIo.EnsureSafeDirectory(dir); return new AutoConvertScreenshotWatcher(dir, onConverted); }
        catch { return null; }
    }

    private sealed class AutoConvertScreenshotWatcher : IDisposable
    {
        private readonly FileSystemWatcher _watcher;
        private readonly Action<string>? _onConverted;
        private readonly HashSet<string> _inFlight = new(StringComparer.OrdinalIgnoreCase);
        private readonly object _gate = new();
        private bool _disposed;

        public AutoConvertScreenshotWatcher(string directory, Action<string>? onConverted)
        {
            _onConverted = onConverted;
            _watcher = new FileSystemWatcher(directory, "*.tga")
            {
                IncludeSubdirectories = false,
                NotifyFilter = NotifyFilters.FileName | NotifyFilters.LastWrite | NotifyFilters.Size
            };
            _watcher.Created += OnTgaTouched;
            _watcher.Renamed += OnTgaTouched;
            _watcher.Changed += OnTgaTouched;
            _watcher.EnableRaisingEvents = true;
        }

        private void OnTgaTouched(object sender, FileSystemEventArgs e)
        {
            string fullPath = e.FullPath;
            if (!fullPath.EndsWith(".tga", StringComparison.OrdinalIgnoreCase)) return;
            lock (_gate) { if (_disposed || !_inFlight.Add(fullPath)) return; }

            _ = Task.Run(async () =>
            {
                try
                {
                    for (int attempt = 0; attempt < 6; attempt++)
                    {
                        await Task.Delay(attempt == 0 ? 350 : 300).ConfigureAwait(false);
                        lock (_gate) { if (_disposed) return; }
                        if (!File.Exists(fullPath)) return;
                        try { MapArchiveEditor.RejectExportLinks(fullPath, allowCloudAncestors: true); }
                        catch (IOException) { return; }

                        try
                        {
                            // Probe with FileShare.Read (excluding writers) so we never decode a half-flushed TGA.
                            using (var probe = new FileStream(fullPath, FileMode.Open, FileAccess.Read, FileShare.Read))
                                if (probe.Length <= 18) throw new IOException("TGA file is still being written.");

                            bool alreadyConverted = File.Exists(GetPngSiblingPath(fullPath));
                            string png = ConvertTgaToPng(fullPath);
                            bool shouldNotify;
                            lock (_gate) shouldNotify = !_disposed && !alreadyConverted;
                            if (shouldNotify) _onConverted?.Invoke(png);
                            return;
                        }
                        catch (Exception ex) when (ex is IOException or InvalidDataException or EndOfStreamException) { }
                    }
                }
                catch { }
                finally { lock (_gate) _inFlight.Remove(fullPath); }
            });
        }

        public void Dispose()
        {
            lock (_gate) { if (_disposed) return; _disposed = true; }
            _watcher.EnableRaisingEvents = false;
            _watcher.Dispose();
        }
    }
}
