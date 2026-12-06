using Microsoft.Win32;
using System.ComponentModel;
using System.Diagnostics;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using static war3apienvWPF.ManifestFileMigrator;

namespace war3apienvWPF;

public partial class MainWindow : Window
{
    private const string War3Executable = "War3.exe", ThemesConfigPath = "resource/themes.json";
    private const int TotalInstallSteps = 5;

    private readonly CancellationTokenSource _cancellationTokenSource = new();
    private bool _isOperationInProgress, _isLaunchingLauncher, _themesReady, _isClosed;
    private YdweSlimResult? _ydweSlimResult;
    private Task? _initializationTask;
    private string? _selectedWarcraftPath;

    public string? SelectedWarcraftPath => _selectedWarcraftPath;
    public MainWindow() => InitializeComponent();

    private async Task InitializeAsync()
    {
        try
        {
            TryDetectWarcraftDirectory();
            await LoadThemesAsync();
            if (!_isClosed) UpdateProgress(0, _themesReady ? "準備就緒 · 請選擇安裝或備份" : "主題載入失敗，請確認 resource/themes.json");
        }
        catch (OperationCanceledException) when (_isClosed) { }
        catch (Exception ex) { ShowError($"初始化失敗: {ex.Message}"); }
        finally { if (!_isClosed) SetButtonsEnabled(true); }
    }

    private static bool TryResolveValidGameDir(string candidate, out string fullPath)
    {
        PathGuard.RejectLinkedAncestors(fullPath = PathGuard.Full(candidate));
        string exe = Path.Combine(fullPath, War3Executable);
        return File.Exists(exe) && !IsReparsePointEntry(exe);
    }

    private void TryDetectWarcraftDirectory()
    {
        try
        {
            using var key = Registry.CurrentUser.OpenSubKey(@"Software\Blizzard Entertainment\Warcraft III");
            if (key?.GetValue("InstallPath") is string c && !string.IsNullOrWhiteSpace(c) && TryResolveValidGameDir(c, out string full))
                SetSelectedWarcraftPath(full);
        }
        catch { }
    }

    internal void SetSelectedWarcraftPath(string path)
    {
        _selectedWarcraftPath = path;
        if (targetPathBox != null) targetPathBox.ToolTip = targetPathBox.Text = path;
        UpdateEnvironmentInspection();
    }

    public static string InspectGameEnvironment(string? path)
    {
        if (string.IsNullOrWhiteSpace(path))
            return "環境預檢：尚未選擇魔獸爭霸目錄（將自動檢測 Game.dll 版本、4GB 記憶體 LAA 與 API 安裝狀態）";
        if (!Directory.Exists(path))
            return "環境預檢：指定目錄尚不存在（請瀏覽選取含 War3.exe 的魔獸目錄）";

        string P(string rel) => Path.Combine(path, rel);
        string dll = File.Exists(P("Game.dll")) ? P("Game.dll") : P("game.dll"), ver = "Game.dll：未偵測到";
        if (File.Exists(dll))
            try
            {
                var i = FileVersionInfo.GetVersionInfo(dll);
                string raw = !string.IsNullOrWhiteSpace(i.FileVersion) ? i.FileVersion.Replace(", ", ".").Trim()
                    : $"{i.FileMajorPart}.{i.FileMinorPart}.{i.FileBuildPart}.{i.FilePrivatePart}";
                ver = i is { FileMajorPart: 1, FileMinorPart: 27, FileBuildPart: 0 } ? $"版本：1.27a ({raw})" : $"版本：{raw}";
            }
            catch { ver = "Game.dll：已存在"; }

        string laa = LargeAddressAwareService.TryCheckEnabled(path) switch
        {
            true => "4GB 記憶體 (LAA)：已啟用",
            false => "4GB 記憶體 (LAA)：未啟用（安裝時自動開啟）",
            null => "4GB 記憶體 (LAA)：待檢測"
        };
        bool hasLoader = File.Exists(P("SodaFat.mix")), hasLauncher = File.Exists(P("魔獸啟動器.exe"));
        string api = hasLoader && hasLauncher ? "API 環境：已安裝" : hasLoader || hasLauncher ? "API 環境：部分存在" : "API 環境：尚未安裝";
        string mode = hasLoader || hasLauncher
            ? (File.Exists(P("config.json")) ? "模式：覆蓋升級（保留既有設定與存檔）" : "模式：覆蓋升級（保留既有存檔）")
            : "模式：全新安裝";
        int backups = 0;
        if (Directory.Exists(P("Backups"))) try { backups = Directory.EnumerateDirectories(P("Backups")).Count(); } catch { }

        string disk = FormatDiskFreeSpaceSegment(TryGetAvailableFreeSpace(path));
        string[] parts = [ver, laa, api, mode, backups > 0 ? $"備份點：{backups} 個" : "備份點：無", .. disk.Length > 0 ? new[] { disk } : []];
        return "環境預檢：" + string.Join(" ｜ ", parts);
    }

