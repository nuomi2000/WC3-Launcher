using System.IO;
using war3launcherWPF.ViewModels;

namespace war3launcherWPF.Services;

public record SettingChoice(string Value, string Label);
public sealed class AdvancedOption(string group, string section, string key, string label, string defaultValue,
    string kind = "Toggle", string hint = "", SettingChoice[]? choices = null) : BaseViewModel
{
    public string Group { get; } = group;
    public string Section { get; } = section;
    public string Key { get; } = key;
    public string Label { get; } = label;
    public string DefaultValue { get; } = defaultValue;
    public string Kind { get; } = kind;
    public string Hint { get; } = hint;
    public SettingChoice[] Choices { get; set; } = choices ?? [];
    public bool Plugin => Group == "遊戲插件";
    public string? Original { get; set; }
    private string _value = defaultValue;
    public string Value { get => _value; set { if (SetProperty(ref _value, value)) { OnPropertyChanged(nameof(Enabled)); OnPropertyChanged(nameof(Changed)); } } }
    public bool Enabled { get => Value != "0"; set => Value = value ? "1" : "0"; }
    public bool Changed => Value != (Original ?? DefaultValue) || (Plugin && Key.Equals("yd_jass_debug.dll", StringComparison.OrdinalIgnoreCase) && Original == null);
    public void Validate()
    {
        if (Value == null || Value.IndexOfAny(['\r','\n','\0']) >= 0 || Value.Length > 2048) throw new InvalidDataException($"{Label} 的內容無效。");
        if (Kind == "Toggle" && Value is not ("0" or "1")) throw new InvalidDataException($"{Label} 必須為開啟或關閉。");
        if (Kind == "Choice" && !Choices.Any(c => c.Value == Value)) throw new InvalidDataException($"請選擇有效的{Label}。");
        if (Kind is not ("Toggle" or "Choice"))
        {
            string trimmed = Value.Trim();
            if (trimmed.StartsWith(';') || trimmed.StartsWith('#') ||
                System.Text.RegularExpressions.Regex.IsMatch(trimmed, @"\s+[;#]"))
            {
                throw new InvalidDataException($"{Label} 不可包含 INI 註解語法（; 或 #）。");
            }
        }
        if (Key == "FontSize" && (!int.TryParse(Value.Trim(), out int size) || size is < 8 or > 72)) throw new InvalidDataException("字型大小需介於 8 到 72。");
    }
}

