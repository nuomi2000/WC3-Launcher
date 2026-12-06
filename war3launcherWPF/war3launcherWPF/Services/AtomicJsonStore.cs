using System.IO;
using System.Text;
using System.Text.Json;

namespace war3launcherWPF.Services;

/// <summary>Shared atomic JSON persistence, corrupt-backup, path-slot, and bounded cache helpers.</summary>
internal static class AtomicJsonStore
{
    internal static readonly Encoding Utf8NoBom = new UTF8Encoding(encoderShouldEmitUTF8Identifier: false);
    internal static readonly JsonSerializerOptions IndentedOptions = new() { WriteIndented = true };
    internal static readonly JsonSerializerOptions CompactOptions = new() { WriteIndented = false };

    internal static string GetLocalAppDataPath(params string[] relativeSegments)
    {
        string root = Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
        if (string.IsNullOrWhiteSpace(root)) root = Path.GetTempPath();
        return relativeSegments.Aggregate(root, Path.Combine);
    }

    internal static string NormalizePathKey(string? filePath)
    {
        if (string.IsNullOrWhiteSpace(filePath)) return string.Empty;
        try { return Path.GetFullPath(filePath).TrimEnd('\\', '/').ToLowerInvariant(); }
        catch { return filePath.Trim().Replace('/', '\\').TrimEnd('\\').ToLowerInvariant(); }
    }

    internal static string ValidateShortName(string? name, string label, int maxChars = 48)
    {
        string trimmed = (name ?? string.Empty).Trim();
        if (trimmed.Length == 0) throw new InvalidDataException($"請輸入{label}。");
        if (trimmed.Length > maxChars) throw new InvalidDataException($"{label}不可超過 {maxChars} 個字元。");
        return trimmed;
    }

    internal static void BackupCorruptFile(string path)
    {
        try
        {
            if (!File.Exists(path)) return;
            string backup = path + ".corrupt-" + DateTime.Now.ToString("yyyyMMdd-HHmmss");
            MapArchiveEditor.RejectExportLinks(backup, allowCloudAncestors: true);
            File.Copy(path, backup, overwrite: true);
        }
        catch { }
    }

