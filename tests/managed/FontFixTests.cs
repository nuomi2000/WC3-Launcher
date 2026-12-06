using System.IO;
using war3launcherWPF.Services;

internal static class FontFixTests
{
    public static void Run(string fixture, Action<bool, string> check)
    {
        bool Rejects(Action action) { try { action(); return false; } catch { return true; } }
        check(ChatKey.Parse(FontFixSettings.DecodeKey("0,1,1,D")) == ChatKey.Parse("Alt+Shift+D") &&
            ChatKey.Parse(FontFixSettings.DecodeKey("1,0,0,D1")) == ChatKey.Parse("Ctrl+1"), "font repair imports original shortcut format");
        string path = Path.Combine(fixture, "War3FixFont.json");
        File.WriteAllText(path, """{"WindowMode":3,"Width":900,"Height":600,"HotKey":"0,1,1,D","ShowMe":"1,0,0,Q","TimerInterval":45,"UseCustomPosition":true,"X":-1000,"Y":25}""");
        var settings = FontFixSettings.Load(path);
        check(settings.WindowMode == FontWindowMode.Custom && settings.X == -1000 && settings.TimerInterval == 45,
            "font repair reads original settings and negative monitor positions");
        settings.Save(path);
        check(FontFixSettings.Load(path).Width == 900 && FontFixSettings.Load(path).ShowKeyText == "Ctrl+Q", "font repair settings round trip");
        string saved = File.ReadAllText(path);
        settings.Width = 0;
        check(Rejects(() => settings.Save(path)) && File.ReadAllText(path) == saved, "font repair invalid size cannot overwrite settings");
        settings.Width = 900;
        settings.ShowKeyText = settings.FixKeyText;
        check(Rejects(settings.Validate), "font repair rejects conflicting show and repair shortcuts");
        settings.ShowKeyText = "";
        settings.TimerInterval = 0;
        check(Rejects(settings.Validate), "font repair rejects zero timer intervals");
        settings = new();
        var bounds = new FontRect(-1920, -100, 1920, 1080);
        var work = new FontRect(-1920, -100, 1920, 1040);
        check(FontFixService.Calculate(settings, bounds, work) == bounds, "font repair fullscreen uses game monitor including origin");
        settings.WindowMode = FontWindowMode.Ratio43;
        var rect = FontFixService.Calculate(settings, bounds, work);
        check(rect.X >= work.X && rect.Y >= work.Y && rect.Width <= work.Width && rect.Height <= work.Height && Math.Abs(rect.Width / (double)rect.Height - 4d / 3) < .002,
            "font repair fits 4:3 inside monitor work area");
        var portrait = new FontRect(0, 0, 1080, 1880);
        rect = FontFixService.Calculate(settings, portrait, portrait);
        check(rect.Width == 1080 && rect.Height == 810 && rect.Y == 535, "font repair 4:3 fits portrait monitors");
        settings.WindowMode = FontWindowMode.Custom;
        check(FontFixService.Calculate(settings, bounds, work) == new FontRect(-1600, -40, 1280, 960), "font repair custom mode centers on negative-origin monitor");
        settings.UseCustomPosition = true; settings.X = -1800; settings.Y = 80;
        check(FontFixService.Calculate(settings, bounds, work) == new FontRect(-1800, 80, 1280, 960), "font repair honors explicit custom coordinates");
        RunOperations(check).GetAwaiter().GetResult();
    }

