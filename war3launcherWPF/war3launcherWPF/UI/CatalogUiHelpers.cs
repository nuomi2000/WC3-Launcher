using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Data;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Media.Media3D;
using Microsoft.Win32;
using war3launcherWPF.Services;
using war3launcherWPF.ViewModels;

namespace war3launcherWPF;

/// <summary>Shared ListView column-header sorting controller with ascending/descending arrow updates.</summary>
internal sealed class ListViewSortController
{
    private readonly ListView _listView;
    private readonly IReadOnlyDictionary<string, string> _headerToKey;
    private readonly Action<string, ListSortDirection>? _customApply;
    private string? _currentKey;
    private ListSortDirection _direction;

    public string? CurrentKey => _currentKey;
    public ListSortDirection Direction => _direction;

    public ListViewSortController(
        ListView listView,
        IReadOnlyDictionary<string, string> headerToKey,
        Action<string, ListSortDirection>? customApply = null,
        string? initialKey = null,
        ListSortDirection initialDirection = ListSortDirection.Ascending)
    {
        _listView = listView;
        _headerToKey = headerToKey;
        _customApply = customApply;
        _currentKey = initialKey;
        _direction = initialDirection;
        _listView.AddHandler(GridViewColumnHeader.ClickEvent, new RoutedEventHandler(OnHeaderClick));
    }

    public static string CleanHeaderText(string header) =>
        header.Replace("▲", "").Replace("▼", "").Trim();

    public void OnHeaderClick(object sender, RoutedEventArgs e)
    {
        if (e.OriginalSource is not GridViewColumnHeader { Column.Header: string hdr })
            return;
        string clean = CleanHeaderText(hdr);
        if (!_headerToKey.TryGetValue(clean, out string? key))
            return;

        if (_currentKey == key)
            _direction = _direction == ListSortDirection.Ascending ? ListSortDirection.Descending : ListSortDirection.Ascending;
        else
        {
            _currentKey = key;
            _direction = ListSortDirection.Ascending;
        }

        ApplyCurrent();
        UpdateHeaderArrows(clean);
    }

    public void ApplyCurrent()
    {
        if (string.IsNullOrEmpty(_currentKey)) return;
        if (_customApply != null)
        {
            _customApply(_currentKey, _direction);
            return;
        }
        if (_listView.ItemsSource == null) return;
        var view = CollectionViewSource.GetDefaultView(_listView.ItemsSource);
        if (view == null) return;
        view.SortDescriptions.Clear();
        view.SortDescriptions.Add(new SortDescription(_currentKey, _direction));
    }

    public void UpdateHeaderArrows(string? activeCleanHeader)
    {
        if (_listView.View is not GridView gv) return;
        string arrow = _direction == ListSortDirection.Ascending ? "▲" : "▼";
        foreach (var col in gv.Columns)
        {
            if (col.Header is string h)
            {
                string c = CleanHeaderText(h);
                col.Header = c == activeCleanHeader ? $"{c} {arrow}" : c;
            }
        }
    }
}

/// <summary>Shared WPF UI helpers for file-catalog pages, dynamic chrome dialogs, and global-hotkey pages.</summary>
internal static class CatalogUiHelpers
{
    private static readonly Uri ThemeUri = new("/war3launcherWPF;component/Themes/Theme.xaml", UriKind.Relative);
    private static readonly Uri AppIconUri = new("pack://application:,,,/war3launcherWPF;component/Themes/AppIcon.png");

    internal static readonly string[] FunctionAndZoomKeyChoices =
        Enumerable.Range(1, 12).Select(i => "F" + i).Concat(["Plus", "Minus", "NumPlus", "NumMinus"]).ToArray();