    public static long? TryGetAvailableFreeSpace(string? path)
    {
        if (string.IsNullOrWhiteSpace(path)) return null;
        try
        {
            string? root = Path.GetPathRoot(Path.GetFullPath(path));
            return !string.IsNullOrWhiteSpace(root) && !root.StartsWith(@"\\", StringComparison.Ordinal) && new DriveInfo(root) is { IsReady: true } d
                ? d.AvailableFreeSpace : null;
        }
        catch { return null; }
    }

    public static string FormatDiskFreeSpaceSegment(long? freeBytes, long minRecommendedBytes = 350L * 1024 * 1024)
    {
        if (!freeBytes.HasValue || freeBytes.Value < 0) return string.Empty;
        double mb = freeBytes.Value / (1024.0 * 1024.0);
        string sizeStr = mb >= 1024.0 ? $"{mb / 1024.0:0.0} GB" : $"{mb:0} MB";
        return freeBytes.Value < minRecommendedBytes ? $"可用空間：{sizeStr}（⚠ 建議至少 350 MB）" : $"可用空間：{sizeStr}";
    }

    private void UpdateEnvironmentInspection()
    {
        if (envStatusText != null) envStatusText.Text = InspectGameEnvironment(_selectedWarcraftPath);
        bool hasDir = !_isOperationInProgress && !string.IsNullOrWhiteSpace(_selectedWarcraftPath) && Directory.Exists(_selectedWarcraftPath);
        if (openGameFolderButton != null) openGameFolderButton.IsEnabled = hasDir;
        if (launchLauncherButton != null)
            launchLauncherButton.IsEnabled = hasDir && !_isLaunchingLauncher && File.Exists(Path.Combine(_selectedWarcraftPath!, "魔獸啟動器.exe"));
    }

    private string ResolveSelectedGameDirectory()
    {
        string fullDir = PathGuard.Full(_selectedWarcraftPath!);
        PathGuard.RejectLinkedAncestors(fullDir);
        return fullDir;
    }

