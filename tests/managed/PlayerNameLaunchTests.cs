using System.IO;
using System.Text;
using Microsoft.Win32;
using war3launcherWPF.Config;
using war3launcherWPF.Constants;
using war3launcherWPF.Services;
using war3launcherWPF.Services.Interfaces;
using war3launcherWPF.ViewModels;

internal static class PlayerNameLaunchTests
{
    public static void Run(string fixture, Action<bool, string> check)
    {
        string root = Path.Combine(fixture, "player-name-launch");
        string path = Path.Combine(root, AppConstants.EverConfigPath);
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        foreach (bool limited in new[] { false, true })
        foreach (string name in new[] { "Player-123", "玩家 測試", "", "Team ;User" })
        {
            string expected = string.IsNullOrEmpty(name) ? "玩家" : name;
            File.WriteAllText(path, "[MapTest]\nUserName =\nLaunchRenderingEngine = OpenGL\n[Custom]\nKeep = unchanged\n", new UTF8Encoding(false));
            var config = new MemoryConfig(expected);
            config.Current.LimitAppPermissions = limited;
            using var service = new LaunchObserver(path);
            var model = new MainViewModel(new NoVpn(), config, service, new NullLogger(), root, service);
            model.Initialization.GetAwaiter().GetResult();
            model.UserName = name;
            model.SaveConfigAsync().GetAwaiter().GetResult();
            check(IniSettingsFile.Read(path).Get("MapTest", "UserName") == "",
                "saving player name disables the unterminated YDWE name override: " + expected);
            model.StartGameAsync().GetAwaiter().GetResult();
            check(service.NameAtLaunch == expected && service.RegistryName == expected && config.Current.Name == expected,
                "native read after YDWE preparation matches the saved player name: " + expected);
            check(service.Launches == 1 && !model.IsLoading && service.Arguments == "-launchwar3",
                "player name preparation completes before one YDWE launch");
            check(service.LimitedLaunch == limited, "both launch permission modes receive the synchronized name");
            check(IniSettingsFile.Read(path).Get("Custom", "Keep") == "unchanged", "name synchronization retains unrelated settings");
            model.UserName = "新的名稱";
            model.StartGameAsync().GetAwaiter().GetResult();
            check(service.NameAtLaunch == "新的名稱" && config.Current.Name == "新的名稱" && service.Launches == 2,
                "edited name reaches the next launch without a separate save click");
            model.StartGameAsync(@"Maps\Download\TestMap.w3x").GetAwaiter().GetResult();
            check(service.Launches == 3 && service.Arguments == "-launchwar3 -loadfile \"Maps\\Download\\TestMap.w3x\"",
                "StartGameAsync with loadFilePath forwards -loadfile argument to YDWEConfig.exe");
        }
    }
    public static void QueuedLaunch(string fixture, Action<bool,string> check)
    {
        foreach(bool limited in new[]{false,true})
        {
            string root=Path.Combine(fixture,"queued-launch-"+limited);
            string path=Path.Combine(root,AppConstants.EverConfigPath);
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            File.WriteAllText(path,"[MapTest]\nUserName =\nLaunchRenderingEngine = OpenGL\n");
            var config=new MemoryConfig("initial");config.Current.LimitAppPermissions=limited;
            using var service=new LaunchObserver(path);
            var model=new MainViewModel(new NoVpn(),config,service,new NullLogger(),root,service);
            model.Initialization.GetAwaiter().GetResult();model.UserName="queued-A";model.ModeIndex=1;
            var field=typeof(MainViewModel).GetField("_settingsSaveGate",System.Reflection.BindingFlags.Instance|System.Reflection.BindingFlags.NonPublic)!;
            var gate=(SemaphoreSlim)field.GetValue(model)!;gate.Wait();
            Task launch;
            try{launch=model.StartGameAsync();model.UserName="queued-B";model.ModeIndex=0;model.LimitAppPermissionsEnabled=!limited;}
            finally{gate.Release();}
            launch.GetAwaiter().GetResult();
            check(config.Current.Name=="queued-A"&&service.NameAtLaunch=="queued-A"&&service.RegistryName=="queued-A",
                "queued launch saves and launches the same captured name in permission mode "+limited);
            check(config.Current.Mode==RendererModes.Mode(1)&&service.LastMode==config.Current.Mode,
                "queued launch renderer matches the saved request snapshot");
            check(service.LimitedLaunch==limited&&service.Launches==1,"queued launch uses its captured permission setting once");
            check(model.UserName=="queued-B"&&model.ModeIndex==0,"queued launch retains later draft edits in the UI");
        }
    }
    private sealed class LaunchObserver : IWarcraftService, IProcessService, IDisposable
    {
        private readonly string path;
        private readonly string registryPath = @"Software\WC3-RegressionTests\" + Guid.NewGuid().ToString("N");
        private readonly WarcraftService real;
        public LaunchObserver(string path)
        {
            this.path = path;
            real = new WarcraftService(new NullLogger(), registryPath);
        }
        public string? RegistryName, NameAtLaunch, Arguments;
        public int Launches;
        public bool LimitedLaunch;
        public string? LastMode;
        public Task UpdateEverConfigAsync(string root, string mode, string? name = null) {LastMode=mode;return real.UpdateEverConfigAsync(root, mode, name);}
        public async Task UpdateRegistryAsync(string root, string name)
        {
            await real.UpdateRegistryAsync(root, name);
            using var key = Registry.CurrentUser.OpenSubKey(registryPath + @"\String")!;
            RegistryName = PlayerNameSuffixTests.ReadNativeName(key, 0x58);
        }
        public Task StartProcessAsync(string root, string file, string args)
        {
            ObserveLaunch();
            Arguments = args; Launches++; return Task.CompletedTask;
        }
        public void StartProcessAsUser(string applicationPath, string arguments, Action? prepare = null)
        {
            prepare?.Invoke();
            LimitedLaunch = true;
            ObserveLaunch();
            Arguments = arguments; Launches++;
        }
        private void ObserveLaunch()
        {
            using var key = Registry.CurrentUser.OpenSubKey(registryPath + @"\String", writable: true)!;
            PlayerNameSuffixTests.ReplayYdweNameWrite(path, key);
            NameAtLaunch = PlayerNameSuffixTests.ReadNativeName(key, 0x51);
        }
        public void Dispose() => Registry.CurrentUser.DeleteSubKeyTree(registryPath, false);
        public Task<string> GetInstallPathAsync() => throw new NotSupportedException();
        public Task RestoreConfigAsync(string root) => throw new NotSupportedException();
        public Task CopyFontFilesAsync(string source, string target, string font) => throw new NotSupportedException();
    }
    private sealed class MemoryConfig : IConfigService
    {
        public AppConfig Current;
        public MemoryConfig(string name) { Current = ConfigValidator.GetDefaultConfig(); Current.Name = name; }
        public Task<AppConfig> LoadConfigAsync() => Task.FromResult(Current);
        public Task SaveConfigAsync(AppConfig config) { Current = config; return Task.CompletedTask; }
        public Task<AppConfig> GetDefaultConfigAsync() => Task.FromResult(ConfigValidator.GetDefaultConfig());
        public Task<bool> ValidateConfigAsync(AppConfig config) => Task.FromResult(true);
    }
    private sealed class NoVpn : IRadminService
    {
        public Task<RadminStatus> GetStatusAsync() => Task.FromResult(new RadminStatus());
        public Task StartAsync() => Task.CompletedTask;
        public Task StopAsync() => Task.CompletedTask;
    }
    private sealed class NullLogger : ILogger
    {
        public void LogInformation(string message) { }
        public void LogWarning(string message) { }
        public void LogError(string message, Exception? exception = null) { }
        public void LogDebug(string message) { }
    }
}

