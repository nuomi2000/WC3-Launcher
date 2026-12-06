using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using war3launcherWPF.Services;

namespace war3launcherWPF;

public partial class MapEditorPage
{
    private MapIdConversion? _idConversion;
    private bool _updatingIdConverter;
    private void SetIdConversion(MapIdConversion result)
    {
        _updatingIdConverter = true;
        try {
            idRawcodeBox.Text = result.RawcodeText; idDecimalBox.Text = result.DecimalText; idHexBox.Text = result.HexText;
            idSignedBox.Text = result.SignedText; idJassLiteralBox.Text = result.JassLiteral;
        } finally { _updatingIdConverter = false; }
        _idConversion = result; SetIdCopyEnabled(true);
        idConvertStatusText.Text = result.HasPrintableId ? "已轉換。物件 ID 區分大小寫。" :
            @"已轉換。此數值含特殊位元組，以 \xNN 顯示；JASS 可使用下方十六進位整數。";
    }
    private void SetIdCopyEnabled(bool enabled)
    {
        if (copyRawcodeButton == null) return;
        copyRawcodeButton.IsEnabled = copyDecimalButton.IsEnabled = copyHexButton.IsEnabled = copyJassLiteralButton.IsEnabled = enabled;
    }
    private void IdConvertInput_Changed(object sender, TextChangedEventArgs e)
    {
        if (_updatingIdConverter || idConvertStatusText == null) return;
        _updatingIdConverter = true;
        try {
            if (sender != idRawcodeBox) idRawcodeBox.Clear();
            if (sender != idDecimalBox) idDecimalBox.Clear();
            if (sender != idHexBox) idHexBox.Clear();
            idSignedBox.Clear(); idJassLiteralBox.Clear();
        } finally { _updatingIdConverter = false; }
        _idConversion = null; SetIdCopyEnabled(false);
        idConvertStatusText.Text = "輸入後按該欄的「轉換」，或按 Enter。";
    }
    private void ConvertId(Func<MapIdConversion> convert)
    {
        try { SetIdConversion(convert()); }
        catch (ArgumentException ex) {
            _idConversion = null; SetIdCopyEnabled(false); idSignedBox.Clear(); idJassLiteralBox.Clear();
            idConvertStatusText.Text = ex.Message;
        }
    }
    private void ConvertRawcode_Click(object sender, RoutedEventArgs e) => ConvertId(() => MapObjectIdConverter.FromRawcode(idRawcodeBox.Text));
    private void ConvertDecimal_Click(object sender, RoutedEventArgs e) => ConvertId(() => MapObjectIdConverter.FromDecimal(idDecimalBox.Text));
    private void ConvertHexId_Click(object sender, RoutedEventArgs e) => ConvertId(() => MapObjectIdConverter.FromHex(idHexBox.Text));
    private void IdConvertInput_KeyDown(object sender, KeyEventArgs e)
    {
        if (e.Key != Key.Enter) return;
        if (sender == idRawcodeBox) ConvertRawcode_Click(sender, e);
        else if (sender == idDecimalBox) ConvertDecimal_Click(sender, e);
        else if (sender == idHexBox) ConvertHexId_Click(sender, e);
        e.Handled = true;
    }
    private void CopyIdConversion_Click(object sender, RoutedEventArgs e)
    {
        if (_idConversion == null || sender is not Button button) return;
        string text = (button.Tag as string) switch {
            "decimal" => _idConversion.DecimalText, "hex" => _idConversion.HexText,
            "jass" => _idConversion.JassLiteral, _ => _idConversion.RawcodeText
        };
        try { Clipboard.SetText(text); idConvertStatusText.Text = "已複製：" + text; }
        catch (ExternalException ex) { idConvertStatusText.Text = "無法使用剪貼簿：" + ex.Message; }
    }
    private void SelectedIdConverter_Click(object sender, RoutedEventArgs e)
    {
        if (idsGrid.SelectedItem is not MapObjectIdEntry entry) { Status("請先選取要轉換的物件。"); return; }
        SetIdConversion(MapObjectIdConverter.FromRawcode(entry.Id)); editorTabs.SelectedIndex = 7;
    }
    private void ClearIdConverter_Click(object sender, RoutedEventArgs e)
    {
        _updatingIdConverter = true;
        try { idRawcodeBox.Clear(); idDecimalBox.Clear(); idHexBox.Clear(); idSignedBox.Clear(); idJassLiteralBox.Clear(); }
        finally { _updatingIdConverter = false; }
        _idConversion = null; SetIdCopyEnabled(false); idConvertStatusText.Text = "輸入物件 ID、十進位或十六進位數值即可轉換。";
    }
}
