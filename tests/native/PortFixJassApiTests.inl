// Phase 2 / Loop 1 Track 2 (audit-jassapi) regression tests for JA-01..JA-10 & YB-03.
// Included by PlatformPlayerNameTests.cpp and invoked from main() via
// RunPortFixJassApiTests(&Check). All helpers live inside PortFixJassApiTests.

#include <cmath>
#include <cstring>
#include <initializer_list>
#include <limits>
#include "../../dllloader/yd_jass_api/JassApiFixLogic.h"
#include "../../dllloader/yd_jass_api/EventDamageHookLogic.h"

namespace PortFixJassApiTests {

struct PeSectionView {
    uint32_t rva = 0;
    uint32_t raw = 0;
    uint32_t size = 0;
};

struct LoadedGamePe {
    std::vector<uint8_t> bytes;
    uint32_t imageBase = 0;
    PeSectionView textSec{};
    PeSectionView rdataSec{};
    std::vector<PeSectionView> sections;
    bool valid = false;

    const uint8_t* TextData() const noexcept {
        return valid ? (bytes.data() + textSec.raw) : nullptr;
    }
    const uint8_t* RdataData() const noexcept {
        return valid ? (bytes.data() + rdataSec.raw) : nullptr;
    }
    bool IsTextVa(uint32_t va) const noexcept {
        return valid && va >= imageBase + textSec.rva && va < imageBase + textSec.rva + textSec.size;
    }
    bool VaToFileOffset(uint32_t va, uint32_t len, size_t& outOff) const noexcept {
        if (!valid || va < imageBase) return false;
        const uint32_t rva = va - imageBase;
        for (const auto& s : sections) {
            if (rva >= s.rva && rva - s.rva + len <= s.size) {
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
        if (!VaToFileOffset(va, 4u, off)) return false;
        std::memcpy(&out, bytes.data() + off, 4u);
        return true;
    }
    bool ReadCStringVa(uint32_t va, std::string& out) const {
        out.clear();
        size_t off = 0;
        if (!VaToFileOffset(va, 1u, off)) return false;
        size_t limit = bytes.size() - off;
        if (limit > 256u) limit = 256u;
        for (size_t i = 0; i < limit; ++i) {
            const char ch = static_cast<char>(bytes[off + i]);
            if (ch == '\0') return !out.empty();
            out.push_back(ch);
        }
        return false;
    }
    bool ReadRttiTypeNameForVtblRva(uint32_t vtblRva, std::string& outName) const {
        uint32_t col = 0;
        uint32_t td = 0;
        if (!ReadU32Va(imageBase + vtblRva - 4u, col)) return false;
        if (!ReadU32Va(col + 0x0Cu, td)) return false;
        return ReadCStringVa(td + 0x08u, outName);
    }
};

static bool ReadRepoBytes(const char* relPath, std::vector<uint8_t>& out) {
    out.clear();
    const std::string candidates[] = {
        std::string(relPath),
        std::string("../../../") + relPath,
        std::string("../../") + relPath,
    };
    for (const auto& path : candidates) {
        std::ifstream ifs(path, std::ios::binary | std::ios::ate);
        if (!ifs.is_open()) continue;
        const auto sz = ifs.tellg();
        if (sz <= 0) continue;
        out.resize(static_cast<size_t>(sz));
        ifs.seekg(0, std::ios::beg);
        if (ifs.read(reinterpret_cast<char*>(out.data()), sz)) {
            return true;
        }
        out.clear();
    }
    return false;
}

static bool ReadRepoText(const char* relPath, std::string& out) {
    std::vector<uint8_t> buf;
    if (!ReadRepoBytes(relPath, buf)) return false;
    out.assign(reinterpret_cast<const char*>(buf.data()), buf.size());
    return true;
}

static LoadedGamePe LoadGameDllReadOnly() {
    LoadedGamePe res{};
    if (!ReadRepoBytes("plugin/Game.dll", res.bytes) || res.bytes.size() < 0x1000u) {
        return res;
    }
    uint32_t peOff = 0;
    std::memcpy(&peOff, res.bytes.data() + 0x3Cu, 4u);
    if (peOff + 0x100u >= res.bytes.size() || res.bytes[peOff] != 'P' || res.bytes[peOff + 1] != 'E') {
        return res;
    }
    uint16_t nSec = 0, optSz = 0;
    std::memcpy(&nSec, res.bytes.data() + peOff + 6u, 2u);
    std::memcpy(&optSz, res.bytes.data() + peOff + 20u, 2u);
    std::memcpy(&res.imageBase, res.bytes.data() + peOff + 24u + 28u, 4u);
    size_t secOff = static_cast<size_t>(peOff) + 24u + optSz;
    for (uint16_t i = 0; i < nSec && secOff + 40u <= res.bytes.size(); ++i, secOff += 40u) {
        uint32_t vsz = 0, rva = 0, rsz = 0, raw = 0;
        std::memcpy(&vsz, res.bytes.data() + secOff + 8u, 4u);
        std::memcpy(&rva, res.bytes.data() + secOff + 12u, 4u);
        std::memcpy(&rsz, res.bytes.data() + secOff + 16u, 4u);
        std::memcpy(&raw, res.bytes.data() + secOff + 20u, 4u);
        const uint32_t len = (vsz < rsz) ? vsz : rsz;
        if (len > 0u && static_cast<size_t>(raw) + len <= res.bytes.size()) {
            res.sections.push_back({ rva, raw, len });
        }
        if (std::memcmp(res.bytes.data() + secOff, ".text\0\0\0", 8u) == 0) {
            res.textSec = { rva, raw, len };
        } else if (std::memcmp(res.bytes.data() + secOff, ".rdata\0\0", 8u) == 0) {
            res.rdataSec = { rva, raw, len };
        }
    }
    res.valid = (res.textSec.size > 0u && res.rdataSec.size > 0u &&
                 static_cast<size_t>(res.textSec.raw) + res.textSec.size <= res.bytes.size() &&
                 static_cast<size_t>(res.rdataSec.raw) + res.rdataSec.size <= res.bytes.size());
    return res;
}

static bool FindCStringRefInText(const LoadedGamePe& pe, const char* needle, uint32_t& outTextOff) noexcept {
    if (!pe.valid || !needle || !*needle) return false;
    const size_t nlen = std::strlen(needle) + 1u;
    const uint8_t* rdata = pe.RdataData();
    uint32_t strVa = 0;
    for (size_t i = 0; i + nlen <= pe.rdataSec.size; ++i) {
        if (std::memcmp(rdata + i, needle, nlen) == 0) {
            strVa = pe.imageBase + pe.rdataSec.rva + static_cast<uint32_t>(i);
            break;
        }
    }
    if (strVa == 0u) return false;
    const uint8_t* text = pe.TextData();
    for (size_t i = 0; i + 4u <= pe.textSec.size; ++i) {
        uint32_t dw = 0;
        std::memcpy(&dw, text + i, 4u);
        if (dw == strVa) {
            outTextOff = static_cast<uint32_t>(i);
            return true;
        }
    }
    return false;
}

// ============================================================================
// JA-01: EXSetUnitFacing angle normalization & 1.27a SmartPosition/CPoPosCl
// ============================================================================
static void TestJa01UnitFacing(void (*check)(bool, const char*), const LoadedGamePe& pe) {
    using namespace yd_jass_api_fix;

    auto nearEq = [](float a, double b) noexcept {
        return std::fabs(static_cast<double>(a) - b) < 1e-4;
    };

    float r0 = -1.0f, r90 = -1.0f, r180 = -1.0f, r360 = -1.0f, r450 = -1.0f, rNeg90 = -1.0f, rNeg720 = -1.0f;
    const bool okAngles =
        TryDegreesToNormalizedRadians(0.0f, r0) && nearEq(r0, 0.0) &&
        TryDegreesToNormalizedRadians(90.0f, r90) && nearEq(r90, kPi * 0.5) &&
        TryDegreesToNormalizedRadians(180.0f, r180) && nearEq(r180, kPi) &&
        TryDegreesToNormalizedRadians(360.0f, r360) && nearEq(r360, 0.0) &&
        TryDegreesToNormalizedRadians(450.0f, r450) && nearEq(r450, kPi * 0.5) &&
        TryDegreesToNormalizedRadians(-90.0f, rNeg90) && nearEq(rNeg90, kPi * 1.5) &&
        TryDegreesToNormalizedRadians(-720.0f, rNeg720) && nearEq(rNeg720, 0.0);

    float dummy = 0.0f;
    const bool rejectNonFinite =
        !TryDegreesToNormalizedRadians(std::numeric_limits<float>::quiet_NaN(), dummy) &&
        !TryDegreesToNormalizedRadians(std::numeric_limits<float>::infinity(), dummy) &&
        !TryDegreesToNormalizedRadians(-std::numeric_limits<float>::infinity(), dummy);

    const bool constsOk =
        kUnitSmartPosOffset == 0x164u &&
        kUnitSmartPosIdOffset == 0x16Cu &&
        kPosClSetTargetFacingVtblOffset == 0x4Cu &&
        kPosClApplyInstantVtblOffset == 0x58u;

    check(okAngles && rejectNonFinite && constsOk,
        "JA-01: TryDegreesToNormalizedRadians normalizes arbitrary degrees into [0, 2*pi), rejects NaN/Inf, and locks 1.27a SmartPosition/CPoPosCl offsets");

    if (pe.valid) {
        std::string posName;
        uint32_t fn4c = 0, fn58 = 0;
        const bool posClOk =
            pe.ReadRttiTypeNameForVtblRva(0x96095Cu, posName) &&
            posName == ".?AVCPoPosCl@NIpse@@" &&
            pe.ReadU32Va(pe.imageBase + 0x96095Cu + 0x4Cu, fn4c) &&
            pe.ReadU32Va(pe.imageBase + 0x96095Cu + 0x58u, fn58) &&
            pe.IsTextVa(fn4c) && pe.IsTextVa(fn58) && fn4c != fn58;

        // Verify SetUnitFacing handler -> 3rd E8 call resolves to SmartPosition::SetFacing (0x6F03D5C0)
        bool smartFacingOk = false;
        uint32_t refOff = 0;
        if (FindCStringRefInText(pe, "SetUnitFacing", refOff) && refOff + 9u <= pe.textSec.size) {
            uint32_t handlerVa = 0;
            std::memcpy(&handlerVa, pe.TextData() + refOff + 5u, 4u);
            if (pe.IsTextVa(handlerVa)) {
                size_t cur = static_cast<size_t>(handlerVa - (pe.imageBase + pe.textSec.rva));
                uint32_t thirdTarget = 0;
                int foundCalls = 0;
                for (size_t limit = cur + 0x80u; cur + 5u <= pe.textSec.size && cur < limit && foundCalls < 3; ++cur) {
                    if (pe.TextData()[cur] == 0xE8u) {
                        int32_t rel = 0;
                        std::memcpy(&rel, pe.TextData() + cur + 1u, 4u);
                        thirdTarget = (pe.imageBase + pe.textSec.rva + static_cast<uint32_t>(cur) + 5u) +
                            static_cast<uint32_t>(rel);
                        ++foundCalls;
                        cur += 4u;
                    }
                }
                smartFacingOk = (foundCalls == 3 && thirdTarget == pe.imageBase + 0x03D5C0u);
            }
        }
        check(posClOk && smartFacingOk,
            "JA-01: plugin\\Game.dll (1.27a) verifies CPoPosCl vtbl[+0x4C/+0x58] and SetUnitFacing -> SmartPosition::SetFacing (0x03D5C0)");
    }
}

// ============================================================================
// JA-02 / JA-05: 32-bit MSVC RTTI hierarchy check (CAbilitySpell / CAbilityMorph / CBuff)
// ============================================================================
struct MockTypeDescriptor {
    uintptr_t pVFTable = 0;
    uintptr_t spare = 0;
    char name[64]{};
};
static_assert(offsetof(MockTypeDescriptor, name) == 0x08u, "32-bit MSVC TypeDescriptor::name offset");

struct MockBaseClassDescriptor {
    uintptr_t pTypeDescriptor = 0;
    uint32_t numContainedBases = 0;
    int32_t mdisp = 0;
    int32_t pdisp = -1;
    int32_t vdisp = 0;
    uint32_t attributes = 0;
};
static_assert(offsetof(MockBaseClassDescriptor, pTypeDescriptor) == 0x00u, "BCD::pTypeDescriptor offset");

struct MockClassHierarchyDescriptor {
    uint32_t signature = 0;
    uint32_t attributes = 0;
    uint32_t numBaseClasses = 0;
    uintptr_t pBaseClassArray = 0;
};
static_assert(offsetof(MockClassHierarchyDescriptor, numBaseClasses) == 0x08u, "CHD::numBaseClasses offset");
static_assert(offsetof(MockClassHierarchyDescriptor, pBaseClassArray) == 0x0Cu, "CHD::pBaseClassArray offset");

struct MockCompleteObjectLocator {
    uint32_t signature = 0;
    uint32_t offset = 0;
    uint32_t cdOffset = 0;
    uintptr_t pTypeDescriptor = 0;
    uintptr_t pClassDescriptor = 0;
};
static_assert(offsetof(MockCompleteObjectLocator, pTypeDescriptor) == 0x0Cu, "COL::pTypeDescriptor offset");
static_assert(offsetof(MockCompleteObjectLocator, pClassDescriptor) == 0x10u, "COL::pClassDescriptor offset");

struct MockRttiObjectFixture {
    MockTypeDescriptor td[4]{};
    MockBaseClassDescriptor bcd[4]{};
    uintptr_t bca[4]{};
    MockClassHierarchyDescriptor chd{};
    MockCompleteObjectLocator col{};
    uintptr_t vtblWithMeta[4]{}; // [0]=&col, [1..3]=vtable entries
    uintptr_t instanceVptr = 0;

    void Init(std::initializer_list<const char*> hierarchy) {
        uint32_t count = 0;
        for (const char* name : hierarchy) {
            if (count >= 4u) break;
            std::strncpy(td[count].name, name, sizeof(td[count].name) - 1u);
            td[count].name[sizeof(td[count].name) - 1u] = '\0';
            bcd[count].pTypeDescriptor = reinterpret_cast<uintptr_t>(&td[count]);
            bca[count] = reinterpret_cast<uintptr_t>(&bcd[count]);
            ++count;
        }
        chd.signature = 0u;
        chd.numBaseClasses = count;
        chd.pBaseClassArray = reinterpret_cast<uintptr_t>(bca);
        col.signature = 0u;
        col.pTypeDescriptor = reinterpret_cast<uintptr_t>(&td[0]);
        col.pClassDescriptor = reinterpret_cast<uintptr_t>(&chd);
        vtblWithMeta[0] = reinterpret_cast<uintptr_t>(&col);
        vtblWithMeta[1] = 0x6F111111u;
        vtblWithMeta[2] = 0x6F222222u;
        vtblWithMeta[3] = 0x6F333333u;
        instanceVptr = reinterpret_cast<uintptr_t>(&vtblWithMeta[1]);
    }

    uintptr_t ObjAddr() const noexcept {
        return reinterpret_cast<uintptr_t>(&instanceVptr);
    }
};

static void TestJa02AndJa05MsvcRtti(void (*check)(bool, const char*), const LoadedGamePe& pe) {
    using namespace yd_jass_api_fix;

    MockRttiObjectFixture morphObj{};
    morphObj.Init({ ".?AVCAbilityMetamorphosis@@", ".?AVCAbilityMorph@@", ".?AVCAbilitySpell@@", ".?AVCAbility@@" });

    MockRttiObjectFixture spellOnlyObj{};
    spellOnlyObj.Init({ ".?AVCAbilityBolt@@", ".?AVCAbilitySpell@@", ".?AVCAbility@@" });

    MockRttiObjectFixture buffObj{};
    buffObj.Init({ ".?AVCBuffPulseReveal@@", ".?AVCBuff@@", ".?AVCAbility@@" });

    char nameBuf[128]{};
    const bool namesOk =
        GetMsvcRttiTypeName(morphObj.ObjAddr(), nameBuf, sizeof(nameBuf)) &&
        std::strcmp(nameBuf, ".?AVCAbilityMetamorphosis@@") == 0 &&
        GetMsvcRttiTypeName(buffObj.ObjAddr(), nameBuf, sizeof(nameBuf)) &&
        std::strcmp(nameBuf, ".?AVCBuffPulseReveal@@") == 0;

    const bool morphChecks =
        HasMsvcRttiBaseClass(morphObj.ObjAddr(), ".?AVCAbilitySpell@@") &&
        HasMsvcRttiBaseClass(morphObj.ObjAddr(), ".?AVCAbilityMorph@@") &&
        !HasMsvcRttiBaseClass(morphObj.ObjAddr(), ".?AVCBuff@@");

    const bool spellChecks =
        HasMsvcRttiBaseClass(spellOnlyObj.ObjAddr(), ".?AVCAbilitySpell@@") &&
        !HasMsvcRttiBaseClass(spellOnlyObj.ObjAddr(), ".?AVCAbilityMorph@@");

    const bool buffRejected =
        !HasMsvcRttiBaseClass(buffObj.ObjAddr(), ".?AVCAbilitySpell@@") &&
        !HasMsvcRttiBaseClass(buffObj.ObjAddr(), ".?AVCAbilityMorph@@") &&
        HasMsvcRttiBaseClass(buffObj.ObjAddr(), ".?AVCBuff@@");

    // Verify invalid pointers and out-of-rdata bounds safely return false without crashing.
    const bool safetyChecks =
        !HasMsvcRttiBaseClass(0u, ".?AVCAbilitySpell@@") &&
        !HasMsvcRttiBaseClass(0x100u, ".?AVCAbilitySpell@@") &&
        !HasMsvcRttiBaseClass(morphObj.ObjAddr(), ".?AVCAbilitySpell@@", 0x6F900000u, 0x6FA00000u) &&
        !GetMsvcRttiTypeName(0u, nameBuf, sizeof(nameBuf));

    check(namesOk && morphChecks && spellChecks && buffRejected && safetyChecks,
        "JA-02/JA-05: HasMsvcRttiBaseClass distinguishes CAbilitySpell/CAbilityMorph from CBuff* and guards bad pointers/bounds");

    if (pe.valid) {
        auto hasAscii = [&](const char* s) -> bool {
            const size_t len = std::strlen(s);
            for (size_t i = 0; i + len <= pe.bytes.size(); ++i) {
                if (std::memcmp(pe.bytes.data() + i, s, len) == 0) return true;
            }
            return false;
        };
        // Verify CAbilitySpell::StartCooldown (0x418D20) and UI cooldown bar setter (0x2298F0, ret 8) exist in .text
        bool uiBarRet8 = false;
        size_t uiBarOff = 0;
        if (pe.VaToFileOffset(pe.imageBase + 0x2298F0u, 0x40u, uiBarOff)) {
            for (size_t k = 0; k + 3u <= 0x40u; ++k) {
                if (pe.bytes[uiBarOff + k] == 0xC2u &&
                    pe.bytes[uiBarOff + k + 1] == 0x08u &&
                    pe.bytes[uiBarOff + k + 2] == 0x00u) {
                    uiBarRet8 = true;
                    break;
                }
            }
        }
        const bool peRttiOk =
            hasAscii(".?AVCAbilitySpell@@") &&
            hasAscii(".?AVCAbilityMorph@@") &&
            hasAscii(".?AVCBuffPulseReveal@@") &&
            pe.IsTextVa(pe.imageBase + 0x418D20u) &&
            uiBarRet8;
        check(peRttiOk,
            "JA-02/JA-05: plugin\\Game.dll (1.27a) confirms CAbilitySpell/CAbilityMorph/CBuffPulseReveal RTTI and StartCooldown/UI-bar setter (ret 8)");
    }
}

// ============================================================================
// JA-03: CSpriteUber_ vs CSpriteMini_ classification, layouts & virtual setters
// ============================================================================
static void TestJa03EffectSprites(void (*check)(bool, const char*), const LoadedGamePe& pe) {
    using namespace yd_jass_api_fix;

    EffectSpriteLayout uberLayout{}, miniLayout{}, unknownLayout{};
    const auto kUber = ClassifySpriteTypeName(".?AV?$TAllocatedHandleObjectLeaf@VCSpriteUber_@@$0IA@@@");
    const auto kMini = ClassifySpriteTypeName(".?AV?$TAllocatedHandleObjectLeaf@VCSpriteMini_@@$0BAA@@@");
    const auto kUnk1 = ClassifySpriteTypeName(".?AVCSpriteUnknown@@");
    const auto kUnk2 = ClassifySpriteTypeName(nullptr);

    const bool layoutOk =
        kUber == EffectSpriteKind::Uber &&
        kMini == EffectSpriteKind::Mini &&
        kUnk1 == EffectSpriteKind::Unknown &&
        kUnk2 == EffectSpriteKind::Unknown &&
        GetEffectSpriteLayout(kUber, uberLayout) &&
        uberLayout.pos_offset == 0xC0u && uberLayout.scale_offset == 0xE8u && uberLayout.matrix_offset == 0x108u &&
        GetEffectSpriteLayout(kMini, miniLayout) &&
        miniLayout.matrix_offset == 0x64u && miniLayout.pos_offset == 0x88u && miniLayout.scale_offset == 0x94u &&
        !GetEffectSpriteLayout(EffectSpriteKind::Unknown, unknownLayout) &&
        kSpriteSetMatrixVtblOffset == 0x18u &&
        kSpriteSetPosVtblOffset == 0x1Cu &&
        kSpriteSetScaleVtblOffset == 0x24u &&
        kSpriteSetSpeedVtblOffset == 0x28u;

    check(layoutOk,
        "JA-03: ClassifySpriteTypeName and GetEffectSpriteLayout split CSpriteUber_ (+0xC0/+0xE8/+0x108) and CSpriteMini_ (+0x64/+0x88/+0x94) layouts");

    if (pe.valid) {
        std::string uberName, miniName;
        uint32_t uSlots[4]{}, mSlots[4]{};
        const uint32_t offsets[4] = { 0x18u, 0x1Cu, 0x24u, 0x28u };
        bool slotsOk =
            pe.ReadRttiTypeNameForVtblRva(0x96485Cu, uberName) &&
            ClassifySpriteTypeName(uberName.c_str()) == EffectSpriteKind::Uber &&
            pe.ReadRttiTypeNameForVtblRva(0x9648D4u, miniName) &&
            ClassifySpriteTypeName(miniName.c_str()) == EffectSpriteKind::Mini;
        for (int i = 0; i < 4 && slotsOk; ++i) {
            slotsOk =
                pe.ReadU32Va(pe.imageBase + 0x96485Cu + offsets[i], uSlots[i]) &&
                pe.ReadU32Va(pe.imageBase + 0x9648D4u + offsets[i], mSlots[i]) &&
                pe.IsTextVa(uSlots[i]) && pe.IsTextVa(mSlots[i]) &&
                uSlots[i] != mSlots[i];
        }
        check(slotsOk,
            "JA-03: plugin\\Game.dll (1.27a) verifies distinct CSpriteUber_ (0x96485C) and CSpriteMini_ (0x9648D4) virtual setter tables (+0x18/+0x1C/+0x24/+0x28)");
    }
}

// ============================================================================
// JA-04: 1.27a ObjectCodeHash127a & TSHashTableLookupObjectId127a collision safety
// ============================================================================
struct MockHashBucket127a {
    uint32_t unk0 = 0;
    uint32_t unk4 = 0;
    uintptr_t head = 0;
};
static_assert(sizeof(MockHashBucket127a) == 12u, "TSHashTable bucket stride is 12 bytes");
static_assert(offsetof(MockHashBucket127a, head) == 8u, "TSHashTable bucket head offset");

struct MockHashTable127a {
    uint8_t pad0[0x1Cu]{};
    uintptr_t buckets = 0;
    uint32_t unk20 = 0;
    uint32_t mask = 0;
};
static_assert(offsetof(MockHashTable127a, buckets) == 0x1Cu, "TSHashTable::buckets offset");
static_assert(offsetof(MockHashTable127a, mask) == 0x24u, "TSHashTable::mask offset");

struct MockHashNode127a {
    uint32_t unk0 = 0;
    uint32_t hash = 0;
    uint32_t unk8 = 0;
    uintptr_t next = 0;
    uint32_t unk10 = 0;
    uint32_t unk14 = 0;
    uint32_t raw_id = 0;
};
static_assert(offsetof(MockHashNode127a, hash) == 0x04u, "TSHashNode::hash offset");
static_assert(offsetof(MockHashNode127a, next) == 0x0Cu, "TSHashNode::next offset");
static_assert(offsetof(MockHashNode127a, raw_id) == 0x18u, "TSHashNode::raw_id offset");

static void TestJa04ItemHashAndLookup(void (*check)(bool, const char*), const LoadedGamePe& pe) {
    using namespace yd_jass_api_fix;

    const uint32_t hRatf = ObjectCodeHash127a(0x72617466u); // 'ratf'
    const uint32_t hPhea = ObjectCodeHash127a(0x70686561u); // 'phea'
    const uint32_t hI000 = ObjectCodeHash127a(0x49303030u); // 'I000'
    const uint32_t hHfoo = ObjectCodeHash127a(0x68666F6Fu); // 'hfoo'
    const bool hashesExact =
        hRatf == 0x8203FB1Fu &&
        hPhea == 0x3B3B0FA3u &&
        hI000 == 0x461E1119u &&
        hHfoo == 0xA526B637u;

    // Build synthetic table with deliberate hash collision in the same bucket to confirm [node+0x18] == raw_id check.
    MockHashBucket127a buckets[16]{};
    MockHashTable127a table{};
    table.buckets = reinterpret_cast<uintptr_t>(buckets);
    table.mask = 0x0Fu;

    MockHashNode127a decoySameHash{};
    decoySameHash.hash = hRatf;
    decoySameHash.raw_id = 0x72617430u; // 'rat0' (wrong raw_id, same forged hash)

    MockHashNode127a realRatf{};
    realRatf.hash = hRatf;
    realRatf.raw_id = 0x72617466u; // 'ratf'

    decoySameHash.next = reinterpret_cast<uintptr_t>(&realRatf);
    realRatf.next = 0u;
    buckets[hRatf & table.mask].head = reinterpret_cast<uintptr_t>(&decoySameHash);

    const uintptr_t foundRatf = TSHashTableLookupObjectId127a(reinterpret_cast<uintptr_t>(&table), 0x72617466u);
    const uintptr_t missingCollision = TSHashTableLookupObjectId127a(reinterpret_cast<uintptr_t>(&table), 0x72617431u);
    const uintptr_t missingOther = TSHashTableLookupObjectId127a(reinterpret_cast<uintptr_t>(&table), 0x70686561u);

    check(hashesExact &&
          foundRatf == reinterpret_cast<uintptr_t>(&realRatf) &&
          missingCollision == 0u &&
          missingOther == 0u,
        "JA-04: ObjectCodeHash127a matches Game.dll+0x17A710 and TSHashTableLookupObjectId127a verifies [node+0x18]==raw_id across hash collisions");

    if (pe.valid) {
        bool getUnitUiDefOk = false;
        uint32_t refOff = 0;
        if (FindCStringRefInText(pe, "RegisterModel", refOff)) {
            for (size_t i = refOff + 4u; i + 5u <= pe.textSec.size && i < refOff + 0x40u; ++i) {
                if (pe.TextData()[i] == 0xE8u) {
                    int32_t rel = 0;
                    std::memcpy(&rel, pe.TextData() + i + 1u, 4u);
                    const uint32_t target = (pe.imageBase + pe.textSec.rva + static_cast<uint32_t>(i) + 5u) +
                        static_cast<uint32_t>(rel);
                    getUnitUiDefOk = (target == pe.imageBase + 0x327020u);
                    break;
                }
            }
        }
        check(getUnitUiDefOk,
            "JA-04: plugin\\Game.dll (1.27a) RegisterModel anchor resolves GetUnitUIDef (0x327020)");
    }
}

// ============================================================================
// JA-06: UnitUIDef bounds (0x300 bytes = 0xC0 DWORDs) & known string slots
// ============================================================================
static void TestJa06UnitUiDefBounds(void (*check)(bool, const char*), const LoadedGamePe& pe) {
    using namespace yd_jass_api_fix;

    const bool boundsOk =
        kUnitUIDefSizeBytes == 0x300u &&
        kUnitUIDefMaxIndex == 0xC0u &&
        kUnitUIDefArrayMaxIndex == 0xBFu;

    const uint32_t validSlots[] = { 12u, 13u, 14u, 18u, 19u, 20u, 75u, 76u, 77u, 80u };
    const uint32_t invalidSlots[] = { 0u, 1u, 11u, 15u, 17u, 21u, 74u, 78u, 79u, 81u, 191u, 192u, 255u };
    bool slotsOk = true;
    for (uint32_t idx : validSlots) {
        if (!IsKnownUnitUIDefStringSlot(idx)) slotsOk = false;
    }
    for (uint32_t idx : invalidSlots) {
        if (IsKnownUnitUIDefStringSlot(idx)) slotsOk = false;
    }

    check(boundsOk && slotsOk,
        "JA-06: UnitUIDef bounds cap single slots at <0xC0 / arrays at <0xBF and whitelist verified string slots");

    if (pe.valid) {
        // Verify UnitUIDef pool (0x6FBB8090) initialization passes element size 0x300:
        //   68 80 00 00 00  push 0x80
        //   68 00 03 00 00  push 0x300
        //   B9 90 80 BB 6F  mov ecx, 0x6FBB8090
        const uint8_t pat[15] = {
            0x68, 0x80, 0x00, 0x00, 0x00,
            0x68, 0x00, 0x03, 0x00, 0x00,
            0xB9, 0x90, 0x80, 0xBB, 0x6F
        };
        bool foundPoolInit = false;
        const uint8_t* text = pe.TextData();
        for (size_t i = 0; i + sizeof(pat) <= pe.textSec.size; ++i) {
            if (std::memcmp(text + i, pat, sizeof(pat)) == 0) {
                foundPoolInit = true;
                break;
            }
        }
        check(foundPoolInit,
            "JA-06: plugin\\Game.dll (1.27a) confirms UnitUIDef pool (0x6FBB8090) element size is 0x300 bytes");
    }
}

// ============================================================================
// JA-07: Caller-scoped ModifyLife interception (CUnit::Damage return-address range)
// ============================================================================
static void TestJa07CallerScopedModifyLife(void (*check)(bool, const char*), const LoadedGamePe& pe) {
    using namespace yd_jass_api_damage;

    std::vector<uint8_t> synCc(0x300u, 0x90u);
    std::memset(synCc.data(), 0x55, 0x140u);
    synCc[0x140] = 0xCCu; synCc[0x141] = 0xCCu; synCc[0x142] = 0xCCu; synCc[0x143] = 0xCCu;
    std::vector<uint8_t> synNop(0x300u, 0x55u);
    synNop[0x200] = 0x90u; synNop[0x201] = 0x90u; synNop[0x202] = 0x90u; synNop[0x203] = 0x90u;
    std::vector<uint8_t> synFull(0xA00u, 0x55u);

    const bool spanOk =
        ScanDamageFunctionSpanFromBytes(synCc.data(), synCc.size()) == 0x140u &&
        ScanDamageFunctionSpanFromBytes(synNop.data(), synNop.size()) == 0x200u &&
        ScanDamageFunctionSpanFromBytes(synFull.data(), synFull.size()) == 0x900u;

    const uintptr_t kFakeDamageBase = 0x6F67DC40u;
    const size_t kFakeSpan = 0x5DAu;
    const bool rangeOk =
        IsReturnAddressInDamageRange(kFakeDamageBase, kFakeDamageBase, kFakeSpan) &&
        IsReturnAddressInDamageRange(kFakeDamageBase + 0x596u, kFakeDamageBase, kFakeSpan) &&
        IsReturnAddressInDamageRange(kFakeDamageBase + kFakeSpan - 1u, kFakeDamageBase, kFakeSpan) &&
        !IsReturnAddressInDamageRange(kFakeDamageBase - 1u, kFakeDamageBase, kFakeSpan) &&
        !IsReturnAddressInDamageRange(kFakeDamageBase + kFakeSpan, kFakeDamageBase, kFakeSpan) &&
        !IsReturnAddressInDamageRange(0u, kFakeDamageBase, kFakeSpan);

    // End-to-end caller-filter behavior test:
    //   1) SetEventDamage sets 25.0f on damage_info.
    //   2) Unrelated ModifyLife call (e.g. SetUnitState heal inside trigger) from outside CUnit::Damage
    //      must NOT consume rec.amount_applied and must NOT alter its p2 argument.
    //   3) Actual ModifyLife call returning into CUnit::Damage+0x596 consumes rec.amount_applied and applies -25.0f.
    //   4) Any subsequent call does not re-apply once amount_applied is true.
    uint32_t damageInfoBuf[16]{};
    auto toBits = [](float f) noexcept {
        uint32_t u = 0;
        std::memcpy(&u, &f, 4u);
        return u;
    };
    const uint32_t bits100 = toBits(100.0f);
    const uint32_t bits25 = toBits(25.0f);
    const uint32_t bitsHeal50 = toBits(50.0f);
    const uint32_t bitsNeg100 = bits100 ^ 0x80000000u;
    damageInfoBuf[4] = bits100; // +0x10

    std::deque<DamageDataRecord> stack;
    DamageDataRecord rec{};
    rec.target_unit = 0x12340000u;
    rec.damage_info = reinterpret_cast<uintptr_t>(damageInfoBuf);
    stack.push_back(rec);

    const bool setOk = (SetEventDamageData(stack, &bits25) == 1u) &&
        stack.back().amount_modified && !stack.back().amount_applied &&
        damageInfoBuf[4] == bits25;

    uint32_t healArg = bitsHeal50;
    uint32_t scratch = 0;
    const uintptr_t kExternalCaller = 0x6F200100u; // outside [0x6F67DC40, 0x6F67E21A)
    uint32_t* pExternal = PrepareModifyLifeDeltaFromCaller(
        stack, rec.target_unit, &healArg, scratch, kExternalCaller, kFakeDamageBase, kFakeSpan);
    const bool externalIgnored =
        (pExternal == &healArg) && (*pExternal == bitsHeal50) &&
        !stack.back().amount_applied;

    // Simulate engine clobbering damage_info+0x10 before real ModifyLife; external Sync must NOT touch it.
    damageInfoBuf[4] = bits100;
    SyncDamageInfoAfterModifyLifeFromCaller(stack, rec.target_unit, kExternalCaller, kFakeDamageBase, kFakeSpan);
    const bool externalSyncIgnored = (damageInfoBuf[4] == bits100);

    uint32_t dmgArg = bitsNeg100;
    const uintptr_t kDamageCaller = kFakeDamageBase + 0x596u;
    uint32_t* pDamage = PrepareModifyLifeDeltaFromCaller(
        stack, rec.target_unit, &dmgArg, scratch, kDamageCaller, kFakeDamageBase, kFakeSpan);
    const bool damageApplied =
        (pDamage == &scratch) && (*pDamage == (bits25 ^ 0x80000000u)) &&
        stack.back().amount_applied && (damageInfoBuf[4] == bits25);

    damageInfoBuf[4] = bits100;
    SyncDamageInfoAfterModifyLifeFromCaller(stack, rec.target_unit, kDamageCaller, kFakeDamageBase, kFakeSpan);
    const bool damageSynced = (damageInfoBuf[4] == bits25);

    uint32_t secondArg = bitsNeg100;
    uint32_t* pSecond = PrepareModifyLifeDeltaFromCaller(
        stack, rec.target_unit, &secondArg, scratch, kDamageCaller, kFakeDamageBase, kFakeSpan);
    const bool notDoubleApplied = (pSecond == &secondArg);

    check(spanOk && rangeOk && setOk && externalIgnored && externalSyncIgnored &&
          damageApplied && damageSynced && notDoubleApplied,
        "JA-07: caller-scoped ModifyLife filter ignores external callers, preserves amount_applied, and intercepts only CUnit::Damage");

    if (pe.valid) {
        const uint32_t dmgRva = 0x67DC40u;
        const size_t dmgOff = static_cast<size_t>(dmgRva - pe.textSec.rva);
        bool peSpanOk = false;
        if (dmgOff < pe.textSec.size) {
            const size_t scannedSpan = ScanDamageFunctionSpanFromBytes(pe.TextData() + dmgOff, pe.textSec.size - dmgOff);
            const uint32_t dmgVa = pe.imageBase + dmgRva;
            peSpanOk =
                (scannedSpan == 0x5DAu) &&
                IsReturnAddressInDamageRange(pe.imageBase + 0x67E1D6u, dmgVa, scannedSpan) &&
                !IsReturnAddressInDamageRange(pe.imageBase + 0x67E220u, dmgVa, scannedSpan);
        }
        check(peSpanOk,
            "JA-07: plugin\\Game.dll (1.27a) CUnit::Damage (0x67DC40) spans 0x5DA bytes containing ModifyLife ret (0x67E1D6) and excluding adjacent functions");
    }
}

// ============================================================================
// JA-08 / JA-09 / JA-10 / YB-03: lazy AbilDataCacheNode, JPEG clamp, pause guard, C-ABI
// ============================================================================
static void TestJa08Ja09Ja10AndYb03(void (*check)(bool, const char*), const LoadedGamePe& pe) {
    using namespace yd_jass_api_fix;

    // JA-08: synthetic AbilDataCacheNode scanner (unique match vs ambiguous match)
    std::vector<uint8_t> synText(0x200u, 0x90u);
    const uintptr_t baseVa = 0x6F100000u;
    const uintptr_t targetVa = baseVa + 0x150u;
    auto writePattern = [&](size_t off, uintptr_t tgt) {
        synText[off + 0] = 0x8Bu; synText[off + 1] = 0x4Eu; synText[off + 2] = 0x34u;
        synText[off + 3] = 0x33u; synText[off + 4] = 0xD2u; synText[off + 5] = 0xE8u;
        const int32_t rel = static_cast<int32_t>(tgt - (baseVa + off + 10u));
        std::memcpy(synText.data() + off + 6u, &rel, 4u);
        synText[off + 10] = 0x89u; synText[off + 11] = 0x46u; synText[off + 12] = 0x54u;
    };
    writePattern(0x20u, targetVa);
    writePattern(0x60u, targetVa);
    const bool scanUniqueOk = (ScanGetAbilDataCacheNodeFromText(synText.data(), synText.size(), baseVa) == targetVa);
    writePattern(0xA0u, baseVa + 0x180u); // conflicting second target => must reject as ambiguous
    const bool scanAmbigRejected = (ScanGetAbilDataCacheNodeFromText(synText.data(), synText.size(), baseVa) == 0u);

    const bool ja08UnitOk =
        kBuffUbertipMaxLen == 0x3FFu &&
        IsValidChatPlayerId(0u) && IsValidChatPlayerId(15u) &&
        !IsValidChatPlayerId(16u) && !IsValidChatPlayerId(0xFFFFFFFFu) &&
        scanUniqueOk && scanAmbigRejected;

    check(ja08UnitOk,
        "JA-08: Buff ubertip max length is 0x3FF, EXDisplayChat rejects pid>=16, and AbilDataCacheNode scanner rejects ambiguous matches");

    if (pe.valid) {
        const uintptr_t found = ScanGetAbilDataCacheNodeFromText(
            pe.TextData(), pe.textSec.size, pe.imageBase + pe.textSec.rva);
        check(found == static_cast<uintptr_t>(pe.imageBase + 0x68EDF0u),
            "JA-08: plugin\\Game.dll (1.27a) .text scan uniquely resolves GetAbilDataCacheNode (0x68EDF0)");
    }

    // JA-09: JPEG DC/AC Huffman clamping & icon recursion depth
    const bool ja09Ok =
        kMaxIconResolveDepth == 4 &&
        ClampJpegDcDiff(-3000) == -2047 &&
        ClampJpegDcDiff(-2047) == -2047 &&
        ClampJpegDcDiff(0) == 0 &&
        ClampJpegDcDiff(2047) == 2047 &&
        ClampJpegDcDiff(5000) == 2047 &&
        ClampJpegAcCoef(-2048) == -1023 &&
        ClampJpegAcCoef(-1023) == -1023 &&
        ClampJpegAcCoef(123) == 123 &&
        ClampJpegAcCoef(1023) == 1023 &&
        ClampJpegAcCoef(4096) == 1023;
    check(ja09Ok,
        "JA-09: blp_jpeg clamps DC diff to [-2047, 2047], AC coef to [-1023, 1023], and caps chained icon depth at 4");

    // JA-10: EXPauseUnit pause-count underflow guard
    const bool ja10Ok =
        !CanDecrementUnitPauseCount(-1) &&
        !CanDecrementUnitPauseCount(0) &&
        CanDecrementUnitPauseCount(1) &&
        CanDecrementUnitPauseCount(5);
    check(ja10Ok,
        "JA-10: CanDecrementUnitPauseCount prevents negative pause-count underflow on redundant EXPauseUnit(u, false)");

    // YB-03 & existing managed contract verification on dllloader/yd_jass_api/Main.cpp
    std::string jassSrc;
    if (ReadRepoText("dllloader/yd_jass_api/Main.cpp", jassSrc)) {
        const bool yb03Migrated =
            jassSrc.find("../ydbase/ydbase_capi.h") != std::string::npos &&
            jassSrc.find("ydbase_register_game_reset_cb") != std::string::npos &&
            jassSrc.find("ydbase_jass_lookup_function") != std::string::npos &&
            jassSrc.find("register_game_reset_event") == std::string::npos &&
            jassSrc.find("std::function") == std::string::npos &&
            jassSrc.find("japi_func") == std::string::npos;
        const bool contractsPreserved =
            jassSrc.find("HookStormOrdinalIat(hGame, 279,") != std::string::npos &&
            jassSrc.find("MAKEINTRESOURCEA(280)") != std::string::npos &&
            jassSrc.find("search_string(\"RegisterModel\")") != std::string::npos &&
            jassSrc.find("RegisterBuffOnce") != std::string::npos &&
            jassSrc.find("GetItemName") != std::string::npos &&
            jassSrc.find("EtherealDamageBonusAlly") != std::string::npos &&
            jassSrc.find("InGameChatWhat") != std::string::npos &&
            jassSrc.find("_strdup(") == std::string::npos;
        check(yb03Migrated && contractsPreserved,
            "YB-03: yd_jass_api/Main.cpp uses pure C-ABI ydbase_capi.h (zero cross-DLL STL) while preserving all runtime contracts");
    }
}

// ============================================================================
// PP-03 / PP-08 / PP-12: Lock-free trigger cache, transparent icon lookup, positive RTTI cache
// ============================================================================
static void TestPerfJassApiFixes(void (*check)(bool, const char*)) {
    // 1. PP-03: LockFreeVtableTriggerCache + ResolveRealTriggerTargetCached live behavior
    {
        using namespace yd_jass_api_damage;
        LockFreeVtableTriggerCache cache;
        std::mutex mapMutex;
        std::unordered_map<uintptr_t, uintptr_t> realMap;
        std::atomic<uintptr_t> lastReal{ 0 };

        constexpr uintptr_t kFakeDmg = 0x10010000u;
        constexpr uintptr_t kFakeTrg = 0x10020000u;
        constexpr uintptr_t kRealDmg = 0x6F67DC40u;
        constexpr uintptr_t kRealTrg1 = 0x6F67E220u;
        constexpr uintptr_t kRealTrg2 = 0x6F67E500u;

        uintptr_t fakeVtbl1[4]{};
        uintptr_t fakeVtbl2[4]{};
        uintptr_t unit1 = reinterpret_cast<uintptr_t>(&fakeVtbl1[0]);
        uintptr_t unit2 = reinterpret_cast<uintptr_t>(&fakeVtbl2[0]);
        const uintptr_t vtbl1Addr = reinterpret_cast<uintptr_t>(&fakeVtbl1[0]);
        const uintptr_t vtbl2Addr = reinterpret_cast<uintptr_t>(&fakeVtbl2[0]);
        realMap[vtbl1Addr] = kRealTrg1;
        realMap[vtbl2Addr] = kRealTrg2;

        // First call populates lock-free cache from map.
        const uintptr_t first = ResolveRealTriggerTargetCached(
            reinterpret_cast<uintptr_t>(&unit1), kFakeDmg, kFakeTrg, kRealDmg,
            cache, mapMutex, realMap, lastReal);
        const bool cachedAfterFirst = (first == kRealTrg1 && cache.Lookup(vtbl1Addr) == kRealTrg1);

        // Remove from map to prove second lookup hits lock-free cache without touching map.
        realMap.erase(vtbl1Addr);
        const uintptr_t second = ResolveRealTriggerTargetCached(
            reinterpret_cast<uintptr_t>(&unit1), kFakeDmg, kFakeTrg, kRealDmg,
            cache, mapMutex, realMap, lastReal);
        const bool hitWithoutMap = (second == kRealTrg1);

        // Second vtable caches independently; Clear() resets all slots cleanly.
        const uintptr_t other = ResolveRealTriggerTargetCached(
            reinterpret_cast<uintptr_t>(&unit2), kFakeDmg, kFakeTrg, kRealDmg,
            cache, mapMutex, realMap, lastReal);
        cache.Clear();
        const bool clearedOk = (other == kRealTrg2 && cache.Lookup(vtbl1Addr) == 0u && cache.Lookup(vtbl2Addr) == 0u);

        // Self-hook / damage-fn rejection invariants remain enforced even if poisoned into cache.
        cache.Insert(vtbl1Addr, kFakeTrg);
        const uintptr_t rejected = ResolveRealTriggerTargetCached(
            reinterpret_cast<uintptr_t>(&unit1), kFakeDmg, kFakeTrg, kRealDmg,
            cache, mapMutex, realMap, lastReal);

        check(cachedAfterFirst && hitWithoutMap && clearedOk && rejected == 0u,
            "PP-03: LockFreeVtableTriggerCache hits lock-free without map lookup, clears on reset, and rejects forbidden targets");
    }

    // 2. PP-12: PositiveVtableCache + HasMsvcRttiBaseClassCached positive-only caching
    {
        using namespace yd_jass_api_fix;
        MockRttiObjectFixture spellObj{};
        spellObj.Init({ ".?AVCAbilityBolt@@", ".?AVCAbilitySpell@@", ".?AVCAbility@@" });
        MockRttiObjectFixture buffObj{};
        buffObj.Init({ ".?AVCBuffPulseReveal@@", ".?AVCBuff@@", ".?AVCAbility@@" });

        PositiveVtableCache<4u> cache;
        const bool firstPos = HasMsvcRttiBaseClassCached(spellObj.ObjAddr(), ".?AVCAbilitySpell@@", 0u, 0u, cache);
        const bool cachedPos = cache.Contains(spellObj.instanceVptr);
        const bool secondPos = HasMsvcRttiBaseClassCached(spellObj.ObjAddr(), ".?AVCAbilitySpell@@", 0u, 0u, cache);
        const bool negRejected = !HasMsvcRttiBaseClassCached(buffObj.ObjAddr(), ".?AVCAbilitySpell@@", 0u, 0u, cache);
        const bool negNotCached = !cache.Contains(buffObj.instanceVptr);
        const bool badPtrSafe = !HasMsvcRttiBaseClassCached(0u, ".?AVCAbilitySpell@@", 0u, 0u, cache);
        cache.Clear();
        const bool cleared = !cache.Contains(spellObj.instanceVptr);

        check(firstPos && cachedPos && secondPos && negRejected && negNotCached && badPtrSafe && cleared,
            "PP-12: PositiveVtableCache caches verified RTTI vtables only, rejects CBuff/null safely, and clears on reset");
    }

    // 3. Source invariants for PP-03, PP-08, PP-12 in dllloader/yd_jass_api/Main.cpp
    std::string jassSrc;
    if (ReadRepoText("dllloader/yd_jass_api/Main.cpp", jassSrc)) {
        const bool ok =
            jassSrc.find("g_trigger_vtbl_cache") != std::string::npos &&
            jassSrc.find("ResolveRealTriggerTargetCached(") != std::string::npos &&
            jassSrc.find("using is_transparent = void;") != std::string::npos &&
            jassSrc.find("g_icon_count.load(std::memory_order_acquire) == 0u") != std::string::npos &&
            jassSrc.find("IsBlpExtension(") != std::string::npos &&
            jassSrc.find("IsObjectDerivedFromCached(") != std::string::npos &&
            jassSrc.find("g_rtti_effect_image_cache.Clear()") != std::string::npos;
        check(ok,
            "PP-03/08/12: yd_jass_api/Main.cpp wires lock-free trigger cache, atomic empty/non-.blp icon bypass, transparent PathLess, and RTTI caches");
    }
}

// ============================================================================
// M-06: Bounded ButtonIcon synthesis cache & single-SEH string slot reads
// ============================================================================
static void TestM06IconCacheAndSafeStringReads(void (*check)(bool, const char*)) {
    using namespace yd_jass_api_fix;

    // 1. BoundedButtonIconCache: canonical keys, LRU cap (256), overwrite invalidation,
    //    source-dependency invalidation for chained icons, and reset Clear().
    {
        BoundedButtonIconCache cache(kMaxCachedSynthIcons);
        const std::string kUpper = MakeIconSynthCacheKey(
            1, "ReplaceableTextures/CommandButtons/BTNBlend.blp", "A/Ov.blp", "B/Base.blp");
        const std::string kLower = MakeIconSynthCacheKey(
            1, "replaceabletextures\\commandbuttons\\btnblend.blp", "a\\ov.blp", "b\\base.blp");
        const bool keyCanonOk = (kUpper == kLower && cache.Capacity() == 256u);

        cache.Put(kUpper,
            "ReplaceableTextures/CommandButtons/BTNBlend.blp",
            "A/Ov.blp", "B/Base.blp", "BLP1_V1");
        std::string hitVal;
        const bool hitOk = cache.TryGet(kLower, hitVal) && hitVal == "BLP1_V1";

        // Add an unrelated entry and a chained entry depending on BTNBlend.blp as source.
        const std::string kOther = MakeIconSynthCacheKey(0, "DISBTNUnrelated.blp", "BTNUnrelated.blp", "");
        cache.Put(kOther, "DISBTNUnrelated.blp", "BTNUnrelated.blp", "", "BLP1_OTHER");
        const std::string kChained = MakeIconSynthCacheKey(
            0, "DISBTNBlend.blp", "ReplaceableTextures\\CommandButtons\\BTNBlend.blp", "");
        cache.Put(kChained, "DISBTNBlend.blp", "ReplaceableTextures\\CommandButtons\\BTNBlend.blp", "", "BLP1_CHAINED");

        // Re-declaring an unrelated leaf target invalidates only that target, keeping BTNBlend cached.
        cache.InvalidatePath("disbtnunrelated.blp");
        std::string tmp;
        const bool leafInvalidateOk = !cache.TryGet(kOther, tmp) && cache.TryGet(kLower, tmp) && tmp == "BLP1_V1";

        // Re-declaring BTNBlend.blp (which is a source for kChained) clears dependent synthesis entries.
        cache.InvalidatePath("ReplaceableTextures\\CommandButtons\\BTNBlend.blp");
        const bool sourceInvalidateOk = !cache.TryGet(kLower, tmp) && !cache.TryGet(kChained, tmp) && cache.Size() == 0u;

        // Fill beyond capacity (260 entries) and verify strict 256 bound with LRU eviction.
        for (size_t i = 0; i < 256u; ++i) {
            const std::string tgt = "icon_" + std::to_string(i) + ".blp";
            const std::string k = MakeIconSynthCacheKey(0, tgt, "src.blp", "");
            cache.Put(k, tgt, "src.blp", "", "DATA_" + std::to_string(i));
        }
        // Touch icon_0 so it becomes MRU, while icon_1..icon_4 remain LRU victims.
        const std::string k0 = MakeIconSynthCacheKey(0, "icon_0.blp", "src.blp", "");
        const std::string k1 = MakeIconSynthCacheKey(0, "icon_1.blp", "src.blp", "");
        const bool touched0 = cache.TryGet(k0, tmp) && tmp == "DATA_0";
        for (size_t i = 256u; i < 260u; ++i) {
            const std::string tgt = "icon_" + std::to_string(i) + ".blp";
            const std::string k = MakeIconSynthCacheKey(0, tgt, "src.blp", "");
            cache.Put(k, tgt, "src.blp", "", "DATA_" + std::to_string(i));
        }
        const bool lruBoundOk = touched0 &&
            cache.Size() == 256u &&
            cache.TryGet(k0, tmp) && tmp == "DATA_0" &&
            !cache.TryGet(k1, tmp);

        cache.Clear();
        const bool resetClearOk = (cache.Size() == 0u && !cache.TryGet(k0, tmp));

        check(keyCanonOk && hitOk && leafInvalidateOk && sourceInvalidateOk && lruBoundOk && resetClearOk,
            "M-06: BoundedButtonIconCache enforces 256-entry LRU cap, canonicalizes keys, invalidates on overwrite/chained-source change, and clears on reset");
    }

    // 2. SafeProbeReadableByte & SafeReadValidCStringSlot live SEH safety checks (including PAGE_NOACCESS).
    {
        const char* validStr = "HeroTooltip";
        const char* validSlot = validStr;
        const char* nullSlot = nullptr;
        const char* lowSlot = reinterpret_cast<const char*>(static_cast<uintptr_t>(0x1234u));

        const char* outValid = nullptr;
        const char* outNull = reinterpret_cast<const char*>(1);
        const char* outLow = reinterpret_cast<const char*>(1);
        const bool basicOk =
            SafeProbeReadableByte(reinterpret_cast<uintptr_t>(validStr)) &&
            !SafeProbeReadableByte(0u) &&
            !SafeProbeReadableByte(0x100u) &&
            SafeReadValidCStringSlot(reinterpret_cast<uintptr_t>(&validSlot), outValid) &&
            outValid == validStr &&
            !SafeReadValidCStringSlot(reinterpret_cast<uintptr_t>(&nullSlot), outNull) &&
            outNull == nullptr &&
            !SafeReadValidCStringSlot(reinterpret_cast<uintptr_t>(&lowSlot), outLow) &&
            outLow == nullptr;

        bool noAccessSafe = false;
        void* guardedPage = VirtualAlloc(nullptr, 4096u, MEM_COMMIT | MEM_RESERVE, PAGE_NOACCESS);
        if (guardedPage) {
            const char* badPtrSlot = static_cast<const char*>(guardedPage);
            const char* outBad = reinterpret_cast<const char*>(1);
            noAccessSafe =
                !SafeProbeReadableByte(reinterpret_cast<uintptr_t>(guardedPage)) &&
                !SafeReadValidCStringSlot(reinterpret_cast<uintptr_t>(guardedPage), outBad) &&
                outBad == nullptr &&
                !SafeReadValidCStringSlot(reinterpret_cast<uintptr_t>(&badPtrSlot), outBad) &&
                outBad == nullptr;
            VirtualFree(guardedPage, 0u, MEM_RELEASE);
        }

        check(basicOk && noAccessSafe,
            "M-06: SafeProbeReadableByte and SafeReadValidCStringSlot handle valid slots, low/null pointers, and PAGE_NOACCESS cleanly in single SEH frame");
    }

    // 3. Source invariants on dllloader/yd_jass_api/Main.cpp: zero IsBadReadPtr, bounded cache wired & cleared on reset.
    std::string jassSrc;
    if (ReadRepoText("dllloader/yd_jass_api/Main.cpp", jassSrc)) {
        const bool noIsBadReadPtr = (jassSrc.find("IsBadReadPtr") == std::string::npos);
        const bool cacheWired =
            jassSrc.find("BoundedButtonIconCache g_icon_blp_cache") != std::string::npos &&
            jassSrc.find("TryLookupIconEntryAndCache(") != std::string::npos &&
            jassSrc.find("StoreSynthesizedButtonIcon(") != std::string::npos &&
            jassSrc.find("g_icon_blp_cache.InvalidatePath(") != std::string::npos &&
            jassSrc.find("ClearButtonIconSynthCache()") != std::string::npos &&
            jassSrc.find("SafeReadValidCStringSlot(") != std::string::npos &&
            jassSrc.find("SafeProbeReadableByte(") != std::string::npos;
        check(noIsBadReadPtr && cacheWired,
            "M-06: yd_jass_api/Main.cpp eliminates all IsBadReadPtr calls and wires bounded ButtonIcon BLP cache with overwrite/reset invalidation");
    }
}

} // namespace PortFixJassApiTests

void RunPortFixJassApiTests(void (*check)(bool, const char*)) {
    if (!check) return;
    const PortFixJassApiTests::LoadedGamePe pe = PortFixJassApiTests::LoadGameDllReadOnly();
    PortFixJassApiTests::TestJa01UnitFacing(check, pe);
    PortFixJassApiTests::TestJa02AndJa05MsvcRtti(check, pe);
    PortFixJassApiTests::TestJa03EffectSprites(check, pe);
    PortFixJassApiTests::TestJa04ItemHashAndLookup(check, pe);
    PortFixJassApiTests::TestJa06UnitUiDefBounds(check, pe);
    PortFixJassApiTests::TestJa07CallerScopedModifyLife(check, pe);
    PortFixJassApiTests::TestJa08Ja09Ja10AndYb03(check, pe);
    PortFixJassApiTests::TestPerfJassApiFixes(check);
    PortFixJassApiTests::TestM06IconCacheAndSafeStringReads(check);
}
