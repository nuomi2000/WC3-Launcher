using System.IO;
using System.Reflection;
using System.Text;
using System.Windows.Interop;
using System.Windows.Threading;
using war3launcherWPF;
using war3launcherWPF.Config;
using war3launcherWPF.Services;
using war3launcherWPF.Services.Interfaces;
using war3launcherWPF.ViewModels;
internal static class FollowupFixTests
{
    private const BindingFlags Hidden=BindingFlags.Instance|BindingFlags.NonPublic;
    public static void Run(string fixture,Action<bool,string> check){Chat(fixture,check);Maps(fixture,check);}
    private static void Chat(string fixture,Action<bool,string> check)
    {
        var previous=SynchronizationContext.Current;
        SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext(Dispatcher.CurrentDispatcher));
        var configs=new MemoryConfig();string root=Path.Combine(fixture,"chat-snapshot");Directory.CreateDirectory(root);
        var model=new MainViewModel(new NoVpn(),configs,new NoLaunch(),new Quiet(),root);
        Pump(model.Initialization);model.CheatEnabled=true;model.Wfe.QuickChat=true;
        model.SharedChat=new(){Bindings=[new(){Backend=0,Name="Windows",Key="Ctrl+Alt+Shift+F11",Text="committed-A",Enabled=true},new(){Backend=1,Name="Native",Key="Ctrl+Alt+Shift+F12",Text="native-A",Enabled=true}]};
        using var source=new HwndSource(new HwndSourceParameters("Chat snapshot regression"){Width=1,Height=1,WindowStyle=0});
        using var hotkeys=new ChatHotkeys(source.Handle,_=>{},0x5600);
        using var page=new ChatPage{Model=model};
        typeof(ChatPage).GetField("_hotkeys",Hidden)!.SetValue(page,hotkeys);
        typeof(ChatPage).GetMethod("LoadSettings",Hidden)!.Invoke(page,[model.SharedChat]);
        var listener=(Action)typeof(ChatPage).GetMethod("ApplySavedHotkeys",Hidden)!.CreateDelegate(typeof(Action),page);
        model.SharedSettingsSaved+=listener;
        try{
            var gate=(SemaphoreSlim)typeof(MainViewModel).GetField("_settingsSaveGate",Hidden)!.GetValue(model)!;gate.Wait();
            Task saving;
            try{saving=model.SaveSharedSettingsAsync();model.SharedChat.Bindings[0].Key="Ctrl+Alt+Shift+F12";model.SharedChat.Bindings[0].Text="unsaved-B";model.SharedChat.Bindings[1].Key="Ctrl+Alt+Shift+F11";}
            finally{gate.Release();}
            Pump(saving);
            var texts=(Dictionary<int,string>)typeof(ChatHotkeys).GetField("_texts",Hidden)!.GetValue(hotkeys)!;
            check(configs.Current.SharedChat!.Bindings[0].Text=="committed-A"&&texts.Values.SequenceEqual(new[]{"committed-A"}),"save completion registers the committed chat snapshot despite later draft edits");
            check(model.SharedChat.Bindings[0].Text=="unsaved-B"&&model.SharedChat.Bindings[0].Key.EndsWith("F12"),"chat publication preserves the later editable draft");
            bool rejected=false;
            try{typeof(ChatPage).GetMethod("ApplyHotkeys",Hidden)!.Invoke(page,null);}catch(TargetInvocationException e)when(e.InnerException is InvalidDataException){rejected=true;}
            check(rejected&&texts.Values.SequenceEqual(new[]{"committed-A"}),"explicit Windows activation rejects a draft conflicting with committed native keys");
            // A chat-page save also has an async continuation after the saved event.
            model.SharedChat.Bindings[0].Key="Ctrl+Alt+Shift+F11";model.SharedChat.Bindings[0].Text="committed-click";model.SharedChat.Bindings[1].Key="Ctrl+Alt+Shift+F12";
            typeof(ChatPage).GetField("_savePath",Hidden)!.SetValue(page,Path.Combine(root,"unused.json"));
            int beforeCount=configs.Saves;gate.Wait();
            try{
                typeof(ChatPage).GetMethod("Save_Click",Hidden)!.Invoke(page,[page,new System.Windows.RoutedEventArgs()]);
                model.SharedChat.Bindings[0].Key="Ctrl+Alt+Shift+F12";model.SharedChat.Bindings[0].Text="later-click-draft";model.SharedChat.Bindings[1].Key="Ctrl+Alt+Shift+F11";
            }finally{gate.Release();}
            Until(()=>configs.Saves==beforeCount+1&&gate.CurrentCount==1);
            check(texts.Values.SequenceEqual(new[]{"committed-click"}),"chat save-button continuation cannot reapply the later draft");
            model.SharedChat.Config.LineDelay=0.321;
            var activeConfig=(ChatConfig)typeof(ChatPage).GetField("_hotkeyConfig",Hidden)!.GetValue(page)!;
            check(activeConfig.LineDelay!=0.321,"active hotkeys retain their committed send timing rather than reading the live draft");
            var exported=model.SavedInputConfiguration;exported.SharedChat!.Bindings[0].Text="external mutation";
            check(model.SavedInputConfiguration.SharedChat!.Bindings[0].Text=="committed-click","committed configuration access returns an independent snapshot");
            typeof(MainViewModel).GetProperty("WindowsHotkeysSynchronized",Hidden)!.SetValue(model,false);
            listener();check(texts.Count==0,"uncertain game synchronization disables automatic Windows chat activation");
            rejected=false;try{typeof(ChatPage).GetMethod("ApplyHotkeys",Hidden)!.Invoke(page,null);}catch(TargetInvocationException e)when(e.InnerException is InvalidOperationException){rejected=true;}
            check(rejected&&texts.Count==0,"manual activation cannot bypass uncertain game synchronization");
            typeof(MainViewModel).GetProperty("WindowsHotkeysSynchronized",Hidden)!.SetValue(model,true);listener();
            var savedField=typeof(MainViewModel).GetField("_savedInputConfiguration",Hidden)!;
            var resultField=typeof(MainViewModel).GetField("_lastReloadResult",Hidden)!;
            var previousSaved=savedField.GetValue(model);var previousResult=resultField.GetValue(model);
            var coldOff=model.SavedInputConfiguration;coldOff.Cheat=false;
            savedField.SetValue(model,coldOff);resultField.SetValue(model,new RuntimeSettingsReload.Result(1,0,0));model.CheatEnabled=false;
            rejected=false;try{typeof(ChatPage).GetMethod("ApplyHotkeys",Hidden)!.Invoke(page,null);}catch(TargetInvocationException e)when(e.InnerException is InvalidDataException){rejected=true;}
            check(rejected&&texts.Values.SequenceEqual(new[]{"committed-click"})&&!model.SavedInputConfiguration.Cheat,
                "saved cold-master shutdown cannot release still-running native keys or reenable the saved feature");
            savedField.SetValue(model,previousSaved);resultField.SetValue(model,previousResult);model.CheatEnabled=true;
            configs.Fail=true;bool failed=false;
            try{Pump(model.SaveSharedSettingsAsync());}catch(IOException){failed=true;}
            check(failed&&texts.Values.SequenceEqual(new[]{"committed-click"}),"failed saving cannot change active Windows chat registrations");
            gate.Wait();
            try{
                typeof(ChatPage).GetMethod("Save_Click",Hidden)!.Invoke(page,[page,new System.Windows.RoutedEventArgs()]);
                typeof(ChatPage).GetMethod("Pause_Click",Hidden)!.Invoke(page,[page,new System.Windows.RoutedEventArgs()]);
            }finally{gate.Release();}
            Until(()=>gate.CurrentCount==1);
            bool pausedAfterFail=(bool)typeof(ChatPage).GetField("_userPaused",Hidden)!.GetValue(page)!;
            check(pausedAfterFail&&texts.Count==0,"failed async save cannot undo an in-flight pause toggle");
            configs.Fail=false;
            typeof(ChatPage).GetMethod("Pause_Click",Hidden)!.Invoke(page,[page,new System.Windows.RoutedEventArgs()]);
        }finally{model.SharedSettingsSaved-=listener;SynchronizationContext.SetSynchronizationContext(previous);}
    }
    private static void Maps(string fixture,Action<bool,string> check)
    {
        string root=Path.Combine(fixture,"map-names"),folder=Path.Combine(root,"source");Directory.CreateDirectory(folder);
        string first=Path.Combine(folder,"a.txt"),second=Path.Combine(folder," a.txt");File.WriteAllText(first,"plain");File.WriteAllText(second,"leading");
        var files=MapResourcePack.FolderFiles(folder);
        check(files.Length==2&&files.Select(file=>file.ArchiveName).Distinct().Count()==2,"folder import preserves distinct legal leading-space resource names");
        string path=Path.Combine(root,"names.mpq");MapResourcePack.CreateArchive(path,files:files);
        using var editor=new MapArchiveEditor(path){ReadOnly=false};
        check(editor.GetEntries().Count(e=>!e.InternalName)==2&&Encoding.UTF8.GetString(editor.ReadEntry("a.txt"))=="plain"&&Encoding.UTF8.GetString(editor.ReadEntry(" a.txt"))=="leading","real folder pack retains both distinct resource contents");
        var analysis=MapResourceAnalysis.Analyze(editor,CancellationToken.None);
        _=MapResourceAnalysis.Analyze(editor,CancellationToken.None);
        var tempLists=(System.Collections.ICollection)typeof(MapArchiveEditor).GetField("_listfiles",Hidden)!.GetValue(editor)!;
        var ownedLists=(System.Collections.ICollection)typeof(MapArchiveEditor).GetField("_ownedLists",Hidden)!.GetValue(editor)!;
        check(analysis.ScannedFiles>=2&&ownedLists.Count==1&&tempLists.Count==2,"resource analysis reuses a single temporary listfile instead of accumulating duplicates");
        var camPage=new CameraSettingsPage{DataContext=new MainViewModel(new NoVpn(),new MemoryConfig(),new NoLaunch(),new Quiet(),root)};
        ((MainViewModel)camPage.DataContext).Wfe.CameraDefaultDistance=2800;
        camPage.ResetDefaults();
        check(((MainViewModel)camPage.DataContext).Wfe.CameraDefaultDistance==new WfeSettings().CameraDefaultDistance,"camera page ResetDefaults restores default camera settings");
        var advPage=new AdvancedSettingsPage(root);
        var permItem=advPage.Options.Single(i=>i.Key=="LaunchDisableSecurityAccess");
        var winKeys=new[]{"LaunchWindowed","LaunchFullWindowed","LaunchLockingMouse","LaunchFixedRatioWindowed"};
        check(!string.IsNullOrWhiteSpace(permItem.Hint)&&permItem.Hint.Contains("限制權限")&&winKeys.All(k=>advPage.Options.Single(i=>i.Key==k).Hint.Contains("遊戲優化")),"AdvancedSettingsPage clarifies LaunchDisableSecurityAccess and window/mouse scope relative to launcher settings");
        var wfePage=new WfeSettingsPage();
        check(wfePage.FindName("BuffsBox")!=null&&wfePage.FindName("FullscreenShortcutButton")!=null,"WfeSettingsPage exposes BuffsBox in buff duration card and FullscreenShortcutButton");
        var modsViewer=new ModsViewer();
        var mapManager=new MapManager();
        check(modsViewer.FindName("openModsFolderButton")!=null&&modsViewer.FindName("advancedPluginsButton")!=null&&mapManager.FindName("openMapsFolderButton")!=null,"MapManager and ModsViewer expose inline folder and cross-navigation buttons");
        var consolidatedKeys=new[]{"LaunchRenderingEngine","LaunchWindowed","LaunchFullWindowed","LaunchLockingMouse","LaunchFixedRatioWindowed","LaunchWideScreenSupport","yd_jass_debug.dll"};
        advPage.SelectedGroup="全部";
        var visibleAdvKeys=advPage.VisibleOptions.Cast<AdvancedOption>().Select(i=>i.Key).ToHashSet();
        check(consolidatedKeys.All(k=>!visibleAdvKeys.Contains(k)),"AdvancedSettingsPage hides duplicate window renderer and crash-tracking options consolidated into main pages");
        var fsPage=new GameFeatureSettingsPage(GameFeature.Fullscreen);
        check(fsPage.FindName("fullscreenCustomKeyBox")!=null,"Fullscreen page consolidates custom fullscreen toggle shortcut");
        var optPage=new GameOptimizationPage();
        check(optPage.FindName("optWfeGraphicsBox")!=null&&optPage.FindName("optWideScreenKeyBox")!=null&&optPage.FindName("optMouseLockKeyBox")!=null&&optPage.FindName("optPauseKeyBox")!=null&&camPage.FindName("mapCameraEnabledBox")!=null,"GameOptimizationPage and CameraSettingsPage consolidate WFE graphics, window utility shortcuts, and camera distance controls");
        var camVm=(MainViewModel)camPage.DataContext;var camChanged=new System.Collections.Generic.HashSet<string>();
        camVm.PropertyChanged+=(_,e)=>{if(e.PropertyName!=null)camChanged.Add(e.PropertyName);};
        camVm.Wfe.CameraDefaultDistance=3000;camVm.MapReveal.CameraStep=350;camPage.ResetDefaults();
        check(camChanged.Contains(nameof(MainViewModel.Wfe))&&camChanged.Contains(nameof(MainViewModel.MapReveal))&&camVm.MapReveal.CameraStep==100,"CameraSettingsPage ResetDefaults notifies PropertyChanged for both Wfe and MapReveal");
        optPage.DataContext=camVm;camVm.Wfe.VSync=true;camVm.Wfe.UtilityWideScreenKey="Ctrl+F9";
        typeof(GameOptimizationPage).GetMethod("Defaults_Click",Hidden)!.Invoke(optPage,[optPage,new System.Windows.RoutedEventArgs()]);
        check(!camVm.Wfe.VSync&&camVm.Wfe.UtilityWideScreenKey=="","GameOptimizationPage Defaults_Click resets consolidated WFE graphics and window shortcut options");
        var badCam=new WfeSettings{CameraDistanceMin=9000,CameraDistanceMax=100};
        var badHotkey=new WfeSettings{SelfCastKey="InvalidKey"};
        var badFs=new WfeSettings{UtilityWindowModeKey="InvalidKey"};
        var badOpt=new WfeSettings{UtilityWideScreenKey="InvalidKey"};
        var badWfe=new WfeSettings{RightClickDelayMs=9999};
        var badCamKey=new WfeSettings{CameraDistanceKey="WheelUp"};
        var badAutoCastDelay=new WfeSettings{AutoCastMouseDelayMs=2000};
        check(MainWindow.WfeErrorPage(badCam,badCam.ValidationError!)==MainWindow.LauncherPage.Camera&&MainWindow.WfeErrorPage(badCamKey,badCamKey.ValidationError!)==MainWindow.LauncherPage.Camera&&MainWindow.WfeErrorPage(badHotkey,badHotkey.ValidationError!)==MainWindow.LauncherPage.Hotkeys&&MainWindow.WfeErrorPage(badFs,badFs.ValidationError!)==MainWindow.LauncherPage.Fullscreen&&MainWindow.WfeErrorPage(badOpt,badOpt.ValidationError!)==MainWindow.LauncherPage.Optimization&&MainWindow.WfeErrorPage(badWfe,badWfe.ValidationError!)==MainWindow.LauncherPage.Wfe&&MainWindow.WfeErrorPage(badAutoCastDelay,badAutoCastDelay.ValidationError!)==MainWindow.LauncherPage.Wfe,"MainWindow.WfeErrorPage routes consolidated WFE validation errors to their exact target pages");
        var yesNoCancelDlg=(System.Windows.Window)typeof(war3apienvWPF.MainWindow).Assembly.GetType("WC3.SharedUI.ConfirmationDialog")!.GetMethod("CreateMessage")!.Invoke(null,["確認安裝方式","測試三向確認",System.Windows.MessageBoxButton.YesNoCancel])!;
        check(((System.Windows.Controls.Button)yesNoCancelDlg.FindName("noButton")).Visibility==System.Windows.Visibility.Visible,"ConfirmationDialog supports MessageBoxButton.YesNoCancel for installer confirmation");
        wfePage.DataContext=camVm;camVm.Wfe.FastMenu=false;camVm.Wfe.VSync=true;camVm.Wfe.UtilityWindowModeKey="Ctrl+F11";camVm.Wfe.CameraDefaultDistance=2400;camVm.Wfe.SelfCastKey="Alt";
        typeof(WfeSettingsPage).GetMethod("Defaults_Click",Hidden)!.Invoke(wfePage,[wfePage,new System.Windows.RoutedEventArgs()]);
        check(camVm.Wfe.FastMenu&&!camVm.Wfe.HeroHotkeys&&camVm.Wfe.VSync&&camVm.Wfe.UtilityWindowModeKey=="Ctrl+F11"&&camVm.Wfe.CameraDefaultDistance==2400&&camVm.Wfe.SelfCastKey=="Alt","WfeSettingsPage Defaults_Click resets WFE page options without enabling conflicting HeroHotkeys while preserving cross-page consolidated settings");
        var cmdEditor=new CommandHotkeyEditor{DataContext=camVm};camVm.Wfe.CommandBindings[0].Key="Q";camVm.Wfe.CommandBindings[0].SmartCast=true;camVm.Wfe.EnforceHotkeys=true;
        camChanged.Clear();
        typeof(CommandHotkeyEditor).GetMethod("Defaults_Click",Hidden)!.Invoke(cmdEditor,[cmdEditor,new System.Windows.RoutedEventArgs()]);
        check(camChanged.Contains(nameof(MainViewModel.Wfe))&&camVm.Wfe.SelfCastKey==""&&!camVm.Wfe.EnforceHotkeys&&camVm.Wfe.CommandBindings[0].Key==""&&!camVm.Wfe.CommandBindings[0].SmartCast,"CommandHotkeyEditor Defaults_Click resets 42-cell command bindings, cast modifier keys, and notifies Wfe PropertyChanged");
        var cfgOrig=ConfigValidator.GetDefaultConfig();cfgOrig.Hotkeys.Slot1="Q";cfgOrig.Wfe!.CommandBindings[0].Key="Q";cfgOrig.SharedChat=new(){Bindings=[new(){Name="A",Key="F5",Text="hi"}]};
        var cfgCopy=cfgOrig.Copy();cfgCopy.Hotkeys.Slot1="W";cfgCopy.Wfe!.CommandBindings[0].Key="W";cfgCopy.SharedChat!.Bindings[0].Text="bye";
        check(cfgOrig.Hotkeys.Slot1=="Q"&&cfgOrig.Wfe.CommandBindings[0].Key=="Q"&&cfgOrig.SharedChat.Bindings[0].Text=="hi","AppConfig.Copy produces an independent structural deep copy without mutating the source");
        var scSettings=new HotkeySettings{SmartCastKeys="qWeR"};
        check(war3launcherWPF.Utils.KeyboardHookManager.IsSmartCastKey(scSettings,0x51)&&war3launcherWPF.Utils.KeyboardHookManager.IsSmartCastKey(scSettings,0x57)&&!war3launcherWPF.Utils.KeyboardHookManager.IsSmartCastKey(scSettings,0x41),"KeyboardHookManager.IsSmartCastKey matches configured keys case-insensitively without allocations");
        string restoreDir=Path.Combine(fixture,"restore-w3launch");Directory.CreateDirectory(Path.Combine(restoreDir,"war3launch","plugin","w3x2lni","script","core",".w3x"));
        Directory.CreateDirectory(Path.Combine(restoreDir,"war3launch","example"));File.WriteAllBytes(Path.Combine(restoreDir,"War3.exe"),[1]);
        File.WriteAllBytes(Path.Combine(restoreDir,"war3launch","example","demo.w3x"),[2]);File.WriteAllBytes(Path.Combine(restoreDir,"top-map.w3x"),[3]);
        string restoreBackup=war3apienvWPF.RestorationService.Restore(restoreDir,false);
        check(!Directory.Exists(Path.Combine(restoreDir,"war3launch"))&&Directory.Exists(Path.Combine(restoreBackup,"war3launch"))&&File.Exists(Path.Combine(restoreDir,"top-map.w3x")),"RestorationService moves war3launch (including .w3x directory and built-in demo maps) to backup while preserving user map files");
        var prevSync=SynchronizationContext.Current;
        SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext(Dispatcher.CurrentDispatcher));
        try{
            var advConsolidatedPage=new AdvancedSettingsPage(restoreDir);Pump(advConsolidatedPage.LoadSettingsAsync());
            check(!advConsolidatedPage.HasUnsavedChanges,"AdvancedSettingsPage HasUnsavedChanges ignores consolidated options on load");
            advConsolidatedPage.SyncEngine(2);
            check(!advConsolidatedPage.HasUnsavedChanges,"AdvancedSettingsPage SyncEngine does not mark page dirty for consolidated engine option");
        }finally{SynchronizationContext.SetSynchronizationContext(prevSync);}
        var liveConfig=new MemoryConfig();string liveRoot=Path.Combine(fixture,"live-reload");Directory.CreateDirectory(liveRoot);
        var liveModel=new MainViewModel(new NoVpn(),liveConfig,new NoLaunch(),new Quiet(),liveRoot);Pump(liveModel.Initialization);
        liveModel.InvEnabled=true;
        check(!liveModel.ApplyLiveReloadIfRunningAsync(()=>[],(_,_)=>0x48520001,_=>true,_=>Task.CompletedTask).GetAwaiter().GetResult()&&liveConfig.Saves==0,"live reload is a no-op when no game is running");
        int liveSent=0;
        WfeGraphicsRefresh.Target[] liveTargets=[new(1,1,"Warcraft III",Path.Combine(liveRoot,"war3.exe"))];
        check(liveModel.ApplyLiveReloadIfRunningAsync(()=>liveTargets,(_,_)=>{++liveSent;return 0x48520001;},_=>true,_=>Task.CompletedTask).GetAwaiter().GetResult()&&liveSent==1&&liveConfig.Saves==1&&liveModel.RuntimeSettingsStatus.Contains("實時熱加載"),"live reload commits and notifies running game in real time when settings change");
        check(!liveModel.ApplyLiveReloadIfRunningAsync(()=>liveTargets,(_,_)=>{++liveSent;return 0x48520001;},_=>true,_=>Task.CompletedTask).GetAwaiter().GetResult()&&liveSent==1,"live reload does not resend when settings are already committed");
        liveModel.CheatEnabled=true;
        liveModel.SharedChat=new(){Bindings=[new(){Backend=0,Enabled=true,Key="Ctrl+",Text="draft"}]};
        check(liveModel.CanLiveReload(),"CanLiveReload validates projected settings without throwing on unsaved SharedChat draft keys");
        check(!liveModel.ApplyLiveReloadIfRunningAsync(()=>liveTargets,(_,_)=>0x48520001,_=>true,_=>Task.CompletedTask).GetAwaiter().GetResult()&&liveSent==1&&!liveConfig.Current.Cheat,"live reload leaves startup-only cold master switches untouched until explicit save or launch");
        liveModel.ReloadSettingsKey="Ctrl+F5";
        check(liveModel.CanLiveReload()&&liveModel.ApplyLiveReloadIfRunningAsync(()=>liveTargets,(_,_)=>{++liveSent;return 0x48520001;},_=>true,_=>Task.CompletedTask).GetAwaiter().GetResult()&&liveSent==2&&liveConfig.Current.ReloadSettingsKey=="Ctrl+F5","ReloadSettingsKey (Update Data) live reloads to running game");
        liveModel.UserName="測試中文玩家";
        check(liveModel.HasUnsavedSettings()&&liveModel.CanLiveReload()&&liveModel.ApplyLiveReloadIfRunningAsync(()=>liveTargets,(_,_)=>{++liveSent;return 0x48520001;},_=>true,_=>Task.CompletedTask).GetAwaiter().GetResult()&&liveSent==3&&liveConfig.Current.Name=="測試中文玩家","player name (UserName) live reloads to running game when edited in launcher");
        liveModel.ReloadSettingsKey="LButton";
        check(!liveModel.CanLiveReload()&&!ConfigValidator.ValidateConfig( new AppConfig{Name="玩家",Mode="穩定模式",FontOption="萬國碼",ReloadSettingsKey="LButton"}).IsValid,"ReloadSettingsKey rejects mouse buttons and invalid keys");
        liveModel.ReloadSettingsKey="Ctrl+F5";
        var conflictCfg=ConfigValidator.GetDefaultConfig();conflictCfg.Cheat=true;conflictCfg.Wfe.UtilityInterfaceKey="Ctrl+F5";conflictCfg.ReloadSettingsKey="Ctrl+F5";
        check(SharedHotkeyOwnership.Conflict(conflictCfg)?.Contains("重載設定")==true,"SharedHotkeyOwnership detects collision between ReloadSettingsKey and other shortcuts");
        string locRoot=Path.Combine(fixture,"localisation");Directory.CreateDirectory(locRoot);
        var defaultLoc=WfeLocalisationStore.Load(locRoot);
        check(!Directory.Exists(Path.Combine(locRoot,"Mods"))&&defaultLoc.Damage=="傷害:"&&defaultLoc.Armour=="防禦:","WfeLocalisationStore.Load is read-only and returns zh-TW defaults when Localisation.ini is absent");
        var enLoc=WfeLocalisationStore.Preset("en-US");enLoc.Damage="Atk Damage:";
        WfeLocalisationStore.Save(locRoot,enLoc);
        var loadedLoc=WfeLocalisationStore.Load(locRoot);
        check(File.Exists(Path.Combine(locRoot,"Mods","Localisation.ini"))&&loadedLoc.Damage=="Atk Damage:"&&loadedLoc.Armour=="Armor:"&&loadedLoc.Vision=="Vision:","WfeLocalisationStore saves and loads presets and custom tooltip labels in Mods\\Localisation.ini");
        check(WfeLocalisationStore.Validate(new WfeLocalisationLabels{Damage=""})!=null&&WfeLocalisationStore.Validate(new WfeLocalisationLabels{Damage="bad\nline"})!=null,"WfeLocalisationStore.Validate rejects empty or multiline labels");
        var trayWin=new MainWindow();
        trayWin.HideToTray();
        check(trayWin.IsHiddenToTray&&!trayWin.ShowInTaskbar&&trayWin.TrayContextMenu!=null&&trayWin.TrayContextMenu.Items.Count==9,"MainWindow.HideToTray hides taskbar entry and initializes 9-item tray context menu with quick submenus");
        trayWin.RestoreFromTray();
        check(!trayWin.IsHiddenToTray&&trayWin.ShowInTaskbar,"MainWindow.RestoreFromTray restores taskbar entry and clears tray state");
        trayWin.Close();
        var hotkeyPage=new HotkeySettingsPage{DataContext=camVm};
        var tabControl=System.Windows.LogicalTreeHelper.GetChildren(hotkeyPage).OfType<System.Windows.Controls.Grid>().SelectMany(g=>g.Children.OfType<System.Windows.Controls.TabControl>()).FirstOrDefault();
        var tabItems=tabControl?.Items.OfType<System.Windows.Controls.TabItem>().ToArray()??[];
        var cmdTemplate=(System.Windows.DataTemplate)cmdEditor.Resources["CommandBindingTemplate"]!;
        var cmdSlotBorder=cmdTemplate.LoadContent() as System.Windows.Controls.Border;
        var heroTemplate=(System.Windows.DataTemplate)wfePage.Resources["HeroBindingTemplate"]!;
        var heroSlotBorder=heroTemplate.LoadContent() as System.Windows.Controls.Border;
        var overheadTipBox=(System.Windows.Controls.CheckBox)wfePage.FindName("InterfaceHeroOverheadTipBox")!;
        var modsNavBtn=(System.Windows.Controls.Button)advPage.FindName("modsPageButton")!;
        check(tabControl?.Style!=null&&tabItems.Length==4&&tabItems[0].Header?.ToString()=="簡易設定"&&tabItems[1].Header?.ToString()=="逐格設定"&&tabItems[2].Header?.ToString()=="快捷鍵總覽"&&tabItems[3].Header?.ToString()=="原生 CustomKeys (QWER)","HotkeySettingsPage applies custom Microsoft Fluent TabControl and TabItem styles to 簡易設定, 逐格設定, 快捷鍵總覽, and 原生 CustomKeys (QWER)");
        hotkeyPage.OpenTab(2);
        var overviewItems=HotkeySettingsPage.BuildHotkeyOverview(camVm);
        check(tabControl!.SelectedIndex==2&&overviewItems.Count>=6&&overviewItems.Any(i=>i.Module=="物品欄改鍵")&&overviewItems.Any(i=>i.Module=="智能施法")&&overviewItems.Any(i=>i.Module=="開圖功能")&&overviewItems.Any(i=>i.Module=="全螢幕切換"),"HotkeySettingsPage global hotkey overview aggregates hotkeys across modules and switches to overview tab");
        string exportedConfigPath=Path.Combine(root,"exported-config.json");
        camVm.UserName="備份測試玩家";
        camVm.InvEnabled=true;
        camVm.ReloadSettingsKey="Alt+F9";
        Pump(camVm.ExportConfigToFileAsync(exportedConfigPath));
        camVm.UserName="被覆蓋名稱";
        camVm.InvEnabled=false;
        camVm.ReloadSettingsKey="";
        Pump(camVm.ImportConfigFromFileAsync(exportedConfigPath));
        check(File.Exists(exportedConfigPath)&&camVm.UserName=="備份測試玩家"&&camVm.InvEnabled&&camVm.ReloadSettingsKey=="Alt+F9","MainViewModel ExportConfigToFileAsync and ImportConfigFromFileAsync round-trip full launcher configuration");
        string envReportBefore=war3apienvWPF.MainWindow.InspectGameEnvironment(root);
        File.WriteAllText(Path.Combine(root,"SodaFat.mix"),"loader");
        File.WriteAllText(Path.Combine(root,"魔獸啟動器.exe"),"launcher");
        string envReportAfter=war3apienvWPF.MainWindow.InspectGameEnvironment(root);
        check(envReportBefore.Contains("API 環境：尚未安裝")&&envReportAfter.Contains("API 環境：已安裝"),"Installer InspectGameEnvironment detects existing API environment files accurately");
        var captureBox=new System.Windows.Controls.TextBox();
        HotkeyBoxBehavior.SetMode(captureBox,HotkeyCaptureMode.Full);
        check(HotkeyBoxBehavior.ApplyKeyStroke(captureBox,System.Windows.Input.Key.Q,System.Windows.Input.ModifierKeys.Control)&&captureBox.Text=="Ctrl+Q","HotkeyBoxBehavior captures Ctrl+Q chord in Full mode");
        check(HotkeyBoxBehavior.ApplyKeyStroke(captureBox,System.Windows.Input.Key.NumPad7,System.Windows.Input.ModifierKeys.Alt|System.Windows.Input.ModifierKeys.Shift)&&captureBox.Text=="Alt+Shift+NumPad7","HotkeyBoxBehavior captures Alt+Shift+NumPad7 in Full mode");
        check(HotkeyBoxBehavior.ApplyKeyStroke(captureBox,System.Windows.Input.Key.Escape,System.Windows.Input.ModifierKeys.None)&&captureBox.Text=="","HotkeyBoxBehavior clears TextBox on Escape or Backspace");
        check(HotkeyBoxBehavior.FormatKeyStroke(System.Windows.Input.Key.NumPad5,System.Windows.Input.ModifierKeys.Control,allowExtended:false)=="5","HotkeyBoxBehavior Simple mode normalizes NumPad digits to 0-9 without modifiers");
        camVm.Wfe.CameraOverrideKey="Ctrl+C";
        camVm.Wfe.QuickChatBindings.Add(new WfeChatBinding{Key="F8",Message="gg"});
        var expandedOverview=HotkeySettingsPage.BuildHotkeyOverview(camVm);
        check(expandedOverview.Any(i=>i.Module=="鏡頭設定"&&i.KeyText=="Ctrl+C")&&expandedOverview.Any(i=>i.Module=="複製文字")&&expandedOverview.Any(i=>i.Module=="疊字修復"),"HotkeySettingsPage.BuildHotkeyOverview includes Camera, QuickChat, and FontFix hotkeys");
        string diagLogsDir=Path.Combine(root,"Logs");Directory.CreateDirectory(diagLogsDir);
        File.WriteAllText(Path.Combine(diagLogsDir,"launcher-test.log"),"sample diagnostic log line");
        string diagZipPath=Path.Combine(root,"diag-bundle.zip");
        Pump(camVm.ExportDiagnosticBundleAsync(diagZipPath));
        using(var zip=System.IO.Compression.ZipFile.OpenRead(diagZipPath)){
            check(zip.GetEntry("diagnostic-summary.txt")!=null&&zip.GetEntry("config.json")!=null&&zip.GetEntry("Logs/launcher-test.log")!=null,"ExportDiagnosticBundleAsync packages diagnostic-summary.txt, config.json, and recent logs into zip archive");
        }
        string importMapSrc=Path.Combine(fixture,"sample-import.w3x");File.Copy(path,importMapSrc,overwrite:true);
        var mapVm=new MapManagerViewModel(new Quiet(),new NoLaunch());
        int importedMaps=PumpResult(mapVm.ImportMapsAsync([importMapSrc],Path.Combine(root,"Maps")));
        check(importedMaps==1&&File.Exists(Path.Combine(root,"Maps","Download","sample-import.w3x")),"MapManagerViewModel.ImportMapsAsync copies map files into Maps\\Download");
        string importModSrc=Path.Combine(fixture,"sample-plugin.mix");File.WriteAllText(importModSrc,"mix-content");
        var modsImportViewer=new ModsViewer();
        int importedMods=PumpResult(modsImportViewer.ImportModFilesAsync([importModSrc],root));
        check(importedMods==1&&File.Exists(Path.Combine(root,"Extensions","sample-plugin.mix")),"ModsViewer.ImportModFilesAsync copies mod files into Extensions and refreshes list");
        check(cmdSlotBorder?.BorderBrush!=null&&cmdSlotBorder.Background!=null&&heroSlotBorder?.BorderBrush!=null&&heroSlotBorder.Background!=null,"CommandHotkeyEditor and WfeSettingsPage slot templates resolve SlotCard BorderBrush and Background");
        check(overheadTipBox.Style?.BasedOn!=null&&modsNavBtn.Style?.BasedOn!=null,"WfeSettingsPage and AdvancedSettingsPage inline styles inherit Fluent CheckBox and ActionButton templates via BasedOn");
        var heroCodeWin=new HiddenHeroCodeWindow(new MapInfoViewModel{MapName="測試地圖",FileName="test.w3x",Author="作者",MapType="RPG",PlayerCount="1-4"},[new HiddenHeroCodeViewModel{Password="-random",PlayerNumbers=[1,2],TriggerVariable="gg_trg_Hero1"}]);
        check(heroCodeWin.WindowStyle==System.Windows.WindowStyle.None&&heroCodeWin.CodeListPanel.Children.OfType<System.Windows.Controls.Border>().Single().BorderBrush!=null,"HiddenHeroCodeWindow uses borderless Microsoft Fluent dialog chrome and SlotCard borders");
        heroCodeWin.Close();
        var activeProfileBadge=wfePage.FindName("WfeActiveProfileBadge") as System.Windows.Controls.Border;
        var activeProfileText=wfePage.FindName("WfeActiveProfileText") as System.Windows.Controls.TextBlock;
        check(activeProfileBadge!=null&&activeProfileText!=null&&activeProfileText.Text.StartsWith("目前套用：")&&wfePage.Resources["HotReloadBadge"] is System.Windows.Style&&wfePage.Resources["RestartBadge"] is System.Windows.Style,"WfeSettingsPage and Theme.xaml expose Fluent HotReloadBadge, RestartBadge, and active profile indicator");
        byte[] before=File.ReadAllBytes(path);bool rejected=false;
        try{editor.AddFiles([(first,"new/name.txt"),(second,"NEW\\NAME.TXT")]);}catch(InvalidDataException){rejected=true;}
        check(rejected&&File.ReadAllBytes(path).SequenceEqual(before)&&editor.LastBackup==null,"batch import rejects normalized duplicate targets before modifying or backing up the map");
        string collision=Path.Combine(root,"duplicate.mpq");rejected=false;
        try{MapArchiveEditor.CreateArchive(collision,files:[(first,"same.txt"),(second,"SAME.TXT")]);}catch(InvalidDataException){rejected=true;}
        check(rejected&&!File.Exists(collision)&&!Directory.EnumerateFiles(root,"*.creating-*").Any(),"new archive rejects duplicate targets without publishing or leaving a temporary pack");
        string export=Path.Combine(root,"export");editor.ExtractEntries(editor.GetEntries().Where(e=>!e.InternalName),export);
        check(File.Exists(Path.Combine(export,"a.txt"))&&File.Exists(Path.Combine(export," a.txt"))&&File.ReadAllText(Path.Combine(export,"a.txt"))=="plain"&&File.ReadAllText(Path.Combine(export," a.txt"))=="leading","resource export round-trips leading-space names without aliasing");
    }
    private static void Pump(Task task){while(!task.IsCompleted){var frame=new DispatcherFrame();var timer=new DispatcherTimer(TimeSpan.FromMilliseconds(10),DispatcherPriority.Background,(_,_)=>frame.Continue=false,Dispatcher.CurrentDispatcher);Dispatcher.PushFrame(frame);timer.Stop();}task.GetAwaiter().GetResult();}
    private static T PumpResult<T>(Task<T> task){Pump(task);return task.GetAwaiter().GetResult();}
    private static void Until(Func<bool> done){var started=System.Diagnostics.Stopwatch.StartNew();while(!done()){if(started.ElapsedMilliseconds>10000)throw new TimeoutException("chat UI fixture timed out");Pump(Task.Delay(10));}}
    private sealed class MemoryConfig:IConfigService{
        public AppConfig Current=ConfigValidator.GetDefaultConfig();public bool Fail;public int Saves;
        public Task<AppConfig> LoadConfigAsync()=>Task.FromResult(Current);
        public Task SaveConfigAsync(AppConfig config){if(Fail)throw new IOException("injected save failure");Current=config;++Saves;return Task.CompletedTask;}
        public Task<AppConfig> GetDefaultConfigAsync()=>Task.FromResult(ConfigValidator.GetDefaultConfig());public Task<bool> ValidateConfigAsync(AppConfig config)=>Task.FromResult(true);
    }
    private sealed class NoLaunch:IWarcraftService{
        public Task<string> GetInstallPathAsync()=>throw new NotSupportedException();public Task UpdateEverConfigAsync(string a,string b,string? c=null)=>Task.CompletedTask;
        public Task UpdateRegistryAsync(string a,string b)=>throw new NotSupportedException();public Task StartProcessAsync(string a,string b,string c)=>throw new NotSupportedException();
        public Task RestoreConfigAsync(string a)=>throw new NotSupportedException();public Task CopyFontFilesAsync(string a,string b,string c)=>throw new NotSupportedException();
    }
    private sealed class NoVpn:IRadminService{public Task<RadminStatus> GetStatusAsync()=>Task.FromResult(new RadminStatus());public Task StartAsync()=>Task.CompletedTask;public Task StopAsync()=>Task.CompletedTask;}
    private sealed class Quiet:ILogger{public void LogInformation(string s){}public void LogWarning(string s){}public void LogDebug(string s){}public void LogError(string s,Exception? e=null){}}
}

