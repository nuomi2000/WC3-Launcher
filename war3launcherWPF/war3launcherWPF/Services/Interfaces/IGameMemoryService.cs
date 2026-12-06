namespace war3launcherWPF.Services.Interfaces;

/// <summary>遊戲記憶體讀取服務介面</summary>
public interface IGameMemoryService : IDisposable
{
    // -1 is unknown; never interpret an unreadable flag as a closed chat.
    int ReadChatState(int processId);
    // Non-blocking variant for the low-level keyboard hook.
    int TryReadChatStateFast(int processId);
    int FindValueAtOffset(string processName, string moduleName, string offsetHex);
    Task<int> FindValueAtOffsetAsync(string processName, string moduleName, string offsetHex);
    void ClearCache();
    (int Count, int HitCount, int MissCount) GetCacheStats();
}
