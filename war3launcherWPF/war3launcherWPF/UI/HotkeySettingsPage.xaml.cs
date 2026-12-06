using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using war3launcherWPF.Config;
using war3launcherWPF.Services;
using war3launcherWPF.ViewModels;

namespace war3launcherWPF;

public sealed record HotkeyOverviewItem(
    string Module,
    string Feature,
    string KeyText,
    string StatusText,
    Brush StatusBrush,
    bool IsActive,
    string TargetPage);

public partial class HotkeySettingsPage : UserControl
{
    private static readonly Brush ActiveBrush = CatalogUiHelpers.FreezeRgb(0x0F, 0x7B, 0x3F);
    private static readonly Brush InactiveBrush = CatalogUiHelpers.FreezeRgb(0x5A, 0x65, 0x7C);

    public event Action? BackRequested;
    public event Action<string>? NavigateRequested;

    private readonly TextBox[] _customKeySlotBoxes = new TextBox[12];
    private bool _customKeyUiBuilt;

    public HotkeySettingsPage()
    {
        InitializeComponent();
        BuildCustomKeysGridInputs();
        Loaded += (_, _) => { RefreshOverview(); RefreshCustomKeysStatus(); };
        DataContextChanged += (_, _) => RefreshOverview();
    }

    public bool HasInvalidInput => Validation.GetHasError(delayBox);

    public void OpenTab(int index)
    {
        if (index >= 0 && index < hotkeyTabControl.Items.Count) hotkeyTabControl.SelectedIndex = index;
        RefreshOverview();
    }

    public void RefreshOverview()
    {
        if (DataContext is not MainViewModel model) return;
        var items = BuildHotkeyOverview(model);
        HotkeyOverviewList.ItemsSource = items;
        HotkeyOverviewSummaryText.Text = $"目前共彙整 {items.Count} 項快捷鍵設定（其中 {items.Count(i => i.IsActive)} 項已啟用生效）。點擊右側「前往設定」即可快速跳轉至對應模組。";

        string? conflict = null;
        try
        {
            var draft = model.InputDraft();
            conflict = SharedHotkeyOwnership.Conflict(draft) ?? SharedHotkeyOwnership.FontRepairConflict(draft, model.BasePath);
        }
        catch (InvalidDataException ex) { conflict = ex.Message; }
        HotkeyConflictBanner.Visibility = string.IsNullOrWhiteSpace(conflict) ? Visibility.Collapsed : Visibility.Visible;
        HotkeyConflictText.Text = conflict ?? string.Empty;
    }

