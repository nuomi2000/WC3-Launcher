#pragma once
#include "AssistSettings.h"
#include "AssistSourceReloadBase.h"

namespace WfeSourceHealthText {
const char* Initialize(const WfeSettings& settings);
struct ReloadState;
class Reload : public WfeSource::ReloadHandle<Reload, ReloadState> {
public:
    Reload(); ~Reload();
    const char* Prepare(const WfeSettings& settings);
    bool Current() const; bool PublishPrepared(); bool Cancel();
};
}
