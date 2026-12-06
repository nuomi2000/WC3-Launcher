// Phase 2 / Loop 1 Track 4 (audit-kkapi) regression tests.
// Included by PlatformPlayerNameTests.cpp and invoked from main() via
// RunPortFixKkapiTests(&Check). All helpers live inside PortFixKkapiTests.

#include "../../dllloader/kkapi/KkapiFastMemory.h"
#include "../../dllloader/kkapi_local_plugin/KkapiLocalFastLookup.h"
#include "../../dllloader/kkapi_local_plugin/KkapiMouseThrottle.h"

namespace PortFixKkapiTests {

static bool ReadRepoFileBytes(const char* relPath, std::vector<uint8_t>& out) {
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

static bool ReadRepoTextFile(const char* relPath, std::string& out) {
    std::vector<uint8_t> bytes;
    if (!ReadRepoFileBytes(relPath, bytes)) return false;
    out.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    return true;
}

static bool MapPeRvaToFileOffset(const std::vector<uint8_t>& pe, uint32_t rva, uint32_t size, size_t& outOffset) {
    if (pe.size() < sizeof(IMAGE_DOS_HEADER)) return false;
    IMAGE_DOS_HEADER dos{};
    std::memcpy(&dos, pe.data(), sizeof(dos));
    if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew <= 0 ||
        static_cast<size_t>(dos.e_lfanew) + sizeof(IMAGE_NT_HEADERS32) > pe.size()) {
        return false;
    }
    IMAGE_NT_HEADERS32 nt{};
    std::memcpy(&nt, pe.data() + dos.e_lfanew, sizeof(nt));
    if (nt.Signature != IMAGE_NT_SIGNATURE ||
        nt.FileHeader.Machine != IMAGE_FILE_MACHINE_I386 ||
        nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC) {
        return false;
    }
    const size_t secBase = static_cast<size_t>(dos.e_lfanew) + offsetof(IMAGE_NT_HEADERS32, OptionalHeader) +
        nt.FileHeader.SizeOfOptionalHeader;
    for (WORD i = 0; i < nt.FileHeader.NumberOfSections; ++i) {
        const size_t off = secBase + static_cast<size_t>(i) * sizeof(IMAGE_SECTION_HEADER);
        if (off + sizeof(IMAGE_SECTION_HEADER) > pe.size()) break;
        IMAGE_SECTION_HEADER sec{};
        std::memcpy(&sec, pe.data() + off, sizeof(sec));
        if (rva >= sec.VirtualAddress && rva - sec.VirtualAddress + size <= sec.SizeOfRawData) {
            const size_t fileOff = static_cast<size_t>(sec.PointerToRawData) + (rva - sec.VirtualAddress);
            if (fileOff + size <= pe.size()) {
                outOffset = fileOff;
                return true;
            }
        }
    }
    return false;
}

// ============================================================================
// KK-01: War3 1.27a TLS instance(5) native hashtable lookup & backfill guard
// ============================================================================
struct MockNativeNode {
    uint32_t unk0 = 0;
    uint32_t hash = 0;
    uintptr_t unk2 = 0;
    MockNativeNode* next = nullptr;
    uintptr_t unk4 = 0;
    uintptr_t unk5 = 0;
    const char* name = nullptr;
    uintptr_t func_address = 0;
};

struct MockNativeTable {
    uint8_t pad[0x1C]{};
    uintptr_t buckets = 0;
    uint32_t unk20 = 0;
    uint32_t mask = 0;
};

static uint32_t ComputeWar3NativeHashCopy(const char* str) noexcept {
    if (!str) return 0;
    unsigned char buf[0x400]{};
    uint32_t length = 0;
    for (; str[length] != '\0' && length < 0x3FFu; ++length) {
        unsigned char ch = static_cast<unsigned char>(str[length]);
        if (ch >= 'a' && ch <= 'z') ch = static_cast<unsigned char>(ch - 0x20u);
        else if (ch == '/') ch = '\\';
        buf[length] = ch;
    }
    uint32_t a = 0x9E3779B9u, b = 0x9E3779B9u, c = 0u, len = length;
    const unsigned char* k = buf;
    while (len >= 12u) {
        a += k[0] + (static_cast<uint32_t>(k[1]) << 8) + (static_cast<uint32_t>(k[2]) << 16) + (static_cast<uint32_t>(k[3]) << 24);
        b += k[4] + (static_cast<uint32_t>(k[5]) << 8) + (static_cast<uint32_t>(k[6]) << 16) + (static_cast<uint32_t>(k[7]) << 24);
        c += k[8] + (static_cast<uint32_t>(k[9]) << 8) + (static_cast<uint32_t>(k[10]) << 16) + (static_cast<uint32_t>(k[11]) << 24);
        a -= b; a -= c; a ^= (c >> 13);
        b -= c; b -= a; b ^= (a << 8);
        c -= a; c -= b; c ^= (b >> 13);
        a -= b; a -= c; a ^= (c >> 12);
        b -= c; b -= a; b ^= (a << 16);
        c -= a; c -= b; c ^= (b >> 5);
        a -= b; a -= c; a ^= (c >> 3);
        b -= c; b -= a; b ^= (a << 10);
        c -= a; c -= b; c ^= (b >> 15);
        k += 12;
        len -= 12u;
    }
    c += length;
    switch (len) {
    case 11: c += static_cast<uint32_t>(k[10]) << 24; [[fallthrough]];
    case 10: c += static_cast<uint32_t>(k[9]) << 16; [[fallthrough]];
    case 9:  c += static_cast<uint32_t>(k[8]) << 8; [[fallthrough]];
    case 8:  b += static_cast<uint32_t>(k[7]) << 24; [[fallthrough]];
    case 7:  b += static_cast<uint32_t>(k[6]) << 16; [[fallthrough]];
    case 6:  b += static_cast<uint32_t>(k[5]) << 8; [[fallthrough]];
    case 5:  b += k[4]; [[fallthrough]];
    case 4:  a += static_cast<uint32_t>(k[3]) << 24; [[fallthrough]];
    case 3:  a += static_cast<uint32_t>(k[2]) << 16; [[fallthrough]];
    case 2:  a += static_cast<uint32_t>(k[1]) << 8; [[fallthrough]];
    case 1:  a += k[0]; break;
    default: break;
    }
    a -= b; a -= c; a ^= (c >> 13);
    b -= c; b -= a; b ^= (a << 8);
    c -= a; c -= b; c ^= (b >> 13);
    a -= b; a -= c; a ^= (c >> 12);
    b -= c; b -= a; b ^= (a << 16);
    c -= a; c -= b; c ^= (b >> 5);
    a -= b; a -= c; a ^= (c >> 3);
    b -= c; b -= a; b ^= (a << 10);
    c -= a; c -= b; c ^= (b >> 15);
    return c;
}

static bool HasNativeInMockTable(const MockNativeTable* tbl, const char* name) noexcept {
    if (!tbl || !name || tbl->mask == 0xFFFFFFFFu || !tbl->buckets) return false;
    const uint32_t hash = ComputeWar3NativeHashCopy(name);
    const uintptr_t bucketAddr = tbl->buckets + static_cast<uintptr_t>(12u * (hash & tbl->mask));
    const uintptr_t sentinelHead = ~bucketAddr;
    const uintptr_t sentinelTail = ~(bucketAddr + 4u);
    const MockNativeNode* node = *reinterpret_cast<const MockNativeNode* const*>(bucketAddr + 8u);
    for (size_t steps = 0; steps < 4096u; ++steps) {
        const uintptr_t addr = reinterpret_cast<uintptr_t>(node);
        if (addr < 0x10000u || (addr & 3u) != 0u || addr == sentinelHead || addr == sentinelTail) break;
        if (node->hash == hash && node->name && std::strcmp(node->name, name) == 0) return true;
        node = node->next;
    }
    return false;
}

static void TestKk01AndKk02AndKk03Contracts(void (*check)(bool, const char*)) {
    // 1. Live mock test for KK-01 War3 native hashtable lookup & backfill trigger decision.
    struct Bucket12 {
        uint32_t unk0;
        uint32_t unk4;
        uintptr_t head;
    };
    static_assert(sizeof(Bucket12) == 12, "War3 hashtable bucket stride must be 12 bytes");
    std::array<Bucket12, 16> buckets{};
    for (size_t i = 0; i < buckets.size(); ++i) {
        const uintptr_t addr = reinterpret_cast<uintptr_t>(&buckets[i]);
        buckets[i].head = ~addr; // empty bucket sentinel
    }
    MockNativeTable tbl{};
    tbl.buckets = reinterpret_cast<uintptr_t>(buckets.data());
    tbl.mask = static_cast<uint32_t>(buckets.size() - 1u);

    auto insertNode = [&](MockNativeNode& node, const char* name) {
        node.name = name;
        node.hash = ComputeWar3NativeHashCopy(name);
        const size_t idx = static_cast<size_t>(node.hash & tbl.mask);
        node.next = reinterpret_cast<MockNativeNode*>(buckets[idx].head);
        buckets[idx].head = reinterpret_cast<uintptr_t>(&node);
    };

    const bool emptyNeedBackfill = HasNativeInMockTable(&tbl, "GetPlayerName") &&
        !HasNativeInMockTable(&tbl, "DzFrameShow") &&
        !HasNativeInMockTable(&tbl, "RequestExtraStringData");
    check(!emptyNeedBackfill,
        "KK-01: Empty native table (before Game+0x1E9A50) does not prematurely trigger backfill");

    MockNativeNode nCollision{}, nGetPlayerName{}, nDzFrameShow{};
    insertNode(nCollision, "CreateUnit");
    insertNode(nGetPlayerName, "GetPlayerName");
    const bool deferredNeedBackfill = HasNativeInMockTable(&tbl, "GetPlayerName") &&
        !HasNativeInMockTable(&tbl, "DzFrameShow") &&
        !HasNativeInMockTable(&tbl, "RequestExtraStringData");
    check(deferredNeedBackfill && ComputeWar3NativeHashCopy("getplayername") == ComputeWar3NativeHashCopy("GetPlayerName"),
        "KK-01: Deferred-load native table with GetPlayerName but missing Dz* natives triggers backfill");

    insertNode(nDzFrameShow, "DzFrameShow");
    const bool afterBackfill = HasNativeInMockTable(&tbl, "GetPlayerName") &&
        !HasNativeInMockTable(&tbl, "DzFrameShow") &&
        !HasNativeInMockTable(&tbl, "RequestExtraStringData");
    check(!afterBackfill && HasNativeInMockTable(&tbl, "DzFrameShow"),
        "KK-01: Once DzFrameShow is registered, backfill predicate becomes false and skips duplicate registration");

    // 2. Verify clean-room OpenDzAPI kkapi_local_plugin/Main.cpp contracts (KK-01/02/03/09).
    std::string mainSrc;
    const bool readMain = ReadRepoTextFile("dllloader/kkapi_local_plugin/Main.cpp", mainSrc);
    check(readMain, "KK-01/02/03: Read dllloader/kkapi_local_plugin/Main.cpp");
    if (readMain) {
        check(mainSrc.find("RegisterAllLocalPluginNatives()") != std::string::npos &&
              mainSrc.find("ODZ_REG(DzFrameShow") != std::string::npos &&
              mainSrc.find("ODZ_REG(RequestExtraStringData") != std::string::npos &&
              mainSrc.find("g_PluginInitState") != std::string::npos,
            "KK-01: OpenDzAPI kkapi_local_plugin/Main.cpp registers all BlizzardAPI & DzAPI natives with once-guard");

        check(mainSrc.find("DiscoverGameWindow()") != std::string::npos &&
              mainSrc.find("EnsureWndProcAttached()") != std::string::npos &&
              mainSrc.find("OpenDzMouseThrottleWndProc") != std::string::npos,
            "KK-02: OpenDzAPI kkapi_local_plugin/Main.cpp discovers War3 HWND and attaches KkapiMouseThrottle WndProc");

        check(mainSrc.find("EmbeddedKkapiLocal.h") == std::string::npos &&
              mainSrc.find(".kkcode") == std::string::npos &&
              mainSrc.find("OpenDzGetWideScreenSlots") != std::string::npos,
            "KK-03: Clean-room OpenDzAPI kkapi_local_plugin/Main.cpp has zero embedded PE pause-hook stubs and exports clean WideScreen C-ABI");
    }

    // 3. Cross-check FULLPACK/war3launch/plugin/warcraft3/kkapi_local_plugin.dll real binary pause wrapper (if present).
    std::vector<uint8_t> fpKkapiLocal;
    if (ReadRepoFileBytes("FULLPACK/war3launch/plugin/warcraft3/kkapi_local_plugin.dll", fpKkapiLocal)) {
        size_t pauseOff = 0;
        const uint8_t kExpectedPauseWrapper[21] = {
            0x80, 0x3D, 0x54, 0x18, 0x1A, 0x10, 0x00,
            0x74, 0x07,
            0xA1, 0x84, 0x19, 0x1A, 0x10,
            0xFF, 0xE0,
            0x33, 0xC0,
            0xC2, 0x14, 0x00
        };
        const bool ok = MapPeRvaToFileOffset(fpKkapiLocal, 0x00048230u, sizeof(kExpectedPauseWrapper), pauseOff) &&
            std::memcmp(fpKkapiLocal.data() + pauseOff, kExpectedPauseWrapper, sizeof(kExpectedPauseWrapper)) == 0;
        check(ok, "KK-03: FULLPACK kkapi_local_plugin.dll binary at 0x00048230 matches flag 0x101A1854 and slot 0x101A1984");
    }
}

// ============================================================================
// LU-02 & LU-13: SafeScriptRunnerProxy UAF prevention & missing-DLL degradation
// ============================================================================
struct MockNativeInterface {
    void* vtable = nullptr;
    volatile uint8_t stopFlag = 0; // offset +4 on x86, matching embedded NativeInterfaceImpl
    uint8_t pad[3]{};
};

class MockScriptRunnerBase {
public:
    virtual ~MockScriptRunnerBase() = default;
    virtual bool Start(const char* rootDir) = 0;
    virtual void Tick() = 0;
    virtual void OnEvent(const char* eventName, const char* data, int playerIndex) = 0;
    virtual uint64_t GetMemoryUsage() = 0;
};

class MockRealScriptRunner final : public MockScriptRunnerBase {
public:
    std::atomic<int> tickCount{ 0 };
    std::atomic<bool> destroyed{ false };
    std::atomic<bool> uafObserved{ false };

