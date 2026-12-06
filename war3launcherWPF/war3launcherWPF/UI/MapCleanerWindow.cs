using System;
using System.Collections.ObjectModel;
using System.ComponentModel;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Data;
using System.Windows.Media;
using war3launcherWPF.Services;

namespace war3launcherWPF;

public sealed class MapCleanerWindow : Window
{
    private readonly string _basePath;
    private readonly Func<string, bool> _isFavorite;
    private readonly ObservableCollection<MapCleanupCandidate> _candidates = new();
    private readonly TextBlock _summaryText;
    private readonly TextBlock _selectionStatusText;
    private readonly RadioButton _quarantineRadio;
    private readonly RadioButton _permanentDeleteRadio;
    private readonly Button _executeButton;
    private readonly Button _rescanButton;
    private readonly Button _selectDupButton;
    private readonly Button _selectAllSafeButton;
    private readonly Button _clearSelButton;
    private readonly ListView _listView;
    private bool _isBusy;
    private bool _isClosed;

    public bool DidCleanupAny { get; private set; }

    public MapCleanerWindow(string basePath, Func<string, bool>? isFavorite = null)
    {
        _basePath = string.IsNullOrWhiteSpace(basePath) ? GameDirectory.Current : basePath;
        _isFavorite = isFavorite ?? MapUserProfileStore.IsFavorite;

        var rootGrid = CatalogUiHelpers.ConfigureFramelessDialogWindow(
            this,
            "重複地圖與空間瘦身工具",
            "重複地圖與空間瘦身工具（SHA-256 精準去重 · 同系列舊版偵測 · 孤立備份清理）",
            860, 580, 680, 440,
            GridLength.Auto, GridLength.Auto, new GridLength(1, GridUnitType.Star), GridLength.Auto);

        _summaryText = new TextBlock
        {
            Text = "正在掃描 Maps 資料夾…",
            FontWeight = FontWeights.SemiBold,
            FontSize = 13.5,
            TextWrapping = TextWrapping.Wrap
        };
        var summaryCard = CatalogUiHelpers.CreateStyledCard(this, "Card", new Thickness(18, 12, 18, 8), new Thickness(14, 10, 14, 10), _summaryText);
        Grid.SetRow(summaryCard, 1);
        rootGrid.Children.Add(summaryCard);

        var actionWrap = new WrapPanel { VerticalAlignment = VerticalAlignment.Center };
        _rescanButton = CatalogUiHelpers.CreateActionButton("重新掃描", async (_, _) => await ScanAsync());
        _selectDupButton = CatalogUiHelpers.CreateActionButton("勾選重複與孤立備份", (_, _) => ApplySelectionPreset(false));
        _selectAllSafeButton = CatalogUiHelpers.CreateActionButton("包含舊版地圖（排除收藏）", (_, _) => ApplySelectionPreset(true));
        _clearSelButton = CatalogUiHelpers.CreateActionButton("全部取消", (_, _) =>
        {
            foreach (var c in _candidates) c.IsSelected = false;
            UpdateSelectionCounter();
        }, new Thickness(0, 3, 14, 3));

        _quarantineRadio = new RadioButton
        {
            Content = "安全移至 Backups\\CleanedMaps 隔離區（推薦，可隨時還原）",
            IsChecked = true,
            GroupName = "CleanupMode",
            VerticalAlignment = VerticalAlignment.Center,
            Margin = new Thickness(0, 3, 12, 3)
        };
        _permanentDeleteRadio = new RadioButton
        {
            Content = "直接永久刪除",
            IsChecked = false,
            GroupName = "CleanupMode",
            VerticalAlignment = VerticalAlignment.Center,
            Margin = new Thickness(0, 3, 0, 3)
        };
        foreach (UIElement el in new UIElement[] { _rescanButton, _selectDupButton, _selectAllSafeButton, _clearSelButton, _quarantineRadio, _permanentDeleteRadio })
            actionWrap.Children.Add(el);

        var actionCard = CatalogUiHelpers.CreateStyledCard(this, "Card", new Thickness(18, 0, 18, 10), new Thickness(12, 8, 12, 8), actionWrap);
        Grid.SetRow(actionCard, 2);
        rootGrid.Children.Add(actionCard);

        var gridView = new GridView();
        var cbFactory = new FrameworkElementFactory(typeof(CheckBox));
        cbFactory.SetBinding(ToggleButton.IsCheckedProperty, new Binding(nameof(MapCleanupCandidate.IsSelected))
        {
            Mode = BindingMode.TwoWay,
            UpdateSourceTrigger = UpdateSourceTrigger.PropertyChanged
        });
        cbFactory.SetValue(HorizontalAlignmentProperty, HorizontalAlignment.Center);
        gridView.Columns.Add(new GridViewColumn { Header = "清理", Width = 52, CellTemplate = new DataTemplate { VisualTree = cbFactory } });
        CatalogUiHelpers.AddBoundColumns(gridView,
            ("類型", 84, nameof(MapCleanupCandidate.KindBadge)),
            ("相對路徑", 230, nameof(MapCleanupCandidate.RelativePath)),
            ("大小", 84, nameof(MapCleanupCandidate.SizeText)),
            ("修改時間", 122, nameof(MapCleanupCandidate.LastWriteText)),
            ("判斷依據與保留基準", 320, nameof(MapCleanupCandidate.Reason)));
        _listView = CatalogUiHelpers.CreateVirtualListView(_candidates, gridView);

        var listCard = CatalogUiHelpers.CreateStyledCard(this, "ListCard", new Thickness(18, 0, 18, 10), child: _listView);
        Grid.SetRow(listCard, 3);
        rootGrid.Children.Add(listCard);

        var btnPanel = new StackPanel { Orientation = Orientation.Horizontal };
        DockPanel.SetDock(btnPanel, Dock.Right);
        btnPanel.Children.Add(CatalogUiHelpers.CreateActionButton("開啟隔離區資料夾", OpenQuarantineFolder_Click, new Thickness(0, 0, 8, 0)));

        var closeBtn = new Button { Content = "關閉", IsCancel = true, MinWidth = 82, Margin = new Thickness(0, 0, 8, 0) };
        closeBtn.Click += (_, _) => Close();
        btnPanel.Children.Add(closeBtn);

        _executeButton = new Button { Content = "執行清理", IsDefault = true, MinWidth = 112, IsEnabled = false };
        if (TryFindResource("PrimaryButton") is Style primaryStyle) _executeButton.Style = primaryStyle;
        _executeButton.Click += ExecuteCleanup_Click;
        btnPanel.Children.Add(_executeButton);

        _selectionStatusText = new TextBlock
        {
            Text = "已勾選 0 個項目（預計釋放 0 B）",
            VerticalAlignment = VerticalAlignment.Center,
            FontWeight = FontWeights.SemiBold
        };
        var footerDock = new DockPanel();
        footerDock.Children.Add(btnPanel);
        footerDock.Children.Add(_selectionStatusText);

        var footerBorder = CatalogUiHelpers.CreateDialogFooter(this, footerDock);
        Grid.SetRow(footerBorder, 4);
        rootGrid.Children.Add(footerBorder);

        Loaded += async (_, _) => await ScanAsync();
    }

