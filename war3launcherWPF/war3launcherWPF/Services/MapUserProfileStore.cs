using System.Diagnostics;
using System.IO;
using System.Text;
using System.Text.Json;
using war3launcherWPF.ViewModels;

namespace war3launcherWPF.Services;

public sealed class RecentMapRecord
{
    public string NormalizedPath { get; set; } = string.Empty;
    public string FilePath { get; set; } = string.Empty;
    public long LastPlayedUtcTicks { get; set; }
    internal RecentMapRecord Copy() => new() { NormalizedPath = NormalizedPath, FilePath = FilePath, LastPlayedUtcTicks = LastPlayedUtcTicks };
}

public sealed class MapLaunchBinding
{
    public string? PlayerName { get; set; }
    public string? LauncherProfileName { get; set; }
    public string? ModProfileName { get; set; }
    public int? CameraDistance { get; set; }

    public bool IsEmpty => string.IsNullOrWhiteSpace(PlayerName) && string.IsNullOrWhiteSpace(LauncherProfileName) &&
        string.IsNullOrWhiteSpace(ModProfileName) && !CameraDistance.HasValue;

    public MapLaunchBinding Normalize()
    {
        string? trimmed = PlayerName?.Trim();
        string? name = string.IsNullOrEmpty(trimmed) || trimmed == "填入ID" ? null : ConfigValidator.NormalizePlayerName(trimmed);
        return new()
        {
            PlayerName = name is null or "填入ID" || string.IsNullOrWhiteSpace(name) ? null : name,
            LauncherProfileName = string.IsNullOrWhiteSpace(LauncherProfileName) ? null : LauncherProfileName.Trim(),
            ModProfileName = string.IsNullOrWhiteSpace(ModProfileName) ? null : ModProfileName.Trim(),
            CameraDistance = CameraDistance.HasValue ? Math.Clamp(CameraDistance.Value, 500, 10000) : null
        };
    }

    public MapLaunchBinding Copy() => (MapLaunchBinding)MemberwiseClone();

    public bool ValueEquals(MapLaunchBinding? other) => other == null ? IsEmpty :
        string.Equals(PlayerName, other.PlayerName, StringComparison.Ordinal) &&
        string.Equals(LauncherProfileName, other.LauncherProfileName, StringComparison.OrdinalIgnoreCase) &&
        string.Equals(ModProfileName, other.ModProfileName, StringComparison.OrdinalIgnoreCase) &&
        CameraDistance == other.CameraDistance;
}

internal sealed class MapUserProfileDocument
{
    public int Version { get; set; } = 1;
    public List<string> Favorites { get; set; } = new();
    public List<RecentMapRecord> RecentMaps { get; set; } = new();
    public Dictionary<string, string> LaunchPresets { get; set; } = new();
    public Dictionary<string, MapLaunchBinding> LaunchBindings { get; set; } = new();
    public Dictionary<string, string> MapNotes { get; set; } = new();
}

public static class MapUserProfileStore
{
    private const int MaxRecentMaps = 50, MaxMapNoteChars = 8192;
    private static readonly AtomicJsonStore.PathSlot Slot = new("WC3", "MapProfiles.v1.json");
    private static string? _loadedPath;
    private static HashSet<string> _favorites = new(StringComparer.Ordinal);
    private static List<RecentMapRecord> _recent = new();
    private static Dictionary<string, string> _presets = new(StringComparer.Ordinal);
    private static Dictionary<string, MapLaunchBinding> _bindings = new(StringComparer.Ordinal);
    private static Dictionary<string, string> _notes = new(StringComparer.Ordinal);
    private static bool _loadFailedTransient, _hasPendingSave;

    public static string? LastSaveError { get; private set; }
    public static bool HasPendingSave { get { lock (Slot.Gate) return _hasPendingSave; } }
    public static event Action<string>? RecentPlayedRecorded;

