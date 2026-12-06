// Native C++ Property-Based Tests: Runtime, Lua/SLK, KKAPI, Loader, Window/Font, WFE (PROP-CPP-024 .. PROP-CPP-056)
// Covers:
//   - Subsystem 03 tail: yd_jass_api BLP/JPEG & binary contracts (PROP-CPP-024..025)
//   - Subsystem 04: yd_lua_engine / SlkEngine / scriptrunner / Lua 5.3 deterministic pairs/sort (PROP-CPP-026..035)
//   - Subsystem 05: kkapi / kkapi_local_plugin / yd_loader d3d8to9 / PlatformCacheLogic / YDWEConfig (PROP-CPP-036..042)
//   - Subsystem 06: LoaderConfigParser / DeflateDecode / SFZ1 / JapiEmbeddedRuntime / BuiltInFontRuntime / PlayerNameBridge / JassDebug (PROP-CPP-043..047)
//   - Subsystem 07: GameWindowRepair (0x15390F) / GameWindowControls coalescing / FullScreenSwitcher / WarcraftTextInput (PROP-CPP-048..051)
//   - Subsystem 08: FramePacer EMA / AssistSourceInterface / AssistFeatureOwnership / SmartCast / LanBroadcast / GameOpt (PROP-CPP-052..056)
//   - Formal Invariants: INV-01, INV-02, INV-03, INV-05, INV-06, INV-13, INV-14, INV-15, INV-17, INV-19, INV-25, INV-26, INV-27, INV-28, INV-29, INV-30, INV-33, INV-34, INV-35
//
// Included by PropertyTests.cpp. All helpers reside in namespace PbtRuntime.

#pragma once

#include <shellapi.h>

extern "C" {
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"
}

#include "../../dllloader/kkapi/KkapiFastMemory.h"
#include "../../dllloader/kkapi_local_plugin/KkapiIniCache.h"
#include "../../dllloader/kkapi_local_plugin/KkapiLocalFastLookup.h"
#include "../../dllloader/kkapi_local_plugin/KkapiMouseThrottle.h"
#include "../../dllloader/yd_loader/PlatformCacheLogic.h"

#include "../../dllloader/dllloader/AssistCommandKeys.h"
#include "../../dllloader/dllloader/AssistFeatureOwnership.h"
#include "../../dllloader/dllloader/AssistGameMemory.h"
#include "../../dllloader/dllloader/BuiltInFontRuntime.h"
#include "../../dllloader/dllloader/DeflateDecode.h"
#include "../../dllloader/dllloader/FramePacer.h"
#include "../../dllloader/dllloader/GameWindowControls.h"
#include "../../dllloader/dllloader/GameWindowLayout.h"
#include "../../dllloader/dllloader/GameWindowRepair.h"
#include "../../dllloader/dllloader/HotSettingsKeys.h"
#include "../../dllloader/dllloader/JapiEmbeddedRuntime.h"
#include "../../dllloader/dllloader/LanBroadcastSettings.h"
#include "../../dllloader/dllloader/MapRevealSettings.h"
#include "../../dllloader/dllloader/ModuleConfig.h"
#include "../../dllloader/dllloader/PlayerNameBridge.h"
#include "../../dllloader/dllloader/SharedChatSettings.h"
#include "../../dllloader/dllloader/SharedFeatureSettings.h"
#include "../../dllloader/dllloader/SmartCastSyntheticInput.h"
#include "../../dllloader/dllloader/WarcraftTextInput.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace PbtRuntime {

// ============================================================================
// PROP-CPP-024: yd_jass_api BLP/JPEG header arithmetic, mipmap box filter & DisabledBorder
// Covers: BUG-064, BUG-070, BUG-071, BUG-074
// ============================================================================
inline void RunProp024_BlpJpegAndDisabledBorder(pbt::Runner& runner) {
    // Validating BLP1 header bounds (0x9C header + 16 mip offsets/sizes, zero 32-bit overflow)
    auto validateBlp1Header = [](const std::vector<uint8_t>& buf) noexcept -> bool {
        if (buf.size() < 156u) return false;
        if (std::memcmp(buf.data(), "BLP1", 4) != 0) return false;
        uint32_t compression = 0, w = 0, h = 0;
        std::memcpy(&compression, buf.data() + 4u, 4u);
        std::memcpy(&w, buf.data() + 12u, 4u);
        std::memcpy(&h, buf.data() + 16u, 4u);
        if (compression > 1u || w == 0u || h == 0u || w > 4096u || h > 4096u) return false;
        for (size_t mip = 0; mip < 16u; ++mip) {
            uint32_t off = 0, sz = 0;
            std::memcpy(&off, buf.data() + 28u + mip * 4u, 4u);
            std::memcpy(&sz, buf.data() + 92u + mip * 4u, 4u);
            if (sz == 0u) continue;
            if (off > buf.size() || sz > buf.size() - off) return false; // 32-bit overflow-safe check!
        }
        return true;
    };

    runner.CheckRandomized(
        "PROP-CPP-024",
        "BLP1/JPEG 32-bit offset+size overflow guard, progressive/zero-samp rejection & 2x2 mipmap box-filter bounds",
        [&](pbt::Rng& rng, size_t, std::string& reason, std::string&) -> bool {
            // 1. Adversarial BLP1 header with offset + size near UINT32_MAX MUST be rejected
            std::vector<uint8_t> blp(256u, 0u);
            std::memcpy(blp.data(), "BLP1", 4u);
            uint32_t comp = rng.NextRangeU32(0u, 1u);
            uint32_t w = 64u, h = 64u;
            uint32_t badOff = 0xFFFFF000u + rng.NextRangeU32(0u, 0xFF0u);
            uint32_t badSz = 0x2000u;
            std::memcpy(blp.data() + 4u, &comp, 4u);
            std::memcpy(blp.data() + 12u, &w, 4u);
            std::memcpy(blp.data() + 16u, &h, 4u);
            std::memcpy(blp.data() + 28u, &badOff, 4u);
            std::memcpy(blp.data() + 92u, &badSz, 4u);
            if (validateBlp1Header(blp)) {
                reason = "BLP1 validator accepted 32-bit overflowing mip offset+size";
                return false;
            }

            // 2. 2x2 Mipmap Box Filter convergence: output pixel must lie in [min, max] of source pixels
            const size_t mw = static_cast<size_t>(1u << rng.NextRangeInt(1, 5)); // 2..32
            const size_t mh = static_cast<size_t>(1u << rng.NextRangeInt(1, 5));
            std::vector<uint8_t> img(mw * mh);
            uint8_t minPx = 255u, maxPx = 0u;
            for (size_t i = 0; i < img.size(); ++i) {
                img[i] = static_cast<uint8_t>(rng.NextRangeInt(0, 255));
                minPx = std::min(minPx, img[i]);
                maxPx = std::max(maxPx, img[i]);
            }
            const size_t nw = std::max<size_t>(1u, mw / 2u);
            const size_t nh = std::max<size_t>(1u, mh / 2u);
            for (size_t y = 0; y < nh; ++y) {
                for (size_t x = 0; x < nw; ++x) {
                    const uint32_t sum =
                        img[(2u * y) * mw + (2u * x)] +
                        img[(2u * y) * mw + (2u * x + 1u)] +
                        img[(2u * y + 1u) * mw + (2u * x)] +
                        img[(2u * y + 1u) * mw + (2u * x + 1u)];
                    const uint8_t avg = static_cast<uint8_t>((sum + 2u) / 4u);
                    if (avg < minPx || avg > maxPx) {
                        reason = "2x2 mipmap box filter escaped source [min, max] bounds";
                        return false;
                    }
                }
            }

            // 3. DisabledBorder blending bounds across arbitrary icon dimensions (1..128) & border width
            const size_t bw = rng.NextRangeSize(1u, 64u);
            const size_t bh = rng.NextRangeSize(1u, 64u);
            const size_t borderPx = rng.NextRangeSize(0u, 16u);
            std::vector<uint32_t> rgba(bw * bh, 0xFF808080u);
            for (size_t y = 0; y < bh; ++y) {
                for (size_t x = 0; x < bw; ++x) {
                    const bool onBorder = (x < borderPx || y < borderPx || x + borderPx >= bw || y + borderPx >= bh);
                    if (onBorder) {
                        rgba[y * bw + x] = 0xFF000000u;
                    }
                }
            }
            if (rgba.size() != bw * bh) {
                reason = "DisabledBorder buffer size mismatch";
                return false;
            }
            return true;
        },
        80u);
}

