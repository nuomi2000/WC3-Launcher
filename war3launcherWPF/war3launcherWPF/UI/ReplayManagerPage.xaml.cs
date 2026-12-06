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
using war3launcherWPF.Utils;
using war3launcherWPF.ViewModels;

namespace war3launcherWPF;

public sealed class ReplayListItem
{
    public required ReplaySummaryInfo Summary { get; init; }
    public string FileName => Summary.FileName;
    public string CleanMapName => WarcraftColorText.StripCodes(Summary.MapName);
    public string VersionText => Summary.VersionText;
    public string DurationText => Summary.DurationText;
    public string PlayersSummary => Summary.PlayersSummary;
    public string LastWriteText => Summary.LastWriteTime.ToString("yyyy/MM/dd HH:mm");
}

public partial class ReplayManagerPage : UserControl
{
    private static readonly Dictionary<string, string> SortHeaderMap = new()
    {
        ["檔案名稱"] = "FileName",
        ["地圖名稱"] = "CleanMapName",
        ["版本"] = "VersionText",
        ["時長"] = "DurationMs",
        ["玩家陣容"] = "PlayersSummary",
        ["修改時間"] = "LastWriteTime"
    };

    private static readonly SolidColorBrush[] ChartBrushes =
    [
        CatalogUiHelpers.FreezeRgb(0x4C, 0xC9, 0xF0), CatalogUiHelpers.FreezeRgb(0xFF, 0xD1, 0x66),
        CatalogUiHelpers.FreezeRgb(0x06, 0xD6, 0xA0), CatalogUiHelpers.FreezeRgb(0xF7, 0x7F, 0x00)
    ];
    private static readonly SolidColorBrush GridLineBrush = CatalogUiHelpers.FreezeBrush(Color.FromArgb(40, 255, 255, 255));
    private static readonly SolidColorBrush RoomTextBrush = CatalogUiHelpers.FreezeRgb(0xAE, 0xBB, 0xD0);
    private static readonly SolidColorBrush ChatDefaultBrush = CatalogUiHelpers.FreezeRgb(0xD8, 0xE1, 0xEE);
    private static readonly SolidColorBrush MapOkBrush = CatalogUiHelpers.FreezeRgb(0x1E, 0x7E, 0x34);
    private static readonly SolidColorBrush MapWarnBrush = CatalogUiHelpers.FreezeRgb(0x9A, 0x56, 0x00);
    private static readonly SolidColorBrush MapMissingBrush = CatalogUiHelpers.FreezeRgb(0xB4, 0x23, 0x18);

    private readonly List<ReplayListItem> _allReplays = new();
    private readonly ObservableCollection<ReplayListItem> _filteredReplays = new();
    private readonly ListViewSortController _sorter;
    private bool _isScanning, _isBatchRenaming, _isExporting, _isLaunchingReplay, _isStagingMap, _hasLoadedOnce;
    private ReplaySummaryInfo? _currentFullReplay;

    public string? BasePathOverride { get; set; }
    public event Action<string>? PlayReplayRequested;

    public ReplayManagerPage()
    {
        InitializeComponent();
        replayListView.ItemsSource = _filteredReplays;
        _sorter = new ListViewSortController(replayListView, SortHeaderMap, (_, _) => ApplyFilterAndSort(), "LastWriteTime", ListSortDirection.Descending);
    }

    private string ResolveBasePath() =>
        !string.IsNullOrWhiteSpace(BasePathOverride) ? BasePathOverride : CatalogUiHelpers.ResolveBasePath(this);

    private async void Page_Loaded(object sender, RoutedEventArgs e)
    {
        if (_hasLoadedOnce) return;
        _hasLoadedOnce = true;
        await RefreshReplaysAsync();
    }

    public async Task RefreshReplaysAsync()
    {
        if (_isScanning) return;
        _isScanning = true;
        replayPageStatusText.Text = "正在掃描並解析錄像檔案…";
        try
        {
            string replayRoot = Path.Combine(ResolveBasePath(), "Replay");
            var items = await Task.Run(() => ScanReplayDirectory(replayRoot));
            _allReplays.Clear();
            _allReplays.AddRange(items);
            ApplyFilterAndSort();
        }
        catch (Exception ex) { replayPageStatusText.Text = $"讀取錄像失敗：{ex.Message}"; }
        finally { _isScanning = false; }
    }