    internal static string? OverrideStorePath
    {
        get => Slot.OverridePath;
        set => Slot.SetOverride(value, () => { _loadedPath = null; _loadFailedTransient = _hasPendingSave = false; LastSaveError = null; });
    }

    public static string GetStorePath() => Slot.GetPath();
    public static string NormalizeMapKey(string? filePath) => AtomicJsonStore.NormalizePathKey(filePath);

    public static bool IsPlayableMapExtension(string? filePath) =>
        !string.IsNullOrWhiteSpace(filePath) &&
        Path.GetExtension(filePath).ToLowerInvariant() is ".w3x" or ".w3m" or ".w3n";

    public static bool TryFlushPendingSave()
    {
        lock (Slot.Gate)
        {
            if (!_hasPendingSave) return true;
            try { SaveCore(); return !_hasPendingSave; }
            catch { return false; }
        }
    }

    private static T ReadKey<T>(string? filePath, T fallback, Func<string, T> read)
    {
        string key = NormalizeMapKey(filePath);
        if (key.Length == 0) return fallback;
        lock (Slot.Gate) { EnsureLoadedCore(); return read(key); }
    }

    private static void SetMapDictValue<T>(string? filePath, Func<Dictionary<string, T>> getDict, T? value, Func<T, T, bool> equals) where T : class =>
        ReadKey(filePath, false, key =>
        {
            var dict = getDict();
            if (value == null) { if (dict.ContainsKey(key)) ExecuteTransactionalSave(() => dict.Remove(key)); }
            else if (!dict.TryGetValue(key, out var existing) || !equals(existing, value))
                ExecuteTransactionalSave(() => dict[key] = value);
            return true;
        });

    private static void ExecuteTransactionalSave(Action mutate)
    {
        var prev = (new HashSet<string>(_favorites, StringComparer.Ordinal), _recent.Select(r => r.Copy()).ToList(),
            new Dictionary<string, string>(_presets, StringComparer.Ordinal),
            _bindings.ToDictionary(kv => kv.Key, kv => kv.Value.Copy(), StringComparer.Ordinal),
            new Dictionary<string, string>(_notes, StringComparer.Ordinal));
        try { mutate(); SaveCore(); }
        catch
        {
            (_favorites, _recent, _presets, _bindings, _notes) = prev;
            _hasPendingSave = false;
            throw;
        }
    }

    private static void EnsureLoadedCore()
    {
        string path = GetStorePath();
        if (string.Equals(_loadedPath, path, StringComparison.OrdinalIgnoreCase) && !_loadFailedTransient) return;
        (_favorites, _recent, _presets, _bindings, _notes) = (new(StringComparer.Ordinal), new(), new(StringComparer.Ordinal), new(StringComparer.Ordinal), new(StringComparer.Ordinal));
        _loadedPath = path;
        _loadFailedTransient = false;

        try
        {
            if (!File.Exists(path)) return;
            MapArchiveEditor.RejectExportLinks(path, allowCloudAncestors: true);
            if (new FileInfo(path).Length > 32L * 1024 * 1024) { _loadFailedTransient = true; _loadedPath = null; return; }
            if (JsonSerializer.Deserialize<MapUserProfileDocument>(File.ReadAllText(path, Encoding.UTF8)) is not { } doc) return;

            foreach (string fav in doc.Favorites ?? [])
                if (NormalizeMapKey(fav) is { Length: > 0 } norm) _favorites.Add(norm);
            foreach (var r in (doc.RecentMaps ?? []).OrderByDescending(x => x.LastPlayedUtcTicks))
            {
                string norm = NormalizeMapKey(r.FilePath.Length > 0 ? r.FilePath : r.NormalizedPath);
                if (norm.Length == 0 || _recent.Any(x => x.NormalizedPath == norm)) continue;
                _recent.Add(new RecentMapRecord { NormalizedPath = norm, FilePath = r.FilePath, LastPlayedUtcTicks = r.LastPlayedUtcTicks });
                if (_recent.Count >= MaxRecentMaps) break;
            }
            foreach (var (k, v) in doc.LaunchPresets ?? [])
                if (NormalizeMapKey(k) is { Length: > 0 } norm && TryParsePresetName(v, out var p) && p.HasValue) _presets[norm] = p.Value.ToString();
            foreach (var (k, v) in doc.LaunchBindings ?? [])
                if (NormalizeMapKey(k) is { Length: > 0 } norm && v?.Normalize() is { IsEmpty: false } clean) _bindings[norm] = clean;
            foreach (var (k, v) in doc.MapNotes ?? [])
                if (NormalizeMapKey(k) is { Length: > 0 } norm && !string.IsNullOrWhiteSpace(v))
                    _notes[norm] = v.Length > MaxMapNoteChars ? v[..MaxMapNoteChars] : v;
        }
        catch (JsonException) { AtomicJsonStore.BackupCorruptFile(path); }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { _loadFailedTransient = true; _loadedPath = null; }
        catch { }
    }

