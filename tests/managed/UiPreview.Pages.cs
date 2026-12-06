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
    private static void VerifyProfilesAndFinalize(Application app, string output, war3launcherWPF.MainWindow launcher, PreviewModel model, war3launcherWPF.WfeSettingsPage wfe, ScrollViewer wfeScroll, Grid host, int windowCount, war3launcherWPF.Config.WfeSettings beforeRestore, bool masterBeforeRestore, string restoreFixture, war3launcherWPF.ViewModels.MainViewModel restoreModel, Action<string> Click)
    {
        var profileInitial=restoreModel.Wfe.Copy();bool profileMaster=restoreModel.CheatEnabled;
        var profileStore=new WfeProfileStore(restoreFixture);
        var profileChoice=(ComboBox)wfe.FindName("WfeProfilesBox");var profileName=(TextBox)wfe.FindName("WfeProfileNameBox");var profileStatus=(TextBlock)wfe.FindName("WfeProfilesStatus");
        void ProfileClick(string name)=>((Button)wfe.FindName(name)).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        string profileIni=Path.Combine(restoreFixture,"preview-profile.ini");
        try{
            restoreModel.Wfe=new(){DamageTextSize=15,InterfaceAllyAbilityBar=true};profileName.Text="日常";ProfileClick("AddWfeProfileButton");
            if(profileStore.Scan().Entries.Count!=1||restoreModel.Wfe.DamageTextSize!=15||restoreModel.CheatEnabled!=profileMaster)throw new Exception("Profile add changed active settings or failed");
            string exportId=((WfeProfileStore.Entry)profileChoice.SelectedItem).Id;
            bool exportWasEnabled=restoreModel.Wfe.LegacyConfig;
            ((CheckBox)wfe.FindName("LegacyConfigBox")).IsChecked=true;
            var saveWithoutFeedback=typeof(war3launcherWPF.ViewModels.MainViewModel).GetMethod("SaveConfigAsync",System.Reflection.BindingFlags.Instance|System.Reflection.BindingFlags.NonPublic,null,new[]{typeof(bool)},null)!;
            ((Task)saveWithoutFeedback.Invoke(restoreModel,new object[]{false})!).GetAwaiter().GetResult();
            string selectedExport=Path.Combine(restoreFixture,"Profiles",exportId+".ini");
            if(!File.Exists(selectedExport)||!WfeLegacyImport.ReadProfile(selectedExport).LegacyConfig||profileStore.SelectedId()!=null)throw new Exception("Save to WC3 folder did not export the currently selected UI profile independently of apply metadata");
            ((CheckBox)wfe.FindName("LegacyConfigBox")).IsChecked=exportWasEnabled;
            File.Delete(selectedExport);Directory.Delete(Path.GetDirectoryName(selectedExport)!);
            Console.WriteLine("PASS actual WFE profile selection checkbox and main save export the selected profile without applying it or changing metadata");
            var profileSize=(TextBox)wfe.FindName("DamageTextSizeBox");profileSize.Text="invalid";profileSize.GetBindingExpression(TextBox.TextProperty)!.UpdateSource();
            profileName.Text="無效輸入";ProfileClick("AddWfeProfileButton");ProfileClick("SaveWfeProfileButton");
            if(profileStore.Scan().Entries.Count!=1||profileStore.Load(((WfeProfileStore.Entry)profileChoice.SelectedItem).Id).Settings.DamageTextSize!=15||!wfe.HasInvalidInput)throw new Exception("Profile actions saved stale values behind invalid numeric input");
            profileSize.Text="15";profileSize.GetBindingExpression(TextBox.TextProperty)!.UpdateSource();
            if(wfe.HasInvalidInput)throw new Exception("Profile input validation did not recover after correction");
            profileName.Text="對戰";ProfileClick("AddWfeProfileButton");
            string chosenProfile=((WfeProfileStore.Entry)profileChoice.SelectedItem).Id;
            string damagedSelector=Path.Combine(profileStore.DirectoryPath,"selection.json");File.WriteAllText(damagedSelector,"invalid selector");
            ProfileClick("RefreshWfeProfilesButton");
            var damagedPage=new war3launcherWPF.WfeSettingsPage{DataContext=restoreModel};
            if(profileChoice.Items.Count!=2||profileChoice.SelectedItem!=null||!profileStatus.Text.Contains("識別碼")||((ComboBox)damagedPage.FindName("WfeProfilesBox")).Items.Count!=2||File.ReadAllText(damagedSelector)!="invalid selector")throw new Exception("Damaged profile selection hid valid profiles or silently changed metadata");
            profileChoice.SelectedValue=chosenProfile;
            restoreModel.Wfe=new(){DamageTextSize=14,InterfaceAllyAbilityBar=false};ProfileClick("LoadWfeProfileButton");
            if(restoreModel.Wfe.DamageTextSize!=15||!restoreModel.Wfe.InterfaceAllyAbilityBar||restoreModel.CheatEnabled!=profileMaster)throw new Exception("Profile selection did not load complete settings independently of master");
            restoreModel.Wfe.DamageTextSize=17;ProfileClick("SaveWfeProfileButton");
            var selected=profileChoice.SelectedItem as WfeProfileStore.Entry??throw new Exception("Updated profile selection is missing");
            if(profileStore.Load(selected.Id).Settings.DamageTextSize!=17)throw new Exception("Profile update button failed");
            profileStore.Save(selected,new(){DamageTextSize=16});ProfileClick("LoadWfeProfileButton");
            if(restoreModel.Wfe.DamageTextSize!=17||!profileStatus.Text.Contains("變更"))throw new Exception("Stale profile UI overwrote current settings");
            ProfileClick("RefreshWfeProfilesButton");ProfileClick("LoadWfeProfileButton");
            if(restoreModel.Wfe.DamageTextSize!=16)throw new Exception("Profile refresh did not recover a concurrent update");
            var secondPage=new war3launcherWPF.WfeSettingsPage{DataContext=restoreModel};
            if(restoreModel.Wfe.DamageTextSize!=16||((ComboBox)secondPage.FindName("WfeProfilesBox")).SelectedValue as string!=profileStore.SelectedId())throw new Exception("Profile reopening replaced active settings or forgot UI selection");
            wfeScroll.ScrollToVerticalOffset(0);wfeScroll.UpdateLayout();
            Render(launcher,output,"wfe-settings-profiles",1120,760);Render(launcher,output,"wfe-settings-profiles-small",1000,620);Render(launcher,output,"wfe-settings-profiles-150pct",1120,760,144);
            wfe.ConfirmProfileDeletion=_=>false;ProfileClick("DeleteWfeProfileButton");
            if(profileStore.Scan().Entries.Count!=2)throw new Exception("Cancelled profile deletion changed files");
            wfe.ConfirmProfileDeletion=_=>true;ProfileClick("DeleteWfeProfileButton");
            if(profileStore.Scan().Entries.Count!=1||restoreModel.Wfe.DamageTextSize!=16||restoreModel.CheatEnabled!=profileMaster)throw new Exception("Confirmed profile deletion removed active settings");
            const string importedIni="[INTERFACE]\r\nISALLYABILITYBAR=yes\r\nISCUSTOMUIDRAW=no\r\n[DAMAGEDRAW]\r\nSIZE=15\r\n";File.WriteAllText(profileIni,importedIni);
            wfe.SelectProfileImport=()=>profileIni;profileName.Text="匯入測試";ProfileClick("ImportWfeProfileButton");
            if(profileStore.Scan().Entries.Count!=2||restoreModel.Wfe.DamageTextSize!=16||File.ReadAllText(profileIni)!=importedIni)throw new Exception("Profile INI import modified original bytes or active settings");
            ProfileClick("LoadWfeProfileButton");
            if(restoreModel.Wfe.DamageTextSize!=15||!restoreModel.Wfe.InterfaceAllyAbilityBar||restoreModel.CheatEnabled!=profileMaster)throw new Exception("Imported profile did not apply original switches");
            wfe.SelectProfileImport=()=>null;ProfileClick("ImportWfeProfileButton");
            if(profileStore.Scan().Entries.Count!=2||File.Exists(Path.Combine(restoreFixture,"config.json")))throw new Exception("Cancelled import created files or profile actions wrote active config");
            Console.WriteLine("PASS WFE profile UI adds saves refreshes applies imports and confirms deletion without changing master active config or original INI");
            Console.WriteLine("PASS WFE profile UI retains valid selectable profiles and original metadata when last-selection record is damaged");
        }
        finally{
            wfe.ConfirmProfileDeletion=null;wfe.SelectProfileImport=null;restoreModel.Wfe=profileInitial;
            foreach(var entry in profileStore.Scan().Entries)profileStore.Delete(entry);
            foreach(string file in new[]{".write.lock","selection.json"})File.Delete(Path.Combine(profileStore.DirectoryPath,file));
            Directory.Delete(profileStore.DirectoryPath);File.Delete(profileIni);
        }
        Descendants(wfe).OfType<Button>().Single(b => b.Content as string == "套用舊版啟用狀態")
            .RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        var originalPreset = new war3launcherWPF.Config.WfeSettings();
        foreach (var property in typeof(war3launcherWPF.Config.WfeSettings).GetProperties().Where(p => p.CanWrite)) {
            object? expected = property.GetValue(property.PropertyType == typeof(bool) ? originalPreset : beforeRestore);
            if (!(property.Name=="QuickChatBindings" ? restoreModel.Wfe.QuickChatBindings.Select(r=>(r.Key,r.Message)).SequenceEqual(beforeRestore.QuickChatBindings.Select(r=>(r.Key,r.Message))) : property.Name=="HeroBindings" ? restoreModel.Wfe.HeroBindings.Select(h=>h.Key).SequenceEqual(beforeRestore.HeroBindings.Select(h=>h.Key))&&restoreModel.Wfe.HeroBindings.Select(h=>h.MoveCamera).SequenceEqual(originalPreset.HeroBindings.Select(h=>h.MoveCamera)) : property.Name=="CommandBindings" ? restoreModel.Wfe.CommandBindings.Select(b=>b.Key).SequenceEqual(beforeRestore.CommandBindings.Select(b=>b.Key))&&restoreModel.Wfe.CommandBindings.All(b=>!b.SmartCast) : Equals(property.GetValue(restoreModel.Wfe), expected))) throw new Exception("WFE restore button changed the wrong state: " + property.Name);
        }
        if (restoreModel.CheatEnabled != masterBeforeRestore) throw new Exception("WFE restore enabled the master switch.");
        Directory.CreateDirectory(Path.Combine(restoreFixture, "Mods", "Profiles"));
        string customOldProfile = File.ReadAllText(Path.Combine(AppContext.BaseDirectory, "fixtures", "previous-WFEConfig.ini"))
            .Replace("LOADINGNOTIFICATION = yes", "LOADINGNOTIFICATION = no")
            .Replace("ISDRAWBUFFDURATION = yes", "ISDRAWBUFFDURATION = no")
            .Replace("ISPERCENT = no", "ISPERCENT = yes");
        string customProfilePath = Path.Combine(restoreFixture, "Mods", "Profiles", "custom.ini");
        string customSelectorPath = Path.Combine(restoreFixture, "Mods", "WFESettings.ini");
        try {
            File.WriteAllText(customProfilePath, customOldProfile);
            File.WriteAllText(customSelectorPath, "[SELECTED]\nFILE=custom.ini\n");
            var expectedOldStates = WfeLegacyImport.Read(restoreFixture)!;
            Descendants(wfe).OfType<Button>().Single(b => b.Content as string == "套用舊版啟用狀態")
                .RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            foreach (var property in typeof(war3launcherWPF.Config.WfeSettings).GetProperties().Where(p => p.CanWrite)) {
                object? expected = property.GetValue(property.PropertyType == typeof(bool) ? expectedOldStates : beforeRestore);
                if (!(property.Name=="QuickChatBindings" ? restoreModel.Wfe.QuickChatBindings.Select(r=>(r.Key,r.Message)).SequenceEqual(beforeRestore.QuickChatBindings.Select(r=>(r.Key,r.Message))) : property.Name=="HeroBindings" ? restoreModel.Wfe.HeroBindings.Select(h=>h.Key).SequenceEqual(beforeRestore.HeroBindings.Select(h=>h.Key))&&restoreModel.Wfe.HeroBindings.Select(h=>h.MoveCamera).SequenceEqual(expectedOldStates.HeroBindings.Select(h=>h.MoveCamera)) : property.Name=="CommandBindings" ? restoreModel.Wfe.CommandBindings.Select(b=>b.Key).SequenceEqual(beforeRestore.CommandBindings.Select(b=>b.Key))&&restoreModel.Wfe.CommandBindings.All(b=>!b.SmartCast) : Equals(property.GetValue(restoreModel.Wfe), expected))) throw new Exception("WFE ignored the selected game-directory profile: " + property.Name);
            }
            if (File.ReadAllText(customProfilePath) != customOldProfile || restoreModel.CheatEnabled != masterBeforeRestore)
                throw new Exception("WFE restore changed the original profile or master switch.");
            Console.WriteLine("PASS WFE restore uses the actual game's selected old profile outside the launcher directory and respects old opt-outs");
        }
        finally {
            File.Delete(customProfilePath); File.Delete(customSelectorPath);
            Directory.Delete(Path.Combine(restoreFixture, "Mods", "Profiles"));
            Directory.Delete(Path.Combine(restoreFixture, "Mods")); Directory.Delete(restoreFixture);
        }
        model.Wfe = restoreModel.Wfe.Copy(); wfe.DataContext = model;
        ((ScrollViewer)wfe.FindName("contentScroll")).ScrollToTop();
        Render(launcher, output, "wfe-settings-restored", 1120, 760);
        Console.WriteLine("PASS WFE original enablement button restores every on/off state, preserves other values and leaves the master unchanged");
        Click("settingsButton"); Click("wfeSettingsButton");
        if (host.Children.OfType<war3launcherWPF.WfeSettingsPage>().Single() != wfe || app.Windows.Count != windowCount ||
            ((Button)launcher.FindName("button5")).Visibility != Visibility.Visible || model.Wfe.CooldownRefreshMs != 250)
            throw new Exception("WFE inline navigation lost settings, hid saving or opened a separate window.");
        Console.WriteLine("PASS WFE page: every option binding, numeric validation, cached page, small/high-DPI layouts and available save");
        Click("screenshotsButton");
        var shotsPage = host.Children.OfType<war3launcherWPF.ScreenshotManagerPage>().Single();
        Render(launcher, output, "screenshots", 1120, 760);
        Render(launcher, output, "screenshots-small", 1000, 620);
        shotsPage.Dispose();
        Click("settingsButton");
        VerifyAdvancedPage(output);

        var installer = new war3apienvWPF.MainWindow();
        var themes = (ComboBox)installer.FindName("comboBox1");
        themes.DisplayMemberPath = "Value";
        themes.SelectedValuePath = "Key";
        themes.Items.Add(new KeyValuePair<string, string>("u0", "魔獸爭霸 · 原版主題"));
        themes.Items.Add(new KeyValuePair<string, string>("u1", "二次元主題 A"));
        themes.SelectedIndex = 0;
        if (!((TextBlock)installer.FindName("themeDescriptionText")).Text.Contains("原版"))
            throw new Exception("Installer theme description did not update for u0.");
        themes.SelectedIndex = 1;
        if (!((TextBlock)installer.FindName("themeDescriptionText")).Text.Contains("u1"))
            throw new Exception("Installer theme description did not update for custom theme.");
        themes.SelectedIndex = 0;
        installer.SetSelectedWarcraftPath(@"C:\Games\Warcraft III");
        if (installer.SelectedWarcraftPath != @"C:\Games\Warcraft III" || ((TextBox)installer.FindName("targetPathBox")).Text != @"C:\Games\Warcraft III")
            throw new Exception("Installer target directory bar did not retain the selected path.");
        themes.IsEnabled = true;
        ((Button)installer.FindName("button1")).IsEnabled = true;
        ((Button)installer.FindName("button2")).IsEnabled = true;
        ((TextBlock)installer.FindName("statusText")).Text = "準備就緒 · 請選擇安裝或備份";
        Render(installer, output, "installer", 840, 600);
        Render(installer, output, "installer-small", 740, 550);
        Render(installer, output, "installer-150pct", 840, 600, 144);
        var confirmType = typeof(war3launcherWPF.MainWindow).Assembly.GetType("WC3.SharedUI.ConfirmationDialog")!;
        var resetDialog = (Window)Activator.CreateInstance(confirmType, "重置設定？", "將恢復遊戲選項、進階設定與插件開關的預設值。\nJASS 偵錯插件仍會保持關閉。\n\n地圖、存檔與模組檔案不會刪除。", "重置設定", "保留設定")!;
        var cancelButton = (Button)resetDialog.FindName("cancelButton");
        if (!cancelButton.IsDefault || !cancelButton.IsCancel || ((Button)resetDialog.FindName("confirmButton")).IsDefault) throw new Exception("Confirmation must default to keeping files/settings.");
        Render(resetDialog, output, "confirm-reset", 510, 290);
        confirmType = typeof(war3apienvWPF.MainWindow).Assembly.GetType("WC3.SharedUI.ConfirmationDialog")!;
        var cleanupDialog = (Window)Activator.CreateInstance(confirmType, "安裝完成，要刪除安裝檔嗎？", "已可從桌面或遊戲目錄開啟魔獸啟動器。\n\n將永久刪除下列安裝包內的原始安裝檔，包含本安裝器：\nC:\\Downloads\\WC3-安裝包\n\n已安裝的遊戲不受影響；額外放入或修改過的檔案會保留。", "刪除並關閉", "保留安裝檔")!;
        Render(cleanupDialog, output, "confirm-cleanup", 510, 345);
        VerifyMessageDialogs(app, output);
        var featureInfo = new war3launcherWPF.UI.FeatureInfoWindow("遊戲輔助");
        Render(featureInfo, output, "feature-info", 510, 440);
        var hotkeyPreview = new war3launcherWPF.HotkeySettingsPage { DataContext = model };
        var hotkeyWindow = new Window { Content = hotkeyPreview, Background = System.Windows.Media.Brushes.White };
        Render(hotkeyWindow, output, "hotkey-settings-simple", 860, 700);
        var hotkeyTabs = Descendants(hotkeyPreview).OfType<TabControl>().First();
        hotkeyTabs.SelectedIndex = 1;
        Render(hotkeyWindow, output, "hotkey-settings-per-slot", 860, 760);
        hotkeyWindow.Close();
        var hiddenHeroWin = new war3launcherWPF.HiddenHeroCodeWindow(
            new war3launcherWPF.ViewModels.MapInfoViewModel { MapName = "守衛劍閣 · 縱橫天下", FileName = "守衛劍閣.w3x", Author = "逍遙", MapType = "防守 / RPG", PlayerCount = "1-8 人" },
            new List<war3launcherWPF.ViewModels.HiddenHeroCodeViewModel>
            {
                new() { Password = "liuyueying", PlayerNumbers = [1, 2, 3, 4], TriggerVariable = "gg_trg_HiddenHero_01" },
                new() { Password = "muludawang", PlayerNumbers = [1, 2, 3, 4, 5, 6, 7, 8], TriggerVariable = "gg_trg_HiddenHero_02" }
            });
        Render(hiddenHeroWin, output, "hidden-hero-codes", 620, 480);
        hiddenHeroWin.Close();
        if (launcher.Icon == null || installer.Icon == null || featureInfo.Icon == null) throw new Exception("Application window icon is missing.");
        Console.WriteLine("PASS shared confirmation UI defaults to cancel/keep and supports Escape");
        Console.WriteLine("PASS UI resources, application icons, font two-way binding, busy state, column resize handles and dialog layouts");
        app.Shutdown();
        app.Shutdown();
    }
    private static void VerifyMessageDialogs(Application app, string output)
    {
        foreach (var assembly in new[] { typeof(war3launcherWPF.MainWindow).Assembly, typeof(war3apienvWPF.MainWindow).Assembly })
        {
            var dialogType = assembly.GetType("WC3.SharedUI.ConfirmationDialog")!;
            var factory = dialogType.GetMethod("CreateMessage")!;
            var show = assembly.GetType("WC3.SharedUI.AppDialog")!.GetMethod("Show", [typeof(string), typeof(string), typeof(MessageBoxButton), typeof(MessageBoxImage)])!;
            foreach (var buttons in new[] { MessageBoxButton.OK, MessageBoxButton.YesNo, MessageBoxButton.OKCancel })
            {
                var dialog = (Window)factory.Invoke(null, ["已保存遊戲 ID", "玩家名稱已保存，下次啟動遊戲時套用。", buttons])!;
                var confirm = (Button)dialog.FindName("confirmButton");
                var cancel = (Button)dialog.FindName("cancelButton");
                if (dialog.Icon == null || (buttons == MessageBoxButton.OK
                    ? cancel.Visibility != Visibility.Collapsed || !confirm.IsDefault || !confirm.IsCancel
                    : !cancel.IsDefault || !cancel.IsCancel || confirm.IsDefault)) throw new Exception("Dialog keyboard/default-button behavior changed.");
                Render(dialog, output, $"{assembly.GetName().Name}-{buttons}", 510, 230);
                dialog.Close();
                foreach (bool accept in new[] { false, true })
                {
                    app.Dispatcher.BeginInvoke(DispatcherPriority.ApplicationIdle, new Action(() =>
                    {
                        var modal = app.Windows.OfType<Window>().Single(w => w.GetType() == dialogType && w.IsVisible);
                        if (accept) ((Button)modal.FindName("confirmButton")).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                        else modal.Close(); // Includes titlebar close/Alt+F4 cancellation behavior.
                    }));
                    var result = (MessageBoxResult)show.Invoke(null, ["測試訊息", "測試確認", buttons, MessageBoxImage.Information])!;
                    var expected = buttons == MessageBoxButton.OK ? MessageBoxResult.OK : buttons == MessageBoxButton.YesNo
                        ? accept ? MessageBoxResult.Yes : MessageBoxResult.No
                        : accept ? MessageBoxResult.OK : MessageBoxResult.Cancel;
                    if (result != expected) throw new Exception("Shared dialog changed the caller's confirmation result.");
                }
            }
            var longDialog = (Window)factory.Invoke(null, ["錯誤詳細資訊", string.Join("\n", Enumerable.Repeat("檔案無法讀取，請檢查路徑與檔案權限。", 70)), MessageBoxButton.OK])!;
            Render(longDialog, output, $"{assembly.GetName().Name}-long-message", 510, 650);
            if (((ScrollViewer)longDialog.FindName("messageScroll")).ExtentHeight <= ((ScrollViewer)longDialog.FindName("messageScroll")).ViewportHeight)
                throw new Exception("Long messages must scroll without hiding buttons.");
            var longConfirm = (Button)longDialog.FindName("confirmButton");
            if (longConfirm.TranslatePoint(new Point(0, longConfirm.ActualHeight), longDialog).Y > longDialog.ActualHeight)
                throw new Exception("Long message clipped the confirmation button.");
            longDialog.Close();
        }
        Console.WriteLine("PASS both dialog assemblies show matching layouts, scroll long messages, and preserve OK/Yes/No/Cancel results");
    }

    private static void VerifyMapEditorPage(string output, Window launcher)
    {
        string fixture = Path.Combine(Path.GetTempPath(), "WC3-map-editor-ui-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(fixture);
        var previousContext = SynchronizationContext.Current;
        try {
            string source = Path.Combine(fixture, "source.j");
            File.WriteAllText(source, MapPlatformTests.FeedbackDeclarations + MapPlatformTests.OfficialScript);
            string archive = Path.Combine(fixture, "測試.mpq");
            string hero = Path.Combine(fixture, "hero.bin"), items = Path.Combine(fixture,"items.txt");
            File.WriteAllBytes(hero, MapObjectIdTests.ObjectFile("Hpal", "H001", false, 3,
                ("unam",0,"守護者"), ("upro",0,"晨曦之光"), ("utub",0,"保護友軍的英雄。|n可提取英雄稱謂與物件簡介。")));
            File.WriteAllText(items, "[I001]\nName=範例物品\nUbertip=增加攻擊力。\n[I002]\nName=治療藥水\nUbertip=恢復生命值。\n");
            MapArchiveEditor.CreateArchive(archive, files: Enumerable.Range(0, 80).Select(i => (source, $"Scripts\\測試資源-{i}.j"))
                .Append((source, "war3map.j")).Append((hero,"war3map.w3u")).Append((items,"Units\\ItemStrings.txt")));
            var maps = new war3launcherWPF.MapManager();
            var window = new Window { Content = maps };
            SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext());
            var task = maps.OpenEditorAsync(archive); var frame = new DispatcherFrame();
            _ = task.ContinueWith(_ => maps.Dispatcher.BeginInvoke(new Action(() => frame.Continue = false)));
            Dispatcher.PushFrame(frame); task.GetAwaiter().GetResult();
            var editor = ((Grid)maps.FindName("editorHost")).Children.OfType<war3launcherWPF.MapEditorPage>().Single();
            task = editor.ExtractObjectIdsAsync(); frame = new DispatcherFrame();
            _ = task.ContinueWith(_ => editor.Dispatcher.BeginInvoke(new Action(() => frame.Continue = false)));
            Dispatcher.PushFrame(frame); task.GetAwaiter().GetResult();
            if (editor.ObjectIds.Count != 3 || editor.ObjectIds.Single(row => row.Id == "H001").HeroTitle != "晨曦之光")
                throw new Exception("Object ID page did not extract real map resources.");
            var idGrid = (DataGrid)editor.FindName("idsGrid"); idGrid.SelectedItem = editor.ObjectIds.Single(row => row.Id == "H001");
            var grid = (DataGrid)editor.FindName("filesGrid"); grid.SelectedIndex = 1;
            var tabs = (TabControl)editor.FindName("editorTabs");
            if (tabs.Items.Count != 8) throw new Exception("ID converter must have an inline map editor tab.");
            var scriptTabs = (TabControl)editor.FindName("scriptTabs");
            if (scriptTabs.Items.Count != 3) throw new Exception("Platform settings must be inline in the script page.");
            tabs.SelectedIndex = 1; scriptTabs.SelectedIndex = 2;
            var level = (TextBox)editor.FindName("platformLevelBox");
            level.Text = "not-a-number";
            ((Button)editor.FindName("platformPreviewButton")).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            if (!((TextBlock)editor.FindName("platformResultText")).Text.Contains("整數"))
                throw new Exception("Platform numeric validation must display an inline error.");
            level.Text = "99";
            byte[] archiveBeforePreview = File.ReadAllBytes(archive);
            var previewTask = editor.CreatePlatformPreviewAsync(new MapPlatformOptions());
            frame = new DispatcherFrame();
            _ = previewTask.ContinueWith(_ => editor.Dispatcher.BeginInvoke(new Action(() => frame.Continue = false)));
            Dispatcher.PushFrame(frame);
            var platformPreview = previewTask.GetAwaiter().GetResult();
            if (platformPreview.Changes.Count != 8 || !((TextBox)editor.FindName("textEditor")).Text.Contains("function DzAPI_Map_GetMapLevel") ||
                !archiveBeforePreview.SequenceEqual(File.ReadAllBytes(archive)) || File.Exists(archive + ".sebak") ||
                ((ComboBox)editor.FindName("textEncodingBox")).SelectedIndex != 0 ||
                !((TextBlock)editor.FindName("platformResultText")).Text.Contains("尚未保存"))
                throw new Exception("Platform preview must produce an encoded draft without touching the map.");
            Render(window, output, "map-platform-official", 750, 600);
            Render(window, output, "map-platform-small", 620, 440);
            var platformViewport = (ScrollViewer)editor.FindName("platformViewport");
            platformViewport.ScrollToEnd();
            Render(window, output, "map-platform-small-scrolled", 620, 440);
            if (platformViewport.ScrollableHeight <= 0 || ((TextBox)editor.FindName("platformChangesBox")).ActualWidth < 200)
                throw new Exception("Platform preview and options must remain accessible in small windows.");
            platformViewport.ScrollToTop();
            var mode = (ComboBox)editor.FindName("platformModeBox");
            mode.SelectedIndex = 1;
            Render(window, output, "map-platform-11", 750, 600);
            if (((StackPanel)editor.FindName("platform11Panel")).Visibility != Visibility.Visible ||
                ((StackPanel)editor.FindName("platformGuildPanel")).Visibility != Visibility.Collapsed ||
                ((CheckBox)editor.FindName("platformAllStoredBox")).IsChecked == true ||
                ((CheckBox)editor.FindName("platformDefeatBox")).IsChecked == true)
                throw new Exception("Platform11 optional broad modifications must default to off.");
            mode.SelectedIndex = 2;
            Render(window, output, "map-platform-lan", 750, 600);
            if (!((TextBlock)editor.FindName("platformModeDescription")).Text.Contains("崩潰"))
                throw new Exception("LAN mode must explain its effect on map functionality.");
            mode.SelectedIndex = 3; level.Text = "unused";
            var readPlatform = typeof(war3launcherWPF.MapEditorPage).GetMethod("ReadPlatformOptions", System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic)!;
            var feedbackOptions = (MapPlatformOptions)readPlatform.Invoke(editor, null)!;
            if (feedbackOptions.Mode != MapPlatformMode.RemoveFeedback ||
                ((StackPanel)editor.FindName("platformLevelPanel")).Visibility != Visibility.Collapsed ||
                !((TextBlock)editor.FindName("platformModeDescription")).Text.Contains("DzAPI_Map_Stat_SetStat"))
                throw new Exception("Remove feedback mode must expose exact rules without unrelated numeric settings.");
            previewTask = editor.CreatePlatformPreviewAsync(feedbackOptions);
            frame = new DispatcherFrame();
            _ = previewTask.ContinueWith(_ => editor.Dispatcher.BeginInvoke(new Action(() => frame.Continue = false)));
            Dispatcher.PushFrame(frame);
            platformPreview = previewTask.GetAwaiter().GetResult();
            if (platformPreview.Changes.Count != 3 || !platformPreview.Text.Contains("returns nothing\n\nendfunction") ||
                !archiveBeforePreview.SequenceEqual(File.ReadAllBytes(archive)) || File.Exists(archive + ".sebak") ||
                !((TextBox)editor.FindName("platformChangesBox")).Text.Contains("去除反饋訊息"))
                throw new Exception("Remove feedback preview must apply exactly three requested stubs without saving the map.");
            Render(window, output, "map-platform-feedback", 750, 600);
            Render(window, output, "map-platform-feedback-small", 620, 440);
            level.Text = "99";
            mode.SelectedIndex = 0;
            ((Button)editor.FindName("platformViewDraftButton")).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            if (scriptTabs.SelectedIndex != 0) throw new Exception("Platform preview did not open the existing text editor.");
            ((Button)editor.FindName("selectedIdConverterButton")).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            if (tabs.SelectedIndex != 7 || ((TextBox)editor.FindName("idRawcodeBox")).Text != "H001" ||
                ((TextBox)editor.FindName("idHexBox")).Text != "0x48303031")
                throw new Exception("Extracted object ID failed to open the inline converter.");
            var rawId = (TextBox)editor.FindName("idRawcodeBox");
            var decimalId = (TextBox)editor.FindName("idDecimalBox");
            var hexId = (TextBox)editor.FindName("idHexBox");
            rawId.Text = "hfoo";
            if (((Button)editor.FindName("copyRawcodeButton")).IsEnabled || decimalId.Text != "")
                throw new Exception("Editing an ID must invalidate and clear stale conversion results.");
            ((Button)editor.FindName("convertRawcodeButton")).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            if (decimalId.Text != "1751543663" || hexId.Text != "0x68666F6F" ||
                ((TextBox)editor.FindName("idJassLiteralBox")).Text != "'hfoo'" || !((Button)editor.FindName("copyRawcodeButton")).IsEnabled)
                throw new Exception("Rawcode conversion UI failed its Warcraft reference vector.");
            decimalId.Text = "-1";
            ((Button)editor.FindName("convertDecimalButton")).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            if (hexId.Text != "0xFFFFFFFF" || ((TextBox)editor.FindName("idSignedBox")).Text != "-1" || rawId.Text != @"\xFF\xFF\xFF\xFF")
                throw new Exception("Decimal conversion UI lost signed integer bits.");
            hexId.Text = "$68666F6F";
            ((Button)editor.FindName("convertHexIdButton")).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            if (rawId.Text != "hfoo") throw new Exception("Hex conversion UI was not connected.");
            hexId.Text = "100000000";
            ((Button)editor.FindName("convertHexIdButton")).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            if (((Button)editor.FindName("copyHexButton")).IsEnabled || ((TextBox)editor.FindName("idJassLiteralBox")).Text.Length != 0)
                throw new Exception("Invalid input must not offer a stale ID copy result.");
            ((Button)editor.FindName("clearIdConverterButton")).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            if (rawId.Text.Length != 0 || decimalId.Text.Length != 0 || hexId.Text.Length != 0 || ((Button)editor.FindName("copyDecimalButton")).IsEnabled)
                throw new Exception("Clear must reset converter inputs and copy state.");
            rawId.Text = "hfoo"; ((Button)editor.FindName("convertRawcodeButton")).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            if (editor.Entries.Count < 80 || ((Grid)maps.FindName("mapBrowser")).Visibility != Visibility.Collapsed)
                throw new Exception("Map editor failed to open inside the existing map page.");
            for (int tab = 0; tab < tabs.Items.Count; tab++) {
                tabs.SelectedIndex = tab;
                if (tab == 1) ((TextBox)editor.FindName("textEditor")).Text = File.ReadAllText(source);
                if (tab == 2) {
                    byte[] pixels = Enumerable.Range(0, 128 * 128).SelectMany(i => new byte[] { (byte)(i % 255), (byte)((i / 128) % 255), 150, 255 }).ToArray();
                    var image = BitmapSource.Create(128, 128, 96, 96, PixelFormats.Bgra32, null, pixels, 128 * 4);
                    ((Image)editor.FindName("imagePreview")).Source = image;
                }
                Render(window, output, $"map-editor-{tab}", 750, 600);
                if (tab == 0 && grid.Columns.Skip(1).Any(c => c.ActualWidth < 55))
                    throw new Exception("MPQ metadata columns collapsed after layout.");
                Render(window, output, $"map-editor-{tab}-small", 620, 440);
                if (tab == 6) {
                    var viewport = (ScrollViewer)editor.FindName("idsViewport"); viewport.ScrollToEnd();
                    Render(window, output, "map-editor-ids-small-scrolled", 620, 440);
                    if (idGrid.ActualHeight < 95 || viewport.ScrollableHeight <= 0 || !((TextBox)editor.FindName("idDetailsBox")).Text.Contains("晨曦之光"))
                        throw new Exception("Small ID page lost its grid, detail text or scrolling.");
                    viewport.ScrollToTop();
                    ((ComboBox)editor.FindName("idKindBox")).SelectedIndex = 1;
                    ((TextBox)editor.FindName("idSearch")).Text = "藥水";
                    if (editor.IdsView.Cast<MapObjectIdEntry>().Single().Id != "I002") throw new Exception("ID name/category filtering was not connected.");
                    ((ComboBox)editor.FindName("idKindBox")).SelectedIndex = 0; ((TextBox)editor.FindName("idSearch")).Clear();
                    idGrid.SelectedItem = editor.ObjectIds.Single(row => row.Id == "H001");
                }
                if (tab == 7) {
                    var viewport = (ScrollViewer)editor.FindName("idConverterViewport"); viewport.ScrollToEnd();
                    Render(window, output, "map-editor-id-converter-small-scrolled", 620, 440);
                    if (viewport.ScrollableHeight <= 0 || ((TextBox)editor.FindName("idSignedBox")).ActualWidth < 100)
                        throw new Exception("Small converter must allow scrolling to signed/JASS results without collapsed fields.");
                    viewport.ScrollToTop();
                }
                if (tab == 0) {
                    var viewport = (ScrollViewer)editor.FindName("filesViewport"); viewport.ScrollToEnd();
                    Render(window, output, "map-editor-files-small-scrolled", 620, 440);
                    if (grid.ActualHeight < 85 || viewport.ScrollableHeight <= 0)
                        throw new Exception("Small editor must keep its file rows available through scrolling.");
                    viewport.ScrollToTop();
                }
            }
            tabs.SelectedIndex = 5;
            Render(window, output, "map-editor-hash-connected", 750, 600);
            ((Button)Descendants(editor).OfType<Button>().First(b => b.Content as string == "計算 StringHash")).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            if (!((TextBox)editor.FindName("hashOutputBox")).Text.StartsWith("1839003400")) throw new Exception("Hash UI was not connected to the correct native algorithm.");
            ((TextBox)editor.FindName("textEditor")).Clear();
            // Close the draft without prompting during the navigation check.
            typeof(war3launcherWPF.MapEditorPage).GetField("_textDirty", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance)!.SetValue(editor, false);
            tabs.SelectedIndex = 0;
            Render(window, output, "map-editor-final", 750, 600);
            window.Content = null;
            var host = (Grid)launcher.FindName("pageHost");
            var visibility = host.Children.Cast<FrameworkElement>().ToDictionary(child => child, child => child.Visibility);
            foreach (var child in visibility.Keys) child.Visibility = Visibility.Collapsed;
            host.Children.Add(maps);
            Render(launcher, output, "launcher-map-editor", 1120, 760);
            Render(launcher, output, "launcher-map-editor-small", 1000, 620);
            tabs.SelectedIndex = 1; scriptTabs.SelectedIndex = 2;
            Render(launcher, output, "launcher-map-platform", 1120, 760);
            Render(launcher, output, "launcher-map-platform-small", 1000, 620);
            Render(launcher, output, "launcher-map-platform-150pct", 1120, 760, 144);
            mode.SelectedIndex = 3;
            Render(launcher, output, "launcher-map-feedback", 1120, 760);
            Render(launcher, output, "launcher-map-feedback-small", 1000, 620);
            mode.SelectedIndex = 0;
            tabs.SelectedIndex = 6;
            Render(launcher, output, "launcher-map-ids", 1120, 760);
            Render(launcher, output, "launcher-map-ids-small", 1000, 620);
            tabs.SelectedIndex = 7;
            Render(launcher, output, "launcher-id-converter", 1120, 760);
            Render(launcher, output, "launcher-id-converter-small", 1000, 620);
            host.Children.Remove(maps);
            foreach (var child in visibility) child.Key.Visibility = child.Value;
            window.Content = maps;
            ((Button)editor.FindName("backButton")).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            if (((Grid)maps.FindName("mapBrowser")).Visibility != Visibility.Visible || ((Grid)maps.FindName("editorHost")).Visibility != Visibility.Collapsed)
                throw new Exception("Editor back navigation failed to preserve the map browser.");
            maps.Dispose(); window.Close();
            Console.WriteLine("PASS map editor inline navigation, real MPQ file grid, eight Fluent tabs at normal/small sizes, object ID extraction/filter/details and StringHash UI");
            Console.WriteLine("PASS inline ID converter supports all three inputs, extracted ID transfer, signed JASS results, invalid input protection and small-window scrolling");
            Console.WriteLine("PASS inline platform settings validate input, preview eight exact changes without writing, switch four modes, preserve readonly and scroll at small/high DPI sizes");
            Console.WriteLine("PASS remove feedback UI hides unused inputs and previews exactly three requested API stubs without saving");
        }
        finally { SynchronizationContext.SetSynchronizationContext(previousContext); Directory.Delete(fixture, true); }
    }

    private static void VerifyAdvancedPage(string output)
    {
        string fixture = Path.Combine(Path.GetTempPath(), "WC3-advanced-ui-" + Guid.NewGuid().ToString("N"));
        var session = new AdvancedSettingsSession(fixture);
        var previousContext = SynchronizationContext.Current;
        try
        {
            Directory.CreateDirectory(Path.GetDirectoryName(session.ConfigPath)!);
            Directory.CreateDirectory(Path.GetDirectoryName(session.PluginPath)!);
            File.WriteAllText(session.ConfigPath, "[MapTest]\nLaunchRenderingEngine = OpenGL\nLaunchWideScreenSupport = 1\nLaunchFixedRatioWindowed = 0\n[Font]\nFontSize = 12\n");
            File.WriteAllText(session.PluginPath, "[Enable]\nyd_jass_debug.dll = 0\n");
            File.WriteAllText(Path.Combine(Path.GetDirectoryName(session.PluginPath)!, "yd_jass_debug.dll"), "not a library");
            var page = new war3launcherWPF.AdvancedSettingsPage(fixture);
            var window = new Window { Content = page };
            SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext());
            void Load()
            {
                var task = page.LoadSettingsAsync();
                var frame = new DispatcherFrame();
                _ = task.ContinueWith(_ => page.Dispatcher.BeginInvoke(new Action(() => frame.Continue = false)));
                Dispatcher.PushFrame(frame);
                task.GetAwaiter().GetResult();
            }
            Load();
            var save = (Button)page.FindName("saveButton");
            if (!save.IsEnabled || page.Options.Count(o => o.Plugin) != 1) throw new Exception("Advanced asynchronous initialization did not enable saving.");
            page.Options.Single(o => o.Key == "LaunchFixedRatioWindowed").Enabled = true;
            if (page.Options.Single(o => o.Key == "LaunchWideScreenSupport").Enabled) throw new Exception("Aspect-ratio controls did not remain exclusive.");
            page.Options.Single(o => o.Key == "EnableCJass").Enabled = true;
            if (page.Options.Single(o => o.Key == "EnableYDTrigger").Enabled || page.Options.Single(o => o.Section == "ScriptInjection").Value != "1") throw new Exception("CJass dependencies were not updated.");
            page.SelectedGroup = "編輯器";
            Render(window, output, "advanced-editor-loaded", 850, 650);
            page.Options.Single(o => o.Key == "FontSize").Value = "invalid";
            string before = File.ReadAllText(session.ConfigPath);
            save.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            if (File.ReadAllText(session.ConfigPath) != before || !((TextBlock)page.FindName("statusText")).Text.Contains("字型大小")) throw new Exception("Invalid advanced field saved silently.");
            page.Options.Single(o => o.Key == "FontSize").Value = "16";
            page.Options.Single(o => o.Key == "LaunchRenderingEngine").Value = "Direct3D 8";
            string? engine = null;
            page.EngineSaved += value => engine = value;
            save.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            if (engine != "Direct3D 8" || IniSettingsFile.Read(session.ConfigPath).Get("Font", "FontSize") != "16" || !save.IsEnabled) throw new Exception("Advanced UI save did not persist values and notify launcher.");
            page.SelectedGroup = "遊戲插件";
            Render(window, output, "advanced-plugins-loaded", 850, 650);
            Load();
            if (page.Options.Single(o => o.Key == "FontSize").Value != "16" || page.Options.Single(o => o.Key == "yd_jass_debug.dll").Enabled) throw new Exception("Advanced UI reload changed saved values.");
            Console.WriteLine("PASS advanced live bindings, asynchronous load, dependent toggles, invalid input, save, renderer callback and reload in disposable fixture");
        }
        finally
        {
            SynchronizationContext.SetSynchronizationContext(previousContext);
            Directory.Delete(fixture, true);
        }
    }

    private sealed class RestoreConfig : war3launcherWPF.Services.Interfaces.IConfigService
    {
        public Task<war3launcherWPF.Config.AppConfig> LoadConfigAsync() => Task.FromResult(ConfigValidator.GetDefaultConfig());
        public Task<war3launcherWPF.Config.AppConfig> GetDefaultConfigAsync() => LoadConfigAsync();
        public Task SaveConfigAsync(war3launcherWPF.Config.AppConfig config) => Task.CompletedTask;
        public Task<bool> ValidateConfigAsync(war3launcherWPF.Config.AppConfig config) => Task.FromResult(true);
    }
    private sealed class RestoreRadmin : war3launcherWPF.Services.Interfaces.IRadminService
    {
        public Task<war3launcherWPF.Services.Interfaces.RadminStatus> GetStatusAsync() => Task.FromResult(new war3launcherWPF.Services.Interfaces.RadminStatus());
        public Task StartAsync() => Task.CompletedTask;
        public Task StopAsync() => Task.CompletedTask;
    }
    private sealed class RestoreLogger : war3launcherWPF.Services.Interfaces.ILogger
    {
        public void LogInformation(string message) { }
        public void LogWarning(string message) { }
        public void LogError(string message, Exception? exception = null) { }
        public void LogDebug(string message) { }
    }

    private static void Render(Window window, string output, string name, double width, double height, double dpi = 96)
    {
        var content = (FrameworkElement)window.Content;
        content.Measure(new Size(width, height));
        content.Arrange(new Rect(0, 0, width, height));
        content.UpdateLayout();
        content.Dispatcher.Invoke(() => { }, DispatcherPriority.ContextIdle);
        content.UpdateLayout();
        var bitmap = new RenderTargetBitmap((int)(width * dpi / 96), (int)(height * dpi / 96), dpi, dpi, PixelFormats.Pbgra32);
        bitmap.Render(content);
        var encoder = new PngBitmapEncoder();
        encoder.Frames.Add(BitmapFrame.Create(bitmap));
        using var stream = File.Create(Path.Combine(output, name + ".png"));
        encoder.Save(stream);
    }

    private static IEnumerable<DependencyObject> Descendants(DependencyObject root)
    {
        for (int i = 0; i < VisualTreeHelper.GetChildrenCount(root); i++)
        {
            var child = VisualTreeHelper.GetChild(root, i);
            yield return child;
            foreach (var descendant in Descendants(child)) yield return descendant;
        }
    }

    public sealed class MapPreviewModel
    {
        public string SearchText { get; set; } = "";
        public string StatusText => "就緒（預覽資料）";
        public string CountText => "共 2 張地圖";
        public ICommand? RefreshListCommand => null;
        public ICommand? ExportMapInfoCommand => null;
        public object[] FilteredMaps { get; } =
        [
            new { FileName = "範例地圖 A.w3x", MapName = "冒險之旅", Author = "預覽作者", MapType = "角色扮演", PlayerCount = "1–8", FileSize = "12 MB", ModifiedDate = "2026/09/28", FilePath = @"Maps\範例地圖 A.w3x" },
            new { FileName = "範例地圖 B.w3x", MapName = "守護城堡", Author = "預覽作者", MapType = "塔防", PlayerCount = "1–4", FileSize = "8 MB", ModifiedDate = "2026/09/28", FilePath = @"Maps\範例地圖 B.w3x" }
        ];
    }

    public sealed class PreviewModel : INotifyPropertyChanged
    {
        public war3launcherWPF.ViewModels.SharedFeatureViewModel Common {get;}
        public PreviewModel(){Common=new(()=>new(){Cheat=CheatEnabled,Wfe=Wfe,WarcraftHelper=WarcraftHelper,ShowUnitInfo=ShowUnitInfoEnabled,UnitInfo=UnitInfo});}
        public event PropertyChangedEventHandler? PropertyChanged;
        private bool _isLoading;
        public bool IsLoading { get => _isLoading; set { _isLoading = value; PropertyChanged?.Invoke(this, new(nameof(IsLoading))); } }
        public string RuntimeSettingsStatus => "已保存；1 個遊戲已更新功能內設定、改鍵與智能施法開關。其他主開關於下次啟動生效。";
        public string UserName { get; set; } = "Warcraft Player";
        public string SelectedFont { get; set; } = "萬國碼";
        public System.Collections.ObjectModel.ObservableCollection<string> FontOptions { get; } = new() { "萬國碼", "文泉驛微米黑", "我的字體" };
        public bool IsCustomFontSelected => SelectedFont == "我的字體";
        public int ModeIndex { get; set; }
        public war3launcherWPF.Config.WarcraftHelperSettings WarcraftHelper { get; set; } = new();
        private war3launcherWPF.Config.UnitInfoSettings _unitInfo = new();
        public war3launcherWPF.Config.UnitInfoSettings UnitInfo
        {
            get => _unitInfo;
            set { _unitInfo = value; PropertyChanged?.Invoke(this, new(nameof(UnitInfo))); }
        }
        public war3launcherWPF.Config.HotkeySettings Hotkeys { get; set; } = new();
        public war3launcherWPF.Config.StormBreakerSettings StormBreaker { get; set; } = new();
        public string RadminStatusText => "尚未啟動";
        public Brush RadminStatusColor => Brushes.LightSlateGray;
        public string RadminButtonText => "啟動";
        public ICommand? ToggleRadminCommand => null;
        public war3launcherWPF.Config.WfeSettings Wfe { get; set; } = new();
        public bool CheatEnabled { get; set; }
public bool InvEnabled { get; set; }
public bool SkillEnabled { get; set; }
public bool MapHackEnabled { get; set; }
public war3launcherWPF.Config.MapRevealSettings MapReveal { get; set; } = new();
public bool ShowUnitInfoEnabled { get; set; }
public bool PlatformPlayerNameEnabled { get; set; } = true;
public bool PlatformLocalValuesEnabled { get; set; }
public bool LimitAppPermissionsEnabled { get; set; }
public bool ShowTradeEnabled { get; set; }
public bool FullScreenSwitcherEnabled { get; set; }
public war3launcherWPF.Config.PlatformSimulationSettings PlatformSimulation { get; set; } = new();
public war3launcherWPF.Config.TradeDisplaySettings TradeDisplay { get; set; } = new();
public war3launcherWPF.Config.FullScreenSettings Fullscreen { get; set; } = new();
public bool CrashTrackingEnabled { get; set; }
public bool MemoryOptimizationEnabled { get; set; }
public bool MinimizeToTray { get; set; }
public bool AutoConvertScreenshotsToPng { get; set; }
public string ReloadSettingsKey { get; set; } = "";
public bool LanBroadcastEnhance { get; set; }
public string LanPeerIpsText { get; set; } = "";
public string VirtualIpAddress { get; set; } = "26.18.42.9";
public string VirtualIpText { get; set; } = "Radmin VPN：26.18.42.9";
public bool HasVirtualIp { get; set; } = true;
    }
}
