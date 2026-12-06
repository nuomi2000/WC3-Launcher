using System.Collections.ObjectModel;
using System.ComponentModel;
using System.Globalization;
using System.IO;
using System.Text;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Data;
using System.Windows.Input;
using System.Windows.Media.Imaging;
using WC3.SharedUI;
using war3launcherWPF.Services;

namespace war3launcherWPF;

public partial class MapEditorPage : UserControl, IDisposable
{
    private static readonly HashSet<string> ImageExtensions = new(StringComparer.OrdinalIgnoreCase)
    {
        ".blp", ".tga", ".png", ".bmp", ".jpg", ".jpeg", ".tif", ".tiff"
    };

    public ObservableCollection<MapArchiveEntry> Entries { get; } = new();
    public ICollectionView FilesView { get; }
    public event EventHandler? BackRequested;
    public event Action<string>? LaunchMapRequested;
    public string? CurrentArchivePath => _editor?.FilePath;
    public bool HasOpenArchive => _editor != null;
    public bool IsBusy => _work != null;

    private MapArchiveEditor? _editor;
    private CancellationTokenSource? _work;
    private MapTextDocument? _document;
    private MapArchiveEntry? _textEntry;
    private string? _originalText = "";
    private bool _textDirty, _textStale, _disposed;
    private string? _textSourceName;
    private uint _textSourceLocale;
    private byte[]? _textSourceBytes;
    private byte[]? _imageData;
    private string _imageExtension = "";
    private string _imageName = "圖片";
    private BitmapSource? _image;
    private MapFileCapture? _capture;

    public MapEditorPage()
    {
        ExportDestinationSelector = SaveFile;
        FilesView = CollectionViewSource.GetDefaultView(Entries);
        IdsView = CollectionViewSource.GetDefaultView(ObjectIds);
        IdsView.Filter = FilterId;
        InitializeComponent();
        DataContext = this;
        ResetPlatformPreview();
        FilesView.Filter = FilterEntry;
        extensionFilter.ItemsSource = new[] { "全部類型" };
        extensionFilter.SelectedIndex = 0;
    }

    private void AnchorText(string name, uint locale, byte[] bytes)
    {
        _textSourceName = MapArchiveEditor.NormalizeName(name);
        _textSourceLocale = locale;
        _textSourceBytes = bytes;
        _textStale = false;
    }

    private void ClearTextState(bool clearEntryBox = false)
    {
        _document = null;
        _textEntry = null;
        if (clearEntryBox) textEntryBox.Clear();
        textEncodingBox.SelectedIndex = 0;
        textEditor.Clear();
        _originalText = "";
        _textDirty = false;
        _textSourceName = null;
        _textSourceLocale = 0;
        _textSourceBytes = null;
        _textStale = false;
        ResetPlatformPreview();
        RefreshScriptOutline();
    }

    private static bool EntryMatches(MapArchiveEntry entry, string normalizedName, uint locale) =>
        entry.Locale == locale && entry.Name.Replace('/', '\\').Equals(normalizedName, StringComparison.OrdinalIgnoreCase);

    private MapArchiveEntry? FindEntry(string normalizedName, uint locale) =>
        Entries.FirstOrDefault(e => EntryMatches(e, normalizedName, locale));

    private bool FilterEntry(object item) => item is MapArchiveEntry entry &&
        (string.IsNullOrEmpty(fileSearch.Text) || entry.Name.Contains(fileSearch.Text, StringComparison.OrdinalIgnoreCase)) &&
        (extensionFilter.SelectedItem is not string ext || ext == "全部類型" || entry.Extension == ext);

    private void Filter_Changed(object sender, RoutedEventArgs e)
    {
        if (fileSearch != null && extensionFilter != null) FilesView.Refresh();
    }

    private MapArchiveEditor RequireEditor() => _editor ?? throw new InvalidOperationException("請先開啟地圖或 MPQ。");