    public static IReadOnlyList<HotkeyOverviewItem> BuildHotkeyOverview(MainViewModel model)
    {
        ArgumentNullException.ThrowIfNull(model);
        var list = new List<HotkeyOverviewItem>();
        static HotkeyOverviewItem Make(string module, string feature, string keyText, bool active, string target) =>
            new(module, feature, keyText, active ? "● 已啟用" : "○ 未啟用", active ? ActiveBrush : InactiveBrush, active, target);

        var h = model.Hotkeys;
        string invSlots = string.Join(" / ", new[] { h.Slot1, h.Slot2, h.Slot3, h.Slot4, h.Slot5, h.Slot6 }.Select(s => string.IsNullOrWhiteSpace(s) ? "-" : s.Trim()));
        if (h.InventorySmartCast) invSlots += " (含智能施法)";
        list.Add(Make("物品欄改鍵", "物品欄六格 (左上至右下)", invSlots, model.InvEnabled, "Hotkeys:Simple"));
        list.Add(Make("智能施法", "技能智能施法觸發鍵", string.IsNullOrWhiteSpace(h.SmartCastKeys) ? "未設定" : h.SmartCastKeys.Trim(), model.SkillEnabled, "Hotkeys:Simple"));

        var wfe = model.Wfe;
        bool wfeOn = model.CheatEnabled;
        if (wfe.CommandBindings != null)
        {
            for (int i = 0; i < wfe.CommandBindings.Length; i++)
            {
                var b = wfe.CommandBindings[i];
                if (b == null || (string.IsNullOrWhiteSpace(b.Key) && !b.SmartCast)) continue;
                string groupName = i < 12 ? "技能列" : i < 18 ? "物品欄" : i < 30 ? "魔法書" : "商店";
                string keyLabel = (string.IsNullOrWhiteSpace(b.Key) ? "(原鍵)" : b.Key.Trim()) + (b.SmartCast ? " [智能]" : "");
                list.Add(Make("逐格設定", $"{groupName} · {b.Slot}", keyLabel, wfeOn, "Hotkeys:PerSlot"));
            }
        }

        var configuredHeroes = (wfe.HeroBindings ?? []).Where(b => b != null && !string.IsNullOrWhiteSpace(b.Key)).ToArray();
        if (configuredHeroes.Length > 0)
            list.Add(Make("遊戲輔助", $"英雄選取鍵 ({configuredHeroes.Length} 格)", string.Join(" / ", configuredHeroes.Select(b => b.Key.Trim())), wfeOn && wfe.HeroHotkeys, "Wfe"));

        string fsShortcut = model.Fullscreen.Shortcut == "AltEnter" ? "Alt+Enter" : model.Fullscreen.Shortcut;
        (string Module, string Feature, string? Key, bool Active, string Target, bool Include)[] staticEntries =
        [
            ("遊戲輔助", "自身施法輔助鍵", wfe.SelfCastKey, wfeOn, "Hotkeys:PerSlot", true),
            ("遊戲輔助", "自動施法切換輔助鍵", wfe.AutocastToggleKey, wfeOn && wfe.AutoCast, "Hotkeys:PerSlot", true),
            ("遊戲輔助", "綁定己方單位", wfe.UnitSaveKey, wfeOn, "Wfe", true),
            ("遊戲輔助", "選取已綁定單位", wfe.UnitSelectKey, wfeOn, "Wfe", true),
            ("遊戲輔助", "自動選取綁定單位", wfe.UnitAutoSelectKey, wfeOn, "Wfe", true),
            ("遊戲輔助", "清除綁定單位", wfe.UnitClearSelectionKey, wfeOn, "Wfe", true),
            ("遊戲輔助", "隱藏／顯示遊戲介面", wfe.UtilityInterfaceKey, wfeOn, "Wfe", true),
            ("遊戲輔助", "清除螢幕訊息", wfe.UtilityClearMessagesKey, wfeOn, "Wfe", true),
            ("遊戲輔助", "清除聊天紀錄", wfe.UtilityClearChatKey, wfeOn, "Wfe", true),
            ("遊戲輔助", "收合／展開多面板", wfe.UtilityToggleMultiboardKey, wfeOn, "Wfe", true),
            ("遊戲輔助", "隱藏／顯示多面板", wfe.UtilityShowHideMultiboardKey, wfeOn, "Wfe", true),
            ("遊戲輔助", "遊戲內手動重載設定", model.ReloadSettingsKey, true, "Wfe", true),
            ("開圖功能", "開圖總開關切換鍵", model.MapReveal.ToggleKey, model.MapHackEnabled, "MapReveal", true),
            ("開圖功能", "戰爭迷霧切換鍵", model.MapReveal.FogKey, model.MapHackEnabled, "MapReveal", true),
            ("全螢幕切換", "無邊框全螢幕切換鍵", fsShortcut, model.FullScreenSwitcherEnabled, "Fullscreen", true),
            ("全螢幕切換", "視窗模式切換輔助鍵", wfe.UtilityWindowModeKey, wfeOn, "Fullscreen", true),
            ("遊戲優化", "寬螢幕拉伸切換鍵", wfe.UtilityWideScreenKey, wfeOn, "Optimization", true),
            ("遊戲優化", "滑鼠游標鎖定切換鍵", wfe.UtilityMouseLockKey, wfeOn, "Optimization", true),
            ("遊戲優化", "單人遊戲暫停切換鍵", wfe.UtilityPauseKey, wfeOn, "Optimization", true),
            ("鏡頭設定", "鏡頭接管切換鍵", wfe.CameraOverrideKey, wfeOn, "Camera", true),
            ("鏡頭設定", "還原鏡頭鍵", wfe.CameraRestoreKey, wfeOn, "Camera", true),
            ("鏡頭設定", "距離調整按住鍵", wfe.CameraDistanceKey, wfeOn, "Camera", wfe.CameraModifiable),
            ("鏡頭設定", "高度調整按住鍵", wfe.CameraHeightKey, wfeOn, "Camera", wfe.CameraModifiable),
            ("鏡頭設定", "傾斜調整按住鍵", wfe.CameraInclineKey, wfeOn, "Camera", wfe.CameraModifiable),
            ("鏡頭設定", "旋轉調整按住鍵", wfe.CameraRotationKey, wfeOn, "Camera", wfe.CameraModifiable),
            ("鏡頭設定", "單鍵拉遠鏡頭", model.MapReveal.IncreaseKey, model.MapHackEnabled, "Camera", model.MapReveal.CameraEnabled),
            ("鏡頭設定", "單鍵拉近鏡頭", model.MapReveal.DecreaseKey, model.MapHackEnabled, "Camera", model.MapReveal.CameraEnabled),
            ("遊戲輔助", "選取單位攻擊範圍", wfe.RangeAttackKey, wfeOn, "Wfe", true),
            ("遊戲輔助", "懸停攻擊圖示範圍", wfe.RangeAttackHoverKey, wfeOn, "Wfe", true),
            ("遊戲輔助", "選取單位視野範圍", wfe.RangeSightKey, wfeOn, "Wfe", true),
            ("遊戲輔助", "懸停技能圖示範圍", wfe.RangeSpellHoverKey, wfeOn, "Wfe", true),
            ("遊戲輔助", "技能範圍預覽輔助鍵", wfe.RangeSpellKey, wfeOn, "Wfe", true)
        ];
        foreach (var (module, feature, key, active, target, include) in staticEntries)
        {
            if (include && !string.IsNullOrWhiteSpace(key))
                list.Add(Make(module, feature, key.Trim(), active, target));
        }

        if (model.SharedChat?.Bindings is { Count: > 0 } sharedRows)
        {
            bool nativeQuickChatOn = wfe.QuickChat || sharedRows.Any(b => b != null && b.Backend == 1 && b.Enabled);
            for (int i = 0; i < sharedRows.Count; i++)
            {
                var row = sharedRows[i];
                if (row == null || string.IsNullOrWhiteSpace(row.Key)) continue;
                string label = string.IsNullOrWhiteSpace(row.Name) ? $"快捷發話 #{i + 1}" : $"快捷發話 · {row.Name.Trim()}";
                bool active = row.Enabled && (row.Backend == 0 || (row.Backend == 1 && wfeOn && nativeQuickChatOn) || (row.Backend == 2 && model.ShowUnitInfoEnabled));
                list.Add(Make("複製文字", label, row.Key.Trim(), active, "Chat"));
            }
        }
        else
        {
            if (wfe.QuickChatBindings is { Count: > 0 } quickRows)
            {
                for (int i = 0; i < quickRows.Count; i++)
                {
                    if (quickRows[i] is { Key: string k } && !string.IsNullOrWhiteSpace(k))
                        list.Add(Make("複製文字", $"遊戲內快捷發話 #{i + 1}", k.Trim(), wfeOn && wfe.QuickChat, "Chat"));
                }
            }
            if (!string.IsNullOrWhiteSpace(model.UnitInfo.ChatText))
                list.Add(Make("顯示資源", "發送目前選取單位資訊至聊天", "Alt+E", model.ShowUnitInfoEnabled, "UnitInfo"));
        }

        try
        {
            string? repairFile = CatalogUiHelpers.FindFontFixConfigPath(model.BasePath);
            var repair = repairFile != null ? FontFixSettings.Load(repairFile) : new FontFixSettings();
            if (!string.IsNullOrWhiteSpace(repair.FixKeyText)) list.Add(Make("疊字修復", "手動修復疊字視窗快捷鍵", repair.FixKeyText.Trim(), repair.UseHotKey, "FontFix"));
            if (!string.IsNullOrWhiteSpace(repair.ShowKeyText)) list.Add(Make("疊字修復", "顯示疊字修復頁面快捷鍵", repair.ShowKeyText.Trim(), true, "FontFix"));
        }
        catch { }

        try
        {
            var ckStatus = CustomKeysService.InspectStatus(model.BasePath, App.IsVerifyUiMode ? @"Software\WC3VerifyUiSandbox\Gameplay" : null);
            if (ckStatus.FileExists || ckStatus.RegistryEnabled)
            {
                var parsed = CustomKeysService.TryReadGridFromExistingFile(model.BasePath);
                string skillSummary = parsed != null ? $"{parsed.GetKey(0, 2)}{parsed.GetKey(1, 2)}{parsed.GetKey(2, 2)}{parsed.GetKey(3, 2)}" : $"{ckStatus.SectionCount} 組設定";
                list.Add(Make("原生熱鍵", "CustomKeys.txt 四族／英雄改鍵", skillSummary, ckStatus.FileExists && ckStatus.RegistryEnabled, "Hotkeys:CustomKeys"));
            }
        }
        catch { }

        return list;
    }