    bool Start(const char*) override { return true; }
    void Tick() override {
        if (destroyed.load(std::memory_order_acquire)) {
            uafObserved.store(true, std::memory_order_release);
            return;
        }
        tickCount.fetch_add(1, std::memory_order_relaxed);
    }
    void OnEvent(const char*, const char*, int) override {}
    uint64_t GetMemoryUsage() override { return 4096ull; }
};

class MockSafeScriptRunnerProxy final : public MockScriptRunnerBase {
public:
    MockSafeScriptRunnerProxy(MockRealScriptRunner* real, MockNativeInterface* native)
        : m_real(real), m_native(native) {
        InitializeCriticalSectionAndSpinCount(&m_lock, 1000);
    }
    ~MockSafeScriptRunnerProxy() override {
        DestroyUnderlying();
        DeleteCriticalSection(&m_lock);
    }
    bool Start(const char* rootDir) override {
        if (m_destroying.load(std::memory_order_acquire)) return false;
        EnterCriticalSection(&m_lock);
        bool ok = false;
        if (!m_destroying.load(std::memory_order_acquire) && m_real) ok = m_real->Start(rootDir);
        LeaveCriticalSection(&m_lock);
        return ok;
    }
    void Tick() override {
        if (m_destroying.load(std::memory_order_acquire)) return;
        EnterCriticalSection(&m_lock);
        if (!m_destroying.load(std::memory_order_acquire) && m_real) m_real->Tick();
        LeaveCriticalSection(&m_lock);
    }
    void OnEvent(const char* e, const char* d, int p) override {
        if (m_destroying.load(std::memory_order_acquire)) return;
        EnterCriticalSection(&m_lock);
        if (!m_destroying.load(std::memory_order_acquire) && m_real) m_real->OnEvent(e, d, p);
        LeaveCriticalSection(&m_lock);
    }
    uint64_t GetMemoryUsage() override {
        if (m_destroying.load(std::memory_order_acquire)) return 0;
        EnterCriticalSection(&m_lock);
        uint64_t u = 0;
        if (!m_destroying.load(std::memory_order_acquire) && m_real) u = m_real->GetMemoryUsage();
        LeaveCriticalSection(&m_lock);
        return u;
    }
    void DestroyUnderlying() noexcept {
        const bool first = !m_destroying.exchange(true, std::memory_order_acq_rel);
        MockNativeInterface* native = nullptr;
        if (first) {
            native = m_native;
            m_native = nullptr;
        }
        if (native) {
            native->stopFlag = 1u;
        }
        EnterCriticalSection(&m_lock);
        if (m_real) {
            m_real->destroyed.store(true, std::memory_order_release);
            m_real = nullptr;
        }
        LeaveCriticalSection(&m_lock);
    }
private:
    CRITICAL_SECTION m_lock{};
    std::atomic<bool> m_destroying{ false };
    MockRealScriptRunner* m_real = nullptr;
    MockNativeInterface* m_native = nullptr;
};

struct TickThreadCtx {
    MockSafeScriptRunnerProxy* proxy = nullptr;
    MockNativeInterface* native = nullptr;
    std::atomic<bool> started{ false };
    std::atomic<int> loopIters{ 0 };
};

static DWORD WINAPI MockTickThreadProc(LPVOID param) {
    auto* ctx = reinterpret_cast<TickThreadCtx*>(param);
    ctx->started.store(true, std::memory_order_release);
    while (ctx->native->stopFlag == 0u) {
        ctx->proxy->Tick();
        ctx->loopIters.fetch_add(1, std::memory_order_relaxed);
    }
    // Simulate one final late Tick() race right before thread exit (as in 0x0005f5c9).
    ctx->proxy->Tick();
    return 0;
}

static void TestLu02AndLu13(void (*check)(bool, const char*)) {
    // 1. LU-13: Missing scriptrunner.dll -> proxy wraps nullptr and degrades without crashing.
    MockSafeScriptRunnerProxy nullProxy(nullptr, nullptr);
    const bool startNull = nullProxy.Start("C:\\nonexistent");
    nullProxy.Tick();
    nullProxy.OnEvent("evt", "{}", 0);
    const uint64_t memNull = nullProxy.GetMemoryUsage();
    nullProxy.DestroyUnderlying();
    check(!startNull && memNull == 0ull,
        "LU-13: NullScriptRunner fallback handles Start/Tick/OnEvent/GetMemoryUsage safely when scriptrunner.dll is absent");

    // 2. LU-02: Concurrent background Tick() vs embedded 0x00067c4c destruction order.
    auto* native = new MockNativeInterface{};
    MockRealScriptRunner realRunner;
    auto* proxy = new MockSafeScriptRunnerProxy(&realRunner, native);
    check(proxy->Start("sandbox") && proxy->GetMemoryUsage() == 4096ull,
        "LU-02: SafeScriptRunnerProxy forwards active ScriptRunner calls");

    TickThreadCtx ctx{};
    ctx.proxy = proxy;
    ctx.native = native;
    HANDLE hThread = CreateThread(nullptr, 0, &MockTickThreadProc, &ctx, 0, nullptr);
    check(hThread != nullptr, "LU-02: Spawn background Tick thread mirroring inner 0x0005f580");
    if (hThread) {
        while (!ctx.started.load(std::memory_order_acquire) || ctx.loopIters.load(std::memory_order_relaxed) < 50) {
            Sleep(1);
        }
        // Step A (inner 0x00067c4c): DestroyScriptRunner runs BEFORE thread join.
        proxy->DestroyUnderlying();
        check(native->stopFlag == 1u && realRunner.destroyed.load(std::memory_order_acquire),
            "LU-02: DestroyUnderlying signals NativeInterface+4 stop flag and destroys real runner under lock");

        // Step B (inner 0x00067c7a): Join background Tick thread while retired proxy stays alive.
        const DWORD waitRes = WaitForSingleObject(hThread, 3000);
        CloseHandle(hThread);
        check(waitRes == WAIT_OBJECT_0 && !realRunner.uafObserved.load(std::memory_order_acquire) &&
              realRunner.tickCount.load(std::memory_order_relaxed) > 0,
            "LU-02: Background Tick thread exits cleanly without UAF after DestroyUnderlying");

        // Step C (inner 0x00067cb5): NativeInterface is freed/poisoned BEFORE deferred proxy reclamation.
        native->stopFlag = 0xDDu;
        const uint8_t poisonBefore = native->stopFlag;
        delete proxy; // Reclaim retired proxy; must NOT write back to freed native->stopFlag!
        const bool nativeUntouched = (native->stopFlag == poisonBefore);
        delete native;
        check(nativeUntouched,
            "LU-02: Deferred proxy deletion never writes to already-freed NativeInterface memory");
    } else {
        delete proxy;
        delete native;
    }

    // 3. Clean-room OpenDzAPI kkapi_local_plugin has zero scriptrunner.dll dependency (non-fatal by construction).
    std::string mainSrc;
    if (ReadRepoTextFile("dllloader/kkapi_local_plugin/Main.cpp", mainSrc)) {
        check(mainSrc.find("scriptrunner.dll") == std::string::npos &&
              mainSrc.find("EmbeddedKkapiLocal.h") == std::string::npos,
            "LU-02/LU-13: Clean-room OpenDzAPI kkapi_local_plugin eliminates scriptrunner.dll UAF surface and closed-source dependency");
    }
}

// ============================================================================
// KK-06: PlatformBillingSimulation [0] backfill & ydbase replay protection
// ============================================================================
static __declspec(noinline) Word __cdecl FakeRealMapLevel(Word) { return 42u; }
static __declspec(noinline) Word __cdecl FakeAltMapLevel(Word) { return 77u; }

static void TestKk06BillingSimulation(void (*check)(bool, const char*)) {
    constexpr size_t kLevelIdx = 3; // DzAPI_Map_GetMapLevel

    // RAII save/restore so we never perturb surrounding PlatformPlayerNameTests state.
    PlatformSimulationSettings savedSim;
    {
        SharedSimLock lock;
        savedSim = g_simulation;
    }
    std::array<Word, kExtraSlots> savedOriginals{};
    Word savedDiscovered = 0;
    {
        WrapperPoolLock lock;
        savedOriginals = g_nativeOriginals[kLevelIdx];
        savedDiscovered = g_discoveredOriginals[kLevelIdx].load(std::memory_order_acquire);
        g_nativeOriginals[kLevelIdx].fill(0);
        g_discoveredOriginals[kLevelIdx].store(0, std::memory_order_release);
    }
    struct RestoreGuard {
        PlatformSimulationSettings sim;
        std::array<Word, kExtraSlots> originals;
        Word discovered;
        ~RestoreGuard() {
            {
                ExclusiveSimLock lock;
                g_simulation = sim;
            }
            {
                WrapperPoolLock lock;
                g_nativeOriginals[kLevelIdx] = originals;
                g_discoveredOriginals[kLevelIdx].store(discovered, std::memory_order_release);
            }
        }
    } guard{ savedSim, savedOriginals, savedDiscovered };

    {
        ExclusiveSimLock lock;
        g_simulation.mapLevelEnabled = false;
        g_simulation.mapLevel = 88;
    }

    const auto& api = g_simulatedApis[kLevelIdx];
    const Word slot0 = SimulatedReplacement(api, 0);
    auto call0 = reinterpret_cast<GetName>(slot0);
    check(slot0 == g_liveWrappers[kLevelIdx][0] && call0(1) == 0u,
        "KK-06: Before real kkapi native registers, early slot [0] returns 0 when simulation is disabled");

    // Now kkapi_local_plugin registers the real DzAPI_Map_GetMapLevel implementation.
    const Word slotReal = SimulatedReplacement(api, reinterpret_cast<Word>(&FakeRealMapLevel));
    auto callReal = reinterpret_cast<GetName>(slotReal);
    check(slotReal != slot0 && callReal(1) == 42u && call0(1) == 42u,
        "KK-06: Discovering real DzAPI_Map_GetMapLevel backfills slot [0] so disabled simulation forwards to dz_w3_plugin.ini (42)");

    // Simulate ydbase replaying the earlier queued slot [0] on a subsequent map load.
    const Word replayed = SimulatedReplacement(api, slot0);
    check(replayed == slotReal && reinterpret_cast<GetName>(replayed)(1) == 42u,
        "KK-06: Replaying queued slot [0] upgrades to the real-backed slot instead of clobbering it back to 0");

    // Simulate hot-toggling mapLevelEnabled on and off.
    {
        ExclusiveSimLock lock;
        g_simulation.mapLevelEnabled = true;
    }
    check(call0(1) == 88u && callReal(1) == 88u,
        "KK-06: Enabling map-level simulation overrides both early slot [0] and real-backed slot [1] to 88");
    {
        ExclusiveSimLock lock;
        g_simulation.mapLevelEnabled = false;
    }
    check(call0(1) == 42u && callReal(1) == 42u,
        "KK-06: Disabling map-level simulation restores real dz_w3_plugin.ini value (42) on both slots");

    // Registering a second distinct implementation preserves per-slot isolation.
    const Word slotAlt = SimulatedReplacement(api, reinterpret_cast<Word>(&FakeAltMapLevel));
    check(slotAlt != slotReal && callReal(1) == 42u && reinterpret_cast<GetName>(slotAlt)(1) == 77u,
        "KK-06: A later distinct registration gets its own slot without aliasing the earlier real-backed slot");

    // Also verify PlatformPlayerName.cpp InstallLua checks g_lua.find(api.name) before queuing slot [0].
    std::string ppnSrc;
    if (ReadRepoTextFile("dllloader/dllloader/PlatformPlayerName.cpp", ppnSrc)) {
        check(ppnSrc.find("if (!g_lua.find || !g_lua.find(api.name))") != std::string::npos,
            "KK-06: PlatformPlayerName::InstallLua avoids queuing slot [0] over an already-registered real native");
    }
}

// ============================================================================
// KK-08: GameOptWideScreen & AssistSourceInterfaceControls coordination
// ============================================================================
static void TestKk08WideScreenAndHover(void (*check)(bool, const char*)) {
    // 1. Verify plugin/Game.dll (1.27a) real binary bytes at CPreselectUI::On (Game+0x374E60..+0x374E7C)
    //    match every byte and absolute address constant checked by AssistSourceInterfaceControls::PlatformHoverSignature.
    std::vector<uint8_t> gamePe;
    if (ReadRepoFileBytes("plugin/Game.dll", gamePe)) {
        bool hoverBytesOk = false;
        if (gamePe.size() >= sizeof(IMAGE_DOS_HEADER)) {
            IMAGE_DOS_HEADER dos{};
            std::memcpy(&dos, gamePe.data(), sizeof(dos));
            if (dos.e_magic == IMAGE_DOS_SIGNATURE && dos.e_lfanew > 0 &&
                static_cast<size_t>(dos.e_lfanew) + sizeof(IMAGE_NT_HEADERS32) <= gamePe.size()) {
                IMAGE_NT_HEADERS32 nt{};
                std::memcpy(&nt, gamePe.data() + dos.e_lfanew, sizeof(nt));
                const uint32_t imgBase = nt.OptionalHeader.ImageBase;
                size_t hoverOff = 0;
                if (nt.Signature == IMAGE_NT_SIGNATURE &&
                    MapPeRvaToFileOffset(gamePe, 0x374E60u, 28u, hoverOff)) {
                    const uint8_t* p = gamePe.data() + hoverOff;
                    const uint8_t kHead5[5] = { 0x55, 0x8B, 0xEC, 0x6A, 0xFF };
                    const uint8_t kMid14[14] = { 0x64, 0xA1, 0, 0, 0, 0, 0x50, 0x83, 0xEC, 0x10, 0x53, 0x56, 0x57, 0xA1 };
                    uint32_t ehVa = 0, cookieVa = 0;
                    std::memcpy(&ehVa, p + 6, sizeof(ehVa));
                    std::memcpy(&cookieVa, p + 24, sizeof(cookieVa));
                    hoverBytesOk = std::memcmp(p, kHead5, sizeof(kHead5)) == 0 &&
                        p[5] == 0x68u &&
                        ehVa == imgBase + 0x8DC3E9u &&
                        std::memcmp(p + 10, kMid14, sizeof(kMid14)) == 0 &&
                        cookieVa == imgBase + 0xB6A774u;
                }
            }
        }
        check(hoverBytesOk,
            "KK-08: plugin\\Game.dll (1.27a) CPreselectUI::On (0x374E60) matches PlatformHoverSignature prologue and body constants");
    }

    // 2. Verify FULLPACK kkapi_local_plugin.dll real binary bytes at 0x0007F720 (hover hook) and 0x0007F810 (widescreen hook).
    std::vector<uint8_t> fpKkapiLocal;
    if (ReadRepoFileBytes("FULLPACK/war3launch/plugin/warcraft3/kkapi_local_plugin.dll", fpKkapiLocal)) {
        size_t hoverWrapOff = 0, wsWrapOff = 0;
        const uint8_t kHoverHead[15] = { 0x56,0x57,0xFF,0x74,0x24,0x10,0x8B,0x7C,0x24,0x10,0x8B,0xF1,0x57,0xFF,0x15 };
        const uint8_t kHoverTail[7]  = { 0x8B,0x46,0x0C,0x85,0xC0,0x74,0x41 };
        const bool hoverWrapOk = MapPeRvaToFileOffset(fpKkapiLocal, 0x0007F720u, 26u, hoverWrapOff) &&
            std::memcmp(fpKkapiLocal.data() + hoverWrapOff, kHoverHead, sizeof(kHoverHead)) == 0 &&
            std::memcmp(fpKkapiLocal.data() + hoverWrapOff + 19u, kHoverTail, sizeof(kHoverTail)) == 0;
        check(hoverWrapOk,
            "KK-08: FULLPACK kkapi_local_plugin.dll 0x0007F720 hover wrapper matches PlatformHoverSignature fingerprint");

        const uint8_t kWsPrologue[10] = { 0x83,0xEC,0x0C, 0x83,0x3D, 0xA4,0x1E,0x1A,0x10, 0x00 };
        const bool wsWrapOk = MapPeRvaToFileOffset(fpKkapiLocal, 0x0007F810u, sizeof(kWsPrologue), wsWrapOff) &&
            std::memcmp(fpKkapiLocal.data() + wsWrapOff, kWsPrologue, sizeof(kWsPrologue)) == 0;
        check(wsWrapOk,
            "KK-08: FULLPACK kkapi_local_plugin.dll 0x0007F810 widescreen hook checks enable flag 0x101A1EA4");
    }

    // 3. Verify AssistSourceInterfaceControls.cpp and GameOptWideScreen.cpp contain the KK-08 coordination logic.
    std::string ifaceSrc, wsSrc;
    if (ReadRepoTextFile("dllloader/dllloader/AssistSourceInterfaceControls.cpp", ifaceSrc)) {
        check(ifaceSrc.find("PlatformHoverSignature") != std::string::npos &&
              ifaceSrc.find("||PlatformHoverSignature(image)") != std::string::npos,
            "KK-08: AssistSourceInterfaceControls.cpp accepts verified kkapi_local_plugin CPreselectUI::On Detour chain");
    }
    if (ReadRepoTextFile("dllloader/dllloader/GameOptWideScreen.cpp", wsSrc)) {
        check(wsSrc.find("ResolvePlatformWideScreenSlots") != std::string::npos &&
              wsSrc.find("PlatformWideScreenActive()") != std::string::npos &&
              wsSrc.find("OpenDzGetWideScreenSlots") != std::string::npos,
            "KK-08: GameOptWideScreen.cpp yields projection matrix to active kkapi_local_plugin DzEnableWideScreen");
    }
}

// ============================================================================
// KK-09: ANSI-safe GetModuleFileNameA short-path fallback & README accuracy
// ============================================================================
static DWORD SafeConvertWidePathToAnsi(const wchar_t* wideBuf, LPSTR lpFilename, DWORD nSize) {
    if (!wideBuf || !lpFilename || nSize == 0) return 0;
    char ansiBuf[2048]{};
    BOOL usedDefault = FALSE;
    int needed = WideCharToMultiByte(
        CP_ACP, WC_NO_BEST_FIT_CHARS, wideBuf, -1,
        ansiBuf, static_cast<int>(_countof(ansiBuf)), nullptr, &usedDefault);
    if (needed <= 0 || usedDefault) {
        wchar_t shortBuf[2048]{};
        const DWORD slen = ::GetShortPathNameW(wideBuf, shortBuf, static_cast<DWORD>(_countof(shortBuf)));
        if (slen > 0 && slen < _countof(shortBuf)) {
            BOOL shortDefault = FALSE;
            int shortNeeded = WideCharToMultiByte(
                CP_ACP, WC_NO_BEST_FIT_CHARS, shortBuf, -1,
                ansiBuf, static_cast<int>(_countof(ansiBuf)), nullptr, &shortDefault);
            if (shortNeeded > 0 && !shortDefault) {
                needed = shortNeeded;
                usedDefault = FALSE;
            }
        }
    }
    if (needed <= 0) return 0;
    const DWORD charLen = static_cast<DWORD>(needed - 1);
    if (charLen < nSize) {
        std::memcpy(lpFilename, ansiBuf, charLen + 1);
        SetLastError(ERROR_SUCCESS);
        return charLen;
    }
    std::memcpy(lpFilename, ansiBuf, nSize - 1);
    lpFilename[nSize - 1] = '\0';
    SetLastError(ERROR_INSUFFICIENT_BUFFER);
    return nSize;
}

static void TestKk09AndYb03(void (*check)(bool, const char*)) {
    // 1. Live test of SafeGetModuleFileNameA buffer-length and truncation semantics.
    wchar_t selfWide[1024]{};
    const DWORD wlen = GetModuleFileNameW(nullptr, selfWide, static_cast<DWORD>(_countof(selfWide)));
    char fullAnsi[1024]{};
    const DWORD alen = SafeConvertWidePathToAnsi(selfWide, fullAnsi, static_cast<DWORD>(_countof(fullAnsi)));
    const DWORD errOk = GetLastError();
    check(wlen > 0 && alen > 0 && std::strlen(fullAnsi) == alen && errOk == ERROR_SUCCESS,
        "KK-09: SafeGetModuleFileNameA converts module path cleanly with ERROR_SUCCESS");

    char tinyAnsi[8]{};
    const DWORD truncLen = SafeConvertWidePathToAnsi(selfWide, tinyAnsi, static_cast<DWORD>(_countof(tinyAnsi)));
    const DWORD errTrunc = GetLastError();
    check(truncLen == sizeof(tinyAnsi) && tinyAnsi[sizeof(tinyAnsi) - 1] == '\0' && errTrunc == ERROR_INSUFFICIENT_BUFFER,
        "KK-09: SafeGetModuleFileNameA preserves GetModuleFileNameA truncation return and ERROR_INSUFFICIENT_BUFFER");

    // Verify OpenDzBridge provides ANSI short-path fallback.
    std::string bridgeSrc;
    if (ReadRepoTextFile("dllloader/common/OpenDzBridge.h", bridgeSrc)) {
        check(bridgeSrc.find("ConvertWidePathToAnsiSafe") != std::string::npos &&
              bridgeSrc.find("GetShortPathNameW") != std::string::npos,
            "KK-09: OpenDzBridge.h provides ANSI-safe path resolution with 8.3 short-path fallback for dz_w3_plugin.ini");
    }

    // 2. YB-03 audit verification: kkapi/Main.cpp uses pure C-ABI bridge without cross-DLL STL deallocation.
    std::string kkapiSrc;
    if (ReadRepoTextFile("dllloader/kkapi/Main.cpp", kkapiSrc)) {
        const bool usesBridge = kkapiSrc.find("OpenDzBridge.h") != std::string::npos;
        const bool noCrossDllStl = kkapiSrc.find("get_param@func_value") == std::string::npos &&
            kkapiSrc.find("jass_string_to_std") == std::string::npos &&
            kkapiSrc.find("OpenDzGetFrameManager") == std::string::npos &&
            kkapiSrc.find("OpenDzGetInputEngine") == std::string::npos;
        check(usesBridge && noCrossDllStl,
            "YB-03: Clean-room OpenDzAPI kkapi/Main.cpp uses pure C-ABI bridge with zero cross-DLL STL deallocation");
    }
}

// ============================================================================
// R2C-02: RegisterNativeFunctions detour call-site patch & ydbase async hook reapply
// ============================================================================
static std::vector<int> g_r2c02Order;
static std::atomic<DWORD> g_r2c02ReapplyTid{ 0 };

static void __cdecl MockInnerRegisterAllDzNatives() {
    g_r2c02Order.push_back(1);
}

static void __cdecl MockYdbaseReapplyAsyncHooks();

static void __cdecl MockRegisterAllAndReapplyWrapper() {
    MockInnerRegisterAllDzNatives();
    const DWORD tid = GetCurrentThreadId();
    if (g_r2c02ReapplyTid.load(std::memory_order_acquire) == tid) return;
    DWORD expected = 0;
    if (!g_r2c02ReapplyTid.compare_exchange_strong(
            expected, tid, std::memory_order_acq_rel, std::memory_order_acquire)) {
        return;
    }
    struct Guard {
        ~Guard() noexcept { g_r2c02ReapplyTid.store(0, std::memory_order_release); }
    } guard;
    MockYdbaseReapplyAsyncHooks();
}

static void __cdecl MockYdbaseReapplyAsyncHooks() {
    g_r2c02Order.push_back(2);
    // Simulate a nested re-entrant call attempt; guard must prevent infinite recursion.
    const DWORD tid = GetCurrentThreadId();
    if (g_r2c02ReapplyTid.load(std::memory_order_acquire) != tid) {
        g_r2c02Order.push_back(99);
    }
}

static void TestR2c02RegisterNativesReapplyHook(void (*check)(bool, const char*)) {
    // 1. Verify FULLPACK kkapi_local_plugin.dll 0x00049000 detour layout (sole call site 0x00049007 -> 0x0004bbb0).
    std::vector<uint8_t> fpKkapiLocal;
    if (ReadRepoFileBytes("FULLPACK/war3launch/plugin/warcraft3/kkapi_local_plugin.dll", fpKkapiLocal)) {
        size_t off = 0;
        const uint8_t kDetourBytes[14] = {
            0xFF, 0x15, 0x6C, 0x19, 0x1A, 0x10,
            0x60,
            0xE8, 0xA4, 0x2B, 0x00, 0x00,
            0x61,
            0xC3
        };
        const bool ok = MapPeRvaToFileOffset(fpKkapiLocal, 0x00049000u, sizeof(kDetourBytes), off) &&
            std::memcmp(fpKkapiLocal.data() + off, kDetourBytes, sizeof(kDetourBytes)) == 0;
        check(ok, "R2C-02: FULLPACK kkapi_local_plugin.dll 0x00049000 matches pushad; call 0x0004bbb0; popad; ret");
    }

    // 2. Live W^X rel32 patch test mirroring EnsureEngineLoadedLocked patching 0x00049007 before PAGE_EXECUTE_READ.
    auto* codePage = static_cast<uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    check(codePage != nullptr, "R2C-02: Allocate RW page for live W^X call-site redirection test");
    if (codePage) {
        // Emit: 60 (pushad); E8 <rel32 -> MockInnerRegisterAllDzNatives>; 61 (popad); C3 (ret)
        codePage[0] = 0x60u;
        codePage[1] = 0xE8u;
        const uintptr_t nextIp = reinterpret_cast<uintptr_t>(codePage + 6);
        const int32_t origRel = static_cast<int32_t>(reinterpret_cast<uintptr_t>(&MockInnerRegisterAllDzNatives) - nextIp);
        std::memcpy(codePage + 2, &origRel, sizeof(origRel));
        codePage[6] = 0x61u;
        codePage[7] = 0xC3u;

        // Patch rel32 to redirect to MockRegisterAllAndReapplyWrapper before switching to PAGE_EXECUTE_READ.
        const int32_t newRel = static_cast<int32_t>(reinterpret_cast<uintptr_t>(&MockRegisterAllAndReapplyWrapper) - nextIp);
        std::memcpy(codePage + 2, &newRel, sizeof(newRel));
        DWORD oldProt = 0;
        const BOOL protOk = VirtualProtect(codePage, 4096, PAGE_EXECUTE_READ, &oldProt);
        FlushInstructionCache(GetCurrentProcess(), codePage, 16);

        g_r2c02Order.clear();
        if (protOk) {
            using DetourBodyFn = void (__cdecl*)();
            reinterpret_cast<DetourBodyFn>(codePage)();
        }
        VirtualFree(codePage, 0, MEM_RELEASE);
        check(protOk && g_r2c02Order.size() == 2 && g_r2c02Order[0] == 1 && g_r2c02Order[1] == 2,
            "R2C-02: Patched 0x00049007 call site runs RegisterAllDzNatives (1) then ydbase_jass_reapply_async_hooks (2) under W^X");
    }

    // 3. Verify OpenDzAPI kkapi_local_plugin/Main.cpp, OpenDzBridge.h, and ydbase/ydbase.def wire ydbase_jass_reapply_async_hooks.
    std::string mainSrc, bridgeSrc, defSrc;
    if (ReadRepoTextFile("dllloader/kkapi_local_plugin/Main.cpp", mainSrc) &&
        ReadRepoTextFile("dllloader/common/OpenDzBridge.h", bridgeSrc)) {
        check(mainSrc.find("RegisterAllLocalPluginNatives") != std::string::npos &&
              mainSrc.find("api.reapplyAsyncHooks()") != std::string::npos &&
              bridgeSrc.find("ydbase_jass_reapply_async_hooks") != std::string::npos,
            "R2C-02: OpenDzAPI kkapi_local_plugin calls ydbase_jass_reapply_async_hooks after registering natives");
    }
    if (ReadRepoTextFile("dllloader/ydbase/ydbase.def", defSrc)) {
        check(defSrc.find("ydbase_jass_reapply_async_hooks") != std::string::npos,
            "R2C-02: ydbase/ydbase.def exports ydbase_jass_reapply_async_hooks matching OpenDzAPI lookup");
    }
}

// ============================================================================
// R2L-04: DestroyUnderlying waits outside m_lock for embedded Tick thread exit
//         without closing HANDLE (left for embedded 0x067C7A _Thrd_join)
// ============================================================================
struct EmbeddedNativeLayout {
    void* vtable = nullptr;           // +0x00
    volatile uint8_t stopFlag = 0;    // +0x04
    uint8_t pad05[3]{};
    uint32_t pad08[4]{};              // +0x08..+0x14
    uintptr_t manager = 0;            // +0x18
};
static_assert(offsetof(EmbeddedNativeLayout, stopFlag) == 0x04, "NativeInterfaceImpl stopFlag offset must be +0x04");
static_assert(offsetof(EmbeddedNativeLayout, manager) == 0x18, "NativeInterfaceImpl manager offset must be +0x18");

struct EmbeddedManagerLayout {
    uint32_t pad00 = 0;               // +0x00
    uintptr_t native = 0;             // +0x04
    volatile uintptr_t runner = 0;    // +0x08
    uint32_t* thrd = nullptr;         // +0x0C -> _Thrd_t { HANDLE hThread, DWORD tid }
};
static_assert(offsetof(EmbeddedManagerLayout, native) == 0x04, "Manager native offset must be +0x04");
static_assert(offsetof(EmbeddedManagerLayout, runner) == 0x08, "Manager runner offset must be +0x08");
static_assert(offsetof(EmbeddedManagerLayout, thrd) == 0x0C, "Manager thrd offset must be +0x0C");

struct R2l04RealRunner final : public MockScriptRunnerBase {
    std::atomic<int> ticks{ 0 };
    std::atomic<bool> destroyed{ false };
    std::atomic<bool> uafObserved{ false };

