using System;
using System.Collections.Generic;
using System.Text;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using war3launcherWPF.Services;
using war3launcherWPF.ViewModels;

namespace war3launcherWPF;

public partial class HiddenHeroCodeWindow : Window
{
    private readonly MapInfoViewModel mapInfo;
    private readonly List<HiddenHeroCodeViewModel> codes;

    public Action<string, string>? AddToQuickChatRequested { get; set; }
    public Action? NoteSavedCallback { get; set; }

    public HiddenHeroCodeWindow(
        MapInfoViewModel map,
        List<HiddenHeroCodeViewModel> heroCodes,
        Action<string, string>? addToQuickChatCallback = null)
    {
        InitializeComponent();
        mapInfo = map;
        codes = heroCodes;
        AddToQuickChatRequested = addToQuickChatCallback;
        DataContext = mapInfo;
        GenerateCodeList();
    }

    private void Header_MouseDown(object sender, MouseButtonEventArgs e)
    {
        if (e.LeftButton == MouseButtonState.Pressed)
        {
            try { DragMove(); }
            catch (InvalidOperationException) { }
        }
    }

    private void GenerateCodeList()
    {
        CodeListPanel.Children.Clear();
        CodeListPanel.Children.Add(new TextBlock
        {
            Text = $"找到的隱藏英雄密碼（共 {codes.Count} 組）",
            FontSize = 14,
            FontWeight = FontWeights.SemiBold,
            Margin = new Thickness(2, 0, 0, 10)
        });

        var captionStyle = TryFindResource("Caption") as Style;
        var accentBrush = TryFindResource("AccentBrush") as Brush ?? new SolidColorBrush(Color.FromRgb(0x17, 0x6B, 0xD4));
        var btnPad = new Thickness(9, 4, 9, 4);
        var btnMargin = new Thickness(0, 2, 6, 2);

        foreach (var code in codes)
        {
            var btnPanel = new WrapPanel { VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(10, 0, 0, 0) };
            btnPanel.Children.Add(CatalogUiHelpers.CreateActionButton("收藏備忘", SaveSingleCodeToNote_Click, btnMargin, btnPad, "將此組密碼加入此地圖專屬的密碼與攻略備忘錄", code));
            btnPanel.Children.Add(CatalogUiHelpers.CreateActionButton("加入發話", AddCodeToQuickChat_Click, btnMargin, btnPad, "帶入啟動器「複製文字」頁快捷發話清單", code.Password));
            btnPanel.Children.Add(CatalogUiHelpers.CreateActionButton("複製此密碼", CopySingleCode_Click, new Thickness(0, 2, 0, 2), btnPad, tag: code.Password));
            DockPanel.SetDock(btnPanel, Dock.Right);

            var itemStack = new StackPanel();
            itemStack.Children.Add(new TextBlock
            {
                Text = $"密碼：{code.Password}",
                FontSize = 14,
                FontWeight = FontWeights.SemiBold,
                Foreground = accentBrush,
                Margin = new Thickness(0, 0, 0, 4),
                TextWrapping = TextWrapping.Wrap
            });
            itemStack.Children.Add(new TextBlock { Text = $"可用玩家：{code.PlayerNumbersText}", Style = captionStyle, Margin = new Thickness(0, 0, 0, 2) });
            itemStack.Children.Add(new TextBlock { Text = $"觸發器變數：{code.TriggerVariable}", Style = captionStyle });

            var itemDock = new DockPanel();
            itemDock.Children.Add(btnPanel);
            itemDock.Children.Add(itemStack);
            CodeListPanel.Children.Add(CatalogUiHelpers.CreateStyledCard(this, "SlotCard", new Thickness(0, 0, 0, 10), new Thickness(14, 12, 14, 12), itemDock));
        }

        CodeListPanel.Children.Add(new TextBlock
        {
            Text = "使用方式：在遊戲中開啟聊天框輸入對應的密碼即可召喚隱藏英雄，亦可點「收藏備忘」永久記在此地圖頁面。",
            Style = captionStyle,
            Margin = new Thickness(2, 4, 0, 4),
            TextWrapping = TextWrapping.Wrap
        });
    }

