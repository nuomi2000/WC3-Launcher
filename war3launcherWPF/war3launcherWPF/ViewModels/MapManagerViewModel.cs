using System.Collections.ObjectModel;
using System.IO;
using System.Windows;
using System.Windows.Input;
using System.Windows.Threading;
using war3launcherWPF.Services;
using war3launcherWPF.Services.Interfaces;
using war3launcherWPF.Utils;

namespace war3launcherWPF.ViewModels;

public partial class MapManagerViewModel : BaseViewModel, IDisposable
{
    private static readonly ICommand NoOpCommand = new RelayCommand(static () => { });
    private static readonly object FallbackErrorLogGate = new();
    private static readonly string[] SizeUnits = ["Bytes", "KB", "MB", "GB", "TB"];
    private static readonly HashSet<string> CommonMapFiles = new(StringComparer.OrdinalIgnoreCase)
        { "war3map.j", @"Scripts\war3map.j", "war3map.w3i", "war3map.wts", "war3map.w3t", "war3map.w3u", "war3map.w3a" };

    private readonly ILogger _logger;
    private readonly IWarcraftService _warcraftService;
    private readonly Dispatcher? _uiDispatcher;
    private readonly object _watchGate = new(), _errorLogGate = new();
    private readonly SemaphoreSlim _syncLock = new(1, 1);
    private readonly CancellationTokenSource _disposeCts = new();
    private readonly HashSet<string> _pendingWatchPaths = new(StringComparer.OrdinalIgnoreCase);
    private readonly Dictionary<string, int> _watchRetryCounts = new(StringComparer.OrdinalIgnoreCase);
    private string _mapsPath = string.Empty, _errorLogPath = string.Empty, _searchText = string.Empty;
    private string _statusText = "就緒", _countText = "共 0 張地圖", _lastSortColumn = string.Empty;
    private int _categoryFilterIndex, _syncLockRefs = 1, _watchDebounceMs = 450;
    private bool _isLoading, _lastSortAscending = true;
    private FileSystemWatcher? _mapsWatcher;
    private Timer? _watchDebounceTimer;
    private volatile bool _disposed;

    public event Action<string, string>? AddQuickChatRequested;
    public event Action<string>? MapNoteChanged;

    public MapManagerViewModel(ILogger logger, IWarcraftService warcraftService)
    {
        (_logger, _warcraftService) = (logger, warcraftService);
        _uiDispatcher = Application.Current?.Dispatcher ?? Dispatcher.FromThread(Thread.CurrentThread);
        RefreshListCommand = new RelayCommand(async () => await RefreshListAsync());
        ExportMapInfoCommand = new RelayCommand(async () => await ExportMapInfoAsync());
        OpenAndSelectFileCommand = CopyFilePathCommand = ViewDetailsCommand =
            DeleteFileCommand = ExtractWar3mapJCommand = FindHiddenHeroCodesCommand = NoOpCommand;
        Initialization = InitializeAsync();
    }

    public Task Initialization { get; }
    public ObservableCollection<MapInfoViewModel> AllMaps { get; } = new();
    public ObservableCollection<MapInfoViewModel> FilteredMaps { get; } = new();
    public ICommand RefreshListCommand { get; }
    public ICommand ExportMapInfoCommand { get; }
    public ICommand OpenAndSelectFileCommand { get; }
    public ICommand CopyFilePathCommand { get; }
    public ICommand ViewDetailsCommand { get; }
    public ICommand DeleteFileCommand { get; }
    public ICommand ExtractWar3mapJCommand { get; }
    public ICommand FindHiddenHeroCodesCommand { get; }
    internal int LastRefreshParsedCount { get; private set; }
    internal int LastRefreshReusedCount { get; private set; }

    public string SearchText { get => _searchText; set { if (SetProperty(ref _searchText, value)) FilterMaps(); } }
    public int CategoryFilterIndex { get => _categoryFilterIndex; set { if (SetProperty(ref _categoryFilterIndex, value)) FilterMaps(); } }
    public string StatusText { get => _statusText; set => SetProperty(ref _statusText, value); }
    public string CountText { get => _countText; set => SetProperty(ref _countText, value); }
    public bool IsLoading { get => _isLoading; set => SetProperty(ref _isLoading, value); }

