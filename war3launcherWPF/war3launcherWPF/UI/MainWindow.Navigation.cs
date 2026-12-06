using System;
using System.Collections.Generic;
using System.Linq;
using System.Windows;
using war3launcherWPF.Services;
using war3launcherWPF.UI;
using war3launcherWPF.Utils;
using war3launcherWPF.ViewModels;

namespace war3launcherWPF;

public partial class MainWindow
{
    private bool _suppressLiveReload;

    private static readonly Dictionary<string, LauncherPage> HotkeyTargetPages = new(StringComparer.Ordinal)
    {
        ["Wfe"] = LauncherPage.Wfe, ["MapReveal"] = LauncherPage.MapReveal, ["Fullscreen"] = LauncherPage.Fullscreen,
        ["Optimization"] = LauncherPage.Optimization, ["Chat"] = LauncherPage.Chat, ["UnitInfo"] = LauncherPage.UnitInfo,
        ["FontFix"] = LauncherPage.FontFix, ["Platform"] = LauncherPage.Platform, ["Trade"] = LauncherPage.Trade,
        ["Memory"] = LauncherPage.Memory, ["Maps"] = LauncherPage.Maps, ["Mods"] = LauncherPage.Mods,
        ["Replays"] = LauncherPage.Replays, ["Screenshots"] = LauncherPage.Screenshots, ["RpgSaves"] = LauncherPage.RpgSaves,
        ["LanAssistant"] = LauncherPage.LanAssistant, ["Advanced"] = LauncherPage.Advanced
    };

    private static readonly Dictionary<string, int> HotkeyTargetTabs = new(StringComparer.Ordinal)
    {
        ["Hotkeys:Simple"] = 0, ["Hotkeys:PerSlot"] = 1, ["Hotkeys:Overview"] = 2, ["Hotkeys:CustomKeys"] = 3
    };

    private T EnsureHostedPage<T>(ref T? slot, Func<T> factory) where T : UIElement
    {
        if (slot == null)
        {
            slot = factory();
            pageHost.Children.Add(slot);
        }
        return slot;
    }

    private FontFixPage EnsureFontFixPageCreated() => EnsureHostedPage(ref _fontFixPage, () =>
    {
        var p = new FontFixPage { Model = _viewModel, Visibility = Visibility.Collapsed };
        p.CommonRequested += () => ShowPage(LauncherPage.Optimization);
        p.RequestShow += () =>
        {
            if (IsHiddenToTray) RestoreFromTray();
            ShowPage(LauncherPage.FontFix);
            if (WindowState == WindowState.Minimized) WindowState = WindowState.Normal;
            Activate();
        };
        return p;
    });

    private ChatPage EnsureChatPageCreated() => EnsureHostedPage(ref _chatPage, () =>
        new ChatPage { Model = _viewModel, Visibility = Visibility.Collapsed });

    private void EnsureFeaturePage(LauncherPage active, LauncherPage target, GameFeature feature, ref GameFeatureSettingsPage? panel)
    {
        if (active == target && panel == null)
        {
            panel = new GameFeatureSettingsPage(feature);
            panel.CameraRequested += () => { _cameraReturnPage = target; ShowPage(LauncherPage.Camera); };
            panel.OpenRpgSavesRequested += () => ShowPage(LauncherPage.RpgSaves);
            panel.BackRequested += () => ShowPage(LauncherPage.Settings);
            pageHost.Children.Add(panel);
        }
    }

