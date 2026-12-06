using System.Linq;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;

namespace war3launcherWPF;

public enum HotkeyCaptureMode
{
    None = 0,
    Simple = 1,
    Full = 2
}

public static class HotkeyBoxBehavior
{
    private static readonly (string? Header, string? Value)[] QuickMenuEntries =
    {
        ("清空快捷鍵 (Backspace / Esc)", ""),
        (null, null),
        ("滑鼠側鍵 1 (XButton1)", "XButton1"),
        ("滑鼠側鍵 2 (XButton2)", "XButton2"),
        ("滑鼠中鍵 (MButton)", "MButton"),
        ("滾輪向上 (WheelDown)", "WheelDown"),
        ("滾輪向下 (WheelUp)", "WheelUp"),
        (null, null),
        ("Ctrl（輔助鍵）", "Ctrl"),
        ("Alt（輔助鍵）", "Alt"),
        ("Shift（輔助鍵）", "Shift")
    };

    public static readonly DependencyProperty ModeProperty = DependencyProperty.RegisterAttached(
        "Mode", typeof(HotkeyCaptureMode), typeof(HotkeyBoxBehavior), new PropertyMetadata(HotkeyCaptureMode.None, OnModeChanged));

    public static void SetMode(DependencyObject element, HotkeyCaptureMode value) => element.SetValue(ModeProperty, value);
    public static HotkeyCaptureMode GetMode(DependencyObject element) => (HotkeyCaptureMode)element.GetValue(ModeProperty);

    private static void OnModeChanged(DependencyObject d, DependencyPropertyChangedEventArgs e)
    {
        if (d is not TextBox box) return;
        box.PreviewKeyDown -= OnPreviewKeyDown;
        box.PreviewMouseDown -= OnPreviewMouseDown;

        var mode = (HotkeyCaptureMode)e.NewValue;
        if (mode == HotkeyCaptureMode.None) return;

        InputMethod.SetIsInputMethodEnabled(box, false);
        box.PreviewKeyDown += OnPreviewKeyDown;
        if (mode == HotkeyCaptureMode.Full)
        {
            box.PreviewMouseDown += OnPreviewMouseDown;
            box.ContextMenu ??= CatalogUiHelpers.BuildContextMenu(
                QuickMenuEntries.Select(entry => (entry.Header, entry.Value != null
                    ? (Action)(() => SetBoxText(box, entry.Value))
                    : null)).ToArray());
        }
    }

    private static void OnPreviewMouseDown(object sender, MouseButtonEventArgs e)
    {
        if (sender is not TextBox box) return;
        if (CatalogUiHelpers.ResolveMouseButtonKeyName(e.ChangedButton) is not string buttonName) return;
        SetBoxText(box, CatalogUiHelpers.FormatModifierPrefix(Keyboard.Modifiers) + buttonName);
        box.Focus();
        e.Handled = true;
    }

    private static void OnPreviewKeyDown(object sender, KeyEventArgs e)
    {
        if (sender is not TextBox box) return;
        var mode = GetMode(box);
        if (mode == HotkeyCaptureMode.None) return;

        Key key = e.Key == Key.System ? e.SystemKey : e.Key;
        if (key is Key.Tab or Key.Return or Key.Enter) return;

        if (ApplyKeyStroke(box, key, Keyboard.Modifiers, mode == HotkeyCaptureMode.Full))
            e.Handled = true;
    }

    public static bool ApplyKeyStroke(TextBox box, Key key, ModifierKeys modifiers, bool allowExtended = true)
    {
        if (box == null) return false;
        if (key == Key.Escape || (modifiers == ModifierKeys.None && key is Key.Back or Key.Delete))
        {
            SetBoxText(box, "");
            return true;
        }

        string? formatted = FormatKeyStroke(key, modifiers, allowExtended);
        if (string.IsNullOrEmpty(formatted)) return false;

        SetBoxText(box, formatted);
        return true;
    }

    private static void SetBoxText(TextBox box, string value) => CatalogUiHelpers.SetBoundTextBoxText(box, value);

    public static string? FormatKeyStroke(Key key, ModifierKeys modifiers, bool allowExtended = true)
    {
        if (key is Key.LeftCtrl or Key.RightCtrl or Key.LeftAlt or Key.RightAlt or Key.LeftShift or Key.RightShift or Key.LWin or Key.RWin)
            return null;

        string? baseKey = MapBaseKey(key, allowExtended);
        if (baseKey == null) return null;

        return allowExtended ? CatalogUiHelpers.FormatModifierPrefix(modifiers) + baseKey : baseKey;
    }

    private static string? MapBaseKey(Key key, bool allowExtended)
    {
        if (key is >= Key.A and <= Key.Z) return ((char)('A' + (key - Key.A))).ToString();
        if (key is >= Key.D0 and <= Key.D9) return ((char)('0' + (key - Key.D0))).ToString();
        if (key is >= Key.F1 and <= Key.F12) return "F" + (1 + (key - Key.F1));
        if (key is >= Key.NumPad0 and <= Key.NumPad9)
            return allowExtended ? "NumPad" + (key - Key.NumPad0) : ((char)('0' + (key - Key.NumPad0))).ToString();
        if (!allowExtended) return null;

        return key switch
        {
            Key.Space => "Space",
            Key.Home => "Home",
            Key.End => "End",
            Key.Insert => "Insert",
            Key.Delete => "Delete",
            Key.Back => "Backspace",
            Key.PageUp => "PageUp",
            Key.PageDown => "PageDown",
            Key.Up => "Up",
            Key.Down => "Down",
            Key.Left => "Left",
            Key.Right => "Right",
            _ => null
        };
    }
}
