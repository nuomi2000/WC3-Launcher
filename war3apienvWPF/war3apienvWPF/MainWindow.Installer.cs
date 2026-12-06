using System.Buffers.Binary;
using System.Diagnostics;
using System.Windows;
using static war3apienvWPF.FileCopyService;
using static war3apienvWPF.LegacyMemoryOptimizationMigration;

namespace war3apienvWPF;

public partial class MainWindow
{
    private bool _keepExtensions;
    private static string? s_activeVerifyTempDir;

    private bool CanTouchUi => !_isClosed && !Dispatcher.HasShutdownStarted && !Dispatcher.HasShutdownFinished;
    private void RunOnUi(Action action) { if (CanTouchUi) try { Dispatcher.Invoke(() => { if (!_isClosed) action(); }); } catch (TaskCanceledException) { } }
    private void UpdateProgress(int step, string message) => UpdateProgressWithTotal(step, TotalInstallSteps, message);

    private void UpdateProgressWithTotal(int step, int totalSteps, string message) => RunOnUi(() =>
    {
        double pct = step <= totalSteps ? (double)step / totalSteps * 100.0 : 100.0;
        progressBar.Value = pct;
        progressText.Text = $"{pct:0}%";
        statusText.Text = message;
    });

    private void SetButtonsEnabled(bool enabled) => RunOnUi(() =>
    {
        button1.IsEnabled = comboBox1.IsEnabled = enabled && _themesReady;
        button2.IsEnabled = enabled;
        if (browseButton != null) browseButton.IsEnabled = enabled;
        UpdateEnvironmentInspection();
    });

    private void ShowError(string message)
    {
        if (!App.IsVerifyUiMode && CanTouchUi)
            WC3.SharedUI.AppDialog.Show(this, message, "錯誤", MessageBoxButton.OK, MessageBoxImage.Error);
    }

    private void FailStatus(string status, string error, int? totalSteps = null)
    {
        if (totalSteps.HasValue) UpdateProgressWithTotal(0, totalSteps.Value, status);
        else statusText.Text = status;
        ShowError(error);
    }

    private void ShowInfo(string message, string title) =>
        WC3.SharedUI.AppDialog.Show(this, message, title, MessageBoxButton.OK, MessageBoxImage.Information);

    private void ValidateInstallTarget(string basePath, string warCraftPath)
    {
        InstallationPreflight.Validate(basePath, warCraftPath, GetSelectedThemeKey());
        PathGuard.EnsureGameNotRunning(warCraftPath);
        LargeAddressAwareService.Validate(warCraftPath);
    }

    private async Task PerformInstallationAsync(string warCraftPath)
    {
        string basePath = InstallerPaths.BaseDirectory;
        ValidateInstallTarget(basePath, warCraftPath);
        (string Desc, Func<Task> Run)[] steps =
        [
            ("複製啟動文件", () => CopyRequiredDirectoriesAsync(basePath, warCraftPath)),
            ("複製核心文件", () => CopyRootFilesAsync(basePath, warCraftPath)),
            ("安裝主題", () => InstallThemeAsync(warCraftPath)),
            ("寫入註冊表", () => Task.Run(() => GameInstallationRegistry.Apply(warCraftPath), _cancellationTokenSource.Token)),
            ("創建快捷方式", () => { CreateDesktopShortcut(warCraftPath); return Task.CompletedTask; })
        ];

        try
        {
            for (int i = 0; i < steps.Length; i++)
            {
                _cancellationTokenSource.Token.ThrowIfCancellationRequested();
                UpdateProgress(i, steps[i].Desc);
                await steps[i].Run();
                UpdateProgress(i + 1, steps[i].Desc);
            }
            UpdateProgress(TotalInstallSteps, "安裝完成！");
            UpdateEnvironmentInspection();
            if (_ydweSlimResult is { Failures.Count: > 0 } slim)
            {
                string extra = slim.Failures.Count > 8 ? $"\n…共 {slim.Failures.Count} 項" : "";
                ShowInfo("部分不再需要的舊版編輯器檔案未能移至備份（可能正被使用），不影響遊戲啟動：\n\n" +
                    string.Join("\n", slim.Failures.Take(8)) + extra + "\n\n關閉編輯器後重新安裝即可完成清理。", "安裝完成");
            }
            await OfferPackageCleanupAsync(basePath, warCraftPath);
        }
        catch (OperationCanceledException) { FailStatus("安裝已取消", "安裝過程已被取消。", TotalInstallSteps); }
        catch (Exception ex) { FailStatus($"錯誤: {ex.Message}", $"安裝過程中發生錯誤: {ex.Message}", TotalInstallSteps); }
    }

