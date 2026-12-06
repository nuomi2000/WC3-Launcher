using System.Collections.Concurrent;
using System.Diagnostics;
using System.Globalization;
using System.Runtime.InteropServices;
using war3launcherWPF.Services.Interfaces;
using static war3launcherWPF.Utils.Win32Native;

namespace war3launcherWPF.Services;

public class GameMemoryService : IGameMemoryService
{
    private const int DefaultBufferSize = 4;
    private const string DefaultProcessName = "War3", DefaultModuleName = "Game.dll";

    private readonly ILogger _logger;
    private readonly ConcurrentDictionary<string, (int Value, DateTime Timestamp)> _cache = new();
    private readonly TimeSpan _cacheExpiration = TimeSpan.FromMilliseconds(100);
    private readonly Timer _cacheCleanupTimer;
    private readonly object _chatLock = new();
    private readonly byte[] _chatBuffer = new byte[4];
    private nint _chatHandle, _chatAddress;
    private int _chatProcessId;
    private string? _lastChatError;
    private bool _disposed;

    public GameMemoryService(ILogger logger)
    {
        _logger = logger;
        _cacheCleanupTimer = new Timer(CleanupExpiredCache, null, TimeSpan.FromSeconds(30), TimeSpan.FromSeconds(30));
    }

    public int ReadChatState(int processId)
    {
        lock (_chatLock)
        {
            try
            {
                if (_disposed || processId <= 0) return -1;
                if (_chatProcessId != processId || _chatHandle == 0)
                {
                    ReleaseChatHandle();
                    using var process = Process.GetProcessById(processId);
                    var module = process.Modules.Cast<ProcessModule>()
                        .FirstOrDefault(m => m.ModuleName.Equals(DefaultModuleName, StringComparison.OrdinalIgnoreCase));
                    if (module == null || module.ModuleMemorySize <= 0xBDAA18) return ChatUnavailable("找不到聊天狀態所在的 Game.dll。");
                    var ver = module.FileVersionInfo;
                    if (ver.FileMajorPart != 1 || ver.FileMinorPart != 27 || ver.FileBuildPart != 0)
                        return ChatUnavailable($"此版本尚未驗證聊天狀態位址：{ver.FileVersion}；暫停改鍵與智能施法。");
                    _chatHandle = OpenProcess(0x0410, false, unchecked((uint)processId));
                    if (_chatHandle == 0) return ChatUnavailable("無法讀取遊戲聊天狀態，暫停改鍵與智能施法。");
                    (_chatProcessId, _chatAddress) = (processId, module.BaseAddress + 0xBDAA14);
                }
                if (!ReadProcessMemory(_chatHandle, _chatAddress, _chatBuffer, (nuint)_chatBuffer.Length, out nuint count) || count != 4)
                {
                    ReleaseChatHandle();
                    return ChatUnavailable("聊天狀態讀取失敗，暫停改鍵與智能施法。");
                }
                int state = BitConverter.ToInt32(_chatBuffer);
                if (state is not (0 or 1)) return ChatUnavailable("聊天狀態值無法辨識，暫停改鍵與智能施法。");
                _lastChatError = null;
                return state;
            }
            catch (Exception ex) { ReleaseChatHandle(); return ChatUnavailable("聊天狀態讀取失敗：" + ex.Message); }
        }
    }

    public int TryReadChatStateFast(int processId)
    {
        if (processId <= 0 || !Monitor.TryEnter(_chatLock)) return -1;
        try { return _chatProcessId != processId || _chatHandle == 0 ? -1 : ReadChatState(processId); }
        finally { Monitor.Exit(_chatLock); }
    }

    private int ChatUnavailable(string reason)
    {
        if (_lastChatError != reason) { _lastChatError = reason; _logger.LogWarning(reason); }
        return -1;
    }

    private void ReleaseChatHandle()
    {
        if (_chatHandle != 0) CloseHandle(_chatHandle);
        _chatHandle = _chatAddress = 0;
        _chatProcessId = 0;
    }

    public int FindValueAtOffset(string processName, string moduleName, string offsetHex)
    {
        try
        {
            string cacheKey = $"{processName}_{moduleName}_{offsetHex}";
            if (_cache.TryGetValue(cacheKey, out var cached) && DateTime.UtcNow - cached.Timestamp < _cacheExpiration)
            {
                _logger.LogDebug($"從快取讀取記憶體值: {cached.Value}");
                return cached.Value;
            }
            _logger.LogInformation($"開始讀取遊戲記憶體: 進程={processName}, 模組={moduleName}, 偏移={offsetHex}");
            int result = ReadMemoryValue(processName, moduleName, offsetHex);
            _cache[cacheKey] = (result, DateTime.UtcNow);
            _logger.LogInformation($"成功讀取記憶體值: {result}");
            return result;
        }
        catch (Exception ex) { _logger.LogError($"讀取遊戲記憶體時發生錯誤: {ex.Message}", ex); return -1; }
    }

