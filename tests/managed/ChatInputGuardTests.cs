using war3launcherWPF.Services;

internal static class ChatInputGuardTests
{
    public static void Run(Action<bool, string> check)
    {
        var guard = new ChatInputGuard();
        guard.Observe(10, 0x51, true, false, 0, 0);
        check(guard.CanAct(10, 0, 0), "closed chat permits game actions");
        guard.Observe(10, 0x0D, true, false, 0, 1, altDown: true);
        check(guard.CanAct(10, 0, 200), "Alt Enter fullscreen shortcut does not open the chat latch");
        guard.Observe(10, 0x0D, true, false, 0, 2, altDown: false);
        check(guard.CanAct(10, 0, 200), "releasing Alt while holding Enter does not simulate opening chat");
        guard.Observe(10, 0x0D, false, false, 0, 3);
        check(!guard.CanAct(10, -1, 0) && !guard.CanAct(10, 17, 0), "unknown and invalid chat flags suppress game actions");
        guard.Observe(10, 0x0D, true, false, 0, 10);
        check(!guard.CanAct(10, 0, 1000), "Enter protects typing even if a helper leaves the memory flag at zero");
        guard.Observe(10, 0x0D, false, false, 0, 11);
        guard.Observe(10, 0x0D, true, false, 0, 12, altDown: true);
        check(!guard.CanAct(10, 0, 1000), "fullscreen shortcut preserves an already open chat latch");
        guard.Observe(10, 0x0D, true, false, 0, 20);
        check(!guard.CanAct(10, 0, 1000), "held Enter does not falsely close chat");
        guard.LoseFocus();
        check(!guard.CanAct(10, 0, 1000), "Alt Tab does not clear an open chat latch");
        guard.Observe(10, 0x0D, true, false, 0, 2000);
        check(!guard.CanAct(10, 0, 2050) && guard.CanAct(10, 0, 2200), "sending chat waits for the close transition before resuming actions");
        guard.Observe(10, 0x0D, false, false, 0, 2300);
        guard.Observe(10, 0x0D, true, false, 0, 2400);
        guard.Observe(10, 0x1B, true, false, 1, 2500);
        check(!guard.CanAct(10, 1, 2800) && guard.CanAct(10, 0, 2800), "Escape only resumes after memory also reports closed");
        int revision = guard.Revision;
        guard.Observe(10, 0x0D, true, true, 0, 3000);
        check(guard.Revision == revision && guard.CanAct(10, 0, 3000), "our tagged synthetic input does not toggle chat");
        check(!guard.CanAct(11, 0, 3000), "chat state cannot leak into a different process");
        guard.Observe(11, 0x51, true, false, 0, 3100);
        check(guard.CanAct(11, 0, 3100), "new process receives independent chat state");
        guard.Observe(11, 0x0D, true, false, 1, 3200);
        check(guard.CanAct(11, 0, 3400), "Enter closes a chat opened before tracking began");
        guard.Reset();
        check(!guard.CanAct(11, 0, 3500), "disabling the hook discards the previous game and chat latch");

        foreach (string interruption in new[] { "chat", "focus", "read failure", "feature disabled" })
        {
            int actions = 0, waits = 0;
            bool active = true;
            var sequenceGuard = new ChatInputGuard();
            sequenceGuard.Observe(12, 0x51, true, false, 0, 0);
            int sequenceRevision = sequenceGuard.Revision;
            int flag = 0;
            SmartCastSequence.RunAsync(0x51, () => active && sequenceGuard.Revision == sequenceRevision && sequenceGuard.CanAct(12, flag, 1000),
                _ => actions++, () => actions++, () =>
                {
                    if (++waits == 2)
                    {
                        if (interruption == "chat") sequenceGuard.Observe(12, 0x0D, true, false, 0, 10);
                        else if (interruption == "focus") sequenceGuard.LoseFocus();
                        else if (interruption == "read failure") flag = -1;
                        else active = false;
                    }
                    return Task.CompletedTask;
                }).GetAwaiter().GetResult();
            check(actions == 2, "smart cast aborts remaining keys and mouse clicks after " + interruption);
        }
        var completed = new List<string>();
        SmartCastSequence.RunAsync(0x51, () => true, keys => completed.Add(string.Join(",", keys)), () => completed.Add("click"), () => Task.CompletedTask).GetAwaiter().GetResult();
        check(completed.SequenceEqual(new[] { "17,48", "17,57", "81", "click", "57", "48" }), "smart cast preserves the original sequence when chatting is closed");
    }
}