    private async Task OfferPackageCleanupAsync(string packagePath, string gamePath)
    {
        try
        {
            if (!WC3.SharedUI.ConfirmationDialog.Ask(this, "安裝完成，要刪除安裝檔嗎？",
                $"已可從桌面或遊戲目錄開啟魔獸啟動器。\n\n將永久刪除下列安裝包內的原始安裝檔，包含本安裝器：\n{packagePath}\n\n已安裝的遊戲不受影響；額外放入或修改過的檔案會保留。",
                "刪除並關閉", "保留安裝檔"))
            {
                statusText.Text = "安裝完成 · 已保留安裝檔，可再次使用。";
                return;
            }
            statusText.Text = "安裝完成 · 正在準備清理安裝檔…";
            string report = await Task.Run(() => PackageCleanup.Schedule(PackageCleanup.Prepare(packagePath, gamePath)));
            statusText.Text = $"安裝完成 · 關閉後清理安裝檔，紀錄：{report}";
            _isOperationInProgress = false;
            Close();
        }
        catch (Exception ex) { statusText.Text = "安裝完成 · 安裝檔已保留。"; ShowInfo($"遊戲已安裝完成，安裝檔尚未刪除。\n{ex.Message}", "安裝完成"); }
    }

    private async Task CopyRequiredDirectoriesAsync(string basePath, string warCraftPath)
    {
        var ct = _cancellationTokenSource.Token;
        string S(string d) => Path.Combine(basePath, d);
        string D(string d) => Path.Combine(warCraftPath, d);
        if (Directory.Exists(S("war3launch"))) await CopyLaunchRuntimeAsync(S("war3launch"), D("war3launch"), ct);
        if (Directory.Exists(S("Fonts"))) await CopyFontResourcesAsync(S("Fonts"), D("Fonts"), ct);
        if (Directory.Exists(S("Mods"))) await CopyDirectoryAsync(S("Mods"), D("Mods"), cancellationToken: ct);
        await InstallExtensionsAsync(S("Extensions"), D("Extensions"), ct);
    }

    private async Task CopyRootFilesAsync(string basePath, string warCraftPath)
    {
        var token = _cancellationTokenSource.Token;
        await Task.Run(() => LargeAddressAwareService.Enable(warCraftPath, token), token);
        await CopyCoreFilesAsync(Path.Combine(basePath, "root"), warCraftPath, token);
        await Task.Run(() =>
        {
            ObsoleteResourceMigration.Backup(warCraftPath);
            BackupAllStandaloneModules(warCraftPath);
            _ydweSlimResult = YdweSlimMigration.Backup(warCraftPath);
            if (!Directory.Exists(Path.Combine(basePath, "war3launch"))) BackupIntegratedWar3Launch(warCraftPath);
            if (!Directory.Exists(Path.Combine(basePath, "Fonts"))) BackupIntegratedFonts(warCraftPath);
        }, token);
    }

    private async Task InstallThemeAsync(string warCraftPath)
    {
        string key = GetSelectedThemeKey() ?? string.Empty;
        if (key.Length == 0) throw new InvalidOperationException("請先選擇一個主題。");
        string resDir = Path.Combine(InstallerPaths.BaseDirectory, "resource");
        if (key == "u0") { await BackupInstalledThemesAsync(resDir, warCraftPath, _cancellationTokenSource.Token); return; }
        string themePath = Path.Combine(resDir, key);
        if (!Directory.Exists(themePath)) throw new DirectoryNotFoundException($"找不到主題目錄: {themePath}");
        await CopyThemeDirectoryAsync(themePath, warCraftPath, _cancellationTokenSource.Token);
    }

