namespace war3launcherWPF.Services.Interfaces;

public interface IWarcraftService
{
    Task<string> GetInstallPathAsync();
    Task UpdateRegistryAsync(string basePath, string userName);
    Task UpdateEverConfigAsync(string basePath, string selectedMode, string? userName = null);
    Task RestoreConfigAsync(string basePath);
    Task StartProcessAsync(string basePath, string fileName, string arguments);
    Task CopyFontFilesAsync(string sourcePath, string destinationPath, string sourceFont);
}