    private bool TryGetWritableEditor(out MapArchiveEditor editor)
    {
        if (_editor == null) { editor = null!; Status("請先開啟地圖或 MPQ。"); return false; }
        if (_editor.ReadOnly) { editor = null!; Status("目前為唯讀模式，請先關閉「唯讀」。"); return false; }
        editor = _editor;
        return true;
    }

    private MapArchiveEntry[] Selection() => filesGrid.SelectedItems.Cast<MapArchiveEntry>().ToArray();
    private void Status(string text) { if (!_disposed) editorStatusText.Text = text; }

    private bool DiscardDraft() => !_textDirty ||
        ConfirmationDialog.Ask(Window.GetWindow(this), "尚未保存的文字", "文字內容已修改。是否放棄這些修改？", "放棄修改", "繼續編輯");

    public bool CanClose()
    {
        if (IsBusy)
        {
            AppDialog.Show(Window.GetWindow(this), "地圖作業正在進行，請等待完成或先取消作業。", "地圖編輯");
            return false;
        }
        return DiscardDraft();
    }

    private void ShowError(Exception error) =>
        AppDialog.Show(Window.GetWindow(this), error.Message, "地圖編輯", MessageBoxButton.OK, MessageBoxImage.Error);

    private async Task RunAsync(string heading, Func<CancellationToken, Task> action, bool cancellable = false)
    {
        if (_disposed || IsBusy) return;
        using var work = new CancellationTokenSource();
        _work = work;
        CatalogUiHelpers.SetEnabledAll(false, editorTabs, backButton, readOnlyBox, launchEditorMapButton);
        busyProgress.Visibility = Visibility.Visible;
        cancelButton.Visibility = cancellable ? Visibility.Visible : Visibility.Collapsed;
        Status(heading);
        try { await action(work.Token); }
        catch (OperationCanceledException) { if (!_disposed) Status("作業已取消。"); }
        catch (Exception ex) { if (!_disposed) { Status("作業失敗：" + ex.Message); ShowError(ex); } }
        finally
        {
            _work = null;
            if (_disposed)
            {
                DisposeResources();
            }
            else
            {
                CatalogUiHelpers.SetEnabledAll(true, editorTabs, backButton, readOnlyBox);
                launchEditorMapButton.IsEnabled = _editor != null && IsPlayableMapPath(_editor.FilePath);
                busyProgress.Visibility = cancelButton.Visibility = Visibility.Collapsed;
            }
        }
    }

    public async Task<bool> OpenArchiveAsync(string path, bool forceVersion1 = false)
    {
        if (_disposed || IsBusy || !DiscardDraft()) return false;
        bool opened = false;
        await RunAsync("正在開啟地圖…", async _ =>
        {
            var editor = await Task.Run(() => new MapArchiveEditor(path, forceVersion1));
            if (_disposed) { editor.Dispose(); return; }
            if (_capture != null)
            {
                try { _capture.Dispose(); } catch { }
                _capture = null;
                captureStopButton.IsEnabled = false;
                captureStatusText.Text = "已停止先前的檔名擷取。";
            }
            _editor?.Dispose();
            _editor = editor;
            readOnlyBox.IsChecked = true;
            forceVersionBox.IsChecked = editor.ForceVersion1;
            ClearTextState();
            _image = null;
            _imageData = null;
            _imageName = "圖片";
            imagePreview.Source = null;
            tableGrid.ItemsSource = null;
            ClearObjectIds();
            archivePathText.Text = path;
            archivePathText.ToolTip = path;
            opened = true;
            await RefreshAsync();
        });
        return opened;
    }

