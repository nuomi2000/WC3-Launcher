using System.IO;

namespace war3launcherWPF.Services;

// Keep the selected HWND tied to the installation and process identity across awaits.
internal sealed class GameWindowTarget
{
    private readonly string _root;
    private readonly Func<IEnumerable<WfeGraphicsRefresh.Target>> _enumerate;
    private readonly Func<WfeGraphicsRefresh.Target, bool> _current;
    private readonly object _sync = new();
    private readonly Dictionary<nint, WfeGraphicsRefresh.Target> _selected = [];

    internal GameWindowTarget(string root, Func<IEnumerable<WfeGraphicsRefresh.Target>>? enumerate = null,
        Func<WfeGraphicsRefresh.Target, bool>? current = null)
    {
        _root = Path.TrimEndingDirectorySeparator(Path.GetFullPath(root));
        _enumerate = enumerate ?? WfeGraphicsRefresh.Enumerate;
        _current = current ?? WfeGraphicsRefresh.IsCurrent;
    }

    internal static bool IsGameImage(string path) =>
        Path.GetFileName(path) is var name &&
        (name.Equals("war3.exe", StringComparison.OrdinalIgnoreCase) || name.Equals("Warcraft III.exe", StringComparison.OrdinalIgnoreCase));

    internal nint Find(Func<nint, bool>? eligible = null)
    {
        foreach (var target in _enumerate())
        {
            if (!WfeGraphicsRefresh.MatchesInstall(target, _root) || !_current(target) || (eligible != null && !eligible(target.Window)))
                continue;
            lock (_sync)
            {
                // Another search must not discard an earlier operation's pending restore.
                if (!_selected.ContainsKey(target.Window) && _selected.Count >= 512)
                {
                    foreach (var old in _selected.Values.Where(v => !_current(v)).ToArray()) _selected.Remove(old.Window);
                    if (_selected.Count >= 512) return 0;
                }
                _selected[target.Window] = target;
            }
            return target.Window;
        }
        return 0;
    }

    internal bool IsCurrent(nint window)
    {
        if (window == 0) return false;
        WfeGraphicsRefresh.Target? selected;
        lock (_sync) if (!_selected.TryGetValue(window, out selected)) return false;
        if (_current(selected)) return true;
        lock (_sync) if (_selected.TryGetValue(window, out var current) && current == selected) _selected.Remove(window);
        return false;
    }

    internal void Require(nint window)
    {
        if (!IsCurrent(window)) throw new InvalidOperationException("所選遊戲視窗已關閉或已變更，請重新選取遊戲視窗。");
    }
}
