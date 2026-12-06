using System.Diagnostics;
using System.IO;
using war3launcherWPF.Config;

namespace war3launcherWPF.Services;

// Read-only validation against the running loader. Its cold switches and keys
// can differ from disk after the launcher closes; never infer them from JSON.
internal static class RuntimeInputOwnership
{
    internal const uint Free = 0x494B0001, Reserved = 0x494B0002;
    internal const string Unknown = "無法確認正在運行的遊戲之快捷鍵佔用狀態，Windows 快捷鍵暫停；請使用新版載入器重新啟動對應遊戲後重試。";
    internal const string ReservedConflict = "快捷鍵仍由正在運行的遊戲功能使用，Windows 快捷鍵未啟用；請更換組合鍵或重新啟動對應遊戲。";

    internal readonly record struct LocalOwnershipSnapshot(string?[] Errors, bool Synchronized, object? ConfigToken, bool AnyCandidate);
    internal sealed record LiveTarget(WfeGraphicsRefresh.Target Target, bool HasOwnerProperty, uint InputGeneration);
    internal readonly record struct TargetEnumeration(LiveTarget[] Targets, bool FailClosedUnknown);
    internal readonly record struct TargetQueryResult(string?[] Errors, bool Settled);

    private static uint EncodeChord(ChatBinding binding)
    {
        var key = ChatKey.Parse(binding.Key);
        uint modifiers = ((key.Modifiers & 2) != 0 ? 1u : 0u) | ((key.Modifiers & 1) != 0 ? 2u : 0u)
            | ((key.Modifiers & 4) != 0 ? 4u : 0u) | ((key.Modifiers & 8) != 0 ? 8u : 0u);
        return key.VirtualKey | (modifiers << 8);
    }

    internal static LocalOwnershipSnapshot LocalConflicts(AppConfig? saved, bool synchronized, ChatBinding[] bindings, bool font = false)
    {
        var used = synchronized && saved != null ? SharedHotkeyOwnership.UsedWindowsKeys(saved, font) : null;
        var errors = new string?[bindings.Length];
        bool anyCandidate = false;
        for (int i = 0; i < bindings.Length; i++)
        {
            errors[i] = !synchronized ? "遊戲設定尚未確認更新，Windows 快捷鍵暫停。" :
                used == null ? null : SharedHotkeyOwnership.WindowsConflict(used, bindings[i]);
            if (errors[i] == null && bindings[i].Enabled) anyCandidate = true;
        }
        return new LocalOwnershipSnapshot(errors, synchronized, saved, anyCandidate);
    }

    internal static TargetEnumeration EnumerateLiveTargets(
        Func<IEnumerable<WfeGraphicsRefresh.Target>>? enumerate = null,
        Func<nint, bool>? hasOwnerProperty = null,
        Func<nint, uint>? readInputGeneration = null)
    {
        var list = new List<LiveTarget>();
        var seen = new HashSet<uint>();
        var ownerCheck = hasOwnerProperty ?? NativeGameWindowControls.HasOwnerProperty;
        var genRead = readInputGeneration ?? NativeGameWindowControls.ReadInputGeneration;
        foreach (var target in (enumerate ?? WfeGraphicsRefresh.Enumerate)())
        {
            if (target.Window == 0 || target.ProcessId == 0 || target.ClassName != "Warcraft III") continue;
            if (string.IsNullOrEmpty(target.ImagePath)) return new TargetEnumeration([], FailClosedUnknown: true);
            string image;
            try { image = Path.GetFullPath(target.ImagePath); }
            catch (Exception e) when (e is ArgumentException or NotSupportedException or PathTooLongException)
            { return new TargetEnumeration([], FailClosedUnknown: true); }
            // RegisterHotKey is global: another installation must not lose its key either.
            if (!GameWindowTarget.IsGameImage(image) || !seen.Add(target.ProcessId)) continue;
            if (seen.Count > 16) return new TargetEnumeration([], FailClosedUnknown: true);
            list.Add(new LiveTarget(target, ownerCheck(target.Window), genRead(target.Window)));
        }
        return new TargetEnumeration(list.ToArray(), FailClosedUnknown: false);
    }