    private void ShowPage(LauncherPage page)
    {
        bool prevSuppress = _suppressLiveReload;
        _suppressLiveReload = true;
        try
        {
            EnsureFeaturePage(page, LauncherPage.Platform, GameFeature.Platform, ref _platformPage);
            EnsureFeaturePage(page, LauncherPage.Trade, GameFeature.Trade, ref _tradePage);
            EnsureFeaturePage(page, LauncherPage.Fullscreen, GameFeature.Fullscreen, ref _fullscreenPage);
            EnsureFeaturePage(page, LauncherPage.MapReveal, GameFeature.MapReveal, ref _mapRevealPage);

            switch (page)
            {
                case LauncherPage.Camera:
                    EnsureHostedPage(ref _cameraPage, () => { var p = new CameraSettingsPage(); p.BackRequested += () => ShowPage(_cameraReturnPage); return p; });
                    break;
                case LauncherPage.Optimization:
                    EnsureHostedPage(ref _optimizationPage, () => { var p = new GameOptimizationPage(); p.PlayReplayRequested += LaunchMapFromManager; p.OpenReplayManagerRequested += () => ShowPage(LauncherPage.Replays); return p; });
                    break;
                case LauncherPage.Memory:
                    EnsureHostedPage(ref _memoryPage, () => { var p = new MemorySettingsPage(); p.BackRequested += () => ShowPage(LauncherPage.Settings); return p; });
                    break;
                case LauncherPage.Hotkeys:
                    EnsureHostedPage(ref _hotkeyPage, () => { var p = new HotkeySettingsPage(); p.BackRequested += () => ShowPage(LauncherPage.Settings); p.NavigateRequested += NavigateToHotkeyTarget; return p; });
                    _hotkeyPage?.RefreshOverview();
                    break;
                case LauncherPage.UnitInfo:
                    EnsureHostedPage(ref _unitInfoPage, () => { var p = new UnitInfoSettingsPage(); p.BackRequested += () => ShowPage(LauncherPage.Settings); p.ChatRequested += () => ShowPage(LauncherPage.Chat); p.CommonRequested += () => ShowPage(LauncherPage.Optimization); return p; });
                    break;
                case LauncherPage.Advanced:
                    EnsureHostedPage(ref _advancedPage, () =>
                    {
                        var p = new AdvancedSettingsPage(_viewModel?.BasePath);
                        p.CommonRequested += () => ShowPage(LauncherPage.Optimization);
                        p.ModsRequested += () => ShowPage(LauncherPage.Mods);
                        p.ProfileBundleImported += OnProfileBundleImportedAsync;
                        p.EngineSaved += engine => { if (_viewModel != null) _viewModel.ModeIndex = RendererModes.FromEngine(engine); };
                        p.CurrentMode = () => _viewModel?.ModeIndex;
                        return p;
                    });
                    if (_viewModel != null) _advancedPage?.SyncEngine(_viewModel.ModeIndex);
                    break;
                case LauncherPage.FontFix: EnsureFontFixPageCreated(); break;
                case LauncherPage.Chat: EnsureChatPageCreated(); break;
                case LauncherPage.Maps:
                    EnsureHostedPage(ref _mapPage, () =>
                    {
                        var p = new MapManager { QueryLauncherEnvironment = () => (_viewModel?.PlatformLocalValuesEnabled == true, _viewModel?.Common.UnlockMapSize == true) };
                        p.OpenFolderRequested += () => _viewModel?.OpenMapsFolder();
                        p.LaunchMapRequested += LaunchMapFromManager;
                        p.AddQuickChatRequested += (label, text) => { ShowPage(LauncherPage.Chat); _chatPage?.AppendQuickChatText(label, text); };
                        return p;
                    });
                    break;
                case LauncherPage.Replays:
                    EnsureHostedPage(ref _replaysPage, () => { var p = new ReplayManagerPage(); p.PlayReplayRequested += LaunchMapFromManager; return p; });
                    break;
                case LauncherPage.Screenshots:
                    EnsureHostedPage(ref _screenshotsPage, () => { var p = new ScreenshotManagerPage(); p.AutoConvertPreferenceChanged += SyncScreenshotAutoWatcher; return p; });
                    break;
                case LauncherPage.RpgSaves:
                    EnsureHostedPage(ref _rpgSavesPage, () => { var p = new RpgSaveManagerPage(); p.AutoBackupPreferenceChanged += SyncRpgSaveAutoWatcher; return p; });
                    break;
                case LauncherPage.LanAssistant:
                    EnsureHostedPage(ref _lanAssistantPage, () => new LanAssistantPage());
                    break;
                case LauncherPage.Mods:
                    EnsureHostedPage(ref _modsPage, () =>
                    {
                        var p = new ModsViewer();
                        p.OpenFolderRequested += () => _viewModel?.OpenExtensionsFolder();
                        p.AdvancedPluginsRequested += () => { ShowPage(LauncherPage.Advanced); if (_advancedPage != null) _advancedPage.SelectedGroup = "遊戲插件"; };
                        return p;
                    });
                    break;
                case LauncherPage.Wfe:
                    EnsureHostedPage(ref _wfePage, () =>
                    {
                        var p = new WfeSettingsPage { AdditionalInvalidInput = () => _cameraPage?.HasInvalidInput == true };
                        p.BackRequested += () => ShowPage(LauncherPage.Settings);
                        p.CameraRequested += () => { _cameraReturnPage = LauncherPage.Wfe; ShowPage(LauncherPage.Camera); };
                        p.FullscreenRequested += () => ShowPage(LauncherPage.Fullscreen);
                        p.InputRequested += () => ShowPage(LauncherPage.Hotkeys);
                        p.ChatRequested += () => ShowPage(LauncherPage.Chat);
                        p.CommonRequested += () => ShowPage(LauncherPage.Optimization);
                        return p;
                    });
                    break;
            }

            (UIElement? Panel, LauncherPage Target)[] panels =
            [
                (settingsPage, LauncherPage.Settings), (_platformPage, LauncherPage.Platform), (_tradePage, LauncherPage.Trade),
                (_fullscreenPage, LauncherPage.Fullscreen), (_mapRevealPage, LauncherPage.MapReveal), (_cameraPage, LauncherPage.Camera),
                (_optimizationPage, LauncherPage.Optimization), (_memoryPage, LauncherPage.Memory), (_hotkeyPage, LauncherPage.Hotkeys),
                (_unitInfoPage, LauncherPage.UnitInfo), (_wfePage, LauncherPage.Wfe), (_mapPage, LauncherPage.Maps),
                (_modsPage, LauncherPage.Mods), (_replaysPage, LauncherPage.Replays), (_screenshotsPage, LauncherPage.Screenshots),
                (_rpgSavesPage, LauncherPage.RpgSaves), (_lanAssistantPage, LauncherPage.LanAssistant), (_chatPage, LauncherPage.Chat),
                (_fontFixPage, LauncherPage.FontFix), (_advancedPage, LauncherPage.Advanced)
            ];
            foreach (var (panel, target) in panels)
            {
                if (panel != null) panel.Visibility = page == target ? Visibility.Visible : Visibility.Collapsed;
            }

            settingsButton.Tag = page is LauncherPage.Settings or LauncherPage.Memory or LauncherPage.UnitInfo or LauncherPage.Hotkeys
                or LauncherPage.Platform or LauncherPage.Trade or LauncherPage.Fullscreen or LauncherPage.MapReveal or LauncherPage.Wfe or LauncherPage.Camera ? "Selected" : null;
            (FrameworkElement Btn, LauncherPage Target)[] navButtons =
            [
                (optimizationButton, LauncherPage.Optimization), (button7, LauncherPage.Maps), (button8, LauncherPage.Mods),
                (replaysButton, LauncherPage.Replays), (screenshotsButton, LauncherPage.Screenshots), (rpgSavesButton, LauncherPage.RpgSaves),
                (lanAssistantButton, LauncherPage.LanAssistant), (button2, LauncherPage.Chat), (button3, LauncherPage.FontFix),
                (button4, LauncherPage.Advanced)
            ];
            foreach (var (btn, target) in navButtons)
                btn.Tag = page == target ? "Selected" : null;

            pageLayout.Margin = new Thickness(20, 18, page == LauncherPage.Settings ? 280 : 24, 14);
            button5.Visibility = page is LauncherPage.Settings or LauncherPage.Memory or LauncherPage.UnitInfo or LauncherPage.Hotkeys
                or LauncherPage.Optimization or LauncherPage.Platform or LauncherPage.Trade or LauncherPage.Fullscreen
                or LauncherPage.MapReveal or LauncherPage.Wfe or LauncherPage.Camera or LauncherPage.LanAssistant
                ? Visibility.Visible : Visibility.Collapsed;
        }
        finally { _suppressLiveReload = prevSuppress; }
    }