    private async Task RefreshAsync()
    {
        if (_disposed) return;
        var editor = RequireEditor();
        string? source = _textSourceName;
        uint sourceLocale = _textSourceLocale;
        var data = await Task.Run(() => (
            Entries: editor.GetEntries(),
            Summary: editor.GetSummary(),
            Source: source == null
                ? (Exists: false, TooLarge: false, Bytes: (byte[]?)null)
                : editor.ProbeEntryVersion(source, sourceLocale)));
        if (_disposed) return;

        ClearObjectIds();
        (string Name, uint Locale)? selected = filesGrid.SelectedItem is MapArchiveEntry current
            ? (current.Name.Replace('/', '\\'), current.Locale)
            : null;
        var selectedItems = Selection().Select(e => (Name: e.Name.Replace('/', '\\'), e.Locale)).ToArray();

        Entries.Clear();
        foreach (var entry in data.Entries) Entries.Add(entry);

        string filter = extensionFilter.SelectedItem as string ?? "全部類型";
        var filters = new[] { "全部類型" }.Concat(Entries.Select(e => e.Extension).Distinct().OrderBy(s => s)).ToArray();
        extensionFilter.ItemsSource = filters;
        extensionFilter.SelectedItem = filters.Contains(filter) ? filter : "全部類型";

        filesGrid.SelectedItem = selected is { } primary
            ? Entries.FirstOrDefault(e => EntryMatches(e, primary.Name, primary.Locale) && FilterEntry(e))
            : null;
        if (selectedItems.Length > 1)
        {
            filesGrid.SelectedItems.Clear();
            foreach (var item in selectedItems)
            {
                if (Entries.FirstOrDefault(e => EntryMatches(e, item.Name, item.Locale) && FilterEntry(e)) is { } match &&
                    !filesGrid.SelectedItems.Contains(match))
                    filesGrid.SelectedItems.Add(match);
            }
        }

        var summary = data.Summary;
        archiveSummaryText.Text = summary.Description;
        protectionText.Text = summary.Protection;
        mapNameBox.Text = summary.MapName;
        maxFilesBox.Text = summary.MaxFiles.ToString(CultureInfo.InvariantCulture);
        restoreBackupButton.IsEnabled = editor.HasBackup;
        launchEditorMapButton.IsEnabled = IsPlayableMapPath(editor.FilePath);
        string backupSuffix = editor.LastBackup == null ? "" : " · 備份：" + Path.GetFileName(editor.LastBackup);
        Status($"{Entries.Count:N0} 個檔案 · {Entries.Count(e => e.UnknownName):N0} 個未知檔名" + backupSuffix);

        if (source != null && _textSourceBytes != null)
        {
            bool changed = !data.Source.Exists || data.Source.TooLarge || data.Source.Bytes == null ||
                !data.Source.Bytes.AsSpan().SequenceEqual(_textSourceBytes);
            _textStale = changed;
            if (changed && !_textDirty)
            {
                MapTextDocument? decoded = null;
                if (data.Source.Exists && !data.Source.TooLarge && data.Source.Bytes != null)
                {
                    try { decoded = MapTextDocument.Decode(data.Source.Bytes); }
                    catch (InvalidDataException) { decoded = null; }
                }
                if (decoded != null && data.Source.Bytes != null)
                {
                    _document = decoded;
                    _textEntry = FindEntry(source, sourceLocale);
                    textEncodingBox.SelectedIndex = 0;
                    _originalText = _document.Text;
                    textEditor.Text = _originalText;
                    _textDirty = false;
                    AnchorText(source, sourceLocale, data.Source.Bytes);
                    ResetPlatformPreview();
                    RefreshScriptOutline();
                    Status("資源已更新，文字預覽已重新載入。" + backupSuffix);
                }
                else
                {
                    ClearTextState(clearEntryBox: true);
                    Status((data.Source.Exists
                        ? "資源已更新；新內容超過預覽上限或為二進位資料，無法顯示文字預覽。"
                        : "文字來源已被刪除或重新命名，文字預覽已清空。") + backupSuffix);
                }
            }
            else if (_textStale)
            {
                Status("文字來源已被替換、刪除或重新命名；現有草稿保留，保存前請先匯出並重新載入資源。" + backupSuffix);
            }
        }
    }

    private Task EditAsync(string heading, Action<MapArchiveEditor> action) =>
        RunAsync(heading, async _ =>
        {
            var editor = RequireEditor();
            await Task.Run(() => action(editor));
            if (_disposed) return;
            await RefreshAsync();
        });

