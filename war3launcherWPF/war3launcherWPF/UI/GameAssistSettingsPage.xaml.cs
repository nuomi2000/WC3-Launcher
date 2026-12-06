using System.IO;
using System.Windows;
using System.Windows.Controls;
using war3launcherWPF.Config;
using war3launcherWPF.Services;
using war3launcherWPF.ViewModels;

namespace war3launcherWPF;

public partial class WfeSettingsPage : UserControl
{
    public event Action? BackRequested;
    public event Action? CommonRequested;
    public event Action? ChatRequested;
    public event Action? InputRequested;
    public event Action? CameraRequested;
    public event Action? FullscreenRequested;

    internal Func<bool>? AdditionalInvalidInput { get; set; }
    internal Func<Task<string>>? RuntimeStatusReader { get; set; }
    internal Func<string, bool>? ConfirmProfileDeletion { get; set; }
    internal Func<string?>? SelectProfileImport { get; set; }
    internal Func<string?>? SelectProfileExport { get; set; }

    private WfeProfileStore? _profiles;
    private WfeLocalisationLabels _localisationLabels = WfeLocalisationStore.Preset("zh-TW");

    public bool HasInvalidInput => CatalogUiHelpers.HasValidationError(this) || AdditionalInvalidInput?.Invoke() == true;

    public WfeSettingsPage()
    {
        InitializeComponent();
        DataContextChanged += (_, _) =>
        {
            if (DataContext is MainViewModel current) current.WfeExportProfileId = "";
            InitializeProfiles();
        };
        Loaded += (_, _) => { if (_profiles == null) InitializeProfiles(); };
    }

    private void Input_Click(object sender, RoutedEventArgs e) => InputRequested?.Invoke();
    private void Camera_Click(object sender, RoutedEventArgs e) => CameraRequested?.Invoke();
    private void Chat_Click(object sender, RoutedEventArgs e) => ChatRequested?.Invoke();
    private void Common_Click(object sender, RoutedEventArgs e) => CommonRequested?.Invoke();
    private void Fullscreen_Click(object sender, RoutedEventArgs e) => FullscreenRequested?.Invoke();
    private void Back_Click(object sender, RoutedEventArgs e) => BackRequested?.Invoke();
    private void RefreshProfiles_Click(object sender, RoutedEventArgs e) => RefreshProfiles();

    private async void RuntimeStatus_Click(object sender, RoutedEventArgs e)
    {
        if (sender is not Button button) return;
        button.IsEnabled = false;
        try
        {
            RuntimeStatusText.Text = "正在讀取本場狀態…";
            RuntimeStatusText.Text = RuntimeStatusReader != null
                ? await RuntimeStatusReader()
                : DataContext is MainViewModel model
                    ? await Task.Run(() => GameWindowStatus.Read(model.BasePath))
                    : "請先載入遊戲設定。";
        }
        catch (Exception error) { RuntimeStatusText.Text = "無法讀取本場狀態：" + error.Message; }
        finally { button.IsEnabled = true; }
    }

    private void JumpSection_Click(object sender, RoutedEventArgs e)
    {
        if (sender is Button { Tag: string target } && !string.IsNullOrWhiteSpace(target))
            JumpToSection(target);
    }

    public bool JumpToSection(string controlName)
    {
        if (FindName(controlName) is not FrameworkElement target || contentScroll?.Content is not System.Windows.Media.Visual root)
            return false;
        contentScroll.UpdateLayout();
        try
        {
            double y = target.TransformToAncestor(root).Transform(new Point(0, 0)).Y;
            contentScroll.ScrollToVerticalOffset(Math.Max(0, y - 24));
        }
        catch { target.BringIntoView(); }
        return true;
    }

    internal void RefreshExternalState()
    {
        RefreshProfiles();
        LoadLocalisationFromDisk();
    }

    private static bool ProfileError(Exception ex) =>
        ex is IOException or InvalidDataException or UnauthorizedAccessException or ArgumentException;

