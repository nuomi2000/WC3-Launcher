using System.Collections.ObjectModel;
using System.ComponentModel;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Data;
using war3launcherWPF.Services;

namespace war3launcherWPF;

/// <summary>Warcraft III in-game options (遊戲性／影像／聲音) shown at the bottom of the 遊戲設定 page.</summary>
public partial class War3OptionsPanel : UserControl, INotifyPropertyChanged
{
    private static readonly string[] GraphicsPresetKeys =
    {
        "modeldetail", "animquality", "texquality", "particles", "lights", "spellfilter", "unitshadows", "occlusion"
    };
    private static readonly int[] RpgLowMemValues = { 1, 1, 1, 0, 0, 0, 0, 0 };
    private static readonly int[] HighQualityValues = { 2, 2, 2, 2, 2, 2, 1, 1 };

    public event PropertyChangedEventHandler? PropertyChanged;
    public string[] Categories => War3GameOptions.Categories.Where(c => Options.Any(o => o.Category == c && InScope(o))).ToArray();
    public ObservableCollection<War3GameOption> Options { get; } = new(War3GameOptions.Create());
    public ICollectionView VisibleOptions { get; }

    private readonly string _registryPath;
    private bool _loaded, _baseValuesOnly, _visibilityWired;
    private string? _includeNames, _excludeNames;
    private string _initialCategory = "遊戲性", _title = "魔獸遊戲選項";
    private string _hint = "對應遊戲內選項；保存在 Windows 登錄檔，下次啟動生效。遊戲執行中無法保存。";
    private string _selectedCategory = War3GameOptions.Categories[0];
    private Window? _window;
    private EventHandler? _windowActivatedHandler;

    public string? IncludedNames { get => _includeNames; set { _includeNames = value; RefreshScope(); } }
    public string? ExcludedNames { get => _excludeNames; set { _excludeNames = value; RefreshScope(); } }
    public bool BaseValuesOnly { get => _baseValuesOnly; set { _baseValuesOnly = value; UpdateReadOnly(); } }
    public string InitialCategory { get => _initialCategory; set { _initialCategory = value; if (!_loaded) SelectedCategory = value; } }
    public string PanelTitle { get => _title; set { _title = value; PropertyChanged?.Invoke(this, new(nameof(PanelTitle))); } }
    public string PanelHint { get => _hint; set { _hint = value; PropertyChanged?.Invoke(this, new(nameof(PanelHint))); } }

    public string SelectedCategory
    {
        get => _selectedCategory;
        set
        {
            if (_selectedCategory == value) return;
            _selectedCategory = value;
            VisibleOptions.Refresh();
            PropertyChanged?.Invoke(this, new(nameof(SelectedCategory)));
        }
    }

    public War3OptionsPanel() : this(War3GameOptions.DefaultRegistryPath) { }

    public War3OptionsPanel(string registryPath)
    {
        _registryPath = registryPath;
        VisibleOptions = new CollectionViewSource { Source = Options }.View;
        VisibleOptions.Filter = item => item is War3GameOption option && option.Category == SelectedCategory && InScope(option);
        foreach (var option in Options)
            option.PropertyChanged += (_, e) => { if (e.PropertyName == nameof(War3GameOption.Changed)) UpdateState(); };
        InitializeComponent();
        DataContext = this;
        UpdatePresetVisibility();
    }

    private bool InScope(War3GameOption option) =>
        (_includeNames == null || _includeNames.Split(',').Contains(option.Name)) &&
        (_excludeNames == null || !_excludeNames.Split(',').Contains(option.Name));

    private void RefreshScope()
    {
        VisibleOptions.Refresh();
        PropertyChanged?.Invoke(this, new(nameof(Categories)));
        if (!Categories.Contains(SelectedCategory) && Categories.FirstOrDefault() is string category)
            SelectedCategory = category;
        UpdatePresetVisibility();
    }

    private void UpdateReadOnly()
    {
        if (optionItems == null) return;
        optionItems.IsEnabled = !BaseValuesOnly;
        saveButton.Visibility = defaultsButton.Visibility = BaseValuesOnly ? Visibility.Collapsed : Visibility.Visible;
        UpdatePresetVisibility();
        UpdateState();
    }

    private void UpdatePresetVisibility()
    {
        if (presetPanel == null) return;
        presetPanel.Visibility = !BaseValuesOnly && Categories.Contains("影像") && Categories.Contains("聲音")
            ? Visibility.Visible
            : Visibility.Collapsed;
    }

    private void Panel_Loaded(object sender, RoutedEventArgs e)
    {
        if (!_loaded) SelectedCategory = InitialCategory;
        if (BaseValuesOnly) { optionItems.IsEnabled = false; saveButton.Visibility = defaultsButton.Visibility = Visibility.Collapsed; }
        UpdatePresetVisibility();
        if (!_loaded && IsVisible) Reload();
        if (!_visibilityWired)
        {
            _visibilityWired = true;
            IsVisibleChanged += (_, args) => { if (args.NewValue is true) RefreshIfClean(); };
            Unloaded += Panel_Unloaded;
        }
        if (_window == null && Window.GetWindow(this) is Window window)
        {
            _window = window;
            _windowActivatedHandler = (_, _) => RefreshIfClean();
            window.Activated += _windowActivatedHandler;
        }
    }

