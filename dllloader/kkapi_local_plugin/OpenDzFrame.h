#pragma once
// ============================================================================
// OpenDzFrame.h — Clean-Room Open-Source C++17 DzFrame* UI System
// Combines:
//   1. Verified 1.27a Game.dll CGameUI / CLayoutFrame / CFrame / CSimpleFrame /
//      CSimpleRegion / CTextFrame / CSimpleFontString native bindings (matching
//      first-party AssistSourceFrames.cpp, AssistSourceInterface.cpp, AssistSourceFont.cpp)
//   2. Managed fallback / metadata registry ensuring zero crashes for custom
//      tag frames, TOC definitions, layout anchors, UI event scripts, and
//      standalone unit tests without Game.dll.
// ============================================================================
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>
#include "../kkapi/KkapiFastMemory.h"

namespace opendz_frame {

// First-party verified 1.27a Game.dll UI RVAs (consistent with AssistSource*.cpp)
namespace rva127a {
inline constexpr uint32_t kGameUiGlobal      = 0xBE6350u;
inline constexpr uint32_t kGlueUiGlobal      = 0xBE5384u;
inline constexpr uint32_t kChatOpenGlobal    = 0xBDAA14u;
inline constexpr uint32_t kLayoutClearPoints = 0x0BCB50u;
inline constexpr uint32_t kLayoutSetPoint    = 0x0BD8A0u;
inline constexpr uint32_t kLayoutSetAbsPoint = 0x0BD830u;
inline constexpr uint32_t kLayoutUpdate      = 0x0BD630u;
inline constexpr uint32_t kCFrameHide        = 0x0A3430u;
inline constexpr uint32_t kCFrameShow        = 0x0A3BA0u;
inline constexpr uint32_t kCFrameRemove      = 0x0A1870u;
inline constexpr uint32_t kCTextSetText      = 0x0AA130u;
inline constexpr uint32_t kCTextSetFont      = 0x09CE60u;
inline constexpr uint32_t kCSimpleHide       = 0x0B96B0u;
inline constexpr uint32_t kCSimpleShow       = 0x0BA100u;
inline constexpr uint32_t kCRegionHide       = 0x0BF8D0u;
inline constexpr uint32_t kCRegionShow       = 0x0BFA70u;
inline constexpr uint32_t kCFontStrSetFont   = 0x0C0B40u;
inline constexpr uint32_t kVtSimpleTexture   = 0x95CDC4u;
inline constexpr uint32_t kVtSimpleFontStr   = 0x95CE00u;
inline constexpr uint32_t kVtTextFrame       = 0x95B050u;
inline constexpr uint32_t kVtPointAbs        = 0x95D45Cu;
inline constexpr uint32_t kVtPointRel        = 0x95D470u;
} // namespace rva127a

struct FrameAnchor {
    bool valid = false;
    bool absolute = false;
    int32_t relativeFrame = 0;
    int32_t relativePoint = 0;
    float x = 0.0f;
    float y = 0.0f;
};

// Pure C-ABI POD types for cross-DLL (/MT) FrameManager proxy calls.
// Zero STL objects cross the DLL boundary; all heap allocations stay in the owning DLL.
enum OpenDzFrameIntProp : int32_t {
    ODZ_FINT_CLIP = 1,
    ODZ_FINT_IGNORE_TRACK = 2,
    ODZ_FINT_CONTEXT_ID = 3,
    ODZ_FINT_MODEL_COLOR = 4,
    ODZ_FINT_CHILDREN_COUNT = 5,
    ODZ_FINT_VISIBLE = 6,
    ODZ_FINT_ENABLED = 7,
    ODZ_FINT_ALPHA = 8,
    ODZ_FINT_PARENT = 9,
    ODZ_FINT_TEXT_SIZE_LIMIT = 10,
    ODZ_FINT_TEXT_COLOR = 11,
    ODZ_FINT_TEXT_ALIGNMENT = 12,
    ODZ_FINT_VERTEX_COLOR = 13,
    ODZ_FINT_PRIORITY = 14,
    ODZ_FINT_TOOLTIP = 15,
    ODZ_FINT_CAGE_MOUSE = 16,
    ODZ_FINT_FOCUSED = 17,
    ODZ_FINT_GLOBAL_FPS_VISIBLE = 100,
    ODZ_FINT_GLOBAL_FPS_VALUE = 101,
    ODZ_FINT_GLOBAL_MAX_FPS = 102,
    ODZ_FINT_GLOBAL_CLIP_RECT = 103,
    ODZ_FINT_GLOBAL_AUTO_RESET = 104,
};

enum OpenDzFrameFloatProp : int32_t {
    ODZ_FFLOAT_WIDTH = 1,
    ODZ_FFLOAT_HEIGHT = 2,
    ODZ_FFLOAT_SCALE = 3,
    ODZ_FFLOAT_FONT_SPACING = 4,
    ODZ_FFLOAT_MODEL_SIZE = 5,
    ODZ_FFLOAT_MODEL_X = 6,
    ODZ_FFLOAT_MODEL_Y = 7,
    ODZ_FFLOAT_MODEL_Z = 8,
    ODZ_FFLOAT_MODEL_SPEED = 9,
    ODZ_FFLOAT_MODEL_SCALE_X = 10,
    ODZ_FFLOAT_MODEL_SCALE_Y = 11,
    ODZ_FFLOAT_MODEL_SCALE_Z = 12,
    ODZ_FFLOAT_MODEL_ROT_X = 13,
    ODZ_FFLOAT_MODEL_ROT_Y = 14,
    ODZ_FFLOAT_MODEL_ROT_Z = 15,
    ODZ_FFLOAT_VALUE = 16,
};

enum OpenDzFrameStrProp : int32_t {
    ODZ_FSTR_TEXT = 1,
    ODZ_FSTR_NAME = 2,
    ODZ_FSTR_MODEL = 3,
    ODZ_FSTR_TEXTURE = 4,
};

struct OpenDzFrameAnchorPod {
    int32_t valid;
    int32_t absolute;
    int32_t relativeFrame;
    int32_t relativePoint;
    float x;
    float y;
};

using OpenDzFrameScriptCallback = void(__cdecl*)(const char* funcName, uint32_t codeHandle, void* userData);

inline uint32_t CopyStringToCAbiBuf(const std::string& src, char* outBuf, uint32_t bufCap) noexcept {
    const uint32_t len = static_cast<uint32_t>(src.size());
    if (outBuf && bufCap > 0u) {
        const uint32_t maxCopy = bufCap - 1u;
        const uint32_t copyLen = (len < maxCopy) ? len : maxCopy;
        if (copyLen > 0u) {
            std::memcpy(outBuf, src.data(), copyLen);
        }
        outBuf[copyLen] = '\0';
    }
    return len;
}

struct FrameScriptBinding {
    std::string funcName;
    uint32_t codeHandle = 0u;
    bool sync = false;
    bool block = false;
};

struct FrameRecord {
    int32_t handle = 0;
    uintptr_t nativePtr = 0u;
    std::string name;
    std::string typeName;
    std::string templateName;
    int32_t contextId = 0;
    int32_t parentHandle = 0;
    int32_t tooltipHandle = 0;
    int32_t priority = 0;
    bool visible = true;
    bool enabled = true;
    bool focused = false;
    bool clip = false;
    bool ignoreTrack = false;
    bool cageMouse = false;
    int32_t alpha = 255;
    int32_t vertexColor = static_cast<int32_t>(0xFFFFFFFFu);
    int32_t textColor = static_cast<int32_t>(0xFFFFFFFFu);
    int32_t textAlignment = 0;
    int32_t textSizeLimit = 1024;
    float fontSpacing = 0.0f;
    float scale = 1.0f;
    float width = 0.04f;
    float height = 0.04f;
    float value = 0.0f;
    float minValue = 0.0f;
    float maxValue = 100.0f;
    float stepValue = 1.0f;
    std::string text;
    std::string texture;
    std::string model;
    std::string fontPath;
    float fontSize = 0.013f;
    int32_t fontFlags = 0;
    std::array<float, 4> texCoord{ 0.0f, 1.0f, 0.0f, 1.0f };
    std::array<FrameAnchor, 9> anchors{};
    std::vector<int32_t> children;
    // Key = eventId (1=CLICK, 2=MOUSE_ENTER, 3=MOUSE_LEAVE, 4=MOUSE_UP, 5=MOUSE_DOWN, 6=MOUSE_WHEEL, 7=CHECKBOX_CHECKED, ...)
    std::unordered_map<int32_t, FrameScriptBinding> scripts;