    internal static List<ReplayListItem> ScanReplayDirectory(string replayRoot)
    {
        var list = new List<ReplayListItem>();
        if (string.IsNullOrWhiteSpace(replayRoot) || !Directory.Exists(replayRoot)) return list;

        MapArchiveEditor.RejectExportLinks(replayRoot, allowCloudAncestors: true);
        var opts = new EnumerationOptions { RecurseSubdirectories = true, AttributesToSkip = FileAttributes.ReparsePoint, IgnoreInaccessible = true };
        var replayFiles = new DirectoryInfo(replayRoot).EnumerateFiles("*", opts)
            .Where(fi => fi.Extension.Equals(".w3g", StringComparison.OrdinalIgnoreCase) ||
                         fi.Extension.Equals(".nwg", StringComparison.OrdinalIgnoreCase))
            .ToList();

        static ReplayListItem LoadOne(FileInfo fi)
        {
            if (ReplayMetadataCacheStore.TryGet(fi, out var cached) && cached != null)
                return new ReplayListItem { Summary = cached };
            var fresh = ReplayParser.TryParse(fi.FullName, includeChat: false);
            if (fresh != null)
            {
                ReplayMetadataCacheStore.Put(fi, fresh);
                return new ReplayListItem { Summary = fresh };
            }
            bool isNwg = fi.Extension.Equals(".nwg", StringComparison.OrdinalIgnoreCase);
            return new ReplayListItem
            {
                Summary = new ReplaySummaryInfo
                {
                    FilePath = fi.FullName,
                    FileName = fi.Name,
                    IsNwg = isNwg,
                    FormatTag = isNwg ? "NWG" : "W3G",
                    IsArchived = fi.FullName.Contains(@"\WHReplay\", StringComparison.OrdinalIgnoreCase) ||
                                 fi.FullName.Contains("/WHReplay/", StringComparison.OrdinalIgnoreCase),
                    FileSizeBytes = fi.Length,
                    LastWriteTime = fi.LastWriteTime,
                    MapName = Path.GetFileNameWithoutExtension(fi.Name)
                }
            };
        }

        if (replayFiles.Count >= 4)
        {
            var items = new ReplayListItem[replayFiles.Count];
            Parallel.For(0, replayFiles.Count, i => items[i] = LoadOne(replayFiles[i]));
            list.AddRange(items);
        }
        else
        {
            foreach (var fi in replayFiles) list.Add(LoadOne(fi));
        }

        ReplayMetadataCacheStore.FlushIfDirty();
        return list;
    }

    private void ApplyFilterAndSort()
    {
        int filterIdx = replayFilterBox?.SelectedIndex ?? 0;
        string query = replaySearchBox?.Text?.Trim() ?? string.Empty;
        IEnumerable<ReplayListItem> seq = _allReplays.Where(item =>
            (filterIdx switch
            {
                1 => item.Summary.IsArchived,
                2 => item.FileName.StartsWith("LastReplay.", StringComparison.OrdinalIgnoreCase),
                3 => item.Summary.IsNwg,
                _ => true
            }) &&
            (query.Length == 0 ||
             item.FileName.Contains(query, StringComparison.OrdinalIgnoreCase) ||
             item.CleanMapName.Contains(query, StringComparison.OrdinalIgnoreCase) ||
             item.Summary.RoomName.Contains(query, StringComparison.OrdinalIgnoreCase) ||
             item.PlayersSummary.Contains(query, StringComparison.OrdinalIgnoreCase) ||
             item.VersionText.Contains(query, StringComparison.OrdinalIgnoreCase)));

        bool asc = _sorter.Direction == ListSortDirection.Ascending;
        seq = _sorter.CurrentKey switch
        {
            "FileName" => CatalogUiHelpers.OrderByDirection(seq, x => x.FileName, asc),
            "CleanMapName" => CatalogUiHelpers.OrderByDirection(seq, x => x.CleanMapName, asc),
            "VersionText" => CatalogUiHelpers.OrderByDirection(seq, x => x.VersionText, asc),
            "DurationMs" => CatalogUiHelpers.OrderByDirection(seq, x => x.Summary.DurationMs, asc),
            "PlayersSummary" => CatalogUiHelpers.OrderByDirection(seq, x => x.PlayersSummary, asc),
            _ => CatalogUiHelpers.OrderByDirection(seq, x => x.Summary.LastWriteTime, asc)
        };

        string? prevPath = (replayListView.SelectedItem as ReplayListItem)?.Summary.FilePath;
        _filteredReplays.Clear();
        foreach (var item in seq) _filteredReplays.Add(item);
        if (prevPath != null)
            replayListView.SelectedItem = _filteredReplays.FirstOrDefault(r => string.Equals(r.Summary.FilePath, prevPath, StringComparison.OrdinalIgnoreCase));

        replayCountText.Text = _filteredReplays.Count == _allReplays.Count
            ? $"共 {_allReplays.Count} 個錄像"
            : $"顯示 {_filteredReplays.Count} / {_allReplays.Count} 個錄像";
        replayPageStatusText.Text = _allReplays.Count == 0
            ? "目前 Replay 資料夾尚無錄像檔案。"
            : "就緒（雙擊列表項目即可啟動魔獸觀看重播）";
    }

    private async void ReplayList_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        try
        {
            if (replayListView.SelectedItem is not ReplayListItem selected)
            {
                CatalogUiHelpers.SetEnabledAll(false, playSelectedReplayButton, exportW3gButton, exportW3gMenuItem, renameReplayButton, deleteReplayButton, copyBattleReportButton);
                ResetDetailsPanel();
                return;
            }

            _currentFullReplay = null;
            playSelectedReplayButton.IsEnabled = !_isLaunchingReplay;
            bool canExportW3g = !_isExporting && (selected.Summary.IsNwg || selected.Summary.HeaderOffset > 0);
            CatalogUiHelpers.SetEnabledAll(canExportW3g, exportW3gButton, exportW3gMenuItem);
            CatalogUiHelpers.SetEnabledAll(true, renameReplayButton, deleteReplayButton);
            if (copyBattleReportButton != null) copyBattleReportButton.IsEnabled = false;
            if (stageReplayMapButton != null) stageReplayMapButton.Visibility = Visibility.Collapsed;

            string targetPath = selected.Summary.FilePath;
            string basePath = ResolveBasePath();
            var (fullParsed, mapCheck) = await Task.Run(() =>
            {
                var parsed = ReplayParser.TryParse(targetPath, includeChat: true) ?? selected.Summary;
                var avail = string.IsNullOrWhiteSpace(parsed.MapPath) ? null : ReplayAdvancedService.CheckMapAvailability(basePath, parsed.MapPath);
                return (parsed, avail);
            });
            if ((replayListView.SelectedItem as ReplayListItem)?.Summary.FilePath != targetPath) return;

            _currentFullReplay = fullParsed;
            if (copyBattleReportButton != null) copyBattleReportButton.IsEnabled = true;
            WarcraftColorText.PopulateInlines(detailMapTitleText, string.IsNullOrWhiteSpace(fullParsed.MapName) ? fullParsed.FileName : fullParsed.MapName, Brushes.WhiteSmoke);
            WarcraftColorText.PopulateInlines(detailRoomText, "房間：" + (string.IsNullOrWhiteSpace(fullParsed.RoomName) ? "單人／本地建房" : fullParsed.RoomName), RoomTextBrush);

            detailVersionText.Text = fullParsed.VersionText;
            detailDurationText.Text = fullParsed.DurationText;
            detailMapPathText.Text = string.IsNullOrWhiteSpace(fullParsed.MapPath) ? "—" : fullParsed.MapPath;
            if (detailOutcomeText != null) detailOutcomeText.Text = fullParsed.OutcomeSummary;
            ApplyMapAvailabilityUi(mapCheck);
            detailPlayersList.ItemsSource = fullParsed.Players;
            RenderApmCurveChart(fullParsed);
            RenderFilteredChat();
        }
        catch (Exception ex) { replayPageStatusText.Text = $"讀取錄像詳情失敗：{ex.Message}"; }
    }

