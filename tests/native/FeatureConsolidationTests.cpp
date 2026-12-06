#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../../dllloader/dllloader/AssistFeatureOwnership.h"
#include "../../dllloader/dllloader/SharedFeatureSettings.h"
#include "../../dllloader/dllloader/SharedChatSettings.h"
#include "../../dllloader/kkapi/KkapiFastMemory.h"
#include "../../dllloader/ydbase/ObjectHandleCache.h"
#include "../../dllloader/kkapi_local_plugin/KkapiLocalFastLookup.h"
#include "../../dllloader/kkapi_local_plugin/KkapiIniCache.h"
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

template <typename CheckFn>
void TestKkapiFastMemory(CheckFn&& check) {
    kkapi_fast_mem::ResetCachesForTesting();
    kkapi_fast_mem::NegativeCacheTtlMs().store(250u, std::memory_order_relaxed);

    void* reservedPage = ::VirtualAlloc(nullptr, 4096, MEM_RESERVE, PAGE_NOACCESS);
    check(reservedPage != nullptr, "VirtualAlloc MEM_RESERVE page succeeds for H-2 test");
    if (!reservedPage) {
        return;
    }

    // INV-01: MEM_RESERVE pages must report unreadable (TRUE) and must NOT be negatively cached,
    // so an immediate VirtualAlloc(MEM_COMMIT) without RecordCommittedCache passes immediately.
    bool allReservedBad = true;
    for (int i = 0; i < 16; ++i) {
        allReservedBad &= (kkapi_fast_mem::FastSafeIsBadReadPtr(reservedPage, 4) == TRUE);
        allReservedBad &= (kkapi_fast_mem::FastIsBadEmbeddedFrameB4(reservedPage) == TRUE);
    }
    check(allReservedBad, "reserved uncommitted page and B4 frame report unreadable before commit");

    void* committed = ::VirtualAlloc(reservedPage, 4096, MEM_COMMIT, PAGE_READWRITE);
    check(committed == reservedPage, "VirtualAlloc MEM_COMMIT in-place succeeds");
    if (committed) {
        // Direct MEM_COMMIT without calling RecordCommittedCache must immediately return FALSE.
        check(kkapi_fast_mem::FastSafeIsBadReadPtr(committed, 4) == FALSE,
              "INV-01 direct VirtualAlloc MEM_COMMIT without RecordCommittedCache immediately returns FALSE");
        const uintptr_t addr = reinterpret_cast<uintptr_t>(committed);
        kkapi_fast_mem::RecordCommittedCache(addr, addr + 4096u);
        const uint64_t vqBeforeCached =
            kkapi_fast_mem::VirtualQueryCountForTesting().load(std::memory_order_relaxed);
        check(kkapi_fast_mem::FastSafeIsBadReadPtr(committed, 4) == FALSE,
              "RecordCommittedCache keeps committed page readable via committed cache");
        check(kkapi_fast_mem::VirtualQueryCountForTesting().load(std::memory_order_relaxed) == vqBeforeCached,
              "committed cache hit avoids additional VirtualQuery");
    }
    ::VirtualFree(reservedPage, 0, MEM_RELEASE);

#if !defined(__SANITIZE_ADDRESS__)
    // INV-01 non-ASan negative cache & TTL verification: dynamically locate a live MEM_FREE
    // float-sentinel page inside [0x3F000000, 0x4FFE0000] (excluded under x86 ASan where
    // 0x30000000..0x4FFFFFFF is reserved/committed as ASan shadow memory).
    uintptr_t freeSentinelPage = 0u;
    for (uintptr_t cand = static_cast<uintptr_t>(0x3F000000u);
         cand <= static_cast<uintptr_t>(0x4FFE0000u);
         cand += static_cast<uintptr_t>(0x10000u)) {
        if (!kkapi_fast_mem::IsKnownFloatSentinelPage(cand)) {
            continue;
        }
        MEMORY_BASIC_INFORMATION smbi{};
        if (::VirtualQuery(reinterpret_cast<LPCVOID>(cand), &smbi, sizeof(smbi)) != 0 &&
            smbi.State == MEM_FREE && smbi.RegionSize >= 0x1000u) {
            freeSentinelPage = cand;
            break;
        }
    }
    check(freeSentinelPage != 0u,
          "located live MEM_FREE float-sentinel page in [0x3F000000, 0x4FFE0000]");
    if (freeSentinelPage != 0u) {
        const void* sentinelPtr = reinterpret_cast<const void*>(freeSentinelPage);
        kkapi_fast_mem::ResetCachesForTesting();
        kkapi_fast_mem::NegativeCacheTtlMs().store(250u, std::memory_order_relaxed);
        kkapi_fast_mem::VirtualQueryCountForTesting().store(0u, std::memory_order_relaxed);

        bool allSentinelBad = true;
        for (int i = 0; i < 10000; ++i) {
            allSentinelBad &= (kkapi_fast_mem::FastSafeIsBadReadPtr(sentinelPtr, 4) == TRUE);
            allSentinelBad &= (kkapi_fast_mem::FastIsBadEmbeddedFrameB4(sentinelPtr) == TRUE);
        }
        check(allSentinelBad,
              "live MEM_FREE float-sentinel page and B4 frame stay unreadable across 10000 probes");
        check(kkapi_fast_mem::VirtualQueryCountForTesting().load(std::memory_order_relaxed) == 1u,
              "10000 probes on MEM_FREE float-sentinel page only trigger 1 VirtualQuery via negative cache");

        // Negative cache TTL expiration test on the live MEM_FREE float-sentinel page.
        kkapi_fast_mem::ResetCachesForTesting();
        kkapi_fast_mem::NegativeCacheTtlMs().store(1u, std::memory_order_relaxed);
        kkapi_fast_mem::VirtualQueryCountForTesting().store(0u, std::memory_order_relaxed);
        check(kkapi_fast_mem::FastSafeIsBadReadPtr(sentinelPtr, 4) == TRUE,
              "TTL probe 1 reports MEM_FREE float-sentinel page unreadable");
        const uint64_t afterFirst =
            kkapi_fast_mem::VirtualQueryCountForTesting().load(std::memory_order_relaxed);
        check(afterFirst == 1u, "TTL probe 1 invokes 1 VirtualQuery");
        ::Sleep(20);
        check(kkapi_fast_mem::FastSafeIsBadReadPtr(sentinelPtr, 4) == TRUE,
              "TTL probe 2 after expiry still reports MEM_FREE float-sentinel page unreadable");
        check(kkapi_fast_mem::VirtualQueryCountForTesting().load(std::memory_order_relaxed) == 2u,
              "TTL expiry forces exactly 1 fresh VirtualQuery on next probe");
    }
#endif

    kkapi_fast_mem::NegativeCacheTtlMs().store(250u, std::memory_order_relaxed);
    kkapi_fast_mem::ResetCachesForTesting();
}

