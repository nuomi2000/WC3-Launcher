using System;
using System.Collections.Generic;
using System.Collections.ObjectModel;
using System.ComponentModel;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media.Imaging;
using war3launcherWPF.Services;
using war3launcherWPF.ViewModels;

namespace war3launcherWPF;

public partial class ScreenshotManagerPage : UserControl, IDisposable
{
    private const int MaxPreviewCacheEntries = 24;
    private static readonly Dictionary<string, string> SortHeaderMap = new()
    {
        ["格式"] = "FormatBadge",
        ["檔案名稱"] = "FileName",
        ["檔案大小"] = "FileSizeBytes",
        ["拍攝／修改時間"] = "LastWriteTime"
    };

    private readonly List<ScreenshotItemInfo> _allItems = new();
    private readonly ObservableCollection<ScreenshotItemInfo> _filteredItems = new();
    private readonly Dictionary<string, BitmapSource> _previewCache = new(StringComparer.OrdinalIgnoreCase);
    private readonly LinkedList<string> _previewLru = new();
    private readonly ListViewSortController _sorter;
    private CancellationTokenSource? _previewCts;
    private bool _hasLoadedOnce;
    private bool _isBusy;
    private bool _isActionBusy;

    public string? BasePathOverride { get; set; }
    public event Action? AutoConvertPreferenceChanged;
    internal int PreviewCacheCount => _previewCache.Count;

    public ScreenshotManagerPage()
    {
        InitializeComponent();
        shotListView.ItemsSource = _filteredItems;
        _sorter = new ListViewSortController(shotListView, SortHeaderMap, (_, _) => ApplyFilter(), "LastWriteTime", ListSortDirection.Descending);
    }

    private string ResolveBasePath() =>
        !string.IsNullOrWhiteSpace(BasePathOverride) ? BasePathOverride : CatalogUiHelpers.ResolveBasePath(this);

    private async void Page_Loaded(object sender, RoutedEventArgs e)
    {
        if (_hasLoadedOnce) return;
        _hasLoadedOnce = true;
        await RefreshScreenshotsAsync();
    }

    public async Task RefreshScreenshotsAsync()
    {
        if (_isBusy) return;
        _isBusy = true;
        shotStatusText.Text = "正在讀取 Screenshots 截圖清單…";
        try
        {
            string basePath = ResolveBasePath();
            var list = await Task.Run(() => ScreenshotService.ListScreenshots(basePath));
            _allItems.Clear();
            _allItems.AddRange(list);
            ApplyFilter();
        }
        catch (Exception ex) { shotStatusText.Text = $"讀取截圖失敗：{ex.Message}"; }
        finally { _isBusy = false; }
    }

    private void ApplyFilter()
    {
        int fmtIdx = shotFormatFilterBox?.SelectedIndex ?? 0;
        string q = shotSearchBox?.Text?.Trim() ?? string.Empty;
        string? prevPath = (shotListView.SelectedItem as ScreenshotItemInfo)?.FilePath;

        IEnumerable<ScreenshotItemInfo> seq = _allItems.Where(item =>
            (fmtIdx switch
            {
                1 => item.IsTga,
                2 => item.Extension.Equals(".png", StringComparison.OrdinalIgnoreCase),
                _ => true
            }) && (q.Length == 0 || item.FileName.Contains(q, StringComparison.OrdinalIgnoreCase)));

        bool asc = _sorter.Direction == ListSortDirection.Ascending;
        seq = _sorter.CurrentKey switch
        {
            "FormatBadge" => CatalogUiHelpers.OrderByDirection(seq, x => x.FormatBadge, asc).ThenBy(x => x.FileName, StringComparer.OrdinalIgnoreCase),
            "FileName" => CatalogUiHelpers.OrderByDirection(seq, x => x.FileName, asc, StringComparer.OrdinalIgnoreCase),
            "FileSizeBytes" => CatalogUiHelpers.OrderByDirection(seq, x => x.FileSizeBytes, asc),
            _ => CatalogUiHelpers.OrderByDirection(seq, x => x.LastWriteTime, asc)
        };

        _filteredItems.Clear();
        foreach (var item in seq) _filteredItems.Add(item);

        if (prevPath != null)
            shotListView.SelectedItem = _filteredItems.FirstOrDefault(x => string.Equals(x.FilePath, prevPath, StringComparison.OrdinalIgnoreCase));

        int tgaCount = _allItems.Count(x => x.IsTga);
        int pngCount = _allItems.Count(x => x.Extension.Equals(".png", StringComparison.OrdinalIgnoreCase));
        shotCountText.Text = _filteredItems.Count == _allItems.Count
            ? $"共 {_allItems.Count} 張（TGA {tgaCount} / PNG {pngCount}）"
            : $"顯示 {_filteredItems.Count} / {_allItems.Count} 張";
        shotStatusText.Text = _allItems.Count == 0
            ? "目前 Screenshots 資料夾尚無截圖（遊戲中按 PrintScreen 即可拍攝）。"
            : "就緒（雙擊列表項目即可複製影像至剪貼簿）";
    }