    protected override void OnClosing(CancelEventArgs e)
    {
        if (_isBusy) { e.Cancel = true; return; }
        _isClosed = true;
        base.OnClosing(e);
    }

    private void SetBusy(bool busy)
    {
        _isBusy = busy;
        if (_isClosed) return;
        CatalogUiHelpers.SetEnabledAll(!busy, _rescanButton, _selectDupButton, _selectAllSafeButton, _clearSelButton, _quarantineRadio, _permanentDeleteRadio, _listView);
        _executeButton.IsEnabled = !busy && _candidates.Any(c => c.IsSelected);
    }

    public async Task ScanAsync()
    {
        if (_isBusy || _isClosed) return;
        SetBusy(true);
        _summaryText.Text = "正在掃描 Maps 資料夾（進行檔案大小分群、SHA-256 雜湊比對與版本解析）…";

        try
        {
            string mapsRoot = Path.Combine(_basePath, "Maps");
            var result = await Task.Run(() => MapCleanerService.ScanMapsDirectory(mapsRoot, _isFavorite));
            if (_isClosed) return;

            foreach (var old in _candidates) old.PropertyChanged -= Candidate_PropertyChanged;
            _candidates.Clear();
            foreach (var item in result.Candidates)
            {
                item.PropertyChanged += Candidate_PropertyChanged;
                _candidates.Add(item);
            }

            _summaryText.Text = result.Candidates.Count == 0
                ? $"掃描完成（共檢查 {result.ScannedMapCount} 張地圖）：未發現重複檔案、同系列舊版或孤立 .sebak 備份，空間非常乾淨！"
                : $"掃描完成（共檢查 {result.ScannedMapCount} 張地圖）：發現 {result.ExactDuplicateCount} 個完全重複檔案、" +
                  $"{result.OlderVersionCount} 張同系列舊版地圖、{result.OrphanedBackupCount} 個孤立備份（最高可瘦身 {MapCleanupCandidate.FormatBytes(result.Candidates.Sum(c => c.FileSizeBytes))}）。";
        }
        catch (Exception ex)
        {
            if (!_isClosed) _summaryText.Text = $"掃描地圖資料夾失敗：{ex.Message}";
        }
        finally
        {
            SetBusy(false);
            if (!_isClosed) UpdateSelectionCounter();
        }
    }

