int TestSimulation(bool namesEnabled, bool valuesEnabled) {
    Check(Configure(namesEnabled, valuesEnabled) == nullptr, "Configure independent platform options before initialization");
    g_getName = &PlayerName; g_randomInt = &RandomFixture; g_register = &Bind;
    Check(Attach(reinterpret_cast<void**>(&g_register), reinterpret_cast<void*>(&RegisterHook)) == NO_ERROR,
        "Simulation fixture installs the real native registration hook");
    g_installed = true;
    Check(Configure(!namesEnabled, valuesEnabled) != nullptr, "Installed options require a game restart to change");
    NewMap();
    Check((nativeTable.count(kName) != 0) == namesEnabled, "Username alias follows its own independent switch");
    Check((nativeTable.count(g_simulatedApis[0].name) != 0) == valuesEnabled,
        "Missing simulation natives are added only when simulation is enabled");
    Check(!nativeTable.count("RequestExtraIntegerData") && !nativeTable.count("RequestExtraBooleanData"),
        "Do not fabricate unrelated platform services when their request native is absent");
    for (size_t i = 0; i < 5; ++i) {
        const auto& api = g_simulatedApis[i];
        Bind(reinterpret_cast<Word>(i == 2 ? reinterpret_cast<void*>(&OldItem) : reinterpret_cast<void*>(&OldPlatformName)),
            api.name, api.signature);
    }
    Bind(reinterpret_cast<Word>(&OldPlatformName), kName, kNameSignature);
    Bind(reinterpret_cast<Word>(&ExtraOriginal), "RequestExtraIntegerData", "(IHplayer;SSBIII)I");
    Bind(reinterpret_cast<Word>(&ExtraOriginal), "RequestExtraBooleanData", "(IHplayer;SSBIII)B");
    Check(CallApi(0) == (valuesEnabled ? 1u : 0u), "Red VIP returns true only when simulation is enabled");
    Check(CallApi(1) == (valuesEnabled ? 1u : 0u), "Blue VIP returns true only when simulation is enabled");
    Check(CallApi(2) == (valuesEnabled ? 1u : 0u), "Mall item check returns true only when simulation is enabled");
    Check(CallApi(3) == (valuesEnabled ? 99u : 0u), "Map level returns 99 only when simulation is enabled");
    bool ranks = true;
    std::array<bool, 3> observed{};
    for (int i = 0; i < 30; ++i) {
        const Word rank = CallApi(4);
        ranks &= valuesEnabled ? rank >= 1 && rank <= 3 : rank == 0;
        if (rank >= 1 && rank <= 3) observed[rank - 1] = true;
    }
    Check(ranks && (valuesEnabled ? randomCalls == 30 && randomBounds == std::array<Word,2>{1,3} &&
        observed == std::array<bool,3>{true,true,true} : randomCalls == 0),
        "Rank calls the game random native with 1/3 bounds and does not consume RNG when disabled");
    Check(NativeName(2) == (namesEnabled ? PlayerName(2) : 0), "Simulation does not force username compatibility on");
    const Word rankRequest = CallRequest("RequestExtraIntegerData", 18);
    Check(valuesEnabled ? rankRequest >= 1 && rankRequest <= 3 : rankRequest == 0xf00d,
        "Bundled scripted rank wrapper is covered through integer request 18");
    Check(CallRequest("RequestExtraBooleanData", 92, 3) == (valuesEnabled ? 1u : 0xf00du) &&
        CallRequest("RequestExtraBooleanData", 92, 4) == (valuesEnabled ? 1u : 0xf00du),
        "Bundled scripted VIP wrappers are covered through identity request 92 IDs 3/4");
    Check(CallRequest("RequestExtraBooleanData", 92, 2) == 0xf00d &&
        extraArgs == std::array<Word,8>{92,1,31,32,1,2,35,36}, "Other identity types preserve all original parameters and result");
    Check(CallRequest("RequestExtraIntegerData", 17) == 0xf00d &&
        extraArgs == std::array<Word,8>{17,1,31,32,1,34,35,36}, "Other integer requests preserve all original parameters and result");
    for (size_t i = 0; i < g_simulatedApis.size(); ++i) {
        const auto& api = g_simulatedApis[i];
        Bind(reinterpret_cast<Word>(&OldPlatformName), api.name, "(I)S");
        Check(nativeTable.at(api.name).function == reinterpret_cast<Word>(&OldPlatformName),
            "Simulation does not replace a native with an incompatible signature");
        const auto original = i >= 5 ? reinterpret_cast<void*>(&ExtraOriginal) :
            (i == 2 ? reinterpret_cast<void*>(&OldItem) : reinterpret_cast<void*>(&OldPlatformName));
        Bind(reinterpret_cast<Word>(original), api.name, api.signature);
    }
    // Existing Lua closures must retain their opaque metadata while the address is repaired.
    for (size_t i = 0; i < 5; ++i) {
        const auto& api = g_simulatedApis[i];
        Add(reinterpret_cast<Word>(i == 2 ? reinterpret_cast<void*>(&OldItem) : reinterpret_cast<void*>(&OldPlatformName)),
            api.name, api.signature);
    }
    Add(reinterpret_cast<Word>(&OldPlatformName), kName, kNameSignature);
    Add(reinterpret_cast<Word>(&ExtraOriginal), "RequestExtraIntegerData", "(IHplayer;SSBIII)I");
    Add(reinterpret_cast<Word>(&ExtraOriginal), "RequestExtraBooleanData", "(IHplayer;SSBIII)B");
    auto state = luaL_newstate(); luaL_openlibs(state); InstallSimulationModule(state);
    Check(RunLua(state, "local j=require 'jass.japi'; saved_red=j.DzAPI_Map_IsRedVIP; saved_blue=j.DzAPI_Map_IsBlueVIP; "
        "saved_item=j.DzAPI_Map_HasMallItem; saved_level=j.DzAPI_Map_GetMapLevel; saved_rank=j.DzAPI_Map_GetMapLevelRank; "
        "assert(not saved_red(1) and not saved_blue(1) and not saved_item(1,'物品') and saved_level(1)==0 and saved_rank(1)==0)"),
        "Cache real Lua closures before installation and reproduce the original platform values");
    LuaBindings bindings; bindings.add = &Add; bindings.addValue = &InsertValue; bindings.hook = &ChangeJapi;
    bindings.tableHook = &Change; bindings.find = &Find; bindings.address = reinterpret_cast<GetAddress>(&Address);
    Check(InstallLua(bindings) == nullptr, "Install shared Lua compatibility hooks");
    const char* script = valuesEnabled ?
        "assert(saved_red(1) and saved_blue(1) and saved_item(1,'物品') and saved_level(1)==99); "
        "local r=saved_rank(1); assert(r>=1 and r<=3); local j=require 'jass.japi'; "
        "assert(j.RequestExtraBooleanData(92,1,nil,nil,false,3,0,0)); "
        "r=j.RequestExtraIntegerData(18,1,nil,nil,false,0,0,0); assert(r>=1 and r<=3)" :
        "assert(not saved_red(1) and not saved_blue(1) and not saved_item(1,'物品') and saved_level(1)==0 and saved_rank(1)==0); "
        "assert(require('jass.japi').RequestExtraIntegerData(18,1,nil,nil,false,0,0,0)==0xf00d)";
    Check(RunLua(state, script), "Cached Lua closures and scripted request wrappers follow the simulation switch");
    for (size_t i = 0; i < 5; ++i) {
        const auto& api = g_simulatedApis[i];
        const Word original = reinterpret_cast<Word>(i == 2 ? reinterpret_cast<void*>(&OldItem) : reinterpret_cast<void*>(&OldPlatformName));
        Add(original, api.name, api.signature);
        Word old{}; ChangeJapi(api.name, &old, original); Change(api.name, &old, original);
        Check(RunLua(state, script), "Later add/hook/table registration preserves the selected Lua simulation behavior");
        const auto stable = Find(api.name);
        RefreshLua();
        Check(Find(api.name) == stable, "Refresh preserves cached simulated API metadata");
        auto value = const_cast<Value*>(static_cast<const Value*>(stable));
        const Word result = value->result; value->result = 'S';
        Check(!PatchValue(api.name, api.signature), "Refuse incompatible simulated Lua result type");
        value->result = result; const Word param = value->types[0]; value->types[0] = 'R';
        Check(!PatchValue(api.name, api.signature), "Refuse incompatible simulated Lua parameter type");
        value->types[0] = param;
    }
    Add(reinterpret_cast<Word>(&ExtraLater), "RequestExtraIntegerData", "(IHplayer;SSBIII)I");
    Check(CallRequest("RequestExtraIntegerData", 17) == 0xf00d,
        "Late integer registration preserves the current VM forwarding implementation");
    Check(reinterpret_cast<ExtraString>(queued.back().second.function)(17,1,31,32,1,34,35,36) == 0xbeef,
        "Queued integer registration preserves its own forwarding implementation");
    Add(reinterpret_cast<Word>(&ExtraLater), "RequestExtraBooleanData", "(IHplayer;SSBIII)B");
    Check(CallRequest("RequestExtraBooleanData", 92, 2) == 0xf00d,
        "Late boolean registration preserves the current VM forwarding implementation");
    Check(reinterpret_cast<ExtraString>(queued.back().second.function)(92,1,31,32,1,2,35,36) == 0xbeef,
        "Queued boolean registration preserves its own forwarding implementation");
    lua_close(state);
    for (int map = 0; map < 3; ++map) {
        NewMap(); state = luaL_newstate(); luaL_openlibs(state); InstallSimulationModule(state);
        Check(RunLua(state, valuesEnabled ? "local j=require 'jass.japi'; assert(j.DzAPI_Map_IsRedVIP(1) and "
            "j.DzAPI_Map_IsBlueVIP(1) and j.DzAPI_Map_HasMallItem(1,'物品') and j.DzAPI_Map_GetMapLevel(1)==99); "
            "local r=j.DzAPI_Map_GetMapLevelRank(1); assert(r>=1 and r<=3)" :
            "local j=require 'jass.japi'; assert(not j.DzAPI_Map_IsRedVIP(1) and not j.DzAPI_Map_HasMallItem(1,'物品') and j.DzAPI_Map_GetMapLevel(1)==0)"),
            "New JASS/Lua map VMs retain the selected simulated values");
        Check(CallRequest("RequestExtraIntegerData", 17) == 0xbeef && CallRequest("RequestExtraBooleanData", 92, 2) == 0xbeef,
            "New VMs preserve independent integer and boolean original forwarding");
        lua_close(state);
    }
    std::printf("Platform simulation: %d PASS, %d FAIL\n", passed, failed);
    return failed ? 1 : 0;
}
}

