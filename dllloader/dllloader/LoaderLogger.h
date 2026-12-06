#pragma once
#include "LoaderWinUtils.h"

// Paths are kept as UTF-8 internally and widened at every Win32 call so that
// non-ASCII (e.g. Chinese) game paths work regardless of the system ANSI code page.
static std::wstring Widen(const std::string& value) { return LoaderWinUtils::Utf8ToWide(value); }
static std::string Narrow(const std::wstring& value) { return LoaderWinUtils::WideToUtf8(value); }

inline void DllLoader::InitializeLogging() {
    const std::string logDirectory = (m_basePath.empty() ? std::string(".") : m_basePath) + "\\Logs";
    if (!CreateDirectoryIfNotExists(logDirectory)) {
        return; // 無法創建日誌目錄
    }
    CleanupOldLogs(logDirectory, 20);

    auto now = std::chrono::system_clock::now();
    auto time_t = std::chrono::system_clock::to_time_t(now);

    struct tm timeinfo;
    localtime_s(&timeinfo, &time_t);

    std::stringstream ss;
    ss << logDirectory << "\\dllloader_" << std::put_time(&timeinfo, "%Y%m%d_%H%M%S") << ".log";

    m_logFile = std::make_unique<std::ofstream>(Widen(ss.str()), std::ios::app);
    if (m_logFile && m_logFile->is_open()) {
        *m_logFile << "=== DLL Loader Log Started at "
                   << std::put_time(&timeinfo, "%Y-%m-%d %H:%M:%S")
                   << " ===" << std::endl;
    }
}

inline void DllLoader::WriteLog(LoaderLogLevel level, const std::string& message) {
    WriteLog(level, message, "GENERAL");
}

inline void DllLoader::WriteLog(LoaderLogLevel level, const std::string& message, const std::string& category) {
    if (level < m_logLevel) return;

    std::lock_guard<std::mutex> lock(m_logMutex);

    if (m_logFile && m_logFile->is_open()) {
        *m_logFile << GetCurrentTimeString() << " [" << GetLoaderLogLevelString(level) << "] ["
                   << category << "] " << message << std::endl;
    }
}

inline void DllLoader::FlushLog() {
    std::lock_guard<std::mutex> lock(m_logMutex);
    if (m_logFile && m_logFile->is_open()) {
        m_logFile->flush();
    }
}

inline std::string DllLoader::GetLoaderLogLevelString(LoaderLogLevel level) {
    switch (level) {
        case LoaderLogLevel::DEBUG_LEVEL: return "DEBUG";
        case LoaderLogLevel::INFO_LEVEL: return "INFO";
        case LoaderLogLevel::WARNING_LEVEL: return "WARN";
        case LoaderLogLevel::ERROR_LEVEL: return "ERROR";
        default: return "UNKNOWN";
    }
}

inline std::string DllLoader::GetCurrentTimeString() {
    auto now = std::chrono::system_clock::now();
    auto time_t = std::chrono::system_clock::to_time_t(now);
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        now.time_since_epoch()) % 1000;

    struct tm timeinfo;
    localtime_s(&timeinfo, &time_t);

    std::stringstream ss;
    ss << std::put_time(&timeinfo, "%H:%M:%S");
    ss << "." << std::setfill('0') << std::setw(3) << ms.count();
    return ss.str();
}

inline std::string DllLoader::GetWar3InstallPath() {
    wchar_t exeBuf[32768] = {};
    const DWORD exeLen = GetModuleFileNameW(nullptr, exeBuf, _countof(exeBuf));
    if (exeLen > 0 && exeLen < _countof(exeBuf)) {
        const std::wstring exeFull(exeBuf, exeLen);
        const size_t sep = exeFull.find_last_of(L"\\/");
        if (sep != std::wstring::npos && sep > 0) {
            const std::wstring exeName = exeFull.substr(sep + 1);
            const std::wstring exeDir = exeFull.substr(0, sep);
            const auto fileExists = [](const std::wstring& p) {
                const DWORD attr = GetFileAttributesW(p.c_str());
                return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) == 0;
            };
            if (_wcsicmp(exeName.c_str(), L"war3.exe") == 0 ||
                _wcsicmp(exeName.c_str(), L"Warcraft III.exe") == 0 ||
                (fileExists(exeDir + L"\\Game.dll") && fileExists(exeDir + L"\\SodaFat.mix"))) {
                std::string localPath = Narrow(exeDir);
                while (!localPath.empty() && (localPath.back() == '\\' || localPath.back() == '/')) localPath.pop_back();
                if (!localPath.empty()) return localPath;
            }
        }
    }

    // RegGetValueW guarantees a string type check and a NUL-terminated result.
    // Two-call pattern: an install path longer than MAX_PATH must not silently fall back to ".".
    const wchar_t* const subKey = L"Software\\Blizzard Entertainment\\Warcraft III";
    DWORD bufSize = 0;
    LSTATUS status = RegGetValueW(HKEY_CURRENT_USER, subKey, L"InstallPath", RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, nullptr, nullptr, &bufSize);
    if (status != ERROR_SUCCESS || bufSize < sizeof(wchar_t)) {
        OutputDebugStringA("dllloader: InstallPath registry value unavailable\n");
        return "";
    }
    std::wstring buffer(bufSize / sizeof(wchar_t), L'\0');
    status = RegGetValueW(HKEY_CURRENT_USER, subKey, L"InstallPath", RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, nullptr, buffer.data(), &bufSize);
    if (status != ERROR_SUCCESS) {
        OutputDebugStringA("dllloader: InstallPath registry value unavailable\n");
        return "";
    }
    buffer.resize(wcsnlen_s(buffer.c_str(), buffer.size()));
    std::string path = Narrow(buffer);
    while (!path.empty() && (path.back() == '\\' || path.back() == '/')) path.pop_back();
    return path;
}

inline void DllLoader::CleanupOldLogs(const std::string& directory, size_t keep) {
    std::vector<std::wstring> logs;
    WIN32_FIND_DATAW data;
    const std::wstring wideDirectory = Widen(directory);
    HANDLE find = FindFirstFileW((wideDirectory + L"\\dllloader_*.log").c_str(), &data);
    if (find == INVALID_HANDLE_VALUE) return;
    do {
        if (!(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) logs.emplace_back(data.cFileName);
    } while (FindNextFileW(find, &data));
    FindClose(find);
    if (logs.size() <= keep) return;
    // File names embed a sortable timestamp; keep the newest ones.
    std::sort(logs.begin(), logs.end());
    for (size_t i = 0; i + keep < logs.size(); ++i)
        DeleteFileW((wideDirectory + L"\\" + logs[i]).c_str());
}

inline bool DllLoader::CreateDirectoryIfNotExists(const std::string& path) {
    const std::wstring widePath = Widen(path);
    DWORD attributes = GetFileAttributesW(widePath.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        return CreateDirectoryW(widePath.c_str(), nullptr) != 0;
    }
    return (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
}