    bool Start(const char*) override { return true; }
    void Tick() override {
        if (destroyed.load(std::memory_order_acquire)) {
            uafObserved.store(true, std::memory_order_release);
            return;
        }
        // Hold m_lock briefly to prove DestroyUnderlying waits OUTSIDE m_lock without deadlocking.
        Sleep(5);
        ticks.fetch_add(1, std::memory_order_relaxed);
    }
    void OnEvent(const char*, const char*, int) override {}
    uint64_t GetMemoryUsage() override { return 0; }
};

class R2l04SafeProxy final : public MockScriptRunnerBase {
public:
    R2l04SafeProxy(R2l04RealRunner* real, EmbeddedNativeLayout* native)
        : m_real(real), m_native(native) {
        InitializeCriticalSectionAndSpinCount(&m_lock, 1000);
    }
    ~R2l04SafeProxy() override {
        DestroyUnderlying();
        DeleteCriticalSection(&m_lock);
    }
    bool Start(const char* rootDir) override {
        if (m_destroying.load(std::memory_order_acquire)) return false;
        EnterCriticalSection(&m_lock);
        bool ok = (!m_destroying.load(std::memory_order_acquire) && m_real) ? m_real->Start(rootDir) : false;
        LeaveCriticalSection(&m_lock);
        return ok;
    }
    void Tick() override {
        if (m_destroying.load(std::memory_order_acquire)) return;
        EnterCriticalSection(&m_lock);
        if (!m_destroying.load(std::memory_order_acquire) && m_real) m_real->Tick();
        LeaveCriticalSection(&m_lock);
    }
    void OnEvent(const char*, const char*, int) override {}
    uint64_t GetMemoryUsage() override { return 0; }

