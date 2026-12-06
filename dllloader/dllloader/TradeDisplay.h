#pragma once
#include "FeatureSettings.h"

namespace TradeDisplay {
// Returns nullptr on success, otherwise a stable diagnostic for the loader log.
const char* Initialize(const TradeDisplaySettings& settings = {});
const char* Reload(const TradeDisplaySettings&);
}