int TestEditableSimulation(const char* mode) {
    const bool original = std::strcmp(mode, "--editable-original") == 0;
    const bool random = std::strcmp(mode, "--editable-random") == 0;
    PlatformSimulationSettings settings;
    settings.redVip = false; settings.mallItems = false;
    settings.blueVip = !original; settings.mapLevelEnabled = !original;
    settings.mapLevel = 7; settings.fixedRank = 22;
    settings.rankMode = original ? "off" : random ? "random" : "fixed";
    settings.rankMinimum = 4; settings.rankMaximum = 9;
    Check(Configure(false, true, settings) == nullptr, "Configure editable platform settings before hooks are installed");
    g_getName = &PlayerName; g_randomInt = &RandomFixture; g_register = &Bind;
    Check(Attach(reinterpret_cast<void**>(&g_register), reinterpret_cast<void*>(&RegisterHook)) == NO_ERROR,
        "Editable platform fixture uses the real native binder hook");
    g_installed = true; NewMap();
    Check(nativeTable.count("DzAPI_Map_IsRedVIP")&&nativeTable.count("DzAPI_Map_HasMallItem")&&CallApi(0)==0&&CallApi(2)==0,
        "Individually disabled simulations install inert aliases for later live enabling without granting values");
    for (size_t i = 0; i < 5; ++i) {
        const auto& api = g_simulatedApis[i];
        const Word function = reinterpret_cast<Word>(i == 2 ? reinterpret_cast<void*>(&OldItem) : reinterpret_cast<void*>(&OldPlatformName));
        Bind(function, api.name, api.signature); Add(function, api.name, api.signature);
    }
    Bind(reinterpret_cast<Word>(&ExtraOriginal), "RequestExtraIntegerData", "(IHplayer;SSBIII)I");
    Bind(reinterpret_cast<Word>(&ExtraOriginal), "RequestExtraBooleanData", "(IHplayer;SSBIII)B");
    Add(reinterpret_cast<Word>(&ExtraOriginal), "RequestExtraIntegerData", "(IHplayer;SSBIII)I");
    Add(reinterpret_cast<Word>(&ExtraOriginal), "RequestExtraBooleanData", "(IHplayer;SSBIII)B");
    Check(CallApi(0) == 0 && CallApi(2) == 0 && CallApi(1) == (original ? 0u : 1u) && CallApi(3) == (original ? 0u : 7u),
        "Per-API switches preserve original red/mall results while selected blue/level values apply");
    const Word rank = CallApi(4);
    Check(original ? rank == 0 && randomCalls == 0 : random ? rank >= 4 && rank <= 9 && randomBounds == std::array<Word,2>{4,9} : rank == 22 && randomCalls == 0,
        "Edited random bounds, fixed rank and original rank modes apply without unwanted RNG consumption");
    Check(CallRequest("RequestExtraBooleanData", 92, 4) == 0xf00d && CallRequest("RequestExtraBooleanData", 92, 3) == (original ? 0xf00du : 1u),
        "VIP request wrapper respects independently disabled red and enabled blue options");
    const Word requestedRank = CallRequest("RequestExtraIntegerData", 18);
    Check(original ? requestedRank == 0xf00d : random ? requestedRank >= 4 && requestedRank <= 9 : requestedRank == 22,
        "Integer rank wrapper follows editable rank mode and values");
    LuaBindings bindings; bindings.add = &Add; bindings.addValue = &InsertValue; bindings.hook = &ChangeJapi;
    bindings.tableHook = &Change; bindings.find = &Find; bindings.address = reinterpret_cast<GetAddress>(&Address);
    Check(InstallLua(bindings) == nullptr, "Install Lua support for editable simulation settings");
    for (int map = 0; map < 3; ++map) {
        NewMap(); auto state = luaL_newstate(); luaL_openlibs(state); InstallSimulationModule(state);
        Check(RunLua(state, original ? "local j=require 'jass.japi'; assert(not j.DzAPI_Map_IsRedVIP(1) and not j.DzAPI_Map_IsBlueVIP(1) "
            "and not j.DzAPI_Map_HasMallItem(1,'item') and j.DzAPI_Map_GetMapLevel(1)==0 and j.DzAPI_Map_GetMapLevelRank(1)==0)" :
            random ? "local j=require 'jass.japi'; assert(not j.DzAPI_Map_IsRedVIP(1) and j.DzAPI_Map_IsBlueVIP(1) and "
            "not j.DzAPI_Map_HasMallItem(1,'item') and j.DzAPI_Map_GetMapLevel(1)==7); local r=j.DzAPI_Map_GetMapLevelRank(1); assert(r>=4 and r<=9)" :
            "local j=require 'jass.japi'; assert(not j.DzAPI_Map_IsRedVIP(1) and j.DzAPI_Map_IsBlueVIP(1) and "
            "not j.DzAPI_Map_HasMallItem(1,'item') and j.DzAPI_Map_GetMapLevel(1)==7 and j.DzAPI_Map_GetMapLevelRank(1)==22)"),
            "Edited settings and preserved original natives survive recreated JASS/Lua VMs");
        lua_close(state);
    }
    settings.fixedRank = 55;
    Check(Configure(false, true, settings) != nullptr, "Editing detailed settings after native initialization requires a game restart");
    g_settingsThread=GetCurrentThreadId();
    const auto redFn=reinterpret_cast<GetName>(nativeTable.at(g_simulatedApis[0].name).function);
    const auto levelFn=reinterpret_cast<GetName>(nativeTable.at(g_simulatedApis[3].name).function);
    settings.redVip=true;settings.mapLevelEnabled=true;settings.mapLevel=42;settings.rankMode="fixed";settings.fixedRank=8;
    Check(!Reload(settings)&&redFn(1)==1&&levelFn(1)==42&&CallApi(4)==8,"cached JASS function pointers use live checkbox level and rank values without registering again");
    auto newOriginal=+[](Word)->Word{return 77;};
    Bind(reinterpret_cast<Word>(newOriginal),g_simulatedApis[3].name,g_simulatedApis[3].signature);
    settings.redVip=false;settings.mapLevelEnabled=false;settings.rankMode="off";
    Check(!Reload(settings)&&redFn(1)==0&&levelFn(1)==0&&CallApi(3)==77,"disabling a live native restores each VM original independently instead of aliasing a newer registration");
    auto state=luaL_newstate();luaL_openlibs(state);InstallSimulationModule(state);
    Check(RunLua(state,"cachedLevel=(require 'jass.japi').DzAPI_Map_GetMapLevel"),"cache a real Lua native closure before a live value update");
    settings.mapLevelEnabled=true;settings.mapLevel=123;
    Check(!Reload(settings)&&RunLua(state,"assert(cachedLevel(1)==123)"),"an existing Lua closure observes updated inner settings on its next invocation");lua_close(state);
    std::printf("Editable platform: %d PASS, %d FAIL\n", passed, failed);
    return failed ? 1 : 0;
}