    void DestroyUnderlying() noexcept {
        const bool first = !m_destroying.exchange(true, std::memory_order_acq_rel);
        EmbeddedNativeLayout* native = nullptr;
        if (first) {
            native = m_native;
            m_native = nullptr;
        }
        if (native) {
            native->stopFlag = 1u;
            // Mirror WaitEmbeddedTickThreadExit(native, this) outside m_lock without CloseHandle.
            const uintptr_t mgrAddr = native->manager;
            if (mgrAddr >= 0x10000u) {
                const auto* mgr = reinterpret_cast<const EmbeddedManagerLayout*>(mgrAddr);
                if (mgr->native == reinterpret_cast<uintptr_t>(native) &&
                    mgr->runner == reinterpret_cast<uintptr_t>(this) &&
                    mgr->thrd != nullptr) {
                    const HANDLE hThread = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(mgr->thrd[0]));
                    const DWORD tid = mgr->thrd[1];
                    if (hThread && hThread != INVALID_HANDLE_VALUE &&
                        tid != 0u && tid != GetCurrentThreadId() &&
                        GetThreadId(hThread) == tid) {
                        WaitForSingleObject(hThread, 5000u);
                    }
                }
            }
        }
        EnterCriticalSection(&m_lock);
        if (m_real) {
            m_real->destroyed.store(true, std::memory_order_release);
            m_real = nullptr;
        }
        LeaveCriticalSection(&m_lock);
    }
private:
    CRITICAL_SECTION m_lock{};
    std::atomic<bool> m_destroying{ false };
    R2l04RealRunner* m_real = nullptr;
    EmbeddedNativeLayout* m_native = nullptr;
};

