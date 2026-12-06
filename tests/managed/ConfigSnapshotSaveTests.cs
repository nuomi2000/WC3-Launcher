using System.IO;
using System.Text.Json;
using war3launcherWPF.Config;
using war3launcherWPF.Services;
using war3launcherWPF.Services.Interfaces;

internal static class ConfigSnapshotSaveTests
{
    internal static void Run(string fixture, Action<bool,string> check)
    {
        string root=Path.Combine(fixture,"設定快照-🌧");Directory.CreateDirectory(root);
        string path=Path.Combine(root,"config.json");
        var service=new ConfigService(new QuietLog(),path);
        var config=ConfigValidator.GetDefaultConfig();config.Name="snapshot-A";config.Cheat=false;
        config.Wfe.AutoCast=false;config.Wfe.FastMenu=false;config.Wfe.DamageTextSize=15;
        service.SaveConfigAsync(config).GetAwaiter().GetResult();byte[] original=File.ReadAllBytes(path);
        check(JsonSerializer.Deserialize<AppConfig>(original)!.Name=="snapshot-A","first real save creates a complete configuration in a Unicode folder");
        config.Name="snapshot-B";config.Wfe.AutoCast=true;config.Wfe.FastMenu=true;config.Wfe.DamageTextSize=16;
        bool saved=false;
        using(var reader=new FileStream(path,FileMode.Open,FileAccess.Read,FileShare.Read|FileShare.Delete)){
            try{service.SaveConfigAsync(config).GetAwaiter().GetResult();saved=true;}
            catch(Exception error)when(error is IOException or UnauthorizedAccessException){}
            check(saved,"real config saving succeeds while the native snapshot sharing mode holds the old file open");
            using var copy=new MemoryStream();reader.CopyTo(copy);
            check(copy.ToArray().SequenceEqual(original),"an overlapping reader retains its original complete document after replacement");
        }
        if(!saved)return;
        byte[] committed=File.ReadAllBytes(path);
        var loaded=new ConfigService(new QuietLog(),path).LoadConfigAsync().GetAwaiter().GetResult();
        check(loaded.Name=="snapshot-B"&&loaded.Wfe.AutoCast&&loaded.Wfe.FastMenu&&loaded.Wfe.DamageTextSize==16&&!loaded.Cheat,"new readers receive all fields from the committed snapshot without changing the assistance switch");
        string[] backups=Directory.GetFiles(Path.Combine(root,"Backups"),"config.backup.*.json");
        check(backups.Length==1&&File.ReadAllBytes(backups[0]).SequenceEqual(original),"successful atomic replacement keeps an exact recoverable copy of the previous JSON");
        config.Name="must-not-commit";config.Wfe.FastMenu=false;
        bool blocked=false;
        using(var exclusive=new FileStream(path,FileMode.Open,FileAccess.Read,FileShare.Read)){
            try{service.SaveConfigAsync(config).GetAwaiter().GetResult();}
            catch(Exception error)when(error is IOException or UnauthorizedAccessException){blocked=true;}
            check(blocked&&File.ReadAllBytes(path).SequenceEqual(committed),"a reader denying replacement still rejects saving and preserves the committed bytes");
        }
        loaded=service.LoadConfigAsync().GetAwaiter().GetResult();
        check(loaded.Name=="snapshot-B"&&loaded.Wfe.FastMenu,"failed saving does not publish uncommitted values into the real config cache");
        File.SetAttributes(path,FileAttributes.ReadOnly);blocked=false;
        try{service.SaveConfigAsync(config).GetAwaiter().GetResult();}
        catch(Exception error)when(error is IOException or UnauthorizedAccessException){blocked=true;}
        finally{File.SetAttributes(path,FileAttributes.Normal);}
        check(blocked&&File.ReadAllBytes(path).SequenceEqual(committed),"a read-only target cannot be lost or changed by atomic saving");
        config.Name="snapshot-C";config.Wfe.FastMenu=false;service.SaveConfigAsync(config).GetAwaiter().GetResult();
        check(new ConfigService(new QuietLog(),path).LoadConfigAsync().GetAwaiter().GetResult().Name=="snapshot-C","a later real save recovers after sharing and access failures");
        check(!Directory.EnumerateFiles(root,"*.tmp",SearchOption.AllDirectories).Any(),"successful and failed atomic saves leave no owned temporary files");
        RealExport(root,check);
    }
    private static void RealExport(string parent,Action<bool,string> check)
    {
        string root=Path.Combine(parent,"export");Directory.CreateDirectory(root);
        string path=Path.Combine(root,"config.json"),ini=Path.Combine(root,"Profiles","WFEConfig.ini");
        var service=new ConfigService(new QuietLog(),path);var config=ConfigValidator.GetDefaultConfig();
        config.Cheat=false;config.Wfe.LegacyConfig=true;config.Wfe.DamageTextSize=15;
        // No EverConfig exists in this fixture, so the Warcraft service is unused.
        void Save()=>ConfigurationSaveService.SaveAsync(root,null!,service,config).GetAwaiter().GetResult();
        Save();config.Wfe.DamageTextSize=16;
        using(var reader=new FileStream(path,FileMode.Open,FileAccess.Read,FileShare.Read|FileShare.Delete))Save();
        check(WfeLegacyImport.ReadProfile(ini).DamageTextSize==16&&JsonSerializer.Deserialize<AppConfig>(File.ReadAllBytes(path))!.Wfe.DamageTextSize==16,"the actual combined JSON and INI save commits both files while a snapshot reader is open");
        byte[] beforeJson=File.ReadAllBytes(path),beforeIni=File.ReadAllBytes(ini);config.Wfe.DamageTextSize=17;bool blocked=false;
        using(var reader=new FileStream(path,FileMode.Open,FileAccess.Read,FileShare.Read)){
            try{Save();}catch(Exception error)when(error is IOException or UnauthorizedAccessException){blocked=true;}
        }
        check(blocked&&File.ReadAllBytes(path).SequenceEqual(beforeJson)&&File.ReadAllBytes(ini).SequenceEqual(beforeIni),"a real primary replacement failure rolls the combined export back byte for byte");
    }
    private sealed class QuietLog:ILogger
    {
        public void LogInformation(string message){}public void LogWarning(string message){}
        public void LogError(string message,Exception? error=null){}public void LogDebug(string message){}
    }
}