    internal static T LoadDocument<T>(string path, long maxBytes, string tooLargeMessage, bool throwOnTransientIo)
        where T : class, new()
    {
        if (!File.Exists(path)) return new T();
        MapArchiveEditor.RejectExportLinks(path, allowCloudAncestors: true);
        try
        {
            if (new FileInfo(path).Length > maxBytes)
            {
                if (throwOnTransientIo) throw new InvalidDataException(tooLargeMessage);
                return new T();
            }
            return JsonSerializer.Deserialize<T>(File.ReadAllText(path, Encoding.UTF8)) ?? new T();
        }
        catch (JsonException) { BackupCorruptFile(path); return new T(); }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            if (throwOnTransientIo) throw;
            return new T();
        }
    }

    internal static T? TryReadJson<T>(string path, long maxBytes) where T : class
    {
        if (!File.Exists(path)) return null;
        MapArchiveEditor.RejectExportLinks(path, allowCloudAncestors: true);
        if (new FileInfo(path).Length > maxBytes) return null;
        return JsonSerializer.Deserialize<T>(File.ReadAllText(path, Encoding.UTF8));
    }

    internal static T ReadBoundedJson<T>(string path, long maxBytes, string tooLargeMessage, string emptyMessage) where T : class
    {
        string fullPath = Path.GetFullPath(path);
        MapArchiveEditor.RejectExportLinks(fullPath, allowCloudAncestors: true);
        using var fs = new FileStream(fullPath, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
        if (fs.Length > maxBytes) throw new InvalidDataException(tooLargeMessage);
        using var ms = new MemoryStream((int)Math.Min(fs.Length, maxBytes));
        byte[] buf = new byte[8192];
        long total = 0;
        int n;
        while ((n = fs.Read(buf, 0, buf.Length)) > 0)
        {
            if ((total += n) > maxBytes) throw new InvalidDataException(tooLargeMessage);
            ms.Write(buf, 0, n);
        }
        ms.Position = 0;
        using var sr = new StreamReader(ms, Encoding.UTF8, detectEncodingFromByteOrderMarks: true);
        return JsonSerializer.Deserialize<T>(sr.ReadToEnd()) ?? throw new InvalidDataException(emptyMessage);
    }

    internal static void WriteJsonAtomic<T>(string path, T value, JsonSerializerOptions? options = null) =>
        WriteJsonAtomic(path, value, options, Utf8NoBom);

    internal static void WriteJsonAtomic<T>(string path, T value, JsonSerializerOptions? options, Encoding encoding)
    {
        string json = options != null ? JsonSerializer.Serialize(value, options) : JsonSerializer.Serialize(value);
        SafeArchiveIo.AtomicWrite(path, tmp => File.WriteAllText(tmp, json, encoding));
    }

    internal sealed class PathSlot(params string[] defaultRelativeSegments)
    {
        internal readonly object Gate = new();
        private string? _overridePath;

        internal string? OverridePath
        {
            get { lock (Gate) return _overridePath; }
            set { lock (Gate) _overridePath = value; }
        }

        internal string GetPath()
        {
            lock (Gate) if (!string.IsNullOrWhiteSpace(_overridePath)) return Path.GetFullPath(_overridePath);
            return GetLocalAppDataPath(defaultRelativeSegments);
        }

        internal string? SetOverride(string? value, Action? onReset = null)
        {
            lock (Gate) { _overridePath = value; onReset?.Invoke(); return _overridePath; }
        }
    }

    internal sealed class BoundedJsonCache<TEntry, TDoc>(
        string[] defaultRelativeSegments,
        int maxEntries,
        Func<TDoc, Dictionary<string, TEntry>?> readValidEntries,
        Func<Dictionary<string, TEntry>, TDoc> buildDoc,
        Func<TEntry, long> lruKey,
        JsonSerializerOptions? writeOptions = null)
        where TEntry : class
        where TDoc : class
    {
        private readonly PathSlot _slot = new(defaultRelativeSegments);
        private readonly object _flushGate = new();
        private string? _loadedPath;
        private Dictionary<string, TEntry> _entries = new(StringComparer.Ordinal);
        private bool _dirty;

        internal string? OverridePath
        {
            get => _slot.OverridePath;
            set => _slot.SetOverride(value, () => { _loadedPath = null; _dirty = false; });
        }

        internal string GetPath() => _slot.GetPath();

        internal bool TryRead<TResult>(string key, Func<TEntry, (bool Hit, TResult Value)> selector, out TResult result)
        {
            lock (_slot.Gate)
            {
                EnsureLoaded();
                if (_entries.TryGetValue(key, out var entry))
                {
                    var (hit, val) = selector(entry);
                    if (hit) { result = val; return true; }
                }
                result = default!;
                return false;
            }
        }

        internal void Put(string key, TEntry entry)
        {
            lock (_slot.Gate) { EnsureLoaded(); _entries[key] = entry; _dirty = true; }
        }

        internal void FlushIfDirty()
        {
            lock (_flushGate)
            {
                string path;
                TDoc snapshot;
                lock (_slot.Gate)
                {
                    if (!_dirty) return;
                    path = _loadedPath ?? GetPath();
                    if (_entries.Count > maxEntries)
                        _entries = _entries.OrderByDescending(kv => lruKey(kv.Value))
                            .Take(maxEntries).ToDictionary(kv => kv.Key, kv => kv.Value, StringComparer.Ordinal);
                    snapshot = buildDoc(new Dictionary<string, TEntry>(_entries, StringComparer.Ordinal));
                    _dirty = false;
                }
                try { WriteJsonAtomic(path, snapshot, writeOptions); }
                catch { lock (_slot.Gate) _dirty = true; }
            }
        }

        private void EnsureLoaded()
        {
            string path = GetPath();
            if (string.Equals(_loadedPath, path, StringComparison.OrdinalIgnoreCase)) return;
            _entries = new(StringComparer.Ordinal);
            _loadedPath = path;
            _dirty = false;
            try
            {
                if (TryReadJson<TDoc>(path, 16 * 1024 * 1024) is { } doc && readValidEntries(doc) is { } loaded)
                    foreach (var (k, v) in loaded)
                        if (!string.IsNullOrWhiteSpace(k) && v != null) _entries[k] = v;
            }
            catch { }
        }
    }
}
