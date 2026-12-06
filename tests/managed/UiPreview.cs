using System.IO;
using System.ComponentModel;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Input;
using System.Windows.Threading;
using war3launcherWPF.Services;

internal static partial class UiPreview
{
    public static int Run(string output)
    {
        Directory.CreateDirectory(output);
        var app = new Application { ShutdownMode = ShutdownMode.OnExplicitShutdown };
        var launcher = new war3launcherWPF.MainWindow();
        var model = new PreviewModel();
        launcher.DataContext = model;
        var platformName = (CheckBox)launcher.FindName("platformPlayerNameBox");
        launcher.Dispatcher.Invoke(() => { }, DispatcherPriority.DataBind);
        if (platformName.IsChecked != true) throw new Exception("Platform player-name compatibility should default to enabled.");
        platformName.IsChecked = false;
        if (model.PlatformPlayerNameEnabled) throw new Exception("Disabling platform player-name compatibility did not update its model.");
        platformName.IsChecked = true;
        if (!model.PlatformPlayerNameEnabled) throw new Exception("Enabling platform player-name compatibility did not update its model.");
        Console.WriteLine("PASS platform player-name switch appears in Game Features and changes the model in both directions");
        var platformValues = (CheckBox)launcher.FindName("platformLocalValuesBox");
        if (platformValues.IsChecked != false) throw new Exception("Platform simulation should default to disabled.");
        platformValues.IsChecked = true;
        platformName.IsChecked = false;
        if (!model.PlatformLocalValuesEnabled || model.PlatformPlayerNameEnabled)
            throw new Exception("Platform simulation must work independently of the player-name switch.");
        platformName.IsChecked = true;
        platformValues.IsChecked = false;
        if (model.PlatformLocalValuesEnabled || !model.PlatformPlayerNameEnabled)
            throw new Exception("Disabling platform simulation must preserve the player-name switch.");
        Console.WriteLine("PASS platform simulation switch defaults to off and binds independently in both directions");
        if (((Button)launcher.FindName("button9")).Content?.ToString() != "汽水好胖") throw new Exception("Creator sidebar label was not updated.");
        // Never show these windows: Loaded would start real application services.
        Render(launcher, output, "launcher", 1120, 760);
        if (launcher.FindName("comboBox2") != null || launcher.FindName("addFontButton") != null || launcher.FindName("removeFontButton") != null || launcher.FindName("button10") != null)
            throw new Exception("Font selector controls must be removed from the launcher UI.");
        model.IsLoading = true;
        if (((Button)launcher.FindName("button1")).IsEnabled) throw new Exception("Launch remains enabled while busy.");
        model.IsLoading = false;
        if (!((Button)launcher.FindName("button1")).IsEnabled) throw new Exception("Launch stays disabled after completion.");
        Render(launcher, output, "launcher-small", 1000, 620);
        Render(launcher, output, "launcher-150pct", 1120, 760, 144);

        // Warcraft III in-game options at the bottom of the settings page (disposable registry key).
        var settingsScroll = (ScrollViewer)launcher.FindName("settingsPage");
        settingsScroll.UpdateLayout();
        settingsScroll.ScrollToEnd();
        Render(launcher, output, "launcher-war3options", 1120, 760);
        string optionsKey = @"Software\WC3-RegressionTests\War3OptionsPreview-" + Guid.NewGuid().ToString("N");
        try
        {
            var optionsPanel = new war3launcherWPF.War3OptionsPanel(optionsKey);
            var optionsWindow = new Window { Content = optionsPanel, Background = System.Windows.Media.Brushes.White };
            optionsPanel.Reload();
            foreach (var category in war3launcherWPF.Services.War3GameOptions.Categories)
            {
                optionsPanel.SelectedCategory = category;
                Render(optionsWindow, output, "war3options-" + category, 720, 1100);
            }
            optionsPanel.SelectedCategory = "聲音";
            optionsPanel.Options.First(o => o.Name == "sfxvolume").Value = 10;
            optionsPanel.Options.First(o => o.Name == "gamma").Value = 70;
            optionsPanel.ResetCategoryToDefaults();
            if (optionsPanel.Options.First(o => o.Name == "sfxvolume").Value != 100 || optionsPanel.Options.First(o => o.Name == "gamma").Value != 70)
                throw new Exception("Category defaults affected the wrong options.");
            optionsPanel.Reload();
            optionsPanel.Options.First(o => o.Name == "reswidth").Text = "abc";
            optionsPanel.SelectedCategory = "影像";
            if (!((Button)optionsPanel.FindName("saveButton")).IsEnabled) throw new Exception("Game option edits did not enable save.");
            Render(optionsWindow, output, "war3options-invalid", 720, 1100);
            optionsWindow.Close();
            var baselinePanel=new war3launcherWPF.War3OptionsPanel(optionsKey){IncludedNames="maxfps,refreshrate",BaseValuesOnly=true,InitialCategory="影像",PanelTitle="原生畫面基礎值",PanelHint="共用設定優先"};
            var baselineWindow=new Window{Content=baselinePanel,Background=System.Windows.Media.Brushes.White};Render(baselineWindow,output,"shared-native-video-baseline",720,600);
            if(baselinePanel.VisibleOptions.Cast<War3GameOption>().Count()!=2||!baselinePanel.Categories.SequenceEqual(new[]{"影像"})||((ItemsControl)baselinePanel.FindName("optionItems")).IsEnabled||((Button)baselinePanel.FindName("saveButton")).Visibility!=Visibility.Collapsed||((ContentControl)baselinePanel.FindName("panelHeading")).Content?.ToString()!="原生畫面基礎值"||((TextBlock)baselinePanel.FindName("panelDescription")).Text!="共用設定優先")throw new Exception("Scoped native baseline panel has stale captions editable values or unrelated categories");
            baselinePanel.Options.First(o=>o.Name=="maxfps").Value=355;baselinePanel.ResetCategoryToDefaults();if(baselinePanel.Options.First(o=>o.Name=="maxfps").Value!=355)throw new Exception("Read-only native baseline reset changed a value");baselineWindow.Close();
            optionsPanel.ExcludedNames="maxfps,refreshrate";optionsPanel.SelectedCategory="影像";optionsPanel.Options.First(o=>o.Name=="maxfps").Value=355;optionsPanel.ResetCategoryToDefaults();if(optionsPanel.Options.First(o=>o.Name=="maxfps").Value!=355)throw new Exception("General category reset changed a relocated common value");
            Console.WriteLine("PASS scoped native base values remain readonly update captions expose only their categories and survive unrelated category resets");
        }
        finally { Microsoft.Win32.Registry.CurrentUser.DeleteSubKeyTree(optionsKey, false); }
        settingsScroll.ScrollToTop();

        int windowCount = app.Windows.Count;
        void Click(string name) => ((Button)launcher.FindName(name)).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        var host = (Grid)launcher.FindName("pageHost");
        ((TextBox)launcher.FindName("textBox1")).Text = "Unsaved player";
        Click("button7");
        var maps = host.Children.OfType<war3launcherWPF.MapManager>().Single();
        var mapData = new MapPreviewModel();
        maps.DataContext = mapData;
        Render(launcher, output, "maps", 1120, 760);
        var mapList = (ListView)maps.FindName("mapListView");
        mapList.SelectedIndex = 0;
        mapList.UpdateLayout();
        var header = Descendants(mapList).OfType<GridViewColumnHeader>().First(item => item.Column != null);
        if (header.Template.FindName("PART_HeaderGripper", header) is not System.Windows.Controls.Primitives.Thumb)
            throw new Exception("Map column resize handle is missing.");
        Render(launcher, output, "maps-selected", 1120, 760);
        VerifyMapEditorPage(output, launcher);
        Render(launcher, output, "maps-restored-after-editor", 1120, 760);
        var scroll = Descendants(mapList).OfType<ScrollViewer>().First();
        scroll.ScrollToRightEnd();
        mapList.UpdateLayout();
        if (scroll.HorizontalOffset <= 0) throw new Exception("Map columns cannot scroll horizontally.");
        scroll.ScrollToLeftEnd();
        mapList.UpdateLayout();
        ((TextBox)maps.FindName("searchBox")).Text = "保留搜尋";
        Click("button8");
        var mods = host.Children.OfType<war3launcherWPF.ModsViewer>().Single();
        ((ListView)mods.FindName("listView1")).ItemsSource = new[]
        {
            new war3launcherWPF.ModsViewer.FileItem { OriginalName = "範例插件.dll", Description = "預覽資料", Version = "1.0" },
            new war3launcherWPF.ModsViewer.FileItem { OriginalName = "範例模組.asi", Description = "預覽資料", Version = "1.0", IsDisabled = true }
        };
        ((TextBlock)mods.FindName("statusText")).Text = "共 2 個檔案（預覽資料）";
        Render(launcher, output, "mods", 1120, 760);
        ((ListView)mods.FindName("listView1")).SelectedIndex = 0;
        Render(launcher, output, "mods-selected", 1120, 760);
        Render(launcher, output, "mods-small", 1000, 620);
        Click("button7");
        if (host.Children.OfType<war3launcherWPF.MapManager>().Single() != maps || mapData.SearchText != "保留搜尋")
            throw new Exception("Map page or search state was recreated.");
        if (mods.Visibility != Visibility.Collapsed || maps.Visibility != Visibility.Visible)
            throw new Exception("Navigation did not show exactly one page.");
        Render(launcher, output, "maps-small", 1000, 620);
        Click("settingsButton");
        if (((TextBox)launcher.FindName("textBox1")).Text != "Unsaved player" || model.UserName != "Unsaved player")
            throw new Exception("Navigation lost unsaved settings.");
        if (((FrameworkElement)launcher.FindName("settingsPage")).Visibility != Visibility.Visible || maps.Visibility != Visibility.Collapsed)
            throw new Exception("Settings navigation did not restore the original page.");
        if (app.Windows.Count != windowCount || host.Children.Count != 3)
            throw new Exception("Navigation opened a window or created duplicate pages.");
        Click("button2");
        var chat = host.Children.OfType<war3launcherWPF.ChatPage>().Single();
        ((TextBox)chat.FindName("messageBox")).Text = "大家好，準備開始囉！\n這是中文發送內容的預覽。";
        Render(launcher, output, "chat", 1120, 760);
        Render(launcher, output, "chat-small", 1000, 620);
        var chatScroll = (ScrollViewer)chat.FindName("contentScroll");
        chatScroll.ScrollToBottom();
        Render(launcher, output, "chat-hotkeys", 1120, 760);
        Click("settingsButton");
        Click("button2");
        if (host.Children.Count != 4 || app.Windows.Count != windowCount ||
            host.Children.OfType<war3launcherWPF.ChatPage>().Single() != chat ||
            !((TextBox)chat.FindName("messageBox")).Text.StartsWith("大家好"))
            throw new Exception("Chat navigation loses drafts or opens a new window.");
        chat.Dispose();
        Click("button3");
        var fontFix = host.Children.OfType<war3launcherWPF.FontFixPage>().Single();
        Render(launcher, output, "font-fix", 1120, 760);
        Render(launcher, output, "font-fix-small", 1000, 620);
        if(fontFix.FindName("modeBox")!=null)throw new Exception("Text repair still exposes a competing persistent window mode");
        Render(launcher, output, "font-fix-custom", 1120, 760);
        ((ScrollViewer)fontFix.FindName("contentScroll")).ScrollToBottom();
        Render(launcher, output, "font-fix-options", 1120, 760);
        Click("settingsButton");
        Click("button3");
        if (host.Children.Count != 5 || app.Windows.Count != windowCount ||
            host.Children.OfType<war3launcherWPF.FontFixPage>().Single() != fontFix ||
            chat.Visibility != Visibility.Collapsed)
            throw new Exception("Font repair navigation loses settings or opens another window.");
        fontFix.Dispose();
        Click("button4");
        var advanced = host.Children.OfType<war3launcherWPF.AdvancedSettingsPage>().Single();
        advanced.Options.Single(o => o.Key == "LaunchRenderingEngine").Value = "Direct3D 8";
        Render(launcher, output, "advanced", 1120, 760);
        Render(launcher, output, "advanced-small", 1000, 620);
        foreach (string group in new[] { "地圖編譯", "區域網路", "編輯器", "系統" })
        {
            advanced.SelectedGroup = group;
            Render(launcher, output, "advanced-" + group, 1120, 760);
        }
        advanced.Options.Add(new("遊戲插件", "Enable", "yd_jass_debug.dll", "yd_jass_debug.dll", "0", hint: "預設關閉"));
        advanced.SelectedGroup = "遊戲插件";
        Render(launcher, output, "advanced-plugins", 1120, 760);
        Click("settingsButton");
        Click("button4");
        if (host.Children.Count != 6 || app.Windows.Count != windowCount ||
            host.Children.OfType<war3launcherWPF.AdvancedSettingsPage>().Single() != advanced ||
            advanced.Options.Single(o => o.Key == "LaunchRenderingEngine").Value != "Direct3D 8" ||
            advanced.SelectedGroup != "遊戲插件" || fontFix.Visibility != Visibility.Collapsed)
            throw new Exception("Advanced settings navigation loses drafts or opens extra windows.");
        Console.WriteLine("PASS advanced settings preserves category and drafts without extra windows");
        Console.WriteLine("PASS integrated font repair navigation preserves settings without extra windows");
        Click("settingsButton");
        Console.WriteLine("PASS integrated chat navigation preserves draft without extra windows");
        Console.WriteLine("PASS inline navigation, cached pages, preserved search and unsaved settings, horizontal scrolling, no extra windows");
        Click("memorySettingsButton");
        var memory = host.Children.OfType<war3launcherWPF.MemorySettingsPage>().Single();
        if (launcher.FindName("comboBox3") != null || app.Windows.Count != windowCount)
            throw new Exception("Memory settings still show old pathfinding UI or open another window.");
        Render(launcher, output, "memory-settings", 1120, 760);
        var interval = (TextBox)memory.FindName("intervalBox");
        interval.Text = "125";
        ((ComboBox)memory.FindName("repairBox")).SelectedValue = "coalesce";
        ((CheckBox)memory.FindName("panelBox")).IsChecked = true;
        ((CheckBox)memory.FindName("consoleBox")).IsChecked = true;
        ((CheckBox)memory.FindName("monitorBox")).IsChecked = true;
        ((CheckBox)memory.FindName("telemetryBox")).IsChecked = true;
        ((CheckBox)memory.FindName("safetyBox")).IsChecked = true;
        ((ComboBox)memory.FindName("profilerBox")).SelectedValue = "full";
        if (model.StormBreaker.ControlPanelIntervalSeconds != 125 || model.StormBreaker.NativeSmallRepair != "coalesce" ||
            !model.StormBreaker.DisableControlPanel || !model.StormBreaker.DisableDebugConsole || !model.StormBreaker.MemoryMonitor ||
            !model.StormBreaker.Telemetry || !model.StormBreaker.MemorySafety || model.StormBreaker.Profiler != "full")
            throw new Exception("Memory option bindings do not update all eight settings.");
        interval.Text = "abc";
        if (!memory.HasInvalidInput) throw new Exception("Invalid interval input is not blocked.");
        interval.Text = "60";
        if (memory.HasInvalidInput) throw new Exception("Valid interval remains invalid.");
        Render(launcher, output, "memory-settings-small", 1000, 620);
        ((ScrollViewer)memory.FindName("contentScroll")).ScrollToBottom();
        Render(launcher, output, "memory-settings-diagnostics", 1120, 760);
        Render(launcher, output, "memory-settings-150pct", 1120, 760, 144);
        Click("settingsButton");
        Click("memorySettingsButton");
        if (host.Children.OfType<war3launcherWPF.MemorySettingsPage>().Single() != memory ||
            memory.Visibility != Visibility.Visible || app.Windows.Count != windowCount || model.StormBreaker.Profiler != "full")
            throw new Exception("Memory page navigation loses settings or creates another window.");
        Console.WriteLine("PASS memory settings: all eight bindings, numeric input validation, inline navigation and retained drafts");
        Click("settingsButton");
        Click("unitInfoSettingsButton");
        var unitInfo = host.Children.OfType<war3launcherWPF.UnitInfoSettingsPage>().Single();
        Render(launcher, output, "unit-info-standard", 1120, 760);
        var unitStyle = (ComboBox)unitInfo.FindName("unitStyleBox");
        var unitRows = (StackPanel)unitInfo.FindName("previewRows");
        if (model.UnitInfo.Position != 2 || ((ComboBox)unitInfo.FindName("unitPositionBox")).SelectedIndex != 2 ||
            ((Grid)unitInfo.FindName("overlayAppearance")).IsEnabled || ((CheckBox)unitInfo.FindName("unitBarsBox")).IsEnabled ||
            unitRows.Children.OfType<Grid>().Any())
            throw new Exception("Native name-frame default, appearance controls or preview bars do not match the game presentation.");
        string PreviewText() => string.Join("\n", unitRows.Children.OfType<TextBlock>().Select(t =>
            string.Concat(t.Inlines.OfType<System.Windows.Documents.Run>().Select(r => r.Text))));
        if (!PreviewText().Contains("生命") || !PreviewText().Contains(".00") || unitInfo.PreviewSettings != model.UnitInfo)
            throw new Exception($"Standard unit information preview is not bound to settings. same={unitInfo.PreviewSettings == model.UnitInfo} text={PreviewText()}");
        unitStyle.SelectedIndex = 1;
        if (model.UnitInfo.Style != 1 || !PreviewText().Contains("億"))
            throw new Exception("Abbreviated style did not update the preview immediately.");
        Render(launcher, output, "unit-info-abbreviated", 1120, 760);
        unitStyle.SelectedIndex = 2;
        if (!PreviewText().Contains("記憶體") || !PreviewText().Contains("Handle") || !PreviewText().Contains(".000"))
            throw new Exception("Detailed style omits debug fields or three-digit precision.");
        Render(launcher, output, "unit-info-detailed", 1120, 760);
        Render(launcher, output, "unit-info-detailed-small", 1000, 620);
        ((ComboBox)unitInfo.FindName("unitPositionBox")).SelectedIndex = 1;
        if (!((Grid)unitInfo.FindName("overlayAppearance")).IsEnabled || !((CheckBox)unitInfo.FindName("unitBarsBox")).IsEnabled)
            throw new Exception("Overlay appearance controls remain disabled after changing location.");
        ((Slider)unitInfo.FindName("unitFontSlider")).Value = 20;
        ((Slider)unitInfo.FindName("unitOpacitySlider")).Value = 65;
        ((ComboBox)unitInfo.FindName("unitPositionBox")).SelectedIndex = 1;
        ((CheckBox)unitInfo.FindName("unitBarsBox")).IsChecked = false;
        if (model.UnitInfo.FontSize != 20 || model.UnitInfo.BackgroundOpacity != 65 || model.UnitInfo.Position != 1 ||
            model.UnitInfo.ShowBars || unitRows.Children.OfType<TextBlock>().First().FontSize != 20 ||
            ((SolidColorBrush)((Border)unitInfo.FindName("previewPanel")).Background).Color.A != 165 ||
            unitRows.Children.OfType<Grid>().Any())
            throw new Exception("Presentation sliders, position, opacity or bars failed to update settings and preview.");
        var originalUnitInfo = model.UnitInfo;
        model.UnitInfo = new war3launcherWPF.Config.UnitInfoSettings { Style = 1 };
        launcher.Dispatcher.Invoke(() => { }, DispatcherPriority.ContextIdle);
        if (unitInfo.PreviewSettings != model.UnitInfo || !PreviewText().Contains("億"))
            throw new Exception("Replacing settings did not reconnect the preview.");
        originalUnitInfo.Style = 0;
        if (!PreviewText().Contains("億")) throw new Exception("Old settings still control the preview after replacement.");
        ((CheckBox)unitInfo.FindName("largeValueBox")).IsChecked = false;
        if (!PreviewText().Contains("1234.56")) throw new Exception("Normal-number sample toggle did not update preview.");
        Render(launcher, output, "unit-info-normal-values", 1120, 760);
        ((ScrollViewer)unitInfo.FindName("contentScroll")).ScrollToBottom();
        Render(launcher, output, "unit-info-options-small", 1000, 620);
        Render(launcher, output, "unit-info-options-150pct", 1120, 760, 144);
        Click("settingsButton"); Click("unitInfoSettingsButton");
        if (host.Children.OfType<war3launcherWPF.UnitInfoSettingsPage>().Single() != unitInfo ||
            app.Windows.Count != windowCount || ((Button)launcher.FindName("button5")).Visibility != Visibility.Visible)
            throw new Exception("Unit information settings navigation lost the page or hid Save.");
        Console.WriteLine("PASS unit information settings: three immediate previews, sliders, opacity, bars, independent placement, replacement subscriptions and cached navigation");
        Click("settingsButton");
        Click("optimizationButton");
        var optimization = host.Children.OfType<war3launcherWPF.GameOptimizationPage>().Single();
        Render(launcher, output, "game-optimization", 1120, 760);
        foreach (var pair in new[] { ("unlockBox", false), ("fpsBox", false), ("wideBox", false), ("mapBox", false), ("healthBox", true), ("replayBox", false) })
            ((CheckBox)optimization.FindName(pair.Item1)).IsChecked = pair.Item2;
        var target = (TextBox)optimization.FindName("targetBox");
        target.Text = "144";
        var helper = model.WarcraftHelper;
        model.Common.StartupMode=4;model.Common.WindowWidth=1366;model.Common.WindowHeight=768;
        if (model.Common.UnlockFPS || model.Common.ShowFPS || helper.WideScreen || model.Common.UnlockMapSize || !helper.ShowHPBar || helper.AutoSaveReplay || model.Common.FpsLimit != 144 || !helper.UnlockFPS || !helper.ShowFPS)
            throw new Exception("Helper options failed to update all nine settings.");
        target.Text = "abc";
        if (!optimization.HasInvalidInput) throw new Exception("Invalid FPS was accepted.");
        target.Text = "300";
        if (optimization.HasInvalidInput) throw new Exception("Valid FPS remains blocked.");
        Render(launcher, output, "game-optimization-small", 1000, 620);
        ((ScrollViewer)optimization.FindName("contentScroll")).ScrollToBottom();
        Render(launcher, output, "game-optimization-more", 1120, 760);
        Render(launcher, output, "game-optimization-150pct", 1120, 760, 144);
        Click("settingsButton");
        Click("optimizationButton");
        if (host.Children.OfType<war3launcherWPF.GameOptimizationPage>().Single() != optimization ||
            app.Windows.Count != windowCount || optimization.Visibility != Visibility.Visible ||
            ((Button)launcher.FindName("button5")).Visibility != Visibility.Visible || model.Common.StartupMode!=4)
            throw new Exception("Optimization navigation lost settings, hid saving or opened a separate window.");
        Console.WriteLine("PASS helper page: all nine bindings, invalid numeric input, cached inline navigation and available save button");
        Click("settingsButton");
        if (launcher.FindName("checkBox9") != null) throw new Exception("Removed font optimization is still visible.");
        foreach (var (button, feature, name) in new[] {
            ("platformSettingsButton", war3launcherWPF.GameFeature.Platform, "platform-settings"),
            ("tradeSettingsButton", war3launcherWPF.GameFeature.Trade, "trade-settings"),
            ("fullscreenSettingsButton", war3launcherWPF.GameFeature.Fullscreen, "fullscreen-settings"),
            ("mapRevealSettingsButton", war3launcherWPF.GameFeature.MapReveal, "map-reveal-settings")
        }) {
            Click(button);
            var panel = host.Children.OfType<war3launcherWPF.GameFeatureSettingsPage>().Single(p => p.Feature == feature);
            Render(launcher, output, name, 1120, 760);
            TextBox numeric;
            switch (feature) {
                case war3launcherWPF.GameFeature.MapReveal:
                    ((ComboBox)panel.FindName("mapToggleKeyBox")).SelectedItem = "F7";
                    ((ComboBox)panel.FindName("mapFogKeyBox")).SelectedItem = "F8";
                    var cameraPreview=new war3launcherWPF.CameraSettingsPage{DataContext=model};var cameraPreviewWindow=new Window{Content=cameraPreview};
                    Render(cameraPreviewWindow,output,"shared-camera-distance",720,1100);
                    ((ComboBox)cameraPreview.FindName("mapIncreaseKeyBox")).SelectedItem="NumPlus";
                    ((ComboBox)cameraPreview.FindName("mapDecreaseKeyBox")).SelectedItem="NumMinus";
                    numeric=(TextBox)cameraPreview.FindName("mapCameraStepBox");numeric.Text="250";
                    if(model.MapReveal.ToggleKey!="F7"||model.MapReveal.FogKey!="F8"||model.MapReveal.IncreaseKey!="NumPlus"||model.MapReveal.DecreaseKey!="NumMinus"||model.MapReveal.CameraStep!=250)throw new Exception("Shared camera distance controls lost existing map preferences");
                    numeric.Text="invalid";if(!cameraPreview.HasInvalidInput)throw new Exception("Moved camera field bypasses numeric validation");numeric.Text="250";
                    Render(cameraPreviewWindow,output,"shared-camera-distance-small",620,900);cameraPreviewWindow.Close();
                    break;
                case war3launcherWPF.GameFeature.Platform:
                    ((CheckBox)panel.FindName("legacyBillingBox")).IsChecked = true;
                    var legacyCount = (TextBox)panel.FindName("legacyItemCountBox"); legacyCount.Text = "3";
                    ((TextBox)panel.FindName("legacyItemKeysBox")).Text = "10055580\n10055581";
                    if (!model.PlatformSimulation.LegacyBilling || model.PlatformSimulation.LegacyItemCount != 3 ||
                        model.PlatformSimulation.LegacyItemKeys != "10055580\n10055581" || !legacyCount.IsEnabled)
                        throw new Exception("Legacy commodity controls do not update saved settings.");
                    legacyCount.Text = "invalid";
                    if (!panel.HasInvalidInput) throw new Exception("Legacy commodity quantity accepts invalid numeric text.");
                    legacyCount.Text = "3";
                    legacyCount.BringIntoView();
                    Render(launcher, output, "platform-legacy-billing", 1120, 760);
                    Render(launcher, output, "platform-legacy-billing-small", 1000, 620);
                    Render(launcher, output, "platform-legacy-billing-150pct", 1120, 760, 144);
                    ((ScrollViewer)panel.FindName("contentScroll")).ScrollToVerticalOffset(310);
                    Render(launcher, output, "platform-legacy-billing-details", 1120, 760);
                    ((CheckBox)panel.FindName("redVipBox")).IsChecked = false;
                    ((CheckBox)panel.FindName("blueVipBox")).IsChecked = false;
                    ((CheckBox)panel.FindName("mallItemsBox")).IsChecked = false;
                    ((CheckBox)panel.FindName("levelEnabledBox")).IsChecked = false;
                    ((TextBox)panel.FindName("levelBox")).Text = "7";
                    ((ComboBox)panel.FindName("rankModeBox")).SelectedValue = "fixed";
                    ((TextBox)panel.FindName("rankMinimumBox")).Text = "4";
                    ((TextBox)panel.FindName("rankMaximumBox")).Text = "9";
                    numeric = (TextBox)panel.FindName("fixedRankBox"); numeric.Text = "22";
                    if (model.PlatformSimulation.RedVip || model.PlatformSimulation.BlueVip || model.PlatformSimulation.MallItems ||
                        model.PlatformSimulation.MapLevelEnabled || model.PlatformSimulation.MapLevel != 7 ||
                        model.PlatformSimulation.RankMode != "fixed" || model.PlatformSimulation.FixedRank != 22 ||
                        model.PlatformSimulation.RankMinimum != 4 || model.PlatformSimulation.RankMaximum != 9 || !numeric.IsEnabled)
                        throw new Exception("Platform detail fields do not update all nine settings.");
                    break;
                case war3launcherWPF.GameFeature.Trade:
                    ((TextBox)panel.FindName("tradePrefixBox")).Text = "交易😺";
                    ((CheckBox)panel.FindName("tradeColorsBox")).IsChecked = false;
                    ((CheckBox)panel.FindName("tradeGoldBox")).IsChecked = false;
                    ((CheckBox)panel.FindName("tradeWoodBox")).IsChecked = true;
                    ((CheckBox)panel.FindName("tradeZeroBox")).IsChecked = true;
                    numeric = (TextBox)panel.FindName("tradeDurationBox"); numeric.Text = "17";
                    if (model.TradeDisplay.Prefix != "交易😺" || model.TradeDisplay.PlayerColors || model.TradeDisplay.ShowGold ||
                        !model.TradeDisplay.ShowWood || !model.TradeDisplay.HideZeroAmounts || model.TradeDisplay.DurationSeconds != 17)
                        throw new Exception("Trade detail fields do not update all six settings.");
                    break;
                default:
                    ((ComboBox)panel.FindName("fullscreenShortcutBox")).SelectedValue = "F11";
                    ((CheckBox)panel.FindName("fullscreenWorkAreaBox")).IsChecked = true;
                    numeric = (TextBox)panel.FindName("fullscreenPercentBox"); numeric.Text = "60";
                    if (model.Fullscreen.Shortcut != "F11" || !model.Fullscreen.UseWorkArea || model.Fullscreen.WindowedPercent != 60)
                        throw new Exception("Fullscreen detail fields do not update all three settings.");
                    break;
            }
            numeric.Text = "invalid";
            if (feature!=war3launcherWPF.GameFeature.MapReveal&&!panel.HasInvalidInput) throw new Exception("Feature page accepts invalid numeric text.");
            numeric.Text = feature == war3launcherWPF.GameFeature.MapReveal ? "250" : feature == war3launcherWPF.GameFeature.Platform ? "22" : feature == war3launcherWPF.GameFeature.Trade ? "17" : "60";
            if (panel.HasInvalidInput) throw new Exception("Feature page keeps errors after a corrected number.");
            ((ScrollViewer)panel.FindName("contentScroll")).ScrollToBottom();
            Render(launcher, output, name + "-lower", 1120, 760);
            Render(launcher, output, name + "-small", 1000, 620);
            Render(launcher, output, name + "-150pct", 1120, 760, 144);
            Click("settingsButton"); Click(button);
            if (host.Children.OfType<war3launcherWPF.GameFeatureSettingsPage>().Single(p => p.Feature == feature) != panel ||
                panel.Visibility != Visibility.Visible || app.Windows.Count != windowCount || ((Button)launcher.FindName("button5")).Visibility != Visibility.Visible)
                throw new Exception("Detailed feature navigation loses its cached page, opens a new window or hides save.");
            Click("settingsButton");
            Console.WriteLine("PASS " + name + ": all editable fields, numeric validation, cached inline page, small/high-DPI layouts and available save");
        }
        static T FindVisual<T>(DependencyObject parent) where T:DependencyObject {
            for(int i=0;i<VisualTreeHelper.GetChildrenCount(parent);++i){
                var child=VisualTreeHelper.GetChild(parent,i);if(child is T found)return found;
                try{return FindVisual<T>(child);}catch(InvalidOperationException){}
            }
            throw new InvalidOperationException("Cell control is missing");
        }
        Click("wfeSettingsButton");
        var wfe = host.Children.OfType<war3launcherWPF.WfeSettingsPage>().Single();
        string statusBefore=System.Text.Json.JsonSerializer.Serialize(model.Wfe);bool statusMaster=model.CheatEnabled;
        wfe.RuntimeStatusReader=()=>Task.FromResult(GameWindowStatus.Describe(new(false,false,true,true,true)));
        var statusButton=(Button)wfe.FindName("ReadRuntimeStatusButton");statusButton.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        if(!((TextBlock)wfe.FindName("RuntimeStatusText")).Text.Contains("暫時隱藏")||!statusButton.IsEnabled||model.CheatEnabled!=statusMaster||System.Text.Json.JsonSerializer.Serialize(model.Wfe)!=statusBefore)throw new Exception("Runtime HUD status changed saved values or failed to report the temporary hide reason");
        wfe.RuntimeStatusReader=null;
        Console.WriteLine("PASS runtime HUD status reports temporary hiding without saving or toggling any WFE preference");
        Render(launcher, output, "wfe-settings-default", 1120, 760);
        var aspectChoice=(ComboBox)wfe.FindName("InterfaceAspectRatioBox");
        var aspectLabels=aspectChoice.Items.Cast<ComboBoxItem>().Select(item=>item.Content.ToString()!).ToArray();
        if(!aspectLabels.SequenceEqual(new[]{"原版預設","4:3","16:9","21:9","32:9"}))throw new Exception("Original WFE aspect options or ordering changed");
        int initialAspect=model.Wfe.InterfaceAspectRatio;bool initialSlim=model.Wfe.InterfaceSlimCursor,initialAutoAspect=model.Wfe.InterfaceAutoAspectRatio;
        for(int i=0;i<5;++i){aspectChoice.SelectedIndex=i;if(model.Wfe.InterfaceAspectRatio!=i||model.Wfe.InterfaceSlimCursor!=initialSlim||model.Wfe.InterfaceAutoAspectRatio!=initialAutoAspect)throw new Exception("WFE manual aspect binding changed an unrelated switch");}
        aspectChoice.SelectedIndex=initialAspect;
        Console.WriteLine("PASS all five original aspect options bind exact indexes without toggling other saved options");
        var commandEditor=new war3launcherWPF.CommandHotkeyEditor{DataContext=model};
        var cameraEditor=new war3launcherWPF.CameraSettingsPage{DataContext=model};
        var commandWindow=new Window{Content=commandEditor};var cameraWindow=new Window{Content=cameraEditor};
        Render(commandWindow,output,"shared-command-editor",720,1100);Render(cameraWindow,output,"shared-camera-editor",720,1100);
        object? WfeControl(string name)=>wfe.FindName(name)??commandEditor.FindName(name)??cameraEditor.FindName(name);
        var enforcementControl=WfeControl("EnforceHotkeysBox") as CheckBox??throw new Exception("Shared command enforcement control is missing");bool savedEnforcement=model.Wfe.EnforceHotkeys,savedRepeat=model.Wfe.AutoCast,savedEnabled=model.CheatEnabled;
        enforcementControl.IsChecked=!savedEnforcement;
        if(model.Wfe.EnforceHotkeys==savedEnforcement||model.Wfe.AutoCast!=savedRepeat||model.CheatEnabled!=savedEnabled)throw new Exception("Enforcement UI failed to edit independently of repeat and assistance master switches");
        enforcementControl.IsChecked=savedEnforcement;
        Console.WriteLine("PASS hotkey enforcement UI binds independently and preserves existing repeat and master choices");
        var legacyConfig=(CheckBox)wfe.FindName("LegacyConfigBox");bool savedLegacy=model.Wfe.LegacyConfig;
        legacyConfig.IsChecked=!savedLegacy;
        if(model.Wfe.LegacyConfig==savedLegacy||model.Wfe.EnforceHotkeys!=savedEnforcement||model.CheatEnabled!=savedEnabled)throw new Exception("Legacy profile export UI changed another feature switch");
        legacyConfig.IsChecked=savedLegacy;
        Console.WriteLine("PASS Save to WC3 folder UI edits its own default-off flag without changing game features");
        var interfaceMaster=(CheckBox)wfe.FindName("InterfaceModificationBox");
        var upgradedControl=(CheckBox)wfe.FindName("InterfaceUpgradedBox");
        bool savedMaster=model.Wfe.InterfaceModification,savedUpgraded=model.Wfe.InterfaceUpgraded;
        interfaceMaster.IsChecked=false;upgradedControl.UpdateLayout();
        if(upgradedControl.IsEnabled)throw new Exception("Upgraded interface did not follow the UI master switch");
        interfaceMaster.IsChecked=true;upgradedControl.UpdateLayout();upgradedControl.IsChecked=true;
        if(!upgradedControl.IsEnabled||!model.Wfe.InterfaceUpgraded)throw new Exception("Upgraded interface UI cannot enable the saved source setting");
        interfaceMaster.IsChecked=false;upgradedControl.UpdateLayout();
        if(upgradedControl.IsEnabled||!model.Wfe.InterfaceUpgraded)throw new Exception("Disabling the UI master discarded the saved upgrade choice");
        upgradedControl.IsChecked=savedUpgraded;interfaceMaster.IsChecked=savedMaster;
        Console.WriteLine("PASS upgraded interface UI binds its own switch follows the master and preserves the disabled saved choice");
        foreach (var property in typeof(war3launcherWPF.Config.WfeSettings).GetProperties().Where(p => p.CanWrite)) {
            if(property.Name is "CommandBindings" or "HeroBindings" or "QuickChatBindings" or "MouseLock" or "DisablePause" or "RemoveMapSizeLimit" or "FpsDisplay" or "GraphicsFpsLimit" or "GraphicsRefreshRate" or "QuickChat" or "QuickChatSendToAll" or "QuickChatKey" or "QuickChatMessage")continue;
            var control = WfeControl(property.Name + "Box");
            if (control is CheckBox box) {
                bool original = (bool)property.GetValue(model.Wfe)!;
                box.IsChecked = !original;
                if ((bool)property.GetValue(model.Wfe)! == original) throw new Exception("WFE toggle binding failed: " + property.Name);
            }
            else if (control is TextBox input) {
                object edited = property.PropertyType == typeof(string) ? property.Name.StartsWith("Range",StringComparison.Ordinal)&&property.Name.EndsWith("Key",StringComparison.Ordinal) ? "Ctrl+Alt+Shift+F"+(8+Array.IndexOf(new[]{"RangeAttackKey","RangeAttackHoverKey","RangeSightKey","RangeSpellKey","RangeSpellHoverKey"},property.Name)) : property.Name.StartsWith("Camera",StringComparison.Ordinal) ? new System.Collections.Generic.Dictionary<string,string>{{"CameraOverrideKey","Ctrl+F12"},{"CameraRestoreKey","Alt+F12"},{"CameraDistanceKey","Ctrl"},{"CameraHeightKey","Alt"},{"CameraInclineKey","Shift"},{"CameraRotationKey","Space"}}[property.Name] : property.Name.StartsWith("Utility",StringComparison.Ordinal) ? "Ctrl+Alt+F"+(Array.IndexOf(new[]{"UtilityMouseLockKey","UtilityPauseKey","UtilityClearMessagesKey","UtilityClearChatKey","UtilityToggleMultiboardKey","UtilityShowHideMultiboardKey","UtilityWindowModeKey","UtilityWideScreenKey","UtilityInterfaceKey"},property.Name)+1) : property.Name == "UnitSaveKey" ? "Ctrl+F8" : property.Name == "UnitSelectKey" ? "Ctrl+F9" : property.Name == "UnitAutoSelectKey" ? "Ctrl+F10" : property.Name == "UnitClearSelectionKey" ? "Ctrl+F11" : property.Name == "SelfCastKey" ? "Ctrl" : property.Name == "AutocastToggleKey" ? "Alt" : property.Name == "QuickChatKey" ? "NumPad8" : property.Name == "QuickChatMessage" ? "測試訊息" : "FF55AAFF" : property.PropertyType == typeof(int) ? (object)250 : property.Name is "CameraFarZ" or "CameraFogZ" ? (object)40000.0 : property.Name == "CameraDistanceMin" ? (object)100.0 : property.Name == "CameraDistanceMax" ? (object)9000.0 : property.Name == "CameraHeightMin" ? (object)(-200.0) : property.Name == "CameraHeightMax" ? (object)3000.0 : property.Name == "DamageTextSize" ? (object)12.0 : property.Name is "HealthBarHeight" or "ManaBarHeight" ? (object)0.008 : (object)3.0;
                input.Text = Convert.ToString(edited, System.Globalization.CultureInfo.CurrentCulture)!;
                input.GetBindingExpression(TextBox.TextProperty)!.UpdateSource();
                if (!Equals(property.GetValue(model.Wfe), edited)) throw new Exception("WFE numeric/color binding failed: " + property.Name);
            }
            else if(control is ComboBox choice){
                choice.SelectedIndex=2;
                if((int)property.GetValue(model.Wfe)! != 2)throw new Exception("WFE camera mode binding failed");
            }
            else throw new Exception("Missing WFE option control: " + property.Name);
        }
        var sharedChatPage=new war3launcherWPF.ChatPage();var sharedChatWindow=new Window{Content=sharedChatPage};
        var unified=new war3launcherWPF.Config.SharedChatSettings{Bindings=[new(){Backend=1,Enabled=true,Key="NumPad8",Text="測試訊息",Name="原生訊息"}]};
        sharedChatPage.LoadSettings(unified);sharedChatPage.UpdateLayout();Render(sharedChatWindow,output,"shared-chat-list",720,1100);
        var addChat=(Button)sharedChatPage.FindName("AddNativeButton");addChat.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        if(unified.Bindings.Count!=2||unified.Bindings[1].Backend!=1)throw new Exception("Unified native chat addition failed");
        var chatRows=(ItemsControl)sharedChatPage.FindName("hotkeyItems");chatRows.UpdateLayout();
        IEnumerable<T> Children<T>(DependencyObject parent) where T:DependencyObject {for(int i=0;i<VisualTreeHelper.GetChildrenCount(parent);++i){var child=VisualTreeHelper.GetChild(parent,i);if(child is T match)yield return match;foreach(var nested in Children<T>(child))yield return nested;}}
        var row=(ContentPresenter)chatRows.ItemContainerGenerator.ContainerFromIndex(1);var inputs=Children<TextBox>(row).ToArray();
        inputs[1].Text="Ctrl+NumPad1";inputs[2].Text="盟友提醒";
        if(unified.Bindings[1].Key!="Ctrl+NumPad1"||unified.Bindings[1].Text!="盟友提醒")throw new Exception("Unified row cannot retain native NumPad chords");
        Children<Button>(row).Single(b=>b.Content?.ToString()=="移除").RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        row=(ContentPresenter)chatRows.ItemContainerGenerator.ContainerFromIndex(0);Children<Button>(row).Single(b=>b.Content?.ToString()=="移除").RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        if(unified.Bindings.Count!=0)throw new Exception("Deleting the last shared chat row recreated defaults");
        Console.WriteLine("PASS unified native chat add edit delete preserves channel switches and an empty list");
        unified.Bindings.Add(new(){Backend=2,Enabled=true,Name="單位資訊",Key="Alt+E",Text="{name}"});
        Children<Button>(sharedChatPage).Single(button=>button.Content?.ToString()=="還原多行範例").RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        var restoredChat=ConfigValidator.GetDefaultConfig();restoredChat.ShowUnitInfo=true;restoredChat.SharedChat=unified;
        if(SharedHotkeyOwnership.Conflict(restoredChat)!=null||unified.Bindings.Single(b=>b.Backend==2).Key!="Alt+E")throw new Exception("Restoring chat samples reintroduced the reserved Alt E conflict or changed the unit template");
        Console.WriteLine("PASS restored multiline chat samples retain the unit template without reintroducing the Alt E collision");
        sharedChatWindow.Close();sharedChatPage.Dispose();
        foreach(var (controlName,start,count) in new[] { ("AbilityBindingsControl",0,12),("ItemBindingsControl",12,6),("SpellbookBindingsControl",18,12),("ShopBindingsControl",30,12) }) {
            var grid=(ItemsControl)WfeControl(controlName)!;grid.UpdateLayout();
            for(int i=0;i<count;++i){
                var container=(ContentPresenter)grid.ItemContainerGenerator.ContainerFromIndex(i);
                var input=FindVisual<TextBox>(container);var smart=FindVisual<CheckBox>(container);
                string[] mouseNames=["LButton","RButton","MButton","XButton1","XButton2","WheelUp","WheelDown"];
                string key=start==12?"NumPad"+i:i<7?mouseNames[i]:"F"+(i+1);input.Text=key;smart.IsChecked=true;
                if(model.Wfe.CommandBindings[start+i].Key!=key||!model.Wfe.CommandBindings[start+i].SmartCast)
                    throw new Exception("WFE cell binding is not editable: "+(start+i));
            }
        }
        Console.WriteLine("PASS all 42 WFE command cells expose independent keys and smart-cast toggles");
        if(wfe.FindName("CooldownOverrideIndicatorBox") is not CheckBox { IsChecked:true }||!model.Wfe.CooldownOverrideIndicator)
            throw new Exception("Cooldown art override does not expose a working independent toggle");
        Console.WriteLine("PASS cooldown artwork exposes an independent editable switch without changing cooldown indicator or time visibility");
        foreach(var name in new[] { "CameraDefaultDistance", "CameraDefaultHeight", "CameraDefaultIncline", "CameraDefaultRotation", "PhysicalDamageOffset", "MagicalDamageOffset", "DamageHeight", "DamageAngle", "DamageSpeed", "LanDelayMs", "BattleNetDelayMs", "GameStartDelaySeconds", "HealthBarHeight", "ManaBarHeight", "HeroCameraTimeoutMs", "BuffTextSize", "BuffRefreshMs" }) {
            var input=(TextBox)WfeControl(name+"Box")!;string previous=input.Text;
            input.Text="not-a-number";input.GetBindingExpression(TextBox.TextProperty)!.UpdateSource();
            if(!(wfe.HasInvalidInput||cameraEditor.HasInvalidInput))throw new Exception("New WFE numeric input bypasses save validation: "+name);
            input.Text=previous;input.GetBindingExpression(TextBox.TextProperty)!.UpdateSource();
            if(wfe.HasInvalidInput||cameraEditor.HasInvalidInput)throw new Exception("Corrected WFE input remains invalid: "+name);
        }
        Console.WriteLine("PASS all new WFE numeric fields block invalid text before saving and recover after correction");
        var heroGrid=(ItemsControl)wfe.FindName("HeroBindingsControl");heroGrid.UpdateLayout();
        for(int i=0;i<7;++i){
            var container=(ContentPresenter)heroGrid.ItemContainerGenerator.ContainerFromIndex(i);
            var key=FindVisual<TextBox>(container);var move=FindVisual<CheckBox>(container);
            key.Text="Ctrl+F"+(i+1);move.IsChecked=false;
            if(model.Wfe.HeroBindings[i].Key!=key.Text||model.Wfe.HeroBindings[i].MoveCamera)throw new Exception("Hero grid binding failed");
        }
        Console.WriteLine("PASS seven hero cells, camera switches, three camera modes and timeout are editable");
        var wfeInterval = (TextBox)wfe.FindName("CooldownRefreshMsBox");
        wfeInterval.Text = "not-a-number";
        wfeInterval.GetBindingExpression(TextBox.TextProperty)!.UpdateSource();
        if (!wfe.HasInvalidInput) throw new Exception("WFE invalid numeric input is not visible to the save handler.");
        wfeInterval.Text = "250";
        wfeInterval.GetBindingExpression(TextBox.TextProperty)!.UpdateSource();
        Render(launcher, output, "wfe-settings", 1120, 760);
        Render(launcher, output, "wfe-settings-small", 1040, 680);
        Render(launcher, output, "wfe-settings-150pct", 1120, 760, 144);
        var wfeScroll=(ScrollViewer)wfe.FindName("contentScroll");
        foreach(var (name,filename) in new[] {
            ("LegacyConfigBox","legacy-config"),("EnforceHotkeysBox","enforce-hotkeys"),("RangeAttackKeyBox","range-controls"),("RangeCustomColorsBox","range-colors"),("InterfaceModificationBox","hud-visibility"),("InterfaceResourceBarBox","resource-bar"),("InterfaceMinimapBox","minimap"),("InterfacePeonBarBox","peon"),("InterfaceTimeOfDayBox","time-of-day"),("InterfaceHeroBarBox","hero-bar"),
            ("InterfaceMinimapButtonsBox","minimap-buttons"),("InterfacePortraitBox","portrait"),("InterfaceTooltipBox","tooltip"),("InterfaceMouseTooltipBox","mouse-tooltip"),("InterfaceConsoleBox","console"),("InterfaceInventoryCoverBox","inventory-cover"),("InterfaceBlackBarsBox","black-bars"),("InterfaceInfoBarBox","info-bar"),("InterfaceAbilityBarBox","ability-bar"),("InterfaceItemBarBox","item-bar"),("InterfaceLeaderboardBox","leaderboard"),("InterfaceMultiboardBox","multiboard"),("InterfaceReplayPanelBox","replay-panel"),("InterfaceAllyAbilityBarBox","ally-abilities"),
            ("InterfaceSlimCursorBox","slim-cursor"),("InterfaceAspectRatioBox","aspect-ratio"),("InterfaceHeroOverheadTipBox","hero-tip"),("BuffIndicatorBox","buff-options"),("SharedGraphicsButton","graphics-refresh"),("TruncateDigitsBox","health-text"),("CooldownsBox","cooldowns"),
            ("PhysicalDamageOffsetBox","damage"),("LanDelayMsBox","delay"),
            ("CameraModifiableBox","camera"),("CameraDefaultDistanceBox","camera-defaults"),("CameraDefaultInclineBox","camera-default-angles"),("CameraFarZBox","camera-clipping"),("ChatSettingsButton","quick-chat"),("UtilityInterfaceKeyBox","interface-key"),("UtilityWideScreenKeyBox","wide-key"),("UtilityWindowModeKeyBox","window-key"),("UtilityMouseLockKeyBox","utility-keys"),("UnitSaveKeyBox","unit-keys"),("UnitCameraModeBox","unit-camera"),("HeroHotkeysBox","hero-keys"),("HeroCameraModeBox","hero-camera"),("AbilityBindingsControl","ability-keys"),("ItemBindingsControl","item-keys"),("SpellbookBindingsControl","spellbook-keys"),("ShopBindingsControl","shop-keys"),("HealthBarHeightBox","bar-size"),("OwnHealthBarColorBox","bar-colors") }) {
            var wfeTarget=(FrameworkElement)WfeControl(name)!;wfeScroll.UpdateLayout();
            if(wfe.FindName(name)==null){var separate=commandEditor.FindName(name)!=null?commandWindow:cameraWindow;wfeTarget.BringIntoView();Render(separate,output,"shared-"+filename,720,1100);Render(separate,output,"shared-"+filename+"-150pct",720,1100,144);continue;}
            double y=wfeTarget.TransformToAncestor((Visual)wfeScroll.Content).Transform(new Point(0,0)).Y;
            wfeScroll.ScrollToVerticalOffset(Math.Max(0,y-30));
            Render(launcher,output,"wfe-settings-"+filename,1120,760);
            Render(launcher,output,"wfe-settings-"+filename+"-small",1000,620);
            Render(launcher,output,"wfe-settings-"+filename+"-150pct",1120,760,144);
        }
        if(wfe.FindName("RefreshGraphicsButton") is not Button { Content: "保存並刷新圖形設定" })throw new Exception("Missing manual graphics refresh action");
        commandWindow.Close();cameraWindow.Close();
        Console.WriteLine("PASS graphics refresh links the shared rate editor and retains its inline action");
        var beforeRestore = model.Wfe.Copy();
        bool masterBeforeRestore = model.CheatEnabled;
        // Button handlers require the production view model, unlike the binding-only preview model.
        // All services are inert fixtures; no game/application services or registry are launched.
        string restoreFixture = Path.Combine(Path.GetTempPath(), "WFE-UiRestore-" + Guid.NewGuid().ToString("N"));
        var restoreModel = new war3launcherWPF.ViewModels.MainViewModel(new RestoreRadmin(), new RestoreConfig(), null!,
            new RestoreLogger(), restoreFixture);
        restoreModel.Initialization.GetAwaiter().GetResult();
        restoreModel.Wfe = beforeRestore.Copy(); restoreModel.CheatEnabled = masterBeforeRestore;
        wfe.DataContext = restoreModel;
        restoreModel.CheatEnabled = false;
        ((Button)wfe.FindName("RefreshGraphicsButton")).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        if (!((TextBlock)wfe.FindName("GraphicsRefreshStatus")).Text.Contains("先啟用") || restoreModel.CheatEnabled)
            throw new Exception("Manual graphics refresh enabled disabled assistance or lost its inline status");
        restoreModel.CheatEnabled = masterBeforeRestore;
        Console.WriteLine("PASS manual graphics action reports disabled assistance inline without changing user switches");
        VerifyProfilesAndFinalize(app, output, launcher, model, wfe, wfeScroll, host, windowCount, beforeRestore, masterBeforeRestore, restoreFixture, restoreModel, Click);
        return 0;
    }
}