    private void ApplySelectionPreset(bool includeOlderVersions)
    {
        if (_isBusy) return;
        foreach (var item in _candidates)
        {
            item.IsSelected = !item.IsFavorite && item.Kind switch
            {
                MapCleanupKind.ExactDuplicate or MapCleanupKind.OrphanedBackup => true,
                MapCleanupKind.OlderVersion => includeOlderVersions,
                _ => false
            };
        }
        UpdateSelectionCounter();
    }

    private void Candidate_PropertyChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName == nameof(MapCleanupCandidate.IsSelected))
            UpdateSelectionCounter();
    }

    private void UpdateSelectionCounter()
    {
        var selected = _candidates.Where(c => c.IsSelected).ToList();
        _selectionStatusText.Text = $"已勾選 {selected.Count} 個項目（預計瘦身 {MapCleanupCandidate.FormatBytes(selected.Sum(c => c.FileSizeBytes))}）";
        _executeButton.IsEnabled = !_isBusy && selected.Count > 0;
    }

    private async void ExecuteCleanup_Click(object sender, RoutedEventArgs e)
    {
        if (_isBusy) return;
        var selected = _candidates.Where(c => c.IsSelected).ToList();
        if (selected.Count == 0) return;

        bool quarantine = _quarantineRadio.IsChecked == true;
        long bytes = selected.Sum(c => c.FileSizeBytes);
        string modeDesc = quarantine
            ? "移至 Backups\\CleanedMaps 隔離區（保留目錄結構，隨時可還原）"
            : "直接從硬碟永久刪除（無法復原）";

        if (!WC3.SharedUI.ConfirmationDialog.Ask(this, "確認執行地圖空間瘦身",
                $"即將處理 {selected.Count} 個檔案（約 {MapCleanupCandidate.FormatBytes(bytes)}）。\n處理方式：{modeDesc}\n\n確定要繼續嗎？",
                quarantine ? "移至隔離區" : "永久刪除", "取消"))
            return;

        try
        {
            SetBusy(true);
            var result = await Task.Run(() => MapCleanerService.ExecuteCleanupBatch(selected, _basePath, moveToBackupQuarantine: quarantine));
            if (result.ProcessedCount > 0) DidCleanupAny = true;

            SetBusy(false);
            if (_isClosed) return;
            await ScanAsync();
            if (_isClosed) return;

            string extra = !string.IsNullOrEmpty(result.BackupDir) ? $"\n\n隔離備份位置：\n{result.BackupDir}" : string.Empty;
            if (result.Failures.Count == 0)
            {
                WC3.SharedUI.AppDialog.Show(this,
                    $"已完成清理 {result.ProcessedCount} 個檔案，共整理出 {MapCleanupCandidate.FormatBytes(result.FreedBytes)}！{extra}",
                    "地圖空間瘦身完成", MessageBoxButton.OK, MessageBoxImage.Information);
            }
            else
            {
                string failPreview = string.Join("\n", result.Failures.Take(8).Select(f => $"• {f.FileName}：{f.ErrorMessage}"));
                if (result.Failures.Count > 8) failPreview += $"\n…其餘 {result.Failures.Count - 8} 個略";
                string summary = result.ProcessedCount > 0
                    ? $"已成功清理 {result.ProcessedCount} 個檔案（整理出 {MapCleanupCandidate.FormatBytes(result.FreedBytes)}），但有 {result.Failures.Count} 個檔案因被佔用或權限不足而略過：{extra}\n\n略過清單：\n{failPreview}"
                    : $"無法清理選取的 {result.Failures.Count} 個檔案（可能正被魔獸或其他程式鎖定）：\n\n{failPreview}";
                WC3.SharedUI.AppDialog.Show(this, summary, "地圖空間瘦身部分完成", MessageBoxButton.OK, MessageBoxImage.Warning);
            }
        }
        catch (Exception ex)
        {
            SetBusy(false);
            if (!_isClosed)
            {
                WC3.SharedUI.AppDialog.Show(this, $"執行清理時發生錯誤：\n{ex.Message}", "地圖空間瘦身", MessageBoxButton.OK, MessageBoxImage.Error);
                UpdateSelectionCounter();
            }
        }
    }

    private void OpenQuarantineFolder_Click(object sender, RoutedEventArgs e) =>
        CatalogUiHelpers.OpenOrCreateFolder(Path.Combine(_basePath, "Backups", "CleanedMaps"), null, "開啟隔離區資料夾", allowCloudAncestors: true, useErrorHandler: true);
}