    private bool EnsureBoundMapPath()
    {
        if (!string.IsNullOrWhiteSpace(mapInfo.FilePath)) return true;
        WC3.SharedUI.AppDialog.Show(this, "目前項目尚未綁定實體地圖路徑，無法寫入地圖備忘。", "收藏備忘", MessageBoxButton.OK, MessageBoxImage.Information);
        return false;
    }

    private void SaveSingleCodeToNote_Click(object sender, RoutedEventArgs e)
    {
        if (sender is not Button { Tag: HiddenHeroCodeViewModel code } btn || !EnsureBoundMapPath()) return;
        try
        {
            bool added = MapUserProfileStore.AppendCodeToMapNote(mapInfo.FilePath, code.Password, code.TriggerVariable);
            NoteSavedCallback?.Invoke();
            btn.Content = "已收藏 ✓";
            if (!added)
                WC3.SharedUI.AppDialog.Show(this, $"密碼「{code.Password}」已存在於此地圖的備忘錄中。", "收藏備忘", MessageBoxButton.OK, MessageBoxImage.Information);
        }
        catch (Exception ex)
        {
            WC3.SharedUI.AppDialog.Show(this, $"無法寫入地圖備忘錄：{ex.Message}", "收藏備忘失敗", MessageBoxButton.OK, MessageBoxImage.Warning);
        }
    }

    private void SaveAllCodesToNote_Click(object sender, RoutedEventArgs e)
    {
        if (!EnsureBoundMapPath()) return;
        int addedCount = 0;
        try
        {
            foreach (var code in codes)
            {
                if (MapUserProfileStore.AppendCodeToMapNote(mapInfo.FilePath, code.Password, code.TriggerVariable))
                    addedCount++;
            }
            NoteSavedCallback?.Invoke();
            WC3.SharedUI.AppDialog.Show(this,
                addedCount > 0 ? $"已將 {addedCount} 組新密碼收藏至此地圖的專屬備忘錄！" : "所有密碼皆已存在於此地圖的備忘錄中。",
                "收藏至地圖備忘", MessageBoxButton.OK, MessageBoxImage.Information);
        }
        catch (Exception ex)
        {
            if (addedCount > 0) NoteSavedCallback?.Invoke();
            WC3.SharedUI.AppDialog.Show(this, $"無法寫入地圖備忘錄（已成功 {addedCount} 組）：{ex.Message}", "收藏備忘失敗", MessageBoxButton.OK, MessageBoxImage.Warning);
        }
    }

    private void AddCodeToQuickChat_Click(object sender, RoutedEventArgs e)
    {
        if (sender is not Button { Tag: string password } btn || string.IsNullOrWhiteSpace(password)) return;
        if (AddToQuickChatRequested != null)
        {
            string label = string.IsNullOrWhiteSpace(mapInfo.MapName) ? "隱藏英雄密碼" : mapInfo.MapName;
            AddToQuickChatRequested.Invoke(label, password);
            btn.Content = "已加入 ✓";
            return;
        }
        CatalogUiHelpers.TryCopyClipboard(this, password, $"密碼「{password}」已複製到剪貼簿。");
    }

    private void CopySingleCode_Click(object sender, RoutedEventArgs e)
    {
        if (sender is Button { Tag: string password })
            CatalogUiHelpers.TryCopyClipboard(this, password, $"密碼「{password}」已複製到剪貼簿");
    }

    private void CopyAllCodes_Click(object sender, RoutedEventArgs e)
    {
        var sb = new StringBuilder();
        sb.AppendLine($"地圖：{mapInfo.MapName}").AppendLine($"檔案：{mapInfo.FileName}").AppendLine()
          .AppendLine("隱藏英雄密碼：").AppendLine(new string('-', 30));
        foreach (var code in codes)
            sb.AppendLine($"密碼：{code.Password}").AppendLine($"可用玩家：{code.PlayerNumbersText}").AppendLine($"觸發器變數：{code.TriggerVariable}").AppendLine();
        sb.AppendLine("使用方式：在遊戲中輸入對應的密碼即可召喚隱藏英雄。");
        CatalogUiHelpers.TryCopyClipboard(this, sb.ToString(), "所有密碼已複製到剪貼簿");
    }

    private void Close_Click(object sender, RoutedEventArgs e) => Close();
}
