#pragma once
#include <string>
// Optional diagnostics for in-process smart cast, enabled by "SmartCastProbe": true.
// Ctrl+F9 in game writes a labelled snapshot of CGameUI and related frames to <game>\Logs\smartcast-probe.txt.
namespace SmartCastProbe {
const char* Initialize(const std::string& basePath);
}