    private void RunProfileAction(Action action)
    {
        try { action(); }
        catch (Exception ex) when (ProfileError(ex)) { WfeProfilesStatus.Text = ex.Message; }
    }

    private void InitializeProfiles()
    {
        _profiles = null;
        WfeProfilesBox.ItemsSource = null;
        RunProfileAction(() =>
        {
            if (DataContext is MainViewModel model) _profiles = new WfeProfileStore(model.BasePath);
        });
        CatalogUiHelpers.SetEnabledAll(_profiles != null, AddWfeProfileButton, RefreshWfeProfilesButton, ImportWfeProfileButton);
        RefreshProfiles();
        LoadLocalisationFromDisk();
    }

    private void LoadLocalisationFromDisk()
    {
        _localisationLabels = WfeLocalisationStore.Load((DataContext as MainViewModel)?.BasePath);
        ApplyLocalisationToControls(_localisationLabels);
        if (LocalisationStatusText != null)
            LocalisationStatusText.Text = "已載入提示標籤設定；修改後按「套用提示語言與標籤」或點選語言預設即可儲存並即時更新。";
    }

    private void ApplyLocalisationToControls(WfeLocalisationLabels labels)
    {
        if (LocalisationDamageBox == null) return;
        LocalisationDamageBox.Text = labels.Damage;
        LocalisationArmourBox.Text = labels.Armour;
        LocalisationAttackReloadBox.Text = labels.AttackReload;
        LocalisationSpeedBonusBox.Text = labels.SpeedBonus;
        LocalisationMagicResistBox.Text = labels.MagicResist;
        LocalisationVisionBox.Text = labels.Vision;
    }

    private WfeLocalisationLabels ReadLocalisationFromControls()
    {
        var copy = _localisationLabels.Copy();
        copy.Damage = LocalisationDamageBox.Text;
        copy.Armour = LocalisationArmourBox.Text;
        copy.AttackReload = LocalisationAttackReloadBox.Text;
        copy.SpeedBonus = LocalisationSpeedBonusBox.Text;
        copy.MagicResist = LocalisationMagicResistBox.Text;
        copy.Vision = LocalisationVisionBox.Text;
        return copy;
    }

    private async void LocalisationPreset_Click(object sender, RoutedEventArgs e)
    {
        var btn = sender as Button;
        _localisationLabels = WfeLocalisationStore.Preset(btn?.Tag as string ?? "zh-TW");
        ApplyLocalisationToControls(_localisationLabels);
        if (DataContext is MainViewModel model && !string.IsNullOrWhiteSpace(model.BasePath) && Directory.Exists(model.BasePath))
            await SaveAndReloadLocalisationAsync(model, $"已套用「{btn?.Content}」預設並寫入 Mods\\Localisation.ini。");
        else
            LocalisationStatusText.Text = $"已載入「{btn?.Content}」預設。";
    }

    private async void SaveLocalisation_Click(object sender, RoutedEventArgs e)
    {
        var candidate = ReadLocalisationFromControls();
        if (WfeLocalisationStore.Validate(candidate) is string error) { LocalisationStatusText.Text = error; return; }
        _localisationLabels = candidate;
        if (DataContext is not MainViewModel model || string.IsNullOrWhiteSpace(model.BasePath))
        {
            LocalisationStatusText.Text = "提示標籤已驗證通過。";
            return;
        }
        await SaveAndReloadLocalisationAsync(model, "已儲存提示標籤至 Mods\\Localisation.ini。");
    }

    private async Task SaveAndReloadLocalisationAsync(MainViewModel model, string successPrefix)
    {
        try
        {
            WfeLocalisationStore.Save(model.BasePath, _localisationLabels);
            bool running = await Task.Run(() => RuntimeSettingsReload.HasRunningGame(model.BasePath));
            LocalisationStatusText.Text = running
                ? $"{successPrefix}{(await RuntimeSettingsReload.ApplyAsync(model.BasePath)).Message}"
                : successPrefix;
        }
        catch (Exception ex) { LocalisationStatusText.Text = "無法儲存提示標籤：" + ex.Message; }
    }

