using System.IO;
using war3launcherWPF.Config;

namespace war3launcherWPF.Services;

public sealed class NamedLauncherProfile
{
    public string Name { get; set; } = string.Empty;
    public long UpdatedUtcTicks { get; set; }
    public string ConfigJson { get; set; } = string.Empty;
}

internal sealed class LauncherProfilesDocument
{
    public int Version { get; set; } = 1;
    public List<NamedLauncherProfile> Profiles { get; set; } = new();
}

public static class LauncherProfileStore
{
    private const int MaxProfiles = 50;
    private static readonly AtomicJsonStore.PathSlot Slot = new("WC3", "LauncherProfiles.v1.json");

    internal static string? OverrideStorePath { get => Slot.OverridePath; set => Slot.OverridePath = value; }
    public static string GetStorePath() => Slot.GetPath();

    public static IReadOnlyList<string> ListProfileNames()
    {
        lock (Slot.Gate)
            return LoadDoc(false).Profiles.Select(p => p.Name).Where(n => !string.IsNullOrWhiteSpace(n))
                .OrderBy(n => n, StringComparer.CurrentCultureIgnoreCase).ToArray();
    }

    public static void SaveProfile(string profileName, AppConfig config)
    {
        ArgumentNullException.ThrowIfNull(config);
        string cleanName = AtomicJsonStore.ValidateShortName(profileName, "設定方案名稱");
        var copy = config.Copy();
        copy.Name = ConfigValidator.NormalizePlayerName(copy.Name);
        var validation = ConfigValidator.ValidateConfig(copy, checkSharedKeys: false);
        if (!validation.IsValid) throw new InvalidDataException("無法儲存設定方案：" + string.Join("；", validation.Errors));

        string serialized = ConfigurationJson.Serialize(copy);
        lock (Slot.Gate)
        {
            var doc = LoadDoc();
            doc.Profiles.RemoveAll(p => string.Equals(p.Name, cleanName, StringComparison.OrdinalIgnoreCase));
            if (doc.Profiles.Count >= MaxProfiles) throw new InvalidOperationException($"命名設定方案最多儲存 {MaxProfiles} 組，請先刪除舊方案。");
            doc.Profiles.Add(new NamedLauncherProfile { Name = cleanName, UpdatedUtcTicks = DateTime.UtcNow.Ticks, ConfigJson = serialized });
            SaveDoc(doc);
        }
    }

    public static AppConfig LoadProfile(string profileName)
    {
        if (string.IsNullOrWhiteSpace(profileName)) throw new ArgumentException("請選擇要載入的設定方案。", nameof(profileName));
        NamedLauncherProfile? hit;
        lock (Slot.Gate)
            hit = LoadDoc().Profiles.FirstOrDefault(p => string.Equals(p.Name, profileName.Trim(), StringComparison.OrdinalIgnoreCase));
        if (hit == null || string.IsNullOrWhiteSpace(hit.ConfigJson)) throw new KeyNotFoundException($"找不到設定方案「{profileName}」。");

        var parsed = ConfigurationJson.Deserialize(hit.ConfigJson) ?? throw new InvalidDataException($"設定方案「{profileName}」內容損毀，無法讀取。");
        var validation = ConfigValidator.ValidateConfig(parsed, checkSharedKeys: false);
        if (!validation.IsValid) throw new InvalidDataException($"設定方案「{profileName}」驗證未通過：" + string.Join("；", validation.Errors));
        return parsed.Copy();
    }

    public static bool DeleteProfile(string profileName)
    {
        if (string.IsNullOrWhiteSpace(profileName)) return false;
        lock (Slot.Gate)
        {
            var doc = LoadDoc();
            int removed = doc.Profiles.RemoveAll(p => string.Equals(p.Name, profileName.Trim(), StringComparison.OrdinalIgnoreCase));
            if (removed > 0) SaveDoc(doc);
            return removed > 0;
        }
    }

    private static LauncherProfilesDocument LoadDoc(bool throwOnTransientIo = true) =>
        AtomicJsonStore.LoadDocument<LauncherProfilesDocument>(GetStorePath(), 64L * 1024 * 1024, "命名設定方案檔案超過安全容量上限（64 MB）。", throwOnTransientIo);

    private static void SaveDoc(LauncherProfilesDocument doc) =>
        AtomicJsonStore.WriteJsonAtomic(GetStorePath(), doc, AtomicJsonStore.IndentedOptions);
}
