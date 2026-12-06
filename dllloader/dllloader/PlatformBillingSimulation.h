bool BillingEntry(Word cache, Word mission, Word key) {
    if (!g_localValuesEnabled || !g_legacyBillingAtomic.load(std::memory_order_acquire) ||
        g_billingCacheCount.load(std::memory_order_acquire) == 0) return false;
    const uint64_t mask = BillingBloomMask(cache);
    if ((g_billingBloom.load(std::memory_order_acquire) & mask) != mask) return false;
    char sectionBuf[36]{};
    size_t sectionLen = 0;
    if (!InputTextFast(mission, sectionBuf, sizeof(sectionBuf), 32, sectionLen)) return false;
    constexpr const char kProp[] = u8"道具";
    constexpr const char kState[] = u8"状态";
    const bool validSection =
        (sectionLen == sizeof(kProp) - 1 && std::memcmp(sectionBuf, kProp, sizeof(kProp) - 1) == 0) ||
        (sectionLen == sizeof(kState) - 1 && std::memcmp(sectionBuf, kState, sizeof(kState) - 1) == 0);
    if (!validSection) return false;
    char itemBuf[260]{};
    size_t itemLen = 0;
    if (!InputTextFast(key, itemBuf, sizeof(itemBuf), 256, itemLen) || itemLen == 0) return false;
    try {
        SharedSimLock lock;
        if (!g_simulation.legacyBilling || g_billingCaches.count(cache) == 0) return false;
        if (g_itemKeys.empty()) return true;
        return g_itemKeys.count(std::string(itemBuf, itemLen)) != 0;
    } catch (...) {
        return false;
    }
}
Word __cdecl CacheReadIntegerHook(Word cache, Word mission, Word key) {
    const Word result = g_cacheReadInteger(cache, mission, key);
    // Existing platform/map data, including a stored zero, always wins.
    if (result || !BillingEntry(cache, mission, key) || g_cacheHasInteger(cache, mission, key)) return result;
    SharedSimLock lock;
    return static_cast<Word>(g_simulation.legacyItemCount);
}
Word __cdecl CacheHasIntegerHook(Word cache, Word mission, Word key) {
    const Word result = g_cacheHasInteger(cache, mission, key);
    return result || BillingEntry(cache, mission, key) ? 1 : 0;
}
Word __cdecl LocalSaveRemoteData(Word id, Word key, Word value) {
    Word remoteCache = 0;
    {
        SharedSimLock lock;
        remoteCache = g_remoteCache;
    }
    if (id >= 16 || !remoteCache || !g_player || !g_cacheStoreString || !g_readStringId) return 0;
    const Word player = g_player(id), nameId = player ? g_getName(player) : 0;
    if (!nameId) return 0;
    try {
        std::string name, item;
        if (!ReadText(g_readStringId(nameId), name, 1024) || name.empty() || !InputText(key, item) || item.empty()) return 0;
        // Build only the verified input-string view; StoreString copies the bytes.
        // Keep the actual key/value VM objects and the engine's return value.
        std::array<Word, 8> mission{};
        mission[2] = reinterpret_cast<Word>(mission.data());
        mission[7] = reinterpret_cast<Word>(name.c_str());
        return g_cacheStoreString(remoteCache, reinterpret_cast<Word>(mission.data()), key, value);
    } catch (...) {
        return 0;
    }
}

SRWLOCK g_wrapperPoolLock = SRWLOCK_INIT;
struct WrapperPoolLock : LoaderWinUtils::ScopedSrwExclusive {
    WrapperPoolLock() noexcept : LoaderWinUtils::ScopedSrwExclusive(g_wrapperPoolLock) {}
};

constexpr size_t kExtraSlots = 32;

Word WrapSlotPool(
    Word function,
    std::array<ExtraString, kExtraSlots>& originals,
    const std::array<ExtraString, kExtraSlots>& wrappers) noexcept {
    const auto original = reinterpret_cast<ExtraString>(function);
    WrapperPoolLock lock;
    for (size_t i = 0; i < kExtraSlots; ++i) {
        if (original == wrappers[i]) return function;
        if (original && original == originals[i]) return reinterpret_cast<Word>(wrappers[i]);
    }
    if (!Accessible(reinterpret_cast<const void*>(function), 1, true)) return function;
    for (size_t i = 0; i < kExtraSlots; ++i) {
        if (!originals[i]) {
            originals[i] = original;
            return reinterpret_cast<Word>(wrappers[i]);
        }
    }
    return function;
}

