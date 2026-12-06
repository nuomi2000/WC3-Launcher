using System.ComponentModel;
using System.Diagnostics;
using Microsoft.Win32;

namespace war3launcherWPF.Services;

public enum War3OptionKind { Toggle, Slider, Choice, Number }

public sealed record War3Choice(int Value, string Label);

/// <summary>One in-game option stored as a DWORD under HKCU\...\Warcraft III\{Gameplay|Video|Sound}.</summary>
public sealed class War3GameOption : INotifyPropertyChanged
{
    private static readonly string[] AllProps = [nameof(Value), nameof(IsOn), nameof(Text), nameof(Error), nameof(HasError), nameof(Changed)];
    public event PropertyChangedEventHandler? PropertyChanged;
    public required string Category { get; init; }
    public required string SubKey { get; init; }
    public required string Name { get; init; }
    public required string Label { get; init; }
    public War3OptionKind Kind { get; init; }
    public int Minimum { get; init; }
    public int Maximum { get; init; } = 1;
    public int Default { get; init; }
    public string Hint { get; init; } = "";
    public War3Choice[] Choices { get; init; } = [];

    private int _value, _saved;
    private string _text = "0";
    private string? _error;

    public int Value
    {
        get => _value;
        set
        {
            _value = Math.Clamp(value, Minimum, Maximum);
            _text = _value.ToString();
            _error = null;
            NotifyAll();
        }
    }

    public bool IsOn { get => Value != 0; set => Value = value ? 1 : 0; }

    /// <summary>Editable text for Number options; invalid input keeps the last valid value and reports an error.</summary>
    public string Text
    {
        get => _text;
        set
        {
            _text = value;
            if (int.TryParse(value, out int parsed) && parsed >= Minimum && parsed <= Maximum)
            {
                _error = null;
                if (_value != parsed) { _value = parsed; NotifyAll(); return; }
            }
            else _error = $"請輸入 {Minimum}–{Maximum} 的整數";
            Notify(nameof(Text)); Notify(nameof(Error)); Notify(nameof(HasError)); Notify(nameof(Changed));
        }
    }

    public string? Error => _error;
    public bool HasError => _error != null;
    public bool Changed => _value != _saved || HasError;

    internal void Load(int value) { _value = _saved = Math.Clamp(value, Minimum, Maximum); _text = _value.ToString(); _error = null; NotifyAll(); }
    internal void MarkSaved() { _saved = _value; Notify(nameof(Changed)); }

    private void NotifyAll() { foreach (string name in AllProps) Notify(name); }
    private void Notify(string name) => PropertyChanged?.Invoke(this, new(name));
}

/// <summary>Reads and writes Warcraft III 1.2x in-game options (the game's own Options menu) in the registry.</summary>
public static class War3GameOptions
{
    public const string DefaultRegistryPath = @"Software\Blizzard Entertainment\Warcraft III";
    public static readonly string[] Categories = ["遊戲性", "影像", "聲音"];
    private static readonly War3Choice[] Quality = [new(0, "低"), new(1, "中"), new(2, "高")];
    private static readonly War3Choice[] ColorDepths = [new(16, "16 位元"), new(32, "32 位元")];
    private static readonly HashSet<string> GameNames = new(["War3", "Warcraft III", "Frozen Throne"], StringComparer.OrdinalIgnoreCase);

    public static List<War3GameOption> Create()
    {
        var options = Definitions();
        foreach (var option in options) option.Load(option.Default);
        return options;
    }

