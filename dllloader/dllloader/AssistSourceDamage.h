#pragma once
#include "AssistSettings.h"
#include "AssistSourceReloadBase.h"

namespace WfeSourceDamage {
const char* Initialize(const WfeSettings& settings);
void Leaving();
struct ReloadState;
class Reload : public WfeSource::ReloadHandle<Reload, ReloadState> {
public:
    Reload(); ~Reload();
    const char* Prepare(const WfeSettings& settings);
    bool Current() const; bool PublishPrepared(); bool Cancel();
};
}
