#pragma once

inline bool DllLoader::LoadConfiguration() {
    try {
        const auto runtimeDir = JapiEmbeddedRuntime::GetRuntimeDirectory(Widen(m_basePath), false);
        if (!runtimeDir.empty()) {
            const std::wstring overrideWide = (runtimeDir / L"LaunchOverride.config.json").wstring();
            WIN32_FILE_ATTRIBUTE_DATA attr{};
            if (GetFileAttributesExW(overrideWide.c_str(), GetFileExInfoStandard, &attr) &&
                (attr.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) == 0) {
                FILETIME nowFt{};
                GetSystemTimeAsFileTime(&nowFt);
                const uint64_t fileTicks = (static_cast<uint64_t>(attr.ftLastWriteTime.dwHighDateTime) << 32) | attr.ftLastWriteTime.dwLowDateTime;
                const uint64_t nowTicks = (static_cast<uint64_t>(nowFt.dwHighDateTime) << 32) | nowFt.dwLowDateTime;
                // 60 seconds in 100ns FILETIME units; also tolerate slight clock skew up to 5s ahead
                const bool fresh = (nowTicks >= fileTicks && (nowTicks - fileTicks) <= 600'000'000ULL) ||
                                   (fileTicks > nowTicks && (fileTicks - nowTicks) <= 50'000'000ULL);
                if (fresh) {
                    const std::string overrideUtf8 = Narrow(overrideWide);
                    const bool ok = ParseJsonConfig(overrideUtf8);
                    DeleteFileW(overrideWide.c_str());
                    if (ok) {
                        WriteLog(LoaderLogLevel::INFO_LEVEL, "Applied one-shot per-map launch preset configuration override", "CONFIG");
                        return true;
                    }
                } else {
                    DeleteFileW(overrideWide.c_str());
                }
            }
        }
    } catch (...) {}

    std::string configPath = m_basePath + "\\config.json";
    return ParseJsonConfig(configPath);
}

inline uint32_t DllLoader::SettingsStatus() {
    using Result = GameWindowControls::ReloadResult;
    if (CodePatchThreads::fault.load(std::memory_order_acquire)) return static_cast<uint32_t>(Result::RestartRequired);
    if (m_reloadingSettings) return static_cast<uint32_t>(Result::Busy);
    const auto state = m_config.memoryOptimizationEnabled ? StormBreakerRuntime::Status() : 1;
    return static_cast<uint32_t>(state == 2 ? Result::Queued : state == 3 ? Result::Invalid : state == 4 ? Result::RestartRequired : Result::Applied);
}

inline uint32_t DllLoader::InputKeyAvailable(uint32_t chord) {
    if (m_reloadingSettings || WfeSharedCore::Busy() || CodePatchThreads::fault.load(std::memory_order_acquire)) return 0;
    try {
        return HotSettingsKeys::WindowsAvailable(m_config, {chord & 255u, (chord >> 8) & 15u}) ?
            GameWindowControls::InputKeyFree : GameWindowControls::InputKeyReserved;
    } catch (...) {
        return 0;
    }
}

inline uint32_t DllLoader::ReloadSettings() {
    using Result = GameWindowControls::ReloadResult;
    if (m_reloadingSettings || WfeSharedCore::Busy()) return static_cast<uint32_t>(Result::Busy);
    struct Guard {
        bool& value;
        bool active = true;
        Guard(bool& v) : value(v) { value = true; }
        void Release() noexcept { if (active) { value = false; active = false; } }
        ~Guard() { Release(); }
    } guard(m_reloadingSettings);
    try {
        ModuleConfig next;
        if (!ParseJsonConfig(m_basePath + "\\config.json", &next)) return static_cast<uint32_t>(Result::Invalid);
        const auto result = HotSettingsRuntime::Apply(next, m_config);
        if (result.error) {
            WriteLog(LoaderLogLevel::WARNING_LEVEL, result.error, "HOT_SETTINGS");
            return static_cast<uint32_t>(result.restartRequired ? Result::RestartRequired : result.busy ? Result::Busy : Result::Invalid);
        }
        m_config = std::move(next);
        ApplyLoaderLogLevelFromConfig();
        PlayerNameBridge::Sync(m_basePath, m_config.playerName);
        LanBroadcastBridge::UpdateConfig(m_config.lanBroadcast);
        WriteLog(LoaderLogLevel::INFO_LEVEL, "Feature settings and input switches updated; other main switches retained", "HOT_SETTINGS");
        guard.Release();
        return SettingsStatus();
    } catch (...) {
        try { WriteLog(LoaderLogLevel::ERROR_LEVEL, "Live settings update failed", "HOT_SETTINGS"); } catch (...) {}
        return static_cast<uint32_t>(Result::Invalid);
    }
}