    private static List<War3GameOption> Definitions() =>
    [
        // 遊戲性 (Gameplay)
        Slider("遊戲性", "Gameplay", "mousescroll", "滑鼠捲動速度", 50),
        Slider("遊戲性", "Gameplay", "keyscroll", "鍵盤捲動速度", 50),
        Toggle("遊戲性", "Gameplay", "mousescrolldisable", "停用滑鼠捲動畫面", 0, "開啟後滑鼠移到畫面邊緣不會捲動視角。"),
        Toggle("遊戲性", "Gameplay", "tooltips", "顯示提示說明", 1),
        Toggle("遊戲性", "Gameplay", "healthbars", "總是顯示生命條（原生基礎值）", 0, "決定是否持續顯示；遊戲輔助的擴充血條另行調整樣式與數值。"),
        Toggle("遊戲性", "Gameplay", "formations", "預設陣形移動", 1),
        Toggle("遊戲性", "Gameplay", "subgrouporder", "子群組排序", 0, "Tab 切換子群組時依單位優先順序排列。"),
        Toggle("遊戲性", "Gameplay", "herobar", "顯示英雄列（原生基礎值）", 1, "遊戲輔助啟用介面調整時，採用其保存值；本場快捷鍵的暫時隱藏不會寫回此處。"),
        Toggle("遊戲性", "Gameplay", "multiboardon", "顯示多功能面板（原生基礎值）", 1, "遊戲輔助啟用介面調整時，採用其保存值；本場快捷鍵的暫時隱藏不會寫回此處。"),
        Toggle("遊戲性", "Gameplay", "customkeys", "使用自訂快捷鍵", 0, "讀取遊戲目錄的 CustomKeys.txt。"),
        Toggle("遊戲性", "Gameplay", "autosaveReplay", "自動保存重播", 0),
        Number("遊戲性", "Gameplay", "netgameport", "區域網路連接埠", 6112, 1024, 65535, "預設 6112；同網路多人連線需一致。"),
        // 影像 (Video)
        Number("影像", "Video", "reswidth", "解析度寬度", 1024, 640, 7680),
        Number("影像", "Video", "resheight", "解析度高度", 768, 480, 4320),
        Choice("影像", "Video", "colordepth", "色彩深度", 32, ColorDepths),
        Number("影像", "Video", "refreshrate", "更新頻率（Hz）", 60, 50, 360),
        Slider("影像", "Video", "gamma", "亮度（Gamma）", 30),
        Choice("影像", "Video", "modeldetail", "模型細節", 2, Quality),
        Choice("影像", "Video", "animquality", "動畫品質", 2, Quality),
        Choice("影像", "Video", "texquality", "材質品質", 2, Quality),
        Choice("影像", "Video", "particles", "粒子效果", 2, Quality),
        Choice("影像", "Video", "lights", "光源", 2, Quality),
        Choice("影像", "Video", "spellfilter", "法術細節", 2, Quality),
        Toggle("影像", "Video", "unitshadows", "單位陰影", 1),
        Toggle("影像", "Video", "occlusion", "遮蔽透明", 1, "單位被建築或樹木擋住時顯示輪廓。"),
        Number("影像", "Video", "maxfps", "最大畫面更新率", 200, 30, 1000, "遊戲內建的畫面更新率上限。"),
        // 聲音 (Sound)
        Toggle("聲音", "Sound", "sfx", "啟用音效", 1),
        Slider("聲音", "Sound", "sfxvolume", "音效音量", 100),
        Toggle("聲音", "Sound", "music", "啟用音樂", 1),
        Slider("聲音", "Sound", "musicvolume", "音樂音量", 60),
        Toggle("聲音", "Sound", "ambient", "環境音效", 1),
        Toggle("聲音", "Sound", "movement", "移動音效", 1),
        Toggle("聲音", "Sound", "unit", "單位回應語音", 1),
        Toggle("聲音", "Sound", "subtitles", "字幕", 1),
        Toggle("聲音", "Sound", "positional", "3D 定位音效", 1),
        Toggle("聲音", "Sound", "environmental", "環境音場效果", 1)
    ];

    private static War3GameOption Toggle(string c, string k, string n, string l, int d, string hint = "") =>
        new() { Category = c, SubKey = k, Name = n, Label = l, Kind = War3OptionKind.Toggle, Minimum = 0, Maximum = 1, Default = d, Hint = hint };
    private static War3GameOption Slider(string c, string k, string n, string l, int d) =>
        new() { Category = c, SubKey = k, Name = n, Label = l, Kind = War3OptionKind.Slider, Minimum = 0, Maximum = 100, Default = d };
    private static War3GameOption Number(string c, string k, string n, string l, int d, int min, int max, string hint = "") =>
        new() { Category = c, SubKey = k, Name = n, Label = l, Kind = War3OptionKind.Number, Minimum = min, Maximum = max, Default = d, Hint = hint };
    private static War3GameOption Choice(string c, string k, string n, string l, int d, War3Choice[] choices) =>
        new() { Category = c, SubKey = k, Name = n, Label = l, Kind = War3OptionKind.Choice, Minimum = choices.Min(x => x.Value), Maximum = choices.Max(x => x.Value), Default = d, Choices = choices };

    /// <summary>Loads each option; missing or non-DWORD values fall back to the game default.</summary>
    public static void Load(IEnumerable<War3GameOption> options, string registryPath = DefaultRegistryPath)
    {
        foreach (var group in options.GroupBy(o => o.SubKey))
        {
            using var key = Registry.CurrentUser.OpenSubKey(registryPath + "\\" + group.Key);
            foreach (var option in group)
            {
                int value = key?.GetValue(option.Name) is int stored ? stored : option.Default;
                if (option.Kind == War3OptionKind.Choice && option.Choices.All(c => c.Value != value)) value = option.Default;
                option.Load(value);
            }
        }
    }

    /// <summary>Writes only options whose value changed. Throws when the game is running.</summary>
    public static int Save(IEnumerable<War3GameOption> options, string registryPath = DefaultRegistryPath, bool checkGameRunning = true)
    {
        var list = options.ToList();
        if (list.FirstOrDefault(o => o.HasError) is { } invalid)
            throw new InvalidOperationException($"{invalid.Category}「{invalid.Label}」：{invalid.Error}");
        if (checkGameRunning && RunningGameDetector() is string running)
            throw new InvalidOperationException($"偵測到「{running}」正在執行。魔獸關閉時會寫回自己的設定並覆蓋修改，請先關閉遊戲再保存。");

        int written = 0;
        foreach (var group in list.Where(o => o.Changed).GroupBy(o => o.SubKey))
        {
            using var key = Registry.CurrentUser.CreateSubKey(registryPath + "\\" + group.Key, writable: true);
            foreach (var option in group) { key.SetValue(option.Name, option.Value, RegistryValueKind.DWord); written++; }
        }
        foreach (var option in list) option.MarkSaved();
        return written;
    }

    public static Func<string?> RunningGameDetector { get; set; } = FindRunningGame;

    public static string? FindRunningGame()
    {
        var processes = Process.GetProcesses();
        try
        {
            foreach (var process in processes)
            {
                try { if (GameNames.Contains(process.ProcessName)) return process.ProcessName; }
                catch { }
            }
            return null;
        }
        finally { foreach (var process in processes) process.Dispose(); }
    }
}