    private void UpdateActiveProfileBadge(IReadOnlyList<WfeProfileStore.Entry>? entries = null)
    {
        if (WfeActiveProfileText == null) return;
        if (_profiles == null) { WfeActiveProfileText.Text = "目前套用：未載入目錄"; return; }
        string? activeId = null;
        try { activeId = _profiles.SelectedId(); } catch { }
        var list = entries;
        if (list == null) { try { list = _profiles.Scan().Entries; } catch { } }
        var activeEntry = !string.IsNullOrWhiteSpace(activeId) ? list?.FirstOrDefault(p => p.Id == activeId) : null;
        WfeActiveProfileText.Text = activeEntry != null ? $"目前套用：{activeEntry.Name}" : "目前套用：未指定設定檔";
    }

    private void RefreshProfiles(string? preferred = null)
    {
        WfeProfilesBox.ItemsSource = null;
        if (_profiles == null) { UpdateActiveProfileBadge(); return; }
        try
        {
            var catalogue = _profiles.Scan();
            WfeProfilesBox.ItemsSource = catalogue.Entries;
            var id = preferred ?? _profiles.SelectedId();
            WfeProfilesBox.SelectedItem = catalogue.Entries.FirstOrDefault(p => p.Id == id);
            UpdateActiveProfileBadge(catalogue.Entries);
            WfeProfilesStatus.Text = catalogue.Warnings.Count > 0
                ? $"{catalogue.Warnings.Count} 個設定檔無法讀取，原檔已保留。" + Environment.NewLine + string.Join(Environment.NewLine, catalogue.Warnings)
                : catalogue.Entries.Count == 0
                    ? "尚無設定檔，可將目前選項另存新檔。"
                    : "已讀取設定檔；尚未變更目前選項。";
        }
        catch (Exception ex) when (ProfileError(ex)) { WfeProfilesStatus.Text = ex.Message; UpdateActiveProfileBadge(); }
    }

    private bool ValidProfileInput(MainViewModel model)
    {
        if (HasInvalidInput || model.Wfe.ValidationError != null)
        {
            WfeProfilesStatus.Text = model.Wfe.ValidationError ?? "請先修正標示錯誤的設定。";
            return false;
        }
        return true;
    }

    private void ProfileSelection_Changed(object sender, SelectionChangedEventArgs e)
    {
        if (LoadWfeProfileButton == null) return;
        bool selected = _profiles != null && WfeProfilesBox.SelectedItem is WfeProfileStore.Entry;
        if (DataContext is MainViewModel model)
            model.WfeExportProfileId = selected ? ((WfeProfileStore.Entry)WfeProfilesBox.SelectedItem).Id : "";
        CatalogUiHelpers.SetEnabledAll(selected, LoadWfeProfileButton, SaveWfeProfileButton, DeleteWfeProfileButton);
    }

    private void ImportProfile_Click(object sender, RoutedEventArgs e)
    {
        if (_profiles == null) return;
        string? path = SelectProfileImport != null
            ? SelectProfileImport()
            : CatalogUiHelpers.PromptOpenFile(Window.GetWindow(this), "匯入舊版遊戲輔助設定檔", "INI 設定檔 (*.ini)|*.ini");
        if (path == null) return;
        RunProfileAction(() =>
        {
            var settings = WfeLegacyImport.ReadProfile(path);
            string name = string.IsNullOrWhiteSpace(WfeProfileNameBox.Text) ? Path.GetFileNameWithoutExtension(path) : WfeProfileNameBox.Text;
            var added = _profiles.Add(name, settings);
            RefreshProfiles(added.Id);
            WfeProfileNameBox.Clear();
            WfeProfilesStatus.Text = $"已匯入「{added.Name}」，原始 INI 與目前選項保持不變；選取後可套用。";
        });
    }