    private static string NormKey(string path) => MapUserProfileStore.NormalizeMapKey(path);
    private static void RejectLinks(string path) => MapArchiveEditor.RejectExportLinks(path, allowCloudAncestors: true);
    private void ClearWatchRetry(string key) { lock (_watchGate) _watchRetryCounts.Remove(key); }
    private void ArmWatchTimer() { try { _watchDebounceTimer?.Change(_watchDebounceMs, Timeout.Infinite); } catch (ObjectDisposedException) { } }

    public static bool MatchesCategoryFilter(MapInfoViewModel map, int categoryIndex) => map != null && categoryIndex switch
    {
        1 => !string.IsNullOrWhiteSpace(map.FilePath) &&
             (map.FilePath.Contains(@"\Download\", StringComparison.OrdinalIgnoreCase) || map.FilePath.Contains("/Download/", StringComparison.OrdinalIgnoreCase)),
        2 => map.FileSizeBytes > 8L * 1024 * 1024,
        3 => MapArchiveEditor.FindSebakBackupPath(map.FilePath) != null,
        4 => map.IsFavorite || MapUserProfileStore.IsFavorite(map.FilePath),
        5 => MapUserProfileStore.IsRecent(map.FilePath, out _),
        _ => true
    };

    private async Task InitializeAsync()
    {
        try { _mapsPath = Path.Combine(await _warcraftService.GetInstallPathAsync(), "Maps"); }
        catch { _mapsPath = Path.Combine(GameDirectory.Current, "Maps"); }
        string logDir = FileLogger.ResolveWritableLogDirectory();
        _errorLogPath = string.IsNullOrWhiteSpace(logDir) ? string.Empty : Path.Combine(logDir, "MapError.log");

        await RefreshListAsync();
        if (!App.IsVerifyUiMode && !string.IsNullOrWhiteSpace(_mapsPath) && Directory.Exists(_mapsPath))
            StartDirectoryWatcher(_mapsPath, 450);
    }

    public void StartDirectoryWatcher(string mapsPath, int debounceMs = 450)
    {
        StopDirectoryWatcher();
        if (_disposed || string.IsNullOrWhiteSpace(mapsPath) || !Directory.Exists(mapsPath)) return;
        try
        {
            RejectLinks(mapsPath);
            _mapsPath = mapsPath;
            _watchDebounceMs = Math.Clamp(debounceMs, 50, 5000);
            _watchDebounceTimer = new Timer(_ => _ = FlushPendingWatchPathsAsync(), null, Timeout.Infinite, Timeout.Infinite);
            var w = new FileSystemWatcher(mapsPath) { IncludeSubdirectories = true, NotifyFilter = NotifyFilters.FileName | NotifyFilters.LastWrite | NotifyFilters.Size };
            void OnChanged(object _, FileSystemEventArgs e) { if (MapUserProfileStore.IsPlayableMapExtension(e.FullPath)) QueueWatchedPaths(e.FullPath); }
            w.Created += OnChanged;
            w.Changed += OnChanged;
            w.Deleted += OnChanged;
            w.Renamed += (_, e) => QueueWatchedPaths(
                MapUserProfileStore.IsPlayableMapExtension(e.OldFullPath) ? e.OldFullPath : null,
                MapUserProfileStore.IsPlayableMapExtension(e.FullPath) ? e.FullPath : null);
            w.EnableRaisingEvents = true;
            _mapsWatcher = w;
        }
        catch (Exception ex) { _logger?.LogWarning($"地圖目錄即時監聽未啟用：{ex.Message}"); }
    }

    public void StopDirectoryWatcher()
    {
        if (Interlocked.Exchange(ref _mapsWatcher, null) is { } w) { try { w.EnableRaisingEvents = false; } catch { } w.Dispose(); }
        Timer? timer;
        lock (_watchGate)
        {
            timer = _watchDebounceTimer;
            _watchDebounceTimer = null;
            _pendingWatchPaths.Clear();
            _watchRetryCounts.Clear();
        }
        timer?.Dispose();
    }

    private void QueueWatchedPaths(params string?[] paths)
    {
        lock (_watchGate)
        {
            if (_disposed) return;
            bool added = false;
            foreach (string? p in paths) if (!string.IsNullOrEmpty(p)) { _pendingWatchPaths.Add(p); added = true; }
            if (added) ArmWatchTimer();
        }
    }

    private bool TryAcquireSyncLockRef()
    {
        for (int cur; (cur = Volatile.Read(ref _syncLockRefs)) > 0;)
            if (Interlocked.CompareExchange(ref _syncLockRefs, cur + 1, cur) == cur) return true;
        return false;
    }

    private void ReleaseSyncLockRef() { if (Interlocked.Decrement(ref _syncLockRefs) == 0) { _syncLock.Dispose(); _disposeCts.Dispose(); } }

    private async Task RunWithSyncLockAsync(Func<Task> action, bool captureContext, Action<Exception> onError)
    {
        if (_disposed || !TryAcquireSyncLockRef()) return;
        bool lockHeld = false;
        try
        {
            await _syncLock.WaitAsync(_disposeCts.Token).ConfigureAwait(captureContext);
            lockHeld = true;
            await action().ConfigureAwait(captureContext);
        }
        catch (Exception ex) when (ex is OperationCanceledException or ObjectDisposedException) { }
        catch (Exception ex) { onError(ex); }
        finally { if (lockHeld) _syncLock.Release(); ReleaseSyncLockRef(); }
    }

    private Dictionary<string, int> BuildAllMapsKeyIndex()
    {
        var map = new Dictionary<string, int>(AllMaps.Count, StringComparer.Ordinal);
        for (int i = 0; i < AllMaps.Count; i++)
            if (NormKey(AllMaps[i].FilePath) is { Length: > 0 } k) map.TryAdd(k, i);
        return map;
    }

    private Task FlushPendingWatchPathsAsync() => RunWithSyncLockAsync(async () =>
    {
        string[] batch;
        lock (_watchGate)
        {
            if (_disposed || _pendingWatchPaths.Count == 0) return;
            batch = _pendingWatchPaths.ToArray();
            _pendingWatchPaths.Clear();
        }
        if (IsLoading) { QueueWatchedPaths(batch); return; }

        var updates = new List<(string Key, MapInfoViewModel? Parsed)>(batch.Length);
        foreach (string rawPath in batch)
        {
            if (_disposed) return;
            string key = NormKey(rawPath);
            if (key.Length == 0) continue;
            if (!File.Exists(rawPath)) { ClearWatchRetry(key); updates.Add((key, null)); continue; }
            try
            {
                RejectLinks(rawPath);
                using (var probe = new FileStream(rawPath, FileMode.Open, FileAccess.Read, FileShare.Read))
                    if (probe.Length == 0) throw new IOException("Map file is still being written.");
                var parsed = ReadMapInfoCore(rawPath);
                ClearWatchRetry(key);
                if (parsed != null) updates.Add((key, parsed));
            }
            catch (IOException)
            {
                lock (_watchGate)
                    if (!_disposed && _watchRetryCounts.GetValueOrDefault(key) < 8)
                    {
                        _watchRetryCounts[key] = _watchRetryCounts.GetValueOrDefault(key) + 1;
                        _pendingWatchPaths.Add(rawPath);
                        ArmWatchTimer();
                    }
            }
            catch { ClearWatchRetry(key); }
        }

        MapMetadataCacheStore.FlushIfDirty();
        if (_disposed || updates.Count == 0) return;

        void ApplyOnUi()
        {
            if (_disposed) return;
            bool anyChanged = false;
            foreach (var (normKey, parsed) in updates)
            {
                int idx = -1;
                for (int i = 0; i < AllMaps.Count; i++) if (NormKey(AllMaps[i].FilePath) == normKey) { idx = i; break; }
                if (parsed == null) { if (idx >= 0) { AllMaps.RemoveAt(idx); anyChanged = true; } }
                else
                {
                    ApplyUserProfileState(parsed);
                    if (idx >= 0) AllMaps[idx] = parsed; else AllMaps.Add(parsed);
                    anyChanged = true;
                }
            }
            if (anyChanged) FilterMaps();
        }

        if (_uiDispatcher != null && !_uiDispatcher.CheckAccess()) await _uiDispatcher.InvokeAsync(ApplyOnUi);
        else ApplyOnUi();
    }, false, ex => _logger?.LogWarning($"地圖目錄即時監聽同步失敗：{ex.Message}"));

    public void Dispose()
    {
        lock (_watchGate) { if (_disposed) return; _disposed = true; }
        try { _disposeCts.Cancel(); } catch (ObjectDisposedException) { }
        StopDirectoryWatcher();
        ReleaseSyncLockRef();
    }

    private async Task RefreshListAsync()
    {
        if (_disposed || IsLoading) return;
        bool startedLoading = false;
        await RunWithSyncLockAsync(async () =>
        {
            if (_disposed || IsLoading) return;
            startedLoading = IsLoading = true;
            StatusText = "正在讀取地圖檔案...";

            var existingByKey = BuildAllMapsKeyIndex().ToDictionary(kv => kv.Key, kv => AllMaps[kv.Value], StringComparer.Ordinal);
            int parsedCount = 0, reusedCount = 0;

            if (!string.IsNullOrWhiteSpace(_mapsPath) && Directory.Exists(_mapsPath))
            {
                RejectLinks(_mapsPath);
                var opts = new EnumerationOptions { IgnoreInaccessible = true, RecurseSubdirectories = true, AttributesToSkip = FileAttributes.ReparsePoint };
                string[] mapFiles = await Task.Run(() =>
                    Directory.EnumerateFiles(_mapsPath, "*", opts).Where(MapUserProfileStore.IsPlayableMapExtension).ToArray());
                if (_disposed) return;

                var results = new MapInfoViewModel?[mapFiles.Length];
                var parallelOpts = new ParallelOptions { MaxDegreeOfParallelism = Math.Max(2, Environment.ProcessorCount) };
                await Task.Run(() => Parallel.For(0, mapFiles.Length, parallelOpts, index =>
                {
                    if (_disposed) return;
                    string path = mapFiles[index], normKey = NormKey(path);
                    if (normKey.Length > 0 && existingByKey.TryGetValue(normKey, out var existingVm) &&
                        new FileInfo(path) is { Exists: true } fi && fi.Length == existingVm.FileSizeBytes && fi.LastWriteTime == existingVm.LastModified)
                    {
                        Interlocked.Increment(ref reusedCount);
                        results[index] = existingVm;
                        return;
                    }
                    if ((results[index] = ReadMapInfoCore(path)) != null) Interlocked.Increment(ref parsedCount);
                }));
                if (_disposed) return;

                await Task.Run(MapMetadataCacheStore.FlushIfDirty);
                if (_disposed) return;
                ReconcileAllMaps(results);
            }
            else AllMaps.Clear();

            LastRefreshParsedCount = parsedCount;
            LastRefreshReusedCount = reusedCount;
            FilterMaps();
        }, true, ex => { _logger?.LogError("讀取地圖檔案時發生錯誤", ex); StatusText = "讀取失敗"; });

        if (startedLoading) IsLoading = false;
    }

    private void ReconcileAllMaps(MapInfoViewModel?[] results)
    {
        var liveIndexByKey = BuildAllMapsKeyIndex();
        var seenKeys = new HashSet<string>(results.Length, StringComparer.Ordinal);
        foreach (var mapInfo in results)
        {
            if (mapInfo == null || NormKey(mapInfo.FilePath) is not { Length: > 0 } normKey || !seenKeys.Add(normKey)) continue;
            ApplyUserProfileState(mapInfo);
            if (!liveIndexByKey.TryGetValue(normKey, out int liveIdx)) { liveIndexByKey[normKey] = AllMaps.Count; AllMaps.Add(mapInfo); }
            else if (!ReferenceEquals(AllMaps[liveIdx], mapInfo)) AllMaps[liveIdx] = mapInfo;
        }

        var dedup = new HashSet<string>(StringComparer.Ordinal);
        for (int i = AllMaps.Count - 1; i >= 0; i--)
            if (NormKey(AllMaps[i].FilePath) is var k && (!seenKeys.Contains(k) || !dedup.Add(k))) AllMaps.RemoveAt(i);
    }

    public void ApplyUserProfileState(MapInfoViewModel map)
    {
        if (map == null || string.IsNullOrWhiteSpace(map.FilePath)) return;
        map.IsFavorite = MapUserProfileStore.IsFavorite(map.FilePath);
        map.LaunchPresetLabel = MapUserProfileStore.FormatPresetDisplayName(MapUserProfileStore.GetLaunchPreset(map.FilePath));
    }

    public bool ToggleFavorite(MapInfoViewModel map)
    {
        if (map == null || string.IsNullOrWhiteSpace(map.FilePath)) return false;
        bool nowFav = map.IsFavorite = MapUserProfileStore.ToggleFavorite(map.FilePath);
        if (_categoryFilterIndex == 4) FilterMaps();
        return nowFav;
    }

    public void SetLaunchPreset(MapInfoViewModel map, FeatureScenarioPreset? preset)
    {
        if (map == null || string.IsNullOrWhiteSpace(map.FilePath)) return;
        MapUserProfileStore.SetLaunchPreset(map.FilePath, preset);
        map.LaunchPresetLabel = MapUserProfileStore.FormatPresetDisplayName(preset);
    }

    private Task<MapInfoViewModel?> ReadMapInfoAsync(string filePath) => Task.Run(() => ReadMapInfoCore(filePath));

    private static MapInfoViewModel BuildMapInfo(
        FileInfo fi, string filePath, string mapName, string author, string description, string mapType, string playerCount,
        (bool HasDzApi, bool HasYdweJapi, bool HasLua, bool HasCloudScript) flags = default, bool isProtected = false) => new()
    {
        FileName = fi.Name, MapName = mapName, Author = author, Description = description,
        MapType = mapType, PlayerCount = playerCount, FilePath = filePath,
        FileSize = GetReadableFileSize(fi.Length), ModifiedDate = fi.LastWriteTime.ToString("yyyy/MM/dd HH:mm"),
        FileSizeBytes = fi.Length, LastModified = fi.LastWriteTime,
        HasDzApi = flags.HasDzApi, HasYdweJapi = flags.HasYdweJapi, HasLua = flags.HasLua,
        HasCloudScript = flags.HasCloudScript, IsProtected = isProtected
    };

    private static void CacheMapInfo(string filePath, FileInfo fi, MapInfoViewModel info) =>
        MapMetadataCacheStore.Put(filePath, new CachedMapMetadata
        {
            FileSizeBytes = fi.Length, LastWriteTimeUtcTicks = fi.LastWriteTimeUtc.Ticks,
            MapName = info.MapName, Author = info.Author, Description = info.Description,
            MapType = info.MapType, PlayerCount = info.PlayerCount, HasDzApi = info.HasDzApi,
            HasYdweJapi = info.HasYdweJapi, HasLua = info.HasLua, HasCloudScript = info.HasCloudScript, IsProtected = info.IsProtected
        });

    private static MapInfoViewModel CreateBasicMapInfo(
        FileInfo fi, string mapType, (bool, bool, bool, bool) flags = default, bool isProtected = false) =>
        BuildMapInfo(fi, fi.FullName, Path.GetFileNameWithoutExtension(fi.Name), "未知", "無法讀取地圖詳細資訊", mapType, "未知", flags, isProtected);

    internal MapInfoViewModel? ReadMapInfoCore(string filePath)
    {
        try
        {
            var fi = new FileInfo(filePath);
            if (fi.Length < 1024) { LogError(filePath, "檔案大小過小，疑似無效地圖。"); return null; }
            if (MapMetadataCacheStore.TryGet(filePath, fi.Length, fi.LastWriteTimeUtc.Ticks, out var c) && c != null)
                return BuildMapInfo(fi, filePath, c.MapName, c.Author, c.Description, c.MapType, c.PlayerCount,
                    (c.HasDzApi, c.HasYdweJapi, c.HasLua, c.HasCloudScript), c.IsProtected);

            MapInfoViewModel Protected((bool, bool, bool, bool) f = default) => CreateBasicMapInfo(fi, "加密/受保護地圖", f, true);
            try
            {
                using var archive = MapMpqArchive.Open(filePath);
                var flags = ScanArchiveScriptFeatures(archive);
                Stream? mapInfoStream = null, triggerStream = null;
                try { mapInfoStream = archive.OpenFile("war3map.w3i"); } catch { }
                try { triggerStream = archive.OpenFile("war3map.wts"); } catch { }
                using var triggerLifetime = triggerStream;

                if (mapInfoStream == null) { var b = Protected(flags); CacheMapInfo(filePath, fi, b); return b; }

                using var mapInfoLifetime = mapInfoStream;
                using var reader = new BinaryReader(mapInfoStream);
                W3iMapInfo mapInfo;
                try { mapInfo = reader.ReadMapInfo(); }
                catch (Exception ex) when (ex is InvalidDataException or EndOfStreamException) { LogError(filePath, ex.Message); return Protected(flags); }

                TriggerStrings? wts = null;
                if (triggerStream != null)
                    try { wts = MapTriggerStrings.Read(triggerStream); }
                    catch (InvalidDataException ex) { LogError(filePath, ex.Message); return CreateBasicMapInfo(fi, "損壞/無法解析地圖"); }

                string mapName = (wts != null ? mapInfo.MapName.Localize(wts) : mapInfo.MapName) ?? "Unknown";
                string author = (wts != null ? mapInfo.MapAuthor.Localize(wts) : mapInfo.MapAuthor) ?? "Unknown";
                string description = (wts != null ? mapInfo.MapDescription.Localize(wts) : mapInfo.MapDescription) ?? "";
                var result = BuildMapInfo(fi, filePath, mapName, author, description, GetMapType(mapInfo, mapName), GetPlayerCount(mapInfo), flags);
                CacheMapInfo(filePath, fi, result);
                return result;
            }
            catch (Exception mpqEx)
            {
                if (!MapMpqArchive.HasMpqHeader(filePath) && !IsLikelyMpqFile(filePath))
                    LogError(filePath, "不是有效 MPQ 檔案（缺少 MPQ 標頭）");
                else { LogError(filePath, $"讀取地圖資訊失敗，降級顯示為加密/受保護地圖：{mpqEx.Message}"); return Protected(); }
            }
        }
        catch (Exception ex) { LogError(filePath, $"讀取地圖檔案時發生錯誤：{ex.Message}"); }
        return null;
    }

    private static (bool HasDzApi, bool HasYdweJapi, bool HasLua, bool HasCloudScript) ScanArchiveScriptFeatures(MapMpqArchive archive)
    {
        foreach (string candidate in new[] { "war3map.j", @"Scripts\war3map.j" })
            try
            {
                using var stream = archive.OpenFile(candidate);
                if (stream == null) continue;
                const int maxRead = 4 * 1024 * 1024;
                using var ms = new MemoryStream();
                byte[] buf = new byte[16384];
                for (int total = 0, n; total < maxRead && (n = stream.Read(buf, 0, Math.Min(buf.Length, maxRead - total))) > 0; total += n)
                    ms.Write(buf, 0, n);
                return ms.TryGetBuffer(out ArraySegment<byte> seg)
                    ? MapMetadataCacheStore.AnalyzeScriptBytes(seg.AsSpan())
                    : MapMetadataCacheStore.AnalyzeScriptBytes(ms.ToArray());
            }
            catch { }
        return default;
    }

    public void RefreshFilter() => FilterMaps();

    private void FilterMaps()
    {
        string query = SearchText;
        bool hasQuery = !string.IsNullOrWhiteSpace(query);
        bool Has(string s) => s.Contains(query, StringComparison.OrdinalIgnoreCase);

        var matched = AllMaps.Where(m => MatchesCategoryFilter(m, _categoryFilterIndex) && (!hasQuery ||
            Has(m.FileName) || Has(m.MapName) || Has(WarcraftColorText.StripCodes(m.MapName)) ||
            Has(m.Author) || Has(m.MapType) || Has(m.Description))).ToList();

        if (!string.IsNullOrEmpty(_lastSortColumn)) matched = SortList(matched, _lastSortColumn, _lastSortAscending);
        else if (_categoryFilterIndex == 5)
            matched = matched.OrderByDescending(m => MapUserProfileStore.IsRecent(m.FilePath, out long ticks) ? ticks : 0L).ToList();

        ReconcileFilteredCollection(matched);
        int total = AllMaps.Count, shown = FilteredMaps.Count;
        StatusText = total == shown ? "就緒" : $"搜尋結果: {shown} / {total}";
        CountText = total == shown ? $"共 {total} 張地圖" : $"顯示 {shown} 張地圖";
    }

    private void ReconcileFilteredCollection(List<MapInfoViewModel> target)
    {
        if (FilteredMaps.Count == target.Count && !Enumerable.Range(0, target.Count).Any(i => !ReferenceEquals(FilteredMaps[i], target[i]))) return;
        var targetSet = new HashSet<MapInfoViewModel>(target);
        for (int i = FilteredMaps.Count - 1; i >= 0; i--)
            if (!targetSet.Contains(FilteredMaps[i])) FilteredMaps.RemoveAt(i);
        for (int i = 0; i < target.Count; i++)
        {
            var desired = target[i];
            if (i < FilteredMaps.Count && ReferenceEquals(FilteredMaps[i], desired)) continue;
            int idx = FilteredMaps.IndexOf(desired);
            if (idx >= 0) FilteredMaps.Move(idx, i); else FilteredMaps.Insert(i, desired);
        }
    }

    public void SortMaps(string propertyName)
    {
        _lastSortAscending = _lastSortColumn != propertyName || !_lastSortAscending;
        _lastSortColumn = propertyName;
        ReconcileFilteredCollection(SortList(FilteredMaps, _lastSortColumn, _lastSortAscending));
    }

    private static List<MapInfoViewModel> OrderMaps<TKey>(IEnumerable<MapInfoViewModel> src, Func<MapInfoViewModel, TKey> key, bool asc) =>
        (asc ? src.OrderBy(key) : src.OrderByDescending(key)).ToList();

    private static List<MapInfoViewModel> SortList(IEnumerable<MapInfoViewModel> src, string prop, bool asc) => prop switch
    {
        "FileName" => OrderMaps(src, m => m.FileName, asc),
        "MapName" => OrderMaps(src, m => WarcraftColorText.StripCodes(m.MapName), asc),
        "Author" => OrderMaps(src, m => WarcraftColorText.StripCodes(m.Author), asc),
        "MapType" => OrderMaps(src, m => m.MapType, asc),
        "PlayerCount" => OrderMaps(src, m => int.TryParse(m.PlayerCount, out int n) ? n : 0, asc),
        "FileSizeBytes" => OrderMaps(src, m => m.FileSizeBytes, asc),
        "ModifiedDate" => OrderMaps(src, m => m.LastModified, asc),
        "FilePath" => OrderMaps(src, m => m.FilePath, asc),
        _ => src.ToList()
    };

    public string GetSortIndicator(string columnName) =>
        _lastSortColumn == columnName ? (_lastSortAscending ? " ▲" : " ▼") : string.Empty;

    private static string GetMapType(W3iMapInfo mapInfo, string? localizedName = null)
    {
        try
        {
            string name = (string.IsNullOrWhiteSpace(localizedName) ? mapInfo.MapName : localizedName)?.ToLower() ?? "";
            return name.Contains("melee") || name.Contains("對戰") ? "對戰"
                : name.Contains("campaign") || name.Contains("劇情") ? "劇情" : "自訂";
        }
        catch { return "未知"; }
    }

    private static string GetPlayerCount(W3iMapInfo mapInfo)
    {
        try { return mapInfo.Players is { Count: > 0 } ? mapInfo.Players.Count.ToString() : "未知"; }
        catch { return "未知"; }
    }

    private static bool IsLikelyMpqFile(string path)
    {
        try
        {
            using var fs = new FileStream(path, FileMode.Open, FileAccess.Read);
            Span<byte> buffer = stackalloc byte[8192];
            int bytesRead = fs.Read(buffer);
            return bytesRead >= 4 && buffer[..bytesRead].IndexOf("MPQ\x1a"u8) >= 0;
        }
        catch { return false; }
    }

    private static string GetMapFileList(MapArchiveEditor archive)
    {
        try
        {
            var found = archive.GetEntries().Where(e => CommonMapFiles.Contains(e.Name.Replace('/', '\\')))
                .Select(e => $"• {e.Name}").Distinct(StringComparer.OrdinalIgnoreCase).ToList();
            return found.Count > 0 ? string.Join("\n", found) : "沒有找到常見的地圖檔案";
        }
        catch { return "無法檢查地圖檔案"; }
    }

    private static string GetReadableFileSize(long fileSizeBytes)
    {
        int order = 0;
        double len = fileSizeBytes;
        while (len >= 1024 && order < SizeUnits.Length - 1) { order++; len /= 1024; }
        return $"{len:0.##} {SizeUnits[order]}";
    }

    private void LogError(string filePath, string message)
    {
        try
        {
            lock (_errorLogGate ?? FallbackErrorLogGate)
            {
                if (string.IsNullOrWhiteSpace(_errorLogPath))
                {
                    string logDir = FileLogger.ResolveWritableLogDirectory();
                    if (string.IsNullOrWhiteSpace(logDir)) return;
                    _errorLogPath = Path.Combine(logDir, "MapError.log");
                }
                RejectLinks(_errorLogPath);
                File.AppendAllText(_errorLogPath, $"[{DateTime.Now}] {Path.GetFileName(filePath)}\n路徑：{filePath}\n錯誤：{message}\n\n");
            }
        }
        catch { }
    }
}
