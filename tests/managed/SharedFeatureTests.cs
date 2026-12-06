using System.Text.Json;
using war3launcherWPF.Config;
internal static class SharedFeatureTests
{
    internal static void Run(Action<bool,string> check)
    {
        var old=new AppConfig{Cheat=false};var shared=new SharedFeatureSettings();
        check(!JsonSerializer.Serialize(old).Contains("SharedFeatures"),"unchanged legacy JSON does not acquire authoritative shared overrides");
        old.WarcraftHelper.UnlockFPS=false;old.WarcraftHelper.ShowFPS=false;old.WarcraftHelper.FpsLimit=false;old.WarcraftHelper.UnlockMapSize=false;
        var off=shared.Resolve(old);check(!off.UnlockFPS&&!off.ShowFPS&&off.FpsLimit==0&&!off.UnlockMapSize&&!off.MouseLock&&!off.DisablePause&&!off.AutoFullScreen,"empty shared preferences retain all saved opt-outs");
        old.Cheat=true;old.Wfe.FpsDisplay=false;old.Wfe.GraphicsFpsLimit=144;
        var active=shared.Resolve(old);check(active.UnlockFPS&&!active.ShowFPS&&active.FpsLimit==144,"legacy WFE graphics keeps its original effective precedence");
        shared.UnlockFPS=false;shared.ShowFPS=true;shared.FpsLimit=0;shared.UnlockMapSize=false;shared.DisablePause=false;shared.MouseLock=true;shared.RefreshRate=144;shared.AutoFullScreen=true;
        old.ShowUnitInfo=true;old.UnitInfo.DisableSinglePlayerPause=true;
        var values=shared.Resolve(old);check(!values.UnlockFPS&&values.ShowFPS&&values.FpsLimit==0&&!values.UnlockMapSize&&!values.DisablePause&&values.MouseLock,"explicit shared values override competing old preferences without enabling other features");
        check(old.Wfe.GraphicsFpsLimit==144&&!old.Wfe.FpsDisplay&&old.UnitInfo.DisableSinglePlayerPause,"resolution retains recoverable original WFE and UnitInfo preferences");
        var projected=shared.ProjectWfe(old.Wfe);check(projected.FpsDisplay&&projected.GraphicsFpsLimit==0&&!projected.RemoveMapSizeLimit&&projected.MouseLock&&!projected.DisablePause,"shared graphics refresh projects an owned complete WFE settings copy");
        old.SharedFeatures=shared;var json=JsonSerializer.Serialize(old);var restored=JsonSerializer.Deserialize<AppConfig>(json)!;
        check(restored.SharedFeatures?.Resolve(restored)==values&&restored.Wfe.GraphicsFpsLimit==144&&restored.UnitInfo.DisableSinglePlayerPause,"shared values and original preferences survive the same JSON round trip");
        System.IO.File.WriteAllText(System.IO.Path.Combine(AppContext.BaseDirectory,"shared-feature-config.json"),json);
        var view=new war3launcherWPF.ViewModels.SharedFeatureViewModel(()=>old);
        view.Load(shared);view.DisablePause=false;view.MouseLock=true;
        check(!view.DisablePause&&view.MouseLock&&old.UnitInfo.DisableSinglePlayerPause&&!old.Wfe.MouseLock,"common settings editor changes its owned overrides without rewriting old opt-outs or preferences");
        bool rejected=false;try{view.FpsLimit=1;}catch(System.IO.InvalidDataException){rejected=true;}
        check(rejected&&view.FpsLimit==0,"invalid shared editor input retains the previous valid unlimited setting");
        var legacyView=new war3launcherWPF.ViewModels.SharedFeatureViewModel(()=>old);old.Wfe.Graphics=false;old.WarcraftHelper.ShowFPS=true;
        bool helperShown=legacyView.ShowFPS;old.Wfe.Graphics=true;old.Wfe.FpsDisplay=false;
        check(helperShown&&!legacyView.ShowFPS&&legacyView.Settings.IsEmpty,"legacy backend changes update resolved common values without freezing a new override");
        foreach(int limit in new[]{0,20,144,1000})check(new SharedFeatureSettings{FpsLimit=limit}.ValidationError==null,"shared FPS accepts supported cap or explicit unlimited");
        foreach(int limit in new[]{-1,1,19,1001})check(new SharedFeatureSettings{FpsLimit=limit}.ValidationError!=null,"shared FPS rejects unsupported values before saving");
        foreach(int rate in new[]{0,1,60,144,1000})check(new SharedFeatureSettings{RefreshRate=rate}.ValidationError==null,"shared refresh accepts automatic or bounded native frequency");
        foreach(int rate in new[]{-1,1001})check(new SharedFeatureSettings{RefreshRate=rate}.ValidationError!=null,"shared refresh rejects unsupported values before saving");
    }
    internal static void Migration(string fixture,Action<bool,string> check)
    {
        string directory=System.IO.Path.Combine(fixture,"shared-migration");System.IO.Directory.CreateDirectory(directory);
        var config=new AppConfig();
        bool beforeFile=war3launcherWPF.Services.SharedFeatureMigration.Apply(config,directory);
        check(!beforeFile&&config.SharedFeatures==null,"missing old tool preferences cannot enable new shared features");
        string font=System.IO.Path.Combine(directory,"War3FixFont.json");
        System.IO.File.WriteAllText(font,JsonSerializer.Serialize(new war3launcherWPF.Services.FontFixSettings{LockCursor=true,AutoApplyWindow=false}));
        var original=System.IO.File.ReadAllBytes(font);
        check(war3launcherWPF.Services.SharedFeatureMigration.Apply(config,directory)&&config.SharedFeatures?.MouseLock==true&&config.SharedFeatures.MigrationVersion==2,"existing enabled font-tool mouse lock migrates into the shared saved preference");
        check(original.SequenceEqual(System.IO.File.ReadAllBytes(font))&&!config.Cheat&&!config.Wfe.MouseLock,"migration preserves the old file and does not enable WFE or rewrite its disabled preference");
        config.SharedFeatures??=new();config.SharedFeatures.MouseLock=false;
        check(!war3launcherWPF.Services.SharedFeatureMigration.Apply(config,directory)&&config.SharedFeatures.MouseLock==false,"a later load cannot re-enable an explicitly disabled shared preference from an old file");
        string launch=System.IO.Path.Combine(directory,"war3launch","bin");System.IO.Directory.CreateDirectory(launch);
        System.IO.File.WriteAllText(System.IO.Path.Combine(launch,"EverConfig.cfg"),"[MapTest]\nLaunchWindowed = 1\nLaunchLockingMouse = 1\nLaunchFullWindowed = 1\n");
        config=new AppConfig();
        check(war3launcherWPF.Services.SharedFeatureMigration.Apply(config,directory)&&config.SharedFeatures?.MouseLock==true&&config.SharedFeatures.AutoFullScreen==true,"existing launcher window and cursor options reach the same shared settings");
        System.IO.File.WriteAllText(font,JsonSerializer.Serialize(new war3launcherWPF.Services.FontFixSettings{WindowMode=war3launcherWPF.Services.FontWindowMode.Custom,Width=1366,Height=768,UseCustomPosition=true,X=-1200,Y=80,LockCursor=false,AutoApplyWindow=true}));
        config=new AppConfig{SharedFeatures=new(){MigrationVersion=1,MouseLock=false,AutoFullScreen=false}};
        check(war3launcherWPF.Services.SharedFeatureMigration.Apply(config,directory)&&config.SharedFeatures.StartupWindow is {Mode:4,Width:1366,Height:768,CustomPosition:true,X:-1200,Y:80}&&config.SharedFeatures.MouseLock==false,"version-one migration preserves old custom monitor placement without re-enabling cursor locking");
        var copy=config.SharedFeatures.Copy();copy.StartupWindow!.Width=1600;
        check(config.SharedFeatures.StartupWindow!.Width==1366,"editing a shared startup draft cannot mutate the saved layout by reference");
        config.SharedFeatures.StartupWindow.Mode=0;
        check(!war3launcherWPF.Services.SharedFeatureMigration.Apply(config,directory)&&config.SharedFeatures.StartupWindow.Mode==0,"later font-file changes cannot override a saved unchanged-mode choice");
        System.IO.File.WriteAllText(font,JsonSerializer.Serialize(new war3launcherWPF.Services.FontFixSettings{LockCursor=false,AutoApplyWindow=false}));
        System.IO.File.WriteAllText(System.IO.Path.Combine(launch,"EverConfig.cfg"),"[MapTest]\nLaunchWindowed = 0\nLaunchLockingMouse = 1\nLaunchFullWindowed = 0\n");
        config=new AppConfig();config.Wfe.MouseLock=true;
        war3launcherWPF.Services.SharedFeatureMigration.Apply(config,directory);
        check(config.SharedFeatures==null&&!(config.SharedFeatures??new()).Resolve(config).MouseLock,"inactive legacy masters retain gated mouse preferences without enabling them globally");
        config.Cheat=true;check((config.SharedFeatures??new()).Resolve(config).MouseLock,"enabling the original WFE master can still use its preserved mouse preference after migration");
    }
    internal static void Save(string fixture,Action<bool,string> check)
    {
        string root=System.IO.Path.Combine(fixture,"shared-save"),launch=System.IO.Path.Combine(root,"war3launch","bin");System.IO.Directory.CreateDirectory(launch);
        string ever=System.IO.Path.Combine(launch,"EverConfig.cfg"),path=System.IO.Path.Combine(root,"config.json");
        System.IO.File.WriteAllText(ever,"; preserve this comment\n[MapTest]\nLaunchWindowed = 1\nLaunchFullWindowed = 1\nLaunchLockingMouse = 1\nLaunchRenderingEngine = OpenGL\nUserName = before\n",new System.Text.UTF8Encoding(true));
        var config=war3launcherWPF.Services.ConfigValidator.GetDefaultConfig();config.Name="shared-save";config.Wfe.LegacyConfig=true;config.Wfe.GraphicsFpsLimit=144;
        config.SharedFeatures=new(){MigrationVersion=1,MouseLock=false,AutoFullScreen=true,FpsLimit=300};
        var log=new QuietLog();var service=new war3launcherWPF.Services.ConfigService(log,path);var warcraft=new war3launcherWPF.Services.WarcraftService(log);
        war3launcherWPF.Services.ConfigurationSaveService.SaveAsync(root,warcraft,service,config).GetAwaiter().GetResult();
        var saved=war3launcherWPF.Services.IniSettingsFile.Read(ever);
        check(saved.Get("MapTest","LaunchLockingMouse")=="0"&&saved.Get("MapTest","LaunchFullWindowed")=="0"&&saved.Get("MapTest","LaunchWindowed")=="1","formal shared save retires duplicate YDWE window and cursor execution sources");
        check(System.IO.File.ReadAllText(ever).Contains("; preserve this comment")&&System.IO.File.ReadAllBytes(ever).Take(3).SequenceEqual(new byte[]{239,187,191}),"shared launch handoff preserves unrelated lines and the original UTF-8 BOM");
        string profile=System.IO.Path.Combine(root,"Profiles","WFEConfig.ini");
        check(war3launcherWPF.Services.WfeLegacyImport.ReadProfile(profile).GraphicsFpsLimit==300&&config.Wfe.GraphicsFpsLimit==144,"formal WFE export uses shared effective values without rewriting saved old preferences");
        var beforeJson=System.IO.File.ReadAllBytes(path);var beforeEver=System.IO.File.ReadAllBytes(ever);var beforeProfile=System.IO.File.ReadAllBytes(profile);
        config.Name="blocked-shared";config.SharedFeatures.FpsLimit=240;bool blocked=false;
        using(var locked=new System.IO.FileStream(path,System.IO.FileMode.Open,System.IO.FileAccess.Read,System.IO.FileShare.Read))try{
            war3launcherWPF.Services.ConfigurationSaveService.SaveAsync(root,warcraft,service,config).GetAwaiter().GetResult();
        }catch(Exception error)when(error is System.IO.IOException or UnauthorizedAccessException){blocked=true;}
        check(blocked&&System.IO.File.ReadAllBytes(path).SequenceEqual(beforeJson)&&System.IO.File.ReadAllBytes(ever).SequenceEqual(beforeEver)&&System.IO.File.ReadAllBytes(profile).SequenceEqual(beforeProfile),"shared JSON save failure restores launch aliases player name and exported profile as one operation");
        config=war3launcherWPF.Services.ConfigValidator.GetDefaultConfig();config.Name="reset-shared";config.SharedFeatures=SharedFeatureSettings.Defaults();
        war3launcherWPF.Services.ConfigurationResetService.RestoreAsync(root,warcraft,service,config).GetAwaiter().GetResult();
        saved=war3launcherWPF.Services.IniSettingsFile.Read(ever);
        check(saved.Get("MapTest","LaunchLockingMouse")=="0"&&saved.Get("MapTest","LaunchFullWindowed")=="0","whole reset cannot re-enable duplicate launch controllers through the old template");
        config.SharedFeatures!.StartupWindow=new(){Mode=6};
        service.SaveConfigAsync(config).GetAwaiter().GetResult();
        var native=war3launcherWPF.Services.IniSettingsFile.Read(ever);native.Set("MapTest","LaunchWindowed","0");war3launcherWPF.Services.IniSettingsFile.Replace(ever,native.ToBytes());
        var defaults=war3launcherWPF.Services.ConfigValidator.GetDefaultConfig();defaults.Name="after-native-fullscreen";defaults.SharedFeatures=SharedFeatureSettings.Defaults();
        bool resetCompleted=true;
        try{war3launcherWPF.Services.ConfigurationResetService.RestoreAsync(root,warcraft,service,defaults).GetAwaiter().GetResult();}catch(System.IO.IOException){resetCompleted=false;}
        check(resetCompleted&&war3launcherWPF.Services.IniSettingsFile.Read(ever).Get("MapTest","LaunchWindowed")=="1","explicit reset adopts the new default instead of projecting the previously saved native fullscreen mode");
        config.SharedFeatures=new(){MigrationVersion=2,StartupWindow=new(){Mode=1}};config.Name="old-borderless";service.SaveConfigAsync(config).GetAwaiter().GetResult();
        native=war3launcherWPF.Services.IniSettingsFile.Read(ever);native.Set("MapTest","LaunchWindowed","0");war3launcherWPF.Services.IniSettingsFile.Replace(ever,native.ToBytes());
        config.SharedFeatures.StartupWindow.Mode=0;config.Name="keep-current-native-mode";bool saveCompleted=true;
        try{war3launcherWPF.Services.ConfigurationSaveService.SaveAsync(root,warcraft,service,config).GetAwaiter().GetResult();}catch(System.IO.IOException){saveCompleted=false;}
        check(saveCompleted&&war3launcherWPF.Services.IniSettingsFile.Read(ever).Get("MapTest","LaunchWindowed")=="0","explicit save keeps the selected unchanged mode instead of applying stale saved borderless settings");
    }
    private sealed class QuietLog:war3launcherWPF.Services.Interfaces.ILogger
    {
        public void LogInformation(string message){}public void LogWarning(string message){}public void LogError(string message,Exception? error=null){}public void LogDebug(string message){}
    }
}
