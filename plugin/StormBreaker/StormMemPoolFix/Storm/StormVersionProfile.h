#pragma once

#include "StormApi.h"

#include <cstddef>

namespace StormVersionProfile {

bool ResolveVerified127a(HMODULE stormModule, StormApi::ResolvedApi* output,
                         wchar_t* failureReason,
                         size_t failureReasonCapacity) noexcept;

} // namespace StormVersionProfile
