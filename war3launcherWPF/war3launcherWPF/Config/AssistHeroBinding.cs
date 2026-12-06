using System.Text.Json.Serialization;

namespace war3launcherWPF.Config;

public sealed class WfeHeroBinding
{
    public string Key { get; set; } = "";
    public bool MoveCamera { get; set; } = true;
    [JsonIgnore] public string Slot { get; internal set; } = "";
    public WfeHeroBinding Copy() => (WfeHeroBinding)MemberwiseClone();

    public static string? Validate(WfeHeroBinding[]? values)
    {
        if (values == null || values.Length != 7) return "英雄快捷鍵需包含七個格位。";
        var used = new HashSet<(int Code, int Modifiers)>();
        foreach (var binding in values) {
            if (binding?.Key == null || binding.Key.Length > 40) return "英雄快捷鍵無效。";
            if (binding.Key.Length == 0) continue;
            var key = WfeCommandBinding.Parse(binding.Key);
            if (key.Code == 0) return "英雄快捷鍵無效；留白可停用該格。";
            if (!used.Add(key)) return "英雄格位之間不可使用相同快捷鍵。";
        }
        return null;
    }
}
