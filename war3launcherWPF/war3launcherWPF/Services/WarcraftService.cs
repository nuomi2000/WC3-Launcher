using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using Microsoft.Win32;
using Microsoft.Win32.SafeHandles;
using war3launcherWPF.Constants;
using war3launcherWPF.Services.Interfaces;

namespace war3launcherWPF.Services;

public class WarcraftService : IWarcraftService
{
    private readonly ILogger _logger;
    private readonly string _registryPath;
    private readonly string _gameDirectory;

    public WarcraftService(ILogger logger, string registryPath = @"Software\Blizzard Entertainment\Warcraft III", string? gameDirectory = null)
    {
        _logger = logger;
        _registryPath = registryPath;
        _gameDirectory = Path.GetFullPath(gameDirectory ?? GameDirectory.Current);
    }

    public Task<string> GetInstallPathAsync() => Task.FromResult(_gameDirectory);

    private Task RunLoggedAsync(string errorMessage, Action work) => Task.Run(() =>
    {
        try { work(); }
        catch (Exception ex) { _logger.LogError(errorMessage, ex); throw; }
    });

    public Task UpdateRegistryAsync(string basePath, string userName) => RunLoggedAsync("更新註冊表時發生錯誤", () =>
    {
        _logger.LogInformation($"更新註冊表 - 路徑: {basePath}, 用戶名: {userName}");
        byte[] playerName = WarcraftPlayerName.Encode(userName);
        // Resolve the thread's user explicitly: restricted launch runs under the shell's impersonated token.
        using var currentUser = OpenCurrentUser();
        using RegistryKey key = currentUser.CreateSubKey(_registryPath);
        if (key.GetValue("Allow Local Files") == null) key.SetValue("Allow Local Files", 1, RegistryValueKind.DWord);
        key.SetValue("InstallPath", basePath);
        using var subKey = key.CreateSubKey("String");
        // Warcraft/YDWE use raw UTF-8 with null terminator.
        subKey.SetValue("userlocal", playerName, RegistryValueKind.Binary);
        _logger.LogInformation("註冊表更新成功");
    });

    public Task UpdateEverConfigAsync(string basePath, string selectedMode, string? userName = null) => RunLoggedAsync("更新 EverConfig 時發生錯誤", () =>
    {
        _logger.LogInformation($"更新 EverConfig - 模式: {selectedMode}");
        string newRenderingEngine = RendererModes.Engine(RendererModes.FromMode(selectedMode));
        SodaFatRuntime.EnsureLaunchConfigsReady(basePath);
        string configPath = SodaFatRuntime.ResolveEverConfigPath(basePath);
        lock (IniSettingsFile.Gate)
        {
            var config = IniSettingsFile.Read(configPath);
            byte[] original = config.ToBytes();
            if (userName != null) WarcraftPlayerName.PrepareLaunch(config, userName);
            config.Set("MapTest", "LaunchRenderingEngine", newRenderingEngine);
            SharedLaunchFlags.ApplySaved(config, basePath);
            byte[] updated = config.ToBytes();
            if (updated.SequenceEqual(original)) return;
            IniSettingsFile.Replace(configPath, updated);
            if (userName != null && IniSettingsFile.Read(configPath).Get("MapTest", "UserName") != "")
                throw new IOException("無法停用 YDWE 玩家名稱覆寫，已取消啟動。");
        }
        _logger.LogInformation($"EverConfig 更新成功 - 渲染引擎: {newRenderingEngine}");
    });

    private static RegistryKey OpenCurrentUser()
    {
        int error = RegOpenCurrentUser(0x2001F, out SafeRegistryHandle handle);
        if (error != 0) { handle.Dispose(); throw new Win32Exception(error); }
        try { return RegistryKey.FromHandle(handle); }
        catch { handle.Dispose(); throw; }
    }

    [DllImport("advapi32.dll", ExactSpelling = true)]
    private static extern int RegOpenCurrentUser(uint access, out SafeRegistryHandle key);

    public Task RestoreConfigAsync(string basePath) => RunLoggedAsync("恢復配置檔案時發生錯誤", () =>
    {
        _logger.LogInformation("恢復配置檔案");
        WriteConfigAtomically(SodaFatRuntime.ResolveEverConfigPath(basePath), DefaultEverConfig);
        _logger.LogInformation("EverConfig.cfg 恢復成功");
        WriteConfigAtomically(SodaFatRuntime.ResolvePluginConfigPath(basePath), DefaultPluginConfig);
        _logger.LogInformation("plugin config.cfg 恢復成功");
        _logger.LogInformation("所有配置檔案恢復完成");
    });

