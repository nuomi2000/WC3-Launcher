using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Data;
using war3launcherWPF.Services;
using war3launcherWPF.Utils;

namespace war3launcherWPF;

public partial class ModsViewer : UserControl
{
    private static readonly Dictionary<string, string> ModSortMap = new()
    {
        ["檔案狀態"] = nameof(FileItem.IsDisabled),
        ["檔案名稱"] = nameof(FileItem.OriginalName),
        ["所在目錄"] = nameof(FileItem.Folder),
        ["檔案描述"] = nameof(FileItem.Description),
        ["檔案版本"] = nameof(FileItem.Version)
    };

    private static readonly (string SubDir, string Pattern)[] ScanSpecs =
    [
        ("", "*.mix"), ("", "*.asi"),
        (@"war3launch\plugin\warcraft3", "*.dll"),
        ("Mods", "*.dll"), ("Mods", "*.mpq"), ("Mods", "*.mix"),
        ("Extensions", "*.asi"), ("Extensions", "*.dll"), ("Extensions", "*.mix"), ("Extensions", "*.mpq")
    ];

    private static readonly HashSet<string> AllowedModExtensions = new(StringComparer.OrdinalIgnoreCase)
        { ".mpq", ".mix", ".asi", ".dll" };

    private readonly ListViewSortController _sorter;
    private Task? _initializationTask;
    private Task? _loadTask;

    public string? InstallPathOverride { get; set; }
    public event Action? OpenFolderRequested;
    public event Action? AdvancedPluginsRequested;

    public ModsViewer()
    {
        InitializeComponent();
        DataContext = null;
        _sorter = new ListViewSortController(listView1, ModSortMap);
        RefreshModProfilesList();
    }

    private void OpenModsFolder_Click(object sender, RoutedEventArgs e)
    {
        if (OpenFolderRequested != null) { OpenFolderRequested.Invoke(); return; }
        try
        {
            string folder = Path.Combine(GameDirectory.Current, "Extensions");
            if (!Directory.Exists(folder)) folder = GameDirectory.Current;
            MapArchiveEditor.RejectExportLinks(folder);
            MapArchiveEditor.OpenDirectoryInExplorer(folder);
        }
        catch (Exception ex) { ShowErrorMessage(ex.Message); }
    }

    private void AdvancedPlugins_Click(object sender, RoutedEventArgs e) => AdvancedPluginsRequested?.Invoke();
    private void Page_Loaded(object sender, RoutedEventArgs e) => UiTask.Run(() => _initializationTask ??= LoadFilesAsync(), "讀取模組清單");
    private void RefreshFiles_Click(object sender, RoutedEventArgs e) => UiTask.Run(LoadFilesAsync, "重新整理模組清單");

    private async void ImportMod_Click(object sender, RoutedEventArgs e)
    {
        string[]? files = CatalogUiHelpers.PromptOpenFiles(Window.GetWindow(this), "匯入模組至 Extensions",
            "魔獸模組與擴充包 (*.mpq;*.mix;*.asi;*.dll)|*.mpq;*.mix;*.asi;*.dll");
        if (files == null) return;
        try { await ImportModFilesAsync(files); }
        catch (Exception ex) { ErrorHandler.HandleException(ex, "匯入模組"); }
    }

    private void Mods_DragOver(object sender, DragEventArgs e)
    {
        e.Effects = e.Data.GetDataPresent(DataFormats.FileDrop) ? DragDropEffects.Copy : DragDropEffects.None;
        e.Handled = true;
    }

    private async void Mods_Drop(object sender, DragEventArgs e)
    {
        e.Handled = true;
        if (e.Data.GetData(DataFormats.FileDrop) is string[] { Length: > 0 } paths)
        {
            try { await ImportModFilesAsync(paths); }
            catch (Exception ex) { ErrorHandler.HandleException(ex, "拖放匯入模組"); }
        }
    }

