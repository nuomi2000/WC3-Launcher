using System.IO;
using System.Text;
using System.Text.Json;
using static war3launcherWPF.Services.SafeArchiveIo;

namespace war3launcherWPF.Services;

public sealed class ModProfileEntry
{
    public string Name { get; set; } = string.Empty;
    public long UpdatedUtcTicks { get; set; }
    public Dictionary<string, bool> ModStates { get; set; } = new(StringComparer.OrdinalIgnoreCase);
}

internal sealed class ModProfileDocument
{
    public int Version { get; set; } = 1;
    public List<ModProfileEntry> Profiles { get; set; } = new();
}

public static class ModProfileStore
{
    private const int MaxProfiles = 64;
    private static readonly AtomicJsonStore.PathSlot Slot = new("WC3", "ModProfiles.v1.json");
    private static readonly (string SubDir, string[] Extensions)[] AllowedModTargets =
    [
        (".", [".mix", ".asi"]),
        ("Mods", [".dll", ".mpq", ".mix"]),
        ("Extensions", [".mpq", ".mix", ".asi", ".dll"])
    ];

    internal static string? OverrideStorePath { get => Slot.OverridePath; set => Slot.OverridePath = value; }
    public static string GetStorePath() => Slot.GetPath();

    public static bool IsProtectedCoreFile(string fileNameWithoutDisabled) =>
        fileNameWithoutDisabled.Equals("SodaFat.mix", StringComparison.OrdinalIgnoreCase) ||
        fileNameWithoutDisabled.Equals("yd_loader.dll", StringComparison.OrdinalIgnoreCase);

    public static bool IsAllowedModRelativePath(string? relKey)
    {
        if (string.IsNullOrWhiteSpace(relKey)) return false;
        string norm = relKey.Trim().Replace('\\', '/');
        if (norm.StartsWith('/') || norm.Contains(':', StringComparison.Ordinal) || norm.EndsWith(".disabled", StringComparison.OrdinalIgnoreCase))
            return false;
        string[] parts = norm.Split('/');
        if (parts.Length is < 1 or > 2 || parts.Any(p => string.IsNullOrEmpty(p) || p is "." or "..")) return false;
        string dir = parts.Length == 1 ? "." : parts[0], fileName = parts[^1];
        if (string.IsNullOrWhiteSpace(fileName) || fileName.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0 || IsProtectedCoreFile(fileName))
            return false;
        string ext = Path.GetExtension(fileName);
        return AllowedModTargets.Any(t => t.SubDir.Equals(dir, StringComparison.OrdinalIgnoreCase) &&
            t.Extensions.Any(e => ext.Equals(e, StringComparison.OrdinalIgnoreCase)));
    }

    public static Dictionary<string, bool> CaptureCurrentStates(string installPath)
    {
        var states = new Dictionary<string, bool>(StringComparer.OrdinalIgnoreCase);
        if (string.IsNullOrWhiteSpace(installPath) || !Directory.Exists(installPath)) return states;
        string fullRoot = Path.GetFullPath(installPath);

        foreach (var (subDir, extensions) in AllowedModTargets)
        {
            string dir = subDir == "." ? fullRoot : Path.Combine(fullRoot, subDir);
            if (!Directory.Exists(dir)) continue;
            try { MapArchiveEditor.RejectExportLinks(dir, allowCloudAncestors: true); } catch { continue; }
            foreach (string ext in extensions)
            {
                foreach (string f in Directory.EnumerateFiles(dir, "*" + ext, SafeEnumFlat))
                    if (!IsProtectedCoreFile(Path.GetFileName(f))) states[Path.GetRelativePath(fullRoot, f).Replace('\\', '/')] = true;
                foreach (string f in Directory.EnumerateFiles(dir, "*" + ext + ".disabled", SafeEnumFlat))
                {
                    string origName = Path.GetFileName(f)[..^9];
                    if (!IsProtectedCoreFile(origName))
                        states.TryAdd(Path.GetRelativePath(fullRoot, Path.Combine(Path.GetDirectoryName(f)!, origName)).Replace('\\', '/'), false);
                }
            }
        }
        return states;
    }

    private static ModProfileEntry? FindProfile(string profileName, bool throwOnTransientIo)
    {
        lock (Slot.Gate)
            return LoadDoc(throwOnTransientIo).Profiles.FirstOrDefault(p => p.Name.Equals(profileName.Trim(), StringComparison.OrdinalIgnoreCase));
    }

    public static List<ModProfileEntry> ListProfiles()
    {
        lock (Slot.Gate)
            return LoadDoc(false).Profiles.OrderBy(p => p.Name, StringComparer.CurrentCultureIgnoreCase).Select(CloneEntry).ToList();
    }

