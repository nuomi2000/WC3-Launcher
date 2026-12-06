namespace war3launcherWPF.Services;

public interface IChatTransport
{
    nint FindTarget();
    Task SendLineAsync(nint target, string text, ChatConfig config, CancellationToken token);
}

public sealed class ChatSender(IChatTransport transport)
{
    private int _busy;
    public bool IsSending => Volatile.Read(ref _busy) != 0;
    public async Task SendAsync(string text, ChatConfig config, Action<int, int, int> progress, CancellationToken token)
    {
        if (Interlocked.CompareExchange(ref _busy, 1, 0) != 0)
            throw new InvalidOperationException("目前正在發送中。");
        try
        {
            config.Validate();
            var lines = ChatSettings.PrepareLines(text, config.MaxLineBytes, out int skipped);
            if (lines.Length == 0) throw new InvalidOperationException($"沒有可發送的文字，超長行數：{skipped}。");
            token.ThrowIfCancellationRequested();
            var target = transport.FindTarget();
            if (target == 0) throw new InvalidOperationException("找不到魔獸視窗，請先開啟遊戲。");
            progress(0, lines.Length, skipped);
            for (int i = 0; i < lines.Length; i++)
            {
                token.ThrowIfCancellationRequested();
                await transport.SendLineAsync(target, lines[i], config, token);
                progress(i + 1, lines.Length, skipped);
                if (i + 1 < lines.Length) await Task.Delay(TimeSpan.FromSeconds(config.LineDelay), token);
            }
        }
        finally { Volatile.Write(ref _busy, 0); }
    }
}