    public async Task<int> ImportModFilesAsync(IEnumerable<string> sourcePaths, string? targetInstallPath = null)
    {
        if (sourcePaths == null) return 0;
        string installPath = !string.IsNullOrWhiteSpace(targetInstallPath) ? targetInstallPath : await GetInstallPathAsync();
        if (string.IsNullOrWhiteSpace(installPath)) return 0;

        string extDir = Path.Combine(installPath, "Extensions");
        MapArchiveEditor.RejectExportLinks(extDir);
        Directory.CreateDirectory(extDir);
        MapArchiveEditor.RejectExportLinks(extDir);

        int imported = 0;
        foreach (string src in sourcePaths)
        {
            if (string.IsNullOrWhiteSpace(src) || !File.Exists(src)) continue;
            string fileName = Path.GetFileName(src);
            string checkName = fileName.EndsWith(".disabled", StringComparison.OrdinalIgnoreCase) ? fileName[..^9] : fileName;
            if (!AllowedModExtensions.Contains(Path.GetExtension(checkName))) continue;

            string dest = Path.Combine(extDir, fileName);
            if (!string.Equals(Path.GetFullPath(src), Path.GetFullPath(dest), StringComparison.OrdinalIgnoreCase))
            {
                MapArchiveEditor.RejectExportLinks(dest);
                if ((File.GetAttributes(src) & FileAttributes.ReparsePoint) != 0 && !MapArchiveEditor.IsCloudSyncReparsePoint(src))
                    throw new IOException("匯入來源檔案不可為符號連結：" + src);
                CatalogUiHelpers.ClearReadOnly(dest);
                File.Copy(src, dest, overwrite: true);
                CatalogUiHelpers.ClearReadOnly(dest);
            }
            imported++;
        }

        if (imported > 0)
        {
            if (!string.IsNullOrWhiteSpace(targetInstallPath))
            {
                var files = await FindFiles(installPath);
                Dispatcher.Invoke(() => { UpdateListView(files); statusText.Text = $"已匯入 {imported} 個模組至 Extensions"; });
            }
            else
            {
                await WaitPendingLoadAndRefreshAsync();
                Dispatcher.Invoke(() => statusText.Text = $"已匯入 {imported} 個模組至 Extensions");
            }
        }
        return imported;
    }

    private async Task WaitPendingLoadAndRefreshAsync()
    {
        if (_loadTask is { IsCompleted: false } pending) await pending;
        await LoadFilesAsync();
    }

    public async Task RefreshFilesAndProfilesAsync()
    {
        await WaitPendingLoadAndRefreshAsync();
        RefreshModProfilesList();
    }

    private Task LoadFilesAsync() => _loadTask is { IsCompleted: false } ? _loadTask : _loadTask = LoadFilesCoreAsync();

    private async Task LoadFilesCoreAsync()
    {
        refreshButton.IsEnabled = false;
        statusText.Text = "正在讀取模組與插件…";
        try
        {
            var installPath = await GetInstallPathAsync();
            if (string.IsNullOrEmpty(installPath)) { ShowErrorMessage("無法獲取安裝路徑。"); return; }
            var files = await Task.Run(() => FindFiles(installPath));
            UpdateListView(files);
            RefreshModProfilesList();
        }
        catch (Exception ex) { statusText.Text = $"讀取失敗：{ex.Message}，請重新整理。"; }
        finally { refreshButton.IsEnabled = true; }
    }

    private async Task<string> GetInstallPathAsync()
    {
        if (!string.IsNullOrWhiteSpace(InstallPathOverride)) return InstallPathOverride;
        try { return await ServiceContainer.WarcraftService.GetInstallPathAsync(); }
        catch { return GameDirectory.Current; }
    }

    private async Task<List<FileItem>> FindFiles(string installPath)
    {
        var lists = await Task.WhenAll(ScanSpecs.Select(spec =>
            FindFilesInDirectoryAsync(string.IsNullOrEmpty(spec.SubDir) ? installPath : Path.Combine(installPath, spec.SubDir), spec.Pattern)));
        var unique = lists.SelectMany(x => x)
            .DistinctBy(file => Path.GetFullPath(file.FullPath), StringComparer.OrdinalIgnoreCase)
            .ToList();
        foreach (var file in unique)
        {
            string folder = Path.GetRelativePath(installPath, Path.GetDirectoryName(file.FullPath)!);
            file.Folder = folder == "." ? "遊戲根目錄" : folder;
        }
        return unique;
    }

    private static Task<List<FileItem>> FindFilesInDirectoryAsync(string path, string searchPattern) => Task.Run(() =>
    {
        var fileList = new List<FileItem>();
        if (!Directory.Exists(path)) return fileList;
        try { MapArchiveEditor.RejectExportLinks(path, allowCloudAncestors: true); }
        catch { return fileList; }

        var options = new EnumerationOptions { RecurseSubdirectories = false, AttributesToSkip = FileAttributes.ReparsePoint, IgnoreInaccessible = true };
        foreach (string file in Directory.EnumerateFiles(path, searchPattern, options)
                     .Concat(Directory.EnumerateFiles(path, searchPattern + ".disabled", options)))
        {
            string fileName = Path.GetFileName(file);
            bool isDisabled = fileName.EndsWith(".disabled", StringComparison.OrdinalIgnoreCase);
            string originalName = isDisabled ? fileName[..^9] : fileName;
            FileVersionInfo? fileInfo = null;
            if (!isDisabled) { try { fileInfo = FileVersionInfo.GetVersionInfo(file); } catch { } }
            fileList.Add(new FileItem
            {
                OriginalName = originalName,
                Name = fileName,
                Description = fileInfo?.FileDescription ?? (isDisabled ? "已禁用" : "無描述"),
                Version = fileInfo?.FileVersion ?? (isDisabled ? "已禁用" : "無版本"),
                FullPath = file,
                IsDisabled = isDisabled
            });
        }
        return fileList;
    });