    public void NavigateToHotkeyTarget(string target)
    {
        if (HotkeyTargetTabs.TryGetValue(target, out int tabIndex))
        {
            ShowPage(LauncherPage.Hotkeys);
            _hotkeyPage?.OpenTab(tabIndex);
            return;
        }
        if (target == "Camera")
        {
            _cameraReturnPage = LauncherPage.Hotkeys;
            ShowPage(LauncherPage.Camera);
            return;
        }
        ShowPage(HotkeyTargetPages.TryGetValue(target, out var page) ? page : LauncherPage.Settings);
    }

    public sealed record QuickSearchEntry(string Title, string Subtitle, string TargetKey, string Keywords);

    public static readonly QuickSearchEntry[] QuickSearchCatalog =
    [
        new("遊戲設定（主頁）", "玩家名稱、啟動模式（OpenGL/D3D9/D3D8）、命名設定方案、系統匣與功能總開關", "Settings", "玩家 名稱 渲染 opengl d3d9 d3d8 系統匣 最小化 主頁 情境 預設 設定方案 命名方案 多方案 切換"),
        new("遊戲優化 · 畫面與視窗", "解除 FPS 限制、顯示 FPS、垂直同步、寬螢幕、無邊框視窗、原生影音畫質快速配置", "Optimization", "fps 幀數 幀率 畫面 效能 垂直同步 vsync 寬螢幕 視窗 無邊框 全螢幕 滑鼠 鎖定 暫停 顯血 1.20e 8mb 地圖大小 音量 靜音 畫質 亮度 省記憶體"),
        new("遊戲優化 · 錄像與重播", "自動歸檔錄像、一鍵播放最新錄像、開啟錄像資料夾", "Optimization", "錄像 重播 replay w3g whreplay lastreplay"),
        new("遊戲輔助", "英雄熱鍵、自動施法、右鍵連點、冷卻時間、傷害飄字、自訂血條、範圍指示器", "Wfe", "wfe 遊戲輔助 英雄 自動施法 右鍵 連點 冷卻 cd 狀態 技能時間 傷害 飄字 暴擊 血條 魔力條 範圍 指示器 攻防 提示 語言 設定檔 重載"),
        new("物品欄改鍵 · 簡易設定", "NumPad 7/8/4/5/1/2 六格改鍵、智能施法觸發鍵、物品欄智能施法", "Hotkeys:Simple", "物品欄 改鍵 小鍵盤 numpad 智能施法 簡易 觸發鍵"),
        new("物品欄改鍵 · 逐格設定", "技能 12 格、物品 6 格、技能書 12 格、商店 12 格與自我／自動施法輔助鍵", "Hotkeys:PerSlot", "逐格 技能 技能書 商店 42格 自我施法 自動施法 輔助鍵 命令"),
        new("全域快捷鍵總覽", "檢視所有模組快捷鍵、啟用狀態與衝突警示", "Hotkeys:Overview", "快捷鍵 總覽 熱鍵 衝突 一覽"),
        new("原生 CustomKeys 視覺化改鍵", "一鍵產生四族與中立酒館英雄 QWER／4×3 格狀 CustomKeys.txt（保留原語言技能說明）", "Hotkeys:CustomKeys", "customkeys qwer 格狀 四族 英雄技能 改鍵 熱鍵 asdf zxcv"),
        new("開圖與迷霧設定", "小地圖與主地圖顯圖、迷霧開關、敵方單位與技能冷卻顯示快捷鍵", "MapReveal", "開圖 迷霧 顯圖 maphack 小地圖 視野 隱形 幻象"),
        new("顯示資源與單位資訊", "懸停單位面板、友軍／敵軍黃金木材人口顯示、面板配色與發話模板", "UnitInfo", "顯示資源 單位資訊 資源 黃金 木材 人口 懸停 面板 血量 屬性"),
        new("平台參數模擬", "本地模擬官方／11 平台 VIP、地圖等級、商城道具、排名與戰鬥力", "Platform", "平台 模擬 vip 等級 商城 道具 存檔 dzapi 11平台 排名 戰鬥力 公會"),
        new("交易顯示設定", "資源交易提示文字格式與顯示位置設定", "Trade", "交易 資源交易 轉帳 提示"),
        new("全螢幕切換設定", "Alt+Enter 無邊框視窗／全螢幕切換與自訂切換快捷鍵", "Fullscreen", "全螢幕 切換 alt+enter 視窗化"),
        new("記憶體優化與水位監控", "即時執行中魔獸記憶體水位監控（4GB LAA）、小區塊記憶體池修復與崩潰防護", "Memory", "記憶體 memory stormbreaker 崩潰 閃退 最佳化 監控 記憶體水位 laa 4gb 爆記憶體"),
        new("共用鏡頭設定", "預設視距（鏡頭距離）、俯仰角、旋轉角、拉遠／拉近／重設快捷鍵", "Camera", "鏡頭 視距 距離 視野 拉遠 拉近 俯仰 旋轉 滾輪 camera"),
        new("文字與快捷發話", "中文多行發話、分類標籤篩選、動態變數（{time}/{player}/{map}）、單位模板與剪貼簿工具", "Chat", "發話 聊天 複製文字 多行 剪貼簿 喊話 模板 快捷喊話 分類 篩選 動態變數"),
        new("疊字修復與字體預覽", "目前遊戲字體即時字樣預覽、手動刷新字體快捷鍵與定時自動修復疊字", "FontFix", "疊字 字體 修復 亂碼 殘影 重疊 字體預覽 字樣"),
        new("地圖管理器與空間瘦身", "搜尋地圖、單圖專屬 ID／模組／視距綁定、SHA-256 重複瘦身、隱藏密碼與 JASS 函式大綱／正則搜尋", "Maps", "地圖 管理器 編輯器 mpq jass war3map 隱藏英雄 密碼 地圖備忘 備忘錄 攻略 blp 物件id 雜湊 stringhash sebak 重複地圖 瘦身 清理 舊版 專屬綁定 專屬id 函式大綱 正則"),
        new("模組與插件管理", "管理與匯入模組、儲存模組組合方案（Mod Profiles）與 MPQ 資源覆寫衝突檢查", "Mods", "模組 插件 mpq mix asi dll 模型包 extensions mods 禁用 模組方案 mpq衝突 資源衝突 覆寫"),
        new("錄像管理", "解析 .w3g／.nwg 錄像、每分鐘 APM 曲線、勝敗推斷、一鍵複製戰報、補齊地圖與批次命名", "Replays", "錄像 重播 replay w3g nwg whreplay lastreplay 聊天 陣容 apm 手速 離開時間 批次命名 智慧命名 補齊地圖 對戰戰報 勝方 峰值apm 曲線"),
        new("遊戲截圖相簿", "瀏覽 Screenshots 截圖縮圖、TGA 自動背景轉 PNG 並同步複製至剪貼簿", "Screenshots", "截圖 相簿 screenshot screenshots tga png 轉檔 剪貼簿 拍照 圖片 自動複製"),
        new("RPG 存檔管理", "依地圖群組篩選存檔、單一地圖獨立存檔包匯出與合併匯入、快照差異比對及樓層遷移", "RpgSaves", "存檔 rpg save dz_w3_plugin dzapi ssv spa 樓層 遷移 備份 還原 11.s w3v 存檔比對 差異比對 自動備份 autorpgsave 單圖存檔包 地圖群組"),
        new("局域網與聯機助手", "免進遊戲即時房間探測雷達、直連 IP 延遲檢測、Radmin VPN／Tailscale 偵測與跨網段廣播", "LanAssistant", "聯機 局域網 區域網路 radmin tailscale zerotier vpn 廣播 直連 ip 6112 防火牆 開房 搜不到 房間雷達 掃房 探測 延遲檢測 ping"),
        new("進階設定、崩潰診斷與遷移包", "崩潰與 JASS 白話診斷、VC++ x86 架構健檢與去識別化報告、個人偏好遷移包（.wc3profile.zip）", "Advanced", "進階 everconfig ydwe 插件 allow local files 本地檔案 登錄檔 環境自檢 健康檢查 自檢 字體預覽 崩潰診斷 crash 閃退 errors 遷移包 wc3profile 匯出匯入 去識別化 vc++ msvcr120")
    ];