    public static ModProfileEntry SaveProfile(string profileName, string installPath)
    {
        string cleanName = AtomicJsonStore.ValidateShortName(profileName, "模組方案名稱");
        var states = CaptureCurrentStates(installPath);
        lock (Slot.Gate)
        {
            var doc = LoadDoc();
            doc.Profiles.RemoveAll(p => p.Name.Equals(cleanName, StringComparison.OrdinalIgnoreCase));
            if (doc.Profiles.Count >= MaxProfiles) throw new InvalidOperationException($"模組方案最多儲存 {MaxProfiles} 組，請先刪除舊方案。");
            var entry = new ModProfileEntry { Name = cleanName, UpdatedUtcTicks = DateTime.UtcNow.Ticks, ModStates = new(states, StringComparer.OrdinalIgnoreCase) };
            doc.Profiles.Add(entry);
            SaveDoc(doc);
            return CloneEntry(entry);
        }
    }

    public static bool DeleteProfile(string profileName)
    {
        if (string.IsNullOrWhiteSpace(profileName)) return false;
        lock (Slot.Gate)
        {
            var doc = LoadDoc();
            int removed = doc.Profiles.RemoveAll(p => p.Name.Equals(profileName.Trim(), StringComparison.OrdinalIgnoreCase));
            if (removed > 0) SaveDoc(doc);
            return removed > 0;
        }
    }

    public static (int EnabledCount, int DisabledCount, int SkippedMissing) ApplyProfile(string profileName, string installPath)
    {
        if (string.IsNullOrWhiteSpace(profileName)) throw new ArgumentException("請指定要套用的模組方案名稱。", nameof(profileName));
        if (string.IsNullOrWhiteSpace(installPath) || !Directory.Exists(installPath)) throw new DirectoryNotFoundException("找不到遊戲安裝目錄。");
        var target = FindProfile(profileName, true) ?? throw new KeyNotFoundException($"找不到模組方案「{profileName}」。");
        return ApplyStatesSnapshot(target.ModStates, installPath);
    }

    public static (int EnabledCount, int DisabledCount, int SkippedMissing) ApplyStatesSnapshot(IReadOnlyDictionary<string, bool> modStates, string installPath)
    {
        ArgumentNullException.ThrowIfNull(modStates);
        if (string.IsNullOrWhiteSpace(installPath) || !Directory.Exists(installPath)) throw new DirectoryNotFoundException("找不到遊戲安裝目錄。");

        string fullRoot = Path.GetFullPath(installPath);
        string rootPrefix = fullRoot.TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar;
        MapArchiveEditor.RejectExportLinks(fullRoot, allowCloudAncestors: true);

        int enabledChanged = 0, disabledChanged = 0, missing = 0;
        var appliedMoves = new List<(string Current, string Original)>();
        void TrackMove(string src, string dst) { File.Move(src, dst); appliedMoves.Add((dst, src)); }

        try
        {
            foreach (var (relKey, wantEnabled) in modStates)
            {
                if (!IsAllowedModRelativePath(relKey)) continue;
                string canonical = Path.GetFullPath(Path.Combine(fullRoot, relKey.Replace('/', Path.DirectorySeparatorChar)));
                if (!canonical.StartsWith(rootPrefix, StringComparison.OrdinalIgnoreCase) || IsProtectedCoreFile(Path.GetFileName(canonical))) continue;
                string disabled = canonical + ".disabled";

                if (wantEnabled)
                {
                    if (File.Exists(canonical)) continue;
                    if (!File.Exists(disabled)) { missing++; continue; }
                    MapArchiveEditor.RejectExportLinks(disabled, allowCloudAncestors: true);
                    MapArchiveEditor.RejectExportLinks(canonical, allowCloudAncestors: true);
                    TrackMove(disabled, canonical);
                    enabledChanged++;
                }
                else
                {
                    if (!File.Exists(canonical)) { if (!File.Exists(disabled)) missing++; continue; }
                    MapArchiveEditor.RejectExportLinks(canonical, allowCloudAncestors: true);
                    MapArchiveEditor.RejectExportLinks(disabled, allowCloudAncestors: true);
                    if (File.Exists(disabled)) TrackMove(disabled, disabled + ".prev-" + Guid.NewGuid().ToString("N")[..6]);
                    TrackMove(canonical, disabled);
                    disabledChanged++;
                }
            }
        }
        catch
        {
            for (int i = appliedMoves.Count - 1; i >= 0; i--)
                try { var (cur, orig) = appliedMoves[i]; if (File.Exists(cur) && !File.Exists(orig)) File.Move(cur, orig); } catch { }
            throw;
        }
        return (enabledChanged, disabledChanged, missing);
    }

