using System.Diagnostics;
using System.IO;
using war3launcherWPF.Services;
internal static class RuntimeSettingsReloadTests
{
    internal static void Run(string fixture,Action<bool,string> check)
    {
        const uint applied=0x48520001,busy=0x48520002,invalid=0x48520003,restart=0x48520004,queued=0x48520005;
        string folder=Path.Combine(fixture,"即時設定");Directory.CreateDirectory(folder);
        WfeGraphicsRefresh.Target[] targets=[new(1,1,"Warcraft III",Path.Combine(folder,"war3.exe")),new(2,1,"Warcraft III",Path.Combine(folder,"war3.exe")),new(3,3,"Warcraft III",Path.Combine(folder.ToUpperInvariant(),"WARCRAFT III.EXE")),new(4,4,"Warcraft III",Path.Combine(folder+"-other","war3.exe")),new(5,5,"Other",Path.Combine(folder,"war3.exe")),new(6,6,"Warcraft III",null),new(0,7,"Warcraft III",Path.Combine(folder,"war3.exe")),new(8,0,"Warcraft III",Path.Combine(folder,"war3.exe")),new(9,9,"Warcraft III",Path.Combine(folder,"editor.exe"))];
        var asked=new List<nint>();
        var result=RuntimeSettingsReload.ApplyAsync(folder,()=>targets,(window,command)=>{asked.Add(window);return applied;},_=>true,_=>Task.CompletedTask).GetAwaiter().GetResult();
        check(result.Applied==2&&result.Failed==0&&asked.SequenceEqual(new nint[]{1,3}),"whole settings update addresses only exact game directories executables and unique processes");
        check(result.Message.Contains("改鍵與智能施法開關")&&result.Message.Contains("其他主開關"),"save feedback identifies the two live master-switch exceptions");
        int requests=0,polls=0;
        result=RuntimeSettingsReload.ApplyAsync(folder,()=>targets.Take(1),(window,command)=>command==6?(++requests<3?busy:queued):(++polls<2?queued:applied),_=>true,_=>Task.CompletedTask).GetAwaiter().GetResult();
        check(result.Applied==1&&requests==3&&polls==2,"busy settings updates retry before polling background completion without reapplying the request");
        result=RuntimeSettingsReload.ApplyAsync(folder,()=>targets.Take(1),(_,_)=>queued,_=>true,_=>Task.CompletedTask).GetAwaiter().GetResult();
        check(result.Pending==1&&result.RestartRequired==0&&result.Message.Contains("背景設定仍在更新"),"an unfinished background update is distinct from a restart requirement");
        foreach(uint reply in new[]{busy,invalid,restart,0u}){
            requests=0;result=RuntimeSettingsReload.ApplyAsync(folder,()=>targets.Take(1),(_,_)=>{++requests;return reply;},_=>true,_=>Task.CompletedTask).GetAwaiter().GetResult();
            check(reply==restart?result.RestartRequired==1:result.Failed==1,"rejected busy unknown and restart replies never masquerade as applied settings");
            check(requests==(reply==busy?8:1),"runtime retries are bounded and invalid requests are not replayed");
        }
        requests=0;result=RuntimeSettingsReload.ApplyAsync(folder,()=>targets.Take(1),(_,_)=>{++requests;return applied;},_=>false,_=>Task.CompletedTask).GetAwaiter().GetResult();
        check(result.Failed==1&&requests==0,"a recycled or exited target is revalidated before sending settings");
        requests=0;result=RuntimeSettingsReload.ApplyAsync(folder,()=>Enumerable.Range(1,64).Select(i=>new WfeGraphicsRefresh.Target(i,(uint)i,"Warcraft III",Path.Combine(folder,"war3.exe"))),(_,_)=>{++requests;return applied;},_=>true,_=>Task.CompletedTask).GetAwaiter().GetResult();
        check(requests==16&&result.Applied==16,"whole settings notifications retain a finite process budget");
        DirectoryInfo? repo=new(AppContext.BaseDirectory);while(repo!=null&&!File.Exists(Path.Combine(repo.FullName,"test.ps1")))repo=repo.Parent;
        string native=Path.Combine(repo?.FullName??throw new DirectoryNotFoundException("Workspace root"),"artifacts","tests","game-window-controls","GameWindowControlsTests.exe");
        string executable=Path.Combine(folder,"war3.exe"),ready=Path.Combine(folder,"ready.txt");File.Copy(native,executable);
        using var child=new Process{StartInfo=new(executable){UseShellExecute=false,CreateNoWindow=true}};
        child.StartInfo.ArgumentList.Add("--reload-server");child.StartInfo.ArgumentList.Add(ready);
        try{
            if(!child.Start())throw new InvalidOperationException("Reload fixture could not start");
            var timer=Stopwatch.StartNew();while(!File.Exists(ready)&&!child.HasExited&&timer.ElapsedMilliseconds<10000)Thread.Sleep(10);
            if(!File.Exists(ready))throw new InvalidOperationException("Reload fixture did not publish its hidden window");
            result=RuntimeSettingsReload.ApplyAsync(folder).GetAwaiter().GetResult();bool exited=child.WaitForExit(10000);
            check(exited&&child.ExitCode==0&&result.Applied==1&&result.Failed==0,"real managed-to-x86 settings transport retries busy and confirms queued completion through the production native parser");
        }finally{try{if(child.Id>0&&!child.HasExited){child.Kill();child.WaitForExit(5000);}}catch(InvalidOperationException){}}
    }
}