    public static QuickSearchEntry[] SearchNavigationTargets(string? query)
    {
        if (string.IsNullOrWhiteSpace(query)) return Array.Empty<QuickSearchEntry>();
        string q = query.Trim();
        return QuickSearchCatalog.Where(item =>
            item.Title.Contains(q, StringComparison.OrdinalIgnoreCase) ||
            item.Subtitle.Contains(q, StringComparison.OrdinalIgnoreCase) ||
            item.Keywords.Contains(q, StringComparison.OrdinalIgnoreCase)).ToArray();
    }

    private void NavSearchBox_TextChanged(object sender, System.Windows.Controls.TextChangedEventArgs e)
    {
        var matches = SearchNavigationTargets(navSearchBox.Text);
        navSearchList.ItemsSource = matches;
        navSearchPopup.IsOpen = matches.Length > 0;
        if (matches.Length > 0) navSearchList.SelectedIndex = 0;
    }

    private void CommitNavSearchSelection(QuickSearchEntry? entry)
    {
        if (entry == null) return;
        navSearchPopup.IsOpen = false;
        navSearchBox.Clear();
        NavigateToHotkeyTarget(entry.TargetKey);
    }

    private void NavSearchBox_PreviewKeyDown(object sender, System.Windows.Input.KeyEventArgs e)
    {
        if (e.Key is System.Windows.Input.Key.Down or System.Windows.Input.Key.Up && navSearchPopup.IsOpen && navSearchList.Items.Count > 0)
        {
            int delta = e.Key == System.Windows.Input.Key.Down ? 1 : -1;
            navSearchList.SelectedIndex = Math.Clamp(navSearchList.SelectedIndex + delta, 0, navSearchList.Items.Count - 1);
            e.Handled = true;
        }
        else if (e.Key == System.Windows.Input.Key.Enter)
        {
            var selected = navSearchList.SelectedItem as QuickSearchEntry ?? SearchNavigationTargets(navSearchBox.Text).FirstOrDefault();
            if (selected != null) { CommitNavSearchSelection(selected); e.Handled = true; }
        }
        else if (e.Key == System.Windows.Input.Key.Escape)
        {
            navSearchPopup.IsOpen = false;
            navSearchBox.Clear();
            e.Handled = true;
        }
    }