public static class AdvancedOptions
{
    public static readonly string[] Groups = ["遊戲與視窗", "地圖編譯", "區域網路", "編輯器", "遊戲插件", "系統"];
    /// <summary>Groups that only affect the map editor (YDWE.exe); the slim package ships without it.</summary>
    public static readonly string[] EditorGroups = ["地圖編譯", "區域網路", "編輯器"];
    public static string[] VisibleGroups(bool hasEditor) => hasEditor ? Groups : Groups.Except(EditorGroups).ToArray();
    public static List<AdvancedOption> Create()
    {
        var items = new List<AdvancedOption>();
        void Toggle(string group, string section, string key, string label, string value = "0", string hint = "") => items.Add(new(group, section, key, label, value, hint: hint));
        void Text(string group, string section, string key, string label, string value = "", string hint = "", string kind = "Text") => items.Add(new(group, section, key, label, value, kind, hint));
        void Choice(string group, string section, string key, string label, string[] labels, string value = "0") => items.Add(new(group, section, key, label, value, "Choice", choices: labels.Select((s, i) => new SettingChoice(i.ToString(), s)).ToArray()));
        const string game = "遊戲與視窗", compile = "地圖編譯", editor = "編輯器";
        items.Add(new(game, "MapTest", "LaunchRenderingEngine", "渲染引擎", "OpenGL", "Choice", "與「遊戲設定」的啟動模式同步。", [new("OpenGL", "OpenGL · 穩定模式"), new("Direct3D 9", "Direct3D 9 · 性能模式"), new("Direct3D 8", "Direct3D 8 · 相容模式")]));
        Toggle(game, "MapTest", "LaunchWindowed", "以視窗模式啟動", "1", "YDWE 基礎視窗旗標；「遊戲優化」設為「沿用遊戲啟動模式」時採用此項，其他視窗模式由「遊戲優化」統一接管。");
        Toggle(game, "MapTest", "LaunchFullWindowed", "無邊框全螢幕", hint: "需啟用視窗模式；從啟動器啟動時已改由「遊戲優化」的啟動視窗模式統一控制。");
        Toggle(game, "MapTest", "LaunchLockingMouse", "將滑鼠限制在遊戲內", hint: "需啟用視窗模式；從啟動器啟動時已改由「遊戲優化」的「限制滑鼠在遊戲視窗內」統一控制。");
        Toggle(game, "MapTest", "LaunchFixedRatioWindowed", "固定 4:3 視窗比例", hint: "與「啟動解析度適配」互斥；從啟動器啟動時已改由「遊戲優化」的「4:3 無邊框視窗」統一控制。");
        Toggle(game, "MapTest", "LaunchWideScreenSupport", "啟動解析度適配", "1", "此項作用於 YDWE 啟動解析度；遊戲內的寬螢幕投影在遊戲優化調整。");
        Toggle(game, "MapTest", "LaunchDisableSecurityAccess", "阻止遊戲提高程序存取限制", hint: "允許外部除錯工具附加至魔獸程序；與「遊戲設定」降低啟動權杖的「限制權限」分開運作。");
        Toggle(game, "MapTest", "LaunchFastLoad", "加速地圖載入（實驗功能）", hint: "若地圖載入異常，可關閉此選項。");
        Choice(game, "War3Patch", "Option", "魔獸版本", ["目前遊戲版本", "與地圖版本一致", "指定補丁版本"]);
        items.Add(new(game, "War3Patch", "DirName", "補丁資料夾", "", "Patch", "從 war3launch/share/patch 讀取含 Game.dll 與 Patch.mpq 的資料夾。"));
        Toggle(game, "MapTest", "EnableMlScript", "啟用 KK 平台雲端腳本");
        Text(game, "MapTest", "MlScriptFolder", "雲端腳本目錄", kind: "Folder");
        Choice(compile, "MapSave", "Option", "儲存地圖版本", ["依目前魔獸版本", "舊版本（1.20）", "新版本（1.24 及以後）", "同時保存新舊版本"]);
        Choice(compile, "ScriptInjection", "Option", "腳本匯入", ["依使用功能自動匯入", "手動匯入"]);
        Toggle(compile, "ScriptCompiler", "EnableJassHelper", "啟用 JassHelper", "1");
        Toggle(compile, "ScriptCompiler", "EnableJassHelperScriptOnly", "JassHelper 相容模式");
        Toggle(compile, "ScriptCompiler", "EnableJassHelperOptimization", "啟用腳本最佳化");
        Toggle(compile, "ScriptCompiler", "EnableCJass", "啟用 CJass", hint: "啟用時關閉自動匯入與逆天觸發器，避免衝突。");
        Toggle(compile, "ScriptCompiler", "EnableJassHelperDebug", "地圖編譯偵錯模式", hint: "此項為編譯設定，與 yd_jass_debug.dll 插件分開。");
        Choice(compile, "PJass", "Option", "語法檢查器", ["新版 PJass", "經典 PJass"]);
        Toggle("區域網路", "MapTest", "EnableHost", "啟用區域網路地圖測試");
        Choice("區域網路", "HostTest", "Option", "測試方式", ["單人（啟動一個遊戲）", "多人（依地圖空位啟動）"]);
        Toggle(editor, "ThirdPartyPlugin", "EnableDotNetSupport", "顏色編輯插件");
        Toggle(editor, "ThirdPartyPlugin", "EnableTesh", "TESH 語法高亮", "1");
        Toggle(editor, "ThirdPartyPlugin", "EnableYDTrigger", "逆天觸發器", "1");
        Toggle(editor, "ThirdPartyPlugin", "EnableMapHelper", "地圖保存加速");
        Toggle(editor, "MapTest", "EnableMapSlk", "測試前先執行 SLK 最佳化");
        Toggle(editor, "ThirdPartyPlugin", "EnableDarkMode", "編輯器深色模式");
        Toggle(editor, "Font", "FontEnable", "自訂編輯器字型");
        Text(editor, "Font", "FontName", "字型名稱", hint: "例如 Microsoft JhengHei UI；需已安裝此字型。");
        Text(editor, "Font", "FontSize", "字型大小", "12", "8–72");
        Toggle(editor, "FeatureToggle", "EnableManualNewId", "建立物件時自訂 ID");
        Toggle(editor, "FeatureToggle", "EnableTriggerCopyEncodingAutoConversion", "複製觸發器時自動轉碼", "1");
        Toggle(editor, "FeatureToggle", "EnableShowInternalAttributeId", "顯示物件屬性的內部 ID");
        return items;
    }
}