    private void ResetDetailsPanel()
    {
        _currentFullReplay = null;
        detailMapTitleText.Inlines.Clear();
        detailMapTitleText.Text = "尚未選取錄像";
        detailRoomText.Inlines.Clear();
        detailRoomText.Text = "房間：—";
        detailVersionText.Text = detailDurationText.Text = detailMapPathText.Text = "—";
        if (detailOutcomeText != null) detailOutcomeText.Text = "—";
        if (detailMapStatusText != null) { detailMapStatusText.Text = string.Empty; detailMapStatusText.Visibility = Visibility.Collapsed; }
        if (stageReplayMapButton != null) stageReplayMapButton.Visibility = Visibility.Collapsed;
        if (apmChartBorder != null) apmChartBorder.Visibility = Visibility.Collapsed;
        apmChartCanvas?.Children.Clear();
        apmLegendPanel?.Children.Clear();
        detailPlayersList.ItemsSource = null;
        detailChatText.Inlines.Clear();
        detailChatText.Text = "（無聊天紀錄）";
    }

    private void RenderApmCurveChart(ReplaySummaryInfo summary)
    {
        if (apmChartBorder == null || apmChartCanvas == null || apmLegendPanel == null) return;
        apmChartCanvas.Children.Clear();
        apmLegendPanel.Children.Clear();

        var active = summary.Players.Where(p => p.MinuteApms.Count > 0 && p.ActionCount > 0).OrderByDescending(p => p.Apm).Take(4).ToList();
        if (active.Count == 0) { apmChartBorder.Visibility = Visibility.Collapsed; return; }

        int maxMinutes = active.Max(p => p.MinuteApms.Count);
        int maxApm = Math.Max(50, active.Max(p => p.PeakApm));
        if (apmPeakLabel != null) apmPeakLabel.Text = $"峰值 {active.Max(p => p.PeakApm)} APM · {maxMinutes}m";

        double w = apmChartCanvas.ActualWidth > 10 ? apmChartCanvas.ActualWidth : 236.0;
        double h = apmChartCanvas.Height > 0 ? apmChartCanvas.Height : 72.0;

        for (int g = 1; g <= 2; g++)
        {
            double gy = h * g / 3.0;
            apmChartCanvas.Children.Add(new System.Windows.Shapes.Line
            {
                X1 = 0, Y1 = gy, X2 = w, Y2 = gy,
                Stroke = GridLineBrush,
                StrokeThickness = 1
            });
        }

        for (int idx = 0; idx < active.Count; idx++)
        {
            var p = active[idx];
            var strokeBrush = ChartBrushes[idx % ChartBrushes.Length];
            var poly = new System.Windows.Shapes.Polyline { Stroke = strokeBrush, StrokeThickness = 1.8, StrokeLineJoin = PenLineJoin.Round };

            int count = p.MinuteApms.Count;
            for (int m = 0; m < count; m++)
            {
                double x = maxMinutes <= 1 ? w / 2.0 : (w - 6.0) * m / (maxMinutes - 1) + 3.0;
                double ratio = Math.Clamp((double)p.MinuteApms[m] / maxApm, 0.0, 1.0);
                poly.Points.Add(new Point(x, (h - 6.0) * (1.0 - ratio) + 3.0));
            }
            if (count == 1)
            {
                double y = poly.Points[0].Y;
                poly.Points.Clear();
                poly.Points.Add(new Point(3.0, y));
                poly.Points.Add(new Point(maxMinutes <= 1 ? w - 3.0 : Math.Min(w - 3.0, 10.0), y));
                if (maxMinutes > 1)
                {
                    var dot = new System.Windows.Shapes.Ellipse { Width = 5, Height = 5, Fill = strokeBrush };
                    Canvas.SetLeft(dot, 1.0);
                    Canvas.SetTop(dot, y - 2.5);
                    apmChartCanvas.Children.Add(dot);
                }
            }
            apmChartCanvas.Children.Add(poly);
            apmLegendPanel.Children.Add(new TextBlock
            {
                Text = $"● {WarcraftColorText.StripCodes(p.Name)} ({p.Apm})",
                Foreground = strokeBrush,
                FontSize = 10,
                FontWeight = FontWeights.SemiBold,
                Margin = new Thickness(0, 0, 8, 2)
            });
        }
        apmChartBorder.Visibility = Visibility.Visible;
    }