    private void Back_Click(object sender, RoutedEventArgs e)
    {
        if (!IsBusy && DiscardDraft())
        {
            _textDirty = false;
            BackRequested?.Invoke(this, EventArgs.Empty);
        }
    }

    private void ReadOnly_Changed(object sender, RoutedEventArgs e) { if (_editor != null) _editor.ReadOnly = readOnlyBox.IsChecked == true; }
    private string? OpenFile(string filter) => CatalogUiHelpers.PromptOpenFile(Window.GetWindow(this), "", filter);
    private string? SaveFile(string filter, string name) => CatalogUiHelpers.PromptSaveFile(Window.GetWindow(this), "", filter, name);
    private string? Folder() => CatalogUiHelpers.PromptFolder(Window.GetWindow(this));

    private async void Open_Click(object sender, RoutedEventArgs e)
    {
        if (OpenFile("地圖與 MPQ|*.w3x;*.w3m;*.w3n;*.mpq|所有檔案|*.*") is { } path)
            await OpenArchiveAsync(path, forceVersionBox.IsChecked == true);
    }

    private async void Refresh_Click(object sender, RoutedEventArgs e) =>
        await RunAsync("正在重新讀取…", _ => RefreshAsync());

    public async Task<bool> RestoreBackupAsync(bool confirm = true)
    {
        if (IsBusy || !DiscardDraft() || !TryGetWritableEditor(out var editor)) return false;
        string? backupPath = editor.GetPreferredBackupPath();
        if (backupPath == null) { Status("找不到此地圖的 .sebak 備份檔。"); return false; }
        if (confirm && !ConfirmationDialog.Ask(Window.GetWindow(this), "還原 .sebak 備份",
                $"確定要從備份檔「{Path.GetFileName(backupPath)}」還原此地圖嗎？\n目前地圖內的修改將會回滾。", "還原備份", "取消"))
            return false;
        bool restoredOk = false;
        await RunAsync("正在從 .sebak 備份還原…", async _ =>
        {
            string restored = await Task.Run(() => editor.RestoreBackup());
            if (_disposed) return;
            forceVersionBox.IsChecked = editor.ForceVersion1;
            await RefreshAsync();
            if (_disposed) return;
            Status($"已從備份還原：{Path.GetFileName(restored)}");
            restoredOk = true;
        });
        return restoredOk;
    }

    private async void RestoreBackup_Click(object sender, RoutedEventArgs e) => await RestoreBackupAsync(true);

    private async Task ImportArchiveFilesAsync(string heading, (string LocalPath, string ArchiveName)[] files)
    {
        if (!string.IsNullOrWhiteSpace(addFolderBox.Text))
        {
            string prefix = addFolderBox.Text.Replace('/', '\\').Trim('\\') + "\\";
            files = files.Select(f => (f.LocalPath, ArchiveName: prefix + f.ArchiveName)).ToArray();
        }
        int existing = files.Count(f => FindEntry(f.ArchiveName.Replace('/', '\\'), 0) != null);
        if (existing > 0 && !ConfirmationDialog.Ask(Window.GetWindow(this), "替換現有資源",
                $"匯入將替換 {existing} 個同名檔案。是否繼續？", "替換", "取消"))
            return;
        bool force = forceReplaceBox.IsChecked == true;
        await EditAsync(heading, editor => editor.AddFiles(files, force));
    }

    private async void Add_Click(object sender, RoutedEventArgs e)
    {
        if (!TryGetWritableEditor(out _)) return;
        if (CatalogUiHelpers.PromptOpenFiles(Window.GetWindow(this), "", "所有檔案|*.*") is not { } paths) return;
        await ImportArchiveFilesAsync("正在新增檔案…", paths.Select(p => (p, Path.GetFileName(p))).ToArray());
    }

