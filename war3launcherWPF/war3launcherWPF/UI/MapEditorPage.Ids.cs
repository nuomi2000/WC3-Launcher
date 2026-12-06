using System.Collections.ObjectModel;
using System.ComponentModel;
using System.Globalization;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Data;
using System.Windows.Input;
using war3launcherWPF.Services;

namespace war3launcherWPF;

public partial class MapEditorPage
{
    // The real export buttons share the same destination picker; fixtures can
    // select their own files without opening an interactive file dialog.
    internal Func<string, string, string?> ExportDestinationSelector { get; set; } = null!;
    public ObservableCollection<MapObjectIdEntry> ObjectIds { get; } = new();
    public ICollectionView IdsView { get; }
    private bool FilterId(object item)
    {
        if (item is not MapObjectIdEntry entry) return false;
        string query = idSearch?.Text.Trim() ?? "";
        string kind = (idKindBox?.SelectedItem as ComboBoxItem)?.Content as string ?? "全部類型";
        return (kind == "全部類型" || entry.Kind == kind) && (query.Length == 0 ||
            new[] { entry.Id, entry.Name, entry.HeroTitle, entry.Description, entry.BaseId, entry.HexId, entry.DecimalId.ToString(CultureInfo.InvariantCulture) }
                .Any(value => value.Contains(query, StringComparison.OrdinalIgnoreCase)));
    }
    private void IdFilter_Changed(object sender, RoutedEventArgs e)
    {
        if (idSearch == null || idKindBox == null) return;
        IdsView.Refresh(); UpdateIdCount();
    }
    private void UpdateIdCount() => idCountText.Text = $"{IdsView.Cast<MapObjectIdEntry>().Count():N0} / {ObjectIds.Count:N0} 個物件";
    private void ClearObjectIds()
    {
        ObjectIds.Clear(); idDetailsBox.Clear(); idWarningsText.Text = ""; idWarningsText.Visibility = Visibility.Collapsed;
        UpdateIdCount();
    }
    public async Task ExtractObjectIdsAsync()
    {
        await RunAsync("正在提取物件 ID…", async token => {
            var editor = RequireEditor();
            int codePage = idCodePageBox.SelectedIndex switch { 1 => 54936, 2 => 950, _ => 0 };
            var result = await Task.Run(() => MapObjectIds.Extract(editor, token, codePage), token);
            if (_disposed) return;
            ObjectIds.Clear(); foreach (var entry in result.Entries) ObjectIds.Add(entry);
            IdsView.Refresh(); UpdateIdCount(); idDetailsBox.Clear();
            idWarningsText.Text = result.Warnings.Count == 0 ? "" : "部分資源未能讀取：\n" + string.Join("\n", result.Warnings);
            idWarningsText.Visibility = result.Warnings.Count == 0 ? Visibility.Collapsed : Visibility.Visible;
            Status($"已分析 {result.FilesRead} 個資源，提取 {result.Entries.Count:N0} 個物件" +
                (result.Warnings.Count == 0 ? "。" : $"；{result.Warnings.Count} 個資源有問題，詳見頁面說明。"));
        }, true);
    }
    private async void ExtractIds_Click(object sender, RoutedEventArgs e) => await ExtractObjectIdsAsync();
    private void IdSelection_Changed(object sender, SelectionChangedEventArgs e)
    {
        if (idsGrid.SelectedItem is not MapObjectIdEntry entry) { idDetailsBox.Clear(); return; }
        idDetailsBox.Text = $"{entry.Name} ({entry.JassId})\n" +
            (entry.HeroTitle.Length == 0 ? "" : $"英雄稱謂：{entry.HeroTitle}\n") +
            $"{entry.Description}\n\n{entry.Kind} · 十進位：{entry.DecimalId} · {entry.HexId} · 語系：{entry.Locale}\n" +
            $"基底 ID：{entry.BaseId}\n來源：{entry.Sources}";
    }
    private void CopyIds(bool jass)
    {
        var selected = idsGrid.SelectedItems.Cast<MapObjectIdEntry>().ToArray();
        if (selected.Length == 0) { Status("請先選取物件。"); return; }
        try { Clipboard.SetText(string.Join(Environment.NewLine, selected.Select(entry => jass ? entry.JassId : entry.Id))); Status($"已複製 {selected.Length} 個 ID。"); }
        catch (ExternalException ex) { ShowError(ex); }
    }
    private void CopyIds_Click(object sender, RoutedEventArgs e) => CopyIds(false);
    private void CopyJassIds_Click(object sender, RoutedEventArgs e) => CopyIds(true);
    private void Ids_KeyDown(object sender, KeyEventArgs e)
    {
        if (e.Key == Key.C && Keyboard.Modifiers == ModifierKeys.Control) { CopyIds(false); e.Handled = true; }
    }
    internal static string FormatTsvRow(MapObjectIdEntry row) =>
        string.Join("\t", new[] { row.Kind, row.Id, row.Name, row.HeroTitle }.Select(s => (s ?? string.Empty).Replace("\r\n", " ").Replace('\r', ' ').Replace('\n', ' ').Replace('\t', ' ')));
    private async void ExportIds_Click(object sender, RoutedEventArgs e)
    {
        var rows = IdsView.Cast<MapObjectIdEntry>().ToArray();
        if (rows.Length == 0) { Status("請先提取物件 ID，或調整篩選條件。"); return; }
        if (ExportDestinationSelector("HTML 報表|*.htm;*.html|CSV 表格|*.csv|文字列表|*.txt", "魔獸ID.htm") is not { } path) return;
        string map = _editor == null ? "" : Path.GetFileName(_editor.FilePath);
        string? mapPath = _editor?.FilePath;
        await RunAsync("正在匯出 ID 列表…", async token => {
            await Task.Run(() => {
                string text = Path.GetExtension(path).ToLowerInvariant() switch {
                    ".csv" => MapObjectIds.Csv(rows),
                    ".txt" => string.Join(Environment.NewLine, rows.Select(FormatTsvRow)),
                    _ => MapObjectIds.Html(rows, map)
                };
                MapFileExport.WriteText(path, text, new UTF8Encoding(true), mapPath);
            }, token);
            if (_disposed) return;
            Status($"已匯出目前篩選的 {rows.Length:N0} 個物件至 {path}");
        });
    }
}
