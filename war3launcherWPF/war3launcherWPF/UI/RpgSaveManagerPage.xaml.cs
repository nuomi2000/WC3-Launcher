using System;
using System.Collections.Generic;
using System.Collections.ObjectModel;
using System.ComponentModel;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using war3launcherWPF.Services;
using war3launcherWPF.ViewModels;

namespace war3launcherWPF;

public partial class RpgSaveManagerPage : UserControl
{
    private static readonly Dictionary<string, string> SortHeaderMap = new()
    {
        ["地圖／群組"] = "地圖／群組",
        ["類別"] = "類別",
        ["樓層"] = "樓層",
        ["鍵名／相對路徑"] = "鍵名／相對路徑",
        ["內容／檔案資訊"] = "內容／檔案資訊"
    };

    private readonly List<RpgSaveEntry> _allEntries = new();
    private readonly ObservableCollection<RpgSaveEntry> _filteredEntries = new();
    private readonly ListViewSortController _sorter;
    private bool _hasLoadedOnce, _updatingMapGroups, _isRefreshing, _isCreatingNewEntry, _isArchiveBusy;

    public string? BasePathOverride { get; set; }
    public event Action? AutoBackupPreferenceChanged;

    public RpgSaveManagerPage()
    {
        InitializeComponent();
        saveListView.ItemsSource = _filteredEntries;
        _sorter = new ListViewSortController(saveListView, SortHeaderMap, (_, _) => ApplyFilter());

        var slotLabels = Enumerable.Range(0, 12).Select(i => $"{i + 1} 樓 (Slot {i})").ToArray();
        fromSlotBox.ItemsSource = toSlotBox.ItemsSource = slotLabels;
        fromSlotBox.SelectedIndex = 0;
        toSlotBox.SelectedIndex = 1;

        IsVisibleChanged += async (_, e) =>
        {
            if (e.NewValue is true && _hasLoadedOnce) await RefreshAsync();
        };
    }

    private string ResolveBasePath() =>
        !string.IsNullOrWhiteSpace(BasePathOverride) ? BasePathOverride! : CatalogUiHelpers.ResolveBasePath(this);

    private async void Page_Loaded(object sender, RoutedEventArgs e)
    {
        if (_hasLoadedOnce) return;
        _hasLoadedOnce = true;
        await RefreshAsync();
    }

    private void SetArchiveBusy(bool busy)
    {
        _isArchiveBusy = busy;
        bool enabled = !busy;
        CatalogUiHelpers.SetEnabledAll(enabled, refreshSavesButton, backupSavesButton, diffSavesButton, restoreSavesButton,
            exportMapGroupPackButton, importMapGroupPackButton, saveIniKeyButton, newIniKeyButton, migrateSlotButton);
        if (deleteIniKeyButton != null)
            deleteIniKeyButton.IsEnabled = enabled && saveListView?.SelectedItem is RpgSaveEntry { IsIniEntry: true };
    }