inline void DllLoader::ApplyLoaderLogLevelFromConfig() {
    if (m_config.logLevel == "DEBUG" || m_config.enableDebugLog) {
        SetLoaderLogLevel(LoaderLogLevel::DEBUG_LEVEL);
    } else if (m_config.logLevel == "WARNING") {
        SetLoaderLogLevel(LoaderLogLevel::WARNING_LEVEL);
    } else if (m_config.logLevel == "ERROR") {
        SetLoaderLogLevel(LoaderLogLevel::ERROR_LEVEL);
    } else {
        SetLoaderLogLevel(LoaderLogLevel::INFO_LEVEL);
    }
}

inline bool DllLoader::ParseJsonConfig(const std::string& configPath, ModuleConfig* live) {
    auto source = WfeSourceConfig::Read(Widen(configPath));
    if (!source) {
        if (!live && source.failure != WfeSourceConfig::Failure::Open) {
            m_config = ModuleConfig();
            ApplyLoaderLogLevelFromConfig();
        }
        WriteLog(source.failure == WfeSourceConfig::Failure::Open ? LoaderLogLevel::WARNING_LEVEL : LoaderLogLevel::ERROR_LEVEL,
            "Cannot load configuration: " + configPath + ": " + source.error, "CONFIG");
        return false;
    }

    // Parse the complete document, validate it, then commit all settings together.
    try {
        const auto& json = source.snapshot->document;
        ModuleConfig parsed;
        auto read = [&](const char* key, auto& target) {
            auto entry = json.find(key);
            if (entry == json.end()) return;
            entry->get_to(target);
        };
        auto readInt = [&](const char* key, int& target, int minimum, int maximum) {
            auto entry = json.find(key);
            if (entry == json.end()) return;
            if (!entry->is_number_integer() || *entry < minimum || *entry > maximum)
                throw std::runtime_error(std::string("Invalid integer: ") + key + " (allowed " +
                    std::to_string(minimum) + "-" + std::to_string(maximum) + ")");
            target = entry->get<int>();
        };
        if (const auto nameEntry = json.find("Name"); nameEntry != json.end() && !nameEntry->is_null())
            nameEntry->get_to(parsed.playerName);
        read("Cheat", parsed.cheatEnabled);
        parsed.wfe = std::move(source.snapshot->settings);
        read("MapHack", parsed.mapHackEnabled);
        read("ShowUnitInfo", parsed.showUnitInfoEnabled);
        read("PlatformPlayerName", parsed.platformPlayerNameEnabled);
        read("PlatformLocalValues", parsed.platformLocalValuesEnabled);
        read("ShowTrade", parsed.showTradeEnabled);
        read("FullScreenSwitcher", parsed.fullScreenSwitcherEnabled);
        read("EnableDebugLog", parsed.enableDebugLog);
        read("CrashTracking", parsed.crashTrackingEnabled);
        read("MemoryOptimization", parsed.memoryOptimizationEnabled);
        read("LegacyExtensionLoading", parsed.legacyExtensionLoading);
        read("SmartCastProbe", parsed.smartCastProbe);
        if (json.contains("Hotkeys")) parsed.smartCast = SmartCastSettings::Parse(json["Hotkeys"]);
        read("Inv", parsed.smartCast.inventory);
        read("Skill", parsed.smartCast.smartCast);
        readInt("MaxRetries", parsed.maxRetries, 1, 100);
        readInt("RetryDelayMs", parsed.retryDelayMs, 1, 5000);
        read("LogLevel", parsed.logLevel);
        if (const auto reloadKeyEntry = json.find("ReloadSettingsKey"); reloadKeyEntry != json.end() && !reloadKeyEntry->is_null())
            reloadKeyEntry->get_to(parsed.reloadSettingsKey);
        if (json.contains("StormBreaker")) parsed.stormBreaker = StormBreakerSettings::Parse(json["StormBreaker"]);
        if (json.contains("WarcraftHelper")) parsed.warcraftHelper = WarcraftHelperSettings::Parse(json["WarcraftHelper"]);
        if (json.contains("UnitInfo")) parsed.unitInfo = UnitInfoSettings::Parse(json["UnitInfo"]);
        if (json.contains("PlatformSimulation")) parsed.platformSimulation = PlatformSimulationSettings::Parse(json["PlatformSimulation"]);
        if (json.contains("TradeDisplay")) parsed.tradeDisplay = TradeDisplaySettings::Parse(json["TradeDisplay"]);
        if (json.contains("MapReveal")) parsed.mapReveal = MapRevealSettings::Parse(json["MapReveal"]);
        if (json.contains("Fullscreen")) parsed.fullscreen = FullScreenSettings::Parse(json["Fullscreen"]);
        parsed.lanBroadcast = LanBroadcastSettings::Parse(json);
        if (json.contains("SharedFeatures")) parsed.sharedFeatures = SharedFeatureSettings::Parse(json["SharedFeatures"]);
        parsed.sharedFeatures.Apply(parsed.wfe, parsed.warcraftHelper, parsed.unitInfo);
        if (json.contains("SharedChat")) SharedChatSettings::Apply(json["SharedChat"], parsed.wfe, parsed.unitInfo);
        if (json.contains("SharedChat") && json["SharedChat"].is_object())
            for (const auto& row : json["SharedChat"]["Bindings"])
                if (row.at("Backend") == 0 && row.at("enabled").get<bool>())
                    parsed.windowsChatKeys.push_back(HotSettingsKeys::WindowsChatKey(row.at("key").get<std::string>()));
        if (live) HotSettingsRuntime::PreserveSwitches(parsed, m_config);
        if (!parsed.IsValid())
            throw std::runtime_error("Configuration value out of range");
        if (live) {
            *live = std::move(parsed);
            return true;
        }
        m_config = std::move(parsed);
    }
    catch (const std::exception& error) {
        if (!live) {
            m_config = ModuleConfig();
            ApplyLoaderLogLevelFromConfig();
        }
        WriteLog(LoaderLogLevel::ERROR_LEVEL, std::string(live ? "Invalid live configuration, retained previous settings: " : "Invalid configuration, using defaults: ") + error.what(), "CONFIG");
        return false;
    }

    // 應用日誌級別
    ApplyLoaderLogLevelFromConfig();

    const auto logBool = [&](const char* name, bool flag) {
        WriteLog(LoaderLogLevel::INFO_LEVEL, std::string("Config - ") + name + ": " + (flag ? "true" : "false"), "CONFIG");
    };
    const std::pair<const char*, bool> summaryFlags[] = {
        {"Cheat", m_config.cheatEnabled}, {"MapHack", m_config.mapHackEnabled},
        {"ShowUnitInfo", m_config.showUnitInfoEnabled}, {"PlatformPlayerName", m_config.platformPlayerNameEnabled},
        {"PlatformLocalValues", m_config.platformLocalValuesEnabled}, {"ShowTrade", m_config.showTradeEnabled},
        {"FullScreenSwitcher", m_config.fullScreenSwitcherEnabled}, {"LegacyExtensionLoading", m_config.legacyExtensionLoading},
        {"CrashTracking", m_config.crashTrackingEnabled}, {"MemoryOptimization", m_config.memoryOptimizationEnabled},
    };
    for (const auto& [name, flag] : summaryFlags) logBool(name, flag);
    WriteLog(LoaderLogLevel::INFO_LEVEL, "Config - LegacyBilling: " + std::string(m_config.platformSimulation.legacyBilling ? "true" : "false") +
        ", item count: " + std::to_string(m_config.platformSimulation.legacyItemCount) + ", ID filter size: " + std::to_string(m_config.platformSimulation.ItemKeys().size()), "CONFIG");
    WriteLog(LoaderLogLevel::INFO_LEVEL, "Config - MaxRetries: " + std::to_string(m_config.maxRetries) +
        ", RetryDelayMs: " + std::to_string(m_config.retryDelayMs) + ", LogLevel: " + m_config.logLevel, "CONFIG");

    return true;
}
