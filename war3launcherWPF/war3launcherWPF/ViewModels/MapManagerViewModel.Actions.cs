using System.Diagnostics;
using System.IO;
using System.Text;
using System.Text.RegularExpressions;
using System.Windows;
using Microsoft.Win32;
using war3launcherWPF.Services;
using war3launcherWPF.Utils;

namespace war3launcherWPF.ViewModels;

public partial class MapManagerViewModel
{
    private static readonly Regex HiddenHeroTriggerRegex = new(
        @"call\s+TriggerRegisterPlayerChatEvent\s*\(\s*([^,]+)\s*,\s*(Player|ConvertedPlayer)\s*\(\s*(\d+|[A-Za-z_]\w*)\s*\)\s*,\s*""((?:\\.|[^""\\])*)""\s*,\s*(?:true|false)\s*\)",
        RegexOptions.IgnoreCase | RegexOptions.Compiled, TimeSpan.FromSeconds(2));

    private int _isScriptActionRunning;

    private static void ClearReadOnlyIfExists(string path)
    {
        if (File.Exists(path) && (File.GetAttributes(path) & FileAttributes.ReadOnly) != 0)
            File.SetAttributes(path, File.GetAttributes(path) & ~FileAttributes.ReadOnly);
    }

    private static MessageBoxResult ShowDialog(
        string message, string title, MessageBoxImage icon = MessageBoxImage.Error, MessageBoxButton buttons = MessageBoxButton.OK) =>
        WC3.SharedUI.AppDialog.Show(message, title, buttons, icon);

    private static string? PromptSaveFile(string filter, string defaultExt, string fileName)
    {
        var dialog = new SaveFileDialog { Filter = filter, DefaultExt = defaultExt, FileName = fileName };
        return WC3.SharedUI.AppDialog.OnUiThread(() => dialog.ShowDialog()) == true ? dialog.FileName : null;
    }

    private void RunMapAction(MapInfoViewModel? map, string errPrefix, Action<MapInfoViewModel> action, string? logPrefix = null)
    {
        if (map == null) return;
        try { action(map); }
        catch (Exception ex) { ShowDialog($"{errPrefix}{ex.Message}", "錯誤"); if (logPrefix != null) LogError(map.FilePath, $"{logPrefix}{ex.Message}"); }
    }

    private static string[] FormatMapSummaryLines(MapInfoViewModel map) =>
    [
        $"地圖名稱: {map.MapName}", $"檔案名稱: {map.FileName}", $"作者: {map.Author}", $"地圖類型: {map.MapType}",
        $"玩家數量: {map.PlayerCount}", $"檔案大小: {map.FileSize}", $"修改日期: {map.ModifiedDate}", $"檔案路徑: {map.FilePath}"
    ];

    private Task ExportMapInfoAsync() => Task.Run(() =>
    {
        try
        {
            if (PromptSaveFile("CSV 檔案 (*.csv)|*.csv|文字檔案 (*.txt)|*.txt", "csv", $"地圖資訊_{DateTime.Now:yyyyMMdd_HHmmss}") is not { } target) return;
            ExportMapInfoToFile(target);
            StatusText = "地圖資訊已匯出";
        }
        catch (Exception ex) { _logger?.LogError($"匯出地圖資訊失敗：{ex.Message}"); ShowDialog($"匯出失敗: {ex.Message}", "錯誤"); }
    });

    private void ExportMapInfoToFile(string filePath)
    {
        var maps = WC3.SharedUI.AppDialog.OnUiThread(() => AllMaps.ToArray());
        var lines = Path.GetExtension(filePath).Equals(".csv", StringComparison.OrdinalIgnoreCase)
            ? maps.Select(m => string.Join(",", new[] { m.FileName, m.MapName, m.Author, m.MapType, m.PlayerCount, m.FileSize, m.ModifiedDate, m.FilePath }.Select(QuoteCsvField)))
                .Prepend("檔案名稱,地圖名稱,作者,地圖類型,玩家數量,檔案大小,修改日期,檔案路徑")
            : maps.SelectMany(m => FormatMapSummaryLines(m).Concat([$"描述: {m.Description}", new string('-', 50)]));
        MapFileExport.WriteLinesFromMaps(filePath, lines, Encoding.UTF8, maps.Select(m => m.FilePath));
    }

    internal static string QuoteCsvField(string? value)
    {
        string s = value ?? string.Empty;
        if (s.TrimStart() is { Length: > 0 } t && t[0] is '=' or '+' or '-' or '@') s = "'" + s;
        return "\"" + s.Replace("\"", "\"\"") + "\"";
    }