namespace {
using CacheKey = std::tuple<Word,std::string,std::string>;
std::map<std::string,Word> fixtureCaches;
std::map<CacheKey,Word> fixtureIntegers;
std::map<CacheKey,std::string> fixtureStrings;
std::string FixtureText(Word handle) {
    if (!handle) return {};
    const Word object = reinterpret_cast<const Word*>(handle)[2];
    return reinterpret_cast<const char*>(reinterpret_cast<const Word*>(object)[7]);
}
__declspec(noinline) Word __cdecl InitCacheFixture(Word name) {
    const auto text = FixtureText(name);
    return fixtureCaches.try_emplace(text, static_cast<Word>(0x300 + fixtureCaches.size())).first->second;
}
__declspec(noinline) Word __cdecl ReadCacheFixture(Word cache, Word mission, Word key) {
    const auto found = fixtureIntegers.find({cache,FixtureText(mission),FixtureText(key)});
    return found == fixtureIntegers.end() ? 0 : found->second;
}
__declspec(noinline) Word __cdecl HasCacheFixture(Word cache, Word mission, Word key) {
    return static_cast<Word>(fixtureIntegers.count({cache,FixtureText(mission),FixtureText(key)}));
}
__declspec(noinline) void __cdecl FlushCacheFixture(Word cache) { (void)cache; }
__declspec(noinline) Word __cdecl StoreCacheFixture(Word cache, Word mission, Word key, Word value) {
    fixtureStrings[{cache,FixtureText(mission),FixtureText(key)}] = FixtureText(value); return 1;
}
__declspec(noinline) Word __cdecl PlayerFixture(Word id) { return id < 16 ? id + 1 : 0; }
const char* __cdecl StringIdFixture(Word id) {
    const auto it = names.find(id - kStringBase); return it == names.end() ? nullptr : it->second.c_str();
}
__declspec(noinline) Word __cdecl ExistingSave(Word,Word,Word) { return 73; }
int TestLegacyPlatform(const char* mode) {
    const bool billing = std::strcmp(mode, "--legacy-billing-disabled") != 0;
    const bool name = std::strcmp(mode, "--legacy-billing-no-name") != 0;
    const bool filtered = std::strcmp(mode, "--legacy-billing-filter") == 0;
    PlatformSimulationSettings settings; settings.legacyBilling = billing; settings.legacyItemCount = 3;
    if (filtered) settings.legacyItemKeys = " 10055580\r\n10055581\n";
    Check(Configure(name, true, settings) == nullptr, "Configure independent legacy billing and name compatibility");
    g_getName = &PlayerName; g_register = &Bind; g_player = &PlayerFixture;
    g_cacheInit = &InitCacheFixture; g_cacheFlush = &FlushCacheFixture;
    g_cacheReadInteger = &ReadCacheFixture; g_cacheHasInteger = &HasCacheFixture; g_cacheStoreString = &StoreCacheFixture;
    g_readStringId = &StringIdFixture; g_stringLayoutVerified = true;
    LONG error = DetourTransactionBegin();
    if (error == NO_ERROR) error = DetourUpdateThread(GetCurrentThread());
    for (auto hook : std::vector<std::pair<void**,void*>>{
        {reinterpret_cast<void**>(&g_register), reinterpret_cast<void*>(&RegisterHook)},
        {reinterpret_cast<void**>(&g_cacheInit), reinterpret_cast<void*>(&CacheInitHook)},
        {reinterpret_cast<void**>(&g_cacheFlush), reinterpret_cast<void*>(&CacheFlushHook)},
        {reinterpret_cast<void**>(&g_cacheReadInteger), reinterpret_cast<void*>(&CacheReadIntegerHook)},
        {reinterpret_cast<void**>(&g_cacheHasInteger), reinterpret_cast<void*>(&CacheHasIntegerHook)}})
        if (error == NO_ERROR) error = DetourAttach(hook.first, hook.second);
    if (error == NO_ERROR) error = DetourTransactionCommit(); else DetourTransactionAbort();
    Check(error == NO_ERROR, "Legacy fixture uses actual Detours on binder and cache natives");
    g_installed = true; NewMap();
    Check(nativeTable.count(kLegacyName) == static_cast<size_t>(name) && nativeTable.count(kLegacySave) == static_cast<size_t>(name),
        "Missing legacy natives follow the player-name compatibility switch");
    const Word mission = Input(u8"道具"), status = Input(u8"状态"), item = Input("10055580"), other = Input("99999999");
    const Word cache = InitCacheFixture(Input("11billing@A"));
    Check(ReadCacheFixture(cache,mission,item) == (billing ? 3u : 0u) && HasCacheFixture(cache,status,item) == static_cast<Word>(billing),
        "Replay map's YDWERPGBillingGetItem/HasStatus calls against an initially empty platform cache");
    Check(ReadCacheFixture(cache,mission,other) == (billing && !filtered ? 3u : 0u),
        "Configured commodity IDs filter the missing-data simulation");
    fixtureIntegers[{cache,u8"道具","10055580"}] = 7;
    Check(ReadCacheFixture(cache,mission,item) == 7, "Existing commodity quantity wins over simulation");
    fixtureIntegers[{cache,u8"道具","10055580"}] = 0;
    Check(ReadCacheFixture(cache,mission,item) == 0 && HasCacheFixture(cache,mission,item),
        "An explicitly stored zero remains zero rather than being mistaken for missing data");
    fixtureIntegers.clear();
    Check(ReadCacheFixture(cache,Input("rank"),item) == 0, "Unrelated sections in a billing cache are preserved");
    for (const char* filename : {"11.s","11SAV@A","11billing@Q","11billing@AA","ordinary-map-cache"}) {
        const auto ordinary = InitCacheFixture(Input(filename));
        Check(ReadCacheFixture(ordinary,mission,item) == 0 && !HasCacheFixture(ordinary,status,item),
            "No simulated goods are returned for unrelated or malformed cache names");
    }
    const Word p16 = InitCacheFixture(Input("11billing@P"));
    Check(ReadCacheFixture(p16,mission,item) == (billing ? 3u : 0u), "Legacy cache identification covers all 16 valid player slots");
    Check(!BillingEntry(cache,0,item) && !BillingEntry(cache,mission,0) && !BillingEntry(cache,mission,Input("")),
        "Invalid or empty VM strings do not qualify as billing entries");
    FlushCacheFixture(cache);
    Check(!g_billingCaches.count(cache) && ReadCacheFixture(cache,mission,item) == 0, "Flushed cache handles no longer qualify for simulation");
    FlushCacheFixture(p16);
    Check(g_billingCacheCount.load(std::memory_order_acquire) == 0 && g_billingBloom.load(std::memory_order_acquire) == 0 &&
        !BillingEntry(p16, mission, item),
        "PC-09 flushing all billing caches clears lock-free count and bloom fast-filter");
    const Word remote = InitCacheFixture(Input("11.s"));
    if (name) {
        const auto realName = reinterpret_cast<GetName>(nativeTable.at(kLegacyName).function);
        Check(realName(3) == PlayerName(3), "EXGetPlayerRealName preserves actual Unicode player-name string ID");
        const auto save = reinterpret_cast<Word(__cdecl*)(Word,Word,Word)>(nativeTable.at(kLegacySave).function);
        Check(save(0,Input("key"),Input(u8"存檔😺")) == 1 && fixtureStrings[{remote,u8"汽水玩家","key"}] == u8"存檔😺",
            "EXNetSaveRemoteData stores into 11.s under the requested player's name using a proper input object");
        Check(save(1,Input("key"),Input("two")) == 1 && fixtureStrings[{remote,"Player Two","key"}] == "two",
            "Local remote-data fallback keeps different players isolated");
        Check(!save(16,item,item) && !save(static_cast<Word>(-1),item,item) && !save(0,0,item),
            "Local saving rejects invalid player IDs and invalid keys");
        FlushCacheFixture(remote);
        Check(!save(0,item,item), "Local saving returns false after remote cache is flushed");
        Add(reinterpret_cast<Word>(&OldPlatformName), kLegacyName, kNameSignature);
    }
    LuaBindings bindings; bindings.add = &Add; bindings.addValue = &InsertValue; bindings.hook = &ChangeJapi;
    bindings.tableHook = &Change; bindings.find = &Find; bindings.address = reinterpret_cast<GetAddress>(&Address);
    Check(InstallLua(bindings) == nullptr, "Install shared Lua hooks for the legacy native aliases");
    if (name) {
        auto state = luaL_newstate(); luaL_openlibs(state); InstallSimulationModule(state);
        // Add the legacy functions to the real Lua fixture table.
        lua_getglobal(state,"package"); lua_getfield(state,-1,"loaded"); lua_getfield(state,-1,"jass.japi");
        for (const char* alias : {kLegacyName,kLegacySave}) {
            lua_pushlightuserdata(state,const_cast<void*>(Find(alias))); lua_pushcclosure(state,LuaNative,1); lua_setfield(state,-2,alias);
        }
        lua_pop(state,3);
        InitCacheFixture(Input("11.s"));
        Check(RunLua(state,"local j=require 'jass.japi'; assert(j.EXGetPlayerRealName(1)=='汽水玩家'); assert(j.EXNetSaveRemoteData(0,'lua','中文')); saved_ex_name=j.EXGetPlayerRealName"),
            "Actual Lua VM can call both legacy natives with Unicode arguments");
        Word old{}; ChangeJapi(kLegacyName,&old,reinterpret_cast<Word>(&OldPlatformName));
        Check(RunLua(state,"assert(saved_ex_name(2)=='Player Two')"), "Late Lua hook cannot undo the legacy player-name compatibility");
        Add(reinterpret_cast<Word>(&ExistingSave), kLegacySave, kLegacySaveSignature);
        Bind(reinterpret_cast<Word>(&ExistingSave), kLegacySave, kLegacySaveSignature);
        Check(reinterpret_cast<Word(__cdecl*)(Word,Word,Word)>(nativeTable.at(kLegacySave).function)(0,item,item) == 73,
            "A later real platform saving native takes precedence over the local fallback");
        lua_close(state);
    }
    NewMap();
    Check(g_remoteCache == 0 && g_billingCaches.empty(), "New map resets all legacy cache handles before globals initialize");
    const Word fresh = InitCacheFixture(Input("11billing@A"));
    Check(ReadCacheFixture(fresh,mission,item) == (billing ? 3u : 0u), "Commodity simulation still works after rebuilding the map VM");
    std::printf("Legacy platform: %d PASS, %d FAIL\n",passed,failed); return failed ? 1 : 0;
}
}