    private void ShowDecodedPreview(BitmapSource bmp)
    {
        shotPreviewImage.Source = bmp;
        shotPreviewImage.Visibility = Visibility.Visible;
        shotPreviewPlaceholderText.Visibility = Visibility.Collapsed;
        shotDetailDimText.Text = $"預覽尺寸：{bmp.PixelWidth} × {bmp.PixelHeight}";
    }

    private async void ShotList_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        _previewCts?.Cancel();
        _previewCts?.Dispose();
        _previewCts = null;
        UpdateActionButtonsState();

        if (shotListView.SelectedItem is not ScreenshotItemInfo item)
        {
            ResetPreview();
            return;
        }

        shotDetailTitleText.Text = item.FileName;
        shotDetailSizeText.Text = item.FileSizeText;
        shotDetailFormatText.Text = item.FormatBadge;
        shotDetailTimeText.Text = item.LastWriteText;
        shotDetailPathText.Text = item.FilePath;

        string cacheKey = $"{item.FilePath}|{item.FileSizeBytes}|{item.LastWriteTime.Ticks}";
        if (TryGetCachedPreview(cacheKey, out var cachedBmp) && cachedBmp != null)
        {
            ShowDecodedPreview(cachedBmp);
            return;
        }

        shotDetailDimText.Text = "正在解碼影像…";
        shotPreviewImage.Source = null;
        shotPreviewImage.Visibility = Visibility.Collapsed;
        shotPreviewPlaceholderText.Text = "正在解碼影像…";
        shotPreviewPlaceholderText.Visibility = Visibility.Visible;

        var cts = new CancellationTokenSource();
        _previewCts = cts;
        CancellationToken token = cts.Token;
        string targetPath = item.FilePath;