    private void Panel_Unloaded(object sender, RoutedEventArgs e)
    {
        if (_window != null && _windowActivatedHandler != null)
        {
            _window.Activated -= _windowActivatedHandler;
            _window = null;
            _windowActivatedHandler = null;
        }
    }

    /// <summary>Reloads from the registry unless there are unsaved edits.</summary>
    public void RefreshIfClean()
    {
        if (IsVisible && (!_loaded || !Options.Any(o => o.Changed))) Reload();
    }

    public void Reload()
    {
        try
        {
            War3GameOptions.Load(Options, _registryPath);
            _loaded = true;
            statusText.Text = !BaseValuesOnly && War3GameOptions.RunningGameDetector() is string running
                ? $"已讀取目前設定。「{running}」正在執行，關閉遊戲後才能保存。"
                : "已讀取目前設定。";
        }
        catch (Exception ex) { statusText.Text = "無法讀取遊戲選項：" + ex.Message; }
        UpdateState();
    }

    private void UpdateState()
    {
        int changed = Options.Count(o => o.Changed);
        saveButton.IsEnabled = !BaseValuesOnly && _loaded && changed > 0;
        if (_loaded && changed > 0) statusText.Text = $"有 {changed} 項未保存的修改。";
        else if (_loaded && statusText.Text.StartsWith("有 ")) statusText.Text = "已讀取目前設定。";
    }

    private void Reload_Click(object sender, RoutedEventArgs e)
    {
        if (Options.Any(o => o.Changed) && WC3.SharedUI.AppDialog.Show(Window.GetWindow(this),
                "重新讀取將捨棄尚未保存的遊戲選項修改。", "重新讀取", MessageBoxButton.OKCancel, MessageBoxImage.Question) != MessageBoxResult.OK)
            return;
        Reload();
    }

    private void Defaults_Click(object sender, RoutedEventArgs e)
    {
        ResetCategoryToDefaults();
        statusText.Text = $"已將「{SelectedCategory}」恢復為預設值，按「保存遊戲選項」後生效。";
    }

    public void ResetCategoryToDefaults()
    {
        if (BaseValuesOnly) return;
        foreach (var option in Options.Where(o => o.Category == SelectedCategory && InScope(o)))
            option.Value = option.Default;
        UpdateState();
    }

    private void SetOption(string name, int val)
    {
        if (Options.FirstOrDefault(o => o.Name == name && InScope(o)) is { } opt)
            opt.Value = val;
    }

    public void ApplyQuickPreset(string presetKey)
    {
        if (BaseValuesOnly) return;
        if (!_loaded) { Reload(); if (!_loaded) return; }

        if (presetKey is "RpgLowMem" or "HighQuality")
        {
            if (Categories.Contains("影像")) SelectedCategory = "影像";
            int[] values = presetKey == "RpgLowMem" ? RpgLowMemValues : HighQualityValues;
            for (int i = 0; i < GraphicsPresetKeys.Length; i++)
                SetOption(GraphicsPresetKeys[i], values[i]);
            UpdateState();
            statusText.Text = presetKey == "RpgLowMem"
                ? "已套用「大型 RPG 省記憶體」預覽數值，按「保存遊戲選項」後寫入登錄檔。"
                : "已套用「高畫質全開」預覽數值，按「保存遊戲選項」後寫入登錄檔。";
            return;
        }

        if (presetKey == "ToggleMute")
        {
            if (Categories.Contains("聲音")) SelectedCategory = "聲音";
            int target = Options.Any(o => o.Name is "sfx" or "music" && InScope(o) && o.Value != 0) ? 0 : 1;
            foreach (string name in new[] { "sfx", "music", "ambient" }) SetOption(name, target);
            UpdateState();
            statusText.Text = target == 0
                ? "已切換為「靜音」預覽狀態，按「保存遊戲選項」後寫入登錄檔。"
                : "已恢復音效與音樂開啟預覽狀態，按「保存遊戲選項」後寫入登錄檔。";
        }
    }

    private void PresetRpgLowMem_Click(object sender, RoutedEventArgs e) => ApplyQuickPreset("RpgLowMem");
    private void PresetHighQuality_Click(object sender, RoutedEventArgs e) => ApplyQuickPreset("HighQuality");
    private void PresetToggleMute_Click(object sender, RoutedEventArgs e) => ApplyQuickPreset("ToggleMute");

    private void Save_Click(object sender, RoutedEventArgs e)
    {
        if (BaseValuesOnly) return;
        try
        {
            int written = War3GameOptions.Save(Options, _registryPath);
            statusText.Text = $"已保存 {written} 項遊戲選項，下次啟動魔獸時生效。";
        }
        catch (Exception ex)
        {
            statusText.Text = ex.Message;
            if (Options.FirstOrDefault(o => o.HasError) is War3GameOption invalid) SelectedCategory = invalid.Category;
            WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), ex.Message, "無法保存遊戲選項", MessageBoxButton.OK, MessageBoxImage.Warning);
        }
        UpdateState();
    }
}
