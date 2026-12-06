#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "LanBroadcastSettings.h"

namespace LanBroadcastBridge {

struct Endpoint {
    uint32_t addrNbo = 0;
    uint16_t portNbo = 0; // 0 means inherit destination port from original sendto
};

bool ParsePeerEndpoint(const std::string& text, uint16_t defaultPortHost, Endpoint& out) noexcept;
bool IsWar3LanSearchPacket(const char* buf, int len) noexcept;
uint32_t ComputeDirectedBroadcastNbo(uint32_t addrNbo, uint32_t maskNbo) noexcept;

const char* Initialize(const LanBroadcastSettings& initial);
void UpdateConfig(const LanBroadcastSettings& settings);
void RequestStop() noexcept;

} // namespace LanBroadcastBridge
