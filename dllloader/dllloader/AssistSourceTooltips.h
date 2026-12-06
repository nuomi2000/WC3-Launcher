#pragma once
#include "AssistSettings.h"
#include "AssistSourceReloadBase.h"
#include <map>

namespace WfeSourceTooltips {
using Labels = std::map<std::string, std::string>;
using LabelProvider = Labels(*)();
inline LabelProvider& ActiveLabelProvider() { static LabelProvider provider = nullptr; return provider; }
inline void SetLabelProvider(LabelProvider provider) { ActiveLabelProvider() = provider; }
Labels DefaultLabels();
Labels CurrentLabels();
inline Labels ReloadLabels() {
    if (const auto provider = ActiveLabelProvider()) {
        try { auto fresh = provider(); if (!fresh.empty()) return fresh; } catch (...) {}
    }
    return CurrentLabels();
}
const char* Initialize(const WfeSettings& settings, const Labels& labels = DefaultLabels());
struct ReloadState;
class Reload : public WfeSource::ReloadHandle<Reload, ReloadState> {
public:
    Reload(); ~Reload();
    const char* Prepare(const WfeSettings& settings, const Labels& labels);
    bool Current() const; bool PublishPrepared(); bool Cancel();
};
}
