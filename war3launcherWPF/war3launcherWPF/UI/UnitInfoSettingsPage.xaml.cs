using System.Windows;
using System.Windows.Controls;
using System.ComponentModel;
using System.Globalization;
using System.Windows.Data;
using System.Windows.Documents;
using System.Windows.Media;
using war3launcherWPF.Config;
using war3launcherWPF.Services;
using war3launcherWPF.ViewModels;

namespace war3launcherWPF;

public partial class UnitInfoSettingsPage : UserControl
{
    public event Action? BackRequested;
    public event Action? CommonRequested;
    public event Action? ChatRequested;
    private void Chat_Click(object sender,RoutedEventArgs e)=>ChatRequested?.Invoke();
    private void Common_Click(object sender,RoutedEventArgs e)=>CommonRequested?.Invoke();
    public static readonly DependencyProperty PreviewSettingsProperty = DependencyProperty.Register(
        nameof(PreviewSettings), typeof(UnitInfoSettings), typeof(UnitInfoSettingsPage),
        new PropertyMetadata(null, (d, e) => ((UnitInfoSettingsPage)d).AttachSettings((UnitInfoSettings?)e.NewValue)));
    public UnitInfoSettings? PreviewSettings { get => (UnitInfoSettings?)GetValue(PreviewSettingsProperty); set => SetValue(PreviewSettingsProperty, value); }
    private UnitInfoSettings? _subscribed;
    public UnitInfoSettingsPage()
    {
        InitializeComponent();
        SetBinding(PreviewSettingsProperty, new Binding("UnitInfo"));
        Loaded += (_, _) => AttachSettings(PreviewSettings);
        Unloaded += (_, _) => AttachSettings(null);
    }
    private void AttachSettings(UnitInfoSettings? settings)
    {
        if (_subscribed != null) _subscribed.PropertyChanged -= Settings_Changed;
        _subscribed = settings;
        if (settings != null) settings.PropertyChanged += Settings_Changed;
        RefreshPreview();
    }
    private void Settings_Changed(object? sender, PropertyChangedEventArgs e) => RefreshPreview();
    private void PreviewSample_Changed(object sender, RoutedEventArgs e) => RefreshPreview();
    private static readonly FontFamily PreviewFontFamily = new("Microsoft JhengHei UI");
    private static readonly SolidColorBrush SeparatorBrush = Color("FF333D47", "FF333D47");
    private static readonly SolidColorBrush BarTrackBrush = Color("FF2A323B", "FF2A323B");
    private static SolidColorBrush Color(string? value, string fallback)
    {
        if (!uint.TryParse(value, NumberStyles.HexNumber, CultureInfo.InvariantCulture, out uint argb) || value?.Length != 8)
            argb = uint.Parse(fallback, NumberStyles.HexNumber, CultureInfo.InvariantCulture);
        var brush = new SolidColorBrush(System.Windows.Media.Color.FromArgb((byte)(argb >> 24), (byte)(argb >> 16), (byte)(argb >> 8), (byte)argb)); brush.Freeze(); return brush;
    }
    private void RefreshPreview()
    {
        if (previewRows == null || previewPanel == null) return;
        var s = PreviewSettings ?? new UnitInfoSettings();
        bool native = s.Position == 2;
        overlayAppearance.IsEnabled = unitBarsBox.IsEnabled = !native;
        nativeAppearanceHint.Visibility = native ? Visibility.Visible : Visibility.Collapsed;
        previewRows.Children.Clear();
        previewPanel.Background = new SolidColorBrush(System.Windows.Media.Color.FromArgb(
            (byte)(native ? 224 : Math.Clamp(s.BackgroundOpacity, 25, 100) * 255 / 100), 18, 23, 30));
        int size = native ? 14 : Math.Clamp(s.FontSize, 12, 24);
        void Row(params (string Text, string Hex)[] parts)
        {
            var text = new TextBlock { FontSize = size, FontFamily = PreviewFontFamily, TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 0, 0, 3) };
            foreach (var part in parts) text.Inlines.Add(new Run(part.Text) { Foreground = Color(part.Hex, "FFF0F3F7") });
            previewRows.Children.Add(text);
        }
        void Separator() { if (!native) previewRows.Children.Add(new Border { Height = 1, Background = SeparatorBrush, Margin = new Thickness(0, 4, 0, 6) }); }
        void Bar(double ratio, string hex)
        {
            if (native || !s.ShowBars) return;
            var grid = new Grid { Height = 3, Background = BarTrackBrush, Margin = new Thickness(0, 0, 0, 6) };
            grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(ratio, GridUnitType.Star) });
            grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1 - ratio, GridUnitType.Star) });
            grid.Children.Add(new Border { Background = Color(hex, "FF00FF00") });
            previewRows.Children.Add(grid);
        }
        bool large = largeValueBox?.IsChecked == true;
        double life = large ? 99999995904f : 1234.56, maxLife = large ? 99999995904f : 2500;
        string Pair(double a, double b) => UnitInfoDisplayFormatter.Number(a, s.Style) + " / " + UnitInfoDisplayFormatter.Number(b, s.Style);
        Row(("玩家 16", "FFFF7F50"));
        if (s.Style == 1 && !native) Row(("阿克菲爾", "FFF0F3F7"), ("   Lv.5000", s.LevelColor));
        else Row(("阿克菲爾", "FFF0F3F7"));
        Separator();
        Row(("金 1234", s.GoldColor), ("   木 56", s.LumberColor), ("   人口 30/50", s.FoodColor));
        if (s.Style != 1 || native) Row(("等級  5000", s.LevelColor));
        Row(("生命  " + Pair(life, maxLife), s.LifeColor)); Bar(life / maxLife, s.LifeColor);
        Row(("魔法  " + Pair(800, 1000), s.ManaColor)); Bar(0.8, s.ManaColor);
        if (s.Style == 2 || s.Debug)
        {
            Separator();
            Row(("類型 ID  'Hpal'  1215324524  0x4870616C", s.DebugColor));
            Row(("Handle  1050142  0x0010061E", s.DebugColor));
            Row(("記憶體  0x0FAB1894", s.DebugColor));
            Row(("座標  -9596.500, 1925.500", s.DebugColor));
            Row(("自訂值  99999", s.DebugColor));
        }
        previewDescription.Text = s.Style switch {
            1 => "簡潔：大數值以萬／億表示，保留兩位小數。",
            2 => "詳細：保留三位小數，顯示類型 ID、Handle、記憶體位址、座標與自訂值。",
            _ => "標準：生命與魔法分行顯示，保留兩位小數。"
        };
    }
    private void Back_Click(object sender, RoutedEventArgs e) => BackRequested?.Invoke();
    private void Defaults_Click(object sender, RoutedEventArgs e)
    {
        if (DataContext is MainViewModel model) model.UnitInfo = new UnitInfoSettings();
    }
}
