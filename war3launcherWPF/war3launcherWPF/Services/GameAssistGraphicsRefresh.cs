using System.Buffers.Binary;
using System.IO;
using war3launcherWPF.Config;
using static war3launcherWPF.Utils.Win32Native;

namespace war3launcherWPF.Services;

internal static class WfeGraphicsRefresh
{
    internal const uint Protocol = 0x31474657; // WFG1
    internal sealed record Target(nint Window, uint ProcessId, string ClassName, string? ImagePath);
    internal readonly record struct Result(int Accepted, int Failed);

    internal static bool MatchesInstall(Target target, string normalizedRoot)
    {
        if (target.Window == 0 || target.ProcessId == 0 || target.ClassName != "Warcraft III" || string.IsNullOrEmpty(target.ImagePath))
            return false;
        string image;
        try { image = Path.GetFullPath(target.ImagePath); }
        catch (Exception ex) when (ex is ArgumentException or NotSupportedException or PathTooLongException) { return false; }
        return GameWindowTarget.IsGameImage(image) &&
            string.Equals(Path.GetDirectoryName(image), normalizedRoot, StringComparison.OrdinalIgnoreCase);
    }

    internal static byte[] Encode(WfeSettings settings)
    {
        if (settings.ValidationError is string error) throw new InvalidDataException(error);
        uint[] fields = [1, (uint)settings.GraphicsRefreshRate, (uint)settings.GraphicsFpsLimit,
            settings.VSync ? 1u : 0u, settings.FrameBufferUnlocked ? 1u : 0u, settings.FpsDisplay ? 1u : 0u,
            settings.FpsInLobby ? 1u : 0u, settings.AdvancedFps ? 1u : 0u, settings.GraphicsAutoUpdate ? 1u : 0u];
        byte[] payload = new byte[fields.Length * 4];
        for (int i = 0; i < fields.Length; ++i) BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(i * 4), fields[i]);
        return payload;
    }

    internal static Result Apply(string basePath, WfeSettings settings, bool assistanceEnabled,
        Func<IEnumerable<Target>>? enumerate = null, Func<Target, byte[], bool>? send = null)
    {
        if (!assistanceEnabled || !settings.Graphics)
            throw new InvalidOperationException("請先啟用遊戲輔助與圖形設定，再重新啟動遊戲。現有開關沒有變更。");
        byte[] payload = Encode(settings);
        string folder = Path.TrimEndingDirectorySeparator(Path.GetFullPath(basePath));
        int accepted = 0, failed = 0;
        var seen = new HashSet<uint>();
        foreach (var target in (enumerate ?? Enumerate)())
        {
            if (!MatchesInstall(target, folder) || !seen.Add(target.ProcessId)) continue;
            if (seen.Count > 16) break;
            if ((send ?? Send)(target, payload)) ++accepted; else ++failed;
        }
        if (accepted == 0)
            throw new InvalidOperationException(failed == 0
                ? "此遊戲資料夾沒有正在運行的魔獸視窗。設定已保存，會在下次啟動時使用。"
                : "遊戲沒有接受刷新要求。請確認使用新版內置遊戲輔助，且遊戲與啟動器的權限一致。設定已保存。");
        return new(accepted, failed);
    }

    internal static IEnumerable<Target> Enumerate()
    {
        var targets = new List<Target>();
        bool Collect(nint window, string? knownClass = null)
        {
            if ((knownClass ?? TryGetWindowClassName(window)) != "Warcraft III") return true;
            GetWindowThreadProcessId(window, out uint processId);
            targets.Add(new(window, processId, "Warcraft III", TryQueryProcessImagePath(processId)));
            return targets.Count < 512;
        }
        void ScanTop(string className, Func<nint, bool> onWindow)
        {
            var seen = new HashSet<nint>();
            nint after = 0;
            for (int i = 0; i < 512 && targets.Count < 512; ++i)
            {
                nint window = FindWindowExW(0, after, className, null);
                if (window == 0 || !seen.Add(window)) break;
                after = window;
                if (!onWindow(window)) break;
            }
        }
        ScanTop("Warcraft III", w => Collect(w, "Warcraft III"));
        ScanTop("Black Warcraft III", wrapper => { EnumChildWindows(wrapper, (child, _) => targets.Count < 512 && Collect(child), 0); return true; });
        return targets;
    }

    internal static bool IsCurrent(Target target)
    {
        // Re-check the process identity immediately before addressing the HWND.
        GetWindowThreadProcessId(target.Window, out uint processId);
        return processId == target.ProcessId &&
            string.Equals(TryGetWindowClassName(target.Window), target.ClassName, StringComparison.Ordinal) &&
            TryQueryProcessImagePath(processId) is string image &&
            string.Equals(image, target.ImagePath, StringComparison.OrdinalIgnoreCase);
    }

    private static bool Send(Target target, byte[] payload) =>
        IsCurrent(target) && TrySendCopyData(target.Window, Protocol, payload, 500, out nuint result) && result == Protocol;
}
