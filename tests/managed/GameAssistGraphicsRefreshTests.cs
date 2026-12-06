using System.Buffers.Binary;
using System.Diagnostics;
using System.IO;
using war3launcherWPF.Config;
using war3launcherWPF.Services;

internal static class WfeGraphicsRefreshTests
{
    public static void Run(Action<bool, string> check)
    {
        string folder = Path.Combine(Path.GetTempPath(), "WC3-Graphics-Fixture");
        var settings = new WfeSettings { GraphicsRefreshRate=144, GraphicsFpsLimit=0, VSync=false,
            FrameBufferUnlocked=false, FpsDisplay=false, FpsInLobby=false, AdvancedFps=false, GraphicsAutoUpdate=false };
        byte[] expected = WfeGraphicsRefresh.Encode(settings);
        check(expected.Length == 36 && BinaryPrimitives.ReadUInt32LittleEndian(expected) == 1 &&
            BinaryPrimitives.ReadUInt32LittleEndian(expected.AsSpan(4)) == 144 && expected.Skip(8).All(b => b == 0),
            "graphics refresh uses a bounded architecture-independent wire format and preserves every opt-out");
        var sent = new List<nint>();
        WfeGraphicsRefresh.Target[] targets = [
            new(1,1,"Warcraft III",Path.Combine(folder,"war3.exe")),
            new(2,1,"Warcraft III",Path.Combine(folder,"war3.exe")),
            new(3,3,"Warcraft III",Path.Combine(folder.ToUpperInvariant(),"WARCRAFT III.EXE")),
            new(4,4,"Warcraft III",Path.Combine(folder+"-other","war3.exe")),
            new(5,5,"Warcraft III",Path.Combine(folder,"bin","war3.exe")),
            new(6,6,"Other",Path.Combine(folder,"war3.exe")),
            new(7,7,"Warcraft III",Path.Combine(folder,"editor.exe")),
            new(8,8,"Warcraft III",null), new(0,9,"Warcraft III",Path.Combine(folder,"war3.exe"))];
        var result = WfeGraphicsRefresh.Apply(folder, settings, true, () => targets,
            (target, payload) => { sent.Add(target.Window); return payload.SequenceEqual(expected); });
        check(result.Accepted == 2 && result.Failed == 0 && sent.SequenceEqual(new nint[] { 1, 3 }),
            "graphics refresh targets only matching game executables in the exact game folder and deduplicates processes");
        result = WfeGraphicsRefresh.Apply(folder, settings, true, () => targets, (target, _) => target.Window == 1);
        check(result.Accepted == 1 && result.Failed == 1, "partial graphics refresh reports accepted and failed game windows separately");
        foreach (bool enabled in new[] { false, true }) {
            var disabled = settings.Copy(); disabled.Graphics = !enabled;
            bool rejected = false;
            try { WfeGraphicsRefresh.Apply(folder, disabled, enabled, () => throw new Exception("Must not enumerate disabled targets")); }
            catch (InvalidOperationException) { rejected = true; }
            check(rejected && disabled.Graphics == !enabled, "manual refresh cannot enable disabled assistance or native graphics");
        }
        bool invalid = false;
        try { WfeGraphicsRefresh.Apply(folder, new WfeSettings { GraphicsRefreshRate=-1 }, true, () => throw new Exception("Must not enumerate invalid settings")); }
        catch (InvalidDataException) { invalid = true; }
        check(invalid, "invalid graphics settings are rejected before addressing any process");
        foreach (bool fail in new[] { false, true }) {
            bool rejected = false;
            try { WfeGraphicsRefresh.Apply(folder, settings, true, () => fail ? targets : [], (_, _) => false); }
            catch (InvalidOperationException ex) { rejected = ex.Message.Contains(fail ? "沒有接受" : "沒有正在運行"); }
            check(rejected, "missing games and unacknowledged refresh requests report distinct failures");
        }
        int bounded = 0;
        result = WfeGraphicsRefresh.Apply(folder, settings, true,
            () => Enumerable.Range(1,32).Select(i => new WfeGraphicsRefresh.Target(i,(uint)i,"Warcraft III",Path.Combine(folder,"war3.exe"))),
            (_, _) => { ++bounded; return true; });
        check(bounded == 16 && result.Accepted == 16, "graphics refresh bounds the number of synchronous transport attempts");

        // Cross-process x64 managed -> x86 native, using a hidden first-party
        // war3.exe fixture. Neither process loads or executes any game binary.
        DirectoryInfo? repo = new(AppContext.BaseDirectory);
        while(repo != null && !File.Exists(Path.Combine(repo.FullName,"test.ps1")))repo=repo.Parent;
        string native = Path.Combine(repo?.FullName ?? throw new DirectoryNotFoundException("Workspace root"),"artifacts","tests","wfe-source-graphics","AssistSourceGraphicsTests.exe");
        string tempRoot=Path.GetFullPath(Path.GetTempPath());
        string transportFolder=Path.Combine(tempRoot,"WC3-Graphics-Transport-"+Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(transportFolder);
        using var child = new Process();
        try {
            string executable=Path.Combine(transportFolder,"war3.exe");File.Copy(native,executable);
            foreach(bool legacyAck in new[] { false, true }) {
                string suffix=legacyAck?"-legacy":"-protocol",ready=Path.Combine(transportFolder,"ready"+suffix+".txt"),received=Path.Combine(transportFolder,"received"+suffix+".bin");
                child.StartInfo=new ProcessStartInfo(executable) {UseShellExecute=false,CreateNoWindow=true};
                child.StartInfo.ArgumentList.Add(legacyAck?"--transport-server-legacy-ack":"--transport-server");child.StartInfo.ArgumentList.Add(ready);child.StartInfo.ArgumentList.Add(received);
                if(!child.Start())throw new InvalidOperationException("Fixture process failed to start");
                var timeout=Stopwatch.StartNew();
                while(!File.Exists(ready)&&!child.HasExited&&timeout.ElapsedMilliseconds<10000)Thread.Sleep(10);
                if(!File.Exists(ready))throw new InvalidOperationException("Native graphics transport fixture did not create its hidden HWND");
                WfeGraphicsRefresh.Result delivered=default;bool rejected=false;
                try { delivered=WfeGraphicsRefresh.Apply(transportFolder,settings,true); }
                catch(InvalidOperationException) when(legacyAck) { rejected=true; }
                bool exited=child.WaitForExit(10000);
                bool intact=exited&&child.ExitCode==0&&File.ReadAllBytes(received).SequenceEqual(expected);
                check(intact&&(legacyAck?rejected:delivered.Accepted==1&&delivered.Failed==0),legacyAck?
                    "generic positive window replies cannot masquerade as the native graphics protocol acknowledgment":
                    "real managed-to-x86 WM_COPYDATA refresh finds only its first-party game folder and reaches the native parser unchanged");
                if(!exited)throw new InvalidOperationException("Native transport fixture did not exit");
                child.Close();
            }
        }
        finally {
            try { if(child.Id>0&&!child.HasExited){child.Kill();child.WaitForExit(5000);} } catch(InvalidOperationException) { }
            string cleanup=Path.GetFullPath(transportFolder);
            if(!cleanup.StartsWith(Path.TrimEndingDirectorySeparator(tempRoot)+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase))throw new InvalidOperationException("Fixture cleanup escaped temp folder");
            Directory.Delete(cleanup,true);
        }
    }
}
