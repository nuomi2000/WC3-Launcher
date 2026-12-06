namespace war3launcherWPF.Services;

// Keyboard transitions protect typing even when a helper leaves the memory flag at zero.
public sealed class ChatInputGuard
{
    private readonly HashSet<int> _held = new();
    private int _processId;
    private bool _openedByEnter;
    private long _resumeAfter;
    public int Revision { get; private set; }

    public void Reset()
    {
        _held.Clear(); _processId = 0; _openedByEnter = false; _resumeAfter = 0; Revision++;
    }

    public void Observe(int processId, int key, bool down, bool ownInput, int memoryState, long now, bool altDown = false)
    {
        if (ownInput) return;
        if (processId != _processId)
        {
            _held.Clear(); _openedByEnter = false; _resumeAfter = 0;
            _processId = processId; Revision++;
        }
        if (!down) { _held.Remove(key); return; }
        if (!_held.Add(key)) return; // Holding Enter must not repeatedly toggle chat.
        if (key == 0x0D && altDown) return; // Alt+Enter changes the window, not the chat latch.
        if (key == 0x0D)
        {
            _openedByEnter = !(_openedByEnter || memoryState == 1);
            _resumeAfter = now + 120;
            Revision++;
        }
        else if (key == 0x1B)
        {
            _openedByEnter = false;
            _resumeAfter = now + 120;
            Revision++;
        }
    }
    public void LoseFocus()
    {
        _held.Clear(); Revision++;
        // Keep a known open chat across Alt+Tab; losing focus does not close it.
    }
    public bool CanAct(int processId, int memoryState, long now) =>
        processId != 0 && processId == _processId && !_openedByEnter && now >= _resumeAfter && memoryState == 0;
}