    public static string GetPendingRestorePath(string installPath) =>
        Path.Combine(SodaFatRuntime.GetRuntimeDirectory(installPath), "PendingModRestore.v1.json");

    public static bool HasPendingTemporaryRestore(string installPath) =>
        !string.IsNullOrWhiteSpace(installPath) && File.Exists(GetPendingRestorePath(installPath));

    public static bool ApplyTemporaryForLaunch(string modProfileName, string installPath)
    {
        if (string.IsNullOrWhiteSpace(modProfileName) || string.IsNullOrWhiteSpace(installPath) || !Directory.Exists(installPath)) return false;
        if (FindProfile(modProfileName, false) is not { } target) return false;

        string pendingPath = GetPendingRestorePath(installPath);
        if (File.Exists(pendingPath) && !RestoreTemporaryIfAny(installPath))
            throw new IOException("上次啟動套用的暫時模組方案尚未還原（可能仍有魔獸爭霸 III 執行中或模組檔案遭鎖定），請先關閉遊戲後再試。");

        bool wrotePendingNow = !File.Exists(pendingPath);
        if (wrotePendingNow) AtomicJsonStore.WriteJsonAtomic(pendingPath, CaptureCurrentStates(installPath), AtomicJsonStore.IndentedOptions);
        try { ApplyStatesSnapshot(target.ModStates, installPath); return true; }
        catch { if (wrotePendingNow) try { RestoreTemporaryIfAny(installPath); } catch { } throw; }
    }

    public static bool RestoreTemporaryIfAny(string installPath)
    {
        if (string.IsNullOrWhiteSpace(installPath) || !Directory.Exists(installPath)) return false;
        string pendingPath = GetPendingRestorePath(installPath);
        if (!File.Exists(pendingPath)) return false;
        try
        {
            MapArchiveEditor.RejectExportLinks(pendingPath, allowCloudAncestors: true);
            Dictionary<string, bool>? states;
            try { states = JsonSerializer.Deserialize<Dictionary<string, bool>>(File.ReadAllText(pendingPath, Encoding.UTF8)); }
            catch (JsonException) { SafeDelete(pendingPath); return false; }
            if (states != null) ApplyStatesSnapshot(states, installPath);
            File.Delete(pendingPath);
            return true;
        }
        catch { return false; }
    }

    internal static int MergeImportedProfiles(IEnumerable<ModProfileEntry> incoming)
    {
        if (incoming == null) return 0;
        lock (Slot.Gate)
        {
            var doc = LoadDoc();
            int merged = 0;
            foreach (var raw in incoming)
            {
                if (raw == null || string.IsNullOrWhiteSpace(raw.Name)) continue;
                string cleanName;
                try { cleanName = AtomicJsonStore.ValidateShortName(raw.Name, "模組方案名稱"); } catch { continue; }
                var sanitized = new Dictionary<string, bool>(StringComparer.OrdinalIgnoreCase);
                foreach (var (k, v) in raw.ModStates ?? [])
                    if (IsAllowedModRelativePath(k)) sanitized[k.Trim().Replace('\\', '/')] = v;

                doc.Profiles.RemoveAll(p => p.Name.Equals(cleanName, StringComparison.OrdinalIgnoreCase));
                if (doc.Profiles.Count >= MaxProfiles) break;
                doc.Profiles.Add(new ModProfileEntry { Name = cleanName, UpdatedUtcTicks = raw.UpdatedUtcTicks > 0 ? raw.UpdatedUtcTicks : DateTime.UtcNow.Ticks, ModStates = sanitized });
                merged++;
            }
            if (merged > 0) SaveDoc(doc);
            return merged;
        }
    }

    private static ModProfileEntry CloneEntry(ModProfileEntry src) => new()
    {
        Name = src.Name, UpdatedUtcTicks = src.UpdatedUtcTicks,
        ModStates = new(src.ModStates ?? new(), StringComparer.OrdinalIgnoreCase)
    };

    private static ModProfileDocument LoadDoc(bool throwOnTransientIo = true) =>
        AtomicJsonStore.LoadDocument<ModProfileDocument>(GetStorePath(), 16L * 1024 * 1024, "模組方案設定檔超過安全容量上限（16 MB）。", throwOnTransientIo);

    private static void SaveDoc(ModProfileDocument doc) =>
        AtomicJsonStore.WriteJsonAtomic(GetStorePath(), doc, AtomicJsonStore.IndentedOptions);
}