    private void NavSearchList_MouseUp(object sender, System.Windows.Input.MouseButtonEventArgs e)
    {
        if (System.Windows.Controls.ItemsControl.ContainerFromElement(navSearchList, e.OriginalSource as DependencyObject) is System.Windows.Controls.ListBoxItem &&
            navSearchList.SelectedItem is QuickSearchEntry entry)
            CommitNavSearchSelection(entry);
    }

    private void NavSearchList_PreviewKeyDown(object sender, System.Windows.Input.KeyEventArgs e)
    {
        if (e.Key == System.Windows.Input.Key.Enter && navSearchList.SelectedItem is QuickSearchEntry entry)
        {
            CommitNavSearchSelection(entry);
            e.Handled = true;
        }
    }

    private void SetupLiveReloadHandlers()
    {
        if (_isClosed || _liveReloadReady) return;
        _liveReloadTimer = new System.Windows.Threading.DispatcherTimer { Interval = TimeSpan.FromMilliseconds(300) };
        _liveReloadTimer.Tick += async (_, _) =>
        {
            _liveReloadTimer.Stop();
            if (_isClosed || !_liveReloadReady || _viewModel == null || _viewModel.IsLoading || !CanLiveReloadInput()) return;
            try { await _viewModel.ApplyLiveReloadIfRunningAsync(); }
            catch (Exception ex) { _logger?.LogWarning($"實時熱加載失敗：{ex.Message}"); }
        };
        RoutedEventHandler schedule = (_, args) => ScheduleLiveReload(args.OriginalSource as DependencyObject);
        foreach (var ev in new[]
        {
            System.Windows.Controls.Primitives.ToggleButton.CheckedEvent,
            System.Windows.Controls.Primitives.ToggleButton.UncheckedEvent,
            System.Windows.Controls.Primitives.Selector.SelectionChangedEvent,
            System.Windows.Controls.Primitives.RangeBase.ValueChangedEvent,
            System.Windows.Controls.Primitives.TextBoxBase.TextChangedEvent,
            System.Windows.Controls.Primitives.ButtonBase.ClickEvent
        })
        {
            pageHost.AddHandler(ev, schedule, true);
        }
        _liveReloadReady = true;
    }

    private static readonly HashSet<string> LiveReloadIgnoredControlNames = new(StringComparer.Ordinal)
    {
        "customKeysTabRoot", "probePeersButton", "WfeProfilesBox", "WfeProfileNameBox", "SaveWfeProfileButton",
        "RefreshWfeProfilesButton", "ImportWfeProfileButton", "ExportWfeProfileButton", "DeleteWfeProfileButton",
        "AddWfeProfileButton", "SharedGraphicsButton", "FullscreenShortcutButton", "ChatSettingsButton",
        "InputSettingsButton", "CameraSettingsButton", "invHotkeySettingsButton", "skillHotkeySettingsButton",
        "mapRevealCameraButton", "largeValueBox", "wfeSettingsButton", "mapRevealSettingsButton",
        "unitInfoSettingsButton", "tradeSettingsButton", "fullscreenSettingsButton", "memorySettingsButton",
        "platformSettingsButton", "hotkeyOverviewButton", "RefreshHotkeyOverviewButton", "openReplayFolderButton",
        "openReplayManagerButton", "openRpgSavesFromPlatformButton", "refreshDiagButton", "copyAdapterIpButton",
        "allowFirewallButton", "toggleRadminInPageButton", "scanLanRoomsButton", "copyRoomIpButton",
        "addRoomIpToPeerButton", "roomsListView", "refreshWar3MemoryButton", "launcherProfileCombo",
        "launcherProfileNameBox", "saveLauncherProfileButton", "applyLauncherProfileButton", "deleteLauncherProfileButton",
        "war3MemBadgeBorder", "playLatestReplayButton", "pickReplayButton", "navSearchBox", "comboBox1",
        "ReadRuntimeStatusButton", "checkBox1", "checkBox4", "checkBox5", "checkBox7", "checkBox8",
        "checkBox10", "checkBox11", "checkBox6", "platformPlayerNameBox", "platformLocalValuesBox",
        "minimizeToTrayBox", "hideToTrayButton", "LocalisationZhTwButton", "LocalisationZhCnButton",
        "LocalisationEnUsButton", "LocalisationDamageBox", "LocalisationArmourBox", "LocalisationAttackReloadBox",
        "LocalisationSpeedBonusBox", "LocalisationMagicResistBox", "LocalisationVisionBox", "SaveLocalisationButton",
        "jumpProfilesButton", "jumpHotkeysButton", "jumpTooltipsButton", "jumpBarsCooldownsButton",
        "jumpBuffsDamageButton", "jumpRangeInterfaceButton", "presetRecommendedButton", "presetSoloRpgButton", "presetPureButton"
    };

