namespace war3launcherWPF.Constants
{
    public static class AppConstants
    {
        // Radmin 相關常數
        public const string RadminServiceName = "RvControlSvc";
        public const string RadminRunningText = "運行中";
        public const string RadminStoppedText = "已停止";
        public const string RadminUnknownText = "未知";
        public const string RadminStartButtonText = "啟動 VPN";
        public const string RadminStopButtonText = "停止 VPN";
        
        // 遊戲讀取的字體檔名；字體切換時同一來源字體會複製成這些名稱。
        public static readonly string[] GameFontFileNames =
            { "dffn_b31.ttf", "DFHeiMd.ttf", "dfst-m3u.ttf", "FRIZQT__.ttf", "NIM_____.ttf", "tt5500m_.ttf" };

        // 配置相關常數
        public const string ConfigFileName = "config.json";
        public const string DefaultPlaceholderText = "填入ID";
        public const string PerformanceMode = "性能模式";
        public const string StableMode = "穩定模式";
        public const string CompatibilityMode = "相容模式";
        
        // 字體相關常數
        public const string UnicodeFont = "萬國碼";
        public const string WenQuanYiFont = "文泉驛微米黑";
        public const string CustomFontsFolder = "Fonts\\Custom";
        
        // 檔案路徑常數
        public const string YDWEConfigExe = "bin\\YDWEConfig.exe";
        public const string EverConfigPath = "war3launch\\bin\\EverConfig.cfg";
        public const string RestoredConfigPath = "war3launch\\restored\\EverConfig.cfg";
        
        // 渲染引擎常數
        public const string Direct3D9Engine = "Direct3D 9";
        public const string OpenGLEngine = "OpenGL";
        
        // 狀態顏色資源名稱
        public const string RunningColorResource = "RunningColor";
        public const string StoppedColorResource = "StoppedColor";
        public const string DefaultStatusColorResource = "DefaultStatusColor";
        
        // 確認對話框文字
        public const string StartVpnConfirmationMessage = "確定要啟動 Radmin VPN 嗎？";
        public const string StopVpnConfirmationMessage = "確定要停止 Radmin VPN 嗎？";
        public const string StartVpnConfirmationTitle = "啟動 VPN 確認";
        public const string StopVpnConfirmationTitle = "停止 VPN 確認";
        
        // 錯誤訊息
        public const string AdminRightsRequiredMessage = "該應用需要管理員權限才能運行。";
        public const string CannotGetMainModuleMessage = "無法獲取應用程序的主模塊。";
        public const string ConfigSaveSuccessMessage = "已保存遊戲ID {0}";
        public const string ConfigSaveSuccessTitle = "保存成功";
        public const string FontSwitchSuccessMessage = "字體切換完成。";
        public const string FontSwitchSuccessTitle = "成功";
        public const string SelectValidFontMessage = "請選擇有效的字體選項。";
        public const string SelectValidFontTitle = "錯誤";
        public const string CannotOpenWebMessage = "無法打開網頁：{0}";
        public const string CannotOpenFolderMessage = "打開資料夾失敗：{0}";
        public const string ErrorOccurredMessage = "發生錯誤：{0}";
        public const string ErrorTitle = "錯誤";
        public const string ConfigRestoreSuccessMessage = "已經重置，請重新設定ID";
        public const string ConfigRestoreSuccessTitle = "操作成功";
        public const string ConfigRestoreErrorMessage = "恢復配置檔案時出錯：{0}";
        public const string ProcessStartErrorMessage = "啟動程序時出錯: {0}";
        public const string FontCopyErrorMessage = "錯誤: {0}";
        public const string CannotFindFileMessage = "無法找到指定的執行檔案。";
        public const string SourceConfigNotFoundMessage = "找不到來源配置檔案。";
        public const string UpdateConfigErrorMessage = "更新 EverConfig.cfg 時發生錯誤";
        public const string CannotFindExplorerMessage = "找不到 explorer.exe，無法判定使用者";
        public const string CannotOpenExplorerMessage = "無法開啟 explorer.exe";
        public const string OpenProcessTokenFailedMessage = "OpenProcessToken 失敗";
        public const string DuplicateTokenFailedMessage = "DuplicateTokenEx 失敗";
        public const string CreateProcessFailedMessage = "CreateProcessWithTokenW 失敗";
    }
} 