    internal static TargetQueryResult QueryTargetConflicts(
        string basePath, WfeGraphicsRefresh.Target target, ChatBinding[] bindings,
        string?[]? localErrors = null, Stopwatch? budget = null,
        Func<WfeGraphicsRefresh.Target, uint, uint?>? query = null,
        Func<WfeGraphicsRefresh.Target, bool>? current = null)
    {
        _ = Path.GetFullPath(basePath);
        var errors = new string?[bindings.Length];
        bool settled = true;
        var elapsed = budget ?? Stopwatch.StartNew();
        var queryFn = query ?? Query;
        var currentFn = current ?? WfeGraphicsRefresh.IsCurrent;
        for (int i = 0; i < bindings.Length; i++)
        {
            if (!bindings[i].Enabled || (localErrors != null && i < localErrors.Length && localErrors[i] != null)) continue;
            uint chord = EncodeChord(bindings[i]);
            if (elapsed.ElapsedMilliseconds > 2000 || !currentFn(target))
            {
                for (int j = i; j < bindings.Length; j++)
                    if (bindings[j].Enabled && (localErrors == null || j >= localErrors.Length || localErrors[j] == null))
                        errors[j] = Unknown;
                settled = false;
                break;
            }
            uint? result = queryFn(target, chord);
            if (result == Reserved) errors[i] = ReservedConflict;
            else if (result != Free) { errors[i] = Unknown; settled = false; }
        }
        return new TargetQueryResult(errors, settled);
    }

    internal static Task<string?[]> ConflictsAsync(string root, AppConfig? saved, bool synchronized, ChatBinding[] bindings, bool font = false)
    {
        var local = LocalConflicts(saved, synchronized, bindings, font);
        var errors = local.Errors;
        return Task.Run(() =>
        {
            if (!local.AnyCandidate) return errors;
            var watch = Stopwatch.StartNew();
            var targets = WfeGraphicsRefresh.Enumerate().ToArray();
            if (targets.Length == 0) return errors;
            for (int i = 0; i < bindings.Length; i++)
                if (errors[i] == null)
                    errors[i] = watch.ElapsedMilliseconds > 2000 ? Unknown : Conflict(root, [bindings[i]], () => targets);
            return errors;
        });
    }

    internal static string? Conflict(string basePath, IEnumerable<ChatBinding> bindings,
        Func<IEnumerable<WfeGraphicsRefresh.Target>>? enumerate = null,
        Func<WfeGraphicsRefresh.Target, uint, uint?>? query = null,
        Func<WfeGraphicsRefresh.Target, bool>? current = null)
    {
        uint[] keys = bindings.Where(b => b.Enabled).Select(EncodeChord).Distinct().ToArray();
        if (keys.Length == 0) return null;
        _ = Path.GetFullPath(basePath);
        var elapsed = Stopwatch.StartNew();
        var targets = EnumerateLiveTargets(enumerate, static _ => false, static _ => 0u);
        if (targets.FailClosedUnknown) return Unknown;
        var currentFn = current ?? WfeGraphicsRefresh.IsCurrent;
        var queryFn = query ?? Query;
        foreach (var live in targets.Targets)
        {
            foreach (uint key in keys)
            {
                if (elapsed.ElapsedMilliseconds > 2000 || !currentFn(live.Target)) return Unknown;
                uint? result = queryFn(live.Target, key);
                if (result == Reserved) return ReservedConflict;
                if (result != Free) return Unknown;
            }
        }
        return null;
    }

    private static uint? Query(WfeGraphicsRefresh.Target target, uint key) => NativeGameWindowControls.ReadInputKey(target.Window, key);
}
