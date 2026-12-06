using System;
using System.Collections.Generic;
using System.Globalization;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;

namespace war3launcherWPF;

public static class ArgbColorBoxBehavior
{
    private static readonly SolidColorBrush SwatchBorderBrush = CatalogUiHelpers.FreezeBrush(Color.FromArgb(0x88, 0x47, 0x55, 0x69));
    private static readonly SolidColorBrush TransparentBrush = CatalogUiHelpers.FreezeBrush(Colors.Transparent);

    public static readonly IReadOnlyList<(string Label, string Hex)> Presets = new (string, string)[]
    {
        ("純白 · 預設文字 (FFFFFFFF)", "FFFFFFFF"),
        ("魔獸金黃 · 金錢／標題 (FFFFCC00)", "FFFFCC00"),
        ("生命翠綠 · 友方／血量 (FF00FF00)", "FF00FF00"),
        ("魔力天藍 · 魔法／能量 (FF00BFFF)", "FF00BFFF"),
        ("青色高亮 · 技能／提示 (FF00FFFF)", "FF00FFFF"),
        ("敵方鮮紅 · 物理／警戒 (FFFF3333)", "FFFF3333"),
        ("英雄紫羅蘭 · 魔法傷害 (FF9966FF)", "FF9966FF"),
        ("橘紅警戒 · 中立敵對 (FFFF8800)", "FFFF8800"),
        ("木材草綠 · 資源／自然 (FF33CC66)", "FF33CC66"),
        ("中立灰銀 · 除錯／被動 (FFC0C0C0)", "FFC0C0C0"),
        ("半透明黑 · 陰影底色 (80000000)", "80000000"),
        ("自動／透明 · 隨血量變色 (00000000)", "00000000")
    };

    public static readonly DependencyProperty IsEnabledProperty = DependencyProperty.RegisterAttached(
        "IsEnabled", typeof(bool), typeof(ArgbColorBoxBehavior), new PropertyMetadata(false, OnIsEnabledChanged));

    public static void SetIsEnabled(DependencyObject element, bool value) => element.SetValue(IsEnabledProperty, value);
    public static bool GetIsEnabled(DependencyObject element) => (bool)element.GetValue(IsEnabledProperty);

    private static void OnIsEnabledChanged(DependencyObject d, DependencyPropertyChangedEventArgs e)
    {
        if (d is not TextBox box) return;
        box.TextChanged -= OnBoxUpdated;
        box.Loaded -= OnBoxUpdated;
        box.PreviewMouseLeftButtonDown -= OnPreviewMouseLeftButtonDown;

        if (e.NewValue is not true)
        {
            box.Tag = null;
            return;
        }

        box.TextChanged += OnBoxUpdated;
        box.Loaded += OnBoxUpdated;
        box.PreviewMouseLeftButtonDown += OnPreviewMouseLeftButtonDown;
        box.ContextMenu ??= BuildPresetMenu(box);
        UpdateSwatch(box);
    }

    private static void OnBoxUpdated(object sender, RoutedEventArgs e)
    {
        if (sender is TextBox box) UpdateSwatch(box);
    }

    private static void OnPreviewMouseLeftButtonDown(object sender, MouseButtonEventArgs e)
    {
        if (sender is not TextBox box || box.ContextMenu == null) return;
        Point pos = e.GetPosition(box);
        if (pos.X is >= 0 and <= 28)
        {
            box.Focus();
            box.ContextMenu.PlacementTarget = box;
            box.ContextMenu.IsOpen = true;
            e.Handled = true;
        }
    }

    private static ContextMenu BuildPresetMenu(TextBox box)
    {
        var menu = new ContextMenu();
        foreach (var (label, hex) in Presets)
        {
            TryParseArgb(hex, out Color color, out _);
            var row = new StackPanel { Orientation = Orientation.Horizontal };
            row.Children.Add(new Border
            {
                Width = 14,
                Height = 14,
                CornerRadius = new CornerRadius(3),
                Background = CatalogUiHelpers.FreezeBrush(color),
                BorderBrush = SwatchBorderBrush,
                BorderThickness = new Thickness(1),
                Margin = new Thickness(0, 0, 8, 0),
                VerticalAlignment = VerticalAlignment.Center
            });
            row.Children.Add(new TextBlock { Text = label, VerticalAlignment = VerticalAlignment.Center });

            var item = new MenuItem { Header = row };
            string targetHex = hex;
            item.Click += (_, _) => ApplyPreset(box, targetHex);
            menu.Items.Add(item);
        }
        return menu;
    }

    public static void ApplyPreset(TextBox box, string hex)
    {
        if (box == null) return;
        CatalogUiHelpers.SetBoundTextBoxText(box, hex);
        UpdateSwatch(box);
    }

    public static Color? GetSwatchColor(TextBox box) => (box?.Tag as SolidColorBrush)?.Color;

    public static bool TryParseArgb(string? input, out Color color, out string normalizedHex)
    {
        color = Colors.Transparent;
        normalizedHex = string.Empty;
        if (string.IsNullOrWhiteSpace(input)) return false;

        string s = input.Trim();
        if (s.StartsWith('#')) s = s[1..];
        if (s.StartsWith("0x", StringComparison.OrdinalIgnoreCase)) s = s[2..];

        if ((s.Length is 6 or 8) && uint.TryParse(s, NumberStyles.HexNumber, CultureInfo.InvariantCulture, out uint value))
        {
            if (s.Length == 6) value |= 0xFF000000u;
            color = Color.FromArgb((byte)(value >> 24), (byte)(value >> 16), (byte)(value >> 8), (byte)value);
            normalizedHex = s.Length == 6 ? "FF" + s.ToUpperInvariant() : s.ToUpperInvariant();
            return true;
        }
        return false;
    }

    public static void UpdateSwatch(TextBox box)
    {
        if (box == null) return;
        if (TryParseArgb(box.Text, out Color color, out string hex))
        {
            box.Tag = CatalogUiHelpers.FreezeBrush(color);
            box.ToolTip = color.A == 0
                ? $"#{hex}（透明／動態配色）· 點左側色塊或右鍵可快速選擇常用色票"
                : $"#{hex} (A={color.A}, R={color.R}, G={color.G}, B={color.B}) · 點左側色塊或右鍵可快速選擇常用色票";
        }
        else
        {
            box.Tag = TransparentBrush;
            box.ToolTip = "請輸入 8 碼十六進位 ARGB 色碼（例如 FF00FFFF）· 點左側色塊或右鍵可快速選色";
        }
    }
}
