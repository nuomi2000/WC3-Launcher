using System.IO;
using System.Text;
using war3launcherWPF.Config;
using war3launcherWPF.Constants;
using war3launcherWPF.Services.Interfaces;

namespace war3launcherWPF.Services;

// JSON is committed last. Until that succeeds the UI remains untouched, and
// any INIs changed by this reset can be restored from their original bytes.
internal static class ConfigurationResetService
{
    private sealed record Target(string Path, string BackupName, byte[][] ResetBytes);
    public static async Task RestoreAsync(string basePath, IWarcraftService warcraft, IConfigService configs, AppConfig defaults)
    {
        defaults = ConfigurationJson.Snapshot(defaults);
        var finalEver = IniSettingsFile.Parse(WarcraftService.DefaultEverConfig);
        WarcraftPlayerName.PrepareLaunch(finalEver, defaults.Name);
        finalEver.Set("MapTest", "LaunchRenderingEngine", RendererModes.Engine(RendererModes.FromMode(defaults.Mode)));
        var beforeShared=finalEver.ToBytes();SharedLaunchFlags.Apply(finalEver,defaults.SharedFeatures);
        var targets = new[] {
            new Target(SodaFatRuntime.ResolveEverConfigPath(basePath), "EverConfig.cfg",
                [Encoding.UTF8.GetBytes(WarcraftService.DefaultEverConfig),beforeShared,finalEver.ToBytes()]),
            new Target(SodaFatRuntime.ResolvePluginConfigPath(basePath), "plugin-config.cfg",
                [Encoding.UTF8.GetBytes(WarcraftService.DefaultPluginConfig)])
        };
        await ConfigurationSaveService.Gate.WaitAsync();
        try {
            byte[]?[] originals;
            lock (IniSettingsFile.Gate) originals = targets.Select(t => File.Exists(t.Path) ? File.ReadAllBytes(t.Path) : null).ToArray();
            if (originals[0] == null &&
                !SodaFatRuntime.UsesEmbeddedRuntime(basePath) &&
                !File.Exists(System.IO.Path.Combine(basePath, "war3launch", "bin", "YDWEConfig.exe")) &&
                (File.Exists(System.IO.Path.Combine(basePath, "war3.exe")) || File.Exists(System.IO.Path.Combine(basePath, "Warcraft III.exe"))))
            {
                SodaFatRuntime.EnsureLaunchConfigsReady(basePath, requirePluginConfig: true);
            }
            string backup = System.IO.Path.Combine(basePath, "Backups", "SettingsReset-" + Guid.NewGuid().ToString("N"));
            MapArchiveEditor.RejectExportLinks(backup, allowCloudAncestors: true);
            Directory.CreateDirectory(backup);
            for (int i = 0; i < targets.Length; i++) {
                if (originals[i] is byte[] bytes) File.WriteAllBytes(System.IO.Path.Combine(backup, targets[i].BackupName), bytes);
                else File.WriteAllText(System.IO.Path.Combine(backup, targets[i].BackupName + ".absent"), "This configuration did not exist before reset.");
            }
            try {
                await warcraft.RestoreConfigAsync(basePath);
                await SharedLaunchFlags.WithExplicitConfiguration(()=>warcraft.UpdateEverConfigAsync(basePath, defaults.Mode!, defaults.Name));
                if(defaults.SharedFeatures!=null)lock(IniSettingsFile.Gate){
                    var current=File.ReadAllBytes(targets[0].Path);
                    if(!targets[0].ResetBytes.Any(bytes=>current.SequenceEqual(bytes)))throw new IOException("啟動設定已被其他程式修改，沒有覆蓋其內容。");
                    if(!current.SequenceEqual(finalEver.ToBytes()))IniSettingsFile.Replace(targets[0].Path,finalEver.ToBytes());
                }
                await configs.SaveConfigAsync(defaults);
                string orphanRootEver = System.IO.Path.Combine(basePath, "EverConfig.cfg");
                if (File.Exists(orphanRootEver))
                {
                    try
                    {
                        MapArchiveEditor.RejectExportLinks(orphanRootEver, allowCloudAncestors: true);
                        File.Copy(orphanRootEver, System.IO.Path.Combine(backup, "root-EverConfig.cfg"), overwrite: true);
                        File.Delete(orphanRootEver);
                    }
                    catch { }
                }
            } catch (Exception resetError) {
                var rollbackErrors = new List<Exception>();
                lock (IniSettingsFile.Gate) for (int i = 0; i < targets.Length; i++) {
                    try {
                        var target = targets[i]; byte[]? original = originals[i];
                        byte[]? current = File.Exists(target.Path) ? File.ReadAllBytes(target.Path) : null;
                        if (current == null && original == null || current != null && original != null && current.SequenceEqual(original)) continue;
                        // Preserve external edits instead of overwriting them during rollback.
                        if (current == null || !target.ResetBytes.Any(bytes => current.SequenceEqual(bytes)))
                            throw new IOException("設定檔已被其他程式修改，沒有覆蓋：" + target.Path);
                        if (original == null) File.Delete(target.Path);
                        else IniSettingsFile.Replace(target.Path, original);
                    } catch (Exception rollbackError) { rollbackErrors.Add(rollbackError); }
                }
                if (rollbackErrors.Count > 0)
                    throw new IOException("重置失敗，部分設定無法自動回復。原設定備份位於：\n" + backup,
                        new AggregateException(new[] { resetError }.Concat(rollbackErrors)));
                throw;
            }
        } finally { ConfigurationSaveService.Gate.Release(); }
    }
}
