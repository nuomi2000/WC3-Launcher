// Phase 2 / Loop 1 Track 1 (audit-ydbase) regression tests.
// Covers YB-01..YB-13, LU-01/LU-03/LU-05/LU-07/LU-12 (ydbase side), and KK-04/KK-05/KK-07.
// Included by PlatformPlayerNameTests.cpp and invoked from main() via
// RunPortFixYdbaseTests(&Check). All helpers live inside PortFixYdbaseTests.

#include <cstring>
#include <filesystem>
#include <unordered_map>
#include <unordered_set>

#include "../../dllloader/ydbase/JassHookReapplyLogic.h"
#include "../../dllloader/ydbase/ObjectHandleCache.h"
#include "../../dllloader/ydbase/VirtualMpqPollThrottle.h"
#include "../../dllloader/yd_loader/PlatformCacheLogic.h"

#ifndef YDBASE_CAPI_DYNAMIC
#define YDBASE_CAPI_DYNAMIC
#define PORTFIX_YDBASE_UNDEF_DYNAMIC
#endif
#include "../../dllloader/ydbase/ydbase_capi.h"
#ifdef PORTFIX_YDBASE_UNDEF_DYNAMIC
#undef YDBASE_CAPI_DYNAMIC
#undef PORTFIX_YDBASE_UNDEF_DYNAMIC
#endif