    private void UpdateListView(List<FileItem> files)
    {
        listView1.ItemsSource = files;
        ApplyModFilter();
        _sorter.ApplyCurrent();
    }

    public void UpdateModSummaryStatus()
    {
        if (listView1?.ItemsSource is not ICollection<FileItem> files) return;
        int enabledCount = files.Count(f => !f.IsDisabled);
        int disabledCount = files.Count - enabledCount;
        var view = CollectionViewSource.GetDefaultView(listView1.ItemsSource);
        string suffix = view?.Filter != null ? $" · 目前篩選顯示 {view.Cast<object>().Count()} 個" : string.Empty;
        statusText.Text = $"共 {files.Count} 個檔案（已啟用 {enabledCount} 個 / 已禁用 {disabledCount} 個）{suffix}";
    }

    public static bool MatchesCategoryFilter(FileItem file, int categoryIndex) => categoryIndex switch
    {
        1 => !file.IsDisabled,
        2 => file.IsDisabled,
        3 => string.Equals(file.Folder, "遊戲根目錄", StringComparison.OrdinalIgnoreCase),
        4 => file.Folder.StartsWith("Mods", StringComparison.OrdinalIgnoreCase),
        5 => file.Folder.StartsWith("Extensions", StringComparison.OrdinalIgnoreCase),
        _ => true
    };

    public void ApplyModFilter()
    {
        if (listView1?.ItemsSource == null) return;
        var view = CollectionViewSource.GetDefaultView(listView1.ItemsSource);
        if (view == null) return;
        string query = modSearchBox?.Text?.Trim() ?? string.Empty;
        int categoryIdx = modCategoryBox?.SelectedIndex ?? 0;
        view.Filter = string.IsNullOrEmpty(query) && categoryIdx <= 0
            ? null
            : item => item is FileItem file && MatchesCategoryFilter(file, categoryIdx) &&
                (string.IsNullOrEmpty(query) ||
                 file.OriginalName.Contains(query, StringComparison.OrdinalIgnoreCase) ||
                 file.Folder.Contains(query, StringComparison.OrdinalIgnoreCase) ||
                 file.Description.Contains(query, StringComparison.OrdinalIgnoreCase));
        view.Refresh();
        UpdateModSummaryStatus();
    }

    private void ModCategoryBox_SelectionChanged(object sender, SelectionChangedEventArgs e) => ApplyModFilter();
    private void ModSearchBox_TextChanged(object sender, TextChangedEventArgs e) => ApplyModFilter();
    private void ClearModSearch_Click(object sender, RoutedEventArgs e) { modSearchBox?.Clear(); if (modCategoryBox != null) modCategoryBox.SelectedIndex = 0; }

    private void ListView1_MouseDoubleClick(object sender, System.Windows.Input.MouseButtonEventArgs e)
    {
        if (e.OriginalSource is DependencyObject element && CatalogUiHelpers.FindListViewItem(element) && listView1.SelectedItem is FileItem selectedItem)
            ToggleDisableState(selectedItem);
    }

    private void WithSelectedItem(string missingPrompt, Action<FileItem> action)
    {
        if (listView1.SelectedItem is FileItem selectedItem) action(selectedItem);
        else WC3.SharedUI.AppDialog.Show(missingPrompt, "模組與插件");
    }

    private void OpenFileLocation_Click(object sender, RoutedEventArgs e) =>
        WithSelectedItem("請先在清單中選取一個模組或插件。", item =>
        {
            try { CatalogUiHelpers.RevealFileInExplorer(item.FullPath); }
            catch (Exception ex) { ShowErrorMessage("打開檔案位置時出錯: " + ex.Message); }
        });

