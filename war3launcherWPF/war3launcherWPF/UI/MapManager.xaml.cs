using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Threading;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using war3launcherWPF.Services;
using war3launcherWPF.Utils;
using war3launcherWPF.ViewModels;

namespace war3launcherWPF;

public partial class MapManager : UserControl, IDisposable
{
    private const string MissingBindingPrefix = "（已移除）";

    private static readonly Dictionary<string, string> MapSortColumns = new()
    {
        ["檔案名稱"] = "FileName",
        ["地圖名稱"] = "MapName",
        ["作者"] = "Author",
        ["地圖類型"] = "MapType",
        ["玩家數量"] = "PlayerCount",
        ["檔案大小"] = "FileSizeBytes",
        ["修改日期"] = "ModifiedDate",
        ["檔案路徑"] = "FilePath"
    };

    private static readonly SolidColorBrush AuthorBrush = CatalogUiHelpers.FreezeRgb(0xAE, 0xBB, 0xD0);
    private static readonly SolidColorBrush DescBrush = CatalogUiHelpers.FreezeRgb(0xD8, 0xE1, 0xEE);

    private static SolidColorBrush FreezeHex(string hex)
    {
        var br = (SolidColorBrush)new BrushConverter().ConvertFromString(hex)!;
        br.Freeze();
        return br;
    }

    private MapManagerViewModel? _viewModel;
    private MapEditorPage? _editorPage;
    private CancellationTokenSource? _previewCts;
    private bool _updatingPresetUi;
    private bool _openingEditor;
    private bool _isMapActionBusy;

    public Func<(bool PlatformSimEnabled, bool UnlockMapSizeEnabled)>? QueryLauncherEnvironment { get; set; }
    public event Action? OpenFolderRequested;
    public event Action<string>? LaunchMapRequested;
    public event Action<string, string>? AddQuickChatRequested;

    public MapManager()
    {
        InitializeComponent();
        DataContext = null;
        mapListView.AddHandler(GridViewColumnHeader.ClickEvent, new RoutedEventHandler(GridViewColumnHeader_Click));
        MapUserProfileStore.RecentPlayedRecorded += OnRecentMapRecorded;
        IsVisibleChanged += (_, e) =>
        {
            if (e.NewValue is true && _viewModel != null) RefreshEnvironmentAndProfiles();
        };
    }

    private static int PresetToIndex(FeatureScenarioPreset? preset) => preset switch
    {
        FeatureScenarioPreset.Recommended => 1,
        FeatureScenarioPreset.SoloFull => 2,
        FeatureScenarioPreset.PureCompatible => 3,
        _ => 0
    };

    private static FeatureScenarioPreset? IndexToPreset(int index) => index switch
    {
        1 => FeatureScenarioPreset.Recommended,
        2 => FeatureScenarioPreset.SoloFull,
        3 => FeatureScenarioPreset.PureCompatible,
        _ => null
    };

    private void OpenMapsFolder_Click(object sender, RoutedEventArgs e)
    {
        if (OpenFolderRequested != null) { OpenFolderRequested.Invoke(); return; }
        try
        {
            string folder = Path.GetFullPath(Path.Combine(GameDirectory.Current, "Maps"));
            MapArchiveEditor.RejectExportLinks(folder);
            if (Directory.Exists(folder)) CatalogUiHelpers.OpenFolderInExplorer(folder);
        }
        catch (Exception ex) { WC3.SharedUI.AppDialog.Show(ex.Message, "開啟地圖資料夾"); }
    }

    public async Task OpenEditorAsync(string path)
    {
        if (_openingEditor) return;
        _openingEditor = true;
        try
        {
            if (_editorPage == null)
            {
                _editorPage = new MapEditorPage();
                _editorPage.BackRequested += (_, _) =>
                {
                    editorHost.Visibility = Visibility.Collapsed;
                    mapBrowser.Visibility = Visibility.Visible;
                    if (_viewModel != null && _viewModel.RefreshListCommand.CanExecute(null))
                        _viewModel.RefreshListCommand.Execute(null);
                };
                _editorPage.LaunchMapRequested += mapPath => LaunchMapRequested?.Invoke(mapPath);
                editorHost.Children.Add(_editorPage);
            }
            bool wasEditorVisible = editorHost.Visibility == Visibility.Visible;
            mapBrowser.Visibility = Visibility.Collapsed;
            editorHost.Visibility = Visibility.Visible;
            if (!await _editorPage.OpenArchiveAsync(path) && (!wasEditorVisible || !_editorPage.HasOpenArchive))
            {
                editorHost.Visibility = Visibility.Collapsed;
                mapBrowser.Visibility = Visibility.Visible;
            }
        }
        finally { _openingEditor = false; }
    }