    private static void CreateDesktopShortcut(string warCraftPath)
    {
        string launcherPath = Path.Combine(warCraftPath, "魔獸啟動器.exe");
        if (!File.Exists(launcherPath)) throw new FileNotFoundException("無法在指定路徑找到魔獸啟動器.exe", launcherPath);
        string lnk = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.Desktop), "魔獸啟動器.lnk");
        ShortcutCreator.CreateShortcut(lnk, launcherPath, "魔獸啟動器", warCraftPath);
    }

    private async void Button2_Click(object sender, RoutedEventArgs e) =>
        await RunExclusiveDirectoryOperationAsync("還原過程中發生未預期的錯誤", false, async selectedPath =>
        {
            const string msg = "這會將額外檔案與模組移入遊戲目錄的 Backups\\Restore-* 備份資料夾。\n" +
                               "地圖、存檔、重播與截圖會保留；需要時可從備份手動取回檔案。\n" +
                               "此操作不會修復已被覆寫的原版核心檔案。是否繼續？";
            if (WC3.SharedUI.AppDialog.Show(this, msg, "確認", MessageBoxButton.YesNo, MessageBoxImage.Warning) == MessageBoxResult.Yes)
                await PerformRestorationAsync(selectedPath);
        });

    private async Task<bool> PerformRestorationAsync(string selectedPath, bool showCompletionModal = true, bool preserveUserConfigs = false)
    {
        const int totalSteps = 2;
        try
        {
            if (PathGuard.Overlaps(PathGuard.Full(InstallerPaths.BaseDirectory), PathGuard.Full(selectedPath)))
                throw new InvalidOperationException("安裝包與遊戲目錄不可相同或互相包含，請先將安裝包移到獨立資料夾。");
            PathGuard.EnsureGameNotRunning(selectedPath);
            UpdateProgressWithTotal(1, totalSteps, "開始還原魔獸...");

            var keep = WC3.SharedUI.AppDialog.Show(this, "是否保留模組擴展包(Extensions目錄)？",
                "保留模組選項", MessageBoxButton.YesNoCancel, MessageBoxImage.Question);
            if (keep is not (MessageBoxResult.Yes or MessageBoxResult.No)) { UpdateProgressWithTotal(0, totalSteps, "已取消還原"); return false; }

            _keepExtensions = keep == MessageBoxResult.Yes;
            string backupPath = await Task.Run(() => RestorationService.Restore(selectedPath, _keepExtensions, preserveUserConfigs), _cancellationTokenSource.Token);

            UpdateProgressWithTotal(2, totalSteps, showCompletionModal ? "還原完成" : $"已移出舊模組（備份：{Path.GetFileName(backupPath)}），繼續安裝…");
            UpdateEnvironmentInspection();
            if (showCompletionModal) ShowInfo($"模組已移出，現在可以安裝API環境了。\n備份位置：{backupPath}", "還原完成");
            return true;
        }
        catch (Exception ex) { FailStatus($"錯誤: {ex.Message}", $"還原過程中發生錯誤: {ex.Message}", totalSteps); return false; }
    }

    internal static void CleanupActiveVerifyTempDir()
    {
        if (Interlocked.Exchange(ref s_activeVerifyTempDir, null) is not { Length: > 0 } dir) return;
        foreach (string? t in new[] { dir, GetEmbeddedRuntimeDirectory(dir), GetProtectedElevatedRuntimeDirectory(dir) })
            if (!string.IsNullOrWhiteSpace(t)) try { if (Directory.Exists(t)) Directory.Delete(t, true); } catch { }
    }

    private static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

    internal async Task VerifyFullInstallerPipelineAsync(bool requirePayload = false)
    {
        string basePath = InstallerPaths.BaseDirectory;
        if (!Directory.Exists(Path.Combine(basePath, "resource")) || !Directory.Exists(Path.Combine(basePath, "root")))
        {
            if (requirePayload) throw new DirectoryNotFoundException($"封裝驗證失敗：找不到完整安裝資源（resource/ 或 root/）：{basePath}");
            return;
        }
        Require(_themesReady, "主題設定載入失敗。");

        string tempWar3 = s_activeVerifyTempDir = Path.Combine(Path.GetTempPath(), $"wc3-verify-install-{Guid.NewGuid():N}");
        string P(string rel) => Path.Combine(tempWar3, rel);
        Directory.CreateDirectory(tempWar3);
        try
        {
            WriteMinimal32BitPe(P(War3Executable));
            foreach (var (rel, data) in new (string, byte[])[]
            {
                ("Game.dll", [0x4D, 0x5A]), ("Storm.dll", [0x4D, 0x5A]), ("War3Patch.mpq", [0x4D, 0x50, 0x51, 0x1A]),
                (@"Maps\TestMap.w3x", [0x48, 0x4D, 0x33, 0x57]), (@"Extensions\TestModel.mpq", [0x4D, 0x50, 0x51, 0x1A]),
                ("StormBreaker.dll", [0x01, 0x02]), ("WFEDll.dll", [0x01, 0x02])
            })
            {
                Directory.CreateDirectory(Path.GetDirectoryName(P(rel))!);
                await File.WriteAllBytesAsync(P(rel), data);
            }

            SetSelectedWarcraftPath(tempWar3);
            UpdateLayout();
            Require(LargeAddressAwareService.TryCheckEnabled(tempWar3) == false, "測試用 War3.exe 初始 LAA 狀態應為 false。");
            string restoreBackup = RestorationService.Restore(tempWar3, true);
            Require(Directory.Exists(restoreBackup) && File.Exists(P(@"Extensions\TestModel.mpq")) && File.Exists(P(@"Maps\TestMap.w3x")), "還原備份驗證失敗。");

            InstallationPreflight.Validate(basePath, tempWar3, "u1");
            InstallationPreflight.Validate(basePath, tempWar3, "u0");
            LargeAddressAwareService.Validate(tempWar3);
            await CopyRequiredDirectoriesAsync(basePath, tempWar3);
            await CopyRootFilesAsync(basePath, tempWar3);
            Require(LargeAddressAwareService.TryCheckEnabled(tempWar3) == true, "LAA 啟用驗證失敗。");

            foreach (string themeKey in new[] { "u1", "u0", "u1" })
            {
                comboBox1.SelectedValue = themeKey;
                UpdateLayout();
                await InstallThemeAsync(tempWar3);
                Require(themeKey != "u1" || Directory.Exists(P("UI")), "主題 u1 安裝驗證失敗。");
            }
            Require(!Directory.Exists(P("Fonts")), "字體應已內建於 SodaFat.mix，不應產生 Fonts 目錄。");

            ShortcutCreator.CreateShortcut(P("魔獸啟動器.lnk"), P("魔獸啟動器.exe"), "魔獸啟動器", tempWar3);
            Require(File.Exists(P("魔獸啟動器.lnk")), "桌面捷徑建立驗證失敗。");

            UpdateEnvironmentInspection();
            string inspect = InspectGameEnvironment(tempWar3);
            Require(inspect.Contains("4GB 記憶體 (LAA)：已啟用", StringComparison.Ordinal) &&
                    inspect.Contains("API 環境：已安裝", StringComparison.Ordinal), $"環境預檢結果不符預期：{inspect}");
            Require(!File.Exists(Path.Combine(basePath, "resource", "manifest.json")) ||
                    PackageCleanup.Prepare(basePath, tempWar3).Files.Length > 0, "安裝包清理清單驗證失敗。");

            var psi = new ProcessStartInfo(P("魔獸啟動器.exe"))
            {
                WorkingDirectory = tempWar3, UseShellExecute = false, RedirectStandardOutput = true, RedirectStandardError = true,
                ArgumentList = { "--verify-ui" }
            };
            using var proc = Process.Start(psi) ?? throw new InvalidOperationException("無法啟動已安裝的魔獸啟動器。");
            var stdErr = proc.StandardError.ReadToEndAsync();
            await Task.WhenAll(proc.StandardOutput.ReadToEndAsync(), stdErr, proc.WaitForExitAsync());
            Require(proc.ExitCode == 0, $"已安裝的魔獸啟動器功能驗證失敗 (ExitCode={proc.ExitCode}): {await stdErr}");
        }
        finally { CleanupActiveVerifyTempDir(); }
    }

    private static void WriteMinimal32BitPe(string path)
    {
        byte[] pe = new byte[512];
        foreach (var (off, val) in new (int, ushort)[] { (0, 0x5A4D), (68, 0x014C), (70, 1), (84, 224), (86, 0x0102), (88, 0x010B) })
            BinaryPrimitives.WriteUInt16LittleEndian(pe.AsSpan(off, 2), val);
        foreach (var (off, val) in new (int, uint)[] { (0x3C, 64), (64, 0x00004550), (328, 64), (332, 400) })
            BinaryPrimitives.WriteUInt32LittleEndian(pe.AsSpan(off, 4), val);
        File.WriteAllBytes(path, pe);
    }
}