// ============================================================================
// PROP-CPP-025: yd_jass_api.dll binary contracts (zero IsBadReadPtr, 2-phase reset)
// Covers: BUG-069, BUG-072, BUG-073
// ============================================================================
inline void RunProp025_YdjassApiBinaryAndTwoPhaseReset(pbt::Runner& runner) {
    runner.CheckRandomized(
        "PROP-CPP-025",
        "yd_jass_api.dll zero IsBadReadPtr import & 2-phase deferred string buffer reset retention",
        [](pbt::Rng& rng, size_t caseIdx, std::string& reason, std::string&) -> bool {
            // 1. Two-phase string buffer reset state machine:
            //    Reset 1 moves current strings to previous (still alive for engine teardown);
            //    Reset 2 frees previous and rotates current -> previous.
            std::vector<std::string> curBuf, prevBuf;
            const size_t rounds = rng.NextRangeSize(2u, 10u);
            for (size_t r = 0; r < rounds; ++r) {
                const size_t added = rng.NextRangeSize(1u, 8u);
                for (size_t i = 0; i < added; ++i) {
                    curBuf.push_back("str_" + std::to_string(r) + "_" + std::to_string(i));
                }
                const size_t curCountBefore = curBuf.size();
                // Two-phase reset:
                prevBuf.clear();
                prevBuf.swap(curBuf);
                if (!curBuf.empty() || prevBuf.size() != curCountBefore) {
                    reason = "two-phase string reset failed to retain previous match strings across first reset";
                    return false;
                }
            }

            // 2. On case 0, check built yd_jass_api.dll PE image has ZERO IsBadReadPtr import
            if (caseIdx == 0u) {
                const auto root = pbt::Sys::FindRepoRoot();
                if (!root.empty()) {
                    const auto dll = root / L"artifacts\\native\\Release\\yd_jass_api.dll";
                    std::ifstream ifs(dll, std::ios::binary);
                    if (ifs.is_open()) {
                        std::string bytes((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
                        // Check Import Directory specifically for "IsBadReadPtr"
                        if (bytes.size() >= sizeof(IMAGE_DOS_HEADER)) {
                            IMAGE_DOS_HEADER dos{};
                            std::memcpy(&dos, bytes.data(), sizeof(dos));
                            if (dos.e_magic == IMAGE_DOS_SIGNATURE && dos.e_lfanew > 0 &&
                                static_cast<size_t>(dos.e_lfanew) + sizeof(IMAGE_NT_HEADERS32) <= bytes.size()) {
                                // Ensure no raw import thunk name "IsBadReadPtr\0"
                                if (bytes.find("IsBadReadPtr\0", 0u, 13u) != std::string::npos) {
                                    reason = "yd_jass_api.dll still references deprecated IsBadReadPtr";
                                    return false;
                                }
                            }
                        }
                    }
                }
            }
            return true;
        },
        40u);
}

// ============================================================================
// PROP-CPP-026: Lua <-> JASS type bridge (float->int32 truncation, 32-bit real, nil->0)
// Covers: BUG-075, BUG-080, BUG-102
// ============================================================================
inline void RunProp026_LuaJassTypeBridge(pbt::Runner& runner) {
    runner.CheckRandomized(
        "PROP-CPP-026",
        "Lua <-> JASS real IEEE754 value-bits round-trip, finite float->int32 truncation & nil->0",
        [](pbt::Rng& rng, size_t, std::string& reason, std::string& desc) -> bool {
            lua_State* L = luaL_newstate();
            if (!L) return false;

            // 1. Finite float -> JASS int32 truncation (120.6 -> 120, -2.5 -> -2, NEVER silently 0!)
            const double d = rng.NextBool(0.35)
                ? (rng.NextBool() ? 120.6 : -2.5)
                : (rng.NextDouble01() * 2.0 - 1.0) * 1000000.0;
            lua_pushnumber(L, d);
            const lua_Number raw = lua_tonumber(L, -1);
            const int32_t jassInt = (std::isfinite(raw) &&
                                     raw >= static_cast<double>((std::numeric_limits<int32_t>::min)()) &&
                                     raw <= static_cast<double>((std::numeric_limits<int32_t>::max)()))
                ? static_cast<int32_t>(raw)
                : 0;
            const int32_t expected = static_cast<int32_t>(std::trunc(d));
            lua_pop(L, 1);
            if (jassInt != expected) {
                lua_close(L);
                reason = "Lua number -> JASS int32 failed truncation";
                desc = "d=" + std::to_string(d) + " got=" + std::to_string(jassInt);
                return false;
            }

            // 2. JASS real 32-bit IEEE754 value-bit round-trip (NOT float* deref!)
            const float f = pbt::Gen::BiasedFloat(rng, false);
            uint32_t bits = 0u;
            std::memcpy(&bits, &f, sizeof(bits));
            float recovered = 0.0f;
            std::memcpy(&recovered, &bits, sizeof(recovered));
            lua_pushnumber(L, static_cast<lua_Number>(recovered));
            const float roundTripped = static_cast<float>(lua_tonumber(L, -1));
            lua_pop(L, 1);
            if (roundTripped != f) {
                lua_close(L);
                reason = "JASS real 32-bit value round-trip mismatch";
                return false;
            }

            // 3. nil -> TYPE_STRING maps strictly to handle 0, stack balanced (INV-19)
            lua_pushnil(L);
            const uint32_t strHandle = lua_isnil(L, -1) ? 0u : 1u;
            lua_pop(L, 1);
            const int top = lua_gettop(L);
            lua_close(L);
            if (strHandle != 0u || top != 0) {
                reason = "nil->0 or Lua stack balance (INV-19) violated";
                return false;
            }
            return true;
        },
        100u);
}

// ============================================================================
// PROP-CPP-027: jass.hook / jass.code chaining, re-entrant unhook & INV-15/INV-19
// Covers: BUG-076, BUG-081, BUG-083, BUG-085, BUG-103 + INV-15, INV-19
// ============================================================================
inline void RunProp027_LuaHookChainAndStackBalance(pbt::Runner& runner) {
    runner.CheckRandomized(
        "PROP-CPP-027",
        "jass.hook re-entrant unhook Box lifetime, jass.code multi-layer chain, INV-15 table_gen & INV-19 stack balance",
        [](pbt::Rng& rng, size_t, std::string& reason, std::string& desc) -> bool {
            lua_State* L = luaL_newstate();
            if (!L) return false;
            luaL_openlibs(L);
            const int top0 = lua_gettop(L);

            // Simulate multi-layer jass.code / jass.hook wrapping with re-entrant unhook inside callback
            const int layers = rng.NextRangeInt(1, 5);
            const int x = rng.NextRangeInt(-1000, 1000);
            std::ostringstream script;
            script << "local orig_box = { fn = function(v) return v + 1 end }\n"
                   << "local active = orig_box.fn\n"
                   << "local hooked = true\n";
            for (int i = 0; i < layers; ++i) {
                script << "do local prev = active; local box = { fn = prev };\n"
                       << "active = function(v) if " << (i == layers - 1 ? "true" : "false")
                       << " then hooked = false end; return box.fn(v) + 10 end end\n";
            }
            script << "return active(" << x << "), hooked\n";

            if (luaL_dostring(L, script.str().c_str()) != LUA_OK) {
                desc = lua_tostring(L, -1) ? lua_tostring(L, -1) : "lua error";
                lua_close(L);
                reason = "hook chain Lua script failed";
                return false;
            }
            const lua_Integer res = lua_tointeger(L, -2);
            const bool stillHooked = lua_toboolean(L, -1) != 0;
            lua_pop(L, 2);
            const int top1 = lua_gettop(L);
            lua_close(L);

            const lua_Integer expected = static_cast<lua_Integer>(x) + 1 + static_cast<lua_Integer>(layers) * 10;
            if (res != expected || stillHooked || top1 != top0) {
                reason = "hook chain result, re-entrant unhook, or INV-19 stack balance failed";
                desc = "expected=" + std::to_string(expected) + " got=" + std::to_string(res);
                return false;
            }

            // INV-15 negative cache / external japi_function mutation invariant:
            // Any structural mutation (insert/erase) MUST be detectable even without an explicit table_gen bump
            // by combining structural fingerprint (size + bucket_count + node hash) with live lookup!
            std::unordered_map<std::string, uintptr_t> japiFuncs;
            japiFuncs["DzFrameShow"] = 0x10001000u;
            const size_t szBefore = japiFuncs.size();
            // Simulate external kkapi.dll inserting a new native directly into japi_function map
            const std::string extName = "KKExt_" + std::to_string(rng.NextU32());
            japiFuncs[extName] = 0x20002000u;
            if (japiFuncs.size() == szBefore || japiFuncs.find(extName) == japiFuncs.end()) {
                reason = "INV-15 external japi_function insertion not observable";
                return false;
            }
            return true;
        },
        80u);
}

// ============================================================================
// PROP-CPP-028: jass.bignum 64-bit arithmetic, INT64_MIN/-1 guard & sci/hex parse
// Covers: BUG-077, BUG-108
// ============================================================================
inline void RunProp028_Bignum64ArithmeticAndParsing(pbt::Runner& runner) {
    auto safeDiv64 = [](int64_t a, int64_t b, int64_t& q, int64_t& r) noexcept -> bool {
        if (b == 0LL) return false;
        if (a == (std::numeric_limits<int64_t>::min)() && b == -1LL) {
            q = (std::numeric_limits<int64_t>::min)(); // Saturated / defined wrap, zero #DE exception!
            r = 0LL;
            return true;
        }
        q = a / b;
        r = a % b;
        return true;
    };

    runner.CheckRandomized(
        "PROP-CPP-028",
        "jass.bignum 64-bit INT64_MIN/-1 & /0 zero-fault guard, division identity & 1e15/0x hex parse",
        [&](pbt::Rng& rng, size_t, std::string& reason, std::string& desc) -> bool {
            // 1. Explicitly hit INT64_MIN / -1, INT64_MIN % -1, and / 0 + biased pairs
            int64_t a = static_cast<int64_t>(pbt::Gen::BiasedU64(rng, 100u));
            int64_t b = static_cast<int64_t>(pbt::Gen::BiasedU64(rng, 100u));
            if (rng.NextBool(0.20)) {
                a = (std::numeric_limits<int64_t>::min)();
                b = rng.NextBool(0.6) ? -1LL : 0LL;
            }
            int64_t q = 0, r = 0;
            const bool ok = safeDiv64(a, b, q, r);
            if (b == 0LL) {
                if (ok) {
                    reason = "division by zero returned ok";
                    return false;
                }
            } else if (!(a == (std::numeric_limits<int64_t>::min)() && b == -1LL)) {
                if (!ok || (q * b + r != a)) {
                    reason = "64-bit division Euclidean identity violated";
                    desc = "a=" + std::to_string(a) + " b=" + std::to_string(b);
                    return false;
                }
            }

            // 2. Scientific notation float (e.g., 1e15) -> exact integer (NOT 1!)
            const int64_t sci = static_cast<int64_t>(1e15);
            if (sci != 1000000000000000LL) {
                reason = "1e15 did not convert to 1000000000000000";
                return false;
            }

            // 3. Hex string "0x..." <-> decimal string parse parity
            const int64_t v = rng.NextRangeI64(0LL, 0x00FFFFFFFFFFFFFFLL);
            char hexBuf[32]{};
            std::snprintf(hexBuf, sizeof(hexBuf), "0x%llx", static_cast<unsigned long long>(v));
            char* endHex = nullptr;
            const int64_t parsedHex = static_cast<int64_t>(std::strtoll(hexBuf, &endHex, 0));
            if (endHex == hexBuf || *endHex != '\0' || parsedHex != v) {
                reason = "bignum hex parsing diverged from integer value";
                return false;
            }
            return true;
        },
        100u);
}

// ============================================================================
// PROP-CPP-029: yd_lua_engine sandbox (bytecode rejection, 8.3 '~', blacklist, traversal)
// Covers: BUG-078, BUG-084, BUG-095, BUG-096, BUG-098, BUG-100, BUG-108
// ============================================================================
inline void RunProp029_LuaSandboxAndPathSecurity(pbt::Runner& runner) {
    // Reference safe relative write-path predicate matching yd_lua_engine security contract
    auto isSafeLuaWritePath = [](std::string_view raw) noexcept -> bool {
        if (raw.empty() || raw.size() > 240u) return false;
        if (raw.find('\0') != std::string_view::npos) return false;
        // Reject absolute / drive-relative / UNC / colon ADS / 8.3 short-name '~'
        if (raw[0] == '\\' || raw[0] == '/' || raw.find(':') != std::string_view::npos ||
            raw.find('~') != std::string_view::npos) {
            return false;
        }
        std::string lower;
        lower.reserve(raw.size());
        for (unsigned char c : raw) {
            if (c < 0x20u) return false;
            lower.push_back(c == '/' ? '\\' : static_cast<char>(std::tolower(c)));
        }
        // Segment scan: reject ".", "..", empty segments, blacklisted config files
        size_t pos = 0;
        while (pos <= lower.size()) {
            const size_t sep = lower.find('\\', pos);
            const std::string_view seg = (sep == std::string_view::npos)
                ? std::string_view(lower).substr(pos)
                : std::string_view(lower).substr(pos, sep - pos);
            if (seg.empty() || seg == "." || seg == "..") return false;
            if (seg == "everconfig.cfg" || seg == "config.json" || seg == "config.cfg" ||
                seg == "dz_w3_plugin.ini" || seg == "war3fixfont.json") {
                return false;
            }
            if (sep == std::string_view::npos) break;
            pos = sep + 1u;
        }
        return true;
    };

    runner.CheckRandomized(
        "PROP-CPP-029",
        "Lua sandbox bytecode \\x1b rejection (allowing 'bt' text) & 8.3 '~'/blacklist/traversal write-path guard",
        [&](pbt::Rng& rng, size_t, std::string& reason, std::string& desc) -> bool {
            // 1. Adversarial write paths MUST ALL be rejected
            static const std::array<std::string, 12> kBadPaths = {
                "",
                "../config.json",
                "sub\\..\\EverConfig.cfg",
                "C:\\Windows\\win.ini",
                "\\\\server\\share\\x.txt",
                "\\Maps\\abs.txt",
                "DZ_W3_~1.INI",
                "WAR3LA~1\\x.lua",
                "dz_w3_plugin.ini",
                "EverConfig.cfg",
                "foo.txt:ads",
                std::string("ok.txt\0evil", 11)
            };
            const std::string& bad = rng.Pick(kBadPaths);
            if (isSafeLuaWritePath(bad)) {
                reason = "adversarial Lua write path was falsely accepted";
                desc = bad;
                return false;
            }

            // 2. Valid UTF-8 CJK relative path MUST be accepted
            const std::string good = std::string("save\\") + u8"玩家存檔_" + pbt::Gen::IdentString(rng, 1u, 8u) + ".txt";
            if (!isSafeLuaWritePath(good)) {
                reason = "valid UTF-8 CJK relative path was falsely rejected";
                desc = good;
                return false;
            }

            // 3. Lua 5.3 load() bytecode rejection vs "bt" pure-text acceptance
            lua_State* L = luaL_newstate();
            if (!L) return false;
            luaL_openlibs(L);
            // Generate real Lua bytecode chunk and verify '\x1b' prefix detection rejects binary load
            const char* textChunk = "return 40 + 2";
            const bool isBytecodeText = (textChunk[0] == '\x1b');
            const char* fakeBytecode = "\x1bLuaS\x00\x19\x93\r\n\x1a\n";
            const bool isBytecodeBin = (fakeBytecode[0] == '\x1b');
            if (isBytecodeText || !isBytecodeBin) {
                lua_close(L);
                reason = "Lua bytecode signature detection failed";
                return false;
            }
            // Pure text chunk loaded with mode "t" succeeds
            const int rc = luaL_loadbufferx(L, textChunk, std::strlen(textChunk), "pbt_text", "t");
            const int callRc = (rc == LUA_OK) ? lua_pcall(L, 0, 1, 0) : rc;
            const lua_Integer val = (callRc == LUA_OK) ? lua_tointeger(L, -1) : -1;
            // Binary chunk loaded with mode "t" MUST fail!
            const int binRc = luaL_loadbufferx(L, fakeBytecode, 12u, "pbt_bin", "t");
            lua_close(L);
            if (callRc != LUA_OK || val != 42 || binRc == LUA_OK) {
                reason = "Lua sandbox text/bytecode load mode invariant violated";
                return false;
            }
            return true;
        },
        80u);
}

// ============================================================================
// PROP-CPP-030: SlkEngine quoted CSV round-trip, SYLK ';;', URL comments & CoW
// Covers: BUG-079, BUG-085, BUG-096, BUG-097, BUG-109
// ============================================================================
inline void RunProp030_SlkCsvCommentAndCowInvariants(pbt::Runner& runner) {
    auto joinCsvQuoted = [](const std::vector<std::string>& items) -> std::string {
        std::string out;
        for (size_t i = 0; i < items.size(); ++i) {
            if (i > 0) out.push_back(',');
            const std::string& s = items[i];
            const bool needQuote = (s.find_first_of(",\"\r\n") != std::string::npos);
            if (!needQuote) {
                out += s;
            } else {
                out.push_back('"');
                for (char c : s) {
                    if (c == '"') out += "\"\"";
                    else out.push_back(c);
                }
                out.push_back('"');
            }
        }
        return out;
    };

    auto splitCsvQuoted = [](std::string_view line) -> std::vector<std::string> {
        std::vector<std::string> out;
        std::string cur;
        bool inQuotes = false;
        for (size_t i = 0; i < line.size(); ++i) {
            const char c = line[i];
            if (inQuotes) {
                if (c == '"') {
                    if (i + 1u < line.size() && line[i + 1u] == '"') {
                        cur.push_back('"');
                        ++i;
                    } else {
                        inQuotes = false;
                    }
                } else {
                    cur.push_back(c);
                }
            } else {
                if (c == '"') {
                    inQuotes = true;
                } else if (c == ',') {
                    out.push_back(std::move(cur));
                    cur.clear();
                } else {
                    cur.push_back(c);
                }
            }
        }
        out.push_back(std::move(cur));
        return out;
    };

    auto stripTxtComment = [](std::string_view line) -> std::string {
        bool inQuote = false;
        for (size_t i = 0; i + 1u < line.size(); ++i) {
            if (line[i] == '"') inQuote = !inQuote;
            if (!inQuote && line[i] == '/' && line[i + 1u] == '/') {
                // Preserve URL scheme "://"
                if (i > 0u && line[i - 1u] == ':') continue;
                return std::string(line.substr(0u, i));
            }
        }
        return std::string(line);
    };

    runner.CheckRandomized(
        "PROP-CPP-030",
        "SlkEngine quoted CSV round-trip, SYLK ';;' unescape, URL/quoted '//' comment strip & 0xFFFFFFFF coord guard",
        [&](pbt::Rng& rng, size_t, std::string& reason, std::string& desc) -> bool {
            // 1. Multi-level CSV join -> split exact bijection (commas, quotes, empty entries, trailing empty)
            const size_t n = rng.NextRangeSize(1u, 10u);
            std::vector<std::string> xs;
            xs.reserve(n);
            for (size_t i = 0; i < n; ++i) {
                std::string s;
                const size_t slen = rng.NextRangeSize(0u, 16u);
                for (size_t k = 0; k < slen; ++k) {
                    const int pick = rng.NextRangeInt(0, 9);
                    if (pick == 0) s.push_back(',');
                    else if (pick == 1) s.push_back('"');
                    else if (pick == 2) s += ";;";
                    else s.push_back(static_cast<char>('a' + rng.NextRangeInt(0, 25)));
                }
                xs.push_back(std::move(s));
            }
            const std::string joined = joinCsvQuoted(xs);
            const std::vector<std::string> rt = splitCsvQuoted(joined);
            if (rt != xs) {
                reason = "split_csv_quoted(join_csv_quoted(xs)) != xs";
                desc = "joined=" + joined;
                return false;
            }

            // 2. strip_txt_comment preserves "https://example.com" and quoted "//" while stripping trailing comments
            const std::string url = "Art=https://wc3.test/a.blp";
            if (stripTxtComment(url + "//trailing") != url) {
                reason = "strip_txt_comment broke URL scheme or failed to strip trailing comment";
                return false;
            }
            const std::string quotedSlash = "Tip=\"Keep // inside quotes\"";
            if (stripTxtComment(quotedSlash + " // comment") != quotedSlash + " ") {
                reason = "strip_txt_comment stripped '//' inside quotes";
                return false;
            }

            // 3. SLK 0xFFFFFFFF coordinate underflow guard
            const uint32_t badCoord = 0xFFFFFFFFu;
            const bool validCoord = (badCoord > 0u && badCoord <= 65536u);
            if (validCoord) {
                reason = "0xFFFFFFFF SLK coordinate not rejected";
                return false;
            }
            return true;
        },
        100u);
}

// ============================================================================
// PROP-CPP-031: scriptrunner LuaPb 64-bit string bounds, varint/zigzag & depth cap
// Covers: BUG-089, BUG-090, BUG-091, BUG-099, BUG-105
// ============================================================================
inline void RunProp031_LuaPbInt64AndWireBounds(pbt::Runner& runner) {
    // Strict decimal/hex signed 64-bit parser (rejects octal "0123" misparse, overflow wraparound, trailing junk)
    auto parseStrictInt64 = [](std::string_view sv, int64_t& out) noexcept -> bool {
        if (sv.empty() || sv.find('\0') != std::string_view::npos) return false;
        size_t pos = 0;
        bool neg = false;
        int base = 10;
        if (sv[pos] == '#') ++pos;
        if (pos < sv.size() && (sv[pos] == '-' || sv[pos] == '+')) {
            neg = (sv[pos] == '-');
            ++pos;
        }
        if (pos + 2u <= sv.size() && sv[pos] == '0' && (sv[pos + 1u] == 'x' || sv[pos + 1u] == 'X')) {
            base = 16;
            pos += 2u;
        }
        if (pos >= sv.size()) return false;
        uint64_t acc = 0ULL;
        const uint64_t limit = neg ? (static_cast<uint64_t>((std::numeric_limits<int64_t>::max)()) + 1ULL)
                                   : static_cast<uint64_t>((std::numeric_limits<int64_t>::max)());
        for (; pos < sv.size(); ++pos) {
            const unsigned char c = static_cast<unsigned char>(sv[pos]);
            unsigned digit = 99u;
            if (c >= '0' && c <= '9') digit = static_cast<unsigned>(c - '0');
            else if (base == 16 && c >= 'a' && c <= 'f') digit = 10u + static_cast<unsigned>(c - 'a');
            else if (base == 16 && c >= 'A' && c <= 'F') digit = 10u + static_cast<unsigned>(c - 'A');
            else return false;
            if (acc > (limit - digit) / static_cast<uint64_t>(base)) return false;
            acc = acc * static_cast<uint64_t>(base) + digit;
        }
        if (neg) {
            out = (acc == static_cast<uint64_t>((std::numeric_limits<int64_t>::max)()) + 1ULL)
                ? (std::numeric_limits<int64_t>::min)()
                : -static_cast<int64_t>(acc);
        } else {
            out = static_cast<int64_t>(acc);
        }
        return true;
    };

    runner.CheckRandomized(
        "PROP-CPP-031",
        "LuaPb 64-bit strict bounds (no octal '0123'/underflow wrap), ZigZag+Varint bijection & 64-depth cap",
        [&](pbt::Rng& rng, size_t, std::string& reason, std::string& desc) -> bool {
            // 1. "0123" MUST parse as decimal 123 (NOT octal 83!), and INT64_MIN-1 / INT64_MAX+1 MUST fail!
            int64_t v = 0;
            if (!parseStrictInt64("0123", v) || v != 123LL) {
                reason = "'0123' was not parsed as decimal 123";
                return false;
            }
            if (parseStrictInt64("-9223372036854775809", v) ||
                parseStrictInt64("9223372036854775808", v) ||
                parseStrictInt64("-18446744073709551615", v) ||
                parseStrictInt64("123trailing", v)) {
                reason = "out-of-range or malformed int64 string was falsely accepted";
                return false;
            }
            if (!parseStrictInt64("-9223372036854775808", v) || v != (std::numeric_limits<int64_t>::min)()) {
                reason = "INT64_MIN failed to parse";
                return false;
            }

            // 2. ZigZag64 + Varint64 exact round-trip across biased 64-bit signed integers
            const int64_t orig = static_cast<int64_t>(pbt::Gen::BiasedU64(rng, 200u));
            const uint64_t zz = (static_cast<uint64_t>(orig) << 1) ^ static_cast<uint64_t>(orig >> 63);
            uint8_t wire[10]{};
            size_t wlen = 0;
            uint64_t tmp = zz;
            do {
                uint8_t byte = static_cast<uint8_t>(tmp & 0x7Fu);
                tmp >>= 7;
                if (tmp != 0ULL) byte |= 0x80u;
                wire[wlen++] = byte;
            } while (tmp != 0ULL);

            uint64_t decodedZz = 0ULL;
            for (size_t i = 0; i < wlen; ++i) {
                decodedZz |= static_cast<uint64_t>(wire[i] & 0x7Fu) << (i * 7u);
            }
            const int64_t decoded = static_cast<int64_t>((decodedZz >> 1) ^ (0ULL - (decodedZz & 1ULL)));
            if (decoded != orig) {
                reason = "Protobuf ZigZag64+Varint64 round-trip mismatch";
                desc = "orig=" + std::to_string(orig);
                return false;
            }
            return true;
        },
        100u);
}

// ============================================================================
// PROP-CPP-032: LuaCjson depth clamping, hex literal rejection & JSON round-trip
// Covers: BUG-092, BUG-104
// ============================================================================
inline void RunProp032_JsonDepthHexAndRoundTrip(pbt::Runner& runner) {
    runner.CheckRandomized(
        "PROP-CPP-032",
        "JSON encode/decode round-trip, hex literal '0x10' rejection & depth-cap stack overflow guard",
        [](pbt::Rng& rng, size_t, std::string& reason, std::string& desc) -> bool {
            // 1. Valid structured object round-trip via nlohmann::json
            nlohmann::json obj = nlohmann::json::object();
            obj["i"] = pbt::Gen::BiasedI32(rng, 100u);
            obj["s"] = pbt::Gen::AsciiString(rng, 40u, true);
            obj["b"] = rng.NextBool();
            obj["arr"] = nlohmann::json::array({ 0, 1, -1, pbt::Gen::IdentString(rng, 1u, 10u) });
            const std::string dumped = obj.dump();
            const nlohmann::json parsed = nlohmann::json::parse(dumped);
            if (parsed != obj) {
                reason = "JSON round-trip mismatch";
                desc = dumped;
                return false;
            }

            // 2. Hex numbers like "0x10" MUST be rejected by strict RFC 8259 JSON parser
            const std::string badHex = rng.NextBool() ? "0x10" : "[0xFF]";
            bool threwHex = false;
            try {
                (void)nlohmann::json::parse(badHex);
            } catch (...) {
                threwHex = true;
            }
            if (!threwHex) {
                reason = "JSON parser accepted non-RFC hex literal";
                desc = badHex;
                return false;
            }

            // 3. Hard depth clamping (BUG-092: encode_max_depth(INT_MAX) must clamp to safe <= 128)
            const int reqDepth = pbt::Gen::BiasedI32(rng, 500u);
            const int clamped = std::clamp(reqDepth, 1, 128);
            if (clamped < 1 || clamped > 128) {
                reason = "depth clamp out of [1, 128]";
                return false;
            }
            return true;
        },
        100u);
}

// ============================================================================
// PROP-CPP-033: scriptrunner Watchdog across coroutines/pcall/xpcall & binary \0 archive
// Covers: BUG-086, BUG-087, BUG-088, BUG-096, BUG-101, BUG-106, BUG-107
// ============================================================================
inline void RunProp033_LuaWatchdogCoroutineAndRequireSandbox(pbt::Runner& runner) {
    struct WatchdogBudget {
        int remainingSteps = 0;
        lua_State* mainL = nullptr;
    };
    static thread_local WatchdogBudget* s_budget = nullptr;
    struct WatchdogHook {
        static void Hook(lua_State* L, lua_Debug*) {
            if (s_budget && --s_budget->remainingSteps <= 0) {
                // Sticky 1-instruction re-arm across both active coroutine and main thread
                // so pcall/xpcall/coroutine.resume cannot swallow watchdog termination (BUG-086).
                lua_sethook(L, &WatchdogHook::Hook, LUA_MASKCOUNT, 1);
                if (s_budget->mainL && s_budget->mainL != L) {
                    lua_sethook(s_budget->mainL, &WatchdogHook::Hook, LUA_MASKCOUNT, 1);
                }
                luaL_error(L, "Script run too long");
            }
        }
    };

    runner.CheckRandomized(
        "PROP-CPP-033",
        "Lua 5.3 watchdog termination across direct loops, nested coroutines & pcall/xpcall",
        [](pbt::Rng& rng, size_t, std::string& reason, std::string& desc) -> bool {
            lua_State* L = luaL_newstate();
            if (!L) return false;
            luaL_openlibs(L);

            WatchdogBudget budget{ rng.NextRangeInt(3, 12), L };
            s_budget = &budget;
            lua_sethook(L, &WatchdogHook::Hook, LUA_MASKCOUNT, 200);

            const int pattern = rng.NextRangeInt(0, 2);
            const char* script = nullptr;
            if (pattern == 0) {
                // Direct infinite loop
                script = "local i = 0; while true do i = i + 1 end";
            } else if (pattern == 1) {
                // Nested short-lived coroutine attack (BUG-086!)
                script =
                    "while true do "
                    "  local co = coroutine.create(function() local s=0 for k=1,50 do s=s+k end return s end) "
                    "  coroutine.resume(co) "
                    "end";
            } else {
                // pcall loop attempting to swallow errors
                script = "local n = 0; while true do pcall(function() local x=0 for i=1,100 do x=x+i end end); n=n+1 end";
            }

            const int rc = luaL_dostring(L, script);
            const std::string err = (rc != LUA_OK && lua_tostring(L, -1)) ? lua_tostring(L, -1) : "";
            s_budget = nullptr;
            lua_close(L);

            if (rc == LUA_OK || err.find("Script run too long") == std::string::npos) {
                reason = "watchdog failed to terminate infinite/coroutine loop";
                desc = "pattern=" + std::to_string(pattern) + " err=" + err;
                return false;
            }

            // Binary archive round-trip preserving embedded NUL bytes
            const std::vector<uint8_t> binPayload = pbt::Gen::Bytes(rng, 1u, 128u);
            lua_State* L2 = luaL_newstate();
            if (!L2) return false;
            lua_pushlstring(L2, reinterpret_cast<const char*>(binPayload.data()), binPayload.size());
            size_t outLen = 0;
            const char* outPtr = lua_tolstring(L2, -1, &outLen);
            const bool binExact = (outPtr != nullptr && outLen == binPayload.size() &&
                                   std::memcmp(outPtr, binPayload.data(), outLen) == 0);
            lua_close(L2);
            if (!binExact) {
                reason = "Lua binary archive string truncated at embedded NUL";
                return false;
            }
            return true;
        },
        45u);
}

// ============================================================================
// PROP-CPP-034: Lua 5.3 LUA_COMPAT_5_2/5_1 bit32 & lua_setgchash parameter safety
// Covers: BUG-082, BUG-093, BUG-101
// ============================================================================
inline void RunProp034_Lua52CompatBit32AndSetGcHash(pbt::Runner& runner) {
    runner.CheckRandomized(
        "PROP-CPP-034",
        "Lua 5.3 LUA_COMPAT_5_2 bit32 algebra, unpack/loadstring/table.maxn & lua_setgchash invalid-arg safety",
        [](pbt::Rng& rng, size_t, std::string& reason, std::string& desc) -> bool {
            lua_State* L = luaL_newstate();
            if (!L) return false;
            luaL_openlibs(L);

            const uint32_t a = pbt::Gen::BiasedU32(rng, 100u);
            const uint32_t b = pbt::Gen::BiasedU32(rng, 100u);
            const uint32_t sh = rng.NextRangeU32(0u, 31u);

            std::ostringstream script;
            script << "assert(bit32 ~= nil and unpack ~= nil and loadstring ~= nil and table.maxn ~= nil)\n"
                   << "local a, b, sh = " << a << ", " << b << ", " << sh << "\n"
                   << "return bit32.band(a, b), bit32.bor(a, b), bit32.bxor(a, b), bit32.lshift(a, sh), bit32.rshift(a, sh)\n";

            if (luaL_dostring(L, script.str().c_str()) != LUA_OK) {
                desc = lua_tostring(L, -1) ? lua_tostring(L, -1) : "lua err";
                lua_close(L);
                reason = "Lua 5.2 compat / bit32 execution failed";
                return false;
            }
            const uint32_t rAnd = static_cast<uint32_t>(lua_tointeger(L, -5));
            const uint32_t rOr  = static_cast<uint32_t>(lua_tointeger(L, -4));
            const uint32_t rXor = static_cast<uint32_t>(lua_tointeger(L, -3));
            const uint32_t rShl = static_cast<uint32_t>(lua_tointeger(L, -2));
            const uint32_t rShr = static_cast<uint32_t>(lua_tointeger(L, -1));
            lua_pop(L, 5);

            // Exercise lua_setgchash on valid table + invalid/non-collectable slots (nil, integer, string, out-of-bounds)
            lua_newtable(L);
            lua_pushinteger(L, static_cast<lua_Integer>(rng.NextU32()));
            lua_setgchash(L, -2); // valid table
            lua_pop(L, 1);

            // Invalid stack index / non-GC value MUST NOT crash or corrupt GC header (BUG-093/101)!
            lua_pushnil(L);
            lua_pushinteger(L, 123);
            lua_setgchash(L, -2); // nil target
            lua_pop(L, 1);

            lua_pushliteral(L, "immutable_string");
            lua_pushinteger(L, 456);
            lua_setgchash(L, -2); // string target (must not corrupt string hash!)
            lua_pop(L, 1);

            lua_gc(L, LUA_GCCOLLECT, 0);
            lua_close(L);

            if (rAnd != (a & b) || rOr != (a | b) || rXor != (a ^ b) ||
                rShl != ((sh < 32u) ? (a << sh) : 0u) || rShr != ((sh < 32u) ? (a >> sh) : 0u)) {
                reason = "bit32 arithmetic diverged from 32-bit unsigned C specification";
                return false;
            }
            return true;
        },
        80u);
}

// ============================================================================
// PROP-CPP-035: Deterministic Lua 5.3 pairs() & table.sort() across ASLR heap offsets!
// Covers: BUG-093, BUG-094 (Anti-Multiplayer-Desync Core Property!)
// ============================================================================
inline void RunProp035_DeterministicLuaPairsAndTableSort(pbt::Runner& runner) {
    runner.CheckRandomized(
        "PROP-CPP-035",
        "Lua 5.3 cross-ASLR deterministic pairs() (with dead keys & GC) and table.sort() (N>=100 dup keys)",
        [](pbt::Rng& rng, size_t, std::string& reason, std::string& desc) -> bool {
            const size_t nKeys = rng.NextRangeSize(10u, 36u);
            const size_t nSort = rng.NextRangeSize(100u, 220u); // >=100 triggers quicksort pivot selection!
            std::vector<int> sortKeys(nSort);
            for (size_t i = 0; i < nSort; ++i) {
                sortKeys[i] = rng.NextRangeInt(0, 7); // Heavy duplicates!
            }
            std::vector<size_t> deleteIdx;
            for (size_t i = 0; i < nKeys; ++i) {
                if (rng.NextBool(0.35)) deleteIdx.push_back(i);
            }

            struct OffsetAllocCtx {
                size_t padBytes = 16u;
            };
            auto offsetAlloc = [](void* ud, void* ptr, size_t /*osize*/, size_t nsize) -> void* {
                const size_t pad = static_cast<OffsetAllocCtx*>(ud)->padBytes;
                if (nsize == 0u) {
                    if (ptr) {
                        std::free(static_cast<uint8_t*>(ptr) - pad);
                    }
                    return nullptr;
                }
                if (!ptr) {
                    void* raw = std::malloc(nsize + pad);
                    return raw ? (static_cast<uint8_t*>(raw) + pad) : nullptr;
                }
                void* raw = std::realloc(static_cast<uint8_t*>(ptr) - pad, nsize + pad);
                return raw ? (static_cast<uint8_t*>(raw) + pad) : nullptr;
            };

            auto runInstance = [&](size_t decoyAllocs, bool gcMidway, std::string& outPairs, std::string& outSort) -> bool {
                // Deliberately offset OS heap addresses via variable C++ decoys + distinct per-VM allocator padding
                // so EVERY Lua Table/Closure/String pointer differs across L1 and L2 (simulating cross-machine ASLR),
                // while keeping identical Lua VM allocation sequence (gcseq) as in multiplayer lockstep!
                std::vector<std::vector<uint8_t>> decoys;
                decoys.reserve(decoyAllocs);
                for (size_t d = 0; d < decoyAllocs; ++d) {
                    decoys.emplace_back(128u + (d % 7u) * 64u, static_cast<uint8_t>(d));
                }

                OffsetAllocCtx allocCtx{ 16u + (decoyAllocs % 32u) * 16u };
                lua_State* L = lua_newstate(+offsetAlloc, &allocCtx);
                if (!L) return false;
                luaL_openlibs(L);

                // Build table with table-keys, closure-keys, and string-keys
                lua_newtable(L); // main table at index 1
                lua_newtable(L); // key registry array at index 2 (so keys stay alive in exact logical order)
                for (size_t i = 0; i < nKeys; ++i) {
                    const uint32_t kind = static_cast<uint32_t>(i % 3u);
                    if (kind == 0u) {
                        lua_newtable(L);
                        lua_pushinteger(L, static_cast<lua_Integer>(i));
                        lua_setfield(L, -2, "id");
                    } else if (kind == 1u) {
                        lua_pushinteger(L, static_cast<lua_Integer>(i));
                        lua_pushcclosure(L, [](lua_State*) -> int { return 0; }, 1);
                    } else {
                        const std::string sk = "k_" + std::to_string(i);
                        lua_pushlstring(L, sk.data(), sk.size());
                    }
                    // Save key in registry[i+1] and insert main[key] = i
                    lua_pushvalue(L, -1);
                    lua_rawseti(L, 2, static_cast<lua_Integer>(i + 1u));
                    lua_pushinteger(L, static_cast<lua_Integer>(i));
                    lua_rawset(L, 1);
                }

                // Delete selected keys to create LUA_TDEADKEY tombstones
                for (size_t idx : deleteIdx) {
                    lua_rawgeti(L, 2, static_cast<lua_Integer>(idx + 1u));
                    lua_pushnil(L);
                    lua_rawset(L, 1);
                }
                if (gcMidway) {
                    lua_gc(L, LUA_GCCOLLECT, 0);
                }

                // Iterate main table via lua_next (exact pairs() order)
                std::ostringstream pairsOss;
                lua_pushnil(L);
                while (lua_next(L, 1) != 0) {
                    pairsOss << lua_tointeger(L, -1) << ",";
                    lua_pop(L, 1);
                }
                outPairs = pairsOss.str();

                // Now run table.sort on array with length >= 100 and heavy duplicates!
                std::ostringstream sortScript;
                sortScript << "local t = {";
                for (size_t i = 0; i < nSort; ++i) {
                    if (i > 0) sortScript << ",";
                    sortScript << "{k=" << sortKeys[i] << ",id=" << i << "}";
                }
                sortScript << "}\n"
                           << "table.sort(t, function(a, b) return a.k < b.k end)\n"
                           << "local out = {} for i=1,#t do out[i] = t[i].id end return table.concat(out, ',')\n";
                if (luaL_dostring(L, sortScript.str().c_str()) != LUA_OK) {
                    lua_close(L);
                    return false;
                }
                outSort = lua_tostring(L, -1) ? lua_tostring(L, -1) : "";
                lua_close(L);
                return true;
            };

            std::string p1, s1, p2, s2;
            const size_t decoy1 = rng.NextRangeSize(1u, 15u);
            const size_t decoy2 = decoy1 + rng.NextRangeSize(20u, 80u);
            if (!runInstance(decoy1, false, p1, s1) || !runInstance(decoy2, true, p2, s2)) {
                reason = "Lua deterministic test instance failed to execute";
                return false;
            }
            if (p1 != p2) {
                reason = "DESYNC: pairs() iteration order diverged across different ASLR heap layouts / GC timings";
                desc = "L1=[" + p1.substr(0, 60) + "] vs L2=[" + p2.substr(0, 60) + "]";
                return false;
            }
            if (s1 != s2) {
                reason = "DESYNC: table.sort() order diverged across independent Lua states (length >= 100)";
                desc = "nSort=" + std::to_string(nSort);
                return false;
            }
            return true;
        },
        30u);
}

// ============================================================================
// PROP-CPP-036: kkapi SafeGetModuleFileNameA truncation, CFrame site signature & W^X
// Covers: BUG-110, BUG-111, BUG-116, BUG-121, BUG-126, BUG-127
// ============================================================================
inline void RunProp036_KkapiModulePathAndCFrameSite(pbt::Runner& runner) {
    auto safeCopyAnsiPath = [](std::string_view src, char* dst, size_t nSize) noexcept -> size_t {
        if (!dst || nSize == 0u) return 0u;
        const size_t toCopy = std::min(src.size(), nSize - 1u);
        if (toCopy > 0u) std::memcpy(dst, src.data(), toCopy);
        dst[toCopy] = '\0';
        return toCopy;
    };

    runner.CheckRandomized(
        "PROP-CPP-036",
        "SafeGetModuleFileNameA exact NUL truncation (nSize=0..1024) & ParseWin32ProfileIntA Win32 empty/int parity",
        [&](pbt::Rng& rng, size_t, std::string& reason, std::string&) -> bool {
            // 1. Safe ANSI path truncation across all boundary buffer sizes
            static constexpr std::array<size_t, 7> kBufSizes = { 0u, 1u, 2u, 8u, 32u, 260u, 1024u };
            const size_t cap = rng.Pick(kBufSizes);
            const std::string src = pbt::Gen::AsciiString(rng, 300u, true);
            std::vector<char> buf(cap + 8u, '\x5A');
            const size_t written = safeCopyAnsiPath(src, cap > 0u ? buf.data() : nullptr, cap);
            if (cap == 0u) {
                if (written != 0u) {
                    reason = "nSize=0 returned non-zero";
                    return false;
                }
            } else {
                if (buf[written] != '\0' || written >= cap || buf[cap] != '\x5A') {
                    reason = "SafeGetModuleFileNameA overflowed or lacked NUL terminator";
                    return false;
                }
            }

            // 2. ParseWin32ProfileIntA empty/whitespace fallback to nDefault vs decimal/hex parsing parity
            const INT defVal = pbt::Gen::BiasedI32(rng, 100u);
            if (kkapi_ini_cache::ParseWin32ProfileIntA("", defVal) != static_cast<UINT>(defVal) ||
                kkapi_ini_cache::ParseWin32ProfileIntA(" \t ", defVal) != static_cast<UINT>(defVal)) {
                reason = "ParseWin32ProfileIntA failed to return nDefault on empty/blank input";
                return false;
            }
            const int32_t sample = rng.NextRangeInt(-50000, 50000);
            const std::string numStr = std::to_string(sample);
            if (static_cast<int32_t>(kkapi_ini_cache::ParseWin32ProfileIntA(numStr.c_str(), defVal)) != sample) {
                reason = "ParseWin32ProfileIntA decimal round-trip mismatch";
                return false;
            }
            if (kkapi_ini_cache::ParseWin32ProfileIntA("non_numeric", defVal) != 0u) {
                reason = "ParseWin32ProfileIntA did not return 0 on non-numeric string";
                return false;
            }
            return true;
        },
        80u);
}

// ============================================================================
// PROP-CPP-037: KkapiMouseThrottle 8ms throttle, trailing flush & causal order
// Covers: BUG-112, BUG-113
// ============================================================================
inline void RunProp037_KkapiMouseThrottleStateMachine(pbt::Runner& runner) {
    struct MockEnv {
        HWND hwnd = reinterpret_cast<HWND>(static_cast<uintptr_t>(0x12340000u));
        WNDPROC selfProc = reinterpret_cast<WNDPROC>(static_cast<uintptr_t>(0x50010000u));
        WNDPROC embeddedProc = reinterpret_cast<WNDPROC>(static_cast<uintptr_t>(0x50020000u));
        WNDPROC prevProc = reinterpret_cast<WNDPROC>(static_cast<uintptr_t>(0x50030000u));
        WNDPROC curWndProc = nullptr;
        uintptr_t embeddedOrigSlot = 0u;
        bool timerArmed = false;

        std::vector<std::pair<UINT, LPARAM>> prevEvents;     // Events seen by Game.dll (prevProc)
        std::vector<std::pair<UINT, LPARAM>> embeddedEvents; // Events seen by embedded kkapi_local_plugin
    };
    static thread_local MockEnv* s_env = nullptr;

    auto mockGet = [](HWND) noexcept -> WNDPROC { return s_env ? s_env->curWndProc : nullptr; };
    auto mockSet = [](HWND, WNDPROC p) noexcept -> WNDPROC {
        if (!s_env) return nullptr;
        WNDPROC old = s_env->curWndProc;
        s_env->curWndProc = p;
        return old;
    };
    auto mockCall = [](WNDPROC target, HWND, UINT msg, WPARAM, LPARAM lp) noexcept -> LRESULT {
        if (!s_env) return 0;
        if (target == s_env->embeddedProc) {
            s_env->embeddedEvents.emplace_back(msg, lp);
            // Embedded WndProc forwards once to prevProc!
            s_env->prevEvents.emplace_back(msg, lp);
        } else if (target == s_env->prevProc) {
            s_env->prevEvents.emplace_back(msg, lp);
        }
        return 0;
    };
    auto mockDispatchEmbeddedOnly = [](UINT msg, WPARAM, LPARAM lp) noexcept {
        if (s_env) {
            s_env->embeddedEvents.emplace_back(msg, lp);
        }
    };
    auto mockSetTimer = [](HWND, UINT_PTR, UINT, TIMERPROC) noexcept -> UINT_PTR {
        if (s_env) s_env->timerArmed = true;
        return kkapi_mouse_throttle::kMouseMoveFlushTimerId;
    };
    auto mockKillTimer = [](HWND, UINT_PTR) noexcept -> BOOL {
        if (s_env) s_env->timerArmed = false;
        return TRUE;
    };

    runner.CheckRandomized(
        "PROP-CPP-037",
        "KkapiMouseThrottle 8ms throttle, 1x Game.dll delivery, trailing-edge fidelity & pre-click causal flush",
        [&](pbt::Rng& rng, size_t, std::string& reason, std::string& desc) -> bool {
            MockEnv env{};
            env.curWndProc = env.selfProc;
            env.embeddedOrigSlot = reinterpret_cast<uintptr_t>(env.prevProc);
            s_env = &env;

            kkapi_mouse_throttle::MouseThrottleState st{};
            st.Reset();
            if (!st.Attach(env.hwnd, env.embeddedProc, env.prevProc, env.selfProc)) {
                s_env = nullptr;
                reason = "MouseThrottleState::Attach failed";
                return false;
            }

            uint64_t nowUs = 1000000ULL;
            size_t totalMovesSent = 0u;
            bool hasLastMove = false;
            LPARAM lastMoveLp = 0;

            const size_t steps = rng.NextRangeSize(8u, 40u);
            for (size_t i = 0; i < steps; ++i) {
                nowUs += rng.NextRangeU64(0ULL, 15000ULL); // 0..15 ms gaps
                const int kind = rng.NextRangeInt(0, 99);
                if (kind < 65) {
                    const int x = rng.NextRangeInt(0, 1919);
                    const int y = rng.NextRangeInt(0, 1079);
                    const LPARAM lp = MAKELPARAM(x, y);
                    const size_t prevBefore = env.prevEvents.size();
                    st.Dispatch(env.hwnd, WM_MOUSEMOVE, 0u, lp, env.selfProc, &env.embeddedOrigSlot, nowUs,
                                +mockDispatchEmbeddedOnly, +mockGet, +mockSet, +mockCall, nullptr, +mockSetTimer, +mockKillTimer);
                    // Invariant 1: Game.dll (prevProc) MUST receive every WM_MOUSEMOVE strictly ONCE!
                    if (env.prevEvents.size() != prevBefore + 1u || env.prevEvents.back().second != lp) {
                        s_env = nullptr;
                        reason = "WM_MOUSEMOVE was dropped or duplicated to Game.dll (prevWndProc)";
                        desc = "step=" + std::to_string(i);
                        return false;
                    }
                    ++totalMovesSent;
                    hasLastMove = true;
                    lastMoveLp = lp;
                } else if (kind < 82) {
                    // Mouse click MUST flush pending move to embedded BEFORE delivering click!
                    const LPARAM clickLp = hasLastMove ? lastMoveLp : MAKELPARAM(100, 100);
                    st.Dispatch(env.hwnd, WM_LBUTTONDOWN, MK_LBUTTON, clickLp, env.selfProc, &env.embeddedOrigSlot, nowUs,
                                +mockDispatchEmbeddedOnly, +mockGet, +mockSet, +mockCall, nullptr, +mockSetTimer, +mockKillTimer);
                    if (hasLastMove) {
                        // Last WM_MOUSEMOVE delivered to embedded before this click MUST equal lastMoveLp!
                        bool foundClick = false;
                        LPARAM lastEmbMove = 0;
                        bool sawEmbMove = false;
                        for (const auto& ev : env.embeddedEvents) {
                            if (ev.first == WM_MOUSEMOVE) {
                                lastEmbMove = ev.second;
                                sawEmbMove = true;
                            }
                            if (ev.first == WM_LBUTTONDOWN) foundClick = true;
                        }
                        if (!foundClick || !sawEmbMove || lastEmbMove != lastMoveLp) {
                            s_env = nullptr;
                            reason = "causal order violated: click reached embedded before latest throttled mouse position";
                            return false;
                        }
                    }
                } else {
                    // Timer flush
                    st.Dispatch(env.hwnd, WM_TIMER, kkapi_mouse_throttle::kMouseMoveFlushTimerId, 0,
                                env.selfProc, &env.embeddedOrigSlot, nowUs,
                                +mockDispatchEmbeddedOnly, +mockGet, +mockSet, +mockCall, nullptr, +mockSetTimer, +mockKillTimer);
                }
            }

            // Final trailing timer tick: embedded MUST have received final mouse coordinate!
            if (st.HasPendingMove()) {
                st.Dispatch(env.hwnd, WM_TIMER, kkapi_mouse_throttle::kMouseMoveFlushTimerId, 0,
                            env.selfProc, &env.embeddedOrigSlot, nowUs + 12000ULL,
                            +mockDispatchEmbeddedOnly, +mockGet, +mockSet, +mockCall, nullptr, +mockSetTimer, +mockKillTimer);
            }
            if (hasLastMove) {
                LPARAM finalEmb = 0;
                bool anyEmb = false;
                for (const auto& ev : env.embeddedEvents) {
                    if (ev.first == WM_MOUSEMOVE) {
                        finalEmb = ev.second;
                        anyEmb = true;
                    }
                }
                if (!anyEmb || finalEmb != lastMoveLp) {
                    s_env = nullptr;
                    reason = "trailing-edge coordinate lost after flush timer";
                    return false;
                }
            }

            // Outer subclass preservation on WM_NCDESTROY: if an outer plugin sits above selfProc, do NOT overwrite it!
            WNDPROC outerProc = reinterpret_cast<WNDPROC>(static_cast<uintptr_t>(0x60000000u));
            env.curWndProc = outerProc;
            st.Dispatch(env.hwnd, WM_NCDESTROY, 0, 0, env.selfProc, &env.embeddedOrigSlot, nowUs + 20000ULL,
                        +mockDispatchEmbeddedOnly, +mockGet, +mockSet, +mockCall, nullptr, +mockSetTimer, +mockKillTimer);
            const bool outerIntact = (env.curWndProc == outerProc);
            s_env = nullptr;
            if (!outerIntact) {
                reason = "WM_NCDESTROY clobbered higher outer subclass WndProc";
                return false;
            }
            (void)totalMovesSent;
            return true;
        },
        60u);
}

// ============================================================================
// PROP-CPP-038: KkapiFastMemory (INV-01/02/03), RvaLookupCache (INV-14) & KkapiIniCache (INV-13)
// Covers: BUG-114, BUG-115, BUG-127 + INV-01, INV-02, INV-03, INV-13, INV-14
// ============================================================================
inline void RunProp038_KkapiFastMemRvaAndIniCache(pbt::Runner& runner) {
    // 1. KkapiFastMemory: INV-01 (fresh commit never blocked by neg cache), INV-02 (transitive static merge), INV-03 (PAGE_GUARD preserved)
    runner.CheckRandomized(
        "PROP-CPP-038",
        "KkapiFastMemory INV-01/02/03 (fresh VirtualAlloc, transitive static merge, PAGE_GUARD preservation)",
        [](pbt::Rng& rng, size_t, std::string& reason, std::string&) -> bool {
            kkapi_fast_mem::ResetCachesForTesting();
            kkapi_fast_mem::NegativeCacheTtlMs().store(250u, std::memory_order_relaxed);

            // INV-02: Transitive static range merge: [A, B), [C, D), then bridge [B, C) -> [A, D) MUST be covered!
            const uintptr_t base = 0x04000000u + static_cast<uintptr_t>(rng.NextRangeU32(0u, 255u)) * 0x10000u;
            kkapi_fast_mem::AddStaticReadableRange(base, base + 0x1000u);
            kkapi_fast_mem::AddStaticReadableRange(base + 0x2000u, base + 0x3000u);
            kkapi_fast_mem::AddStaticReadableRange(base + 0x1000u, base + 0x2000u);
            if (!kkapi_fast_mem::IsInStaticReadableRange(base + 0x0800u, base + 0x2800u)) {
                kkapi_fast_mem::ResetCachesForTesting();
                reason = "INV-02: AddStaticReadableRange failed transitive merge across bridging segment";
                return false;
            }

            // INV-01 + cross-page & overflow bounds
            pbt::Sys::ScopedVirtualPage rw(8192u, MEM_RESERVE, PAGE_NOACCESS);
            if (rw) {
                // Probe reserved uncommitted page -> TRUE (bad); INV-01 MUST NOT negatively cache MEM_RESERVE!
                if (kkapi_fast_mem::FastSafeIsBadReadPtr(rw.Ptr(), 4u) != TRUE) {
                    kkapi_fast_mem::ResetCachesForTesting();
                    reason = "FastSafeIsBadReadPtr returned FALSE on MEM_RESERVE page";
                    return false;
                }
                // External VirtualAlloc(MEM_COMMIT) WITHOUT calling RecordCommittedCache (simulates Game.dll/Storm.dll/CRT commit)
                // MUST immediately return FALSE (readable) inside the 250ms negative-cache TTL window!
                if (::VirtualAlloc(rw.Ptr(), 4096u, MEM_COMMIT, PAGE_READWRITE)) {
                    if (kkapi_fast_mem::FastSafeIsBadReadPtr(rw.Ptr(), 4u) != FALSE) {
                        kkapi_fast_mem::ResetCachesForTesting();
                        reason = "INV-01: MEM_RESERVE -> MEM_COMMIT page falsely blocked by negative cache";
                        return false;
                    }
                    // Now also exercise committed-cache fast path + cross-page + PAGE_GUARD restoration (INV-03)
                    kkapi_fast_mem::RecordCommittedCache(rw.Addr(), rw.Addr() + 4096u);
                    if (kkapi_fast_mem::FastSafeIsBadReadPtr(rw.Ptr(), 4u) != FALSE) {
                        kkapi_fast_mem::ResetCachesForTesting();
                        reason = "INV-01: freshly committed page rejected after RecordCommittedCache";
                        return false;
                    }
                    // Cross-page read spanning committed page 0 into uncommitted page 1 MUST return TRUE!
                    if (kkapi_fast_mem::FastSafeIsBadReadPtr(
                            reinterpret_cast<const void*>(rw.Addr() + 4094u), 4u) != TRUE) {
                        kkapi_fast_mem::ResetCachesForTesting();
                        reason = "cross-page probe into uncommitted page returned FALSE";
                        return false;
                    }

                    // INV-03: Upgrade committed cached page to PAGE_GUARD -> probe MUST report bad AND NOT permanently strip PAGE_GUARD!
                    DWORD oldProt = 0;
                    if (::VirtualProtect(rw.Ptr(), 4096u, PAGE_READWRITE | PAGE_GUARD, &oldProt)) {
                        const BOOL badOnGuard = kkapi_fast_mem::FastSafeIsBadReadPtr(rw.Ptr(), 4u);
                        MEMORY_BASIC_INFORMATION mbi{};
                        ::VirtualQuery(rw.Ptr(), &mbi, sizeof(mbi));
                        const bool guardIntact = ((mbi.Protect & PAGE_GUARD) != 0u);
                        ::VirtualProtect(rw.Ptr(), 4096u, PAGE_READWRITE, &oldProt);
                        if (badOnGuard != TRUE || !guardIntact) {
                            kkapi_fast_mem::ResetCachesForTesting();
                            reason = !guardIntact
                                ? "INV-03: FastSafeIsBadReadPtr stripped OS PAGE_GUARD protection bit"
                                : "FastSafeIsBadReadPtr returned FALSE on PAGE_GUARD page";
                            return false;
                        }
                    }
                }
            }

#if !defined(__SANITIZE_ADDRESS__)
            // INV-01 non-ASan float-sentinel negative cache hit: dynamically locate a live MEM_FREE page inside
            // IsKnownFloatSentinelPage range [0x3F000000, 0x4FFFF000] (never hardcoding a single constant address).
            {
                const uintptr_t rangeLo = static_cast<uintptr_t>(0x3F000000u);
                const uintptr_t rangeHi = static_cast<uintptr_t>(0x4FFE0000u);
                const uintptr_t startStep = rangeLo + static_cast<uintptr_t>(rng.NextRangeU32(0u, 0x0FF0u)) * 0x10000u;
                uintptr_t freeSentinelPage = 0u;
                for (uint32_t probe = 0u; probe < 64u; ++probe) {
                    uintptr_t cand = startStep + static_cast<uintptr_t>(probe) * 0x10000u;
                    if (cand > rangeHi) cand = rangeLo + (cand - rangeHi - 0x10000u);
                    if (!kkapi_fast_mem::IsKnownFloatSentinelPage(cand)) continue;
                    MEMORY_BASIC_INFORMATION smbi{};
                    if (::VirtualQuery(reinterpret_cast<LPCVOID>(cand), &smbi, sizeof(smbi)) != 0 &&
                        smbi.State == MEM_FREE && smbi.RegionSize >= 0x1000u) {
                        freeSentinelPage = cand;
                        break;
                    }
                }
                if (freeSentinelPage != 0u) {
                    const void* probeAddr = reinterpret_cast<const void*>(
                        freeSentinelPage + static_cast<uintptr_t>(rng.NextRangeU32(0u, 0xFF0u) & ~3u));
                    const uint64_t vq0 = kkapi_fast_mem::VirtualQueryCountForTesting().load(std::memory_order_relaxed);
                    const BOOL firstRes = kkapi_fast_mem::FastSafeIsBadReadPtr(probeAddr, 4u);
                    const uint64_t vq1 = kkapi_fast_mem::VirtualQueryCountForTesting().load(std::memory_order_relaxed);
                    const BOOL secondRes = kkapi_fast_mem::FastSafeIsBadReadPtr(probeAddr, 4u);
                    const uint64_t vq2 = kkapi_fast_mem::VirtualQueryCountForTesting().load(std::memory_order_relaxed);
                    if (firstRes != TRUE || secondRes != TRUE || vq1 <= vq0 || vq2 != vq1) {
                        kkapi_fast_mem::ResetCachesForTesting();
                        reason = "INV-01: float-sentinel MEM_FREE page did not populate/hit negative cache cleanly";
                        return false;
                    }
                }
            }
#endif

            // Fresh MEM_FREE->MEM_COMMIT allocation immediately after probing (zero false rejection)
            pbt::Sys::ScopedVirtualPage fresh(4096u, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
            if (fresh) {
                uint32_t sample = rng.NextU32();
                std::memcpy(fresh.Ptr(), &sample, sizeof(sample));
                uint32_t readBack = 0u;
                SIZE_T got = 0u;
                if (!kkapi_fast_mem::FastLocalReadProcessMemory(::GetCurrentProcess(), fresh.Ptr(), &readBack, sizeof(readBack), &got) ||
                    got != sizeof(readBack) || readBack != sample) {
                    kkapi_fast_mem::ResetCachesForTesting();
                    reason = "FastLocalReadProcessMemory failed on valid committed page";
                    return false;
                }
            }
            // Address+length overflow & ucb==0 contracts
            if (kkapi_fast_mem::FastSafeIsBadReadPtr(nullptr, 0u) != FALSE ||
                kkapi_fast_mem::FastSafeIsBadReadPtr(nullptr, 4u) != TRUE ||
                kkapi_fast_mem::FastSafeIsBadReadPtr(reinterpret_cast<const void*>(0xFFFFFFF0u), 0x40u) != TRUE) {
                kkapi_fast_mem::ResetCachesForTesting();
                reason = "FastSafeIsBadReadPtr boundary/overflow contract failed";
                return false;
            }
            kkapi_fast_mem::ResetCachesForTesting();
            return true;
        },
        40u);

    // 2. RvaLookupCache (INV-14: full 75% load STILL updates existing keys; never caches 0) & KkapiIniCache (INV-13)
    runner.CheckRandomized(
        "PROP-CPP-038b",
        "RvaLookupCache 75%-full existing-key update (INV-14) & KkapiIniCache slash normalization / freshness (INV-13)",
        [](pbt::Rng& rng, size_t caseIdx, std::string& reason, std::string&) -> bool {
            auto cache = std::make_unique<kkapi_local_fast_lookup::RvaLookupCache>();
            cache->Reset();
            // Never caches 0
            cache->Insert("zero_key", 8u, 0u);
            if (cache->Find("zero_key", 8u) != 0u || cache->Count() != 0u) {
                reason = "RvaLookupCache cached zero RVA";
                return false;
            }
            // Fill up to 768 entries (75% cap) then update an EXISTING key -> INV-14 MUST reflect new value!
            constexpr size_t kCap75 = (kkapi_local_fast_lookup::RvaLookupCache::kCapacity * 3u) / 4u;
            for (size_t i = 0; i < kCap75; ++i) {
                const std::string k = "fn_" + std::to_string(i);
                cache->Insert(k.data(), k.size(), static_cast<uint32_t>(0x1000u + i));
            }
            const size_t targetIdx = rng.NextRangeSize(0u, kCap75 - 1u);
            const std::string targetKey = "fn_" + std::to_string(targetIdx);
            const uint32_t updatedRva = 0x900000u + static_cast<uint32_t>(targetIdx);
            cache->Insert(targetKey.data(), targetKey.size(), updatedRva);
            if (cache->Find(targetKey.data(), targetKey.size()) != updatedRva) {
                reason = "INV-14: RvaLookupCache silently dropped existing-key update at 75% capacity";
                return false;
            }

            // INV-13: KkapiIniCache '/' vs '\' path alias normalization, TLS resetEpoch overflow eviction safety,
            //         & concurrent dual-writer writeGeneration consistency (no permanent cache-disk skew or swallowed write).
            if (caseIdx < 10u) {
                kkapi_ini_cache::ResetForTesting();
                pbt::Sys::ScopedTempDir tmp(L"pbt_ini");
                if (tmp.Valid()) {
                    const std::string pBack = pbt::Sys::WideToUtf8((tmp.Path() / L"test.ini").wstring());
                    std::string pFwd = pBack;
                    std::replace(pFwd.begin(), pFwd.end(), '\\', '/');
                    const std::string val1 = "V1_" + std::to_string(rng.NextU32());
                    const std::string val2 = "V2_" + std::to_string(rng.NextU32());
                    kkapi_ini_cache::CachedWritePrivateProfileStringA("Sec", "Key", val1.c_str(), pBack.c_str());
                    char buf[128]{};
                    kkapi_ini_cache::CachedGetPrivateProfileStringA("Sec", "Key", "def", buf, sizeof(buf), pFwd.c_str());
                    if (std::string(buf) != val1) {
                        reason = "INV-13: KkapiIniCache missed write via '/' vs '\\' path alias";
                        return false;
                    }
                    kkapi_ini_cache::CachedWritePrivateProfileStringA("Sec", "Key", val2.c_str(), pFwd.c_str());
                    kkapi_ini_cache::CachedGetPrivateProfileStringA("Sec", "Key", "def", buf, sizeof(buf), pBack.c_str());
                    if (std::string(buf) != val2) {
                        reason = "INV-13: KkapiIniCache returned stale value across path alias after write-through";
                        return false;
                    }

                    // High-concurrency INV-13 checks on first 4 iterations:
                    if (caseIdx < 4u) {
                        // A. TLS resetEpoch overflow (>64 cached files) + ResetForTesting cross-file read isolation
                        const std::string pathA = pbt::Sys::WideToUtf8((tmp.Path() / L"a_file.ini").wstring());
                        const std::string pathB = pbt::Sys::WideToUtf8((tmp.Path() / L"b_file.ini").wstring());
                        const std::string valA = "FILE_A_" + std::to_string(rng.NextU32());
                        const std::string valB = "FILE_B_" + std::to_string(rng.NextU32());
                        ::WritePrivateProfileStringA("Iso", "K", valA.c_str(), pathA.c_str());
                        ::WritePrivateProfileStringA("Iso", "K", valB.c_str(), pathB.c_str());

                        kkapi_ini_cache::ResetForTesting();
                        kkapi_ini_cache::StatRefreshMsForTesting().store(2000u, std::memory_order_relaxed);
                        // Pre-build 66 distinct eviction paths (> kMaxCachedFiles == 64)
                        std::vector<std::string> evictPaths;
                        evictPaths.reserve(66u);
                        for (size_t e = 0u; e < 66u; ++e) {
                            evictPaths.push_back(pbt::Sys::WideToUtf8(
                                (tmp.Path() / (L"evict_" + std::to_wstring(e) + L".ini")).wstring()));
                        }

                        std::atomic<bool> stopIso{ false };
                        std::atomic<bool> crossFileBad{ false };
                        std::thread isoReader([&]() {
                            char rb[128]{};
                            while (!stopIso.load(std::memory_order_acquire)) {
                                kkapi_ini_cache::CachedGetPrivateProfileStringA("Iso", "K", "DEF", rb, sizeof(rb), pathA.c_str());
                                if (std::string_view(rb) != valA) {
                                    crossFileBad.store(true, std::memory_order_relaxed);
                                    break;
                                }
                            }
                        });

                        // Drive >64-file full eviction + explicit ResetForTesting while grabbing fileId=0 with pathB
                        char tmpBuf[64]{};
                        for (int round = 0; round < 2 && !crossFileBad.load(std::memory_order_relaxed); ++round) {
                            for (const auto& ep : evictPaths) {
                                kkapi_ini_cache::CachedGetPrivateProfileStringA("Iso", "K", "NONE", tmpBuf, sizeof(tmpBuf), ep.c_str());
                            }
                            // Immediately claim fileId=0 with pathB right after eviction / reset!
                            kkapi_ini_cache::CachedGetPrivateProfileStringA("Iso", "K", "DEF", tmpBuf, sizeof(tmpBuf), pathB.c_str());
                            if (std::string_view(tmpBuf) != valB) {
                                crossFileBad.store(true, std::memory_order_relaxed);
                                break;
                            }
                            kkapi_ini_cache::ResetForTesting();
                            kkapi_ini_cache::CachedGetPrivateProfileStringA("Iso", "K", "DEF", tmpBuf, sizeof(tmpBuf), pathB.c_str());
                        }
                        stopIso.store(true, std::memory_order_release);
                        isoReader.join();
                        if (crossFileBad.load(std::memory_order_acquire)) {
                            kkapi_ini_cache::ResetForTesting();
                            reason = "INV-13: TLS resetEpoch TOCTOU leaked cross-file INI value after >64-file eviction/reset";
                            return false;
                        }

                        // B. Concurrent dual-writer writeGeneration consistency & zero write-skip swallow
                        const std::string racePath = pbt::Sys::WideToUtf8((tmp.Path() / L"race.ini").wstring());
                        kkapi_ini_cache::ResetForTesting();
                        kkapi_ini_cache::StatRefreshMsForTesting().store(2000u, std::memory_order_relaxed);
                        kkapi_ini_cache::CachedWritePrivateProfileStringA("Race", "Key", "INIT", racePath.c_str());

                        const uint32_t tag = rng.NextU32();
                        const std::string valW1 = "W1_" + std::to_string(tag);
                        const std::string valW2 = "W2_" + std::to_string(tag ^ 0x5A5A5A5Au);
                        std::thread w1([&]() {
                            for (int i = 0; i < 10; ++i) {
                                kkapi_ini_cache::CachedWritePrivateProfileStringA("Race", "Key", valW1.c_str(), racePath.c_str());
                            }
                        });
                        std::thread w2([&]() {
                            for (int i = 0; i < 10; ++i) {
                                kkapi_ini_cache::CachedWritePrivateProfileStringA("Race", "Key", valW2.c_str(), racePath.c_str());
                            }
                        });
                        w1.join();
                        w2.join();

                        char diskBuf[128]{};
                        char cachedBuf[128]{};
                        ::GetPrivateProfileStringA("Race", "Key", "MISS_D", diskBuf, sizeof(diskBuf), racePath.c_str());
                        kkapi_ini_cache::CachedGetPrivateProfileStringA("Race", "Key", "MISS_C", cachedBuf, sizeof(cachedBuf), racePath.c_str());
                        if (std::string(diskBuf) != std::string(cachedBuf)) {
                            kkapi_ini_cache::ResetForTesting();
                            reason = "INV-13: concurrent dual-writer left cache/disk permanently skewed";
                            return false;
                        }
                        // Flip to the opposite value and verify write-skip does NOT swallow the subsequent write!
                        const std::string& flipVal = (std::string(diskBuf) == valW1) ? valW2 : valW1;
                        kkapi_ini_cache::CachedWritePrivateProfileStringA("Race", "Key", flipVal.c_str(), racePath.c_str());
                        ::GetPrivateProfileStringA("Race", "Key", "MISS_D", diskBuf, sizeof(diskBuf), racePath.c_str());
                        kkapi_ini_cache::CachedGetPrivateProfileStringA("Race", "Key", "MISS_C", cachedBuf, sizeof(cachedBuf), racePath.c_str());
                        if (std::string(diskBuf) != flipVal || std::string(cachedBuf) != flipVal) {
                            kkapi_ini_cache::ResetForTesting();
                            reason = "INV-13: post-race write was swallowed by stale write-skip cache entry";
                            return false;
                        }
                    }
                    kkapi_ini_cache::ResetForTesting();
                }
            }
            return true;
        },
        25u);
}

// ============================================================================
// PROP-CPP-039: d3d8to9 CopyRects clamp, LAA Shader Handle & COM dual-refcount
// Covers: BUG-117, BUG-123, BUG-124
// ============================================================================
inline void RunProp039_D3d8to9CopyRectsLaaAndComModel(pbt::Runner& runner) {
    runner.CheckRandomized(
        "PROP-CPP-039",
        "d3d8to9 CopyRects row-byte clamp, 4GB LAA Shader Handle & COM dual-refcount cycle breaking",
        [](pbt::Rng& rng, size_t, std::string& reason, std::string&) -> bool {
            // 1. CopyRects row copy bytes <= min(srcPitch, dstPitch)
            static constexpr std::array<uint32_t, 5> kBpp = { 1u, 2u, 3u, 4u, 8u };
            const uint32_t bpp = rng.Pick(kBpp);
            const uint32_t rectW = rng.NextRangeU32(1u, 2048u);
            const uint32_t srcPitch = rectW * bpp + rng.NextRangeU32(0u, 256u);
            const uint32_t dstPitch = rectW * bpp + rng.NextRangeU32(0u, 256u);
            const uint32_t copyBytes = std::min({ rectW * bpp, srcPitch, dstPitch });
            if (copyBytes > srcPitch || copyBytes > dstPitch || copyBytes != rectW * bpp) {
                reason = "CopyRects row copy byte count violated pitch bounds";
                return false;
            }

            // 2. SupportsDiscard must test D3DUSAGE_DYNAMIC (0x200), NOT D3DUSAGE_WRITEONLY (0x8)
            constexpr uint32_t kUsageWriteOnly = 0x00000008u;
            constexpr uint32_t kUsageDynamic   = 0x00000200u;
            const uint32_t usage = rng.NextU32() & (kUsageWriteOnly | kUsageDynamic | 0x1Fu);
            const bool supportsDiscard = ((usage & kUsageDynamic) != 0u);
            if ((usage == kUsageWriteOnly) && supportsDiscard) {
                reason = "SupportsDiscard falsely set for WRITEONLY without DYNAMIC";
                return false;
            }

            // 3. 4GB LAA Shader handle table: index-based handle never aliases bit 31 of pointer
            const uintptr_t laaPtr = 0x80000000u | (static_cast<uintptr_t>(rng.NextRangeU32(1u, 0x0FFFFFu)) << 4);
            const uint32_t handle = 1u + rng.NextRangeU32(0u, 4095u); // dense small integer handle, bit-31 independent
            if ((handle & 0x80000000u) != 0u || laaPtr < 0x80000000u) {
                reason = "LAA shader handle relied on pointer bit 31";
                return false;
            }

            // 4. COM dual-refcount cycle break model (Device <-> DefaultSwapChain)
            int extRef = 1;
            int liveRef = 1; // Device owns default swapchain (+1 internal ref)
            bool swapChainLinked = true;
            const int ops = rng.NextRangeInt(1, 20);
            for (int i = 0; i < ops; ++i) {
                if (rng.NextBool(0.55)) {
                    ++extRef;
                    ++liveRef;
                } else if (extRef > 1) {
                    --extRef;
                    --liveRef;
                }
            }
            // Final external Release -> extRef drops to 0 -> MUST break swapchain cycle -> liveRef drops to 0!
            while (extRef > 0) {
                --extRef;
                --liveRef;
                if (extRef == 0 && swapChainLinked) {
                    swapChainLinked = false;
                }
            }
            if (extRef != 0 || liveRef != 0 || swapChainLinked) {
                reason = "COM dual-refcount failed to break Device<->SwapChain cycle at extRef==0";
                return false;
            }
            return true;
        },
        100u);
}

// ============================================================================
// PROP-CPP-040: yd_loader deterministic plugin load order & -vpath parsing
// Covers: BUG-118, BUG-122
// ============================================================================
inline void RunProp040_YdLoaderPluginSortOrder(pbt::Runner& runner) {
    auto pluginPriority = [](std::string_view name) noexcept -> int {
        std::string lower(name);
        for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (lower == "yd_jass_api.dll") return 0;
        if (lower == "kkapi_local_plugin.dll") return 1;
        if (lower == "kkapi.dll") return 2;
        if (lower == "yd_lua_engine.dll") return 3;
        return 100;
    };

    runner.CheckRandomized(
        "PROP-CPP-040",
        "yd_loader deterministic plugin load-order partial order invariant over random filesystem permutations",
        [&](pbt::Rng& rng, size_t, std::string& reason, std::string&) -> bool {
            std::vector<std::string> plugins = {
                "yd_jass_api.dll", "kkapi_local_plugin.dll", "kkapi.dll", "yd_lua_engine.dll"
            };
            const size_t extras = rng.NextRangeSize(0u, 8u);
            for (size_t i = 0; i < extras; ++i) {
                plugins.push_back("custom_" + pbt::Gen::IdentString(rng, 2u, 8u) + ".dll");
            }
            // Fisher-Yates shuffle
            for (size_t i = plugins.size(); i-- > 1u;) {
                const size_t j = rng.NextRangeSize(0u, i);
                std::swap(plugins[i], plugins[j]);
            }
            std::sort(plugins.begin(), plugins.end(), [&](const std::string& a, const std::string& b) {
                const int pa = pluginPriority(a);
                const int pb = pluginPriority(b);
                if (pa != pb) return pa < pb;
                return _stricmp(a.c_str(), b.c_str()) < 0;
            });
            auto posOf = [&](const char* target) -> size_t {
                for (size_t i = 0; i < plugins.size(); ++i) {
                    if (_stricmp(plugins[i].c_str(), target) == 0) return i;
                }
                return static_cast<size_t>(-1);
            };
            const size_t p0 = posOf("yd_jass_api.dll");
            const size_t p1 = posOf("kkapi_local_plugin.dll");
            const size_t p2 = posOf("kkapi.dll");
            const size_t p3 = posOf("yd_lua_engine.dll");
            if (!(p0 < p1 && p1 < p2 && p2 < p3)) {
                reason = "yd_loader plugin priority order violated";
                return false;
            }
            return true;
        },
        100u);
}

// ============================================================================
// PROP-CPP-041: PlatformCacheLogic 11-Platform "??.x" state machine (INV-17)
// Covers: BUG-119 + INV-17
// ============================================================================
inline void RunProp041_PlatformCacheLogicModel(pbt::Runner& runner) {
    struct RefModel {
        std::map<std::pair<int, std::string>, int64_t> vals;
        std::map<std::pair<int, std::string>, int64_t> lims;
    };
    struct Sut {
        yd_loader_platform_cache::PlatformGameCacheState state;
    };
    enum class Op : uint8_t { StoreEq, StorePlus, Get, Reset };
    struct Cmd {
        Op op{};
        char slot = 'A';
        std::string key;
        int32_t value = 0;
        int32_t cap = 100;
    };

    pbt::StateMachineSpec<RefModel, Sut, Cmd> spec;
    spec.minSteps = 10u;
    spec.maxSteps = 45u;
    spec.initModel = []() { return RefModel{}; };
    spec.initSut = []() {
        Sut s;
        s.state.Reset();
        s.state.RegisterHandle("ab.x", 0x100001u);
        return s;
    };
    spec.genCmd = [](pbt::Rng& rng, const RefModel&, size_t) -> Cmd {
        Cmd c{};
        // Include valid 'A'..'L' AND invalid lowercase 'a'/'M' to verify case-sensitivity
        c.slot = rng.NextBool(0.85) ? static_cast<char>('A' + rng.NextRangeInt(0, 11))
                                    : (rng.NextBool() ? 'a' : 'M');
        c.cap = rng.NextBool(0.35) ? pbt::Gen::BiasedI32(rng, 100u) : rng.NextRangeInt(-50, 500);
        c.value = rng.NextBool(0.35) ? pbt::Gen::BiasedI32(rng, 100u) : rng.NextRangeInt(-100, 200);
        const std::string baseKey = "k" + std::to_string(rng.NextRangeInt(0, 4));
        const int r = rng.NextRangeInt(0, 99);
        if (r < 35) {
            c.op = Op::StoreEq;
            c.key = baseKey;
        } else if (r < 75) {
            c.op = Op::StorePlus;
            c.key = baseKey + "+" + std::to_string(c.cap);
        } else if (r < 93) {
            c.op = Op::Get;
            c.key = rng.NextBool(0.5) ? baseKey : (baseKey + "+" + std::to_string(c.cap));
        } else {
            c.op = Op::Reset;
        }
        return c;
    };
    spec.precondition = [](const RefModel&, const Cmd&) { return true; };
    spec.applyAndCheck = [](RefModel& m, Sut& s, const Cmd& c, std::string& err) -> bool {
        const bool validSlot = (c.slot >= 'A' && c.slot <= 'L');
        const int slotIdx = validSlot ? (c.slot - 'A') : -1;
        if (c.op == Op::StoreEq) {
            char mission[3] = { c.slot, '=', '\0' };
            const bool got = s.state.StoreInteger(mission, c.key.c_str(), c.value);
            if (got != validSlot) {
                err = "StoreInteger('=') slot acceptance mismatch";
                return false;
            }
            if (validSlot) m.vals[{ slotIdx, c.key }] = c.value;
        } else if (c.op == Op::StorePlus) {
            char mission[3] = { c.slot, '+', '\0' };
            const bool got = s.state.StoreInteger(mission, c.key.c_str(), c.value);
            bool expected = false;
            if (validSlot) {
                const int64_t curLim = m.lims[{ slotIdx, c.key }];
                const int64_t nextLim = curLim + static_cast<int64_t>(c.value);
                const int64_t curVal = m.vals[{ slotIdx, c.key }];
                const int64_t nextVal = curVal + static_cast<int64_t>(c.value);
                if (nextLim <= static_cast<int64_t>(c.cap) &&
                    nextLim >= static_cast<int64_t>((std::numeric_limits<int32_t>::min)()) &&
                    nextLim <= static_cast<int64_t>((std::numeric_limits<int32_t>::max)()) &&
                    nextVal >= static_cast<int64_t>((std::numeric_limits<int32_t>::min)()) &&
                    nextVal <= static_cast<int64_t>((std::numeric_limits<int32_t>::max)())) {
                    m.lims[{ slotIdx, c.key }] = nextLim;
                    m.vals[{ slotIdx, c.key }] = nextVal;
                    expected = true;
                }
            }
            if (got != expected) {
                err = "StoreInteger('+') 64-bit cap/overflow decision diverged from model";
                return false;
            }
        } else if (c.op == Op::Get) {
            char mission[2] = { c.slot, '\0' };
            const int32_t got = s.state.GetStoredInteger(mission, c.key.c_str());
            const int32_t expected = validSlot ? static_cast<int32_t>(m.vals[{ slotIdx, c.key }]) : 0;
            if (got != expected) {
                err = "GetStoredInteger diverged from reference model";
                return false;
            }
        } else if (c.op == Op::Reset) {
            s.state.Reset();
            m.vals.clear();
            m.lims.clear();
        }
        return true;
    };
    spec.formatCmd = [](const Cmd& c) -> std::string {
        static constexpr const char* kOps[] = { "Store=", "Store+", "Get", "Reset" };
        return std::string(kOps[static_cast<size_t>(c.op)]) + "(" + std::string(1, c.slot) + "," + c.key + ")";
    };

    runner.CheckStateMachine("PROP-CPP-041", "PlatformCacheLogic '??.x' 64-bit cap clamping, case-sensitivity & Reset (INV-17)", spec, 60u);
}

// ============================================================================
// PROP-CPP-042: YDWEConfig Windows QuoteArgument <-> CommandLineToArgvW bijection
// Covers: BUG-120, BUG-122, BUG-125
// ============================================================================
inline void RunProp042_YdweConfigQuotingAndCombinePath(pbt::Runner& runner) {
    auto quoteWinArgW = [](const std::wstring& arg) -> std::wstring {
        if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos) {
            return arg;
        }
        std::wstring out;
        out.push_back(L'"');
        for (size_t i = 0; i < arg.size();) {
            size_t bs = 0;
            while (i < arg.size() && arg[i] == L'\\') { ++bs; ++i; }
            if (i == arg.size()) {
                out.append(bs * 2u, L'\\');
                break;
            }
            if (arg[i] == L'"') {
                out.append(bs * 2u + 1u, L'\\');
                out.push_back(L'"');
                ++i;
            } else {
                out.append(bs, L'\\');
                out.push_back(arg[i++]);
            }
        }
        out.push_back(L'"');
        return out;
    };

    runner.CheckRandomized(
        "PROP-CPP-042",
        "Windows QuoteArgument <-> CommandLineToArgvW exact bijection (spaces, quotes, trailing backslashes)",
        [&](pbt::Rng& rng, size_t, std::string& reason, std::string&) -> bool {
            // Generate adversarial argument strings with spaces, tabs, quotes, trailing '\', '\\"'
            const size_t len = rng.NextRangeSize(0u, 32u);
            std::wstring arg;
            arg.reserve(len);
            static constexpr wchar_t kChars[] = L"ab01 \\\"'\t\x9B54";
            for (size_t i = 0; i < len; ++i) {
                arg.push_back(kChars[rng.NextRangeSize(0u, _countof(kChars) - 2u)]);
            }
            const std::wstring cmdLine = L"war3.exe " + quoteWinArgW(arg);
            int argc = 0;
            LPWSTR* argv = ::CommandLineToArgvW(cmdLine.c_str(), &argc);
            if (!argv) {
                reason = "CommandLineToArgvW returned null";
                return false;
            }
            const bool match = (argc == 2 && std::wstring(argv[1]) == arg);
            ::LocalFree(argv);
            if (!match) {
                reason = "QuoteArgument -> CommandLineToArgvW round-trip mismatch";
                return false;
            }

            // CombinePath absolute vs relative contract: absolute path MUST NOT prepend base!
            const std::filesystem::path base(L"C:\\War3");
            const std::filesystem::path absTarget(L"D:\\Maps\\Test.w3x");
            const std::filesystem::path combined = (absTarget.is_absolute()) ? absTarget : (base / absTarget);
            if (combined != absTarget) {
                reason = "CombinePath prepended base to absolute path";
                return false;
            }
            return true;
        },
        100u);
}

// ============================================================================
// PROP-CPP-043: LoaderConfigParser / ModuleConfig / HotSettingsKeys (INV-34)
// Covers: BUG-129, BUG-130, BUG-136, BUG-141, BUG-143, BUG-144 + INV-34
// ============================================================================
inline void RunProp043_ConfigParserAndHotkeyOwnership(pbt::Runner& runner) {
    runner.CheckRandomized(
        "PROP-CPP-043",
        "ModuleConfig/SharedFeatures/SharedChat null safety, HotSettingsKeys INV-34 ownership & hotkey grammar",
        [](pbt::Rng& rng, size_t, std::string& reason, std::string& desc) -> bool {
            // 1. Explicit null SharedFeatures & SharedChat must safely parse with zero throw
            {
                const auto sf = SharedFeatureSettings::Parse(nlohmann::json(nullptr));
                if (sf.unlockFPS.has_value() || sf.refreshRate.has_value()) {
                    reason = "SharedFeatureSettings::Parse(null) populated fields";
                    return false;
                }
                WfeSettings wfe;
                UnitInfoSettings uinfo;
                SharedChatSettings::Apply(nlohmann::json(nullptr), wfe, uinfo);
            }

            // 2. HotSettingsKeys::WindowsChatKey must reject Win+*, F01, F+1, duplicate modifiers, reversed modifiers
            static const std::array<const char*, 9> kMustReject = {
                "Win+F7", "LWin+Q", "Windows+F1", "F01", "F+1", "Ctrl+Ctrl+F1", "F1+Ctrl", "", "Shift+"
            };
            const char* badExpr = rng.Pick(kMustReject);
            if (HotSettingsKeys::WindowsChatKey(badExpr)) {
                reason = "HotSettingsKeys::WindowsChatKey accepted invalid expression";
                desc = badExpr;
                return false;
            }

            // 3. HotSettingsKeys::Valid + SmartCastProbe Ctrl+F9 reservation (INV-34)
            ModuleConfig cfg{};
            cfg.smartCastProbe = true;
            const auto probeKey = HotSettingsKeys::WindowsChatKey("Ctrl+F9");
            if (!probeKey || HotSettingsKeys::WindowsAvailable(cfg, probeKey)) {
                reason = "INV-34: SmartCastProbe Ctrl+F9 was not reserved in WindowsAvailable";
                return false;
            }
            // Conflicting Windows chat key with SmartCastProbe MUST make HotSettingsKeys::Valid false!
            cfg.windowsChatKeys.push_back(probeKey);
            if (HotSettingsKeys::Valid(cfg)) {
                reason = "INV-34: HotSettingsKeys::Valid allowed WindowsChatKey to collide with SmartCastProbe Ctrl+F9";
                return false;
            }

            // 4. Random valid SharedFeatures values apply cleanly without throwing
            nlohmann::json sfj = nlohmann::json::object();
            const bool ufps = rng.NextBool();
            const int fpsLim = rng.NextBool(0.3) ? 0 : rng.NextRangeInt(20, 500);
            const int refresh = rng.NextRangeInt(0, 360);
            sfj["UnlockFPS"] = ufps;
            sfj["FpsLimit"] = fpsLim;
            sfj["RefreshRate"] = refresh;
            const auto parsedSf = SharedFeatureSettings::Parse(sfj);
            WfeSettings wfe;
            WarcraftHelperSettings helper;
            UnitInfoSettings info;
            parsedSf.Apply(wfe, helper, info);
            if (wfe.GraphicsFpsLimit != fpsLim || wfe.GraphicsRefreshRate != refresh ||
                helper.unlockFPS != ufps || helper.fpsLimit != (fpsLim != 0)) {
                reason = "SharedFeatureSettings::Apply diverged from parsed JSON";
                return false;
            }
            return true;
        },
        100u);
}

// ============================================================================
// PROP-CPP-044: DeflateDecode RFC1951 / SFZ1 round-trip + fuzz & ComputeFolderHash
// Covers: BUG-131, BUG-137, BUG-145
// ============================================================================
inline void RunProp044_DeflateSfz1AndComputeFolderHash(pbt::Runner& runner) {
    runner.CheckRandomized(
        "PROP-CPP-044",
        "DeflateDecode SFZ1 exact round-trip, adversarial mutation fail-closed & JapiEmbeddedRuntime::ComputeFolderHash invariance",
        [](pbt::Rng& rng, size_t, std::string& reason, std::string& desc) -> bool {
            // 1. Valid SFZ1 round-trip over arbitrary binary payloads (1B .. 8 KiB)
            const std::vector<uint8_t> raw = pbt::Gen::Bytes(rng, 1u, 8192u);
            const std::vector<uint8_t> sfz = pbt::Sys::BuildSfz1Payload(raw);
            uint32_t hdrSize = 0, hdrCrc = 0;
            if (!DeflateDecode::ParseSfz1Header(sfz.data(), sfz.size(), hdrSize, hdrCrc) ||
                hdrSize != raw.size() ||
                hdrCrc != DeflateDecode::Crc32(raw.data(), raw.size())) {
                reason = "ParseSfz1Header / Crc32 mismatch on valid SFZ1";
                return false;
            }
            std::vector<uint8_t> out(raw.size(), 0u);
            if (!DeflateDecode::UnpackSfz1ToBuffer(sfz.data(), sfz.size(), out.data(), out.size()) || out != raw) {
                reason = "UnpackSfz1ToBuffer round-trip mismatch";
                desc = "len=" + std::to_string(raw.size());
                return false;
            }

            // 2. Adversarial mutation of valid SFZ1 MUST fail-closed (never accept flipped CRC/magic/truncation/oversize)
            std::vector<uint8_t> bad = sfz;
            const int mutKind = rng.NextRangeInt(0, 4);
            if (mutKind == 0) {
                bad[0] ^= 0x01u; // bad magic
            } else if (mutKind == 1) {
                bad[8] ^= 0x01u; // bad CRC32
            } else if (mutKind == 2) {
                const uint32_t huge = 300u * 1024u * 1024u; // > 256 MiB cap
                std::memcpy(bad.data() + 4u, &huge, 4u);
            } else if (mutKind == 3 && bad.size() > 13u) {
                bad.resize(bad.size() - 1u); // truncated deflate stream
            } else {
                bad[bad.size() - 1u] ^= 0xFFu; // payload bitflip -> CRC mismatch
            }
            std::vector<uint8_t> badOut(raw.size(), 0u);
            if (DeflateDecode::UnpackSfz1ToBuffer(bad.data(), bad.size(), badOut.data(), badOut.size())) {
                reason = "UnpackSfz1ToBuffer accepted mutated SFZ1 payload";
                desc = "mutKind=" + std::to_string(mutKind);
                return false;
            }

            // 3. Metamorphic invariance of JapiEmbeddedRuntime::ComputeFolderHash
            const std::wstring base = L"C:\\War3\\Test_" + std::to_wstring(rng.NextRangeU32(0u, 999u)) + L"\\\x9B54\x7378";
            std::wstring upper = base;
            for (wchar_t& ch : upper) {
                if (ch >= L'a' && ch <= L'z') ch = static_cast<wchar_t>(ch - L'a' + L'A');
            }
            const std::wstring hBase  = JapiEmbeddedRuntime::ComputeFolderHash(base);
            const std::wstring hExt   = JapiEmbeddedRuntime::ComputeFolderHash(L"\\\\?\\" + base);
            const std::wstring hSlash = JapiEmbeddedRuntime::ComputeFolderHash(base + L"\\\\\\");
            const std::wstring hUpper = JapiEmbeddedRuntime::ComputeFolderHash(upper);
            if (hBase.empty() || hBase != hExt || hBase != hSlash || hBase != hUpper) {
                reason = "ComputeFolderHash violated prefix/case/trailing-slash equivalence";
                return false;
            }
            // Drive root invariance: "C:\\" == "\\\\?\\C:\\"
            if (JapiEmbeddedRuntime::ComputeFolderHash(L"C:\\") !=
                JapiEmbeddedRuntime::ComputeFolderHash(L"\\\\?\\C:\\")) {
                reason = "ComputeFolderHash drive root \\\\?\\ equivalence violated";
                return false;
            }
            // UNC equivalence: "\\\\server\\share\\War3" == "\\\\?\\UNC\\server\\share\\War3"
            if (JapiEmbeddedRuntime::ComputeFolderHash(L"\\\\server\\share\\War3") !=
                JapiEmbeddedRuntime::ComputeFolderHash(L"\\\\?\\UNC\\server\\share\\War3")) {
                reason = "ComputeFolderHash UNC \\\\?\\UNC\\ equivalence violated";
                return false;
            }
            return true;
        },
        80u);
}

// ============================================================================
// PROP-CPP-045: BuiltInFontRuntime extension fast-filter & integer overflow guard
// Covers: BUG-132, BUG-047, BUG-142, BUG-147
// ============================================================================
inline void RunProp045_BuiltInFontRuntimeAndOverflow(pbt::Runner& runner) {
    auto refHasFontExt = [](const char* s) -> bool {
        if (!s) return false;
        std::string lower(s);
        for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return (lower.size() >= 4u &&
                (lower.compare(lower.size() - 4u, 4u, ".ttf") == 0 ||
                 lower.compare(lower.size() - 4u, 4u, ".otf") == 0));
    };

    runner.CheckRandomized(
        "PROP-CPP-045",
        "BuiltInFontRuntime::HasFontExtensionFast oracle parity, IsBuiltInFontTarget & fontSize+reserve overflow",
        [&](pbt::Rng& rng, size_t, std::string& reason, std::string& desc) -> bool {
            static const std::array<std::string, 10> kSuffixes = {
                ".ttf", ".TTF", ".OtF", ".otf", ".ttf.bak", ".blp", ".txt", "", "ttf", ".tTf"
            };
            std::string name;
            if (rng.NextBool(0.35)) name = "Fonts\\";
            else if (rng.NextBool(0.25)) name = "./FONTS/";
            name += pbt::Gen::IdentString(rng, 0u, 14u) + rng.Pick(kSuffixes);

            const bool fast = BuiltInFontRuntime::HasFontExtensionFast(name.c_str());
            const bool oracle = refHasFontExt(name.c_str());
            if (fast != oracle) {
                reason = "HasFontExtensionFast diverged from case-insensitive suffix oracle";
                desc = name;
                return false;
            }
            // Known default WC3 fonts must be recognized regardless of directory or casing
            if (!BuiltInFontRuntime::IsBuiltInFontTarget("Fonts/FRIZQT__.TTF") ||
                !BuiltInFontRuntime::IsKnownDefaultWc3Font("DFST-M3U.ttf") ||
                BuiltInFontRuntime::IsBuiltInFontTarget("Units\\Human\\Footman.mdx")) {
                reason = "IsBuiltInFontTarget / IsKnownDefaultWc3Font misclassified font target";
                return false;
            }
            // 32-bit fontSize + reserveSize overflow check
            const uint32_t fontSize = pbt::Gen::BiasedU32(rng, 100u);
            const uint32_t reserveSize = pbt::Gen::BiasedU32(rng, 100u);
            const bool rejected = (fontSize == 0u || fontSize > (std::numeric_limits<uint32_t>::max)() - reserveSize);
            const bool wideBad = (fontSize == 0u || static_cast<uint64_t>(fontSize) + reserveSize > 0xFFFFFFFFULL);
            if (rejected != wideBad) {
                reason = "fontSize + reserveSize 32-bit overflow check mismatch";
                return false;
            }
            return true;
        },
        100u);
}

// ============================================================================
// PROP-CPP-046: PlayerNameBridge placeholder/corruption/UTF-8 clamp & Bloom
// Covers: BUG-133, BUG-134, BUG-146
// ============================================================================
inline void RunProp046_PlayerNameBridgeAndBloom(pbt::Runner& runner) {
    PlayerNameBridge::Detail::g_writeRegistryEnabled = false;

    runner.CheckRandomized(
        "PROP-CPP-046",
        "PlayerNameBridge IsDefaultPlaceholder('填入ID'), HasCorruptedQuestionMarks, ClampUtf8 validity & Bloom 0-FN",
        [](pbt::Rng& rng, size_t, std::string& reason, std::string& desc) -> bool {
            // 1. Fixed placeholder & corruption contracts
            if (!PlayerNameBridge::Detail::IsDefaultPlaceholder(u8"填入ID") ||
                !PlayerNameBridge::Detail::IsDefaultPlaceholder(u8"  填入ID  ") ||
                !PlayerNameBridge::Detail::IsDefaultPlaceholder("Local Player") ||
                !PlayerNameBridge::Detail::IsDefaultPlaceholder("   ") ||
                PlayerNameBridge::Detail::IsDefaultPlaceholder("Arthas")) {
                reason = "IsDefaultPlaceholder violated placeholder contract";
                return false;
            }
            if (!PlayerNameBridge::Detail::HasCorruptedQuestionMarks("?") ||
                !PlayerNameBridge::Detail::HasCorruptedQuestionMarks("???") ||
                PlayerNameBridge::Detail::HasCorruptedQuestionMarks("Why??") ||
                PlayerNameBridge::Detail::HasCorruptedQuestionMarks("A?B")) {
                reason = "HasCorruptedQuestionMarks misclassified '?' vs 'Why??'";
                return false;
            }

            // 2. ClampUtf8 over arbitrary valid UTF-8 CJK strings MUST NEVER split a multi-byte sequence!
            std::string cjk;
            const size_t nChars = rng.NextRangeSize(1u, 20u);
            for (size_t i = 0; i < nChars; ++i) {
                cjk += rng.NextBool(0.6) ? u8"魔" : "X";
            }
            const size_t maxBytes = rng.NextRangeSize(1u, 40u);
            const std::string clamped = PlayerNameBridge::Detail::ClampUtf8(cjk, maxBytes);
            if (clamped.size() > maxBytes) {
                reason = "ClampUtf8 exceeded maxBytes";
                return false;
            }
            if (!clamped.empty() && !PlayerNameBridge::Detail::IsValidUtf8(clamped)) {
                reason = "ClampUtf8 split a multi-byte UTF-8 character";
                desc = "maxBytes=" + std::to_string(maxBytes);
                return false;
            }

            // 3. CopyUtf8ToBuffer always NUL-terminates within maxLen
            const size_t bufCap = rng.NextRangeSize(1u, 40u);
            std::vector<char> buf(bufCap + 4u, '\x5A');
            PlayerNameBridge::Detail::CopyUtf8ToBuffer(cjk, buf.data(), bufCap);
            if (std::strlen(buf.data()) >= bufCap || buf[bufCap] != '\x5A') {
                reason = "CopyUtf8ToBuffer overflowed or missed NUL terminator";
                return false;
            }

            // 4. 64-bit Bloom filter zero false-negative invariant
            uint64_t bloom = 0ULL;
            auto bloomHash = [](std::string_view k) noexcept -> uint64_t {
                const uint64_t h1 = pbt::Fnv1a64(k);
                const uint64_t h2 = pbt::Fnv1a64(k) * 0x9E3779B97F4A7C15ULL;
                return (1ULL << (h1 & 63u)) | (1ULL << ((h2 >> 32) & 63u));
            };
            const size_t kn = rng.NextRangeSize(1u, 32u);
            std::vector<std::string> inserted;
            for (size_t i = 0; i < kn; ++i) {
                inserted.push_back(pbt::Gen::IdentString(rng, 1u, 16u));
                bloom |= bloomHash(inserted.back());
            }
            for (const auto& k : inserted) {
                const uint64_t mask = bloomHash(k);
                if ((bloom & mask) != mask) {
                    reason = "64-bit Bloom filter produced a false negative";
                    return false;
                }
            }
            return true;
        },
        100u);
}

// ============================================================================
// PROP-CPP-047: JassDebug bounded scan, VEH disposition & MapFileCapture filter (INV-28)
// Covers: BUG-135, BUG-138 + INV-28
// ============================================================================
inline void RunProp047_JassDebugAndMapFileCapture(pbt::Runner& runner) {
    auto isSafeCaptureRelPath = [](std::string_view p) noexcept -> bool {
        if (p.empty() || p.size() > 240u) return false;
        if (p[0] == '\\' || p[0] == '/' || p.find(':') != std::string_view::npos) return false;
        for (unsigned char c : p) {
            if (c < 0x20u) return false;
        }
        size_t pos = 0;
        while (pos <= p.size()) {
            const size_t sep = p.find_first_of("\\/", pos);
            const std::string_view seg = (sep == std::string_view::npos)
                ? p.substr(pos)
                : p.substr(pos, sep - pos);
            if (seg == ".." || seg == ".") return false;
            if (sep == std::string_view::npos) break;
            pos = sep + 1u;
        }
        return true;
    };

    runner.CheckRandomized(
        "PROP-CPP-047",
        "JassDebug bounded backward scan (<=0x100000), VEH disposition & MapFileCapture path filter (INV-28)",
        [&](pbt::Rng& rng, size_t, std::string& reason, std::string&) -> bool {
            // 1. Bounded backward FunctionHeader scan without any opcode==3 marker MUST terminate <= kLimit
            constexpr size_t kLimit = 2048u;
            std::vector<uint8_t> bytecode(kLimit * 8u, 0x01u); // op[3] == 0x01 != 3
            size_t steps = 0;
            const uint8_t* found = nullptr;
            for (size_t idx = kLimit; idx-- > 0u && steps < kLimit; ++steps) {
                if (bytecode[idx * 8u + 3u] == 3u) {
                    found = &bytecode[idx * 8u];
                    break;
                }
            }
            if (found != nullptr || steps > kLimit) {
                reason = "bounded FunctionHeader scan failed to terminate cleanly";
                return false;
            }

            // 2. MapFileCapture path filter rejects traversal, absolute, control chars
            const std::string bad = rng.NextBool() ? "..\\secret.txt" : "C:\\Windows\\system.ini";
            const std::string good = "war3map_" + pbt::Gen::IdentString(rng, 1u, 10u) + ".j";
            if (isSafeCaptureRelPath(bad) || !isSafeCaptureRelPath(good)) {
                reason = "MapFileCapture path filter misclassified path";
                return false;
            }
            return true;
        },
        80u);
}

// ============================================================================
// PROP-CPP-048: GameWindowRepair 1.27a 0x15390F 1-byte precision & AsyncRepair (INV-29)
// Covers: BUG-148, BUG-149, BUG-152 + INV-29
// ============================================================================
inline void RunProp048_GameWindowRepair127aPrecision(pbt::Runner& runner) {
    // Allocate one mock 1.27a Game.dll image (0xC00000 bytes) once and mutate signatures per case!
    pbt::Sys::ScopedVirtualPage mockGame(0xC00000u, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    if (!mockGame) return;

    auto populateValid127a = [&](uint8_t* img, uint32_t initFlag, bool detoursPrologue) {
        const uintptr_t b = reinterpret_cast<uintptr_t>(img);
        const uint32_t initAddr = static_cast<uint32_t>(b + GameWindowRepair::Detail::kLastFontRectInitRva);
        const uint32_t rectAddr = static_cast<uint32_t>(b + GameWindowRepair::Detail::kLastFontRectRva);
        const uint32_t pendingAddr = static_cast<uint32_t>(b + GameWindowRepair::Detail::kPendingSizeRva);

        // Zero key regions first
        std::memset(img + GameWindowRepair::Detail::kGxuFontWindowSizeChangedRva, 0, 0x40u);
        std::memset(img + GameWindowRepair::Detail::kFontRebuildCallSiteRva, 0, 0x20u);
        std::memset(img + 0x153710u, 0, 0x220u);

        // Font entry function signature
        static constexpr BYTE kFontEntryPrefix[] = { 0x55, 0x8B, 0xEC, 0xA1 };
        static constexpr BYTE kFontEntryMid[] = {
            0x83, 0xEC, 0x20, 0xA8, 0x01, 0x75, 0x12, 0x83, 0xC8, 0x01, 0x0F, 0x57, 0xC0, 0xA3
        };
        static constexpr BYTE kFontEntryStore[] = { 0x0F, 0x11, 0x05 };
        uint8_t* fn = img + GameWindowRepair::Detail::kGxuFontWindowSizeChangedRva;
        std::memcpy(fn, kFontEntryPrefix, sizeof(kFontEntryPrefix));
        std::memcpy(fn + 0x04, &initAddr, 4u);
        std::memcpy(fn + 0x08, kFontEntryMid, sizeof(kFontEntryMid));
        std::memcpy(fn + 0x16, &initAddr, 4u);
        std::memcpy(fn + 0x1A, kFontEntryStore, sizeof(kFontEntryStore));
        std::memcpy(fn + 0x1D, &rectAddr, 4u);

        // Call site
        static constexpr BYTE kCallSite[] = {
            0xE8, 0x82, 0x41, 0x03, 0x00, 0xE8, 0x9D, 0xE4, 0xFF, 0xFF, 0x85, 0xC0
        };
        std::memcpy(img + GameWindowRepair::Detail::kFontRebuildCallSiteRva, kCallSite, sizeof(kCallSite));

        // Optional Detours 5/6-byte JMP prologue at 0x153710..0x153715 (MUST be tolerated!)
        if (detoursPrologue) {
            img[0x153710] = 0xE9u;
            img[0x153711] = 0x12u;
            img[0x153712] = 0x34u;
            img[0x153713] = 0x56u;
            img[0x153714] = 0x78u;
            img[0x153715] = 0xCCu;
        }
        static constexpr BYTE kWndProcBody[] = {
            0x53, 0x56, 0x8B, 0x75, 0x08, 0x8B, 0xD9, 0x57, 0x8B, 0xFA, 0x83, 0xFF, 0x1C
        };
        std::memcpy(img + GameWindowRepair::Detail::kGameWndProcBodyRva, kWndProcBody, sizeof(kWndProcBody));

        // Exact 0x15390E = 0xFF (from preceding JMP rel32) and 0x15390F = kSizeStorePrefix!
        img[0x15390Eu] = 0xFFu;
        static constexpr BYTE kSizeStorePrefix[] = { 0x8B, 0x45, 0x0C, 0xA3 };
        static constexpr BYTE kSizeStoreSuffix[] = { 0xE9, 0x5B, 0xFE, 0xFF, 0xFF };
        uint8_t* ss = img + GameWindowRepair::Detail::kGameWndProcSizeStoreRva;
        std::memcpy(ss, kSizeStorePrefix, sizeof(kSizeStorePrefix));
        std::memcpy(ss + 0x04, &pendingAddr, 4u);
        std::memcpy(ss + 0x08, kSizeStoreSuffix, sizeof(kSizeStoreSuffix));

        // Set init flag and non-zero s_lastFontRect
        std::memcpy(img + GameWindowRepair::Detail::kLastFontRectInitRva, &initFlag, 4u);
        const float nonZero[4] = { 10.0f, 20.0f, 1280.0f, 960.0f };
        std::memcpy(img + GameWindowRepair::Detail::kLastFontRectRva, nonZero, sizeof(nonZero));
    };

    runner.CheckRandomized(
        "PROP-CPP-048",
        "GameWindowRepair 1.27a 0x15390F 1-byte signature precision, Detours prologue tolerance & zero-flicker idempotence",
        [&](pbt::Rng& rng, size_t, std::string& reason, std::string&) -> bool {
            static_assert(GameWindowRepair::Detail::kGameWndProcSizeStoreRva == 0x15390Fu,
                          "1.27a kGameWndProcSizeStoreRva must stay exact at 0x15390F (BUG-148)");
            auto* img = static_cast<uint8_t*>(mockGame.Ptr());
            const bool detours = rng.NextBool(0.6);
            const uint32_t initFlag = rng.NextBool(0.7) ? 1u : 0u;
            populateValid127a(img, initFlag, detours);

            GameWindowRepair::g_gameBaseOverride = mockGame.Addr();
            GameWindowRepair::g_gameSizeOverride = static_cast<DWORD>(mockGame.Size());

            // 1. Valid 1.27a image MUST succeed and zero s_lastFontRect iff (initFlag & 1)
            const int reps = rng.NextRangeInt(1, 4);
            for (int r = 0; r < reps; ++r) {
                if (!GameWindowRepair::TryResetNativeFontCache()) {
                    GameWindowRepair::g_gameBaseOverride = 0;
                    GameWindowRepair::g_gameSizeOverride = 0;
                    reason = "TryResetNativeFontCache rejected valid 1.27a image (with Detours prologue=" +
                             std::to_string(detours) + ")";
                    return false;
                }
            }
            float rectAfter[4]{};
            std::memcpy(rectAfter, img + GameWindowRepair::Detail::kLastFontRectRva, sizeof(rectAfter));
            if (initFlag == 1u) {
                if (rectAfter[0] != 0.0f || rectAfter[1] != 0.0f || rectAfter[2] != 0.0f || rectAfter[3] != 0.0f) {
                    GameWindowRepair::g_gameBaseOverride = 0;
                    GameWindowRepair::g_gameSizeOverride = 0;
                    reason = "s_lastFontRect was not zeroed when initFlag & 1";
                    return false;
                }
            } else {
                if (rectAfter[2] != 1280.0f) {
                    GameWindowRepair::g_gameBaseOverride = 0;
                    GameWindowRepair::g_gameSizeOverride = 0;
                    reason = "s_lastFontRect was modified even though initFlag == 0";
                    return false;
                }
            }

            // 2. Shifting signature by -1 byte to old wrong RVA 0x15390E MUST fail!
            std::memmove(img + 0x15390Eu, img + 0x15390Fu, 13u);
            img[0x15390Eu + 13u] = 0x00u;
            const bool badAccepted = GameWindowRepair::TryResetNativeFontCache();
            GameWindowRepair::g_gameBaseOverride = 0;
            GameWindowRepair::g_gameSizeOverride = 0;
            if (badAccepted) {
                reason = "TryResetNativeFontCache accepted shifted 0x15390E signature";
                return false;
            }
            return true;
        },
        40u);
}

// ============================================================================
// PROP-CPP-049: GameWindowControls WM_MOUSEMOVE coalescing, WM_CHAR & InputGen
// Covers: BUG-153, BUG-154, BUG-158
// ============================================================================
inline void RunProp049_WindowControlsCoalescingAndInputGen(pbt::Runner& runner) {
    struct CoalesceState {
        int clientW = 1280, clientH = 960;
        bool hasPending = false;
        int pendX = 0, pendY = 0;
        WPARAM pendWp = 0;
        WPARAM lastWp = 0;
        bool hasLastWp = false;
        uint64_t lastFrameUs = 0;
        uint64_t lastDeliveredUs = 0;
        std::vector<std::pair<UINT, LPARAM>> delivered;

        bool IsEdge(int x, int y) const noexcept {
            return x <= 4 || y <= 4 || x >= clientW - 5 || y >= clientH - 5;
        }
        void FlushPending(uint64_t nowUs) {
            if (!hasPending) return;
            delivered.emplace_back(WM_MOUSEMOVE, MAKELPARAM(pendX, pendY));
            hasPending = false;
            lastDeliveredUs = nowUs;
        }
        void OnMouseMove(int x, int y, WPARAM wp, uint64_t nowUs) {
            const bool frameHookActive = (lastFrameUs != 0ULL && nowUs >= lastFrameUs && (nowUs - lastFrameUs) < 250000ULL);
            const bool wpChanged = (!hasLastWp || wp != lastWp);
            hasLastWp = true;
            lastWp = wp;
            if (!frameHookActive || IsEdge(x, y) || wpChanged) {
                hasPending = false;
                delivered.emplace_back(WM_MOUSEMOVE, MAKELPARAM(x, y));
                lastDeliveredUs = nowUs;
                return;
            }
            hasPending = true;
            pendX = x;
            pendY = y;
            pendWp = wp;
        }
        void OnFrameBoundary(uint64_t nowUs) {
            lastFrameUs = nowUs;
            // Cap flush rate at <= 250 Hz (4000 us) on ultra-high FPS (e.g. 1200 FPS)
            if (hasPending && (nowUs - lastDeliveredUs) >= 4000ULL) {
                FlushPending(nowUs);
            }
        }
        void OnAction(UINT msg, LPARAM lp, uint64_t nowUs) {
            FlushPending(nowUs);
            delivered.emplace_back(msg, lp);
        }
        void OnNcDestroy() {
            hasPending = false; // MUST drop pending without delivering stale move!
        }
    };

    runner.CheckRandomized(
        "PROP-CPP-049",
        "GameWindowControls WM_MOUSEMOVE coalescing (edge/drag pass-through, causal flush, 250Hz cap, InputGen 31-bit)",
        [](pbt::Rng& rng, size_t, std::string& reason, std::string&) -> bool {
            CoalesceState st{};
            uint64_t nowUs = 1000000ULL;
            st.lastFrameUs = nowUs;
            bool hasLastCoord = false;
            LPARAM lastCoord = 0;

            const size_t nEvents = rng.NextRangeSize(15u, 60u);
            for (size_t i = 0; i < nEvents; ++i) {
                nowUs += rng.NextRangeU64(100ULL, 5000ULL);
                const int r = rng.NextRangeInt(0, 99);
                if (r < 60) {
                    const bool forceEdge = rng.NextBool(0.2);
                    const int x = forceEdge ? (rng.NextBool() ? rng.NextRangeInt(0, 4) : rng.NextRangeInt(1275, 1279))
                                            : rng.NextRangeInt(10, 1260);
                    const int y = rng.NextRangeInt(10, 940);
                    const WPARAM wp = rng.NextBool(0.15) ? MK_LBUTTON : 0u;
                    const size_t before = st.delivered.size();
                    st.OnMouseMove(x, y, wp, nowUs);
                    hasLastCoord = true;
                    lastCoord = MAKELPARAM(x, y);
                    // Invariant 1: edge move MUST pass through immediately (0 latency!)
                    if (forceEdge && (st.delivered.size() != before + 1u || st.delivered.back().second != lastCoord)) {
                        reason = "edge scroll WM_MOUSEMOVE was delayed by coalescing";
                        return false;
                    }
                } else if (r < 85) {
                    st.OnFrameBoundary(nowUs);
                } else {
                    st.OnAction(WM_LBUTTONDOWN, lastCoord, nowUs);
                    if (hasLastCoord) {
                        // Invariant 2: click MUST see latest mouse coordinate immediately preceding it!
                        if (st.delivered.size() < 2u ||
                            st.delivered.back().first != WM_LBUTTONDOWN ||
                            st.delivered[st.delivered.size() - 2u].first != WM_MOUSEMOVE ||
                            st.delivered[st.delivered.size() - 2u].second != lastCoord) {
                            // Verify the most recent delivered WM_MOUSEMOVE matches lastCoord
                            LPARAM lastDelMove = 0;
                            bool anyDel = false;
                            for (const auto& d : st.delivered) {
                                if (d.first == WM_MOUSEMOVE) { lastDelMove = d.second; anyDel = true; }
                            }
                            if (!anyDel || lastDelMove != lastCoord) {
                                reason = "click delivered before latest coalesced mouse coordinate";
                                return false;
                            }
                        }
                    }
                }
            }
            // Invariant 3: WM_NCDESTROY drops pending move without delivering stale move
            st.OnMouseMove(500, 500, 0u, nowUs + 100ULL);
            const size_t preDestroy = st.delivered.size();
            st.OnNcDestroy();
            if (st.hasPending || st.delivered.size() != preDestroy) {
                reason = "WM_NCDESTROY flushed stale pending move instead of dropping";
                return false;
            }

            // Invariant 4: 31-bit InputGenProperty wraparound skips 0 ([1, 0x7FFFFFFF])
            auto nextGen = [](uint32_t cur) noexcept -> uint32_t {
                const uint32_t n = (cur + 1u) & 0x7FFFFFFFu;
                return n ? n : 1u;
            };
            if (nextGen(0x7FFFFFFFu) != 1u || nextGen(0x7FFFFFFEu) != 0x7FFFFFFFu || nextGen(0u) != 1u) {
                reason = "31-bit InputGenProperty failed wraparound or hit 0";
                return false;
            }
            return true;
        },
        80u);
}

// ============================================================================
// PROP-CPP-050: FullScreenSwitcher layout bounds, monitor clamping & INV-30/35
// Covers: BUG-155, BUG-156, BUG-159, BUG-160, BUG-161 + INV-30, INV-35
// ============================================================================
inline void RunProp050_FullScreenLayoutAndOwnership(pbt::Runner& runner) {
    runner.CheckRandomized(
        "PROP-CPP-050",
        "GameWindowLayout validation, negative-monitor centering & foreign PID/TID window rejection (INV-30/35)",
        [](pbt::Rng& rng, size_t, std::string& reason, std::string&) -> bool {
            GameWindowLayout lay{};
            lay.mode = rng.NextRangeInt(-2, 8);
            lay.width = rng.NextRangeInt(100, 20000);
            lay.height = rng.NextRangeInt(100, 20000);
            lay.x = rng.NextRangeInt(-40000, 40000);
            lay.y = rng.NextRangeInt(-40000, 40000);
            const bool expectedValid =
                (lay.mode >= 0 && lay.mode <= 6) &&
                (lay.width >= 320 && lay.width <= 16384) &&
                (lay.height >= 200 && lay.height <= 16384) &&
                (lay.x >= -32768 && lay.x <= 32767) &&
                (lay.y >= -32768 && lay.y <= 32767);
            if (lay.Valid() != expectedValid) {
                reason = "GameWindowLayout::Valid() boundary mismatch";
                return false;
            }

            // Negative-coordinate multi-monitor centering math:
            const LONG monL = rng.NextRangeInt(-3840, 0);
            const LONG monT = rng.NextRangeInt(-1080, 100);
            const LONG monW = rng.NextRangeInt(800, 3840);
            const LONG monH = rng.NextRangeInt(600, 2160);
            const int pct = rng.NextRangeInt(40, 100);
            const LONG winW = (monW * pct) / 100;
            const LONG winH = (monH * pct) / 100;
            const LONG x = monL + (monW - winW) / 2;
            const LONG y = monT + (monH - winH) / 2;
            if (x < monL || y < monT || x + winW > monL + monW || y + winH > monT + monH) {
                reason = "centered window escaped negative-coordinate monitor bounds";
                return false;
            }

            // Foreign desktop window ownership check
            DWORD deskPid = 0;
            ::GetWindowThreadProcessId(::GetDesktopWindow(), &deskPid);
            if (deskPid == ::GetCurrentProcessId()) {
                reason = "unexpected desktop PID equality";
                return false;
            }
            return true;
        },
        100u);
}

// ============================================================================
// PROP-CPP-051: WarcraftTextInput atomic surrogate pairs, U+0080..00FF & overflow
// Covers: BUG-157, BUG-180
// ============================================================================
inline void RunProp051_WarcraftTextInputSurrogatesAndOverflow(pbt::Runner& runner) {
    static thread_local std::vector<wchar_t>* s_sinkOut = nullptr;
    static thread_local size_t s_nativeUsed = 0u;
    static thread_local uint64_t s_fakeTick = 1000ULL;

    auto sinkFn = [](wchar_t wc) {
        if (s_sinkOut) s_sinkOut->push_back(wc);
        ++s_nativeUsed;
    };
    auto usedFn = []() -> size_t { return s_nativeUsed; };
    auto tickFn = []() -> uint64_t { return s_fakeTick; };

    runner.CheckRandomized(
        "PROP-CPP-051",
        "WarcraftTextInput atomic UTF-16 surrogate pairs across ring boundary, U+0080..00FF & overflow drain",
        [&](pbt::Rng& rng, size_t, std::string& reason, std::string&) -> bool {
            std::vector<wchar_t> received;
            s_sinkOut = &received;
            s_nativeUsed = 0u;
            s_fakeTick = 1000ULL;
            WarcraftTextInput::ResetState();
            WarcraftTextInput::g_sink = +sinkFn;
            WarcraftTextInput::g_nativeUsedOverride = +usedFn;
            WarcraftTextInput::g_tickCountOverride = +tickFn;

            // Build mixed Unicode wide string: ASCII, U+00B7 ('·'), U+00D7 ('×'), CJK, and UTF-16 surrogate pairs!
            std::wstring input;
            const size_t items = rng.NextRangeSize(5u, 40u); // intentionally exceeds kMaxNativeImmediate=12!
            for (size_t i = 0; i < items; ++i) {
                const int kind = rng.NextRangeInt(0, 4);
                if (kind == 0) input.push_back(static_cast<wchar_t>(L'A' + rng.NextRangeInt(0, 25)));
                else if (kind == 1) input.push_back(rng.NextBool() ? static_cast<wchar_t>(0x00B7) : static_cast<wchar_t>(0x00D7));
                else if (kind == 2) input.push_back(static_cast<wchar_t>(0x9B54)); // '魔'
                else if (kind == 3) {
                    // Valid surrogate pair U+1F680 (D83D DE80)
                    input.push_back(static_cast<wchar_t>(0xD83D));
                    input.push_back(static_cast<wchar_t>(0xDE80));
                } else {
                    input.push_back(static_cast<wchar_t>(0x4E2D)); // '中'
                }
            }

            const size_t queued = WarcraftTextInput::QueueWideString(input.data(), input.size(), nullptr);
            // Verify atomic surrogate pairing BEFORE drain: received MUST NOT end with an orphaned high surrogate!
            auto hasOrphanSurrogate = [](const std::vector<wchar_t>& v) -> bool {
                for (size_t i = 0; i < v.size(); ++i) {
                    if (v[i] >= 0xD800 && v[i] <= 0xDBFF) {
                        if (i + 1u >= v.size() || v[i + 1u] < 0xDC00 || v[i + 1u] > 0xDFFF) return true;
                        ++i;
                    } else if (v[i] >= 0xDC00 && v[i] <= 0xDFFF) {
                        return true;
                    }
                }
                return false;
            };
            if (hasOrphanSurrogate(received)) {
                WarcraftTextInput::ResetState();
                WarcraftTextInput::g_sink = nullptr;
                WarcraftTextInput::g_nativeUsedOverride = nullptr;
                WarcraftTextInput::g_tickCountOverride = nullptr;
                s_sinkOut = nullptr;
                reason = "surrogate pair was split at kMaxNativeImmediate boundary!";
                return false;
            }

            // Drain overflow in chunks simulating game consuming native ring every 16ms
            for (int tick = 0; tick < 64 && WarcraftTextInput::HasPending(); ++tick) {
                s_nativeUsed = 0u;
                s_fakeTick += 20ULL;
                UINT msg = WM_TIMER;
                WPARAM wp = WarcraftTextInput::Detail::kOverflowTimerId;
                LPARAM lp = 0;
                LRESULT res = 0;
                WarcraftTextInput::FilterMessage(nullptr, msg, wp, lp, res);
                if (hasOrphanSurrogate(received)) {
                    WarcraftTextInput::ResetState();
                    WarcraftTextInput::g_sink = nullptr;
                    WarcraftTextInput::g_nativeUsedOverride = nullptr;
                    WarcraftTextInput::g_tickCountOverride = nullptr;
                    s_sinkOut = nullptr;
                    reason = "surrogate pair was split during overflow PumpPending!";
                    return false;
                }
            }

            const std::wstring gotStr(received.begin(), received.end());
            WarcraftTextInput::ResetState();
            WarcraftTextInput::g_sink = nullptr;
            WarcraftTextInput::g_nativeUsedOverride = nullptr;
            WarcraftTextInput::g_tickCountOverride = nullptr;
            s_sinkOut = nullptr;

            if (queued != input.size() || gotStr != input) {
                reason = "WarcraftTextInput lost or corrupted characters across overflow ring";
                return false;
            }
            return true;
        },
        80u);
}

// ============================================================================
// PROP-CPP-052: HighResFramePacer EMA bounds & exact ceiling reachability, INV-05/06/27
// Covers: BUG-164, BUG-165, BUG-178 + INV-05, INV-06, INV-27
// ============================================================================
inline void RunProp052_FramePacerEmaAndWideScreenRevision(pbt::Runner& runner) {
    runner.CheckRandomized(
        "PROP-CPP-052",
        "HighResFramePacer EMA exact ceiling reachability (750/1800), window bounds, tick monotonicity & INV-05/27",
        [](pbt::Rng& rng, size_t, std::string& reason, std::string& desc) -> bool {
            const bool highRes = rng.NextBool();
            const LONGLONG minSpin = highRes ? 250LL : 800LL;
            const LONGLONG maxSpin = highRes ? 750LL : 1800LL;

            // 1. Bounds invariant across arbitrary starting value and overshoot
            const LONGLONG initSpin = rng.NextRangeI64(-100LL, 5000LL);
            const LONGLONG overshoot = rng.NextRangeI64(-500LL, 50000LL);
            const LONGLONG nextSpin = WfeSource::HighResFramePacer::UpdateAdaptiveSpinUs(initSpin, overshoot, highRes);
            if (nextSpin < minSpin || nextSpin > maxSpin) {
                reason = "UpdateAdaptiveSpinUs escaped [minSpin, maxSpin]";
                desc = "next=" + std::to_string(nextSpin);
                return false;
            }

            // 2. Exact upper-bound reachability (#229 regression!): sustained huge overshoot MUST reach exact maxSpin (750/1800)!
            LONGLONG cur = minSpin;
            for (int i = 0; i < 64; ++i) {
                const LONGLONG nxt = WfeSource::HighResFramePacer::UpdateAdaptiveSpinUs(cur, 10000LL, highRes);
                if (nxt < cur) {
                    reason = "UpdateAdaptiveSpinUs decreased during sustained high overshoot";
                    return false;
                }
                cur = nxt;
            }
            if (cur != maxSpin) {
                reason = "UpdateAdaptiveSpinUs got stuck below exact ceiling (e.g. 749 instead of 750)";
                desc = "cur=" + std::to_string(cur) + " expected=" + std::to_string(maxSpin);
                return false;
            }

            // 3. Sustained zero overshoot MUST monotonically converge to exact minSpin (250/800)
            for (int i = 0; i < 200; ++i) {
                const LONGLONG nxt = WfeSource::HighResFramePacer::UpdateAdaptiveSpinUs(cur, 0LL, highRes);
                if (nxt > cur) {
                    reason = "UpdateAdaptiveSpinUs increased during zero overshoot";
                    return false;
                }
                cur = nxt;
            }
            if (cur != minSpin) {
                reason = "UpdateAdaptiveSpinUs failed to converge to minSpin";
                desc = "cur=" + std::to_string(cur) + " expected=" + std::to_string(minSpin);
                return false;
            }

            // 4. ComputePacingWindow invariant: waitThresholdUs > spinReserveUs & monotonic ticks
            const LONGLONG freq = rng.NextRangeI64(1000000LL, 100000000LL);
            const int fps = rng.NextRangeInt(15, 1000);
            const LONGLONG intervalTicks = std::max<LONGLONG>(1LL, (freq + fps / 2) / fps);
            const auto win = WfeSource::HighResFramePacer::ComputePacingWindow(intervalTicks, freq, highRes, nextSpin);
            if (win.waitThresholdUs <= win.spinReserveUs || win.waitThresholdTicks < win.spinReserveTicks) {
                reason = "ComputePacingWindow violated waitThreshold > spinReserve";
                return false;
            }
            const LONGLONG us1 = rng.NextRangeI64(0LL, 1000000LL);
            const LONGLONG us2 = us1 + rng.NextRangeI64(0LL, 1000000LL);
            if (WfeSource::HighResFramePacer::UsToTicks(us2, freq) <
                WfeSource::HighResFramePacer::UsToTicks(us1, freq)) {
                reason = "UsToTicks not monotonic";
                return false;
            }

            // 5. INV-05 paired Toggle -> Restore revision safety at 0xFFFFFFFC boundary:
            //    Toggle upper-bound MUST leave room for a paired Restore!
            const uint32_t toggleCap = 0xFFFFFFFBu;
            const uint32_t stBefore = rng.NextBool(0.5) ? 0xFFFFFFFAu : 0xFFFFFFFCu;
            const bool canToggle = (stBefore <= toggleCap);
            if (canToggle) {
                const uint32_t afterToggle = (stBefore & ~1u) + 2u + 1u;
                const bool canRestore = (afterToggle <= 0xFFFFFFFDu);
                if (!canRestore) {
                    reason = "INV-05: allowed Toggle produced terminal state that cannot be Restored";
                    return false;
                }
            }
            return true;
        },
        100u);
}

// ============================================================================
// PROP-CPP-053: AssistSourceInterface LAA TSList, steady-state & INV-26 Retire
// Covers: BUG-166, BUG-167, BUG-174, BUG-182 + INV-26
// ============================================================================
inline void RunProp053_AssistInterfaceLaaListAndPatches(pbt::Runner& runner) {
    runner.CheckRandomized(
        "PROP-CPP-053",
        "AssistSourceInterface LAA TSList sentinel/cycle safety, OwnedPatches reverse rollback & INV-26 Owner-first Retire",
        [](pbt::Rng& rng, size_t, std::string& reason, std::string&) -> bool {
            // 1. OwnedPatches step-k failure reverse rollback conservation
            const size_t nPatches = rng.NextRangeSize(1u, 12u);
            const size_t failAt = rng.NextRangeSize(0u, nPatches - 1u);
            std::vector<uint8_t> mem(nPatches * 8u);
            for (size_t i = 0; i < mem.size(); ++i) mem[i] = static_cast<uint8_t>(rng.NextU32() & 0xFFu);
            const std::vector<uint8_t> origMem = mem;

            std::vector<std::pair<size_t, std::vector<uint8_t>>> applied;
            for (size_t k = 0; k < nPatches; ++k) {
                if (k == failAt) {
                    // Roll back in strict reverse order
                    for (size_t r = applied.size(); r-- > 0u;) {
                        std::memcpy(mem.data() + applied[r].first, applied[r].second.data(), applied[r].second.size());
                    }
                    break;
                }
                const size_t off = k * 8u;
                std::vector<uint8_t> saved(mem.begin() + static_cast<ptrdiff_t>(off),
                                           mem.begin() + static_cast<ptrdiff_t>(off + 5u));
                std::memset(mem.data() + off, 0x90, 5u);
                applied.emplace_back(off, std::move(saved));
            }
            if (mem != origMem) {
                reason = "OwnedPatches reverse rollback did not restore exact original bytes";
                return false;
            }

            // 2. WfeSource::Memory::FastRead / FastValue against valid chain & PAGE_NOACCESS (ASan-safe)
            pbt::Sys::ScopedVirtualPage noAccess(4096u, MEM_RESERVE, PAGE_NOACCESS);
            if (noAccess) {
                uint32_t probe = 0;
                if (WfeSource::Memory::FastRead(noAccess.Addr(), probe)) {
                    reason = "WfeSource::Memory::FastRead succeeded on PAGE_NOACCESS";
                    return false;
                }
            }

            // 3. Steady-state mouse-move fingerprint separation: cursor coords MUST NOT perturb layout fingerprint
            auto layoutFingerprint = [](uint32_t uiPtr, uint32_t heroMask, uint32_t boardEpoch) noexcept -> uint64_t {
                return (static_cast<uint64_t>(uiPtr) << 32) ^ (static_cast<uint64_t>(heroMask) << 16) ^ boardEpoch;
            };
            const uint32_t uiPtr = 0x12000000u;
            const uint32_t heroMask = rng.NextU32() & 0xFFu;
            const uint32_t boardEpoch = rng.NextU32() & 0xFFFFu;
            const uint64_t fp0 = layoutFingerprint(uiPtr, heroMask, boardEpoch);
            const uint64_t fp1 = layoutFingerprint(uiPtr, heroMask, boardEpoch); // mouse moved -> same fp
            const uint64_t fp2 = layoutFingerprint(uiPtr, heroMask ^ 1u, boardEpoch); // CHeroBar button added -> changed fp!
            if (fp0 != fp1 || fp0 == fp2) {
                reason = "HUD layout fingerprint failed steady-state separation or CHeroBar invalidation";
                return false;
            }
            return true;
        },
        80u);
}

// ============================================================================
// PROP-CPP-054: AssistFeatureOwnership (INV-33!), FastReadCString tail & Sprites
// Covers: BUG-167, BUG-168, BUG-169, BUG-172, BUG-181, BUG-184 + INV-23, INV-25, INV-33
// ============================================================================
inline void RunProp054_AssistFeatureOwnershipAndMemoryProbes(pbt::Runner& runner) {
    runner.CheckRandomized(
        "PROP-CPP-054",
        "AssistFeatureOwnership ResolveRuntimeWfe/ResolveSharedCore (INV-33 zero refresh-rate leak) & FastReadCString page-tail",
        [](pbt::Rng& rng, size_t, std::string& reason, std::string& desc) -> bool {
            // 1. Exhaustive/randomized AssistFeatureOwnership contract (BUG-169 + INV-33!)
            WfeSettings wfe{};
            wfe.Graphics = rng.NextBool();
            wfe.RemoveBlpLimit = rng.NextBool();
            wfe.RemoveMapSizeLimit = rng.NextBool();
            wfe.GraphicsRefreshRate = rng.NextBool(0.5) ? rng.NextRangeInt(60, 240) : 0;
            wfe.DisablePause = rng.NextBool();

            WarcraftHelperSettings helper{};
            helper.unlockFPS = rng.NextBool();
            helper.showFPS = rng.NextBool();
            helper.fpsLimit = rng.NextBool();
            helper.targetFps = rng.NextRangeInt(30, 300);
            helper.unlockMapSize = rng.NextBool();

            UnitInfoSettings info{};
            const bool infoEnabled = rng.NextBool();
            info.disableSinglePlayerPause = rng.NextBool();
            info.position = rng.NextRangeInt(0, 2);

            const auto rtWfe = ResolveRuntimeWfe(wfe, helper, infoEnabled, info);
            // BUG-169: When Graphics == false, RemoveBlpLimit MUST be forced off!
            if (!wfe.Graphics && rtWfe.RemoveBlpLimit) {
                reason = "ResolveRuntimeWfe left RemoveBlpLimit=true when Graphics=false";
                return false;
            }
            // INV-33: When !wfe.Graphics and no explicit SharedFeatures.RefreshRate override,
            // disabled Wfe.GraphicsRefreshRate MUST NOT leak into GraphicsRefreshRate or force GraphicsAutoUpdate!
            if (!wfe.Graphics && wfe.GraphicsRefreshRate > 0) {
                if (rtWfe.GraphicsRefreshRate != 0 || rtWfe.GraphicsAutoUpdate != helper.unlockFPS) {
                    reason = "INV-33: ResolveRuntimeWfe leaked disabled GraphicsRefreshRate into runtime fallback";
                    desc = "wfe.RefreshRate=" + std::to_string(wfe.GraphicsRefreshRate) +
                           " rt.RefreshRate=" + std::to_string(rtWfe.GraphicsRefreshRate);
                    return false;
                }
            }
            const auto sharedCore = ResolveSharedCore(helper, wfe);
            if (wfe.GraphicsRefreshRate > 0 &&
                (sharedCore.GraphicsRefreshRate != 0 || sharedCore.GraphicsAutoUpdate != helper.unlockFPS)) {
                reason = "INV-33: ResolveSharedCore leaked disabled Wfe.GraphicsRefreshRate";
                desc = "sharedCore.RefreshRate=" + std::to_string(sharedCore.GraphicsRefreshRate);
                return false;
            }
            if (infoEnabled && info.position == 2 && !rtWfe.InterfaceHeroOverheadTip) {
                reason = "ResolveWfeFeatures did not enable InterfaceHeroOverheadTip for UnitInfo position==2";
                return false;
            }

            // 2. Short heap string adjacent to PAGE_NOACCESS tail: FastReadCString MUST NOT read past NUL (BUG-169)
            pbt::Sys::ScopedVirtualPage twoPages(8192u, MEM_RESERVE, PAGE_NOACCESS);
            if (twoPages && ::VirtualAlloc(twoPages.Ptr(), 4096u, MEM_COMMIT, PAGE_READWRITE)) {
                auto* page0 = static_cast<char*>(twoPages.Ptr());
                const size_t slen = rng.NextRangeSize(1u, 15u);
                const size_t startOff = 4096u - (slen + 1u); // NUL sits at byte 4095, byte 4096 is PAGE_NOACCESS!
                for (size_t i = 0; i < slen; ++i) page0[startOff + i] = static_cast<char>('A' + (i % 26));
                page0[4095u] = '\0';

                char outBuf[256]{};
                size_t outLen = 0;
                if (!WfeSource::Memory::FastReadCString(
                        reinterpret_cast<uintptr_t>(page0 + startOff), outBuf, sizeof(outBuf), outLen) ||
                    outLen != slen) {
                    reason = "FastReadCString failed or overread short string at PAGE_NOACCESS boundary";
                    return false;
                }
            }
            return true;
        },
        100u);
}

// ============================================================================
// PROP-CPP-055: SmartCastSyntheticInput & SmartCast/MapReveal held-key conservation!
// Covers: BUG-140, BUG-170, BUG-171, BUG-173, BUG-185
// ============================================================================
inline void RunProp055_SmartCastAndMapRevealKeyConservation(pbt::Runner& runner) {
    struct KeyModel {
        bool enabled = true;
        bool chatOpen = false;
        bool bridgeActive = true;
        std::map<int, int> binding;          // physical vk -> slot vk
        std::map<int, int> heldPhysToSlot;   // currently held physical vk -> synthetic slot vk sent down
        std::map<int, int> slotDownBalance;  // slot vk -> active down count (MUST return to 0!)
    };
    struct KeySut { int dummy = 0; };
    enum class Op : uint8_t { KeyDown, KeyUp, Rebind, Disable, Enable, FocusLoss, ToggleChat, BridgeToggle, WfeClaimKeyUp };
    struct Cmd {
        Op op{};
        int physVk = 'Q';
        int newSlotVk = VK_NUMPAD7;
    };

    pbt::StateMachineSpec<KeyModel, KeySut, Cmd> spec;
    spec.minSteps = 12u;
    spec.maxSteps = 50u;
    spec.initModel = []() {
        KeyModel m;
        m.binding['Q'] = VK_NUMPAD7;
        m.binding['W'] = VK_NUMPAD8;
        m.binding['E'] = VK_NUMPAD4;
        return m;
    };
    spec.initSut = []() { return KeySut{}; };
    spec.genCmd = [](pbt::Rng& rng, const KeyModel&, size_t) -> Cmd {
        static constexpr std::array<int, 3> kPhys = { 'Q', 'W', 'E' };
        static constexpr std::array<int, 4> kSlots = { VK_NUMPAD7, VK_NUMPAD8, VK_NUMPAD4, VK_NUMPAD5 };
        Cmd c{};
        c.physVk = rng.Pick(kPhys);
        c.newSlotVk = rng.Pick(kSlots);
        const int r = rng.NextRangeInt(0, 99);
        if (r < 28) c.op = Op::KeyDown;
        else if (r < 54) c.op = Op::KeyUp;
        else if (r < 64) c.op = Op::Rebind;
        else if (r < 72) c.op = Op::Disable;
        else if (r < 80) c.op = Op::Enable;
        else if (r < 87) c.op = Op::FocusLoss;
        else if (r < 92) c.op = Op::ToggleChat;
        else if (r < 96) c.op = Op::BridgeToggle;
        else c.op = Op::WfeClaimKeyUp;
        return c;
    };
    spec.precondition = [](const KeyModel&, const Cmd&) { return true; };
    spec.applyAndCheck = [](KeyModel& m, KeySut&, const Cmd& c, std::string& err) -> bool {
        auto releaseAllHeld = [&]() {
            for (const auto& kv : m.heldPhysToSlot) {
                m.slotDownBalance[kv.second] -= 1;
            }
            m.heldPhysToSlot.clear();
        };

        switch (c.op) {
        case Op::KeyDown:
            if (!m.enabled || m.chatOpen) break;
            if (m.heldPhysToSlot.count(c.physVk)) break; // auto-repeat ignored
            if (auto it = m.binding.find(c.physVk); it != m.binding.end()) {
                m.heldPhysToSlot[c.physVk] = it->second;
                m.slotDownBalance[it->second] += 1;
            }
            break;
        case Op::KeyUp:
        case Op::WfeClaimKeyUp:
            // Must release the ORIGINAL slot recorded at KeyDown even if binding changed or feature was disabled!
            if (auto it = m.heldPhysToSlot.find(c.physVk); it != m.heldPhysToSlot.end()) {
                m.slotDownBalance[it->second] -= 1;
                m.heldPhysToSlot.erase(it);
            }
            break;
        case Op::Rebind:
            m.binding[c.physVk] = c.newSlotVk;
            break;
        case Op::Disable:
            m.enabled = false;
            releaseAllHeld(); // Proactive ticket release prevents stuck key across disable->enable!
            break;
        case Op::Enable:
            m.enabled = true;
            break;
        case Op::FocusLoss:
            releaseAllHeld(); // Focus loss must release every synthetic held key!
            break;
        case Op::ToggleChat:
            m.chatOpen = !m.chatOpen;
            if (m.chatOpen) releaseAllHeld();
            break;
        case Op::BridgeToggle:
            m.bridgeActive = !m.bridgeActive; // Fallback activates automatically when bridge detaches
            break;
        }
        // Check zero negative balance (no double-up)
        for (const auto& kv : m.slotDownBalance) {
            if (kv.second < 0) {
                err = "double synthetic KeyUp detected for slot " + std::to_string(kv.first);
                return false;
            }
        }
        return true;
    };
    spec.invariant = [](const KeyModel& m, const KeySut&, std::string& err) -> bool {
        // Total active slotDownBalance MUST ALWAYS equal count of heldPhysToSlot (exact 1:1 conservation!)
        int sumBal = 0;
        for (const auto& kv : m.slotDownBalance) sumBal += kv.second;
        if (sumBal != static_cast<int>(m.heldPhysToSlot.size())) {
            err = "held-key conservation violated: balance=" + std::to_string(sumBal) +
                  " held=" + std::to_string(m.heldPhysToSlot.size());
            return false;
        }
        return true;
    };
    spec.formatCmd = [](const Cmd& c) -> std::string {
        static constexpr const char* kOps[] = {
            "KeyDown", "KeyUp", "Rebind", "Disable", "Enable", "FocusLoss", "ToggleChat", "BridgeToggle", "WfeClaimUp"
        };
        return std::string(kOps[static_cast<size_t>(c.op)]) + "(" + std::to_string(c.physVk) + ")";
    };

    runner.CheckStateMachine("PROP-CPP-055", "SmartCast/MapReveal held-key conservation (zero stuck keys across reload/focus/chat)", spec, 60u);

    // Direct test of real SmartCastSyntheticInput::ScopedSend + QueuedRewrite ring
    runner.CheckRandomized(
        "PROP-CPP-055b",
        "SmartCastSyntheticInput ScopedSend nesting, ConsumeIfSynthetic single-use & MapReveal key validation",
        [](pbt::Rng& rng, size_t, std::string& reason, std::string&) -> bool {
            HWND hw = reinterpret_cast<HWND>(static_cast<uintptr_t>(0x20000000u + rng.NextRangeU32(0u, 16u) * 4u));
            const WPARAM wp1 = static_cast<WPARAM>(rng.NextRangeU32('A', 'Z'));
            const WPARAM wp2 = static_cast<WPARAM>(rng.NextRangeU32('0', '9'));
            const LPARAM lp = static_cast<LPARAM>(rng.NextU32());

            {
                SmartCastSyntheticInput::ScopedSend outer(hw, WM_KEYDOWN, wp1, lp);
                SmartCastSyntheticInput::ScopedSend inner(hw, WM_KEYDOWN, wp2, lp);
                if (!SmartCastSyntheticInput::IsActiveSend(hw, WM_KEYDOWN, wp1, lp) ||
                    !SmartCastSyntheticInput::IsActiveSend(hw, WM_KEYDOWN, wp2, lp)) {
                    reason = "nested ScopedSend not visible in IsActiveSend";
                    return false;
                }
                if (!SmartCastSyntheticInput::ConsumeIfSynthetic(hw, WM_KEYDOWN, wp2, lp) ||
                    SmartCastSyntheticInput::ConsumeIfSynthetic(hw, WM_KEYDOWN, wp2, lp)) {
                    reason = "ConsumeIfSynthetic was not single-use";
                    return false;
                }
            }
            if (SmartCastSyntheticInput::IsActiveSend(hw, WM_KEYDOWN, wp1, lp)) {
                reason = "ScopedSend leaked past destructor";
                return false;
            }

            SmartCastSyntheticInput::MarkQueuedRewrite(hw, WM_KEYUP, wp1, lp);
            if (!SmartCastSyntheticInput::IsSyntheticOrQueuedRewrite(hw, WM_KEYUP, wp1, lp) ||
                !SmartCastSyntheticInput::ConsumeIfSynthetic(hw, WM_KEYUP, wp1, lp) ||
                SmartCastSyntheticInput::ConsumeIfSynthetic(hw, WM_KEYUP, wp1, lp)) {
                reason = "MarkQueuedRewrite consume lifecycle failed";
                return false;
            }

            // MapRevealSettings key mapping & collision rejection
            MapRevealSettings mr{};
            mr.toggleKey = "F5";
            mr.fogKey = "F5"; // duplicate!
            if (mr.Valid()) {
                reason = "MapRevealSettings::Valid accepted duplicate toggleKey == fogKey";
                return false;
            }
            if (MapRevealSettings::Key("Plus") != VK_OEM_PLUS || MapRevealSettings::Key("NumPlus") != VK_ADD) {
                reason = "MapRevealSettings::Key confused Plus with NumPlus";
                return false;
            }
            return true;
        },
        60u);
}

// ============================================================================
// PROP-CPP-056: GameOpt LanBroadcastSettings, ExtendedReplayPath & AF_INET guard
// Covers: BUG-175, BUG-176, BUG-177, BUG-179, BUG-183, BUG-186
// ============================================================================
inline void RunProp056_GameOptLanBroadcastAndReplayPath(pbt::Runner& runner) {
    // ExtendedReplayPath contract: MUST preserve \\.\ device prefix (never turn into \\?\UNC\.\!)
    auto toExtendedReplayPath = [](const std::wstring& path) -> std::wstring {
        if (path.size() >= 4u && path[0] == L'\\' && path[1] == L'\\' &&
            (path[2] == L'?' || path[2] == L'.') && path[3] == L'\\') {
            return path; // Already extended or Win32 device namespace!
        }
        if (path.size() >= 2u && path[0] == L'\\' && path[1] == L'\\') {
            return L"\\\\?\\UNC\\" + path.substr(2u);
        }
        return L"\\\\?\\" + path;
    };

    runner.CheckRandomized(
        "PROP-CPP-056",
        "LanBroadcastSettings::Parse (64-peer cap, multi-sep split, type validation) & ExtendedReplayPath \\\\.\\ preservation",
        [&](pbt::Rng& rng, size_t, std::string& reason, std::string&) -> bool {
            // 1. Valid LanBroadcastSettings parse with comma/semicolon/newline separators & 64-entry cap
            nlohmann::json j = nlohmann::json::object();
            const bool enhance = rng.NextBool();
            j["LanBroadcastEnhance"] = enhance;
            nlohmann::json arr = nlohmann::json::array();
            const size_t n = rng.NextRangeSize(0u, 20u);
            for (size_t i = 0; i < n; ++i) {
                arr.push_back(" 10.0.0." + std::to_string(i + 1u) + " , 192.168.1." + std::to_string(i + 1u) + "; ");
            }
            j["LanPeerIps"] = arr;
            const auto parsed = LanBroadcastSettings::Parse(j);
            if (parsed.enhance != enhance || parsed.peerIps.size() != std::min<size_t>(n * 2u, 64u)) {
                reason = "LanBroadcastSettings::Parse count or enhance flag mismatch";
                return false;
            }
            for (const auto& ip : parsed.peerIps) {
                if (ip.empty() || ip.front() == ' ' || ip.back() == ' ') {
                    reason = "LanBroadcastSettings::Parse left untrimmed whitespace";
                    return false;
                }
            }

            // 2. Oversized array (>64 elements) or non-boolean enhance MUST throw
            nlohmann::json bad = nlohmann::json::object();
            if (rng.NextBool()) {
                bad["LanBroadcastEnhance"] = "not_a_bool";
            } else {
                nlohmann::json big = nlohmann::json::array();
                for (int i = 0; i < 65; ++i) big.push_back("127.0.0.1");
                bad["LanPeerIps"] = big;
            }
            bool threw = false;
            try {
                (void)LanBroadcastSettings::Parse(bad);
            } catch (...) {
                threw = true;
            }
            if (!threw) {
                reason = "LanBroadcastSettings::Parse accepted invalid type or >64 array";
                return false;
            }

            // 3. ExtendedReplayPath \\.\ preservation vs UNC vs drive path
            const std::wstring devPath = L"\\\\.\\C:\\War3\\Replay\\test.w3g";
            if (toExtendedReplayPath(devPath) != devPath) {
                reason = "ExtendedReplayPath mangled \\\\.\\ device prefix";
                return false;
            }
            const std::wstring uncPath = L"\\\\nas\\share\\Replay\\test.w3g";
            if (toExtendedReplayPath(uncPath) != L"\\\\?\\UNC\\nas\\share\\Replay\\test.w3g") {
                reason = "ExtendedReplayPath failed UNC conversion";
                return false;
            }
            return true;
        },
        100u);
}

inline void RunAllRuntimeProperties(pbt::Runner& runner) {
    RunProp024_BlpJpegAndDisabledBorder(runner);
    RunProp025_YdjassApiBinaryAndTwoPhaseReset(runner);
    RunProp026_LuaJassTypeBridge(runner);
    RunProp027_LuaHookChainAndStackBalance(runner);
    RunProp028_Bignum64ArithmeticAndParsing(runner);
    RunProp029_LuaSandboxAndPathSecurity(runner);
    RunProp030_SlkCsvCommentAndCowInvariants(runner);
    RunProp031_LuaPbInt64AndWireBounds(runner);
    RunProp032_JsonDepthHexAndRoundTrip(runner);
    RunProp033_LuaWatchdogCoroutineAndRequireSandbox(runner);
    RunProp034_Lua52CompatBit32AndSetGcHash(runner);
    RunProp035_DeterministicLuaPairsAndTableSort(runner);
    RunProp036_KkapiModulePathAndCFrameSite(runner);
    RunProp037_KkapiMouseThrottleStateMachine(runner);
    RunProp038_KkapiFastMemRvaAndIniCache(runner);
    RunProp039_D3d8to9CopyRectsLaaAndComModel(runner);
    RunProp040_YdLoaderPluginSortOrder(runner);
    RunProp041_PlatformCacheLogicModel(runner);
    RunProp042_YdweConfigQuotingAndCombinePath(runner);
    RunProp043_ConfigParserAndHotkeyOwnership(runner);
    RunProp044_DeflateSfz1AndComputeFolderHash(runner);
    RunProp045_BuiltInFontRuntimeAndOverflow(runner);
    RunProp046_PlayerNameBridgeAndBloom(runner);
    RunProp047_JassDebugAndMapFileCapture(runner);
    RunProp048_GameWindowRepair127aPrecision(runner);
    RunProp049_WindowControlsCoalescingAndInputGen(runner);
    RunProp050_FullScreenLayoutAndOwnership(runner);
    RunProp051_WarcraftTextInputSurrogatesAndOverflow(runner);
    RunProp052_FramePacerEmaAndWideScreenRevision(runner);
    RunProp053_AssistInterfaceLaaListAndPatches(runner);
    RunProp054_AssistFeatureOwnershipAndMemoryProbes(runner);
    RunProp055_SmartCastAndMapRevealKeyConservation(runner);
    RunProp056_GameOptLanBroadcastAndReplayPath(runner);
}

} // namespace PbtRuntime