    public Task<int> FindValueAtOffsetAsync(string processName, string moduleName, string offsetHex) =>
        Task.Run(() => FindValueAtOffset(processName, moduleName, offsetHex));

    public void ClearCache() { _cache.Clear(); _logger.LogDebug("遊戲記憶體快取已清除"); }

    private void CleanupExpiredCache(object? state)
    {
        try
        {
            var now = DateTime.UtcNow;
            int removed = _cache.Count(kvp => now - kvp.Value.Timestamp > _cacheExpiration && _cache.TryRemove(kvp));
            if (removed > 0) _logger.LogDebug($"清理了 {removed} 個過期快取項目");
        }
        catch (Exception ex) { _logger.LogWarning($"清理快取時發生錯誤: {ex.Message}"); }
    }

    public (int Count, int HitCount, int MissCount) GetCacheStats() => (_cache.Count, 0, 0);

    private int ReadMemoryValue(string processName, string moduleName, string offsetHex)
    {
        processName = string.IsNullOrWhiteSpace(processName) ? DefaultProcessName : processName;
        moduleName = string.IsNullOrWhiteSpace(moduleName) ? DefaultModuleName : moduleName;
        if (string.IsNullOrWhiteSpace(offsetHex) ||
            !long.TryParse(offsetHex.Replace("0x", ""), NumberStyles.HexNumber, null, out long offsetLong) || offsetLong < 0)
        {
            _logger.LogWarning($"無效的十六進位偏移量: {offsetHex}，回傳未知狀態");
            return -1;
        }
        using var process = GetProcessByName(processName);
        if (process == null) return -1;
        nint moduleBase = GetModuleBaseAddress(process, moduleName);
        return moduleBase == 0 ? -1 : ReadValueFromAbsoluteAddress(process.Handle, moduleBase + new IntPtr(offsetLong));
    }

    private Process? GetProcessByName(string processName)
    {
        try
        {
            var processes = Process.GetProcessesByName(processName);
            if (processes.Length == 0) { _logger.LogWarning($"未找到進程：{processName}"); return null; }
            for (int i = 1; i < processes.Length; i++) try { processes[i].Dispose(); } catch { }
            var process = processes[0];
            try
            {
                if (process.HasExited) { _logger.LogWarning($"進程已退出：{processName}"); process.Dispose(); return null; }
                process.Refresh();
                return process;
            }
            catch { try { process.Dispose(); } catch { } throw; }
        }
        catch (Exception ex) { _logger.LogError($"獲取進程失敗: {ex.Message}", ex); return null; }
    }

    private nint GetModuleBaseAddress(Process process, string moduleName)
    {
        try
        {
            var mod = process.Modules.Cast<ProcessModule>()
                .FirstOrDefault(m => string.Equals(m.ModuleName, moduleName, StringComparison.OrdinalIgnoreCase));
            if (mod == null) { _logger.LogWarning($"未找到指定模塊：{moduleName}"); return 0; }
            if (mod.BaseAddress == 0) _logger.LogWarning($"模組基址為零: {moduleName}");
            return mod.BaseAddress;
        }
        catch (Exception ex) { _logger.LogError($"獲取模組基址失敗: {ex.Message}", ex); return 0; }
    }

    private int ReadValueFromAbsoluteAddress(nint processHandle, IntPtr absoluteAddress)
    {
        try
        {
            if (absoluteAddress == IntPtr.Zero || absoluteAddress.ToInt64() < 0x1000)
            {
                _logger.LogWarning($"記憶體地址無效或過小: {absoluteAddress:X}");
                return -1;
            }
            var buffer = new byte[DefaultBufferSize];
            if (!ReadProcessMemory(processHandle, absoluteAddress, buffer, (nuint)buffer.Length, out nuint bytesRead))
            {
                _logger.LogWarning($"無法從絕對地址 {absoluteAddress:X} 讀取記憶體。錯誤代碼：{Marshal.GetLastWin32Error()}");
                return -1;
            }
            if (bytesRead != DefaultBufferSize)
            {
                _logger.LogWarning($"讀取的字節數不正確：期望 {DefaultBufferSize}，實際 {bytesRead}");
                return -1;
            }
            return BitConverter.ToInt32(buffer, 0);
        }
        catch (Exception ex) { _logger.LogError($"讀取絕對記憶體地址失敗: {ex.Message}", ex); return -1; }
    }

    public void Dispose()
    {
        lock (_chatLock) { if (_disposed) return; _disposed = true; ReleaseChatHandle(); }
        _cacheCleanupTimer.Dispose();
        ClearCache();
    }
}