    private void CopyBattleReport_Click(object sender, RoutedEventArgs e)
    {
        if (_currentFullReplay == null) return;
        try
        {
            Clipboard.SetText(_currentFullReplay.FormatBattleReportMarkdown());
            replayPageStatusText.Text = $"已複製「{_currentFullReplay.FileName}」Markdown 對戰戰報至剪貼簿！";
        }
        catch (Exception ex) { ErrorHandler.HandleException(ex, "複製對戰戰報"); }
    }

    private void ApplyMapAvailabilityUi(ReplayMapAvailability? check)
    {
        if (detailMapStatusText == null || stageReplayMapButton == null) return;
        if (check == null)
        {
            detailMapStatusText.Visibility = stageReplayMapButton.Visibility = Visibility.Collapsed;
            return;
        }
        detailMapStatusText.Text = check.StatusBadgeText;
        detailMapStatusText.Foreground = check.Status switch
        {
            ReplayMapStatusKind.PresentExact => MapOkBrush,
            ReplayMapStatusKind.FoundElsewhereInMaps => MapWarnBrush,
            ReplayMapStatusKind.MissingCompletely => MapMissingBrush,
            _ => TryFindResource("MutedBrush") as Brush ?? Brushes.DimGray
        };
        detailMapStatusText.Visibility = Visibility.Visible;
        stageReplayMapButton.Visibility = check.CanAutoStage ? Visibility.Visible : Visibility.Collapsed;
    }