    private void ScheduleLiveReload(DependencyObject? source)
    {
        if (_suppressLiveReload || !_liveReloadReady || _isClosed || _viewModel == null || _viewModel.IsLoading || _liveReloadTimer == null) return;
        if (source is FrameworkElement { TemplatedParent: System.Windows.Controls.ComboBox or System.Windows.Controls.Expander or System.Windows.Controls.Primitives.ScrollBar }) return;
        for (var cur = source; cur != null && !ReferenceEquals(cur, pageHost); cur = GetParentObject(cur))
        {
            if (cur is System.Windows.Controls.Primitives.ScrollBar or System.Windows.Controls.Primitives.Thumb) return;
            if (cur is War3OptionsPanel or AdvancedSettingsPage or MapManager or MapEditorPage or ModsViewer or ChatPage or FontFixPage or ReplayManagerPage or ScreenshotManagerPage or RpgSaveManagerPage) return;
            if (ReferenceEquals(cur, source) && cur is System.Windows.Controls.TabControl or System.Windows.Controls.TabItem) return;
            if (cur is FrameworkElement fe && !string.IsNullOrEmpty(fe.Name) && LiveReloadIgnoredControlNames.Contains(fe.Name)) return;
            if (cur is System.Windows.Controls.Button { Content: string btnText } && (btnText == "?" || btnText.StartsWith("返回", StringComparison.Ordinal) || btnText.StartsWith("前往", StringComparison.Ordinal) || btnText.Contains("共用設定", StringComparison.Ordinal))) return;
        }
        _liveReloadTimer.Stop();
        _liveReloadTimer.Start();
    }

    private static DependencyObject? GetParentObject(DependencyObject child) => child switch
    {
        FrameworkContentElement fce => fce.Parent,
        System.Windows.Media.Visual or System.Windows.Media.Media3D.Visual3D => System.Windows.Media.VisualTreeHelper.GetParent(child),
        _ => LogicalTreeHelper.GetParent(child)
    };

    private bool CanLiveReloadInput()
    {
        if (_chatPage?.IsVisible == true || _fontFixPage?.IsVisible == true || _advancedPage?.IsVisible == true ||
            _mapPage?.IsVisible == true || _modsPage?.IsVisible == true || _replaysPage?.IsVisible == true ||
            _screenshotsPage?.IsVisible == true || _rpgSavesPage?.IsVisible == true) return false;
        if (textBox1.IsKeyboardFocused || launcherProfileNameBox.IsKeyboardFocused) return false;
        if (_cameraPage?.HasInvalidInput == true || _wfePage?.HasInvalidInput == true || _mapRevealPage?.HasInvalidInput == true ||
            _platformPage?.HasInvalidInput == true || _tradePage?.HasInvalidInput == true || _fullscreenPage?.HasInvalidInput == true ||
            _optimizationPage?.HasInvalidInput == true || _hotkeyPage?.HasInvalidInput == true || _memoryPage?.HasInvalidInput == true ||
            _lanAssistantPage?.HasInvalidInput == true) return false;
        return _viewModel?.CanLiveReload() == true;
    }

    internal static LauncherPage WfeErrorPage(Config.WfeSettings? wfe, string wfeError)
    {
        if (wfeError.StartsWith("鏡頭", StringComparison.Ordinal) || wfeError.StartsWith("接管", StringComparison.Ordinal) || wfeError.StartsWith("Camera", StringComparison.Ordinal)) return LauncherPage.Camera;
        if (wfe != null && (Config.WfeCommandBinding.Validate(wfe.CommandBindings) != null || wfeError.Contains("輔助鍵", StringComparison.Ordinal))) return LauncherPage.Hotkeys;
        static bool BadKey(string? k) => k == null || k.Length > 40 || (k.Length != 0 && Config.WfeCommandBinding.Parse(k).Code == 0);
        if (wfe != null && BadKey(wfe.UtilityWindowModeKey)) return LauncherPage.Fullscreen;
        if (wfe != null && (BadKey(wfe.UtilityWideScreenKey) || BadKey(wfe.UtilityMouseLockKey) || BadKey(wfe.UtilityPauseKey))) return LauncherPage.Optimization;
        if (wfe != null && wfeError.StartsWith("工具", StringComparison.Ordinal) && new[] { wfe.UtilityInterfaceKey, wfe.UtilityClearMessagesKey, wfe.UtilityClearChatKey, wfe.UtilityToggleMultiboardKey, wfe.UtilityShowHideMultiboardKey }.All(string.IsNullOrEmpty))
            return !string.IsNullOrEmpty(wfe.UtilityWindowModeKey) && new[] { wfe.UtilityWideScreenKey, wfe.UtilityMouseLockKey, wfe.UtilityPauseKey }.All(string.IsNullOrEmpty) ? LauncherPage.Fullscreen : LauncherPage.Optimization;
        return LauncherPage.Wfe;
    }

    private bool FailValidation(LauncherPage? page, string message, string title)
    {
        if (page.HasValue) ShowPage(page.Value);
        WC3.SharedUI.AppDialog.Show(this, message, title, MessageBoxButton.OK, MessageBoxImage.Warning);
        return false;
    }

