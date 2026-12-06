using System.Globalization;
using System.IO;
using System.Windows;
using System.Windows.Controls;
using war3launcherWPF.Services;

namespace war3launcherWPF;

public partial class MapEditorPage
{
    private void PlatformMode_Changed(object sender, SelectionChangedEventArgs e)
    {
        // SelectionChanged can fire before the following XAML controls exist.
        if (platformModeDescription == null || platform11Panel == null) return;
        bool official = platformModeBox.SelectedIndex == 0, eleven = platformModeBox.SelectedIndex == 1;
        platformLevelPanel.Visibility = platformModeBox.SelectedIndex == 3 ? Visibility.Collapsed : Visibility.Visible;
        platformExtraPanel.Visibility = platformRolePanel.Visibility = platformGuildPanel.Visibility =
            official ? Visibility.Visible : Visibility.Collapsed;
        platform11Panel.Visibility = eleven ? Visibility.Visible : Visibility.Collapsed;
        platformModeDescription.Text = platformModeBox.SelectedIndex switch
        {
            0 => "替換八個已知平台 native：地圖等級、商城、額外資料、公會、RPG 大廳與伺服器錯誤碼。",
            1 => "調整計費／狀態查詢回傳。可另選原工具的全部存檔整數與玩家離場處理規則。",
            3 => "DzAPI_Map_SaveServerValue 回傳 true；DzAPI_Map_GetServerValue 回傳 null；DzAPI_Map_Stat_SetStat 清空函式內容。保留原有參數，只修改這三個介面。",
            _ => "強制模式會替換 Dz、EX、Request 開頭的 native。布林為 true、整數為指定值、實數為 99.0，其餘支援的型別為 null 或無回傳；可能使地圖功能缺失或崩潰。"
        };
    }

    private MapPlatformOptions ReadPlatformOptions()
    {
        static int Number(TextBox box, string name)
        {
            if (!int.TryParse(box.Text.Trim(), NumberStyles.AllowLeadingSign, CultureInfo.InvariantCulture, out int value))
                throw new ArgumentException(name + "須為 -2147483648 至 2147483647 的整數。");
            return value;
        }
        return new()
        {
            Mode = (MapPlatformMode)platformModeBox.SelectedIndex,
            MapLevel = platformModeBox.SelectedIndex == 3 ? 99 : Number(platformLevelBox, "地圖等級"),
            ExtraInteger = platformModeBox.SelectedIndex == 0 ? Number(platformExtraBox, "額外整數") : 99,
            GuildRole = platformModeBox.SelectedIndex == 0 ? Number(platformRoleBox, "公會職務") : 0,
            GuildName = platformGuildBox.Text,
            RewriteAllStoredIntegers = platformAllStoredBox.IsChecked == true,
            RemovePlayerDefeatCalls = platformDefeatBox.IsChecked == true
        };
    }

    // Called on the UI thread; the click handler serializes this through RunAsync.
    // Analysis is read-only. Only the existing SaveText action commits the draft.
    public async Task<MapPlatformPreview> CreatePlatformPreviewAsync(MapPlatformOptions options,
        CancellationToken cancellation = default)
    {
        var editor = RequireEditor();
        var entry = FindMapScriptEntry();
        string name = entry?.Name ?? "war3map.j";
        uint locale = entry?.Locale ?? 0;
        var bytes=await Task.Run(()=>editor.ReadEntry(name,locale,16*1024*1024),cancellation);
        if (_disposed) throw new OperationCanceledException(cancellation);
        var document=MapTextDocument.Decode(bytes);
        var preview = await Task.Run(() => MapPlatformCompatibility.Analyze(document, options, cancellation), cancellation);
        if (_disposed) throw new OperationCanceledException(cancellation);
        cancellation.ThrowIfCancellationRequested();
        if (preview.Changes.Count == 0)
        {
            platformResultText.Text = "未找到此模式可修改的宣告或呼叫。原地圖與現有文字草稿均保留。";
            platformChangesBox.Clear();
            return preview;
        }
        _document = document; _textEntry = entry; textEntryBox.Text = name;
        AnchorText(name,locale,bytes);
        _originalText = document.Text;
        textEditor.Text = preview.Text; _textDirty = true; textEncodingBox.SelectedIndex = 0;
        RefreshScriptOutline();
        platformViewDraftButton.IsEnabled = true;
        platformResultText.Text = $"已產生 {preview.Changes.Count:N0} 處修改 · {name} · 語系 {locale} · {document.EncodingDescription}。尚未保存。";
        platformChangesBox.Text = string.Join(Environment.NewLine, preview.Changes.Select(c => $"第 {c.Line} 行 · {c.Function}{Environment.NewLine}  {c.Description}"));
        Status("平台相容預覽已產生。到「文字編輯」檢查內容，關閉唯讀後按「保存至地圖」。");
        return preview;
    }
    private static bool IsMapScript(string name) => MapScriptSource.IsScript(name);

    private async void PlatformPreview_Click(object sender, RoutedEventArgs e)
    {
        if (!DiscardDraft()) return;
        MapPlatformOptions options;
        try { options = ReadPlatformOptions(); }
        catch (Exception ex) { platformResultText.Text = ex.Message; return; }
        await RunAsync("正在分析平台相容規則…", async token => { await CreatePlatformPreviewAsync(options, token); }, true);
    }
    private void PlatformViewDraft_Click(object sender, RoutedEventArgs e) => scriptTabs.SelectedIndex = 0;
    private void ResetPlatformPreview()
    {
        platformChangesBox.Clear();
        platformViewDraftButton.IsEnabled = false;
        platformResultText.Text = @"尚未分析。支援 war3map.j 與 Scripts\war3map.j；不修改伺服器資料。";
        PlatformMode_Changed(this, null!);
    }
}
