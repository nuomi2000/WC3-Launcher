using System.IO;
using System.Text.Json;
using war3launcherWPF.Config;
using war3launcherWPF.Services;
using war3launcherWPF.Services.Interfaces;
using war3launcherWPF.ViewModels;

internal static class PlatformPlayerNameSettingsTests
{
    public static void Run(string fixture, Action<bool, string> check)
    {
        string directory = Path.Combine(fixture, "platform-player-name");
        Directory.CreateDirectory(directory);
        string path = Path.Combine(directory, "config.json");
        var service = new ConfigService(new NullLogger(), path);
        var config = ConfigValidator.GetDefaultConfig();
        check(config.PlatformPlayerName && new AppConfig().PlatformPlayerName,
            "player-name compatibility defaults match native defaults and restore defaults");
        check(!config.PlatformLocalValues && !new AppConfig().PlatformLocalValues,
            "platform simulation defaults to off in app config and restore defaults");
        var old = System.Text.Json.Nodes.JsonNode.Parse(JsonSerializer.Serialize(config))!.AsObject();
        old.Remove("PlatformPlayerName");
        old.Remove("PlatformLocalValues");
        File.WriteAllText(path, old.ToJsonString());
        check(service.LoadConfigAsync().GetAwaiter().GetResult().PlatformPlayerName,
            "older configs without player-name option keep compatibility enabled");
        check(!service.LoadConfigAsync().GetAwaiter().GetResult().PlatformLocalValues,
            "older configs do not enable platform simulation unexpectedly");
        config.PlatformPlayerName = false;
        service.SaveConfigAsync(config).GetAwaiter().GetResult();
        check(!new ConfigService(new NullLogger(), path).LoadConfigAsync().GetAwaiter().GetResult().PlatformPlayerName,
            "explicitly disabled player-name option survives a fresh launcher load");
        config.PlatformLocalValues = true;
        service.SaveConfigAsync(config).GetAwaiter().GetResult();
        var reloaded = new ConfigService(new NullLogger(), path).LoadConfigAsync().GetAwaiter().GetResult();
        check(reloaded.PlatformLocalValues && !reloaded.PlatformPlayerName,
            "simulation-only config survives a fresh launcher load independently of player names");
        config.Name = "Fixture player"; // Keep the name unchanged so normal Save does not show a name-change dialog.
        var modelService = new SnapshotService(config);
        var model = new MainViewModel(new RadminStub(), modelService, null!, new NullLogger(), directory);
        model.Initialization.GetAwaiter().GetResult();
        check(!model.PlatformPlayerNameEnabled, "launcher model reads the persisted disabled option");
        check(model.PlatformLocalValuesEnabled, "launcher model reads the persisted simulation option");
        int notifications = 0;
        model.PropertyChanged += (_, e) => { if (e.PropertyName == nameof(model.PlatformPlayerNameEnabled)) notifications++; };
        model.PlatformPlayerNameEnabled = true;
        model.SaveConfigAsync().GetAwaiter().GetResult();
        check(modelService.Current.PlatformPlayerName && notifications == 1,
            "enabling the switch notifies the UI and is saved by MainViewModel");
        model.PlatformPlayerNameEnabled = false;
        model.SaveConfigAsync().GetAwaiter().GetResult();
        check(!modelService.Current.PlatformPlayerName && notifications == 2,
            "disabling the switch is not dropped when MainViewModel rebuilds the config");
        check(modelService.Current.PlatformLocalValues, "saving player-name changes preserves the simulation switch");
        int simulationNotifications = 0;
        model.PropertyChanged += (_, e) => { if (e.PropertyName == nameof(model.PlatformLocalValuesEnabled)) simulationNotifications++; };
        model.PlatformLocalValuesEnabled = false;
        model.SaveConfigAsync().GetAwaiter().GetResult();
        check(!modelService.Current.PlatformLocalValues && !modelService.Current.PlatformPlayerName && simulationNotifications == 1,
            "both platform options can be disabled and saved independently");
        model.PlatformLocalValuesEnabled = true;
        model.SaveConfigAsync().GetAwaiter().GetResult();
        check(modelService.Current.PlatformLocalValues && !modelService.Current.PlatformPlayerName && simulationNotifications == 2,
            "simulation-only can be enabled and saved through the launcher switch");
        model.PlatformPlayerNameEnabled = true;
        model.SaveConfigAsync().GetAwaiter().GetResult();
        check(modelService.Current.PlatformLocalValues && modelService.Current.PlatformPlayerName,
            "both platform options can be enabled and saved together");
    }

    private sealed class SnapshotService(AppConfig initial) : IConfigService
    {
        public AppConfig Current { get; private set; } = initial;
        public Task<AppConfig> LoadConfigAsync() => Task.FromResult(Current);
        public Task SaveConfigAsync(AppConfig config)
        {
            Current = JsonSerializer.Deserialize<AppConfig>(JsonSerializer.Serialize(config))!;
            return Task.CompletedTask;
        }
        public Task<AppConfig> GetDefaultConfigAsync() => Task.FromResult(ConfigValidator.GetDefaultConfig());
        public Task<bool> ValidateConfigAsync(AppConfig config) => Task.FromResult(true);
    }
    private sealed class RadminStub : IRadminService
    {
        public Task<RadminStatus> GetStatusAsync() => Task.FromResult(new RadminStatus());
        public Task StartAsync() => Task.CompletedTask;
        public Task StopAsync() => Task.CompletedTask;
    }
    private sealed class NullLogger : ILogger
    {
        public void LogInformation(string message) {}
        public void LogWarning(string message) {}
        public void LogError(string message, Exception? exception = null) {}
        public void LogDebug(string message) {}
    }
}
