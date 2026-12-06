using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using war3launcherWPF.Services;
using WC3.SharedUI;

namespace war3launcherWPF;

public partial class MapEditorPage
{
    private static int ParseInt(string text) => int.TryParse(text, NumberStyles.Integer, CultureInfo.InvariantCulture, out int v) ? v : throw new InvalidDataException("請輸入有效的整數。");
    private static uint ParseUInt(string text) => uint.TryParse(text, NumberStyles.Integer, CultureInfo.InvariantCulture, out uint v) ? v : throw new InvalidDataException("請輸入有效的正整數。");

    private async Task LoadImageEntryAsync(MapArchiveEntry entry) => await RunAsync("正在讀取圖片…", async _ =>
    {
        byte[] data = await Task.Run(() => RequireEditor().ReadEntry(entry.Name, entry.Locale));
        if (!_disposed) SetImage(data, entry.Extension, entry.Name);
    });

    private void SetImage(byte[] data, string extension, string name)
    {
        int mip = ParseInt(mipBox.Text);
        try { _image = MapImageTools.Decode(data, extension, mip); }
        catch (InvalidDataException) when (!ReferenceEquals(data, _imageData) && mip != 0)
        {
            mip = 0; mipBox.Text = "0"; _image = MapImageTools.Decode(data, extension, 0);
        }
        _imageData = data; _imageExtension = extension; _imageName = name;
        imagePreview.Source = _image;
        imageInfoText.Text = $"{name} · {_image.PixelWidth} × {_image.PixelHeight} · mip {mip}";
        Status("圖片已載入。");
    }

    private async void LoadImage_Click(object sender, RoutedEventArgs e)
    {
        if (filesGrid.SelectedItem is MapArchiveEntry entry) await LoadImageEntryAsync(entry);
        else Status("請先選取圖片。");
    }

    private async void OpenImage_Click(object sender, RoutedEventArgs e)
    {
        if (OpenFile("圖片|*.blp;*.tga;*.png;*.jpg;*.jpeg;*.bmp;*.tif;*.tiff") is not { } path) return;
        await RunAsync("正在讀取圖片…", async _ =>
        {
            byte[] data = await Task.Run(() => ReadLocal(path));
            if (!_disposed) SetImage(data, Path.GetExtension(path), Path.GetFileName(path));
        });
    }

    private void ReloadMip_Click(object sender, RoutedEventArgs e)
    {
        try { if (_imageData == null) throw new InvalidOperationException("請先載入圖片。"); SetImage(_imageData, _imageExtension, _imageName); }
        catch (Exception ex) { ShowError(ex); }
    }

    private async void ExportImage_Click(object sender, RoutedEventArgs e)
    {
        if (_image == null) { Status("請先載入圖片。"); return; }
        if (ExportDestinationSelector("PNG|*.png|BLP|*.blp|TGA|*.tga|JPEG|*.jpg|BMP|*.bmp|TIFF|*.tiff", "texture.png") is not { } path) return;
        string? mapPath = _editor?.FilePath;
        await RunAsync("正在轉換圖片…", async _ =>
        {
            var image = _image; int quality = ParseInt(qualityBox.Text); bool mips = mipmapBox.IsChecked == true;
            await Task.Run(() => MapFileExport.WriteBytes(path, MapImageTools.Encode(image, Path.GetExtension(path), quality, mips), mapPath));
            if (!_disposed) Status("已匯出：" + path);
        });
    }

    private async void ReplaceImage_Click(object sender, RoutedEventArgs e)
    {
        if (_image == null || filesGrid.SelectedItem is not MapArchiveEntry entry) { Status("請先載入圖片並在檔案頁選取替換目標。"); return; }
        bool force = forceReplaceBox.IsChecked == true;
        await RunAsync("正在轉換並替換圖片…", async _ =>
        {
            int quality = ParseInt(qualityBox.Text); bool mips = mipmapBox.IsChecked == true; var image = _image;
            byte[] data = await Task.Run(() => MapImageTools.Encode(image, entry.Extension, quality, mips));
            if (_disposed) return;
            await Task.Run(() => RequireEditor().WriteEntry(entry.Name, data, entry.Locale, force));
            if (!_disposed) await RefreshAsync();
        });
    }