    private void DeleteFile_Click(object sender, RoutedEventArgs e) =>
        WithSelectedItem("請先在清單中選取要刪除的檔案。", selectedItem =>
        {
            if (string.Equals(selectedItem.OriginalName, "SodaFat.mix", StringComparison.OrdinalIgnoreCase))
            {
                WC3.SharedUI.AppDialog.Show("SodaFat.mix 為啟動器核心內置運行庫模組，不可直接刪除；若需暫時停用請雙擊切換為「已禁用」。", "模組與插件", MessageBoxButton.OK, MessageBoxImage.Information);
                return;
            }
            string filePath = selectedItem.FullPath;
            if (WC3.SharedUI.AppDialog.Show($"確定要刪除檔案 {selectedItem.OriginalName} 嗎？\n\n{filePath}", "確認", MessageBoxButton.YesNo, MessageBoxImage.Warning) != MessageBoxResult.Yes)
                return;
            try
            {
                MapArchiveEditor.RejectExportLinks(filePath);
                CatalogUiHelpers.ClearReadOnly(filePath);
                File.Delete(filePath);
                if (listView1.ItemsSource is List<FileItem> items)
                {
                    items.Remove(selectedItem);
                    listView1.Items.Refresh();
                    UpdateModSummaryStatus();
                }
            }
            catch (Exception ex) { ShowErrorMessage("刪除檔案時出錯: " + ex.Message); }
        });

    private void ToggleDisableState_Click(object sender, RoutedEventArgs e) =>
        WithSelectedItem("請先在清單中選取要切換狀態的模組或插件。", ToggleDisableState);

    private void ToggleDisableState(FileItem item)
    {
        try
        {
            string newPath = item.IsDisabled ? item.FullPath[..^9] : item.FullPath + ".disabled";
            string newName = item.IsDisabled ? Path.GetFileName(newPath) : item.Name + ".disabled";
            if (File.Exists(newPath))
            {
                WC3.SharedUI.AppDialog.Show("目標檔案已存在: " + newPath, "錯誤", MessageBoxButton.OK, MessageBoxImage.Error);
                return;
            }
            MapArchiveEditor.RejectExportLinks(item.FullPath);
            MapArchiveEditor.RejectExportLinks(newPath);
            File.Move(item.FullPath, newPath);

            item.FullPath = newPath;
            item.Name = newName;
            item.IsDisabled = !item.IsDisabled;
            if (item.IsDisabled)
            {
                item.Description = item.Version = "已禁用";
            }
            else
            {
                try
                {
                    var fi = FileVersionInfo.GetVersionInfo(newPath);
                    item.Description = string.IsNullOrEmpty(fi.FileDescription) ? "無描述" : fi.FileDescription;
                    item.Version = fi.FileVersion ?? "無版本";
                }
                catch { item.Description = "無描述"; item.Version = "無版本"; }
            }
            listView1.Items.Refresh();
            ApplyModFilter();
        }
        catch (Exception ex) { ShowErrorMessage($"切換狀態失敗: {ex.Message}"); }
    }

    public void RefreshModProfilesList(string? selectName = null) =>
        CatalogUiHelpers.RefreshNameCombo(modProfileCombo, ModProfileStore.ListProfiles().Select(p => p.Name).ToList(), selectName, applyModProfileButton, deleteModProfileButton);

    private void ModProfileCombo_SelectionChanged(object sender, SelectionChangedEventArgs e) =>
        CatalogUiHelpers.SyncNameComboSelection(modProfileCombo, modProfileNameBox, applyModProfileButton, deleteModProfileButton);