    private void ExportProfile_Click(object sender, RoutedEventArgs e)
    {
        if (DataContext is not MainViewModel model || !ValidProfileInput(model)) return;
        string? path = SelectProfileExport != null
            ? SelectProfileExport()
            : CatalogUiHelpers.PromptSaveFile(Window.GetWindow(this), "匯出遊戲輔助設定檔 (INI)", "INI 設定檔 (*.ini)|*.ini", "WFEConfig.ini");
        if (!string.IsNullOrWhiteSpace(path)) ExportProfileToIni(path);
    }

    public bool ExportProfileToIni(string destinationPath)
    {
        if (string.IsNullOrWhiteSpace(destinationPath) || DataContext is not MainViewModel model || !ValidProfileInput(model))
            return false;
        try
        {
            byte[] bytes = WfeLegacyImport.CreateProfile(model.Wfe);
            string fullPath = Path.GetFullPath(destinationPath);
            SafeArchiveIo.AtomicWriteBytes(fullPath, bytes);
            WfeProfilesStatus.Text = $"已匯出目前遊戲輔助設定至「{Path.GetFileName(fullPath)}」。";
            return true;
        }
        catch (Exception ex) when (ProfileError(ex)) { WfeProfilesStatus.Text = ex.Message; return false; }
    }

    private void AddProfile_Click(object sender, RoutedEventArgs e)
    {
        if (_profiles == null || DataContext is not MainViewModel model || !ValidProfileInput(model)) return;
        RunProfileAction(() =>
        {
            var entry = _profiles.Add(WfeProfileNameBox.Text, model.Wfe);
            RefreshProfiles(entry.Id);
            WfeProfileNameBox.Clear();
            WfeProfilesStatus.Text = $"已建立「{entry.Name}」，目前選項與總開關保持不變。";
        });
    }

    private void LoadProfile_Click(object sender, RoutedEventArgs e)
    {
        if (_profiles == null || DataContext is not MainViewModel model || WfeProfilesBox.SelectedItem is not WfeProfileStore.Entry entry || !ValidProfileInput(model)) return;
        RunProfileAction(() =>
        {
            var selected = _profiles.Select(entry);
            model.Wfe = selected.Settings.Copy();
            UpdateActiveProfileBadge();
            WfeProfilesStatus.Text = $"已套用「{selected.Name}」；請保存設定，已啟用功能的內部設定保存後即時更新。";
        });
    }

    private void SaveProfile_Click(object sender, RoutedEventArgs e)
    {
        if (_profiles == null || DataContext is not MainViewModel model || WfeProfilesBox.SelectedItem is not WfeProfileStore.Entry entry || !ValidProfileInput(model)) return;
        RunProfileAction(() =>
        {
            var saved = _profiles.Save(entry, model.Wfe);
            RefreshProfiles(saved.Id);
            WfeProfilesStatus.Text = $"已更新「{saved.Name}」；目前啟動器設定仍由底部保存按鈕保存。";
        });
    }

