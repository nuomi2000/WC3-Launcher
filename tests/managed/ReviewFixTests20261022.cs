using System.IO;
using System.Reflection;
using System.Text.Json;
using System.Diagnostics;
using System.Windows.Interop;
using System.Windows.Threading;
using war3launcherWPF;
using war3launcherWPF.Config;
using war3launcherWPF.Services;
using war3launcherWPF.Services.Interfaces;
using war3launcherWPF.ViewModels;
internal static class ReviewFixTests20261022 {
    internal static void Run(string fixture,Action<bool,string> check){Modules(fixture,check);Directories(fixture,check);Ownership(fixture,check);}
    private static void Modules(string fixture,Action<bool,string> check){
        string root=Path.Combine(fixture,"module-scan");
        string[] paths=["root.mix","disabled.asi.disabled","Extensions/model.mix","Mods/active.dll","war3launch/plugin/warcraft3/active.dll",
            "Backups/Restore-fixture/old.mix","Extensions/nested/not-loaded.mix","Mods/nested/not-loaded.dll"];
        foreach(var path in paths){string file=Path.Combine(root,path);Directory.CreateDirectory(Path.GetDirectoryName(file)!);File.WriteAllText(file,"Inert first-party fixture");}
        var page=new ModsViewer();
        var task=(Task<List<ModsViewer.FileItem>>)typeof(ModsViewer).GetMethod("FindFiles",BindingFlags.Instance|BindingFlags.NonPublic)!.Invoke(page,[root])!;
        Pump(task);var items=task.Result;
        check(items.Count(i=>i.FullPath==Path.GetFullPath(Path.Combine(root,"Extensions/model.mix")))==1,"module catalogue lists each extension exactly once");
        check(!items.Any(i=>i.FullPath.Contains("Backups",StringComparison.OrdinalIgnoreCase)),"module catalogue never presents restore backups as enabled modules");
        check(items.Count==5&&!items.Any(i=>i.FullPath.Contains("nested",StringComparison.OrdinalIgnoreCase)),"module catalogue follows the loader's direct-directory scope");
        check(items.Single(i=>i.Name=="disabled.asi.disabled").IsDisabled,"disabled direct modules remain manageable without scanning inactive folders");
        check(items.Single(i=>i.Name=="model.mix").Folder=="Extensions","module catalogue identifies the actual directory beside the filename");
    }
    private static void Directories(string fixture,Action<bool,string> check){
        string a=Path.Combine(fixture,"Game-A"),b=Path.Combine(fixture,"Game-B"),outside=Path.Combine(fixture,"launcher-only");
        foreach(var root in new[]{a,b,outside})Directory.CreateDirectory(root);
        File.WriteAllText(Path.Combine(a,"war3.exe"),"Inert game marker A");File.WriteAllText(Path.Combine(b,"war3.exe"),"Inert game marker B");
        check(GameDirectory.Resolve(a,()=>b)==a,"launcher beside game A wins over a registry entry pointing at game B");
        check(GameDirectory.Resolve(outside,()=>b)==b,"launcher outside a game resolves the valid registered game consistently");
        check(GameDirectory.Resolve(outside,()=>Path.Combine(fixture,"missing"))==outside&&GameDirectory.Resolve(outside,()=>"\0")==outside,"stale or invalid registered directories cannot select a nonexistent game");
        var saved=typeof(ServiceContainer).GetFields(BindingFlags.Static|BindingFlags.NonPublic).Where(field=>!field.IsInitOnly).ToDictionary(field=>field,field=>field.GetValue(null));
        var previous=SynchronizationContext.Current;SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext(Dispatcher.CurrentDispatcher));
        try{
            foreach(var field in saved.Keys)field.SetValue(null,null);
            var ca=ConfigValidator.GetDefaultConfig();ca.Name="Settings-A";ca.LimitAppPermissions=false;
            var cb=ConfigValidator.GetDefaultConfig();cb.Name="Settings-B";
            File.WriteAllText(Path.Combine(a,"config.json"),JsonSerializer.Serialize(ca));File.WriteAllText(Path.Combine(b,"config.json"),JsonSerializer.Serialize(cb));
            ServiceContainer.Initialize(new Quiet(),GameDirectory.Resolve(a,()=>b));
            check(ServiceContainer.WarcraftService.GetInstallPathAsync().GetAwaiter().GetResult()==a,"shared game service remains pinned to the selected local installation");
            var recording=new NoGame(a);
            typeof(ServiceContainer).GetField("_warcraftService",BindingFlags.Static|BindingFlags.NonPublic)!.SetValue(null,recording);
            var window=new MainWindow();Pump((Task)typeof(MainWindow).GetMethod("InitializeAsync",BindingFlags.Instance|BindingFlags.NonPublic)!.Invoke(window,null)!);
            var model=(MainViewModel)window.DataContext;
            check(model.BasePath==a&&model.UserName=="Settings-A","real main window loads configuration from the same selected game root");
            model.UserName="Changed-A";Pump(model.StartGameAsync());
            check(recording.Launched==a&&JsonSerializer.Deserialize<AppConfig>(File.ReadAllText(Path.Combine(a,"config.json")))!.Name=="Changed-A"&&
                JsonSerializer.Deserialize<AppConfig>(File.ReadAllText(Path.Combine(b,"config.json")))!.Name=="Settings-B","real launch writes only A settings and launches A while B remains untouched");
        }finally{ServiceContainer.Cleanup();foreach(var pair in saved)pair.Key.SetValue(null,pair.Value);SynchronizationContext.SetSynchronizationContext(previous);}
    }
    private static void Ownership(string fixture,Action<bool,string> check){
        string root=Path.Combine(fixture,"ownership");Directory.CreateDirectory(root);
        ChatBinding[] rows=[new(){Key="Ctrl+Alt+Shift+F12",Text="saved",Enabled=true}];
        WfeGraphicsRefresh.Target target=new(1,1,"Warcraft III",Path.Combine(root,"war3.exe"));
        check(RuntimeInputOwnership.Conflict(root,rows,()=>[target],(_,_)=>RuntimeInputOwnership.Reserved,_=>true)!=null,"running native ownership rejects a Windows key despite a saved cold master being off");
        check(RuntimeInputOwnership.Conflict(root,rows,()=>[target],(_,_)=>RuntimeInputOwnership.Free,_=>true)==null,"confirmed free native chord can be enabled without restarting the launcher");
        foreach(uint? result in new uint?[]{null,0,0x31574353})check(RuntimeInputOwnership.Conflict(root,rows,()=>[target],(_,_)=>result,_=>true)!=null,"unknown old or malformed ownership replies never authorize registration");
        int asks=0;check(RuntimeInputOwnership.Conflict(root,rows,()=>[target],(_,_)=>{++asks;return RuntimeInputOwnership.Free;},_=>false)!=null&&asks==0,"ownership rechecks the process and window before querying");
        check(RuntimeInputOwnership.Conflict(root,rows,()=>[],(_,_)=>0,_=>true)==null,"no running game does not prevent normal Windows hotkey use");
        check(RuntimeInputOwnership.Conflict(root,rows,()=>[target with{ImagePath=Path.Combine(root+"-other","war3.exe")}],(_,_)=>RuntimeInputOwnership.Reserved,_=>true)!=null,"global Windows hotkeys cannot steal a chord used by another game installation");
        var alias=ConfigValidator.GetDefaultConfig();alias.Cheat=false;alias.Inv=false;alias.FullScreenSwitcher=false;alias.ShowUnitInfo=false;alias.MapHack=true;
        check(SharedHotkeyOwnership.NonChat(alias).Any(e=>e.Key==(0xBB,4)),"managed physical ownership includes the map Shift Plus alias");
        alias.MapReveal.CameraEnabled=false;
        check(!SharedHotkeyOwnership.NonChat(alias).Any(e=>e.Key==(0xBB,4)),"disabling the map camera releases its Shift Plus alias without rewriting bindings");
        bool current=true;var local=target with{Window=2,ProcessId=2};
        List<WfeGraphicsRefresh.Target> candidates=[target with{ImagePath=Path.Combine(root+"-other","war3.exe")},local];
        var selector=new GameWindowTarget(root,()=>candidates,t=>current&&t.ProcessId==2);
        check(selector.Find()==2&&!selector.IsCurrent(1),"shared window selector ignores foreign installations and validates the exact selected identity");
        candidates.Insert(0,local with{Window=3});
        check(selector.Find()==3&&selector.IsCurrent(2),"a later window search preserves the original live identity for pending restoration");
        current=false;bool changed=false;try{selector.Require(2);}catch(InvalidOperationException){changed=true;}
        check(changed&&!selector.IsCurrent(2),"a changed process identity stops later window operations across awaits");
        DirectoryInfo? repo=new(AppContext.BaseDirectory);while(repo!=null&&!File.Exists(Path.Combine(repo.FullName,"test.ps1")))repo=repo.Parent;
        string executable=Path.Combine(root,"war3.exe"),ready=Path.Combine(root,"ready.txt");
        File.Copy(Path.Combine(repo!.FullName,"artifacts/tests/game-window-controls/GameWindowControlsTests.exe"),executable);
        using var child=new Process{StartInfo=new(executable){UseShellExecute=false,CreateNoWindow=true}};
        child.StartInfo.ArgumentList.Add("--input-owner-server");child.StartInfo.ArgumentList.Add(ready);
        var previous=SynchronizationContext.Current;SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext(Dispatcher.CurrentDispatcher));
        try{
            child.Start();var watch=Stopwatch.StartNew();while(!File.Exists(ready)&&!child.HasExited&&watch.ElapsedMilliseconds<10000)Thread.Sleep(10);
            if(!File.Exists(ready))throw new TimeoutException("Native ownership fixture did not start.");
            string other=root+"-other";Directory.CreateDirectory(other);File.WriteAllText(Path.Combine(other,"war3.exe"),"Inert game marker");
            var right=new FontWindowNative(root);var wrong=new FontWindowNative(other);nint selected=right.Find();
            check(selected!=0&&wrong.Find()==0,"native font target selection is pinned to the chosen installation even when only another game runs");
            check(!wrong.Available(selected)&&wrong.CurrentBounds(selected)==null,"font operations reject a foreign HWND instead of trusting a globally found window");
            var chat=new ChatNative(0,other);
            check(chat.FindTarget()==0,"Windows chat target selection cannot fall through to another installation");
            check(RuntimeInputOwnership.Conflict(other,rows)!=null,"real IPC checks another installation before registering a global Windows chord");
            var config=ConfigValidator.GetDefaultConfig();config.Cheat=false;config.Wfe.QuickChat=true;
            config.SharedChat=new(){Bindings=[new(){Backend=0,Key=rows[0].Key,Text="saved Windows",Enabled=true},new(){Backend=1,Key=rows[0].Key,Text="running native",Enabled=true}]};
            var model=new MainViewModel(new NoVpn(),new MemoryConfig(config),new NoGame(root),new Quiet(),root);Pump(model.Initialization);
            using var owner=new HwndSource(new HwndSourceParameters("Restart ownership regression"){Width=1,Height=1,WindowStyle=0});
            using var keys=new ChatHotkeys(owner.Handle,_=>{},0x6700);using var page=new ChatPage{Model=model};
            var hidden=BindingFlags.Instance|BindingFlags.NonPublic;
            typeof(ChatPage).GetField("_hotkeys",hidden)!.SetValue(page,keys);typeof(ChatPage).GetMethod("LoadSettings",hidden)!.Invoke(page,[model.SharedChat]);
            typeof(ChatPage).GetMethod("ApplySavedHotkeys",hidden)!.Invoke(page,null);
            var active=(Dictionary<int,string>)typeof(ChatHotkeys).GetField("_texts",hidden)!.GetValue(keys)!;
            check(active.Count==0,"reopened launcher rejects conflicting saved Windows keys through real managed-to-x86 native ownership transport");
            bool rejected=false;try{typeof(ChatPage).GetMethod("ApplyHotkeys",hidden)!.Invoke(page,null);}catch(TargetInvocationException e)when(e.InnerException is InvalidDataException){rejected=true;}
            check(rejected&&active.Count==0,"manual activation cannot bypass the running ownership check after launcher restart");
            check(RuntimeInputOwnership.Conflict(root,[new(){Key="Ctrl+Alt+Shift+F11",Enabled=true}])==null,"real managed-to-x86 ownership allows an actually free chord");
            var fontConfig=ConfigValidator.GetDefaultConfig();fontConfig.Cheat=false;
            var fontModel=new MainViewModel(new NoVpn(),new MemoryConfig(fontConfig),new NoGame(other),new Quiet(),other);Pump(fontModel.Initialization);
            using var fontKeys=new ChatHotkeys(owner.Handle,_=>{},0x6F00);using var font=new FontFixPage{Model=fontModel};
            typeof(FontFixPage).GetField("_service",hidden)!.SetValue(font,new FontFixService(new NoWindow()));
            typeof(FontFixPage).GetField("_hotkeys",hidden)!.SetValue(font,fontKeys);
            typeof(FontFixPage).GetMethod("Activate",hidden)!.Invoke(font,[new FontFixSettings{FixKeyText=rows[0].Key,ShowKeyText="",UseTimer=false}]);
            check(((Dictionary<int,string>)typeof(ChatHotkeys).GetField("_texts",hidden)!.GetValue(fontKeys)!).Count==0,"real font page cannot register a global chord reserved by another installation");
            string wrapped=Path.Combine(root,"wrapped");Directory.CreateDirectory(wrapped);
            string wrappedExe=Path.Combine(wrapped,"war3.exe"),wrappedReady=Path.Combine(wrapped,"ready.txt");File.Copy(executable,wrappedExe);
            using var wrappedChild=new Process{StartInfo=new(wrappedExe){UseShellExecute=false,CreateNoWindow=true}};
            wrappedChild.StartInfo.ArgumentList.Add("--window-target-wrapped");wrappedChild.StartInfo.ArgumentList.Add(wrappedReady);
            try{
                wrappedChild.Start();watch.Restart();while(!File.Exists(wrappedReady)&&!wrappedChild.HasExited&&watch.ElapsedMilliseconds<10000)Thread.Sleep(10);
                if(!File.Exists(wrappedReady))throw new TimeoutException("Wrapped target fixture did not start.");
                var wrappedNative=new FontWindowNative(wrapped);nint wrappedWindow=wrappedNative.Find();
                check(wrappedWindow!=0&&WfeGraphicsRefresh.Enumerate().Any(t=>t.Window==wrappedWindow&&t.ProcessId==(uint)wrappedChild.Id),"wrapped Warcraft child windows retain directory and process verification");
                wrappedChild.Kill();wrappedChild.WaitForExit(5000);
                check(wrappedNative.CurrentBounds(wrappedWindow)==null,"closed selected processes cannot authorize operations on an old HWND");
            }finally{if(!wrappedChild.HasExited){wrappedChild.Kill();wrappedChild.WaitForExit(5000);}}
        }finally{SynchronizationContext.SetSynchronizationContext(previous);if(!child.HasExited){child.Kill();child.WaitForExit(5000);}}
    }
    private static void Pump(Task task){while(!task.IsCompleted){var frame=new DispatcherFrame();var timer=new DispatcherTimer(TimeSpan.FromMilliseconds(10),DispatcherPriority.Background,(_,_)=>frame.Continue=false,Dispatcher.CurrentDispatcher);Dispatcher.PushFrame(frame);timer.Stop();}task.GetAwaiter().GetResult();}
    private sealed class Quiet:ILogger{public void LogInformation(string s){}public void LogWarning(string s){}public void LogDebug(string s){}public void LogError(string s,Exception? e=null){Console.WriteLine("Fixture log: "+s+" "+e);}}
    private sealed class MemoryConfig(AppConfig value):IConfigService{public Task<AppConfig> LoadConfigAsync()=>Task.FromResult(value);public Task SaveConfigAsync(AppConfig c)=>Task.CompletedTask;public Task<AppConfig> GetDefaultConfigAsync()=>Task.FromResult(ConfigValidator.GetDefaultConfig());public Task<bool> ValidateConfigAsync(AppConfig c)=>Task.FromResult(true);}
    private sealed class NoVpn:IRadminService{public Task<RadminStatus> GetStatusAsync()=>Task.FromResult(new RadminStatus());public Task StartAsync()=>Task.CompletedTask;public Task StopAsync()=>Task.CompletedTask;}
    private sealed class NoGame(string root):IWarcraftService{public string? Launched;public Task<string> GetInstallPathAsync()=>Task.FromResult(root);public Task UpdateRegistryAsync(string a,string b)=>Task.CompletedTask;public Task UpdateEverConfigAsync(string a,string b,string? c=null)=>Task.CompletedTask;public Task StartProcessAsync(string a,string b,string c){Launched=a;return Task.CompletedTask;}public Task RestoreConfigAsync(string a)=>throw new NotSupportedException();public Task CopyFontFilesAsync(string a,string b,string c)=>throw new NotSupportedException();}
    private sealed class NoWindow:IFontWindow{public nint Find()=>0;public bool Available(nint w)=>false;public bool Foreground(nint w)=>false;public (FontRect,FontRect) Monitor(nint w)=>default;public void Border(nint w,bool b){}public void Normal(nint w){}public void Maximize(nint w){}public void Move(nint w,FontRect r){}public void Clip(nint w){}public void ReleaseCursor(){}}
}
