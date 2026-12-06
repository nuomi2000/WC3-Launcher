#pragma once
#include "AssistGameMemory.h"
#include <array>
#include <functional>
#include <string>

namespace WfeSourceFont {
struct Value { std::string path; float height = 0; uint32_t flags = 0; };
inline bool operator==(const Value& a, const Value& b) { return a.path == b.path && a.height == b.height && a.flags == b.flags; }
struct Target { uintptr_t object = 0, parent = 0, parentVtable = 0, handle = 0, font = 0, file = 0, cache = 0; float scale = 0; Value value; };
struct NativeFunctions { uintptr_t acquire = 0, retain = 0, release = 0, clear = 0, refresh = 0, invalidate = 0; };
struct ReferencedFont { uintptr_t handle = 0, font = 0, file = 0; std::string path; uint32_t flags = 0; };
constexpr size_t kMaxPathBytes = 4096;

bool DecodeSimple(const WfeSource::GameImage& image, uintptr_t object, Target& output);
bool InspectNativeFunctions(const WfeSource::GameImage& image, NativeFunctions& output);
bool PreflightReferences(const WfeSource::GameImage& image, uintptr_t object, Target& output);
bool DecodeReferenced(const WfeSource::GameImage& image, uintptr_t handle, ReferencedFont& output);
bool PreflightRender(const WfeSource::GameImage& image, uintptr_t object, Target& output);
bool InspectDefaultFontGetter(const WfeSource::GameImage& image, uintptr_t& output);

class DefaultFontResolver final {
public:
    using Gate = std::function<bool()>;
    DefaultFontResolver() = default;
    DefaultFontResolver(const DefaultFontResolver&) = delete;
    DefaultFontResolver& operator=(const DefaultFontResolver&) = delete;
    bool Initialize(const WfeSource::GameImage& image);
    bool Read(std::string& output, Gate current);
#ifdef WFE_SOURCE_FONT_TESTING
    bool InitializeForTest(uintptr_t getter);
#endif
private:
    bool InitializeWith(const WfeSource::GameImage&, uintptr_t, bool inspect);
    WfeSource::GameImage image_{}; uintptr_t getter_ = 0; DWORD thread_ = 0;
    std::array<BYTE, 146> expectedCode_{}; bool hasExpectedCode_ = false, inspect_ = true, busy_ = false;
};

class Owner final {
public:
    using Gate = std::function<bool(bool restoring)>;
    Owner() = default;
    Owner(const Owner&) = delete; Owner& operator=(const Owner&) = delete;
    Owner(Owner&&) = delete; Owner& operator=(Owner&&) = delete;
    bool Initialize(const WfeSource::GameImage& image, uintptr_t object, Gate current);
    bool Set(const Value& value); bool Restore(); void Retire();
    bool Owns() const { return owned_; }
    bool MatchesApplied(const Value& value) const;
#ifdef WFE_SOURCE_FONT_TESTING
    bool InitializeForTest(const WfeSource::GameImage& image, uintptr_t object, Gate current, const NativeFunctions& functions);
#endif
private:
    bool OnThread() const { return initialized_ && GetCurrentThreadId() == thread_; }
    bool InitializeWith(const WfeSource::GameImage&, uintptr_t, Gate, const NativeFunctions&);
    bool Ready(bool restoring, Target& output); bool SetImpl(const Value&); bool RestoreImpl();
    bool Finish(bool result); bool GiveUp(); bool ReleaseHeld();
    bool ReleaseFont(const ReferencedFont&); bool ReleaseCache(uintptr_t);
    bool Publish(const Target&, const ReferencedFont&, float, bool restoring);
    WfeSource::GameImage image_{}; NativeFunctions functions_{}; Gate current_;
    Target binding_{}, original_{}, written_{}; ReferencedFont held_{}; DWORD thread_ = 0;
    bool initialized_ = false, busy_ = false, owned_ = false, blocked_ = false, retired_ = false, pendingRestore_ = false;
};
}