    private async Task RunArchiveActionAsync(string busyText, string errPrefix, string errTitle, Func<Task> action)
    {
        if (_isArchiveBusy) return;
        SetArchiveBusy(true);
        saveStatusText.Text = busyText;
        try { await action(); }
        catch (Exception ex) { WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), $"{errPrefix}：\n{ex.Message}", errTitle, MessageBoxButton.OK, MessageBoxImage.Warning); }
        finally { SetArchiveBusy(false); }
    }

    public async Task RefreshAsync()
    {
        if (_isRefreshing) return;
        _isRefreshing = true;
        string basePath = ResolveBasePath();
        saveStatusText.Text = "正在掃描本地平台存檔與 Save 資料夾…";
        try
        {
            var loaded = await Task.Run(() => RpgSaveStore.LoadAll(basePath));
            _allEntries.Clear();
            _allEntries.AddRange(loaded);
            RebuildMapGroupDropdown();
            ApplyFilter();
            int iniCount = _allEntries.Count(e => e.IsIniEntry);
            saveStatusText.Text = loaded.Count == 0
                ? "目前尚無 dz_w3_plugin.ini 或 Save 本地存檔紀錄"
                : $"已載入 {iniCount} 筆平台鍵值、{_allEntries.Count - iniCount} 個 Save 本地檔案";
        }
        catch (Exception ex) { saveStatusText.Text = $"讀取存檔失敗：{ex.Message}"; }
        finally { _isRefreshing = false; }
    }

    private void RebuildMapGroupDropdown()
    {
        if (saveMapGroupBox == null) return;
        _updatingMapGroups = true;
        try
        {
            string? prev = saveMapGroupBox.SelectedIndex > 0 ? saveMapGroupBox.SelectedItem as string : null;
            var groups = new List<string> { "全部地圖群組" };
            groups.AddRange(RpgSaveStore.ListMapGroups(_allEntries));
            saveMapGroupBox.ItemsSource = groups;
            int idx = !string.IsNullOrWhiteSpace(prev) ? groups.FindIndex(g => string.Equals(g, prev, StringComparison.OrdinalIgnoreCase)) : -1;
            saveMapGroupBox.SelectedIndex = idx >= 0 ? idx : 0;
        }
        finally { _updatingMapGroups = false; }
    }

    private string? SelectedMapGroupFilter =>
        saveMapGroupBox is { SelectedIndex: > 0, SelectedItem: string g } && !string.IsNullOrWhiteSpace(g) ? g : null;

    private void ApplyFilter()
    {
        if (_updatingMapGroups) return;
        string query = saveSearchBox?.Text?.Trim() ?? string.Empty;
        int categoryIdx = saveCategoryBox?.SelectedIndex ?? 0;
        string? groupFilter = SelectedMapGroupFilter;
        var prevSel = saveListView.SelectedItem as RpgSaveEntry;

        var matched = _allEntries.Where(entry =>
            (groupFilter == null || string.Equals(entry.MapGroup, groupFilter, StringComparison.OrdinalIgnoreCase)) &&
            (categoryIdx switch
            {
                1 => entry.Kind == RpgSaveEntryKind.ServerSaveSsv,
                2 => entry.Kind == RpgSaveEntryKind.MallOrAddonSpa,
                3 => entry.Kind == RpgSaveEntryKind.AchievementOrStat,
                4 => entry.Kind == RpgSaveEntryKind.LocalSaveFile,
                5 => entry.Kind == RpgSaveEntryKind.OtherIniKey,
                _ => true
            }) &&
            (query.Length == 0 ||
             entry.Key.Contains(query, StringComparison.OrdinalIgnoreCase) ||
             entry.ValuePreview.Contains(query, StringComparison.OrdinalIgnoreCase) ||
             entry.Section.Contains(query, StringComparison.OrdinalIgnoreCase) ||
             entry.MapGroup.Contains(query, StringComparison.OrdinalIgnoreCase) ||
             entry.CategoryDisplay.Contains(query, StringComparison.OrdinalIgnoreCase)));

        bool asc = _sorter.Direction == ListSortDirection.Ascending;
        IEnumerable<RpgSaveEntry> ordered = _sorter.CurrentKey switch
        {
            "地圖／群組" => CatalogUiHelpers.OrderByDirection(matched, e => e.MapGroup, asc, StringComparer.OrdinalIgnoreCase).ThenBy(e => e.Key, StringComparer.OrdinalIgnoreCase),
            "類別" => CatalogUiHelpers.OrderByDirection(matched, e => e.Kind, asc).ThenBy(e => e.Key, StringComparer.OrdinalIgnoreCase),
            "樓層" => CatalogUiHelpers.OrderByDirection(matched, e => e.PlayerSlot ?? (asc ? 999 : -1), asc).ThenBy(e => e.Key, StringComparer.OrdinalIgnoreCase),
            "鍵名／相對路徑" => CatalogUiHelpers.OrderByDirection(matched, e => e.Key, asc, StringComparer.OrdinalIgnoreCase),
            "內容／檔案資訊" => CatalogUiHelpers.OrderByDirection(matched, e => e.ValuePreview, asc, StringComparer.OrdinalIgnoreCase),
            _ => matched
        };

        _filteredEntries.Clear();
        foreach (var item in ordered) _filteredEntries.Add(item);
        if (saveCountText != null) saveCountText.Text = $"共 {_filteredEntries.Count} 筆存檔項目";

        if (!_isCreatingNewEntry)
        {
            if (!string.IsNullOrEmpty(prevSel?.Key))
            {
                var match = _filteredEntries.FirstOrDefault(x =>
                    string.Equals(x.Key, prevSel.Key, StringComparison.OrdinalIgnoreCase) &&
                    string.Equals(x.Section, prevSel.Section, StringComparison.OrdinalIgnoreCase));
                if (match != null) saveListView.SelectedItem = match;
            }
            if (saveListView.SelectedItem == null && _filteredEntries.Count > 0) saveListView.SelectedIndex = 0;
            else if (_filteredEntries.Count == 0) UpdateEditorForSelection(null);
        }
    }

    private void UpdateEditorForSelection(RpgSaveEntry? entry)
    {
        bool showIni = entry == null || entry.IsIniEntry;
        editorHeadingText.Text = showIni ? "平台 INI 鍵值編輯" : "Save 本地存檔檢視";
        iniEditorPanel.Visibility = showIni ? Visibility.Visible : Visibility.Collapsed;
        localFilePanel.Visibility = showIni ? Visibility.Collapsed : Visibility.Visible;

        if (entry == null) { deleteIniKeyButton.IsEnabled = false; return; }
        if (entry.IsIniEntry)
        {
            editSectionBox.Text = entry.Section;
            editKeyBox.Text = entry.Key;
            editValueBox.Text = entry.Value;
            deleteIniKeyButton.IsEnabled = !_isArchiveBusy;
        }
        else
        {
            localFilePathText.Text = entry.Key;
            localFileMetaText.Text = entry.ValuePreview;
            string? preview = !string.IsNullOrWhiteSpace(entry.FilePath) ? RpgSaveStore.TryReadLocalSaveTextPreview(entry.FilePath!) : null;
            localFilePreviewText.Text = string.IsNullOrWhiteSpace(preview) ? "（二進位存檔如 .w3v 或無可預覽純文字內容）" : preview;
        }
    }

    private async void Refresh_Click(object sender, RoutedEventArgs e) => await RefreshAsync();
    private void Filter_Changed(object sender, SelectionChangedEventArgs e) { if (IsLoaded) ApplyFilter(); }
    private void Search_TextChanged(object sender, TextChangedEventArgs e) => ApplyFilter();

    private void SaveList_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (saveListView.SelectedItem != null) _isCreatingNewEntry = false;
        UpdateEditorForSelection(saveListView.SelectedItem as RpgSaveEntry);
    }

    private void ClearEditor_Click(object sender, RoutedEventArgs e)
    {
        _isCreatingNewEntry = true;
        saveListView.SelectedItem = null;
        editSectionBox.Text = RpgSaveStore.DefaultSection;
        editKeyBox.Text = editValueBox.Text = string.Empty;
        deleteIniKeyButton.IsEnabled = false;
        editKeyBox.Focus();
    }

    private async void SaveIniKey_Click(object sender, RoutedEventArgs e)
    {
        string basePath = ResolveBasePath();
        string section = editSectionBox.Text.Trim();
        string effectiveSection = string.IsNullOrEmpty(section) ? RpgSaveStore.DefaultSection : section;
        string key = editKeyBox.Text.Trim();
        string value = editValueBox.Text;

        await RunArchiveActionAsync($"正在保存鍵值：{key}…", "保存鍵值失敗", "RPG 存檔管理", async () =>
        {
            await Task.Run(() => RpgSaveStore.SetIniValue(basePath, key, value, effectiveSection));
            _isCreatingNewEntry = false;
            await RefreshAsync();
            var match = _filteredEntries.FirstOrDefault(x => x.IsIniEntry &&
                string.Equals(x.Section, effectiveSection, StringComparison.OrdinalIgnoreCase) &&
                string.Equals(x.Key, key, StringComparison.OrdinalIgnoreCase));
            if (match != null) saveListView.SelectedItem = match;
            saveStatusText.Text = $"已保存鍵值：{key}";
        });
    }

    private async void DeleteIniKey_Click(object sender, RoutedEventArgs e)
    {
        if (_isArchiveBusy) return;
        string section = editSectionBox.Text.Trim();
        string key = editKeyBox.Text.Trim();
        if (string.IsNullOrEmpty(key)) return;
        if (!WC3.SharedUI.ConfirmationDialog.Ask(Window.GetWindow(this), "刪除平台存檔鍵值",
                $"確定要從 dz_w3_plugin.ini 移除下列鍵值嗎？\n\n[{section}]\n{key}\n\n（修改前會自動更新 dz_w3_plugin.ini.bak）", "刪除鍵值", "取消"))
            return;

        string basePath = ResolveBasePath();
        string effectiveSection = string.IsNullOrEmpty(section) ? RpgSaveStore.DefaultSection : section;
        await RunArchiveActionAsync($"正在刪除鍵值：{key}…", "刪除鍵值失敗", "RPG 存檔管理", async () =>
        {
            bool removed = await Task.Run(() => RpgSaveStore.DeleteIniKey(basePath, key, effectiveSection));
            await RefreshAsync();
            saveStatusText.Text = removed ? $"已刪除鍵值：{key}" : $"找不到指定鍵值：{key}";
        });
    }

    private async void MigrateSlot_Click(object sender, RoutedEventArgs e)
    {
        if (_isArchiveBusy) return;
        int fromSlot = Math.Max(0, fromSlotBox.SelectedIndex);
        int toSlot = Math.Max(0, toSlotBox.SelectedIndex);
        if (fromSlot == toSlot)
        {
            WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), "來源樓層與目標樓層相同，請選擇不同的樓層。", "樓層存檔遷移", MessageBoxButton.OK, MessageBoxImage.Information);
            return;
        }
        bool overwrite = overwriteSlotBox.IsChecked == true;
        string? scopedGroup = scopeSlotToMapGroupBox?.IsChecked == true ? SelectedMapGroupFilter : null;
        if (scopeSlotToMapGroupBox?.IsChecked == true && scopedGroup == null)
        {
            WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), "已勾選「僅遷移上方選取的地圖群組」，請先於上方「地圖群組」下拉選單挑選目標群組。", "樓層存檔遷移", MessageBoxButton.OK, MessageBoxImage.Information);
            return;
        }
        string scopeNote = scopedGroup != null ? $"（僅限群組：{scopedGroup}）" : "（全部群組）";
        if (!WC3.SharedUI.ConfirmationDialog.Ask(Window.GetWindow(this), "確認遷移樓層存檔",
                $"即將把「{fromSlot + 1} 樓 (Slot {fromSlot})」的存檔鍵值{scopeNote}複製至「{toSlot + 1} 樓 (Slot {toSlot})」。\n" +
                $"覆蓋目標既有同名鍵值：{(overwrite ? "是" : "否（僅補齊缺失項）")}\n\n來源樓層原有資料會完整保留，並自動建立 dz_w3_plugin.ini.bak 備份。", "開始遷移", "取消"))
            return;

        string basePath = ResolveBasePath();
        await RunArchiveActionAsync($"正在遷移 {fromSlot + 1} 樓 → {toSlot + 1} 樓存檔…", "遷移樓層存檔失敗", "樓層存檔遷移", async () =>
        {
            int count = await Task.Run(() => RpgSaveStore.MigratePlayerSlot(basePath, fromSlot, toSlot, overwrite, scopedGroup));
            await RefreshAsync();
            WC3.SharedUI.AppDialog.Show(Window.GetWindow(this),
                count > 0 ? $"已成功將 {count} 筆存檔鍵值從 {fromSlot + 1} 樓複製至 {toSlot + 1} 樓{scopeNote}！" : $"未在 {fromSlot + 1} 樓找到符合條件的可遷移鍵值。",
                "樓層存檔遷移", MessageBoxButton.OK, MessageBoxImage.Information);
        });
    }

    private async void ExportMapGroupPack_Click(object sender, RoutedEventArgs e)
    {
        if (_isArchiveBusy) return;
        string? group = SelectedMapGroupFilter ?? (saveListView.SelectedItem as RpgSaveEntry)?.MapGroup;
        if (string.IsNullOrWhiteSpace(group))
        {
            WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), "請先在上方「地圖群組」選擇要匯出的地圖，或在清單選取一筆屬於該地圖的存檔項目。", "匯出單圖存檔包", MessageBoxButton.OK, MessageBoxImage.Information);
            return;
        }
        string safeName = string.Concat(group.Select(c => Path.GetInvalidFileNameChars().Contains(c) ? '_' : c));
        string? outputZip = CatalogUiHelpers.PromptSaveFile(Window.GetWindow(this), $"匯出「{group}」單一地圖獨立存檔包",
            "RPG 單圖存檔包 (*.rpgmap.zip;*.zip)|*.rpgmap.zip;*.zip", $"RpgMapSave-{safeName}-{DateTime.Now:yyyyMMdd}.rpgmap.zip");
        if (string.IsNullOrEmpty(outputZip)) return;

        string basePath = ResolveBasePath();
        await RunArchiveActionAsync($"正在匯出單圖存檔包「{group}」…", "匯出單圖存檔包失敗", "匯出單圖存檔包", async () =>
        {
            var (iniCount, fileCount) = await Task.Run(() => RpgSaveStore.ExportSingleMapSavePack(basePath, group, outputZip));
            saveStatusText.Text = $"已匯出單圖存檔包「{group}」（{iniCount} 筆鍵值、{fileCount} 個檔案）";
            WC3.SharedUI.AppDialog.Show(Window.GetWindow(this),
                $"已成功匯出「{group}」獨立存檔包：\n{outputZip}\n\n包含：{iniCount} 筆 INI 存檔鍵值、{fileCount} 個本地 Save 檔案。",
                "匯出單圖存檔包成功", MessageBoxButton.OK, MessageBoxImage.Information);
        });
    }

    private async void ImportMapGroupPack_Click(object sender, RoutedEventArgs e)
    {
        if (_isArchiveBusy) return;
        string? inputZip = CatalogUiHelpers.PromptOpenFile(Window.GetWindow(this), "選擇要合併匯入的單一地圖存檔包（不影響其他地圖進度）",
            "RPG 單圖存檔包 (*.rpgmap.zip;*.zip)|*.rpgmap.zip;*.zip");
        if (string.IsNullOrEmpty(inputZip)) return;

        string basePath = ResolveBasePath();
        await RunArchiveActionAsync("正在合併匯入單圖存檔包…", "合併匯入單圖包失敗", "合併匯入單圖包", async () =>
        {
            var (mergedKeys, extractedFiles) = await Task.Run(() => RpgSaveStore.ImportSingleMapSavePack(basePath, inputZip, overwriteExisting: true));
            await RefreshAsync();
            saveStatusText.Text = $"已合併匯入 {mergedKeys} 筆鍵值、{extractedFiles} 個檔案";
            WC3.SharedUI.AppDialog.Show(Window.GetWindow(this),
                $"已無損合併匯入單圖存檔包：\n• 合併／更新 INI 鍵值：{mergedKeys} 筆\n• 匯入本地 Save 檔案：{extractedFiles} 個\n\n（其他地圖原有存檔均完整保留，且已自動更新 .bak 備份。）",
                "合併匯入單圖包成功", MessageBoxButton.OK, MessageBoxImage.Information);
        });
    }

    private async void BackupSnapshot_Click(object sender, RoutedEventArgs e)
    {
        string basePath = ResolveBasePath();
        await RunArchiveActionAsync("正在建立 RPG 存檔快照備份…", "備份存檔失敗", "備份存檔", async () =>
        {
            string zipPath = await Task.Run(() => RpgSaveStore.CreateSnapshotZip(basePath));
            saveStatusText.Text = $"已建立存檔備份：{Path.GetFileName(zipPath)}";
            WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), $"已成功建立 RPG 存檔快照備份：\n{zipPath}", "備份存檔成功", MessageBoxButton.OK, MessageBoxImage.Information);
        });
    }

    private async void RestoreSnapshot_Click(object sender, RoutedEventArgs e)
    {
        if (_isArchiveBusy) return;
        string basePath = ResolveBasePath();
        string backupDir = RpgSaveStore.GetBackupDirectory(basePath);
        string? zipFile = CatalogUiHelpers.PromptOpenFile(Window.GetWindow(this), "選擇要還原的 RPG 存檔快照 (.zip)",
            "RPG 存檔備份壓縮包 (*.zip)|*.zip", Directory.Exists(backupDir) ? backupDir : basePath);
        if (string.IsNullOrEmpty(zipFile)) return;
        if (!WC3.SharedUI.ConfirmationDialog.Ask(Window.GetWindow(this), "確認還原 RPG 存檔備份",
                $"確定要從下列備份檔還原 RPG 存檔嗎？\n{zipFile}\n\n現有的 dz_w3_plugin.ini 會自動備份為 dz_w3_plugin.ini.bak，同名 Save 檔案將被覆蓋。", "確認還原", "取消"))
            return;

        await RunArchiveActionAsync("正在還原 RPG 存檔快照…", "還原存檔失敗", "還原存檔", async () =>
        {
            int count = await Task.Run(() => RpgSaveStore.RestoreSnapshotZip(basePath, zipFile));
            await RefreshAsync();
            saveStatusText.Text = $"已從備份還原 {count} 個檔案";
            WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), $"已成功還原 {count} 個存檔檔案！", "還原存檔成功", MessageBoxButton.OK, MessageBoxImage.Information);
        });
    }

    private void OpenSaveFolder_Click(object sender, RoutedEventArgs e) =>
        CatalogUiHelpers.OpenOrCreateFolder(RpgSaveStore.GetSaveFolderPath(ResolveBasePath()), null, "開啟 Save 資料夾", allowCloudAncestors: true, useErrorHandler: true);

    private void OpenBackupFolder_Click(object sender, RoutedEventArgs e) =>
        CatalogUiHelpers.OpenOrCreateFolder(RpgSaveStore.GetBackupDirectory(ResolveBasePath()), null, "開啟備份資料夾", allowCloudAncestors: true, useErrorHandler: true);

    private void RevealLocalSave_Click(object sender, RoutedEventArgs e) =>
        CatalogUiHelpers.TryRevealFile((saveListView.SelectedItem as RpgSaveEntry)?.FilePath, null, "顯示本地存檔", useErrorHandler: true);

    private async void AutoBackupSavesBox_Click(object sender, RoutedEventArgs e)
    {
        if (DataContext is not MainViewModel { IsLoading: false } vm) { AutoBackupPreferenceChanged?.Invoke(); return; }
        bool target = vm.AutoBackupRpgSaves;
        if (autoBackupSavesBox != null) autoBackupSavesBox.IsEnabled = false;
        try
        {
            await vm.SaveStandalonePreferenceAsync(cfg => cfg.AutoBackupRpgSaves = target);
            AutoBackupPreferenceChanged?.Invoke();
            saveStatusText.Text = target ? "已開啟「RPG 存檔變更自動備份」並保存設定。" : "已關閉「RPG 存檔變更自動備份」並保存設定。";
        }
        catch (Exception ex)
        {
            vm.AutoBackupRpgSaves = !target;
            AutoBackupPreferenceChanged?.Invoke();
            saveStatusText.Text = $"儲存自動備份偏好失敗：{ex.Message}";
        }
        finally { if (autoBackupSavesBox != null) autoBackupSavesBox.IsEnabled = true; }
    }

    private async void DiffSnapshot_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            string basePath = ResolveBasePath();
            var snapshots = RpgSaveSnapshotDiffService.ListSnapshots(basePath);
            string? initialZip = snapshots.FirstOrDefault()?.FullName;
            if (string.IsNullOrEmpty(initialZip))
            {
                string backupDir = RpgSaveStore.GetBackupDirectory(basePath);
                initialZip = CatalogUiHelpers.PromptOpenFile(Window.GetWindow(this), "選擇要比對的 RPG 存檔快照 (.zip)",
                    "RPG 存檔備份壓縮包 (*.zip)|*.zip", Directory.Exists(backupDir) ? backupDir : basePath);
                if (string.IsNullOrEmpty(initialZip)) return;
            }
            if (ShowSnapshotDiffDialog(Window.GetWindow(this), basePath, snapshots, initialZip))
                await RefreshAsync();
        }
        catch (Exception ex) { ErrorHandler.HandleException(ex, "比對存檔快照差異"); }
    }

    private static bool ShowSnapshotDiffDialog(Window? owner, string basePath, List<FileInfo> snapshots, string initialZipPath)
    {
        bool restored = false, diffRestoring = false, winClosed = false;
        int reloadVersion = 0;
        var diffItems = new ObservableCollection<RpgSaveDiffItem>();
        var win = new Window { Owner = owner };
        var grid = CatalogUiHelpers.ConfigureFramelessDialogWindow(
            win,
            "RPG 存檔快照差異比對檢視器",
            "RPG 存檔快照差異比對（比對選取快照 vs 目前本機最新存檔）",
            840, 540, 660, 400,
            GridLength.Auto, new GridLength(1, GridUnitType.Star), GridLength.Auto);
        if (owner == null) win.WindowStartupLocation = WindowStartupLocation.CenterScreen;
        win.Closing += (_, e) => { if (diffRestoring) e.Cancel = true; };
        win.Closed += (_, _) => { winClosed = true; reloadVersion++; };

        var allPaths = snapshots.Select(s => s.FullName).ToList();
        if (!allPaths.Contains(initialZipPath, StringComparer.OrdinalIgnoreCase)) allPaths.Insert(0, initialZipPath);

        var snapCombo = new ComboBox { Width = 340, Margin = new Thickness(0, 0, 8, 0) };
        foreach (string p in allPaths) snapCombo.Items.Add(new ComboBoxItem { Content = Path.GetFileName(p), Tag = p });
        snapCombo.SelectedIndex = Math.Max(0, allPaths.FindIndex(p => string.Equals(p, initialZipPath, StringComparison.OrdinalIgnoreCase)));

        var browseBtn = CatalogUiHelpers.CreateActionButton("瀏覽其他 .zip…", (_, _) =>
        {
            if (diffRestoring) return;
            string? picked = CatalogUiHelpers.PromptOpenFile(win, "選擇要比對的 RPG 存檔快照 (.zip)", "RPG 存檔備份壓縮包 (*.zip)|*.zip");
            if (string.IsNullOrEmpty(picked)) return;
            var item = new ComboBoxItem { Content = Path.GetFileName(picked), Tag = picked };
            snapCombo.Items.Insert(0, item);
            snapCombo.SelectedItem = item;
        }, new Thickness(0));

        var selectorRow = new WrapPanel { VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(0, 0, 0, 6) };
        selectorRow.Children.Add(new TextBlock { Text = "基準快照：", FontWeight = FontWeights.SemiBold, VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(0, 0, 8, 0) });
        selectorRow.Children.Add(snapCombo);
        selectorRow.Children.Add(browseBtn);

        var summaryLabel = new TextBlock { FontWeight = FontWeights.SemiBold, FontSize = 13, TextWrapping = TextWrapping.Wrap };
        var topStack = new StackPanel();
        topStack.Children.Add(selectorRow);
        topStack.Children.Add(summaryLabel);
        var topCard = CatalogUiHelpers.CreateStyledCard(win, "Card", new Thickness(18, 12, 18, 10), new Thickness(14, 10, 14, 10), topStack);
        Grid.SetRow(topCard, 1);
        grid.Children.Add(topCard);

        var gv = new GridView();
        CatalogUiHelpers.AddBoundColumns(gv,
            ("變更類型", 112, nameof(RpgSaveDiffItem.DiffBadge)),
            ("區段／目錄", 96, nameof(RpgSaveDiffItem.SectionOrFolder)),
            ("鍵名／檔案", 200, nameof(RpgSaveDiffItem.Key)),
            ("快照當時數值", 190, nameof(RpgSaveDiffItem.SnapshotValue)),
            ("目前本機數值", 190, nameof(RpgSaveDiffItem.CurrentValue)));
        var lv = CatalogUiHelpers.CreateVirtualListView(diffItems, gv);
        var listCard = CatalogUiHelpers.CreateStyledCard(win, "ListCard", new Thickness(18, 0, 18, 10), child: lv);
        Grid.SetRow(listCard, 2);
        grid.Children.Add(listCard);

        var closeBtn = new Button { Content = "關閉", IsCancel = true, MinWidth = 84, Margin = new Thickness(0, 0, 8, 0) };
        closeBtn.Click += (_, _) => { if (!diffRestoring) win.Close(); };
        var restoreThisBtn = new Button { Content = "還原為此快照", MinWidth = 118 };
        if (win.TryFindResource("PrimaryButton") is Style pri) restoreThisBtn.Style = pri;

        var btnStack = new StackPanel { Orientation = Orientation.Horizontal, HorizontalAlignment = HorizontalAlignment.Right };
        btnStack.Children.Add(closeBtn);
        btnStack.Children.Add(restoreThisBtn);
        var footer = CatalogUiHelpers.CreateDialogFooter(win, btnStack);
        Grid.SetRow(footer, 3);
        grid.Children.Add(footer);

        string? CurrentZipPath() => (snapCombo.SelectedItem as ComboBoxItem)?.Tag as string;

        async Task ReloadDiffAsync()
        {
            int version = ++reloadVersion;
            string? zip = CurrentZipPath();
            diffItems.Clear();
            if (string.IsNullOrEmpty(zip) || !File.Exists(zip)) { summaryLabel.Text = "找不到選取的快照檔案。"; return; }
            summaryLabel.Text = "正在比對快照差異…";
            try
            {
                var report = await Task.Run(() => RpgSaveSnapshotDiffService.CompareSnapshotWithCurrent(basePath, zip));
                if (winClosed || version != reloadVersion) return;
                diffItems.Clear();
                foreach (var item in report.Items) diffItems.Add(item);
                summaryLabel.Text = report.SummaryText;
            }
            catch (Exception ex) { if (!winClosed && version == reloadVersion) summaryLabel.Text = $"比對快照失敗：{ex.Message}"; }
        }

        snapCombo.SelectionChanged += (_, _) => _ = ReloadDiffAsync();
        restoreThisBtn.Click += async (_, _) =>
        {
            if (diffRestoring) return;
            string? zip = CurrentZipPath();
            if (string.IsNullOrEmpty(zip) || !File.Exists(zip)) return;
            if (!WC3.SharedUI.ConfirmationDialog.Ask(win, "確認還原此快照",
                    $"確定要將目前存檔還原為「{Path.GetFileName(zip)}」嗎？\n現有 dz_w3_plugin.ini 將自動備份為 .bak。", "確認還原", "取消"))
                return;
            diffRestoring = true;
            CatalogUiHelpers.SetEnabledAll(false, restoreThisBtn, browseBtn, snapCombo, closeBtn);
            summaryLabel.Text = "正在還原存檔快照，請勿關閉視窗…";
            try
            {
                int count = await Task.Run(() => RpgSaveStore.RestoreSnapshotZip(basePath, zip));
                restored = true;
                if (!winClosed)
                {
                    await ReloadDiffAsync();
                    if (!winClosed) WC3.SharedUI.AppDialog.Show(win, $"已成功還原 {count} 個檔案！", "還原存檔成功", MessageBoxButton.OK, MessageBoxImage.Information);
                }
            }
            catch (Exception ex) { if (!winClosed) WC3.SharedUI.AppDialog.Show(win, $"還原失敗：\n{ex.Message}", "還原存檔", MessageBoxButton.OK, MessageBoxImage.Error); }
            finally
            {
                diffRestoring = false;
                if (!winClosed) CatalogUiHelpers.SetEnabledAll(true, restoreThisBtn, browseBtn, snapCombo, closeBtn);
            }
        };

        win.Loaded += (_, _) => _ = ReloadDiffAsync();
        win.ShowDialog();
        return restored;
    }
}
