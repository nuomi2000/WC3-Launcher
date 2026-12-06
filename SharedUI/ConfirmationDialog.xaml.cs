using System;
using System.Threading;
using System.Threading.Tasks;
using System.Windows;
using System.Linq;
using System.Windows.Media.Imaging;

namespace WC3.SharedUI;

public partial class ConfirmationDialog : Window
{
    private static BitmapImage? s_cachedIcon;
    public MessageBoxResult? CustomResult { get; private set; }
    public ConfirmationDialog(string heading, string message, string confirm = "確認", string cancel = "取消")
    {
        InitializeComponent();
        MouseLeftButtonDown += (_, e) => { if (e.ButtonState == System.Windows.Input.MouseButtonState.Pressed) try { DragMove(); } catch { } };
        string? assemblyName = GetType().Assembly.GetName().Name;
        Resources.MergedDictionaries.Add(new ResourceDictionary
        {
            Source = new Uri($"/{assemblyName};component/Themes/Theme.xaml", UriKind.Relative)
        });
        Title = heading;
        if (s_cachedIcon == null)
        {
            var icon = new BitmapImage(new Uri($"pack://application:,,,/{assemblyName};component/Themes/AppIcon.png"));
            if (icon.CanFreeze) icon.Freeze();
            s_cachedIcon = icon;
        }
        Icon = s_cachedIcon;
        appImage.Source = s_cachedIcon;
        messageScroll.MaxHeight = Math.Max(100, Math.Min(420, SystemParameters.WorkArea.Height - 240));
        headingText.Text = heading;
        messageText.Text = message;
        confirmButton.Content = confirm;
        cancelButton.Content = cancel;
        Loaded += (_, _) => { if (cancelButton.IsVisible) cancelButton.Focus(); else confirmButton.Focus(); };
    }
    public static ConfirmationDialog CreateMessage(string heading, string message, MessageBoxButton buttons)
    {
        var dialog = new ConfirmationDialog(heading, message);
        if (buttons == MessageBoxButton.OK)
        {
            dialog.cancelButton.Visibility = Visibility.Collapsed;
            dialog.cancelButton.IsDefault = false;
            dialog.cancelButton.IsCancel = false;
            dialog.confirmButton.Content = "確定";
            dialog.confirmButton.IsDefault = true;
            dialog.confirmButton.IsCancel = true;
        }
        else if (buttons == MessageBoxButton.YesNo)
        {
            dialog.confirmButton.Content = "是";
            dialog.cancelButton.Content = "否";
        }
        else if (buttons == MessageBoxButton.YesNoCancel)
        {
            dialog.confirmButton.Content = "是";
            dialog.noButton.Visibility = Visibility.Visible;
            dialog.cancelButton.Content = "取消";
        }
        else if (buttons != MessageBoxButton.OKCancel) throw new ArgumentOutOfRangeException(nameof(buttons));
        return dialog;
    }
    public static bool Ask(Window? owner, string heading, string message, string confirm = "確認", string cancel = "取消") =>
        AppDialog.OnUiThread(() => AppDialog.ShowModal(new ConfirmationDialog(heading, message, confirm, cancel), owner));
    private void Confirm_Click(object sender, RoutedEventArgs e) { CustomResult = MessageBoxResult.Yes; DialogResult = true; }
    private void No_Click(object sender, RoutedEventArgs e) { CustomResult = MessageBoxResult.No; DialogResult = false; }
    private void Cancel_Click(object sender, RoutedEventArgs e) { CustomResult = MessageBoxResult.Cancel; DialogResult = false; }
}

// All application messages use the same dialog shell, including startup errors and worker callbacks.
public static class AppDialog
{
    internal static Func<string, string, MessageBoxButton, MessageBoxImage, MessageBoxResult?>? Override { get; set; }
    internal static T OnUiThread<T>(Func<T> action)
    {
        var dispatcher = Application.Current?.Dispatcher;
        if (dispatcher == null)
        {
            if (Thread.CurrentThread.GetApartmentState() != ApartmentState.STA)
                return default!;
            return action();
        }
        if (dispatcher.HasShutdownStarted || dispatcher.HasShutdownFinished)
            return default!;
        if (dispatcher.CheckAccess())
            return action();
        try
        {
            return dispatcher.Invoke(action);
        }
        catch (TaskCanceledException)
        {
            return default!;
        }
    }
    internal static bool ShowModal(ConfirmationDialog dialog, Window? owner)
    {
        static bool UsableOwner(Window? w, Window self) =>
            w != null && w != self && w.IsVisible && w.WindowState != WindowState.Minimized;

        owner = UsableOwner(owner, dialog)
            ? owner
            : Application.Current?.Windows.OfType<Window>().FirstOrDefault(w => w.IsActive && UsableOwner(w, dialog));
        owner ??= Application.Current?.MainWindow is Window main && UsableOwner(main, dialog) ? main : null;
        if (owner != null)
        {
            dialog.Owner = owner;
        }
        else
        {
            dialog.WindowStartupLocation = WindowStartupLocation.CenterScreen;
            dialog.ShowInTaskbar = true;
            dialog.Topmost = true;
        }
        return dialog.ShowDialog() == true;
    }
    public static MessageBoxResult Show(string message, string title = "提示", MessageBoxButton buttons = MessageBoxButton.OK, MessageBoxImage image = MessageBoxImage.None) =>
        Show(null, message, title, buttons, image);
    public static MessageBoxResult Show(Window? owner, string message, string title = "提示", MessageBoxButton buttons = MessageBoxButton.OK, MessageBoxImage image = MessageBoxImage.None)
    {
        if (Override is { } handler && handler(message, title, buttons, image) is { } overridden)
            return overridden;
        return OnUiThread(() =>
        {
            var dialog = ConfirmationDialog.CreateMessage(title, message, buttons);
            bool confirmed = ShowModal(dialog, owner);
            return buttons switch
            {
                MessageBoxButton.OK => MessageBoxResult.OK,
                MessageBoxButton.YesNo => confirmed ? MessageBoxResult.Yes : MessageBoxResult.No,
                MessageBoxButton.YesNoCancel => confirmed ? MessageBoxResult.Yes : (dialog.CustomResult ?? MessageBoxResult.Cancel),
                _ => confirmed ? MessageBoxResult.OK : MessageBoxResult.Cancel
            };
        });
    }
}