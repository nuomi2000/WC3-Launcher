using System.Diagnostics;
using war3launcherWPF.Services.Interfaces;

namespace war3launcherWPF.Services;

/// <summary>性能監控服務，監控應用程式的記憶體和 CPU 使用情況。</summary>
public class PerformanceMonitorService : IDisposable
{
    private readonly ILogger _logger;
    private readonly Timer _monitorTimer;
    private readonly Process _currentProcess;
    private readonly int _memoryThresholdMB;
    private readonly double _cpuThresholdPercent;
    private long _lastCpuTime;
    private TimeSpan _lastTotalProcessorTime;
    private readonly object _sync = new();
    private bool _disposed;

    public PerformanceMonitorService(ILogger logger, int memoryThresholdMB = 300, double cpuThresholdPercent = 80.0)
    {
        (_logger, _memoryThresholdMB, _cpuThresholdPercent) = (logger, memoryThresholdMB, cpuThresholdPercent);
        _currentProcess = Process.GetCurrentProcess();
        (_lastCpuTime, _lastTotalProcessorTime) = (Stopwatch.GetTimestamp(), _currentProcess.TotalProcessorTime);
        _monitorTimer = new Timer(MonitorPerformance, null, TimeSpan.FromMinutes(1), TimeSpan.FromMinutes(5));
    }

    private void MonitorPerformance(object? state)
    {
        lock (_sync)
        {
            if (_disposed) return;
            try
            {
                _currentProcess.Refresh();
                long memoryUsageMB = _currentProcess.WorkingSet64 / (1024 * 1024);
                if (memoryUsageMB > _memoryThresholdMB)
                    _logger.LogWarning($"記憶體使用過高: {memoryUsageMB} MB (閾值: {_memoryThresholdMB} MB)");

                long currentTime = Stopwatch.GetTimestamp();
                TimeSpan currentCpu = _currentProcess.TotalProcessorTime;
                double totalMsPassed = Stopwatch.GetElapsedTime(_lastCpuTime, currentTime).TotalMilliseconds;
                if (totalMsPassed <= 0) return;
                double cpuPct = (currentCpu - _lastTotalProcessorTime).TotalMilliseconds / (Environment.ProcessorCount * totalMsPassed) * 100.0;
                if (cpuPct > _cpuThresholdPercent)
                    _logger.LogWarning($"CPU 使用率過高: {cpuPct:F1}% (閾值: {_cpuThresholdPercent}%)");

                (_lastCpuTime, _lastTotalProcessorTime) = (currentTime, currentCpu);
                _logger.LogDebug($"性能監控 - 記憶體: {memoryUsageMB} MB, CPU: {cpuPct:F1}%");
            }
            catch (Exception ex) { _logger.LogError($"性能監控失敗: {ex.Message}", ex); }
        }
    }

    public void Dispose()
    {
        lock (_sync)
        {
            if (_disposed) return;
            _disposed = true;
            _monitorTimer.Dispose();
            _currentProcess.Dispose();
        }
    }
}