    // 3D Model sub-properties (KKPRE.j)
    float modelSize = 1.0f;
    float modelX = 0.0f, modelY = 0.0f, modelZ = 0.0f;
    float modelSpeed = 1.0f;
    float modelScaleX = 1.0f, modelScaleY = 1.0f, modelScaleZ = 1.0f;
    float modelRotX = 0.0f, modelRotY = 0.0f, modelRotZ = 0.0f;
    int32_t modelColor = static_cast<int32_t>(0xFFFFFFFFu);
};

// Safe memory probe helpers for War3 1.27a live UI objects
inline bool SafeReadPtr(uintptr_t addr, uintptr_t& out) noexcept {
    out = 0u;
    if (addr < 0x10000u || kkapi_fast_mem::FastSafeIsBadReadPtr(reinterpret_cast<const void*>(addr), sizeof(uintptr_t))) {
        return false;
    }
    __try {
        out = *reinterpret_cast<const uintptr_t*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out = 0u;
        return false;
    }
}

inline bool SafeReadU32(uintptr_t addr, uint32_t& out) noexcept {
    out = 0u;
    if (addr < 0x10000u || kkapi_fast_mem::FastSafeIsBadReadPtr(reinterpret_cast<const void*>(addr), sizeof(uint32_t))) {
        return false;
    }
    __try {
        out = *reinterpret_cast<const uint32_t*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out = 0u;
        return false;
    }
}

inline bool SafeReadF32(uintptr_t addr, float& out) noexcept {
    out = 0.0f;
    if (addr < 0x10000u || kkapi_fast_mem::FastSafeIsBadReadPtr(reinterpret_cast<const void*>(addr), sizeof(float))) {
        return false;
    }
    __try {
        out = *reinterpret_cast<const float*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out = 0.0f;
        return false;
    }
}

inline bool SafeWriteF32(uintptr_t addr, float val) noexcept {
    if (addr < 0x10000u || !std::isfinite(val)) return false;
    if (kkapi_fast_mem::FastSafeIsBadReadPtr(reinterpret_cast<const void*>(addr), sizeof(float))) {
        return false;
    }
    __try {
        *reinterpret_cast<float*>(addr) = val;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Verified 1.27a CLayoutFrame body resolution (same rule as AssistSourceInterfaceLayout.h)
inline uintptr_t Resolve127aLayoutBody(uintptr_t gameBase, uintptr_t obj, bool& outIsCFrame, bool& outIsRegion) noexcept {
    outIsCFrame = false;
    outIsRegion = false;
    if (!gameBase || obj < 0x10000u) return 0u;
    uintptr_t vt = 0u;
    if (!SafeReadPtr(obj, vt) || vt < gameBase) return 0u;
    if (vt == gameBase + rva127a::kVtSimpleTexture || vt == gameBase + rva127a::kVtSimpleFontStr) {
        outIsRegion = true;
        return obj;
    }
    uintptr_t selfCheck = 0u;
    if (SafeReadPtr(obj + 0x44u, selfCheck) && selfCheck == obj) {
        outIsCFrame = true;
        return obj + 0xB4u;
    }
    uint32_t anchorCount = 0u;
    if (SafeReadU32(obj + 4u, anchorCount) && anchorCount == 9u) {
        return obj;
    }
    return 0u;
}

class FrameManager {
public:
    static constexpr int32_t kManagedHandleBase = 0x50000000;

    void Reset() {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_frames.clear();
        m_nameIndex.clear();
        m_loadedTocs.clear();
        m_updateCallbacks.clear();
        m_uiEventStack.clear();
        m_nextHandle = kManagedHandleBase + 1;
        m_originalAutoReset = true;
        m_clipRectEnabled = false;
        m_fpsVisible = false;
        m_maxFps = 0;
        m_lastFpsTick = 0u;
        m_frameCounter = 0u;
        m_measuredFps = 60;
    }

    static std::string MakeNameKey(const char* name, int32_t contextId) {
        return std::string(name ? name : "") + "#" + std::to_string(contextId);
    }

    // ---- Native 1.27a Game.dll UI Helpers ----
    static uintptr_t GetGameUiNative(uintptr_t gameBase) noexcept {
        if (!gameBase) return 0u;
        uintptr_t ui = 0u;
        return SafeReadPtr(gameBase + rva127a::kGameUiGlobal, ui) && ui >= 0x10000u ? ui : 0u;
    }

    static uintptr_t GetGlueUiNative(uintptr_t gameBase) noexcept {
        if (!gameBase) return 0u;
        uintptr_t ui = 0u;
        return SafeReadPtr(gameBase + rva127a::kGlueUiGlobal, ui) && ui >= 0x10000u ? ui : 0u;
    }

    static bool IsChatBoxOpenNative(uintptr_t gameBase) noexcept {
        if (!gameBase) return false;
        uint32_t state = 0u;
        if (SafeReadU32(gameBase + rva127a::kChatOpenGlobal, state) && state == 1u) return true;
        const uintptr_t ui = GetGameUiNative(gameBase);
        uintptr_t chat = 0u;
        uint32_t open = 0u;
        if (ui && SafeReadPtr(ui + 0x3FCu, chat) && chat >= 0x10000u && SafeReadU32(chat + 0x1DCu, open)) {
            return open != 0u;
        }
        return false;
    }

    static uintptr_t GetBuiltinGameUiSlot(uintptr_t gameBase, uint32_t uiOffset) noexcept {
        const uintptr_t ui = GetGameUiNative(gameBase);
        if (!ui) return 0u;
        uintptr_t child = 0u;
        return SafeReadPtr(ui + uiOffset, child) && child >= 0x10000u ? child : 0u;
    }

    static uintptr_t GetCommandBarButtonNative(uintptr_t gameBase, int32_t row, int32_t col) noexcept {
        if (row < 0 || col < 0 || row >= 3 || col >= 4) return 0u;
        const uintptr_t grid = GetBuiltinGameUiSlot(gameBase, 0x3C8u);
        if (!grid) return 0u;
        uint32_t rows = 0u, cols = 0u;
        uintptr_t vecs = 0u;
        if (!SafeReadU32(grid + 0x124u, rows) || !SafeReadU32(grid + 0x128u, cols) ||
            !SafeReadPtr(grid + 0x154u, vecs) || static_cast<uint32_t>(row) >= rows ||
            static_cast<uint32_t>(col) >= cols || vecs < 0x10000u) {
            return 0u;
        }
        uintptr_t rowData = 0u;
        uint32_t rowCount = 0u;
        const uintptr_t rowHeader = vecs + static_cast<size_t>(row) * 0x10u;
        if (!SafeReadU32(rowHeader + 4u, rowCount) || !SafeReadPtr(rowHeader + 8u, rowData) ||
            static_cast<uint32_t>(col) >= rowCount || rowData < 0x10000u) {
            return 0u;
        }
        uintptr_t btn = 0u;
        return SafeReadPtr(rowData + static_cast<size_t>(col) * sizeof(uintptr_t), btn) ? btn : 0u;
    }

    static uintptr_t GetHeroBarButtonNative(uintptr_t gameBase, int32_t index) noexcept {
        if (index < 0 || index >= 7) return 0u;
        const uintptr_t grid = GetBuiltinGameUiSlot(gameBase, 0x3DCu);
        if (!grid) return 0u;
        uint32_t rows = 0u, cols = 0u;
        uintptr_t vecs = 0u;
        if (!SafeReadU32(grid + 0x124u, rows) || !SafeReadU32(grid + 0x128u, cols) ||
            !SafeReadPtr(grid + 0x154u, vecs) || vecs < 0x10000u || rows == 0u || cols == 0u) {
            return 0u;
        }
        const uint32_t r = static_cast<uint32_t>(index) / cols;
        const uint32_t c = static_cast<uint32_t>(index) % cols;
        if (r >= rows) return 0u;
        uintptr_t rowData = 0u;
        uint32_t rowCount = 0u;
        const uintptr_t rowHeader = vecs + static_cast<size_t>(r) * 0x10u;
        if (!SafeReadU32(rowHeader + 4u, rowCount) || !SafeReadPtr(rowHeader + 8u, rowData) ||
            c >= rowCount || rowData < 0x10000u) {
            return 0u;
        }
        uintptr_t btn = 0u;
        return SafeReadPtr(rowData + static_cast<size_t>(c) * sizeof(uintptr_t), btn) ? btn : 0u;
    }

    static uintptr_t GetHeroBarChildNative(uintptr_t gameBase, int32_t index, uint32_t childOffset) noexcept {
        const uintptr_t btn = GetHeroBarButtonNative(gameBase, index);
        if (!btn) return 0u;
        uintptr_t child = 0u;
        return SafeReadPtr(btn + childOffset, child) && child >= 0x10000u ? child : 0u;
    }

    static uintptr_t GetItemBarButtonNative(uintptr_t gameBase, int32_t index) noexcept {
        if (index < 0 || index >= 6) return 0u;
        const uintptr_t info = GetBuiltinGameUiSlot(gameBase, 0x3C4u);
        uintptr_t inv = 0u;
        if (!info || !SafeReadPtr(info + 0x148u, inv) || inv < 0x10000u) return 0u;
        uint32_t count = 0u;
        uintptr_t arr = 0u;
        if (!SafeReadU32(inv + 0x12Cu, count) || !SafeReadPtr(inv + 0x130u, arr) ||
            static_cast<uint32_t>(index) >= count || arr < 0x10000u) {
            return 0u;
        }
        uintptr_t btn = 0u;
        return SafeReadPtr(arr + static_cast<size_t>(index) * 8u + 4u, btn) ? btn : 0u;
    }

    static uintptr_t GetUpperButtonNative(uintptr_t gameBase, int32_t index) noexcept {
        static constexpr uint32_t kUpperOffs[4] = { 0x138u, 0x130u, 0x134u, 0x160u };
        if (index < 0 || index >= 4) return 0u;
        const uintptr_t bar = GetBuiltinGameUiSlot(gameBase, 0x3D0u);
        if (!bar) return 0u;
        uintptr_t btn = 0u;
        return SafeReadPtr(bar + kUpperOffs[index], btn) && btn >= 0x10000u ? btn : 0u;
    }

    static uintptr_t GetMinimapButtonNative(uintptr_t gameBase, int32_t index) noexcept {
        if (index < 0 || index >= 5) return 0u;
        return GetBuiltinGameUiSlot(gameBase, 0x408u + static_cast<uint32_t>(index) * 4u);
    }

    // ---- Native 1.27a Mutation Primitives (SEH-guarded, verified offsets) ----
    static bool TryShowNative(uintptr_t gameBase, uintptr_t obj, bool show) noexcept {
        bool isCFrame = false, isRegion = false;
        const uintptr_t body = Resolve127aLayoutBody(gameBase, obj, isCFrame, isRegion);
        if (!body) return false;
        uintptr_t vt = 0u;
        if (!SafeReadPtr(obj, vt) || vt < gameBase) return false;
        __try {
            if (isRegion) {
                const uintptr_t fn = gameBase + (show ? rva127a::kCRegionShow : rva127a::kCRegionHide);
                reinterpret_cast<void(__thiscall*)(uintptr_t)>(fn)(obj);
                return true;
            }
            if (isCFrame) {
                uintptr_t fn = 0u;
                if (SafeReadPtr(vt + (show ? 0xD4u : 0xD0u), fn) && fn >= gameBase) {
                    reinterpret_cast<void(__thiscall*)(uintptr_t)>(fn)(obj);
                    return true;
                }
            } else {
                uintptr_t fn = 0u;
                if (SafeReadPtr(vt + (show ? 0x68u : 0x64u), fn) && fn >= gameBase) {
                    reinterpret_cast<void(__thiscall*)(uintptr_t)>(fn)(obj);
                    return true;
                }
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
        return false;
    }

    static bool TryIsVisibleNative(uintptr_t gameBase, uintptr_t obj, bool& outVis) noexcept {
        bool isCFrame = false, isRegion = false;
        const uintptr_t body = Resolve127aLayoutBody(gameBase, obj, isCFrame, isRegion);
        if (!body) return false;
        uint32_t val = 0u;
        if (isRegion) {
            if (!SafeReadU32(obj + 0x7Cu, val)) return false;
            outVis = (val & 1u) != 0u;
            return true;
        }
        if (isCFrame) {
            if (!SafeReadU32(obj + 0xB0u, val)) return false;
            outVis = (val & 1u) == 0u;
            return true;
        }
        if (!SafeReadU32(body + 0x94u, val) || val > 1u) return false;
        outVis = (val != 0u);
        return true;
    }

    static bool TryClearAllPointsNative(uintptr_t gameBase, uintptr_t obj) noexcept {
        bool isCFrame = false, isRegion = false;
        const uintptr_t body = Resolve127aLayoutBody(gameBase, obj, isCFrame, isRegion);
        if (!body) return false;
        __try {
            reinterpret_cast<void(__thiscall*)(uintptr_t, uint32_t)>(gameBase + rva127a::kLayoutClearPoints)(body, 1u);
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }

    static bool TrySetPointNative(
        uintptr_t gameBase, uintptr_t obj, uint32_t pt, uintptr_t relObj, uint32_t relPt, float x, float y) noexcept {
        if (pt > 8u || relPt > 8u || !std::isfinite(x) || !std::isfinite(y)) return false;
        bool isCFrame = false, isRegion = false, relCFrame = false, relRegion = false;
        const uintptr_t body = Resolve127aLayoutBody(gameBase, obj, isCFrame, isRegion);
        const uintptr_t relBody = Resolve127aLayoutBody(gameBase, relObj, relCFrame, relRegion);
        if (!body || !relBody) return false;
        __try {
            reinterpret_cast<void(__thiscall*)(uintptr_t, uint32_t, uintptr_t, uint32_t, float, float, uint32_t)>(
                gameBase + rva127a::kLayoutSetPoint)(body, pt, relBody, relPt, x, y, 1u);
            reinterpret_cast<void(__thiscall*)(uintptr_t, uint32_t)>(gameBase + rva127a::kLayoutUpdate)(body, 1u);
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }

    static bool TrySetAbsolutePointNative(
        uintptr_t gameBase, uintptr_t obj, uint32_t pt, float x, float y) noexcept {
        if (pt > 8u || !std::isfinite(x) || !std::isfinite(y)) return false;
        bool isCFrame = false, isRegion = false;
        const uintptr_t body = Resolve127aLayoutBody(gameBase, obj, isCFrame, isRegion);
        if (!body) return false;
        __try {
            reinterpret_cast<void(__thiscall*)(uintptr_t, uint32_t, float, float, uint32_t)>(
                gameBase + rva127a::kLayoutSetAbsPoint)(body, pt, x, y, 1u);
            reinterpret_cast<void(__thiscall*)(uintptr_t, uint32_t)>(gameBase + rva127a::kLayoutUpdate)(body, 1u);
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }

    static bool TrySetSizeNative(uintptr_t gameBase, uintptr_t obj, float w, float h) noexcept {
        if (!std::isfinite(w) || !std::isfinite(h) || w < 0.0f || h < 0.0f) return false;
        bool isCFrame = false, isRegion = false;
        const uintptr_t body = Resolve127aLayoutBody(gameBase, obj, isCFrame, isRegion);
        if (!body) return false;
        if (!SafeWriteF32(body + 0x58u, w) || !SafeWriteF32(body + 0x5Cu, h)) return false;
        __try {
            reinterpret_cast<void(__thiscall*)(uintptr_t, uint32_t)>(gameBase + rva127a::kLayoutUpdate)(body, 1u);
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }

    static bool TrySetScaleNative(uintptr_t gameBase, uintptr_t obj, float scale) noexcept {
        if (!std::isfinite(scale) || scale <= 0.0f) return false;
        bool isCFrame = false, isRegion = false;
        const uintptr_t body = Resolve127aLayoutBody(gameBase, obj, isCFrame, isRegion);
        if (!body) return false;
        if (!SafeWriteF32(body + 0x60u, scale)) return false;
        __try {
            reinterpret_cast<void(__thiscall*)(uintptr_t, uint32_t)>(gameBase + rva127a::kLayoutUpdate)(body, 1u);
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }

    static bool TryEditBlackBordersNative(uintptr_t gameBase, float upperHeight, float bottomHeight) noexcept {
        if (!std::isfinite(upperHeight) || !std::isfinite(bottomHeight)) return false;
        const uintptr_t ui = GetGameUiNative(gameBase);
        const uintptr_t world = GetBuiltinGameUiSlot(gameBase, 0x3BCu);
        if (!ui || !world) return false;
        TryClearAllPointsNative(gameBase, world);
        const bool okTop = TrySetPointNative(gameBase, world, 2u, ui, 2u, 0.0f, -upperHeight);
        const bool okBot = TrySetPointNative(gameBase, world, 6u, ui, 6u, 0.0f, bottomHeight);
        return okTop && okBot;
    }

    static void HideInterfaceNative(uintptr_t gameBase) noexcept {
        const uintptr_t ui = GetGameUiNative(gameBase);
        if (!ui) return;
        static constexpr uint32_t kHideOffsets[] = {
            0x3D0u, 0x3CCu, 0x3E4u, 0x3E8u, 0x3ECu, 0x428u, 0x3F4u,
            0x408u, 0x40Cu, 0x410u, 0x414u, 0x418u, 0x3E0u, 0x3DCu,
            0x3F8u, 0x3C0u, 0x3C8u, 0x3C4u
        };
        for (uint32_t off : kHideOffsets) {
            const uintptr_t child = GetBuiltinGameUiSlot(gameBase, off);
            if (child) TryShowNative(gameBase, child, false);
        }
        TryEditBlackBordersNative(gameBase, 0.0f, 0.0f);
    }

    // ---- Managed Frame Registry Operations ----
    bool LoadToc(const char* tocPath) {
        if (!tocPath || !*tocPath) return false;
        std::lock_guard<std::mutex> lock(m_mutex);
        m_loadedTocs.push_back(tocPath);
        return true;
    }

    int32_t CreateManagedFrame(
        const char* typeName,
        const char* name,
        int32_t parentHandle,
        const char* templateName,
        int32_t contextId) {
        std::lock_guard<std::mutex> lock(m_mutex);
        const int32_t h = m_nextHandle++;
        FrameRecord rec{};
        rec.handle = h;
        rec.typeName = typeName ? typeName : "FRAME";
        rec.name = name ? name : ("OpenDzFrame_" + std::to_string(h));
        rec.templateName = templateName ? templateName : "";
        rec.parentHandle = parentHandle;
        rec.contextId = contextId;
        m_frames[h] = rec;
        if (!rec.name.empty()) {
            m_nameIndex[MakeNameKey(rec.name.c_str(), contextId)] = h;
        }
        if (auto pit = m_frames.find(parentHandle); pit != m_frames.end()) {
            pit->second.children.push_back(h);
        }
        return h;
    }

    void DestroyFrame(uintptr_t gameBase, int32_t handle) {
        if (!handle) return;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            auto it = m_frames.find(handle);
            if (it != m_frames.end()) {
                if (!it->second.name.empty()) {
                    m_nameIndex.erase(MakeNameKey(it->second.name.c_str(), it->second.contextId));
                }
                if (auto pit = m_frames.find(it->second.parentHandle); pit != m_frames.end()) {
                    auto& ch = pit->second.children;
                    ch.erase(std::remove(ch.begin(), ch.end(), handle), ch.end());
                }
                m_frames.erase(it);
                return;
            }
        }
        // Native CFrame destroy (only for valid native non-root pointers)
        if (gameBase && static_cast<uintptr_t>(static_cast<uint32_t>(handle)) >= 0x10000u &&
            handle < kManagedHandleBase) {
            const uintptr_t obj = static_cast<uintptr_t>(static_cast<uint32_t>(handle));
            if (obj != GetGameUiNative(gameBase)) {
                TryShowNative(gameBase, obj, false);
            }
        }
    }

    int32_t FindByName(const char* name, int32_t contextId) {
        if (!name || !*name) return 0;
        std::lock_guard<std::mutex> lock(m_mutex);
        auto it = m_nameIndex.find(MakeNameKey(name, contextId));
        if (it != m_nameIndex.end()) return it->second;
        // Fallback: contextId 0
        if (contextId != 0) {
            auto it0 = m_nameIndex.find(MakeNameKey(name, 0));
            if (it0 != m_nameIndex.end()) return it0->second;
        }
        return 0;
    }

    bool IsManagedHandle(int32_t handle) const noexcept {
        return handle > kManagedHandleBase;
    }

    template <typename Fn>
    bool MutateRecord(int32_t handle, Fn&& fn) {
        if (!handle) return false;
        std::lock_guard<std::mutex> lock(m_mutex);
        auto it = m_frames.find(handle);
        if (it == m_frames.end()) {
            // Auto-attach metadata record for native War3 UI frame pointers so getters stay consistent!
            FrameRecord rec{};
            rec.handle = handle;
            rec.nativePtr = static_cast<uintptr_t>(static_cast<uint32_t>(handle));
            it = m_frames.emplace(handle, std::move(rec)).first;
        }
        fn(it->second);
        return true;
    }

    template <typename R, typename Fn>
    R ReadRecord(int32_t handle, R fallback, Fn&& fn) const {
        if (!handle) return fallback;
        std::lock_guard<std::mutex> lock(m_mutex);
        auto it = m_frames.find(handle);
        if (it == m_frames.end()) return fallback;
        return fn(it->second);
    }

    // ---- Show / Anchor / Size / Text / Script Helpers ----
    void ShowFrame(uintptr_t gameBase, int32_t handle, bool show) {
        if (!handle) return;
        MutateRecord(handle, [&](FrameRecord& r) { r.visible = show; });
        if (!IsManagedHandle(handle) && gameBase) {
            TryShowNative(gameBase, static_cast<uintptr_t>(static_cast<uint32_t>(handle)), show);
        }
    }

    bool IsFrameVisible(uintptr_t gameBase, int32_t handle) const {
        if (!handle) return false;
        if (!IsManagedHandle(handle) && gameBase) {
            bool vis = false;
            if (TryIsVisibleNative(gameBase, static_cast<uintptr_t>(static_cast<uint32_t>(handle)), vis)) {
                return vis;
            }
        }
        return ReadRecord<bool>(handle, false, [](const FrameRecord& r) { return r.visible; });
    }

    void ClearAllPoints(uintptr_t gameBase, int32_t handle) {
        if (!handle) return;
        MutateRecord(handle, [](FrameRecord& r) { r.anchors = {}; });
        if (!IsManagedHandle(handle) && gameBase) {
            TryClearAllPointsNative(gameBase, static_cast<uintptr_t>(static_cast<uint32_t>(handle)));
        }
    }

    void SetPoint(uintptr_t gameBase, int32_t handle, int32_t pt, int32_t relFrame, int32_t relPt, float x, float y) {
        if (!handle || pt < 0 || pt > 8 || relPt < 0 || relPt > 8) return;
        MutateRecord(handle, [&](FrameRecord& r) {
            r.anchors[static_cast<size_t>(pt)] = { true, false, relFrame, relPt, x, y };
        });
        if (!IsManagedHandle(handle) && !IsManagedHandle(relFrame) && gameBase) {
            TrySetPointNative(
                gameBase,
                static_cast<uintptr_t>(static_cast<uint32_t>(handle)),
                static_cast<uint32_t>(pt),
                static_cast<uintptr_t>(static_cast<uint32_t>(relFrame)),
                static_cast<uint32_t>(relPt),
                x, y);
        }
    }

    void SetAbsolutePoint(uintptr_t gameBase, int32_t handle, int32_t pt, float x, float y) {
        if (!handle || pt < 0 || pt > 8) return;
        MutateRecord(handle, [&](FrameRecord& r) {
            r.anchors[static_cast<size_t>(pt)] = { true, true, 0, 0, x, y };
        });
        if (!IsManagedHandle(handle) && gameBase) {
            TrySetAbsolutePointNative(
                gameBase,
                static_cast<uintptr_t>(static_cast<uint32_t>(handle)),
                static_cast<uint32_t>(pt),
                x, y);
        }
    }

    void SetAllPoints(uintptr_t gameBase, int32_t handle, int32_t relFrame) {
        ClearAllPoints(gameBase, handle);
        SetPoint(gameBase, handle, 0, relFrame, 0, 0.0f, 0.0f);
        SetPoint(gameBase, handle, 8, relFrame, 8, 0.0f, 0.0f);
    }

    void SetSize(uintptr_t gameBase, int32_t handle, float w, float h) {
        if (!handle || !std::isfinite(w) || !std::isfinite(h)) return;
        MutateRecord(handle, [&](FrameRecord& r) { r.width = w; r.height = h; });
        if (!IsManagedHandle(handle) && gameBase) {
            TrySetSizeNative(gameBase, static_cast<uintptr_t>(static_cast<uint32_t>(handle)), w, h);
        }
    }

    float GetWidth(uintptr_t gameBase, int32_t handle) const {
        if (!handle) return 0.0f;
        if (!IsManagedHandle(handle) && gameBase) {
            bool c = false, r = false;
            const uintptr_t body = Resolve127aLayoutBody(gameBase, static_cast<uintptr_t>(static_cast<uint32_t>(handle)), c, r);
            float w = 0.0f;
            if (body && SafeReadF32(body + 0x58u, w) && std::isfinite(w)) return w;
        }
        return ReadRecord<float>(handle, 0.0f, [](const FrameRecord& r) { return r.width; });
    }

    float GetHeight(uintptr_t gameBase, int32_t handle) const {
        if (!handle) return 0.0f;
        if (!IsManagedHandle(handle) && gameBase) {
            bool c = false, r = false;
            const uintptr_t body = Resolve127aLayoutBody(gameBase, static_cast<uintptr_t>(static_cast<uint32_t>(handle)), c, r);
            float h = 0.0f;
            if (body && SafeReadF32(body + 0x5Cu, h) && std::isfinite(h)) return h;
        }
        return ReadRecord<float>(handle, 0.0f, [](const FrameRecord& r) { return r.height; });
    }

    void SetScale(uintptr_t gameBase, int32_t handle, float scale) {
        if (!handle || !std::isfinite(scale) || scale <= 0.0f) return;
        MutateRecord(handle, [&](FrameRecord& r) { r.scale = scale; });
        if (!IsManagedHandle(handle) && gameBase) {
            TrySetScaleNative(gameBase, static_cast<uintptr_t>(static_cast<uint32_t>(handle)), scale);
        }
    }

    static void TrySetTextNative(uintptr_t gameBase, uintptr_t obj, const char* text) noexcept {
        if (!gameBase || obj < 0x10000u || !text) return;
        uintptr_t vt = 0u;
        if (SafeReadPtr(obj, vt) && vt == gameBase + rva127a::kVtTextFrame) {
            __try {
                reinterpret_cast<void(__thiscall*)(uintptr_t, const char*)>(gameBase + rva127a::kCTextSetText)(obj, text);
            } __except (EXCEPTION_EXECUTE_HANDLER) {}
        }
    }

    static void TrySetFontNative(uintptr_t gameBase, uintptr_t obj, const char* fontPath, float height, int32_t flags) noexcept {
        if (!gameBase || obj < 0x10000u || !fontPath) return;
        uintptr_t vt = 0u;
        if (SafeReadPtr(obj, vt)) {
            __try {
                if (vt == gameBase + rva127a::kVtTextFrame) {
                    reinterpret_cast<void(__thiscall*)(uintptr_t, const char*, float, uint32_t)>(
                        gameBase + rva127a::kCTextSetFont)(obj, fontPath, height, static_cast<uint32_t>(flags));
                } else if (vt == gameBase + rva127a::kVtSimpleFontStr) {
                    reinterpret_cast<void(__thiscall*)(uintptr_t, const char*, float, uint32_t)>(
                        gameBase + rva127a::kCFontStrSetFont)(obj, fontPath, height, static_cast<uint32_t>(flags));
                }
            } __except (EXCEPTION_EXECUTE_HANDLER) {}
        }
    }

    void SetText(uintptr_t gameBase, int32_t handle, const char* text) {
        if (!handle) return;
        const std::string s = text ? text : "";
        MutateRecord(handle, [&](FrameRecord& r) { r.text = s; });
        if (!IsManagedHandle(handle) && gameBase) {
            TrySetTextNative(gameBase, static_cast<uintptr_t>(static_cast<uint32_t>(handle)), s.c_str());
        }
    }

    void SetFont(uintptr_t gameBase, int32_t handle, const char* fontPath, float height, int32_t flags) {
        if (!handle || !fontPath || !std::isfinite(height) || height <= 0.0f) return;
        MutateRecord(handle, [&](FrameRecord& r) {
            r.fontPath = fontPath;
            r.fontSize = height;
            r.fontFlags = flags;
        });
        if (!IsManagedHandle(handle) && gameBase) {
            TrySetFontNative(gameBase, static_cast<uintptr_t>(static_cast<uint32_t>(handle)), fontPath, height, flags);
        }
    }

    void SetScript(int32_t handle, int32_t eventId, const char* funcName, uint32_t codeHandle, bool sync, bool block = false) {
        if (!handle) return;
        MutateRecord(handle, [&](FrameRecord& r) {
            r.scripts[eventId] = { funcName ? funcName : "", codeHandle, sync, block };
        });
    }

    using ScriptInvoker = std::function<void(const FrameScriptBinding&)>;

    bool FireUiEvent(int32_t frameHandle, int32_t eventId, uint32_t playerHandle, const ScriptInvoker& invoker) {
        if (!frameHandle || !invoker) return false;
        FrameScriptBinding binding{};
        bool found = false;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            auto it = m_frames.find(frameHandle);
            if (it != m_frames.end()) {
                auto sit = it->second.scripts.find(eventId);
                if (sit != it->second.scripts.end()) {
                    binding = sit->second;
                    found = true;
                }
            }
        }
        if (!found) return false;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_uiEventStack.push_back({ frameHandle, playerHandle });
        }
        struct PopGuard {
            FrameManager* self;
            ~PopGuard() noexcept {
                std::lock_guard<std::mutex> lock(self->m_mutex);
                if (!self->m_uiEventStack.empty()) self->m_uiEventStack.pop_back();
            }
        } guard{ this };
        invoker(binding);
        return true;
    }

    int32_t GetTriggerUiEventFrame() const noexcept {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_uiEventStack.empty() ? 0 : m_uiEventStack.back().first;
    }

    uint32_t GetTriggerUiEventPlayer() const noexcept {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_uiEventStack.empty() ? 0u : m_uiEventStack.back().second;
    }

    void SetUpdateCallback(const char* funcName, uint32_t codeHandle) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_updateCallbacks.clear();
        if ((funcName && *funcName) || codeHandle != 0u) {
            m_updateCallbacks.push_back({ funcName ? funcName : "", codeHandle, false, false });
        }
    }

    void SetOriginalUiAutoReset(bool v) noexcept { std::lock_guard<std::mutex> lock(m_mutex); m_originalAutoReset = v; }
    void SetClipRectEnabled(bool v) noexcept { std::lock_guard<std::mutex> lock(m_mutex); m_clipRectEnabled = v; }
    void ToggleFps(bool show) noexcept { std::lock_guard<std::mutex> lock(m_mutex); m_fpsVisible = show; }
    void SetMaxFps(int32_t fps) noexcept { std::lock_guard<std::mutex> lock(m_mutex); m_maxFps = fps; }
    int32_t GetMaxFps() const noexcept { std::lock_guard<std::mutex> lock(m_mutex); return m_maxFps; }
    int32_t GetFps() const noexcept { std::lock_guard<std::mutex> lock(m_mutex); return m_measuredFps; }

    size_t ManagedFrameCount() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_frames.size();
    }

    // ---- Pure C-ABI Backed Property / Query / Lifecycle Operations ----
    bool SetPropInt(uintptr_t gameBase, int32_t handle, int32_t propId, int32_t value) {
        switch (propId) {
        case ODZ_FINT_GLOBAL_FPS_VISIBLE: ToggleFps(value != 0); return true;
        case ODZ_FINT_GLOBAL_MAX_FPS:     SetMaxFps(value); return true;
        case ODZ_FINT_GLOBAL_CLIP_RECT:   SetClipRectEnabled(value != 0); return true;
        case ODZ_FINT_GLOBAL_AUTO_RESET:  SetOriginalUiAutoReset(value != 0); return true;
        default: break;
        }
        if (!handle) return false;
        switch (propId) {
        case ODZ_FINT_VISIBLE:         ShowFrame(gameBase, handle, value != 0); return true;
        case ODZ_FINT_CLIP:            return MutateRecord(handle, [&](FrameRecord& r) { r.clip = (value != 0); });
        case ODZ_FINT_IGNORE_TRACK:    return MutateRecord(handle, [&](FrameRecord& r) { r.ignoreTrack = (value != 0); });
        case ODZ_FINT_CONTEXT_ID:      return MutateRecord(handle, [&](FrameRecord& r) { r.contextId = value; });
        case ODZ_FINT_MODEL_COLOR:     return MutateRecord(handle, [&](FrameRecord& r) { r.modelColor = value; });
        case ODZ_FINT_ENABLED:         return MutateRecord(handle, [&](FrameRecord& r) { r.enabled = (value != 0); });
        case ODZ_FINT_ALPHA:           return MutateRecord(handle, [&](FrameRecord& r) { r.alpha = value & 0xFF; });
        case ODZ_FINT_PARENT:          return MutateRecord(handle, [&](FrameRecord& r) { r.parentHandle = value; });
        case ODZ_FINT_TEXT_SIZE_LIMIT: return MutateRecord(handle, [&](FrameRecord& r) { r.textSizeLimit = value; });
        case ODZ_FINT_TEXT_COLOR:      return MutateRecord(handle, [&](FrameRecord& r) { r.textColor = value; });
        case ODZ_FINT_TEXT_ALIGNMENT:  return MutateRecord(handle, [&](FrameRecord& r) { r.textAlignment = value; });
        case ODZ_FINT_VERTEX_COLOR:    return MutateRecord(handle, [&](FrameRecord& r) { r.vertexColor = value; });
        case ODZ_FINT_PRIORITY:        return MutateRecord(handle, [&](FrameRecord& r) { r.priority = value; });
        case ODZ_FINT_TOOLTIP:         return MutateRecord(handle, [&](FrameRecord& r) { r.tooltipHandle = value; });
        case ODZ_FINT_CAGE_MOUSE:      return MutateRecord(handle, [&](FrameRecord& r) { r.cageMouse = (value != 0); });
        case ODZ_FINT_FOCUSED:         return MutateRecord(handle, [&](FrameRecord& r) { r.focused = (value != 0); });
        default: return false;
        }
    }

    int32_t GetPropInt(uintptr_t gameBase, int32_t handle, int32_t propId, int32_t fallback) const {
        switch (propId) {
        case ODZ_FINT_GLOBAL_FPS_VISIBLE: { std::lock_guard<std::mutex> lock(m_mutex); return m_fpsVisible ? 1 : 0; }
        case ODZ_FINT_GLOBAL_FPS_VALUE:   return GetFps();
        case ODZ_FINT_GLOBAL_MAX_FPS:     return GetMaxFps();
        case ODZ_FINT_GLOBAL_CLIP_RECT:   { std::lock_guard<std::mutex> lock(m_mutex); return m_clipRectEnabled ? 1 : 0; }
        case ODZ_FINT_GLOBAL_AUTO_RESET:  { std::lock_guard<std::mutex> lock(m_mutex); return m_originalAutoReset ? 1 : 0; }
        default: break;
        }
        if (!handle) return fallback;
        switch (propId) {
        case ODZ_FINT_VISIBLE:         return IsFrameVisible(gameBase, handle) ? 1 : 0;
        case ODZ_FINT_CLIP:            return ReadRecord<int32_t>(handle, fallback, [](const FrameRecord& r) { return r.clip ? 1 : 0; });
        case ODZ_FINT_IGNORE_TRACK:    return ReadRecord<int32_t>(handle, fallback, [](const FrameRecord& r) { return r.ignoreTrack ? 1 : 0; });
        case ODZ_FINT_CONTEXT_ID:      return ReadRecord<int32_t>(handle, fallback, [](const FrameRecord& r) { return r.contextId; });
        case ODZ_FINT_MODEL_COLOR:     return ReadRecord<int32_t>(handle, fallback, [](const FrameRecord& r) { return r.modelColor; });
        case ODZ_FINT_CHILDREN_COUNT:  return ReadRecord<int32_t>(handle, fallback, [](const FrameRecord& r) { return static_cast<int32_t>(r.children.size()); });
        case ODZ_FINT_ENABLED:         return ReadRecord<int32_t>(handle, fallback, [](const FrameRecord& r) { return r.enabled ? 1 : 0; });
        case ODZ_FINT_ALPHA:           return ReadRecord<int32_t>(handle, fallback, [](const FrameRecord& r) { return r.alpha; });
        case ODZ_FINT_PARENT:          return ReadRecord<int32_t>(handle, fallback, [](const FrameRecord& r) { return r.parentHandle; });
        case ODZ_FINT_TEXT_SIZE_LIMIT: return ReadRecord<int32_t>(handle, fallback, [](const FrameRecord& r) { return r.textSizeLimit; });
        case ODZ_FINT_TEXT_COLOR:      return ReadRecord<int32_t>(handle, fallback, [](const FrameRecord& r) { return r.textColor; });
        case ODZ_FINT_TEXT_ALIGNMENT:  return ReadRecord<int32_t>(handle, fallback, [](const FrameRecord& r) { return r.textAlignment; });
        case ODZ_FINT_VERTEX_COLOR:    return ReadRecord<int32_t>(handle, fallback, [](const FrameRecord& r) { return r.vertexColor; });
        case ODZ_FINT_PRIORITY:        return ReadRecord<int32_t>(handle, fallback, [](const FrameRecord& r) { return r.priority; });
        case ODZ_FINT_TOOLTIP:         return ReadRecord<int32_t>(handle, fallback, [](const FrameRecord& r) { return r.tooltipHandle; });
        case ODZ_FINT_CAGE_MOUSE:      return ReadRecord<int32_t>(handle, fallback, [](const FrameRecord& r) { return r.cageMouse ? 1 : 0; });
        case ODZ_FINT_FOCUSED:         return ReadRecord<int32_t>(handle, fallback, [](const FrameRecord& r) { return r.focused ? 1 : 0; });
        default: return fallback;
        }
    }

    bool SetPropFloat(uintptr_t gameBase, int32_t handle, int32_t propId, float value) {
        if (!handle) return false;
        switch (propId) {
        case ODZ_FFLOAT_SCALE:         SetScale(gameBase, handle, value); return true;
        case ODZ_FFLOAT_FONT_SPACING:  return MutateRecord(handle, [&](FrameRecord& r) { r.fontSpacing = value; });
        case ODZ_FFLOAT_MODEL_SIZE:    return MutateRecord(handle, [&](FrameRecord& r) { r.modelSize = value; });
        case ODZ_FFLOAT_MODEL_X:       return MutateRecord(handle, [&](FrameRecord& r) { r.modelX = value; });
        case ODZ_FFLOAT_MODEL_Y:       return MutateRecord(handle, [&](FrameRecord& r) { r.modelY = value; });
        case ODZ_FFLOAT_MODEL_Z:       return MutateRecord(handle, [&](FrameRecord& r) { r.modelZ = value; });
        case ODZ_FFLOAT_MODEL_SPEED:   return MutateRecord(handle, [&](FrameRecord& r) { r.modelSpeed = value; });
        case ODZ_FFLOAT_MODEL_SCALE_X: return MutateRecord(handle, [&](FrameRecord& r) { r.modelScaleX = value; });
        case ODZ_FFLOAT_MODEL_SCALE_Y: return MutateRecord(handle, [&](FrameRecord& r) { r.modelScaleY = value; });
        case ODZ_FFLOAT_MODEL_SCALE_Z: return MutateRecord(handle, [&](FrameRecord& r) { r.modelScaleZ = value; });
        case ODZ_FFLOAT_MODEL_ROT_X:   return MutateRecord(handle, [&](FrameRecord& r) { r.modelRotX = value; });
        case ODZ_FFLOAT_MODEL_ROT_Y:   return MutateRecord(handle, [&](FrameRecord& r) { r.modelRotY = value; });
        case ODZ_FFLOAT_MODEL_ROT_Z:   return MutateRecord(handle, [&](FrameRecord& r) { r.modelRotZ = value; });
        case ODZ_FFLOAT_VALUE:         return MutateRecord(handle, [&](FrameRecord& r) { r.value = value; });
        default: return false;
        }
    }

    float GetPropFloat(uintptr_t gameBase, int32_t handle, int32_t propId, float fallback) const {
        if (!handle) return fallback;
        switch (propId) {
        case ODZ_FFLOAT_WIDTH:         return GetWidth(gameBase, handle);
        case ODZ_FFLOAT_HEIGHT:        return GetHeight(gameBase, handle);
        case ODZ_FFLOAT_SCALE:         return ReadRecord<float>(handle, fallback, [](const FrameRecord& r) { return r.scale; });
        case ODZ_FFLOAT_FONT_SPACING:  return ReadRecord<float>(handle, fallback, [](const FrameRecord& r) { return r.fontSpacing; });
        case ODZ_FFLOAT_MODEL_SIZE:    return ReadRecord<float>(handle, fallback, [](const FrameRecord& r) { return r.modelSize; });
        case ODZ_FFLOAT_MODEL_X:       return ReadRecord<float>(handle, fallback, [](const FrameRecord& r) { return r.modelX; });
        case ODZ_FFLOAT_MODEL_Y:       return ReadRecord<float>(handle, fallback, [](const FrameRecord& r) { return r.modelY; });
        case ODZ_FFLOAT_MODEL_Z:       return ReadRecord<float>(handle, fallback, [](const FrameRecord& r) { return r.modelZ; });
        case ODZ_FFLOAT_MODEL_SPEED:   return ReadRecord<float>(handle, fallback, [](const FrameRecord& r) { return r.modelSpeed; });
        case ODZ_FFLOAT_MODEL_SCALE_X: return ReadRecord<float>(handle, fallback, [](const FrameRecord& r) { return r.modelScaleX; });
        case ODZ_FFLOAT_MODEL_SCALE_Y: return ReadRecord<float>(handle, fallback, [](const FrameRecord& r) { return r.modelScaleY; });
        case ODZ_FFLOAT_MODEL_SCALE_Z: return ReadRecord<float>(handle, fallback, [](const FrameRecord& r) { return r.modelScaleZ; });
        case ODZ_FFLOAT_MODEL_ROT_X:   return ReadRecord<float>(handle, fallback, [](const FrameRecord& r) { return r.modelRotX; });
        case ODZ_FFLOAT_MODEL_ROT_Y:   return ReadRecord<float>(handle, fallback, [](const FrameRecord& r) { return r.modelRotY; });
        case ODZ_FFLOAT_MODEL_ROT_Z:   return ReadRecord<float>(handle, fallback, [](const FrameRecord& r) { return r.modelRotZ; });
        case ODZ_FFLOAT_VALUE:         return ReadRecord<float>(handle, fallback, [](const FrameRecord& r) { return r.value; });
        default: return fallback;
        }
    }

    bool SetPropStr(uintptr_t gameBase, int32_t handle, int32_t propId, const char* value) {
        if (!handle) return false;
        const char* safe = value ? value : "";
        switch (propId) {
        case ODZ_FSTR_TEXT:    SetText(gameBase, handle, safe); return true;
        case ODZ_FSTR_MODEL:   return MutateRecord(handle, [&](FrameRecord& r) { r.model = safe; });
        case ODZ_FSTR_TEXTURE: return MutateRecord(handle, [&](FrameRecord& r) { r.texture = safe; });
        case ODZ_FSTR_NAME: {
            const int32_t ctx = ReadRecord<int32_t>(handle, 0, [](const FrameRecord& r) { return r.contextId; });
            return SetNameContext(handle, safe, ctx);
        }
        default: return false;
        }
    }

    uint32_t GetPropStr(int32_t handle, int32_t propId, char* outBuf, uint32_t bufCap) const {
        if (outBuf && bufCap > 0u) outBuf[0] = '\0';
        if (!handle) return 0u;
        std::lock_guard<std::mutex> lock(m_mutex);
        auto it = m_frames.find(handle);
        if (it == m_frames.end()) return 0u;
        switch (propId) {
        case ODZ_FSTR_TEXT:    return CopyStringToCAbiBuf(it->second.text, outBuf, bufCap);
        case ODZ_FSTR_NAME:    return CopyStringToCAbiBuf(it->second.name, outBuf, bufCap);
        case ODZ_FSTR_MODEL:   return CopyStringToCAbiBuf(it->second.model, outBuf, bufCap);
        case ODZ_FSTR_TEXTURE: return CopyStringToCAbiBuf(it->second.texture, outBuf, bufCap);
        default: return 0u;
        }
    }

    int32_t GetChild(int32_t handle, int32_t index) const {
        if (!handle || index < 0) return 0;
        return ReadRecord<int32_t>(handle, 0, [&](const FrameRecord& r) {
            return (static_cast<size_t>(index) < r.children.size()) ? r.children[static_cast<size_t>(index)] : 0;
        });
    }

    bool GetAnchorPod(int32_t handle, int32_t point, OpenDzFrameAnchorPod& outAnchor) const {
        outAnchor = {};
        if (!handle || point < 0 || point > 8) return false;
        std::lock_guard<std::mutex> lock(m_mutex);
        auto it = m_frames.find(handle);
        if (it == m_frames.end()) return false;
        const FrameAnchor& a = it->second.anchors[static_cast<size_t>(point)];
        outAnchor.valid = a.valid ? 1 : 0;
        outAnchor.absolute = a.absolute ? 1 : 0;
        outAnchor.relativeFrame = a.relativeFrame;
        outAnchor.relativePoint = a.relativePoint;
        outAnchor.x = a.x;
        outAnchor.y = a.y;
        return true;
    }

    bool SetTexCoord(int32_t handle, float left, float right, float top, float bottom) {
        return MutateRecord(handle, [&](FrameRecord& r) {
            r.texCoord = { left, right, top, bottom };
        });
    }

    bool SetNameContext(int32_t handle, const char* name, int32_t contextId) {
        if (!handle) return false;
        std::lock_guard<std::mutex> lock(m_mutex);
        auto it = m_frames.find(handle);
        if (it == m_frames.end()) {
            FrameRecord rec{};
            rec.handle = handle;
            rec.nativePtr = static_cast<uintptr_t>(static_cast<uint32_t>(handle));
            it = m_frames.emplace(handle, std::move(rec)).first;
        }
        if (!it->second.name.empty()) {
            auto nit = m_nameIndex.find(MakeNameKey(it->second.name.c_str(), it->second.contextId));
            if (nit != m_nameIndex.end() && nit->second == handle) {
                m_nameIndex.erase(nit);
            }
        }
        it->second.name = name ? name : "";
        it->second.contextId = contextId;
        if (!it->second.name.empty()) {
            m_nameIndex[MakeNameKey(it->second.name.c_str(), contextId)] = handle;
        }
        return true;
    }

    bool SetModelPosition(int32_t handle, float x, float y, float z) {
        return MutateRecord(handle, [&](FrameRecord& r) { r.modelX = x; r.modelY = y; r.modelZ = z; });
    }

    bool SetModelScale(int32_t handle, float x, float y, float z) {
        return MutateRecord(handle, [&](FrameRecord& r) { r.modelScaleX = x; r.modelScaleY = y; r.modelScaleZ = z; });
    }

    bool ResetModelMatrix(int32_t handle) {
        return MutateRecord(handle, [](FrameRecord& r) {
            r.modelScaleX = r.modelScaleY = r.modelScaleZ = 1.0f;
            r.modelRotX = r.modelRotY = r.modelRotZ = 0.0f;
        });
    }

    bool FireUiEventCAbi(
        int32_t frameHandle,
        int32_t eventId,
        uint32_t playerHandle,
        OpenDzFrameScriptCallback callback,
        void* userData) {
        if (!frameHandle || !callback) return false;
        return FireUiEvent(frameHandle, eventId, playerHandle, [&](const FrameScriptBinding& b) {
            callback(b.funcName.c_str(), b.codeHandle, userData);
        });
    }

private:
    mutable std::mutex m_mutex;
    int32_t m_nextHandle = kManagedHandleBase + 1;
    std::unordered_map<int32_t, FrameRecord> m_frames;
    std::unordered_map<std::string, int32_t> m_nameIndex;
    std::vector<std::string> m_loadedTocs;
    std::vector<FrameScriptBinding> m_updateCallbacks;
    std::vector<std::pair<int32_t, uint32_t>> m_uiEventStack;
    bool m_originalAutoReset = true;
    bool m_clipRectEnabled = false;
    bool m_fpsVisible = false;
    int32_t m_maxFps = 0;
    uint64_t m_lastFpsTick = 0u;
    uint32_t m_frameCounter = 0u;
    int32_t m_measuredFps = 60;
};

} // namespace opendz_frame
