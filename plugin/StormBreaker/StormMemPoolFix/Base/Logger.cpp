#include "pch.h"
#include "DiagnosticOutput.h"
#include "Logger.h"
#include "Storm/StormInternalUtils.h"
#include <cstdio>
#include <cstdarg>
#include <cstring>

namespace {
    constexpr size_t MAX_LOG_MESSAGE_SIZE = 4096;
    constexpr size_t MAX_FORMATTED_MESSAGE_SIZE = 4608;
    constexpr size_t DEFAULT_MAX_FILE_SIZE = 10 * 1024 * 1024;
    constexpr size_t DEFAULT_MAX_BACKUP_FILES = 5;
    constexpr char DEFAULT_LOG_DIRECTORY[] = "StormBreaker";
    constexpr char DEFAULT_LOG_FILENAME[] = "StormMemory.log";

    using SharedLifecycleGuard = StormInternalUtils::ScopedSrwShared;
    using ExclusiveLifecycleGuard = StormInternalUtils::ScopedSrwExclusive;
    using CsGuard = StormInternalUtils::ScopedCriticalSection;

    std::wstring NarrowToWidePath(const std::string& input) {
        if (input.empty()) return {};
        UINT cp = CP_UTF8;
        DWORD flags = MB_ERR_INVALID_CHARS;
        int len = MultiByteToWideChar(cp, flags, input.data(), static_cast<int>(input.size()), nullptr, 0);
        if (len <= 0) {
            cp = CP_ACP; flags = 0;
            len = MultiByteToWideChar(cp, flags, input.data(), static_cast<int>(input.size()), nullptr, 0);
        }
        if (len <= 0) {
            std::wstring fb; fb.reserve(input.size());
            for (unsigned char ch : input) fb.push_back(static_cast<wchar_t>(ch));
            return fb;
        }
        std::wstring wide(static_cast<size_t>(len), L'\0');
        MultiByteToWideChar(cp, flags, input.data(), static_cast<int>(input.size()), wide.data(), len);
        return wide;
    }
}

Logger& Logger::GetInstance() {
    static Logger* instance = new Logger();
    return *instance;
}

LoggerConfig Logger::GetDefaultConfig() {
    return LoggerConfig{LogLevel::Warning, false, true, true, true, DEFAULT_MAX_FILE_SIZE,
                        DEFAULT_MAX_BACKUP_FILES, DEFAULT_LOG_DIRECTORY, DEFAULT_LOG_FILENAME, true, true, false};
}

LoggerConfig Logger::GetDebugConfig() {
    LoggerConfig c = GetDefaultConfig();
    c.minLevel = LogLevel::Debug; c.enableConsole = true; c.flushImmediate = true;
    return c;
}

LoggerConfig Logger::GetReleaseConfig() {
    LoggerConfig c = GetDefaultConfig();
    c.minLevel = LogLevel::Info; c.enableConsole = false; c.enableDebugOutput = false; c.flushImmediate = false;
    return c;
}