template <typename CheckFn>
void TestYdbasePerfCaches(CheckFn&& check) {
    static_assert(ydbase_perf::ObjectHandleCache::kSlotCount == 256u,
                  "ObjectHandleCache must expose 256 slots");
    struct FakeHandleSlot {
        uint32_t prev;
        uintptr_t obj;
        uint32_t next;
    };
    static_assert(sizeof(FakeHandleSlot) == 12u && offsetof(FakeHandleSlot, obj) == 4u,
                  "FakeHandleSlot must match 12-byte War3 CHashTable slot layout on Win32");

    ydbase_perf::ObjectHandleCache cache;
    cache.Reset();

    constexpr uint32_t kZeroCollisionCount = 128u;
    constexpr uint32_t kCount = 200u;
    std::vector<FakeHandleSlot> arr(kCount);
    for (uint32_t i = 0; i < kCount; ++i) {
        arr[i].prev = 0u;
        arr[i].obj = static_cast<uintptr_t>(0x100000u + i * 16u);
        arr[i].next = 0u;
    }
    const uintptr_t htbl = 0x2000u;
    const uintptr_t arrAddr = reinterpret_cast<uintptr_t>(arr.data());

    bool all128ScanOk = true;
    for (uint32_t i = 0; i < kZeroCollisionCount; ++i) {
        all128ScanOk &= (cache.LookupOrScan(htbl, arrAddr, kZeroCollisionCount, arr[i].obj) == (i + 0x100000u));
    }
    check(all128ScanOk, "ObjectHandleCache LookupOrScan finds exact handle across 128 entries");

    bool all128PeekOk = true;
    for (uint32_t i = 0; i < kZeroCollisionCount; ++i) {
        uint32_t peekIdx = 0u;
        all128PeekOk &= (cache.PeekCachedIndex(htbl, arr[i].obj, peekIdx) && peekIdx == i);
    }
    check(all128PeekOk, "ObjectHandleCache retains 128/128 zero-collision entries inside 256 slots");

    cache.Reset();
    bool all200ScanOk = true;
    for (uint32_t i = 0; i < kCount; ++i) {
        all200ScanOk &= (cache.LookupOrScan(htbl, arrAddr, kCount, arr[i].obj) == (i + 0x100000u));
    }
    check(all200ScanOk, "ObjectHandleCache LookupOrScan finds exact handle across 200 entries");

    uint32_t peekHits = 0u;
    for (uint32_t i = 0; i < kCount; ++i) {
        uint32_t peekIdx = 0u;
        if (cache.PeekCachedIndex(htbl, arr[i].obj, peekIdx) && peekIdx == i) {
            ++peekHits;
        }
    }
    check(peekHits >= 160u, "ObjectHandleCache retains at least 160/200 entries across 256 direct-mapped slots");

    bool all200SecondPassOk = true;
    for (uint32_t i = 0; i < kCount; ++i) {
        all200SecondPassOk &= (cache.LookupOrScan(htbl, arrAddr, kCount, arr[i].obj) == (i + 0x100000u));
    }
    check(all200SecondPassOk, "ObjectHandleCache second pass cleanly falls back to scan after slot collisions");

    std::unordered_map<std::string, int> src;
    src.emplace("Foo", 11);
    src.emplace("Bar", 22);
    src.emplace("Baz", 33);

    ydbase_perf::TransparentFuncIndex<int> idx;
    idx.Rebuild(src);

    const int* val = nullptr;
    check(idx.LookupVerified(src, "Foo", val) == ydbase_perf::TransparentFuncIndex<int>::LookupStatus::Hit &&
              val != nullptr && *val == 11,
          "TransparentFuncIndex LookupVerified hits Foo");
    check(idx.LookupVerified(src, "MissingFunc", val, true) ==
              ydbase_perf::TransparentFuncIndex<int>::LookupStatus::NotFound,
          "TransparentFuncIndex LookupVerified returns O(1) NotFound for missing key");

    // Equal-size erase+insert mutation must report Stale even on querying newly added key.
    src.erase("Baz");
    src.emplace("Qux", 44);
    check(idx.LookupVerified(src, "Qux", val, true) ==
              ydbase_perf::TransparentFuncIndex<int>::LookupStatus::Stale,
          "TransparentFuncIndex detects equal-size map replacement as Stale");

    idx.Rebuild(src);
    check(idx.LookupVerified(src, "Qux", val) == ydbase_perf::TransparentFuncIndex<int>::LookupStatus::Hit &&
              val != nullptr && *val == 44,
          "TransparentFuncIndex LookupVerified hits Qux after Rebuild");

    idx.Invalidate();
    check(idx.LookupVerified(src, "Foo", val) == ydbase_perf::TransparentFuncIndex<int>::LookupStatus::Stale,
          "TransparentFuncIndex Invalidate marks index Stale until next Rebuild");
    idx.Rebuild(src);
    check(idx.LookupVerified(src, "Foo", val) == ydbase_perf::TransparentFuncIndex<int>::LookupStatus::Hit &&
              val != nullptr && *val == 11,
          "TransparentFuncIndex recovers Hit after post-Invalidate Rebuild");
}

