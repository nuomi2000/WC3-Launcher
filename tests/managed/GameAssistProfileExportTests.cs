using System.IO;
using System.Text;
using System.Text.Json;
using war3launcherWPF.Config;
using war3launcherWPF.Constants;
using war3launcherWPF.Services;
using war3launcherWPF.Services.Interfaces;

internal static class WfeProfileExportTests
{
    internal static void Run(string fixture,Action<bool,string> check)
    {
        string root=Path.Combine(fixture,"wfe-profile-export");Directory.CreateDirectory(root);
        check(!new WfeSettings().LegacyConfig,"original Save to WC3 folder remains disabled by default");
        foreach(string raw in new[]{"null","1","\"yes\"","[]","{}"}){
            bool rejected=false;try{JsonSerializer.Deserialize<WfeSettings>("{\"LegacyConfig\":"+raw+"}");}catch(JsonException){rejected=true;}
            check(rejected,"legacy profile export requires an actual JSON boolean");
        }
        string Json(WfeSettings value)=>JsonSerializer.Serialize(value);
        WfeSettings Roundtrip(WfeSettings source,string name){string path=Path.Combine(root,name+".ini");File.WriteAllBytes(path,WfeLegacyImport.CreateProfile(source));return WfeLegacyImport.ReadProfile(path);}
        var defaults=new WfeSettings();check(Json(Roundtrip(defaults,"defaults"))==Json(defaults),"INI export and actual import preserve every default setting and row");
        foreach(var property in typeof(WfeSettings).GetProperties().Where(p=>p.CanWrite&&(p.PropertyType==typeof(int)||p.PropertyType==typeof(double)||p.PropertyType==typeof(string)))){
            var changed=defaults.Copy();object? selected=null;
            IEnumerable<object> candidates=property.PropertyType==typeof(string)?
                (property.Name.EndsWith("Color",StringComparison.Ordinal)?new object[]{"FF123456"}:property.Name=="QuickChatMessage"?new object[]{"  文字 ; # = 測試  "}:new object[]{"Ctrl+F12","F8","Alt","Shift","Ctrl",""}):
                new double[]{0,1,2,3,4,5,10,50,100,250,500,1000,5000,10000,0.005,0.025,-100}.Select(n=>property.PropertyType==typeof(int)?(object)(int)n:n);
            foreach(object candidate in candidates){
                if(Equals(candidate,property.GetValue(defaults)))continue;
                property.SetValue(changed,candidate);if(changed.ValidationError==null){selected=candidate;break;}
            }
            check(selected!=null&&Json(Roundtrip(changed,"field-"+property.Name))==Json(changed),"every editable scalar exports its valid changed value and preserves the other fields: "+property.Name);
        }
        foreach(bool enabled in new[]{false,true}){
            var settings=new WfeSettings();
            foreach(var property in typeof(WfeSettings).GetProperties().Where(p=>p.CanWrite&&p.PropertyType==typeof(bool)))property.SetValue(settings,enabled);
            check(settings.ValidationError==null&&Json(Roundtrip(settings,enabled?"enabled":"disabled"))==Json(settings),"all existing enabled and disabled switches survive INI export without enabling another option");
        }
        var edited=new WfeSettings{LegacyConfig=true,CameraModifiable=true,CameraDistanceStep=75.123456789,CameraHeightMin=-200,CameraHeightMax=3000,CameraFarZ=25000,CameraFogZ=21000,
            CooldownTextSize=2.123456789,DamageTextSize=15,InterfaceModification=false,InterfaceUpgraded=true,QuickChat=false,
            QuickChatBindings=[new(){Key="Ctrl+F12",Message="  隊友 ; # = \t訊息  "},new()]};
        edited.CommandBindings[0].Key="Alt+Q";edited.CommandBindings[0].SmartCast=true;edited.HeroBindings[0].Key="Ctrl+F8";edited.HeroBindings[0].MoveCamera=false;
        check(edited.ValidationError==null&&Json(Roundtrip(edited,"edited"))==Json(edited),"INI roundtrip retains exact decimals inactive secondary switches command hero and literal chat text");
        check(Json(edited.Copy())==Json(edited)&&Json(JsonSerializer.Deserialize<WfeSettings>(Json(edited))!)==Json(edited),"profile export choice copies and JSON roundtrips independently of all game features");
        File.WriteAllText(Path.Combine(AppContext.BaseDirectory,"wfe-profile-export-parity.json"),Json(edited));
        foreach(bool enabled in new[]{false,true}){
            var empty=new WfeSettings{LegacyConfig=true,QuickChat=enabled,QuickChatBindings=[]};
            check(Json(Roundtrip(empty,"empty-"+enabled))==Json(empty),"explicit empty quick-chat lists do not recreate a default shortcut or change their saved switch");
        }
        var many=new WfeSettings{LegacyConfig=true,QuickChat=false,QuickChatBindings=[]};
        for(int i=0;i<256;++i){int modifiers=i/36;string key=((modifiers&1)!=0?"Ctrl+":"")+((modifiers&2)!=0?"Alt+":"")+((modifiers&4)!=0?"Shift+":"")+"ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"[i%36];many.QuickChatBindings.Add(new(){Key=key,Message=new string('中',120)});}
        byte[] large=WfeLegacyImport.CreateProfile(many);
        check(large.Length>65536&&Json(Roundtrip(many,"maximum-rows"))==Json(many),"all 256 valid Unicode chat rows roundtrip beyond the old 64 KiB read limit");
        var literal=IniSettingsFile.Parse("[QUICKCHAT]\r\nMsg0 =  hi ; # = bye  \r\n[OTHER]\r\nVALUE = yes ; comment\r\n");
        check(literal.GetLiteral("QUICKCHAT","Msg0")==" hi ; # = bye  "&&literal.Get("OTHER","VALUE")=="yes","literal chat reading preserves text while ordinary INI comments retain their behavior");
        foreach(string count in new[]{"-1","257","1x","1.5","2147483648",""}){
            string path=Path.Combine(root,"bad-count.ini");File.WriteAllText(path,"[QUICKCHAT]\nCOUNT="+count+"\n");bool rejected=false;
            try{WfeLegacyImport.ReadProfile(path);}catch(InvalidDataException){rejected=true;}check(rejected,"malformed and excessive declared chat row counts cannot silently restore default keys");
        }
        string missing=Path.Combine(root,"missing-rows.ini");File.WriteAllText(missing,"[QUICKCHAT]\nCOUNT=2\nKey0=F10\nMsg0=hello\n");
        bool missingRejected=false;try{WfeLegacyImport.ReadProfile(missing);}catch(InvalidDataException){missingRejected=true;}
        check(missingRejected,"declared chat lists missing a row are rejected without inventing data");
        check(WfeProfileExport.Prepare(Path.Combine(root,"does-not-exist"),defaults)==null&&!Directory.Exists(Path.Combine(root,"does-not-exist")),"disabled export performs no filesystem discovery or directory creation");
        var store=new WfeProfileStore(root);var entry=store.Add("../../顯示名稱",defaults);store.Select(entry);
        var alternative=store.Add("另一個選取",defaults);
        check(WfeProfileExport.Prepare(root,edited,alternative.Id)!.PathName==Path.Combine(root,"Profiles",alternative.Id+".ini")&&store.SelectedId()==entry.Id,"an explicit UI selection chooses its own export without changing last-applied metadata");
        check(WfeProfileExport.Prepare(root,edited,"")!.PathName==Path.Combine(root,"Profiles","WFEConfig.ini"),"explicitly clearing the UI selection uses the default output instead of an older applied profile");
        bool invalidSelection=false;try{WfeProfileExport.Prepare(root,edited,"../escape");}catch(InvalidDataException){invalidSelection=true;}
        check(invalidSelection&&!Directory.Exists(Path.Combine(root,"Profiles")),"invalid explicit profile identities fail before creating output or escaping the game folder");
        var plan=WfeProfileExport.Prepare(root,edited)!;string target=Path.Combine(root,"Profiles",entry.Id+".ini");
        check(plan.PathName==target&&!Directory.Exists(Path.Combine(root,"Profiles")),"selected profile identity determines a safe INI filename and preparation does not create output");
        plan.Apply();check(Json(WfeLegacyImport.ReadProfile(target))==Json(edited)&&Json(store.Load(entry.Id).Settings)==Json(defaults),"export writes the current snapshot while retaining the selected stored profile and its switches");
        plan.Rollback();check(!File.Exists(target)&&!Directory.Exists(Path.Combine(root,"Profiles")),"failed first-time saves can remove only their owned new output and empty directory");
        Directory.CreateDirectory(Path.GetDirectoryName(target)!);byte[] original=Encoding.UTF8.GetBytes("original export sentinel");File.WriteAllBytes(target,original);
        plan=WfeProfileExport.Prepare(root,edited)!;plan.Apply();
        check(plan.BackupPath!=null&&File.ReadAllBytes(plan.BackupPath).SequenceEqual(original),"replacing a prior export preserves an exact recoverable backup");
        plan.Rollback();check(File.ReadAllBytes(target).SequenceEqual(original),"rollback restores the original export bytes rather than regenerating its settings");
        plan=WfeProfileExport.Prepare(root,edited)!;File.WriteAllText(target,"concurrent edit");bool conflict=false;try{plan.Apply();}catch(IOException){conflict=true;}
        check(conflict&&File.ReadAllText(target)=="concurrent edit","changes between preparation and output cannot be overwritten");
        File.WriteAllBytes(target,original);plan=WfeProfileExport.Prepare(root,edited)!;plan.Apply();File.WriteAllText(target,"later external edit");conflict=false;try{plan.Rollback();}catch(IOException){conflict=true;}
        check(conflict&&File.ReadAllText(target)=="later external edit"&&File.ReadAllBytes(plan.BackupPath!).SequenceEqual(original),"rollback preserves a competing edit and keeps the pre-export backup");
        RunSaveFlows(root,edited,check);
    }
    private static void RunSaveFlows(string parent,WfeSettings settings,Action<bool,string> check)
    {
        foreach(bool everExists in new[]{false,true}){
            string root=Path.Combine(parent,"save-"+everExists);Directory.CreateDirectory(root);
            string target=Path.Combine(root,"Profiles","WFEConfig.ini"),ever=Path.Combine(root,AppConstants.EverConfigPath);
            byte[] originalEver=Encoding.UTF8.GetBytes("[MapTest]\r\nLaunchRenderingEngine=0\r\nUserName=before\r\n");
            if(everExists){Directory.CreateDirectory(Path.GetDirectoryName(ever)!);File.WriteAllBytes(ever,originalEver);}
            var config=ConfigValidator.GetDefaultConfig();config.Name="after";config.Wfe=settings.Copy();config.Cheat=false;
            var configs=new MemoryConfig();var warcraft=new Warcraft();bool readAtSave=false;
            configs.OnSave=()=>readAtSave=File.Exists(target)&&WfeLegacyImport.ReadProfile(target).LegacyConfig;
            ConfigurationSaveService.SaveAsync(root,warcraft,configs,config).GetAwaiter().GetResult();
            check(readAtSave&&configs.Saves==1&&!config.Cheat&&!WfeLegacyImport.ReadProfile(target).QuickChat,"ordinary config saves export the current WFE settings even when the assistance master is disabled");
            byte[] savedExport=File.ReadAllBytes(target);config.Wfe.DamageTextSize=16;configs.OnSave=()=>throw new IOException("fixture config commit failure");
            byte[]? beforeEver=File.Exists(ever)?File.ReadAllBytes(ever):null;bool failed=false;
            try{ConfigurationSaveService.SaveAsync(root,warcraft,configs,config).GetAwaiter().GetResult();}catch(IOException){failed=true;}
            check(failed&&File.ReadAllBytes(target).SequenceEqual(savedExport)&&(beforeEver==null||File.ReadAllBytes(ever).SequenceEqual(beforeEver)),"config commit failures roll back both the exported INI and owned launch-settings edits");
            configs.OnSave=null;config.Wfe.LegacyConfig=false;
            ConfigurationSaveService.SaveAsync(root,warcraft,configs,config).GetAwaiter().GetResult();
            check(File.ReadAllBytes(target).SequenceEqual(savedExport),"turning export off leaves previously exported files unchanged");
        }
        string broken=Path.Combine(parent,"blocked-profiles");Directory.CreateDirectory(broken);File.WriteAllText(Path.Combine(broken,"Profiles"),"existing file");
        var blocked=ConfigValidator.GetDefaultConfig();blocked.Wfe=settings.Copy();var sink=new MemoryConfig();bool rejected=false;
        try{ConfigurationSaveService.SaveAsync(broken,new Warcraft(),sink,blocked).GetAwaiter().GetResult();}catch(IOException){rejected=true;}
        check(rejected&&sink.Saves==0&&File.ReadAllText(Path.Combine(broken,"Profiles"))=="existing file","invalid output paths fail before any primary config commit or replacement");
        string newRoot=Path.Combine(parent,"new-save-failure");Directory.CreateDirectory(newRoot);sink=new MemoryConfig{OnSave=()=>throw new IOException("fixture failure")};rejected=false;
        try{ConfigurationSaveService.SaveAsync(newRoot,new Warcraft(),sink,blocked).GetAwaiter().GetResult();}catch(IOException){rejected=true;}
        check(rejected&&!Directory.Exists(Path.Combine(newRoot,"Profiles")),"a failed first save does not leave an exported file or its owned empty directory");
    }
    private sealed class MemoryConfig : IConfigService
    {
        internal Action? OnSave;internal int Saves;
        public Task<AppConfig> LoadConfigAsync()=>Task.FromResult(ConfigValidator.GetDefaultConfig());
        public Task SaveConfigAsync(AppConfig config){OnSave?.Invoke();++Saves;return Task.CompletedTask;}
        public Task<AppConfig> GetDefaultConfigAsync()=>LoadConfigAsync();
        public Task<bool> ValidateConfigAsync(AppConfig config)=>Task.FromResult(true);
    }
    private sealed class Warcraft : IWarcraftService
    {
        public Task UpdateEverConfigAsync(string root,string mode,string? name=null){string path=Path.Combine(root,AppConstants.EverConfigPath);var ini=IniSettingsFile.Read(path);ini.Set("MapTest","LaunchRenderingEngine",RendererModes.Engine(RendererModes.FromMode(mode)));if(name!=null)WarcraftPlayerName.PrepareLaunch(ini,name);IniSettingsFile.Replace(path,ini.ToBytes());return Task.CompletedTask;}
        public Task<string> GetInstallPathAsync()=>throw new NotSupportedException();
        public Task UpdateRegistryAsync(string root,string name)=>throw new NotSupportedException();
        public Task RestoreConfigAsync(string root)=>throw new NotSupportedException();
        public Task StartProcessAsync(string root,string file,string args)=>throw new NotSupportedException();
        public Task CopyFontFilesAsync(string source,string target,string font)=>throw new NotSupportedException();
    }
}