    private async void Analyze_Click(object sender, RoutedEventArgs e) => await RunAsync("正在分析地圖資源…", async token =>
    {
        var result = await Task.Run(() => MapResourceAnalysis.Analyze(RequireEditor(), token, new Progress<string>(Status)));
        if (_disposed) return;
        await RefreshAsync();
        Status($"新增識別 {result.NewNames} 個檔名，已讀取 {result.ScannedFiles} 個檔案，{result.UnreadableFiles} 個無法分析。");
    }, true);

    private async void ImportList_Click(object sender, RoutedEventArgs e)
    {
        if (OpenFile("列表檔案|*.txt;*.list;*.listfile|所有檔案|*.*") is not { } path) return;
        await RunAsync("正在匯入列表…", async _ => { var editor = RequireEditor(); await Task.Run(() => editor.ImportListfile(path)); if (!_disposed) await RefreshAsync(); });
    }

    private async void ExportList_Click(object sender, RoutedEventArgs e)
    {
        if (SaveFile("列表檔案|*.txt", "listfile.txt") is not { } path) return;
        await RunAsync("正在匯出列表…", async _ => { await Task.Run(() => RequireEditor().ExportListfile(path)); if (!_disposed) Status("已匯出檔案列表。"); });
    }

    private async void CaptureStart_Click(object sender, RoutedEventArgs e)
    {
        if (_capture != null) { Status("擷取已啟用，完成後請按「停止並匯入」。"); return; }
        await RunAsync("正在啟用遊戲檔名擷取…", async _ =>
        {
            string root = await ServiceContainer.WarcraftService.GetInstallPathAsync();
            if (_disposed) return;
            var capture = new MapFileCapture(root);
            try { capture.Start(); } catch { capture.Dispose(); throw; }
            _capture = capture; captureStopButton.IsEnabled = true;
            captureStatusText.Text = "擷取中：請透過啟動器啟動遊戲並進入地圖。完成後按「停止並匯入」。";
            Status("擷取已啟用，需使用新版 SodaFat.mix。");
        });
    }

    private async void CaptureStop_Click(object sender, RoutedEventArgs e) => await RunAsync("正在整理擷取列表…", async _ =>
    {
        if (_capture == null) return;
        var capture = _capture;
        string list = await Task.Run(capture.Stop);
        try { capture.Dispose(); } catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
        _capture = null;
        if (_disposed) return;
        captureStopButton.IsEnabled = false;
        captureStatusText.Text = "擷取已停止，列表保存至：" + list;
        var editor = RequireEditor();
        await Task.Run(() => editor.ImportListfile(list));
        if (!_disposed) await RefreshAsync();
    });

    private async void LoadTable_Click(object sender, RoutedEventArgs e) => await RunAsync("正在讀取表格…", async _ =>
    {
        bool hash = tableKindBox.SelectedIndex == 0;
        var table = await Task.Run(() => RequireEditor().GetTable(hash));
        if (_disposed) return;
        tableGrid.ItemsSource = table;
        string[] headings = hash ? ["Hash A", "Hash B", "語系 / 平台", "Block index"] : ["檔案位置", "壓縮大小", "原始大小", "旗標"];
        for (int i = 0; i < 4; i++) tableGrid.Columns[i + 1].Header = headings[i];
        Status("已讀取 " + (hash ? "Hash table" : "Block table"));
    });

    private async void ExportTable_Click(object sender, RoutedEventArgs e)
    {
        bool hash = tableKindBox.SelectedIndex == 0;
        if (SaveFile("CSV|*.csv", hash ? "hash-table.csv" : "block-table.csv") is not { } path) return;
        await RunAsync("正在匯出表格…", async _ => { await Task.Run(() => RequireEditor().ExportTable(path, hash)); if (!_disposed) Status("已匯出表格。"); });
    }

    private async void SaveMapName_Click(object sender, RoutedEventArgs e) { string name = mapNameBox.Text; await EditAsync("正在保存地圖名稱…", editor => editor.SetMapName(name)); }
    private async void MaxFiles_Click(object sender, RoutedEventArgs e) { string text = maxFilesBox.Text; await EditAsync("正在更新容量…", editor => editor.SetMaxFiles(ParseUInt(text))); }
    private async void Compact_Click(object sender, RoutedEventArgs e) { bool force = forceReplaceBox.IsChecked == true; await EditAsync("正在移除空位…", editor => editor.CompactArchive(force)); }
    private async void Attributes_Click(object sender, RoutedEventArgs e) => await EditAsync("正在更新 attributes…", editor => editor.UpdateAttributes());
    private async void Sign_Click(object sender, RoutedEventArgs e) => await EditAsync("正在加入弱簽名…", editor => editor.AddWeakSignature());
    private async void Recompress_Click(object sender, RoutedEventArgs e) => await RunAsync("正在重新壓縮…", async token =>
    {
        bool force = forceReplaceBox.IsChecked == true;
        await Task.Run(() => RequireEditor().Recompress(token, new Progress<string>(Status), force));
        if (!_disposed) await RefreshAsync();
    }, true);