    private static async Task RunOperations(Action<bool, string> check)
    {
        var fake = new FakeWindow();
        var service = new FontFixService(fake, (_, token) => { token.ThrowIfCancellationRequested(); return Task.CompletedTask; });
        var settings = new FontFixSettings { LockCursor = false };
        fake.ControllerRepair=true;
        await service.RunAsync(settings,true,default);
        check(fake.ControllerCalls==1&&fake.Moves.Count==0&&!fake.Bordered&&fake.Maximized==0,"font repair delegates to shared controller without applying saved window mode");
        fake.ControllerRepair=false;fake.Moves.Clear();bool rejected=false;
        try {await service.RunAsync(settings,true,default);}catch(InvalidOperationException){rejected=true;}
        check(rejected&&fake.Moves.Count==0&&!service.IsBusy,"shared repair rejection never falls through to a competing window implementation");
        fake.ControllerRepair=null;fake.ExistingBounds=new FontRect(37,54,1111,777);fake.Moves.Clear();
        await service.RunAsync(settings,true,default);
        check(fake.Moves.SequenceEqual(new[]{new FontRect(37,54,1112,777),new FontRect(37,54,1111,777)}),"repair fallback restores current game dimensions instead of a second saved window mode");
        fake.MaximizedWindow=true;fake.Moves.Clear();fake.Normals=0;fake.Maximized=0;
        await service.RunAsync(settings,true,default);
        check(fake.Moves.Count==0&&fake.Normals==1&&fake.Maximized==1,"repair fallback on maximized window pulses Normal then Maximize instead of Move(w+1)");
        var cancelMaxService=new FontFixService(fake,(_, _)=>Task.FromCanceled(new CancellationToken(true)));
        fake.Normals=0;fake.Maximized=0;bool maxCancelled=false;
        try{await cancelMaxService.RunAsync(settings,true,default);}catch(OperationCanceledException){maxCancelled=true;}
        check(maxCancelled&&fake.Normals==1&&fake.Maximized==1&&!cancelMaxService.IsBusy,"cancelled repair fallback on maximized window still restores Maximize");
        fake.MaximizedWindow=false;
        fake.ExistingBounds=null;fake.Moves.Clear();fake.Bordered=false;fake.Maximized=0;
        await service.RunAsync(settings, true, default);
        check(fake.Moves.SequenceEqual(new[] { new FontRect(-1920, 0, 1921, 1080), new FontRect(-1920, 0, 1920, 1080) }) && !service.IsBusy,
            "font repair pulses width and restores requested rectangle");
        fake.Moves.Clear();
        await service.RunAsync(settings, false, default);
        check(fake.Moves.Count == 1 && fake.Moves[0].Width == 1920, "font repair apply mode has no resize pulse");
        using var cancellation = new CancellationTokenSource();
        var pendingDelay = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        service = new FontFixService(fake, (_, token) => pendingDelay.Task.WaitAsync(token));
        fake.Moves.Clear();
        var pending = service.RunAsync(settings, true, cancellation.Token);
        try { await service.RunAsync(settings, true, default); check(false, "font repair single operation"); }
        catch (InvalidOperationException) { check(service.IsBusy, "font repair rejects simultaneous timer and manual operations"); }
        cancellation.Cancel();
        try { await pending; check(false, "font repair cancellation"); }
        catch (OperationCanceledException) { check(fake.Moves.Last().Width == 1920 && !service.IsBusy, "font repair cancellation restores size and releases busy state"); }
        using var closing = new CancellationTokenSource();
        pending = service.RunAsync(settings, true, closing.Token);
        service.Stop();
        check(fake.Moves.Last().Width == 1920, "font repair close synchronously restores pending resize");
        closing.Cancel();
        try { await pending; } catch (OperationCanceledException) { }
        settings.WindowMode = FontWindowMode.Maximum;
        service = new FontFixService(fake, (_, _) => Task.FromCanceled(new CancellationToken(true)));
        try { await service.RunAsync(settings, true, default); check(false, "font repair maximize restore"); }
        catch (OperationCanceledException) { check(fake.Maximized == 1 && fake.Bordered, "font repair cancelled maximize pulse restores maximized mode"); }
        service.UpdateCursor(true);
        fake.InForeground = false;
        service.UpdateCursor(true);
        check(fake.Clipped == 1 && fake.Released == 1, "font repair releases cursor when focus leaves game");
        fake.InForeground = true;
        service.UpdateCursor(true); service.Stop();
        check(fake.Released == 2, "font repair stop releases owned cursor lock");
        fake.Target = 0;
        int before = fake.Moves.Count;
        try { await service.RunAsync(settings, true, default); check(false, "font repair missing game"); }
        catch (InvalidOperationException) { check(!service.IsBusy && fake.Moves.Count == before, "font repair missing game performs no resize"); }
        fake.Target = 1;
        service = new FontFixService(fake, (_, _) => { fake.Target = 0; return Task.CompletedTask; });
        settings.WindowMode = FontWindowMode.FullScreen;
        before = fake.Moves.Count;
        await service.RunAsync(settings, true, default);
        check(fake.Moves.Count == before + 1 && !service.IsBusy, "font repair tolerates window closing during pulse");
    }
    private sealed class FakeWindow : IFontWindow
    {
        public nint Target = 1;
        public bool InForeground = true, Bordered, MaximizedWindow;
        public int Normals, Maximized, Clipped, Released;
        public bool? ControllerRepair;
        public FontRect? ExistingBounds;
        public int ControllerCalls;
        public bool? RepairThroughController(nint window){ControllerCalls++;return ControllerRepair;}
        public bool IsMaximized(nint window)=>MaximizedWindow;
        public FontRect? CurrentBounds(nint window)=>ExistingBounds;
        public readonly List<FontRect> Moves = new();
        public nint Find() => Target;
        public bool Available(nint window) => Target != 0 && Target == window;
        public bool Foreground(nint window) => InForeground;
        public (FontRect, FontRect) Monitor(nint window) => (new(-1920, 0, 1920, 1080), new(-1920, 0, 1920, 1040));
        public void Border(nint window, bool enabled) => Bordered = enabled;
        public void Normal(nint window) => Normals++;
        public void Maximize(nint window) => Maximized++;
        public void Move(nint window, FontRect rect) => Moves.Add(rect);
        public void Clip(nint window) => Clipped++;
        public void ReleaseCursor() => Released++;
    }
}