bool Logger::Initialize(const LoggerConfig& config) {
    if (m_initialized.load(std::memory_order_acquire)) return true;
    LoggerConfig snapshot{};
    std::string logPathSnapshot;
    {
        ExclusiveLifecycleGuard lifecycleGuard(m_lifecycleLock);
        if (m_initialized.load(std::memory_order_relaxed)) return true;
        InitializeCriticalSection(&m_criticalSection);
        m_config = config;
        m_ownedLogDirectory = (config.logDirectory && *config.logDirectory) ? config.logDirectory : DEFAULT_LOG_DIRECTORY;
        m_ownedLogFileName = (config.logFileName && *config.logFileName) ? config.logFileName : DEFAULT_LOG_FILENAME;
        m_config.logDirectory = m_ownedLogDirectory.c_str();
        m_config.logFileName = m_ownedLogFileName.c_str();
        m_minLevel.store(m_config.minLevel, std::memory_order_release);
        m_shuttingDown.store(false, std::memory_order_relaxed);
        m_ownedLogFilePath.clear();
        m_wideLogFilePath.clear();
        for (auto& c : m_stats) c.store(0, std::memory_order_relaxed);
        m_totalLines.store(0, std::memory_order_relaxed);
        m_totalBytes.store(0, std::memory_order_relaxed);
        m_droppedMessages.store(0, std::memory_order_relaxed);
        m_nextRotationAttempt.store(0, std::memory_order_relaxed);
        if (m_config.enableFile && !OpenLogFile()) m_config.enableFile = false;
        snapshot = m_config;
        logPathSnapshot = m_ownedLogFilePath;
        m_initialized.store(true, std::memory_order_release);
    }
    LogInfo("StormBreaker Logger 已初始化 (级别=%s, 输出=%s%s%s)", LevelToString(snapshot.minLevel),
            snapshot.enableConsole ? "控制台 " : "", snapshot.enableDebugOutput ? "调试输出 " : "", snapshot.enableFile ? "文件" : "");
    if (snapshot.enableFile) {
        LogInfo("日志文件: %s (轮转=%s, 最大%zu MB, 保留%zu个备份)", logPathSnapshot.c_str(),
                snapshot.enableRotation ? "启用" : "禁用", snapshot.maxFileSize / (1024 * 1024), snapshot.maxBackupFiles);
    }
    return true;
}

void Logger::Shutdown() {
    if (!m_initialized.load(std::memory_order_acquire) || m_shuttingDown.exchange(true, std::memory_order_acq_rel)) return;
    LogInfo("Logger 正在关闭: Debug=%llu, Info=%llu, Warning=%llu, Error=%llu, Fatal=%llu, 总计=%llu行/%llu字节/丢弃%llu",
            m_stats[0].load(std::memory_order_relaxed), m_stats[1].load(std::memory_order_relaxed),
            m_stats[2].load(std::memory_order_relaxed), m_stats[3].load(std::memory_order_relaxed),
            m_stats[4].load(std::memory_order_relaxed), m_totalLines.load(std::memory_order_relaxed),
            m_totalBytes.load(std::memory_order_relaxed), m_droppedMessages.load(std::memory_order_relaxed));
    FlushLogs();
    ExclusiveLifecycleGuard lifecycleGuard(m_lifecycleLock);
    m_initialized.store(false, std::memory_order_release);
    CloseLogFile();
    DeleteCriticalSection(&m_criticalSection);
    m_shuttingDown.store(false, std::memory_order_release);
}

bool Logger::IsInitialized() const { return m_initialized.load(std::memory_order_acquire); }

#define SB_LOGGER_LEVEL_METHOD(Name, LevelEnum) \
void Logger::Name(const char* format, ...) { \
    if (!IsInitialized() || LogLevel::LevelEnum < m_minLevel.load(std::memory_order_acquire)) return; \
    va_list args; va_start(args, format); LogV(LogLevel::LevelEnum, format, args); va_end(args); \
}
SB_LOGGER_LEVEL_METHOD(LogDebug, Debug)
SB_LOGGER_LEVEL_METHOD(LogInfo, Info)
SB_LOGGER_LEVEL_METHOD(LogWarning, Warning)
SB_LOGGER_LEVEL_METHOD(LogError, Error)
#undef SB_LOGGER_LEVEL_METHOD

void Logger::Log(LogLevel level, const char* format, ...) {
    if (!IsInitialized() || level < m_minLevel.load(std::memory_order_acquire)) return;
    va_list args; va_start(args, format); LogV(level, format, args); va_end(args);
}