    public async Task<int> ImportMapsAsync(IEnumerable<string> sourcePaths, string? overrideMapsRoot = null)
    {
        string[] sources = sourcePaths?.ToArray() ?? [];
        if (sources.Length == 0) return 0;

        string mapsRoot = !string.IsNullOrWhiteSpace(overrideMapsRoot) ? overrideMapsRoot
            : !string.IsNullOrWhiteSpace(_mapsPath) ? _mapsPath : Path.Combine(GameDirectory.Current, "Maps");
        if (string.IsNullOrWhiteSpace(_mapsPath)) _mapsPath = mapsRoot;
        string downloadDir = Path.Combine(mapsRoot, "Download");

        int imported = await Task.Run(() =>
        {
            RejectLinks(downloadDir);
            Directory.CreateDirectory(downloadDir);
            RejectLinks(downloadDir);

            int count = 0;
            foreach (string src in sources)
            {
                if (string.IsNullOrWhiteSpace(src) || !File.Exists(src) || !MapUserProfileStore.IsPlayableMapExtension(src)) continue;
                string dest = Path.Combine(downloadDir, Path.GetFileName(src));
                if (!string.Equals(Path.GetFullPath(src), Path.GetFullPath(dest), StringComparison.OrdinalIgnoreCase))
                {
                    RejectLinks(dest);
                    if ((File.GetAttributes(src) & FileAttributes.ReparsePoint) != 0 && !MapArchiveEditor.IsCloudSyncReparsePoint(src))
                        throw new IOException("匯入來源地圖不可為符號連結：" + src);

                    string tempPath = $"{dest}.import_{Guid.NewGuid():N}.tmp";
                    try
                    {
                        File.Copy(src, tempPath, true);
                        ClearReadOnlyIfExists(tempPath);
                        RejectLinks(dest);
                        ClearReadOnlyIfExists(dest);
                        File.Move(tempPath, dest, true);
                    }
                    finally { try { if (File.Exists(tempPath)) File.Delete(tempPath); } catch { } }
                }
                count++;
            }
            return count;
        });

        if (imported > 0) { await RefreshListAsync(); StatusText = $"已匯入 {imported} 張地圖至 Maps\\Download"; }
        return imported;
    }

    public async Task<bool> RestoreMapBackupAsync(MapInfoViewModel selectedMap, bool confirm = true)
    {
        if (selectedMap == null || string.IsNullOrWhiteSpace(selectedMap.FilePath)) return false;
        string? sebak = MapArchiveEditor.FindSebakBackupPath(selectedMap.FilePath);
        if (sebak == null)
        {
            if (confirm) ShowDialog("找不到此地圖的 .sebak 備份檔。", "還原備份", MessageBoxImage.Information);
            StatusText = "找不到 .sebak 備份檔";
            return false;
        }
        if (confirm && ShowDialog($"確定要從備份檔「{Path.GetFileName(sebak)}」還原 {selectedMap.FileName} 嗎？",
                "確認還原備份", MessageBoxImage.Question, MessageBoxButton.YesNo) != MessageBoxResult.Yes)
            return false;
        try
        {
            string restored = await Task.Run(() => MapArchiveEditor.RestoreSebakFile(selectedMap.FilePath));
            await RefreshListAsync();
            StatusText = $"已從 {Path.GetFileName(restored)} 還原 {selectedMap.FileName}";
            return true;
        }
        catch (Exception ex) { if (confirm) ShowDialog($"還原備份失敗：{ex.Message}", "錯誤"); StatusText = $"還原備份失敗：{ex.Message}"; return false; }
    }