        try
        {
            BitmapSource? bmp = await Task.Run(() => token.IsCancellationRequested ? null : ScreenshotService.DecodeImage(targetPath, maxPixelDimension: 960));
            if (token.IsCancellationRequested || !ReferenceEquals(_previewCts, cts) || (shotListView.SelectedItem as ScreenshotItemInfo)?.FilePath != targetPath)
                return;

            if (bmp != null)
            {
                StoreCachedPreview(cacheKey, bmp);
                ShowDecodedPreview(bmp);
            }
            else
            {
                shotPreviewPlaceholderText.Text = "無法解碼此截圖檔案";
                shotDetailDimText.Text = "解析度：無法讀取";
            }
        }
        catch (Exception ex)
        {
            if (!token.IsCancellationRequested)
            {
                shotPreviewPlaceholderText.Text = $"解碼失敗：{ex.Message}";
                shotDetailDimText.Text = "解析度：解碼錯誤";
            }
        }
    }

    private void ResetPreview()
    {
        shotPreviewImage.Source = null;
        shotPreviewImage.Visibility = Visibility.Collapsed;
        shotPreviewPlaceholderText.Text = "選取左側截圖以檢視預覽";
        shotPreviewPlaceholderText.Visibility = Visibility.Visible;
        shotDetailTitleText.Text = "尚未選取截圖";
        shotDetailDimText.Text = "解析度：—";
        shotDetailSizeText.Text = shotDetailFormatText.Text = shotDetailTimeText.Text = shotDetailPathText.Text = "—";
    }

    private async void Refresh_Click(object sender, RoutedEventArgs e) => await RefreshScreenshotsAsync();
    private void Filter_Changed(object sender, SelectionChangedEventArgs e) { if (IsLoaded) ApplyFilter(); }
    private void Search_TextChanged(object sender, TextChangedEventArgs e) { if (IsLoaded) ApplyFilter(); }

    private void ShotList_DoubleClick(object sender, System.Windows.Input.MouseButtonEventArgs e)
    {
        if (e.OriginalSource is DependencyObject element && CatalogUiHelpers.FindListViewItem(element) && shotListView.SelectedItem is ScreenshotItemInfo)
            CopyClipboard_Click(sender, e);
    }

    private void UpdateActionButtonsState()
    {
        var item = !_isActionBusy ? shotListView.SelectedItem as ScreenshotItemInfo : null;
        bool hasItem = item != null;
        bool isTga = item?.IsTga == true;
        CatalogUiHelpers.SetEnabledAll(hasItem, copyShotClipboardButton, deleteShotButton, copyShotMenuItem, revealShotMenuItem, deleteShotMenuItem);
        CatalogUiHelpers.SetEnabledAll(isTga, convertSelectedPngButton, convertShotPngMenuItem);
    }

    private async Task RunSelectedActionAsync(string errorPrefix, string errorTitle, Func<ScreenshotItemInfo, Task> action)
    {
        if (_isActionBusy || shotListView.SelectedItem is not ScreenshotItemInfo item || !File.Exists(item.FilePath))
            return;
        _isActionBusy = true;
        UpdateActionButtonsState();
        try { await action(item); }
        catch (Exception ex)
        {
            WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), $"{errorPrefix}：{ex.Message}", errorTitle, MessageBoxButton.OK, MessageBoxImage.Error);
        }
        finally
        {
            _isActionBusy = false;
            UpdateActionButtonsState();
        }
    }

    private async void CopyClipboard_Click(object sender, RoutedEventArgs e) =>
        await RunSelectedActionAsync("複製至剪貼簿失敗", "複製截圖", async item =>
        {
            BitmapSource? full = await Task.Run(() => ScreenshotService.DecodeImage(item.FilePath));
            if (full == null)
            {
                WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), "無法解碼選取的截圖影像。", "複製截圖", MessageBoxButton.OK, MessageBoxImage.Warning);
                return;
            }
            Clipboard.SetImage(full);
            shotStatusText.Text = $"已將「{item.FileName}」({full.PixelWidth}×{full.PixelHeight}) 複製至剪貼簿！";
        });

    private async void ConvertSelected_Click(object sender, RoutedEventArgs e)
    {
        if (_isActionBusy || shotListView.SelectedItem is not ScreenshotItemInfo item || !File.Exists(item.FilePath))
            return;
        if (!item.IsTga)
        {
            WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), $"此截圖已經是 {item.FormatBadge} 格式，無須再轉存為 .png。", "轉存 PNG", MessageBoxButton.OK, MessageBoxImage.Information);
            return;
        }
        await RunSelectedActionAsync("轉檔失敗", "轉存 PNG", async selected =>
        {
            string pngPath = await Task.Run(() => ScreenshotService.ConvertTgaToPng(selected.FilePath, overwriteExisting: true, deleteOriginalTga: false));
            await RefreshScreenshotsAsync();
            shotStatusText.Text = $"已轉存 PNG：{Path.GetFileName(pngPath)}";
        });
    }

    private async void BatchConvert_Click(object sender, RoutedEventArgs e)
    {
        if (_isBusy) return;
        _isBusy = true;
        string basePath = ResolveBasePath();
        convertAllTgaButton.IsEnabled = false;
        shotStatusText.Text = "正在批次將 TGA 截圖轉存為 PNG…";
        bool convertedOk = false;
        int converted = 0, skipped = 0, failed = 0;
        try
        {
            (converted, skipped, failed) = await Task.Run(() =>
                ScreenshotService.BatchConvertAllTgaToPng(basePath, overwriteExisting: false, deleteOriginalTga: false));
            convertedOk = true;
        }
        catch (Exception ex)
        {
            WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), $"批次轉檔發生錯誤：{ex.Message}", "批次轉檔 PNG", MessageBoxButton.OK, MessageBoxImage.Error);
        }
        finally
        {
            _isBusy = false;
            convertAllTgaButton.IsEnabled = true;
        }
        if (convertedOk)
        {
            await RefreshScreenshotsAsync();
            shotStatusText.Text = $"批次轉檔完成：新增 {converted} 張 PNG（略過既有 {skipped} 張" + (failed > 0 ? $"，失敗 {failed} 張" : "") + "）。";
        }
    }

    private void OpenFolder_Click(object sender, RoutedEventArgs e)
    {
        if (DataContext is MainViewModel vm) { vm.OpenScreenshotsFolder(); return; }
        CatalogUiHelpers.OpenOrCreateFolder(ScreenshotService.GetScreenshotsDirectory(ResolveBasePath()), Window.GetWindow(this), "開啟截圖資料夾");
    }

    private void RevealSelected_Click(object sender, RoutedEventArgs e) =>
        CatalogUiHelpers.TryRevealFile((shotListView.SelectedItem as ScreenshotItemInfo)?.FilePath, Window.GetWindow(this), "顯示檔案位置");

    private async void DeleteSelected_Click(object sender, RoutedEventArgs e)
    {
        if (_isActionBusy || shotListView.SelectedItem is not ScreenshotItemInfo item || !File.Exists(item.FilePath))
            return;
        if (!WC3.SharedUI.ConfirmationDialog.Ask(Window.GetWindow(this), "刪除截圖", $"確定要永久刪除截圖「{item.FileName}」嗎？", "刪除", "取消"))
            return;
        await RunSelectedActionAsync("刪除失敗", "刪除截圖", async selected =>
        {
            ScreenshotService.DeleteScreenshotFile(selected.FilePath);
            await RefreshScreenshotsAsync();
            shotStatusText.Text = $"已刪除：{selected.FileName}";
        });
    }

    private async Task SaveAutoToggleAsync(bool toggledConvert)
    {
        if (DataContext is not MainViewModel vm || vm.IsLoading)
        {
            if (toggledConvert) AutoConvertPreferenceChanged?.Invoke();
            return;
        }
        bool prevConvert = toggledConvert ? !vm.AutoConvertScreenshotsToPng : vm.AutoConvertScreenshotsToPng;
        bool prevCopy = toggledConvert ? vm.AutoCopyScreenshotsToClipboard : !vm.AutoCopyScreenshotsToClipboard;
        bool nextConvert = toggledConvert ? vm.AutoConvertScreenshotsToPng : (vm.AutoCopyScreenshotsToClipboard || prevConvert);
        bool nextCopy = toggledConvert ? (nextConvert && prevCopy) : vm.AutoCopyScreenshotsToClipboard;

        vm.AutoConvertScreenshotsToPng = nextConvert;
        vm.AutoCopyScreenshotsToClipboard = nextCopy;
        CatalogUiHelpers.SetEnabledAll(false, autoConvertShotsBox, autoCopyShotsClipboardBox);
        try
        {
            await vm.SaveStandalonePreferenceAsync(cfg =>
            {
                cfg.AutoConvertScreenshotsToPng = nextConvert;
                cfg.AutoCopyScreenshotsToClipboard = nextCopy;
            });
            if (toggledConvert || nextConvert != prevConvert)
                AutoConvertPreferenceChanged?.Invoke();
            shotStatusText.Text = toggledConvert
                ? (nextConvert
                    ? "已開啟「新截圖自動轉存 PNG」並保存設定。"
                    : (prevCopy ? "已關閉「新截圖自動轉存 PNG」並同步關閉「自動複製至剪貼簿」。" : "已關閉「新截圖自動轉存 PNG」並保存設定。"))
                : (nextCopy ? "已開啟「新截圖轉存後自動複製至剪貼簿」並保存設定。" : "已關閉「自動複製截圖至剪貼簿」並保存設定。");
        }
        catch (Exception ex)
        {
            vm.AutoConvertScreenshotsToPng = prevConvert;
            vm.AutoCopyScreenshotsToClipboard = prevCopy;
            if (toggledConvert || nextConvert != prevConvert)
                AutoConvertPreferenceChanged?.Invoke();
            shotStatusText.Text = $"{(toggledConvert ? "無法保存自動轉檔設定" : "無法保存剪貼簿設定")}：{ex.Message}";
        }
        finally { CatalogUiHelpers.SetEnabledAll(true, autoConvertShotsBox, autoCopyShotsClipboardBox); }
    }

    private async void AutoConvertShotsBox_Click(object sender, RoutedEventArgs e) => await SaveAutoToggleAsync(toggledConvert: true);
    private async void AutoCopyShotsClipboardBox_Click(object sender, RoutedEventArgs e) => await SaveAutoToggleAsync(toggledConvert: false);

    public void Dispose()
    {
        _previewCts?.Cancel();
        _previewCts?.Dispose();
        _previewCts = null;
        _previewCache.Clear();
        _previewLru.Clear();
    }

    private bool TryGetCachedPreview(string key, out BitmapSource? bmp)
    {
        if (_previewCache.TryGetValue(key, out bmp))
        {
            _previewLru.Remove(key);
            _previewLru.AddFirst(key);
            return true;
        }
        return false;
    }

    private void StoreCachedPreview(string key, BitmapSource bmp)
    {
        if (_previewCache.ContainsKey(key)) _previewLru.Remove(key);
        _previewCache[key] = bmp;
        _previewLru.AddFirst(key);
        while (_previewLru.Count > MaxPreviewCacheEntries && _previewLru.Last != null)
        {
            string oldest = _previewLru.Last.Value;
            _previewLru.RemoveLast();
            _previewCache.Remove(oldest);
        }
    }
}