std::array<ExtraString, kExtraSlots> g_extraOriginals{};
template<size_t Index>
Word __cdecl LocalExtraString(Word request, Word player, Word first, Word second,
    Word flag, Word fourth, Word fifth, Word sixth) {
    if (request == kNameRequest) return g_getName(player);
    return g_extraOriginals[Index](request, player, first, second, flag, fourth, fifth, sixth);
}
template<size_t... Indices>
constexpr auto ExtraWrappers(std::index_sequence<Indices...>) {
    return std::array<ExtraString, sizeof...(Indices)>{&LocalExtraString<Indices>...};
}
constexpr auto g_extraWrappers = ExtraWrappers(std::make_index_sequence<kExtraSlots>{});
Word WrapExtra(Word function) { return WrapSlotPool(function, g_extraOriginals, g_extraWrappers); }

Word __cdecl TrueForPlayer(Word) { return 1; }
Word __cdecl TrueForItem(Word, Word) { return 1; }
Word __cdecl MapLevel(Word) {
    SharedSimLock lock;
    return static_cast<Word>(g_simulation.mapLevel);
}
Word __cdecl MapRank(Word) {
    bool isFixed = false;
    int fixedRank = 0, rankMinimum = 1, rankMaximum = 1;
    {
        SharedSimLock lock;
        isFixed = (g_simulation.rankMode == "fixed");
        fixedRank = g_simulation.fixedRank;
        rankMinimum = g_simulation.rankMinimum;
        rankMaximum = g_simulation.rankMaximum;
    }
    if (isFixed) return static_cast<Word>(fixedRank);
    return g_randomInt ? g_randomInt(static_cast<Word>(rankMinimum), static_cast<Word>(rankMaximum)) : 0;
}

// Keep one exact forwarding target per registration. Cached VM/Lua wrappers
// remain valid when a sub-option is disabled again, including absent natives.
// Also remember the first discovered real platform implementation per API
// so early slot [0] wrappers (installed before kkapi_local_plugin registers)
// forward disabled sub-options to dz_w3_plugin.ini instead of returning 0, and
// ydbase replays of slot [0] never clobber a slot bound to the real native.
std::array<std::array<Word,kExtraSlots>,5> g_nativeOriginals{};
std::array<std::atomic<Word>,5> g_discoveredOriginals{};
template<size_t Api,size_t Slot> Word __cdecl LivePlayer(Word player){
    if constexpr(Api==0){bool enabled=false;{SharedSimLock lock;enabled=g_simulation.redVip;}if(enabled)return 1;}
    if constexpr(Api==1){bool enabled=false;{SharedSimLock lock;enabled=g_simulation.blueVip;}if(enabled)return 1;}
    if constexpr(Api==3){bool enabled=false;{SharedSimLock lock;enabled=g_simulation.mapLevelEnabled;}if(enabled)return MapLevel(player);}
    if constexpr(Api==4){
        bool shouldSimulate=false;
        {SharedSimLock lock;shouldSimulate=g_simulation.rankMode!="off"&&(g_randomInt||g_simulation.rankMode=="fixed");}
        if(shouldSimulate)return MapRank(player);
    }
    Word original=g_nativeOriginals[Api][Slot];
    if constexpr(Slot==0){
        if(!original)original=g_discoveredOriginals[Api].load(std::memory_order_acquire);
    }
    return original?reinterpret_cast<GetName>(original)(player):0;
}
template<size_t Slot> Word __cdecl LiveItem(Word player,Word key){
    bool enabled=false;
    {SharedSimLock lock;enabled=g_simulation.mallItems;}
    if(enabled)return 1;
    Word original=g_nativeOriginals[2][Slot];
    if constexpr(Slot==0){
        if(!original)original=g_discoveredOriginals[2].load(std::memory_order_acquire);
    }
    return original?reinterpret_cast<Word(__cdecl*)(Word,Word)>(original)(player,key):0;
}
template<size_t Api,size_t... Slot> std::array<Word,sizeof...(Slot)> PlayerWrappers(std::index_sequence<Slot...>){
    if constexpr(Api==2)return {reinterpret_cast<Word>(&LiveItem<Slot>)...};
    else return {reinterpret_cast<Word>(&LivePlayer<Api,Slot>)...};
}
const std::array<std::array<Word,kExtraSlots>,5> g_liveWrappers{{
    PlayerWrappers<0>(std::make_index_sequence<kExtraSlots>{}),PlayerWrappers<1>(std::make_index_sequence<kExtraSlots>{}),
    PlayerWrappers<2>(std::make_index_sequence<kExtraSlots>{}),PlayerWrappers<3>(std::make_index_sequence<kExtraSlots>{}),
    PlayerWrappers<4>(std::make_index_sequence<kExtraSlots>{})}};