    private void TabControl_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (!ReferenceEquals(e.OriginalSource, hotkeyTabControl)) return;
        if (hotkeyTabControl.SelectedIndex == 2) RefreshOverview();
        else if (hotkeyTabControl.SelectedIndex == 3) RefreshCustomKeysStatus();
    }

    private void BuildCustomKeysGridInputs()
    {
        if (_customKeyUiBuilt || customKeysGridHost == null) return;
        _customKeyUiBuilt = true;
        string[] slotLabels =
        [
            "上左 (0,0) 移動", "上中左 (1,0) 停止", "上中右 (2,0) 駐守", "上右 (3,0) 攻擊",
            "中左 (0,1) 巡邏", "中中左 (1,1) 修理／副1", "中中右 (2,1) 攻地／副2", "中右 (3,1) 學招／採集",
            "下左 (0,2) 技能1／建造", "下中左 (1,2) 技能2", "下中右 (2,2) 技能3", "下右 (3,2) 大招／變身"
        ];
        var preset = CustomKeyGridLayout.CreateMobaQwerPreset();
        var mutedBrush = TryFindResource("MutedBrush") as Brush ?? Brushes.Gray;
        customKeysGridHost.Children.Clear();
        for (int i = 0; i < 12; i++)
        {
            var sp = new StackPanel();
            sp.Children.Add(new TextBlock { Text = slotLabels[i], FontSize = 11, FontWeight = FontWeights.SemiBold, Foreground = mutedBrush, Margin = new Thickness(0, 0, 0, 4), TextTrimming = TextTrimming.CharacterEllipsis });
            var tb = new TextBox { Text = preset.Slots[i], MaxLength = 1, CharacterCasing = CharacterCasing.Upper, FontWeight = FontWeights.SemiBold, HorizontalContentAlignment = HorizontalAlignment.Center };
            System.Windows.Automation.AutomationProperties.SetName(tb, $"CustomKeys 格位 {slotLabels[i]}");
            _customKeySlotBoxes[i] = tb;
            sp.Children.Add(tb);
            customKeysGridHost.Children.Add(CatalogUiHelpers.CreateStyledCard(this, "SlotCard", new Thickness(0, 0, i % 4 == 3 ? 0 : 6, 6), new Thickness(8, 6, 8, 6), sp));
        }
        UpdateCustomKeysPreviewText();
    }

    public CustomKeyGridLayout ReadCustomKeysGridFromUi()
    {
        var layout = new CustomKeyGridLayout();
        for (int i = 0; i < 12; i++) layout.Slots[i] = (_customKeySlotBoxes[i]?.Text ?? string.Empty).Trim().ToUpperInvariant();
        return layout;
    }

    public void ApplyCustomKeysLayoutToUi(CustomKeyGridLayout layout)
    {
        BuildCustomKeysGridInputs();
        for (int i = 0; i < 12 && i < layout.Slots.Length; i++)
        {
            if (_customKeySlotBoxes[i] != null) _customKeySlotBoxes[i].Text = layout.Slots[i];
        }
        UpdateCustomKeysPreviewText();
    }

    public void RefreshCustomKeysStatus()
    {
        if (customKeysStatusText == null) return;
        try
        {
            var st = CustomKeysService.InspectStatus(CatalogUiHelpers.ResolveBasePath(this), App.IsVerifyUiMode ? @"Software\WC3VerifyUiSandbox\Gameplay" : null);
            string filePart = st.FileExists ? $"已偵測 CustomKeys.txt（共 {st.SectionCount} 個技能區段，{st.FileSizeBytes / 1024.0:F1} KB）" : "目前遊戲目錄尚未建立 CustomKeys.txt";
            string regPart = st.RegistryEnabled ? "登錄檔自訂快捷鍵：已啟用 (1)" : "登錄檔自訂快捷鍵：未啟用 (0)";
            customKeysStatusText.Text = $"{filePart} · {regPart}{(st.BackupCount > 0 ? $" · 已有 {st.BackupCount} 份備份" : "")}";
        }
        catch (Exception ex) { customKeysStatusText.Text = "讀取 CustomKeys 狀態失敗：" + ex.Message; }
    }

    private void UpdateCustomKeysPreviewText()
    {
        if (customKeysPreviewBox == null) return;
        var layout = ReadCustomKeysGridFromUi();
        customKeysPreviewBox.Text = layout.Validate() is string err
            ? "// 設定提示：" + err
            : CustomKeysService.GenerateCustomKeysContent(layout, ckIncludeButtonPosBox?.IsChecked == true);
    }

    private void CustomKeysPresetMoba_Click(object sender, RoutedEventArgs e) => ApplyCustomKeysLayoutToUi(CustomKeyGridLayout.CreateMobaQwerPreset());
    private void CustomKeysPresetGrid_Click(object sender, RoutedEventArgs e) => ApplyCustomKeysLayoutToUi(CustomKeyGridLayout.CreateFullLeftGridPreset());
    private void CustomKeysPreview_Click(object sender, RoutedEventArgs e) => UpdateCustomKeysPreviewText();
    private void RefreshOverview_Click(object sender, RoutedEventArgs e) => RefreshOverview();
    private void Back_Click(object sender, RoutedEventArgs e) => BackRequested?.Invoke();

    private void CustomKeysLoadExisting_Click(object sender, RoutedEventArgs e)
    {
        var loaded = CustomKeysService.TryReadGridFromExistingFile(CatalogUiHelpers.ResolveBasePath(this));
        if (loaded == null) { WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), "目前遊戲目錄下沒有可讀取的 CustomKeys.txt。", "讀取現有 CustomKeys.txt"); return; }
        ApplyCustomKeysLayoutToUi(loaded);
        RefreshCustomKeysStatus();
    }

    private void CustomKeysGenerateSave_Click(object sender, RoutedEventArgs e)
    {
        var layout = ReadCustomKeysGridFromUi();
        if (layout.Validate() is string err) { WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), err, "CustomKeys 改鍵檢查", MessageBoxButton.OK, MessageBoxImage.Warning); return; }
        try
        {
            bool? setReg = ckEnableRegistryBox?.IsChecked == true ? true : null;
            var (writtenPath, bakPath, count) = CustomKeysService.SaveToGameDirectory(CatalogUiHelpers.ResolveBasePath(this), layout, ckIncludeButtonPosBox?.IsChecked == true, setReg);
            UpdateCustomKeysPreviewText();
            RefreshCustomKeysStatus();
            RefreshOverview();
            string bakNote = bakPath != null ? $"\n原檔案已自動備份至：\n{bakPath}" : string.Empty;
            WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), $"已成功產生並寫入 {count} 個技能與指令熱鍵至：\n{writtenPath}{bakNote}\n\n（魔獸原生 CustomKeys 將於下次啟動遊戲或重新進入對局時生效。）", "套用 CustomKeys.txt 成功", MessageBoxButton.OK, MessageBoxImage.Information);
        }
        catch (Exception ex) { ErrorHandler.HandleException(ex, "寫入 CustomKeys.txt"); }
    }

    private void CustomKeysRestoreDisable_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            bool restored = CustomKeysService.RestoreLatestBackupOrDisable(CatalogUiHelpers.ResolveBasePath(this), disableRegistry: true);
            RefreshCustomKeysStatus();
            RefreshOverview();
            WC3.SharedUI.AppDialog.Show(Window.GetWindow(this),
                restored ? "已將登錄檔「自訂快捷鍵」關閉，並還原最近一份 CustomKeys.txt 備份。" : "已將登錄檔「自訂快捷鍵 (Gameplay\\CustomKeys)」設為關閉（保留既有檔案不刪除）。",
                "停用自訂熱鍵", MessageBoxButton.OK, MessageBoxImage.Information);
        }
        catch (Exception ex) { ErrorHandler.HandleException(ex, "停用 CustomKeys"); }
    }

    private void JumpHotkeyPage_Click(object sender, RoutedEventArgs e)
    {
        if (sender is Button { Tag: string target } && !string.IsNullOrWhiteSpace(target)) NavigateRequested?.Invoke(target);
    }

    private void InventoryPreset_Click(object sender, RoutedEventArgs e)
    {
        if (sender is Button { Tag: string raw } && raw.Split(',', StringSplitOptions.TrimEntries) is { Length: 6 } p)
            ApplyInventoryPreset(p[0], p[1], p[2], p[3], p[4], p[5]);
    }

    public bool ApplyInventoryPreset(string s1, string s2, string s3, string s4, string s5, string s6)
    {
        var hotkeys = DataContext is MainViewModel vm ? vm.Hotkeys : CatalogUiHelpers.GetBoundProperty<HotkeySettings>(DataContext, "Hotkeys");
        if (hotkeys == null) return false;
        var target = DataContext is MainViewModel ? hotkeys.Copy() : hotkeys;
        target.Slot1 = s1; target.Slot2 = s2; target.Slot3 = s3; target.Slot4 = s4; target.Slot5 = s5; target.Slot6 = s6;
        if (DataContext is MainViewModel model) model.Hotkeys = target;
        RefreshOverview();
        return true;
    }

    private void Defaults_Click(object sender, RoutedEventArgs e)
    {
        if (DataContext is MainViewModel model) { model.Hotkeys = new HotkeySettings(); RefreshOverview(); }
    }
}
