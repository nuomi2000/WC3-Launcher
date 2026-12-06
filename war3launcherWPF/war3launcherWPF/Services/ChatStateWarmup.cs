namespace war3launcherWPF.Services;

// Resolve/recover chat memory off the keyboard hook. One reader runs at a time,
// so a delayed probe for the previous foreground process cannot finish after a newer one.
public sealed class ChatStateWarmup : IDisposable
{
    private readonly Action<int> _read;
    private readonly Timer _timer;
    private readonly int _intervalMs;
    private readonly object _sync = new();
    private int _processId, _running, _disposed;

    public ChatStateWarmup(Action<int> read, int intervalMs = 1000)
    {
        _read = read ?? throw new ArgumentNullException(nameof(read));
        if (intervalMs <= 0) throw new ArgumentOutOfRangeException(nameof(intervalMs));
        _intervalMs = intervalMs;
        _timer = new Timer(Probe, null, Timeout.Infinite, Timeout.Infinite);
    }

    public void SetProcess(int processId)
    {
        lock (_sync)
        {
            if (_disposed != 0) return;
            Volatile.Write(ref _processId, Math.Max(0, processId));
            _timer.Change(processId > 0 ? 0 : Timeout.Infinite, processId > 0 ? _intervalMs : Timeout.Infinite);
        }
    }

    private void Probe(object? state)
    {
        if (Interlocked.CompareExchange(ref _running, 1, 0) != 0) return;
        try
        {
            int pid = Volatile.Read(ref _processId);
            for (int attempt = 0; attempt < 2 && pid > 0 && Volatile.Read(ref _disposed) == 0; attempt++)
            {
                try { _read(pid); } catch { }
                int next = Volatile.Read(ref _processId);
                if (next == pid) break;
                pid = next;
            }
        }
        finally { Volatile.Write(ref _running, 0); }
    }

    public void Dispose()
    {
        lock (_sync)
        {
            if (_disposed != 0) return;
            Volatile.Write(ref _disposed, 1);
            Volatile.Write(ref _processId, 0);
            _timer.Dispose();
        }
    }
}