// Integer and boolean requests also retain one forwarding target per platform
// implementation, including registrations queued for future VMs.
std::array<std::array<ExtraString, kExtraSlots>, 2> g_requestOriginals{};
template<size_t Kind, size_t Index>
Word __cdecl LocalRequest(Word request, Word player, Word first, Word second,
    Word flag, Word fourth, Word fifth, Word sixth) {
    if constexpr (Kind == 0) {
        if (request == 18) {
            bool shouldSimulate = false;
            {
                SharedSimLock lock;
                shouldSimulate = g_simulation.rankMode != "off" && (g_randomInt || g_simulation.rankMode == "fixed");
            }
            if (shouldSimulate) return MapRank(player);
        }
    } else {
        // The bundled DzAPI.j maps red/blue VIP through identity IDs 4/3.
        if (request == 92 && (fourth == 3 || fourth == 4)) {
            bool granted = false;
            {
                SharedSimLock lock;
                granted = (fourth == 3 && g_simulation.blueVip) || (fourth == 4 && g_simulation.redVip);
            }
            if (granted) return 1;
        }
    }
    return g_requestOriginals[Kind][Index](request, player, first, second, flag, fourth, fifth, sixth);
}
template<size_t Kind, size_t... Indices>
constexpr auto RequestWrappers(std::index_sequence<Indices...>) {
    return std::array<ExtraString, sizeof...(Indices)>{&LocalRequest<Kind, Indices>...};
}
constexpr std::array<std::array<ExtraString, kExtraSlots>, 2> g_requestWrappers = {
    RequestWrappers<0>(std::make_index_sequence<kExtraSlots>{}),
    RequestWrappers<1>(std::make_index_sequence<kExtraSlots>{})
};
Word WrapRequest(Word function, size_t kind) {
    return WrapSlotPool(function, g_requestOriginals[kind], g_requestWrappers[kind]);
}

struct SimulatedApi {
    const char* name;
    const char* signature;
    Word replacement;
    bool seen = false;
};
std::array<SimulatedApi, 7> g_simulatedApis{{
    {"DzAPI_Map_IsRedVIP", "(Hplayer;)B", reinterpret_cast<Word>(&TrueForPlayer)},
    {"DzAPI_Map_IsBlueVIP", "(Hplayer;)B", reinterpret_cast<Word>(&TrueForPlayer)},
    {"DzAPI_Map_HasMallItem", "(Hplayer;S)B", reinterpret_cast<Word>(&TrueForItem)},
    {"DzAPI_Map_GetMapLevel", "(Hplayer;)I", reinterpret_cast<Word>(&MapLevel)},
    {"DzAPI_Map_GetMapLevelRank", "(Hplayer;)I", reinterpret_cast<Word>(&MapRank)},
    {"RequestExtraIntegerData", "(IHplayer;SSBIII)I", 0},
    {"RequestExtraBooleanData", "(IHplayer;SSBIII)B", 0}
}};
Word SimulatedReplacement(const SimulatedApi& api, Word function) {
    size_t index=0;
    while(index<g_simulatedApis.size()&&std::strcmp(api.name,g_simulatedApis[index].name)!=0)++index;
    if(index<5){
        if(!function){
            const Word discovered=g_discoveredOriginals[index].load(std::memory_order_acquire);
            if(discovered)function=discovered;
            else return g_liveWrappers[index][0];
        }
        WrapperPoolLock lock;
        if(function==g_liveWrappers[index][0]){
            const Word discovered=g_discoveredOriginals[index].load(std::memory_order_acquire);
            if(discovered){
                for(size_t slot=1;slot<kExtraSlots;++slot)if(g_nativeOriginals[index][slot]==discovered)return g_liveWrappers[index][slot];
            }
            return function;
        }
        for(size_t slot=1;slot<kExtraSlots;++slot)if(function==g_liveWrappers[index][slot])return function;
        Word expected=0;
        g_discoveredOriginals[index].compare_exchange_strong(expected,function,std::memory_order_acq_rel,std::memory_order_acquire);
        if(!g_nativeOriginals[index][0])g_nativeOriginals[index][0]=function;
        for(size_t slot=1;slot<kExtraSlots;++slot)if(g_nativeOriginals[index][slot]==function)return g_liveWrappers[index][slot];
        for(size_t slot=1;slot<kExtraSlots;++slot)if(!g_nativeOriginals[index][slot]){g_nativeOriginals[index][slot]=function;return g_liveWrappers[index][slot];}
        return function;
    }
    return api.replacement ? api.replacement : WrapRequest(function,
        api.signature[std::strlen(api.signature) - 1] == 'I' ? 0 : 1);
}
