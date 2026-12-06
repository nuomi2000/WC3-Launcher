using System.IO;
using war3launcherWPF.Constants;
using war3launcherWPF.Services.Interfaces;

namespace war3launcherWPF.Services;

public static class ServiceContainer
{
    private static ILogger? _logger;
    private static IRadminService? _radminService;
    private static IConfigService? _configService;
    private static IWarcraftService? _warcraftService;
    private static IProcessService? _processService;
    private static IGameMemoryService? _gameMemoryService;
    private static PerformanceMonitorService? _performanceMonitor;
    private static ConfigCacheService? _configCache;

    private static T Require<T>(T? service) where T : class =>
        service ?? throw new InvalidOperationException("ServiceContainer 尚未初始化");

    public static void Initialize(ILogger? logger = null, string? gameDirectory = null, string? registryPath = null)
    {
        if (_logger != null) return;
        _logger = logger ?? new FileLogger();
        string root = Path.GetFullPath(gameDirectory ?? GameDirectory.Current);
        _radminService = new RadminService(_logger);
        _configService = new ConfigService(_logger, Path.Combine(root, AppConstants.ConfigFileName));
        _warcraftService = string.IsNullOrWhiteSpace(registryPath)
            ? new WarcraftService(_logger, gameDirectory: root)
            : new WarcraftService(_logger, registryPath: registryPath, gameDirectory: root);
        _processService = new ProcessService(_logger);
        _gameMemoryService = new GameMemoryService(_logger);
        _performanceMonitor = new PerformanceMonitorService(_logger);
    }

    public static ILogger Logger => Require(_logger);
    public static IRadminService RadminService => Require(_radminService);
    public static IConfigService ConfigService => Require(_configService);
    public static IWarcraftService WarcraftService => Require(_warcraftService);
    public static IProcessService ProcessService => Require(_processService);
    public static IGameMemoryService GameMemoryService => Require(_gameMemoryService);
    public static PerformanceMonitorService PerformanceMonitor => Require(_performanceMonitor);
    public static ConfigCacheService ConfigCache => _configCache ??= new ConfigCacheService(Logger);

    public static void Cleanup()
    {
        DisposeService(_performanceMonitor);
        DisposeService(_configCache);
        DisposeService(_gameMemoryService);
        _performanceMonitor = null;
        _configCache = null;
        _gameMemoryService = null;
        _radminService = null;
        _configService = null;
        _warcraftService = null;
        _processService = null;
        _logger?.LogInformation("ServiceContainer 資源清理完成");
        _logger = null;
    }

    private static void DisposeService(IDisposable? service)
    {
        try { service?.Dispose(); }
        catch (Exception ex) { _logger?.LogError("ServiceContainer 清理服務時發生錯誤", ex); }
    }
}