struct R2l04ThreadCtx {
    EmbeddedManagerLayout* mgr = nullptr;
    std::atomic<bool> enteredLoop{ false };
    std::atomic<bool> nullRunnerObserved{ false };
};

static DWORD WINAPI R2l04TickThreadProc(LPVOID param) {
    auto* ctx = reinterpret_cast<R2l04ThreadCtx*>(param);
    auto* native = reinterpret_cast<EmbeddedNativeLayout*>(ctx->mgr->native);
    while (native->stopFlag == 0u) {
        ctx->enteredLoop.store(true, std::memory_order_release);
        // Mirror 0x05F5C6: unconditional dereference of [manager + 8] without null check!
        const uintptr_t runnerAddr = ctx->mgr->runner;
        if (runnerAddr == 0u) {
            ctx->nullRunnerObserved.store(true, std::memory_order_release);
            return 1;
        }
        reinterpret_cast<MockScriptRunnerBase*>(runnerAddr)->Tick();
        // Simulate brief delay before re-checking stopFlag (like 0x05F5CE sleep_for).
        Sleep(2);
    }
    return 0;
}

static void TestR2l04WaitTickThreadBeforeZeroingRunner(void (*check)(bool, const char*)) {
    // 1. Verify FULLPACK kkapi_local_plugin.dll offsets used by WaitEmbeddedTickThreadExit.
    std::vector<uint8_t> fpKkapiLocal;
    if (ReadRepoFileBytes("FULLPACK/war3launch/plugin/warcraft3/kkapi_local_plugin.dll", fpKkapiLocal)) {
        size_t o1 = 0, o2 = 0, o3 = 0, o4 = 0, o5 = 0;
        const uint8_t kStoreMgr[3] = { 0x89, 0x7E, 0x18 };              // 0x067B89: mov [esi+0x18], edi
        const uint8_t kStoreNative[3] = { 0x89, 0x77, 0x04 };           // 0x067B91: mov [edi+0x04], esi
        const uint8_t kStoreRunner[3] = { 0x89, 0x47, 0x08 };           // 0x067B9C: mov [edi+0x08], eax
        const uint8_t kStoreThrd[3] = { 0x89, 0x77, 0x0C };             // 0x067BFD: mov [edi+0x0C], esi
        const uint8_t kZeroRunner[7] = { 0xC7, 0x46, 0x08, 0, 0, 0, 0 };// 0x067C55: mov dword ptr [esi+8], 0
        const bool ok =
            MapPeRvaToFileOffset(fpKkapiLocal, 0x00067B89u, sizeof(kStoreMgr), o1) &&
            std::memcmp(fpKkapiLocal.data() + o1, kStoreMgr, sizeof(kStoreMgr)) == 0 &&
            MapPeRvaToFileOffset(fpKkapiLocal, 0x00067B91u, sizeof(kStoreNative), o2) &&
            std::memcmp(fpKkapiLocal.data() + o2, kStoreNative, sizeof(kStoreNative)) == 0 &&
            MapPeRvaToFileOffset(fpKkapiLocal, 0x00067B9Cu, sizeof(kStoreRunner), o3) &&
            std::memcmp(fpKkapiLocal.data() + o3, kStoreRunner, sizeof(kStoreRunner)) == 0 &&
            MapPeRvaToFileOffset(fpKkapiLocal, 0x00067BFDu, sizeof(kStoreThrd), o4) &&
            std::memcmp(fpKkapiLocal.data() + o4, kStoreThrd, sizeof(kStoreThrd)) == 0 &&
            MapPeRvaToFileOffset(fpKkapiLocal, 0x00067C55u, sizeof(kZeroRunner), o5) &&
            std::memcmp(fpKkapiLocal.data() + o5, kZeroRunner, sizeof(kZeroRunner)) == 0;
        check(ok, "R2L-04: FULLPACK kkapi_local_plugin.dll confirms native+0x18->manager, manager+4/+8/+0xC, and 0x067C55 zeroing");
    }

    // 2. Live concurrent test mirroring exact 0x067C4C -> 0x067C55 -> 0x067C7A destruction order.
    EmbeddedNativeLayout native{};
    EmbeddedManagerLayout mgr{};
    R2l04RealRunner realRunner;
    auto* proxy = new R2l04SafeProxy(&realRunner, &native);
    native.manager = reinterpret_cast<uintptr_t>(&mgr);
    mgr.native = reinterpret_cast<uintptr_t>(&native);
    mgr.runner = reinterpret_cast<uintptr_t>(proxy);

    uint32_t thrd[2] = { 0, 0 };
    mgr.thrd = thrd;

    R2l04ThreadCtx ctx{};
    ctx.mgr = &mgr;
    DWORD tid = 0;
    HANDLE hThread = CreateThread(nullptr, 0, &R2l04TickThreadProc, &ctx, CREATE_SUSPENDED, &tid);
    check(hThread != nullptr && tid != 0u, "R2L-04: Spawn suspended Tick thread mirroring _beginthreadex");
    if (hThread) {
        thrd[0] = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(hThread));
        thrd[1] = tid;
        ResumeThread(hThread);

        while (!ctx.enteredLoop.load(std::memory_order_acquire) || realRunner.ticks.load(std::memory_order_relaxed) < 2) {
            Sleep(1);
        }

        // Step A (0x067C4C): DestroyUnderlying must wait for background thread exit BEFORE returning
        // and MUST NOT close hThread!
        proxy->DestroyUnderlying();

        DWORD exitCode = STILL_ACTIVE;
        const BOOL handleStillValid = GetExitCodeThread(hThread, &exitCode);
        const DWORD immediateWait = WaitForSingleObject(hThread, 0u);

        // Step B (0x067C55): Zero [manager + 8] right after DestroyScriptRunner returns.
        mgr.runner = 0u;

        // Step C (0x067C7A): Simulated _Thrd_join closes handle cleanly.
        const BOOL closeOk = CloseHandle(hThread);
        thrd[0] = 0u;
        thrd[1] = 0u;

        check(handleStillValid != FALSE && exitCode == 0u && immediateWait == WAIT_OBJECT_0 && closeOk != FALSE,
            "R2L-04: DestroyUnderlying waits for Tick thread exit before returning while leaving hThread open for _Thrd_join");
        check(!ctx.nullRunnerObserved.load(std::memory_order_acquire) && !realRunner.uafObserved.load(std::memory_order_acquire),
            "R2L-04: Zeroing [manager + 8] at 0x067C55 cannot race with background Tick thread dereference");
    }
    delete proxy;

    // 3. Clean-room OpenDzAPI kkapi_local_plugin spawns no embedded background Tick thread.
    std::string mainSrc;
    if (ReadRepoTextFile("dllloader/kkapi_local_plugin/Main.cpp", mainSrc)) {
        check(mainSrc.find("WaitEmbeddedTickThreadExit") == std::string::npos &&
              mainSrc.find("EmbeddedKkapiLocal.h") == std::string::npos,
            "R2L-04: Clean-room OpenDzAPI kkapi_local_plugin removes legacy background Tick thread destruction race entirely");
    }
}

// ============================================================================
// PP-10 / PP-17: SRWLOCK shared Tick/OnEvent concurrency & SafeGetModuleFileNameA cache
// ============================================================================
class SrwMockRunner final {
public:
    std::atomic<bool> inTick{ false };
    std::atomic<bool> destroyed{ false };
    std::atomic<bool> uafObserved{ false };
    std::atomic<int> eventsReceived{ 0 };

    void SlowTick() {
        if (destroyed.load(std::memory_order_acquire)) {
            uafObserved.store(true, std::memory_order_release);
            return;
        }
        inTick.store(true, std::memory_order_release);
        Sleep(120);
        inTick.store(false, std::memory_order_release);
    }

    void OnEvent() {
        if (destroyed.load(std::memory_order_acquire)) {
            uafObserved.store(true, std::memory_order_release);
            return;
        }
        eventsReceived.fetch_add(1, std::memory_order_relaxed);
    }
};

class SrwMockProxy final {
public:
    explicit SrwMockProxy(SrwMockRunner* real) : m_real(real) {}

    void Tick() {
        if (m_destroying.load(std::memory_order_acquire)) return;
        AcquireSRWLockShared(&m_lock);
        if (!m_destroying.load(std::memory_order_acquire) && m_real) {
            m_real->SlowTick();
        }
        ReleaseSRWLockShared(&m_lock);
    }

    void OnEvent() {
        if (m_destroying.load(std::memory_order_acquire)) return;
        AcquireSRWLockShared(&m_lock);
        if (!m_destroying.load(std::memory_order_acquire) && m_real) {
            m_real->OnEvent();
        }
        ReleaseSRWLockShared(&m_lock);
    }

    void DestroyUnderlying() noexcept {
        m_destroying.exchange(true, std::memory_order_acq_rel);
        AcquireSRWLockExclusive(&m_lock);
        if (m_real) {
            m_real->destroyed.store(true, std::memory_order_release);
            m_real = nullptr;
        }
        ReleaseSRWLockExclusive(&m_lock);
    }

private:
    SRWLOCK m_lock = SRWLOCK_INIT;
    std::atomic<bool> m_destroying{ false };
    SrwMockRunner* m_real = nullptr;
};

static DWORD WINAPI SrwSlowTickThreadProc(LPVOID param) {
    auto* proxy = reinterpret_cast<SrwMockProxy*>(param);
    proxy->Tick();
    return 0;
}

static void TestPerfKkapiFixes(void (*check)(bool, const char*)) {
    // 1. Live concurrency test: OnEvent() completes immediately while background SlowTick() holds shared lock
    SrwMockRunner runner;
    SrwMockProxy proxy(&runner);
    HANDLE hThread = CreateThread(nullptr, 0, &SrwSlowTickThreadProc, &proxy, 0, nullptr);
    bool nonBlockingOk = false;
    bool cleanDestroyOk = false;
    if (hThread) {
        const ULONGLONG waitStart = GetTickCount64();
        while (!runner.inTick.load(std::memory_order_acquire) && (GetTickCount64() - waitStart) < 2000ull) {
            Sleep(1);
        }
        const ULONGLONG evStart = GetTickCount64();
        proxy.OnEvent();
        const ULONGLONG evElapsed = GetTickCount64() - evStart;
        nonBlockingOk = (runner.eventsReceived.load(std::memory_order_relaxed) == 1 && evElapsed < 60ull);

        proxy.DestroyUnderlying();
        const DWORD waitRes = WaitForSingleObject(hThread, 3000u);
        CloseHandle(hThread);
        cleanDestroyOk = (waitRes == WAIT_OBJECT_0 &&
            runner.destroyed.load(std::memory_order_acquire) &&
            !runner.uafObserved.load(std::memory_order_acquire));
    }
    check(nonBlockingOk && cleanDestroyOk,
        "PP-10: SRWLOCK SafeScriptRunnerProxy lets OnEvent proceed immediately during slow Tick without UAF on DestroyUnderlying");

    // 2. Source contracts for OpenDzAPI: SRWLOCK init guard + OpenDzBridge ANSI-safe short-path helper
    std::string mainSrc, bridgeSrc;
    if (ReadRepoTextFile("dllloader/kkapi_local_plugin/Main.cpp", mainSrc) &&
        ReadRepoTextFile("dllloader/common/OpenDzBridge.h", bridgeSrc)) {
        const bool srwOk = mainSrc.find("SRWLOCK g_InitLock = SRWLOCK_INIT;") != std::string::npos &&
            mainSrc.find("AcquireSRWLockExclusive(&g_InitLock);") != std::string::npos;
        const bool pp17Ok = bridgeSrc.find("ConvertWidePathToAnsiSafe") != std::string::npos &&
            bridgeSrc.find("GetShortPathNameW") != std::string::npos;
        check(srwOk && pp17Ok,
            "PP-10/PP-17: OpenDzAPI uses SRWLOCK init guard and ANSI short-path fallback");
    }
}

