#pragma once
#include "pch.h"
#include <Windows.h>
#include <stdint.h>
#include <atomic>
#include <string>

enum class LogLevel : int {
    Debug = 0,
    Info = 1,
    Warning = 2,
    Error = 3,
    Fatal = 4
};

struct LoggerConfig {
    LogLevel    minLevel;
    bool        enableConsole;
    bool        enableDebugOutput;
    bool        enableFile;
    bool        enableRotation;
    size_t      maxFileSize;
    size_t      maxBackupFiles;
    const char* logDirectory;
    const char* logFileName;
    bool        useTimestamp;
    bool        useThreadId;
    bool        flushImmediate;
};

class Logger {
public:
    static Logger& GetInstance();

    bool Initialize(const LoggerConfig& config = GetDefaultConfig());
    void Shutdown();
    bool IsInitialized() const;

    void LogDebug(const char* format, ...);
    void LogInfo(const char* format, ...);
    void LogWarning(const char* format, ...);
    void LogError(const char* format, ...);
    void Log(LogLevel level, const char* format, ...);
    void LogV(LogLevel level, const char* format, va_list args);

    void SetMinLevel(LogLevel level);
    void SetConfig(const LoggerConfig& config);
    LoggerConfig GetConfig() const;
    std::string GetLogFilePath() const;

    void EnableConsoleOutput(bool enable);
    void EnableDebugOutput(bool enable);
    void SetFlushImmediate(bool enable);
    void FlushLogs();

    static LoggerConfig GetDefaultConfig();
    static LoggerConfig GetDebugConfig();
    static LoggerConfig GetReleaseConfig();
    static const char* LevelToString(LogLevel level);
    static const char* GetTimeStamp();
    static DWORD GetCurrentThreadId();

private:
    Logger() = default;
    ~Logger() = default;
    Logger(const Logger&) = delete;
    Logger& operator=(const Logger&) = delete;

    template <typename Fn>
    bool UpdateConfigLocked(Fn&& mutate);

    void WriteLog(LogLevel level, const char* message);
    void WriteToConsole(LogLevel level, const char* message);
    void WriteToDebugOutput(LogLevel level, const char* message);
    void WriteToFile(LogLevel level, const char* message);
    bool OpenLogFile();
    void CloseLogFile();
    bool PerformRotation();
    void FormatMessage(char* buffer, size_t bufferSize, LogLevel level, const char* message);

    LoggerConfig        m_config{ GetDefaultConfig() };
    std::atomic<LogLevel> m_minLevel{ LogLevel::Warning };
    std::atomic<bool>   m_initialized{ false };
    std::atomic<bool>   m_shuttingDown{ false };
    HANDLE              m_logFile{ INVALID_HANDLE_VALUE };
    mutable SRWLOCK     m_lifecycleLock = SRWLOCK_INIT;
    mutable CRITICAL_SECTION m_criticalSection{};

    mutable std::atomic<uint64_t> m_stats[5];
    mutable std::atomic<uint64_t> m_totalLines{ 0 };
    mutable std::atomic<uint64_t> m_totalBytes{ 0 };
    mutable std::atomic<uint64_t> m_droppedMessages{ 0 };
    mutable std::atomic<DWORD>    m_lastLogTime{ 0 };

    std::string m_ownedLogDirectory;
    std::string m_ownedLogFileName;
    std::string m_ownedLogFilePath;
    std::wstring m_wideLogFilePath;
    std::atomic<size_t> m_currentFileSize{ 0 };
    std::atomic<DWORD> m_nextRotationAttempt{ 0 };
};