    private static void SaveCore()
    {
        if (_loadFailedTransient)
        {
            const string msg = "地圖使用者設定檔先前讀取失敗（可能正被鎖定或超限），為防止資料遺失已拒絕覆寫。";
            LastSaveError = msg;
            throw new IOException(msg);
        }
        try
        {
            AtomicJsonStore.WriteJsonAtomic(GetStorePath(), new MapUserProfileDocument
            {
                Version = 1,
                Favorites = _favorites.OrderBy(x => x, StringComparer.Ordinal).ToList(),
                RecentMaps = _recent.Take(MaxRecentMaps).ToList(),
                LaunchPresets = new(_presets, StringComparer.Ordinal),
                LaunchBindings = _bindings.ToDictionary(kv => kv.Key, kv => kv.Value.Copy(), StringComparer.Ordinal),
                MapNotes = new(_notes, StringComparer.Ordinal)
            }, AtomicJsonStore.IndentedOptions);
            _hasPendingSave = false;
            LastSaveError = null;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            LastSaveError = ex.Message;
            Debug.WriteLine($"[MapUserProfileStore] 持久化失敗：{ex.Message}");
            throw;
        }
    }

    public static bool IsFavorite(string? filePath) => ReadKey(filePath, false, key => _favorites.Contains(key));

    public static bool ToggleFavorite(string? filePath) => ReadKey(filePath, false, key =>
    {
        bool nowFav = !_favorites.Contains(key);
        ExecuteTransactionalSave(() => { if (nowFav) _favorites.Add(key); else _favorites.Remove(key); });
        return nowFav;
    });

    public static void SetFavorite(string? filePath, bool favorite) => ReadKey(filePath, false, key =>
    {
        if (_favorites.Contains(key) != favorite)
            ExecuteTransactionalSave(() => { if (favorite) _favorites.Add(key); else _favorites.Remove(key); });
        return true;
    });

    public static void RecordRecentPlayed(string? filePath)
    {
        if (!IsPlayableMapExtension(filePath)) return;
        string key = NormalizeMapKey(filePath);
        if (key.Length == 0) return;
        lock (Slot.Gate)
        {
            EnsureLoadedCore();
            ExecuteTransactionalSave(() =>
            {
                _recent.RemoveAll(r => r.NormalizedPath == key);
                _recent.Insert(0, new RecentMapRecord { NormalizedPath = key, FilePath = filePath!, LastPlayedUtcTicks = DateTime.UtcNow.Ticks });
                if (_recent.Count > MaxRecentMaps) _recent.RemoveRange(MaxRecentMaps, _recent.Count - MaxRecentMaps);
            });
        }
        try { RecentPlayedRecorded?.Invoke(filePath!); } catch { }
    }

    public static bool IsRecent(string? filePath, out long playedUtcTicks)
    {
        long ticks = 0;
        bool found = ReadKey(filePath, false, key =>
        {
            if (_recent.FirstOrDefault(r => r.NormalizedPath == key) is not { } hit) return false;
            ticks = hit.LastPlayedUtcTicks;
            return true;
        });
        playedUtcTicks = ticks;
        return found;
    }

