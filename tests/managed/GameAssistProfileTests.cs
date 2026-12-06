using System.IO;
using System.Text;
using System.Text.Json;
using war3launcherWPF.Config;
using war3launcherWPF.Services;

internal static class WfeProfileTests
{
    internal static void Run(string fixture,Action<bool,string> check)
    {
        string root=Path.Combine(fixture,"wfe-profile-tests");Directory.CreateDirectory(root);
        var store=new WfeProfileStore(root);
        check(store.Scan().Entries.Count==0&&store.SelectedId()==null&&!Directory.Exists(store.DirectoryPath),"WFE profile discovery is read-only and does not create a game folder");
        string config=Path.Combine(root,"config.json");File.WriteAllText(config,"original config sentinel");
        var settings=new WfeSettings{DamageTextSize=15,InterfaceAllyAbilityBar=true,InterfaceModification=false,UtilityInterfaceKey="Ctrl+F8",RangeAttackKey="Alt+F8",RangeSightKey="Alt+F9",RangeSpellKey="Ctrl",RangeCustomColors=true,RangeAttackColor="FF123456",RangeSightColor="AA234567",RangeSpellColor="00345678"};
        settings.CommandBindings[0].Key="Ctrl+Q";settings.CommandBindings[0].SmartCast=true;settings.HeroBindings[0].MoveCamera=true;
        settings.QuickChatBindings=[new(){Key="Ctrl+NumPad1",Message="隊友\n標記"}];settings.QuickChat=false;
        // Use a valid original quick-chat message (newlines are not a game chat input).
        settings.QuickChatBindings[0].Message="隊友標記";
        string canonical=JsonSerializer.Serialize(settings);
        var first=store.Add("日常",settings);
        check(JsonSerializer.Serialize(store.Load(first.Id).Settings)==canonical&&store.Scan().Entries.Single().Name=="日常","WFE profiles roundtrip every saved switch numeric value command cell hero key and quick-chat row");
        settings.CommandBindings[0].Key="Ctrl+W";first.Settings.DamageTextSize=12;
        check(store.Load(first.Id).Settings.CommandBindings[0].Key=="Ctrl+Q"&&store.Load(first.Id).Settings.DamageTextSize==15,"WFE profile snapshots detach both input and returned mutable settings");
        var second=store.Add("../../試驗 / 名稱",new WfeSettings{FastMenu=false,DamageTextSize=14});
        check(Guid.TryParseExact(second.Id,"N",out _)&&File.Exists(Path.Combine(store.DirectoryPath,second.Id+".json"))&&!File.Exists(Path.Combine(fixture,"試驗.json")),"WFE profile display names cannot become file paths or escape the game profile directory");
        store.Select(first);
        check(new WfeProfileStore(root).SelectedId()==first.Id&&File.ReadAllText(config)=="original config sentinel","WFE profile selection persists separately without rewriting active config or global enablement");
        var saved=store.Save(first,settings);
        check(store.SelectedId()==first.Id&&store.Load(first.Id).Settings.CommandBindings[0].Key=="Ctrl+W","WFE selected profile updates atomically while retaining its identity");
        bool staleSave=false,staleDelete=false,staleSelect=false;
        try{store.Save(first,new());}catch(IOException){staleSave=true;}
        try{store.Delete(first);}catch(IOException){staleDelete=true;}
        try{store.Select(first);}catch(IOException){staleSelect=true;}
        check(staleSave&&staleDelete&&staleSelect&&store.Load(saved.Id).Revision==saved.Revision,"WFE stale profile save delete and selection reject concurrent edits without overwriting newer data");
        var third=store.Add("Test",new());bool duplicate=false;
        try{store.Add(" test ",new());}catch(InvalidDataException){duplicate=true;}
        check(duplicate&&store.Scan().Entries.Count==3,"WFE profile names reject case-insensitive duplicates before creating a file");
        foreach(string name in new[]{""," ","bad\nname",new string('x',81)}){
            bool rejected=false;try{store.Add(name,new());}catch(InvalidDataException){rejected=true;}
            check(rejected,"WFE profile creation rejects invalid name without changing saved profiles");
        }
        foreach(string id in new[]{"../config","..\\config","invalid",third.Id+".json","00000000-0000-0000-0000-000000000000"}){
            bool rejected=false;try{store.Load(id);}catch(InvalidDataException){rejected=true;}
            check(rejected,"WFE profile identity is a bounded GUID and never an arbitrary path");
        }
        var invalid=new WfeSettings{DamageTextSize=100};bool invalidAdd=false,invalidSave=false;
        try{store.Add("invalid",invalid);}catch(InvalidDataException){invalidAdd=true;}
        try{store.Save(saved,invalid);}catch(InvalidDataException){invalidSave=true;}
        check(invalidAdd&&invalidSave&&store.Load(saved.Id).Revision==saved.Revision,"WFE invalid settings cannot be saved into a new or existing profile");
        string path=Path.Combine(store.DirectoryPath,third.Id+".json");var bytes=File.ReadAllBytes(path);
        using(var locked=new FileStream(path,FileMode.Open,FileAccess.ReadWrite,FileShare.None)){
            bool rejected=false;try{store.Save(third,new());}catch(IOException){rejected=true;}
            check(rejected,"WFE locked target profile refuses updates without losing the original file");
        }
        check(File.ReadAllBytes(path).SequenceEqual(bytes)&&!Directory.EnumerateFiles(store.DirectoryPath,"*.tmp").Any(),"WFE failed profile operations leave no partial documents or temporary files");
        File.WriteAllText(path,"{broken JSON");
        var broken=store.Scan();check(broken.Entries.Count==2&&broken.Warnings.Count==1&&File.ReadAllText(path)=="{broken JSON","WFE malformed profile is reported and preserved while valid profiles remain available");
        foreach(string value in new[]{"null","{}","{\"Format\":2,\"Name\":\"new\",\"Settings\":{}}","{\"Format\":1,\"Name\":\"bad\",\"Settings\":null}","{\"Format\":1,\"Name\":\"bad\",\"Settings\":{\"FastMenu\":\"yes\"}}","{\"Format\":1,\"Name\":\"bad\",\"Settings\":{\"DamageTextSize\":100}}","{\"Format\":1,\"Name\":\"bad\",\"Settings\":{\"CommandBindings\":null}}","{\"Format\":1,\"Name\":\"bad\",\"Settings\":{\"HeroBindings\":null}}","{\"Format\":1,\"Name\":\"bad\",\"Settings\":{\"QuickChatBindings\":null}}","{\"Format\":1,\"Name\":\"bad\",\"Settings\":{\"SelfCastKey\":null}}"}){
            File.WriteAllText(path,value);bool rejected=false;try{store.Load(third.Id);}catch(InvalidDataException){rejected=true;}
            check(rejected&&File.ReadAllText(path)==value,"WFE profile schema and settings reject malformed data without repairing or replacing source bytes");
        }
        // Explicit UTF-8 BOM support for profiles edited in Windows Notepad.
        File.WriteAllBytes(path,new byte[]{0xEF,0xBB,0xBF}.Concat(bytes).ToArray());
        check(store.Load(third.Id).Name=="Test","WFE profile reader accepts a UTF-8 BOM while retaining exact file revisions");
        File.WriteAllBytes(path,new byte[1024*1024+1]);bool oversized=false;
        try{store.Load(third.Id);}catch(InvalidDataException){oversized=true;}
        check(oversized,"WFE profile documents have a byte bound before allocation and deserialization");
        File.WriteAllBytes(path,bytes);
        using(var locked=new FileStream(Path.Combine(store.DirectoryPath,".write.lock"),FileMode.Open,FileAccess.ReadWrite,FileShare.None)){
            bool rejected=false;try{store.Add("parallel",new());}catch(IOException){rejected=true;}
            check(rejected&&store.Scan().Entries.Count==3,"WFE writers serialize through a per-game lock without blocking read-only profile discovery");
        }
        string ini=Path.Combine(root,"legacy.ini");string source="[INTERFACE]\r\nISALLYABILITYBAR=yes\r\nISCUSTOMUIDRAW=no\r\n[DAMAGEDRAW]\r\nSIZE=15\r\n[KEYBINDS]\r\n"+WfeCommandBinding.Name(0)+"=Q\r\n";File.WriteAllText(ini,source);
        var imported=store.Add("匯入",WfeLegacyImport.ReadProfile(ini));
        check(imported.Settings.InterfaceAllyAbilityBar&&!imported.Settings.InterfaceModification&&imported.Settings.DamageTextSize==15&&imported.Settings.CommandBindings[0].Key=="Q"&&File.ReadAllText(ini)==source,"WFE arbitrary original INI can become a complete named profile without changing original bytes or current config");
        store.Delete(saved);check(store.SelectedId()==null&&store.Scan().Entries.All(e=>e.Id!=saved.Id)&&File.ReadAllText(config)=="original config sentinel","WFE deleting selected profile clears only its selector and leaves active settings and other profiles intact");
        string occupied=Path.Combine(fixture,"wfe-profile-occupied");Directory.CreateDirectory(occupied);File.WriteAllText(Path.Combine(occupied,"WFEProfiles"),"keep");bool refused=false;
        try{new WfeProfileStore(occupied).Add("test",new());}catch(IOException){refused=true;}
        check(refused&&File.ReadAllText(Path.Combine(occupied,"WFEProfiles"))=="keep","WFE profile storage refuses an occupied directory path without replacing unrelated files");
        check(Directory.EnumerateFiles(store.DirectoryPath,"*.json").All(p=>Path.GetDirectoryName(Path.GetFullPath(p))==store.DirectoryPath)&&File.ReadAllText(config)=="original config sentinel","WFE all profile operations remain inside their own game directory and never write active config");
    }
}