template <typename CheckFn>
void TestKkapiRvaLookupCache(CheckFn&& check) {
    static_assert(kkapi_local_fast_lookup::RvaLookupCache::kCapacity == 1024u,
                  "RvaLookupCache capacity must be 1024");
    auto* cache = new kkapi_local_fast_lookup::RvaLookupCache();
    cache->Reset();

    constexpr uint32_t kKeys = 450u;
    for (uint32_t i = 0; i < kKeys; ++i) {
        const std::string key = "sym_" + std::to_string(i);
        cache->Insert(key.data(), key.size(), 0x1000u + i);
    }
    check(cache->Count() == kKeys, "RvaLookupCache retains all 450 distinct keys without 384 overflow");

    for (uint32_t i = 0; i < kKeys; ++i) {
        const std::string key = "sym_" + std::to_string(i);
        check(cache->Find(key.data(), key.size()) == 0x1000u + i,
              "RvaLookupCache Find retrieves exact RVA for all 450 inserted symbols");
    }
    check(cache->Find("sym_missing", 11) == 0u, "RvaLookupCache Find returns 0 on miss");

    cache->Reset();
    check(cache->Count() == 0u, "RvaLookupCache Reset clears entry count");
    delete cache;
}

template <typename CheckFn>
void TestKkapiIniCache(CheckFn&& check) {
    kkapi_ini_cache::ResetForTesting();
    kkapi_ini_cache::StatRefreshMsForTesting().store(2000u, std::memory_order_relaxed);

    char tempDir[MAX_PATH] = {};
    const DWORD dirLen = ::GetTempPathA(MAX_PATH, tempDir);
    check(dirLen > 0u && dirLen < MAX_PATH, "GetTempPathA succeeds for M-kk-ini test");
    char iniPath[MAX_PATH] = {};
    std::snprintf(iniPath, sizeof(iniPath), "%swc3_ini_cache_test_%lu.ini", tempDir,
                  static_cast<unsigned long>(::GetCurrentProcessId()));
    ::DeleteFileA(iniPath);

    check(::WritePrivateProfileStringA("SecA", "Key1", "Value1", iniPath) == TRUE,
          "seed Key1 via Win32 WritePrivateProfileStringA");
    check(::WritePrivateProfileStringA("SecA", "EmptyKey", "", iniPath) == TRUE,
          "seed EmptyKey via Win32 WritePrivateProfileStringA");
    check(::WritePrivateProfileStringA("SecA", "IntKey", "42", iniPath) == TRUE,
          "seed IntKey via Win32 WritePrivateProfileStringA");

    char buf[128] = {};
    check(kkapi_ini_cache::CachedGetPrivateProfileStringA("SecA", "Key1", "def", buf, sizeof(buf), iniPath) == 6u &&
              std::strcmp(buf, "Value1") == 0,
          "initial CachedGetPrivateProfileStringA reads Value1");
    check(kkapi_ini_cache::CachedGetPrivateProfileStringA("SecA", "Missing", "def_trim   ", buf, sizeof(buf), iniPath) ==
                  8u &&
              std::strcmp(buf, "def_trim") == 0,
          "missing key trims trailing blanks on default per Win32 semantics");
    check(kkapi_ini_cache::CachedGetPrivateProfileStringA("SecA", "EmptyKey", "fallback", buf, sizeof(buf), iniPath) ==
                  0u &&
              buf[0] == '\0',
          "empty key returns empty string instead of default");
    check(kkapi_ini_cache::CachedGetPrivateProfileIntA("SecA", "IntKey", 0, iniPath) == 42u,
          "initial CachedGetPrivateProfileIntA returns 42");

    // Repeated cached reads + buffer truncation must not trigger additional disk reads.
    const uint64_t diskReadsAfterWarmup =
        kkapi_ini_cache::DiskReadCountForTesting().load(std::memory_order_relaxed);
    const uint64_t hitsBeforeRepeat =
        kkapi_ini_cache::CacheHitCountForTesting().load(std::memory_order_relaxed);
    for (int i = 0; i < 10; ++i) {
        check(kkapi_ini_cache::CachedGetPrivateProfileStringA("SecA", "Key1", "def", buf, sizeof(buf), iniPath) ==
                      6u &&
                  std::strcmp(buf, "Value1") == 0,
              "cached repeated string read hits Value1");
        check(kkapi_ini_cache::CachedGetPrivateProfileStringA("SecA", "Missing", "def_trim   ", buf, sizeof(buf),
                                                              iniPath) == 8u &&
                  std::strcmp(buf, "def_trim") == 0,
              "cached repeated miss read hits trimmed default");
        check(kkapi_ini_cache::CachedGetPrivateProfileIntA("SecA", "IntKey", 0, iniPath) == 42u,
              "cached repeated int read hits 42");
    }
    char smallBuf[4] = {};
    check(kkapi_ini_cache::CachedGetPrivateProfileStringA("SecA", "Key1", "def", smallBuf, sizeof(smallBuf), iniPath) ==
                  3u &&
              std::strcmp(smallBuf, "Val") == 0,
          "cached read truncates cleanly to nSize - 1");
    check(kkapi_ini_cache::DiskReadCountForTesting().load(std::memory_order_relaxed) == diskReadsAfterWarmup,
          "repeated cached INI reads and truncation perform zero extra disk reads");
    check(kkapi_ini_cache::CacheHitCountForTesting().load(std::memory_order_relaxed) > hitsBeforeRepeat,
          "repeated cached INI reads increment CacheHitCountForTesting");

    // Write-through suppression on identical write, disk flush + immediate read hit on changed write.
    const uint64_t writesBeforeSame =
        kkapi_ini_cache::DiskWriteCountForTesting().load(std::memory_order_relaxed);
    check(kkapi_ini_cache::CachedWritePrivateProfileStringA("SecA", "Key1", "Value1", iniPath) == TRUE,
          "identical CachedWritePrivateProfileStringA returns TRUE");
    check(kkapi_ini_cache::DiskWriteCountForTesting().load(std::memory_order_relaxed) == writesBeforeSame,
          "identical write suppresses disk write");

    check(kkapi_ini_cache::CachedWritePrivateProfileStringA("SecA", "Key1", "Value2", iniPath) == TRUE,
          "changed CachedWritePrivateProfileStringA returns TRUE");
    check(kkapi_ini_cache::DiskWriteCountForTesting().load(std::memory_order_relaxed) == writesBeforeSame + 1u,
          "changed write flushes once to disk");
    const uint64_t readsBeforeUpdatedHit =
        kkapi_ini_cache::DiskReadCountForTesting().load(std::memory_order_relaxed);
    check(kkapi_ini_cache::CachedGetPrivateProfileStringA("SecA", "Key1", "def", buf, sizeof(buf), iniPath) == 6u &&
              std::strcmp(buf, "Value2") == 0,
          "read immediately after write-through returns updated Value2 with zero disk reads");
    check(kkapi_ini_cache::DiskReadCountForTesting().load(std::memory_order_relaxed) == readsBeforeUpdatedHit,
          "read after write-through stays purely in cache");

    // NULL key invalidation forces subsequent read to hit disk.
    check(kkapi_ini_cache::CachedWritePrivateProfileStringA("SecA", nullptr, nullptr, iniPath) == TRUE,
          "section delete write-through returns TRUE");
    check(kkapi_ini_cache::CachedGetPrivateProfileStringA("SecA", "Key1", "def", buf, sizeof(buf), iniPath) == 3u &&
              std::strcmp(buf, "def") == 0,
          "read after section delete falls back to default");
    check(kkapi_ini_cache::DiskReadCountForTesting().load(std::memory_order_relaxed) > readsBeforeUpdatedHit,
          "NULL key/section invalidation triggers fresh disk read on subsequent lookup");

    // External modification triggers automatic invalidation once StatRefreshMs expires.
    kkapi_ini_cache::StatRefreshMsForTesting().store(0u, std::memory_order_relaxed);
    check(kkapi_ini_cache::CachedGetPrivateProfileStringA("SecA", "ExternalKey", "none", buf, sizeof(buf), iniPath) ==
                  4u &&
              std::strcmp(buf, "none") == 0,
          "prime negative cache for ExternalKey before external write");
    check(::WritePrivateProfileStringA("SecA", "ExternalKey", "ExtVal99", iniPath) == TRUE,
          "external Win32 WritePrivateProfileStringA updates INI file");
    check(kkapi_ini_cache::CachedGetPrivateProfileStringA("SecA", "ExternalKey", "none", buf, sizeof(buf), iniPath) ==
                  8u &&
              std::strcmp(buf, "ExtVal99") == 0,
          "external file growth/mtime change auto-invalidates cache on next read");

    ::DeleteFileA(iniPath);
    kkapi_ini_cache::StatRefreshMsForTesting().store(2000u, std::memory_order_relaxed);
    kkapi_ini_cache::ResetForTesting();
}

}  // namespace
int main() {
    unsigned failures=0;
    const auto check=[&](bool ok,const char* name){std::cout<<(ok?"PASS ":"FAIL ")<<name<<'\n';failures+=!ok;};
    WfeSettings requested;UnitInfoSettings info;info.position=2;
    requested.InterfaceHeroOverheadTip=false;info.disableSinglePlayerPause=true;
    auto effective=ResolveWfeFeatures(requested,true,info);
    check(effective.InterfaceHeroOverheadTip,"enabled native resource information retains its shared name frame");
    check(effective.DisablePause,"existing resource no-pause setting reaches the shared WFE controller");
    check(!requested.InterfaceHeroOverheadTip&&!requested.DisablePause&&info.disableSinglePlayerPause,"resolution retains both original saved preferences");
    effective=ResolveWfeFeatures(requested,false,info);
    check(!effective.InterfaceHeroOverheadTip&&!effective.DisablePause,"disabled resource feature cannot enable name frames or no-pause");
    info.position=0;effective=ResolveWfeFeatures(requested,true,info);
    check(!effective.InterfaceHeroOverheadTip&&effective.DisablePause,"separate resource overlay does not force the native name frame");
    info.disableSinglePlayerPause=false;requested.DisablePause=true;
    check(ResolveWfeFeatures(requested,true,info).DisablePause,"existing WFE no-pause setting remains enabled");
    requested.DisablePause=false;
    check(!ResolveWfeFeatures(requested,true,info).DisablePause,"both disabled no-pause settings remain disabled");
    auto shared=SharedFeatureSettings::Parse(nlohmann::json::parse(R"({"UnlockFPS":false,"ShowFPS":false,"FpsLimit":0,"RefreshRate":144,"UnlockMapSize":false,"MouseLock":true,"DisablePause":false,"AutoFullScreen":true})"));
    WarcraftHelperSettings helper;requested=WfeSettings{};info.disableSinglePlayerPause=true;
    shared.Apply(requested,helper,info);
    check(!requested.runtimeUnlockFPS&&!helper.unlockFPS,"shared FPS opt-out reaches both implementations");
    check(!requested.FpsDisplay&&!helper.showFPS&&!helper.fpsLimit&&requested.GraphicsFpsLimit==0,"shared FPS display and unlimited cap cannot fall back to an old enabled preference");
    check(requested.GraphicsRefreshRate==144&&!requested.RemoveMapSizeLimit&&!helper.unlockMapSize,"shared refresh and map-size values reach both backends");
    check(requested.MouseLock&&!requested.DisablePause&&!info.disableSinglePlayerPause&&helper.autoFullScreen,"shared mouse pause and startup values replace effective copies together");
    for(const auto bad:std::vector<nlohmann::json>{false,1,"yes",nlohmann::json::array()}){
        bool rejected=false;try{SharedFeatureSettings::Parse(bad);}catch(...){rejected=true;}check(rejected,"invalid shared feature containers cannot partially apply");
    }
    for(const auto bad:std::vector<nlohmann::json>{1,19,1001,20.0,"300",false}){
        bool rejected=false;try{SharedFeatureSettings::Parse(nlohmann::json{{"FpsLimit",bad}});}catch(...){rejected=true;}check(rejected,"shared FPS values reject invalid range and types");
    }
    requested=WfeSettings{};info=UnitInfoSettings{};
    SharedChatSettings::Apply(nlohmann::json::parse(R"({"NativeSendToAll":false,"Bindings":[{"Backend":0,"enabled":true,"key":"Win+F1","text":"a\nb"},{"Backend":1,"enabled":true,"key":"Ctrl+XButton1","text":"native"},{"Backend":2,"enabled":true,"key":"Ctrl+Alt+E","text":"{name}"}]})"),requested,info);
    check(requested.ChatBindings().size()==1&&requested.ChatBindings()[0].Key=="Ctrl+XButton1"&&!requested.QuickChatSendToAll,"shared chat projects only native rows and preserves channel and mouse chords");
    check(info.chatText=="{name}"&&info.runtimeChatKey=='E'&&info.runtimeChatModifiers==3,"unit template receives its own shared keyboard chord");
    SharedChatSettings::Apply(nlohmann::json::parse(R"({"NativeSendToAll":true,"Bindings":[]})"),requested,info);
    check(requested.ChatBindings().empty()&&info.chatText.empty()&&info.runtimeChatKey==0,"empty shared chat lists cannot restore old native or unit chat defaults");
    TestKkapiFastMemory(check);
    TestYdbasePerfCaches(check);
    TestKkapiRvaLookupCache(check);
    TestKkapiIniCache(check);
    return failures?1:0;
}