    private async void SaveModProfile_Click(object sender, RoutedEventArgs e)
    {
        string rawName = modProfileNameBox?.Text?.Trim() ?? string.Empty;
        if (string.IsNullOrWhiteSpace(rawName) && modProfileCombo?.SelectedItem is string selected) rawName = selected;
        if (string.IsNullOrWhiteSpace(rawName))
        {
            WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), "請先在右側輸入框填寫要儲存的模組方案名稱（例如：純淨對戰、高清模型包）。", "儲存模組組合");
            return;
        }
        try
        {
            string installPath = await GetInstallPathAsync();
            var saved = await Task.Run(() => ModProfileStore.SaveProfile(rawName, installPath));
            RefreshModProfilesList(saved.Name);
            statusText.Text = $"已儲存模組組合方案「{saved.Name}」（共記錄 {saved.ModStates.Count} 個模組啟用狀態）";
        }
        catch (Exception ex) { ShowErrorMessage("儲存模組方案失敗：" + ex.Message); }
    }

    private async void ApplyModProfile_Click(object sender, RoutedEventArgs e)
    {
        if (modProfileCombo?.SelectedItem is not string profileName || string.IsNullOrWhiteSpace(profileName))
        {
            WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), "請先從下拉選單選擇一個已儲存的模組組合方案。", "套用模組組合");
            return;
        }
        try
        {
            string installPath = await GetInstallPathAsync();
            var (enabledCount, disabledCount, skippedMissing) = await Task.Run(() => ModProfileStore.ApplyProfile(profileName, installPath));
            await WaitPendingLoadAndRefreshAsync();
            string missingHint = skippedMissing > 0 ? $"（另有 {skippedMissing} 個記錄檔案已不存在）" : string.Empty;
            statusText.Text = $"已套用方案「{profileName}」：新啟用 {enabledCount} 個、設為禁用 {disabledCount} 個{missingHint}";
        }
        catch (Exception ex) { ShowErrorMessage("套用模組方案失敗：" + ex.Message); }
    }

    private void DeleteModProfile_Click(object sender, RoutedEventArgs e)
    {
        if (modProfileCombo?.SelectedItem is not string profileName || string.IsNullOrWhiteSpace(profileName))
        {
            WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), "請先選取要刪除的模組組合方案。", "刪除模組方案");
            return;
        }
        if (!WC3.SharedUI.ConfirmationDialog.Ask(Window.GetWindow(this), "刪除模組組合方案",
            $"確定要刪除模組組合方案「{profileName}」嗎？\n（僅移除已儲存的方案紀錄，不會刪除任何實際模組檔案。）", "刪除方案", "取消"))
            return;
        try
        {
            if (ModProfileStore.DeleteProfile(profileName))
            {
                if (modProfileNameBox != null && string.Equals(modProfileNameBox.Text.Trim(), profileName, StringComparison.OrdinalIgnoreCase))
                    modProfileNameBox.Clear();
                RefreshModProfilesList();
                statusText.Text = $"已刪除模組組合方案「{profileName}」";
            }
        }
        catch (Exception ex) { ShowErrorMessage("刪除模組組合方案失敗：" + ex.Message); }
    }

    public async Task<ModConflictScanReport> RunConflictScanAsync()
    {
        string installPath = await GetInstallPathAsync();
        return await Task.Run(() => ModConflictScanner.ScanEnabledArchives(installPath));
    }

    private async void ScanModConflicts_Click(object sender, RoutedEventArgs e)
    {
        if (scanModConflictsButton != null) scanModConflictsButton.IsEnabled = false;
        statusText.Text = "正在掃描已啟用的 MPQ／MIX 模組資源包…";
        try
        {
            var report = await RunConflictScanAsync();
            if (report.Conflicts.Count == 0)
            {
                statusText.Text = $"MPQ 衝突檢查完成：共掃描 {report.ScannedArchiveCount} 個資源包（{report.TotalIndexedFileCount} 個內部檔案），未發現重複覆寫衝突。";
                WC3.SharedUI.AppDialog.Show(Window.GetWindow(this),
                    $"已掃描 {report.ScannedArchiveCount} 個啟用中的 .mpq／.mix 擴充包（共 {report.TotalIndexedFileCount} 筆內部檔案路徑），未偵測到任何資源覆寫衝突！",
                    "MPQ 資源衝突檢查", MessageBoxButton.OK, MessageBoxImage.Information);
                return;
            }
            statusText.Text = $"MPQ 衝突檢查：共掃描 {report.ScannedArchiveCount} 個資源包，偵測到 {report.Conflicts.Count} 筆內部路徑覆寫。";
            var previewLines = report.Conflicts.Take(18).Select(c => $"• {c.InternalPath}\n  ↳ 生效包：{c.WinningArchive}（覆蓋：{c.OverriddenDisplay}）");
            string more = report.Conflicts.Count > 18 ? $"\n\n…另有 {report.Conflicts.Count - 18} 筆重複路徑未展開。" : string.Empty;
            WC3.SharedUI.AppDialog.Show(Window.GetWindow(this),
                $"共掃描 {report.ScannedArchiveCount} 個啟用中的資源包，發現 {report.Conflicts.Count} 筆相同內部路徑由多個資源包同時提供（後掛載包覆蓋先掛載包）：\n\n" +
                string.Join("\n", previewLines) + more,
                "MPQ 資源覆寫衝突報告", MessageBoxButton.OK, MessageBoxImage.Warning);
        }
        catch (Exception ex) { ShowErrorMessage("掃描 MPQ 衝突失敗：" + ex.Message); }
        finally { if (scanModConflictsButton != null) scanModConflictsButton.IsEnabled = true; }
    }

    private static void ShowErrorMessage(string message) => WC3.SharedUI.AppDialog.Show(message, "錯誤");
}