    private async void Verify_Click(object sender, RoutedEventArgs e) => await RunAsync("正在檢查簽名…", async _ =>
    {
        uint result = await Task.Run(() => RequireEditor().VerifySignature());
        if (!_disposed) Status(result switch { 0 => "沒有簽名", 1 => "簽名檢查失敗", 2 => "弱簽名有效", 3 => "弱簽名無效", 4 => "強簽名有效", 5 => "強簽名無效", _ => "簽名結果：" + result });
    });

    private void PackFolder_Click(object sender, RoutedEventArgs e) { if (Folder() is { } folder) packFolderBox.Text = folder; }

    private static void TryDeleteTempDirectory(string path)
    {
        try
        {
            if (!Directory.Exists(path)) return;
            foreach (string file in Directory.EnumerateFiles(path, "*", SearchOption.AllDirectories))
            {
                try { CatalogUiHelpers.ClearReadOnly(file); } catch { }
            }
            Directory.Delete(path, true);
        }
        catch { }
    }

    private async Task CreatePackAsync(bool empty, bool selection = false)
    {
        if (SaveFile("MPQ|*.mpq", "resources.mpq") is not { } path) return;
        try { MapResourcePack.ValidateOutputPaths(path, regBox.IsChecked == true); }
        catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException) { ShowError(ex); return; }
        var selected = Selection(); string folder = packFolderBox.Text;
        await RunAsync("正在建立 MPQ…", async token =>
        {
            uint version = (uint)packVersionBox.SelectedIndex, count = ParseUInt(packCountBox.Text);
            uint sector = sectorBox.SelectedItem is ComboBoxItem { Content: { } content } && content.ToString() is { } sText ? ParseUInt(sText) : 4096u;
            bool registry = regBox.IsChecked == true;
            await Task.Run(() =>
            {
                string temp = Path.Combine(Path.GetTempPath(), "SodaFat-pack-" + Guid.NewGuid().ToString("N"));
                try
                {
                    IEnumerable<(string LocalPath, string ArchiveName)> files = Array.Empty<(string, string)>();
                    if (selection)
                    {
                        if (selected.Length == 0) throw new InvalidOperationException("請先在檔案頁選取要封裝的檔案。");
                        if (selected.Any(f => f.UnknownName || f.Locale != 0)) throw new InvalidOperationException("選取封裝需要已知檔名與中立語系。");
                        Directory.CreateDirectory(temp);
                        RequireEditor().ExtractEntries(selected, temp, token);
                        files = MapResourcePack.FolderFiles(temp);
                    }
                    else if (!empty) files = MapResourcePack.FolderFiles(folder);
                    MapResourcePack.CreateArchive(path, version, count, sector, files, token, registry);
                }
                finally { TryDeleteTempDirectory(temp); }
            });
            if (!_disposed) Status("已建立：" + path + (registry ? "，以及 .reg 本地檔案設定" : ""));
        }, true);
    }

    private async void CreatePack_Click(object sender, RoutedEventArgs e) => await CreatePackAsync(false);
    private async void CreateEmpty_Click(object sender, RoutedEventArgs e) => await CreatePackAsync(true);
    private async void PackSelection_Click(object sender, RoutedEventArgs e) => await CreatePackAsync(false, true);

    private void Hash_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            int value = MapScriptTools.IteratedHash(hashInputBox.Text, ParseInt(hashIterationsBox.Text), hexInputBox.IsChecked == true);
            hashOutputBox.Text = $"{value}  /  0x{unchecked((uint)value):X8}";
        }
        catch (Exception ex) { ShowError(ex); }
    }

    private void ImportDictionary_Click(object sender, RoutedEventArgs e)
    {
        if (OpenFile("字典|*.txt|所有檔案|*.*") is not { } path) return;
        try { hashDictionaryBox.Text = MapTextDocument.Decode(ReadLocal(path, 8 * 1024 * 1024)).Text; }
        catch (Exception ex) { ShowError(ex); }
    }

    private async void GuessHash_Click(object sender, RoutedEventArgs e) => await RunAsync("正在猜解雜湊…", async token =>
    {
        int target = MapScriptTools.ParseHash(hashTargetBox.Text), length = ParseInt(hashLengthBox.Text), iterations = ParseInt(hashIterationsBox.Text);
        string alphabet = hashAlphabetBox.Text;
        string[] dictionary = hashDictionaryBox.Text.Split(['\r', '\n'], StringSplitOptions.RemoveEmptyEntries);
        var results = await Task.Run(() => MapScriptTools.GuessHash(target, dictionary, alphabet, length, iterations, token, new Progress<long>(c => Status($"已嘗試 {c:N0} 筆…"))));
        if (_disposed) return;
        hashGuessOutputBox.Text = results.Count == 0 ? "在本次範圍內未找到候選值。" : string.Join(Environment.NewLine, results);
        Status($"猜解完成：{results.Count} 個候選值，最多嘗試 1000 萬筆。");
    }, true);

    private void Cancel_Click(object sender, RoutedEventArgs e) => _work?.Cancel();

    private static bool IsPlayableMapPath(string? path) =>
        !string.IsNullOrWhiteSpace(path) && File.Exists(path) && Path.GetExtension(path).ToLowerInvariant() is ".w3x" or ".w3m" or ".w3n";

    public bool LaunchCurrentMap(bool checkDirty = true)
    {
        if (IsBusy) { Status("地圖作業正在進行，請等待完成後再啟動測試。"); return false; }
        if (_editor == null || !IsPlayableMapPath(_editor.FilePath)) { Status("請先開啟有效的魔獸地圖（.w3x / .w3m / .w3n）。"); return false; }
        if (checkDirty && !DiscardDraft()) return false;
        LaunchMapRequested?.Invoke(_editor.FilePath);
        Status("已發送啟動地圖測試請求：" + Path.GetFileName(_editor.FilePath));
        return true;
    }

    private void LaunchEditorMap_Click(object sender, RoutedEventArgs e) => LaunchCurrentMap(true);

    public sealed record ScriptOutlineItem(string Label, string Name, int LineNumber)
    {
        public override string ToString() => $"{Label} (L{LineNumber})";
    }

    private static readonly (string Keyword, string Tag)[] OutlineDeclKinds =
        [("function", "fn"), ("library", "lib"), ("scope", "scope"), ("struct", "struct")];

    private static ReadOnlySpan<char> TryStripKeyword(ReadOnlySpan<char> span, string kw) =>
        span.Length > kw.Length && span.StartsWith(kw, StringComparison.Ordinal) && char.IsWhiteSpace(span[kw.Length])
            ? span[(kw.Length + 1)..].TrimStart()
            : default;

    private static bool SkipBlockComment(ref ReadOnlySpan<char> t, ref bool inComment, string open, string close)
    {
        if (inComment)
        {
            int endIdx = t.IndexOf(close);
            if (endIdx < 0) return true;
            inComment = false;
            t = t[(endIdx + close.Length)..].TrimStart();
        }
        if (t.StartsWith(open))
        {
            int endIdx = t[open.Length..].IndexOf(close);
            if (endIdx < 0) { inComment = true; return true; }
            t = t[(open.Length + endIdx + close.Length)..].TrimStart();
        }
        return t.IsEmpty;
    }

    public static IReadOnlyList<ScriptOutlineItem> ExtractScriptOutline(string? scriptText, int maxItems = 2000)
    {
        if (string.IsNullOrWhiteSpace(scriptText) || maxItems <= 0) return Array.Empty<ScriptOutlineItem>();
        var items = new List<ScriptOutlineItem>();
        int lineNum = 0;
        bool inCComment = false, inLuaComment = false;
        using var sr = new StringReader(scriptText);
        while (sr.ReadLine() is string line && items.Count < maxItems)
        {
            lineNum++;
            ReadOnlySpan<char> t = line.AsSpan().TrimStart();
            if (SkipBlockComment(ref t, ref inCComment, "/*", "*/") || SkipBlockComment(ref t, ref inLuaComment, "--[[", "]]")) continue;
            if (t.StartsWith("//") || t.StartsWith("--") || t[0] == ';') continue;

            if (t.Equals("globals", StringComparison.Ordinal) || (t.StartsWith("globals", StringComparison.Ordinal) && t.Length > 7 && char.IsWhiteSpace(t[7])))
            {
                items.Add(new ScriptOutlineItem("[全域] globals", "globals", lineNum));
                continue;
            }

            ReadOnlySpan<char> rest = t;
            foreach (string mod in new[] { "private", "public", "constant", "local" })
            {
                var stripped = TryStripKeyword(rest, mod);
                if (!stripped.IsEmpty) rest = stripped;
            }

            bool matchedDecl = false;
            foreach (var (kw, tag) in OutlineDeclKinds)
            {
                var fnSpan = TryStripKeyword(rest, kw);
                if (fnSpan.IsEmpty) continue;
                int nameLen = 0;
                while (nameLen < fnSpan.Length && (char.IsLetterOrDigit(fnSpan[nameLen]) || fnSpan[nameLen] is '_' or '.' or ':')) nameLen++;
                if (nameLen > 0)
                {
                    string fnName = fnSpan[..nameLen].ToString();
                    items.Add(new ScriptOutlineItem($"{tag} {fnName}", fnName, lineNum));
                    matchedDecl = true;
                }
                break;
            }
            if (matchedDecl) continue;

            ReadOnlySpan<char> trimmedBoth = t.TrimEnd();
            if (trimmedBoth.Length >= 3 && trimmedBoth[0] == '[' && trimmedBoth[^1] == ']')
            {
                ReadOnlySpan<char> inner = trimmedBoth[1..^1].Trim();
                if (inner.Length is > 0 and <= 48 && inner.IndexOf(']') < 0 && inner[0] is not ('"' or '\''))
                {
                    string sec = inner.ToString();
                    items.Add(new ScriptOutlineItem($"[{sec}]", sec, lineNum));
                }
            }
            else if (t.StartsWith("STRING ", StringComparison.Ordinal) && t.Length <= 24)
            {
                string id = t.TrimEnd().ToString();
                items.Add(new ScriptOutlineItem(id, id, lineNum));
            }
        }
        return items;
    }

    private bool _updatingOutline;
    private int _lastZeroWidthRegexMatchIndex = -1;
    private string? _lastZeroWidthRegexNeedle;

    public void RefreshScriptOutline()
    {
        if (jassOutlineBox == null) return;
        _updatingOutline = true;
        try
        {
            var outline = ExtractScriptOutline(textEditor?.Text);
            var list = new List<object>(outline.Count + 1) { $"（共 {outline.Count} 個函式／區段）" };
            list.AddRange(outline);
            jassOutlineBox.ItemsSource = list;
            jassOutlineBox.SelectedIndex = 0;
        }
        finally { _updatingOutline = false; }
    }

    private void JassOutline_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (!_updatingOutline && jassOutlineBox?.SelectedItem is ScriptOutlineItem item) GoToLineInTextEditor(item.LineNumber);
    }

    private void TextEditor_SelectionChanged(object sender, RoutedEventArgs e)
    {
        if (jassCursorLineText == null || textEditor == null) return;
        string t = textEditor.Text ?? string.Empty;
        int caret = Math.Clamp(textEditor.CaretIndex, 0, t.Length);
        int lineIdx = textEditor.GetLineIndexFromCharacterIndex(caret);
        if (lineIdx >= 0)
        {
            int lineStart = textEditor.GetCharacterIndexFromLineIndex(lineIdx);
            jassCursorLineText.Text = $"行 {lineIdx + 1}, 列 {Math.Max(1, lineStart >= 0 ? caret - lineStart + 1 : 1)}";
            return;
        }
        int line = 1, lastNl = -1;
        for (int i = 0; i < caret; i++) if (t[i] == '\n') { line++; lastNl = i; }
        jassCursorLineText.Text = $"行 {line}, 列 {caret - lastNl}";
    }

    internal static (int Index, int Length) FindRegexPosition(
        string haystack, string needle, int selectionStart, int selectionLength, bool forward,
        int lastZeroWidthMatchIndex, string? lastZeroWidthNeedle)
    {
        var opts = RegexOptions.IgnoreCase | RegexOptions.CultureInvariant | RegexOptions.Multiline;
        if (!forward) opts |= RegexOptions.RightToLeft;
        var rx = new Regex(needle, opts, TimeSpan.FromMilliseconds(500));

        int selStart = Math.Clamp(selectionStart, 0, haystack.Length);
        bool repeatZeroWidth = selectionLength == 0 && lastZeroWidthMatchIndex == selStart && string.Equals(lastZeroWidthNeedle, needle, StringComparison.Ordinal);

        if (forward)
        {
            int start = selStart + (selectionLength > 0 ? selectionLength : (repeatZeroWidth ? 1 : 0));
            var m = start <= haystack.Length ? rx.Match(haystack, start) : Match.Empty;
            if (!m.Success && start > 0) m = rx.Match(haystack, 0);
            return m.Success ? (m.Index, m.Length) : (-1, 0);
        }
        int backStart = selStart - (repeatZeroWidth ? 1 : 0);
        var bm = backStart >= 0 ? rx.Match(haystack, backStart) : Match.Empty;
        if (!bm.Success) bm = rx.Match(haystack, haystack.Length);
        return bm.Success ? (bm.Index, bm.Length) : (-1, 0);
    }

    private void ClearZeroWidthMatch() { _lastZeroWidthRegexMatchIndex = -1; _lastZeroWidthRegexNeedle = null; }

    public int FindInTextEditor(string? query = null, bool forward = true, bool? useRegex = null)
    {
        string needle = query ?? jassSearchBox.Text;
        if (string.IsNullOrEmpty(needle)) { Status("請先輸入要搜尋的關鍵字。"); return -1; }
        string haystack = textEditor.Text ?? string.Empty;
        if (haystack.Length == 0) { Status($"找不到「{needle}」。"); return -1; }

        int idx = -1, matchLen = needle.Length;
        if (useRegex ?? (jassRegexBox?.IsChecked == true))
        {
            try
            {
                var found = FindRegexPosition(haystack, needle, textEditor.SelectionStart, textEditor.SelectionLength, forward, _lastZeroWidthRegexMatchIndex, _lastZeroWidthRegexNeedle);
                idx = found.Index; matchLen = found.Length;
                if (idx >= 0 && matchLen == 0) { _lastZeroWidthRegexMatchIndex = idx; _lastZeroWidthRegexNeedle = needle; }
                else ClearZeroWidthMatch();
            }
            catch (ArgumentException ex) { ClearZeroWidthMatch(); Status("正則表達式語法無效：" + ex.Message); return -1; }
            catch (RegexMatchTimeoutException) { ClearZeroWidthMatch(); Status("正則搜尋逾時，請簡化搜尋條件。"); return -1; }
        }
        else
        {
            ClearZeroWidthMatch();
            if (needle.Length > haystack.Length) { Status($"找不到「{needle}」。"); return -1; }
            if (forward)
            {
                int start = Math.Clamp(textEditor.SelectionStart + Math.Max(0, textEditor.SelectionLength), 0, haystack.Length);
                idx = haystack.IndexOf(needle, start, StringComparison.OrdinalIgnoreCase);
                if (idx < 0 && start > 0) idx = haystack.IndexOf(needle, 0, StringComparison.OrdinalIgnoreCase);
            }
            else
            {
                int start = textEditor.SelectionStart - 1;
                idx = start >= 0 ? haystack.LastIndexOf(needle, Math.Min(start, haystack.Length - 1), StringComparison.OrdinalIgnoreCase) : -1;
                if (idx < 0) idx = haystack.LastIndexOf(needle, haystack.Length - 1, StringComparison.OrdinalIgnoreCase);
            }
        }

        if (idx < 0) { Status($"找不到「{needle}」。"); return -1; }
        idx = Math.Clamp(idx, 0, haystack.Length);
        textEditor.Focus();
        textEditor.Select(idx, Math.Clamp(matchLen, 0, haystack.Length - idx));
        try { int lineIdx = textEditor.GetLineIndexFromCharacterIndex(idx); if (lineIdx >= 0) textEditor.ScrollToLine(lineIdx); } catch { }
        Status($"已找到「{needle}」（字元位置 {idx}）");
        return idx;
    }

    public int GoToLineInTextEditor(int lineNumber)
    {
        string text = textEditor.Text ?? string.Empty;
        if (lineNumber < 1) lineNumber = 1;
        int currentLine = 1, lineStart = 0, i = 0;
        while (i < text.Length && currentLine < lineNumber) { if (text[i++] == '\n') { currentLine++; lineStart = i; } }
        int lineEnd = lineStart;
        while (lineEnd < text.Length && text[lineEnd] is not ('\r' or '\n')) lineEnd++;
        int totalLines = currentLine;
        for (int k = i; k < text.Length; k++) if (text[k] == '\n') totalLines++;
        textEditor.Focus();
        textEditor.Select(lineStart, Math.Max(0, lineEnd - lineStart));
        try { textEditor.ScrollToLine(Math.Max(0, currentLine - 1)); } catch { }
        Status($"已跳至第 {currentLine} / {totalLines} 行");
        return lineStart;
    }

    private void FindNextJass_Click(object sender, RoutedEventArgs e) => FindInTextEditor(jassSearchBox.Text, forward: true);
    private void FindPrevJass_Click(object sender, RoutedEventArgs e) => FindInTextEditor(jassSearchBox.Text, forward: false);

    private void GotoJassLine_Click(object sender, RoutedEventArgs e)
    {
        if (int.TryParse(jassLineBox.Text.Trim(), NumberStyles.Integer, CultureInfo.InvariantCulture, out int line) && line > 0) GoToLineInTextEditor(line);
        else Status("請輸入有效的正整數行號。");
    }

    private void JassSearchBox_PreviewKeyDown(object sender, KeyEventArgs e)
    {
        if (e.Key != Key.Enter) return;
        FindInTextEditor(jassSearchBox.Text, forward: !Keyboard.Modifiers.HasFlag(ModifierKeys.Shift));
        e.Handled = true;
    }

    private void JassLineBox_PreviewKeyDown(object sender, KeyEventArgs e)
    {
        if (e.Key != Key.Enter) return;
        GotoJassLine_Click(sender, e);
        e.Handled = true;
    }

    private void TextEditor_PreviewKeyDown(object sender, KeyEventArgs e)
    {
        if (e.Key == Key.F && Keyboard.Modifiers == ModifierKeys.Control) { jassSearchBox.Focus(); jassSearchBox.SelectAll(); e.Handled = true; }
        else if (e.Key == Key.G && Keyboard.Modifiers == ModifierKeys.Control) { jassLineBox.Focus(); jassLineBox.SelectAll(); e.Handled = true; }
        else if (e.Key == Key.S && Keyboard.Modifiers == ModifierKeys.Control) { if (!IsBusy) SaveText_Click(sender, new RoutedEventArgs()); e.Handled = true; }
        else if (e.Key == Key.F3) { FindInTextEditor(jassSearchBox.Text, forward: !Keyboard.Modifiers.HasFlag(ModifierKeys.Shift)); e.Handled = true; }
    }

    private void Files_DragOver(object sender, DragEventArgs e)
    {
        bool hasFileDrop = e.Data.GetDataPresent(DataFormats.FileDrop);
        e.Effects = !IsBusy && hasFileDrop ? DragDropEffects.Copy : DragDropEffects.None;
        if (hasFileDrop) e.Handled = true;
    }

    private async void Files_Drop(object sender, DragEventArgs e)
    {
        if (IsBusy || e.Data.GetData(DataFormats.FileDrop) is not string[] { Length: > 0 } paths) return;
        if (paths.Length == 1 && File.Exists(paths[0]) && Path.GetExtension(paths[0]).ToLowerInvariant() is ".mpq" or ".w3x" or ".w3m" or ".w3n")
        {
            await OpenArchiveAsync(paths[0], forceVersionBox.IsChecked == true);
        }
        else
        {
            try
            {
                if (RequireEditor().ReadOnly) { Status("目前為唯讀模式，請先關閉「唯讀」。"); e.Handled = true; return; }
                var files = paths.SelectMany(p => Directory.Exists(p) ? MapResourcePack.FolderFiles(p) : [(LocalPath: p, ArchiveName: Path.GetFileName(p))]).ToArray();
                await ImportArchiveFilesAsync("正在匯入拖曳檔案…", files);
            }
            catch (Exception ex) { ShowError(ex); }
        }
        e.Handled = true;
    }

    private void DisposeResources()
    {
        try { _capture?.Dispose(); } catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { } finally { _capture = null; }
        try { _editor?.Dispose(); } catch { } finally { _editor = null; }
    }

    public void Dispose()
    {
        _disposed = true;
        _work?.Cancel();
        if (!IsBusy) DisposeResources();
    }
}
