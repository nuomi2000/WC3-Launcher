using System.IO;
using war3launcherWPF.Config;
using war3launcherWPF.Constants;
using war3launcherWPF.Services.Interfaces;

namespace war3launcherWPF.Services;

internal static class ConfigurationSaveService
{
    // Ordinary saves and resets cannot interleave their INI/JSON commits.
    internal static readonly SemaphoreSlim Gate = new(1, 1);
    public static Task SaveAsync(string basePath,IWarcraftService warcraft,IConfigService configs,AppConfig config)
        =>SaveSelectedProfileAsync(basePath,warcraft,configs,config,null);
    internal static async Task SaveSelectedProfileAsync(string basePath, IWarcraftService warcraft, IConfigService configs, AppConfig config,string? selectedProfileId)
    {
        config = ConfigurationJson.Snapshot(config);
        var validation = ConfigValidator.ValidateConfig(config);
        if (!validation.IsValid) throw new InvalidDataException(string.Join("\n", validation.Errors));
        // Check the actual native-readable document and independent repair
        // shortcuts before creating any backup or changing an INI/export.
        SharedHotkeyOwnership.RequireFontRepairOwnership(config, basePath);
        if (!await configs.ValidateConfigAsync(config)) throw new InvalidDataException("配置驗證失敗，未寫入設定。");
        await Gate.WaitAsync();
        try {
            SharedHotkeyOwnership.RequireFontRepairOwnership(config, basePath);
            var effectiveWfe=config.SharedFeatures?.ProjectWfe(config.Wfe)??config.Wfe.Copy();
            effectiveWfe=config.SharedChat?.ProjectWfe(effectiveWfe)??effectiveWfe;
            if(config.ShowUnitInfo&&config.UnitInfo.Position==2)effectiveWfe.InterfaceHeroOverheadTip=true;
            var profileExport=WfeProfileExport.Prepare(basePath,effectiveWfe,selectedProfileId);
            string path = SodaFatRuntime.ResolveEverConfigPath(basePath);
            byte[]? original, expected, beforeShared;
            lock (IniSettingsFile.Gate) {
                original = File.Exists(path) ? File.ReadAllBytes(path) : null;
                expected = null;
                beforeShared = null;
                if (original != null) {
                    var ini = IniSettingsFile.FromBytes(original);
                    ini.Set("MapTest", "LaunchRenderingEngine", RendererModes.Engine(RendererModes.FromMode(config.Mode)));
                    WarcraftPlayerName.PrepareLaunch(ini, config.Name);
                    beforeShared=ini.ToBytes();SharedLaunchFlags.Apply(ini,config.SharedFeatures);expected=ini.ToBytes();
                }
            }
            if (original == null || original.SequenceEqual(expected!)) { await SaveWithExport(configs,config,profileExport); return; }
            string backup = Path.Combine(basePath, "Backups", "SettingsSave-" + Guid.NewGuid().ToString("N"));
            string backupEverPath = Path.Combine(backup, "EverConfig.cfg");
            MapArchiveEditor.RejectExportLinks(backup, allowCloudAncestors: true);
            Directory.CreateDirectory(backup);
            MapArchiveEditor.RejectExportLinks(backupEverPath, allowCloudAncestors: true);
            File.WriteAllBytes(backupEverPath, original);
            try {
                await SharedLaunchFlags.WithExplicitConfiguration(()=>warcraft.UpdateEverConfigAsync(basePath, config.Mode!, config.Name));
                if(!expected!.SequenceEqual(beforeShared!))lock(IniSettingsFile.Gate){
                    byte[] current=File.ReadAllBytes(path);
                    if(!current.SequenceEqual(expected!)){
                        if(!current.SequenceEqual(beforeShared!)&&!current.SequenceEqual(original))throw new IOException("啟動設定已被其他操作修改，沒有覆蓋其內容。");
                        IniSettingsFile.Replace(path,expected!);
                    }
                }
                await SaveWithExport(configs,config,profileExport);
            } catch (Exception failure) {
                try {
                    lock (IniSettingsFile.Gate) {
                        byte[]? current = File.Exists(path) ? File.ReadAllBytes(path) : null;
                        if (current == null || !current.SequenceEqual(original)) {
                            if (current == null || !current.SequenceEqual(expected!)&&!current.SequenceEqual(beforeShared!)) throw new IOException("啟動設定已被其他操作修改，沒有覆蓋其內容。");
                            IniSettingsFile.Replace(path, original);
                        }
                    }
                } catch (Exception rollback) {
                    throw new IOException("保存失敗，啟動設定無法自動回復。原設定備份位於：\n" + backup,
                        new AggregateException(failure, rollback));
                }
                throw;
            }
        } finally { Gate.Release(); }
    }
    private static async Task SaveWithExport(IConfigService configs,AppConfig config,WfeProfileExport.Plan? export)
    {
        try{export?.Apply();await configs.SaveConfigAsync(config);}
        catch(Exception failure){
            try{export?.Rollback();}
            catch(Exception rollback){throw new IOException("保存失敗，遊戲資料夾的設定檔無法自動回復。",new AggregateException(failure,rollback));}
            throw;
        }
    }
}