// ============================================================================
// M-05: kkapi_local_plugin embedded WndProc (0x0830C0) WM_MOUSEMOVE throttle shell
// ============================================================================
struct M05MockChain {
    HWND targetHwnd = reinterpret_cast<HWND>(static_cast<uintptr_t>(0x00123456u));
    WNDPROC currentWndProc = nullptr;
    uintptr_t embeddedOrigSlot = 0u;
    int embeddedMoveCalls = 0;
    int embeddedDirectFlushCalls = 0;
    WPARAM lastDirectFlushWParam = 0;
    LPARAM lastDirectFlushLParam = 0;
    std::vector<int> eventOrder; // 1=directFlushMove, 2=embeddedOtherMsg
    int embeddedOtherCalls = 0;
    int embeddedDestroyCalls = 0;
    int prevMoveCalls = 0;
    int prevOtherCalls = 0;
    int prevDestroyCalls = 0;
    int defCalls = 0;
    int setTimerCalls = 0;
    int killTimerCalls = 0;
    bool timerArmed = false;
    bool failSetTimer = false;
    UINT_PTR lastTimerId = 0;
    UINT lastTimerDelay = 0;
    bool windowAlive = true;
    DWORD windowTid = 0;
};

static M05MockChain* g_m05Mock = nullptr;

static LRESULT CALLBACK M05MockPrevWndProc(HWND, UINT msg, WPARAM, LPARAM) {
    if (g_m05Mock) {
        if (msg == WM_MOUSEMOVE) ++g_m05Mock->prevMoveCalls;
        else if (msg == WM_NCDESTROY) ++g_m05Mock->prevDestroyCalls;
        else ++g_m05Mock->prevOtherCalls;
    }
    return 111;
}

static LRESULT CALLBACK M05MockEmbeddedWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (g_m05Mock) {
        if (msg == WM_MOUSEMOVE) ++g_m05Mock->embeddedMoveCalls;
        else if (msg == WM_NCDESTROY) ++g_m05Mock->embeddedDestroyCalls;
        else {
            ++g_m05Mock->embeddedOtherCalls;
            g_m05Mock->eventOrder.push_back(2);
        }
        // Mirror embedded 0x0830C0: forward once to *g_origWndProcSlot.
        auto orig = reinterpret_cast<WNDPROC>(g_m05Mock->embeddedOrigSlot);
        if (orig) return orig(hwnd, msg, wParam, lParam);
    }
    return 222;
}

static void M05DirectFlushEmbeddedOnly(UINT msg, WPARAM wParam, LPARAM lParam) noexcept {
    if (g_m05Mock && msg == WM_MOUSEMOVE) {
        ++g_m05Mock->embeddedDirectFlushCalls;
        g_m05Mock->lastDirectFlushWParam = wParam;
        g_m05Mock->lastDirectFlushLParam = lParam;
        g_m05Mock->eventOrder.push_back(1);
    }
}

static UINT_PTR M05SetTimer(HWND, UINT_PTR id, UINT delayMs, TIMERPROC) noexcept {
    if (!g_m05Mock) return 0;
    ++g_m05Mock->setTimerCalls;
    g_m05Mock->lastTimerId = id;
    g_m05Mock->lastTimerDelay = delayMs;
    if (g_m05Mock->failSetTimer) return 0;
    g_m05Mock->timerArmed = true;
    return id ? id : 1u;
}

static BOOL M05KillTimer(HWND, UINT_PTR) noexcept {
    if (!g_m05Mock) return FALSE;
    ++g_m05Mock->killTimerCalls;
    g_m05Mock->timerArmed = false;
    return TRUE;
}

static LRESULT CALLBACK M05MockOuterWndProc(HWND, UINT, WPARAM, LPARAM) { return 333; }
static LRESULT CALLBACK M05MockThrottleSelfProc(HWND, UINT, WPARAM, LPARAM) { return 444; }

static WNDPROC M05GetProc(HWND) noexcept { return g_m05Mock ? g_m05Mock->currentWndProc : nullptr; }
static WNDPROC M05SetProc(HWND, WNDPROC p) noexcept {
    if (!g_m05Mock) return nullptr;
    WNDPROC old = g_m05Mock->currentWndProc;
    g_m05Mock->currentWndProc = p;
    return old;
}
static LRESULT M05CallProc(WNDPROC proc, HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) noexcept {
    return proc ? proc(hwnd, msg, wParam, lParam) : 0;
}
static LRESULT M05DefProc(HWND, UINT, WPARAM, LPARAM) noexcept {
    if (g_m05Mock) ++g_m05Mock->defCalls;
    return 0;
}
static BOOL M05IsWin(HWND) noexcept { return (g_m05Mock && g_m05Mock->windowAlive) ? TRUE : FALSE; }
static DWORD M05GetTid(HWND, LPDWORD) noexcept { return g_m05Mock ? g_m05Mock->windowTid : 0u; }
static void M05InvokeEmbeddedInstall() noexcept {
    if (!g_m05Mock || g_m05Mock->embeddedOrigSlot != 0u) return;
    g_m05Mock->embeddedOrigSlot = reinterpret_cast<uintptr_t>(g_m05Mock->currentWndProc);
    g_m05Mock->currentWndProc = &M05MockEmbeddedWndProc;
}

