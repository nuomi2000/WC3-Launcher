using System.Diagnostics;
using System.IO;
using System.Reflection;
using System.Text;
using System.Text.Json;
using System.Runtime.InteropServices;
using System.Windows.Controls;
using System.Windows.Interop;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
using war3launcherWPF;
using war3launcherWPF.Config;
using war3launcherWPF.Services;
using war3launcherWPF.Services.Interfaces;
using war3launcherWPF.ViewModels;

internal static class WholeProjectFixTests20261023
{
    const BindingFlags Hidden=BindingFlags.Instance|BindingFlags.NonPublic;
    internal static void Run(string fixture,Action<bool,string> check)
    {
        fixture=Path.Combine(fixture,"whole-project-fixes-20261023");Directory.CreateDirectory(fixture);
        var previous=SynchronizationContext.Current;
        SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext(Dispatcher.CurrentDispatcher));
        try { Config(fixture,check); LateOwner(fixture,check); MapDraft(fixture,check); HotkeyLifecycleFollowup(fixture,check); MapRefreshFollowup(fixture,check); Round4Improvements(fixture,check); }
        finally { SynchronizationContext.SetSynchronizationContext(previous); }
    }
    static void Config(string fixture,Action<bool,string> check)
    {
        foreach(string kind in new[]{"map","fullscreen","wfe","migrated-map"}) {
            string root=Path.Combine(fixture,"old-keys-"+kind);Directory.CreateDirectory(root);
            var config=ConfigValidator.GetDefaultConfig();config.Name="KeepMe";config.PlatformLocalValues=true;
            config.SharedFeatures=SharedFeatureSettings.Defaults();config.SharedChat=new();config.Inv=true;
            if(kind is "map" or "migrated-map"){config.MapHack=true;config.Hotkeys.Slot1="F5";}
            else if(kind=="fullscreen"){config.FullScreenSwitcher=true;config.Fullscreen.Shortcut="F11";config.Hotkeys.Slot1="F11";}
            else {config.Cheat=true;config.Wfe.QuickChat=true;config.SharedChat.Bindings.Add(new(){Backend=1,Key="1",Text="control",Enabled=true});}
            if(kind=="migrated-map")config.SharedFeatures.MigrationVersion=1;
            string path=Path.Combine(root,"config.json");File.WriteAllText(path,JsonSerializer.Serialize(config));byte[] before=File.ReadAllBytes(path);
            var service=new ConfigService(new Quiet(),path);var task=service.LoadConfigAsync();Pump(task);var loaded=task.Result;
            check(loaded.Name=="KeepMe"&&loaded.Inv&&loaded.PlatformLocalValues&&service.LastCorruptConfigCopy==null,"old "+kind+" collision preserves all loaded preferences");
            check(before.SequenceEqual(File.ReadAllBytes(path)),"old "+kind+" collision does not rewrite the source JSON");
            check(!ConfigValidator.ValidateConfig(config).IsValid,"new "+kind+" collision remains rejected on save");
            bool saveRejected=false;try{Pump(service.SaveConfigAsync(config));}catch(ArgumentException){saveRejected=true;}
            check(saveRejected&&before.SequenceEqual(File.ReadAllBytes(path)),"saving a new "+kind+" collision preserves the previous JSON");
            config.Name="";check(!ConfigValidator.ValidateConfig(config,false).IsValid,"relaxed key loading still rejects invalid fields");
        }
    }
    static void LateOwner(string fixture,Action<bool,string> check)
    {
        string local=Path.Combine(fixture,"launcher-A"),other=Path.Combine(fixture,"game-B");Directory.CreateDirectory(local);Directory.CreateDirectory(other);
        var config=ConfigValidator.GetDefaultConfig();config.Name="Fixture";config.Cheat=false;config.SharedFeatures=SharedFeatureSettings.Defaults();
        config.SharedChat=new(){Bindings=[new(){Backend=0,Key="Ctrl+Alt+Shift+F12",Text="never sent",Enabled=true}]};
        var model=new MainViewModel(new NoVpn(),new MemoryConfig(config),new NoGame(local),new Quiet(),local);Pump(model.Initialization);
        using var owner=new HwndSource(new HwndSourceParameters("Late owner fixture"){Width=1,Height=1,WindowStyle=0});
        using var keys=new ChatHotkeys(owner.Handle,_=>throw new InvalidOperationException("Input must not be sent"),0x7800);
        using var page=new ChatPage{Model=model};Set(page,"_hotkeys",keys);Invoke(page,"LoadSettings",model.SharedChat);Invoke(page,"ApplySavedHotkeys");
        check(Active(keys)==1,"chat registers before a game starts");
        DirectoryInfo? repo=new(AppContext.BaseDirectory);while(repo!=null&&!File.Exists(Path.Combine(repo.FullName,"test.ps1")))repo=repo.Parent;
        string exe=Path.Combine(other,"war3.exe"),ready=Path.Combine(other,"ready.txt");File.Copy(Path.Combine(repo!.FullName,"artifacts/tests/game-window-controls/GameWindowControlsTests.exe"),exe);
        using var child=new Process{StartInfo=new(exe){UseShellExecute=false,CreateNoWindow=true}};
        child.StartInfo.ArgumentList.Add("--input-owner-server");child.StartInfo.ArgumentList.Add(ready);
        try {
            child.Start();var watch=Stopwatch.StartNew();while(!File.Exists(ready)&&!child.HasExited&&watch.ElapsedMilliseconds<10000)Thread.Sleep(10);
            if(!File.Exists(ready))throw new TimeoutException("Hidden native fixture did not start");
            PumpUntil(()=>Active(keys)==0);check(Active(keys)==0,"chat unregisters when a later game reserves its global key");keys.Clear();
            child.Kill();child.WaitForExit(5000);
            var fontConfig=ConfigurationJson.Snapshot(config);fontConfig.SharedChat!.Bindings.Clear();
            var fontModel=new MainViewModel(new NoVpn(),new MemoryConfig(fontConfig),new NoGame(local),new Quiet(),local);Pump(fontModel.Initialization);
            using var fontKeys=new ChatHotkeys(owner.Handle,_=>throw new InvalidOperationException("Input must not be sent"),0x7900);
            using var font=new FontFixPage{Model=fontModel};Set(font,"_service",new FontFixService(new NoWindow()));Set(font,"_hotkeys",fontKeys);
            Invoke(font,"Activate",new FontFixSettings{FixKeyText="Ctrl+Alt+Shift+F12",ShowKeyText="",UseTimer=false});
            check(Active(fontKeys)==1,"font registers before a game starts");
            child.StartInfo.ArgumentList[1]=Path.Combine(other,"ready-second.txt");child.Start();watch.Restart();
            while(!File.Exists(child.StartInfo.ArgumentList[1])&&!child.HasExited&&watch.ElapsedMilliseconds<10000)Thread.Sleep(10);
            if(!File.Exists(child.StartInfo.ArgumentList[1]))throw new TimeoutException("Second hidden fixture did not start");
            PumpUntil(()=>Active(fontKeys)==0);check(Active(fontKeys)==0,"font unregisters when a later game reserves its global key");
            var target=WfeGraphicsRefresh.Enumerate().Single(t=>t.ProcessId==(uint)child.Id);
            SendMessageW(target.Window,0x8000+180,1,0);PumpUntil(()=>Active(fontKeys)==1);
            check(Active(fontKeys)==1,"font resumes when the same live game releases its chord");
            SendMessageW(target.Window,0x8000+180,0,0);PumpUntil(()=>Active(fontKeys)==0);
            check(Active(fontKeys)==0,"font suspends when the same live game reserves its chord again");
            child.Kill();child.WaitForExit(5000);PumpUntil(()=>Active(fontKeys)==1);
            check(Active(fontKeys)==1,"ownership-suspended font hotkeys resume after the game closes");fontKeys.Clear();
            Invoke(page,"ApplySavedHotkeys");check(Active(keys)==1,"chat can be explicitly activated after native ownership is released");
            keys.Clear();Pump(Task.Delay(1500));check(Active(keys)==0,"manual pause never resurrects hotkeys during ownership monitoring");
            var completion=new TaskCompletionSource<string?[]>();bool queried=false;int notifications=0;
            keys.WatchOwnership(_=>{queried=true;return completion.Task;},_=>++notifications);
            keys.Apply([new(){Key="Ctrl+Alt+Shift+F10",Enabled=true,Text="immutable"}]);Pump(Task.Delay(650));
            check(queried,"ownership monitoring runs asynchronously for registered keys");keys.Clear();completion.SetResult([null]);Pump(Task.Delay(650));
            check(Active(keys)==0&&notifications==0,"a late ownership result cannot reactivate manually cleared keys");
        } finally {if(child.Id!=0&&!child.HasExited){child.Kill();child.WaitForExit(5000);}}
    }
    static void MapDraft(string fixture,Action<bool,string> check)
    {
        string local=Path.Combine(fixture,"source.j"),map=Path.Combine(fixture,"own.mpq");
        const string a="function main takes nothing returns nothing\n// A\nendfunction\n",b="function main takes nothing returns nothing\n// B\nendfunction\n";
        File.WriteAllText(local,a,new UTF8Encoding(false));MapArchiveEditor.CreateArchive(map,files:[(local,"war3map.j")]);
        using var page=new MapEditorPage();Pump(page.OpenArchiveAsync(map));Pump((Task)Invoke(page,"LoadTextAsync","war3map.j",0u)!);
        var editor=(MapArchiveEditor)typeof(MapEditorPage).GetField("_editor",Hidden)!.GetValue(page)!;
        ((CheckBox)page.FindName("readOnlyBox")).IsChecked=false;
        File.WriteAllText(local,b,new UTF8Encoding(false));Action<MapArchiveEditor> replace=e=>e.AddFiles([(local,"war3map.j")]);
        Pump((Task)Invoke(page,"EditAsync","Replace own resource",replace)!);
        check(Encoding.UTF8.GetString(editor.ReadEntry("war3map.j"))==b,"resource replacement writes B");
        check(((TextBox)page.FindName("textEditor")).Text==b,"clean text preview reloads the newly replaced resource");
        Invoke(page,"SaveText_Click",null,new System.Windows.RoutedEventArgs());PumpUntil(()=>!page.IsBusy);
        check(Encoding.UTF8.GetString(editor.ReadEntry("war3map.j"))==b,"saving a refreshed preview retains replacement B");
        var text=(TextBox)page.FindName("textEditor");text.Text=a+"// unsaved draft\n";string draft=text.Text;
        File.WriteAllText(local,a,new UTF8Encoding(false));Pump((Task)Invoke(page,"EditAsync","Replace dirty resource",replace)!);
        check(text.Text==draft,"replacing a resource preserves the unsaved text draft");
        bool rejected=false;try{Pump(page.SaveTextAsync());}catch(IOException){rejected=true;}
        check(rejected&&Encoding.UTF8.GetString(editor.ReadEntry("war3map.j"))==a&&text.Text==draft,"stale dirty draft cannot overwrite a newly replaced resource");
        byte[] expected=editor.ReadEntry("war3map.j");editor.WriteEntry("unrelated.txt",[1,2,3]);
        editor.WriteEntryIfUnchanged("war3map.j",Encoding.UTF8.GetBytes(b),expected);
        check(Encoding.UTF8.GetString(editor.ReadEntry("war3map.j"))==b,"unrelated resource edits do not invalidate an anchored script");
        bool raced=false;try{editor.WriteEntryIfUnchanged("war3map.j",Encoding.UTF8.GetBytes(a),expected);}catch(IOException){raced=true;}
        check(raced&&Encoding.UTF8.GetString(editor.ReadEntry("war3map.j"))==b,"service guard rejects edits occurring after preview refresh");
        editor.DeleteEntries(editor.GetEntries().Where(e=>e.Name=="war3map.j"));
        bool deleted=false;try{editor.WriteEntryIfUnchanged("war3map.j",expected,Encoding.UTF8.GetBytes(b));}catch(IOException){deleted=true;}
        check(deleted&&!editor.GetEntries().Any(e=>e.Name=="war3map.j"),"saving a deleted source cannot silently recreate it");
        const uint locale=0x404;byte[] localized=[0xEF,0xBB,0xBF,65];
        editor.WriteEntry("locale.txt",[66]);editor.WriteEntry("locale.txt",localized,locale);
        editor.WriteEntryIfUnchanged("locale.txt",localized,localized,locale);
        check(editor.ReadEntry("locale.txt",locale).SequenceEqual(localized)&&editor.ReadEntry("locale.txt").SequenceEqual(new byte[]{66}),"versioned saving retains BOM bytes and the exact MPQ locale");
        editor.DeleteEntries(editor.GetEntries().Where(e=>e.Name=="locale.txt"&&e.Locale==locale));
        bool fallback=false;try{editor.WriteEntryIfUnchanged("locale.txt",localized,localized,locale);}catch(IOException){fallback=true;}
        check(fallback,"deleted localized resources cannot fall through to the neutral resource");
        string unusual=Path.Combine(fixture,"unusual-names.mpq");
        MapArchiveNative.Check(MapArchiveNative.Create(unusual,0,1024,4096,out var handle));
        using(handle){MapArchiveNative.Check(MapArchiveNative.Write(handle,"..\\unrelated.txt",0,local,0));MapArchiveNative.Check(MapArchiveNative.Write(handle,"war3map.j",0,local,0));MapArchiveNative.Check(MapArchiveNative.Flush(handle));}
        using var unusualEditor=new MapArchiveEditor(unusual){ReadOnly=false};byte[] unusualSource=unusualEditor.ReadEntry("war3map.j");
        unusualEditor.WriteEntryIfUnchanged("war3map.j",unusualSource,unusualSource);
        check(unusualEditor.ReadEntryVersion("war3map.j",0)!.SequenceEqual(unusualSource),"unrelated unusual archive names cannot break script version comparison");
    }
    static void HotkeyLifecycleFollowup(string fixture,Action<bool,string> check)
    {
        string root=Path.Combine(fixture,"hotkey-lifecycle-followup");Directory.CreateDirectory(root);
        var fontConfig=ConfigValidator.GetDefaultConfig();fontConfig.Name="FontPauseFixture";fontConfig.Cheat=false;fontConfig.Inv=false;fontConfig.Skill=false;
        fontConfig.SharedFeatures=SharedFeatureSettings.Defaults();fontConfig.SharedChat=new();
        var fontModel=new MainViewModel(new NoVpn(),new MemoryConfig(fontConfig),new NoGame(root),new Quiet(),root);Pump(fontModel.Initialization);
        using var owner=new HwndSource(new HwndSourceParameters("Hotkey lifecycle followup"){Width=1,Height=1,WindowStyle=0});
        using var fontKeys=new ChatHotkeys(owner.Handle,_=>throw new InvalidOperationException("Input must not be sent"),0x7A00);
        using var fontPage=new FontFixPage{Model=fontModel};Set(fontPage,"_service",new FontFixService(new NoWindow()));Set(fontPage,"_hotkeys",fontKeys);
        var savedFont=new FontFixSettings{FixKeyText="Ctrl+Alt+Shift+F12",ShowKeyText="",UseTimer=false};Set(fontPage,"_settings",savedFont.Snapshot());
        Invoke(fontPage,"Activate",savedFont);
        fontModel.SharedSettingsSaved+=(Action)Delegate.CreateDelegate(typeof(Action),fontPage,typeof(FontFixPage).GetMethod("SharedSettingsChanged",Hidden)!);
        check(Active(fontKeys)==1,"font hotkeys start active before editing");
        Invoke(fontPage,"BeginKeyEdit",null,null);
        ((FontFixSettings)Field(fontPage,"_settings")).FixKeyText="Ctrl+Alt+Shift+F11";
        fontModel.Common.Settings.FpsLimit=241;Pump(fontModel.SaveSharedSettingsAsync());Pump(Task.Delay(650));
        check(Active(fontKeys)==0&&((FontFixSettings)Field(fontPage,"_settings")).FixKeyText=="Ctrl+Alt+Shift+F11",
            "unrelated shared save keeps edit-paused font hotkeys paused and preserves the unsaved draft chord");
        Invoke(fontPage,"StopRuntime");fontKeys.Clear();

        var chatConfig=ConfigValidator.GetDefaultConfig();chatConfig.Name="ChatPauseFixture";chatConfig.Cheat=false;chatConfig.Inv=false;chatConfig.Skill=false;
        chatConfig.SharedFeatures=SharedFeatureSettings.Defaults();
        chatConfig.SharedChat=new(){Bindings=[new(){Backend=0,Key="Ctrl+Alt+Shift+F12",Text="never sent",Enabled=true}]};
        var chatModel=new MainViewModel(new NoVpn(),new MemoryConfig(chatConfig),new NoGame(root),new Quiet(),root);Pump(chatModel.Initialization);
        using var chatKeys=new ChatHotkeys(owner.Handle,_=>throw new InvalidOperationException("Input must not be sent"),0x7B00);
        using var chatPage=new ChatPage{Model=chatModel};Set(chatPage,"_hotkeys",chatKeys);Invoke(chatPage,"LoadSettings",chatModel.SharedChat);Invoke(chatPage,"ApplySavedHotkeys");
        chatModel.SharedSettingsSaved+=(Action)Delegate.CreateDelegate(typeof(Action),chatPage,typeof(ChatPage).GetMethod("ApplySavedHotkeys",Hidden)!);
        check(Active(chatKeys)==1,"chat hotkeys start active before manual pause");
        Invoke(chatPage,"Pause_Click",null,null);
        chatModel.Common.Settings.FpsLimit=242;Pump(chatModel.SaveSharedSettingsAsync());Pump(Task.Delay(650));
        check(Active(chatKeys)==0,"unrelated shared save keeps manually paused chat hotkeys paused");
        Invoke(chatPage,"Apply_Click",null,null);
        check(Active(chatKeys)==1,"explicit chat apply reactivates manually paused hotkeys");
        Invoke(chatPage,"BeginKeyEdit",null,null);
        chatModel.Common.Settings.FpsLimit=243;Pump(chatModel.SaveSharedSettingsAsync());Pump(Task.Delay(650));
        check(Active(chatKeys)==0,"unrelated shared save keeps edit-paused chat hotkeys paused");
        Invoke(chatPage,"Apply_Click",null,null);
        check(Active(chatKeys)==1,"explicit chat apply reactivates edit-paused hotkeys");

        string otherGame=Path.Combine(root,"other-game");Directory.CreateDirectory(otherGame);
        DirectoryInfo? repo=new(AppContext.BaseDirectory);while(repo!=null&&!File.Exists(Path.Combine(repo.FullName,"test.ps1")))repo=repo.Parent;
        string exe=Path.Combine(otherGame,"war3.exe"),ready=Path.Combine(otherGame,"ready.txt");
        File.Copy(Path.Combine(repo!.FullName,"artifacts/tests/game-window-controls/GameWindowControlsTests.exe"),exe);
        using var child=new Process{StartInfo=new(exe){UseShellExecute=false,CreateNoWindow=true}};
        child.StartInfo.ArgumentList.Add("--input-owner-server");child.StartInfo.ArgumentList.Add(ready);
        try {
            child.Start();var watch=Stopwatch.StartNew();while(!File.Exists(ready)&&!child.HasExited&&watch.ElapsedMilliseconds<10000)Thread.Sleep(10);
            if(!File.Exists(ready))throw new TimeoutException("Hidden ownership fixture did not start");
            var target=WfeGraphicsRefresh.Enumerate().Single(t=>t.ProcessId==(uint)child.Id);
            PumpUntil(()=>Active(chatKeys)==0);
            check(Active(chatKeys)==0&&Desired(chatKeys)==1,
                "ownership conflict suspends chat hotkeys while keeping desired bindings");
            chatModel.Common.Settings.FpsLimit=244;Pump(chatModel.SaveSharedSettingsAsync());Pump(Task.Delay(800));
            check(Active(chatKeys)==0&&Desired(chatKeys)==1,
                "unrelated shared save during ownership suspension retains desired chat hotkeys");
            SendMessageW(target.Window,0x8000+180,1,0);PumpUntil(()=>Active(chatKeys)==1);
            check(Active(chatKeys)==1,
                "ownership-suspended chat hotkeys automatically resume after an unrelated save once the game releases the key");
            Invoke(chatPage,"Pause_Click",null,null);chatKeys.Clear();

            Invoke(fontPage,"Activate",savedFont.Snapshot());
            SendMessageW(target.Window,0x8000+180,0,0);
            PumpUntil(()=>Active(fontKeys)==0);
            check(Active(fontKeys)==0&&Desired(fontKeys)==1,
                "ownership conflict suspends font hotkeys while keeping desired bindings");
            fontModel.Common.Settings.FpsLimit=244;Pump(fontModel.SaveSharedSettingsAsync());Pump(Task.Delay(800));
            check(Active(fontKeys)==0&&Desired(fontKeys)==1,
                "unrelated shared save during ownership suspension retains desired font hotkeys");
            SendMessageW(target.Window,0x8000+180,1,0);PumpUntil(()=>Active(fontKeys)==1);
            check(Active(fontKeys)==1,
                "ownership-suspended font hotkeys automatically resume after an unrelated save once the game releases the key");
        } finally {if(child.Id!=0&&!child.HasExited){child.Kill();child.WaitForExit(5000);}}
    }
    static void MapRefreshFollowup(string fixture,Action<bool,string> check)
    {
        string root=Path.Combine(fixture,"map-refresh-followup");Directory.CreateDirectory(root);
        foreach(string kind in new[]{"large-text","binary"}) {
            string local=Path.Combine(root,kind+".txt"),map=Path.Combine(root,kind+".mpq");
            File.WriteAllText(local,"original text",new UTF8Encoding(false));
            MapArchiveEditor.CreateArchive(map,files:[(local,"asset.txt")]);
            using var page=new MapEditorPage();Pump(page.OpenArchiveAsync(map));Pump((Task)Invoke(page,"LoadTextAsync","asset.txt",0u)!);
            ((CheckBox)page.FindName("readOnlyBox")).IsChecked=false;
            var editor=(MapArchiveEditor)Field(page,"_editor");
            byte[] replacement=kind=="binary"?[65,0,66]:Enumerable.Repeat((byte)65,16*1024*1024+1).ToArray();
            File.WriteAllBytes(local,replacement);
            editor.AddFiles([(local,"asset.txt")]);
            Exception? refreshError=null;try{Pump((Task)Invoke(page,"RefreshAsync")!);}catch(Exception e){refreshError=e;}
            check(refreshError==null&&editor.ReadEntry("asset.txt").SequenceEqual(replacement)&&editor.LastBackup!=null,
                kind+" replacement refreshes without false failure after replacing a clean previewed resource");
            editor.WriteEntry("unrelated.txt",[1,2,3]);
            Exception? laterError=null;try{Pump((Task)Invoke(page,"RefreshAsync")!);}catch(Exception e){laterError=e;}
            check(laterError==null&&page.Entries.Any(e=>e.Name=="unrelated.txt"),
                kind+" replacement does not poison subsequent unrelated archive refreshes");

            string dirtyMap=Path.Combine(root,kind+"-dirty.mpq");
            File.WriteAllText(local,"original dirty base",new UTF8Encoding(false));
            MapArchiveEditor.CreateArchive(dirtyMap,files:[(local,"asset.txt")]);
            using var dirtyPage=new MapEditorPage();Pump(dirtyPage.OpenArchiveAsync(dirtyMap));Pump((Task)Invoke(dirtyPage,"LoadTextAsync","asset.txt",0u)!);
            ((CheckBox)dirtyPage.FindName("readOnlyBox")).IsChecked=false;
            var dirtyBox=(TextBox)dirtyPage.FindName("textEditor");dirtyBox.Text="unsaved user draft";
            var dirtyEditor=(MapArchiveEditor)Field(dirtyPage,"_editor");
            File.WriteAllBytes(local,replacement);dirtyEditor.AddFiles([(local,"asset.txt")]);
            Exception? dirtyRefreshError=null;try{Pump((Task)Invoke(dirtyPage,"RefreshAsync")!);}catch(Exception e){dirtyRefreshError=e;}
            check(dirtyRefreshError==null&&dirtyBox.Text=="unsaved user draft",
                kind+" replacement preserves unsaved text draft without failing archive refresh");
            bool saveRejected=false;try{Pump(dirtyPage.SaveTextAsync());}catch(IOException){saveRejected=true;}catch(Exception){saveRejected=false;}
            check(saveRejected&&dirtyEditor.ReadEntry("asset.txt").SequenceEqual(replacement),
                kind+" replacement still blocks stale text draft from overwriting the replaced resource");
        }
        string localeMap=Path.Combine(root,"locale-selection.mpq"),localeFile=Path.Combine(root,"locale.txt");
        File.WriteAllText(localeFile,"neutral",new UTF8Encoding(false));
        MapArchiveEditor.CreateArchive(localeMap,files:[(localeFile,"same.txt"),(localeFile,"other.txt")]);
        using(var seed=new MapArchiveEditor(localeMap){ReadOnly=false})seed.WriteEntry("same.txt",Encoding.UTF8.GetBytes("traditional"),0x404);
        using(var localePage=new MapEditorPage()) {
            Pump(localePage.OpenArchiveAsync(localeMap));
            var grid=(DataGrid)localePage.FindName("filesGrid");
            grid.SelectedItem=localePage.Entries.Single(e=>e.Locale==0x404&&e.Name=="same.txt");
            Pump((Task)Invoke(localePage,"RefreshAsync")!);
            var selected=grid.SelectedItem as MapArchiveEntry;
            check(selected is { Name: "same.txt", Locale: 0x404 },"archive refresh preserves the selected localized entry identity");
            ((CheckBox)localePage.FindName("readOnlyBox")).IsChecked=false;
            var editor=(MapArchiveEditor)Field(localePage,"_editor");
            File.WriteAllText(localeFile,"replacement",new UTF8Encoding(false));
            if(selected!=null)editor.AddFiles([(localeFile,selected.Name)],false,selected.Locale);
            check(Encoding.UTF8.GetString(editor.ReadEntry("same.txt"))=="neutral"&&
                Encoding.UTF8.GetString(editor.ReadEntry("same.txt",0x404))=="replacement",
                "post-refresh replacement operates on the localized entry rather than neutral");
            grid.SelectedItems.Clear();
            grid.SelectedItems.Add(localePage.Entries.Single(e=>e.Locale==0x404&&e.Name=="same.txt"));
            grid.SelectedItems.Add(localePage.Entries.Single(e=>e.Locale==0&&e.Name=="other.txt"));
            Pump((Task)Invoke(localePage,"RefreshAsync")!);
            var multi=grid.SelectedItems.Cast<MapArchiveEntry>().Select(e=>(e.Name,e.Locale)).ToArray();
            check(multi.Length==2&&multi.Contains(("same.txt",0x404u))&&multi.Contains(("other.txt",0u)),
                "archive refresh preserves multi-selection with exact name and locale identities");
            grid.SelectedItems.Clear();
            grid.SelectedItem=localePage.Entries.Single(e=>e.Locale==0x404&&e.Name=="same.txt");
            editor.DeleteEntries([localePage.Entries.Single(e=>e.Locale==0x404&&e.Name=="same.txt")]);
            Pump((Task)Invoke(localePage,"RefreshAsync")!);
            check(grid.SelectedItem==null,"deleting a localized entry clears selection instead of falling back to neutral");
        }
    }
    static void Round4Improvements(string fixture,Action<bool,string> check)
    {
        string root=Path.Combine(fixture,"round4");Directory.CreateDirectory(root);
        var config=ConfigValidator.GetDefaultConfig();
        var model=new MainViewModel(new NoVpn(),new MemoryConfig(config),new NoGame(root),new Quiet(),root);
        Pump(model.Initialization);

        // 1. ArgbColorBoxBehavior & fullscreenCustomKeyBox HotkeyBoxBehavior
        var wfePage=new WfeSettingsPage{DataContext=model};
        var manaColorBox=(TextBox)wfePage.FindName("ManaTextColorBox");
        manaColorBox.DataContext=model;
        check(ArgbColorBoxBehavior.GetIsEnabled(manaColorBox)&&ArgbColorBoxBehavior.Presets.Count>=10,
            "WfeSettingsPage color boxes enable ArgbColorBoxBehavior with Warcraft III color presets");
        ArgbColorBoxBehavior.ApplyPreset(manaColorBox,"FFFFCC00");
        var swatch=ArgbColorBoxBehavior.GetSwatchColor(manaColorBox);
        check(manaColorBox.Text=="FFFFCC00"&&model.Wfe.ManaTextColor=="FFFFCC00"&&swatch is { A: 0xFF, R: 0xFF, G: 0xCC, B: 0x00 },
            "ArgbColorBoxBehavior preset updates TextBox, ViewModel binding, and live swatch color");
        var fsPage=new GameFeatureSettingsPage(GameFeature.Fullscreen){DataContext=model};
        var fsCustomKeyBox=(TextBox)fsPage.FindName("fullscreenCustomKeyBox");
        check(HotkeyBoxBehavior.GetMode(fsCustomKeyBox)==HotkeyCaptureMode.Full,
            "GameFeatureSettingsPage fullscreenCustomKeyBox enables HotkeyBoxBehavior.Full");

        // 2. MapEditorPage & MapManager .sebak restore and launch button
        string mapPath=Path.Combine(root,"test_restore.w3x"),assetPath=Path.Combine(root,"init.txt");
        File.WriteAllText(assetPath,"v1-original",new UTF8Encoding(false));
        MapArchiveEditor.CreateArchive(mapPath,files:[(assetPath,"war3map.j")]);
        using(var editorPage=new MapEditorPage())
        {
            Pump(editorPage.OpenArchiveAsync(mapPath));
            var restoreBtn=(Button)editorPage.FindName("restoreBackupButton");
            check(!restoreBtn.IsEnabled,"restoreBackupButton starts disabled before any .sebak exists");
            ((CheckBox)editorPage.FindName("readOnlyBox")).IsChecked=false;
            var ed=(MapArchiveEditor)Field(editorPage,"_editor");
            ed.WriteEntry("war3map.j",Encoding.UTF8.GetBytes("v2-modified"));
            Pump((Task)Invoke(editorPage,"RefreshAsync")!);
            check(restoreBtn.IsEnabled&&Encoding.UTF8.GetString(ed.ReadEntry("war3map.j"))=="v2-modified",
                "editing map enables restoreBackupButton once .sebak backup is created");
            bool restored= false;
            var restoreTask=editorPage.RestoreBackupAsync(confirm:false);Pump(restoreTask);restored=restoreTask.Result;
            check(restored&&Encoding.UTF8.GetString(ed.ReadEntry("war3map.j"))=="v1-original",
                "MapEditorPage.RestoreBackupAsync rolls back archive content from .sebak");
        }
        using(var directEditor=new MapArchiveEditor(mapPath){ReadOnly=false})
            directEditor.WriteEntry("war3map.j",Encoding.UTF8.GetBytes("v3-modified"));
        var mapManager=new MapManager();
        check(mapManager.FindName("launchMapButton") is Button,"MapManager exposes launchMapButton in toolbar");
        var mapVm=new MapManagerViewModel(new Quiet(),new NoGame(root));
        Pump(mapVm.Initialization);
        var mapItem=new MapInfoViewModel{FileName="test_restore.w3x",FilePath=mapPath};
        var vmRestoreTask=mapVm.RestoreMapBackupAsync(mapItem,confirm:false);Pump(vmRestoreTask);
        using(var checkEditor=new MapArchiveEditor(mapPath))
            check(vmRestoreTask.Result&&Encoding.UTF8.GetString(checkEditor.ReadEntry("war3map.j"))=="v1-original",
                "MapManagerViewModel.RestoreMapBackupAsync restores map from .sebak");

        // 3. Replay summary & GameOptimizationPage
        var optPage=new GameOptimizationPage{DataContext=model};
        var replayStatus=(TextBlock)optPage.FindName("replayStatusText");
        check(optPage.FindName("openReplayFolderButton") is Button&&replayStatus.Text.Contains("尚無"),
            "GameOptimizationPage displays replay folder button and empty replay status initially");
        string whReplayDir=Path.Combine(root,"Replay","WHReplay");Directory.CreateDirectory(whReplayDir);
        File.WriteAllText(Path.Combine(root,"Replay","LastReplay.w3g"),"r1");
        File.WriteAllText(Path.Combine(whReplayDir,"2026_11_06.w3g"),"r2");
        var summary=model.GetReplaySummary();
        check(summary.TotalCount==2&&summary.ArchivedCount==1&&model.GetReplaySummaryText().Contains("共 2 個錄像檔"),
            "MainViewModel.GetReplaySummary counts total and WHReplay archived replays accurately");

        // 4. Scenario presets preserve inner settings
        model.Wfe.HealthBarHeight=0.025;
        model.Hotkeys.Slot1="Z";
        model.ApplyScenarioPreset(FeatureScenarioPreset.SoloFull);
        check(model.CheatEnabled&&model.MapHackEnabled&&model.PlatformLocalValuesEnabled&&model.ShowTradeEnabled,
            "SoloFull preset enables all solo RPG and helper master switches");
        model.ApplyScenarioPreset(FeatureScenarioPreset.PureCompatible);
        check(!model.CheatEnabled&&!model.MapHackEnabled&&!model.InvEnabled&&!model.SkillEnabled&&model.FullScreenSwitcherEnabled&&model.MemoryOptimizationEnabled&&model.LimitAppPermissionsEnabled,
            "PureCompatible preset disables gameplay hooks while keeping stability/window switches");
        model.ApplyScenarioPreset(FeatureScenarioPreset.Recommended);
        check(model.CheatEnabled&&model.InvEnabled&&model.SkillEnabled&&model.ShowUnitInfoEnabled&&!model.MapHackEnabled&&!model.PlatformLocalValuesEnabled&&model.Wfe.HealthBarHeight==0.025&&model.Hotkeys.Slot1=="Z",
            "Recommended preset configures daily helper switches while preserving inner WFE and Hotkey settings");

        // 5. Round 5: MapEditorPage direct launch + JASS search & go-to-line
        using(var editorPage=new MapEditorPage())
        {
            string? launchedPath=null;
            editorPage.LaunchMapRequested+=p=>launchedPath=p;
            Pump(editorPage.OpenArchiveAsync(mapPath));
            var launchBtn=(Button)editorPage.FindName("launchEditorMapButton");
            check(launchBtn.IsEnabled&&editorPage.LaunchCurrentMap(checkDirty:false)&&launchedPath==Path.GetFullPath(mapPath),
                "MapEditorPage launchEditorMapButton enables for playable map and raises LaunchMapRequested");
            var textBox=(TextBox)editorPage.FindName("textEditor");
            textBox.Text="function InitTrig_One takes nothing returns nothing\n    call DisplayTextToPlayer(Player(0), 0, 0, \"Hello\")\nendfunction\nfunction InitTrig_Two takes nothing returns nothing\nendfunction";
            int firstHit=editorPage.FindInTextEditor("InitTrig_",forward:true);
            int secondHit=editorPage.FindInTextEditor("InitTrig_",forward:true);
            int wrapHit=editorPage.FindInTextEditor("InitTrig_",forward:true);
            int prevHit=editorPage.FindInTextEditor("InitTrig_",forward:false);
            check(firstHit>=0&&secondHit>firstHit&&wrapHit==firstHit&&prevHit==secondHit,
                "MapEditorPage.FindInTextEditor supports forward, wrap-around, and reverse search");
            int line2Offset=editorPage.GoToLineInTextEditor(2);
            check(line2Offset>0&&textBox.SelectedText.Contains("DisplayTextToPlayer"),
                "MapEditorPage.GoToLineInTextEditor jumps to target line and selects line content");
        }

        // 6. Round 5: PlayLatestReplay & GetLatestReplayPath
        string? playedReplay=null;
        optPage.PlayReplayRequested+=p=>playedReplay=p;
        optPage.RefreshCommon();
        var playReplayBtn=(Button)optPage.FindName("playLatestReplayButton");
        check(playReplayBtn.IsEnabled&&optPage.PlayLatestReplay()&&!string.IsNullOrEmpty(playedReplay)&&File.Exists(playedReplay),
            "GameOptimizationPage enables playLatestReplayButton and raises PlayReplayRequested with newest replay");

        // 7. Round 5: ChatPage unit variable chips & mouse/numpad key capture
        using(var chatPage=new ChatPage{Model=model})
        {
            var chatState=new SharedChatSettings();
            var unitBinding=new SharedChatBinding{Backend=2,Name="單位資訊",Key="Alt+E",Text="HP: "};
            chatState.Bindings.Add(unitBinding);
            chatPage.LoadSettings(chatState);
            chatPage.InsertVariableToken("{life}/{maxlife}");
            check(unitBinding.Text=="HP: {life}/{maxlife}",
                "ChatPage.InsertVariableToken appends selected placeholder token to unit template binding");
        }

        // 8. Round 5: Quick Settings Search & ModsViewer category filter
        var fpsMatches=MainWindow.SearchNavigationTargets("FPS");
        var camMatches=MainWindow.SearchNavigationTargets("鏡頭");
        var vipMatches=MainWindow.SearchNavigationTargets("VIP");
        check(fpsMatches.Any(m=>m.TargetKey=="Optimization")&&camMatches.Any(m=>m.TargetKey=="Camera")&&vipMatches.Any(m=>m.TargetKey=="Platform"),
            "MainWindow.SearchNavigationTargets resolves FPS, Camera, and VIP keywords to target pages");
        var enabledMod=new ModsViewer.FileItem{OriginalName="A.mix",Folder="Extensions",IsDisabled=false};
        var disabledMod=new ModsViewer.FileItem{OriginalName="B.dll",Folder="Mods",IsDisabled=true};
        check(ModsViewer.MatchesCategoryFilter(enabledMod,1)&&!ModsViewer.MatchesCategoryFilter(disabledMod,1)&&
              ModsViewer.MatchesCategoryFilter(disabledMod,2)&&ModsViewer.MatchesCategoryFilter(disabledMod,4)&&
              ModsViewer.MatchesCategoryFilter(enabledMod,5),
            "ModsViewer.MatchesCategoryFilter filters by enabled/disabled status and folder category");

        // 9. Round 6: Camera distance presets & Hotkey / CommandHotkeyEditor quick presets
        var camPage=new CameraSettingsPage{DataContext=model};
        check(camPage.ApplyDistancePreset(2400)&&model.Wfe.CameraModifiable&&model.Wfe.CameraDefaultDistance==2400&&model.Wfe.CameraFarZ>=7200,
            "CameraSettingsPage.ApplyDistancePreset enables CameraModifiable, sets distance, and scales FarZ");

        var hkPage=new HotkeySettingsPage{DataContext=model};
        check(hkPage.ApplyInventoryPreset("T","Y","G","H","B","N")&&model.Hotkeys.Slot1=="T"&&model.Hotkeys.Slot6=="N",
            "HotkeySettingsPage.ApplyInventoryPreset updates all 6 inventory slots");
        var cmdEditor=new CommandHotkeyEditor{DataContext=model};
        check(cmdEditor.ApplyAbilityQwerPreset()&&model.Wfe.CommandBindings[8].Key=="Q"&&model.Wfe.CommandBindings[11].Key=="R"&&model.Wfe.CommandBindings[4].Key=="D"&&model.Wfe.CommandBindings[5].Key=="F",
            "CommandHotkeyEditor.ApplyAbilityQwerPreset configures QWER+DF hero ability layout");
        check(cmdEditor.SetAbilitySmartCastAll(true)&&model.Wfe.CommandBindings.Take(12).All(b=>b.SmartCast)&&
              cmdEditor.SetItemSmartCastAll(true)&&model.Wfe.CommandBindings.Skip(12).Take(6).All(b=>b.SmartCast)&&
              cmdEditor.SetAbilitySmartCastAll(false)&&model.Wfe.CommandBindings.Take(12).All(b=>!b.SmartCast),
            "CommandHotkeyEditor.SetAbilitySmartCastAll and SetItemSmartCastAll batch-toggle smart-cast flags");

        // 10. Round 6: MapManager category filter, WfeSettingsPage section jump & INI export, Installer backup count
        var dlMap=new MapInfoViewModel{FileName="dl.w3x",FilePath=Path.Combine(root,"Maps","Download","dl.w3x"),FileSizeBytes=10L*1024*1024};
        var backedUpMap=new MapInfoViewModel{FileName=" test-map.w3x",FilePath=mapPath,FileSizeBytes=2048};
        File.WriteAllBytes(mapPath+".sebak",[1,2,3]);
        check(MapManagerViewModel.MatchesCategoryFilter(dlMap,1)&&!MapManagerViewModel.MatchesCategoryFilter(backedUpMap,1)&&
              MapManagerViewModel.MatchesCategoryFilter(dlMap,2)&&!MapManagerViewModel.MatchesCategoryFilter(backedUpMap,2)&&
              MapManagerViewModel.MatchesCategoryFilter(backedUpMap,3)&&!MapManagerViewModel.MatchesCategoryFilter(dlMap,3),
            "MapManagerViewModel.MatchesCategoryFilter filters Download folder, >8MB maps, and .sebak backups");

        wfePage.DataContext=model;
        string exportedIni=Path.Combine(root,"exported-wfe.ini");
        model.Wfe.DamageTextSize=19;
        check(wfePage.JumpToSection("RangeAttackKeyBox")&&wfePage.ExportProfileToIni(exportedIni)&&File.Exists(exportedIni)&&
              WfeLegacyImport.ReadProfile(exportedIni).DamageTextSize==19,
            "WfeSettingsPage.JumpToSection locates section and ExportProfileToIni writes round-trippable WFE INI");

        string envNoBackup=war3apienvWPF.MainWindow.InspectGameEnvironment(root);
        Directory.CreateDirectory(Path.Combine(root,"Backups","Restore-20261106-01"));
        Directory.CreateDirectory(Path.Combine(root,"Backups","Restore-20261106-02"));
        string envWithBackup=war3apienvWPF.MainWindow.InspectGameEnvironment(root);
        var installerWin=new war3apienvWPF.MainWindow();
        installerWin.SetSelectedWarcraftPath(root);
        var openFolderBtn=(Button)installerWin.FindName("openGameFolderButton");
        check(envNoBackup.Contains("備份點：無")&&envWithBackup.Contains("備份點：2 個")&&openFolderBtn.IsEnabled,
            "Installer InspectGameEnvironment reports backup snapshot count and enables openGameFolderButton");
        installerWin.Close();

        // 11. Round 14: CameraDistanceMin clamp, QWER conflict clearing, timestamped .sebak discovery & theme deduplication expansion
        model.Wfe.CameraDistanceMin=2000;
        check(camPage.ApplyDistancePreset(1650)&&model.Wfe.CameraDistanceMin<=1650&&model.Wfe.ValidationError==null,
            "CameraSettingsPage.ApplyDistancePreset clamps CameraDistanceMin when preset distance is below previous minimum");
        model.Wfe.CommandBindings[0].Key="Q";
        model.Wfe.CommandBindings[12].Key="D";
        check(cmdEditor.ApplyAbilityQwerPreset()&&string.IsNullOrEmpty(model.Wfe.CommandBindings[0].Key)&&string.IsNullOrEmpty(model.Wfe.CommandBindings[12].Key)&&WfeCommandBinding.Validate(model.Wfe.CommandBindings)==null,
            "CommandHotkeyEditor.ApplyAbilityQwerPreset clears conflicting QWER+DF keys from other ability/inventory slots");
        string tsMap=Path.Combine(root,"ts-backup.w3x");
        File.WriteAllBytes(tsMap+".sebak.20261107-050000-abcdef",[1,2,3]);
        check(MapArchiveEditor.FindSebakBackupPath(tsMap)!=null&&MapManagerViewModel.MatchesCategoryFilter(new MapInfoViewModel{FileName="ts-backup.w3x",FilePath=tsMap},3),
            "MapArchiveEditor.FindSebakBackupPath and MapManagerViewModel discover timestamped .sebak.* backups");
        string themeSrc=Path.Combine(root,"theme-src"),themeDst=Path.Combine(root,"theme-dst");
        Directory.CreateDirectory(Path.Combine(themeSrc,"UI"));
        File.WriteAllBytes(Path.Combine(themeSrc,"UI","a.blp"),[9,8,7,6]);
        File.WriteAllText(Path.Combine(themeSrc,"duplicates.json"),"{\"UI/a.blp\":[\"UI/b.blp\"]}");
        Pump(war3apienvWPF.FileCopyService.CopyThemeDirectoryAsync(themeSrc,themeDst));
        check(File.Exists(Path.Combine(themeDst,"UI","a.blp"))&&File.Exists(Path.Combine(themeDst,"UI","b.blp"))&&!File.Exists(Path.Combine(themeDst,"duplicates.json"))&&File.ReadAllBytes(Path.Combine(themeDst,"UI","b.blp")).SequenceEqual(new byte[]{9,8,7,6}),
            "FileCopyService.CopyThemeDirectoryAsync expands deduplicated theme files from duplicates.json and excludes duplicates.json from target");

        // 12. Round 15: ValidateThemeManifest, BackupInstalledThemesAsync, CR-only MapScriptTools.Inject & GameAssist Defaults_Click ReloadSettingsKey reset
        string resRoot=Path.Combine(root,"res-root"),u1Theme=Path.Combine(resRoot,"u1");
        Directory.CreateDirectory(Path.Combine(u1Theme,"UI"));
        File.WriteAllBytes(Path.Combine(u1Theme,"UI","a.blp"),[9,8,7,6]);
        File.WriteAllText(Path.Combine(u1Theme,"duplicates.json"),"{\"UI/a.blp\":[\"UI/b.blp\"]}");
        war3apienvWPF.FileCopyService.ValidateThemeManifest(u1Theme);
        Pump(war3apienvWPF.FileCopyService.BackupInstalledThemesAsync(resRoot,themeDst));
        check(!File.Exists(Path.Combine(themeDst,"UI","a.blp"))&&!File.Exists(Path.Combine(themeDst,"UI","b.blp"))&&Directory.GetDirectories(Path.Combine(themeDst,"Backups"),"Theme-*").Length==1,
            "FileCopyService.ValidateThemeManifest validates duplicates.json and BackupInstalledThemesAsync backs up deduplicated theme files on u0 switch");
        string crInjected=MapScriptTools.Inject("function main takes nothing returns nothing\rlocal integer x=1\rendfunction\r","","","call DoNothing()");
        check(crInjected.Contains("local integer x=1\rcall DoNothing()\rendfunction",StringComparison.Ordinal),
            "MapScriptTools.Inject supports classic CR-only line endings in war3map.j");
        model.ReloadSettingsKey="Ctrl+Alt+R";
        Invoke(wfePage,"Defaults_Click",wfePage,new System.Windows.RoutedEventArgs());
        check(string.IsNullOrEmpty(model.ReloadSettingsKey),
            "WfeSettingsPage.Defaults_Click resets ReloadSettingsKey alongside Wfe settings");

        // 13. Round 16: Fullscreen Defaults_Click Wfe notification, InvEnabled/SkillEnabled hook flag sync, CSV formula injection protection & TSV newline/tab sanitization
        var fsPage16=new war3launcherWPF.GameFeatureSettingsPage(war3launcherWPF.GameFeature.Fullscreen){DataContext=model};
        model.Wfe.UtilityWindowModeKey="Ctrl+Alt+W";
        bool wfeNotified=false;
        model.PropertyChanged+=(_,e)=>{if(e.PropertyName==nameof(MainViewModel.Wfe))wfeNotified=true;};
        Invoke(fsPage16,"Defaults_Click",fsPage16,new System.Windows.RoutedEventArgs());
        check(wfeNotified&&string.IsNullOrEmpty(model.Wfe.UtilityWindowModeKey),
            "GameFeatureSettingsPage(Fullscreen).Defaults_Click resets Wfe.UtilityWindowModeKey and raises PropertyChanged(Wfe)");
        model.InvEnabled=true;model.SkillEnabled=true;
        check(war3launcherWPF.Utils.KeyboardHookManager.IsInventoryRemappingEnabled&&war3launcherWPF.Utils.KeyboardHookManager.IsSmartCastEnabled,
            "MainViewModel.InvEnabled and SkillEnabled setters synchronize KeyboardHookManager flags");
        model.InvEnabled=false;model.SkillEnabled=false;
        check(!war3launcherWPF.Utils.KeyboardHookManager.IsInventoryRemappingEnabled&&!war3launcherWPF.Utils.KeyboardHookManager.IsSmartCastEnabled,
            "MainViewModel.InvEnabled and SkillEnabled setters clear KeyboardHookManager flags when disabled");
        check(MapManagerViewModel.QuoteCsvField("=cmd|' /C calc'!A0") == "\"'=cmd|' /C calc'!A0\"" &&
              MapManagerViewModel.QuoteCsvField("Normal Map") == "\"Normal Map\"",
            "MapManagerViewModel.QuoteCsvField neutralizes spreadsheet formula injection prefixes (=, +, -, @)");
        string tsvRow=war3launcherWPF.MapEditorPage.FormatTsvRow(new war3launcherWPF.Services.MapObjectIdEntry("英雄","Hpal","Hpal","聖騎士\r\n進階","光之\t使者","",0u,""));
        check(tsvRow=="英雄\tHpal\t聖騎士 進階\t光之 使者"&&!tsvRow.Contains('\n')&&!tsvRow.Contains('\r'),
            "MapEditorPage.FormatTsvRow sanitizes embedded newlines and tabs in TSV exports");

        // 14. Round 17: Theme manifest root-file safety, FontFixSettings SafeDecodeKey, unattached HotkeyBoxBehavior & MPQ path separator normalization
        string r17ResRoot=Path.Combine(root,"r17-res"),r17Theme=Path.Combine(r17ResRoot,"u1"),r17Game=Path.Combine(root,"r17-game");
        Directory.CreateDirectory(Path.Combine(r17Theme,"UI"));
        Directory.CreateDirectory(r17Game);
        File.WriteAllBytes(Path.Combine(r17Theme,"UI","a.blp"),[1,2,3,4]);
        File.WriteAllText(Path.Combine(r17Game,"War3.exe"),"keep-exe");
        File.WriteAllText(Path.Combine(r17Theme,"duplicates.json"),"{\"UI/a.blp\":[\"War3.exe\"]}");
        bool rootTargetRejected=false;
        try { war3apienvWPF.FileCopyService.ValidateThemeManifest(r17Theme); }
        catch (InvalidDataException) { rootTargetRejected=true; }
        Pump(war3apienvWPF.FileCopyService.BackupInstalledThemesAsync(r17ResRoot,r17Game));
        check(rootTargetRejected && File.Exists(Path.Combine(r17Game,"War3.exe")),
            "FileCopyService.ValidateThemeManifest rejects root-level duplicate targets and BackupInstalledThemesAsync never moves root War3.exe");
        var badFont=new FontFixSettings{HotKey="2,0,0,D",ShowMe="9,9,9,Q"};
        bool badFontRejected=false;
        try { badFont.Validate(); } catch (InvalidDataException) { badFontRejected=true; }
        check(badFont.FixKeyText=="2,0,0,D" && badFont.ShowKeyText=="9,9,9,Q" && badFontRejected,
            "FontFixSettings FixKeyText/ShowKeyText safely return malformed strings for UI binding while Validate still rejects them");
        var unattachedBox=new TextBox();
        System.Windows.Data.BindingOperations.SetBinding(unattachedBox,TextBox.TextProperty,new System.Windows.Data.Binding("NonExistentProperty"));
        HotkeyBoxBehavior.SetMode(unattachedBox,HotkeyCaptureMode.Full);
        typeof(HotkeyBoxBehavior).GetMethod("SetBoxText",BindingFlags.Static|BindingFlags.NonPublic)!.Invoke(null,[unattachedBox,"F7"]);
        check(unattachedBox.Text=="F7",
            "HotkeyBoxBehavior.SetBoxText updates TextBox without throwing when BindingExpression is Unattached");

        // 15. BAML assembly closure & published single-file executable --verify-ui end-to-end verification
        foreach (var asm in new[]{typeof(war3launcherWPF.App).Assembly, typeof(war3apienvWPF.App).Assembly})
        {
            string resName = asm.GetName().Name + ".g.resources";
            using var stream = asm.GetManifestResourceStream(resName);
            check(stream != null, $"{resName} manifest resource stream exists");
            if (stream != null)
            {
                using var ms = new MemoryStream();
                stream.CopyTo(ms);
                string ascii = System.Text.Encoding.ASCII.GetString(ms.ToArray());
                check(!ascii.Contains("System.Windows.Controls.Ribbon", StringComparison.OrdinalIgnoreCase),
                    $"{resName} BAML header does not reference stripped System.Windows.Controls.Ribbon assembly");
            }
        }

        string repoRoot = Path.GetFullPath(Path.Combine(AppContext.BaseDirectory, "..", "..", "..", "..", ".."));
        {
            var bmpCfg = ConfigValidator.GetDefaultConfig();
            bmpCfg.Cheat = true;
            bmpCfg.Inv = true;
            bmpCfg.Hotkeys.Slot1 = "Z";
            bmpCfg.Wfe.SelfCastKey = "Alt";
            bmpCfg.Wfe.AutocastToggleKey = "Z";
            check(SharedHotkeyOwnership.Conflict(bmpCfg) != null,
                "SharedHotkeyOwnership detects cross-feature conflict when AutocastToggleKey collides with simple inventory slot");
            bmpCfg.Wfe.AutocastToggleKey = "X";
            check(SharedHotkeyOwnership.Conflict(bmpCfg) == null,
                "SharedHotkeyOwnership allows pure modifier SelfCastKey and non-colliding AutocastToggleKey");

            var sampleBmp = BitmapSource.Create(4, 4, 96, 96, System.Windows.Media.PixelFormats.Bgra32, null,
                Enumerable.Repeat((byte)0x80, 4 * 4 * 4).ToArray(), 16);
            sampleBmp.Freeze();
            byte[] blpBytes = MapImageTools.Encode(sampleBmp, ".blp", 90, true);
            var decodedBlp = MapImageTools.Decode(blpBytes, ".blp", 0);
            bool invalidCaught = false;
            try { _ = MapImageTools.Decode([1, 2, 3, 4, 5], ".png"); }
            catch (InvalidDataException) { invalidCaught = true; }
            check(decodedBlp.PixelWidth == 4 && decodedBlp.PixelHeight == 4 && invalidCaught,
                "MapImageTools first-party BlpCodec round-trips BLP1 JPEG mipmaps and wraps corrupt image decode errors as InvalidDataException");

            // Round 7: BLP1 4-channel JPEG with alphaBits == 0 forces opaque alpha (255) & hasMips == 0 ignores unused mip slots
            byte[] zeroAlphaPixels = new byte[4 * 4 * 4];
            for (int px = 0; px < zeroAlphaPixels.Length; px += 4)
            {
                zeroAlphaPixels[px] = 40;
                zeroAlphaPixels[px + 1] = 120;
                zeroAlphaPixels[px + 2] = 200;
                zeroAlphaPixels[px + 3] = 0; // dummy zero 4th channel as in official WC3 JPEG BLP1 files
            }
            var zeroAlphaBmp = BitmapSource.Create(4, 4, 96, 96, System.Windows.Media.PixelFormats.Bgra32, null, zeroAlphaPixels, 16);
            zeroAlphaBmp.Freeze();
            byte[] opaqueBlp1 = MapImageTools.Encode(zeroAlphaBmp, ".blp", 95, false);
            BitConverter.GetBytes(0u).CopyTo(opaqueBlp1, 8);  // alphaBits = 0 (opaque)
            BitConverter.GetBytes(0u).CopyTo(opaqueBlp1, 24); // hasMips = 0
            BitConverter.GetBytes(0xDEADBEEFu).CopyTo(opaqueBlp1, 28 + 4);      // garbage offset in unused mip slot 1
            BitConverter.GetBytes(0x7FFFFFFFu).CopyTo(opaqueBlp1, 28 + 64 + 4); // garbage size in unused mip slot 1
            var decodedOpaque = MapImageTools.Decode(opaqueBlp1, ".blp", 0);
            byte[] outOpaquePixels = new byte[4 * 4 * 4];
            decodedOpaque.CopyPixels(outOpaquePixels, 16, 0);
            bool allAlphaOpaque = true;
            for (int px = 3; px < outOpaquePixels.Length; px += 4)
                if (outOpaquePixels[px] != 255) allAlphaOpaque = false;
            check(allAlphaOpaque,
                "MapImageTools BLP1 JPEG with alphaBits==0 forces Alpha=255 on 4-channel streams and ignores garbage in unused mip slots when hasMips==0");

            // Round 7: MapManager.OpenEditorAsync keeps mapBrowser visible when opening a corrupt archive after a previous open
            var r7Manager = new MapManager();
            Pump(r7Manager.OpenEditorAsync(mapPath));
            var r7EditorPage = (MapEditorPage)Field(r7Manager, "_editorPage");
            var r7EditorHost = (System.Windows.UIElement)r7Manager.FindName("editorHost");
            var r7MapBrowser = (System.Windows.UIElement)r7Manager.FindName("mapBrowser");
            var r7BackBtn = (Button)r7EditorPage.FindName("backButton");
            r7BackBtn.RaiseEvent(new System.Windows.RoutedEventArgs(Button.ClickEvent));
            string badArchivePath = Path.Combine(fixture, "corrupt_r7.w3x");
            File.WriteAllBytes(badArchivePath, new byte[] { 0x00, 0x11, 0x22, 0x33, 0x44 });
            bool errorShown = false;
            var overrideProp = typeof(MapManager).Assembly.GetType("WC3.SharedUI.AppDialog")!
                .GetProperty("Override", BindingFlags.Static | BindingFlags.NonPublic)!;
            Func<string, string, System.Windows.MessageBoxButton, System.Windows.MessageBoxImage, System.Windows.MessageBoxResult?> suppressDialog =
                (_, _, _, _) => { errorShown = true; return System.Windows.MessageBoxResult.OK; };
            overrideProp.SetValue(null, suppressDialog);
            try { Pump(r7Manager.OpenEditorAsync(badArchivePath)); }
            finally { overrideProp.SetValue(null, null); }
            check(errorShown && r7EditorHost.Visibility == System.Windows.Visibility.Collapsed && r7MapBrowser.Visibility == System.Windows.Visibility.Visible,
                "MapManager.OpenEditorAsync does not expose a previously opened map when a subsequent archive open fails");
            r7Manager.Dispose();

            // Round 7: MPQ v4 nameless entry preserves HET FileNameHash across enumeration + Attributes flush + RestoreSebakFile
            string v4SecretSrc = Path.Combine(fixture, "r7_v4_secret.bin");
            byte[] v4SecretPayload = Encoding.UTF8.GetBytes("round7-het-nameless-payload");
            File.WriteAllBytes(v4SecretSrc, v4SecretPayload);
            string v4MapPath = Path.Combine(fixture, "r7_v4_nameless.mpq");
            MapArchiveEditor.CreateArchive(v4MapPath, version: 3, maxFiles: 32, sector: 4096,
                files: [(v4SecretSrc, "unlisted_r7_secret_asset_991.bin")]);
            int unlistedPseudoCount = 0;
            MapArchiveNative.Check(MapArchiveNative.Open(v4MapPath, 0x00010000u /* MPQ_OPEN_NO_LISTFILE */, out var v4NoListHandle));
            using (v4NoListHandle)
            {
                MapArchiveNative.Check(MapArchiveNative.Writable(v4NoListHandle));
                MapArchiveNative.EntryCallback cb = (namePtr, _, _, _, _, _, _) =>
                {
                    string n = Marshal.PtrToStringUTF8(namePtr) ?? "";
                    if (n.StartsWith("File0000", StringComparison.OrdinalIgnoreCase)) unlistedPseudoCount++;
                };
                MapArchiveNative.Check(MapArchiveNative.List(v4NoListHandle, cb));
                GC.KeepAlive(cb);
                MapArchiveNative.Check(MapArchiveNative.Attributes(v4NoListHandle));
                MapArchiveNative.Check(MapArchiveNative.Flush(v4NoListHandle));
            }
            MapArchiveNative.Check(MapArchiveNative.Open(v4MapPath, 0x00010100u /* MPQ_OPEN_NO_LISTFILE | MPQ_OPEN_READ_ONLY */, out var v4VerifyHandle));
            byte[] v4ReadBack = new byte[v4SecretPayload.Length];
            uint v4ReadLen = 0;
            using (v4VerifyHandle)
            {
                MapArchiveNative.Check(MapArchiveNative.Read(v4VerifyHandle, "unlisted_r7_secret_asset_991.bin", 0, v4ReadBack, (uint)v4ReadBack.Length, out v4ReadLen));
            }
            check(unlistedPseudoCount > 0 && v4ReadLen == v4SecretPayload.Length && v4ReadBack.SequenceEqual(v4SecretPayload),
                "MPQ v4 AllocateFileName preserves original HET FileNameHash for nameless files across table flush");

            using (var v4Mutate = new MapArchiveEditor(v4MapPath) { ReadOnly = false })
            {
                v4Mutate.WriteEntry("extra_r7.txt", Encoding.UTF8.GetBytes("mutated"));
            }
            File.SetAttributes(v4MapPath, File.GetAttributes(v4MapPath) | FileAttributes.ReadOnly);
            try
            {
                string restoredSebak = MapArchiveEditor.RestoreSebakFile(v4MapPath);
                using var v4AfterRestore = new MapArchiveEditor(v4MapPath);
                check(!string.IsNullOrEmpty(restoredSebak) &&
                      v4AfterRestore.GetSummary().Version == 3 &&
                      !v4AfterRestore.GetEntries().Any(e => e.Name.Equals("extra_r7.txt", StringComparison.OrdinalIgnoreCase)),
                    "MapArchiveEditor.RestoreSebakFile restores non-v1 MPQ archives atomically even when target carries ReadOnly attribute");
            }
            finally
            {
                if (File.Exists(v4MapPath))
                    File.SetAttributes(v4MapPath, File.GetAttributes(v4MapPath) & ~FileAttributes.ReadOnly);
            }

            // Round 7: ConfigService validates null sub-objects cleanly without NullReferenceException before conflict checks
            string badCfgDir = Path.Combine(fixture, "r7_null_subcfg");
            Directory.CreateDirectory(badCfgDir);
            string badCfgFile = Path.Combine(badCfgDir, "config.json");
            File.WriteAllText(badCfgFile, "{\"Name\":\"Player\",\"Mode\":\"效能優先\",\"FontOption\":\"萬國碼\",\"Wfe\":null,\"Hotkeys\":null}");
            var r7CfgSvc = new ConfigService(new Quiet(), badCfgFile);
            var fallbackCfg = r7CfgSvc.LoadConfigAsync().GetAwaiter().GetResult();
            check(fallbackCfg.Wfe != null && fallbackCfg.Hotkeys != null && r7CfgSvc.LastCorruptConfigCopy != null,
                "ConfigService rejects null sub-objects via ConfigValidator before SharedHotkeyOwnership runs and preserves corrupt copy");

            // Round 7: LegacyMemoryOptimizationMigration treats 文泉驛微米黑 as built-in rather than custom font
            string migRoot = Path.Combine(fixture, "r7_font_mig");
            Directory.CreateDirectory(Path.Combine(migRoot, "Fonts", "Custom"));
            File.WriteAllBytes(Path.Combine(migRoot, "Fonts", "Custom", "文泉驛微米黑.ttf"), new byte[] { 1, 2, 3, 4 });
            File.WriteAllText(Path.Combine(migRoot, "config.json"), "{\"FontOption\":\"文泉驛微米黑\"}");
            var hasActiveFontMethod = typeof(war3apienvWPF.LegacyMemoryOptimizationMigration)
                .GetMethod("HasActiveCustomFontPreference", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Static)!;
            bool microHeiTreatedAsCustom = (bool)hasActiveFontMethod.Invoke(null, [migRoot, Path.Combine(migRoot, "Fonts")])!;
            check(!microHeiTreatedAsCustom,
                "LegacyMemoryOptimizationMigration recognizes 文泉驛微米黑 as built-in font option");

            string fontRoot = Path.Combine(fixture, "custom-font-preserve");
            string customDir = Path.Combine(fontRoot, "Fonts", "Custom");
            Directory.CreateDirectory(customDir);
            string userFont = Path.Combine(customDir, "MyUserFont.ttf");
            byte[] fontData = [0x00, 0x01, 0x00, 0x00, 0xDE, 0xAD, 0xBE, 0xEF];
            File.WriteAllBytes(userFont, fontData);
            File.WriteAllBytes(Path.Combine(fontRoot, "Fonts", "dfst-m3u.ttf"), [1, 2, 3]);
            File.WriteAllBytes(Path.Combine(fontRoot, "dfst-m3u.ttf"), [4, 5, 6]);
            FontInstallationService.RetireBuiltInAliases(fontRoot);
            check(File.Exists(userFont) && File.ReadAllBytes(userFont).SequenceEqual(fontData) &&
                !File.Exists(Path.Combine(fontRoot, "Fonts", "dfst-m3u.ttf")) &&
                !File.Exists(Path.Combine(fontRoot, "dfst-m3u.ttf")),
                "FontInstallationService.RetireBuiltInAliases retires root and Fonts aliases into non-colliding backups while preserving Fonts\\Custom");

            // Round 8: ReadOnly source font installs cleanly without leaving target aliases ReadOnly (allowing subsequent reinstall)
            string r8FontRoot = Path.Combine(fixture, "r8_readonly_font");
            Directory.CreateDirectory(r8FontRoot);
            string r8SrcFont = Path.Combine(r8FontRoot, "readonly_source.ttf");
            byte[] validTtfHead = [0x00, 0x01, 0x00, 0x00, 0x00, 0x0A, 0x00, 0x80, 0x00, 0x03, 0x00, 0x20, 0x11, 0x22, 0x33, 0x44];
            File.WriteAllBytes(r8SrcFont, validTtfHead);
            File.SetAttributes(r8SrcFont, File.GetAttributes(r8SrcFont) | FileAttributes.ReadOnly);
            try
            {
                string r8DestFonts = Path.Combine(r8FontRoot, "Game", "Fonts");
                FontInstallationService.InstallAsync(r8SrcFont, r8DestFonts, () => { }).GetAwaiter().GetResult();
                FontInstallationService.InstallAsync(r8SrcFont, r8DestFonts, () => { }).GetAwaiter().GetResult();
                bool anyAliasReadOnly = war3launcherWPF.Constants.AppConstants.GameFontFileNames
                    .Select(n => Path.Combine(r8DestFonts, n))
                    .Any(p => !File.Exists(p) || (File.GetAttributes(p) & FileAttributes.ReadOnly) != 0);
                string addedCustomName = CustomFontStore.Add(Path.Combine(r8FontRoot, "Game"), r8SrcFont);
                string? addedCustomPath = CustomFontStore.Find(Path.Combine(r8FontRoot, "Game"), addedCustomName);
                bool customNotReadOnly = addedCustomPath != null && (File.GetAttributes(addedCustomPath) & FileAttributes.ReadOnly) == 0;
                bool removedCustom = CustomFontStore.Remove(Path.Combine(r8FontRoot, "Game"), addedCustomName);
                check(!anyAliasReadOnly && customNotReadOnly && removedCustom,
                    "FontInstallationService and CustomFontStore strip ReadOnly inherited from read-only source media so reinstall and removal succeed");
            }
            finally
            {
                if (File.Exists(r8SrcFont))
                    File.SetAttributes(r8SrcFont, File.GetAttributes(r8SrcFont) & ~FileAttributes.ReadOnly);
            }

            // Round 8: Truncated TGA header and truncated pixel stream throw InvalidDataException instead of EndOfStreamException
            bool shortTgaRejected = false, truncatedPixelsRejected = false;
            try { _ = MapImageTools.Decode([1, 2, 3, 4, 5], ".tga"); }
            catch (InvalidDataException) { shortTgaRejected = true; }
            byte[] headerOnlyTga = new byte[18];
            headerOnlyTga[2] = 2; // uncompressed truecolor
            headerOnlyTga[12] = 4; headerOnlyTga[14] = 4; // 4x4
            headerOnlyTga[16] = 32; // 32-bit
            try { _ = MapImageTools.Decode(headerOnlyTga, ".tga"); }
            catch (InvalidDataException) { truncatedPixelsRejected = true; }
            check(shortTgaRejected && truncatedPixelsRejected,
                "MapImageTools.Decode converts truncated TGA headers and truncated TGA pixel streams into InvalidDataException");

            // Round 8: AdvancedSettingsSession.Save recreates deleted runtime cache configs before saving
            string r8AdvGameDir = Path.Combine(fixture, "r8_adv_save_recreate");
            Directory.CreateDirectory(r8AdvGameDir);
            File.WriteAllBytes(Path.Combine(r8AdvGameDir, "SodaFat.mix"), [0x4D, 0x5A]);
            string r8RuntimeCache = SodaFatRuntime.GetRuntimeDirectory(r8AdvGameDir);
            try
            {
                var advSession = new AdvancedSettingsSession(r8AdvGameDir);
                advSession.Load();
                if (Directory.Exists(r8RuntimeCache)) Directory.Delete(r8RuntimeCache, true);
                advSession.Get("MapTest", "LaunchRenderingEngine").Value = "Direct3D 9";
                advSession.Save();
                check(File.Exists(SodaFatRuntime.ResolveEverConfigPath(r8AdvGameDir)) &&
                      File.Exists(SodaFatRuntime.ResolvePluginConfigPath(r8AdvGameDir)),
                    "AdvancedSettingsSession.Save recreates missing runtime EverConfig.cfg and plugin config.cfg on demand");
            }
            finally
            {
                if (Directory.Exists(r8RuntimeCache)) { try { Directory.Delete(r8RuntimeCache, true); } catch { } }
            }

            // Round 8: ObsoleteResourceMigration.MoveToBackup rolls back already moved files if a subsequent file is locked
            string r8MigDir = Path.Combine(fixture, "r8_obsolete_rollback");
            Directory.CreateDirectory(r8MigDir);
            string relA = war3apienvWPF.ObsoleteResourceMigration.Entries[0].Replace('/', Path.DirectorySeparatorChar);
            string relB = war3apienvWPF.ObsoleteResourceMigration.Entries[1].Replace('/', Path.DirectorySeparatorChar);
            string r8FileA = Path.Combine(r8MigDir, relA);
            string r8FileB = Path.Combine(r8MigDir, relB);
            Directory.CreateDirectory(Path.GetDirectoryName(r8FileA)!);
            Directory.CreateDirectory(Path.GetDirectoryName(r8FileB)!);
            File.WriteAllText(r8FileA, "alpha");
            File.WriteAllText(r8FileB, "beta");
            string r8BackupDir = Path.Combine(r8MigDir, "Backups", "ObsoleteTest");
            bool moveThrew = false;
            using (var lockB = new FileStream(r8FileB, FileMode.Open, FileAccess.ReadWrite, FileShare.None))
            {
                try { war3apienvWPF.ObsoleteResourceMigration.MoveToBackup(r8MigDir, r8BackupDir); }
                catch (IOException) { moveThrew = true; }
            }
            check(moveThrew && File.Exists(r8FileA) && File.ReadAllText(r8FileA) == "alpha" && File.Exists(r8FileB),
                "ObsoleteResourceMigration.MoveToBackup rolls back earlier moved files when a later file move fails");

            foreach (var licName in new[] {
                "d3d8to9.BSD-2-Clause.txt", "hde32.BSD-2-Clause.txt", "Lua53.MIT.txt",
                "nlohmann-json.MIT.txt", "StormBreaker.MIT.txt", "StormBreaker.TLSF.BSD.txt"
            })
            {
                string licPath = Path.Combine(repoRoot, "licenses", licName);
                check(File.Exists(licPath) && new FileInfo(licPath).Length > 100,
                    $"Third-party license file licenses/{licName} is present and non-empty");
            }

            // Round 9: Full-table MPQ AddWeakSignature cleanly rejects capacity overflow without heap OOB or corruption
            string r9MpqDir = Path.Combine(fixture, "r9_mpq_sign");
            Directory.CreateDirectory(r9MpqDir);
            var r9SeedFiles = new List<(string LocalPath, string ArchiveName)>();
            for (int i = 1; i <= 7; i++)
            {
                string fp = Path.Combine(r9MpqDir, $"f{i}.txt");
                File.WriteAllText(fp, $"payload-{i}");
                r9SeedFiles.Add((fp, $"f{i}.txt"));
            }
            string r9FullMpq = Path.Combine(r9MpqDir, "full8.mpq");
            MapArchiveEditor.CreateArchive(r9FullMpq, version: 0, maxFiles: 7, sector: 4096, files: r9SeedFiles);
            byte[] r9BeforeBytes = File.ReadAllBytes(r9FullMpq);
            bool r9FullSignRejected = false;
            using (var fullEd = new MapArchiveEditor(r9FullMpq) { ReadOnly = false })
            {
                try { fullEd.AddWeakSignature(); }
                catch (Exception ex) when (ex is System.ComponentModel.Win32Exception or IOException) { r9FullSignRejected = true; }
            }
            check(r9FullSignRejected && File.ReadAllBytes(r9FullMpq).AsSpan().SequenceEqual(r9BeforeBytes),
                "Round 9 full-capacity MPQ AddWeakSignature rejects overflow cleanly without OOB read or archive mutation");

            string r9RoomyMpq = Path.Combine(r9MpqDir, "roomy16.mpq");
            MapArchiveEditor.CreateArchive(r9RoomyMpq, version: 0, maxFiles: 16, sector: 4096, files: r9SeedFiles.Take(2));
            using (var roomyEd = new MapArchiveEditor(r9RoomyMpq) { ReadOnly = false })
            {
                roomyEd.AddWeakSignature();
                check(roomyEd.VerifySignature() == 2u, "Round 9 MPQ with free table capacity adds and verifies weak signature cleanly");
            }

            // Round 9: ImportConfigFromFileAsync ignores stale local legacy files and rejects null sub-objects cleanly
            string r9ImpDir = Path.Combine(fixture, "r9_import_isolation");
            Directory.CreateDirectory(r9ImpDir);
            File.WriteAllText(Path.Combine(r9ImpDir, "War3FixFont.json"), "{\"LockCursor\":true,\"AutoApplyWindow\":true,\"WindowMode\":2}");
            File.WriteAllText(Path.Combine(r9ImpDir, "ChatConfig.json"), "{\"Hotkeys\":[{\"Name\":\"StaleLocal\",\"Key\":\"Alt+9\",\"Text\":\"stale\",\"Enabled\":true}]}");
            string r9CleanJson = Path.Combine(r9ImpDir, "clean_import.json");
            var r9SeedConfig = ConfigValidator.GetDefaultConfig();
            r9SeedConfig.Name = "CleanUser";
            r9SeedConfig.SharedFeatures = null;
            r9SeedConfig.SharedChat = null;
            var r9JsonObj = System.Text.Json.Nodes.JsonNode.Parse(JsonSerializer.Serialize(r9SeedConfig))!.AsObject();
            r9JsonObj.Remove("SharedFeatures");
            r9JsonObj.Remove("SharedChat");
            File.WriteAllText(r9CleanJson, r9JsonObj.ToJsonString());
            string r9NullWfeJson = Path.Combine(r9ImpDir, "null_wfe.json");
            var r9NullWfeObj = System.Text.Json.Nodes.JsonNode.Parse(JsonSerializer.Serialize(r9SeedConfig))!.AsObject();
            r9NullWfeObj["Wfe"] = null;
            File.WriteAllText(r9NullWfeJson, r9NullWfeObj.ToJsonString());
            var r9CfgSvc = new ConfigService(new Quiet(), Path.Combine(r9ImpDir, "config.json"));
            var r9Vm = new MainViewModel(new NoVpn(), r9CfgSvc, new SaveableGame(r9ImpDir), new Quiet(), r9ImpDir);
            Pump(r9Vm.Initialization);
            bool nullWfeCleanlyRejected = false;
            try { Pump(r9Vm.ImportConfigFromFileAsync(r9NullWfeJson)); }
            catch (InvalidDataException) { nullWfeCleanlyRejected = true; }
            check(nullWfeCleanlyRejected, "Round 9 ImportConfigFromFileAsync rejects explicit null Wfe section with InvalidDataException instead of NullReferenceException");
            Pump(r9Vm.ImportConfigFromFileAsync(r9CleanJson));
            var r9LoadTask = r9CfgSvc.LoadConfigAsync();
            Pump(r9LoadTask);
            var r9SavedCfg = r9LoadTask.Result;
            check(r9SavedCfg.SharedFeatures?.MouseLock != true &&
                  (r9SavedCfg.SharedChat?.Bindings == null || r9SavedCfg.SharedChat.Bindings.All(b => b.Name != "StaleLocal")),
                "Round 9 ImportConfigFromFileAsync does not contaminate imported config with stale local War3FixFont.json or ChatConfig.json");

            // Round 9: ShortcutCreator.CreateShortcut blocks junction at <game>\LauncherAssets
            string r9ScGame = Path.Combine(fixture, "r9_sc_game");
            string r9ScVictim = Path.Combine(fixture, "r9_sc_victim");
            string r9ScOut = Path.Combine(fixture, "r9_sc_out");
            Directory.CreateDirectory(r9ScGame);
            Directory.CreateDirectory(r9ScVictim);
            Directory.CreateDirectory(r9ScOut);
            string r9TargetExe = Path.Combine(r9ScGame, "魔獸啟動器.exe");
            File.WriteAllText(r9TargetExe, "stub");
            string r9AssetsJunction = Path.Combine(r9ScGame, "LauncherAssets");
            using (var mk = Process.Start(new ProcessStartInfo("cmd.exe", $"/c mklink /J \"{r9AssetsJunction}\" \"{r9ScVictim}\"") { CreateNoWindow = true, UseShellExecute = false })!)
            {
                mk.WaitForExit(5000);
            }
            try
            {
                if (Directory.Exists(r9AssetsJunction))
                {
                    bool r9JunctionRejected = false;
                    try { global::ShortcutCreator.CreateShortcut(Path.Combine(r9ScOut, "test.lnk"), r9TargetExe); }
                    catch (IOException) { r9JunctionRejected = true; }
                    check(r9JunctionRejected && Directory.GetFiles(r9ScVictim).Length == 0,
                        "Round 9 ShortcutCreator.CreateShortcut rejects directory junction at LauncherAssets without writing outside game folder");
                }
            }
            finally
            {
                if (Directory.Exists(r9AssetsJunction)) { try { Directory.Delete(r9AssetsJunction, false); } catch { } }
            }

            // Round 10: Re-signing MPQ with broken existing (signature) repairs signature & MpqAttributes does not double-count (signature)
            {
                string r10SignMpq = Path.Combine(r9MpqDir, "r10_resign.mpq");
                MapArchiveEditor.CreateArchive(r10SignMpq, version: 0, maxFiles: 4, sector: 4096, files: r9SeedFiles.Take(1));
                using (var ed = new MapArchiveEditor(r10SignMpq) { ReadOnly = false })
                {
                    ed.AddWeakSignature();
                    check(ed.VerifySignature() == 2u, "Round 10 baseline 4-slot archive with 1 user file + (listfile) + (signature) verifies weak signature");
                    // Now 3 of 4 slots are used: file_0.txt, (listfile), (signature). Adding (attributes) needs the 4th slot (exact fit!).
                    ed.UpdateAttributes();
                }
                // Corrupt the 64-byte RSA signature body inside the archive on disk (search for non-zero 72-byte signature tail or flip last byte of file if at tail)
                byte[] mpqRaw = File.ReadAllBytes(r10SignMpq);
                // Re-sign after UpdateAttributes invalidated/recreated signature; then corrupt the weak signature bytes via raw entry offset
                uint sigFilePos = 0;
                using (var ed = new MapArchiveEditor(r10SignMpq) { ReadOnly = false })
                {
                    ed.AddWeakSignature();
                    check(ed.VerifySignature() == 2u, "Round 10 AddWeakSignature succeeds alongside existing (attributes) in exact 4-slot MPQ");
                    var blockRows = ed.GetTable(false);
                    var sigEntry = ed.GetEntries().FirstOrDefault(e => e.Name.Equals("(signature)", StringComparison.OrdinalIgnoreCase));
                    if (sigEntry != null)
                    {
                        var row = blockRows.First(r => r.Index == (int)sigEntry.BlockIndex);
                        sigFilePos = Convert.ToUInt32(row.Column1, 16);
                    }
                }
                mpqRaw = File.ReadAllBytes(r10SignMpq);
                if (sigFilePos > 0 && sigFilePos + 20 < mpqRaw.Length)
                {
                    mpqRaw[sigFilePos + 16] ^= 0xFF;
                    File.WriteAllBytes(r10SignMpq, mpqRaw);
                    using var brokenEd = new MapArchiveEditor(r10SignMpq) { ReadOnly = false };
                    uint brokenCode = brokenEd.VerifySignature();
                    brokenEd.AddWeakSignature();
                    uint repairedCode = brokenEd.VerifySignature();
                    check(brokenCode != 2u && repairedCode == 2u,
                        "Round 10 AddWeakSignature replaces corrupted existing (signature) instead of silently no-oping");
                }
            }

            // Round 10: ImportConfigFromFileAsync treats explicit null SharedFeatures/SharedChat as absent (no stale local file contamination)
            {
                string r10NullSfJson = Path.Combine(r9ImpDir, "explicit_null_shared.json");
                var r10Obj = System.Text.Json.Nodes.JsonNode.Parse(JsonSerializer.Serialize(r9SeedConfig))!.AsObject();
                r10Obj["SharedFeatures"] = null;
                r10Obj["SharedChat"] = null;
                File.WriteAllText(r10NullSfJson, r10Obj.ToJsonString());
                Pump(r9Vm.ImportConfigFromFileAsync(r10NullSfJson));
                var r10ReloadTask = r9CfgSvc.LoadConfigAsync();
                Pump(r10ReloadTask);
                var r10Reloaded = r10ReloadTask.Result;
                check(r10Reloaded.SharedFeatures?.MouseLock != true &&
                      (r10Reloaded.SharedChat?.Bindings == null || r10Reloaded.SharedChat.Bindings.All(b => b.Name != "StaleLocal")),
                    "Round 10 ImportConfigFromFileAsync isolates explicit null SharedFeatures/SharedChat from stale local legacy files across reload");
            }

            // Round 10: Cloud reparse tag allowlist & SodaFatRuntime.EnsureExtracted junction defense
            {
                check(global::ShortcutCreator.IsCloudSyncTag(0x9000001AU) &&
                      global::ShortcutCreator.IsCloudSyncTag(0x9000301AU) &&
                      !global::ShortcutCreator.IsCloudSyncTag(0xA0000003U) &&
                      !global::ShortcutCreator.IsCloudSyncTag(0xA000000CU) &&
                      MapArchiveEditor.IsCloudSyncTag(0x9000001AU) &&
                      !MapArchiveEditor.IsCloudSyncTag(0xA0000003U),
                    "Round 10 cloud sync reparse tag filter allows OneDrive IO_REPARSE_TAG_CLOUD* while blocking junctions and symlinks");

                string r10RtGame = Path.Combine(fixture, "r10_rt_game");
                string r10LocalApp = Path.Combine(fixture, "r10_localappdata");
                string r10RtVictim = Path.Combine(fixture, "r10_rt_victim");
                Directory.CreateDirectory(r10RtGame);
                Directory.CreateDirectory(r10RtVictim);
                File.WriteAllText(Path.Combine(r10RtGame, "SodaFat.mix"), "stub");
                string r10RtDir = SodaFatRuntime.GetRuntimeDirectory(r10RtGame, r10LocalApp);
                Directory.CreateDirectory(r10RtDir);
                string r10BinJunction = Path.Combine(r10RtDir, "bin");
                using (var mk = Process.Start(new ProcessStartInfo("cmd.exe", $"/c mklink /J \"{r10BinJunction}\" \"{r10RtVictim}\"") { CreateNoWindow = true, UseShellExecute = false })!)
                {
                    mk.WaitForExit(5000);
                }
                try
                {
                    if (Directory.Exists(r10BinJunction))
                    {
                        bool rtJunctionBlocked = false;
                        try { SodaFatRuntime.EnsureExtracted(r10RtGame, r10LocalApp); }
                        catch (IOException) { rtJunctionBlocked = true; }
                        check(rtJunctionBlocked && Directory.GetFiles(r10RtVictim).Length == 0,
                            "Round 10 SodaFatRuntime.EnsureExtracted rejects directory junction in %LOCALAPPDATA% runtime cache");
                    }
                }
                finally
                {
                    if (Directory.Exists(r10BinJunction)) { try { Directory.Delete(r10BinJunction, false); } catch { } }
                }

                // Round 11: LegacyMemoryOptimizationMigration.BackupIntegratedWar3Launch migrates EverConfig.cfg & config.cfg when runtimeCache subdirs do not exist yet
                string r11MigGame = Path.Combine(fixture, "r11_mig_game");
                string r11LaunchBin = Path.Combine(r11MigGame, "war3launch", "bin");
                string r11LaunchPlug = Path.Combine(r11MigGame, "war3launch", "plugin", "warcraft3");
                Directory.CreateDirectory(r11LaunchBin);
                Directory.CreateDirectory(r11LaunchPlug);
                const string customEverCfg = "[MapTest]\r\nLaunchRenderingEngine = Direct3D 9\r\n";
                const string customPlugCfg = "[yd_lua_engine]\r\nEnable = 0\r\n";
                File.WriteAllText(Path.Combine(r11LaunchBin, "EverConfig.cfg"), customEverCfg);
                File.WriteAllText(Path.Combine(r11LaunchPlug, "config.cfg"), customPlugCfg);
                string r11ExpectedCache = war3apienvWPF.LegacyMemoryOptimizationMigration.GetEmbeddedRuntimeDirectory(r11MigGame);
                if (Directory.Exists(r11ExpectedCache)) Directory.Delete(r11ExpectedCache, true);
                try
                {
                    string? migBackup = war3apienvWPF.LegacyMemoryOptimizationMigration.BackupIntegratedWar3Launch(r11MigGame);
                    string migEverPath = Path.Combine(r11ExpectedCache, "bin", "EverConfig.cfg");
                    string migPlugPath = Path.Combine(r11ExpectedCache, "plugin", "warcraft3", "config.cfg");
                    check(migBackup != null &&
                          File.Exists(migEverPath) && File.ReadAllText(migEverPath) == customEverCfg &&
                          File.Exists(migPlugPath) && File.ReadAllText(migPlugPath) == customPlugCfg,
                        "Round 11 BackupIntegratedWar3Launch migrates EverConfig.cfg and config.cfg even before runtimeCache subdirectories exist");
                }
                finally
                {
                    if (Directory.Exists(r11ExpectedCache)) { try { Directory.Delete(r11ExpectedCache, true); } catch { } }
                }

                // Round 11: ConfigService.PreserveCorruptConfig checks Backups junction before Directory.CreateDirectory
                string r11CorruptRoot = Path.Combine(fixture, "r11_corrupt_cfg");
                string r11CorruptVictim = Path.Combine(fixture, "r11_corrupt_victim");
                Directory.CreateDirectory(r11CorruptRoot);
                Directory.CreateDirectory(r11CorruptVictim);
                string r11BackupsJunc = Path.Combine(r11CorruptRoot, "Backups");
                File.WriteAllText(Path.Combine(r11CorruptRoot, "config.json"), "{ invalid json !!!");
                using (var mk2 = Process.Start(new ProcessStartInfo("cmd.exe", $"/c mklink /J \"{r11BackupsJunc}\" \"{r11CorruptVictim}\"") { CreateNoWindow = true, UseShellExecute = false })!)
                {
                    mk2.WaitForExit(5000);
                }
                try
                {
                    var r11CorruptSvc = new ConfigService(new Quiet(), Path.Combine(r11CorruptRoot, "config.json"));
                    Pump(r11CorruptSvc.LoadConfigAsync());
                    check(Directory.GetFiles(r11CorruptVictim).Length == 0 && r11CorruptSvc.LastCorruptConfigCopy == null,
                        "Round 11 ConfigService.PreserveCorruptConfig refuses Backups junction without writing into target");
                }
                finally
                {
                    if (Directory.Exists(r11BackupsJunc)) { try { Directory.Delete(r11BackupsJunc, false); } catch { } }
                }

                // Round 12 (R12-11 & R12-12): MpqWrite on anonymous entry populates filename in listfile & MpqRename rejects pseudo-filenames
                string r12MapSrc = Path.Combine(AppContext.BaseDirectory, "fixtures", "hang-case123.w3x");
                string r12MapCopy = Path.Combine(fixture, "r12_mpq_test.w3x");
                File.Copy(r12MapSrc, r12MapCopy, true);
                using (var r12Editor = new MapArchiveEditor(r12MapCopy, forceVersion1: false))
                {
                    var entries = r12Editor.GetEntries();
                    var realEntry = entries.First(e => !e.InternalName && !e.UnknownName);
                    bool pseudoRejected = false;
                    try
                    {
                        r12Editor.RenameEntry(realEntry, "File00000000.xxx");
                    }
                    catch
                    {
                        pseudoRejected = true;
                    }
                    check(pseudoRejected, "Round 12 MpqRename rejects pseudo-filename targets such as File00000000.xxx");
                }

                // Round 12 (R12-17): BackupManager.MoveExistingBackups & FontFixSettings.Save & ChatSettings.Save reject junctions
                string r12BkpRoot = Path.Combine(fixture, "r12_bkp_root");
                string r12BkpVictim = Path.Combine(fixture, "r12_bkp_victim");
                Directory.CreateDirectory(r12BkpRoot);
                Directory.CreateDirectory(r12BkpVictim);
                string r12OldBkp = Path.Combine(r12BkpRoot, "config.json.backup.20261112_120000");
                File.WriteAllText(r12OldBkp, "{}");
                string r12BkpJunc = Path.Combine(r12BkpRoot, "Backups");
                using (var mk3 = Process.Start(new ProcessStartInfo("cmd.exe", $"/c mklink /J \"{r12BkpJunc}\" \"{r12BkpVictim}\"") { CreateNoWindow = true, UseShellExecute = false })!)
                {
                    mk3.WaitForExit(5000);
                }
                try
                {
                    war3launcherWPF.Utils.BackupManager.MoveExistingBackups(Path.Combine(r12BkpRoot, "config.json"));
                    bool fontBlocked = false, chatBlocked = false;
                    try { new FontFixSettings().Save(Path.Combine(r12BkpJunc, "font.json")); }
                    catch (IOException) { fontBlocked = true; }
                    try { ChatSettings.Save(Path.Combine(r12BkpJunc, "chat.json"), new ChatState()); }
                    catch (IOException) { chatBlocked = true; }
                    check(Directory.GetFiles(r12BkpVictim).Length == 0 && File.Exists(r12OldBkp) && fontBlocked && chatBlocked,
                        "Round 12 BackupManager.MoveExistingBackups, FontFixSettings.Save, and ChatSettings.Save refuse directory junctions");
                }
                finally
                {
                    if (Directory.Exists(r12BkpJunc)) { try { Directory.Delete(r12BkpJunc, false); } catch { } }
                }

                // Round 13 (R13-10, R13-11, R13-12, R13-13): Theme root asset symmetry + protected folder guard + junction hardening
                string r13Res = Path.Combine(fixture, "r13_res");
                string r13U1 = Path.Combine(r13Res, "u1");
                string r13Game = Path.Combine(fixture, "r13_game");
                Directory.CreateDirectory(Path.Combine(r13U1, "UI"));
                Directory.CreateDirectory(Path.Combine(r13Game, "Extensions"));
                File.WriteAllBytes(Path.Combine(r13U1, "kar.mix"), [0x4D, 0x5A, 0x01]);
                File.WriteAllBytes(Path.Combine(r13U1, "loadingscreenbl.blp"), [0x42, 0x4C, 0x50, 0x31]);
                File.WriteAllBytes(Path.Combine(r13U1, "UI", "frame.blp"), [1, 2, 3, 4]);
                File.WriteAllText(Path.Combine(r13Game, "War3.exe"), "war3");
                File.WriteAllText(Path.Combine(r13Game, "SodaFat.mix"), "sodafat");
                File.WriteAllText(Path.Combine(r13Game, "Extensions", "player_model.mpq"), "mpq");
                Pump(war3apienvWPF.FileCopyService.CopyThemeDirectoryAsync(r13U1, r13Game));
                bool copiedRootThemeAssets = File.Exists(Path.Combine(r13Game, "kar.mix")) &&
                                             File.Exists(Path.Combine(r13Game, "loadingscreenbl.blp")) &&
                                             File.Exists(Path.Combine(r13Game, "UI", "frame.blp"));
                Pump(war3apienvWPF.FileCopyService.BackupInstalledThemesAsync(r13Res, r13Game));
                bool backedUpRootThemeAssets = !File.Exists(Path.Combine(r13Game, "kar.mix")) &&
                                               !File.Exists(Path.Combine(r13Game, "loadingscreenbl.blp")) &&
                                               !File.Exists(Path.Combine(r13Game, "UI", "frame.blp")) &&
                                               File.Exists(Path.Combine(r13Game, "War3.exe")) &&
                                               File.Exists(Path.Combine(r13Game, "SodaFat.mix")) &&
                                               File.Exists(Path.Combine(r13Game, "Extensions", "player_model.mpq"));
                string r13BadTheme = Path.Combine(fixture, "r13_bad_theme");
                Directory.CreateDirectory(Path.Combine(r13BadTheme, "Extensions"));
                File.WriteAllBytes(Path.Combine(r13BadTheme, "Extensions", "sneaky.blp"), [7, 7]);
                bool protectedDirRejected = false;
                try { war3apienvWPF.FileCopyService.ValidateThemeManifest(r13BadTheme); }
                catch (InvalidDataException) { protectedDirRejected = true; }
                string r13JuncTheme = Path.Combine(fixture, "r13_junc_theme");
                string r13JuncTarget = Path.Combine(fixture, "r13_junc_target");
                Directory.CreateDirectory(r13JuncTheme);
                Directory.CreateDirectory(r13JuncTarget);
                File.WriteAllBytes(Path.Combine(r13JuncTarget, "linked.blp"), [8, 8]);
                string r13ThemeSubJunc = Path.Combine(r13JuncTheme, "UI");
                using (var mkT = Process.Start(new ProcessStartInfo("cmd.exe", $"/c mklink /J \"{r13ThemeSubJunc}\" \"{r13JuncTarget}\"") { CreateNoWindow = true, UseShellExecute = false })!)
                {
                    mkT.WaitForExit(5000);
                }
                bool themeSubJuncRejected = false;
                try { war3apienvWPF.FileCopyService.ValidateThemeManifest(r13JuncTheme); }
                catch (IOException) { themeSubJuncRejected = true; }
                finally { if (Directory.Exists(r13ThemeSubJunc)) { try { Directory.Delete(r13ThemeSubJunc, false); } catch { } } }
                check(copiedRootThemeAssets && backedUpRootThemeAssets && protectedDirRejected && themeSubJuncRejected,
                    "Round 13 FileCopyService backs up kar.mix & loadingscreen*.blp on u0 while blocking protected dirs and intermediate theme junctions");

                // Round 13 (R13-13): CleanupResidualGameCacheDirectory refuses war3launch\bin junction
                string r13CacheGame = Path.Combine(fixture, "r13_cache_game");
                string r13BinVictim = Path.Combine(fixture, "r13_bin_victim");
                string r13LocalApp = Path.Combine(fixture, "r13_localapp");
                Directory.CreateDirectory(Path.Combine(r13CacheGame, "war3launch"));
                Directory.CreateDirectory(r13BinVictim);
                Directory.CreateDirectory(r13LocalApp);
                string victimEver = Path.Combine(r13BinVictim, "EverConfig.cfg");
                File.WriteAllText(victimEver, "[MapTest]\r\nLaunchRenderingEngine = OpenGL\r\n");
                string binJunc = Path.Combine(r13CacheGame, "war3launch", "bin");
                using (var mkBin = Process.Start(new ProcessStartInfo("cmd.exe", $"/c mklink /J \"{binJunc}\" \"{r13BinVictim}\"") { CreateNoWindow = true, UseShellExecute = false })!)
                {
                    mkBin.WaitForExit(5000);
                }
                try
                {
                    SodaFatRuntime.EnsureExtracted(r13CacheGame, r13LocalApp);
                    check(File.Exists(victimEver),
                        "Round 13 SodaFatRuntime.CleanupResidualGameCacheDirectory refuses war3launch\\bin junction without deleting external EverConfig.cfg");
                }
                finally
                {
                    if (Directory.Exists(binJunc)) { try { Directory.Delete(binJunc, false); } catch { } }
                }

                // Round 13 (R13-08 & R13-12): MPQ replace-existing case update in (listfile) + RetireBuiltInAliases junction check
                string r13MapPath = Path.Combine(fixture, "r13_case.w3x");
                using (var fs = File.Create(r13MapPath))
                {
                    MapMpqArchive.Create(fs,
                    [
                        new MpqFileSpec("scripts\\custom.j", Encoding.UTF8.GetBytes("// v1\r\n")),
                        new MpqFileSpec("(listfile)", Encoding.UTF8.GetBytes("scripts\\custom.j\r\n"))
                    ]);
                }
                using (var ed = new MapArchiveEditor(r13MapPath) { ReadOnly = false })
                {
                    ed.WriteEntry("Scripts\\Custom.j", Encoding.UTF8.GetBytes("// v2\r\n"));
                }
                using (var edVerify = new MapArchiveEditor(r13MapPath))
                {
                    check(edVerify.GetEntries().Any(e => string.Equals(e.Name, "Scripts\\Custom.j", StringComparison.Ordinal)),
                        "Round 13 MapArchiveNative MPQ_FILE_REPLACEEXISTING updates (listfile) entry casing on case-changing replacement");
                }
                string r13FontRoot = Path.Combine(fixture, "r13_font_root");
                string r13FontVictim = Path.Combine(fixture, "r13_font_victim");
                Directory.CreateDirectory(Path.Combine(r13FontRoot, "Fonts"));
                Directory.CreateDirectory(r13FontVictim);
                string r13FontAlias = Path.Combine(r13FontRoot, "Fonts", "FRIZQT__.ttf");
                File.WriteAllText(r13FontAlias, "ttf");
                string r13FontBkpJunc = Path.Combine(r13FontRoot, "Backups");
                using (var mkF = Process.Start(new ProcessStartInfo("cmd.exe", $"/c mklink /J \"{r13FontBkpJunc}\" \"{r13FontVictim}\"") { CreateNoWindow = true, UseShellExecute = false })!)
                {
                    mkF.WaitForExit(5000);
                }
                try
                {
                    FontInstallationService.RetireBuiltInAliases(r13FontRoot);
                    check(File.Exists(r13FontAlias) && Directory.GetFileSystemEntries(r13FontVictim).Length == 0,
                        "Round 13 FontInstallationService.RetireBuiltInAliases refuses Backups junction without moving font aliases");
                }
                finally
                {
                    if (Directory.Exists(r13FontBkpJunc)) { try { Directory.Delete(r13FontBkpJunc, false); } catch { } }
                }

                // Round 14 (R14-09): SodaFatRuntime.EnsureExtracted migrates legacy war3launch configs (including read-only) before cleanup without overwriting existing runtime configs
                string r14MigGame = Path.Combine(fixture, "r14_mig_game");
                string r14LocalAppData = Path.Combine(fixture, "r14_localappdata");
                Directory.CreateDirectory(Path.Combine(r14MigGame, "war3launch", "bin"));
                Directory.CreateDirectory(Path.Combine(r14MigGame, "war3launch", "plugin", "warcraft3"));
                File.WriteAllText(Path.Combine(r14MigGame, "SodaFat.mix"), "stub");
                string r14LegacyEver = Path.Combine(r14MigGame, "war3launch", "bin", "EverConfig.cfg");
                string r14LegacyPlug = Path.Combine(r14MigGame, "war3launch", "plugin", "warcraft3", "config.cfg");
                File.WriteAllText(r14LegacyEver, "[MapTest]\r\nLaunchWindowed = 0\r\n");
                File.WriteAllText(r14LegacyPlug, "[Enable]\r\ncustom_plugin.dll = 1\r\n");
                File.SetAttributes(r14LegacyPlug, File.GetAttributes(r14LegacyPlug) | FileAttributes.ReadOnly);
                string r14RuntimeDir = SodaFatRuntime.EnsureExtracted(r14MigGame, r14LocalAppData);
                string r14TargetEver = Path.Combine(r14RuntimeDir, "bin", "EverConfig.cfg");
                string r14TargetPlug = Path.Combine(r14RuntimeDir, "plugin", "warcraft3", "config.cfg");
                bool r14MigratedAndCleaned =
                    File.Exists(r14TargetEver) && File.ReadAllText(r14TargetEver).Contains("LaunchWindowed = 0", StringComparison.Ordinal) &&
                    File.Exists(r14TargetPlug) && File.ReadAllText(r14TargetPlug).Contains("custom_plugin.dll = 1", StringComparison.Ordinal) &&
                    !Directory.Exists(Path.Combine(r14MigGame, "war3launch"));
                Directory.CreateDirectory(Path.Combine(r14MigGame, "war3launch", "bin"));
                File.WriteAllText(r14LegacyEver, "[MapTest]\r\nLaunchWindowed = 999\r\n");
                SodaFatRuntime.EnsureExtracted(r14MigGame, r14LocalAppData);
                bool r14NoOverwrite =
                    File.ReadAllText(r14TargetEver).Contains("LaunchWindowed = 0", StringComparison.Ordinal) &&
                    !Directory.Exists(Path.Combine(r14MigGame, "war3launch"));
                check(r14MigratedAndCleaned && r14NoOverwrite,
                    "Round 14 SodaFatRuntime.EnsureExtracted migrates legacy war3launch configs (including read-only) before cleanup without overwriting existing runtime configs");

                // Round 14 (R14-10): FileCopyService clears ReadOnly attribute on copied destination files
                string r14CopySrc = Path.Combine(fixture, "r14_copy_src");
                string r14CopyDst = Path.Combine(fixture, "r14_copy_dst");
                Directory.CreateDirectory(r14CopySrc);
                Directory.CreateDirectory(r14CopyDst);
                string r14RoSrcFile = Path.Combine(r14CopySrc, "sample.cfg");
                File.WriteAllText(r14RoSrcFile, "sample=1");
                File.SetAttributes(r14RoSrcFile, File.GetAttributes(r14RoSrcFile) | FileAttributes.ReadOnly);
                try
                {
                    Pump(war3apienvWPF.FileCopyService.CopyDirectoryAsync(r14CopySrc, r14CopyDst));
                    string r14RoDstFile = Path.Combine(r14CopyDst, "sample.cfg");
                    check(File.Exists(r14RoDstFile) &&
                          (File.GetAttributes(r14RoDstFile) & FileAttributes.ReadOnly) == 0 &&
                          File.ReadAllText(r14RoDstFile) == "sample=1",
                        "Round 14 FileCopyService.CopyDirectoryAsync clears ReadOnly attribute on copied destination files");
                }
                finally
                {
                    if (File.Exists(r14RoSrcFile))
                        File.SetAttributes(r14RoSrcFile, File.GetAttributes(r14RoSrcFile) & ~FileAttributes.ReadOnly);
                }

                // Round 14 (R14-11): MapEditorPage.LaunchCurrentMap reports busy status instead of missing-map status when IsBusy
                using (var r14Page = new MapEditorPage())
                {
                    using var r14Work = new CancellationTokenSource();
                    Set(r14Page, "_work", r14Work);
                    bool r14Launched = r14Page.LaunchCurrentMap(false);
                    string r14Status = ((System.Windows.Controls.TextBlock)Field(r14Page, "editorStatusText")).Text;
                    Set(r14Page, "_work", null!);
                    check(!r14Launched && r14Status.Contains("正在進行", StringComparison.Ordinal),
                        "Round 14 MapEditorPage.LaunchCurrentMap reports busy status when IsBusy");
                }

                // Round 15 (R15-09): SharedChatMigration preserves explicit Wfe.QuickChat = false opt-out
                string r15ChatDir = Path.Combine(fixture, "r15_chat_optout");
                Directory.CreateDirectory(r15ChatDir);
                var r15ChatCfg = ConfigValidator.GetDefaultConfig();
                r15ChatCfg.Wfe.QuickChat = false;
                check(SharedChatMigration.Apply(r15ChatCfg, r15ChatDir, importLegacy: false) &&
                      r15ChatCfg.SharedChat != null &&
                      r15ChatCfg.SharedChat.Bindings.Where(b => b.Backend == 1).All(b => !b.Enabled),
                    "Round 15 SharedChatMigration preserves explicit Wfe.QuickChat = false opt-out instead of force-enabling native quick chat rows");

                // Round 15 (R15-10): RestoreSebakFile and RestoreBackup handle spoofed-wFormatVersion .sebak backups
                string r15MapDir = Path.Combine(fixture, "r15_spoof_sebak");
                Directory.CreateDirectory(r15MapDir);
                string r15SamplePayload = Path.Combine(r15MapDir, "hello.txt");
                File.WriteAllText(r15SamplePayload, "original-protected-payload");
                string r15EditedPayload = Path.Combine(r15MapDir, "edited.txt");
                File.WriteAllText(r15EditedPayload, "edited-normal-v1");
                string r15SpoofMap = Path.Combine(r15MapDir, "protected.w3x");
                string r15SpoofSebak = r15SpoofMap + ".sebak";
                MapArchiveEditor.CreateArchive(r15SpoofSebak, 0, 16, 4096, new[] { (r15SamplePayload, "war3map.txt") });
                byte[] r15SebakBytes = File.ReadAllBytes(r15SpoofSebak);
                // Spoof MPQ header wFormatVersion (offset 12..13) from 0 (v1) to 2 (v3) on a 32-byte v1 archive so non-ForceVersion1 Open fails
                r15SebakBytes[12] = 2;
                r15SebakBytes[13] = 0;
                File.WriteAllBytes(r15SpoofSebak, r15SebakBytes);
                MapArchiveEditor.CreateArchive(r15SpoofMap, 0, 16, 4096, new[] { (r15EditedPayload, "war3map.txt") });
                using (var r15Reopen = new MapArchiveEditor(r15SpoofMap, forceVersion1: false) { ReadOnly = false })
                {
                    string restoredFromEditor = r15Reopen.RestoreBackup();
                    string textAfterInstanceRestore = System.Text.Encoding.UTF8.GetString(r15Reopen.ReadEntry("war3map.txt"));
                    check(restoredFromEditor == r15SpoofSebak && r15Reopen.ForceVersion1 && textAfterInstanceRestore == "original-protected-payload",
                        "Round 15 MapArchiveEditor.RestoreBackup falls back to ForceVersion1 for spoofed-header .sebak and updates ForceVersion1");
                }
                MapArchiveEditor.CreateArchive(r15SpoofMap + ".v1tmp", 0, 16, 4096, new[] { (r15SamplePayload, "other.txt") });
                File.Move(r15SpoofMap + ".v1tmp", r15SpoofMap, overwrite: true);
                string restoredStatic = MapArchiveEditor.RestoreSebakFile(r15SpoofMap);
                using (var r15VerifySpoof = new MapArchiveEditor(r15SpoofMap, forceVersion1: true))
                {
                    check(restoredStatic == r15SpoofSebak &&
                          System.Text.Encoding.UTF8.GetString(r15VerifySpoof.ReadEntry("war3map.txt")) == "original-protected-payload",
                        "Round 15 MapArchiveEditor.RestoreSebakFile validates and restores spoofed-header .sebak backups");
                }

                // Round 15 (R15-11) & Round 16 (R16-14): SodaFatRuntime preserves oversized/locked legacy configs across repeated EnsureExtracted calls
                string r15SafeGame = Path.Combine(fixture, "r15_unmigrated_cfg_game");
                string r15SafeLocal = Path.Combine(fixture, "r15_unmigrated_cfg_local");
                Directory.CreateDirectory(Path.Combine(r15SafeGame, "war3launch", "bin"));
                File.WriteAllText(Path.Combine(r15SafeGame, "SodaFat.mix"), "stub");
                string r15OversizedEver = Path.Combine(r15SafeGame, "war3launch", "bin", "EverConfig.cfg");
                File.WriteAllText(r15OversizedEver, new string('X', 1024 * 1024 + 64));
                SodaFatRuntime.EnsureExtracted(r15SafeGame, r15SafeLocal);
                SodaFatRuntime.EnsureExtracted(r15SafeGame, r15SafeLocal);
                check(File.Exists(r15OversizedEver),
                    "Round 15/16 SodaFatRuntime.EnsureExtracted never deletes oversized legacy EverConfig.cfg even across repeated calls");

                string r16LockedGame = Path.Combine(fixture, "r16_locked_cfg_game");
                string r16LockedLocal = Path.Combine(fixture, "r16_locked_cfg_local");
                Directory.CreateDirectory(Path.Combine(r16LockedGame, "war3launch", "bin"));
                File.WriteAllText(Path.Combine(r16LockedGame, "SodaFat.mix"), "stub");
                string r16LockedEver = Path.Combine(r16LockedGame, "war3launch", "bin", "EverConfig.cfg");
                const string r16CustomEverText = "[MapTest]\r\nLaunchRenderingEngine = Direct3D 9\r\nUserName = R16User\r\n";
                File.WriteAllText(r16LockedEver, r16CustomEverText);
                using (new FileStream(r16LockedEver, FileMode.Open, FileAccess.ReadWrite, FileShare.None))
                {
                    SodaFatRuntime.EnsureExtracted(r16LockedGame, r16LockedLocal);
                }
                bool sparedDuringLock = File.Exists(r16LockedEver);
                string r16RuntimeDir = SodaFatRuntime.EnsureExtracted(r16LockedGame, r16LockedLocal);
                string r16MigratedText = File.ReadAllText(Path.Combine(r16RuntimeDir, "bin", "EverConfig.cfg"));
                check(sparedDuringLock && r16MigratedText == r16CustomEverText && !Directory.Exists(Path.Combine(r16LockedGame, "war3launch")),
                    "Round 16 SodaFatRuntime.EnsureExtracted spares transiently locked EverConfig.cfg on Call #1 and migrates it over default template on Call #2");

                // Round 15 (R15-12 & R15-13): MapArchiveNative bounds checks and unsigned+attributes MpqSign regeneration
                string r15BoundsPath = Path.Combine(r15MapDir, "bounds_invalid.mpq");
                uint errCreateOverflow = MapArchiveNative.Create(r15BoundsPath, 0, 0x08000000u, 4096, out var badCreate1);
                badCreate1?.Dispose();
                uint errCreateZeroSector = MapArchiveNative.Create(r15BoundsPath, 0, 16, 0, out var badCreate2);
                badCreate2?.Dispose();
                string r15SignAttrMap = Path.Combine(r15MapDir, "unsigned_with_attr.mpq");
                MapArchiveEditor.CreateArchive(r15SignAttrMap, 0, 16, 4096, new[] { (r15SamplePayload, "war3map.txt") });
                uint errMaxZero = 0, errMaxOver = 0;
                uint errInfoHet = 0, errInfoBet = 0, errInfoFileEntry = 0;
                uint errPseudoWrite = 0, errPseudoRecomp = 0, errPseudoRemove = 0;
                lock (MapArchiveNative.Gate)
                {
                    if (MapArchiveNative.Open(r15SignAttrMap, 0, out var hBounds) == 0)
                    {
                        using (hBounds)
                        {
                            errMaxZero = MapArchiveNative.MaxFiles(hBounds, 0);
                            errMaxOver = MapArchiveNative.MaxFiles(hBounds, 0x08000001u);
                            errInfoHet = MapArchiveNative.Info(hBounds, 11u, new byte[16], 16u, out _);
                            errInfoBet = MapArchiveNative.Info(hBounds, 15u, new byte[16], 16u, out _);
                            errInfoFileEntry = MapArchiveNative.Info(hBounds, 41u, new byte[64], 64u, out _);
                        }
                    }
                }
                using (var r15SignEd = new MapArchiveEditor(r15SignAttrMap) { ReadOnly = false })
                {
                    r15SignEd.UpdateAttributes();
                    r15SignEd.AddWeakSignature();
                    uint verifyErr = r15SignEd.VerifySignature();
                    string signedPayload = System.Text.Encoding.UTF8.GetString(r15SignEd.ReadEntry("war3map.txt"));
                    check(errCreateOverflow == 87u && errCreateZeroSector == 87u &&
                          errMaxZero == 87u && errMaxOver == 87u &&
                          verifyErr == 2u && signedPayload == "original-protected-payload",
                        "Round 15 MapArchiveNative rejects overflow/zero-sector parameters and regenerates (attributes) when signing an unsigned archive");

                    // Round 16 (R16-07 & R16-09): Recompress succeeds on archive with (attributes)+(signature), MpqInfo blocks pointer/file info classes, and pseudo-name internal entries are rejected
                    r15SignEd.Recompress(CancellationToken.None);
                    string afterRecompressPayload = System.Text.Encoding.UTF8.GetString(r15SignEd.ReadEntry("war3map.txt"));
                    check(afterRecompressPayload == "original-protected-payload" &&
                          errInfoHet == 87u && errInfoBet == 87u && errInfoFileEntry == 87u,
                        "Round 16 MapArchiveNative preserves (attributes)/(signature) names during Recompress and rejects pointer/file-level SFileInfoClass in MpqInfo");
                }
                // Test pseudo-filename internal entry guard when opened with MPQ_OPEN_NO_LISTFILE | MPQ_OPEN_NO_ATTRIBUTES (0x00030000):
                string r16PseudoMap = Path.Combine(r15MapDir, "pseudo_internal_guard.mpq");
                File.Copy(r15SignAttrMap, r16PseudoMap, overwrite: true);
                lock (MapArchiveNative.Gate)
                {
                    if (MapArchiveNative.Open(r16PseudoMap, 0x00030000u, out var hNoList) == 0)
                    {
                        using (hNoList)
                        {
                            MapArchiveNative.Writable(hNoList);
                            var pseudoNames = new List<string>();
                            MapArchiveNative.List(hNoList, (namePtr, _, _, _, _, _, _) =>
                            {
                                string nm = Marshal.PtrToStringUTF8(namePtr) ?? "";
                                if (nm.StartsWith("File0000", StringComparison.Ordinal))
                                    pseudoNames.Add(nm);
                            });
                            bool sawInternalRejection = false;
                            for (int pi = pseudoNames.Count - 1; pi >= 0; pi--)
                            {
                                string pn = pseudoNames[pi];
                                uint wErr = MapArchiveNative.Write(hNoList, pn, 0, r15SamplePayload, 1u);
                                if (wErr == 10003u) // ERROR_INTERNAL_FILE
                                {
                                    errPseudoWrite = wErr;
                                    errPseudoRecomp = MapArchiveNative.RecompressEntry(hNoList, pn, 0, r15SamplePayload);
                                    errPseudoRemove = MapArchiveNative.Remove(hNoList, pn, 0);
                                    sawInternalRejection = true;
                                    break;
                                }
                            }
                            check(sawInternalRejection && errPseudoWrite == 10003u && errPseudoRecomp == 10003u && errPseudoRemove == 10003u,
                                "Round 16 MapArchiveNative rejects pseudo-filename MpqWrite/MpqRecompress/MpqRemove on internal MPQ metadata entries with ERROR_INTERNAL_FILE");
                        }
                    }
                }

                // Round 16 (R16-15 & R16-16): SharedChat <-> Wfe.QuickChat/QuickChatBindings sync and MapEditorPage forceVersionBox sync
                string r16ChatDir = Path.Combine(fixture, "r16_shared_chat_sync");
                Directory.CreateDirectory(r16ChatDir);
                string r16CfgPath = Path.Combine(r16ChatDir, "config.json");
                var r16InitCfg = ConfigValidator.GetDefaultConfig();
                r16InitCfg.Name = "R16Player";
                r16InitCfg.Cheat = true;
                r16InitCfg.Wfe.QuickChat = false;
                r16InitCfg.Wfe.QuickChatBindings = [new() { Key = "F10", Message = "" }];
                r16InitCfg.SharedChat = new SharedChatSettings
                {
                    NativeSendToAll = false,
                    Bindings = [new SharedChatBinding { Name = "測試發話", Backend = 1, Key = "F9", Text = "集火目標", Enabled = false }]
                };
                var r16CfgSvc = new ConfigService(new Quiet(), r16CfgPath);
                Pump(r16CfgSvc.SaveConfigAsync(r16InitCfg));
                var r16Vm = new MainViewModel(new NoVpn(), r16CfgSvc, new SaveableGame(r16ChatDir), new Quiet(), r16ChatDir);
                PumpUntil(() => !r16Vm.IsLoading && r16Vm.SharedChat != null);
                // Enable the native chat row on SharedChat (as ChatPage does):
                r16Vm.SharedChat!.Bindings[0].Enabled = true;
                bool uncommittedChatExcludedFromHotReload = !r16Vm.HasUnsavedSettings();
                var overviewItems = HotkeySettingsPage.BuildHotkeyOverview(r16Vm);
                bool overviewShowsActiveNative = overviewItems.Any(i => i.Feature.Contains("測試發話", StringComparison.Ordinal) && i.IsActive);
                var inputDraft = r16Vm.InputDraft();
                inputDraft.Wfe.UtilityClearMessagesKey = "F9";
                bool conflictDetectedOnDraft = SharedHotkeyOwnership.Conflict(inputDraft) != null;
                Pump(r16Vm.SaveSharedSettingsAsync());
                var r16ReloadedCfg = r16CfgSvc.LoadConfigAsync().GetAwaiter().GetResult();
                check(uncommittedChatExcludedFromHotReload &&
                      overviewShowsActiveNative &&
                      conflictDetectedOnDraft &&
                      r16Vm.Wfe.QuickChat &&
                      r16ReloadedCfg.Wfe.QuickChat &&
                      !r16ReloadedCfg.Wfe.QuickChatSendToAll &&
                      r16ReloadedCfg.Wfe.QuickChatBindings.Count == 1 &&
                      r16ReloadedCfg.Wfe.QuickChatBindings[0].Key == "F9" &&
                      r16ReloadedCfg.Wfe.QuickChatBindings[0].Message == "集火目標",
                    "Round 16 MainViewModel projects SharedChat native rows onto Wfe.QuickChat/QuickChatBindings across InputDraft, HotkeySettingsPage, and Save without stale-binding deadlock");

                var r16EditorPage = new MapEditorPage();
                bool openForcedOk = false, openNormalOk = false, boxTrueWhenForced = false, boxFalseWhenNormal = false;
                var forceBox = (System.Windows.Controls.CheckBox)Field(r16EditorPage, "forceVersionBox");
                var tOpen1 = r16EditorPage.OpenArchiveAsync(r15SignAttrMap, forceVersion1: true);
                Pump(tOpen1);
                openForcedOk = tOpen1.Result;
                boxTrueWhenForced = forceBox.IsChecked == true;
                var tOpen2 = r16EditorPage.OpenArchiveAsync(r15SignAttrMap, forceVersion1: false);
                Pump(tOpen2);
                openNormalOk = tOpen2.Result;
                boxFalseWhenNormal = forceBox.IsChecked == false;
                r16EditorPage.Dispose();
                check(openForcedOk && boxTrueWhenForced && openNormalOk && boxFalseWhenNormal,
                    "Round 16 MapEditorPage.OpenArchiveAsync synchronizes forceVersionBox.IsChecked with editor.ForceVersion1");

                // Round 17 (R17-09, R17-10, R17-11): MapArchiveNative dangling hash slot protection, 0-byte named MpqWrite MD5, and 8-bit Platform LCID preservation
                string r17ZeroFile = Path.Combine(r15MapDir, "empty_zero.bin");
                File.WriteAllBytes(r17ZeroFile, Array.Empty<byte>());
                string r17SecondFile = Path.Combine(r15MapDir, "second_payload.txt");
                File.WriteAllText(r17SecondFile, "second-file-intact");
                string r17ZeroAttrMap = Path.Combine(r15MapDir, "r17_zero_md5_and_platform.mpq");
                MapArchiveEditor.CreateArchive(r17ZeroAttrMap, 0, 16, 4096, new[] { (r15SamplePayload, "war3map.txt") });
                bool r17ZeroMd5Ok = false;
                bool r17PlatformOk = false;
                lock (MapArchiveNative.Gate)
                {
                    if (MapArchiveNative.Open(r17ZeroAttrMap, 0, out var hR17) == 0)
                    {
                        using (hR17)
                        {
                            uint attrInit = MapArchiveNative.Attributes(hR17);
                            uint flush1 = MapArchiveNative.Flush(hR17);
                            // Overwrite non-empty "war3map.txt" with 0-byte file via named MpqWrite and update attributes:
                            uint writeZero = MapArchiveNative.Write(hR17, "war3map.txt", 0, r17ZeroFile, 0);
                            uint attrAfterZero = MapArchiveNative.Attributes(hR17);
                            uint flush2 = MapArchiveNative.Flush(hR17);
                            byte[] attrBytes = new byte[4096];
                            uint attrReadErr = MapArchiveNative.Read(hR17, "(attributes)", 0, attrBytes, (uint)attrBytes.Length, out uint attrLen);
                            byte[] emptyMd5 = Convert.FromHexString("D41D8CD98F00B204E9800998ECF8427E");
                            r17ZeroMd5Ok = attrInit == 0 && flush1 == 0 && writeZero == 0 && attrAfterZero == 0 && flush2 == 0 &&
                                           attrReadErr == 0 && attrBytes.AsSpan(0, (int)attrLen).IndexOf(emptyMd5) >= 0;

                            // Platform LCID preservation: Locale 0x0409 Platform 0 (0x00000409) vs Platform 1 (0x00010409)
                            uint wPlat0 = MapArchiveNative.Write(hR17, "plat_target.txt", 0x00000409u, r15SamplePayload, 0);
                            uint wPlat1 = MapArchiveNative.Write(hR17, "plat_source.txt", 0x00010409u, r17SecondFile, 0);
                            uint renPlat1 = MapArchiveNative.Rename(hR17, "plat_source.txt", "plat_target.txt", 0x00010409u);
                            uint flush3 = MapArchiveNative.Flush(hR17);
                            byte[] buf0 = new byte[128], buf1 = new byte[128];
                            uint rPlat0 = MapArchiveNative.Read(hR17, "plat_target.txt", 0x00000409u, buf0, (uint)buf0.Length, out uint len0);
                            uint rPlat1 = MapArchiveNative.Read(hR17, "plat_target.txt", 0x00010409u, buf1, (uint)buf1.Length, out uint len1);
                            r17PlatformOk = wPlat0 == 0 && wPlat1 == 0 && renPlat1 == 0 && flush3 == 0 &&
                                            rPlat0 == 0 && System.Text.Encoding.UTF8.GetString(buf0, 0, (int)len0) == "original-protected-payload" &&
                                            rPlat1 == 0 && System.Text.Encoding.UTF8.GetString(buf1, 0, (int)len1) == "second-file-intact";
                        }
                    }
                }
                check(r17ZeroMd5Ok && r17PlatformOk,
                    "Round 17 MapArchiveNative finalizes empty-file MD5 on 0-byte named MpqWrite and preserves 8-bit Platform in LCID hash lookups/renames");

                // Dangling hash entry test (R17-09): test both (A) block entry with dwFlags == 0 (< dwBlockTableSize, name still in listfile)
                // and (B) hash entry pointing to first unpopulated file-table slot (dwBlockIndex == dwBlockTableSize < dwFileTableSize).
                static uint[] BuildStormCryptTable()
                {
                    uint[] tbl = new uint[0x500];
                    uint seed = 0x00100001;
                    for (uint idx1 = 0; idx1 < 0x100; idx1++)
                    {
                        uint idx2 = idx1;
                        for (int i = 0; i < 5; i++, idx2 += 0x100)
                        {
                            seed = (seed * 125 + 3) % 0x2AAAAB;
                            uint t1 = (seed & 0xFFFF) << 16;
                            seed = (seed * 125 + 3) % 0x2AAAAB;
                            tbl[idx2] = t1 | (seed & 0xFFFF);
                        }
                    }
                    return tbl;
                }
                uint[] stormTbl = BuildStormCryptTable();
                uint HashMpq(string s, uint offset)
                {
                    uint seed1 = 0x7FED7FED, seed2 = 0xEEEEEEEE;
                    foreach (char ch in s)
                    {
                        uint uc = char.ToUpperInvariant(ch);
                        seed1 = stormTbl[offset + uc] ^ (seed1 + seed2);
                        seed2 = uc + seed1 + seed2 + (seed2 << 5) + 3;
                    }
                    return seed1;
                }
                void CryptBlock(Span<byte> data, uint key, bool decrypt)
                {
                    uint seed = 0xEEEEEEEE;
                    for (int off = 0; off + 4 <= data.Length; off += 4)
                    {
                        seed += stormTbl[0x400 + (key & 0xFF)];
                        uint plainOrCipher = BitConverter.ToUInt32(data.Slice(off, 4));
                        uint outWord = plainOrCipher ^ (key + seed);
                        uint plainWord = decrypt ? outWord : plainOrCipher;
                        key = ((~key << 21) + 0x11111111u) | (key >> 11);
                        seed = plainWord + seed + (seed << 5) + 3;
                        BitConverter.TryWriteBytes(data.Slice(off, 4), outWord);
                    }
                }

                // Case A: zero ghost.txt's TMPQBlock.dwFlags on disk while its hash entry and (listfile) entry remain intact
                string r17DanglingMapA = Path.Combine(r15MapDir, "r17_dangling_block_zero.mpq");
                MapArchiveEditor.CreateArchive(r17DanglingMapA, 0, 16, 4096, new[] { (r15SamplePayload, "keep.txt"), (r17SecondFile, "ghost.txt") });
                uint ghostBlockIdxA = uint.MaxValue;
                lock (MapArchiveNative.Gate)
                {
                    if (MapArchiveNative.Open(r17DanglingMapA, 0, out var hPrepA) == 0)
                    {
                        using (hPrepA)
                        {
                            MapArchiveNative.List(hPrepA, (namePtr, _, _, _, blkIdx, _, _) =>
                            {
                                if (Marshal.PtrToStringUTF8(namePtr) == "ghost.txt") ghostBlockIdxA = blkIdx;
                            });
                        }
                    }
                }
                {
                    byte[] rawMpqA = File.ReadAllBytes(r17DanglingMapA);
                    int btPosA = BitConverter.ToInt32(rawMpqA, 20);
                    int btEntriesA = BitConverter.ToInt32(rawMpqA, 28);
                    uint btKey = HashMpq("(block table)", 0x300);
                    Span<byte> btSpan = rawMpqA.AsSpan(btPosA, btEntriesA * 16);
                    CryptBlock(btSpan, btKey, decrypt: true);
                    BitConverter.TryWriteBytes(btSpan.Slice((int)ghostBlockIdxA * 16 + 12, 4), 0u); // clear MPQ_FILE_EXISTS
                    CryptBlock(btSpan, btKey, decrypt: false);
                    File.WriteAllBytes(r17DanglingMapA, rawMpqA);
                }

                // Case B: remove ghost.txt + flush (compacting block table), then point its hash entry at dwBlockTableSize (< dwFileTableSize)
                string r17DanglingMap = Path.Combine(r15MapDir, "r17_dangling_hash.mpq");
                MapArchiveEditor.CreateArchive(r17DanglingMap, 0, 16, 4096, new[] { (r15SamplePayload, "keep.txt"), (r17SecondFile, "ghost.txt") });
                uint ghostHashIdx = uint.MaxValue;
                lock (MapArchiveNative.Gate)
                {
                    if (MapArchiveNative.Open(r17DanglingMap, 0, out var hPrep) == 0)
                    {
                        using (hPrep)
                        {
                            MapArchiveNative.List(hPrep, (namePtr, _, _, _, _, hIdx, _) =>
                            {
                                if (Marshal.PtrToStringUTF8(namePtr) == "ghost.txt") ghostHashIdx = hIdx;
                            });
                            MapArchiveNative.Remove(hPrep, "ghost.txt", 0);
                            MapArchiveNative.Flush(hPrep);
                        }
                    }
                }
                {
                    byte[] rawMpq = File.ReadAllBytes(r17DanglingMap);
                    int htPos = BitConverter.ToInt32(rawMpq, 16);
                    int htEntries = BitConverter.ToInt32(rawMpq, 24);
                    uint btEntries = BitConverter.ToUInt32(rawMpq, 28); // first !MPQ_FILE_EXISTS slot in pFileTable[0..15]
                    uint htKey = HashMpq("(hash table)", 0x300);
                    Span<byte> htSpan = rawMpq.AsSpan(htPos, htEntries * 16);
                    CryptBlock(htSpan, htKey, decrypt: true);
                    int entryOff = (int)ghostHashIdx * 16;
                    BitConverter.TryWriteBytes(htSpan.Slice(entryOff + 0, 4), HashMpq("ghost.txt", 0x100));
                    BitConverter.TryWriteBytes(htSpan.Slice(entryOff + 4, 4), HashMpq("ghost.txt", 0x200));
                    BitConverter.TryWriteBytes(htSpan.Slice(entryOff + 8, 4), 0u);
                    BitConverter.TryWriteBytes(htSpan.Slice(entryOff + 12, 4), btEntries);
                    CryptBlock(htSpan, htKey, decrypt: false);
                    File.WriteAllBytes(r17DanglingMap, rawMpq);
                }

                bool VerifyDanglingWriteAndReopen(string mapFile)
                {
                    bool ok = false;
                    lock (MapArchiveNative.Gate)
                    {
                        if (MapArchiveNative.Open(mapFile, 0, out var hDang) == 0)
                        {
                            using (hDang)
                            {
                                uint wNew = MapArchiveNative.Write(hDang, "brand_new.txt", 0, r17SecondFile, 0);
                                uint flNew = MapArchiveNative.Flush(hDang);
                                ok = (wNew == 0 && flNew == 0);
                            }
                        }
                        if (ok && MapArchiveNative.Open(mapFile, 0, out var hReopen) == 0)
                        {
                            using (hReopen)
                            {
                                byte[] bNew = new byte[128], bKeep = new byte[128], bGhost = new byte[128];
                                uint rNew = MapArchiveNative.Read(hReopen, "brand_new.txt", 0, bNew, (uint)bNew.Length, out uint lNew);
                                uint rKeep = MapArchiveNative.Read(hReopen, "keep.txt", 0, bKeep, (uint)bKeep.Length, out uint lKeep);
                                uint rGhost = MapArchiveNative.Read(hReopen, "ghost.txt", 0, bGhost, (uint)bGhost.Length, out _);
                                uint wReplace = MapArchiveNative.Write(hReopen, "brand_new.txt", 0, r15SamplePayload, 0);
                                ok = rNew == 0 &&
                                     System.Text.Encoding.UTF8.GetString(bNew, 0, (int)lNew) == "second-file-intact" &&
                                     rKeep == 0 &&
                                     System.Text.Encoding.UTF8.GetString(bKeep, 0, (int)lKeep) == "original-protected-payload" &&
                                     rGhost != 0 &&
                                     wReplace == 0;
                            }
                        }
                    }
                    return ok;
                }
                bool r17DanglingSafe = VerifyDanglingWriteAndReopen(r17DanglingMapA) && VerifyDanglingWriteAndReopen(r17DanglingMap);
                check(r17DanglingSafe,
                    "Round 17 MapArchiveNative AllocateFileEntry skips blocks referenced by dangling classic hash entries without resurrecting ghost aliases or corrupting new files");

                // Round 17 (R17-13 & R17-14): LegacyMemoryOptimizationMigration.BackupIntegratedWar3Launch migrates soda_chat_state.json, overwrites default templates, and spares locked configs
                string r17MigGame = Path.Combine(fixture, "r17_installer_war3launch_mig");
                string r17MigLocal = Path.Combine(fixture, "r17_installer_localappdata");
                string r17LaunchDir = Path.Combine(r17MigGame, "war3launch");
                Directory.CreateDirectory(Path.Combine(r17LaunchDir, "bin"));
                Directory.CreateDirectory(Path.Combine(r17LaunchDir, "plugin", "warcraft3"));
                Directory.CreateDirectory(Path.Combine(r17LaunchDir, "War3Chat"));
                File.WriteAllText(Path.Combine(r17LaunchDir, "bin", "YDWEConfig.exe"), "stub-ydwe");
                string r17CustomEver = "[MapTest]\r\nLaunchRenderingEngine = Direct3D 9\r\nUserName = R17Migrated\r\n";
                string r17CustomPlug = "[Enable]\r\nyd_lua_engine.dll = 0\r\n";
                string r17CustomChat = "{\"config\":{\"paste_delay\":0.2,\"enter_delay\":0.05,\"max_line_length\":90,\"enable_chat_mode\":true},\"hotkeys\":[]}";
                File.WriteAllText(Path.Combine(r17LaunchDir, "bin", "EverConfig.cfg"), r17CustomEver);
                string r17PlugSrc = Path.Combine(r17LaunchDir, "plugin", "warcraft3", "config.cfg");
                File.WriteAllText(r17PlugSrc, r17CustomPlug);
                File.WriteAllText(Path.Combine(r17LaunchDir, "War3Chat", "soda_chat_state.json"), r17CustomChat);
                // Pre-populate runtimeCache with default template to ensure BackupIntegratedWar3Launch overwrites default templates:
                string r17RuntimeCache = war3apienvWPF.LegacyMemoryOptimizationMigration.GetEmbeddedRuntimeDirectory(r17MigGame, r17MigLocal);
                Directory.CreateDirectory(Path.Combine(r17RuntimeCache, "bin"));
                File.WriteAllText(Path.Combine(r17RuntimeCache, "bin", "EverConfig.cfg"), WarcraftService.DefaultEverConfig);
                // Lock plugin config.cfg during Call #1:
                using (new FileStream(r17PlugSrc, FileMode.Open, FileAccess.ReadWrite, FileShare.None))
                {
                    war3apienvWPF.LegacyMemoryOptimizationMigration.BackupIntegratedWar3Launch(r17MigGame, r17MigLocal);
                }
                bool r17ChatMigrated = File.Exists(Path.Combine(r17MigGame, "soda_chat_state.json")) &&
                                       File.ReadAllText(Path.Combine(r17MigGame, "soda_chat_state.json")) == r17CustomChat;
                bool r17EverOverwroteDefault = File.ReadAllText(Path.Combine(r17RuntimeCache, "bin", "EverConfig.cfg")) == r17CustomEver;
                bool r17LockedPlugSpared = File.Exists(r17PlugSrc);
                // Unlock and run Call #2:
                war3apienvWPF.LegacyMemoryOptimizationMigration.BackupIntegratedWar3Launch(r17MigGame, r17MigLocal);
                bool r17PlugRecoveredOnCall2 = File.Exists(Path.Combine(r17RuntimeCache, "plugin", "warcraft3", "config.cfg")) &&
                                               File.ReadAllText(Path.Combine(r17RuntimeCache, "plugin", "warcraft3", "config.cfg")) == r17CustomPlug &&
                                               !Directory.Exists(r17LaunchDir);
                check(r17ChatMigrated && r17EverOverwroteDefault && r17LockedPlugSpared && r17PlugRecoveredOnCall2,
                    "Round 17 LegacyMemoryOptimizationMigration.BackupIntegratedWar3Launch migrates soda_chat_state.json, overwrites default templates, and spares transiently locked configs");

                // Round 18 (R18-05): MpqExtract rejects truncated EOF archives without leaving partial target files
                string r18TruncMap = Path.Combine(fixture, "r18_trunc_extract.mpq");
                string r18BigSrc = Path.Combine(fixture, "r18_big_src.bin");
                string r18ExtractOut = Path.Combine(fixture, "r18_extracted_out.bin");
                byte[] r18BigBytes = Enumerable.Range(0, 8192).Select(i => (byte)(i * 31 + 7)).ToArray();
                File.WriteAllBytes(r18BigSrc, r18BigBytes);
                lock (MapArchiveNative.Gate)
                {
                    if (MapArchiveNative.Create(r18TruncMap, 0, 16, 4096, out var hTr) == 0)
                    {
                        using (hTr)
                        {
                            MapArchiveNative.Write(hTr, "payload.bin", 0, r18BigSrc, 0);
                            MapArchiveNative.Flush(hTr);
                        }
                    }
                }
                {
                    // Rewrite payload.bin as uncompressed and move hash/block tables before payload, or truncate raw sector bytes at EOF:
                    byte[] rawTr = File.ReadAllBytes(r18TruncMap);
                    uint btPosTr = BitConverter.ToUInt32(rawTr, 20);
                    uint btCntTr = BitConverter.ToUInt32(rawTr, 28);
                    byte[] btTr = rawTr.AsSpan((int)btPosTr, (int)(btCntTr * 16)).ToArray();
                    CryptBlock(btTr, HashMpq("(block table)", 0x300), decrypt: true);
                    uint payloadOff = BitConverter.ToUInt32(btTr, 0);
                    uint payloadCmp = BitConverter.ToUInt32(btTr, 4);
                    // Point payload.bin's dwFilePos to archive_end - (payloadCmp / 2) so reading payload.bin hits physical EOF mid-stream!
                    uint eofShortPos = (uint)rawTr.Length - (payloadCmp / 2 + 1);
                    BitConverter.TryWriteBytes(btTr.AsSpan(0, 4), eofShortPos);
                    CryptBlock(btTr, HashMpq("(block table)", 0x300), decrypt: false);
                    Buffer.BlockCopy(btTr, 0, rawTr, (int)btPosTr, btTr.Length);
                    File.WriteAllBytes(r18TruncMap, rawTr);
                }
                bool r18ExtractRejected = false;
                lock (MapArchiveNative.Gate)
                {
                    if (MapArchiveNative.Open(r18TruncMap, 0x0100 /* MPQ_OPEN_READ_ONLY */, out var hTrOpen) == 0)
                    {
                        using (hTrOpen)
                        {
                            uint extErr = MapArchiveNative.Extract(hTrOpen, "payload.bin", 0, r18ExtractOut);
                            r18ExtractRejected = (extErr != 0) && !File.Exists(r18ExtractOut);
                        }
                    }
                }
                check(r18ExtractRejected,
                    "Round 18 MapArchiveNative MpqExtract rejects truncated EOF reads and deletes partial output files");

                // Round 18 (R18-06): LoadExtTable rejects undersized 12-byte HET/BET extended headers before callers read TMPQHetHeader/TMPQBetHeader
                string r18HetUndersizedMap = Path.Combine(fixture, "r18_het_12byte.mpq");
                lock (MapArchiveNative.Gate)
                {
                    if (MapArchiveNative.Create(r18HetUndersizedMap, 3 /* MPQ_FORMAT_VERSION_4 */, 16, 4096, out var hV4) == 0)
                    {
                        using (hV4)
                        {
                            MapArchiveNative.Write(hV4, "v4.txt", 0, r15SamplePayload, 0);
                            MapArchiveNative.Flush(hV4);
                        }
                    }
                }
                {
                    byte[] rawV4 = File.ReadAllBytes(r18HetUndersizedMap);
                    // Append a 12-byte TMPQExtHeader ('HET\x1A', version=1, dwDataSize=0) before the end of the file
                    // and point HetTablePos64 (offset 0x40) + HetTableSize64 (offset 0x68) to those 12 bytes, plus pad trailing byte so pos+size < FileSize:
                    ulong hetOff = (ulong)rawV4.Length;
                    byte[] ext12 = new byte[16];
                    BitConverter.TryWriteBytes(ext12.AsSpan(0, 4), 0x1A544548u); // HET_TABLE_SIGNATURE
                    BitConverter.TryWriteBytes(ext12.AsSpan(4, 4), 1u);
                    BitConverter.TryWriteBytes(ext12.AsSpan(8, 4), 0u);          // dwDataSize = 0 (< 32)
                    byte[] combined = new byte[rawV4.Length + ext12.Length];
                    Buffer.BlockCopy(rawV4, 0, combined, 0, rawV4.Length);
                    Buffer.BlockCopy(ext12, 0, combined, rawV4.Length, ext12.Length);
                    BitConverter.TryWriteBytes(combined.AsSpan(0x40, 8), hetOff);
                    BitConverter.TryWriteBytes(combined.AsSpan(0x68, 8), 12UL);
                    BitConverter.TryWriteBytes(combined.AsSpan(0x30, 8), (ulong)combined.Length);
                    // Recompute MPQ v4 header MD5 (bytes 0..0xBC -> digest at 0xBC..0xCB):
                    byte[] hdrMd5 = System.Security.Cryptography.MD5.HashData(combined.AsSpan(0, 0xBC));
                    Buffer.BlockCopy(hdrMd5, 0, combined, 0xBC, 16);
                    // Also compute MD5_HetTable (offset 0xAC..0xBB) over the 12-byte HET block:
                    byte[] hetMd5 = System.Security.Cryptography.MD5.HashData(ext12.AsSpan(0, 12));
                    Buffer.BlockCopy(hetMd5, 0, combined, 0xAC, 16);
                    hdrMd5 = System.Security.Cryptography.MD5.HashData(combined.AsSpan(0, 0xBC));
                    Buffer.BlockCopy(hdrMd5, 0, combined, 0xBC, 16);
                    File.WriteAllBytes(r18HetUndersizedMap, combined);
                }
                bool r18Het12Safe = false;
                lock (MapArchiveNative.Gate)
                {
                    uint openV4 = MapArchiveNative.Open(r18HetUndersizedMap, 0x0100, out var hOpenV4);
                    if (openV4 != 0)
                    {
                        r18Het12Safe = true;
                    }
                    else
                    {
                        using (hOpenV4)
                        {
                            byte[] hetHdrBuf = new byte[64];
                            uint infoErr = MapArchiveNative.Info(hOpenV4, 3 /* SFileMpqHetHeader */, hetHdrBuf, (uint)hetHdrBuf.Length, out _);
                            r18Het12Safe = (infoErr != 0);
                        }
                    }
                }
                check(r18Het12Safe,
                    "Round 18 MapArchiveNative LoadExtTable rejects undersized 12-byte HET/BET headers without heap over-read");

                // Round 18 (R18-07): MpqCompact refreshes (attributes) when compacting deleted block holes and rolls back on mid-compact failure
                string r18AttrCompactMap = Path.Combine(fixture, "r18_attr_compact.mpq");
                lock (MapArchiveNative.Gate)
                {
                    if (MapArchiveNative.Create(r18AttrCompactMap, 0, 16, 4096, out var hAc) == 0)
                    {
                        using (hAc)
                        {
                            MapArchiveNative.Write(hAc, "hole.txt", 0, r15SamplePayload, 0);
                            MapArchiveNative.Write(hAc, "keep_after_hole.txt", 0, r17SecondFile, 0);
                            MapArchiveNative.Sign(hAc); // creates weak signature & flushes
                            MapArchiveNative.Flush(hAc);
                        }
                    }
                }
                // Add an (attributes) file via raw MPQ write? Wait: MpqCreate sets dwFileFlags1 only; let's synthesize a valid v100 (attributes) file or test via SFileCreateArchive attributes!
                // Even simpler: write a valid v100 (attributes) file (version=100, flags=1 [CRC32], + N*4 bytes CRC32) before adding hole, then clear hole.txt's TMPQBlock.dwFlags on disk!
                {
                    // First add "(attributes)" as a normal file in a temp file? MpqWrite blocks internal names, so create an archive, write "attr_placeholder", rename its hash in raw hash table to "(attributes)"!
                    string r18AttrSeed = Path.Combine(fixture, "r18_attr_seed.bin");
                    // Total blocks once hole.txt, keep_after_hole.txt, attr_placeholder, and (listfile) exist = 4 blocks:
                    byte[] attrBytes = new byte[8 + 4 * 4];
                    BitConverter.TryWriteBytes(attrBytes.AsSpan(0, 4), 100u); // MPQ_ATTRIBUTES_V1
                    BitConverter.TryWriteBytes(attrBytes.AsSpan(4, 4), 0u);   // dwFlags = 0 (valid header, 0 per-entry arrays? Wait: StormLib checks header + arrays; flags=1 has 4 CRC32 DWORDs!)
                    BitConverter.TryWriteBytes(attrBytes.AsSpan(4, 4), 1u);   // MPQ_ATTRIBUTE_CRC32
                    File.WriteAllBytes(r18AttrSeed, attrBytes);
                    File.Delete(r18AttrCompactMap);
                    lock (MapArchiveNative.Gate)
                    {
                        if (MapArchiveNative.Create(r18AttrCompactMap, 0, 16, 4096, out var hAc2) == 0)
                        {
                            using (hAc2)
                            {
                                MapArchiveNative.Write(hAc2, "hole.txt", 0, r15SamplePayload, 0);
                                MapArchiveNative.Write(hAc2, "keep_after_hole.txt", 0, r17SecondFile, 0);
                                MapArchiveNative.Write(hAc2, "__attr_seed__", 0, r18AttrSeed, 0);
                                MapArchiveNative.Flush(hAc2);
                            }
                        }
                    }
                    byte[] rawAc = File.ReadAllBytes(r18AttrCompactMap);
                    uint htPosAc = BitConverter.ToUInt32(rawAc, 16);
                    uint btPosAc = BitConverter.ToUInt32(rawAc, 20);
                    uint htCntAc = BitConverter.ToUInt32(rawAc, 24);
                    uint btCntAc = BitConverter.ToUInt32(rawAc, 28);
                    var htSpanAc = rawAc.AsSpan((int)htPosAc, (int)(htCntAc * 16));
                    var btSpanAc = rawAc.AsSpan((int)btPosAc, (int)(btCntAc * 16));
                    CryptBlock(htSpanAc, HashMpq("(hash table)", 0x300), decrypt: true);
                    CryptBlock(btSpanAc, HashMpq("(block table)", 0x300), decrypt: true);
                    // Clear hole.txt (block 0) dwFlags and mark its hash entry deleted (0xFFFFFFFE):
                    uint holeHa = HashMpq("hole.txt", 0x100), holeHb = HashMpq("hole.txt", 0x200);
                    uint seedHa = HashMpq("__attr_seed__", 0x100), seedHb = HashMpq("__attr_seed__", 0x200);
                    uint attrHa = HashMpq("(attributes)", 0x100), attrHb = HashMpq("(attributes)", 0x200);
                    uint attrSlot = HashMpq("(attributes)", 0x000) & (htCntAc - 1);
                    uint seedBlk = 0xFFFFFFFFu;
                    for (uint i = 0; i < htCntAc; i++)
                    {
                        int off = (int)(i * 16);
                        uint a = BitConverter.ToUInt32(htSpanAc.Slice(off, 4));
                        uint b = BitConverter.ToUInt32(htSpanAc.Slice(off + 4, 4));
                        uint blk = BitConverter.ToUInt32(htSpanAc.Slice(off + 12, 4));
                        if (a == holeHa && b == holeHb)
                        {
                            BitConverter.TryWriteBytes(btSpanAc.Slice((int)(blk * 16) + 12, 4), 0u);
                            htSpanAc.Slice(off, 16).Fill(0xFF);
                            BitConverter.TryWriteBytes(htSpanAc.Slice(off + 12, 4), 0xFFFFFFFEu);
                        }
                        else if (a == seedHa && b == seedHb)
                        {
                            seedBlk = blk;
                            htSpanAc.Slice(off, 16).Fill(0xFF);
                            BitConverter.TryWriteBytes(htSpanAc.Slice(off + 12, 4), 0xFFFFFFFEu);
                        }
                    }
                    // Insert (attributes) into its linear-probed hash slot pointing to seedBlk:
                    for (uint probe = 0; probe < htCntAc && seedBlk != 0xFFFFFFFFu; probe++)
                    {
                        int off = (int)(((attrSlot + probe) & (htCntAc - 1)) * 16);
                        uint blk = BitConverter.ToUInt32(htSpanAc.Slice(off + 12, 4));
                        if (blk == 0xFFFFFFFFu || blk == 0xFFFFFFFEu)
                        {
                            BitConverter.TryWriteBytes(htSpanAc.Slice(off, 4), attrHa);
                            BitConverter.TryWriteBytes(htSpanAc.Slice(off + 4, 4), attrHb);
                            BitConverter.TryWriteBytes(htSpanAc.Slice(off + 8, 4), 0u);
                            BitConverter.TryWriteBytes(htSpanAc.Slice(off + 12, 4), seedBlk);
                            break;
                        }
                    }
                    CryptBlock(htSpanAc, HashMpq("(hash table)", 0x300), decrypt: false);
                    CryptBlock(btSpanAc, HashMpq("(block table)", 0x300), decrypt: false);
                    File.WriteAllBytes(r18AttrCompactMap, rawAc);
                }
                bool r18CompactAttrReopenOk = false;
                lock (MapArchiveNative.Gate)
                {
                    if (MapArchiveNative.Open(r18AttrCompactMap, 0, out var hComp) == 0)
                    {
                        using (hComp)
                        {
                            uint cErr = MapArchiveNative.Compact(hComp);
                            uint fErr = MapArchiveNative.Flush(hComp);
                            r18CompactAttrReopenOk = (cErr == 0 && fErr == 0);
                        }
                    }
                    if (r18CompactAttrReopenOk && MapArchiveNative.Open(r18AttrCompactMap, 0, out var hReopenAc) == 0)
                    {
                        using (hReopenAc)
                        {
                            byte[] bufKeep = new byte[64];
                            uint rErr = MapArchiveNative.Read(hReopenAc, "keep_after_hole.txt", 0, bufKeep, (uint)bufKeep.Length, out uint rLen);
                            r18CompactAttrReopenOk = (rErr == 0 && System.Text.Encoding.UTF8.GetString(bufKeep, 0, (int)rLen) == "second-file-intact");
                        }
                    }
                    else
                    {
                        r18CompactAttrReopenOk = false;
                    }
                }
                check(r18CompactAttrReopenOk && !File.Exists(r18AttrCompactMap + ".tmp"),
                    "Round 18 MapArchiveNative MpqCompact invalidates stale (attributes) across block-table hole compaction so reopen succeeds without ERROR_BAD_FORMAT");

                // Round 18 (R18-08): MpqListFile skips internal names on aliased archives so real user names are not masked as (listfile)
                string r18AliasListMap = Path.Combine(fixture, "r18_alias_listfile.mpq");
                string r18ExtListFile = Path.Combine(fixture, "r18_external_listfile.txt");
                File.WriteAllText(r18ExtListFile, "(listfile)\r\nreal_aliased.txt\r\n");
                lock (MapArchiveNative.Gate)
                {
                    if (MapArchiveNative.Create(r18AliasListMap, 0, 16, 4096, out var hAl) == 0)
                    {
                        using (hAl)
                        {
                            MapArchiveNative.Write(hAl, "real_aliased.txt", 0, r15SamplePayload, 0);
                            MapArchiveNative.Flush(hAl);
                        }
                    }
                }
                {
                    // Alias "(listfile)" hash entry onto block 0 (same block as "real_aliased.txt"):
                    byte[] rawAl = File.ReadAllBytes(r18AliasListMap);
                    uint htPosAl = BitConverter.ToUInt32(rawAl, 16);
                    uint htCntAl = BitConverter.ToUInt32(rawAl, 24);
                    var htSpanAl = rawAl.AsSpan((int)htPosAl, (int)(htCntAl * 16));
                    CryptBlock(htSpanAl, HashMpq("(hash table)", 0x300), decrypt: true);
                    uint lfHa = HashMpq("(listfile)", 0x100), lfHb = HashMpq("(listfile)", 0x200);
                    for (uint i = 0; i < htCntAl; i++)
                    {
                        int off = (int)(i * 16);
                        if (BitConverter.ToUInt32(htSpanAl.Slice(off, 4)) == lfHa &&
                            BitConverter.ToUInt32(htSpanAl.Slice(off + 4, 4)) == lfHb)
                        {
                            BitConverter.TryWriteBytes(htSpanAl.Slice(off + 12, 4), 0u);
                        }
                    }
                    CryptBlock(htSpanAl, HashMpq("(hash table)", 0x300), decrypt: false);
                    File.WriteAllBytes(r18AliasListMap, rawAl);
                }
                var r18ListedDefault = new List<string>();
                var r18ListedNoLf = new List<string>();
                lock (MapArchiveNative.Gate)
                {
                    File.WriteAllText(r18ExtListFile, "(listfile)\r\nreal_aliased.txt\r\n");
                    if (MapArchiveNative.Open(r18AliasListMap, 0x0100 /* MPQ_OPEN_READ_ONLY */, out var hAlDef) == 0)
                    {
                        using (hAlDef)
                        {
                            MapArchiveNative.ListFile(hAlDef, r18ExtListFile);
                            MapArchiveNative.List(hAlDef, (namePtr, _, _, _, _, _, _) =>
                            {
                                var s = Marshal.PtrToStringUTF8(namePtr);
                                if (s != null) r18ListedDefault.Add(s);
                            });
                        }
                    }
                    if (MapArchiveNative.Open(r18AliasListMap, 0x00010100 /* MPQ_OPEN_READ_ONLY | MPQ_OPEN_NO_LISTFILE */, out var hAlNoLf) == 0)
                    {
                        using (hAlNoLf)
                        {
                            MapArchiveNative.ListFile(hAlNoLf, r18ExtListFile);
                            MapArchiveNative.List(hAlNoLf, (namePtr, _, _, _, _, _, _) =>
                            {
                                var s = Marshal.PtrToStringUTF8(namePtr);
                                if (s != null) r18ListedNoLf.Add(s);
                            });
                        }
                    }
                }
                check(r18ListedDefault.Contains("real_aliased.txt") && !r18ListedDefault.Contains("(listfile)") &&
                      r18ListedNoLf.Contains("real_aliased.txt") && !r18ListedNoLf.Contains("(listfile)"),
                    "Round 18 MapArchiveNative MpqOpen and MpqListFile skip internal names on aliased blocks so real filenames are preserved");

                // Round 19 (R19-C01..R19-C06): StormLib & MapArchiveNative hardening
                // 1) R19-C06: Reject 512-byte sectors (wSectorSize==0 causes 1-byte Storm.dll streaming bug) while allowing 1024-byte sectors
                string r19Sec512 = Path.Combine(fixture, "r19_sec512.mpq");
                string r19Sec1024 = Path.Combine(fixture, "r19_sec1024.mpq");
                bool r19RejectedManaged512 = false;
                try { MapArchiveEditor.CreateArchive(r19Sec512, 0, 16, 512); }
                catch (ArgumentOutOfRangeException) { r19RejectedManaged512 = true; }
                uint r19NativeSec512Err;
                lock (MapArchiveNative.Gate)
                {
                    r19NativeSec512Err = MapArchiveNative.Create(r19Sec512, 0, 16, 512, out var hBadSec);
                    hBadSec.Dispose();
                }
                MapArchiveEditor.CreateArchive(r19Sec1024, 0, 16, 1024, new[] { (r15SamplePayload, "ok1024.txt") });
                bool r19Sec1024Ok = File.Exists(r19Sec1024);
                check(r19RejectedManaged512 && r19NativeSec512Err == 87u /* ERROR_INVALID_PARAMETER */ && r19Sec1024Ok,
                    "Round 19 MapArchiveEditor.CreateArchive and MpqCreate reject 512-byte sectors and accept 1024-byte sectors");

                // 2) R19-C01: MPQ v4 raw MD5 chunk validation (reject non-power-of-two dwRawChunkSize at +0x6C)
                string r19V4ZeroPath = Path.Combine(fixture, "r19_v4_zero_enc.mpq");
                MapArchiveEditor.CreateArchive(r19V4ZeroPath, 3 /* MPQ_FORMAT_VERSION_4 */, 16, 4096, new[] { (r15SamplePayload, "seed.txt") });
                string r19V4BadChunk = Path.Combine(fixture, "r19_v4_bad_chunk.mpq");
                File.Copy(r19V4ZeroPath, r19V4BadChunk, true);
                {
                    byte[] badV4 = File.ReadAllBytes(r19V4BadChunk);
                    BitConverter.TryWriteBytes(badV4.AsSpan(0x6C, 4), 3u); // dwRawChunkSize (+0x6C): non-power-of-two < 512
                    byte[] hdrMd5 = System.Security.Cryptography.MD5.HashData(badV4.AsSpan(0, 0xC0));
                    hdrMd5.CopyTo(badV4.AsSpan(0xC0, 16));
                    File.WriteAllBytes(r19V4BadChunk, badV4);
                }
                uint r19BadChunkOpenErr;
                lock (MapArchiveNative.Gate)
                {
                    r19BadChunkOpenErr = MapArchiveNative.Open(r19V4BadChunk, 0x0100u, out var hBadChunk);
                    hBadChunk.Dispose();
                }
                check(r19BadChunkOpenErr != 0,
                    "Round 19 StormLib ConvertMpqHeaderToFormat4 rejects malformed MPQ v4 dwRawChunkSize before division/allocation");

                // 3) R19-C02: Craft a valid SQP archive and verify read-only open + repeated SFileMpqBlockTable Info succeeds while MpqWritable/Rename/Write/Sign return ERROR_NOT_SUPPORTED (50), and corrupt SQP table counts are rejected
                string r19SqpPath = Path.Combine(fixture, "r19_subtype.sqp");
                string r19BadSqpPath = Path.Combine(fixture, "r19_bad_subtype.sqp");
                {
                    // TSQPHeader (32 bytes) + 4*16 hash table (64 bytes) + 1*16 block table (16 bytes) = 112 bytes
                    byte[] sqp = new byte[112];
                    BitConverter.TryWriteBytes(sqp.AsSpan(0, 4), 0x1A51504Du);
                    BitConverter.TryWriteBytes(sqp.AsSpan(4, 4), 32u);
                    BitConverter.TryWriteBytes(sqp.AsSpan(8, 4), (uint)sqp.Length);
                    BitConverter.TryWriteBytes(sqp.AsSpan(12, 4), 32u); // dwHashTablePos (also > 3 at +0x0C so MPQ header dispatch enters SQP)
                    BitConverter.TryWriteBytes(sqp.AsSpan(16, 4), 96u); // dwBlockTablePos
                    BitConverter.TryWriteBytes(sqp.AsSpan(20, 4), 4u);  // dwHashTableSize
                    BitConverter.TryWriteBytes(sqp.AsSpan(24, 4), 1u);  // dwBlockTableSize
                    BitConverter.TryWriteBytes(sqp.AsSpan(28, 2), (ushort)0); // wFormatVersion
                    BitConverter.TryWriteBytes(sqp.AsSpan(30, 2), (ushort)3); // wSectorSize
                    sqp.AsSpan(32, 64).Fill(0xFF);
                    CryptBlock(sqp.AsSpan(32, 64), HashMpq("(hash table)", 0x300), decrypt: false);
                    BitConverter.TryWriteBytes(sqp.AsSpan(96, 4), 32u); // dwFilePos
                    CryptBlock(sqp.AsSpan(96, 16), HashMpq("(block table)", 0x300), decrypt: false);
                    File.WriteAllBytes(r19SqpPath, sqp);

                    byte[] badSqp = (byte[])sqp.Clone();
                    BitConverter.TryWriteBytes(badSqp.AsSpan(20, 4), 0x20000000u); // overflow hash table size
                    File.WriteAllBytes(r19BadSqpPath, badSqp);
                }
                uint r19SqpOpenErr, r19SqpWritableErr = 0, r19SqpWriteErr = 0, r19SqpSignErr = 0, r19SqpInfoErr1 = 0, r19SqpInfoErr2 = 0, r19BadSqpOpenErr;
                lock (MapArchiveNative.Gate)
                {
                    r19BadSqpOpenErr = MapArchiveNative.Open(r19BadSqpPath, 0x0100u, out var hBadSqp);
                    hBadSqp.Dispose();
                    r19SqpOpenErr = MapArchiveNative.Open(r19SqpPath, 0x0100u, out var hSqp);
                    using (hSqp)
                    {
                        if (r19SqpOpenErr == 0)
                        {
                            r19SqpWritableErr = MapArchiveNative.Writable(hSqp);
                            r19SqpWriteErr = MapArchiveNative.Write(hSqp, "x.txt", 0, r15SamplePayload, 1);
                            r19SqpSignErr = MapArchiveNative.Sign(hSqp);
                            byte[] btBuf = new byte[16];
                            r19SqpInfoErr1 = MapArchiveNative.Info(hSqp, 23u /* SFileMpqBlockTable */, btBuf, (uint)btBuf.Length, out _);
                            r19SqpInfoErr2 = MapArchiveNative.Info(hSqp, 23u /* SFileMpqBlockTable */, btBuf, (uint)btBuf.Length, out _);
                        }
                    }
                }
                check(r19BadSqpOpenErr != 0 && r19SqpOpenErr == 0 &&
                      r19SqpWritableErr == 50u /* ERROR_NOT_SUPPORTED */ &&
                      r19SqpWriteErr == 50u && r19SqpSignErr == 50u &&
                      r19SqpInfoErr1 == 0 && r19SqpInfoErr2 == 0,
                    "Round 19 MapArchiveNative rejects overflowed subtype headers and blocks all MPQ-only mutation APIs on non-MPQ subtypes");

                // 4) R19-C03 & R19-C04: UserData dwHeaderOffs < sizeof(TMPQUserData) rejection, boundary dwHeaderOffs == 16 SFileMpqUserData query, and BET dwFlagCount > dwDataSize rejection
                string r19UserDataUnderflow = Path.Combine(fixture, "r19_userdata_underflow.mpq");
                string r19UserDataBoundary = Path.Combine(fixture, "r19_userdata_16.mpq");
                string r19BetOverflowPath = Path.Combine(fixture, "r19_bet_flagcount_overflow.mpq");
                {
                    byte[] baseMpq = File.ReadAllBytes(r19Sec1024);
                    byte[] udBad = new byte[12 + baseMpq.Length];
                    BitConverter.TryWriteBytes(udBad.AsSpan(0, 4), 0x1B51504Du); // ID_MPQ_USERDATA ('MPQ\x1B')
                    BitConverter.TryWriteBytes(udBad.AsSpan(4, 4), 8u);          // cbUserDataSize
                    BitConverter.TryWriteBytes(udBad.AsSpan(8, 4), 12u);         // dwHeaderOffs = 12 (< 16!)
                    baseMpq.CopyTo(udBad.AsSpan(12));
                    File.WriteAllBytes(r19UserDataUnderflow, udBad);

                    byte[] ud16 = new byte[16 + baseMpq.Length];
                    BitConverter.TryWriteBytes(ud16.AsSpan(0, 4), 0x1B51504Du);  // ID_MPQ_USERDATA
                    BitConverter.TryWriteBytes(ud16.AsSpan(4, 4), 16u);          // cbUserDataSize = 16
                    BitConverter.TryWriteBytes(ud16.AsSpan(8, 4), 16u);          // dwHeaderOffs = 16 (zero payload)
                    BitConverter.TryWriteBytes(ud16.AsSpan(12, 4), 16u);         // cbUserDataHeader = 16
                    baseMpq.CopyTo(ud16.AsSpan(16));
                    File.WriteAllBytes(r19UserDataBoundary, ud16);

                    byte[] origV4 = File.ReadAllBytes(r19V4ZeroPath);
                    int betOff = origV4.Length;
                    // TMPQBetHeader is 12 (TMPQExtHeader) + 68 bytes = 80 bytes; set dwDataSize = 68 but dwFlagCount = 64 (requires 68 + 256 > 68!)
                    byte[] betTbl = new byte[80];
                    BitConverter.TryWriteBytes(betTbl.AsSpan(0, 4), 0x1A544542u);  // BET_TABLE_SIGNATURE ('BET\x1A')
                    BitConverter.TryWriteBytes(betTbl.AsSpan(4, 4), 1u);           // dwVersion = 1
                    BitConverter.TryWriteBytes(betTbl.AsSpan(8, 4), 68u);          // dwDataSize = 68 (only header, 0 flag bytes)
                    BitConverter.TryWriteBytes(betTbl.AsSpan(68, 4), 64u);         // TMPQBetHeader.dwFlagCount (+0x44) = 64 -> OOB without R19-C03!
                    CryptBlock(betTbl.AsSpan(12, 68), HashMpq("(block table)", 0x300), decrypt: false);

                    byte[] v4WithBet = new byte[betOff + betTbl.Length];
                    origV4.CopyTo(v4WithBet, 0);
                    betTbl.CopyTo(v4WithBet.AsSpan(betOff));
                    BitConverter.TryWriteBytes(v4WithBet.AsSpan(0x2C, 8), (ulong)v4WithBet.Length); // ArchiveSize64
                    BitConverter.TryWriteBytes(v4WithBet.AsSpan(0x34, 8), (ulong)betOff);           // BetTablePos64
                    BitConverter.TryWriteBytes(v4WithBet.AsSpan(0x64, 8), (ulong)betTbl.Length);    // BetTableSize64
                    v4WithBet.AsSpan(0xA0, 16).Clear(); // clear MD5_BetTable so LoadBetTable / SFileMpqBetHeader reaches LoadExtTable
                    byte[] betHdrMd5 = System.Security.Cryptography.MD5.HashData(v4WithBet.AsSpan(0, 0xC0));
                    betHdrMd5.CopyTo(v4WithBet.AsSpan(0xC0, 16));
                    File.WriteAllBytes(r19BetOverflowPath, v4WithBet);
                }
                uint r19UdBadOpenErr, r19Ud16OpenErr, r19Ud16InfoErr = 0, r19Ud16Needed = 999u, r19BetOpenErr, r19BetInfoErr = 0;
                lock (MapArchiveNative.Gate)
                {
                    r19UdBadOpenErr = MapArchiveNative.Open(r19UserDataUnderflow, 0x0100u, out var hUdBad);
                    hUdBad.Dispose();
                    r19Ud16OpenErr = MapArchiveNative.Open(r19UserDataBoundary, 0x0100u, out var hUd16);
                    using (hUd16)
                    {
                        if (r19Ud16OpenErr == 0)
                        {
                            byte[] emptyBuf = new byte[1];
                            r19Ud16InfoErr = MapArchiveNative.Info(hUd16, 4u /* SFileMpqUserData */, emptyBuf, 1u, out r19Ud16Needed);
                        }
                    }
                    r19BetOpenErr = MapArchiveNative.Open(r19BetOverflowPath, 0x0100u, out var hBetBad);
                    using (hBetBad)
                    {
                        if (r19BetOpenErr == 0)
                        {
                            byte[] betOutBuf = new byte[512];
                            r19BetInfoErr = MapArchiveNative.Info(hBetBad, 14u /* SFileMpqBetHeader */, betOutBuf, (uint)betOutBuf.Length, out _);
                        }
                    }
                }
                check(r19UdBadOpenErr != 0 && r19Ud16OpenErr == 0 && r19Ud16InfoErr == 0 && r19Ud16Needed == 0u &&
                      (r19BetOpenErr != 0 || r19BetInfoErr != 0),
                    "Round 19 MapArchiveNative rejects underflowed UserData dwHeaderOffs < 16 and overflowed BET dwFlagCount while serving boundary 16-byte UserData cleanly");

                // 5) R19-C05: Truncated compressed MPQ v4 hash table fails cleanly without reading uninitialized pbCompressed tail
                string r19TruncCompV4 = Path.Combine(fixture, "r19_v4_trunc_comp.mpq");
                {
                    byte[] origV4 = File.ReadAllBytes(r19V4ZeroPath);
                    uint htPosV4 = BitConverter.ToUInt32(origV4, 16);
                    // Truncate file to htPosV4 + 16 while setting HashTableSize64 (+0x44) = 64 (< dwHashTableSize * 16 = 256) and clearing all 5 table MD5s (+0x70..+0xBF)
                    int truncLen = (int)htPosV4 + 16;
                    byte[] truncV4 = new byte[truncLen];
                    Array.Copy(origV4, truncV4, Math.Min(origV4.Length, truncLen));
                    BitConverter.TryWriteBytes(truncV4.AsSpan(0x44, 8), 64UL); // HashTableSize64 (+0x44) = 64 (< 256)
                    truncV4.AsSpan(0x70, 0x50).Clear(); // clear 5 table MD5s (+0x70..+0xBF) before MD5_MpqHeader (+0xC0) so LoadMpqTable exercises pbCompressed zero-pad + Decrypt + SCompDecompress2
                    byte[] truncHdrMd5 = System.Security.Cryptography.MD5.HashData(truncV4.AsSpan(0, 0xC0));
                    truncHdrMd5.CopyTo(truncV4.AsSpan(0xC0, 16));
                    File.WriteAllBytes(r19TruncCompV4, truncV4);
                }
                uint r19TruncCompErr;
                lock (MapArchiveNative.Gate)
                {
                    r19TruncCompErr = MapArchiveNative.Open(r19TruncCompV4, 0x0100u, out var hTc);
                    hTc.Dispose();
                }
                check(r19TruncCompErr != 0,
                    "Round 19 StormLib LoadMpqTable zero-pads truncated compressed tables and rejects malformed decompression cleanly");

                // Round 20 (R20-C01..R20-C04): StormLib single-unit decrypt bounds, 1-sector CRC compact, pure HET/BET info, and oversized unsigned verify
                // 1) R20-C01: Single-unit uncompressed encrypted entry with dwCmpSize > dwFileSize decrypts exact cbRawData without heap overflow, and compressed dwCmpSize == 0 fails cleanly
                string r20SingleBase = Path.Combine(fixture, "r20_single_base.mpq");
                string r20SingleEncOob = Path.Combine(fixture, "r20_single_enc_oob.mpq");
                string r20SingleZeroCmp = Path.Combine(fixture, "r20_single_zero_cmp.mpq");
                string r20SinglePayloadFile = Path.Combine(fixture, "r20_single_payload.bin");
                byte[] r20SinglePlain = Encoding.ASCII.GetBytes("0123456789ABCDEF"); // 16 bytes
                File.WriteAllBytes(r20SinglePayloadFile, r20SinglePlain);
                MapArchiveEditor.CreateArchive(r20SingleBase, 0, 16, 4096, new[] { (r20SinglePayloadFile, "single_enc.bin") });
                {
                    byte[] rawSingle = File.ReadAllBytes(r20SingleBase);
                    uint htPosS = BitConverter.ToUInt32(rawSingle, 16);
                    uint btPosS = BitConverter.ToUInt32(rawSingle, 20);
                    uint htCntS = BitConverter.ToUInt32(rawSingle, 24);
                    uint btCntS = BitConverter.ToUInt32(rawSingle, 28);
                    var htSpanS = rawSingle.AsSpan((int)htPosS, (int)(htCntS * 16));
                    CryptBlock(htSpanS, HashMpq("(hash table)", 0x300), decrypt: true);
                    uint seHa = HashMpq("single_enc.bin", 0x100), seHb = HashMpq("single_enc.bin", 0x200);
                    int targetBlockIdx = -1;
                    for (uint i = 0; i < htCntS; i++)
                    {
                        int off = (int)(i * 16);
                        if (BitConverter.ToUInt32(htSpanS.Slice(off, 4)) == seHa &&
                            BitConverter.ToUInt32(htSpanS.Slice(off + 4, 4)) == seHb)
                        {
                            targetBlockIdx = (int)BitConverter.ToUInt32(htSpanS.Slice(off + 12, 4));
                            break;
                        }
                    }
                    CryptBlock(htSpanS, HashMpq("(hash table)", 0x300), decrypt: false);

                    // Variant A: uncompressed single-unit encrypted with dwCmpSize = 4096 (> dwFileSize = 16)
                    byte[] encOob = new byte[rawSingle.Length + 4096];
                    rawSingle.CopyTo(encOob, 0);
                    int dataPos = rawSingle.Length;
                    r20SinglePlain.CopyTo(encOob.AsSpan(dataPos, 16));
                    CryptBlock(encOob.AsSpan(dataPos, 16), HashMpq("single_enc.bin", 0x300), decrypt: false);
                    var btSpanA = encOob.AsSpan((int)btPosS, (int)(btCntS * 16));
                    CryptBlock(btSpanA, HashMpq("(block table)", 0x300), decrypt: true);
                    int bOff = targetBlockIdx * 16;
                    BitConverter.TryWriteBytes(btSpanA.Slice(bOff + 0, 4), (uint)dataPos);
                    BitConverter.TryWriteBytes(btSpanA.Slice(bOff + 4, 4), 4096u); // dwCmpSize = 4096 > dwFileSize = 16!
                    BitConverter.TryWriteBytes(btSpanA.Slice(bOff + 8, 4), 16u);   // dwFSize = 16
                    BitConverter.TryWriteBytes(btSpanA.Slice(bOff + 12, 4), 0x81010000u); // MPQ_FILE_EXISTS | MPQ_FILE_SINGLE_UNIT | MPQ_FILE_ENCRYPTED
                    CryptBlock(btSpanA, HashMpq("(block table)", 0x300), decrypt: false);
                    BitConverter.TryWriteBytes(encOob.AsSpan(8, 4), (uint)encOob.Length);
                    File.WriteAllBytes(r20SingleEncOob, encOob);

                    // Variant B: compressed single-unit with dwCmpSize = 0
                    byte[] zeroCmp = (byte[])rawSingle.Clone();
                    var btSpanB = zeroCmp.AsSpan((int)btPosS, (int)(btCntS * 16));
                    CryptBlock(btSpanB, HashMpq("(block table)", 0x300), decrypt: true);
                    BitConverter.TryWriteBytes(btSpanB.Slice(bOff + 4, 4), 0u);    // dwCmpSize = 0
                    BitConverter.TryWriteBytes(btSpanB.Slice(bOff + 8, 4), 16u);   // dwFSize = 16
                    BitConverter.TryWriteBytes(btSpanB.Slice(bOff + 12, 4), 0x81000200u); // MPQ_FILE_EXISTS | MPQ_FILE_SINGLE_UNIT | MPQ_FILE_COMPRESS
                    CryptBlock(btSpanB, HashMpq("(block table)", 0x300), decrypt: false);
                    File.WriteAllBytes(r20SingleZeroCmp, zeroCmp);
                }
                bool r20SingleEncOk = false;
                uint r20ZeroCmpReadErr = 0;
                lock (MapArchiveNative.Gate)
                {
                    if (MapArchiveNative.Open(r20SingleEncOob, 0x0100u, out var hSe) == 0)
                    {
                        using (hSe)
                        {
                            byte[] outSingle = new byte[16];
                            uint singleErr = MapArchiveNative.Read(hSe, "single_enc.bin", 0u, outSingle, 16u, out uint singleLen);
                            r20SingleEncOk = (singleErr == 0 && singleLen == 16u && outSingle.SequenceEqual(r20SinglePlain));
                        }
                    }
                    if (MapArchiveNative.Open(r20SingleZeroCmp, 0x0100u, out var hZc) == 0)
                    {
                        using (hZc)
                        {
                            byte[] outZc = new byte[16];
                            r20ZeroCmpReadErr = MapArchiveNative.Read(hZc, "single_enc.bin", 0u, outZc, 16u, out _);
                        }
                    }
                }
                check(r20SingleEncOk && r20ZeroCmpReadErr != 0,
                    "Round 20 StormLib ReadMpqFileSingleUnit bounds encrypted decrypt to cbRawData and rejects compressed dwCmpSize == 0");

                // 2) R20-C02: MpqCompact on a 1-sector compressed file with MPQ_FILE_SECTOR_CRC (16-byte CRC block > 4-byte SectorChksums)
                string r20CrcCompactMpq = Path.Combine(fixture, "r20_crc_1sector_compact.mpq");
                string r20CrcPayloadPath = Path.Combine(fixture, "r20_crc_1sector_payload.txt");
                byte[] r20CrcExpected = Encoding.ASCII.GetBytes(string.Concat(Enumerable.Repeat("WC3_R20_COMPACT_SECTOR_CRC_", 8))); // 216 bytes (1 sector, compressible)
                File.WriteAllBytes(r20CrcPayloadPath, r20CrcExpected);
                MapArchiveEditor.CreateArchive(r20CrcCompactMpq, 0, 16, 4096, new[] { (r20CrcPayloadPath, "crc1sec.txt") });
                {
                    byte[] rawCrc = File.ReadAllBytes(r20CrcCompactMpq);
                    uint htPosC = BitConverter.ToUInt32(rawCrc, 16);
                    uint btPosC = BitConverter.ToUInt32(rawCrc, 20);
                    uint htCntC = BitConverter.ToUInt32(rawCrc, 24);
                    uint btCntC = BitConverter.ToUInt32(rawCrc, 28);
                    var htSpanC = rawCrc.AsSpan((int)htPosC, (int)(htCntC * 16));
                    CryptBlock(htSpanC, HashMpq("(hash table)", 0x300), decrypt: true);
                    uint cHa = HashMpq("crc1sec.txt", 0x100), cHb = HashMpq("crc1sec.txt", 0x200);
                    int crcBlockIdx = -1;
                    for (uint i = 0; i < htCntC; i++)
                    {
                        int off = (int)(i * 16);
                        if (BitConverter.ToUInt32(htSpanC.Slice(off, 4)) == cHa &&
                            BitConverter.ToUInt32(htSpanC.Slice(off + 4, 4)) == cHb)
                        {
                            crcBlockIdx = (int)BitConverter.ToUInt32(htSpanC.Slice(off + 12, 4));
                            break;
                        }
                    }
                    CryptBlock(htSpanC, HashMpq("(hash table)", 0x300), decrypt: false);

                    var btSpanC = rawCrc.AsSpan((int)btPosC, (int)(btCntC * 16));
                    CryptBlock(btSpanC, HashMpq("(block table)", 0x300), decrypt: true);
                    int cbOff = crcBlockIdx * 16;
                    uint origFilePos = BitConverter.ToUInt32(btSpanC.Slice(cbOff + 0, 4));
                    uint origFlags = BitConverter.ToUInt32(btSpanC.Slice(cbOff + 12, 4));
                    CryptBlock(btSpanC, HashMpq("(block table)", 0x300), decrypt: false);
                    // Original 1-sector compressed file has 2 DWORD offsets [8, 8 + compSectorLen]
                    uint s0 = BitConverter.ToUInt32(rawCrc, (int)origFilePos);
                    uint s1 = BitConverter.ToUInt32(rawCrc, (int)origFilePos + 4);
                    int compSectorLen = (int)(s1 - s0);
                    ReadOnlySpan<byte> compSectorBytes = rawCrc.AsSpan((int)(origFilePos + s0), compSectorLen);

                    // Insert new 1-sector + 16-byte CRC stream BEFORE hash/block tables so MPQ is non-malformed & writable:
                    // 3 DWORD offsets [12, 12 + compSectorLen, 12 + compSectorLen + 16]
                    int newUnitLen = 12 + compSectorLen + 16;
                    int htByteLen = (int)(htCntC * 16);
                    int btByteLen = (int)(btCntC * 16);
                    int newPos = (int)Math.Min(htPosC, btPosC);
                    int newHtPos = newPos + newUnitLen;
                    int newBtPos = newHtPos + htByteLen;
                    byte[] patchedCrc = new byte[newBtPos + btByteLen];
                    rawCrc.AsSpan(0, newPos).CopyTo(patchedCrc.AsSpan(0, newPos));
                    BitConverter.TryWriteBytes(patchedCrc.AsSpan(newPos + 0, 4), 12u);
                    BitConverter.TryWriteBytes(patchedCrc.AsSpan(newPos + 4, 4), (uint)(12 + compSectorLen));
                    BitConverter.TryWriteBytes(patchedCrc.AsSpan(newPos + 8, 4), (uint)(12 + compSectorLen + 16));
                    compSectorBytes.CopyTo(patchedCrc.AsSpan(newPos + 12, compSectorLen));
                    for (int k = 0; k < 16; k++) patchedCrc[newPos + 12 + compSectorLen + k] = (byte)(0xA0 + k);
                    rawCrc.AsSpan((int)htPosC, htByteLen).CopyTo(patchedCrc.AsSpan(newHtPos, htByteLen));
                    rawCrc.AsSpan((int)btPosC, btByteLen).CopyTo(patchedCrc.AsSpan(newBtPos, btByteLen));

                    var btSpanP = patchedCrc.AsSpan(newBtPos, btByteLen);
                    CryptBlock(btSpanP, HashMpq("(block table)", 0x300), decrypt: true);
                    BitConverter.TryWriteBytes(btSpanP.Slice(cbOff + 0, 4), (uint)newPos);
                    BitConverter.TryWriteBytes(btSpanP.Slice(cbOff + 4, 4), (uint)newUnitLen);
                    BitConverter.TryWriteBytes(btSpanP.Slice(cbOff + 12, 4), origFlags | 0x04000000u); // + MPQ_FILE_SECTOR_CRC
                    CryptBlock(btSpanP, HashMpq("(block table)", 0x300), decrypt: false);
                    BitConverter.TryWriteBytes(patchedCrc.AsSpan(8, 4), (uint)patchedCrc.Length);
                    BitConverter.TryWriteBytes(patchedCrc.AsSpan(16, 4), (uint)newHtPos);
                    BitConverter.TryWriteBytes(patchedCrc.AsSpan(20, 4), (uint)newBtPos);
                    File.WriteAllBytes(r20CrcCompactMpq, patchedCrc);
                }
                bool r20CrcCompactOk = false;
                uint r20OpenErr = 999u, r20CompErr = 999u, r20RdErr = 999u, r20RdLen = 0u;
                lock (MapArchiveNative.Gate)
                {
                    r20OpenErr = MapArchiveNative.Open(r20CrcCompactMpq, 0u /* writable */, out var hComp);
                    if (r20OpenErr == 0)
                    {
                        using (hComp)
                        {
                            r20CompErr = MapArchiveNative.Compact(hComp);
                            byte[] outComp = new byte[r20CrcExpected.Length];
                            r20RdErr = MapArchiveNative.Read(hComp, "crc1sec.txt", 0u, outComp, (uint)outComp.Length, out r20RdLen);
                            r20CrcCompactOk = (r20CompErr == 0 && r20RdErr == 0 && r20RdLen == (uint)r20CrcExpected.Length && outComp.SequenceEqual(r20CrcExpected));
                        }
                    }
                }
                check(r20CrcCompactOk,
                    $"Round 20 StormLib CopyMpqFileSectors copies multi-byte compressed MPQ_FILE_SECTOR_CRC streams on 1-sector files without overflowing SectorChksums (open={r20OpenErr}, comp={r20CompErr}, rd={r20RdErr}, len={r20RdLen})");

                // 3) R20-C03: Pure HET/BET MPQ v4 archive (no classic Hash/Block tables) reports SFileMpqBlockTableSize == dwEntryCount and reads files cleanly
                string r20PureHetBetPath = Path.Combine(fixture, "r20_pure_het_bet_v4.mpq");
                MapArchiveEditor.CreateArchive(r20PureHetBetPath, 3 /* MPQ_FORMAT_VERSION_4 */, 16, 4096, new[] { (r15SamplePayload, "het_only.txt") });
                {
                    byte[] pureV4 = File.ReadAllBytes(r20PureHetBetPath);
                    pureV4.AsSpan(0x10, 16).Clear(); // dwHashTablePos, dwBlockTablePos, dwHashTableSize, dwBlockTableSize = 0
                    pureV4.AsSpan(0x28, 4).Clear();  // wHashTablePosHi, wBlockTablePosHi = 0
                    pureV4.AsSpan(0x44, 16).Clear(); // HashTableSize64, BlockTableSize64 = 0
                    pureV4.AsSpan(0x80, 32).Clear(); // MD5_BlockTable, MD5_HashTable = 0
                    byte[] pureHdrMd5 = System.Security.Cryptography.MD5.HashData(pureV4.AsSpan(0, 0xC0));
                    pureHdrMd5.CopyTo(pureV4.AsSpan(0xC0, 16));
                    File.WriteAllBytes(r20PureHetBetPath, pureV4);
                }
                bool r20PureHetBetOk = false;
                lock (MapArchiveNative.Gate)
                {
                    if (MapArchiveNative.Open(r20PureHetBetPath, 0x0100u, out var hHet) == 0)
                    {
                        using (hHet)
                        {
                            byte[] btSizeBuf = new byte[4];
                            uint infoErr = MapArchiveNative.Info(hHet, 22u /* SFileMpqBlockTableSize */, btSizeBuf, 4u, out _);
                            uint reportedBtSize = BitConverter.ToUInt32(btSizeBuf, 0);
                            byte[] sampleExpected = File.ReadAllBytes(r15SamplePayload);
                            byte[] sampleActual = new byte[sampleExpected.Length];
                            uint readHetErr = MapArchiveNative.Read(hHet, "het_only.txt", 0u, sampleActual, (uint)sampleActual.Length, out uint readHetLen);
                            r20PureHetBetOk = (infoErr == 0 && reportedBtSize >= 1u && readHetErr == 0 &&
                                               readHetLen == (uint)sampleExpected.Length && sampleActual.SequenceEqual(sampleExpected));
                        }
                    }
                }
                check(r20PureHetBetOk,
                    "Round 20 StormLib BuildFileTable_HetBet populates SFileMpqBlockTableSize on pure HET/BET archives without classic Hash/Block tables");

                // 4) R20-C04: Unsigned archive whose header dwArchiveSize exceeds EOF returns ERROR_NO_SIGNATURE (0) instead of ERROR_VERIFY_FAILED (1)
                string r20OverSizedUnsigned = Path.Combine(fixture, "r20_oversized_unsigned.mpq");
                File.Copy(r20SingleBase, r20OverSizedUnsigned, true);
                {
                    byte[] overBytes = File.ReadAllBytes(r20OverSizedUnsigned);
                    BitConverter.TryWriteBytes(overBytes.AsSpan(8, 4), (uint)overBytes.Length + 65536u); // dwArchiveSize > EndOfFile
                    File.WriteAllBytes(r20OverSizedUnsigned, overBytes);
                }
                uint r20VerifyRes = 999u;
                lock (MapArchiveNative.Gate)
                {
                    if (MapArchiveNative.Open(r20OverSizedUnsigned, 0x0100u, out var hOv) == 0)
                    {
                        using (hOv)
                        {
                            r20VerifyRes = MapArchiveNative.Verify(hOv);
                        }
                    }
                }
                check(r20VerifyRes == 0u /* ERROR_NO_SIGNATURE */,
                    "Round 20 StormLib QueryMpqSignatureInfo prevents unsigned ExtraBytes wraparound when dwArchiveSize exceeds EOF");

                // Round 18 (R18-12): LegacyMemoryOptimizationMigration skips directory junctions during empty-directory cleanup
                string r18JuncExtTarget = Path.Combine(fixture, "r18_junction_external_target");
                string r18JuncEmptyChild = Path.Combine(r18JuncExtTarget, "keep_empty_subdir");
                Directory.CreateDirectory(r18JuncEmptyChild);
                string r18JuncGame = Path.Combine(fixture, "r18_junction_game");
                string r18JuncLaunch = Path.Combine(r18JuncGame, "war3launch");
                Directory.CreateDirectory(r18JuncLaunch);
                string r18JuncLink = Path.Combine(r18JuncLaunch, "linked_ext");
                try
                {
                    using (var mklink = Process.Start(new ProcessStartInfo("cmd.exe", $"/c mklink /J \"{r18JuncLink}\" \"{r18JuncExtTarget}\"")
                    {
                        CreateNoWindow = true,
                        UseShellExecute = false
                    })!)
                    {
                        mklink.WaitForExit(5000);
                    }
                    war3apienvWPF.LegacyMemoryOptimizationMigration.BackupIntegratedWar3Launch(r18JuncGame, Path.Combine(fixture, "r18_junc_local"));
                    check(Directory.Exists(r18JuncEmptyChild),
                        "Round 18 LegacyMemoryOptimizationMigration does not traverse directory junctions to delete external empty directories");
                }
                finally
                {
                    if (Directory.Exists(r18JuncLink)) Directory.Delete(r18JuncLink);
                }

                // Round 18 (R18-13 & R18-14): AdvancedSettings INI comment rejection + trimmed double-save, and CameraSettingsPage InvariantCulture formatting
                string r18AdvBase = Path.Combine(fixture, "r18_adv_session");
                Directory.CreateDirectory(Path.Combine(r18AdvBase, "war3launch", "bin"));
                Directory.CreateDirectory(Path.Combine(r18AdvBase, "war3launch", "plugin", "warcraft3"));
                File.WriteAllText(Path.Combine(r18AdvBase, "war3launch", "bin", "EverConfig.cfg"), WarcraftService.DefaultEverConfig);
                File.WriteAllText(Path.Combine(r18AdvBase, "war3launch", "plugin", "warcraft3", "config.cfg"), WarcraftService.DefaultPluginConfig);
                var r18Adv = new AdvancedSettingsSession(r18AdvBase);
                r18Adv.Load();
                r18Adv.Get("Font", "FontName").Value = "Consolas ; evil = 1";
                bool r18RejectsInlineComment = false;
                try { r18Adv.Validate(); } catch (InvalidDataException) { r18RejectsInlineComment = true; }
                r18Adv.Get("Font", "FontName").Value = ";leading_comment";
                bool r18RejectsLeadingComment = false;
                try { r18Adv.Validate(); } catch (InvalidDataException) { r18RejectsLeadingComment = true; }
                r18Adv.Get("Font", "FontName").Value = "  Consolas  ";
                string? r18Save1 = r18Adv.Save();
                r18Adv.Get("MapTest", "LaunchFastLoad").Enabled = true;
                string? r18Save2 = r18Adv.Save();
                check(r18RejectsInlineComment && r18RejectsLeadingComment &&
                      r18Save1 != null && r18Save2 != null &&
                      r18Adv.Get("Font", "FontName").Value == "Consolas",
                    "Round 18 AdvancedSettings rejects INI comment injection and normalizes trimmed values so consecutive saves succeed");

                var prevCulture = System.Threading.Thread.CurrentThread.CurrentCulture;
                bool r18CameraInvariantOk = false;
                try
                {
                    System.Threading.Thread.CurrentThread.CurrentCulture = System.Globalization.CultureInfo.GetCultureInfo("de-DE");
                    var r18CamVm = new MainViewModel(new NoVpn(), new MemoryConfig(ConfigValidator.GetDefaultConfig()), new SaveableGame(r18AdvBase), new Quiet(), r18AdvBase);
                    Pump(r18CamVm.Initialization);
                    var r18CamPage = new CameraSettingsPage { DataContext = r18CamVm };
                    bool presetApplied = r18CamPage.ApplyDistancePreset(2400.5);
                    r18CameraInvariantOk = presetApplied &&
                                           !r18CamPage.HasInvalidInput &&
                                           r18CamVm.Wfe.CameraDefaultDistance == 2400.5;
                }
                finally
                {
                    System.Threading.Thread.CurrentThread.CurrentCulture = prevCulture;
                }
                check(r18CameraInvariantOk,
                    "Round 18 CameraSettingsPage.ApplyDistancePreset formats numeric text with InvariantCulture under comma-decimal locales");
            }
        }
        string pubInstaller = Path.Combine(repoRoot, "artifacts", "publish", "war3apienvWPF", "war3apienvWPF.exe");
        string pubLauncher = Path.Combine(repoRoot, "artifacts", "publish", "war3launcherWPF", "war3launcherWPF.exe");
        if (File.Exists(pubInstaller) && File.Exists(pubLauncher))
        {
            string? regInstallBefore = null;
            byte[]? regUserLocalBefore = null;
            int regResetCountBefore = 0;
            using (var regKey = Microsoft.Win32.Registry.CurrentUser.OpenSubKey(@"Software\Blizzard Entertainment\Warcraft III"))
            {
                regInstallBefore = regKey?.GetValue("InstallPath") as string;
                using var strKey = regKey?.OpenSubKey("String");
                regUserLocalBefore = strKey?.GetValue("userlocal") as byte[];
            }
            if (!string.IsNullOrWhiteSpace(regInstallBefore) && Directory.Exists(Path.Combine(regInstallBefore, "Backups")))
            {
                regResetCountBefore = Directory.GetDirectories(Path.Combine(regInstallBefore, "Backups"), "SettingsReset-*").Length;
            }
            foreach (var exePath in new[]{ pubInstaller, pubLauncher })
            {
                string exeDir = Path.GetDirectoryName(exePath)!;
                var psi = new ProcessStartInfo(exePath, "--verify-ui")
                {
                    WorkingDirectory = exeDir,
                    UseShellExecute = false,
                    RedirectStandardOutput = true,
                    RedirectStandardError = true
                };
                using var proc = Process.Start(psi)!;
                string stderr = proc.StandardError.ReadToEnd();
                bool exited = proc.WaitForExit(30000);
                check(exited && proc.ExitCode == 0 && string.IsNullOrWhiteSpace(stderr),
                    $"Published single-file {Path.GetFileName(exePath)} --verify-ui instantiates and renders all UI components with exit code 0 (actual={proc.ExitCode}, err={stderr})");
                foreach (var dirName in new[]{ "Logs", "Backups" })
                {
                    string d = Path.Combine(exeDir, dirName);
                    if (Directory.Exists(d)) { try { Directory.Delete(d, true); } catch { } }
                }
                foreach (var fileName in new[]{ "config.json", "install-error.log" })
                {
                    string f = Path.Combine(exeDir, fileName);
                    if (File.Exists(f)) { try { File.Delete(f); } catch { } }
                }
            }
            string? regInstallAfter = null;
            byte[]? regUserLocalAfter = null;
            int regResetCountAfter = 0;
            using (var regKey = Microsoft.Win32.Registry.CurrentUser.OpenSubKey(@"Software\Blizzard Entertainment\Warcraft III"))
            {
                regInstallAfter = regKey?.GetValue("InstallPath") as string;
                using var strKey = regKey?.OpenSubKey("String");
                regUserLocalAfter = strKey?.GetValue("userlocal") as byte[];
            }
            if (!string.IsNullOrWhiteSpace(regInstallBefore) && Directory.Exists(Path.Combine(regInstallBefore, "Backups")))
            {
                regResetCountAfter = Directory.GetDirectories(Path.Combine(regInstallBefore, "Backups"), "SettingsReset-*").Length;
            }
            using var sandboxReg = Microsoft.Win32.Registry.CurrentUser.OpenSubKey(@"Software\WC3VerifyUiSandbox");
            bool sameUserLocal = (regUserLocalBefore == null && regUserLocalAfter == null) ||
                                 (regUserLocalBefore != null && regUserLocalAfter != null && regUserLocalBefore.SequenceEqual(regUserLocalAfter));
            check(regInstallAfter == regInstallBefore &&
                  sameUserLocal &&
                  regResetCountAfter == regResetCountBefore &&
                  sandboxReg == null,
                "Round 18 war3launcherWPF.exe --verify-ui runs in an isolated sandbox without touching registered Warcraft III InstallPath, Backups, or HKCU registry");
        }
    }
    static object Field(object target,string name)=>target.GetType().GetField(name,Hidden)!.GetValue(target)!;
    static int Desired(ChatHotkeys keys)=>((ChatBinding[])typeof(ChatHotkeys).GetField("_desired",Hidden)!.GetValue(keys)!).Length;
    static object? Invoke(object target,string method,params object?[] args)=>target.GetType().GetMethod(method,Hidden)!.Invoke(target,args);
    static void Set(object target,string name,object value)=>target.GetType().GetField(name,Hidden)!.SetValue(target,value);
    static int Active(ChatHotkeys keys)=>((Dictionary<int,string>)typeof(ChatHotkeys).GetField("_texts",Hidden)!.GetValue(keys)!).Count;
    [DllImport("user32.dll")] static extern nint SendMessageW(nint window,uint message,nuint key,nint flags);
    static void Pump(Task task){PumpUntil(()=>task.IsCompleted);task.GetAwaiter().GetResult();}
    static void PumpUntil(Func<bool> done){var watch=Stopwatch.StartNew();while(!done()){if(watch.ElapsedMilliseconds>15000)throw new TimeoutException("WPF fixture timeout");var frame=new DispatcherFrame();var timer=new DispatcherTimer(TimeSpan.FromMilliseconds(10),DispatcherPriority.Background,(_,_)=>frame.Continue=false,Dispatcher.CurrentDispatcher);Dispatcher.PushFrame(frame);timer.Stop();}}
    sealed class Quiet:ILogger{public void LogInformation(string s){}public void LogWarning(string s){}public void LogDebug(string s){}public void LogError(string s,Exception? e=null){Console.WriteLine("Fixture log: "+s+" "+e?.Message);}}
    sealed class MemoryConfig(AppConfig value):IConfigService{public Task<AppConfig> LoadConfigAsync()=>Task.FromResult(value);public Task SaveConfigAsync(AppConfig c)=>Task.CompletedTask;public Task<AppConfig> GetDefaultConfigAsync()=>Task.FromResult(ConfigValidator.GetDefaultConfig());public Task<bool> ValidateConfigAsync(AppConfig c)=>Task.FromResult(true);}
    sealed class NoVpn:IRadminService{public Task<RadminStatus> GetStatusAsync()=>Task.FromResult(new RadminStatus());public Task StartAsync()=>Task.CompletedTask;public Task StopAsync()=>Task.CompletedTask;}
    sealed class NoGame(string root):IWarcraftService{public Task<string> GetInstallPathAsync()=>Task.FromResult(root);public Task UpdateRegistryAsync(string a,string b)=>throw new NotSupportedException();public Task UpdateEverConfigAsync(string a,string b,string? c=null)=>throw new NotSupportedException();public Task StartProcessAsync(string a,string b,string c)=>throw new NotSupportedException();public Task RestoreConfigAsync(string a)=>throw new NotSupportedException();public Task CopyFontFilesAsync(string a,string b,string c)=>throw new NotSupportedException();}
    sealed class SaveableGame(string root):IWarcraftService{public Task<string> GetInstallPathAsync()=>Task.FromResult(root);public Task UpdateRegistryAsync(string a,string b)=>Task.CompletedTask;public Task UpdateEverConfigAsync(string a,string b,string? c=null)=>Task.CompletedTask;public Task StartProcessAsync(string a,string b,string c)=>Task.CompletedTask;public Task RestoreConfigAsync(string a)=>Task.CompletedTask;public Task CopyFontFilesAsync(string a,string b,string c)=>Task.CompletedTask;}
    sealed class NoWindow:IFontWindow{public nint Find()=>0;public bool Available(nint w)=>false;public bool Foreground(nint w)=>false;public (FontRect,FontRect) Monitor(nint w)=>default;public void Border(nint w,bool b)=>throw new NotSupportedException();public void Normal(nint w)=>throw new NotSupportedException();public void Maximize(nint w)=>throw new NotSupportedException();public void Move(nint w,FontRect r)=>throw new NotSupportedException();public void Clip(nint w)=>throw new NotSupportedException();public void ReleaseCursor(){}}
}
