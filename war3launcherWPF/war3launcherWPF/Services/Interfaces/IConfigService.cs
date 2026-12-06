using war3launcherWPF.Config;

namespace war3launcherWPF.Services.Interfaces;

public interface IConfigService
{
    Task<AppConfig> LoadConfigAsync();
    Task SaveConfigAsync(AppConfig config);
    Task<AppConfig> GetDefaultConfigAsync();
    Task<bool> ValidateConfigAsync(AppConfig config);
}