    private static void OpenExplorerAndSelectFile(string filePath)
    {
        using var _ = Process.Start(new ProcessStartInfo
        {
            FileName = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.Windows), "explorer.exe"),
            Arguments = $"/select,\"{Path.GetFullPath(filePath)}\"",
            UseShellExecute = false
        });
    }

    public void OpenAndSelectFile(MapInfoViewModel selectedMap)
    {
        if (selectedMap == null || !File.Exists(selectedMap.FilePath)) { ShowDialog("找不到檔案。", "錯誤", MessageBoxImage.Warning); return; }
        RunMapAction(selectedMap, "打開檔案位置失敗：", m => OpenExplorerAndSelectFile(m.FilePath));
    }

    public void CopyFilePath(MapInfoViewModel selectedMap) =>
        RunMapAction(selectedMap, "複製失敗: ", m => { Clipboard.SetText(m.FilePath); StatusText = "檔案路徑已複製到剪貼簿"; });

    public void ViewDetails(MapInfoViewModel selectedMap)
    {
        if (selectedMap != null)
            ShowDialog(string.Join(Environment.NewLine, FormatMapSummaryLines(selectedMap).Concat(["", "地圖描述:", selectedMap.Description])),
                "地圖詳細資訊", MessageBoxImage.Information);
    }

    public void DeleteFile(MapInfoViewModel selectedMap)
    {
        if (selectedMap == null || ShowDialog($"確定要刪除檔案 {selectedMap.FileName} 嗎？",
                "確認刪除", MessageBoxImage.Warning, MessageBoxButton.YesNo) != MessageBoxResult.Yes) return;
        RunMapAction(selectedMap, "刪除檔案時發生錯誤: ", m =>
        {
            MapArchiveEditor.RejectExportLinks(m.FilePath);
            ClearReadOnlyIfExists(m.FilePath);
            File.Delete(m.FilePath);
            AllMaps.Remove(m);
            FilterMaps();
        });
    }

    public void ExtractWar3mapJ(MapInfoViewModel selectedMap) => RunMapAction(selectedMap, "提取 war3map.j 檔案時發生錯誤：", m =>
    {
        if (PromptSaveFile("JASS 檔案 (*.j)|*.j|文字檔案 (*.txt)|*.txt|所有檔案 (*.*)|*.*", "j",
                $"war3map_{Path.GetFileNameWithoutExtension(m.FileName)}.j") is not { } savePath) return;

        MapArchiveEditor archive;
        try { archive = new MapArchiveEditor(m.FilePath); }
        catch (Exception ex) { LogError(m.FilePath, $"開啟 MPQ 檔案失敗：{ex.Message}"); ShowDialog($"無法開啟地圖檔案：{ex.Message}", "提取失敗"); return; }

        using (archive)
            try
            {
                using var jassStream = new MemoryStream(MapScriptSource.Read(archive), false);
                MapScriptExport.Write(jassStream, savePath, m.FilePath);
                if (ShowDialog($"已成功提取 war3map.j 檔案到：\n{savePath}\n\n是否要開啟檔案位置？",
                        "提取成功", MessageBoxImage.Information, MessageBoxButton.YesNo) == MessageBoxResult.Yes)
                    OpenExplorerAndSelectFile(savePath);
                StatusText = "war3map.j 檔案提取完成";
            }
            catch (Exception ex)
            {
                LogError(m.FilePath, $"提取 war3map.j 失敗：{ex.Message}");
                string fileList = GetMapFileList(archive), msg = $"無法從地圖中提取 war3map.j 檔案：{ex.Message}\n\n";
                if (ex.Message.Contains("war3map.j"))
                    msg += "可能的原因：\n1. 該地圖沒有自定義 JASS 代碼\n2. 地圖使用了保護措施\n3. war3map.j 檔案被移除或重命名\n\n";
                if (!string.IsNullOrEmpty(fileList)) msg += $"地圖包含的檔案：\n{fileList}";
                ShowDialog(msg, "提取失敗", MessageBoxImage.Warning);
            }
    }, "提取 war3map.j 失敗：");

    private void PresentHiddenHeroCodes(MapInfoViewModel map, List<HiddenHeroCodeViewModel> codes, bool updateStatus)
    {
        if (codes.Count > 0) { ShowHiddenHeroCodes(map, codes); if (updateStatus) StatusText = $"查詢完成，共找到 {codes.Count} 組隱藏英雄密碼"; }
        else { ShowDialog("在該地圖中沒有找到隱藏英雄密碼。", "查詢結果", MessageBoxImage.Information); if (updateStatus) StatusText = "該地圖無隱藏英雄密碼"; }
    }

    public void FindHiddenHeroCodes(MapInfoViewModel selectedMap) => RunMapAction(selectedMap, "查詢隱藏英雄密碼時發生錯誤：", m =>
    {
        using var archive = new MapArchiveEditor(m.FilePath);
        List<HiddenHeroCodeViewModel> codes;
        try { codes = ExtractHiddenHeroCodes(MapScriptSource.ReadText(archive)); }
        catch (Exception ex) { ShowDialog($"無法從地圖中讀取 war3map.j 檔案：{ex.Message}", "讀取失敗", MessageBoxImage.Warning); return; }
        PresentHiddenHeroCodes(m, codes, false);
    }, "查詢隱藏英雄密碼失敗：");

    private static string StripJassLineComments(string jassContent)
    {
        if (string.IsNullOrEmpty(jassContent)) return string.Empty;
        var sb = new StringBuilder(jassContent.Length);
        bool inString = false, escaped = false;
        for (int i = 0; i < jassContent.Length; i++)
        {
            char c = jassContent[i];
            if (inString)
            {
                sb.Append(c);
                if (escaped) escaped = false;
                else if (c == '\\') escaped = true;
                else if (c is '"' or '\r' or '\n') inString = false;
            }
            else if (c == '/' && i + 1 < jassContent.Length && jassContent[i + 1] == '/')
            {
                while (i < jassContent.Length && jassContent[i] is not ('\r' or '\n')) i++;
                if (i < jassContent.Length) sb.Append(jassContent[i]);
            }
            else { if (c == '"') inString = true; sb.Append(c); }
        }
        return sb.ToString();
    }

    internal static List<HiddenHeroCodeViewModel> ExtractHiddenHeroCodes(string jassContent)
    {
        var codeGroups = new Dictionary<string, HiddenHeroCodeViewModel>();
        foreach (Match m in HiddenHeroTriggerRegex.Matches(StripJassLineComments(jassContent)))
        {
            if (m.Groups.Count < 5 || string.IsNullOrWhiteSpace(m.Groups[4].Value)) continue;
            string trig = m.Groups[1].Value.Trim(), pwd = m.Groups[4].Value;
            bool conv = string.Equals(m.Groups[2].Value, "ConvertedPlayer", StringComparison.OrdinalIgnoreCase);
            int pNum = int.TryParse(m.Groups[3].Value.Trim(), out int p) ? (conv ? Math.Max(0, p - 1) : p) : 0;

            if (!codeGroups.TryGetValue(pwd, out var existing))
                codeGroups[pwd] = new() { TriggerVariable = trig, PlayerNumber = pNum, Password = pwd, PlayerNumbers = [pNum] };
            else
            {
                if (!existing.PlayerNumbers.Contains(pNum)) existing.PlayerNumbers.Add(pNum);
                if (existing.TriggerVariable != trig) existing.TriggerVariable += $", {trig}";
            }
        }
        return codeGroups.Values.ToList();
    }

    private async Task RunScriptActionAsync(MapInfoViewModel? selectedMap, string errorLabel, Func<MapInfoViewModel, Task> action)
    {
        if (selectedMap == null) return;
        if (Interlocked.Exchange(ref _isScriptActionRunning, 1) != 0) { StatusText = "地圖腳本作業正在進行中，請稍候…"; return; }
        try { await action(selectedMap); }
        catch (Exception ex) { ShowDialog($"{errorLabel}時發生錯誤：{ex.Message}", "錯誤"); LogError(selectedMap.FilePath, $"{errorLabel}失敗：{ex.Message}"); }
        finally { Interlocked.Exchange(ref _isScriptActionRunning, 0); }
    }

    public Task ExtractWar3mapJAsync(MapInfoViewModel selectedMap) =>
        RunScriptActionAsync(selectedMap, "提取 war3map.j ", map => Task.Run(() => ExtractWar3mapJ(map)));

    public Task FindHiddenHeroCodesAsync(MapInfoViewModel selectedMap) => RunScriptActionAsync(selectedMap, "查詢隱藏英雄密碼", async map =>
    {
        StatusText = "正在讀取地圖腳本並查詢隱藏英雄密碼…";
        var (codes, readError) = await Task.Run(() =>
        {
            try { using var archive = new MapArchiveEditor(map.FilePath); return (ExtractHiddenHeroCodes(MapScriptSource.ReadText(archive)), (string?)null); }
            catch (Exception ex) { return (new List<HiddenHeroCodeViewModel>(), ex.Message); }
        });
        if (readError != null) { ShowDialog($"無法從地圖中讀取 war3map.j 檔案：{readError}", "讀取失敗", MessageBoxImage.Warning); StatusText = "讀取 war3map.j 失敗"; return; }
        PresentHiddenHeroCodes(map, codes, true);
    });

    private void ShowHiddenHeroCodes(MapInfoViewModel map, List<HiddenHeroCodeViewModel> codes)
    {
        var w = new HiddenHeroCodeWindow(map, codes, (lbl, pwd) => AddQuickChatRequested?.Invoke(lbl, pwd))
            { NoteSavedCallback = () => MapNoteChanged?.Invoke(map.FilePath) };
        if (Application.Current?.MainWindow is { IsVisible: true } owner && owner != w) w.Owner = owner;
        else w.WindowStartupLocation = WindowStartupLocation.CenterScreen;
        w.ShowDialog();
    }
}