    private async void AddFolder_Click(object sender, RoutedEventArgs e)
    {
        if (!TryGetWritableEditor(out _) || Folder() is not { } folder) return;
        (string LocalPath, string ArchiveName)[] files;
        try { files = MapResourcePack.FolderFiles(folder).ToArray(); }
        catch (Exception ex) { ShowError(ex); return; }
        await ImportArchiveFilesAsync("正在匯入資料夾…", files);
    }

    private async Task ExtractAsync(MapArchiveEntry[] entries)
    {
        if (entries.Length == 0) { Status("請選取要匯出的檔案。"); return; }
        if (Folder() is not { } folder) return;
        await RunAsync("正在匯出檔案…", async token =>
        {
            var editor = RequireEditor();
            await Task.Run(() => editor.ExtractEntries(entries, folder, token));
            if (_disposed) return;
            Status($"已匯出 {entries.Length} 個檔案至 {folder}");
        }, true);
    }

    private async void Extract_Click(object sender, RoutedEventArgs e) => await ExtractAsync(Selection());
    private async void ExtractAll_Click(object sender, RoutedEventArgs e) => await ExtractAsync(Entries.ToArray());

    private async void Replace_Click(object sender, RoutedEventArgs e)
    {
        if (!TryGetWritableEditor(out _)) return;
        if (filesGrid.SelectedItem is not MapArchiveEntry entry) { Status("請先選取要替換的檔案。"); return; }
        if (OpenFile("所有檔案|*.*") is not { } path) return;
        bool force = forceReplaceBox.IsChecked == true;
        await EditAsync("正在替換檔案…", editor => editor.AddFiles(new[] { (path, entry.Name) }, force, entry.Locale));
    }

    private async void Delete_Click(object sender, RoutedEventArgs e)
    {
        if (!TryGetWritableEditor(out _)) return;
        var entries = Selection();
        if (entries.Length == 0) return;
        if (!ConfirmationDialog.Ask(Window.GetWindow(this), "刪除 MPQ 內的檔案",
                $"將刪除選取的 {entries.Length} 個檔案，可能影響地圖運作。原始地圖會先自動備份。", "刪除", "取消"))
            return;
        await EditAsync("正在刪除檔案…", editor => editor.DeleteEntries(entries));
    }

    private async void Rename_Click(object sender, RoutedEventArgs e)
    {
        if (!TryGetWritableEditor(out _) || filesGrid.SelectedItem is not MapArchiveEntry entry) return;
        string name = archiveNameBox.Text;
        await EditAsync("正在重新命名…", editor => editor.RenameEntry(entry, name));
    }