    private void RenderFilteredChat()
    {
        if (detailChatText == null) return;
        if (_currentFullReplay == null || _currentFullReplay.ChatLog.Count == 0)
        {
            detailChatText.Inlines.Clear();
            detailChatText.Text = _currentFullReplay == null ? "（無聊天紀錄）" : "（此場次無聊天紀錄）";
            return;
        }
        var filtered = ReplayAdvancedService.FilterChatMessages(_currentFullReplay.ChatLog, chatSearchBox?.Text ?? string.Empty, chatCommandsOnlyBox?.IsChecked == true);
        if (filtered.Count == 0)
        {
            detailChatText.Inlines.Clear();
            detailChatText.Text = "（無符合目前篩選條件的聊天或指令）";
            return;
        }
        string chatJoined = string.Join("\n", filtered.Select(c => $"|cff8fa3bf[{c.Timestamp}][{c.Channel}]|r |cffffd166{c.Sender}:|r {c.Message}"));
        WarcraftColorText.PopulateInlines(detailChatText, chatJoined, ChatDefaultBrush);
    }

    private void ChatSearch_TextChanged(object sender, TextChangedEventArgs e) => ChatFilter_Changed(sender, e);
    private void ChatFilter_Changed(object sender, RoutedEventArgs e) { if (IsLoaded) RenderFilteredChat(); }
    private async void Refresh_Click(object sender, RoutedEventArgs e) => await RefreshReplaysAsync();
    private void Filter_Changed(object sender, SelectionChangedEventArgs e) { if (IsLoaded) ApplyFilterAndSort(); }
    private void Search_TextChanged(object sender, TextChangedEventArgs e) { if (IsLoaded) ApplyFilterAndSort(); }

    private void ApmChartCanvas_SizeChanged(object sender, SizeChangedEventArgs e)
    {
        if (_currentFullReplay != null && e.WidthChanged && apmChartCanvas.ActualWidth > 10)
            RenderApmCurveChart(_currentFullReplay);
    }

    private void ReplayList_DoubleClick(object sender, System.Windows.Input.MouseButtonEventArgs e)
    {
        if (e.OriginalSource is DependencyObject element && CatalogUiHelpers.FindListViewItem(element) && replayListView.SelectedItem is ReplayListItem)
            PlaySelected_Click(sender, e);
    }

