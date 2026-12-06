#pragma once
#include "AssistSettings.h"

namespace WfeSourceConfig {
constexpr size_t MaximumBytes=1024*1024;
constexpr int MaximumDepth=64;
enum class Failure {None,Open,Read,Format,Settings};
struct Snapshot {
    nlohmann::json document;
    WfeSettings settings;
};
struct Result {
    std::optional<Snapshot> snapshot;
    Failure failure=Failure::None;
    DWORD systemError=0;
    std::string error;
    explicit operator bool() const noexcept{return snapshot.has_value();}
};
// Read one file instance, allowing atomic replacement but denying in-place
// writes during the read. Returns owned, validated data and never applies it.
// A bounded open retry tolerates the brief destination-name gap during backup
// replacement; read, JSON and setting errors are returned without retries.
// A missing Wfe object retains the loader's legacy default-setting semantics.
Result Read(const std::wstring& filePath);
}