    private void OpenGameFolder_Click(object sender, RoutedEventArgs e)
    {
        if (_isOperationInProgress || string.IsNullOrWhiteSpace(_selectedWarcraftPath) || !Directory.Exists(_selectedWarcraftPath)) return;
        try
        {
            string explorer = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.Windows), "explorer.exe");
            using var _ = Process.Start(new ProcessStartInfo(explorer) { ArgumentList = { ResolveSelectedGameDirectory() }, UseShellExecute = false });
        }
        catch (Exception ex) { ShowError($"無法開啟遊戲資料夾: {ex.Message}"); }
    }

    private async void LaunchLauncher_Click(object sender, RoutedEventArgs e)
    {
        if (_isOperationInProgress || _isLaunchingLauncher || string.IsNullOrWhiteSpace(_selectedWarcraftPath)) return;
        _isLaunchingLauncher = true;
        if (launchLauncherButton != null) launchLauncherButton.IsEnabled = false;
        try
        {
            string fullDir = ResolveSelectedGameDirectory(), launcherExe = Path.Combine(fullDir, "魔獸啟動器.exe");
            if (!File.Exists(launcherExe)) { ShowError("找不到魔獸啟動器.exe，請先安裝 API 環境。"); UpdateEnvironmentInspection(); return; }
            if (IsReparsePointEntry(launcherExe)) { ShowError("魔獸啟動器.exe 不可為連結檔案。"); return; }

            FileCopyService.TryRemoveZoneIdentifier(launcherExe);
            await StartProcessWithSharingRetryAsync(
                new ProcessStartInfo(launcherExe) { WorkingDirectory = fullDir, UseShellExecute = false }, 8, 200, () => _isClosed);
        }
        catch (Win32Exception ex) when (ex.NativeErrorCode is 32 or 110) { if (!_isClosed) ShowError("魔獸啟動器.exe 目前正被系統防毒掃描中，請稍候 2 秒再點擊啟動。"); }
        catch (Exception ex) { if (!_isClosed) ShowError($"無法啟動魔獸啟動器: {ex.Message}"); }
        finally { _isLaunchingLauncher = false; if (!_isClosed && !_isOperationInProgress) UpdateEnvironmentInspection(); }
    }

    private async void MainWindow_Loaded(object sender, RoutedEventArgs e)
    {
        if (!App.IsVerifyUiMode) { Topmost = true; Topmost = false; }
        await (_initializationTask ??= InitializeAsync());
    }

    internal Task WaitForInitializationAsync() => _initializationTask ??= InitializeAsync();
    private void Minimize_Click(object sender, RoutedEventArgs e) => WindowState = WindowState.Minimized;
    private void btnClose_Click(object sender, RoutedEventArgs e) => Close();
    private void ComboBox1_SelectionChanged(object sender, SelectionChangedEventArgs e) => UpdateThemeDescription();

    private void Label_MouseDown(object sender, MouseButtonEventArgs e)
    {
        if (e.LeftButton == MouseButtonState.Pressed) try { DragMove(); } catch (InvalidOperationException) { }
    }

    private async Task LoadThemesAsync()
    {
        string themesPath = Path.Combine(InstallerPaths.BaseDirectory, ThemesConfigPath);
        if (!File.Exists(themesPath)) { ShowError("找不到主題設定檔 resource/themes.json。"); return; }
        try
        {
            var themes = JsonSerializer.Deserialize<Dictionary<string, string>>(await File.ReadAllTextAsync(themesPath, _cancellationTokenSource.Token));
            if (themes is not { Count: > 0 }) { ShowError("主題設定檔內容無效或為空。"); return; }
            if (comboBox1 != null)
            {
                comboBox1.DisplayMemberPath = "Value";
                comboBox1.SelectedValuePath = "Key";
                foreach (var theme in themes) comboBox1.Items.Add(theme);
                comboBox1.SelectedIndex = 0;
                UpdateThemeDescription();
            }
            _themesReady = true;
        }
        catch (OperationCanceledException) when (_isClosed) { }
        catch (Exception ex) { ShowError($"載入主題設定時發生錯誤: {ex.Message}"); }
    }

    private string? GetSelectedThemeKey() =>
        comboBox1?.SelectedValue?.ToString() is { Length: > 0 } key ? key
        : comboBox1?.SelectedItem is KeyValuePair<string, string> pair ? pair.Key : null;

    private void UpdateThemeDescription()
    {
        if (themeDescriptionText == null || comboBox1 == null) return;
        string? key = GetSelectedThemeKey();
        themeDescriptionText.Text = key == "u0" ? "保留魔獸爭霸原版遊戲介面，僅安裝啟動器、字體與插件環境。"
            : string.IsNullOrEmpty(key) ? "主題會在安裝時套用至遊戲。"
            : $"安裝選定的自訂主題介面（{key}）至遊戲目錄；若曾安裝其他主題，建議先移出舊模組。";
    }

    private void Browse_Click(object sender, RoutedEventArgs e)
    {
        if (_isOperationInProgress || _isLaunchingLauncher) return;
        try { if (SelectWarcraftDirectory(true) is { Length: > 0 } path && !_isClosed) ValidateWarcraftDirectory(path); }
        catch (Exception ex) { if (!_isClosed) FailStatus($"錯誤：{ex.Message}", $"選擇遊戲目錄時發生錯誤: {ex.Message}"); }
    }

    private async Task RunExclusiveDirectoryOperationAsync(string errorPrefix, bool resetProgressOnError, Func<string, Task> action)
    {
        if (_isOperationInProgress || _isLaunchingLauncher) return;
        try
        {
            _isOperationInProgress = true;
            SetButtonsEnabled(false);
            if (SelectWarcraftDirectory() is { Length: > 0 } path && ValidateWarcraftDirectory(path)) await action(path);
        }
        catch (Exception ex)
        {
            if (resetProgressOnError) UpdateProgress(0, $"錯誤: {ex.Message}");
            ShowError($"{errorPrefix}: {ex.Message}");
        }
        finally { _isOperationInProgress = false; if (!_isClosed) SetButtonsEnabled(true); }
    }

    private async void Button1_Click(object sender, RoutedEventArgs e) =>
        await RunExclusiveDirectoryOperationAsync("安裝過程中發生未預期的錯誤", true, async warCraftPath =>
        {
            ValidateInstallTarget(InstallerPaths.BaseDirectory, warCraftPath);
            var confirm = WC3.SharedUI.AppDialog.Show(this,
                $"即將安裝 API 環境至：\n{warCraftPath}\n\n" +
                "• 按「是」：先移出舊模組並備份（保留既有啟動器設定、自訂字體與存檔），完成後自動繼續安裝（推薦曾安裝過其他插件／主題者）\n" +
                "• 按「否」：直接安裝 API 環境\n• 按「取消」：返回主畫面",
                "確認安裝方式", MessageBoxButton.YesNoCancel, MessageBoxImage.Question);
            if (confirm is MessageBoxResult.Cancel or MessageBoxResult.None) return;
            if (confirm == MessageBoxResult.Yes && !await PerformRestorationAsync(warCraftPath, false, true)) return;
            await PerformInstallationAsync(warCraftPath);
        });

    private string? SelectWarcraftDirectory(bool forceDialog = false)
    {
        if (!forceDialog && !string.IsNullOrWhiteSpace(_selectedWarcraftPath) && File.Exists(Path.Combine(_selectedWarcraftPath, War3Executable)))
        {
            statusText.Text = $"已選擇: {_selectedWarcraftPath}";
            return _selectedWarcraftPath;
        }
        var dialog = new OpenFolderDialog { Title = "請選擇魔獸爭霸安裝目錄", InitialDirectory = Directory.Exists(_selectedWarcraftPath) ? _selectedWarcraftPath : "" };
        return dialog.ShowDialog(this) == true ? dialog.FolderName : null;
    }

    private bool ValidateWarcraftDirectory(string path)
    {
        try
        {
            if (!TryResolveValidGameDir(path, out string fullPath))
            {
                FailStatus("錯誤：找不到War3.exe", $"選擇的資料夾不包含有效的 {War3Executable}。請選擇正確的實際遊戲資料夾。");
                return false;
            }
            SetSelectedWarcraftPath(fullPath);
            statusText.Text = $"已選擇: {fullPath}";
            return true;
        }
        catch (Exception ex) { FailStatus($"錯誤：{ex.Message}", ex.Message); return false; }
    }

    protected override void OnClosing(CancelEventArgs e)
    {
        if (_isOperationInProgress) { e.Cancel = true; statusText.Text = "操作進行中，請等待完成後關閉。"; }
        base.OnClosing(e);
    }

    protected override void OnClosed(EventArgs e)
    {
        _isClosed = true;
        _cancellationTokenSource.Cancel();
        _cancellationTokenSource.Dispose();
        base.OnClosed(e);
    }
}