    private async void EditMap_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            if (mapListView.SelectedItem is MapInfoViewModel map) await OpenEditorAsync(map.FilePath);
            else WC3.SharedUI.AppDialog.Show("請先選取地圖。", "地圖編輯");
        }
        catch (Exception ex) { ErrorHandler.HandleException(ex, "開啟地圖編輯器"); }
    }

    private void LaunchMap_Click(object sender, RoutedEventArgs e)
    {
        if (mapListView.SelectedItem is MapInfoViewModel map && File.Exists(map.FilePath))
            LaunchMapRequested?.Invoke(map.FilePath);
        else
            WC3.SharedUI.AppDialog.Show("請先選取要啟動的地圖。", "啟動地圖");
    }

    private void ToggleFavorite_Click(object sender, RoutedEventArgs e)
    {
        if (mapListView.SelectedItem is not MapInfoViewModel map) return;
        try
        {
            bool fav = _viewModel != null ? _viewModel.ToggleFavorite(map) : MapUserProfileStore.ToggleFavorite(map.FilePath);
            map.IsFavorite = fav;
            UpdateFavoriteButtonState(fav, enabled: true);
        }
        catch (Exception ex) { WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), $"無法儲存地圖收藏狀態：{ex.Message}", "地圖收藏", MessageBoxButton.OK, MessageBoxImage.Warning); }
    }

    private void MapLaunchPreset_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (_updatingPresetUi || mapLaunchPresetBox == null || mapListView?.SelectedItem is not MapInfoViewModel map) return;
        FeatureScenarioPreset? preset = IndexToPreset(mapLaunchPresetBox.SelectedIndex);
        try
        {
            if (_viewModel != null) _viewModel.SetLaunchPreset(map, preset);
            else MapUserProfileStore.SetLaunchPreset(map.FilePath, preset);
            RefreshCompatibilityHint(map);
        }
        catch (Exception ex)
        {
            SetPresetCombo(PresetToIndex(MapUserProfileStore.GetLaunchPreset(map.FilePath)), enabled: true);
            WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), $"無法儲存地圖啟動情境：{ex.Message}", "地圖設定", MessageBoxButton.OK, MessageBoxImage.Warning);
        }
    }

    private void SetPresetCombo(int index, bool enabled)
    {
        _updatingPresetUi = true;
        try
        {
            mapLaunchPresetBox.IsEnabled = enabled;
            mapLaunchPresetBox.SelectedIndex = index;
        }
        finally { _updatingPresetUi = false; }
    }

    private async void RestoreMapBackup_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            if (mapListView.SelectedItem is MapInfoViewModel selectedMap && _viewModel != null)
                await _viewModel.RestoreMapBackupAsync(selectedMap, confirm: true);
            else
                WC3.SharedUI.AppDialog.Show("請先選取要還原備份的地圖。", "還原備份");
        }
        catch (Exception ex) { ErrorHandler.HandleException(ex, "還原地圖備份"); }
    }

    private void ClearSearch_Click(object sender, RoutedEventArgs e)
    {
        if (_viewModel != null) { _viewModel.SearchText = string.Empty; _viewModel.CategoryFilterIndex = 0; }
        if (mapCategoryBox != null) mapCategoryBox.SelectedIndex = 0;
        searchBox.Clear();
    }

    private void MapCategory_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (_viewModel != null && mapCategoryBox != null)
            _viewModel.CategoryFilterIndex = Math.Max(0, mapCategoryBox.SelectedIndex);
    }

    private async void MapListView_MouseDoubleClick(object sender, System.Windows.Input.MouseButtonEventArgs e)
    {
        try
        {
            if (e.OriginalSource is DependencyObject element && CatalogUiHelpers.FindListViewItem(element) && mapListView.SelectedItem is MapInfoViewModel map)
                await OpenEditorAsync(map.FilePath);
        }
        catch (Exception ex) { ErrorHandler.HandleException(ex, "開啟地圖編輯器"); }
    }

    private async void OpenArchive_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            string? file = CatalogUiHelpers.PromptOpenFile(Window.GetWindow(this), "開啟地圖檔案", "地圖與 MPQ|*.w3x;*.w3m;*.w3n;*.mpq|所有檔案|*.*");
            if (!string.IsNullOrEmpty(file)) await OpenEditorAsync(file);
        }
        catch (Exception ex) { ErrorHandler.HandleException(ex, "開啟地圖檔案"); }
    }

    private async void ImportMap_Click(object sender, RoutedEventArgs e)
    {
        string[]? files = CatalogUiHelpers.PromptOpenFiles(Window.GetWindow(this), "匯入地圖至 Maps\\Download", "魔獸爭霸地圖 (*.w3x;*.w3m;*.w3n)|*.w3x;*.w3m;*.w3n");
        if (files == null) return;
        try { await ImportMapsAsync(files); }
        catch (Exception ex) { ErrorHandler.HandleException(ex, "匯入地圖"); }
    }

    private async void OpenMapCleaner_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            string basePath;
            try { basePath = await ServiceContainer.WarcraftService.GetInstallPathAsync(); }
            catch { basePath = GameDirectory.Current; }
            if (string.IsNullOrWhiteSpace(basePath)) basePath = GameDirectory.Current;

            var win = new MapCleanerWindow(basePath) { Owner = Window.GetWindow(this) };
            win.ShowDialog();
            if (win.DidCleanupAny && _viewModel != null && _viewModel.RefreshListCommand.CanExecute(null))
                _viewModel.RefreshListCommand.Execute(null);
        }
        catch (Exception ex) { ErrorHandler.HandleException(ex, "重複與空間瘦身"); }
    }

    private MapManagerViewModel EnsureViewModel()
    {
        if (_viewModel == null)
        {
            _viewModel = new MapManagerViewModel(ServiceContainer.Logger, ServiceContainer.WarcraftService);
            _viewModel.AddQuickChatRequested += (lbl, txt) => AddQuickChatRequested?.Invoke(lbl, txt);
            _viewModel.MapNoteChanged += OnExternalMapNoteChanged;
            DataContext = _viewModel;
        }
        return _viewModel;
    }

    private void OnExternalMapNoteChanged(string changedFilePath)
    {
        if (mapListView?.SelectedItem is MapInfoViewModel selected &&
            MapUserProfileStore.NormalizeMapKey(selected.FilePath) == MapUserProfileStore.NormalizeMapKey(changedFilePath))
        {
            if (mapNoteBox != null) mapNoteBox.Text = MapUserProfileStore.GetMapNote(selected.FilePath);
            PopulateBadges(selected);
        }
    }

    public Task<int> ImportMapsAsync(IEnumerable<string> paths, string? overrideMapsRoot = null) =>
        EnsureViewModel().ImportMapsAsync(paths, overrideMapsRoot);

    private void Map_DragOver(object sender, DragEventArgs e)
    {
        e.Effects = e.Data.GetDataPresent(DataFormats.FileDrop) ? DragDropEffects.Copy : DragDropEffects.None;
        e.Handled = true;
    }

    private async void Map_Drop(object sender, DragEventArgs e)
    {
        e.Handled = true;
        if (e.Data.GetData(DataFormats.FileDrop) is not string[] { Length: > 0 } paths) return;
        try
        {
            if (paths.Length > 1) await ImportMapsAsync(paths);
            else await OpenEditorAsync(paths[0]);
        }
        catch (Exception ex) { ErrorHandler.HandleException(ex, "拖放匯入地圖"); }
    }

    public void Dispose()
    {
        MapUserProfileStore.RecentPlayedRecorded -= OnRecentMapRecorded;
        _previewCts?.Cancel();
        _previewCts?.Dispose();
        _previewCts = null;
        _editorPage?.Dispose();
        _viewModel?.Dispose();
    }

    public bool CanClose() => _editorPage?.CanClose() ?? true;

    private void OnRecentMapRecorded(string _) =>
        Dispatcher.BeginInvoke(() => { if (_viewModel?.CategoryFilterIndex == 5) _viewModel.RefreshFilter(); });

    public void RefreshEnvironmentAndProfiles()
    {
        if (_viewModel?.CategoryFilterIndex == 5) _viewModel.RefreshFilter();
        if (mapListView?.SelectedItem is not MapInfoViewModel map) return;
        RefreshBindingProfileDropdowns(map);
        RefreshCompatibilityHint(map);
        PopulateBadges(map);
    }

    private static void PopulateProfileCombo(ComboBox box, string defaultLabel, IEnumerable<string> names, string? selected)
    {
        var items = new List<string> { defaultLabel };
        items.AddRange(names);
        int idx = 0;
        if (!string.IsNullOrWhiteSpace(selected))
        {
            idx = items.FindIndex(x => string.Equals(x, selected, StringComparison.OrdinalIgnoreCase));
            if (idx < 0)
            {
                items.Add(MissingBindingPrefix + selected);
                idx = items.Count - 1;
            }
        }
        box.ItemsSource = items;
        box.SelectedIndex = idx;
    }

    private void RefreshBindingProfileDropdowns(MapInfoViewModel map)
    {
        if (mapBindingExpander == null || !mapBindingExpander.IsEnabled) return;
        var saved = MapUserProfileStore.GetLaunchBinding(map.FilePath);
        string? selLauncher = mapBindLauncherProfileBox.SelectedIndex >= 0 ? UnwrapBindingProfileSelection(mapBindLauncherProfileBox) : saved?.LauncherProfileName;
        string? selMod = mapBindModProfileBox.SelectedIndex >= 0 ? UnwrapBindingProfileSelection(mapBindModProfileBox) : saved?.ModProfileName;
        PopulateProfileCombo(mapBindLauncherProfileBox, "（沿用目前設定）", LauncherProfileStore.ListProfileNames(), selLauncher);
        PopulateProfileCombo(mapBindModProfileBox, "（沿用目前模組狀態）", ModProfileStore.ListProfiles().Select(p => p.Name), selMod);
    }

    private async void Page_Loaded(object sender, RoutedEventArgs e)
    {
        if (_viewModel != null) return;
        try { await EnsureViewModel().Initialization; }
        catch (Exception ex) { WC3.SharedUI.AppDialog.Show($"初始化地圖管理器時發生錯誤：{ex.Message}", "錯誤", MessageBoxButton.OK, MessageBoxImage.Error); }
    }

    private void SetNotePanelState(bool enabled, string text)
    {
        if (mapNoteBox != null) { mapNoteBox.Text = text; mapNoteBox.IsEnabled = enabled; }
        CatalogUiHelpers.SetEnabledAll(enabled, saveMapNoteButton, copyMapNoteButton, sendNoteToChatButton);
    }

    private async void MapListView_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        try
        {
            _previewCts?.Cancel();
            _previewCts?.Dispose();
            _previewCts = null;

            object? item = mapListView.SelectedItem;
            if (item == null) { ResetPreviewPanel(); return; }

            if (item is MapInfoViewModel map)
            {
                _viewModel?.ApplyUserProfileState(map);
                WarcraftColorText.PopulateInlines(previewMapTitleText, string.IsNullOrWhiteSpace(map.MapName) ? map.FileName : map.MapName, Brushes.WhiteSmoke);
                WarcraftColorText.PopulateInlines(previewAuthorText, "作者：" + (string.IsNullOrWhiteSpace(map.Author) ? "未知" : map.Author), AuthorBrush);
                WarcraftColorText.PopulateInlines(previewDescriptionText, string.IsNullOrWhiteSpace(map.Description) ? "（無地圖描述）" : map.Description, DescBrush);

                UpdateFavoriteButtonState(map.IsFavorite, enabled: true);
                SetPresetCombo(PresetToIndex(MapUserProfileStore.GetLaunchPreset(map.FilePath)), enabled: true);
                PopulateBadges(map);
                RefreshCompatibilityHint(map);
                LoadMapBindingUi(map);
                SetNotePanelState(true, MapUserProfileStore.GetMapNote(map.FilePath));

                minimapPreviewImage.Source = null;
                minimapPreviewImage.Visibility = Visibility.Collapsed;
                previewPlaceholderText.Text = "正在讀取縮圖…";
                previewPlaceholderText.Visibility = Visibility.Visible;

                if (!string.IsNullOrWhiteSpace(map.FilePath) && File.Exists(map.FilePath))
                {
                    var cts = new CancellationTokenSource();
                    _previewCts = cts;
                    string targetPath = map.FilePath;
                    BitmapSource? decoded = await Task.Run(() => TryDecodeMapMinimap(targetPath, cts.Token));
                    if (cts.Token.IsCancellationRequested || !ReferenceEquals(_previewCts, cts)) return;
                    if (decoded != null)
                    {
                        minimapPreviewImage.Source = decoded;
                        minimapPreviewImage.Visibility = Visibility.Visible;
                        previewPlaceholderText.Visibility = Visibility.Collapsed;
                    }
                    else
                    {
                        previewPlaceholderText.Text = "此地圖無內嵌預覽縮圖";
                    }
                }
                else
                {
                    previewPlaceholderText.Text = "找不到地圖檔案";
                }
                return;
            }

            // Fallback for preview harness anonymous objects
            WarcraftColorText.PopulateInlines(previewMapTitleText, ReadStringProp(item, "MapName") ?? ReadStringProp(item, "FileName") ?? "地圖預覽", Brushes.WhiteSmoke);
            WarcraftColorText.PopulateInlines(previewAuthorText, "作者：" + (ReadStringProp(item, "Author") ?? "未知"), AuthorBrush);
            WarcraftColorText.PopulateInlines(previewDescriptionText, ReadStringProp(item, "MapType") ?? "預覽項目", DescBrush);
            UpdateFavoriteButtonState(false, enabled: false);
            mapLaunchPresetBox.IsEnabled = false;
            ResetMapBindingUi();
            SetNotePanelState(false, string.Empty);
            previewBadgesPanel.Children.Clear();
            previewCompatBanner.Visibility = Visibility.Collapsed;
            minimapPreviewImage.Source = null;
            minimapPreviewImage.Visibility = Visibility.Collapsed;
            previewPlaceholderText.Text = "預覽模式";
            previewPlaceholderText.Visibility = Visibility.Visible;
        }
        catch (Exception ex)
        {
            previewPlaceholderText.Text = "載入地圖預覽失敗";
            previewPlaceholderText.Visibility = Visibility.Visible;
            ServiceContainer.Logger?.LogWarning($"切換地圖預覽失敗：{ex.Message}");
        }
    }

    private static string? ReadStringProp(object obj, string propName)
    {
        try { return obj.GetType().GetProperty(propName, BindingFlags.Public | BindingFlags.Instance)?.GetValue(obj)?.ToString(); }
        catch { return null; }
    }

    private void ResetPreviewPanel()
    {
        previewMapTitleText.Inlines.Clear();
        previewMapTitleText.Text = "尚未選取地圖";
        previewAuthorText.Inlines.Clear();
        previewAuthorText.Text = "作者：—";
        previewDescriptionText.Inlines.Clear();
        previewDescriptionText.Text = "—";
        minimapPreviewImage.Source = null;
        minimapPreviewImage.Visibility = Visibility.Collapsed;
        previewPlaceholderText.Text = "選取左側地圖以預覽縮圖";
        previewPlaceholderText.Visibility = Visibility.Visible;
        previewBadgesPanel.Children.Clear();
        previewCompatBanner.Visibility = Visibility.Collapsed;
        UpdateFavoriteButtonState(false, enabled: false);
        SetPresetCombo(0, enabled: false);
        SetNotePanelState(false, string.Empty);
        ResetMapBindingUi();
    }

    private void LoadMapBindingUi(MapInfoViewModel map)
    {
        if (mapBindingExpander == null) return;
        mapBindingExpander.IsEnabled = true;
        var binding = MapUserProfileStore.GetLaunchBinding(map.FilePath);
        mapBindPlayerNameBox.Text = binding?.PlayerName ?? string.Empty;
        mapBindCameraDistBox.Text = binding?.CameraDistance?.ToString(CultureInfo.InvariantCulture) ?? string.Empty;
        PopulateProfileCombo(mapBindLauncherProfileBox, "（沿用目前設定）", LauncherProfileStore.ListProfileNames(), binding?.LauncherProfileName);
        PopulateProfileCombo(mapBindModProfileBox, "（沿用目前模組狀態）", ModProfileStore.ListProfiles().Select(p => p.Name), binding?.ModProfileName);
        mapBindingExpander.IsExpanded = binding is { IsEmpty: false };
    }

    private void ResetMapBindingUi()
    {
        if (mapBindingExpander == null) return;
        mapBindingExpander.IsEnabled = false;
        mapBindingExpander.IsExpanded = false;
        mapBindPlayerNameBox?.Clear();
        mapBindCameraDistBox?.Clear();
        if (mapBindLauncherProfileBox != null) mapBindLauncherProfileBox.SelectedIndex = -1;
        if (mapBindModProfileBox != null) mapBindModProfileBox.SelectedIndex = -1;
    }

    private static string? UnwrapBindingProfileSelection(ComboBox? box)
    {
        if (box == null || box.SelectedIndex <= 0 || box.SelectedItem is not string raw || string.IsNullOrWhiteSpace(raw)) return null;
        return raw.StartsWith(MissingBindingPrefix, StringComparison.Ordinal) ? raw[MissingBindingPrefix.Length..].Trim() : raw;
    }

    private void SaveMapBinding_Click(object sender, RoutedEventArgs e)
    {
        if (mapListView?.SelectedItem is not MapInfoViewModel map) return;
        int? camDist = null;
        string rawCam = mapBindCameraDistBox?.Text?.Trim() ?? string.Empty;
        if (rawCam.Length > 0)
        {
            if (!int.TryParse(rawCam, NumberStyles.Integer, CultureInfo.InvariantCulture, out int parsedCam) || parsedCam is < 500 or > 10000)
            {
                WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), "專屬鏡頭視距請填寫 500 至 10000 之間的整數（或留空沿用全域視距）。", "地圖專屬綁定", MessageBoxButton.OK, MessageBoxImage.Warning);
                return;
            }
            camDist = parsedCam;
        }

        var binding = new MapLaunchBinding
        {
            PlayerName = mapBindPlayerNameBox?.Text?.Trim(),
            LauncherProfileName = UnwrapBindingProfileSelection(mapBindLauncherProfileBox),
            ModProfileName = UnwrapBindingProfileSelection(mapBindModProfileBox),
            CameraDistance = camDist
        }.Normalize();

        try
        {
            MapUserProfileStore.SetLaunchBinding(map.FilePath, binding);
            if (mapBindPlayerNameBox != null) mapBindPlayerNameBox.Text = binding.PlayerName ?? string.Empty;
            if (mapBindCameraDistBox != null) mapBindCameraDistBox.Text = binding.CameraDistance?.ToString(CultureInfo.InvariantCulture) ?? string.Empty;
            PopulateBadges(map);
            if (_viewModel != null)
                _viewModel.StatusText = binding.IsEmpty ? $"已清除「{map.FileName}」的進階啟動綁定" : $"已儲存「{map.FileName}」的專屬啟動綁定（啟動此圖時自動套用）";
        }
        catch (Exception ex) { WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), $"無法儲存地圖專屬綁定：{ex.Message}", "地圖專屬綁定", MessageBoxButton.OK, MessageBoxImage.Warning); }
    }

    private void ClearMapBinding_Click(object sender, RoutedEventArgs e)
    {
        if (mapListView?.SelectedItem is not MapInfoViewModel map) return;
        try
        {
            MapUserProfileStore.SetLaunchBinding(map.FilePath, null);
            LoadMapBindingUi(map);
            PopulateBadges(map);
            if (_viewModel != null) _viewModel.StatusText = $"已清除「{map.FileName}」的進階啟動綁定";
        }
        catch (Exception ex) { WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), $"無法清除地圖專屬綁定：{ex.Message}", "地圖專屬綁定", MessageBoxButton.OK, MessageBoxImage.Warning); }
    }

    public static string ExtractCleanCodeFromNoteText(string? rawText)
    {
        if (string.IsNullOrWhiteSpace(rawText)) return string.Empty;
        string firstLine = rawText.Split(new[] { '\r', '\n' }, StringSplitOptions.RemoveEmptyEntries)
            .Select(l => l.Trim()).FirstOrDefault(l => l.Length > 0) ?? string.Empty;
        int tagIdx = firstLine.IndexOf("  （", StringComparison.Ordinal);
        return tagIdx > 0 && firstLine.EndsWith("）", StringComparison.Ordinal) ? firstLine[..tagIdx].Trim() : firstLine;
    }

    private void SaveMapNote_Click(object sender, RoutedEventArgs e)
    {
        if (mapListView?.SelectedItem is not MapInfoViewModel map || mapNoteBox == null) return;
        try
        {
            MapUserProfileStore.SetMapNote(map.FilePath, mapNoteBox.Text);
            PopulateBadges(map);
            if (_viewModel != null)
                _viewModel.StatusText = string.IsNullOrWhiteSpace(mapNoteBox.Text) ? "已清除此地圖的備忘錄" : $"已儲存「{map.FileName}」的密碼與攻略備忘";
        }
        catch (Exception ex) { WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), $"無法儲存地圖備忘錄：{ex.Message}", "地圖備忘錄", MessageBoxButton.OK, MessageBoxImage.Warning); }
    }

    private void CopyMapNote_Click(object sender, RoutedEventArgs e)
    {
        if (mapNoteBox == null) return;
        string target = !string.IsNullOrWhiteSpace(mapNoteBox.SelectedText) ? mapNoteBox.SelectedText : mapNoteBox.Text;
        if (string.IsNullOrWhiteSpace(target)) return;
        try { Clipboard.SetText(target.Trim()); if (_viewModel != null) _viewModel.StatusText = "已複製備忘內容至剪貼簿"; }
        catch (Exception ex) { ErrorHandler.HandleException(ex, "複製地圖備忘"); }
    }

    private void SendNoteToChat_Click(object sender, RoutedEventArgs e)
    {
        if (mapListView?.SelectedItem is not MapInfoViewModel map || mapNoteBox == null) return;
        string raw = !string.IsNullOrWhiteSpace(mapNoteBox.SelectedText) ? mapNoteBox.SelectedText : mapNoteBox.Text;
        string code = ExtractCleanCodeFromNoteText(raw);
        if (string.IsNullOrWhiteSpace(code))
        {
            WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), "請先在備忘欄位輸入密碼文字，或反白選取要加入發話的密碼。", "送入快捷發話", MessageBoxButton.OK, MessageBoxImage.Information);
            return;
        }
        AddQuickChatRequested?.Invoke(string.IsNullOrWhiteSpace(map.MapName) ? map.FileName : map.MapName, code);
    }

    private void UpdateFavoriteButtonState(bool isFavorite, bool enabled)
    {
        favoriteMapButton.IsEnabled = enabled;
        favoriteMapButton.Content = isFavorite ? "★ 已收藏" : "☆ 收藏";
    }

    private static readonly (string Label, Brush Bg, Brush Fg, Brush Border)[] BadgePalette =
    [
        ("🎯 專屬綁定", FreezeHex("#FFE8F8F0"), FreezeHex("#FF0F7B3F"), FreezeHex("#FFA8E2C2")),
        ("📝 含密碼備忘", FreezeHex("#FFE6F7FF"), FreezeHex("#FF0958D9"), FreezeHex("#FF91CAFF")),
        ("DzAPI 平台", FreezeHex("#FFEAF3FF"), FreezeHex("#FF1B5EBE"), FreezeHex("#FFB8D4FF")),
        ("平台存檔／商城", FreezeHex("#FFF2ECFF"), FreezeHex("#FF5B2EA6"), FreezeHex("#FFD5C2FF")),
        ("YDWE JAPI", FreezeHex("#FFE8F8F0"), FreezeHex("#FF146C43"), FreezeHex("#FFB2E4CC")),
        ("內嵌 Lua", FreezeHex("#FFFFF3E6"), FreezeHex("#FF9A4D00"), FreezeHex("#FFFFD5A8")),
        ("> 8 MB 大圖", FreezeHex("#FFFFEEF0"), FreezeHex("#FFA61E2E"), FreezeHex("#FFFFC2C9")),
        ("含 .sebak 備份", FreezeHex("#FFEEF2F6"), FreezeHex("#FF3B4A5E"), FreezeHex("#FFCBD5E1")),
        ("加密／受保護", FreezeHex("#FFF5F5F5"), FreezeHex("#FF555555"), FreezeHex("#FFD8D8D8"))
    ];

    private void PopulateBadges(MapInfoViewModel map)
    {
        previewBadgesPanel.Children.Clear();
        bool hasPath = !string.IsNullOrWhiteSpace(map.FilePath);
        ReadOnlySpan<bool> flags =
        [
            hasPath && MapUserProfileStore.HasLaunchBinding(map.FilePath),
            hasPath && MapUserProfileStore.HasMapNote(map.FilePath),
            map.HasDzApi,
            map.HasCloudScript,
            map.HasYdweJapi,
            map.HasLua,
            map.FileSizeBytes > 8L * 1024 * 1024,
            hasPath && MapArchiveEditor.FindSebakBackupPath(map.FilePath) != null,
            map.IsProtected
        ];
        for (int i = 0; i < flags.Length; i++)
        {
            if (!flags[i]) continue;
            var (label, bg, fg, border) = BadgePalette[i];
            previewBadgesPanel.Children.Add(new Border
            {
                Background = bg, BorderBrush = border, BorderThickness = new Thickness(1),
                CornerRadius = new CornerRadius(5), Padding = new Thickness(6, 2, 6, 2), Margin = new Thickness(0, 0, 5, 5),
                Child = new TextBlock { Text = label, FontSize = 11, FontWeight = FontWeights.SemiBold, Foreground = fg }
            });
        }
    }

    private void RefreshCompatibilityHint(MapInfoViewModel map)
    {
        var preset = MapUserProfileStore.GetLaunchPreset(map.FilePath);
        var env = QueryLauncherEnvironment?.Invoke() ?? (PlatformSimEnabled: false, UnlockMapSizeEnabled: true);
        if ((map.HasDzApi || map.HasCloudScript) && preset != FeatureScenarioPreset.SoloFull && !env.PlatformSimEnabled)
            previewCompatText.Text = "相容提示：偵測到官方／11 平台 API 呼叫。單機測試建議於下方選取「單機全開」，或在主頁開啟「平台參數模擬」。";
        else if (map.FileSizeBytes > 8L * 1024 * 1024 && !env.UnlockMapSizeEnabled)
            previewCompatText.Text = "相容提示：地圖超過 8 MB，局域網建房請確認「遊戲優化 → 解除地圖大小限制」已開啟。";
        else
        {
            previewCompatBanner.Visibility = Visibility.Collapsed;
            return;
        }
        previewCompatBanner.Visibility = Visibility.Visible;
    }

    internal static BitmapSource? TryDecodeMapMinimap(string mapFilePath, CancellationToken ct = default)
    {
        string[] candidates = ["war3mapPreview.tga", "war3mapPreview.blp", "war3mapMap.blp", "war3mapMap.tga"];
        try
        {
            using var archive = MapMpqArchive.Open(mapFilePath);
            byte[] buf = new byte[16384];
            foreach (string entryName in candidates)
            {
                if (ct.IsCancellationRequested) return null;
                try
                {
                    using var stream = archive.OpenFile(entryName);
                    if (stream == null) continue;
                    using var ms = new MemoryStream();
                    int total = 0;
                    const int maxBytes = 8 * 1024 * 1024;
                    while (total < maxBytes)
                    {
                        if (ct.IsCancellationRequested) return null;
                        int n = stream.Read(buf, 0, Math.Min(buf.Length, maxBytes - total));
                        if (n <= 0) break;
                        ms.Write(buf, 0, n);
                        total += n;
                    }
                    if (total > 0) return MapImageTools.Decode(ms.ToArray(), Path.GetExtension(entryName));
                }
                catch { }
            }
        }
        catch { }
        return null;
    }

    private void GridViewColumnHeader_Click(object sender, RoutedEventArgs e)
    {
        if (e.OriginalSource is not GridViewColumnHeader { Column.Header: string sortBy } || string.IsNullOrEmpty(sortBy)) return;
        string clean = ListViewSortController.CleanHeaderText(sortBy);
        if (!MapSortColumns.TryGetValue(clean, out string? property)) return;

        _viewModel?.SortMaps(property);
        if (mapListView.View is GridView gv)
        {
            foreach (var col in gv.Columns)
            {
                if (col.Header is string h)
                {
                    string c = ListViewSortController.CleanHeaderText(h);
                    string prop = MapSortColumns.TryGetValue(c, out string? p) ? p : string.Empty;
                    col.Header = c + (_viewModel?.GetSortIndicator(prop) ?? string.Empty);
                }
            }
        }
    }

    private void OpenAndSelectFile_Click(object sender, RoutedEventArgs e) { if (mapListView.SelectedItem is MapInfoViewModel m) _viewModel?.OpenAndSelectFile(m); }
    private void CopyFilePath_Click(object sender, RoutedEventArgs e) { if (mapListView.SelectedItem is MapInfoViewModel m) _viewModel?.CopyFilePath(m); }
    private void ViewDetails_Click(object sender, RoutedEventArgs e) { if (mapListView.SelectedItem is MapInfoViewModel m) _viewModel?.ViewDetails(m); }
    private void DeleteFile_Click(object sender, RoutedEventArgs e) { if (mapListView.SelectedItem is MapInfoViewModel m) _viewModel?.DeleteFile(m); }

    private async Task RunMapActionAsync(string missingMsg, string dialogTitle, string errAction, Func<MapManagerViewModel, MapInfoViewModel, Task> action)
    {
        if (_isMapActionBusy) return;
        if (mapListView.SelectedItem is not MapInfoViewModel selectedMap || _viewModel == null)
        {
            WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), missingMsg, dialogTitle, MessageBoxButton.OK, MessageBoxImage.Information);
            return;
        }
        _isMapActionBusy = true;
        try { await action(_viewModel, selectedMap); }
        catch (Exception ex) { ErrorHandler.HandleException(ex, errAction); }
        finally { _isMapActionBusy = false; }
    }

    private async void ExtractWar3mapJ_Click(object sender, RoutedEventArgs e) =>
        await RunMapActionAsync("請先選取要提取腳本的地圖。", "提取 war3map.j", "提取 war3map.j", (vm, map) => vm.ExtractWar3mapJAsync(map));

    private async void FindHiddenHeroCodes_Click(object sender, RoutedEventArgs e) =>
        await RunMapActionAsync("請先選取要查詢隱藏英雄密碼的地圖。", "查詢隱藏密碼", "查詢隱藏英雄密碼", (vm, map) => vm.FindHiddenHeroCodesAsync(map));
}