    private async void PlaySelected_Click(object sender, RoutedEventArgs e)
    {
        if (_isLaunchingReplay) return;
        if (replayListView.SelectedItem is not ReplayListItem item || !File.Exists(item.Summary.FilePath))
        {
            WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), "請先選取有效的錄像檔案。", "播放錄像");
            return;
        }
        _isLaunchingReplay = true;
        if (playSelectedReplayButton != null) playSelectedReplayButton.IsEnabled = false;
        try
        {
            string basePath = ResolveBasePath();
            string? mapPath = _currentFullReplay?.MapPath ?? item.Summary.MapPath;
            var mapCheck = await Task.Run(() => ReplayAdvancedService.CheckMapAvailability(basePath, mapPath));
            if (mapCheck.CanAutoStage && WC3.SharedUI.ConfirmationDialog.Ask(Window.GetWindow(this), "補齊錄像對應地圖路徑",
                    $"{mapCheck.StatusBadgeText}\n\n是否在啟動重播前自動複製同名地圖至「{mapPath}」，以免魔獸提示找不到地圖？", "自動補齊並播放", "直接播放"))
            {
                try
                {
                    replayPageStatusText.Text = "正在複製錄像對應地圖…";
                    var refreshedCheck = await Task.Run(() =>
                    {
                        ReplayAdvancedService.StageMapForReplay(basePath, mapPath!);
                        return ReplayAdvancedService.CheckMapAvailability(basePath, mapPath);
                    });
                    ApplyMapAvailabilityUi(refreshedCheck);
                }
                catch (Exception ex) { WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), $"補齊地圖失敗：{ex.Message}", "播放錄像", MessageBoxButton.OK, MessageBoxImage.Warning); }
            }

            bool needsStrip = item.Summary.IsNwg || item.Summary.HeaderOffset > 0 || !item.Summary.FilePath.EndsWith(".w3g", StringComparison.OrdinalIgnoreCase);
            string playablePath = item.Summary.FilePath;
            if (needsStrip)
            {
                replayPageStatusText.Text = "正在將平台錄像剝離外殼為標準 .w3g…";
                playablePath = await Task.Run(() => ReplayParser.PreparePlayableW3gPath(item.Summary.FilePath, isNwgOrPrefixed: true));
                replayPageStatusText.Text = $"已完成轉檔，準備播放：{Path.GetFileName(item.Summary.FileName)}";
            }
            PlayReplayRequested?.Invoke(playablePath);
        }
        catch (Exception ex) { WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), $"準備播放錄像失敗：{ex.Message}", "播放錄像", MessageBoxButton.OK, MessageBoxImage.Warning); }
        finally
        {
            _isLaunchingReplay = false;
            if (playSelectedReplayButton != null) playSelectedReplayButton.IsEnabled = replayListView.SelectedItem is ReplayListItem;
        }
    }

    private async void StageReplayMap_Click(object sender, RoutedEventArgs e)
    {
        if (_isStagingMap) return;
        string? mapPath = _currentFullReplay?.MapPath ?? (replayListView.SelectedItem as ReplayListItem)?.Summary.MapPath;
        if (string.IsNullOrWhiteSpace(mapPath)) return;

        _isStagingMap = true;
        if (stageReplayMapButton != null) stageReplayMapButton.IsEnabled = false;
        replayPageStatusText.Text = "正在複製同名地圖至錄像指定路徑…";
        try
        {
            string basePath = ResolveBasePath();
            var (staged, refreshedCheck) = await Task.Run(() =>
            {
                string dest = ReplayAdvancedService.StageMapForReplay(basePath, mapPath);
                return (dest, ReplayAdvancedService.CheckMapAvailability(basePath, mapPath));
            });
            ApplyMapAvailabilityUi(refreshedCheck);
            replayPageStatusText.Text = $"已補齊錄像對應地圖：{staged}";
            WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), $"已成功將同名地圖複製至錄像要求的路徑：\n{staged}", "補齊錄像地圖", MessageBoxButton.OK, MessageBoxImage.Information);
        }
        catch (Exception ex) { WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), $"補齊地圖失敗：\n{ex.Message}", "補齊錄像地圖", MessageBoxButton.OK, MessageBoxImage.Warning); }
        finally { _isStagingMap = false; if (stageReplayMapButton != null) stageReplayMapButton.IsEnabled = true; }
    }

    private async void BatchSmartRename_Click(object sender, RoutedEventArgs e)
    {
        if (_isBatchRenaming || _isScanning) return;
        var targets = _filteredReplays.Select(r => r.Summary).Where(s => !s.FileName.StartsWith("LastReplay.", StringComparison.OrdinalIgnoreCase)).ToList();
        if (targets.Count == 0)
        {
            WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), "目前清單中沒有可批次智慧命名的錄像（LastReplay 最新場次固定保留原檔名）。", "批次智慧命名");
            return;
        }
        string sample = ReplayAdvancedService.BuildSmartReplayFileName(targets[0]);
        if (!WC3.SharedUI.ConfirmationDialog.Ask(Window.GetWindow(this), "確認批次智慧命名錄像",
                $"即將為目前清單內的 {targets.Count} 個錄像依「日期_地圖名_主機玩家_時長」格式自動整理檔名（自動略過 LastReplay）。\n\n範例檔名：\n{sample}\n\n確定要執行嗎？", "開始整理命名", "取消"))
            return;

        _isBatchRenaming = true;
        if (batchSmartRenameButton != null) batchSmartRenameButton.IsEnabled = false;
        try
        {
            replayPageStatusText.Text = "正在批次智慧命名錄像檔案…";
            var (renamed, skipped) = await Task.Run(() => ReplayAdvancedService.BatchSmartRenameReplays(targets));
            await RefreshReplaysAsync();
            replayPageStatusText.Text = $"批次智慧命名完成：已更新 {renamed} 個錄像（略過 {skipped} 個）。";
            WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), $"已完成錄像檔名整理：\n• 成功重新命名：{renamed} 個\n• 已符合格式或略過：{skipped} 個", "批次智慧命名", MessageBoxButton.OK, MessageBoxImage.Information);
        }
        catch (Exception ex) { ErrorHandler.HandleException(ex, "批次智慧命名錄像"); }
        finally { _isBatchRenaming = false; if (batchSmartRenameButton != null) batchSmartRenameButton.IsEnabled = true; }
    }

    private List<ReplayChatEntry>? TryGetFilteredChat(string title, string emptyReplayMsg, string emptyFilteredMsg)
    {
        if (_currentFullReplay == null || _currentFullReplay.ChatLog.Count == 0)
        {
            WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), emptyReplayMsg, title);
            return null;
        }
        var filtered = ReplayAdvancedService.FilterChatMessages(_currentFullReplay.ChatLog, chatSearchBox?.Text, chatCommandsOnlyBox?.IsChecked == true);
        if (filtered.Count == 0)
        {
            WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), emptyFilteredMsg, title);
            return null;
        }
        return filtered;
    }

    private void CopyChat_Click(object sender, RoutedEventArgs e)
    {
        var filtered = TryGetFilteredChat("複製聊天", "目前選取的錄像沒有可複製的聊天紀錄。", "目前篩選條件下沒有聊天內容。");
        if (filtered == null) return;
        string text = string.Join(Environment.NewLine, filtered.Select(c => $"[{c.Timestamp}] {c.Sender}: {c.Message}"));
        try { Clipboard.SetText(text); replayPageStatusText.Text = $"已複製 {filtered.Count} 則聊天／指令至剪貼簿。"; }
        catch (Exception ex) { WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), $"複製失敗：{ex.Message}", "複製聊天"); }
    }

    private async void SaveChatToMapNote_Click(object sender, RoutedEventArgs e)
    {
        var currentReplay = _currentFullReplay;
        var filtered = TryGetFilteredChat("存入地圖備忘", "目前選取的錄像沒有可收藏的聊天紀錄。", "目前篩選條件下沒有可收藏的指令或聊天內容。");
        if (currentReplay == null || filtered == null) return;
        try
        {
            string basePath = ResolveBasePath();
            var check = await Task.Run(() => ReplayAdvancedService.CheckMapAvailability(basePath, currentReplay.MapPath));
            string targetMapKeyPath = !string.IsNullOrWhiteSpace(check.AlternateFoundPath)
                ? check.AlternateFoundPath!
                : (!string.IsNullOrWhiteSpace(check.ExpectedFullPath)
                    ? check.ExpectedFullPath
                    : Path.Combine(basePath, "Maps", WarcraftColorText.StripCodes(currentReplay.MapName) + ".w3x"));

            string block = $"[錄像摘錄 {DateTime.Now:yyyy/MM/dd HH:mm}]\n" + string.Join("\n", filtered.Take(30).Select(c => $"{c.Sender}: {c.Message}"));
            string existing = MapUserProfileStore.GetMapNote(targetMapKeyPath);
            MapUserProfileStore.SetMapNote(targetMapKeyPath, string.IsNullOrWhiteSpace(existing) ? block : existing.TrimEnd() + "\n\n" + block);
            replayPageStatusText.Text = $"已將 {Math.Min(30, filtered.Count)} 則聊天摘錄存入地圖備忘錄。";
            WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), "已成功將篩選出的聊天／指令摘錄附加至該地圖的「密碼與攻略備忘錄」！", "存入地圖備忘", MessageBoxButton.OK, MessageBoxImage.Information);
        }
        catch (Exception ex) { WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), $"無法寫入地圖備忘錄：{ex.Message}", "存入地圖備忘失敗", MessageBoxButton.OK, MessageBoxImage.Warning); }
    }

    private async void ExportW3g_Click(object sender, RoutedEventArgs e)
    {
        if (_isExporting || replayListView.SelectedItem is not ReplayListItem item || !File.Exists(item.Summary.FilePath)) return;
        if (!item.Summary.IsNwg && item.Summary.HeaderOffset <= 0)
        {
            WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), "此檔案已經是標準 .w3g 魔獸錄像格式，無須額外轉檔。", "轉換 .w3g", MessageBoxButton.OK, MessageBoxImage.Information);
            return;
        }
        string? dstPath = CatalogUiHelpers.PromptSaveFile(Window.GetWindow(this), "匯出標準魔獸爭霸 .w3g 錄像檔",
            "魔獸爭霸 III 錄像 (*.w3g)|*.w3g", Path.GetFileNameWithoutExtension(item.Summary.FileName) + ".w3g", Path.GetDirectoryName(item.Summary.FilePath));
        if (string.IsNullOrEmpty(dstPath)) return;

        _isExporting = true;
        CatalogUiHelpers.SetEnabledAll(false, exportW3gButton, exportW3gMenuItem);
        replayPageStatusText.Text = $"正在轉換標準錄像：{Path.GetFileName(dstPath)}…";
        try
        {
            await Task.Run(() => ReplayParser.ExportNwgToW3g(item.Summary.FilePath, dstPath));
            await RefreshReplaysAsync();
            replayPageStatusText.Text = $"已匯出標準錄像：{Path.GetFileName(dstPath)}";
        }
        catch (Exception ex) { WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), $"轉換失敗：{ex.Message}", "轉換 .w3g", MessageBoxButton.OK, MessageBoxImage.Warning); }
        finally
        {
            _isExporting = false;
            bool canExport = replayListView.SelectedItem is ReplayListItem cur && (cur.Summary.IsNwg || cur.Summary.HeaderOffset > 0);
            CatalogUiHelpers.SetEnabledAll(canExport, exportW3gButton, exportW3gMenuItem);
        }
    }

    private async void RenameReplay_Click(object sender, RoutedEventArgs e)
    {
        if (replayListView.SelectedItem is not ReplayListItem item || !File.Exists(item.Summary.FilePath)) return;
        string currentStem = Path.GetFileNameWithoutExtension(item.Summary.FileName);
        string? newStem = PromptTextDialog(Window.GetWindow(this), "重新命名錄像", "請輸入新的錄像檔名（不含副檔名）：", currentStem);
        if (string.IsNullOrWhiteSpace(newStem) || newStem == currentStem) return;
        if (newStem.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0)
        {
            WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), "檔名包含無效字元。", "重新命名錄像", MessageBoxButton.OK, MessageBoxImage.Warning);
            return;
        }
        try
        {
            string dst = Path.Combine(Path.GetDirectoryName(item.Summary.FilePath)!, newStem.Trim() + Path.GetExtension(item.Summary.FileName));
            MapArchiveEditor.RejectExportLinks(item.Summary.FilePath, allowCloudAncestors: true);
            MapArchiveEditor.RejectExportLinks(dst, allowCloudAncestors: true);
            if (File.Exists(dst))
            {
                WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), "目標檔名已存在，請使用其他名稱。", "重新命名錄像", MessageBoxButton.OK, MessageBoxImage.Warning);
                return;
            }
            File.Move(item.Summary.FilePath, dst);
            await RefreshReplaysAsync();
            replayPageStatusText.Text = $"已重新命名為：{Path.GetFileName(dst)}";
        }
        catch (Exception ex) { WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), $"重新命名失敗：{ex.Message}", "重新命名錄像", MessageBoxButton.OK, MessageBoxImage.Error); }
    }

    private void RevealSelected_Click(object sender, RoutedEventArgs e) =>
        CatalogUiHelpers.TryRevealFile((replayListView.SelectedItem as ReplayListItem)?.Summary.FilePath, Window.GetWindow(this), "開啟位置");

    private void OpenFolder_Click(object sender, RoutedEventArgs e)
    {
        if (DataContext is MainViewModel vm) { vm.OpenReplayFolder(); return; }
        CatalogUiHelpers.OpenOrCreateFolder(Path.Combine(ResolveBasePath(), "Replay"), Window.GetWindow(this), "開啟錄像資料夾");
    }

    private async void DeleteReplay_Click(object sender, RoutedEventArgs e)
    {
        if (replayListView.SelectedItem is not ReplayListItem item || !File.Exists(item.Summary.FilePath)) return;
        if (!WC3.SharedUI.ConfirmationDialog.Ask(Window.GetWindow(this), "刪除錄像", $"確定要永久刪除錄像「{item.FileName}」嗎？", "刪除", "取消")) return;
        try
        {
            MapArchiveEditor.RejectExportLinks(item.Summary.FilePath);
            File.Delete(item.Summary.FilePath);
            await RefreshReplaysAsync();
            replayPageStatusText.Text = $"已刪除：{item.FileName}";
        }
        catch (Exception ex) { WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), $"刪除失敗：{ex.Message}", "刪除錄像", MessageBoxButton.OK, MessageBoxImage.Error); }
    }

    internal static string? PromptTextDialog(Window? owner, string title, string prompt, string initialText)
    {
        var input = new TextBox { Text = initialText, Margin = new Thickness(0, 0, 0, 14), Padding = new Thickness(8, 5, 8, 5) };
        bool accepted = CatalogUiHelpers.ShowFormDialog(owner, title, title, prompt, 420, "確定",
            _ => { input.Focus(); input.SelectAll(); }, input);
        return accepted ? input.Text : null;
    }
}