    private bool ValidateOptimizationInput()
    {
        if (_cameraPage?.HasInvalidInput == true) return FailValidation(LauncherPage.Camera, "請填入有效的鏡頭數值。", "鏡頭設定");

        string? wfeError = _wfePage?.HasInvalidInput == true ? "請填入有效的遊戲輔助數值。" : _viewModel?.Wfe.ValidationError;
        if (wfeError == null && !string.IsNullOrWhiteSpace(_viewModel?.ReloadSettingsKey))
        {
            string trimmedReload = _viewModel.ReloadSettingsKey.Trim();
            var rk = Config.WfeCommandBinding.Parse(trimmedReload);
            if (trimmedReload.Length > 40 || rk.Code <= 0 || rk.Code > 255 || rk.Code is 0x10 or 0x11 or 0x12 or 1 or 2 or 4 or 5 or 6)
                wfeError = "重載設定快捷鍵無效，請使用有效的鍵盤按鍵或組合鍵。";
        }
        if (wfeError != null)
            return FailValidation(_wfePage?.HasInvalidInput == true ? LauncherPage.Wfe : WfeErrorPage(_viewModel?.Wfe, wfeError), wfeError, "遊戲輔助設定");

        foreach (var (panel, target, featureError) in new[]
        {
            (_mapRevealPage, LauncherPage.MapReveal, _viewModel?.MapReveal.ValidationError ??
                _viewModel?.MapReveal.HotkeyConflict(_viewModel.MapHackEnabled, _viewModel.InvEnabled, _viewModel.Hotkeys, _viewModel.FullScreenSwitcherEnabled, _viewModel.Fullscreen)),
            (_platformPage, LauncherPage.Platform, _viewModel?.PlatformSimulation.ValidationError),
            (_tradePage, LauncherPage.Trade, _viewModel?.TradeDisplay.ValidationError),
            (_fullscreenPage, LauncherPage.Fullscreen, _viewModel?.Fullscreen.ValidationError ??
                _viewModel?.Fullscreen.HotkeyConflict(_viewModel.FullScreenSwitcherEnabled, _viewModel.InvEnabled, _viewModel.Hotkeys))
        })
        {
            string? problem = panel?.HasInvalidInput == true ? "請填入有效的整數，再保存設定。" : featureError;
            if (problem != null) return FailValidation(problem.StartsWith("鏡頭", StringComparison.Ordinal) ? LauncherPage.Camera : target, problem, "遊戲功能設定");
        }

        string? helperError = _viewModel?.Common.Settings.ValidationError ?? (_optimizationPage?.HasInvalidInput == true ? "FPS 上限需為 0 或 20–1000 的整數，並請確認刷新率與視窗數值有效。" : _viewModel?.WarcraftHelper.ValidationError);
        string? hotkeyError = _hotkeyPage?.HasInvalidInput == true ? "智能施法步驟延遲需為 0–100 的整數。" : _viewModel?.Hotkeys.ValidationError;
        if (helperError == null && hotkeyError != null) return FailValidation(LauncherPage.Hotkeys, hotkeyError, "按鍵設定");
        if (helperError == null && _viewModel?.UnitInfo.ValidationError is string unitInfoError) return FailValidation(LauncherPage.UnitInfo, unitInfoError, "顯示資源設定");
        if (helperError != null) return FailValidation(LauncherPage.Optimization, helperError, "遊戲優化設定");

        string? lanError = _lanAssistantPage?.HasInvalidInput == true
            ? (_lanAssistantPage.ValidationError ?? "請輸入有效的直連房主 IPv4 位址。")
            : (_viewModel != null ? ConfigValidator.ValidateLanPeerIps(ConfigValidator.NormalizeLanPeerIpsText(_viewModel.LanPeerIpsText)) : null);
        if (lanError != null) return FailValidation(LauncherPage.LanAssistant, lanError, "聯機助手設定");

        string? memError = _memoryPage?.HasInvalidInput == true ? "控制面板刷新間隔需為 5–3600 秒的整數。" : _viewModel?.StormBreaker.ValidationError;
        if (memError != null) return FailValidation(LauncherPage.Memory, memError, "記憶體優化設定");

        if (_viewModel != null)
        {
            try
            {
                var draft = _viewModel.InputDraft();
                string? conflict = SharedHotkeyOwnership.Conflict(draft) ?? SharedHotkeyOwnership.FontRepairConflict(draft, _viewModel.BasePath);
                if (conflict != null) return FailValidation(null, conflict, "快捷鍵衝突");
            }
            catch (System.IO.InvalidDataException ex) { return FailValidation(null, ex.Message, "快捷鍵設定"); }
        }
        return true;
    }

    private void LaunchMapFromManager(string mapPath)
    {
        if (_viewModel == null || string.IsNullOrWhiteSpace(mapPath) || !ValidateOptimizationInput()) return;
        if (!ConfirmAdvancedUnsavedBeforeLaunch("「進階設定」頁面有尚未保存的修改。是否在啟動地圖前先保存進階設定？")) return;
        bool isPlayableMap = MapUserProfileStore.IsPlayableMapExtension(mapPath);
        var presetOverride = isPlayableMap ? MapUserProfileStore.GetLaunchPreset(mapPath) : null;
        var bindingOverride = isPlayableMap ? MapUserProfileStore.GetLaunchBinding(mapPath) : null;
        UiTask.Run(() => _viewModel.StartGameAsync(mapPath, presetOverride, bindingOverride), "啟動地圖");
    }

    private static void VerifyOffscreenWindow(Window w)
    {
        w.WindowStartupLocation = WindowStartupLocation.Manual;
        w.Left = -10000;
        w.Top = -10000;
        w.ShowInTaskbar = false;
        w.Show();
        w.UpdateLayout();
        w.Close();
    }