    private static string ExplorerPath =>
        Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.Windows), "explorer.exe");

    internal static string ResolveBasePath(FrameworkElement element) =>
        element.DataContext is MainViewModel vm && !string.IsNullOrWhiteSpace(vm.BasePath)
            ? vm.BasePath
            : GameDirectory.Current;

    internal static SolidColorBrush FreezeBrush(Color color)
    {
        var brush = new SolidColorBrush(color);
        brush.Freeze();
        return brush;
    }

    internal static SolidColorBrush FreezeRgb(byte r, byte g, byte b) =>
        FreezeBrush(Color.FromRgb(r, g, b));

    internal static bool FindListViewItem(DependencyObject? element) =>
        FindVisualAncestor<ListViewItem>(element);

    internal static bool FindVisualAncestor<T>(DependencyObject? element) where T : DependencyObject
    {
        while (element != null)
        {
            if (element is T) return true;
            element = element is Visual or Visual3D
                ? VisualTreeHelper.GetParent(element)
                : LogicalTreeHelper.GetParent(element);
        }
        return false;
    }

    internal static bool HasValidationError(DependencyObject? element)
    {
        if (element == null) return false;
        if (Validation.GetHasError(element)) return true;
        int count = VisualTreeHelper.GetChildrenCount(element);
        for (int i = 0; i < count; i++)
        {
            if (HasValidationError(VisualTreeHelper.GetChild(element, i)))
                return true;
        }
        return false;
    }

    internal static T? GetBoundProperty<T>(object? dataContext, string propertyName) where T : class =>
        dataContext?.GetType().GetProperty(propertyName)?.GetValue(dataContext) as T;

    internal static void SetBoundTextBoxText(TextBox box, string value)
    {
        var expr = BindingOperations.GetBindingExpression(box, TextBox.TextProperty);
        if (expr is { Status: BindingStatus.Unattached })
            box.Dispatcher.Invoke(static () => { }, System.Windows.Threading.DispatcherPriority.DataBind);
        box.Text = value;
        box.CaretIndex = value.Length;
        (expr ?? BindingOperations.GetBindingExpression(box, TextBox.TextProperty))?.UpdateSource();
    }

    internal static void InsertTextAtCaret(TextBox box, string token)
    {
        int start = Math.Clamp(box.SelectionStart, 0, box.Text.Length);
        int len = Math.Clamp(box.SelectionLength, 0, box.Text.Length - start);
        box.Text = box.Text.Remove(start, len).Insert(start, token);
        box.CaretIndex = start + token.Length;
        box.GetBindingExpression(TextBox.TextProperty)?.UpdateSource();
        box.Focus();
    }

    internal static string? ResolveMouseButtonKeyName(MouseButton button) => button switch
    {
        MouseButton.Middle => "MButton",
        MouseButton.XButton1 => "XButton1",
        MouseButton.XButton2 => "XButton2",
        _ => null
    };

    internal static string FormatModifierPrefix(ModifierKeys modifiers) => string.Concat(
        (modifiers & ModifierKeys.Control) != 0 ? "Ctrl+" : "",
        (modifiers & ModifierKeys.Alt) != 0 ? "Alt+" : "",
        (modifiers & ModifierKeys.Shift) != 0 ? "Shift+" : "");

    internal static ContextMenu BuildContextMenu(params (string? Header, Action? OnClick)[] items)
    {
        var menu = new ContextMenu();
        foreach (var (header, onClick) in items)
        {
            if (header == null)
            {
                menu.Items.Add(new Separator());
                continue;
            }
            var item = new MenuItem { Header = header };
            if (onClick != null)
                item.Click += (_, _) => onClick();
            menu.Items.Add(item);
        }
        return menu;
    }

    internal static void RevealFileInExplorer(string filePath)
    {
        string fullPath = Path.GetFullPath(filePath);
        MapArchiveEditor.RejectExportLinks(fullPath, allowCloudAncestors: true);
        using var _ = Process.Start(new ProcessStartInfo
        {
            FileName = ExplorerPath,
            Arguments = $"/select,\"{fullPath.Replace("\"", "")}\"",
            UseShellExecute = false
        });
    }

    internal static void OpenFolderInExplorer(string folderPath, bool allowCloudAncestors = false)
    {
        string fullDir = Path.GetFullPath(folderPath);
        MapArchiveEditor.RejectExportLinks(fullDir, allowCloudAncestors: allowCloudAncestors);
        using var _ = Process.Start(new ProcessStartInfo
        {
            FileName = ExplorerPath,
            ArgumentList = { fullDir },
            UseShellExecute = false
        });
    }

    internal static void EnableDragMove(UIElement dragTarget, Window window)
    {
        dragTarget.MouseLeftButtonDown += (_, e) =>
        {
            if (e.ButtonState == MouseButtonState.Pressed)
            {
                try { window.DragMove(); }
                catch (InvalidOperationException) { }
            }
        };
    }

    internal static Grid ConfigureFramelessDialogWindow(
        Window window,
        string title,
        string headerSubtitle,
        double width,
        double height,
        double minWidth,
        double minHeight,
        params GridLength[] bodyRowHeights)
    {
        window.Resources.MergedDictionaries.Add(new ResourceDictionary { Source = ThemeUri });
        window.Title = title;
        window.Width = width;
        window.Height = height;
        window.MinWidth = minWidth;
        window.MinHeight = minHeight;
        window.WindowStartupLocation = WindowStartupLocation.CenterOwner;
        window.WindowStyle = WindowStyle.None;
        window.ResizeMode = ResizeMode.CanResizeWithGrip;
        window.ShowInTaskbar = false;
        window.FontFamily = new FontFamily("Microsoft JhengHei UI, Segoe UI");
        window.FontSize = 13;
        window.UseLayoutRounding = true;
        window.Icon = new BitmapImage(AppIconUri);
        if (window.TryFindResource("CanvasBrush") is Brush canvas) window.Background = canvas;
        if (window.TryFindResource("TextBrush") is Brush textBrush) window.Foreground = textBrush;

        var outerBorder = new Border
        {
            Background = window.TryFindResource("CanvasBrush") as Brush ?? Brushes.White,
            BorderBrush = window.TryFindResource("LineBrush") as Brush ?? Brushes.LightGray,
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(10)
        };

        var rootGrid = new Grid();
        rootGrid.RowDefinitions.Add(new RowDefinition { Height = new GridLength(40) });
        foreach (var h in bodyRowHeights)
            rootGrid.RowDefinitions.Add(new RowDefinition { Height = h });

        var headerGrid = new Grid { Background = new SolidColorBrush(Color.FromArgb(0xF5, 0xF3, 0xF6, 0xFB)) };
        EnableDragMove(headerGrid, window);
        var titleRow = new StackPanel
        {
            Orientation = Orientation.Horizontal,
            Margin = new Thickness(20, 0, 20, 0),
            VerticalAlignment = VerticalAlignment.Center
        };
        titleRow.Children.Add(new Image
        {
            Source = new BitmapImage(AppIconUri),
            Width = 20,
            Height = 20,
            Margin = new Thickness(0, 0, 10, 0)
        });
        titleRow.Children.Add(new TextBlock
        {
            Text = headerSubtitle,
            Foreground = window.TryFindResource("MutedBrush") as Brush ?? Brushes.DimGray,
            VerticalAlignment = VerticalAlignment.Center,
            FontSize = 12
        });
        headerGrid.Children.Add(titleRow);

        var closeBtn = new Button
        {
            Content = "✕",
            HorizontalAlignment = HorizontalAlignment.Right,
            Margin = new Thickness(8, 4, 8, 4),
            ToolTip = "關閉"
        };
        if (window.TryFindResource("ChromeButton") is Style chromeStyle) closeBtn.Style = chromeStyle;
        closeBtn.Click += (_, _) => window.Close();
        headerGrid.Children.Add(closeBtn);
        Grid.SetRow(headerGrid, 0);
        rootGrid.Children.Add(headerGrid);

        outerBorder.Child = rootGrid;
        window.Content = outerBorder;
        return rootGrid;
    }

    internal static Border CreateStyledCard(FrameworkElement resourceHost, string styleKey, Thickness margin, Thickness? padding = null, UIElement? child = null)
    {
        var border = new Border { Margin = margin };
        if (padding.HasValue) border.Padding = padding.Value;
        if (resourceHost.TryFindResource(styleKey) is Style style) border.Style = style;
        if (child != null) border.Child = child;
        return border;
    }

    internal static Button CreateActionButton(string content, RoutedEventHandler onClick, Thickness? margin = null, Thickness? padding = null, string? toolTip = null, object? tag = null)
    {
        var btn = new Button
        {
            Content = content,
            Margin = margin ?? new Thickness(0, 3, 8, 3),
            Padding = padding ?? new Thickness(10, 4, 10, 4),
            Tag = tag
        };
        if (toolTip != null) btn.ToolTip = toolTip;
        btn.Click += onClick;
        return btn;
    }

    internal static void AddBoundColumns(GridView gridView, params (string Header, double Width, string BindingPath)[] columns)
    {
        foreach (var (header, width, path) in columns)
            gridView.Columns.Add(new GridViewColumn { Header = header, Width = width, DisplayMemberBinding = new Binding(path) });
    }

    internal static string? FindFontFixConfigPath(string? root)
    {
        if (string.IsNullOrWhiteSpace(root)) return null;
        string[] paths =
        [
            Path.Combine(root, "War3FixFont.json"),
            Path.Combine(root, "war3launch", "War3FixFont", "War3FixFont.json"),
            Path.Combine(root, "war3launch", "War3FixFont.json")
        ];
        return paths.FirstOrDefault(File.Exists);
    }

    internal static void CopyWithButtonFeedback(Button button, string text, string restoreLabel, string errorAction)
    {
        try
        {
            Clipboard.SetText(text);
            button.Content = "已複製 ✓";
            var timer = new System.Windows.Threading.DispatcherTimer { Interval = TimeSpan.FromSeconds(1.5) };
            timer.Tick += (_, _) => { timer.Stop(); button.Content = restoreLabel; };
            timer.Start();
        }
        catch (Exception ex) { ErrorHandler.HandleException(ex, errorAction); }
    }

    internal static ListView CreateVirtualListView(System.Collections.IEnumerable itemsSource, GridView gridView)
    {
        var lv = new ListView { ItemsSource = itemsSource, Margin = new Thickness(0), View = gridView };
        VirtualizingPanel.SetIsVirtualizing(lv, true);
        VirtualizingPanel.SetVirtualizationMode(lv, VirtualizationMode.Recycling);
        ScrollViewer.SetCanContentScroll(lv, true);
        ScrollViewer.SetHorizontalScrollBarVisibility(lv, ScrollBarVisibility.Auto);
        return lv;
    }

    internal static Border CreateDialogFooter(FrameworkElement host, UIElement child) => new()
    {
        Background = FreezeRgb(0xF3, 0xF6, 0xFA),
        BorderBrush = host.TryFindResource("LineBrush") as Brush ?? Brushes.LightGray,
        BorderThickness = new Thickness(0, 1, 0, 0),
        Padding = new Thickness(18, 12, 18, 12),
        Child = child
    };

    internal static void SetEnabledAll(bool enabled, params UIElement?[] elements)
    {
        foreach (var el in elements)
        {
            if (el != null) el.IsEnabled = enabled;
        }
    }

    internal static IOrderedEnumerable<T> OrderByDirection<T, TKey>(
        IEnumerable<T> source,
        Func<T, TKey> keySelector,
        bool ascending,
        IComparer<TKey>? comparer = null) =>
        ascending ? source.OrderBy(keySelector, comparer) : source.OrderByDescending(keySelector, comparer);

    internal static void ClearReadOnly(string path) { if (File.Exists(path)) SafeArchiveIo.ClearReadOnly(path); }

    internal static void OpenOrCreateFolder(string dir, Window? owner, string errorTitle, bool allowCloudAncestors = false, bool useErrorHandler = false)
    {
        try
        {
            MapArchiveEditor.RejectExportLinks(dir, allowCloudAncestors: allowCloudAncestors);
            Directory.CreateDirectory(dir);
            MapArchiveEditor.OpenDirectoryInExplorer(dir);
        }
        catch (Exception ex)
        {
            if (useErrorHandler) ErrorHandler.HandleException(ex, errorTitle);
            else WC3.SharedUI.AppDialog.Show(owner, ex.Message, errorTitle);
        }
    }

    internal static void TryRevealFile(string? filePath, Window? owner, string errorTitle, bool useErrorHandler = false)
    {
        if (string.IsNullOrWhiteSpace(filePath) || !File.Exists(filePath)) return;
        try { RevealFileInExplorer(filePath); }
        catch (Exception ex)
        {
            if (useErrorHandler) ErrorHandler.HandleException(ex, errorTitle);
            else WC3.SharedUI.AppDialog.Show(owner, ex.Message, errorTitle);
        }
    }

    internal static void RefreshNameCombo(ComboBox? combo, IReadOnlyList<string> names, string? selectName, params UIElement?[] selectionButtons)
    {
        if (combo == null) return;
        string? desired = selectName ?? combo.SelectedItem as string;
        combo.ItemsSource = names;
        if (!string.IsNullOrWhiteSpace(desired))
        {
            string? hit = names.FirstOrDefault(n => string.Equals(n, desired, StringComparison.OrdinalIgnoreCase));
            if (hit != null) combo.SelectedItem = hit;
            else if (names.Count > 0) combo.SelectedIndex = 0;
        }
        else if (names.Count > 0 && combo.SelectedIndex < 0)
        {
            combo.SelectedIndex = 0;
        }
        SetEnabledAll(combo.SelectedItem is string s && !string.IsNullOrWhiteSpace(s), selectionButtons);
    }

    internal static void SyncNameComboSelection(ComboBox? combo, TextBox? nameBox, params UIElement?[] selectionButtons)
    {
        bool hasSelection = combo?.SelectedItem is string s && !string.IsNullOrWhiteSpace(s);
        SetEnabledAll(hasSelection, selectionButtons);
        if (hasSelection && nameBox != null && string.IsNullOrWhiteSpace(nameBox.Text))
            nameBox.Text = (string)combo!.SelectedItem!;
    }

    internal static bool ShowFormDialog(
        Window? owner,
        string title,
        string heading,
        string subtitle,
        double width,
        string confirmText,
        Action<Window>? onLoaded,
        params UIElement[] bodyElements)
    {
        var okBtn = new Button { Content = confirmText, IsDefault = true, MinWidth = 84, Margin = new Thickness(0, 0, 8, 0), Padding = new Thickness(12, 5, 12, 5) };
        var cancelBtn = new Button { Content = "取消", IsCancel = true, MinWidth = 80, Padding = new Thickness(12, 5, 12, 5) };
        var btnRow = new StackPanel { Orientation = Orientation.Horizontal, HorizontalAlignment = HorizontalAlignment.Right };
        btnRow.Children.Add(okBtn);
        btnRow.Children.Add(cancelBtn);

        var body = new StackPanel { Margin = new Thickness(20, 18, 20, 16) };
        body.Children.Add(new TextBlock { Text = heading, FontSize = 16, FontWeight = FontWeights.SemiBold, Margin = new Thickness(0, 0, 0, 6) });
        body.Children.Add(new TextBlock { Text = subtitle, FontSize = 12.5, TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 0, 0, 8) });
        foreach (var el in bodyElements) body.Children.Add(el);
        body.Children.Add(btnRow);

        var win = new Window
        {
            Title = title,
            Width = width,
            SizeToContent = SizeToContent.Height,
            ResizeMode = ResizeMode.NoResize,
            WindowStartupLocation = owner != null ? WindowStartupLocation.CenterOwner : WindowStartupLocation.CenterScreen,
            Owner = owner,
            Content = body,
            FontFamily = new FontFamily("Microsoft JhengHei UI, Segoe UI")
        };
        bool accepted = false;
        okBtn.Click += (_, _) => { accepted = true; win.Close(); };
        cancelBtn.Click += (_, _) => win.Close();
        if (onLoaded != null) win.Loaded += (_, _) => onLoaded(win);
        win.ShowDialog();
        return accepted;
    }

    internal static bool TryCopyClipboard(Window? owner, string text, string? successMessage = null, string title = "複製成功")
    {
        try
        {
            Clipboard.SetText(text);
            if (!string.IsNullOrEmpty(successMessage))
                WC3.SharedUI.AppDialog.Show(owner, successMessage, title, MessageBoxButton.OK, MessageBoxImage.Information);
            return true;
        }
        catch (Exception ex)
        {
            WC3.SharedUI.AppDialog.Show(owner, $"複製失敗：{ex.Message}", "錯誤", MessageBoxButton.OK, MessageBoxImage.Error);
            return false;
        }
    }

    private static bool? ShowFileDialog(FileDialog dialog, Window? owner, string title, string filter, string? initialDirectory)
    {
        dialog.Title = title;
        dialog.Filter = filter;
        if (!string.IsNullOrEmpty(initialDirectory) && Directory.Exists(initialDirectory))
            dialog.InitialDirectory = initialDirectory;
        return owner != null ? dialog.ShowDialog(owner) : dialog.ShowDialog();
    }

    internal static string? PromptOpenFile(Window? owner, string title, string filter, string? initialDirectory = null)
    {
        var dlg = new OpenFileDialog();
        return ShowFileDialog(dlg, owner, title, filter, initialDirectory) == true ? dlg.FileName : null;
    }

    internal static string[]? PromptOpenFiles(Window? owner, string title, string filter, string? initialDirectory = null)
    {
        var dlg = new OpenFileDialog { Multiselect = true };
        return ShowFileDialog(dlg, owner, title, filter, initialDirectory) == true && dlg.FileNames.Length > 0 ? dlg.FileNames : null;
    }

    internal static string? PromptSaveFile(Window? owner, string title, string filter, string defaultFileName, string? initialDirectory = null)
    {
        var dlg = new SaveFileDialog { FileName = defaultFileName };
        return ShowFileDialog(dlg, owner, title, filter, initialDirectory) == true ? dlg.FileName : null;
    }

    internal static string? PromptFolder(Window? owner)
    {
        var dlg = new OpenFolderDialog();
        return (owner != null ? dlg.ShowDialog(owner) : dlg.ShowDialog()) == true ? dlg.FolderName : null;
    }

    internal static string? TryFormatCapturedHotkey(Key key, ModifierKeys modifiers)
    {
        if (key is Key.LeftCtrl or Key.RightCtrl or Key.LeftAlt or Key.RightAlt
            or Key.LeftShift or Key.RightShift or Key.LWin or Key.RWin || key == Key.Tab)
            return null;
        if (modifiers == ModifierKeys.None && !(key >= Key.F1 && key <= Key.F12))
            return null;
        string name = key >= Key.D0 && key <= Key.D9
            ? ((int)key - (int)Key.D0).ToString()
            : key == Key.Return ? "Enter" : key.ToString();
        var parts = new List<string>(5);
        if (modifiers.HasFlag(ModifierKeys.Control)) parts.Add("Ctrl");
        if (modifiers.HasFlag(ModifierKeys.Alt)) parts.Add("Alt");
        if (modifiers.HasFlag(ModifierKeys.Shift)) parts.Add("Shift");
        if (modifiers.HasFlag(ModifierKeys.Windows)) parts.Add("Win");
        parts.Add(name);
        string value = string.Join("+", parts);
        try
        {
            ChatKey.Parse(value);
            return value;
        }
        catch (InvalidDataException)
        {
            return null;
        }
    }

    internal static void AttachOwnershipWatch(
        ChatHotkeys? hotkeys,
        MainViewModel? model,
        bool fontRepair,
        Action<string> updateStatus)
    {
        string ownershipRoot = model?.BasePath ?? GameDirectory.Current;
        hotkeys?.WatchOwnership(
            rows => RuntimeInputOwnership.LocalConflicts(
                model?.InputOwnershipConfiguration,
                model?.WindowsHotkeysSynchronized ?? true,
                rows,
                fontRepair),
            () => RuntimeInputOwnership.EnumerateLiveTargets(),
            (target, rows, localErrors, budget) =>
                RuntimeInputOwnership.QueryTargetConflicts(ownershipRoot, target, rows, localErrors, budget),
            updateStatus);
    }
}