    public static IReadOnlyList<RecentMapRecord> GetRecentMaps() { lock (Slot.Gate) { EnsureLoadedCore(); return _recent.Select(r => r.Copy()).ToArray(); } }

    public static FeatureScenarioPreset? GetLaunchPreset(string? filePath) => ReadKey<FeatureScenarioPreset?>(filePath, null, key =>
        _presets.TryGetValue(key, out string? val) && TryParsePresetName(val, out var preset) ? preset : null);

    public static void SetLaunchPreset(string? filePath, FeatureScenarioPreset? preset) =>
        SetMapDictValue(filePath, () => _presets, preset?.ToString(), StringComparer.Ordinal.Equals);

    public static string FormatPresetDisplayName(FeatureScenarioPreset? preset) => preset switch
    {
        FeatureScenarioPreset.Recommended => "推薦輔助",
        FeatureScenarioPreset.SoloFull => "單機全開",
        FeatureScenarioPreset.PureCompatible => "純淨對戰",
        _ => "沿用全域設定"
    };

    private static bool TryParsePresetName(string? name, out FeatureScenarioPreset? preset)
    {
        preset = null;
        if (string.IsNullOrWhiteSpace(name) || name.Equals("Default", StringComparison.OrdinalIgnoreCase)) return true;
        if (!Enum.TryParse<FeatureScenarioPreset>(name, true, out var parsed) || !Enum.IsDefined(parsed)) return false;
        preset = parsed;
        return true;
    }

    public static string GetMapNote(string? filePath) => ReadKey(filePath, string.Empty, key => _notes.TryGetValue(key, out string? note) ? note : string.Empty);
    public static bool HasMapNote(string? filePath) => !string.IsNullOrWhiteSpace(GetMapNote(filePath));

    public static void SetMapNote(string? filePath, string? note)
    {
        string norm = (note ?? string.Empty).Replace("\r\n", "\n").Trim();
        if (norm.Length > MaxMapNoteChars) norm = norm[..MaxMapNoteChars];
        SetMapDictValue(filePath, () => _notes, norm.Length == 0 ? null : norm, StringComparer.Ordinal.Equals);
    }

    public static bool AppendCodeToMapNote(string? filePath, string? code, string? label = null)
    {
        if (string.IsNullOrWhiteSpace(code)) return false;
        string cleanCode = code.Trim();
        string line = string.IsNullOrWhiteSpace(label) ? cleanCode : $"{cleanCode}  （{label.Trim()}）";
        return ReadKey(filePath, false, key =>
        {
            string existing = _notes.TryGetValue(key, out string? cur) ? cur : string.Empty;
            if (existing.Split(['\r', '\n'], StringSplitOptions.RemoveEmptyEntries)
                .Any(l => l.Trim() == cleanCode || l.TrimStart().StartsWith(cleanCode + " ", StringComparison.Ordinal)))
                return false;
            string combined = string.IsNullOrWhiteSpace(existing) ? line : existing.TrimEnd() + "\n" + line;
            if (combined.Length > MaxMapNoteChars) combined = combined[..MaxMapNoteChars];
            ExecuteTransactionalSave(() => _notes[key] = combined);
            return true;
        });
    }

    public static MapLaunchBinding? GetLaunchBinding(string? filePath) => ReadKey<MapLaunchBinding?>(filePath, null, key =>
        _bindings.TryGetValue(key, out var b) && !b.IsEmpty ? b.Copy() : null);

    public static bool HasLaunchBinding(string? filePath) => GetLaunchBinding(filePath) != null;

    public static void SetLaunchBinding(string? filePath, MapLaunchBinding? binding)
    {
        var clean = binding?.Normalize();
        SetMapDictValue(filePath, () => _bindings, clean is { IsEmpty: false } ? clean : null, (a, b) => b.ValueEquals(a));
    }
}
