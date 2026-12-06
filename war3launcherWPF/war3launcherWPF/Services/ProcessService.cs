using System.ComponentModel;
using System.IO;
using System.Runtime.InteropServices;
using System.Security.Principal;
using System.Text;
using Microsoft.Win32.SafeHandles;
using war3launcherWPF.Services.Interfaces;
using static war3launcherWPF.Utils.Win32Native;

namespace war3launcherWPF.Services;

public class ProcessService : IProcessService
{
    private readonly ILogger _logger;
    public ProcessService(ILogger logger) => _logger = logger;

    private const uint TokenAssignPrimary = 0x0001, TokenDuplicate = 0x0002, TokenImpersonate = 0x0004,
        TokenQuery = 0x0008, TokenAdjustDefault = 0x0080, TokenAdjustSessionId = 0x0100, CreateUnicodeEnvironment = 0x00000400;
    private const int SecurityImpersonation = 2, TokenPrimary = 1;
    private static readonly Guid FolderIdLocalAppData = new("F1B32785-6FBA-4FCF-9D55-7B8E7F157091");

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    public struct STARTUPINFO
    {
        public int cb;
        public string? lpReserved, lpDesktop, lpTitle;
        public int dwX, dwY, dwXSize, dwYSize, dwXCountChars, dwYCountChars, dwFillAttribute, dwFlags;
        public short wShowWindow, cbReserved2;
        public IntPtr lpReserved2, hStdInput, hStdOutput, hStdError;
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct PROCESS_INFORMATION
    {
        public IntPtr hProcess, hThread;
        public uint dwProcessId, dwThreadId;
    }

    [DllImport("advapi32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    private static extern bool CreateProcessWithTokenW(
        SafeAccessTokenHandle hToken, uint dwLogonFlags,
        [MarshalAs(UnmanagedType.LPWStr)] string? lpApplicationName,
        [MarshalAs(UnmanagedType.LPWStr)] StringBuilder lpCommandLine,
        uint dwCreationFlags, IntPtr lpEnvironment,
        [MarshalAs(UnmanagedType.LPWStr)] string? lpCurrentDirectory,
        ref STARTUPINFO lpStartupInfo, out PROCESS_INFORMATION lpProcessInformation);

    [DllImport("advapi32.dll", SetLastError = true)]
    private static extern bool OpenProcessToken(IntPtr ProcessHandle, uint DesiredAccess, out IntPtr TokenHandle);

    [DllImport("advapi32.dll", SetLastError = true)]
    private static extern bool DuplicateTokenEx(
        IntPtr hExistingToken, uint dwDesiredAccess, IntPtr lpTokenAttributes,
        int ImpersonationLevel, int TokenType, out IntPtr phNewToken);

    [DllImport("shell32.dll")]
    private static extern int SHGetKnownFolderPath(ref Guid rfid, uint dwFlags, IntPtr hToken, out IntPtr ppszPath);

    [DllImport("userenv.dll", SetLastError = true)]
    private static extern bool CreateEnvironmentBlock(out IntPtr lpEnvironment, IntPtr hToken, bool bInherit);

    [DllImport("userenv.dll", SetLastError = true)]
    private static extern bool DestroyEnvironmentBlock(IntPtr lpEnvironment);

    private static string? TryGetTokenLocalAppData(IntPtr token)
    {
        Guid folderId = FolderIdLocalAppData;
        if (SHGetKnownFolderPath(ref folderId, 0, token, out IntPtr pszPath) != 0 || pszPath == IntPtr.Zero) return null;
        try { return Marshal.PtrToStringUni(pszPath); }
        finally { Marshal.FreeCoTaskMem(pszPath); }
    }

    private static SafeAccessTokenHandle? TryAcquireDesktopToken(uint openAccess, uint dupAccess, bool throwOnFailure)
    {
        nint hProcess = 0, hToken = 0, hDupToken = 0;
        SafeAccessTokenHandle? Fail(Func<Exception> create) => throwOnFailure ? throw create() : null;
        try
        {
            nint shell = GetShellWindow();
            if (shell == 0 || GetWindowThreadProcessId(shell, out uint shellPid) == 0 || shellPid == 0)
                return Fail(() => new InvalidOperationException("找不到目前工作階段的桌面殼層（explorer.exe），無法以一般權限啟動。"));

            hProcess = OpenProcess(ProcessQueryLimitedInfo, false, shellPid);
            if (hProcess == 0) return Fail(() => new Win32Exception(Marshal.GetLastWin32Error(), "無法開啟桌面殼層進程"));

            if (!OpenProcessToken(hProcess, openAccess, out IntPtr tok))
                return Fail(() => new Win32Exception(Marshal.GetLastWin32Error(), "OpenProcessToken 失敗"));
            hToken = tok;

            if (!DuplicateTokenEx(hToken, dupAccess, IntPtr.Zero, SecurityImpersonation, TokenPrimary, out IntPtr dup))
                return Fail(() => new Win32Exception(Marshal.GetLastWin32Error(), "DuplicateTokenEx 失敗"));
            hDupToken = dup;

            var result = new SafeAccessTokenHandle(hDupToken);
            hDupToken = 0;
            return result;
        }
        finally
        {
            if (hDupToken != 0) CloseHandle(hDupToken);
            if (hToken != 0) CloseHandle(hToken);
            if (hProcess != 0) CloseHandle(hProcess);
        }
    }

    void IProcessService.StartProcessAsUser(string applicationPath, string arguments, Action? prepare) =>
        StartProcessAsUser(applicationPath, arguments, prepare, null);

    public void StartProcessAsUser(string applicationPath, string arguments, Action? prepare = null, string? workingDirectory = null)
    {
        if (applicationPath.Contains('"'))
            throw new ArgumentException("applicationPath 不可包含引號。", nameof(applicationPath));
        try
        {
            _logger.LogInformation($"開始以一般使用者權限啟動進程: {applicationPath} {arguments}");
            const uint openAccess = TokenDuplicate | TokenAssignPrimary | TokenQuery;
            const uint dupAccess = TokenQuery | TokenDuplicate | TokenImpersonate | TokenAssignPrimary | TokenAdjustDefault | TokenAdjustSessionId;
            using var launchToken = TryAcquireDesktopToken(openAccess, dupAccess, throwOnFailure: true)!;

            string effectiveAppPath = applicationPath;
            string? copiedSrcOverridePath = null, copiedDstOverridePath = null;
            SyncCrossUserRuntime(launchToken, applicationPath, workingDirectory,
                ref effectiveAppPath, ref copiedSrcOverridePath, ref copiedDstOverridePath);

            bool launched = false;
            try
            {
                EnsureExecutableExists(effectiveAppPath, workingDirectory);
                PrepareLaunch(launchToken, prepare);

                var si = new STARTUPINFO { cb = Marshal.SizeOf<STARTUPINFO>() };
                var commandLine = new StringBuilder(string.IsNullOrWhiteSpace(arguments) ? $"\"{effectiveAppPath}\"" : $"\"{effectiveAppPath}\" {arguments}");
                string? resolvedWorkingDir = !string.IsNullOrWhiteSpace(workingDirectory) ? workingDirectory : Path.GetDirectoryName(effectiveAppPath);

                if (!CreateEnvironmentBlock(out IntPtr envBlock, launchToken.DangerousGetHandle(), false) || envBlock == IntPtr.Zero)
                {
                    int envErr = Marshal.GetLastWin32Error();
                    _logger.LogWarning($"CreateEnvironmentBlock 失敗（Win32 {envErr}），拒絕洩漏高權限環境變數至一般權限進程。");
                    throw new Win32Exception(envErr, "CreateEnvironmentBlock 失敗");
                }

                try
                {
                    if (!CreateProcessWithTokenW(launchToken, 0, effectiveAppPath, commandLine, CreateUnicodeEnvironment, envBlock, resolvedWorkingDir, ref si, out PROCESS_INFORMATION pi))
                        throw new Win32Exception(Marshal.GetLastWin32Error(), "CreateProcessWithTokenW 失敗");

                    CloseHandle(pi.hProcess);
                    CloseHandle(pi.hThread);
                    launched = true;
                    _logger.LogInformation("進程啟動成功");
                }
                finally { DestroyEnvironmentBlock(envBlock); }

                if (!string.IsNullOrWhiteSpace(copiedSrcOverridePath))
                    lock (IniSettingsFile.Gate) SafeArchiveIo.SafeDelete(copiedSrcOverridePath);
            }
            catch
            {
                if (!launched && !string.IsNullOrWhiteSpace(copiedDstOverridePath))
                    try { WindowsIdentity.RunImpersonated(launchToken, () => { lock (IniSettingsFile.Gate) SafeArchiveIo.SafeDelete(copiedDstOverridePath); }); } catch { }
                throw;
            }
        }
        catch (Exception ex)
        {
            _logger.LogError($"啟動進程時發生錯誤: {ex.Message}", ex);
            throw;
        }
    }

    private static void SyncCrossUserRuntime(
        SafeAccessTokenHandle launchToken, string applicationPath, string? workingDirectory,
        ref string effectiveAppPath, ref string? copiedSrcOverridePath, ref string? copiedDstOverridePath)
    {
        if (string.IsNullOrWhiteSpace(workingDirectory)) return;
        string currentRoot = SodaFatRuntime.GetRuntimeDirectory(workingDirectory);
        if (!effectiveAppPath.StartsWith(currentRoot, StringComparison.OrdinalIgnoreCase)) return;

        string? tokenLocalAppData = TryGetTokenLocalAppData(launchToken.DangerousGetHandle());
        string currentLocalAppData = Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
        if (string.IsNullOrWhiteSpace(tokenLocalAppData) ||
            string.Equals(Path.GetFullPath(tokenLocalAppData).TrimEnd('\\'), Path.GetFullPath(currentLocalAppData).TrimEnd('\\'), StringComparison.OrdinalIgnoreCase))
            return;

        string[] relConfigs = [Path.Combine("bin", "EverConfig.cfg"), Path.Combine("plugin", "warcraft3", "config.cfg")];
        const string overrideName = "LaunchOverride.config.json";
        string srcOverride = Path.Combine(currentRoot, overrideName);
        byte[]?[] cfgBytes = new byte[]?[relConfigs.Length];
        byte[]? overrideBytes;
        lock (IniSettingsFile.Gate)
        {
            for (int i = 0; i < relConfigs.Length; i++)
            {
                string src = Path.Combine(currentRoot, relConfigs[i]);
                cfgBytes[i] = File.Exists(src) ? File.ReadAllBytes(src) : null;
            }
            overrideBytes = File.Exists(srcOverride) ? File.ReadAllBytes(srcOverride) : null;
        }

        string relAppPath = Path.GetRelativePath(currentRoot, applicationPath);
        if (string.IsNullOrWhiteSpace(relAppPath) || relAppPath.StartsWith("..", StringComparison.Ordinal))
            relAppPath = Constants.AppConstants.YDWEConfigExe;

        string? dstApp = null, srcOvr = null, dstOvr = null;
        WindowsIdentity.RunImpersonated(launchToken, () =>
        {
            string targetRoot = SodaFatRuntime.EnsureExtracted(workingDirectory, tokenLocalAppData);
            lock (IniSettingsFile.Gate)
            {
                for (int i = 0; i < relConfigs.Length; i++)
                    if (cfgBytes[i] is { Length: > 0 } data)
                        IniSettingsFile.Replace(Path.Combine(targetRoot, relConfigs[i]), data);
                string dstOverride = Path.Combine(targetRoot, overrideName);
                if (overrideBytes is { Length: > 0 })
                {
                    IniSettingsFile.Replace(dstOverride, overrideBytes);
                    (srcOvr, dstOvr) = (srcOverride, dstOverride);
                }
                else SafeArchiveIo.SafeDelete(dstOverride);
            }
            dstApp = Path.Combine(targetRoot, relAppPath);
        });
        if (dstApp != null) effectiveAppPath = dstApp;
        (copiedSrcOverridePath, copiedDstOverridePath) = (srcOvr, dstOvr);
    }

    private static void EnsureExecutableExists(string effectiveAppPath, string? workingDirectory)
    {
        if (File.Exists(effectiveAppPath)) return;
        string? gameDir = workingDirectory;
        if (string.IsNullOrWhiteSpace(gameDir))
        {
            string? launchDir = Path.GetDirectoryName(Path.GetDirectoryName(effectiveAppPath));
            if (launchDir != null && string.Equals(Path.GetFileName(launchDir), "war3launch", StringComparison.OrdinalIgnoreCase))
                gameDir = Path.GetDirectoryName(launchDir);
        }
        if (!string.IsNullOrWhiteSpace(gameDir) && SodaFatRuntime.FindSodaFatMixPath(gameDir) == null)
            throw SodaFatRuntime.CreateMissingSodaFatException(gameDir, effectiveAppPath);
        throw new FileNotFoundException($"{Constants.AppConstants.CannotFindFileMessage}：{effectiveAppPath}", effectiveAppPath);
    }

    // A failed preparation must abort before creating the child process.
    internal static void PrepareLaunch(SafeAccessTokenHandle token, Action? prepare)
    {
        if (prepare != null) WindowsIdentity.RunImpersonated(token, prepare);
    }

    public static bool TryRunAsDesktopUser(Action<string?> action)
    {
        if (action == null) return false;
        try
        {
            using var token = TryAcquireDesktopToken(TokenDuplicate | TokenQuery, TokenQuery | TokenDuplicate | TokenImpersonate, throwOnFailure: false);
            if (token == null) return false;
            string? tokenLocalAppData = TryGetTokenLocalAppData(token.DangerousGetHandle());
            WindowsIdentity.RunImpersonated(token, () => action(tokenLocalAppData));
            return true;
        }
        catch { return false; }
    }
}