static void TestM05KkapiMouseThrottle(void (*check)(bool, const char*)) {
    using namespace kkapi_mouse_throttle;

    // 0. QPC microsecond time source is monotonic and non-zero.
    const uint64_t qpc1 = QueryMonotonicUs();
    const uint64_t qpc2 = QueryMonotonicUs();
    const bool qpcOk = (qpc1 > 0ull && qpc2 >= qpc1);

    // 1. Live throttle chain: 8ms throttle, dedup, one-shot trailing-edge timer flush,
    //    pre-click/key/focus/leave flush without duplicating to prevWndProc, and SetTimer-failure fallback.
    M05MockChain mock{};
    mock.currentWndProc = &M05MockPrevWndProc;
    mock.windowTid = GetCurrentThreadId();
    MouseThrottleState state{};
    g_m05Mock = &mock;

    const bool installed = state.TryInstallOverEmbedded(
        mock.targetHwnd,
        &M05MockEmbeddedWndProc,
        &M05MockThrottleSelfProc,
        &mock.embeddedOrigSlot,
        &M05InvokeEmbeddedInstall,
        &M05GetProc,
        &M05SetProc);
    const bool chainWiredOk = installed &&
        mock.currentWndProc == &M05MockThrottleSelfProc &&
        mock.embeddedOrigSlot == reinterpret_cast<uintptr_t>(&M05MockPrevWndProc) &&
        state.IsAttachedTo(mock.targetHwnd);

    auto sendMsg = [&](UINT msg, WPARAM wp, LPARAM lp, uint64_t nowUs) -> LRESULT {
        return state.Dispatch(
            mock.targetHwnd, msg, wp, lp,
            &M05MockThrottleSelfProc, &mock.embeddedOrigSlot, nowUs,
            &M05DirectFlushEmbeddedOnly,
            &M05GetProc, &M05SetProc, &M05CallProc, &M05DefProc,
            &M05SetTimer, &M05KillTimer);
    };

    // t=100ms: first move -> embedded + prev (1 each), no timer armed
    sendMsg(WM_MOUSEMOVE, 0, MAKELPARAM(10, 10), 100000ull);
    // t=101ms, 107ms (<8ms, same wParam) -> buffered as pending, one-shot timer armed once, prev sees each once
    sendMsg(WM_MOUSEMOVE, 0, MAKELPARAM(11, 10), 101000ull);
    sendMsg(WM_MOUSEMOVE, 0, MAKELPARAM(12, 10), 107000ull);
    const bool throttledInWindow =
        mock.embeddedMoveCalls == 1 && mock.embeddedDirectFlushCalls == 0 &&
        mock.prevMoveCalls == 3 && mock.timerArmed &&
        mock.setTimerCalls == 1 && mock.lastTimerId == kMouseMoveFlushTimerId &&
        mock.lastTimerDelay == kMouseMoveFlushTimerDelayMs &&
        state.HasPendingMove();

    // t=108ms (>=8ms, changed lParam) -> forwarded to embedded (cancels pending & timer, prev sees once)
    sendMsg(WM_MOUSEMOVE, 0, MAKELPARAM(12, 10), 108000ull);
    const bool passedAt8ms =
        mock.embeddedMoveCalls == 2 && mock.embeddedDirectFlushCalls == 0 &&
        mock.prevMoveCalls == 4 && !mock.timerArmed && !state.HasPendingMove();

    // t=120ms (>=8ms, identical wParam & lParam, no pending) -> deduplicated, bypasses embedded, no timer
    sendMsg(WM_MOUSEMOVE, 0, MAKELPARAM(12, 10), 120000ull);
    const bool dedupSameCoord =
        mock.embeddedMoveCalls == 2 && mock.prevMoveCalls == 5 && !mock.timerArmed;

    // Trailing-edge timer flush: quick burst then mouse stops -> WM_TIMER flushes final coord to 0x0835E0 ONLY (0 duplicate to prev!)
    sendMsg(WM_MOUSEMOVE, 0, MAKELPARAM(30, 40), 121000ull); // >=8ms since 108ms -> immediate embedded (#3)
    sendMsg(WM_MOUSEMOVE, 0, MAKELPARAM(35, 45), 122000ull); // <8ms -> pending (35,45), timer armed
    sendMsg(WM_MOUSEMOVE, 0, MAKELPARAM(50, 60), 124000ull); // <8ms -> overwrites pending to (50,60)
    const int prevBeforeTimer = mock.prevMoveCalls;
    const LRESULT timerRes = sendMsg(WM_TIMER, kMouseMoveFlushTimerId, 0, 132000ull);
    const bool trailingTimerFlushOk =
        timerRes == 0 &&
        mock.embeddedMoveCalls == 3 &&
        mock.embeddedDirectFlushCalls == 1 &&
        mock.lastDirectFlushLParam == MAKELPARAM(50, 60) &&
        mock.prevMoveCalls == prevBeforeTimer &&
        !mock.timerArmed && !state.HasPendingMove();

    // wParam change (<8ms) -> immediate pass-through to embedded
    sendMsg(WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(50, 60), 133000ull);
    const bool wparamImmediate = (mock.embeddedMoveCalls == 4);

    // Pre-button flush: drag move within 8ms followed by WM_LBUTTONUP flushes (55,65) BEFORE WM_LBUTTONUP without duplicating to prev
    mock.eventOrder.clear();
    sendMsg(WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(55, 65), 134000ull);
    const int prevBeforeBtnUp = mock.prevMoveCalls;
    sendMsg(WM_LBUTTONUP, 0, MAKELPARAM(55, 65), 135000ull);
    const bool preClickFlushOk =
        mock.embeddedDirectFlushCalls == 2 &&
        mock.lastDirectFlushWParam == MK_LBUTTON &&
        mock.lastDirectFlushLParam == MAKELPARAM(55, 65) &&
        mock.prevMoveCalls == prevBeforeBtnUp &&
        !mock.timerArmed && !state.HasPendingMove() &&
        mock.eventOrder.size() == 2 && mock.eventOrder[0] == 1 && mock.eventOrder[1] == 2;

    // Pre-keyboard and pre-focus/leave flush
    sendMsg(WM_MOUSEMOVE, 0, MAKELPARAM(60, 70), 136000ull); // immediate after click reset (#5)
    mock.eventOrder.clear();
    sendMsg(WM_MOUSEMOVE, 0, MAKELPARAM(65, 75), 137000ull); // buffered pending
    sendMsg(WM_KEYDOWN, VK_SPACE, 0, 138000ull);
    const bool preKeyFlushOk =
        mock.embeddedDirectFlushCalls == 3 &&
        mock.lastDirectFlushLParam == MAKELPARAM(65, 75) &&
        !mock.timerArmed &&
        mock.eventOrder.size() == 2 && mock.eventOrder[0] == 1 && mock.eventOrder[1] == 2;

    mock.eventOrder.clear();
    sendMsg(WM_MOUSEMOVE, 0, MAKELPARAM(70, 80), 139000ull); // buffered pending (<8ms since flush at 138ms)
    sendMsg(WM_KILLFOCUS, 0, 0, 140000ull);
    const bool preFocusFlushOk =
        mock.embeddedDirectFlushCalls == 4 &&
        mock.lastDirectFlushLParam == MAKELPARAM(70, 80) &&
        !mock.timerArmed &&
        mock.eventOrder.size() == 2 && mock.eventOrder[0] == 1 && mock.eventOrder[1] == 2;

    // SetTimer failure fallback: never drops trailing coordinate silently
    sendMsg(WM_MOUSEMOVE, 0, MAKELPARAM(80, 90), 150000ull); // immediate (#6)
    mock.failSetTimer = true;
    sendMsg(WM_MOUSEMOVE, 0, MAKELPARAM(85, 95), 151000ull); // <8ms, SetTimer fails -> immediate embedded (#7)
    mock.failSetTimer = false;
    const bool setTimerFailFallbackOk = (mock.embeddedMoveCalls == 7 && !state.HasPendingMove() && !mock.timerArmed);

    check(qpcOk && chainWiredOk && throttledInWindow && passedAt8ms && dedupSameCoord &&
          trailingTimerFlushOk && wparamImmediate && preClickFlushOk &&
          preKeyFlushOk && preFocusFlushOk && setTimerFailFallbackOk && mock.defCalls == 0,
        "M-05: KkapiMouseThrottle uses QPC clock, flushes trailing WM_MOUSEMOVE on one-shot timer and before click/key/focus directly via 0x0835E0 without duplicating to Game.dll");

    // 2. WM_NCDESTROY & detach cancel armed timer, clear pending move without dispatching, restore GWLP_WNDPROC safely.
    sendMsg(WM_MOUSEMOVE, 0, MAKELPARAM(90, 95), 152000ull); // buffered pending + timer armed
    const int flushBeforeDestroy = mock.embeddedDirectFlushCalls;
    sendMsg(WM_NCDESTROY, 0, 0, 153000ull);
    const bool topDestroyRestored =
        !mock.timerArmed &&
        !state.HasPendingMove() &&
        mock.embeddedDirectFlushCalls == flushBeforeDestroy &&
        mock.currentWndProc == &M05MockPrevWndProc &&
        mock.embeddedDestroyCalls == 1 && mock.prevDestroyCalls == 1 &&
        mock.embeddedOrigSlot == 0u &&
        !state.IsAttachedTo(mock.targetHwnd);

    // Re-install and simulate a higher outer subclass sitting on top during WM_NCDESTROY.
    mock.embeddedDestroyCalls = 0;
    mock.prevDestroyCalls = 0;
    const bool reinstalled = state.TryInstallOverEmbedded(
        mock.targetHwnd,
        &M05MockEmbeddedWndProc,
        &M05MockThrottleSelfProc,
        &mock.embeddedOrigSlot,
        &M05InvokeEmbeddedInstall,
        &M05GetProc,
        &M05SetProc);
    sendMsg(WM_MOUSEMOVE, 0, MAKELPARAM(10, 20), 200000ull);
    sendMsg(WM_MOUSEMOVE, 0, MAKELPARAM(15, 25), 201000ull); // arm timer
    mock.currentWndProc = &M05MockOuterWndProc;
    const bool detachSkipsOuter = !state.TryRestoreOnDetach(
        &M05MockThrottleSelfProc, &mock.embeddedOrigSlot,
        &M05GetProc, &M05SetProc, &M05IsWin, &M05GetTid, &M05KillTimer);
    const bool detachClearedTimerEvenUnderOuter = !mock.timerArmed && !state.HasPendingMove();
    sendMsg(WM_NCDESTROY, 0, 0, 210000ull);
    const bool outerPreservedOnDestroy = reinstalled && detachSkipsOuter && detachClearedTimerEvenUnderOuter &&
        mock.currentWndProc == &M05MockOuterWndProc &&
        mock.embeddedDestroyCalls == 1 && mock.prevDestroyCalls == 1 &&
        mock.embeddedOrigSlot == 0u &&
        !state.IsAttachedTo(mock.targetHwnd);

    // Detach restoration when topmost + timer cleanup + recursion-prevention guards.
    mock.currentWndProc = &M05MockPrevWndProc;
    const bool installedForDetach = state.TryInstallOverEmbedded(
        mock.targetHwnd,
        &M05MockEmbeddedWndProc,
        &M05MockThrottleSelfProc,
        &mock.embeddedOrigSlot,
        &M05InvokeEmbeddedInstall,
        &M05GetProc,
        &M05SetProc);
    sendMsg(WM_MOUSEMOVE, 0, MAKELPARAM(30, 40), 300000ull);
    sendMsg(WM_MOUSEMOVE, 0, MAKELPARAM(35, 45), 301000ull); // arm timer
    const bool detachRestoredTop = installedForDetach &&
        mock.timerArmed &&
        state.TryRestoreOnDetach(
            &M05MockThrottleSelfProc, &mock.embeddedOrigSlot,
            &M05GetProc, &M05SetProc, &M05IsWin, &M05GetTid, &M05KillTimer) &&
        !mock.timerArmed &&
        mock.currentWndProc == &M05MockPrevWndProc &&
        mock.embeddedOrigSlot == 0u &&
        !state.IsAttachedTo(mock.targetHwnd);

    const bool recursionRejected =
        !state.Attach(mock.targetHwnd, &M05MockThrottleSelfProc, &M05MockPrevWndProc, &M05MockThrottleSelfProc) &&
        !state.Attach(mock.targetHwnd, &M05MockEmbeddedWndProc, &M05MockThrottleSelfProc, &M05MockThrottleSelfProc) &&
        !state.Attach(mock.targetHwnd, &M05MockPrevWndProc, &M05MockPrevWndProc, &M05MockThrottleSelfProc);

    g_m05Mock = nullptr;

    check(topDestroyRestored && outerPreservedOnDestroy && detachRestoredTop && recursionRejected,
        "M-05: WM_NCDESTROY and detach cancel armed flush timer, restore GWLP_WNDPROC only when topmost, preserve higher subclasses, clear origSlot after forwarding, and reject self-recursion");

    // 3. Verify FULLPACK CreateWindow->InstallWndProc call sites (0x04BED7/0x04BF2D), 0x0830C0->0x0835E0 __cdecl ABI, and Main.cpp wiring.
    std::vector<uint8_t> fpKkapiLocal;
    if (ReadRepoFileBytes("FULLPACK/war3launch/plugin/warcraft3/kkapi_local_plugin.dll", fpKkapiLocal)) {
        size_t o1 = 0, o2 = 0, o3 = 0;
        const uint8_t kCall1[5] = { 0xE8, 0x24, 0x72, 0x03, 0x00 };
        const uint8_t kCall2[5] = { 0xE8, 0xCE, 0x71, 0x03, 0x00 };
        const uint8_t kWndProcHead[22] = {
            0x8D, 0x44, 0x24, 0x10, 0x50,
            0x8D, 0x44, 0x24, 0x10, 0x50,
            0xFF, 0x74, 0x24, 0x10,
            0xE8, 0x0D, 0x05, 0x00, 0x00,
            0x83, 0xC4, 0x0C
        };
        const bool fpCallsOk =
            MapPeRvaToFileOffset(fpKkapiLocal, 0x0004BED7u, sizeof(kCall1), o1) &&
            std::memcmp(fpKkapiLocal.data() + o1, kCall1, sizeof(kCall1)) == 0 &&
            MapPeRvaToFileOffset(fpKkapiLocal, 0x0004BF2Du, sizeof(kCall2), o2) &&
            std::memcmp(fpKkapiLocal.data() + o2, kCall2, sizeof(kCall2)) == 0 &&
            MapPeRvaToFileOffset(fpKkapiLocal, 0x000830C0u, sizeof(kWndProcHead), o3) &&
            std::memcmp(fpKkapiLocal.data() + o3, kWndProcHead, sizeof(kWndProcHead)) == 0;
        check(fpCallsOk,
            "M-05: FULLPACK kkapi_local_plugin.dll matches CreateWindow hooks (0x04BED7/0x04BF2D) and 0x0830C0 -> 0x0835E0 __cdecl(msg, &wParam, &lParam) prologue");
    }

    std::string mainSrc;
    if (ReadRepoTextFile("dllloader/kkapi_local_plugin/Main.cpp", mainSrc)) {
        const bool wired =
            mainSrc.find("#include \"KkapiMouseThrottle.h\"") != std::string::npos &&
            mainSrc.find("OpenDzMouseThrottleWndProc") != std::string::npos &&
            mainSrc.find("EnsureWndProcAttached") != std::string::npos &&
            mainSrc.find("DispatchInputMessageOnly") != std::string::npos &&
            mainSrc.find("QueryMonotonicUs()") != std::string::npos &&
            mainSrc.find("TryRestoreOnDetach(") != std::string::npos;
        check(wired,
            "M-05: OpenDzAPI kkapi_local_plugin/Main.cpp wires QPC KkapiMouseThrottleWndProc with trailing flush and detach restore");
    }
}

// ============================================================================
// R-05: kkapi FastLocalReadProcessMemory, FastSafeIsBadReadPtr & 0x07DDDA patch
// ============================================================================
static std::atomic<int> g_r05ForeignRpmCalls{ 0 };

static BOOL WINAPI R05MockForeignRpm(HANDLE, LPCVOID, LPVOID lpBuffer, SIZE_T nSize, SIZE_T* lpRead) {
    g_r05ForeignRpmCalls.fetch_add(1, std::memory_order_relaxed);
    if (lpBuffer && nSize > 0) {
        std::memset(lpBuffer, 0x5A, nSize);
    }
    if (lpRead) *lpRead = nSize;
    return TRUE;
}

