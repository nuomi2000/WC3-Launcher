using System.Collections.Concurrent;
using war3launcherWPF.Config;
using war3launcherWPF.Services.Interfaces;

namespace war3launcherWPF.Services;

/// <summary>配置緩存服務，提供高效的配置讀寫緩存機制。</summary>
public class ConfigCacheService : IDisposable
{
    private readonly ILogger _logger;
    private readonly ConcurrentDictionary<string, (AppConfig Config, long TimestampMs)> _configCache = new();
    private readonly Timer _cacheCleanupTimer;
    private readonly long _cacheExpirationMs;
    private readonly SemaphoreSlim _cacheLock = new(1, 1);
    private int _disposed;

    public ConfigCacheService(ILogger logger, TimeSpan? cacheExpiration = null)
    {
        _logger = logger;
        _cacheExpirationMs = Math.Max(0L, (long)(cacheExpiration ?? TimeSpan.FromMinutes(5)).TotalMilliseconds);
        _cacheCleanupTimer = new Timer(CleanupExpiredCache, null, TimeSpan.FromMinutes(1), TimeSpan.FromMinutes(1));
    }

    public async Task<AppConfig?> GetCachedConfigAsync(string key)
    {
        await _cacheLock.WaitAsync().ConfigureAwait(false);
        try
        {
            if (_configCache.TryGetValue(key, out var cached))
            {
                long elapsed = Environment.TickCount64 - cached.TimestampMs;
                if (elapsed >= 0 && elapsed < _cacheExpirationMs) { _logger.LogDebug($"從緩存獲取配置: {key}"); return cached.Config; }
                // 值比對原子移除，避免刪除並發剛更新之項目
                _configCache.TryRemove(new KeyValuePair<string, (AppConfig, long)>(key, cached));
            }
            return null;
        }
        finally { _cacheLock.Release(); }
    }

    public async Task SetCachedConfigAsync(string key, AppConfig config)
    {
        await _cacheLock.WaitAsync().ConfigureAwait(false);
        try
        {
            long now = Environment.TickCount64;
            _configCache.AddOrUpdate(key, (config, now), (_, _) => (config, now));
            _logger.LogDebug($"設置配置緩存: {key}");
        }
        finally { _cacheLock.Release(); }
    }

    private void CleanupExpiredCache(object? state)
    {
        if (Volatile.Read(ref _disposed) != 0) return;
        try
        {
            long now = Environment.TickCount64;
            int removedCount = _configCache.Count(kvp => now - kvp.Value.TimestampMs >= _cacheExpirationMs && _configCache.TryRemove(kvp));
            if (removedCount > 0) _logger.LogDebug($"清理了 {removedCount} 個過期配置緩存");
        }
        catch (Exception ex) { _logger.LogWarning($"清理配置緩存時發生錯誤: {ex.Message}"); }
    }

    public void ClearCache() { _configCache.Clear(); _logger.LogDebug("配置緩存已清除"); }

    public void Dispose()
    {
        if (Interlocked.Exchange(ref _disposed, 1) != 0) return;
        _cacheCleanupTimer.Dispose();
        _cacheLock.Dispose();
        ClearCache();
    }
}