void Logger::LogV(LogLevel level, const char* format, va_list args) {
    if (!IsInitialized() || level < m_minLevel.load(std::memory_order_acquire)) return;
    char msg[MAX_LOG_MESSAGE_SIZE];
    if (_vsnprintf_s(msg, sizeof(msg), _TRUNCATE, format, args) < 0) {
        strcpy_s(msg + sizeof(msg) - 4, 4, "...");
        m_droppedMessages.fetch_add(1, std::memory_order_relaxed);
    }
    WriteLog(level, msg);
    const int idx = static_cast<int>(level);
    if (idx >= 0 && idx < 5) m_stats[idx].fetch_add(1, std::memory_order_relaxed);
    m_totalLines.fetch_add(1, std::memory_order_relaxed);
    m_lastLogTime.store(GetTickCount(), std::memory_order_relaxed);
}

template <typename Fn>
bool Logger::UpdateConfigLocked(Fn&& mutate) {
    SharedLifecycleGuard lifecycleGuard(m_lifecycleLock);
    if (!m_initialized.load(std::memory_order_acquire)) {
        lifecycleGuard.Unlock();
        ExclusiveLifecycleGuard exGuard(m_lifecycleLock);
        if (!m_initialized.load(std::memory_order_acquire)) { mutate(); return false; }
        CsGuard cs(m_criticalSection);
        mutate();
        return true;
    }
    CsGuard cs(m_criticalSection);
    mutate();
    return true;
}

void Logger::SetMinLevel(LogLevel level) {
    if (UpdateConfigLocked([&]() { m_config.minLevel = level; m_minLevel.store(level, std::memory_order_release); })) {
        LogInfo("日志级别已设置为: %s", LevelToString(level));
    }
}

void Logger::SetConfig(const LoggerConfig& config) {
    UpdateConfigLocked([&]() {
        const std::string nextDir = (config.logDirectory && *config.logDirectory) ? config.logDirectory : DEFAULT_LOG_DIRECTORY;
        const std::string nextName = (config.logFileName && *config.logFileName) ? config.logFileName : DEFAULT_LOG_FILENAME;
        const bool reopen = m_config.enableFile != config.enableFile || m_ownedLogDirectory != nextDir || m_ownedLogFileName != nextName;
        m_config = config;
        m_ownedLogDirectory = nextDir; m_ownedLogFileName = nextName;
        m_config.logDirectory = m_ownedLogDirectory.c_str();
        m_config.logFileName = m_ownedLogFileName.c_str();
        m_minLevel.store(m_config.minLevel, std::memory_order_release);
        if (m_initialized.load(std::memory_order_acquire) && reopen) {
            CloseLogFile();
            m_ownedLogFilePath.clear(); m_wideLogFilePath.clear();
            if (m_config.enableFile && !OpenLogFile()) m_config.enableFile = false;
        }
    });
}

LoggerConfig Logger::GetConfig() const {
    SharedLifecycleGuard lifecycleGuard(m_lifecycleLock);
    if (!m_initialized.load(std::memory_order_acquire)) return m_config;
    CsGuard cs(m_criticalSection);
    return m_config;
}

std::string Logger::GetLogFilePath() const {
    SharedLifecycleGuard lifecycleGuard(m_lifecycleLock);
    if (!m_initialized.load(std::memory_order_acquire)) return m_ownedLogFilePath;
    CsGuard cs(m_criticalSection);
    return m_ownedLogFilePath;
}

void Logger::EnableConsoleOutput(bool enable) {
    if (UpdateConfigLocked([&]() { m_config.enableConsole = enable; })) LogInfo("控制台输出: %s", enable ? "启用" : "禁用");
}

void Logger::EnableDebugOutput(bool enable) {
    if (UpdateConfigLocked([&]() { m_config.enableDebugOutput = enable; })) LogInfo("调试输出: %s", enable ? "启用" : "禁用");
}

void Logger::SetFlushImmediate(bool enable) {
    if (UpdateConfigLocked([&]() { m_config.flushImmediate = enable; })) LogInfo("立即刷新: %s", enable ? "启用" : "禁用");
}

void Logger::FlushLogs() {
    SharedLifecycleGuard lifecycleGuard(m_lifecycleLock);
    if (!m_initialized.load(std::memory_order_acquire)) return;
    CsGuard cs(m_criticalSection);
    if (m_logFile != INVALID_HANDLE_VALUE) FlushFileBuffers(m_logFile);
}