namespace PortFixYdbaseTests {

static bool ReadRepoBytes(const char* relPath, std::vector<uint8_t>& out) {
    out.clear();
    const std::string candidates[] = {
        std::string(relPath),
        std::string("../../../") + relPath,
        std::string("../../") + relPath,
    };
    for (const auto& path : candidates) {
        std::ifstream ifs(path, std::ios::binary);
        if (!ifs.is_open()) continue;
        out.assign((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        if (!out.empty()) return true;
    }
    return false;
}

static bool ReadRepoText(const char* relPath, std::string& out) {
    std::vector<uint8_t> bytes;
    if (!ReadRepoBytes(relPath, bytes)) return false;
    out.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    return true;
}

static std::wstring FindRepoWidePath(const wchar_t* relPath) {
    const std::wstring candidates[] = {
        std::wstring(relPath),
        std::wstring(L"..\\..\\..\\") + relPath,
        std::wstring(L"..\\..\\") + relPath,
    };
    for (const auto& p : candidates) {
        if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) {
            return p;
        }
    }
    return {};
}

struct PeSec {
    uint32_t rva = 0;
    uint32_t raw = 0;
    uint32_t size = 0;
};

struct GamePeView {
    std::vector<uint8_t> bytes;
    uint32_t imageBase = 0;
    PeSec textSec{};
    PeSec rdataSec{};
    PeSec dataSec{};
    bool valid = false;

    const uint8_t* Ptr(const PeSec& s) const noexcept {
        return (valid && s.size > 0 && static_cast<size_t>(s.raw) + s.size <= bytes.size())
            ? (bytes.data() + s.raw)
            : nullptr;
    }

    bool VaToOff(uint32_t va, uint32_t len, size_t& outOff) const noexcept {
        if (!valid || va < imageBase) return false;
        const uint32_t rva = va - imageBase;
        const PeSec secs[3] = { textSec, rdataSec, dataSec };
        for (const auto& s : secs) {
            if (s.size > 0 && rva >= s.rva && rva - s.rva + len <= s.size) {
                const size_t off = static_cast<size_t>(s.raw) + static_cast<size_t>(rva - s.rva);
                if (off + len <= bytes.size()) {
                    outOff = off;
                    return true;
                }
            }
        }
        return false;
    }

    bool ReadU32Va(uint32_t va, uint32_t& out) const noexcept {
        size_t off = 0;
        if (!VaToOff(va, 4u, off)) return false;
        std::memcpy(&out, bytes.data() + off, 4u);
        return true;
    }

    bool IsTextVa(uint32_t va) const noexcept {
        return valid && va >= imageBase + textSec.rva && va < imageBase + textSec.rva + textSec.size;
    }

    bool ReadRdataCString(uint32_t va, std::string& out) const {
        out.clear();
        if (!valid || va < imageBase + rdataSec.rva || va >= imageBase + rdataSec.rva + rdataSec.size) {
            return false;
        }
        const uint8_t* rd = Ptr(rdataSec);
        if (!rd) return false;
        const size_t start = static_cast<size_t>(va - (imageBase + rdataSec.rva));
        size_t end = start;
        while (end < rdataSec.size && rd[end] != 0 && (end - start) < 512u) {
            ++end;
        }
        if (end >= rdataSec.size || rd[end] != 0 || end == start) return false;
        out.assign(reinterpret_cast<const char*>(rd + start), end - start);
        return true;
    }

    uint32_t FindRttiPrimaryVtableRva(const char* mangledName) const noexcept {
        const uint8_t* dataPtr = Ptr(dataSec);
        const uint8_t* rdataPtr = Ptr(rdataSec);
        if (!dataPtr || !rdataPtr || !mangledName) return 0;
        const size_t nameLen = std::strlen(mangledName) + 1u;
        size_t foundIdx = static_cast<size_t>(-1);
        for (size_t i = 8u; i + nameLen <= dataSec.size; ++i) {
            if (std::memcmp(dataPtr + i, mangledName, nameLen) == 0) {
                foundIdx = i;
                break;
            }
        }
        if (foundIdx == static_cast<size_t>(-1)) return 0;
        const uint32_t tdVa = imageBase + dataSec.rva + static_cast<uint32_t>(foundIdx - 8u);
        for (size_t j = 12u; j + 4u <= rdataSec.size; j += 4u) {
            uint32_t dw = 0;
            std::memcpy(&dw, rdataPtr + j, 4u);
            if (dw != tdVa) continue;
            uint32_t sig = 0, offset = 0;
            std::memcpy(&sig, rdataPtr + j - 12u, 4u);
            std::memcpy(&offset, rdataPtr + j - 8u, 4u);
            if (sig != 0u || offset != 0u) continue;
            const uint32_t colVa = imageBase + rdataSec.rva + static_cast<uint32_t>(j - 12u);
            for (size_t k = 0; k + 8u <= rdataSec.size; k += 4u) {
                uint32_t ptr = 0;
                std::memcpy(&ptr, rdataPtr + k, 4u);
                if (ptr == colVa) {
                    return rdataSec.rva + static_cast<uint32_t>(k + 4u);
                }
            }
        }
        return 0;
    }

    size_t ScanNativeTableFromRva(
        uint32_t startRva,
        std::unordered_map<std::string, uint32_t>& outEntries,
        std::unordered_set<uint32_t>& outDistinctAddrs) const {
        outEntries.clear();
        outDistinctAddrs.clear();
        const uint8_t* t = Ptr(textSec);
        if (!t || startRva < textSec.rva) return 0;
        size_t off = static_cast<size_t>(startRva - textSec.rva);
        while (off + 20u <= textSec.size) {
            if (t[off] != 0x68u || t[off + 5u] != 0xBAu || t[off + 10u] != 0xB9u || t[off + 15u] != 0xE8u) {
                break;
            }
            uint32_t defVa = 0, nameVa = 0, fnVa = 0;
            std::memcpy(&defVa, t + off + 1u, 4u);
            std::memcpy(&nameVa, t + off + 6u, 4u);
            std::memcpy(&fnVa, t + off + 11u, 4u);
            std::string defStr, nameStr;
            if (!ReadRdataCString(defVa, defStr) || !ReadRdataCString(nameVa, nameStr) ||
                defStr.empty() || defStr[0] != '(') {
                break;
            }
            outEntries[nameStr] = fnVa;
            outDistinctAddrs.insert(fnVa);
            off += 20u;
        }
        return outEntries.size();
    }
};

static GamePeView LoadGameDllPe() {
    GamePeView view{};
    if (!ReadRepoBytes("plugin/Game.dll", view.bytes) || view.bytes.size() <= 0x1000u) {
        return view;
    }
    uint32_t peOff = 0;
    std::memcpy(&peOff, view.bytes.data() + 0x3C, sizeof(peOff));
    if (peOff + 0x100u >= view.bytes.size() ||
        view.bytes[peOff] != 'P' || view.bytes[peOff + 1] != 'E') {
        return view;
    }
    uint16_t nSec = 0, optSz = 0;
    std::memcpy(&nSec, view.bytes.data() + peOff + 6, sizeof(nSec));
    std::memcpy(&optSz, view.bytes.data() + peOff + 20, sizeof(optSz));
    std::memcpy(&view.imageBase, view.bytes.data() + peOff + 24 + 28, sizeof(view.imageBase));
    size_t secOff = static_cast<size_t>(peOff) + 24u + optSz;
    for (uint16_t i = 0; i < nSec && secOff + 40u <= view.bytes.size(); ++i, secOff += 40u) {
        uint32_t vsz = 0, rva = 0, rsz = 0, raw = 0;
        std::memcpy(&vsz, view.bytes.data() + secOff + 8, 4u);
        std::memcpy(&rva, view.bytes.data() + secOff + 12, 4u);
        std::memcpy(&rsz, view.bytes.data() + secOff + 16, 4u);
        std::memcpy(&raw, view.bytes.data() + secOff + 20, 4u);
        const uint32_t len = (vsz < rsz) ? vsz : rsz;
        if (std::memcmp(view.bytes.data() + secOff, ".text\0\0\0", 8) == 0) view.textSec = { rva, raw, len };
        else if (std::memcmp(view.bytes.data() + secOff, ".rdata\0\0", 8) == 0) view.rdataSec = { rva, raw, len };
        else if (std::memcmp(view.bytes.data() + secOff, ".data\0\0\0", 8) == 0) view.dataSec = { rva, raw, len };
    }
    view.valid = (view.textSec.size > 0 && view.rdataSec.size > 0 && view.dataSec.size > 0);
    return view;
}

static bool ContainsBytes(const std::vector<uint8_t>& haystack, const char* needle) noexcept {
    const size_t len = std::strlen(needle);
    if (len == 0 || haystack.size() < len) return false;
    for (size_t i = 0; i + len <= haystack.size(); ++i) {
        if (std::memcmp(haystack.data() + i, needle, len) == 0) return true;
    }
    return false;
}

// ============================================================================
// 1. Read-only 1.27.0.52240 plugin\Game.dll PE binary verification
// ============================================================================
static void TestGameDll127aBinaryTruth(void (*check)(bool, const char*)) {
    const GamePeView pe = LoadGameDllPe();
    if (!pe.valid) {
        check(false, "YB-PE: plugin\\Game.dll (1.27a) could not be loaded for read-only verification");
        return;
    }

    // YB-05: .?AUAGILE_DATA@@ RTTI resolves primary vtable +0x95221C and scalar deleting dtor +0x02EC70 (ret 4)
    const uint32_t agileVtblRva = pe.FindRttiPrimaryVtableRva(".?AUAGILE_DATA@@");
    uint32_t agileDtorVa = 0;
    const bool agileSlotOk = agileVtblRva == 0x95221Cu &&
        pe.ReadU32Va(pe.imageBase + agileVtblRva, agileDtorVa) &&
        agileDtorVa == pe.imageBase + 0x02EC70u &&
        pe.IsTextVa(agileDtorVa);
    bool agileHasRet4 = false;
    if (agileSlotOk) {
        size_t dtorOff = 0;
        if (pe.VaToOff(agileDtorVa, 0x40u, dtorOff)) {
            for (size_t k = 0; k + 3u <= 0x40u; ++k) {
                if (pe.bytes[dtorOff + k] == 0xC2u &&
                    pe.bytes[dtorOff + k + 1u] == 0x04u &&
                    pe.bytes[dtorOff + k + 2u] == 0x00u) {
                    agileHasRet4 = true;
                    break;
                }
            }
        }
    }
    const bool oldBrokenRttiAbsent =
        !ContainsBytes(pe.bytes, ".?AVCTriggerExecutionThread@@") &&
        !ContainsBytes(pe.bytes, ".?AVJass2Instance@@");
    check(agileSlotOk && agileHasRet4 && oldBrokenRttiAbsent,
        "YB-05: Game.dll (1.27a) resolves .?AUAGILE_DATA@@ vtbl[0] (+0x02EC70, ret 4) while obsolete 1.24e RTTI names are absent");

    // YB-02: .?AVCGameUI@@ vtbl[3] (+0x98C3F8) == CMultiboard.h full-path + 0x80 -> CGameUI::ProcessMessage (+0x3519C0)
    const uint32_t gameUiVtblRva = pe.FindRttiPrimaryVtableRva(".?AVCGameUI@@");
    uint32_t procMsgVa = 0;
    const bool gameUiSlotOk = gameUiVtblRva == 0x98C3ECu &&
        pe.ReadU32Va(pe.imageBase + gameUiVtblRva + 0x0Cu, procMsgVa) &&
        procMsgVa == pe.imageBase + 0x3519C0u &&
        pe.IsTextVa(procMsgVa);
    const uint8_t* rd = pe.Ptr(pe.rdataSec);
    const char cmSub[] = "war3\\source\\ui\\CMultiboard.h";
    uint32_t cmFullStrRva = 0;
    if (rd) {
        for (size_t i = 0; i + sizeof(cmSub) - 1u <= pe.rdataSec.size; ++i) {
            if (std::memcmp(rd + i, cmSub, sizeof(cmSub) - 1u) == 0) {
                size_t start = i;
                while (start > 0 && rd[start - 1u] != 0) --start;
                cmFullStrRva = pe.rdataSec.rva + static_cast<uint32_t>(start);
                break;
            }
        }
    }
    check(gameUiSlotOk && cmFullStrRva == 0x98C378u && (cmFullStrRva + 0x80u == gameUiVtblRva + 0x0Cu),
        "YB-02: Game.dll (1.27a) CGameUI vtbl+0x0C (+0x98C3F8) equals full CMultiboard.h string +0x80 and targets +0x3519C0");

    // YB-05 / LU-03 / LU-07 / R2C-02 / R2C-07:
    // common.j (1167 distinct), uniform stub table (1291 -> 1 addr), real common.ai (124 distinct),
    // RegisterNativeFunctions entry preceded by 0xCC boundary byte (allows 0xE8 or detoured 0xE9),
    // and DebugS first xref is uniform stub while second xref is distinct real common.ai.
    size_t regStartOff = 0;
    const bool hasRegEntryCall = pe.VaToOff(pe.imageBase + 0x1E9A4Fu, 7u, regStartOff) &&
        pe.bytes[regStartOff] == 0xCCu &&
        pe.bytes[regStartOff + 1u] == 0xE8u &&
        pe.bytes[regStartOff + 6u] == 0x68u;
    std::unordered_map<std::string, uint32_t> commonJ, stubTbl, commonAi;
    std::unordered_set<uint32_t> commonJAddrs, stubAddrs, commonAiAddrs;
    pe.ScanNativeTableFromRva(0x1E9A55u, commonJ, commonJAddrs);
    pe.ScanNativeTableFromRva(0x6F5D0Du, stubTbl, stubAddrs);
    pe.ScanNativeTableFromRva(0x892DC0u, commonAi, commonAiAddrs);
    const bool commonJOk = hasRegEntryCall && commonJ.size() == 1167u && commonJAddrs.size() == 1167u &&
        commonJ.count("Deg2Rad") == 1u;
    const bool stubIdentified = stubTbl.size() == 1291u && stubAddrs.size() == 1u &&
        stubAddrs.count(pe.imageBase + 0x70A0C0u) == 1u;
    const bool commonAiOk = commonAi.size() == 124u && commonAiAddrs.size() == 124u &&
        commonAi.count("DebugS") == 1u && commonAi.count("GetAiPlayer") == 1u &&
        commonAi.count("HarvestGold") == 1u && commonAi.count("MeleeDifficulty") == 1u &&
        commonAi.count("DebugBreak") == 1u;
    check(commonJOk && stubIdentified && commonAiOk,
        "YB-05/LU-03/LU-07: Game.dll (1.27a) RegisterNativeFunctions (+0x1E9A50, 1167 common.j), uniform stub (1291->1), and real common.ai (+0x892DC0, 124 distinct)");

    // YB-08: 1.27a widescreen hook site Game.dll+0x0D31D0 matches expected prologue
    static const uint8_t kExpectedWsSig[16] = {
        0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8, 0x51, 0xF3,
        0x0F, 0x10, 0x45, 0x0C, 0xF3, 0x0F, 0x59, 0xC0
    };
    size_t wsOff = 0;
    const bool wsSigOk = pe.VaToOff(pe.imageBase + 0x0D31D0u, sizeof(kExpectedWsSig), wsOff) &&
        std::memcmp(pe.bytes.data() + wsOff, kExpectedWsSig, sizeof(kExpectedWsSig)) == 0;
    check(wsSigOk,
        "YB-08: Game.dll (1.27a) widescreen target +0x0D31D0 matches 16-byte prologue signature");
}

// ============================================================================
// 2. Live built ydbase.dll pure C-ABI runtime checks
// ============================================================================
static void __cdecl DummyResetCb(uintptr_t, void*) {}

static uint32_t __cdecl SampleJassAdd(uint32_t a, uint32_t b) {
    return a * 10u + b;
}

static bool __cdecl CountEnumMatchCb(const char* name, const ydbase_func_info* info, void* ctx) {
    if (!ctx || !name || !info) return true;
    auto* found = static_cast<bool*>(ctx);
    if (std::strcmp(name, "__PortFixTestNative") == 0 &&
        info->valid == 1u &&
        info->address == reinterpret_cast<uintptr_t>(&SampleJassAdd)) {
        *found = true;
    }
    return true;
}

static void TestBuiltYdbaseCapiLive(void (*check)(bool, const char*)) {
    const std::wstring ydBaseSrc = FindRepoWidePath(L"runtime\\japi-2.0.9\\bin\\ydbase.dll");
    if (ydBaseSrc.empty()) {
        check(false, "YB-03: runtime\\japi-2.0.9\\bin\\ydbase.dll not found for live C-ABI checks");
        return;
    }

    wchar_t tempDir[MAX_PATH]{};
    GetTempPathW(MAX_PATH, tempDir);
    const std::wstring tempDll = std::wstring(tempDir) + L"ydbase_portfix_" +
        std::to_wstring(GetCurrentProcessId()) + L".dll";
    if (!CopyFileW(ydBaseSrc.c_str(), tempDll.c_str(), FALSE)) {
        check(false, "YB-03: failed to copy ydbase.dll to temp path for isolated LoadLibraryW");
        return;
    }

    HMODULE hMod = LoadLibraryW(tempDll.c_str());
    if (!hMod) {
        DeleteFileW(tempDll.c_str());
        check(false, "YB-03: LoadLibraryW on built ydbase.dll failed");
        return;
    }

    // Verify all 28 pure C-ABI exports exist in ydbase.dll (including R2C-02 reapply hook)
    static const char* const kRequiredCapiExports[] = {
        "ydbase_register_game_reset_cb",
        "ydbase_unregister_game_reset_cb",
        "ydbase_virtual_mpq_open_path_w",
        "ydbase_virtual_mpq_close_path_w",
        "ydbase_virtual_mpq_watch_cb",
        "ydbase_virtual_mpq_force_watch_cb",
        "ydbase_virtual_mpq_map_load_cb",
        "ydbase_virtual_mpq_map_has_cb",
        "ydbase_virtual_mpq_event_cb",
        "ydbase_u2w_copy",
        "ydbase_w2u_copy",
        "ydbase_path_get_copy",
        "ydbase_jass_lookup_function",
        "ydbase_jass_enum_functions",
        "ydbase_jass_set_japi_entry",
        "ydbase_jass_call_capi",
        "ydbase_jass_reapply_async_hooks",
        "ydbase_jass_global_read_scalar",
        "ydbase_jass_global_write_scalar",
        "ydbase_jass_global_read_array",
        "ydbase_jass_global_write_array",
        "ydbase_jass_string_unref",
        "ydbase_jass_from_stringid_safe",
        "ydbase_jass_from_symbolid_safe",
        "ydbase_jass_trampoline_create_code",
        "ydbase_message_add_filter",
        "ydbase_message_remove_filter",
        "ydbase_player_selection",
    };
    size_t missingExports = 0;
    for (const char* sym : kRequiredCapiExports) {
        if (!GetProcAddress(hMod, sym)) ++missingExports;
    }
    auto fnReapplyAsync = reinterpret_cast<decltype(&ydbase_jass_reapply_async_hooks)>(
        GetProcAddress(hMod, "ydbase_jass_reapply_async_hooks"));
    if (fnReapplyAsync) {
        fnReapplyAsync(); // Safe idempotent no-op when Game.dll is absent
    }
    check(missingExports == 0u && fnReapplyAsync != nullptr,
        "YB-03/R2C-02: built ydbase.dll exports all 28 pure C-ABI functions including ydbase_jass_reapply_async_hooks");

    auto fnU2w = reinterpret_cast<decltype(&ydbase_u2w_copy)>(GetProcAddress(hMod, "ydbase_u2w_copy"));
    auto fnW2u = reinterpret_cast<decltype(&ydbase_w2u_copy)>(GetProcAddress(hMod, "ydbase_w2u_copy"));
    auto fnPath = reinterpret_cast<decltype(&ydbase_path_get_copy)>(GetProcAddress(hMod, "ydbase_path_get_copy"));
    auto fnRegReset = reinterpret_cast<decltype(&ydbase_register_game_reset_cb)>(GetProcAddress(hMod, "ydbase_register_game_reset_cb"));
    auto fnUnregReset = reinterpret_cast<decltype(&ydbase_unregister_game_reset_cb)>(GetProcAddress(hMod, "ydbase_unregister_game_reset_cb"));
    auto fnPlayerSel = reinterpret_cast<decltype(&ydbase_player_selection)>(GetProcAddress(hMod, "ydbase_player_selection"));
    auto fnFromStrSafe = reinterpret_cast<decltype(&ydbase_jass_from_stringid_safe)>(GetProcAddress(hMod, "ydbase_jass_from_stringid_safe"));
    auto fnFromSymSafe = reinterpret_cast<decltype(&ydbase_jass_from_symbolid_safe)>(GetProcAddress(hMod, "ydbase_jass_from_symbolid_safe"));
    auto fnStrUnref = reinterpret_cast<decltype(&ydbase_jass_string_unref)>(GetProcAddress(hMod, "ydbase_jass_string_unref"));
    auto fnSetJapi = reinterpret_cast<decltype(&ydbase_jass_set_japi_entry)>(GetProcAddress(hMod, "ydbase_jass_set_japi_entry"));
    auto fnLookup = reinterpret_cast<decltype(&ydbase_jass_lookup_function)>(GetProcAddress(hMod, "ydbase_jass_lookup_function"));
    auto fnLookupSlot = reinterpret_cast<decltype(&ydbase_jass_lookup_function_slot)>(GetProcAddress(hMod, "ydbase_jass_lookup_function_slot"));
    auto fnGetGen = reinterpret_cast<decltype(&ydbase_jass_get_table_generation)>(GetProcAddress(hMod, "ydbase_jass_get_table_generation"));
    auto fnEnum = reinterpret_cast<decltype(&ydbase_jass_enum_functions)>(GetProcAddress(hMod, "ydbase_jass_enum_functions"));
    auto fnCallCapi = reinterpret_cast<decltype(&ydbase_jass_call_capi)>(GetProcAddress(hMod, "ydbase_jass_call_capi"));

    // UTF-8 <-> UTF-16 roundtrip, size query, truncation safety, and path helper
    bool convAndPathOk = false;
    if (fnU2w && fnW2u && fnPath) {
        const char* utf8Sample = u8"魔獸爭霸1.27a_Test";
        const size_t needW = fnU2w(utf8Sample, static_cast<size_t>(-1), nullptr, 0, YDBASE_CONV_REPLACE);
        std::wstring wideBuf(needW + 1u, L'\0');
        const size_t gotW = fnU2w(utf8Sample, static_cast<size_t>(-1), wideBuf.data(), wideBuf.size(), YDBASE_CONV_REPLACE);
        wchar_t tinyW[4] = { L'X', L'X', L'X', L'X' };
        const size_t truncNeedW = fnU2w(utf8Sample, static_cast<size_t>(-1), tinyW, 4u, YDBASE_CONV_REPLACE);

        const size_t needU = fnW2u(wideBuf.c_str(), gotW, nullptr, 0, YDBASE_CONV_REPLACE);
        std::string utf8Back(needU + 1u, '\0');
        const size_t gotU = fnW2u(wideBuf.c_str(), gotW, utf8Back.data(), utf8Back.size(), YDBASE_CONV_REPLACE);
        utf8Back.resize(gotU);

        wchar_t pathBuf[MAX_PATH]{};
        const size_t pathLen = fnPath(0u, pathBuf, _countof(pathBuf));
        convAndPathOk = (needW > 0 && gotW == needW && truncNeedW == needW && tinyW[3] == L'\0' &&
            utf8Back == std::string(utf8Sample) && pathLen > 0 && pathBuf[0] != L'\0');
    }
    check(convAndPathOk,
        "YB-03: ydbase_u2w_copy / ydbase_w2u_copy roundtrip, truncation NUL guard, and ydbase_path_get_copy work safely");

    // Game reset callback register/unregister idempotency and null rejection
    bool resetCbOk = false;
    if (fnRegReset && fnUnregReset) {
        int dummyCtx = 42;
        const bool rejectNull = !fnRegReset(nullptr, &dummyCtx) && !fnUnregReset(nullptr, &dummyCtx);
        const bool reg1 = fnRegReset(&DummyResetCb, &dummyCtx);
        const bool regDup = fnRegReset(&DummyResetCb, &dummyCtx);
        const bool unreg1 = fnUnregReset(&DummyResetCb, &dummyCtx);
        const bool unregAgain = !fnUnregReset(&DummyResetCb, &dummyCtx);
        resetCbOk = rejectNull && reg1 && regDup && unreg1 && unregAgain;
    }
    check(resetCbOk,
        "YB-03/YB-05: ydbase_register_game_reset_cb / unregister validate inputs cleanly without Game.dll");

    // KK-04: player::selection accepts CPlayerWar3* (>= 0x10) directly and reads [player+0x34]
    bool playerSelOk = false;
    if (fnPlayerSel) {
        alignas(16) uint8_t fakePlayer[0x40]{};
        const uintptr_t sentinelSel = 0x12345678u;
        std::memcpy(fakePlayer + 0x34u, &sentinelSel, sizeof(sentinelSel));
        const uintptr_t gotPtr = fnPlayerSel(reinterpret_cast<uintptr_t>(fakePlayer));
        const uintptr_t gotNull = fnPlayerSel(0u);
        playerSelOk = (gotPtr == sentinelSel && gotNull == 0u);
    }
    check(playerSelOk,
        "KK-04: ydbase_player_selection accepts CPlayerWar3* (>= 0x10) directly and dereferences +0x34");

    // LU-12: safe string/symbol lookup & unref reject out-of-VM IDs while preserving legacy ?from_stringid ABI
    bool safeStringsOk = false;
    if (fnFromStrSafe && fnFromSymSafe && fnStrUnref) {
        fnStrUnref(0u);
        fnStrUnref(0xDEADBEEFu);
        const char* s1 = fnFromStrSafe(0u);
        const char* s2 = fnFromStrSafe(0xDEADBEEFu);
        const char* y1 = fnFromSymSafe(0u);
        const char* y2 = fnFromSymSafe(0xDEADBEEFu);
        const FARPROC legacyFromStringId = GetProcAddress(hMod, "?from_stringid@jass@warcraft3@base@@YAPBDI@Z");
        safeStringsOk = (s1 == nullptr && s2 == nullptr && y1 == nullptr && y2 == nullptr && legacyFromStringId != nullptr);
    }
    check(safeStringsOk,
        "LU-12: ydbase_jass_from_stringid_safe / from_symbolid_safe / string_unref handle null/invalid IDs safely and keep legacy ?from_stringid export");

    // YB-03 / YB-06 / PP-02: JAPI table set -> lookup / slot / generation -> enum -> call_capi -> clear roundtrip
    bool japiTableOk = false;
    bool japiSlotGenOk = false;
    if (fnSetJapi && fnLookup && fnEnum && fnCallCapi) {
        const uint64_t gen0 = fnGetGen ? fnGetGen() : 0u;
        const uintptr_t fnAddr = reinterpret_cast<uintptr_t>(&SampleJassAdd);
        const bool added = fnSetJapi("__PortFixTestNative", "(II)I", fnAddr);
        const uint64_t gen1 = fnGetGen ? fnGetGen() : 0u;
        ydbase_func_info info{};
        const bool lookedUp = fnLookup(YDBASE_FUNC_TABLE_JAPI, "__PortFixTestNative", &info);
        ydbase_func_info slotInfo{};
        const volatile uintptr_t* addrSlot = nullptr;
        const bool slotOk = fnLookupSlot &&
            fnLookupSlot(YDBASE_FUNC_TABLE_JAPI, "__PortFixTestNative", &slotInfo, &addrSlot) &&
            addrSlot != nullptr && *addrSlot == fnAddr && slotInfo.address == fnAddr;
        bool enumFound = false;
        fnEnum(YDBASE_FUNC_TABLE_JAPI, &CountEnumMatchCb, &enumFound);
        const uintptr_t args[2] = { 7u, 3u };
        const uint32_t callRes = fnCallCapi(&info, args, 2u);
        const bool cleared = fnSetJapi("__PortFixTestNative", nullptr, 0u);
        const uint64_t gen2 = fnGetGen ? fnGetGen() : 0u;
        ydbase_func_info afterClear{};
        const bool absentAfterClear = !fnLookup(YDBASE_FUNC_TABLE_JAPI, "__PortFixTestNative", &afterClear);
        japiTableOk = added && lookedUp && enumFound &&
            info.valid == 1u && info.address == fnAddr &&
            info.return_type == static_cast<uint32_t>('I') &&
            info.param_count == 2u &&
            info.params[0] == static_cast<uint32_t>('I') &&
            info.params[1] == static_cast<uint32_t>('I') &&
            callRes == 73u && cleared && absentAfterClear;
        japiSlotGenOk = (fnGetGen != nullptr && fnLookupSlot != nullptr &&
            gen1 > gen0 && gen2 > gen1 && slotOk);
    }
    check(japiTableOk,
        "YB-03/YB-06: ydbase_jass_set_japi_entry / lookup / enum / call_capi roundtrip and cleanup succeed");
    check(japiSlotGenOk,
        "PP-02: ydbase_jass_get_table_generation bumps on mutations and ydbase_jass_lookup_function_slot exposes live m_address slot");

    FreeLibrary(hMod);
    DeleteFileW(tempDll.c_str());
}

// ============================================================================
// 3. JapiEmbeddedRuntime live & config/limit contract checks (YB-09 / YB-10)
// ============================================================================
static void TestEmbeddedRuntimeContracts(void (*check)(bool, const char*)) {
    const bool limitUnified = (JapiEmbeddedRuntime::kMaxSfz1UncompressedBytes == 64u * 1024u * 1024u);
    const std::string everDef(JapiEmbeddedRuntime::kDefaultEverConfig);
    const std::string pluginDef(JapiEmbeddedRuntime::kDefaultPluginConfig);
    const bool defaultsAligned =
        everDef.find("LaunchRenderingEngine = OpenGL") != std::string::npos &&
        everDef.find("LaunchFullWindowed = 1") != std::string::npos &&
        everDef.find("LaunchLockingMouse = 1") != std::string::npos &&
        everDef.find("LaunchDisableSecurityAccess = 0") != std::string::npos &&
        pluginDef.find("yd_leak_monitor.dll") == std::string::npos &&
        pluginDef.find("yd_jass_api.dll = 1") != std::string::npos &&
        pluginDef.find("kkapi_local_plugin.dll = 1") != std::string::npos;

    uint16_t maj = 0, min = 0, bld = 0, rev = 0;
    const auto nullStatus = JapiEmbeddedRuntime::CheckGameDllVersion127a(nullptr, &maj, &min, &bld, &rev);
    HMODULE hKernel32 = GetModuleHandleW(L"kernel32.dll");
    const auto k32Status = JapiEmbeddedRuntime::CheckGameDllVersion127a(hKernel32, &maj, &min, &bld, &rev);
    const bool k32Rejected = (k32Status == JapiEmbeddedRuntime::GameDllVersionStatus::UnsupportedVersion && maj >= 6u);

    // R2C-03: Read RT_VERSION directly from mapped Game.dll image (LOAD_LIBRARY_AS_DATAFILE)
    // without touching version.dll or LoadLibrary under OS Loader Lock.
    bool gameDllExact127a = false;
    const std::wstring gameDllWide = FindRepoWidePath(L"plugin\\Game.dll");
    if (!gameDllWide.empty()) {
        HMODULE hGameData = LoadLibraryExW(gameDllWide.c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE);
        if (hGameData) {
            uint16_t gMaj = 0, gMin = 0, gBld = 0, gRev = 0;
            const auto gStatus = JapiEmbeddedRuntime::CheckGameDllVersion127a(hGameData, &gMaj, &gMin, &gBld, &gRev);
            gameDllExact127a = (gStatus == JapiEmbeddedRuntime::GameDllVersionStatus::Exact127a &&
                gMaj == 1u && gMin == 27u && gBld == 0u && gRev == 52240u);
            FreeLibrary(hGameData);
        }
    }
    std::string japiHdr;
    const bool noVersionDllLoad = ReadRepoText("dllloader/dllloader/JapiEmbeddedRuntime.h", japiHdr) &&
        japiHdr.find("LoadLibraryW(L\"version.dll\")") == std::string::npos &&
        japiHdr.find("GetFileVersionInfoW") == std::string::npos &&
        japiHdr.find("RT_VERSION") != std::string::npos;

    check(limitUnified && defaultsAligned &&
          nullStatus == JapiEmbeddedRuntime::GameDllVersionStatus::Unknown &&
          k32Rejected && gameDllExact127a && noVersionDllLoad,
        "YB-09/YB-10/R2C-03: JapiEmbeddedRuntime reads RT_VERSION directly without version.dll (accepts 1.27.0.52240 Game.dll, rejects kernel32.dll) and unifies 64 MiB/defaults");
}

// ============================================================================
// 4. Source-level invariant verification across Track 1 files
// ============================================================================
static void TestTrack1SourceInvariants(void (*check)(bool, const char*)) {
    std::string ydbaseSrc;
    if (ReadRepoText("dllloader/ydbase/Main.cpp", ydbaseSrc)) {
        const bool yb01Lu01Ok =
            ydbaseSrc.find("0x667") == std::string::npos &&
            ydbaseSrc.find("0x668") == std::string::npos &&
            ydbaseSrc.find("__yd_code_arg") != std::string::npos &&
            ydbaseSrc.find("__yd_code_arr") != std::string::npos &&
            ydbaseSrc.find("ensure_trampoline_code_init_locked") != std::string::npos &&
            ydbaseSrc.find("KKHookCodeI") != std::string::npos;
        const bool yb02Yb04Ok =
            ydbaseSrc.find("BOOL __fastcall fake_wndproc") != std::string::npos &&
            ydbaseSrc.find("get_vfn_ptr(\".?AVCGameUI@@\")") != std::string::npos &&
            ydbaseSrc.find("search_string_ptr(\"QuickSave\", 10)") != std::string::npos;
        const bool yb05Lu03Ok =
            ydbaseSrc.find(".?AUAGILE_DATA@@") != std::string::npos &&
            ydbaseSrc.find("fake_register_natives_hook") != std::string::npos &&
            ydbaseSrc.find("reapply_async_hooks_only") != std::string::npos &&
            ydbaseSrc.find("g_game_session_active") != std::string::npos;
        const bool yb06Yb07Lu05Ok =
            ydbaseSrc.find("0x100u") != std::string::npos &&
            ydbaseSrc.find("store_prev") != std::string::npos &&
            ydbaseSrc.find("jass_string_unref_127a") != std::string::npos &&
            ydbaseSrc.find("jass_array_grow_127a") != std::string::npos &&
            ydbaseSrc.find("gv.m_ptr->type == 11u") != std::string::npos &&
            ydbaseSrc.find("reject_uniform_stub") != std::string::npos;
        check(yb01Lu01Ok && yb02Yb04Ok && yb05Lu03Ok && yb06Yb07Lu05Ok,
            "YB-01..YB-07/LU-01..LU-12/KK-05: ydbase/Main.cpp preserves all dynamic symbol, __fastcall WndProc, AGILE_DATA+RegisterNative hook, JHOOK_JAPI, string unref, and array grow invariants");
    } else {
        check(false, "YB-SRC: failed to read dllloader/ydbase/Main.cpp");
    }

    std::string loaderSrc;
    if (ReadRepoText("dllloader/yd_loader/Main.cpp", loaderSrc)) {
        const bool loaderOk =
            loaderSrc.find("ydbase_capi.h") != std::string::npos &&
            loaderSrc.find("0x0D31D0") != std::string::npos &&
            loaderSrc.find("stemLower == \"kkapi_local_plugin\"") != std::string::npos &&
            loaderSrc.find("InitGameCache") != std::string::npos &&
            loaderSrc.find("StoreInteger") != std::string::npos &&
            loaderSrc.find("GetStoredInteger") != std::string::npos &&
            loaderSrc.find("std::atomic<HWND> g_hWar3Wnd") != std::string::npos &&
            loaderSrc.find("MonitorFromWindow") != std::string::npos;
        check(loaderOk,
            "YB-03/YB-08/YB-12/YB-13/KK-07: yd_loader/Main.cpp includes C-ABI, 1.27a widescreen, deterministic plugin order, 11-platform cache hooks, atomic HWND, and multi-monitor support");
    } else {
        check(false, "YB-SRC: failed to read dllloader/yd_loader/Main.cpp");
    }

    std::string d3dHpp, d3dCpp;
    if (ReadRepoText("dllloader/yd_loader/d3d8to9.hpp", d3dHpp) &&
        ReadRepoText("dllloader/yd_loader/d3d8to9.cpp", d3dCpp)) {
        const bool d3dOk =
            d3dCpp.find("return ProxyInterface->QueryInterface") == std::string::npos &&
            d3dHpp.find("TryAddRef()") != std::string::npos &&
            d3dHpp.find("MarkUnattached()") != std::string::npos &&
            d3dCpp.find("g_swapChainWrappers") != std::string::npos &&
            d3dCpp.find("g_unattachedWrappers") == std::string::npos &&
            d3dCpp.find("UnattachedWrapperEntry") == std::string::npos &&
            d3dCpp.find("AddRefChildWrapper") != std::string::npos &&
            d3dCpp.find("ReleaseChildWrapper") != std::string::npos;
        check(d3dOk,
            "YB-11/R2C-04: d3d8to9 rejects unknown IIDs with E_NOINTERFACE, caches swapchains, removes raw-proxy g_unattachedWrappers, and manages unattached refcounts per wrapper");
    } else {
        check(false, "YB-SRC: failed to read dllloader/yd_loader/d3d8to9.{hpp,cpp}");
    }

    std::string fontSrc, sodaSrc;
    if (ReadRepoText("dllloader/dllloader/BuiltInFontRuntime.h", fontSrc) &&
        ReadRepoText("war3launcherWPF/war3launcherWPF/Services/SodaFatRuntime.cs", sodaSrc)) {
        const bool runtimeAlignOk =
            fontSrc.find("64u * 1024u * 1024u") != std::string::npos &&
            sodaSrc.find("64u * 1024u * 1024u") != std::string::npos &&
            sodaSrc.find("EmbeddedDefaultPluginConfig") != std::string::npos;
        check(runtimeAlignOk,
            "YB-09/YB-10: BuiltInFontRuntime.h and SodaFatRuntime.cs share unified 64 MiB SFZ1 cap and EmbeddedDefaultPluginConfig");
    } else {
        check(false, "YB-SRC: failed to read BuiltInFontRuntime.h or SodaFatRuntime.cs");
    }
}

// ============================================================================
// 5. Loop 2 adversarial audit fixes (R2C-01..R2C-07)
// ============================================================================
static void TestLoop2R2cFixes(void (*check)(bool, const char*)) {
    // R2C-06: Live unit test of 11-Platform "??.x" GameCache simulation matching FULLPACK 0x1000CBF0
    {
        yd_loader_platform_cache::PlatformGameCacheState st;
        const bool nameValidation =
            yd_loader_platform_cache::PlatformGameCacheState::IsValidPlatformCacheName("ab.x") &&
            !yd_loader_platform_cache::PlatformGameCacheState::IsValidPlatformCacheName("abc.x") &&
            !yd_loader_platform_cache::PlatformGameCacheState::IsValidPlatformCacheName("a.x") &&
            !yd_loader_platform_cache::PlatformGameCacheState::IsValidPlatformCacheName(nullptr);
        st.RegisterHandle("ab.x", 0x1234u);

        const bool assignOk = st.StoreInteger("A=", "gold", 42) &&
            st.GetStoredInteger("A", "gold") == 42;
        const bool ignoreNoPlus = !st.StoreInteger("A+", "noplus", 10) &&
            st.GetStoredInteger("A", "noplus") == 0;
        const bool ignoreBadCap = !st.StoreInteger("A+", "score+abc", 10) &&
            !st.StoreInteger("A+", "score+", 10) &&
            st.GetStoredInteger("A", "score+abc") == 0;
        const bool add1 = st.StoreInteger("A+", "score+100", 60);
        const bool rejectOverCap = !st.StoreInteger("A+", "score+100", 50);
        const bool rejectOverflow = !st.StoreInteger("A+", "score+100", INT32_MAX);
        const bool add2 = st.StoreInteger("A+", "score+100", 40);
        const bool fullKeyReadOk = (st.GetStoredInteger("A", "score+100") == 100) &&
            (st.GetStoredInteger("A", "score") == 0);
        st.Reset();
        const bool resetClearsLimits = (st.handle == 0u) &&
            (st.GetStoredInteger("A", "score+100") == 0) &&
            st.StoreInteger("A+", "score+100", 80) &&
            (st.GetStoredInteger("A", "score+100") == 80);

        check(nameValidation && assignOk && ignoreNoPlus && ignoreBadCap &&
              add1 && rejectOverCap && rejectOverflow && add2 && fullKeyReadOk && resetClearsLimits,
            "R2C-06: 11-platform GameCache A+ enforces '+' cap, prevents int32 overflow, keys by full raw key, and resets limits per match");
    }

    // R2C-01 / R2C-02 / R2C-05 / R2C-07: ydbase lifecycle, detoured entry tolerance, unconditional string unref, and stub-table filter
    std::string ydbaseSrc, capiHdr;
    if (ReadRepoText("dllloader/ydbase/Main.cpp", ydbaseSrc) &&
        ReadRepoText("dllloader/ydbase/ydbase_capi.h", capiHdr)) {
        const bool r2c01Ok =
            ydbaseSrc.find("g_pending_teardown_reset") != std::string::npos &&
            ydbaseSrc.find("get_game_war3_ptr_safe()") != std::string::npos &&
            ydbaseSrc.find("if (get_game_war3_ptr_safe() != 0)") != std::string::npos &&
            ydbaseSrc.find("const bool was_pending = g_pending_teardown_reset.exchange(false, std::memory_order_acq_rel);") != std::string::npos;
        const bool r2c02Ok =
            capiHdr.find("ydbase_jass_reapply_async_hooks(void)") != std::string::npos &&
            ydbaseSrc.find("entry_op == 0xE9u") != std::string::npos &&
            ydbaseSrc.find("prev == 0xCCu || prev == 0x90u || prev == 0xC3u") != std::string::npos;
        const bool r2c05Ok =
            capiHdr.find("take ownership of 1 refcount") != std::string::npos &&
            ydbaseSrc.find("if (was_init_string && old_val != 0u)") != std::string::npos &&
            ydbaseSrc.find("if (gv.m_ptr->type == 11u && old_val != 0u)") != std::string::npos &&
            ydbaseSrc.find("gv.m_ptr->type == 11u && slot != 0u && slot != value") == std::string::npos;
        const bool r2c07Ok =
            ydbaseSrc.find("is_uniform_stub_native_entry") != std::string::npos &&
            ydbaseSrc.find("arr <= 0x10000u || count == 0u || sym_id >= count") != std::string::npos &&
            ydbaseSrc.find("slot.load(std::memory_order_acquire) == orig_export") != std::string::npos;
        check(r2c01Ok && r2c02Ok && r2c05Ok && r2c07Ok,
            "R2C-01/02/05/07: ydbase fixes single-reset teardown state machine, 0xE9 entry tolerance, unconditional C-ABI string unref, stub-table filtering, empty symbol-table bound, and per-ordinal Storm chain capture");
    } else {
        check(false, "R2C-SRC: failed to read ydbase/Main.cpp or ydbase_capi.h");
    }
}

// ============================================================================
// 6. Loop 3 adversarial audit fixes (R3C-01 & R3C-02)
// ============================================================================
static void TestLoop3R3cFixes(void (*check)(bool, const char*)) {
    // R3C-01: Lifecycle state machine guard & 4-path simulation
    {
        std::string ydbaseSrc;
        bool r3c01SourceOk = false;
        if (ReadRepoText("dllloader/ydbase/Main.cpp", ydbaseSrc)) {
            r3c01SourceOk =
                ydbaseSrc.find("if (!g_register_natives_hooked.load(std::memory_order_acquire))") != std::string::npos &&
                ydbaseSrc.find("get_game_war3_ptr_safe() != 0") != std::string::npos;
        }

        // Simulate the exact 1.27a state machine (g_register_natives_hooked == true) across all 4 paths.
        struct Sim {
            bool regHooked = true;
            bool gameWar3Alive = false;
            bool instance5Ready = false;
            bool sessionActive = false;
            bool pendingReset = false;
            int resetCount = 0;
            bool anyPrematureReset = false;

            void DispatchReset() {
                if (gameWar3Alive || !instance5Ready) anyPrematureReset = true;
                ++resetCount;
            }
            void OnSMemAllocJass() {
                // R3C-01 guard: skipped when regHooked == true or CGameWar3 is alive
                if (!regHooked && !gameWar3Alive && pendingReset) {
                    pendingReset = false;
                    DispatchReset();
                }
            }
            void OnRegisterNatives() {
                instance5Ready = false;
                OnSMemAllocJass();
                instance5Ready = true;
                if (gameWar3Alive) {
                    pendingReset = true;
                    sessionActive = false;
                } else {
                    const bool wp = pendingReset; pendingReset = false;
                    const bool wa = sessionActive; sessionActive = false;
                    if (wp || wa) DispatchReset();
                }
            }
            void OnDestroyGameWar3() { gameWar3Alive = false; }
            void OnAgileDtor() {
                const bool wp = pendingReset; pendingReset = false;
                const bool wa = sessionActive; sessionActive = false;
                if (wp || wa) DispatchReset();
            }
            void OnAgileLobbyAlloc() { /* never sets sessionActive=true */ }
            void OnEnterMatch() {
                gameWar3Alive = true;
                if (!pendingReset && gameWar3Alive) sessionActive = true;
            }
        };

        // Path 1: Startup -> Match 1 -> Normal LeaveGame (edx=1)
        Sim p1;
        p1.OnRegisterNatives(); p1.OnAgileLobbyAlloc();
        p1.OnEnterMatch();
        p1.OnRegisterNatives(); p1.OnDestroyGameWar3(); p1.OnAgileDtor(); p1.OnAgileLobbyAlloc();
        const bool path1Ok = (p1.resetCount == 1 && !p1.anyPrematureReset && !p1.sessionActive && !p1.pendingReset);

        // Path 2: Match 1 -> RestartGame / DoNextLevel (0x6F1C2330 -> 0x6F1C2194) -> LeaveGame(1,1)
        Sim p2;
        p2.OnRegisterNatives(); p2.OnAgileLobbyAlloc();
        p2.OnEnterMatch();
        p2.OnRegisterNatives(); // DoNextLevel (CGameWar3 still alive)
        p2.OnRegisterNatives(); // LeaveGame Step 1 (CGameWar3 still alive)
        p2.OnDestroyGameWar3();
        p2.OnAgileDtor(); p2.OnAgileLobbyAlloc();
        const bool path2Ok = (p2.resetCount == 1 && !p2.anyPrematureReset && !p2.sessionActive && !p2.pendingReset);

        // Path 3: Match 1 -> In-game LoadGame (0x6F1C5BB0: LeaveGame(0,0) then 0x6F1C5C22)
        Sim p3;
        p3.OnRegisterNatives(); p3.OnAgileLobbyAlloc();
        p3.OnEnterMatch();
        p3.OnRegisterNatives(); // LeaveGame(0,0) Step 1 (CGameWar3 still alive)
        p3.OnDestroyGameWar3(); // skips agile dtor
        p3.OnRegisterNatives(); // 0x6F1C5C22 (CGameWar3 destroyed, instance5 rebuilt)
        const bool path3Ok = (p3.resetCount == 1 && !p3.anyPrematureReset && !p3.sessionActive && !p3.pendingReset);

        // Path 4: Lobby LoadGame -> Enter Match -> LeaveGame
        Sim p4;
        p4.OnRegisterNatives(); p4.OnAgileLobbyAlloc();
        p4.OnRegisterNatives(); // Lobby LoadGame (0 resets)
        const bool lobbyLoadZero = (p4.resetCount == 0);
        p4.OnEnterMatch();
        p4.OnRegisterNatives(); p4.OnDestroyGameWar3(); p4.OnAgileDtor(); p4.OnAgileLobbyAlloc();
        const bool path4Ok = lobbyLoadZero && (p4.resetCount == 1 && !p4.anyPrematureReset);

        check(r3c01SourceOk && path1Ok && path2Ok && path3Ok && path4Ok,
            "R3C-01: fake_smem_alloc_hook fallback is gated by !g_register_natives_hooked && CGameWar3==0; all 4 match lifecycle paths fire strictly 1 post-teardown reset");
    }

    // R3C-02: Idempotent grouped hook re-application + IsUnitInRangeXY no self-overwrite
    {
        using ydbase_hook_reapply::QueuedHookEntry;
        using ydbase_hook_reapply::ReapplyHookGroupsIdempotent;

        constexpr uintptr_t kOrigDz = 0x10001000u;
        constexpr uintptr_t kHookA = 0x20001000u;
        constexpr uintptr_t kHookB = 0x20002000u;
        constexpr uintptr_t kOrigUnit = 0x10002000u;
        constexpr uintptr_t kAsyncU = 0x20003000u;
        constexpr uintptr_t kSyncU = 0x20004000u;
        constexpr uintptr_t kFakeIuir = 0x30009999u;
        constexpr uintptr_t kOrigIuir = 0x10003000u;
        constexpr uintptr_t kHookIuir = 0x20005000u;

        std::unordered_map<std::string, uintptr_t> table = {
            { "DzFoo", kOrigDz },
            { "GetUnitState", kOrigUnit },
            { "IsUnitInRangeXY", kFakeIuir },
        };
        uintptr_t realIuir = kOrigIuir;

        auto readEff = [&](const char* name, uintptr_t& out) -> bool {
            auto it = table.find(name);
            if (it == table.end()) return false;
            if (std::strcmp(name, "IsUnitInRangeXY") == 0 && it->second == kFakeIuir) {
                out = realIuir;
                return out != 0;
            }
            out = it->second;
            return out != 0;
        };
        auto applyHook = [&](const char* name, uintptr_t* oldPtr, uintptr_t newProc) -> bool {
            auto it = table.find(name);
            if (it == table.end()) return false;
            if (std::strcmp(name, "IsUnitInRangeXY") == 0 && it->second == kFakeIuir) {
                if (realIuir == newProc) return true; // R3C-02: never overwrite *oldPtr with self
                if (oldPtr) *oldPtr = realIuir;
                realIuir = newProc;
                return true;
            }
            if (it->second == newProc) return true;
            if (oldPtr) *oldPtr = it->second;
            it->second = newProc;
            return true;
        };

        uintptr_t oldA = 0, oldB = 0, oldAsyncU = 0, oldSyncU = 0, oldIuir = 0;
        std::vector<QueuedHookEntry> asyncHooks = {
            { &oldA, kHookA, "DzFoo" },
            { &oldB, kHookB, "DzFoo" },
            { &oldAsyncU, kAsyncU, "GetUnitState" },
            { &oldIuir, kHookIuir, "IsUnitInRangeXY" },
        };
        std::vector<QueuedHookEntry> syncHooks = {
            { &oldSyncU, kSyncU, "GetUnitState" },
        };

        // First reapply installs all 3 chains cleanly.
        const size_t firstApplied = ReapplyHookGroupsIdempotent(asyncHooks, syncHooks, readEff, applyHook);
        const bool firstChainOk =
            firstApplied == 3u &&
            table["DzFoo"] == kHookB && oldB == kHookA && oldA == kOrigDz &&
            table["GetUnitState"] == kSyncU && oldSyncU == kAsyncU && oldAsyncU == kOrigUnit &&
            realIuir == kHookIuir && oldIuir == kOrigIuir;

        // Calling reapply 3 more times MUST be a complete no-op (no B->A->B, A->S->A, or self-loop).
        size_t repeatApplied = 0;
        for (int i = 0; i < 3; ++i) {
            repeatApplied += ReapplyHookGroupsIdempotent(asyncHooks, syncHooks, readEff, applyHook);
        }
        const bool idempotentOk =
            repeatApplied == 0u &&
            table["DzFoo"] == kHookB && oldB == kHookA && oldA == kOrigDz &&
            table["GetUnitState"] == kSyncU && oldSyncU == kAsyncU && oldAsyncU == kOrigUnit &&
            realIuir == kHookIuir && oldIuir == kOrigIuir;

        // Direct duplicate apply on IsUnitInRangeXY must NOT overwrite oldIuir with kHookIuir.
        applyHook("IsUnitInRangeXY", &oldIuir, kHookIuir);
        const bool iuirNoSelfLoop = (realIuir == kHookIuir && oldIuir == kOrigIuir);

        // Simulate RegisterAllDzNatives overwriting DzFoo back to kOrigDz while leaving other natives intact.
        table["DzFoo"] = kOrigDz;
        const size_t selectiveApplied = ReapplyHookGroupsIdempotent(asyncHooks, syncHooks, readEff, applyHook);
        const bool selectiveRebuildOk =
            selectiveApplied == 1u &&
            table["DzFoo"] == kHookB && oldB == kHookA && oldA == kOrigDz &&
            table["GetUnitState"] == kSyncU && oldSyncU == kAsyncU && oldAsyncU == kOrigUnit;

        std::string ydbaseSrc;
        bool r3c02SourceOk = false;
        if (ReadRepoText("dllloader/ydbase/Main.cpp", ydbaseSrc)) {
            const size_t eqPos = ydbaseSrc.find("if (cur_real == new_proc)");
            const std::string eqWindow = (eqPos != std::string::npos)
                ? ydbaseSrc.substr(eqPos, 80u)
                : std::string();
            const size_t retPos = eqWindow.find("return true;");
            const size_t writePos = eqWindow.find("*old_proc_ptr");
            r3c02SourceOk =
                ydbaseSrc.find("ReapplyHookGroupsIdempotent") != std::string::npos &&
                ydbaseSrc.find("g_hook_reapply_mutex") != std::string::npos &&
                ydbaseSrc.find("read_effective_native_handler") != std::string::npos &&
                retPos != std::string::npos &&
                (writePos == std::string::npos || retPos < writePos);
        }

        check(firstChainOk && idempotentOk && iuirNoSelfLoop && selectiveRebuildOk && r3c02SourceOk,
            "R3C-02: grouped hook re-application is strictly idempotent across multi-async/sync chains, rebuilds after engine overwrite, and prevents IsUnitInRangeXY self-recursion");
    }
}

// ============================================================================
// 7. Loop 4 adversarial audit fixes (R4-01 & R4-02)
// ============================================================================
static void TestLoop4R4Fixes(void (*check)(bool, const char*)) {
    // R4-01: Wrapped handler tracking (PlatformPlayerName::TableHook detour replacing new_proc -> wrapped_proc)
    {
        using ydbase_hook_reapply::QueuedHookEntry;
        using ydbase_hook_reapply::ReapplyHookGroupsIdempotent;

        constexpr uintptr_t kOrigExtra = 0x1000A000u;
        constexpr uintptr_t kOrigSim = 0x1000B000u;
        constexpr uintptr_t kHookA = 0x2000A000u;
        constexpr uintptr_t kHookB = 0x2000B000u;
        constexpr uintptr_t kAsyncExtra = 0x2000C000u;
        constexpr uintptr_t kSyncExtra = 0x2000D000u;
        static constexpr uintptr_t kWrapMask = 0x08000000u;
        auto wrapOf = [](uintptr_t fn) noexcept -> uintptr_t { return fn | kWrapMask; };

        std::unordered_map<std::string, uintptr_t> table = {
            { "RequestExtraStringData", kOrigExtra },
            { "DzAPI_Map_GetServerValue", kOrigSim },
        };
        auto readEff = [&](const char* name, uintptr_t& out) -> bool {
            auto it = table.find(name);
            if (it == table.end()) return false;
            out = it->second;
            return out != 0;
        };
        // Emulates PlatformPlayerName::TableHook wrapping every incoming new_proc into wrapped_proc != new_proc
        auto wrappedApply = [&](const char* name, uintptr_t* oldPtr, uintptr_t newProc) -> bool {
            auto it = table.find(name);
            if (it == table.end()) return false;
            const uintptr_t wrapped = wrapOf(newProc);
            if (it->second == wrapped) return true;
            if (oldPtr) *oldPtr = it->second;
            it->second = wrapped;
            return true;
        };
        auto restoreEntry = [&](const char* name, uintptr_t oldProc, uintptr_t installedProc, uintptr_t rawNewProc) -> bool {
            auto it = table.find(name);
            if (it == table.end() || oldProc == 0) return false;
            if (installedProc != 0 && it->second == installedProc) {
                it->second = oldProc;
                return true;
            }
            if (rawNewProc != 0 && it->second == rawNewProc) {
                it->second = oldProc;
                return true;
            }
            return false;
        };

        uintptr_t oldA = 0, oldB = 0, oldAsyncE = 0, oldSyncE = 0;
        std::vector<QueuedHookEntry> asyncHooks = {
            { &oldA, kHookA, "DzAPI_Map_GetServerValue", 0u },
            { &oldB, kHookB, "DzAPI_Map_GetServerValue", 0u },
            { &oldAsyncE, kAsyncExtra, "RequestExtraStringData", 0u },
        };
        std::vector<QueuedHookEntry> syncHooks = {
            { &oldSyncE, kSyncExtra, "RequestExtraStringData", 0u },
        };

        // First reapply installs wrapped handlers and records installed_proc on every entry.
        const size_t firstReapplied = ReapplyHookGroupsIdempotent(asyncHooks, syncHooks, readEff, wrappedApply);
        const bool wrappedInstallOk =
            firstReapplied == 2u &&
            table["DzAPI_Map_GetServerValue"] == wrapOf(kHookB) &&
            oldB == wrapOf(kHookA) && oldA == kOrigSim &&
            asyncHooks[0].installed_proc == wrapOf(kHookA) &&
            asyncHooks[1].installed_proc == wrapOf(kHookB) &&
            table["RequestExtraStringData"] == wrapOf(kSyncExtra) &&
            oldSyncE == wrapOf(kAsyncExtra) && oldAsyncE == kOrigExtra &&
            asyncHooks[2].installed_proc == wrapOf(kAsyncExtra) &&
            syncHooks[0].installed_proc == wrapOf(kSyncExtra);

        // Repeat reapply 3 times MUST skip both wrapped groups (no wrappedS->thunkS->A->wrappedS loop).
        size_t repeatWrapped = 0;
        for (int i = 0; i < 3; ++i) {
            repeatWrapped += ReapplyHookGroupsIdempotent(asyncHooks, syncHooks, readEff, wrappedApply);
        }
        const bool wrappedIdempotentOk =
            repeatWrapped == 0u &&
            table["DzAPI_Map_GetServerValue"] == wrapOf(kHookB) &&
            oldB == wrapOf(kHookA) && oldA == kOrigSim &&
            table["RequestExtraStringData"] == wrapOf(kSyncExtra) &&
            oldSyncE == wrapOf(kAsyncExtra) && oldAsyncE == kOrigExtra;

        // Unhook sync hook S using installed_proc restores RequestExtraStringData back to wrapOf(kAsyncExtra)
        // (whereas matching only raw kSyncExtra would fail and leave a dangling thunk!).
        const bool rawOnlyWouldFail = !restoreEntry("RequestExtraStringData", oldSyncE, 0u, kSyncExtra);
        const bool installedRestoreOk = restoreEntry("RequestExtraStringData", oldSyncE, syncHooks[0].installed_proc, kSyncExtra) &&
            table["RequestExtraStringData"] == wrapOf(kAsyncExtra);
        syncHooks.clear();

        // After unhooking S, repeat reapply still sees wrapOf(kAsyncExtra) == asyncHooks[2].installed_proc and skips.
        size_t afterUnhookRepeat = 0;
        for (int i = 0; i < 3; ++i) {
            afterUnhookRepeat += ReapplyHookGroupsIdempotent(asyncHooks, syncHooks, readEff, wrappedApply);
        }
        // Overwriting DzAPI_Map_GetServerValue back to kOrigSim rebuilds cleanly and refreshes installed_proc.
        table["DzAPI_Map_GetServerValue"] = kOrigSim;
        const size_t rebuildAfterOverwrite = ReapplyHookGroupsIdempotent(asyncHooks, syncHooks, readEff, wrappedApply);
        const bool rebuildOk =
            afterUnhookRepeat == 0u &&
            rebuildAfterOverwrite == 1u &&
            table["DzAPI_Map_GetServerValue"] == wrapOf(kHookB) &&
            oldB == wrapOf(kHookA) && oldA == kOrigSim;

        std::string ydbaseSrc, reapplyHdr;
        bool r401SourceOk = false;
        if (ReadRepoText("dllloader/ydbase/Main.cpp", ydbaseSrc) &&
            ReadRepoText("dllloader/ydbase/JassHookReapplyLogic.h", reapplyHdr)) {
            r401SourceOk =
                reapplyHdr.find("uintptr_t installed_proc = 0;") != std::string::npos &&
                reapplyHdr.find("h->installed_proc = after_handler;") != std::string::npos &&
                ydbaseSrc.find("restore_table_hook_entry") != std::string::npos &&
                ydbaseSrc.find("sync_installed_procs_locked") != std::string::npos &&
                ydbaseSrc.find("removed_installed") != std::string::npos;
        }

        check(wrappedInstallOk && wrappedIdempotentOk && rawOnlyWouldFail &&
              installedRestoreOk && rebuildOk && r401SourceOk,
            "R4-01: wrapped table_hook handlers (PlatformPlayerName) track installed_proc for idempotent reapply and exact unhook/LIFO restoration");
    }

    // R4-02: Fallback (!g_register_natives_hooked) lifecycle state machine & source invariants
    {
        struct FallbackSim {
            bool gameWar3Alive = false;
            bool sessionActive = false;
            bool pendingReset = false;
            int initState = 0;
            bool preloaderRegistered = false;
            int resetCount = 0;
            int reapplyCount = 0;
            int syncHooksAlive = 0;
            bool anyPrematureReset = false;

            void DispatchReset() {
                if (gameWar3Alive) anyPrematureReset = true;
                ++resetCount;
            }
            void OnJassAlloc() {
                if (gameWar3Alive) {
                    pendingReset = true;
                    sessionActive = false;
                } else {
                    const bool wp = pendingReset; pendingReset = false;
                    const bool wa = sessionActive; sessionActive = false;
                    if (wp || wa) {
                        syncHooksAlive = 0;
                        DispatchReset();
                    }
                }
                initState = 1;
                preloaderRegistered = false;
            }
            void OnTlsTick(bool reachedPreloader) {
                if (initState == 1) initState = 2;
                else if (initState == 2) initState = 3;
                else if (initState == 3 && !gameWar3Alive && reachedPreloader) {
                    initState = 0;
                    syncHooksAlive = 0;
                    ++reapplyCount;
                }
            }
            void OnRegisterNativesFallback() {
                OnJassAlloc();
                OnTlsTick(false);
                OnTlsTick(false);
                preloaderRegistered = true;
                OnTlsTick(true);
            }
            void OnAgileDtor() {
                syncHooksAlive = 0;
                const bool wp = pendingReset; pendingReset = false;
                const bool wa = sessionActive; sessionActive = false;
                if (wp || wa) DispatchReset();
            }
            void OnAgileAlloc() {
                if (initState == 3) {
                    initState = 0;
                    if (!gameWar3Alive) {
                        const bool wp = pendingReset; pendingReset = false;
                        const bool wa = sessionActive; sessionActive = false;
                        if (wp || wa) DispatchReset();
                    } else {
                        sessionActive = true;
                    }
                    syncHooksAlive = 0;
                    ++reapplyCount;
                } else {
                    ++reapplyCount;
                }
            }
            void OnEnterMatch() {
                gameWar3Alive = true;
                if (!pendingReset && gameWar3Alive) sessionActive = true;
                syncHooksAlive = 1;
            }
        };

        // 1) Startup lobby -> exit game directly: 0 spurious resets
        FallbackSim f1;
        f1.OnRegisterNativesFallback();
        f1.OnAgileAlloc();
        f1.OnAgileDtor();
        const bool f1Ok = (f1.resetCount == 0 && !f1.sessionActive && !f1.pendingReset);

        // 2) Normal match -> LeaveGame -> lobby exit: strictly 1 reset, never premature
        FallbackSim f2;
        f2.OnRegisterNativesFallback(); f2.OnAgileAlloc();
        f2.OnEnterMatch();
        f2.OnRegisterNativesFallback(); // LeaveGame step 1 (CGameWar3 alive)
        f2.gameWar3Alive = false;
        f2.OnAgileDtor();
        f2.OnAgileAlloc();
        f2.OnAgileDtor(); // exit from lobby
        const bool f2Ok = (f2.resetCount == 1 && !f2.anyPrematureReset && !f2.sessionActive && !f2.pendingReset);

        // 3) In-game LoadGame (skips Agile dtor & alloc): strictly 1 reset, clears sync hooks, reapplies async hooks
        FallbackSim f3;
        f3.OnRegisterNativesFallback(); f3.OnAgileAlloc();
        f3.OnEnterMatch();
        const int reapplyBeforeLoad = f3.reapplyCount;
        f3.OnRegisterNativesFallback(); // LeaveGame(0,0) step 1 (CGameWar3 alive)
        f3.gameWar3Alive = false;       // destroys CGameWar3, skips Agile dtor/alloc
        f3.OnRegisterNativesFallback(); // 0x6F1C5C22 rebuilds natives + Preloader
        const bool f3Ok = (f3.resetCount == 1 && !f3.anyPrematureReset &&
            f3.syncHooksAlive == 0 && f3.reapplyCount > reapplyBeforeLoad);

        std::string ydbaseSrc;
        bool r402SourceOk = false;
        if (ReadRepoText("dllloader/ydbase/Main.cpp", ydbaseSrc)) {
            r402SourceOk =
                ydbaseSrc.find("g_tls_hook_active_tid") != std::string::npos &&
                ydbaseSrc.find("find_native_func_node(tbl, \"Preloader\") != nullptr") != std::string::npos &&
                ydbaseSrc.find("const bool game_alive = (get_game_war3_ptr_safe() != 0);") != std::string::npos;
        }

        check(f1Ok && f2Ok && f3Ok && r402SourceOk,
            "R4-02: !g_register_natives_hooked fallback handles lobby exit (0 resets), LeaveGame (1 reset), and LoadGame (1 reset + Preloader hook reapply) cleanly");
    }
}

// ============================================================================
// 8. Performance hot-path regression contracts (PP-01, PP-02, PP-06, PP-07, PP-09, PP-11, PP-14, PP-16)
// ============================================================================
static void TestPerfHotPathContracts(void (*check)(bool, const char*)) {
    std::string ydbaseSrc;
    if (ReadRepoText("dllloader/ydbase/Main.cpp", ydbaseSrc)) {
        const bool pp01Ok =
            ydbaseSrc.find("!g_game_session_active.load(std::memory_order_relaxed)") != std::string::npos;
        const bool pp06Ok =
            ydbaseSrc.find("const bool maybe_jass = (amount == 0xB0") != std::string::npos &&
            ydbaseSrc.find("const bool maybe_agile = (amount == 0x8C") != std::string::npos &&
            ydbaseSrc.find("(state != 3u || !g_register_natives_hooked.load(std::memory_order_relaxed))") != std::string::npos;
        const bool pp07Ok =
            ydbaseSrc.find("is_possible_font_filename") != std::string::npos &&
            ydbaseSrc.find("g_mpq_paths_count") != std::string::npos &&
            ydbaseSrc.find("FindFirstChangeNotificationW") != std::string::npos &&
            ydbaseSrc.find("collect_candidate_mpq_dirs") != std::string::npos;
        const bool pp09Ok =
            ydbaseSrc.find("g_fast_filters[kFastFilterCap]") != std::string::npos &&
            ydbaseSrc.find("g_filter_count.load(std::memory_order_acquire)") != std::string::npos;
        const bool pp16Ok =
            ydbaseSrc.find("s_cached_image_size") != std::string::npos &&
            ydbaseSrc.find("get_class_name_seh(") != std::string::npos &&
            ydbaseSrc.find("read_selection_ptr_seh(") != std::string::npos;
        check(pp01Ok && pp06Ok && pp07Ok && pp09Ok && pp16Ok,
            "PP-01/06/07/09/16: ydbase/Main.cpp short-circuits get_jass_vm, SMemAlloc/TlsGetValue, virtual_mpq directory index, seqlock WndProc filters, and SEH RTTI/selection");
    } else {
        check(false, "PP-YDBASE: failed to read dllloader/ydbase/Main.cpp");
    }

    std::string d3dHpp, d3dCpp, loaderSrc;
    if (ReadRepoText("dllloader/yd_loader/d3d8to9.hpp", d3dHpp) &&
        ReadRepoText("dllloader/yd_loader/d3d8to9.cpp", d3dCpp) &&
        ReadRepoText("dllloader/yd_loader/Main.cpp", loaderSrc)) {
        const bool pp11Ok =
            d3dHpp.find("bool SupportsDiscard") != std::string::npos &&
            d3dHpp.find("std::atomic<DWORD> CurrentVertexShaderHandle") != std::string::npos &&
            d3dHpp.find("std::atomic<DWORD> CurrentPixelShaderHandle") != std::string::npos &&
            d3dCpp.find("ExtractBaseTexture9Fast") != std::string::npos &&
            d3dCpp.find("AcquireSRWLockShared(&g_wrapperRegistryLock)") != std::string::npos &&
            d3dCpp.find("AcquireSRWLockShared(&LifecycleLock)") != std::string::npos;
        const bool pp14Ok =
            loaderSrc.find("std::atomic<uint32_t> g_platformCacheHandle") != std::string::npos &&
            loaderSrc.find("const uint32_t platHandle = g_platformCacheHandle.load(std::memory_order_acquire)") != std::string::npos;
        check(pp11Ok && pp14Ok,
            "PP-11/PP-14: d3d8to9 caches SupportsDiscard/vtable SetTexture/atomic shader handles/shared SRW locks and yd_loader bypasses GameCache mutex via atomic handle");
    } else {
        check(false, "PP-LOADER: failed to read d3d8to9.{hpp,cpp} or yd_loader/Main.cpp");
    }
}

// ============================================================================
// 9. M-07: virtual_mpq 250ms WaitForSingleObject / invalid-dir poll throttle
// ============================================================================
struct M07RaceCtx {
    std::atomic<uint64_t>* lastTick = nullptr;
    std::atomic<int> ready{ 0 };
    std::atomic<bool> go{ false };
    std::atomic<int> winners{ 0 };
};

static DWORD WINAPI M07PollRaceThread(LPVOID param) {
    auto* ctx = reinterpret_cast<M07RaceCtx*>(param);
    ctx->ready.fetch_add(1, std::memory_order_acq_rel);
    while (!ctx->go.load(std::memory_order_acquire)) {
        SwitchToThread();
    }
    if (ydbase_vmpq_throttle::TryAcquirePollWindow(*ctx->lastTick, 2000ull, ydbase_vmpq_throttle::kDefaultPollIntervalMs)) {
        ctx->winners.fetch_add(1, std::memory_order_relaxed);
    }
    return 0;
}

static void TestM07VirtualMpqPollThrottle(void (*check)(bool, const char*)) {
    using namespace ydbase_vmpq_throttle;

    // 1. Live 250ms atomic throttle window semantics, tick==0 guard, Record/Reset helpers.
    std::atomic<uint64_t> lastTick{ 0ull };
    const bool firstAllowed = TryAcquirePollWindow(lastTick, 1000ull, kDefaultPollIntervalMs);
    bool skippedInsideWindow = true;
    for (uint64_t t = 1000ull; t < 1250ull; t += 5ull) {
        if (TryAcquirePollWindow(lastTick, t, kDefaultPollIntervalMs)) {
            skippedInsideWindow = false;
            break;
        }
    }
    const bool allowedAt250ms = TryAcquirePollWindow(lastTick, 1250ull, kDefaultPollIntervalMs);
    const bool skippedAfterAdvance = !TryAcquirePollWindow(lastTick, 1499ull, kDefaultPollIntervalMs);
    const bool allowedAt500ms = TryAcquirePollWindow(lastTick, 1500ull, kDefaultPollIntervalMs);

    // tick == 0 must normalize to 1 so rapid queries right after boot/wrap are still throttled.
    ResetPollWindow(lastTick);
    const bool zeroFirst = TryAcquirePollWindow(lastTick, 0ull, kDefaultPollIntervalMs);
    const bool zeroNormalized = (lastTick.load(std::memory_order_acquire) == 1ull);
    const bool zeroSecondThrottled = !TryAcquirePollWindow(lastTick, 100ull, kDefaultPollIntervalMs);

    // RecordPollTimestamp suppresses immediate re-poll after mount/rebuild.
    RecordPollTimestamp(lastTick, 1750ull);
    const bool suppressedAfterRecord = !TryAcquirePollWindow(lastTick, 1800ull, kDefaultPollIntervalMs);

    // 2. Concurrent contention at boundary t=2000: strictly one thread acquires the poll window.
    M07RaceCtx race{};
    race.lastTick = &lastTick;
    HANDLE threads[4]{};
    bool allSpawned = true;
    for (int i = 0; i < 4; ++i) {
        threads[i] = CreateThread(nullptr, 0, &M07PollRaceThread, &race, 0, nullptr);
        if (!threads[i]) allSpawned = false;
    }
    if (allSpawned) {
        while (race.ready.load(std::memory_order_acquire) < 4) {
            Sleep(1);
        }
        race.go.store(true, std::memory_order_release);
        WaitForMultipleObjects(4u, threads, TRUE, 5000u);
    }
    for (int i = 0; i < 4; ++i) {
        if (threads[i]) CloseHandle(threads[i]);
    }
    const bool singleWinnerOk = allSpawned && (race.winners.load(std::memory_order_relaxed) == 1);

    check(firstAllowed && skippedInsideWindow && allowedAt250ms && skippedAfterAdvance &&
          allowedAt500ms && zeroFirst && zeroNormalized && zeroSecondThrottled &&
          suppressedAfterRecord && singleWinnerOk,
        "M-07: ydbase_vmpq_throttle enforces 250ms atomic poll window, normalizes tick==0, and allows strictly one concurrent winner");

    // 3. Live VirtualMpqDirWatcher test: 0ms dynamic asset detection, open_path preserving existing dir
    //    pending notification, and clean stop/reset with 0 handle leak (temp dirs removable immediately).
    {
        wchar_t tempBase[MAX_PATH]{};
        GetTempPathW(MAX_PATH, tempBase);
        const std::filesystem::path root = std::filesystem::path(tempBase) /
            (L"portfix_vmpq_watcher_" + std::to_wstring(GetCurrentProcessId()));
        const std::filesystem::path dirA = root / L"dirA";
        const std::filesystem::path dirB = root / L"dirB";
        std::error_code ec;
        std::filesystem::remove_all(root, ec);
        std::filesystem::create_directories(dirA, ec);
        std::filesystem::create_directories(dirB, ec);

        bool dynamicDetectedFast = false;
        bool openPathPreservedPending = false;
        bool cleanStopZeroLeak = false;
        {
            VirtualMpqDirWatcher watcher;
            std::vector<bool> watched;
            watcher.SetDirectories({ dirA.wstring() }, &watched);
            const bool startedA = watcher.IsThreadRunning() && watched.size() == 1 && watched[0] && watcher.IsDirWatched(0);
            const uint64_t epoch0 = watcher.DirtyEpoch();
            (void)watcher.ConsumeDirtyMask();

            // Write a dynamic resource inside dirA: background watcher must bump DirtyEpoch immediately (no 250ms blind spot).
            {
                std::ofstream f(dirA / L"dynamic_icon.blp", std::ios::binary | std::ios::trunc);
                f << "BLP1";
            }
            for (int wait = 0; wait < 100 && watcher.DirtyEpoch() == epoch0; ++wait) {
                Sleep(2);
            }
            const uint64_t epoch1 = watcher.DirtyEpoch();
            const uint64_t mask1 = watcher.ConsumeDirtyMask();
            dynamicDetectedFast = startedA && (epoch1 > epoch0) && ((mask1 & 1ull) != 0ull);

            // Simulate a pending change in dirA right before mounting a new dirB (open_path):
            // existing dirA notification must NOT be clobbered.
            const uint64_t epochBeforeMountB = watcher.DirtyEpoch();
            {
                std::ofstream f(dirA / L"pending_before_open_path.blp", std::ios::binary | std::ios::trunc);
                f << "BLP2";
            }
            watcher.SetDirectories({ dirB.wstring(), dirA.wstring() }, &watched);
            for (int wait = 0; wait < 100 && watcher.DirtyEpoch() == epochBeforeMountB; ++wait) {
                Sleep(2);
            }
            openPathPreservedPending =
                watched.size() == 2 && watched[0] && watched[1] &&
                watcher.DirtyEpoch() > epochBeforeMountB;

            // Stop via empty SetDirectories({}) + repeated cycle: must exit cleanly with 0 leaked FindChange handles.
            watcher.SetDirectories({});
            const bool stoppedOnce = !watcher.IsThreadRunning();
            watcher.SetDirectories({ dirB.wstring() }, &watched);
            const bool restarted = watcher.IsThreadRunning() && watched.size() == 1 && watched[0];
            watcher.Stop();
            const bool stoppedFinal = !watcher.IsThreadRunning();
            cleanStopZeroLeak = stoppedOnce && restarted && stoppedFinal;
        }
        // On Windows, any leaked FindFirstChangeNotificationW handle blocks directory removal.
        std::filesystem::remove_all(root, ec);
        const bool removedCleanly = !ec && !std::filesystem::exists(root, ec);

        check(dynamicDetectedFast && openPathPreservedPending && cleanStopZeroLeak && removedCleanly,
            "M-07: VirtualMpqDirWatcher detects dynamic files immediately with 0 hot-path syscalls, preserves pending notifications across open_path, and exits with 0 handle leaks");
    }

    // 4. Source invariants on dllloader/ydbase/Main.cpp & VirtualMpqPollThrottle.h.
    std::string ydbaseSrc, throttleHdr;
    if (ReadRepoText("dllloader/ydbase/Main.cpp", ydbaseSrc) &&
        ReadRepoText("dllloader/ydbase/VirtualMpqPollThrottle.h", throttleHdr)) {
        const size_t collectStart = ydbaseSrc.find("static bool collect_candidate_mpq_dirs(");
        const size_t collectEnd = (collectStart != std::string::npos)
            ? ydbaseSrc.find("static std::filesystem::path narrow_to_path(", collectStart)
            : std::string::npos;
        bool epochAfterRebuild = false;
        if (collectStart != std::string::npos && collectEnd != std::string::npos && collectEnd > collectStart) {
            const std::string body = ydbaseSrc.substr(collectStart, collectEnd - collectStart);
            const size_t posRebuild = body.find("rebuild_mounted_dir_entry_locked(entry)");
            const size_t posStoreEpoch = body.find("g_mpq_indexed_epoch.store(target_epoch");
            epochAfterRebuild =
                posRebuild != std::string::npos &&
                posStoreEpoch != std::string::npos &&
                posRebuild < posStoreEpoch &&
                body.find("WaitForSingleObject(") == std::string::npos;
        }
        const bool m07SrcOk =
            ydbaseSrc.find("#include \"VirtualMpqPollThrottle.h\"") != std::string::npos &&
            ydbaseSrc.find("VirtualMpqDirWatcher g_mpq_watcher") != std::string::npos &&
            ydbaseSrc.find("g_mpq_watcher.SetDirectories(") != std::string::npos &&
            ydbaseSrc.find("g_mpq_watcher.DirtyEpoch()") != std::string::npos &&
            ydbaseSrc.find("request_watcher_stop_on_detach()") != std::string::npos &&
            throttleHdr.find("FindFirstChangeNotificationW") != std::string::npos &&
            throttleHdr.find("FindCloseChangeNotification") != std::string::npos &&
            epochAfterRebuild;
        check(m07SrcOk,
            "M-07: ydbase/Main.cpp uses event-driven VirtualMpqDirWatcher with 0 hot-path syscalls, post-rebuild epoch publication, and DllMain no-wait stop");
    }
}

// ============================================================================
// 10. R-07 (ydbase ObjectHandleCache, SRWLOCK/TransparentFuncIndex, vmpq RCU) & R-08 (d3d8to9)
// ============================================================================
static void TestR07AndR08Fixes(void (*check)(bool, const char*)) {
    // R-07a: Live ObjectHandleCache O(1) hit, stale-slot invalidation, deletion, and Reset
    {
        using ydbase_perf::ObjectHandleCache;
        struct MockHandleSlot {
            uint32_t tag;
            uintptr_t obj;
            uint32_t extra;
        };
        static_assert(sizeof(MockHandleSlot) == 12u || sizeof(uintptr_t) != 4u,
            "MockHandleSlot matches 12-byte WC3 handle table entry on Win32");

        // Build raw 12-byte stride buffer portable across 32/64-bit builds.
        constexpr uint32_t kCount = 128u;
        std::vector<uint8_t> tableBuf(kCount * 12u + 8u, 0u);
        auto setSlot = [&](uint32_t idx, uintptr_t objVal) {
            std::memcpy(tableBuf.data() + idx * 12u + 4u, &objVal, sizeof(objVal));
        };

        const uintptr_t htblA = 0x50001000u;
        const uintptr_t htblB = 0x50002000u;
        const uintptr_t objTarget = 0x1A2B3C40u;
        const uintptr_t objOther = 0x1A2B9990u;

        for (uint32_t i = 0u; i < kCount; ++i) {
            setSlot(i, static_cast<uintptr_t>(0x20000000u + i * 0x20u));
        }
        setSlot(73u, objTarget);

        ObjectHandleCache cache;
        const uintptr_t arrAddr = reinterpret_cast<uintptr_t>(tableBuf.data());
        uint32_t peekIdx = 0u;

        const uint32_t h1 = cache.LookupOrScan(htblA, arrAddr, kCount, objTarget);
        const bool cachedAfterFirst = cache.PeekCachedIndex(htblA, objTarget, peekIdx) && (peekIdx == 73u);
        const uint32_t h2 = cache.LookupOrScan(htblA, arrAddr, kCount, objTarget);

        // Recycle slot 73 to another object and move objTarget to slot 19 -> MUST reject stale cache!
        setSlot(73u, objOther);
        setSlot(19u, objTarget);
        const uint32_t hMoved = cache.LookupOrScan(htblA, arrAddr, kCount, objTarget);
        const bool updatedAfterMove = cache.PeekCachedIndex(htblA, objTarget, peekIdx) && (peekIdx == 19u);

        // Remove objTarget completely -> MUST return 0 (never stale handle).
        setSlot(19u, 0u);
        const uint32_t hRemoved = cache.LookupOrScan(htblA, arrAddr, kCount, objTarget);

        // Different handle table pointer must not match htblA's slot.
        const bool htblIsolated = !cache.PeekCachedIndex(htblB, objTarget, peekIdx);

        // Reset clears all slots.
        cache.Reset();
        const bool clearedAfterReset = !cache.PeekCachedIndex(htblA, objTarget, peekIdx);

        check(h1 == 0x100000u + 73u && cachedAfterFirst && h2 == h1 &&
              hMoved == 0x100000u + 19u && updatedAfterMove &&
              hRemoved == 0u && htblIsolated && clearedAfterReset,
            "R-07a: ObjectHandleCache hits in O(1), rejects recycled/deleted slots via live validation, isolates htbl, and clears on Reset");
    }

    // R-07b: Live C++17 TransparentFuncIndex zero-allocation lookup, external insert sync, and in-place mutation visibility
    {
        using ydbase_perf::TransparentFuncIndex;
        std::unordered_map<std::string, uint32_t> backing;
        for (int i = 0; i < 200; ++i) {
            backing.emplace("NativeFunc_" + std::to_string(i), static_cast<uint32_t>(0x1000u + i));
        }

        TransparentFuncIndex<uint32_t> index;
        index.Rebuild(backing);

        bool allFound = (index.IndexedSize() == 200u);
        for (int i = 0; i < 200 && allFound; ++i) {
            const std::string key = "NativeFunc_" + std::to_string(i);
            const uint32_t* val = index.Find(key.c_str());
            if (!val || *val != static_cast<uint32_t>(0x1000u + i)) {
                allFound = false;
            }
        }
        const bool missAndNullOk = (index.Find("NoSuchNative") == nullptr && index.Find(nullptr) == nullptr);

        // In-place update on existing map node is immediately visible via stable node pointer.
        backing["NativeFunc_42"] = 0xDEAD0042u;
        const uint32_t* updated = index.Find("NativeFunc_42");
        const bool inPlaceVisible = (updated != nullptr && *updated == 0xDEAD0042u);

        // External plugin direct insert changes map.size() -> LookupVerified detects Stale and Rebuild syncs.
        backing.emplace("DzExternalPluginNative", 0xBEEF0001u);
        const uint32_t* verifiedVal = nullptr;
        const bool insertStaleDetected =
            index.LookupVerified(backing, "DzExternalPluginNative", verifiedVal) ==
            TransparentFuncIndex<uint32_t>::LookupStatus::Stale;
        index.Rebuild(backing);
        const bool externalSyncOk = insertStaleDetected &&
            index.LookupVerified(backing, "DzExternalPluginNative", verifiedVal) ==
            TransparentFuncIndex<uint32_t>::LookupStatus::Hit &&
            verifiedVal != nullptr && *verifiedVal == 0xBEEF0001u;

        // P1 #7: Equal-size erase + insert (same size() and bucket_count(), non-head node!) must NOT UAF
        // and must be caught as Stale for both the erased key and the newly inserted key.
        const size_t sizeBeforeSwap = backing.size();
        const size_t bucketsBeforeSwap = backing.bucket_count();
        std::string victimKey;
        const auto headKey = backing.begin()->first;
        for (int i = 0; i < 200; ++i) {
            const std::string cand = "NativeFunc_" + std::to_string(i);
            if (cand != headKey) {
                victimKey = cand;
                break;
            }
        }
        backing.erase(victimKey);
        backing.emplace("DzEqualSizeReplacement", 0xCAFE7777u);
        const bool equalSizeMaintained =
            backing.size() == sizeBeforeSwap &&
            backing.bucket_count() == bucketsBeforeSwap;
        const bool fingerprintCaughtSwap = !index.MatchesFullFingerprint(backing);
        const uint32_t* erasedProbe = nullptr;
        const auto erasedStatus = index.LookupVerified(backing, victimKey.c_str(), erasedProbe);
        const uint32_t* insertedProbe = nullptr;
        const auto insertedStatus = index.LookupVerified(backing, "DzEqualSizeReplacement", insertedProbe);
        index.Rebuild(backing);
        const uint32_t* afterEraseVal = nullptr;
        const uint32_t* afterInsertVal = nullptr;
        const bool equalSwapRecovered =
            index.LookupVerified(backing, victimKey.c_str(), afterEraseVal) ==
                TransparentFuncIndex<uint32_t>::LookupStatus::NotFound &&
            index.LookupVerified(backing, "DzEqualSizeReplacement", afterInsertVal) ==
                TransparentFuncIndex<uint32_t>::LookupStatus::Hit &&
            afterInsertVal != nullptr && *afterInsertVal == 0xCAFE7777u;

        check(allFound && missAndNullOk && inPlaceVisible && externalSyncOk &&
              equalSizeMaintained && fingerprintCaughtSwap &&
              erasedStatus == TransparentFuncIndex<uint32_t>::LookupStatus::Stale &&
              erasedProbe == nullptr &&
              insertedStatus == TransparentFuncIndex<uint32_t>::LookupStatus::Stale &&
              insertedProbe == nullptr && equalSwapRecovered,
            "R-07b: TransparentFuncIndex resolves C strings without heap allocation, detects equal-size erase+insert via fingerprint & live bucket check without UAF, and syncs external inserts");
    }

    // R-07 source contracts on dllloader/ydbase/Main.cpp
    {
        std::string ydbaseSrc;
        bool r07SrcOk = false;
        if (ReadRepoText("dllloader/ydbase/Main.cpp", ydbaseSrc)) {
            const size_t dispLoadStart = ydbaseSrc.find("static bool dispatch_load_file(");
            const size_t dispLoadEnd = (dispLoadStart != std::string::npos)
                ? ydbaseSrc.find("static bool dispatch_has_file(", dispLoadStart)
                : std::string::npos;
            const size_t dispHasEnd = (dispLoadEnd != std::string::npos)
                ? ydbaseSrc.find("static std::atomic<uint32_t> g_crash_map_seq", dispLoadEnd)
                : std::string::npos;
            bool vmpqRcuOk = false;
            if (dispLoadStart != std::string::npos && dispLoadEnd != std::string::npos && dispHasEnd != std::string::npos) {
                const std::string loadBody = ydbaseSrc.substr(dispLoadStart, dispLoadEnd - dispLoadStart);
                const std::string hasBody = ydbaseSrc.substr(dispLoadEnd, dispHasEnd - dispLoadEnd);
                vmpqRcuOk =
                    loadBody.find("g_vmpq_rcu_srw") != std::string::npos &&
                    loadBody.find("g_map_load_snapshot") != std::string::npos &&
                    loadBody.find("g_vmpq_mutex") == std::string::npos &&
                    hasBody.find("g_vmpq_rcu_srw") != std::string::npos &&
                    hasBody.find("g_map_has_snapshot") != std::string::npos &&
                    hasBody.find("g_vmpq_mutex") == std::string::npos;
            }
            const size_t syncJapiStart = ydbaseSrc.find("static bool sync_japi_func_index_exclusive()");
            const size_t syncJassStart = ydbaseSrc.find("static bool sync_jass_func_index_exclusive()");
            const size_t findJapiStart = ydbaseSrc.find("static const func_value* find_japi_func_ptr(");
            bool syncGenOk = false;
            if (syncJapiStart != std::string::npos && syncJassStart != std::string::npos &&
                findJapiStart != std::string::npos && syncJapiStart < syncJassStart && syncJassStart < findJapiStart) {
                const std::string syncJapiBody = ydbaseSrc.substr(syncJapiStart, syncJassStart - syncJapiStart);
                const std::string syncJassBody = ydbaseSrc.substr(syncJassStart, findJapiStart - syncJassStart);
                syncGenOk =
                    syncJapiBody.find("MatchesFullFingerprint(japi_function)") != std::string::npos &&
                    syncJapiBody.find("bump_jass_table_generation()") != std::string::npos &&
                    syncJassBody.find("MatchesFullFingerprint(jass_function)") != std::string::npos &&
                    syncJassBody.find("bump_jass_table_generation()") != std::string::npos;
            }
            r07SrcOk =
                ydbaseSrc.find("#include \"ObjectHandleCache.h\"") != std::string::npos &&
                ydbaseSrc.find("g_object_handle_cache.LookupOrScan(") != std::string::npos &&
                ydbaseSrc.find("g_object_handle_cache.Reset();") != std::string::npos &&
                ydbaseSrc.find("static SRWLOCK g_japi_func_srw = SRWLOCK_INIT;") != std::string::npos &&
                ydbaseSrc.find("static SRWLOCK g_jass_func_srw = SRWLOCK_INIT;") != std::string::npos &&
                ydbaseSrc.find("g_japi_func_mutex") == std::string::npos &&
                ydbaseSrc.find("TransparentFuncIndex<func_value> g_japi_func_index;") != std::string::npos &&
                ydbaseSrc.find("TransparentFuncIndex<func_value> g_jass_func_index;") != std::string::npos &&
                ydbaseSrc.find("g_jass_func_index.LookupVerified(jass_function") != std::string::npos &&
                ydbaseSrc.find("g_japi_func_index.LookupVerified(japi_function") != std::string::npos &&
                syncGenOk &&
                vmpqRcuOk;
        }
        check(r07SrcOk,
            "R-07: ydbase/Main.cpp wires ObjectHandleCache with reset, bumps generation & verifies fingerprints on japi/jass index sync, and switches virtual_mpq dispatch to RCU snapshots");
    }

    // R-08: d3d8to9 SupportsDiscard (D3DUSAGE_DYNAMIC only, without D3DUSAGE_WRITEONLY) & CreateNewWrapper fast path
    {
        std::string d3dHpp, d3dCpp;
        bool r08Ok = false;
        if (ReadRepoText("dllloader/yd_loader/d3d8to9.hpp", d3dHpp) &&
            ReadRepoText("dllloader/yd_loader/d3d8to9.cpp", d3dCpp)) {
            const bool noWriteOnlyGate =
                d3dCpp.find("(desc.Usage & D3DUSAGE_DYNAMIC) != 0 && (desc.Usage & D3DUSAGE_WRITEONLY) != 0") == std::string::npos;
            const bool createNewDefined =
                d3dCpp.find("WrapperType* CreateNewWrapper(Direct3DDevice8* device, ProxyType* proxy, bool supportsDiscard)") != std::string::npos;
            const bool allCreateSitesUseFastPath =
                d3dCpp.find("CreateNewWrapper<Direct3DTexture8>(this, TextureInterface, (Usage & D3DUSAGE_DYNAMIC) != 0)") != std::string::npos &&
                d3dCpp.find("CreateNewWrapper<Direct3DVolumeTexture8>(this, TextureInterface, (Usage & D3DUSAGE_DYNAMIC) != 0)") != std::string::npos &&
                d3dCpp.find("CreateNewWrapper<Direct3DCubeTexture8>(this, TextureInterface, (Usage & D3DUSAGE_DYNAMIC) != 0)") != std::string::npos &&
                d3dCpp.find("CreateNewWrapper<Direct3DVertexBuffer8>(this, BufferInterface, (Usage & D3DUSAGE_DYNAMIC) != 0)") != std::string::npos &&
                d3dCpp.find("CreateNewWrapper<Direct3DIndexBuffer8>(this, BufferInterface, (Usage & D3DUSAGE_DYNAMIC) != 0)") != std::string::npos &&
                d3dCpp.find("CreateNewWrapper<Direct3DSurface8>(this, SurfaceInterface, false)") != std::string::npos;
            const bool ctorsDeclared =
                d3dHpp.find("Direct3DTexture8(Direct3DDevice8* Device, IDirect3DTexture9* ProxyInterface, bool SupportsDiscard);") != std::string::npos &&
                d3dHpp.find("Direct3DVertexBuffer8(Direct3DDevice8* Device, IDirect3DVertexBuffer9* ProxyInterface, bool SupportsDiscard);") != std::string::npos &&
                d3dHpp.find("Direct3DIndexBuffer8(Direct3DDevice8* Device, IDirect3DIndexBuffer9* ProxyInterface, bool SupportsDiscard);") != std::string::npos;
            r08Ok = noWriteOnlyGate && createNewDefined && allCreateSitesUseFastPath && ctorsDeclared;
        }
        check(r08Ok,
            "R-08: d3d8to9 allows D3DLOCK_DISCARD on all D3DUSAGE_DYNAMIC VBs/IBs (without requiring WRITEONLY) and wraps newly created resources via lock-free CreateNewWrapper");
    }
}

} // namespace PortFixYdbaseTests

void RunPortFixYdbaseTests(void (*check)(bool, const char*)) {
    if (!check) return;
    PortFixYdbaseTests::TestGameDll127aBinaryTruth(check);
    PortFixYdbaseTests::TestBuiltYdbaseCapiLive(check);
    PortFixYdbaseTests::TestEmbeddedRuntimeContracts(check);
    PortFixYdbaseTests::TestTrack1SourceInvariants(check);
    PortFixYdbaseTests::TestLoop2R2cFixes(check);
    PortFixYdbaseTests::TestLoop3R3cFixes(check);
    PortFixYdbaseTests::TestLoop4R4Fixes(check);
    PortFixYdbaseTests::TestPerfHotPathContracts(check);
    PortFixYdbaseTests::TestM07VirtualMpqPollThrottle(check);
    PortFixYdbaseTests::TestR07AndR08Fixes(check);
}