    private void DeleteProfile_Click(object sender, RoutedEventArgs e)
    {
        if (_profiles == null || WfeProfilesBox.SelectedItem is not WfeProfileStore.Entry entry) return;
        bool confirmed = ConfirmProfileDeletion?.Invoke(entry.Name)
            ?? WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), $"確定刪除設定檔「{entry.Name}」？目前頁面的設定不會被刪除。",
                "刪除設定檔", MessageBoxButton.YesNo, MessageBoxImage.Question) == MessageBoxResult.Yes;
        if (!confirmed) return;
        RunProfileAction(() =>
        {
            _profiles.Delete(entry);
            RefreshProfiles();
            WfeProfilesStatus.Text = $"已刪除「{entry.Name}」，目前選項保持不變。";
        });
    }

    private void Legacy_Click(object sender, RoutedEventArgs e)
    {
        if (DataContext is not MainViewModel model) return;
        try
        {
            var previous = WfeLegacyImport.Read(model.BasePath) ?? new WfeSettings();
            model.Wfe = WfeLegacyImport.ApplyEnabledStates(model.Wfe, previous);
        }
        catch (Exception ex) when (ProfileError(ex))
        {
            WC3.SharedUI.AppDialog.Show(Window.GetWindow(this), "舊版輔助設定無法讀取，現有設定已保留：" + ex.Message,
                "套用舊版啟用狀態", MessageBoxButton.OK, MessageBoxImage.Warning);
        }
    }

    private async void RefreshGraphics_Click(object sender, RoutedEventArgs e)
    {
        if (DataContext is not MainViewModel model || sender is not Button button) return;
        if (HasInvalidInput || model.Wfe.ValidationError != null)
        {
            GraphicsRefreshStatus.Text = model.Wfe.ValidationError ?? "請先修正標示錯誤的設定。";
            return;
        }
        button.IsEnabled = false;
        GraphicsRefreshStatus.Text = "正在保存並發送刷新要求…";
        try
        {
            var result = await model.RefreshWfeGraphicsAsync();
            GraphicsRefreshStatus.Text = $"已送出 {result.Accepted} 個遊戲視窗，將在下一幀套用。" + (result.Failed > 0 ? $"另有 {result.Failed} 個視窗未接受要求。" : "");
        }
        catch (Exception ex) { GraphicsRefreshStatus.Text = ex.Message; }
        finally { button.IsEnabled = true; }
    }

    private void Defaults_Click(object sender, RoutedEventArgs e)
    {
        if (DataContext is not MainViewModel model) return;
        var p = model.Wfe;
        model.Wfe = new WfeSettings
        {
            Graphics = p.Graphics, FpsDisplay = p.FpsDisplay, FpsInLobby = p.FpsInLobby, FrameBufferUnlocked = p.FrameBufferUnlocked,
            AdvancedFps = p.AdvancedFps, DirectX9 = p.DirectX9, VSync = p.VSync, GraphicsAutoUpdate = p.GraphicsAutoUpdate,
            GraphicsFpsLimit = p.GraphicsFpsLimit, GraphicsRefreshRate = p.GraphicsRefreshRate, RemoveMapSizeLimit = p.RemoveMapSizeLimit,
            MouseLock = p.MouseLock, DisablePause = p.DisablePause, UtilityWideScreenKey = p.UtilityWideScreenKey,
            UtilityMouseLockKey = p.UtilityMouseLockKey, UtilityPauseKey = p.UtilityPauseKey, UtilityWindowModeKey = p.UtilityWindowModeKey,
            CameraModifiable = p.CameraModifiable, CameraDefaultDistance = p.CameraDefaultDistance, CameraDefaultHeight = p.CameraDefaultHeight,
            CameraDefaultIncline = p.CameraDefaultIncline, CameraDefaultRotation = p.CameraDefaultRotation, CameraDistanceStep = p.CameraDistanceStep,
            CameraHeightStep = p.CameraHeightStep, CameraInclineStep = p.CameraInclineStep, CameraRotationStep = p.CameraRotationStep,
            CameraFarZ = p.CameraFarZ, CameraFogZ = p.CameraFogZ, CameraDistanceMin = p.CameraDistanceMin, CameraDistanceMax = p.CameraDistanceMax,
            CameraHeightMin = p.CameraHeightMin, CameraHeightMax = p.CameraHeightMax, CameraOverrideKey = p.CameraOverrideKey,
            CameraRestoreKey = p.CameraRestoreKey, CameraDistanceKey = p.CameraDistanceKey, CameraHeightKey = p.CameraHeightKey,
            CameraInclineKey = p.CameraInclineKey, CameraRotationKey = p.CameraRotationKey,
            CommandBindings = p.CommandBindings.Select(b => b.Copy()).ToArray(), HotkeysHeroesOnly = p.HotkeysHeroesOnly,
            EnforceHotkeys = p.EnforceHotkeys, SelfCastKey = p.SelfCastKey, AutocastToggleKey = p.AutocastToggleKey,
            HeroHotkeys = false, QuickChat = p.QuickChat, QuickChatSendToAll = p.QuickChatSendToAll,
            QuickChatBindings = new(p.QuickChatBindings.Select(b => b.Copy()))
        };
        model.ReloadSettingsKey = string.Empty;
    }
}