    internal async System.Threading.Tasks.Task VerifyAllUiComponentsAsync()
    {
        await (_initializationTask ??= InitializeAsync());
        UpdateLayout();

        foreach (LauncherPage page in Enum.GetValues<LauncherPage>())
        {
            ShowPage(page);
            UpdateLayout();
            if (page == LauncherPage.Advanced && _advancedPage != null) { await _advancedPage.LoadSettingsAsync(); UpdateLayout(); }
            if (page == LauncherPage.Hotkeys && _hotkeyPage != null)
            {
                for (int tab = 0; tab < 4; tab++) { _hotkeyPage.OpenTab(tab); UpdateLayout(); }
            }
        }

        using (var tray = new SystemTrayIcon(this, Title))
        {
            tray.RebuildMenu();
            if (tray.Menu != null)
            {
                tray.Menu.Measure(new Size(300, 300));
                tray.Menu.Arrange(new Rect(0, 0, 300, 300));
                tray.Menu.UpdateLayout();
            }
        }

        if (_viewModel != null)
        {
            string tempConfig = System.IO.Path.Combine(System.IO.Path.GetTempPath(), $"wc3-verify-cfg-{Guid.NewGuid():N}.json");
            string tempDiag = System.IO.Path.Combine(System.IO.Path.GetTempPath(), $"wc3-verify-diag-{Guid.NewGuid():N}.zip");
            try
            {
                await _viewModel.ExportConfigToFileAsync(tempConfig);
                await _viewModel.ImportConfigFromFileAsync(tempConfig);
                await _viewModel.ExportDiagnosticBundleAsync(tempDiag);
            }
            finally
            {
                try { if (System.IO.File.Exists(tempConfig)) System.IO.File.Delete(tempConfig); } catch { }
                try { if (System.IO.File.Exists(tempDiag)) System.IO.File.Delete(tempDiag); } catch { }
            }

            if (System.IO.File.Exists(SodaFatRuntime.ResolveEverConfigPath(_viewModel.BasePath)) &&
                System.IO.File.Exists(SodaFatRuntime.ResolvePluginConfigPath(_viewModel.BasePath)))
            {
                _viewModel.ApplyScenarioPreset(FeatureScenarioPreset.Recommended);
                _viewModel.ApplyScenarioPreset(FeatureScenarioPreset.SoloFull);
                _viewModel.ApplyScenarioPreset(FeatureScenarioPreset.PureCompatible);
                _advancedPage?.TrySave();
                await _viewModel.SaveSharedSettingsAsync();
                await _viewModel.RestoreConfigAsync();
                if (!ValidateOptimizationInput()) throw new InvalidOperationException("預設設定驗證未通過。");
            }
        }

        foreach (var q in new[] { "FPS", "改鍵", "開圖", "鏡頭", "地圖", "錄像", "存檔", "Radmin", "截圖", "房間雷達", "環境自檢", "APM" })
        {
            if (SearchNavigationTargets(q).Length == 0) throw new InvalidOperationException($"快速導覽搜尋失敗：{q}");
        }

        string tempMapDir = System.IO.Path.Combine(System.IO.Path.GetTempPath(), $"wc3-verify-map-{Guid.NewGuid():N}");
        System.IO.Directory.CreateDirectory(tempMapDir);
        string tempMapPath = System.IO.Path.Combine(tempMapDir, "VerifyTest.w3x");
        try
        {
            byte[] w3iBytes = W3iMapInfo.CreateMinimal("驗證測試地圖", "SodaFat", "E2E Map Test", "1-4", 2);
            const string baseJass = "globals\ninteger udg_Test = 1\nendglobals\nfunction main takes nothing returns nothing\nset udg_Test = 2\nendfunction\n";
            using (var fs = System.IO.File.Create(tempMapPath))
            {
                MapMpqArchive.Create(fs,
                [
                    new MpqFileSpec("war3map.w3i", w3iBytes),
                    new MpqFileSpec("war3map.j", System.Text.Encoding.UTF8.GetBytes(baseJass)),
                    new MpqFileSpec("(listfile)", System.Text.Encoding.UTF8.GetBytes("war3map.w3i\r\nwar3map.j\r\n"))
                ]);
            }

            string injectedJass = MapScriptTools.Inject(baseJass, "integer udg_Injected = 99", "function InjectedFunc takes nothing returns nothing\nendfunction", "set udg_Injected = 100");
            using (var archiveEditor = new MapArchiveEditor(tempMapPath) { ReadOnly = false })
            {
                archiveEditor.WriteEntry("war3map.j", System.Text.Encoding.UTF8.GetBytes(injectedJass));
                if (!archiveEditor.HasBackup) throw new InvalidOperationException("地圖編輯器 .sebak 備份建立驗證失敗。");
            }
            MapArchiveEditor.RestoreSebakFile(tempMapPath);

            using (var editorPage = new MapEditorPage())
            {
                pageHost.Children.Add(editorPage);
                UpdateLayout();
                await editorPage.OpenArchiveAsync(tempMapPath);
                UpdateLayout();
                pageHost.Children.Remove(editorPage);
            }
        }
        finally
        {
            try { if (System.IO.Directory.Exists(tempMapDir)) System.IO.Directory.Delete(tempMapDir, recursive: true); } catch { }
        }

        VerifyOffscreenWindow(new FeatureInfoWindow("遊戲輔助"));
        VerifyOffscreenWindow(new HiddenHeroCodeWindow(new MapInfoViewModel(), [new HiddenHeroCodeViewModel { Password = "-test", TriggerVariable = "udg_Hero" }]));
        VerifyOffscreenWindow(WC3.SharedUI.ConfirmationDialog.CreateMessage("UI 驗證", "測試對話框與捲軸模板", MessageBoxButton.YesNoCancel));

        ShowPage(LauncherPage.Settings);
        UpdateLayout();
        if (_logger is FileLogger fileLogger && fileLogger.ErrorCount > 0)
            throw new InvalidOperationException($"UI 驗證期間記錄到 {fileLogger.ErrorCount} 筆錯誤日誌。");
    }
}