public sealed class AdvancedSettingsSession
{
    public string BasePath { get; }
    public string ConfigPath => SodaFatRuntime.ResolveEverConfigPath(BasePath);
    public string PluginPath => SodaFatRuntime.ResolvePluginConfigPath(BasePath);
    public List<AdvancedOption> Options { get; private set; } = [];
    public AdvancedSettingsSession(string basePath) => BasePath = Path.GetFullPath(basePath);
    public AdvancedOption Get(string section, string key) => Options.Single(f => f.Section == section && f.Key == key);
    public void Load()
    {
        SodaFatRuntime.EnsureLaunchConfigsReady(BasePath, requirePluginConfig: true);
        lock (IniSettingsFile.Gate)
        {
            var cfg = IniSettingsFile.Read(ConfigPath);
            var plugins = IniSettingsFile.Read(PluginPath);
            var options = AdvancedOptions.Create();
            string patchRoot = Path.Combine(BasePath, "war3launch", "share", "patch");
            var patches = Directory.Exists(patchRoot) ? Directory.GetDirectories(patchRoot).Where(p => File.Exists(Path.Combine(p, "Game.dll")) && File.Exists(Path.Combine(p, "Patch.mpq"))).Select(Path.GetFileName).Order().ToArray() : [];
            options.Single(f => f.Kind == "Patch").Choices = patches.Select(p => new SettingChoice(p!, p!)).ToArray();
            foreach (string dll in Directory.GetFiles(Path.GetDirectoryName(PluginPath)!, "*.dll").Order(StringComparer.OrdinalIgnoreCase))
            {
                string name = Path.GetFileName(dll);
                if (name.Equals("yd_loader.dll", StringComparison.OrdinalIgnoreCase)) continue;
                bool debug = name.Equals("yd_jass_debug.dll", StringComparison.OrdinalIgnoreCase);
                options.Add(new("遊戲插件", "Enable", name, name, debug ? "0" : "1", hint: debug ? "預設關閉；主頁「崩潰追蹤」已內置取代此舊插件，一般無須啟用。" : "下次啟動遊戲生效。"));
            }
            foreach (var option in options)
            {
                option.Original = (option.Plugin ? plugins : cfg).Get(option.Section, option.Key);
                option.Value = option.Original ?? option.DefaultValue;
            }
            Options = options;
        }
    }
    public void Validate()
    {
        foreach (var option in Options.Where(o => o.Changed)) option.Validate();
        bool On(string section, string key) => Get(section, key).Enabled;
        if (On("MapTest", "LaunchFixedRatioWindowed") && On("MapTest", "LaunchWideScreenSupport")) throw new InvalidDataException("固定 4:3 與寬螢幕支援不能同時開啟。");
        if (On("ScriptCompiler", "EnableCJass") && (On("ThirdPartyPlugin", "EnableYDTrigger") || Get("ScriptInjection", "Option").Value != "1")) throw new InvalidDataException("CJass 需關閉逆天觸發器並改用手動匯入。");
        if (Get("War3Patch", "Option").Value == "2" && !Get("War3Patch", "DirName").Choices.Any(c => c.Value == Get("War3Patch", "DirName").Value)) throw new InvalidDataException("指定版本前，請先放入完整補丁包並重新讀取。");
        if (On("MapTest", "EnableMlScript") && !Directory.Exists(Get("MapTest", "MlScriptFolder").Value.Trim())) throw new InvalidDataException("找不到雲端腳本目錄。");
        if (On("Font", "FontEnable") && string.IsNullOrWhiteSpace(Get("Font", "FontName").Value)) throw new InvalidDataException("請填寫編輯器字型名稱。");
    }
    private static string NormalizeValueForIni(AdvancedOption option) =>
        option.Kind is "Toggle" or "Choice" ? option.Value : option.Value.Trim();
    public string? Save()
    {
        Validate();
        var pendingChanges = Options.Where(o => o.Changed).ToArray();
        if (pendingChanges.Length == 0) return null;
        SodaFatRuntime.EnsureLaunchConfigsReady(BasePath, requirePluginConfig: true);
        lock (IniSettingsFile.Gate)
        {
            var changes = Options.Where(o => o.Changed).ToArray();
            if (changes.Length == 0) return null;
            var currentConfig = IniSettingsFile.Read(ConfigPath);
            var currentPlugins = IniSettingsFile.Read(PluginPath);
            var merged = new AdvancedSettingsSession(BasePath);
            foreach (var option in Options)
            {
                string? current = (option.Plugin ? currentPlugins : currentConfig).Get(option.Section, option.Key);
                merged.Options.Add(new(option.Group, option.Section, option.Key, option.Label, option.DefaultValue, option.Kind, option.Hint, option.Choices)
                {
                    Original = current,
                    Value = option.Changed ? NormalizeValueForIni(option) : current ?? option.DefaultValue
                });
            }
            merged.Validate();
            var writes = new List<(string Path, byte[] Before, byte[] After)>();
            foreach (var group in changes.GroupBy(o => o.Plugin ? PluginPath : ConfigPath))
            {
                byte[] before = File.ReadAllBytes(group.Key);
                var document = IniSettingsFile.Read(group.Key);
                foreach (var option in group)
                {
                    string normalized = NormalizeValueForIni(option);
                    string? current = document.Get(option.Section, option.Key);
                    if (current != option.Original && current != normalized) throw new IOException($"{option.Label} 已被其他操作修改，請重新讀取後再保存。");
                    document.Set(option.Section, option.Key, normalized);
                }
                writes.Add((group.Key, before, document.ToBytes()));
            }
            string backup = Path.Combine(BasePath, "Backups", "Advanced-" + DateTime.Now.ToString("yyyyMMdd-HHmmss") + "-" + Guid.NewGuid().ToString("N"));
            MapArchiveEditor.RejectExportLinks(backup, allowCloudAncestors: true);
            Directory.CreateDirectory(backup);
            foreach (var write in writes) File.WriteAllBytes(Path.Combine(backup, Path.GetFileName(write.Path)), write.Before);
            int completed = 0;
            try
            {
                foreach (var write in writes) { IniSettingsFile.Replace(write.Path, write.After); completed++; }
            }
            catch (Exception failure)
            {
                var errors = new List<Exception> { failure };
                foreach (var write in writes.Take(completed).Reverse())
                    try { IniSettingsFile.Replace(write.Path, write.Before); } catch (Exception rollback) { errors.Add(rollback); }
                throw new IOException($"保存未完成，原檔備份位於 {backup}。" + (errors.Count > 1 ? "部分回復失敗，請使用備份還原。" : "已寫入的變更已回復。"), new AggregateException(errors));
            }
            foreach (var option in changes)
            {
                string normalized = NormalizeValueForIni(option);
                option.Value = normalized;
                option.Original = normalized;
            }
            return backup;
        }
    }
}
