#pragma once
#include "third_party/nlohmann/json.hpp"
#include <array>
#include <string>

struct StormBreakerSettings {
    std::string nativeSmallRepair = "search";
    int controlPanelIntervalSeconds = 60;
    bool disableControlPanel = false;
    bool disableDebugConsole = false;
    bool memoryMonitor = false;
    bool telemetry = false;
    std::string profiler = "off";
    bool memorySafety = false;
    bool verboseLogs = false;

    static StormBreakerSettings Parse(const nlohmann::json& value) {
        StormBreakerSettings result;
        if (value.is_null()) return result; // Old configurations have no settings.
        if (!value.is_object()) throw std::runtime_error("StormBreaker must be an object");
        result.nativeSmallRepair = value.value("NativeSmallRepair", result.nativeSmallRepair);
        if (value.contains("ControlPanelIntervalSeconds")) {
            const auto& interval = value["ControlPanelIntervalSeconds"];
            if (!interval.is_number_integer() || interval < 5 || interval > 3600)
                throw std::runtime_error("Invalid StormBreaker interval");
            result.controlPanelIntervalSeconds = interval.get<int>();
        }
        result.disableControlPanel = value.value("DisableControlPanel", false);
        result.disableDebugConsole = value.value("DisableDebugConsole", false);
        result.memoryMonitor = value.value("MemoryMonitor", false);
        result.telemetry = value.value("Telemetry", false);
        result.profiler = value.value("Profiler", result.profiler);
        result.memorySafety = value.value("MemorySafety", false);
        result.verboseLogs = value.value("VerboseLogs", false);
        if ((result.nativeSmallRepair != "off" && result.nativeSmallRepair != "search" && result.nativeSmallRepair != "coalesce") ||
            (result.profiler != "off" && result.profiler != "sampled" && result.profiler != "full") ||
            result.controlPanelIntervalSeconds < 5 || result.controlPanelIntervalSeconds > 3600 ||
            (value.contains("ControlPanelIntervalSeconds") && !value["ControlPanelIntervalSeconds"].is_number_integer()))
            throw std::runtime_error("Invalid StormBreaker settings");
        return result;
    }

    std::array<std::pair<std::string, std::string>, 9> Environment() const {
        return {{
            {"STORMBREAKER_NATIVE_SMALL_REPAIR", nativeSmallRepair},
            {"STORMBREAKER_CONTROL_PANEL_INTERVAL_SECONDS", std::to_string(controlPanelIntervalSeconds)},
            {"STORMBREAKER_DISABLE_CONTROL_PANEL", disableControlPanel ? "1" : "0"},
            {"STORMBREAKER_DISABLE_DEBUG_CONSOLE", disableDebugConsole ? "1" : "0"},
            {"STORMBREAKER_MEMORY_MONITOR", memoryMonitor ? "1" : "0"},
            {"STORMBREAKER_TELEMETRY", telemetry ? "1" : "0"},
            {"STORMBREAKER_PROFILER", profiler},
            {"STORMBREAKER_MEMORY_SAFETY", memorySafety ? "1" : "0"},
            {"STORMBREAKER_VERBOSE_LOG", verboseLogs ? "1" : "0"}
        }};
    }
};
