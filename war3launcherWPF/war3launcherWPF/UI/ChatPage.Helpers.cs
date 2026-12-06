using System;
using System.Linq;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Data;
using System.Windows.Input;
using war3launcherWPF.Config;

namespace war3launcherWPF;

public partial class ChatPage
{
    private static readonly (string Label, string KeyValue)[] MouseQuickKeyOptions =
    {
        ("設定為：滾輪向上 (WheelDown)", "WheelDown"),
        ("設定為：滾輪向下 (WheelUp)", "WheelUp"),
        ("設定為：MButton（滑鼠中鍵）", "MButton"),
        ("設定為：XButton1（滑鼠側鍵 1）", "XButton1"),
        ("設定為：XButton2（滑鼠側鍵 2）", "XButton2")
    };

    private TextBox? _lastFocusedTextBox;

    private static bool TryCaptureSharedChatKey(object sender, Key key, ModifierKeys modifiers, KeyEventArgs e)
    {
        if (sender is not TextBox { DataContext: SharedChatBinding { Backend: 1 or 2 } shared } box)
            return false;

        if (modifiers == ModifierKeys.None && key is not (>= Key.F1 and <= Key.F12) && key is not (>= Key.NumPad0 and <= Key.NumPad9))
            return false;

        string? formatted = HotkeyBoxBehavior.FormatKeyStroke(key, modifiers);
        if (string.IsNullOrEmpty(formatted))
            return false;

        var parsed = WfeCommandBinding.Parse(formatted);
        if (parsed.Code == 0 || parsed.Code is 0x10 or 0x11 or 0x12 || (shared.Backend == 2 && parsed.Code is <= 6 or > 255))
            return false;

        shared.Key = formatted;
        box.Text = formatted;
        e.Handled = true;
        return true;
    }

    private void CaptureMouseKey(object sender, MouseButtonEventArgs e)
    {
        if (sender is not TextBox { DataContext: SharedChatBinding { Backend: 1 } binding } box) return;
        if (CatalogUiHelpers.ResolveMouseButtonKeyName(e.ChangedButton) is not string buttonName) return;
        string formatted = CatalogUiHelpers.FormatModifierPrefix(Keyboard.Modifiers) + buttonName;
        binding.Key = formatted;
        box.Text = formatted;
        box.Focus();
        e.Handled = true;
    }

    private void KeyBox_ContextMenuOpening(object sender, ContextMenuEventArgs e)
    {
        if (sender is not TextBox { DataContext: SharedChatBinding { Backend: 1 } binding } box) return;
        var items = new (string? Header, Action? OnClick)[MouseQuickKeyOptions.Length];
        for (int i = 0; i < MouseQuickKeyOptions.Length; i++)
        {
            var (label, keyVal) = MouseQuickKeyOptions[i];
            items[i] = (label, () =>
            {
                binding.Key = keyVal;
                box.Text = keyVal;
                box.GetBindingExpression(TextBox.TextProperty)?.UpdateSource();
            });
        }
        box.ContextMenu = CatalogUiHelpers.BuildContextMenu(items);
    }

    private void TextBoxTarget_GotFocus(object sender, RoutedEventArgs e)
    {
        if (sender is TextBox box) _lastFocusedTextBox = box;
    }

    public void InsertVariableToken(string token)
    {
        if (string.IsNullOrEmpty(token)) return;
        if (_lastFocusedTextBox is { IsLoaded: true, DataContext: SharedChatBinding { Backend: 2 } })
        {
            CatalogUiHelpers.InsertTextAtCaret(_lastFocusedTextBox, token);
            return;
        }
        var targetBinding = _state.Bindings.FirstOrDefault(b => b.Backend == 2);
        if (targetBinding == null)
        {
            targetBinding = new SharedChatBinding { Backend = 2, Name = "單位資訊", Key = "Alt+E", Text = "" };
            _state.Bindings.Add(targetBinding);
        }
        targetBinding.Text = (targetBinding.Text ?? string.Empty) + token;
    }

    private void InsertUnitVar_Click(object sender, RoutedEventArgs e)
    {
        if (sender is FrameworkElement { Tag: string token })
            InsertVariableToken(token);
    }

    private void InsertLauncherVar_Click(object sender, RoutedEventArgs e)
    {
        if (sender is not FrameworkElement { Tag: string token } || string.IsNullOrEmpty(token))
            return;

        TextBox targetBox = _lastFocusedTextBox is { IsLoaded: true } focused &&
                            (ReferenceEquals(focused, messageBox) || focused.DataContext is SharedChatBinding { Backend: 0 })
            ? focused
            : messageBox;

        CatalogUiHelpers.InsertTextAtCaret(targetBox, token);
    }

    private void ChatFilter_Changed(object sender, SelectionChangedEventArgs e)
    {
        if (IsLoaded) ApplyBindingsViewFilter();
    }

    private void ChatFilterText_Changed(object sender, TextChangedEventArgs e) => ApplyBindingsViewFilter();
    private void ClearChatFilter_Click(object sender, RoutedEventArgs e) => ResetChatFilter();

    public void ResetChatFilter()
    {
        if (chatCategoryFilterBox != null) chatCategoryFilterBox.SelectedIndex = 0;
        chatKeywordFilterBox?.Clear();
        ApplyBindingsViewFilter();
    }

    public void ApplyBindingsViewFilter()
    {
        var view = _state?.Bindings != null ? CollectionViewSource.GetDefaultView(_state.Bindings) : null;
        if (view == null) return;

        int catIdx = chatCategoryFilterBox?.SelectedIndex ?? 0;
        string kw = chatKeywordFilterBox?.Text?.Trim() ?? string.Empty;
        if (catIdx <= 0 && kw.Length == 0)
        {
            view.Filter = null;
            return;
        }

        static bool Has(string? s, string term) => !string.IsNullOrEmpty(s) && s.Contains(term, StringComparison.OrdinalIgnoreCase);

        view.Filter = obj =>
        {
            if (obj is not SharedChatBinding b) return true;
            bool catOk = catIdx switch
            {
                1 => b.Backend == 0,
                2 => b.Backend == 1,
                3 => Has(b.Category, "密碼") || Has(b.Category, "攻略") || Has(b.Name, "密碼"),
                _ => true
            };
            return catOk && (kw.Length == 0 || Has(b.Name, kw) || Has(b.Category, kw) || Has(b.Key, kw) || Has(b.Text, kw));
        };
    }
}
