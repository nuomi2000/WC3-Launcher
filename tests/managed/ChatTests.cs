using System.IO;
using war3launcherWPF.Services;

internal static class ChatTests
{
    public static void Run(string fixture, Action<bool, string> check)
    {
        var lines = ChatSettings.PrepareLines("  中文  \r\n\r\n超過上限\nABC\r最後", 6, out int skipped);
        check(lines.SequenceEqual(new[] { "中文", "ABC", "最後" }) && skipped == 1, "chat respects UTF-8 byte limits without splitting Chinese characters");
        check(ChatSettings.PrepareLines("中文😀", 0, out _).Length == 1, "chat zero byte limit allows full Unicode text");
        bool Rejects(Action action) { try { action(); return false; } catch { return true; } }
        check(Rejects(() => ChatSettings.PrepareLines("A\0B", 80, out _)), "chat rejects embedded clipboard terminators");
        check(ChatKey.Parse(" ctrl + SHIFT + f12 ") == new ChatKey(6, 0x7B), "chat parses normalized shortcut modifiers");
        check(Rejects(() => ChatKey.Parse("Ctrl+A+B")) && Rejects(() => ChatKey.Parse("Alt")), "chat rejects ambiguous or incomplete shortcuts");
        var path = Path.Combine(fixture, ChatSettings.FileName);
        File.WriteAllText(path, """{"config":{"paste_delay":0.3,"enter_delay":0.05,"max_line_length":120,"enable_chat_mode":false},"hotkeys":[{"name":"舊設定","key":"Alt+Q","text":"你好","enabled":true}]}""");
        var state = ChatSettings.Load(path);
        check(state.Config.LineDelay == 0.3 && !state.Config.OpenChat && state.Hotkeys[0].Text == "你好", "chat imports original Rust configuration");
        ChatSettings.Save(path, state);
        check(ChatSettings.Load(path).Hotkeys[0].Name == "舊設定", "chat settings round trip preserves custom phrases");
        string before = File.ReadAllText(path);
        state.Hotkeys.Add(new() { Key = "alt+q", Text = "duplicate", Enabled = true });
        check(Rejects(() => ChatSettings.Save(path, state)) && File.ReadAllText(path) == before,
            "chat duplicate shortcuts cannot overwrite valid saved settings");
        state.Hotkeys.RemoveAt(1);
        state.Config.LineDelay = double.NaN;
        check(Rejects(() => state.Validate()), "chat rejects invalid timing values");
        File.WriteAllText(path, "{bad");
        check(Rejects(() => ChatSettings.Load(path)) && File.ReadAllText(path) == "{bad", "chat corrupt settings remain recoverable");
        RunSending(check).GetAwaiter().GetResult();
    }

    private static async Task RunSending(Action<bool, string> check)
    {
        var fake = new FakeTransport();
        var sender = new ChatSender(fake);
        var progress = new List<int>();
        await sender.SendAsync("第一行\n\n second ", new(), (current, _, _) => progress.Add(current), default);
        check(fake.Lines.SequenceEqual(new[] { "第一行", "second" }) && progress.SequenceEqual(new[] { 0, 1, 2 }),
            "chat sends trimmed nonempty lines in order with progress");
        fake.Fail = true;
        try { await sender.SendAsync("bad", new(), (_, _, _) => { }, default); check(false, "chat transport failure propagates"); }
        catch (IOException) { check(!sender.IsSending, "chat transport failure propagates and releases busy state"); }
        fake.Fail = false;
        using var cancellation = new CancellationTokenSource();
        fake.Lines.Clear();
        try
        {
            await sender.SendAsync("one\ntwo", new(), (current, _, _) => { if (current == 1) cancellation.Cancel(); }, cancellation.Token);
            check(false, "chat cancellation stops remaining lines");
        }
        catch (OperationCanceledException) { check(fake.Lines.Count == 1 && !sender.IsSending, "chat cancellation stops remaining lines"); }
        fake.Target = 0;
        try { await sender.SendAsync("no game", new(), (_, _, _) => { }, default); check(false, "chat missing window"); }
        catch (InvalidOperationException) { check(!sender.IsSending, "chat missing window is reported before sending"); }
        fake.Target = 1;
        fake.Gate = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        var pending = sender.SendAsync("hold", new(), (_, _, _) => { }, default);
        try { await sender.SendAsync("duplicate", new(), (_, _, _) => { }, default); check(false, "chat concurrent sends"); }
        catch (InvalidOperationException) { check(sender.IsSending, "chat rejects concurrent manual and hotkey sends"); }
        fake.Gate.SetResult();
        await pending;
    }
    private sealed class FakeTransport : IChatTransport
    {
        public nint Target = 1;
        public bool Fail;
        public TaskCompletionSource? Gate;
        public List<string> Lines { get; } = new();
        public nint FindTarget() => Target;
        public async Task SendLineAsync(nint target, string text, ChatConfig config, CancellationToken token)
        {
            if (Fail) throw new IOException("simulated failure");
            if (Gate != null) await Gate.Task.WaitAsync(token);
            Lines.Add(text);
        }
    }
}