        // 預設的 EverConfig.cfg 內容
        internal const string DefaultEverConfig = @"[FeatureToggle]
EnableManualNewId = 0
EnableShowInternalAttributeId = 0
EnableTriggerCopyEncodingAutoConversion = 1
[Font]
FontEnable = 0
FontName = 
FontSize = 12
[HostTest]
Option = 0
[MapSave]
Option = 0
[MapTest]
EnableHost = 0
EnableMapSlk = 0
EnableMlScript = 0
LaunchDisableSecurityAccess = 0
LaunchFastLoad = 0
LaunchFixedRatioWindowed = 0
LaunchFullWindowed = 1
LaunchLockingMouse = 1
LaunchRenderingEngine = OpenGL
LaunchWideScreenSupport = 1
LaunchWindowed = 1
MlScriptFolder =  
UserName = 
VirtualMpq =  
[PJass]
Option = 0
[ScriptCompiler]
EnableCJass = 0
EnableJassHelper = 1
EnableJassHelperDebug = 0
EnableJassHelperOptimization = 0
EnableJassHelperScriptOnly = 0
[ScriptInjection]
Option = 0
[ThirdPartyPlugin]
EnableDarkMode = 0
EnableDotNetSupport = 0
EnableMapHelper = 0
EnableTesh = 1
EnableYDTrigger = 1
[War3Patch]
Option = 0";

        // 預設 warcraft3 插件 config.cfg 內容
        internal const string DefaultPluginConfig = @"[Enable]
kkapi.dll = 1
kkapi_local_plugin.dll = 1
yd_jass_api.dll = 1
yd_jass_debug.dll = 0
yd_leak_monitor.dll = 1
yd_lua_engine.dll = 1
yd_mutil_warcraft3.dll = 1
yd_size_limit.dll = 1
yd_virtual_mpq.dll = 1";

    // UTF-8 without BOM: a BOM before "[FeatureToggle]" hides the first section from INI parsers.
    private static readonly Encoding Utf8NoBom = new UTF8Encoding(encoderShouldEmitUTF8Identifier: false);

    private static void WriteConfigAtomically(string path, string content)
    {
        if (Path.GetDirectoryName(path) is string dir && dir.Length > 0) Directory.CreateDirectory(dir);
        lock (IniSettingsFile.Gate) IniSettingsFile.Replace(path, Utf8NoBom.GetBytes(content));
    }

    public Task StartProcessAsync(string basePath, string fileName, string arguments) => RunLoggedAsync("啟動程序時發生錯誤", () =>
    {
        bool embedded = SodaFatRuntime.UsesEmbeddedRuntime(basePath);
        string launchRoot = MapArchiveNative.IsRunningElevated() && embedded
            ? SodaFatRuntime.EnsureProtectedElevatedRuntime(basePath)
            : SodaFatRuntime.ResolveLaunchRoot(basePath);
        string filePath = Path.Combine(launchRoot, fileName);
        _logger.LogInformation($"啟動程序: {filePath} {arguments}");

        if (!File.Exists(filePath))
        {
            if (SodaFatRuntime.FindSodaFatMixPath(basePath) == null)
                throw SodaFatRuntime.CreateMissingSodaFatException(basePath, filePath);
            throw new FileNotFoundException($"{AppConstants.CannotFindFileMessage}：{filePath}", filePath);
        }

        MapArchiveEditor.RejectExportLinks(filePath);
        using var process = new Process
        {
            StartInfo = new() { FileName = filePath, Arguments = arguments, WorkingDirectory = embedded ? basePath : Path.GetDirectoryName(filePath) }
        };
        process.Start();
        _logger.LogInformation("程序啟動成功");
    });

    public async Task CopyFontFilesAsync(string sourcePath, string destinationPath, string sourceFont)
    {
        try
        {
            _logger.LogInformation($"複製字體檔案 - 來源: {sourcePath}, 目標: {destinationPath}");
            string sourceFile = Path.Combine(sourcePath, sourceFont);
            if (!File.Exists(sourceFile)) throw new FileNotFoundException($"找不到來源字體檔案: {sourceFile}");
            await FontInstallationService.InstallAsync(sourceFile, destinationPath, () =>
            {
                using var key = Registry.CurrentUser.CreateSubKey(_registryPath, true);
                key.SetValue("Allow Local Files", 1, RegistryValueKind.DWord);
            }).ConfigureAwait(false);
            _logger.LogInformation("字體檔案複製完成");
        }
        catch (Exception ex) { _logger.LogError("複製字體檔案時發生錯誤", ex); throw; }
    }
}
