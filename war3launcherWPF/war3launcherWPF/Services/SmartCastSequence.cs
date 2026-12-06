namespace war3launcherWPF.Services;

public static class SmartCastSequence
{
    public static async Task RunAsync(byte key, Func<bool> canContinue, Action<byte[]> press, Action click, Func<Task> delay)
    {
        Action[] actions = [() => press([0x11, 0x30]), () => press([0x11, 0x39]),
            () => press([key]), click, () => press([0x39]), () => press([0x30])];
        for (int i = 0; i < actions.Length; i++)
        {
            if (!canContinue()) return;
            actions[i]();
            if (i < actions.Length - 1) await delay();
        }
    }
}
