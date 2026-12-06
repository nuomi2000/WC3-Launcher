using System.Diagnostics;
using System.IO;
using war3launcherWPF.Services;

internal static class GameWindowStatusTests
{
    public static void Run(string fixture,Action<bool,string> check)
    {
        uint signature=GameWindowStatus.Signature;
        check(GameWindowStatus.Decode(signature|31)==new GameWindowStatus.Snapshot(true,true,true,true,true),"runtime status decodes all five current switches without using saved preferences");
        check(GameWindowStatus.Decode(signature)==new GameWindowStatus.Snapshot(false,false,false,false,false),"valid inactive assistance status remains distinct from an unavailable reply");
        foreach(uint? value in new uint?[]{null,0,1,32,signature|32,signature|8,signature|16,signature|20,0x53440000})
            check(GameWindowStatus.Decode(value)==null,"unknown signatures flags and impossible HUD lifecycle combinations cannot masquerade as disabled features");
        string folder=Path.Combine(fixture,"status");var asked=new List<nint>();
        WfeGraphicsRefresh.Target[] targets=[new(1,1,"Warcraft III",Path.Combine(folder,"war3.exe")),new(2,1,"Warcraft III",Path.Combine(folder,"war3.exe")),new(3,3,"Warcraft III",Path.Combine(folder.ToUpperInvariant(),"WARCRAFT III.EXE")),new(4,4,"Warcraft III",Path.Combine(folder+"-other","war3.exe")),new(5,5,"Other",Path.Combine(folder,"war3.exe")),new(6,6,"Warcraft III",null),new(0,7,"Warcraft III",Path.Combine(folder,"war3.exe")),new(8,0,"Warcraft III",Path.Combine(folder,"war3.exe")),new(9,9,"Warcraft III",Path.Combine(folder,"editor.exe"))];
        string text=GameWindowStatus.Read(folder,()=>targets,target=>{asked.Add(target.Window);return target.Window==1?signature|28:null;});
        check(asked.SequenceEqual(new nint[]{1,3})&&text.Contains("暫時隱藏")&&text.Contains("不能據此判定"),"read-only status selects exact game executables and folder deduplicates processes and preserves unknown replies");
        text=GameWindowStatus.Read(folder,()=>[],_=>throw new Exception("Must not query a missing game"));
        check(text.Contains("找不到")&&text.Contains("沒有變更"),"no running game leaves saved options unchanged and reports the missing target");
        int bounded=0;GameWindowStatus.Read(folder,()=>Enumerable.Range(1,32).Select(i=>new WfeGraphicsRefresh.Target(i,(uint)i,"Warcraft III",Path.Combine(folder,"war3.exe"))),_=>{++bounded;return null;});
        check(bounded==16,"runtime status bounds transport attempts without blocking the launcher UI indefinitely");
        check(GameWindowStatus.Describe(new(false,false,true,false,false)).Contains("尚未進入地圖")&&GameWindowStatus.Describe(new(false,false,false,false,false)).Contains("不由遊戲輔助控制"),"lobby and inactive HUD statuses do not claim that all native frames are visible");

        DirectoryInfo? repo=new(AppContext.BaseDirectory);while(repo!=null&&!File.Exists(Path.Combine(repo.FullName,"test.ps1")))repo=repo.Parent;
        string native=Path.Combine(repo?.FullName??throw new DirectoryNotFoundException("Workspace root"),"artifacts","tests","game-window-controls","GameWindowControlsTests.exe");
        Directory.CreateDirectory(folder);string executable=Path.Combine(folder,"war3.exe"),ready=Path.Combine(folder,"ready.txt");File.Copy(native,executable);
        using var child=new Process{StartInfo=new(executable){UseShellExecute=false,CreateNoWindow=true}};
        child.StartInfo.ArgumentList.Add("--status-server");child.StartInfo.ArgumentList.Add(ready);
        try{
            if(!child.Start())throw new InvalidOperationException("Status fixture could not start");
            var timer=Stopwatch.StartNew();while(!File.Exists(ready)&&!child.HasExited&&timer.ElapsedMilliseconds<10000)Thread.Sleep(10);
            if(!File.Exists(ready))throw new InvalidOperationException("Status fixture did not publish its hidden window");
            text=GameWindowStatus.Read(folder);bool exited=child.WaitForExit(10000);
            check(exited&&child.ExitCode==0&&text.Contains("暫時隱藏")&&text.Contains("滑鼠鎖定開關：關"),"real managed-to-x86 status transport reads the hidden first-party game window through the native parser without executing game code");
            if(!exited)throw new InvalidOperationException("Status fixture did not exit");
        }finally{try{if(child.Id>0&&!child.HasExited){child.Kill();child.WaitForExit(5000);}}catch(InvalidOperationException){}}
    }
}