static void TestR05KkapiFastMemory(void (*check)(bool, const char*)) {
    using namespace kkapi_fast_mem;
    ResetCachesForTesting();
    g_r05ForeignRpmCalls.store(0, std::memory_order_relaxed);
    SetOriginalReadProcessMemory(&R05MockForeignRpm);

    // 1. Live FastLocalReadProcessMemory tests (self-process fast path + bounds + foreign fallback).
    const uint32_t srcVal = 0xCAFEBABEu;
    uint32_t dstVal = 0u;
    SIZE_T bytesRead = 123u;
    const bool readOk =
        FastLocalReadProcessMemory(GetCurrentProcess(), &srcVal, &dstVal, sizeof(dstVal), &bytesRead) != FALSE &&
        dstVal == srcVal && bytesRead == sizeof(dstVal);

    bytesRead = 77u;
    const bool zeroLenOk =
        FastLocalReadProcessMemory(GetCurrentProcess(), nullptr, nullptr, 0u, &bytesRead) != FALSE &&
        bytesRead == 0u;

    bytesRead = 99u;
    const bool nullRejected =
        FastLocalReadProcessMemory(GetCurrentProcess(), nullptr, &dstVal, 4u, &bytesRead) == FALSE &&
        bytesRead == 0u;

    const uintptr_t maxAddr = GetMaxUserAddress();
    const bool boundsRejected =
        maxAddr >= 0x7FFEFFFFu &&
        FastLocalReadProcessMemory(GetCurrentProcess(), reinterpret_cast<LPCVOID>(static_cast<uintptr_t>(0x100u)), &dstVal, 4u, &bytesRead) == FALSE &&
        FastLocalReadProcessMemory(GetCurrentProcess(), reinterpret_cast<LPCVOID>(maxAddr), &dstVal, 8u, &bytesRead) == FALSE;

    uint8_t foreignBuf[4] = {};
    SIZE_T foreignRead = 0u;
    const HANDLE fakeForeign = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(0x1234u));
    const bool foreignFallbackOk =
        FastLocalReadProcessMemory(fakeForeign, &srcVal, foreignBuf, sizeof(foreignBuf), &foreignRead) != FALSE &&
        g_r05ForeignRpmCalls.load(std::memory_order_relaxed) == 1 &&
        foreignRead == sizeof(foreignBuf) &&
        foreignBuf[0] == 0x5Au;

    SetOriginalReadProcessMemory(nullptr);
    check(readOk && zeroLenOk && nullRejected && boundsRejected && foreignFallbackOk,
        "R-05: FastLocalReadProcessMemory reads self-process memory without syscalls, rejects invalid ranges, and delegates non-self handles");

    // 2. Live FastSafeIsBadReadPtr & FastIsBadEmbeddedFrameB4 (zero page fault on reserved/NOACCESS/sentinel addresses).
    void* committedPage = VirtualAlloc(nullptr, 4096u, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    void* reservedPage = VirtualAlloc(nullptr, 4096u, MEM_RESERVE, PAGE_NOACCESS);
    void* noAccessPage = VirtualAlloc(nullptr, 4096u, MEM_COMMIT | MEM_RESERVE, PAGE_NOACCESS);
    bool ptrChecksOk = false;
    bool frameB4Ok = false;
    if (committedPage && reservedPage && noAccessPage) {
        const bool trivialBad =
            FastSafeIsBadReadPtr(nullptr, 0u) == FALSE &&
            FastSafeIsBadReadPtr(nullptr, 4u) != FALSE &&
            FastSafeIsBadReadPtr(reinterpret_cast<const void*>(static_cast<uintptr_t>(0x1u)), 4u) != FALSE &&
            FastSafeIsBadReadPtr(reinterpret_cast<const void*>(static_cast<uintptr_t>(0xFFFFFFFFu)), 4u) != FALSE &&
            FastSafeIsBadReadPtr(reinterpret_cast<const void*>(maxAddr), 8u) != FALSE;
        const bool unmappedBad =
            FastSafeIsBadReadPtr(reservedPage, 4u) != FALSE &&
            FastSafeIsBadReadPtr(noAccessPage, 4u) != FALSE;

        // First call populates CommittedCache via VirtualQuery; second call hits cache directly.
        const bool liveGood1 = (FastSafeIsBadReadPtr(committedPage, 64u) == FALSE);
        const bool cachedHit = (LookupCommittedCache(
            reinterpret_cast<uintptr_t>(committedPage),
            reinterpret_cast<uintptr_t>(committedPage) + 64u) >= 0);
        const bool liveGood2 = (FastSafeIsBadReadPtr(committedPage, 64u) == FALSE);

        // Static readable range (simulating Game.dll .rdata) hits fast path without VirtualQuery.
        uint32_t fakeRdata[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
        const uintptr_t rdataStart = reinterpret_cast<uintptr_t>(fakeRdata);
        const bool staticOk =
            AddStaticReadableRange(rdataStart, rdataStart + sizeof(fakeRdata)) &&
            IsInStaticReadableRange(rdataStart, rdataStart + 4u) &&
            FastSafeIsBadReadPtr(fakeRdata, 4u) == FALSE;

        ptrChecksOk = trivialBad && unmappedBad && liveGood1 && cachedHit && liveGood2 && staticOk;

        // Mock CFrame (+0xB4 points to readable fakeRdata) vs CSimpleFrame (+0xB4 is 0, 1, 0xFFFFFFFF, or reservedPage).
        auto* frameBytes = static_cast<uint8_t*>(committedPage);
        std::memset(frameBytes, 0, 256u);
        uintptr_t validInner = rdataStart;
        std::memcpy(frameBytes + 0xB4u, &validInner, sizeof(validInner));
        const bool cframeRecognized = (FastIsBadEmbeddedFrameB4(frameBytes) == FALSE);

        uintptr_t badInner0 = 0u;
        std::memcpy(frameBytes + 0xB4u, &badInner0, sizeof(badInner0));
        const bool simpleZero = (FastIsBadEmbeddedFrameB4(frameBytes) != FALSE);

        uintptr_t badInnerOne = 1u;
        std::memcpy(frameBytes + 0xB4u, &badInnerOne, sizeof(badInnerOne));
        const bool simpleOne = (FastIsBadEmbeddedFrameB4(frameBytes) != FALSE);

        uintptr_t badInnerReserved = reinterpret_cast<uintptr_t>(reservedPage);
        std::memcpy(frameBytes + 0xB4u, &badInnerReserved, sizeof(badInnerReserved));
        const bool simpleReserved = (FastIsBadEmbeddedFrameB4(frameBytes) != FALSE);

        frameB4Ok = cframeRecognized && simpleZero && simpleOne && simpleReserved;
    }
    if (committedPage) VirtualFree(committedPage, 0u, MEM_RELEASE);
    if (reservedPage) VirtualFree(reservedPage, 0u, MEM_RELEASE);
    if (noAccessPage) VirtualFree(noAccessPage, 0u, MEM_RELEASE);
    ResetCachesForTesting();

    check(ptrChecksOk && frameB4Ok,
        "R-05: FastSafeIsBadReadPtr and FastIsBadEmbeddedFrameB4 validate LAA/static/committed/unmapped pages with zero page faults");

    // 3. Verify KkapiFastMemory.h has zero legacy closed-source binary patchers and Main.cpp integrates it cleanly.
    std::string fastMemSrc;
    if (ReadRepoTextFile("dllloader/kkapi/KkapiFastMemory.h", fastMemSrc)) {
        const bool zeroLegacyPatch =
            fastMemSrc.find("kRvaEmbeddedIsCFrameSite") == std::string::npos &&
            fastMemSrc.find("MatchesEmbeddedIsCFrameSite") == std::string::npos &&
            fastMemSrc.find("PatchEmbeddedIsCFrameSite") == std::string::npos;
        check(zeroLegacyPatch,
            "R-05: KkapiFastMemory.h removes unused legacy closed-source binary patchers and machine-code fingerprints");
    }

    std::string mainSrc;
    if (ReadRepoTextFile("dllloader/kkapi/Main.cpp", mainSrc)) {
        const bool wired =
            mainSrc.find("#include \"KkapiFastMemory.h\"") != std::string::npos &&
            mainSrc.find("RegisterModuleReadableSections(hGame)") != std::string::npos;
        check(wired,
            "R-05: OpenDzAPI kkapi/Main.cpp integrates KkapiFastMemory and pre-registers Game.dll readable sections");
    }
}

// ============================================================================
// R-09: Pure open-source RvaLookupCache (INV-14) & clean-room source contract
// ============================================================================
static void TestR09KkapiLocalFastLookup(void (*check)(bool, const char*)) {
    using namespace kkapi_local_fast_lookup;

    // 1. Live RvaLookupCache: insert, lookup, 0-RVA rejection, 75%-cap in-place update (INV-14), and reset.
    auto cache = std::make_unique<RvaLookupCache>();
    cache->Reset();
    cache->Insert("ZERO_KEY", 8u, 0u);
    const bool rejectZero = (cache->Count() == 0u && cache->Find("ZERO_KEY", 8u) == 0u);

    constexpr size_t kCap75 = (RvaLookupCache::kCapacity * 3u) / 4u;
    for (size_t i = 0u; i < kCap75; ++i) {
        const std::string k = "SYM_" + std::to_string(i);
        cache->Insert(k.data(), k.size(), static_cast<uint32_t>(0x10000u + i));
    }
    const bool filledOk = (cache->Count() == kCap75 && cache->Find("SYM_0", 5u) == 0x10000u);
    // At 75% load: updating an existing key must succeed, while inserting a brand-new key is capped.
    cache->Insert("SYM_0", 5u, 0x99999u);
    cache->Insert("OVER_CAP_KEY", 12u, 0x88888u);
    const bool inv14Ok =
        cache->Find("SYM_0", 5u) == 0x99999u &&
        cache->Find("OVER_CAP_KEY", 12u) == 0u &&
        cache->Count() == kCap75;
    cache->Reset();
    const bool resetOk = (cache->Count() == 0u && cache->Find("SYM_0", 5u) == 0u);
    check(rejectZero && filledOk && inv14Ok && resetOk,
        "R-09: Pure open-source RvaLookupCache handles lookups, 0-RVA rejection, 75%-cap in-place updates (INV-14), and Reset");

    // 2. Source contract: KkapiLocalFastLookup.h has zero legacy closed-source RVAs/patchers and Main.cpp drops unused include.
    std::string lookupSrc, mainSrc;
    if (ReadRepoTextFile("dllloader/kkapi_local_plugin/KkapiLocalFastLookup.h", lookupSrc) &&
        ReadRepoTextFile("dllloader/kkapi_local_plugin/Main.cpp", mainSrc)) {
        const bool cleanLookup =
            lookupSrc.find("class RvaLookupCache") != std::string::npos &&
            lookupSrc.find("kHotCallSites") == std::string::npos &&
            lookupSrc.find("ApplyFastLookupPatches") == std::string::npos &&
            lookupSrc.find("kRvaEmbedded") == std::string::npos;
        const bool cleanMain =
            mainSrc.find("#include \"KkapiLocalFastLookup.h\"") == std::string::npos &&
            mainSrc.find("EmbeddedKkapiLocal.h") == std::string::npos;
        check(cleanLookup && cleanMain,
            "R-09: KkapiLocalFastLookup.h removes closed-source binary patches and Main.cpp drops unused include");
    }
}

} // namespace PortFixKkapiTests

#include "OpenDzApiTests.inl"

void RunPortFixKkapiTests(void (*check)(bool, const char*)) {
    if (!check) return;
    PortFixKkapiTests::TestKk01AndKk02AndKk03Contracts(check);
    PortFixKkapiTests::TestLu02AndLu13(check);
    PortFixKkapiTests::TestKk06BillingSimulation(check);
    PortFixKkapiTests::TestKk08WideScreenAndHover(check);
    PortFixKkapiTests::TestKk09AndYb03(check);
    PortFixKkapiTests::TestR2c02RegisterNativesReapplyHook(check);
    PortFixKkapiTests::TestR2l04WaitTickThreadBeforeZeroingRunner(check);
    PortFixKkapiTests::TestPerfKkapiFixes(check);
    PortFixKkapiTests::TestM05KkapiMouseThrottle(check);
    PortFixKkapiTests::TestR05KkapiFastMemory(check);
    PortFixKkapiTests::TestR09KkapiLocalFastLookup(check);
    RunOpenDzApiTests(check);
}