    private void File_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (filesGrid.SelectedItem is MapArchiveEntry entry) archiveNameBox.Text = entry.Name;
    }

    private async void Files_KeyDown(object sender, KeyEventArgs e)
    {
        if (e.Key == Key.Delete) { e.Handled = true; Delete_Click(sender, e); }
        else if (e.Key == Key.Enter)
        {
            e.Handled = true;
            try { await PreviewSelectedAsync(); }
            catch (Exception ex) { ShowError(ex); }
        }
    }

    private async void File_DoubleClick(object sender, MouseButtonEventArgs e)
    {
        if (e.OriginalSource is DependencyObject element && CatalogUiHelpers.FindVisualAncestor<DataGridRow>(element))
            await PreviewSelectedAsync();
    }

    private async Task PreviewSelectedAsync()
    {
        if (filesGrid.SelectedItem is not MapArchiveEntry entry) return;
        if (ImageExtensions.Contains(entry.Extension))
        {
            editorTabs.SelectedIndex = 2;
            await LoadImageEntryAsync(entry);
        }
        else
        {
            editorTabs.SelectedIndex = 1;
            scriptTabs.SelectedIndex = 0;
            await LoadTextAsync(entry.Name, entry.Locale);
        }
    }

    private async Task LoadTextAsync(string name, uint locale = 0)
    {
        bool hadDirty = _textDirty;
        if (!DiscardDraft()) return;
        if (hadDirty) ClearTextState();
        await RunAsync("正在讀取文字…", async _ =>
        {
            string normalized = MapArchiveEditor.NormalizeName(name);
            byte[] bytes = await Task.Run(() => RequireEditor().ReadEntry(normalized, locale, 16 * 1024 * 1024));
            if (_disposed) return;
            _document = MapTextDocument.Decode(bytes);
            _textEntry = FindEntry(normalized, locale);
            AnchorText(normalized, locale, bytes);
            ResetPlatformPreview();
            textEncodingBox.SelectedIndex = 0;
            textEntryBox.Text = _textEntry?.Name ?? normalized;
            textEditor.Text = _document.Text;
            _originalText = textEditor.Text;
            _textDirty = false;
            RefreshScriptOutline();
            Status($"{textEntryBox.Text} · {_document.EncodingDescription}");
        });
    }

    private async void LoadText_Click(object sender, RoutedEventArgs e)
    {
        if (filesGrid.SelectedItem is MapArchiveEntry entry) await LoadTextAsync(entry.Name, entry.Locale);
        else Status("請先選取檔案。");
    }

    private async void LoadJass_Click(object sender, RoutedEventArgs e)
    {
        var entry = FindMapScriptEntry();
        await LoadTextAsync(entry?.Name ?? "war3map.j", entry?.Locale ?? 0);
    }

    private MapArchiveEntry? FindMapScriptEntry() => MapScriptSource.FindEntry(Entries);
    private void TextEditor_Changed(object sender, TextChangedEventArgs e) => _textDirty = textEditor.Text != _originalText;

    private byte[] EncodeText() => textEncodingBox.SelectedIndex switch
    {
        1 => new UTF8Encoding(false, true).GetBytes(textEditor.Text),
        2 => EncodeWithPreamble(new UTF8Encoding(false, true), [0xEF, 0xBB, 0xBF], textEditor.Text),
        3 => EncodeWithPreamble(new UnicodeEncoding(false, true, true), [0xFF, 0xFE], textEditor.Text),
        _ => (_document ?? new MapTextDocument("", new UTF8Encoding(false, true), false)).Encode(textEditor.Text)
    };

    private static byte[] EncodeWithPreamble(Encoding encoding, ReadOnlySpan<byte> preamble, string text)
    {
        byte[] result = new byte[preamble.Length + encoding.GetByteCount(text)];
        preamble.CopyTo(result);
        encoding.GetBytes(text, 0, text.Length, result, preamble.Length);
        return result;
    }

    private async void SaveText_Click(object sender, RoutedEventArgs e) =>
        await RunAsync("正在保存文字…", _ => SaveTextAsync());

    internal async Task SaveTextAsync()
    {
        string name = MapArchiveEditor.NormalizeName(textEntryBox.Text);
        uint locale = _textEntry != null && _textEntry.Name.Replace('/', '\\').Equals(name, StringComparison.OrdinalIgnoreCase) ? _textEntry.Locale : 0;
        bool force = forceReplaceBox.IsChecked == true;
        byte[] bytes = EncodeText();
        string text = textEditor.Text;
        var editor = RequireEditor();
        byte[]? expected = locale == _textSourceLocale && name.Equals(_textSourceName, StringComparison.OrdinalIgnoreCase) ? _textSourceBytes : null;
        await Task.Run(() =>
        {
            if (expected != null) editor.WriteEntryIfUnchanged(name, bytes, expected, locale, force);
            else editor.WriteEntry(name, bytes, locale, force);
        });
        if (_disposed) return;
        textEncodingBox.SelectedIndex = 0;
        _originalText = text;
        _textDirty = false;
        _document = MapTextDocument.Decode(bytes);
        _textEntry = FindEntry(name, locale);
        AnchorText(name, locale, bytes);
        ResetPlatformPreview();
        await RefreshAsync();
    }

    private void ImportText_Click(object sender, RoutedEventArgs e)
    {
        if (!DiscardDraft() || OpenFile("文字 / JASS|*.j;*.lua;*.txt;*.wts;*.slk;*.fdf;*.toc|所有檔案|*.*") is not { } path) return;
        try
        {
            _document = MapTextDocument.Decode(ReadLocal(path, 16 * 1024 * 1024));
            textEncodingBox.SelectedIndex = 0;
            _textSourceName = null;
            _textSourceLocale = 0;
            _textSourceBytes = null;
            _textStale = false;
            if (_editor != null && !string.IsNullOrWhiteSpace(textEntryBox.Text))
            {
                try
                {
                    string normalized = MapArchiveEditor.NormalizeName(textEntryBox.Text);
                    uint locale = _textEntry != null && _textEntry.Name.Replace('/', '\\').Equals(normalized, StringComparison.OrdinalIgnoreCase) ? _textEntry.Locale : 0;
                    var probed = _editor.ProbeEntryVersion(normalized, locale);
                    if (probed.Exists && !probed.TooLarge && probed.Bytes != null) AnchorText(normalized, locale, probed.Bytes);
                }
                catch (InvalidDataException) { }
            }
            _originalText = null;
            textEditor.Text = _document.Text;
            _textDirty = true;
            RefreshScriptOutline();
            ResetPlatformPreview();
        }
        catch (Exception ex) { ShowError(ex); }
    }

    private void ExportText_Click(object sender, RoutedEventArgs e)
    {
        string defaultName = Path.GetFileName(textEntryBox.Text);
        if (string.IsNullOrWhiteSpace(defaultName)) defaultName = "script.txt";
        if (SaveFile("文字檔案|*.*", defaultName) is not { } path) return;
        try { MapFileExport.WriteBytes(path, EncodeText(), _editor?.FilePath); Status("已匯出文字。"); }
        catch (Exception ex) { ShowError(ex); }
    }

    private static byte[] ReadLocal(string path, int limit = MapArchiveEditor.MaxPreviewBytes)
    {
        using var stream = File.OpenRead(path);
        if (stream.Length > limit) throw new InvalidDataException("檔案過大，無法預覽。");
        byte[] bytes = new byte[(int)stream.Length];
        stream.ReadExactly(bytes);
        return bytes;
    }

    private void ImportSnippet(TextBox box)
    {
        if (OpenFile("JASS|*.j|所有檔案|*.*") is not { } path) return;
        try { box.Text = MapTextDocument.Decode(ReadLocal(path, 4 * 1024 * 1024)).Text; }
        catch (Exception ex) { ShowError(ex); }
    }

    private void ImportGlobals_Click(object sender, RoutedEventArgs e) => ImportSnippet(globalsEditor);
    private void ImportFunctions_Click(object sender, RoutedEventArgs e) => ImportSnippet(functionsEditor);
    private void ImportMain_Click(object sender, RoutedEventArgs e) => ImportSnippet(mainEditor);

    private async void InjectPreview_Click(object sender, RoutedEventArgs e)
    {
        if (!DiscardDraft()) return;
        string globals = globalsEditor.Text, functions = functionsEditor.Text, main = mainEditor.Text;
        var entry = FindMapScriptEntry();
        string name = entry?.Name ?? "war3map.j";
        await RunAsync("正在產生注入預覽…", async _ =>
        {
            var bytes = await Task.Run(() => RequireEditor().ReadEntry(name, entry?.Locale ?? 0, limit: 16 * 1024 * 1024));
            if (_disposed) return;
            var document = MapTextDocument.Decode(bytes);
            string preview = await Task.Run(() => MapScriptTools.Inject(document.Text, globals, functions, main));
            if (_disposed) return;
            _document = document;
            _textEntry = entry;
            textEncodingBox.SelectedIndex = 0;
            _originalText = document.Text;
            textEntryBox.Text = name;
            textEditor.Text = preview;
            _textDirty = true;
            RefreshScriptOutline();
            AnchorText(name, entry?.Locale ?? 0, bytes);
            ResetPlatformPreview();
            scriptTabs.SelectedIndex = 0;
            Status("注入預覽已產生。確認內容後按「保存至地圖」。");
        });
    }
}