const char* Logger::LevelToString(LogLevel level) {
    static constexpr const char* kNames[] = {"DEBUG", "INFO", "WARNING", "ERROR", "FATAL"};
    const int idx = static_cast<int>(level);
    return (idx >= 0 && idx < 5) ? kNames[idx] : "UNKNOWN";
}

const char* Logger::GetTimeStamp() {
    static thread_local char buf[32];
    SYSTEMTIME st{}; GetLocalTime(&st);
    _snprintf_s(buf, sizeof(buf), _TRUNCATE, "%02d:%02d:%02d.%03d", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    return buf;
}

DWORD Logger::GetCurrentThreadId() { return ::GetCurrentThreadId(); }

void Logger::WriteLog(LogLevel level, const char* message) {
    SharedLifecycleGuard lifecycleGuard(m_lifecycleLock);
    if (!m_initialized.load(std::memory_order_acquire)) return;
    CsGuard cs(m_criticalSection);
    if (m_config.enableFile && m_config.enableRotation &&
        m_currentFileSize.load(std::memory_order_relaxed) >= m_config.maxFileSize) {
        const DWORD now = GetTickCount();
        const DWORD retryAt = m_nextRotationAttempt.load(std::memory_order_relaxed);
        if (retryAt == 0 || static_cast<LONG>(now - retryAt) >= 0) {
            CloseLogFile();
            const bool ok = PerformRotation() && OpenLogFile();
            m_nextRotationAttempt.store(ok ? 0u : now + 60000u, std::memory_order_relaxed);
        }
    }
    if (m_config.enableConsole) WriteToConsole(level, message);
    if (m_config.enableDebugOutput) WriteToDebugOutput(level, message);
    if (m_config.enableFile && m_logFile != INVALID_HANDLE_VALUE) WriteToFile(level, message);
    if (m_config.flushImmediate && m_logFile != INVALID_HANDLE_VALUE) FlushFileBuffers(m_logFile);
}

void Logger::WriteToConsole(LogLevel level, const char* message) {
    HANDLE hCon = GetStdHandle(STD_OUTPUT_HANDLE);
    WORD origColor = 7;
    if (hCon != INVALID_HANDLE_VALUE) {
        CONSOLE_SCREEN_BUFFER_INFO ci{};
        if (GetConsoleScreenBufferInfo(hCon, &ci)) origColor = ci.wAttributes;
        static constexpr WORD kColors[] = {
            FOREGROUND_INTENSITY, FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE,
            FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_INTENSITY, FOREGROUND_RED | FOREGROUND_INTENSITY,
            FOREGROUND_RED | BACKGROUND_RED | FOREGROUND_INTENSITY
        };
        const int idx = static_cast<int>(level);
        SetConsoleTextAttribute(hCon, (idx >= 0 && idx < 5) ? kColors[idx] : origColor);
    }
    char buf[MAX_FORMATTED_MESSAGE_SIZE];
    FormatMessage(buf, sizeof(buf), level, message);
    printf("%s\n", buf);
    if (hCon != INVALID_HANDLE_VALUE) SetConsoleTextAttribute(hCon, origColor);
}

void Logger::WriteToDebugOutput(LogLevel level, const char* message) {
    char buf[MAX_FORMATTED_MESSAGE_SIZE];
    FormatMessage(buf, sizeof(buf), level, message);
    strcat_s(buf, sizeof(buf), "\n");
    OutputDebugStringA(buf);
}

void Logger::WriteToFile(LogLevel level, const char* message) {
    if (m_logFile == INVALID_HANDLE_VALUE) return;
    char buf[MAX_FORMATTED_MESSAGE_SIZE];
    FormatMessage(buf, sizeof(buf), level, message);
    strcat_s(buf, sizeof(buf), "\r\n");
    DWORD written = 0;
    if (WriteFile(m_logFile, buf, static_cast<DWORD>(strlen(buf)), &written, nullptr)) {
        m_currentFileSize.fetch_add(written, std::memory_order_relaxed);
        m_totalBytes.fetch_add(written, std::memory_order_relaxed);
    }
}

bool Logger::OpenLogFile() {
    if (m_ownedLogDirectory.empty()) {
        m_ownedLogDirectory = (m_config.logDirectory && *m_config.logDirectory) ? m_config.logDirectory : DEFAULT_LOG_DIRECTORY;
        m_config.logDirectory = m_ownedLogDirectory.c_str();
    }
    if (m_ownedLogFileName.empty()) {
        m_ownedLogFileName = (m_config.logFileName && *m_config.logFileName) ? m_config.logFileName : DEFAULT_LOG_FILENAME;
        m_config.logFileName = m_ownedLogFileName.c_str();
    }
    std::string dir = m_ownedLogDirectory;
    while (!dir.empty() && (dir.back() == '\\' || dir.back() == '/')) {
        if (dir.size() == 3 && dir[1] == ':') break;
        dir.pop_back();
    }
    if (dir.empty()) dir = DEFAULT_LOG_DIRECTORY;
    const std::wstring wideDir = NarrowToWidePath(dir);
    StormBreaker::DiagnosticOutput::EnsureDirectoryTree(wideDir.c_str());

    const bool hasSep = !dir.empty() && (dir.back() == '\\' || dir.back() == '/');
    m_ownedLogFilePath = dir + (hasSep ? "" : "\\") + m_ownedLogFileName;
    m_wideLogFilePath = NarrowToWidePath(m_ownedLogFilePath);
    if (m_wideLogFilePath.empty()) return false;

    m_logFile = CreateFileW(m_wideLogFilePath.c_str(), FILE_APPEND_DATA,
                            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (m_logFile == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz{};
    if (GetFileSizeEx(m_logFile, &sz)) m_currentFileSize.store(static_cast<size_t>(sz.QuadPart), std::memory_order_relaxed);
    return true;
}

void Logger::CloseLogFile() { StormBreaker::DiagnosticOutput::CloseHandleReset(m_logFile, INVALID_HANDLE_VALUE); }

bool Logger::PerformRotation() {
    if (m_wideLogFilePath.empty()) return false;
    const size_t backups = m_config.maxBackupFiles;
    if (backups == 0) return DeleteFileW(m_wideLogFilePath.c_str()) || GetLastError() == ERROR_FILE_NOT_FOUND;

    bool ok = true;
    std::wstring dst = m_wideLogFilePath + L"." + std::to_wstring(backups);
    if (!DeleteFileW(dst.c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND) ok = false;
    auto moveIfPresent = [&](const std::wstring& src, const std::wstring& to) {
        if (GetFileAttributesW(src.c_str()) != INVALID_FILE_ATTRIBUTES && !MoveFileExW(src.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING)) ok = false;
    };
    for (size_t i = backups; i > 1; --i) {
        moveIfPresent(m_wideLogFilePath + L"." + std::to_wstring(i - 1), m_wideLogFilePath + L"." + std::to_wstring(i));
    }
    moveIfPresent(m_wideLogFilePath, m_wideLogFilePath + L".1");
    return ok;
}

void Logger::FormatMessage(char* buffer, size_t bufferSize, LogLevel level, const char* message) {
    char timeStr[32]{}, threadStr[16]{};
    if (m_config.useTimestamp) strcpy_s(timeStr, GetTimeStamp());
    if (m_config.useThreadId) _snprintf_s(threadStr, sizeof(threadStr), _TRUNCATE, "[%lu]", GetCurrentThreadId());
    _snprintf_s(buffer, bufferSize, _TRUNCATE, "%s%s%s[%s] %s",
                m_config.useTimestamp ? timeStr : "", m_config.useTimestamp ? " " : "",
                m_config.useThreadId ? threadStr : "", LevelToString(level), message);
}
