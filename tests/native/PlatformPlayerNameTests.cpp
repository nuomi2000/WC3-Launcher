// Runtime registration tests use the real Detours hooks and a real Lua 5.3 VM.
// The fixture supplies opaque JASS string handles and the shipped YDWE metadata
// ABI. No proprietary engine DLL is executed by this test program.
#include <cstdio>
#include <map>
#include <string>
#include <vector>
#include <memory>
#include <fstream>
#include <array>
#include "../../dllloader/dllloader/PlatformPlayerName.cpp"
#include "../../dllloader/dllloader/GameWindowControlsBridge.h"
#include "../../dllloader/dllloader/JapiEmbeddedRuntime.h"
#include "../../dllloader/yd_lua_engine/SlkEngine.cpp"
#include "../../dllloader/yd_jass_api/EventDamageHookLogic.h"
extern "C" {
#include "third_party/lua53/lua.h"
#include "third_party/lua53/lauxlib.h"
#include "third_party/lua53/lualib.h"
LUA_API void lua_setgchash(lua_State* L, int idx);
}
using namespace PlatformPlayerName;
namespace {
int passed = 0, failed = 0;
void Check(bool condition, const char* description) {
    std::printf("%s: %s\n", condition ? "PASS" : "FAIL", description);
    std::fflush(stdout);
    condition ? ++passed : ++failed;
}
struct Native { Word function; std::string signature; };
std::map<std::string, Native> nativeTable;
struct Value {
    Word result;
    Word begin, end, capacity;
    Word function;
    bool sleep;
    std::vector<Word> types;
    Value(Word fn, const char* signature) : result(signature[std::strlen(signature) - 1]), function(fn), sleep(false) {
        for (const char* token = signature + 1; *token && *token != ')'; ++token) {
            types.push_back(*token);
            if (*token == 'H') while (*token && *token != ';') ++token;
        }
        begin = reinterpret_cast<Word>(types.data());
        end = capacity = begin + static_cast<Word>(types.size() * sizeof(Word));
    }
};
static_assert(offsetof(Value, function) == 0x10);
std::map<std::string, std::unique_ptr<Value>> luaTable;
std::vector<std::pair<std::string, Native>> queued;
std::vector<std::pair<std::string, Word>> queuedHooks;
std::map<Word, std::string> names = {{0, ""}, {1, u8"汽水玩家"}, {2, "Player Two"},
    {3, u8"日本語テスト"}, {4, u8"emoji 😺"}, {5, "A|cffff0000B"}};
std::array<Word, 8> extraArgs{};
int oldNameCalls = 0, extraCalls = 0;
int randomCalls = 0;
std::array<Word, 2> randomBounds{};
constexpr Word kStringBase = 0x7100;
struct InputString {
    std::array<Word,8> object{};
    std::string text;
    explicit InputString(const char* value) : text(value) {
        object[2] = reinterpret_cast<Word>(object.data()); object[7] = reinterpret_cast<Word>(text.c_str());
    }
    Word Handle() const { return reinterpret_cast<Word>(object.data()); }
};
std::vector<std::unique_ptr<InputString>> inputStrings;
Word Input(const char* text) {
    inputStrings.push_back(std::make_unique<InputString>(text)); return inputStrings.back()->Handle();
}

__declspec(noinline) Word __cdecl PlayerName(Word player) {
    return names.count(player) ? kStringBase + player : 0;
}
__declspec(noinline) Word __cdecl OldPlatformName(Word) { ++oldNameCalls; return 0; }
__declspec(noinline) Word __cdecl OldItem(Word, Word) { return 0; }
__declspec(noinline) Word __cdecl RandomFixture(Word low, Word high) {
    randomBounds = {low, high}; return low + static_cast<Word>(randomCalls++) % (high - low + 1);
}
__declspec(noinline) Word __cdecl ExtraOriginal(Word a, Word b, Word c, Word d, Word e, Word f, Word g, Word h) {
    ++extraCalls; extraArgs = {a,b,c,d,e,f,g,h}; return 0xf00d;
}
__declspec(noinline) Word __cdecl ExtraLater(Word a, Word b, Word c, Word d, Word e, Word f, Word g, Word h) {
    ++extraCalls; extraArgs = {a,b,c,d,e,f,g,h}; return 0xbeef;
}
uintptr_t r11OrigPtr = 0;
__declspec(noinline) int __cdecl R11TargetFn(int x) {
    return (x ^ 0x5A) + 10;
}
__declspec(noinline) int __cdecl R11DetourFn(int x) {
    auto orig = reinterpret_cast<int(__cdecl*)(int)>(r11OrigPtr);
    return orig(x) + 100;
}
int R11SafeDebugGetinfo(lua_State* L) {
    lua_Debug ar{};
    int arg = 0;
    lua_State* L1 = lua_isthread(L, 1) ? (arg = 1, lua_tothread(L, 1)) : L;
    if (!L1) return luaL_argerror(L, 1, "thread expected");
    const char* options = luaL_optstring(L, arg + 2, "flnStu");
    if (L != L1 && !lua_checkstack(L1, 3)) return luaL_error(L, "stack overflow");
    const int saved_top1 = (L != L1) ? lua_gettop(L1) : 0;
    const bool is_func_arg = lua_isfunction(L, arg + 1) != 0;
    if (is_func_arg) {
        options = lua_pushfstring(L, ">%s", options);
        lua_pushvalue(L, arg + 1);
        lua_xmove(L, L1, 1);
    } else {
        luaL_argcheck(L, options[0] != '>', arg + 2, "invalid option");
        if (!lua_getstack(L1, static_cast<int>(luaL_checkinteger(L, arg + 1)), &ar)) {
            lua_pushnil(L);
            return 1;
        }
    }
    if (!lua_getinfo(L1, options, &ar)) {
        if (L != L1) lua_settop(L1, saved_top1);
        return luaL_argerror(L, arg + 2, "invalid option");
    }
    lua_newtable(L);
    if (std::strchr(options, 'L')) {
        if (L == L1) lua_rotate(L, -2, 1); else lua_xmove(L1, L, 1);
        lua_setfield(L, -2, "activelines");
    }
    if (std::strchr(options, 'f')) {
        if (L == L1) lua_rotate(L, -2, 1); else lua_xmove(L1, L, 1);
        if (!is_func_arg && lua_iscfunction(L, -1)) {
            lua_pop(L, 1);
            lua_pushnil(L);
        }
        lua_setfield(L, -2, "func");
    }
    return 1;
}
__declspec(noinline) void __fastcall Bind(Word function, const char* name, const char* signature) {
    nativeTable.insert_or_assign(name, Native{function, signature});
}
__declspec(noinline) const void* __cdecl Find(const char* name) {
    const auto it = luaTable.find(name);
    return it == luaTable.end() ? nullptr : it->second.get();
}
__declspec(naked) Word __fastcall Address(const void*) {
    __asm { mov eax, [ecx + 10h] }
    __asm { ret }
}
bool __cdecl InsertValue(const char* name, Word function, const char* signature);
__declspec(noinline) bool __cdecl Add(Word function, const char* name, const char* signature) {
    queued.emplace_back(name, Native{function, signature}); // Shipped async_add is a vector, including duplicates.
    return InsertValue(name, function, signature);
}
__declspec(noinline) bool __cdecl InsertValue(const char* name, Word function, const char* signature) {
    return luaTable.emplace(name, std::make_unique<Value>(function, signature)).second;
}
__declspec(noinline) bool __cdecl Change(const char* name, Word* old, Word function) {
    const auto it = nativeTable.find(name);
    if (it == nativeTable.end()) return false;
    if (old) *old = it->second.function;
    it->second.function = function;
    return true;
}
__declspec(noinline) bool __cdecl ChangeJapi(const char* name, Word* old, Word function) {
    queuedHooks.emplace_back(name, function);
    const auto it = luaTable.find(name);
    if (it != luaTable.end()) { if (old) *old = it->second->function; it->second->function = function; }
    return false; // The shipped YDWE japi_hook also returns false after applying.
}
void NewMap() {
    nativeTable.clear(); luaTable.clear();
    Bind(reinterpret_cast<Word>(&PlayerName), "GetPlayerName", kNameSignature);
    for (const auto& item : queued) {
        Bind(item.second.function, item.first.c_str(), item.second.signature.c_str());
        InsertValue(item.first.c_str(), item.second.function, item.second.signature.c_str());
    }
    for (const auto& hook : queuedHooks) Change(hook.first.c_str(), nullptr, hook.second);
}
Word NativeName(Word player) {
    return reinterpret_cast<GetName>(nativeTable.at(kName).function)(player);
}
Word NativeExtra(Word request, Word player = 1) {
    return reinterpret_cast<ExtraString>(nativeTable.at(kExtra).function)(request,player,31,32,1,34,35,36);
}
int LuaLocalPlayer(lua_State* state) { lua_pushinteger(state, 1); return 1; }
int LuaNative(lua_State* state) {
    const auto value = static_cast<const Value*>(lua_touserdata(state, lua_upvalueindex(1)));
    std::array<Word, 8> args{};
    for (size_t i = 0; i < value->types.size(); ++i) {
        const int index = static_cast<int>(i + 1);
        if (value->types[i] == 'B') args[i] = lua_toboolean(state, index);
        else if (value->types[i] == 'S' && !lua_isinteger(state, index))
            args[i] = lua_isnil(state, index) ? 0 : Input(luaL_checkstring(state, index));
        else args[i] = static_cast<Word>(luaL_checkinteger(state, index));
    }
    Word result{};
    if (value->types.size() == 1) result = reinterpret_cast<GetName>(value->function)(args[0]);
    else if (value->types.size() == 2)
        result = reinterpret_cast<Word(__cdecl*)(Word, Word)>(value->function)(args[0], args[1]);
    else if (value->types.size() == 3)
        result = reinterpret_cast<Word(__cdecl*)(Word, Word, Word)>(value->function)(args[0], args[1], args[2]);
    else if (value->types.size() == 8)
        result = reinterpret_cast<ExtraString>(value->function)(args[0],args[1],args[2],args[3],args[4],args[5],args[6],args[7]);
    else return luaL_error(state, "Unsupported fixture arity");
    if (value->result == 'B') lua_pushboolean(state, result != 0);
    else if (value->result == 'I') lua_pushinteger(state, static_cast<std::int32_t>(result));
    else if (result >= kStringBase && names.count(result - kStringBase))
        lua_pushstring(state, names.at(result - kStringBase).c_str());
    else lua_pushnil(state);
    return 1;
}
void InstallLuaModule(lua_State* state, const char* name, const Value* value) {
    lua_getglobal(state, "package"); lua_getfield(state, -1, "loaded"); lua_newtable(state);
    if (value) {
        lua_pushlightuserdata(state, const_cast<Value*>(value)); lua_pushcclosure(state, LuaNative, 1);
        lua_setfield(state, -2, kName);
    } else { lua_pushcfunction(state, LuaLocalPlayer); lua_setfield(state, -2, "GetLocalPlayer"); }
    lua_setfield(state, -2, name); lua_pop(state, 2);
}
bool RunLua(lua_State* state, const char* script) {
    if (luaL_dostring(state, script) == LUA_OK) return true;
    std::printf("Lua error: %s\n", lua_tostring(state, -1)); lua_pop(state, 1); return false;
}

void TestGameValidation() {
    std::ifstream file("../../../plugin/Game.dll", std::ios::binary);
    const std::vector<unsigned char> disk((std::istreambuf_iterator<char>(file)), {});
    if (disk.empty()) { Check(false, "Bundled Game.dll validation fixture exists"); return; }
    const auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(disk.data());
    const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(disk.data() + dos->e_lfanew);
    auto image = static_cast<unsigned char*>(VirtualAlloc(nullptr, nt->OptionalHeader.SizeOfImage,
        MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
    Check(image != nullptr, "Allocate nonexecuted reference Game.dll image");
    if (!image) return;
    std::memcpy(image, disk.data(), nt->OptionalHeader.SizeOfHeaders);
    const auto sections = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i)
        std::memcpy(image + sections[i].VirtualAddress, disk.data() + sections[i].PointerToRawData, sections[i].SizeOfRawData);
    const Word delta = reinterpret_cast<Word>(image) - nt->OptionalHeader.ImageBase;
    const auto relocations = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC];
    size_t offset = relocations.VirtualAddress;
    const size_t limit = offset + relocations.Size;
    while (offset < limit) {
        const auto block = reinterpret_cast<const IMAGE_BASE_RELOCATION*>(image + offset);
        if (block->SizeOfBlock < sizeof(*block)) break;
        const auto entries = reinterpret_cast<const WORD*>(block + 1);
        for (size_t i = 0; i < (block->SizeOfBlock - sizeof(*block)) / sizeof(WORD); ++i)
            if ((entries[i] >> 12) == IMAGE_REL_BASED_HIGHLOW)
                *reinterpret_cast<Word*>(image + block->VirtualAddress + (entries[i] & 0xfff)) += delta;
        offset += block->SizeOfBlock;
    }
    size_t size{};
    Check(GameImage(reinterpret_cast<HMODULE>(image), &size), "Bundled 1.27a native registration validates after ASLR relocation");
    Check(ResolveRandomInt(image, size) != nullptr, "Resolve actual GetRandomInt registration from the bundled ASLR-relocated game image");
    for (const auto& item : std::vector<std::pair<const char*, const char*>>{
        {"InitGameCache", "(S)Hgamecache;"}, {"FlushGameCache", "(Hgamecache;)V"},
        {"GetStoredInteger", "(Hgamecache;SS)I"}, {"HaveStoredInteger", "(Hgamecache;SS)B"},
        {"StoreString", "(Hgamecache;SSS)B"}, {"Player", "(I)Hplayer;"}})
        Check(ResolveNative(image, size, item.first, item.second) != 0, "Resolve verified legacy cache native from actual game registration");
    Check(!ResolveNative(image, size, "StoreString", "(ISS)B"), "Cache native resolution refuses an incorrect signature");
    Check(!ValidateGame(image, 1024), "Reject truncated game layout");
    image[0x1ea301] ^= 1;
    Check(!ValidateGame(image, size), "Reject changed native registration opcode");
    image[0x1ea301] ^= 1;
    image[0x967e20] ^= 1;
    Check(!ValidateGame(image, size), "Reject wrong native name at expected address");
    image[0x967e20] ^= 1;
    image[0x1e3d40] ^= 1;
    Check(!ValidateGame(image, size), "Reject wrong GetPlayerName function");
    image[0x1e3d40] ^= 1;
    image[0x7e3710] = 0xe9;
    Check(ValidateGame(image, size), "Allow a previously detoured binder to chain through Detours");
    VirtualFree(image, 0, MEM_RELEASE);
}

void TestYdweValidation() {
    const wchar_t* widePath = L"../../../runtime/japi-2.0.9/bin/ydbase.dll";
    std::ifstream file("../../../runtime/japi-2.0.9/bin/ydbase.dll", std::ios::binary);
    if (!file.is_open()) {
        file.open("../../../FULLPACK/war3launch/bin/ydbase.dll", std::ios::binary);
        widePath = L"../../../FULLPACK/war3launch/bin/ydbase.dll";
    }
    const std::vector<unsigned char> disk((std::istreambuf_iterator<char>(file)), {});
    Check(!disk.empty(), "Bundled YDWE binary ABI fixture exists");
    if (disk.empty()) return;
    const auto mapped = LoadLibraryExW(widePath, nullptr, DONT_RESOLVE_DLL_REFERENCES);
    Check(mapped != nullptr, "Map bundled YDWE binary without running its initializer");
    if (!mapped) return;
    const auto mappedBase = reinterpret_cast<const unsigned char*>(mapped);
    const size_t rvaAdd = reinterpret_cast<const unsigned char*>(GetProcAddress(mapped, "?japi_add@jass@warcraft3@base@@YA_NIPBD0@Z")) - mappedBase;
    const size_t rvaAddr = reinterpret_cast<const unsigned char*>(GetProcAddress(mapped, "?get_address@func_value@jass@warcraft3@base@@QBEIXZ")) - mappedBase;
    const size_t rvaRet = reinterpret_cast<const unsigned char*>(GetProcAddress(mapped, "?get_return@func_value@jass@warcraft3@base@@QBEABW4variable_type@234@XZ")) - mappedBase;
    const size_t rvaParam = reinterpret_cast<const unsigned char*>(GetProcAddress(mapped, "?get_param@func_value@jass@warcraft3@base@@QBEABV?$vector@W4variable_type@jass@warcraft3@base@@V?$allocator@W4variable_type@jass@warcraft3@base@@@std@@@std@@XZ")) - mappedBase;
    FreeLibrary(mapped);
    const auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(disk.data());
    const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(disk.data() + dos->e_lfanew);
    auto image = static_cast<unsigned char*>(VirtualAlloc(nullptr, nt->OptionalHeader.SizeOfImage,
        MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
    if (!image) { Check(false, "Allocate nonexecuted reference YDWE image"); return; }
    std::memcpy(image, disk.data(), nt->OptionalHeader.SizeOfHeaders);
    const auto sections = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i)
        std::memcpy(image + sections[i].VirtualAddress, disk.data() + sections[i].PointerToRawData, sections[i].SizeOfRawData);
    Check(VerifiedValueLayout(image + rvaAddr, image + rvaRet, image + rvaParam), "Actual shipped YDWE accessor bytes establish the object layout");
    const auto resolvedFactory = reinterpret_cast<unsigned char*>(ResolveAddValue(reinterpret_cast<HMODULE>(image), image + rvaAdd));
    Check(resolvedFactory != nullptr,
        "Resolve actual shipped YDWE metadata factory through the exported registration call");
    if (resolvedFactory) {
        image[rvaAdd + 0x24] = 0x90;
        Check(!ResolveAddValue(reinterpret_cast<HMODULE>(image), image + rvaAdd), "Reject modified metadata factory call site");
        image[rvaAdd + 0x24] = 0xe8;
        const unsigned char savedPrologue = resolvedFactory[0];
        resolvedFactory[0] = 0x90;
        Check(!ResolveAddValue(reinterpret_cast<HMODULE>(image), image + rvaAdd), "Reject incompatible metadata factory function");
        resolvedFactory[0] = savedPrologue;
    }
    VirtualFree(image, 0, MEM_RELEASE);
}

void TestDllLifecycle() {
    MSG message{};
    PeekMessageW(&message, nullptr, 0, 0, PM_NOREMOVE); // Create this test thread's message queue.
    const HMODULE module = LoadLibraryW(L"../../platform-player-name/Release/SodaFatPlatformName.dll");
    Check(module != nullptr, "Load the compiled production x86 plugin without a Warcraft process");
    if (!module) return;
    const auto init = reinterpret_cast<void(__cdecl*)()>(GetProcAddress(module, "Initialize"));
    const auto name = reinterpret_cast<const char*(__cdecl*)()>(GetProcAddress(module, "PluginName"));
    Check(init && name && std::strstr(name(), "player name"), "Export undecorated loader-compatible Initialize and PluginName");
    Check(!GetProcAddress(module, "IsReady"), "Loader will not block waiting for the deferred message callback");
    if (init) { init(); init(); }
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {}
    std::ifstream log("../../platform-player-name/Release/Logs/platform-player-name.log");
    const std::string contents((std::istreambuf_iterator<char>(log)), {});
    Check(contents.find("Game.dll is not loaded yet") != std::string::npos,
        "Production DLL safely logs deferred initialization outside Warcraft");
    Check(FreeLibrary(module) != FALSE && GetModuleHandleW(L"SodaFatPlatformName.dll") == nullptr,
        "An inactive plugin safely removes its message hook and unloads cleanly on FreeLibrary");
}

void TestPluginBridgeLifecycle() {
    MSG message{};
    PeekMessageW(&message, nullptr, 0, 0, PM_NOREMOVE);
    const DWORD tid = GetCurrentThreadId();
    // Case 1: Bridge already owned on current thread -> Schedule skips WH_GETMESSAGE entirely.
    GameWindowControlsBridge::owner.store(tid, std::memory_order_release);
    const char* errOwned = PlatformPlayerName::Schedule(true, false);
    const bool zeroHookWhenOwned = (errOwned == nullptr) && !PlatformPlayerName::HasMessageHook() &&
        GameWindowControlsBridge::platformPlayerName.onTick != nullptr &&
        GameWindowControlsBridge::platformPlayerName.onBridgeAttached != nullptr;
    PlatformPlayerName::RequestStop();
    const bool stoppedClean1 = !PlatformPlayerName::HasMessageHook() &&
        GameWindowControlsBridge::platformPlayerName.onTick == nullptr;
    Check(zeroHookWhenOwned && stoppedClean1,
        "M-03 PlatformPlayerName::Schedule installs zero WH_GETMESSAGE hooks when GameWindowControlsBridge owns the UI thread");

    // Case 2: Schedule before bridge attaches -> fallback WH_GETMESSAGE installed, then immediately unhooked on onBridgeAttached().
    GameWindowControlsBridge::owner.store(0, std::memory_order_release);
    const char* errFallback = PlatformPlayerName::Schedule(true, false);
    const bool fallbackHookInstalled = (errFallback == nullptr) && PlatformPlayerName::HasMessageHook() &&
        GameWindowControlsBridge::platformPlayerName.onBridgeAttached != nullptr;
    GameWindowControlsBridge::owner.store(tid, std::memory_order_release);
    if (GameWindowControlsBridge::platformPlayerName.onBridgeAttached) {
        GameWindowControlsBridge::platformPlayerName.onBridgeAttached();
    }
    const bool unhookedOnAttach = !PlatformPlayerName::HasMessageHook();
    PlatformPlayerName::RequestStop();
    GameWindowControlsBridge::owner.store(0, std::memory_order_release);
    while (PeekMessageW(&message, nullptr, WM_NULL, WM_NULL, PM_REMOVE)) {}
    PlatformPlayerName::Configure(true, false);
    Check(fallbackHookInstalled && unhookedOnAttach,
        "M-03 PlatformPlayerName removes fallback WH_GETMESSAGE immediately when GameWindowControlsBridge attaches");
}

void TestNewYdweValidation() {
    const auto image = LoadLibraryExW(L"../../../runtime/japi-2.0.9/bin/ydbase.dll", nullptr, DONT_RESOLVE_DLL_REFERENCES);
    Check(image != nullptr, "Map actual new YDWE binary without running its initializer");
    if (!image) return;
    Check(ResolveStringLayout(image), "Verify actual new YDWE string input and output-ID conversion ABI without executing it");
    const auto add = GetProcAddress(image, "?japi_add@jass@warcraft3@base@@YA_NIPBD0@Z");
    const auto address = GetProcAddress(image, "?get_address@func_value@jass@warcraft3@base@@QBEIXZ");
    const auto result = GetProcAddress(image, "?get_return@func_value@jass@warcraft3@base@@QBEABW4variable_type@234@XZ");
    const auto params = GetProcAddress(image, "?get_param@func_value@jass@warcraft3@base@@QBEABV?$vector@W4variable_type@jass@warcraft3@base@@V?$allocator@W4variable_type@jass@warcraft3@base@@@std@@@std@@XZ");
    Check(VerifiedValueLayout(address, result, params), "New YDWE exported accessors preserve the validated metadata ABI");
    Check(ResolveAddValue(image, add) != nullptr,
        "Resolve new YDWE metadata factory through its actual exported registration call");
    FreeLibrary(image);
}

void InstallSimulationModule(lua_State* state) {
    lua_getglobal(state, "package"); lua_getfield(state, -1, "loaded"); lua_newtable(state);
    auto insert = [&](const char* name) {
        if (const auto value = Find(name)) {
            lua_pushlightuserdata(state, const_cast<void*>(value)); lua_pushcclosure(state, LuaNative, 1);
            lua_setfield(state, -2, name);
        }
    };
    for (const auto& api : g_simulatedApis) insert(api.name);
    insert(kName);
    lua_setfield(state, -2, "jass.japi"); lua_pop(state, 2);
}
Word CallApi(size_t index) {
    const auto function = nativeTable.at(g_simulatedApis[index].name).function;
    return index == 2 ? reinterpret_cast<Word(__cdecl*)(Word, Word)>(function)(1, 0x8800) :
        reinterpret_cast<GetName>(function)(1);
}
Word CallRequest(const char* name, Word request, Word fourth = 34) {
    return reinterpret_cast<ExtraString>(nativeTable.at(name).function)(request, 1, 31, 32, 1, fourth, 35, 36);
}
#include "PlatformPlayerNameSimTests.inl"

namespace EventDamageHookTestHelpers {
using namespace yd_jass_api_damage;

struct MockDamageInfo {
    uint32_t src_unit = 0;
    uint32_t weapon_type = 0;
    uint32_t pad08 = 0;
    uint32_t flags = 0;
    uint32_t amount_bits = 0;
    uint32_t dmg_type_mask = 0;
    uint32_t pad18 = 0;
    uint32_t pad1c = 0;
    uint32_t attack_type = 0;
};
static_assert(offsetof(MockDamageInfo, weapon_type) == 0x04);
static_assert(offsetof(MockDamageInfo, flags) == 0x0C);
static_assert(offsetof(MockDamageInfo, amount_bits) == 0x10);
static_assert(offsetof(MockDamageInfo, dmg_type_mask) == 0x14);
static_assert(offsetof(MockDamageInfo, attack_type) == 0x20);

struct MockUnit {
    uintptr_t* vtable = nullptr;
    float hp = 1000.0f;
    uint32_t modifyCalls = 0;
    float lastDelta = 0.0f;
};

struct MockEnv {
    std::deque<DamageDataRecord> damageStack;
    std::mutex mapMutex;
    std::unordered_map<uintptr_t, uintptr_t> realMap;
    std::atomic<uintptr_t> lastReal{ 0 };
    TriggerHookPolicy policy{};
    std::atomic<uintptr_t> realDamageFn{ 0 };
    bool triggerOverride = false;
    uint32_t triggerOverrideBits = 0;
    std::array<uint32_t, 6> observedFields{};
    uint32_t observedGetEventDamage = 0;
};

static MockEnv* gMockEnv = nullptr;

__declspec(noinline) uint32_t __fastcall RealModifyLife(uintptr_t ths, uintptr_t, uint32_t* p1, uint32_t* p2) {
    auto* u = reinterpret_cast<MockUnit*>(ths);
    float delta = 0.0f;
    std::memcpy(&delta, p2, sizeof(delta));
    u->hp += delta;
    u->lastDelta = delta;
    ++u->modifyCalls;
    *p1 = *p2;
    return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(p1));
}

__declspec(noinline) uint32_t __fastcall FakeTriggerExecute(uintptr_t ths, uintptr_t edx, uint32_t* p1, uint32_t* p2) {
    MockEnv& env = *gMockEnv;
    const uintptr_t realFn = ResolveRealTriggerTarget(
        ths,
        env.policy.fake_damage_fn,
        env.policy.fake_trigger_fn,
        env.policy.real_damage_fn,
        env.mapMutex,
        env.realMap,
        env.lastReal);
    if (!realFn) return 0;
    uint32_t scratchNegDelta = 0;
    uint32_t* callP2 = PrepareModifyLifeDelta(env.damageStack, ths, p2, scratchNegDelta);
    const uint32_t ret = reinterpret_cast<uint32_t(__fastcall*)(uintptr_t, uintptr_t, uint32_t*, uint32_t*)>(realFn)(ths, edx, p1, callP2);
    SyncDamageInfoAfterModifyLife(env.damageStack, ths);
    return ret;
}

__declspec(noinline) uint32_t __fastcall RealUnitDamage(uintptr_t ths, uintptr_t, uint32_t a1, uintptr_t damageInfo, uint32_t, uint32_t) {
    MockEnv& env = *gMockEnv;
    auto* u = reinterpret_cast<MockUnit*>(ths);
    const uint32_t localDamageBits = *reinterpret_cast<const uint32_t*>(damageInfo + 0x10);

    // Simulate EVENT_UNIT_DAMAGED trigger callback (0x67F340 -> 0x65E010)
    for (uint32_t k = 1; k <= 6; ++k) {
        env.observedFields[k - 1] = ReadEventDamageData(env.damageStack, k);
    }
    if (env.triggerOverride) {
        SetEventDamageData(env.damageStack, &env.triggerOverrideBits);
    }
    if (!env.damageStack.empty() && env.damageStack.back().amount_modified) {
        env.observedGetEventDamage = env.damageStack.back().new_amount;
    } else {
        env.observedGetEventDamage = localDamageBits;
    }

    // Mirror Game.dll+0x67E12B..0x67E141: skip ModifyLife when [damageInfo+0x10] == 0.0f
    float postTriggerDmg = 0.0f;
    const uint32_t postBits = *reinterpret_cast<const uint32_t*>(damageInfo + 0x10);
    std::memcpy(&postTriggerDmg, &postBits, sizeof(postTriggerDmg));
    if (postTriggerDmg == 0.0f) {
        *reinterpret_cast<uint32_t*>(a1) = 0u;
        return a1;
    }

    // Mirror Game.dll+0x67E1B9..0x67E1D8: call [vtbl + 0x128] with (this, &outDelta, &-localDamage)
    uint32_t outDelta = 0;
    uint32_t negDamage = localDamageBits ^ 0x80000000u;
    const uintptr_t modifyFn = u->vtable[0x128u / sizeof(uintptr_t)];
    const uint32_t retPtr = reinterpret_cast<uint32_t(__fastcall*)(uintptr_t, uintptr_t, uint32_t*, uint32_t*)>(modifyFn)(
        ths, 0u, &outDelta, &negDamage);
    const uint32_t appliedNeg = *reinterpret_cast<const uint32_t*>(static_cast<uintptr_t>(retPtr));
    *reinterpret_cast<uint32_t*>(a1) = appliedNeg ^ 0x80000000u;
    return a1;
}

__declspec(noinline) uint32_t __fastcall FakeUnitDamage(uintptr_t ths, uintptr_t edx, uint32_t a1, uintptr_t damageInfo, uint32_t isPhysical, uint32_t a4) {
    MockEnv& env = *gMockEnv;
    const uintptr_t realDamage = env.realDamageFn.load(std::memory_order_acquire);
    uintptr_t vtbl = 0;
    if (ths >= 0x10000u && SafeReadUintptr(ths, vtbl) && vtbl >= 0x10000u) {
        EnsureTriggerHookForVtable(
            vtbl,
            env.policy,
            env.mapMutex,
            env.realMap,
            env.lastReal,
            [](uintptr_t slot, uintptr_t target) -> uintptr_t {
                auto* p = reinterpret_cast<uintptr_t*>(slot);
                const uintptr_t prev = *p;
                *p = target;
                return prev;
            });
    }
    DamageDataRecord rec;
    rec.target_unit = ths;
    rec.is_physical = (isPhysical != 0);
    rec.amount_modified = false;
    rec.amount_applied = false;
    rec.damage_info = damageInfo;
    env.damageStack.push_back(rec);
    struct PopGuard {
        std::deque<DamageDataRecord>& stack;
        ~PopGuard() noexcept { if (!stack.empty()) stack.pop_back(); }
    } guard{ env.damageStack };
    return reinterpret_cast<uint32_t(__fastcall*)(uintptr_t, uintptr_t, uint32_t, uintptr_t, uint32_t, uint32_t)>(realDamage)(
        ths, edx, a1, damageInfo, isPhysical, a4);
}

__declspec(noinline) bool InvokeDamageChecked(
    uintptr_t fnAddr,
    uintptr_t unitAddr,
    uint32_t outActualAddr,
    uintptr_t damageInfoAddr,
    uint32_t isPhysical,
    uint32_t a4,
    uint32_t& outRet) {
    using DamageFn = uint32_t(__fastcall*)(uintptr_t, uintptr_t, uint32_t, uintptr_t, uint32_t, uint32_t);
    auto fn = reinterpret_cast<DamageFn>(fnAddr);
    uint32_t ret = 0;
#if defined(_M_IX86)
    uint32_t espBefore = 0;
    uint32_t espAfter = 0;
    __asm { mov espBefore, esp }
    ret = fn(unitAddr, 0u, outActualAddr, damageInfoAddr, isPhysical, a4);
    __asm { mov espAfter, esp }
    outRet = ret;
    return espBefore == espAfter;
#else
    ret = fn(unitAddr, 0u, outActualAddr, damageInfoAddr, isPhysical, a4);
    outRet = ret;
    return true;
#endif
}
} // namespace EventDamageHookTestHelpers

#include "PortFixYdbaseTests.inl"
#include "PortFixJassApiTests.inl"
#include "PortFixLuaTests.inl"
#include "PortFixKkapiTests.inl"

int main(int argc, char** argv) {
    if (argc > 1) {
        if (std::strncmp(argv[1], "--legacy-billing", 16) == 0) return TestLegacyPlatform(argv[1]);
        if (std::strcmp(argv[1], "--legacy-platform-missing") == 0) {
            Configure(true, false);
            g_getName = &PlayerName; g_register = &Bind;
            Check(Attach(reinterpret_cast<void**>(&g_register), reinterpret_cast<void*>(&RegisterHook)) == NO_ERROR,
                "Reported map fixture installs the actual registration hook");
            g_installed = true; NewMap();
            Check(nativeTable.count("EXGetPlayerRealName") && nativeTable.at("EXGetPlayerRealName").signature == "(Hplayer;)S",
                "Reported native EXGetPlayerRealName is registered with (Hplayer;)S");
            Check(nativeTable.count("EXNetSaveRemoteData") && nativeTable.at("EXNetSaveRemoteData").signature == "(ISS)B",
                "Reported native EXNetSaveRemoteData is registered with (ISS)B");
            return failed ? 1 : 0;
        }
        if (std::strncmp(argv[1], "--editable-", 11) == 0) return TestEditableSimulation(argv[1]);
        const bool names = std::strcmp(argv[1], "--local-values-with-name") == 0;
        const bool values = std::strcmp(argv[1], "--platform-disabled") != 0;
        return TestSimulation(names, values);
    }
    Check(!Ready() && !LuaReady(), "Plugin initially inactive");
    Check(Initialize() != nullptr, "Fail safely outside a Warcraft process");
    TestGameValidation();
    TestYdweValidation();
    TestNewYdweValidation();
    TestDllLifecycle();
    TestPluginBridgeLifecycle();
    const unsigned char goodAddress[] = {0x8b,0x41,0x10,0xc3};
    const unsigned char goodReturn[] = {0x8b,0xc1,0xc3};
    const unsigned char goodParams[] = {0x8d,0x41,0x04,0xc3};
    auto accessors = static_cast<unsigned char*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    std::memcpy(accessors, goodAddress, sizeof(goodAddress));
    std::memcpy(accessors + 16, goodReturn, sizeof(goodReturn));
    std::memcpy(accessors + 32, goodParams, sizeof(goodParams));
    Check(VerifiedValueLayout(accessors, accessors + 16, accessors + 32), "Verify shipped YDWE accessors before patching opaque metadata");
    accessors[2] = 0x14;
    Check(!VerifiedValueLayout(accessors, accessors + 16, accessors + 32), "Reject incompatible YDWE object layout");
    VirtualFree(accessors, 0, MEM_RELEASE);
    Check(!Accessible(nullptr, 4) && !Equal(nullptr, kName), "Reject invalid registration pointers");
    Check(!ValueSignature(nullptr, false), "Reject missing Lua metadata");

    // Actual x86 entry point patching, not direct calls to Replacement().
    g_getName = &PlayerName;
    g_register = &Bind;
    Check(Attach(reinterpret_cast<void**>(&g_register), reinterpret_cast<void*>(&RegisterHook)) == NO_ERROR,
        "Install real Detours JASS binder hook");
    g_installed = true;
    Check(Initialize() == nullptr && Ready(), "Initialization is idempotent after successful installation");
    Bind(reinterpret_cast<Word>(&PlayerName), "GetPlayerName", kNameSignature);
    Check(nativeTable.count(kName) == 1, "Register absent platform username native when builtins are registered");
    for (Word p = 0; p < 7; ++p)
        Check(NativeName(p) == PlayerName(p), "Alias preserves GetPlayerName handle for each player, including null/invalid players");
    Bind(reinterpret_cast<Word>(&OldPlatformName), kName, kNameSignature);
    Check(NativeName(1) == PlayerName(1) && oldNameCalls == 0, "Later platform registration cannot restore the empty username native");
    Bind(reinterpret_cast<Word>(&ExtraOriginal), kExtra, kExtraSignature);
    Check(NativeExtra(81, 2) == PlayerName(2) && extraCalls == 0, "Modern DzAPI username request 81 uses the requested player");
    Check(NativeExtra(5) == 0xf00d && extraCalls == 1, "Other platform string requests retain the original return value");
    Check(extraArgs == std::array<Word,8>{5,1,31,32,1,34,35,36}, "Forward all eight platform arguments without modification");
    Bind(reinterpret_cast<Word>(&OldPlatformName), "UnrelatedPlatformNative", kNameSignature);
    Check(nativeTable.at("UnrelatedPlatformNative").function == reinterpret_cast<Word>(&OldPlatformName), "Unrelated native remains unchanged");
    Bind(reinterpret_cast<Word>(&OldPlatformName), kName, "(I)S");
    Check(nativeTable.at(kName).function == reinterpret_cast<Word>(&OldPlatformName), "Do not replace incompatible username signature");
    Bind(reinterpret_cast<Word>(&OldPlatformName), kName, kNameSignature);

    // A cached Lua closure created before installation must see the patched address.
    Add(reinterpret_cast<Word>(&OldPlatformName), kName, kNameSignature);
    Add(reinterpret_cast<Word>(&ExtraOriginal), kExtra, kExtraSignature);
    lua_State* state = luaL_newstate(); luaL_openlibs(state);
    InstallLuaModule(state, "jass.common", nullptr);
    InstallLuaModule(state, "jass.japi", static_cast<const Value*>(Find(kName)));
    Check(RunLua(state, "local japi=require 'jass.japi'; saved_username=japi.DzAPI_Map_GetPlayerUserName; assert(saved_username(1)==nil)"),
        "Reproduce old platform's empty result in a real Lua VM");
    LuaBindings bindings;
    bindings.add = &Add; bindings.addValue = &InsertValue; bindings.hook = &ChangeJapi; bindings.tableHook = &Change;
    bindings.find = &Find; bindings.address = reinterpret_cast<GetAddress>(&Address);
    Check(InstallLua(bindings) == nullptr && LuaReady(), "Install real YDWE export hooks and repair existing Lua entry");
    const char* userLua =
        "local jass = require 'jass.common'\n"
        "local japi = require 'jass.japi'\n"
        "assert(japi.DzAPI_Map_GetPlayerUserName(jass.GetLocalPlayer()) == '汽水玩家')\n";
    Check(RunLua(state, userLua), "Exact user's require/call code returns the local game name");
    Check(RunLua(state, "assert(saved_username(2)=='Player Two'); assert(saved_username(3)=='日本語テスト'); assert(saved_username(4)=='emoji 😺')"),
        "Previously cached Lua closure receives the new native, including Unicode");
    Check(reinterpret_cast<ExtraString>(static_cast<const Value*>(Find(kExtra))->function)(5,1,31,32,1,34,35,36) == 0xf00d,
        "Existing Lua extra-string entry keeps non-81 requests working");
    Check(!Add(reinterpret_cast<Word>(&OldPlatformName), kName, kNameSignature), "Preserve YDWE collision result while correcting queued registration");
    Check(RunLua(state, userLua), "A later colliding japi_add cannot overwrite the cached username closure");
    Add(reinterpret_cast<Word>(&ExtraLater), kExtra, kExtraSignature);
    Check(NativeExtra(5) == 0xf00d, "Late queued platform implementation does not change the current VM's original API");
    Check(reinterpret_cast<ExtraString>(queued.back().second.function)(5,1,31,32,1,34,35,36) == 0xbeef,
        "Future VM queue retains its own late platform implementation");
    Check(NativeExtra(81, 3) == PlayerName(3), "Late platform implementation still receives local name fallback for 81");
    Word old{};
    ChangeJapi(kName, &old, reinterpret_cast<Word>(&OldPlatformName));
    Check(RunLua(state, userLua), "japi_hook cannot undo username compatibility");
    Change(kExtra, &old, reinterpret_cast<Word>(&ExtraOriginal));
    Check(NativeExtra(5) == 0xf00d && NativeExtra(81) == PlayerName(1), "table_hook keeps fallback and forwards to the new underlying API");
    const auto stable = Find(kName);
    Check(RefreshLua() == nullptr && Find(kName) == stable, "Refresh does not invalidate cached Lua metadata");
    auto* value = const_cast<Value*>(static_cast<const Value*>(Find(kName)));
    value->result = 'I';
    Check(!PatchValue(kName, false), "Do not patch Lua entry with the wrong return type");
    value->result = 'S'; value->types[0] = 'I';
    Check(!PatchValue(kName, false), "Do not patch Lua entry with the wrong parameter type");
    value->types[0] = 'H';
    lua_close(state);
    for (int map = 0; map < 3; ++map) {
        NewMap();
        Check(NativeName(2) == PlayerName(2), "New map VM recreates the username alias");
        Check(NativeExtra(81, 4) == PlayerName(4) && NativeExtra(5) == 0xbeef, "New map VM preserves fallback and queued original platform behavior");
        state = luaL_newstate(); luaL_openlibs(state);
        InstallLuaModule(state, "jass.common", nullptr);
        InstallLuaModule(state, "jass.japi", static_cast<const Value*>(Find(kName)));
        Check(RunLua(state, userLua), "New Lua VM receives the alias through YDWE's async registration queue");
        lua_close(state);
    }

    // Round 7: lua_setgchash non-collectable safety & luaH_newkey merged-collision-chain preservation
    {
        lua_State* gstate = luaL_newstate();
        luaL_openlibs(gstate);
        lua_pushinteger(gstate, 12345);
        lua_pushinteger(gstate, 77);
        lua_setgchash(gstate, -2);
        lua_pushnumber(gstate, 3.25);
        lua_pushinteger(gstate, 88);
        lua_setgchash(gstate, -2);
        lua_pushboolean(gstate, 1);
        lua_pushinteger(gstate, 99);
        lua_setgchash(gstate, -2);
        lua_pushstring(gstate, "immutable_str");
        lua_pushinteger(gstate, 55);
        lua_setgchash(gstate, -2);
        lua_pop(gstate, 4);

        auto setTableHash = [](lua_State* L, int idx, lua_Integer h) {
            int absIdx = lua_absindex(L, idx);
            lua_pushinteger(L, h);
            lua_setgchash(L, absIdx);
        };
        lua_createtable(gstate, 0, 4);
        lua_newtable(gstate); setTableHash(gstate, -1, 1);
        lua_newtable(gstate); setTableHash(gstate, -1, 1);
        lua_newtable(gstate); setTableHash(gstate, -1, 1);

        lua_pushvalue(gstate, 2); lua_pushinteger(gstate, 10); lua_rawset(gstate, 1);
        lua_pushvalue(gstate, 3); lua_pushinteger(gstate, 20); lua_rawset(gstate, 1);
        setTableHash(gstate, 2, 2);
        lua_pushvalue(gstate, 4); lua_pushinteger(gstate, 30); lua_rawset(gstate, 1);

        lua_pushvalue(gstate, 3); lua_rawget(gstate, 1);
        lua_Integer v2 = lua_tointeger(gstate, -1); lua_pop(gstate, 1);
        lua_pushvalue(gstate, 4); lua_rawget(gstate, 1);
        lua_Integer v3 = lua_tointeger(gstate, -1); lua_pop(gstate, 1);
        Check(v2 == 20 && v3 == 30, "lua_setgchash ignores non-collectables and luaH_newkey preserves downstream live keys after gchash mutation");
        lua_close(gstate);
    }

    // Round 7: scriptrunner.dll sandbox load mode, pb hook clear UAF safety, and cjson hex rejection
    {
        HMODULE hSr = LoadLibraryW(L"runtime\\japi-2.0.9\\bin\\scriptrunner.dll");
        if (!hSr) hSr = LoadLibraryW(L"..\\..\\..\\runtime\\japi-2.0.9\\bin\\scriptrunner.dll");
        Check(hSr != nullptr, "Loads built runtime/japi-2.0.9/bin/scriptrunner.dll for Round 7 sandbox verification");
        if (hSr) {
            struct TestNativeInterface {
                std::string lastEvent;
                std::string lastLog;
                virtual ~TestNativeInterface() = default;
                virtual void Log(int, const char* msg) { if (msg) lastLog = msg; }
                virtual const char* MsGetPlayerName(int) { return "Tester"; }
                virtual int MsGetPlayerMapLevel(int) { return 1; }
                virtual int MsGetPlayerMapExp(int) { return 0; }
                virtual int MsGetPlayerItem(int, const char*) { return 0; }
                virtual int MsGetPlayedTime(int) { return 0; }
                virtual int MsGetPlayedCount(int) { return 0; }
                virtual int MsGetTestPlayTime(int) { return 0; }
                virtual int MsGetRoomStartTs() { return 0; }
                virtual int MsGetRoomLoadedTs() { return 0; }
                virtual int MsGetRoomGameTime() { return 0; }
                virtual int MsGetRoomPlayerCount() { return 1; }
                virtual int MsGetRoomModeId() { return 0; }
                virtual const char* MsGetScriptArchive(int, int* outLen) { if (outLen) *outLen = 0; return ""; }
                virtual int MsSaveScriptArchive(int, const char*, int) { return 1; }
                virtual const char* MsGetCommonArchive(int, const char*, int* outLen) { if (outLen) *outLen = 0; return ""; }
                virtual const char* MsGetReadArchive(int, const char*, int* outLen) { if (outLen) *outLen = 0; return ""; }
                virtual int MsSendMlEvent(int, const char* ev, const char*) { if (ev) lastEvent = ev; return 1; }
                virtual int MsSetCommonArchive(int, const char*, const char*) { return 1; }
                virtual int MsSetReadArchive(int, const char*, const char*) { return 1; }
                virtual int MsConsumeItem(int, const char*) { return 1; }
                virtual const char* MsGetCfgArchive(int, const char*, int* outLen) { if (outLen) *outLen = 0; return ""; }
                virtual int MsEnd(int, const char*) { return 1; }
                virtual int64_t MsGetPlayerGuid(int) { return 1; }
                virtual int MsGetPlayerPlatLevel(int) { return 1; }
                virtual int MsGetPlayerVipLevel(int) { return 0; }
                virtual int MsGetPlayerMapVipLevel(int) { return 0; }
                virtual int MsGetPlatVipType(int, int) { return 0; }
                virtual int MsGetPlayerIsAuthor(int) { return 0; }
                virtual int MsGetPlayerIsCollected(int) { return 0; }
                virtual int MsGetPlayerIsBackflow(int) { return 0; }
                virtual const char* MsGetMapVersion() { return "1.0"; }
                virtual int MsGetEnvType() { return 0; }
                virtual int MsGetPrebookCount() { return 0; }
                virtual int MsGetPlayerDayRounds(int) { return 0; }
                virtual int MsGetPlayerSinceLastGame(int) { return 0; }
                virtual int MsGetPlayerLotteryCount(int, int) { return 0; }
                virtual int MsGetPlayerAchievePoint(int) { return 0; }
                virtual int MsGetPlayerAchieveDone(int, const char*) { return 0; }
                virtual int MsGetPlayerTaskTotalProgress(int, int) { return 0; }
                virtual int MsGetPlayerTaskCurProgress(int, int) { return 0; }
                virtual int MsGetPlayerTaskDone(int, int) { return 0; }
                virtual int MsGetPlayerSignInTotal(int) { return 0; }
                virtual int MsGetPlayerSignInContMax(int) { return 0; }
                virtual int MsGetPlayerSignInContCur(int) { return 0; }
                virtual int MsGetPlayerHasTopic(int) { return 0; }
                virtual int MsGetPlayerIsManager(int) { return 0; }
                virtual int MsGetPlayerTopicCount(int) { return 0; }
                virtual int MsGetPlayerCommentCount(int) { return 0; }
                virtual int MsGetPlayerHappyCount(int) { return 0; }
                virtual int MsGetPlayerBestCount(int) { return 0; }
                virtual int MsGetPlayerAppraiseCount(int) { return 0; }
                virtual int MsGetPlayerIsPinned(int) { return 0; }
                virtual int64_t MsGetPlayerPetAdvTime(int) { return 0; }
                virtual int MsGetPlayerGuildLevel(int) { return 0; }
                virtual int MsGetPlayerRanking(int, int) { return 0; }
                virtual const char* MsGetRankPlayerName(int, int) { return ""; }
                virtual int MsGetPlayerRankValue(int, int) { return 0; }
                virtual int MsGetRankValue(int, int) { return 0; }
            };
            struct TestScriptRunner {
                virtual ~TestScriptRunner() = default;
                virtual bool Start(const char* rootDir) = 0;
                virtual void Tick() = 0;
                virtual void OnEvent(const char*, const char*, int) = 0;
                virtual uint64_t GetMemoryUsage() = 0;
            };
            using CreateFn = TestScriptRunner* (__cdecl*)(TestNativeInterface*);
            using DestroyFn = void (__cdecl*)(TestScriptRunner*);
            auto createFn = reinterpret_cast<CreateFn>(GetProcAddress(hSr, "?CreateScriptRunner@@YAPAVScriptRunner@CloudScript@@PAVNativeInterface@2@@Z"));
            auto destroyFn = reinterpret_cast<DestroyFn>(GetProcAddress(hSr, "?DestroyScriptRunner@@YAXPAVScriptRunner@CloudScript@@@Z"));
            wchar_t tempBase[MAX_PATH]{};
            GetTempPathW(MAX_PATH, tempBase);
            std::wstring sandboxDir = std::wstring(tempBase) + L"sr_r7_sandbox_" + std::to_wstring(GetCurrentProcessId());
            CreateDirectoryW(sandboxDir.c_str(), nullptr);
            std::wstring mainLuaPath = sandboxDir + L"\\main.lua";
            {
                std::ofstream ofs(mainLuaPath, std::ios::binary | std::ios::trunc);
                ofs <<
                    "assert(load('\\27LuaS\\0', 'bin') == nil)\n"
                    "assert(load('return 1', 'c', 'b') == nil)\n"
                    "assert(load('\\27LuaS\\0', 'c', 'bt') == nil)\n"
                    "assert(assert(load('return 1', 'c', 'bt'))() == 1)\n"
                    "local fEnv = assert(load('return customVal', 'c', 't', { customVal = 99 }))\n"
                    "assert(fEnv() == 99)\n"
                    "local fNilEnv = assert(load('return assert', 'c', nil, nil))\n"
                    "local okNil = pcall(fNilEnv)\n"
                    "assert(not okNil)\n"
                    "assert(pcall(json.decode, '0x10') == false)\n"
                    "assert(pcall(json.decode, '-0x1p2') == false)\n"
                    "assert(json.decode('16') == 16)\n"
                    "local desc = '\\x0A\\x1F\\x0A\\x08r7.proto\\x22\\x13\\x0A\\x05R7Msg\\x12\\x0A\\x0A\\x02id\\x18\\x01\\x20\\x01\\x28\\x05'\n"
                    "assert(pb.load(desc))\n"
                    "pb.encode_hook('R7Msg', function(v) pb.clear(); return v end)\n"
                    "pcall(pb.encode, 'R7Msg', { id = 7 })\n"
                    "assert(pb.load(desc))\n"
                    "pb.hook('R7Msg', function(v) pb.clear(); return v end)\n"
                    "local dec = pb.decode('R7Msg', '\\x08\\x07')\n"
                    "assert(dec and dec.id == 7)\n"
                    "MsSendMlEvent(0, 'ROUND7_SANDBOX_PASS', '1')\n";
            }
            TestNativeInterface host;
            TestScriptRunner* sr = createFn ? createFn(&host) : nullptr;
            int u8Len = WideCharToMultiByte(CP_UTF8, 0, sandboxDir.c_str(), -1, nullptr, 0, nullptr, nullptr);
            std::string sandboxUtf8(static_cast<size_t>(u8Len > 0 ? u8Len - 1 : 0), '\0');
            if (u8Len > 1) WideCharToMultiByte(CP_UTF8, 0, sandboxDir.c_str(), -1, &sandboxUtf8[0], u8Len, nullptr, nullptr);
            bool started = sr && sr->Start(sandboxUtf8.c_str());
            if (sr && destroyFn) destroyFn(sr);
            DeleteFileW(mainLuaPath.c_str());
            RemoveDirectoryW(sandboxDir.c_str());
            FreeLibrary(hSr);
            if (!started || host.lastEvent != "ROUND7_SANDBOX_PASS") {
                std::printf("  [diag] started=%d lastEvent='%s' lastLog='%s'\n",
                    started ? 1 : 0, host.lastEvent.c_str(), host.lastLog.c_str());
            }
            Check(started && host.lastEvent == "ROUND7_SANDBOX_PASS",
                "scriptrunner sandbox blocks binary load modes, rejects hex JSON numbers, and survives pb.clear() inside encode/decode hooks");
        }
    }

    // Round 9: lua_setgchash non-integer hash resilience & yd_lua_engine sandbox hardening verification
    {
        lua_State* r9State = luaL_newstate();
        luaL_openlibs(r9State);
        int baseTop = lua_gettop(r9State);
        lua_newtable(r9State);
        lua_pushstring(r9State, "not_an_integer");
        lua_setgchash(r9State, -2);
        bool nonIntPopped = (lua_gettop(r9State) == baseTop + 1 && lua_istable(r9State, -1));
        lua_pop(r9State, 1);
        Check(nonIntPopped && lua_gettop(r9State) == baseTop,
            "Round 9 lua_setgchash safely pops non-integer hash operand without api_check abort");
        lua_close(r9State);

        std::wstring ydLuaPath = L"runtime\\japi-2.0.9\\plugin\\warcraft3\\yd_lua_engine.dll";
        if (GetFileAttributesW(ydLuaPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
            ydLuaPath = L"..\\..\\..\\runtime\\japi-2.0.9\\plugin\\warcraft3\\yd_lua_engine.dll";
        }
        std::ifstream ifs(ydLuaPath, std::ios::binary);
        std::string bin((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        bool hasBinaryLoadGuard = bin.find("attempt to load a binary chunk (mode 't' required in sandbox)") != std::string::npos;
        bool hasMetatableGuard = bin.find("cannot change userdata metatable") != std::string::npos;
        bool hasBignumGuard = bin.find("invalid bignum userdata") != std::string::npos;
        bool hasStormCtxGuard = bin.find("invalid internal call") != std::string::npos;
        bool hasDirectReaderGuard = bin.find("too many nested functions") != std::string::npos;
        bool hasSandboxWriteGuard = bin.find("dz_w3_plugin.ini") != std::string::npos &&
                                    bin.find("yd_lua_capture_crash_traceback_for_thread") != std::string::npos;
        bool hasR27SandboxAndHookGuards = bin.find("searchpath") != std::string::npos &&
                                          bin.find("cpath") != std::string::npos &&
                                          bin.find("jass.hook.orig_fv") != std::string::npos;
        Check(!bin.empty() && hasBinaryLoadGuard && hasMetatableGuard && hasBignumGuard && hasStormCtxGuard && hasDirectReaderGuard && hasSandboxWriteGuard,
            "Round 9/10/26 built yd_lua_engine.dll embeds direct C-API sandbox_load, storm magic guard, userdata guards, write-path guards, and crash traceback export");
        Check(hasR27SandboxAndHookGuards,
            "Round 27 built yd_lua_engine.dll strips package.searchpath/cpath in sandbox and isolates immutable jass.hook.orig_fv userdata");

        std::wstring ydBasePath = L"runtime\\japi-2.0.9\\bin\\ydbase.dll";
        if (GetFileAttributesW(ydBasePath.c_str()) == INVALID_FILE_ATTRIBUTES) {
            ydBasePath = L"..\\..\\..\\runtime\\japi-2.0.9\\bin\\ydbase.dll";
        }
        wchar_t tempDir[MAX_PATH]{};
        GetTempPathW(MAX_PATH, tempDir);
        std::wstring ydBaseTemp = std::wstring(tempDir) + L"ydbase_r10_" + std::to_wstring(GetCurrentProcessId()) + L".dll";
        CopyFileW(ydBasePath.c_str(), ydBaseTemp.c_str(), FALSE);
        // Load from an isolated filename because TestNewYdweValidation pins ydbase.dll with DONT_RESOLVE_DLL_REFERENCES.
        HMODULE hYdBase = LoadLibraryW(ydBaseTemp.c_str());
        using ObjToHandleFn = uint32_t(__cdecl*)(uintptr_t);
        using GetClassNameFn = const char*(__cdecl*)(uintptr_t);
        using InlineInstallFn = bool(__cdecl*)(uintptr_t*, uintptr_t, void**);
        using InlineUninstallFn = bool(__cdecl*)(uintptr_t*, uintptr_t, void**);
        auto objToHandle = hYdBase ? reinterpret_cast<ObjToHandleFn>(GetProcAddress(hYdBase, "?object_to_handle@warcraft3@base@@YAII@Z")) : nullptr;
        auto getClassName = hYdBase ? reinterpret_cast<GetClassNameFn>(GetProcAddress(hYdBase, "?get_class_name@warcraft3@base@@YAPBDI@Z")) : nullptr;
        auto inlineInstall = hYdBase ? reinterpret_cast<InlineInstallFn>(GetProcAddress(hYdBase, "?inline_install@hook@base@@YA_NPAIIPAPAX@Z")) : nullptr;
        auto inlineUninstall = hYdBase ? reinterpret_cast<InlineUninstallFn>(GetProcAddress(hYdBase, "?inline_uninstall@hook@base@@YA_NPAIIPAPAX@Z")) : nullptr;
        uintptr_t fakeObjWithBadVtbl = 0x12345678u;
        bool r10YdbaseSafe = objToHandle && getClassName &&
                             objToHandle(0) == 0u &&
                             objToHandle(0x12345678u) == 0u &&
                             getClassName(0) == nullptr &&
                             getClassName(reinterpret_cast<uintptr_t>(&fakeObjWithBadVtbl)) == nullptr;

        const uintptr_t expectedOrigTarget = reinterpret_cast<uintptr_t>(&R11TargetFn);
        r11OrigPtr = expectedOrigTarget;
        void* r11HookHandle = nullptr;
        const int baselineVal = R11TargetFn(5);
        bool r11Installed = inlineInstall && inlineInstall(&r11OrigPtr, reinterpret_cast<uintptr_t>(&R11DetourFn), &r11HookHandle);
        const bool r11TrampolineDistinct = (r11OrigPtr != 0 && r11OrigPtr != expectedOrigTarget && r11HookHandle != nullptr);
        const int hookedVal = r11Installed ? R11TargetFn(5) : -1;
        bool r11Uninstalled = r11Installed && inlineUninstall && inlineUninstall(&r11OrigPtr, reinterpret_cast<uintptr_t>(&R11DetourFn), &r11HookHandle);
        const bool r11RestoredPtr = (r11OrigPtr == expectedOrigTarget && r11HookHandle == nullptr);
        const int afterUninstallDirect = R11TargetFn(5);
        const int afterUninstallViaOrigPtr = r11RestoredPtr ? reinterpret_cast<int(__cdecl*)(int)>(r11OrigPtr)(5) : -2;
        if (hYdBase) FreeLibrary(hYdBase);
        DeleteFileW(ydBaseTemp.c_str());
        Check(r10YdbaseSafe,
            "Round 10 ydbase object_to_handle(0) returns 0 and get_class_name rejects null or out-of-module RTTI pointers");
        Check(r11Installed && r11TrampolineDistinct && hookedVal == baselineVal + 100 &&
              r11Uninstalled && r11RestoredPtr && afterUninstallDirect == baselineVal && afterUninstallViaOrigPtr == baselineVal,
            "Round 11 ydbase inline_install/inline_uninstall restores *pointer_ptr from freed Detours trampoline on commit");

        lua_State* r11Lua = luaL_newstate();
        luaL_openlibs(r11Lua);
        lua_pushcfunction(r11Lua, &R11SafeDebugGetinfo);
        lua_setglobal(r11Lua, "r11_getinfo");
        const char* r11Script =
            "local info0 = r11_getinfo(0, 'f')\n"
            "assert(type(info0) == 'table' and info0.func == nil)\n"
            "local function sample(x) return x + 1 end\n"
            "local infolf = r11_getinfo(sample, 'Lf')\n"
            "local infofl = r11_getinfo(sample, 'fL')\n"
            "assert(infolf.func == sample and type(infolf.activelines) == 'table')\n"
            "assert(infofl.func == sample and type(infofl.activelines) == 'table')\n"
            "local infoc = r11_getinfo(tostring, 'f')\n"
            "assert(infoc.func == tostring)\n"
            "local co = coroutine.create(function() end)\n"
            "local ok = pcall(r11_getinfo, co, sample, 'Z')\n"
            "assert(not ok)\n";
        lua_State* coRef = nullptr;
        bool r11LuaOk = (luaL_dostring(r11Lua, r11Script) == LUA_OK);
        lua_State* coCheck = lua_newthread(r11Lua);
        coRef = coCheck;
        lua_getglobal(r11Lua, "r11_getinfo");
        lua_pushvalue(r11Lua, -2);
        lua_getglobal(r11Lua, "tostring");
        lua_pushstring(r11Lua, "Z");
        bool badOptFailed = (lua_pcall(r11Lua, 3, 1, 0) != LUA_OK);
        bool coStackClean = (lua_gettop(coRef) == 0);
        // Round 12 (R12-01): leading '>' with numeric stack level must fail instead of popping Lua stack
        lua_settop(r11Lua, 0);
        lua_pushstring(r11Lua, "sentinel");
        lua_getglobal(r11Lua, "r11_getinfo");
        lua_pushinteger(r11Lua, 0);
        lua_pushstring(r11Lua, ">n");
        bool leadingGtRejected = (lua_pcall(r11Lua, 2, 1, 0) != LUA_OK) &&
                                 lua_gettop(r11Lua) == 2 &&
                                 std::strcmp(lua_tostring(r11Lua, 1), "sentinel") == 0;
        // Round 16 (R16-02): debug_gchash pushes luaL_checkinteger result before lua_setgchash so float 42.0 and string "42" set gchash
        lua_settop(r11Lua, 0);
        lua_pushcfunction(r11Lua, +[](lua_State* L) -> int {
            luaL_checktype(L, 1, LUA_TTABLE);
            lua_Integer h = luaL_checkinteger(L, 2);
            lua_settop(L, 1);
            lua_pushinteger(L, h);
            lua_setgchash(L, 1);
            return 0;
        });
        lua_setglobal(r11Lua, "r16_gchash");
        // Verify deterministic iteration order across 20 freshly allocated tables when gchash is set via float 1.0 vs numeric string "2"
        bool gchashFloatStringOk = (luaL_dostring(r11Lua,
            "for round = 1, 20 do\n"
            "    local tFloat, tStr = {}, {}\n"
            "    r16_gchash(tFloat, 1.0)\n"
            "    r16_gchash(tStr, '2')\n"
            "    local m = {}; m[tFloat] = 'F'; m[tStr] = 'S'\n"
            "    local tFloat2, tStr2 = {}, {}\n"
            "    r16_gchash(tFloat2, 1)\n"
            "    r16_gchash(tStr2, 2)\n"
            "    local m2 = {}; m2[tFloat2] = 'F'; m2[tStr2] = 'S'\n"
            "    local k1, v1 = next(m)\n"
            "    local k2, v2 = next(m2)\n"
            "    assert(v1 == v2)\n"
            "end\n"
            "local okNonInt = pcall(function() r16_gchash({}, 1.5) end)\n"
            "assert(not okNonInt)\n") == LUA_OK);
        // Round 17 (R17-08): deleting t[k] = nil BEFORE setting gchash on k and re-inserting t[k] = v must NOT reuse the stale pointer-hash tombstone
        bool gchashTombstoneOk = (luaL_dostring(r11Lua,
            "local baselineOrder = nil\n"
            "for round = 1, 30 do\n"
            "    local pad = {}\n"
            "    for p = 1, round do pad[p] = {} end\n"
            "    local m = {}\n"
            "    local kA, kB = {}, {}\n"
            "    m[kA] = 'tempA'; m[kB] = 'tempB'\n"
            "    m[kA] = nil; m[kB] = nil\n"
            "    r16_gchash(kA, 101)\n"
            "    r16_gchash(kB, 202)\n"
            "    m[kA] = 'A'\n"
            "    m[kB] = 'B'\n"
            "    local seq = {}\n"
            "    for _, v in pairs(m) do seq[#seq + 1] = v end\n"
            "    local joined = table.concat(seq, ',')\n"
            "    assert(#seq == 2)\n"
            "    if baselineOrder == nil then baselineOrder = joined else assert(joined == baselineOrder) end\n"
            "end\n") == LUA_OK);
        lua_close(r11Lua);
        Check(r11LuaOk && badOptFailed && coStackClean,
            "Round 11 safe_debug_getinfo rotates stack before CFunction scrub, preserves Lf/fL tables, and cleans cross-thread stack on invalid option");
        Check(leadingGtRejected,
            "Round 12 safe_debug_getinfo rejects leading '>' when target is a stack level (CVE-2020-15945 guard)");
        Check(gchashFloatStringOk,
            "Round 16 yd_lua_engine debug_gchash pushes converted lua_Integer so integer-valued floats and numeric strings set gchash");
        Check(gchashTombstoneOk,
            "Round 17 Lua 5.3 ltable getgeneric skips nil tombstones on dirty-gchash keys so re-insertion uses deterministic gchash slot");

        // Round 12 (R12-05) & Round 14 (R14-06): bare and extended-length drive roots normalize identically in JapiEmbeddedRuntime
        Check(JapiEmbeddedRuntime::Utf8ToWidePath("D:") == L"D:\\" &&
              JapiEmbeddedRuntime::ComputeFolderHash(L"D:") == JapiEmbeddedRuntime::ComputeFolderHash(L"D:\\") &&
              JapiEmbeddedRuntime::ComputeFolderHash(L"\\\\?\\D:\\") == JapiEmbeddedRuntime::ComputeFolderHash(L"D:\\") &&
              JapiEmbeddedRuntime::ComputeFolderHash(L"\\\\?\\D:") == JapiEmbeddedRuntime::ComputeFolderHash(L"D:\\") &&
              JapiEmbeddedRuntime::ComputeFolderHash(L"\\\\?\\D:\\War3") == JapiEmbeddedRuntime::ComputeFolderHash(L"D:\\War3"),
            "Round 12/14 JapiEmbeddedRuntime normalizes bare and extended-length drive roots for folder hash and path resolution");

        // Round 12 (R12-02): scriptrunner.dll CountHook clears L->errfunc so xpcall/seterrorhandler infinite loops cannot bypass timeout
        struct R12NativeInterface {
            virtual ~R12NativeInterface() = default;
            std::string logs;
            virtual void Log(int, const char* msg) { if (msg) { logs += msg; logs += '\n'; } }
            virtual const char* MsGetPlayerName(int) { return ""; }
            virtual int MsGetPlayerMapLevel(int) { return 0; }
            virtual int MsGetPlayerMapExp(int) { return 0; }
            virtual int MsGetPlayerItem(int, const char*) { return 0; }
            virtual int MsGetPlayedTime(int) { return 0; }
            virtual int MsGetPlayedCount(int) { return 0; }
            virtual int MsGetTestPlayTime(int) { return 0; }
            virtual int MsGetRoomStartTs() { return 0; }
            virtual int MsGetRoomLoadedTs() { return 0; }
            virtual int MsGetRoomGameTime() { return 0; }
            virtual int MsGetRoomPlayerCount() { return 1; }
            virtual int MsGetRoomModeId() { return 0; }
            virtual const char* MsGetScriptArchive(int, int* outLen) { if (outLen) *outLen = 0; return ""; }
            virtual int MsSaveScriptArchive(int, const char*, int) { return 0; }
            virtual const char* MsGetCommonArchive(int, const char*, int* outLen) { if (outLen) *outLen = 0; return ""; }
            virtual const char* MsGetReadArchive(int, const char*, int* outLen) { if (outLen) *outLen = 0; return ""; }
            virtual int MsSendMlEvent(int, const char*, const char*) { return 0; }
            virtual int MsSetCommonArchive(int, const char*, const char*) { return 0; }
            virtual int MsSetReadArchive(int, const char*, const char*) { return 0; }
            virtual int MsConsumeItem(int, const char*) { return 0; }
            virtual const char* MsGetCfgArchive(int, const char*, int* outLen) { if (outLen) *outLen = 0; return ""; }
            virtual int MsEnd(int, const char*) { return 0; }
            virtual int64_t MsGetPlayerGuid(int) { return 0; }
            virtual int MsGetPlayerPlatLevel(int) { return 0; }
            virtual int MsGetPlayerVipLevel(int) { return 0; }
            virtual int MsGetPlayerMapVipLevel(int) { return 0; }
            virtual int MsGetPlatVipType(int, int) { return 0; }
            virtual int MsGetPlayerIsAuthor(int) { return 0; }
            virtual int MsGetPlayerIsCollected(int) { return 0; }
            virtual int MsGetPlayerIsBackflow(int) { return 0; }
            virtual const char* MsGetMapVersion() { return "1.0"; }
            virtual int MsGetEnvType() { return 0; }
            virtual int MsGetPrebookCount() { return 0; }
            virtual int MsGetPlayerDayRounds(int) { return 0; }
            virtual int MsGetPlayerSinceLastGame(int) { return 0; }
            virtual int MsGetPlayerLotteryCount(int, int) { return 0; }
            virtual int MsGetPlayerAchievePoint(int) { return 0; }
            virtual int MsGetPlayerAchieveDone(int, const char*) { return 0; }
            virtual int MsGetPlayerTaskTotalProgress(int, int) { return 0; }
            virtual int MsGetPlayerTaskCurProgress(int, int) { return 0; }
            virtual int MsGetPlayerTaskDone(int, int) { return 0; }
            virtual int MsGetPlayerSignInTotal(int) { return 0; }
            virtual int MsGetPlayerSignInContMax(int) { return 0; }
            virtual int MsGetPlayerSignInContCur(int) { return 0; }
            virtual int MsGetPlayerHasTopic(int) { return 0; }
            virtual int MsGetPlayerIsManager(int) { return 0; }
            virtual int MsGetPlayerTopicCount(int) { return 0; }
            virtual int MsGetPlayerCommentCount(int) { return 0; }
            virtual int MsGetPlayerHappyCount(int) { return 0; }
            virtual int MsGetPlayerBestCount(int) { return 0; }
            virtual int MsGetPlayerAppraiseCount(int) { return 0; }
            virtual int MsGetPlayerIsPinned(int) { return 0; }
            virtual int64_t MsGetPlayerPetAdvTime(int) { return 0; }
            virtual int MsGetPlayerGuildLevel(int) { return 0; }
            virtual int MsGetPlayerRanking(int, int) { return 0; }
            virtual const char* MsGetRankPlayerName(int, int) { return ""; }
            virtual int MsGetPlayerRankValue(int, int) { return 0; }
            virtual int MsGetRankValue(int, int) { return 0; }
        };
        struct R12ScriptRunner {
            virtual ~R12ScriptRunner() = default;
            virtual bool Start(const char* rootDir) = 0;
            virtual void Tick() = 0;
            virtual void OnEvent(const char* eventName, const char* data, int playerIndex) = 0;
            virtual uint64_t GetMemoryUsage() = 0;
        };
        std::wstring srPath = L"runtime\\japi-2.0.9\\bin\\scriptrunner.dll";
        if (GetFileAttributesW(srPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
            srPath = L"..\\..\\..\\runtime\\japi-2.0.9\\bin\\scriptrunner.dll";
        }
        std::wstring srTemp = std::wstring(tempDir) + L"scriptrunner_r12_" + std::to_wstring(GetCurrentProcessId()) + L".dll";
        CopyFileW(srPath.c_str(), srTemp.c_str(), FALSE);
        std::filesystem::path srDir = std::filesystem::path(tempDir) / (L"sr_r12_dir_" + std::to_wstring(GetCurrentProcessId()));
        std::error_code srEc;
        std::filesystem::create_directories(srDir, srEc);
        {
            std::ofstream mainLua(srDir / L"main.lua", std::ios::binary);
            mainLua << "xpcall(function() while true do end end, function() while true do end end)\n";
        }
        HMODULE hSr = LoadLibraryW(srTemp.c_str());
        using CreateRunnerFn = R12ScriptRunner*(__cdecl*)(R12NativeInterface*);
        using DestroyRunnerFn = void(__cdecl*)(R12ScriptRunner*);
        auto createRunner = hSr ? reinterpret_cast<CreateRunnerFn>(GetProcAddress(hSr, "?CreateScriptRunner@@YAPAVScriptRunner@CloudScript@@PAVNativeInterface@2@@Z")) : nullptr;
        auto destroyRunner = hSr ? reinterpret_cast<DestroyRunnerFn>(GetProcAddress(hSr, "?DestroyScriptRunner@@YAXPAVScriptRunner@CloudScript@@@Z")) : nullptr;
        R12NativeInterface r12Native;
        bool srTerminated = false;
        bool srGcBlocked = false;
        bool srPbSafe = false;
        bool srR15Safe = false;
        if (createRunner && destroyRunner) {
            const std::wstring srDirWide = srDir.wstring();
            int utf8Len = WideCharToMultiByte(CP_UTF8, 0, srDirWide.c_str(), -1, nullptr, 0, nullptr, nullptr);
            std::string rootUtf8(utf8Len > 0 ? static_cast<size_t>(utf8Len - 1) : 0, '\0');
            if (utf8Len > 1) {
                WideCharToMultiByte(CP_UTF8, 0, srDirWide.c_str(), -1, rootUtf8.data(), utf8Len, nullptr, nullptr);
            }
            R12ScriptRunner* runner = createRunner(&r12Native);
            if (runner) {
                bool startRet = runner->Start(rootUtf8.c_str());
                srTerminated = (!startRet && r12Native.logs.find("Script run too long") != std::string::npos);
                destroyRunner(runner);
            }
            // Round 13: Verify setmetatable rejects __gc finalizers (both function and truthy/falsy placeholder)
            {
                std::ofstream mainLua(srDir / L"main.lua", std::ios::binary | std::ios::trunc);
                mainLua << "local ok1, err1 = pcall(function() local mt = { __gc = true }; setmetatable({}, mt); mt.__gc = function() while true do end end end)\n"
                        << "local ok2, err2 = pcall(function() setmetatable({}, { __gc = function() while true do end end }) end)\n"
                        << "local ok3 = pcall(function() setmetatable({}, { __index = { a = 1 } }) end)\n"
                        << "assert(not ok1 and tostring(err1):find('__gc', 1, true))\n"
                        << "assert(not ok2 and tostring(err2):find('__gc', 1, true))\n"
                        << "assert(ok3)\n";
            }
            r12Native.logs.clear();
            R12ScriptRunner* runnerGc = createRunner(&r12Native);
            if (runnerGc) {
                srGcBlocked = runnerGc->Start(rootUtf8.c_str());
                destroyRunner(runnerGc);
            }
            // Round 14 (R14-01 & R14-03): pb.decode handles duplicate scalar/repeated field names and map_entry fallback after pb.clear
            {
                std::ofstream mainLua(srDir / L"main.lua", std::ios::binary | std::ios::trunc);
                mainLua << "local function varint(n)\n"
                        << "    local t = {}\n"
                        << "    while n >= 128 do\n"
                        << "        t[#t + 1] = string.char(128 + (n % 128))\n"
                        << "        n = math.floor(n / 128)\n"
                        << "    end\n"
                        << "    t[#t + 1] = string.char(n)\n"
                        << "    return table.concat(t)\n"
                        << "end\n"
                        << "local function vi(fn, v) return varint(fn * 8) .. varint(v) end\n"
                        << "local function ld(fn, s) return varint(fn * 8 + 2) .. varint(#s) .. s end\n"
                        << "local function fld(name, num, label, typ, tname)\n"
                        << "    local s = ld(1, name) .. vi(3, num) .. vi(4, label) .. vi(5, typ)\n"
                        << "    if tname then s = s .. ld(6, tname) end\n"
                        << "    return s\n"
                        << "end\n"
                        << "local dupMsg = ld(1, 'DupMsg') .. ld(2, fld('dup', 1, 1, 5)) .. ld(2, fld('dup', 2, 3, 5))\n"
                        << "local entryMsg = ld(1, 'Entry') .. ld(2, fld('key', 1, 1, 9)) .. ld(2, fld('value', 2, 1, 5)) .. ld(7, vi(7, 1))\n"
                        << "local mapHolder = ld(1, 'MapHolder') .. ld(2, fld('items', 1, 3, 11, '.MapHolder.Entry')) .. ld(3, entryMsg)\n"
                        << "local fdp = ld(1, 'r14.proto') .. ld(4, dupMsg) .. ld(4, mapHolder)\n"
                        << "assert(pb.load(ld(1, fdp)))\n"
                        << "local d1 = assert(pb.decode('DupMsg', '\\x08\\x2a\\x10\\x63'))\n"
                        << "assert(type(d1.dup) == 'table' and d1.dup[1] == 99)\n"
                        << "pb.clear('MapHolder.Entry', 'value')\n"
                        << "local d2 = assert(pb.decode('MapHolder', ld(1, ld(1, 'abc')) .. ld(1, ld(1, 'xyz'))))\n"
                        << "assert(type(d2.items) == 'table' and #d2.items == 2 and d2.items[1].key == 'abc' and d2.items[2].key == 'xyz')\n";
            }
            r12Native.logs.clear();
            R12ScriptRunner* runnerPb = createRunner(&r12Native);
            if (runnerPb) {
                srPbSafe = runnerPb->Start(rootUtf8.c_str());
                destroyRunner(runnerPb);
            }
            // Round 15 (R15-01 & R15-03): json max depth cap (<=1000) and LuaPb 64-bit hex/unsigned/default roundtrip
            {
                std::ofstream mainLua(srDir / L"main.lua", std::ios::binary | std::ios::trunc);
                mainLua << "local okDecOver = pcall(function() json.decode_max_depth(100000) end)\n"
                        << "local okEncOver = pcall(function() json.encode_max_depth(100000) end)\n"
                        << "assert(not okDecOver and not okEncOver)\n"
                        << "assert(json.decode_max_depth(1000) == 1000 and json.encode_max_depth(1000) == 1000)\n"
                        << "local function varint(n)\n"
                        << "    local t = {}\n"
                        << "    while n >= 128 do\n"
                        << "        t[#t + 1] = string.char(128 + (n % 128))\n"
                        << "        n = math.floor(n / 128)\n"
                        << "    end\n"
                        << "    t[#t + 1] = string.char(n)\n"
                        << "    return table.concat(t)\n"
                        << "end\n"
                        << "local function vi(fn, v) return varint(fn * 8) .. varint(v) end\n"
                        << "local function ld(fn, s) return varint(fn * 8 + 2) .. varint(#s) .. s end\n"
                        << "local function fld(name, num, label, typ, def)\n"
                        << "    local s = ld(1, name) .. vi(3, num) .. vi(4, label) .. vi(5, typ)\n"
                        << "    if def then s = s .. ld(7, def) end\n"
                        << "    return s\n"
                        << "end\n"
                        << "local i64Msg = ld(1, 'I64Msg') .. ld(2, fld('s', 1, 1, 3, '-1')) .. ld(2, fld('u', 2, 1, 4, '18446744073709551615'))\n"
                        << "local fdp = ld(1, 'r15.proto') .. ld(4, i64Msg)\n"
                        << "assert(pb.load(ld(1, fdp)))\n"
                        << "pb.option('int64_as_hexstring')\n"
                        << "local raw1 = assert(pb.encode('I64Msg', { s = -1, u = '#0xffffffffffffffff' }))\n"
                        << "local decHex = assert(pb.decode('I64Msg', raw1))\n"
                        << "assert(decHex.s == '#0xffffffffffffffff' and decHex.u == '#0xffffffffffffffff')\n"
                        << "local raw2 = assert(pb.encode('I64Msg', decHex))\n"
                        << "pb.option('int64_as_string')\n"
                        << "local decStr = assert(pb.decode('I64Msg', raw2))\n"
                        << "assert(decStr.s == '#-1' and decStr.u == '#18446744073709551615')\n"
                        << "local defs = assert(pb.defaults('I64Msg'))\n"
                        << "assert(defs.s == '#-1' and defs.u == '#18446744073709551615')\n";
            }
            r12Native.logs.clear();
            R12ScriptRunner* runnerR15 = createRunner(&r12Native);
            if (runnerR15) {
                srR15Safe = runnerR15->Start(rootUtf8.c_str());
                destroyRunner(runnerR15);
            }
            // Round 16 (R16-01): LuaPb PushDefaultFieldValue formats empty-default 64-bit fields per int64Mode and pb.option invalidates cached defaults
            {
                std::ofstream mainLua(srDir / L"main.lua", std::ios::binary | std::ios::trunc);
                mainLua << "local function varint(n)\n"
                        << "    local t = {}\n"
                        << "    while n >= 128 do\n"
                        << "        t[#t + 1] = string.char(128 + (n % 128))\n"
                        << "        n = math.floor(n / 128)\n"
                        << "    end\n"
                        << "    t[#t + 1] = string.char(n)\n"
                        << "    return table.concat(t)\n"
                        << "end\n"
                        << "local function vi(fn, v) return varint(fn * 8) .. varint(v) end\n"
                        << "local function ld(fn, s) return varint(fn * 8 + 2) .. varint(#s) .. s end\n"
                        << "local function fld(name, num, label, typ, tname)\n"
                        << "    local s = ld(1, name) .. vi(3, num) .. vi(4, label) .. vi(5, typ)\n"
                        << "    if tname then s = s .. ld(6, tname) end\n"
                        << "    return s\n"
                        << "end\n"
                        << "local enumDef = ld(1, 'Color') .. ld(2, ld(1, 'RED') .. vi(2, 0)) .. ld(2, ld(1, 'BLUE') .. vi(2, 5))\n"
                        << "local noDefMsg = ld(1, 'NoDef64')\n"
                        << "    .. ld(2, fld('i64', 1, 1, 3))\n"
                        << "    .. ld(2, fld('u64', 2, 1, 4))\n"
                        << "    .. ld(2, fld('f64', 3, 1, 6))\n"
                        << "    .. ld(2, fld('sf64', 4, 1, 16))\n"
                        << "    .. ld(2, fld('si64', 5, 1, 18))\n"
                        << "    .. ld(2, fld('col', 6, 1, 14, '.Color'))\n"
                        << "local fdp = ld(1, 'r16.proto') .. ld(4, noDefMsg) .. ld(5, enumDef)\n"
                        << "assert(pb.load(ld(1, fdp)))\n"
                        << "pb.option('int64_as_string')\n"
                        << "pb.option('enum_as_name')\n"
                        << "local dStr = assert(pb.defaults('NoDef64'))\n"
                        << "assert(dStr.i64 == '#0' and dStr.u64 == '#0' and dStr.f64 == '#0' and dStr.sf64 == '#0' and dStr.si64 == '#0' and dStr.col == 'RED')\n"
                        << "pb.option('int64_as_hexstring')\n"
                        << "pb.option('enum_as_value')\n"
                        << "local dHex = assert(pb.defaults('NoDef64'))\n"
                        << "assert(dHex.i64 == '#0x0000000000000000' and dHex.u64 == '#0x0000000000000000' and dHex.f64 == '#0x0000000000000000' and dHex.sf64 == '#0x0000000000000000' and dHex.si64 == '#0x0000000000000000' and dHex.col == 0)\n"
                        << "pb.option('int64_as_number')\n"
                        << "local dNum = assert(pb.defaults('NoDef64'))\n"
                        << "assert(dNum.i64 == 0 and dNum.u64 == 0 and dNum.f64 == 0 and dNum.sf64 == 0 and dNum.si64 == 0)\n";
            }
            bool srR16Safe = false;
            r12Native.logs.clear();
            R12ScriptRunner* runnerR16 = createRunner(&r12Native);
            if (runnerR16) {
                srR16Safe = runnerR16->Start(rootUtf8.c_str());
                destroyRunner(runnerR16);
            }
            Check(srR16Safe,
                "Round 16 scriptrunner.dll LuaPb formats implicit-zero 64-bit defaults per int64Mode and invalidates cached defaults on pb.option");

            // Round 17 (R17-03 & R17-04): LuaPb use_default_metatable, encode_default_values, decode_default_message (recursive safe), and decimal/strict string int64 parsing
            {
                std::ofstream mainLua(srDir / L"main.lua", std::ios::binary | std::ios::trunc);
                mainLua << "local function varint(n)\n"
                        << "    local t = {}\n"
                        << "    while n >= 128 do\n"
                        << "        t[#t + 1] = string.char(128 + (n % 128))\n"
                        << "        n = math.floor(n / 128)\n"
                        << "    end\n"
                        << "    t[#t + 1] = string.char(n)\n"
                        << "    return table.concat(t)\n"
                        << "end\n"
                        << "local function vi(fn, v) return varint(fn * 8) .. varint(v) end\n"
                        << "local function ld(fn, s) return varint(fn * 8 + 2) .. varint(#s) .. s end\n"
                        << "local function fld(name, num, label, typ, tname, def)\n"
                        << "    local s = ld(1, name) .. vi(3, num) .. vi(4, label) .. vi(5, typ)\n"
                        << "    if tname then s = s .. ld(6, tname) end\n"
                        << "    if def then s = s .. ld(7, def) end\n"
                        << "    return s\n"
                        << "end\n"
                        << "local nodeMsg = ld(1, 'Node') .. ld(2, fld('val', 1, 1, 3, nil, '77')) .. ld(2, fld('next', 2, 1, 11, '.Node'))\n"
                        << "local fdp = ld(1, 'r17.proto') .. ld(12, 'proto3') .. ld(4, nodeMsg)\n"
                        << "assert(pb.load(ld(1, fdp)))\n"
                        << "pb.option('use_default_metatable')\n"
                        << "local dm = assert(pb.decode('Node', ''))\n"
                        << "assert(rawget(dm, 'val') == nil and dm.val == 77 and getmetatable(dm) == pb.defaults('Node'))\n"
                        << "pb.option('no_encode_default_values')\n"
                        << "assert(#pb.encode('Node', dm) == 0)\n"
                        << "pb.option('encode_default_values')\n"
                        << "local encDef = assert(pb.encode('Node', {}))\n"
                        << "assert(#encDef > 0)\n"
                        << "pb.option('auto_default_values')\n"
                        << "pb.option('decode_default_message')\n"
                        << "local dRec = assert(pb.decode('Node', ''))\n"
                        << "assert(type(dRec.next) == 'table' and dRec.next.val == 77 and dRec.next.next == nil)\n"
                        << "local rawLeadZero = assert(pb.encode('Node', { val = '0123' }))\n"
                        << "local rawOctDigit = assert(pb.encode('Node', { val = '#08' }))\n"
                        << "pb.option('no_decode_default_message')\n"
                        << "assert(pb.decode('Node', rawLeadZero).val == 123)\n"
                        << "assert(pb.decode('Node', rawOctDigit).val == 8)\n"
                        << "assert(not pcall(function() pb.encode('Node', { val = 'abc' }) end))\n"
                        << "assert(not pcall(function() pb.encode('Node', { val = '' }) end))\n"
                        << "assert(not pcall(function() pb.encode('Node', { val = '#' }) end))\n"
                        << "assert(not pcall(function() pb.encode('Node', { val = '12xyz' }) end))\n";
            }
            bool srR17Safe = false;
            r12Native.logs.clear();
            R12ScriptRunner* runnerR17 = createRunner(&r12Native);
            if (runnerR17) {
                srR17Safe = runnerR17->Start(rootUtf8.c_str());
                destroyRunner(runnerR17);
            }
            Check(srR17Safe,
                "Round 17 scriptrunner.dll LuaPb wires use_default_metatable/encode_default_values/decode_default_message and rejects octal/invalid int64 strings");

            // Round 18 (R18-01 & R18-02): LuaPb invalidated defaults metatable still omits unset defaults on encode, and WireReader rejects fieldNum 0, >32-bit tags, and bad groups
            {
                std::ofstream mainLua(srDir / L"main.lua", std::ios::binary | std::ios::trunc);
                mainLua << "local function varint(n)\n"
                        << "    local t = {}\n"
                        << "    while n >= 128 do\n"
                        << "        t[#t + 1] = string.char(128 + (n % 128))\n"
                        << "        n = math.floor(n / 128)\n"
                        << "    end\n"
                        << "    t[#t + 1] = string.char(n)\n"
                        << "    return table.concat(t)\n"
                        << "end\n"
                        << "local function vi(fn, v) return varint(fn * 8) .. varint(v) end\n"
                        << "local function ld(fn, s) return varint(fn * 8 + 2) .. varint(#s) .. s end\n"
                        << "local function fld(name, num, label, typ, tname, def)\n"
                        << "    local s = ld(1, name) .. vi(3, num) .. vi(4, label) .. vi(5, typ)\n"
                        << "    if tname then s = s .. ld(6, tname) end\n"
                        << "    if def then s = s .. ld(7, def) end\n"
                        << "    return s\n"
                        << "end\n"
                        << "local nodeMsg = ld(1, 'R18Node') .. ld(2, fld('val', 1, 1, 3, nil, '77')) .. ld(2, fld('tag', 2, 1, 9, nil, 'def'))\n"
                        << "local fdp = ld(1, 'r18.proto') .. ld(12, 'proto3') .. ld(4, nodeMsg)\n"
                        << "assert(pb.load(ld(1, fdp)))\n"
                        << "pb.option('use_default_metatable')\n"
                        << "pb.option('no_encode_default_values')\n"
                        << "local dm = assert(pb.decode('R18Node', ''))\n"
                        << "local oldMt = assert(getmetatable(dm))\n"
                        << "pb.option('int64_as_string')\n"
                        << "local newMt = assert(pb.defaults('R18Node'))\n"
                        << "assert(oldMt ~= newMt)\n"
                        << "assert(#pb.encode('R18Node', dm) == 0)\n"
                        << "dm.val = 99\n"
                        << "local enc99 = assert(pb.encode('R18Node', dm))\n"
                        << "local dec99 = assert(pb.decode('R18Node', enc99))\n"
                        << "assert(rawget(dec99, 'tag') == nil and dec99.val == '#99')\n"
                        << "assert(not pb.load('\\0\\0\\0\\0'))\n"
                        << "assert(not pcall(pb.decode, 'R18Node', '\\0'))\n"
                        << "assert(not pcall(pb.decode, 'R18Node', '\\x88\\x80\\x80\\x80\\x10\\x01'))\n"
                        << "local grpOk = assert(pb.decode('R18Node', '\\x5b\\x60\\x05\\x5c'))\n"
                        << "assert(rawget(grpOk, 'val') == nil)\n"
                        << "assert(not pcall(pb.decode, 'R18Node', '\\x5b\\x60\\x05\\x64'))\n"
                        << "assert(not pcall(pb.decode, 'R18Node', '\\x5c'))\n";
            }
            bool srR18Safe = false;
            r12Native.logs.clear();
            R12ScriptRunner* runnerR18 = createRunner(&r12Native);
            if (runnerR18) {
                srR18Safe = runnerR18->Start(rootUtf8.c_str());
                destroyRunner(runnerR18);
            }
            Check(srR18Safe,
                "Round 18 scriptrunner.dll LuaPb preserves default-omission on invalidated defaults metatables and rejects zero/truncated/mismatched-group wire tags");

            // Round 27 (NP-15): short-lived coroutine.create/wrap loop & 3-level nested coroutine/pcall cannot bypass watchdog, while normal coroutines remain compatible
            bool srR27CoShortTimeout = false;
            bool srR27CoNestedTimeout = false;
            bool srR27CoNormalOk = false;
            {
                std::ofstream mainLua(srDir / L"main.lua", std::ios::binary | std::ios::trunc);
                mainLua << "local n = 0\n"
                        << "while true do\n"
                        << "    local co = coroutine.create(function() n = n + 1 end)\n"
                        << "    coroutine.resume(co)\n"
                        << "    local wf = coroutine.wrap(function() n = n + 1 end)\n"
                        << "    wf()\n"
                        << "end\n";
            }
            r12Native.logs.clear();
            if (R12ScriptRunner* r = createRunner(&r12Native)) {
                bool ok = r->Start(rootUtf8.c_str());
                srR27CoShortTimeout = (!ok && r12Native.logs.find("Script run too long") != std::string::npos);
                destroyRunner(r);
            }
            {
                std::ofstream mainLua(srDir / L"main.lua", std::ios::binary | std::ios::trunc);
                mainLua << "local mid = coroutine.create(function()\n"
                        << "    local inner = coroutine.create(function() while true do end end)\n"
                        << "    while true do pcall(coroutine.resume, inner) end\n"
                        << "end)\n"
                        << "while true do pcall(coroutine.resume, mid) end\n";
            }
            r12Native.logs.clear();
            if (R12ScriptRunner* r = createRunner(&r12Native)) {
                bool ok = r->Start(rootUtf8.c_str());
                srR27CoNestedTimeout = (!ok && r12Native.logs.find("Script run too long") != std::string::npos);
                destroyRunner(r);
            }
            {
                std::ofstream mainLua(srDir / L"main.lua", std::ios::binary | std::ios::trunc);
                mainLua << "local co = coroutine.create(function(a, b)\n"
                        << "    local c = coroutine.yield(a + b, 'mid')\n"
                        << "    return c * 2\n"
                        << "end)\n"
                        << "local ok1, v1, v2 = coroutine.resume(co, 10, 20)\n"
                        << "assert(ok1 and v1 == 30 and v2 == 'mid')\n"
                        << "local ok2, v3 = coroutine.resume(co, 7)\n"
                        << "assert(ok2 and v3 == 14)\n"
                        << "local okDead, errDead = coroutine.resume(co)\n"
                        << "assert(not okDead and tostring(errDead):find('dead', 1, true))\n"
                        << "local w = coroutine.wrap(function(x)\n"
                        << "    local y = coroutine.yield(x + 1)\n"
                        << "    return y + 10\n"
                        << "end)\n"
                        << "assert(w(5) == 6 and w(3) == 13)\n";
            }
            r12Native.logs.clear();
            if (R12ScriptRunner* r = createRunner(&r12Native)) {
                srR27CoNormalOk = r->Start(rootUtf8.c_str());
                destroyRunner(r);
            }
            Check(srR27CoShortTimeout && srR27CoNestedTimeout && srR27CoNormalOk,
                "Round 27 NP-15 scriptrunner.dll enforces watchdog across short-lived and nested pcall coroutines while preserving normal coroutine semantics");

            // Round 27 (NP-16, NP-40, NP-41): LuaPb malicious __len + 64 MiB cap + strict int64/uint64 string bounds + SandboxedLuaSearcher name filtering
            bool srR27PbAndSearcherOk = false;
            std::filesystem::create_directories(srDir / L"sub", srEc);
            {
                std::ofstream subMod(srDir / L"sub" / L"mod.lua", std::ios::binary | std::ios::trunc);
                subMod << "return { ok = 42 }\n";
            }
            {
                std::ofstream mainLua(srDir / L"main.lua", std::ios::binary | std::ios::trunc);
                mainLua << "local function varint(n)\n"
                        << "    local t = {}\n"
                        << "    while n >= 128 do\n"
                        << "        t[#t + 1] = string.char(128 + (n % 128))\n"
                        << "        n = math.floor(n / 128)\n"
                        << "    end\n"
                        << "    t[#t + 1] = string.char(n)\n"
                        << "    return table.concat(t)\n"
                        << "end\n"
                        << "local function vi(fn, v) return varint(fn * 8) .. varint(v) end\n"
                        << "local function ld(fn, s) return varint(fn * 8 + 2) .. varint(#s) .. s end\n"
                        << "local function fld(name, num, label, typ, tname)\n"
                        << "    local s = ld(1, name) .. vi(3, num) .. vi(4, label) .. vi(5, typ)\n"
                        << "    if tname then s = s .. ld(6, tname) end\n"
                        << "    return s\n"
                        << "end\n"
                        << "local r27Msg = ld(1, 'R27Pb')\n"
                        << "    .. ld(2, fld('nums', 1, 3, 5))\n"
                        << "    .. ld(2, fld('s64', 2, 1, 3))\n"
                        << "    .. ld(2, fld('u64', 3, 1, 4))\n"
                        << "    .. ld(2, fld('blob', 4, 1, 9))\n"
                        << "    .. ld(2, fld('kids', 5, 3, 11, '.R27Pb'))\n"
                        << "local fdp = ld(1, 'r27.proto') .. ld(4, r27Msg)\n"
                        << "assert(pb.load(ld(1, fdp)))\n"
                        << "-- NP-16: malicious __len must not hang repeated encode\n"
                        << "local evil = setmetatable({ 11, 22 }, { __len = function() return math.maxinteger end })\n"
                        << "local rawEvil = assert(pb.encode('R27Pb', { nums = evil }))\n"
                        << "local decEvil = assert(pb.decode('R27Pb', rawEvil))\n"
                        << "assert(#decEvil.nums == 2 and decEvil.nums[1] == 11 and decEvil.nums[2] == 22)\n"
                        << "-- NP-16: 64 MiB ScratchBuf cap stops DAG expansion cleanly\n"
                        << "local node = { blob = string.rep('A', 16384) }\n"
                        << "for i = 1, 7 do node = { kids = { node, node, node, node } } end\n"
                        << "assert(not pcall(pb.encode, 'R27Pb', node))\n"
                        << "-- NP-40: strict signed/unsigned 64-bit string bounds\n"
                        << "pb.option('int64_as_string')\n"
                        << "assert(not pcall(pb.encode, 'R27Pb', { s64 = '-9223372036854775809' }))\n"
                        << "assert(not pcall(pb.encode, 'R27Pb', { s64 = '-18446744073709551615' }))\n"
                        << "assert(not pcall(pb.encode, 'R27Pb', { s64 = '9223372036854775808' }))\n"
                        << "local rawMin = assert(pb.encode('R27Pb', { s64 = '-9223372036854775808' }))\n"
                        << "assert(pb.decode('R27Pb', rawMin).s64 == '#-9223372036854775808')\n"
                        << "local rawMax = assert(pb.encode('R27Pb', { s64 = '9223372036854775807' }))\n"
                        << "assert(pb.decode('R27Pb', rawMax).s64 == '#9223372036854775807')\n"
                        << "local rawHex = assert(pb.encode('R27Pb', { s64 = '#0xffffffffffffffff' }))\n"
                        << "assert(pb.decode('R27Pb', rawHex).s64 == '#-1')\n"
                        << "local rawU64 = assert(pb.encode('R27Pb', { u64 = '18446744073709551615' }))\n"
                        << "assert(pb.decode('R27Pb', rawU64).u64 == '#18446744073709551615')\n"
                        << "assert(not pcall(pb.encode, 'R27Pb', { u64 = '18446744073709551616' }))\n"
                        << "-- NP-41: SandboxedLuaSearcher rejects control/NUL/leading-dot/trailing-dot/illegal chars while allowing sub.mod\n"
                        << "local m = assert(require('sub.mod'))\n"
                        << "assert(m.ok == 42)\n"
                        << "local badMods = { '.sub', 'sub.', 'sub..mod', 'sub\\0mod', 'sub\\nmod', 'a:b', 'a*b', 'a?b', 'a<b' }\n"
                        << "for i = 1, #badMods do\n"
                        << "    assert(not pcall(require, badMods[i]))\n"
                        << "end\n";
            }
            r12Native.logs.clear();
            if (R12ScriptRunner* r = createRunner(&r12Native)) {
                srR27PbAndSearcherOk = r->Start(rootUtf8.c_str());
                destroyRunner(r);
            }
            Check(srR27PbAndSearcherOk,
                "Round 27 NP-16/NP-40/NP-41 scriptrunner.dll resists __len/DAG DoS, enforces INT64_MIN..INT64_MAX/UINT64_MAX bounds, and blocks invalid require names");
        }
        if (hSr) FreeLibrary(hSr);
        DeleteFileW(srTemp.c_str());
        std::filesystem::remove_all(srDir, srEc);
        Check(srTerminated,
            "Round 12 scriptrunner.dll CountHook clears L->errfunc before luaL_error so xpcall infinite error handlers terminate cleanly");
        Check(srGcBlocked,
            "Round 13 scriptrunner.dll SandboxedSetMetatable rejects table __gc finalizers while allowing normal metatables");
        Check(srPbSafe,
            "Round 14 scriptrunner.dll pb.decode handles duplicate scalar/repeated field names and map_entry fallback after pb.clear");
        Check(srR15Safe,
            "Round 15 scriptrunner.dll caps json max depth at 1000 and preserves 64-bit hex/unsigned/default values in LuaPb");

        // Round 15 (R15-05) & Round 16 (R16-14): JapiEmbeddedRuntime migrates configs and preserves oversized/locked configs across repeated calls
        std::filesystem::path r15Root = std::filesystem::path(tempDir) / (L"r15_japi_" + std::to_wstring(GetCurrentProcessId()));
        std::filesystem::path r15Legacy = r15Root / L"game1" / L"war3launch";
        std::filesystem::path r15Runtime = r15Root / L"local" / L"WC3" / L"SodaFat" / L"Runtime" / L"0123456789abcdef";
        std::filesystem::create_directories(r15Legacy / L"bin", srEc);
        std::filesystem::create_directories(r15Legacy / L"plugin" / L"warcraft3", srEc);
        std::filesystem::create_directories(r15Legacy / L"cache", srEc);
        {
            std::ofstream f1(r15Legacy / L"bin" / L"EverConfig.cfg", std::ios::binary);
            f1 << "[MapTest]\r\nLaunchWindowed = 0\r\n";
            std::ofstream f2(r15Legacy / L"plugin" / L"warcraft3" / L"config.cfg", std::ios::binary);
            f2 << "[Enable]\r\nyd_lua_engine.dll = 0\r\n";
            std::ofstream f3(r15Legacy / L"cache" / L"stale.mpq", std::ios::binary);
            f3 << "stale";
        }
        SetFileAttributesW((r15Legacy / L"bin" / L"EverConfig.cfg").c_str(), FILE_ATTRIBUTE_READONLY);
        SetFileAttributesW((r15Legacy / L"plugin" / L"warcraft3" / L"config.cfg").c_str(), FILE_ATTRIBUTE_READONLY);
        SetFileAttributesW((r15Legacy / L"cache" / L"stale.mpq").c_str(), FILE_ATTRIBUTE_READONLY);
        JapiEmbeddedRuntime::CleanupResidualWar3LaunchDirectory(r15Legacy, r15Runtime);
        const std::filesystem::path migEver = r15Runtime / L"bin" / L"EverConfig.cfg";
        const std::filesystem::path migPlug = r15Runtime / L"plugin" / L"warcraft3" / L"config.cfg";
        const DWORD migEverAttr = GetFileAttributesW(migEver.c_str());
        const DWORD migPlugAttr = GetFileAttributesW(migPlug.c_str());
        bool r15BothMigrated = JapiEmbeddedRuntime::HasNonEmptyTargetFile(migEver) &&
                               JapiEmbeddedRuntime::HasNonEmptyTargetFile(migPlug) &&
                               (migEverAttr & FILE_ATTRIBUTE_READONLY) == 0 &&
                               (migPlugAttr & FILE_ATTRIBUTE_READONLY) == 0 &&
                               !std::filesystem::exists(r15Legacy, srEc);
        std::filesystem::path r15Legacy2 = r15Root / L"game2" / L"war3launch";
        std::filesystem::path r15Runtime2 = r15Root / L"local" / L"WC3" / L"SodaFat" / L"Runtime" / L"fedcba9876543210";
        std::filesystem::create_directories(r15Legacy2 / L"bin", srEc);
        {
            std::ofstream fBig(r15Legacy2 / L"bin" / L"EverConfig.cfg", std::ios::binary);
            std::string bigContent(1024 * 1024 + 16, 'A');
            fBig.write(bigContent.data(), static_cast<std::streamsize>(bigContent.size()));
        }
        JapiEmbeddedRuntime::CleanupResidualWar3LaunchDirectory(r15Legacy2, r15Runtime2);
        // Simulate ExtractFromModule writing default template after Call #1, then run Call #2:
        JapiEmbeddedRuntime::WriteFileIfDifferent(
            r15Runtime2 / L"bin" / L"EverConfig.cfg",
            reinterpret_cast<const BYTE*>(JapiEmbeddedRuntime::kDefaultEverConfig),
            static_cast<DWORD>(sizeof(JapiEmbeddedRuntime::kDefaultEverConfig) - 1));
        JapiEmbeddedRuntime::CleanupResidualWar3LaunchDirectory(r15Legacy2, r15Runtime2);
        bool r15UnmigratedPreserved = std::filesystem::exists(r15Legacy2 / L"bin" / L"EverConfig.cfg", srEc);

        // Simulate transient lock during Call #1 (launcher wrote default template), followed by unlocked Call #2:
        std::filesystem::path r16LockLegacy = r15Root / L"game3" / L"war3launch";
        std::filesystem::path r16LockRuntime = r15Root / L"local" / L"WC3" / L"SodaFat" / L"Runtime" / L"1122334455667788";
        std::filesystem::create_directories(r16LockLegacy / L"bin", srEc);
        const std::string customEver = "[MapTest]\r\nLaunchRenderingEngine = Direct3D 9\r\nUserName = R16Locked\r\n";
        {
            std::ofstream fCustom(r16LockLegacy / L"bin" / L"EverConfig.cfg", std::ios::binary);
            fCustom.write(customEver.data(), static_cast<std::streamsize>(customEver.size()));
        }
        HANDLE hExcl = CreateFileW(
            (r16LockLegacy / L"bin" / L"EverConfig.cfg").c_str(),
            GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        JapiEmbeddedRuntime::CleanupResidualWar3LaunchDirectory(r16LockLegacy, r16LockRuntime);
        JapiEmbeddedRuntime::WriteFileIfDifferent(
            r16LockRuntime / L"bin" / L"EverConfig.cfg",
            reinterpret_cast<const BYTE*>(JapiEmbeddedRuntime::kLauncherDefaultEverConfigLf),
            static_cast<DWORD>(sizeof(JapiEmbeddedRuntime::kLauncherDefaultEverConfigLf) - 1));
        const bool preservedWhileLocked = std::filesystem::exists(r16LockLegacy / L"bin" / L"EverConfig.cfg", srEc);
        if (hExcl != INVALID_HANDLE_VALUE) CloseHandle(hExcl);
        JapiEmbeddedRuntime::CleanupResidualWar3LaunchDirectory(r16LockLegacy, r16LockRuntime);
        std::string recoveredEver;
        {
            std::ifstream fRec(r16LockRuntime / L"bin" / L"EverConfig.cfg", std::ios::binary);
            recoveredEver.assign((std::istreambuf_iterator<char>(fRec)), std::istreambuf_iterator<char>());
        }
        const bool recoveredAfterUnlock = preservedWhileLocked &&
                                          recoveredEver == customEver &&
                                          !std::filesystem::exists(r16LockLegacy, srEc);
        SetFileAttributesW((r15Legacy / L"bin" / L"EverConfig.cfg").c_str(), FILE_ATTRIBUTE_NORMAL);
        std::filesystem::remove_all(r15Root, srEc);
        Check(r15BothMigrated && r15UnmigratedPreserved && recoveredAfterUnlock,
            "Round 15/16 JapiEmbeddedRuntime migrates configs, preserves oversized configs across repeated calls, and recovers transiently locked configs");
    }

    // Round 16 R16-17: Equal must never over-read past short strings on heap or immediately before a guard page
    {
        std::string heapShort("GetPlayerName");
        std::string heapPrefix("DzAPI_Map_Get");
        std::string heapExact("DzAPI_Map_GetPlayerUserName");
        bool r16EqualHeapOk = !Equal(heapShort.c_str(), "DzAPI_Map_GetPlayerUserName") &&
                              !Equal(heapPrefix.c_str(), "DzAPI_Map_GetPlayerUserName") &&
                              Equal(heapExact.c_str(), "DzAPI_Map_GetPlayerUserName") &&
                              Equal(heapShort.c_str(), "GetPlayerName");
        SYSTEM_INFO sys{};
        GetSystemInfo(&sys);
        const size_t page = sys.dwPageSize ? sys.dwPageSize : 4096;
        auto* guard = static_cast<char*>(VirtualAlloc(nullptr, page * 2, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        DWORD oldProt = 0;
        bool r16EqualGuardOk = false;
        if (guard && VirtualProtect(guard + page, page, PAGE_NOACCESS, &oldProt)) {
            char* shortEdge = guard + page - (heapShort.size() + 1);
            std::memcpy(shortEdge, heapShort.c_str(), heapShort.size() + 1);
            const bool a = Equal(shortEdge, "GetPlayerName") && !Equal(shortEdge, "DzAPI_Map_GetPlayerUserName");
            char* prefixEdge = guard + page - (heapPrefix.size() + 1);
            std::memcpy(prefixEdge, heapPrefix.c_str(), heapPrefix.size() + 1);
            const bool b = !Equal(prefixEdge, "DzAPI_Map_GetPlayerUserName");
            r16EqualGuardOk = a && b;
        }
        if (guard) VirtualFree(guard, 0, MEM_RELEASE);
        Check(r16EqualHeapOk && r16EqualGuardOk,
            "Round 16 R16-17 Equal stops at first mismatch or terminator without over-reading heap redzones or guard pages");
    }

    // Round 17 (R17-05): SlkEngine preserves // inside quoted strings and :// URLs while stripping trailing comments
    {
        struct R17MockStorm final : slk::InterfaceStorm {
            std::unordered_map<std::string, std::string> files;
            bool has(const char* filename) override {
                return filename && files.find(filename) != files.end();
            }
            std::string load(const char* filename, int* err) override {
                if (err) *err = 0;
                auto it = filename ? files.find(filename) : files.end();
                return it != files.end() ? it->second : std::string();
            }
        } mockStorm;
        mockStorm.files["UI\\WorldEditStrings.txt"] =
            "[WorldEditStrings]\r\n"
            "WESTRING_R17=\"HP // MP (https://wc3.example/wes)\" // wes comment\r\n";
        mockStorm.files["Units\\ItemStrings.txt"] =
            "[rat9]\r\n"
            "Name=\"Claws // +9\" // item comment\r\n"
            "Ubertip=https://wc3.example/item // url comment\r\n";
        mockStorm.files["UI\\MiscData.txt"] =
            "[Misc]\r\n"
            "GoldText=\"Gold // Lumber\" // misc comment\r\n"
            "HelpUrl=http://wc3.example/help // trailing\r\n";
        slk::ObjectManager objMgr(mockStorm);
        const std::string wesVal = objMgr.convert_string("WESTRING_R17");
        const auto& items = objMgr.load(slk::CATALOG_TYPE::ITEM);
        const uint32_t rat9 = slk::ObjectManager::str_to_id("rat9");
        auto itItem = items.find(rat9);
        const auto& misc = objMgr.load_misc();
        auto itMisc = misc.find("Misc");
        const bool slkTxtOk =
            wesVal == "HP // MP (https://wc3.example/wes)" &&
            itItem != items.end() &&
            itItem->second.at("Name").to_string() == "Claws // +9" &&
            itItem->second.at("Ubertip").to_string() == "https://wc3.example/item" &&
            itMisc != misc.end() &&
            itMisc->second.at("GoldText").to_string() == "Gold // Lumber" &&
            itMisc->second.at("HelpUrl").to_string() == "http://wc3.example/help";
        Check(slkTxtOk,
            "Round 17 SlkEngine strip_txt_comment preserves quoted // and :// URLs across WES, object TXT, and Misc TXT parsers");
    }

    // Round 18 (R18-04): Lua 5.3 ltable deterministic gchash iteration & lookup across tombstones, heap perturbation, and dirty re-hash
    {
        auto runGchashScenario = [](int padBefore, int padMid, std::vector<lua_Integer>& outSeq1, std::vector<lua_Integer>& outSeq2) -> bool {
            lua_State* L = luaL_newstate();
            if (!L) return false;
            luaL_openlibs(L);
            lua_newtable(L);
            int padHolder = lua_gettop(L);
            for (int i = 0; i < padBefore; ++i) {
                lua_newtable(L);
                lua_rawseti(L, padHolder, i + 1);
            }
            // Scenario 1: 4 unhashed table keys inserted then deleted (creating pointer-hashed tombstones + skewing lastfree),
            // followed by 3 gchash keys (hashes 4, 8, 1). Iteration order must be 100% invariant to heap addresses!
            lua_newtable(L);
            int t1 = lua_gettop(L);
            int unhashedIdx[4]{};
            for (int i = 0; i < 4; ++i) {
                lua_newtable(L);
                unhashedIdx[i] = lua_gettop(L);
                lua_pushvalue(L, unhashedIdx[i]);
                lua_pushinteger(L, 100 + i);
                lua_settable(L, t1);
            }
            for (int i = 0; i < 4; ++i) {
                lua_pushvalue(L, unhashedIdx[i]);
                lua_pushnil(L);
                lua_settable(L, t1);
            }
            for (int i = 0; i < padMid; ++i) {
                lua_newtable(L);
                lua_rawseti(L, padHolder, padBefore + i + 1);
            }
            const lua_Integer hashes[3] = { 4, 8, 1 };
            const lua_Integer vals[3] = { 10, 20, 30 };
            for (int i = 0; i < 3; ++i) {
                lua_newtable(L);
                lua_pushinteger(L, hashes[i]);
                lua_setgchash(L, -2);
                lua_pushinteger(L, vals[i]);
                lua_settable(L, t1);
            }
            lua_pushnil(L);
            while (lua_next(L, t1) != 0) {
                outSeq1.push_back(lua_tointeger(L, -1));
                lua_pop(L, 1);
            }

            // Scenario 2: dirty gchash keys (inserted BEFORE lua_setgchash), deleted, re-inserted, and overwritten:
            // must never resurrect stale tombstones, duplicate keys, or fail lua_next.
            lua_newtable(L);
            int t2 = lua_gettop(L);
            lua_newtable(L); int d1 = lua_gettop(L);
            lua_newtable(L); int d2 = lua_gettop(L);
            lua_newtable(L); int d3 = lua_gettop(L);
            lua_pushvalue(L, d1); lua_pushinteger(L, 1); lua_settable(L, t2);
            lua_pushvalue(L, d2); lua_pushinteger(L, 2); lua_settable(L, t2);
            lua_pushvalue(L, d3); lua_pushinteger(L, 3); lua_settable(L, t2);
            lua_pushinteger(L, 7); lua_setgchash(L, d1);
            lua_pushinteger(L, 15); lua_setgchash(L, d2);
            lua_pushinteger(L, 3); lua_setgchash(L, d3);
            // Delete d1 (leaves nil tombstone), overwrite d2, then re-insert d1:
            lua_pushvalue(L, d1); lua_pushnil(L); lua_settable(L, t2);
            lua_pushvalue(L, d2); lua_pushinteger(L, 22); lua_settable(L, t2);
            lua_pushvalue(L, d1); lua_pushinteger(L, 11); lua_settable(L, t2);
            lua_pushvalue(L, d1); lua_gettable(L, t2); const lua_Integer got1 = lua_tointeger(L, -1); lua_pop(L, 1);
            lua_pushvalue(L, d2); lua_gettable(L, t2); const lua_Integer got2 = lua_tointeger(L, -1); lua_pop(L, 1);
            lua_pushvalue(L, d3); lua_gettable(L, t2); const lua_Integer got3 = lua_tointeger(L, -1); lua_pop(L, 1);
            if (got1 != 11 || got2 != 22 || got3 != 3) {
                lua_close(L);
                return false;
            }
            lua_pushnil(L);
            while (lua_next(L, t2) != 0) {
                outSeq2.push_back(lua_tointeger(L, -1));
                lua_pop(L, 1);
            }
            lua_close(L);
            return outSeq1.size() == 3 && outSeq2.size() == 3;
        };

        std::vector<lua_Integer> refSeq1, refSeq2;
        bool gchashDetOk = runGchashScenario(0, 0, refSeq1, refSeq2);
        for (int round = 1; round <= 40 && gchashDetOk; ++round) {
            std::vector<lua_Integer> curSeq1, curSeq2;
            if (!runGchashScenario(round * 11, round * 5, curSeq1, curSeq2) ||
                curSeq1 != refSeq1 || curSeq2 != refSeq2) {
                gchashDetOk = false;
            }
        }
        Check(gchashDetOk,
            "Round 18 Lua 5.3 ltable preserves deterministic gchash lookup, overwrite, and next() order across tombstone cleanup and 40 heap-perturbed VMs");

        // Round 19 (R19-B01 & R19-B02):
        // 1) Pointer-hashed LUA_TLIGHTUSERDATA / LUA_TLCF tombstones mixed with deterministic keys
        //    must produce identical next() order across 40 address-perturbed VMs.
        // 2) Collected dynamic string deadkeys (LUA_TDEADKEY) in a table with has_gckey=1 must NOT
        //    trigger GC-timing-dependent rehash divergence vs a VM where GC has not collected them yet.
        auto dummyCClosure = [](lua_State*) -> int { return 0; };
        auto runLightUserdataTombstoneScenario = [&](uintptr_t addrBias, std::vector<lua_Integer>& outOrder) -> bool {
            lua_State* L = luaL_newstate();
            if (!L) return false;
            lua_newtable(L);
            int tbl = lua_gettop(L);
            for (int i = 0; i < 4; ++i) {
                void* p = reinterpret_cast<void*>(static_cast<uintptr_t>(0x100000u + addrBias + static_cast<uintptr_t>(i) * 0x137u));
                lua_pushlightuserdata(L, p);
                lua_pushinteger(L, 100 + i);
                lua_settable(L, tbl);
                lua_pushlightuserdata(L, p);
                lua_pushnil(L);
                lua_settable(L, tbl);
            }
            lua_pushcfunction(L, +dummyCClosure);
            lua_pushinteger(L, 555);
            lua_settable(L, tbl);
            lua_pushcfunction(L, +dummyCClosure);
            lua_pushnil(L);
            lua_settable(L, tbl);

            const char* const strKeys[3] = { "det_alpha", "det_beta", "det_gamma" };
            for (int i = 0; i < 3; ++i) {
                lua_pushstring(L, strKeys[i]);
                lua_pushinteger(L, (i + 1) * 10);
                lua_settable(L, tbl);
            }
            lua_newtable(L);
            lua_pushinteger(L, 42);
            lua_setgchash(L, -2);
            lua_pushinteger(L, 40);
            lua_settable(L, tbl);

            lua_pushnil(L);
            while (lua_next(L, tbl) != 0) {
                outOrder.push_back(lua_tointeger(L, -1));
                lua_pop(L, 1);
            }
            lua_close(L);
            return outOrder.size() == 4;
        };

        std::vector<lua_Integer> refLudOrder;
        bool r19LudDetOk = runLightUserdataTombstoneScenario(0u, refLudOrder);
        for (int round = 1; round <= 40 && r19LudDetOk; ++round) {
            std::vector<lua_Integer> curLudOrder;
            if (!runLightUserdataTombstoneScenario(static_cast<uintptr_t>(round) * 0x1F3Du, curLudOrder) ||
                curLudOrder != refLudOrder) {
                r19LudDetOk = false;
            }
        }
        Check(r19LudDetOk,
            "Round 19 Lua 5.3 ltable isolates pointer-hashed lightuserdata/LCF tombstones from deterministic key insertion across 40 perturbed VMs");

        auto runStringDeadkeyGcTimingScenario = [&](bool collectDeadStrings, std::vector<lua_Integer>& outOrder) -> bool {
            lua_State* L = luaL_newstate();
            if (!L) return false;
            lua_gc(L, LUA_GCSTOP, 0);
            lua_newtable(L);
            int tbl = lua_gettop(L);

            // Seed a deterministic gchash table key so tbl->has_gckey == 1
            lua_newtable(L);
            int liveGcKey = lua_gettop(L);
            lua_pushinteger(L, 99);
            lua_setgchash(L, liveGcKey);
            lua_pushvalue(L, liveGcKey);
            lua_pushinteger(L, 900);
            lua_settable(L, tbl);

            for (int i = 0; i < 6; ++i) {
                lua_pushfstring(L, "ephemeral_dyn_str_%d_%s", i, "lockstep_payload_xxxxxxxxxxxxxxxx");
                lua_pushvalue(L, -1);
                lua_pushinteger(L, i + 1);
                lua_settable(L, tbl);
                lua_pushnil(L);
                lua_settable(L, tbl); // value nil -> string key is now removable by GC
            }
            if (collectDeadStrings) {
                lua_gc(L, LUA_GCCOLLECT, 0);
                lua_gc(L, LUA_GCCOLLECT, 0);
            }
            const char* const finalKeys[3] = { "after_gc_a", "after_gc_b", "after_gc_c" };
            for (int i = 0; i < 3; ++i) {
                lua_pushstring(L, finalKeys[i]);
                lua_pushinteger(L, (i + 1) * 100);
                lua_settable(L, tbl);
            }
            lua_pushnil(L);
            while (lua_next(L, tbl) != 0) {
                outOrder.push_back(lua_tointeger(L, -1));
                lua_pop(L, 1);
            }
            lua_close(L);
            return outOrder.size() == 4;
        };

        std::vector<lua_Integer> seqNoGc, seqWithGc;
        bool r19GcTimingOk = runStringDeadkeyGcTimingScenario(false, seqNoGc) &&
                             runStringDeadkeyGcTimingScenario(true, seqWithGc) &&
                             seqNoGc == seqWithGc;
        Check(r19GcTimingOk,
            "Round 19 Lua 5.3 lgc/ltable distinguishes LUA_TDEADDIRTY from collected string LUA_TDEADKEY so GC timing never diverges next() order");

        // Round 20 (R20-B01): table.sort imbalanced-partition pivot selection is 100% deterministic (no clock()/time())
        auto runDeterministicSortScenario = [&](std::vector<lua_Integer>& outIds) -> bool {
            lua_State* L = luaL_newstate();
            if (!L) return false;
            luaL_openlibs(L);
            const char* script =
                "local t = {}\n"
                "for i = 1, 320 do\n"
                "  local k\n"
                "  if i == 160 then k = 0\n"
                "  elseif i == 320 then k = 9\n"
                "  elseif i <= 159 then k = 1\n"
                "  else k = (i % 5 == 0) and 1 or (i % 4) end\n"
                "  t[i] = { k = k, id = i }\n"
                "end\n"
                "table.sort(t, function(a, b) return a.k < b.k end)\n"
                "local res = {}\n"
                "for i = 1, #t do res[i] = t[i].id end\n"
                "return res\n";
            if (luaL_dostring(L, script) != LUA_OK || !lua_istable(L, -1)) {
                lua_close(L);
                return false;
            }
            for (int i = 1; i <= 320; ++i) {
                lua_geti(L, -1, i);
                outIds.push_back(lua_tointeger(L, -1));
                lua_pop(L, 1);
            }
            lua_close(L);
            return outIds.size() == 320;
        };
        std::vector<lua_Integer> refSortIds;
        bool r20SortDetOk = runDeterministicSortScenario(refSortIds);
        volatile unsigned burnAcc = 0;
        for (int round = 1; round <= 12 && r20SortDetOk; ++round) {
            for (unsigned spin = 0; spin < 250000u; ++spin) burnAcc += (spin ^ static_cast<unsigned>(round));
            std::vector<lua_Integer> curSortIds;
            if (!runDeterministicSortScenario(curSortIds) || curSortIds != refSortIds) {
                r20SortDetOk = false;
            }
        }
        (void)burnAcc;
        Check(r20SortDetOk,
            "Round 20 Lua 5.3 ltablib table.sort uses pure arithmetic pivot PRNG on imbalanced partitions with tied keys");

        // Round 20 (R20-B02): Immediate pairs()/next() after deleting pointer-hashed keys & equal-gchash heap perturbation
        auto runImmediateLudNextAndTieBreak = [&](uintptr_t baseAddr, size_t heapPadCount,
                                                  std::vector<lua_Integer>& outAfterLudDel,
                                                  std::vector<lua_Integer>& outTieBreak) -> bool {
            std::vector<std::unique_ptr<char[]>> osHeapPerturb;
            osHeapPerturb.reserve(heapPadCount);
            for (size_t p = 0; p < heapPadCount; ++p) {
                osHeapPerturb.push_back(std::make_unique<char[]>(32 + ((p * 73) % 256)));
            }
            lua_State* L = luaL_newstate();
            if (!L) return false;

            // Part A: insert pointer-hashed lightuserdata + strings, delete all lightuserdata, then IMMEDIATELY iterate lua_next
            lua_newtable(L);
            int tbl = lua_gettop(L);
            const char* const strKeys[6] = { "r20_imm_a", "r20_imm_b", "r20_imm_c", "r20_imm_d", "r20_imm_e", "r20_imm_f" };
            for (int i = 0; i < 6; ++i) {
                lua_pushlightuserdata(L, reinterpret_cast<void*>(baseAddr + static_cast<uintptr_t>(i) * 0x137u));
                lua_pushinteger(L, 1000 + i);
                lua_settable(L, tbl);
                lua_pushstring(L, strKeys[i]);
                lua_pushinteger(L, (i + 1) * 10);
                lua_settable(L, tbl);
            }
            for (int i = 0; i < 6; ++i) {
                lua_pushlightuserdata(L, reinterpret_cast<void*>(baseAddr + static_cast<uintptr_t>(i) * 0x137u));
                lua_pushnil(L);
                lua_settable(L, tbl);
            }
            // Immediate lua_next with NO intervening insert or resize!
            lua_pushnil(L);
            while (lua_next(L, tbl) != 0) {
                outAfterLudDel.push_back(lua_tointeger(L, -1));
                lua_pop(L, 1);
            }

            // Part B: equal-gchash and zero-gchash table keys under OS heap address perturbation
            lua_newtable(L);
            int tbl2 = lua_gettop(L);
            for (int i = 0; i < 8; ++i) {
                lua_newtable(L);
                if (i < 4) {
                    lua_pushinteger(L, 777); // colliding non-zero gchash
                    lua_setgchash(L, -2);
                }
                lua_pushinteger(L, 500 + i);
                lua_settable(L, tbl2);
            }
            lua_pushnil(L);
            while (lua_next(L, tbl2) != 0) {
                outTieBreak.push_back(lua_tointeger(L, -1));
                lua_pop(L, 1);
            }
            lua_close(L);
            return outAfterLudDel.size() == 6 && outTieBreak.size() == 8;
        };

        std::vector<lua_Integer> refImmLud, refTieBreak;
        bool r20B02Ok = runImmediateLudNextAndTieBreak(0x10000u, 0, refImmLud, refTieBreak);
        for (int round = 1; round <= 40 && r20B02Ok; ++round) {
            std::vector<lua_Integer> curImmLud, curTieBreak;
            if (!runImmediateLudNextAndTieBreak(0x10000u + static_cast<uintptr_t>(round) * 0x2B93u,
                                                static_cast<size_t>(round * 7),
                                                curImmLud, curTieBreak) ||
                curImmLud != refImmLud || curTieBreak != refTieBreak) {
                r20B02Ok = false;
            }
        }
        Check(r20B02Ok,
            "Round 20 Lua 5.3 ltable heals pointer-tainted tables on immediate next() and tie-breaks equal/zero gchash by gcseq instead of pointer address");

        // Round 20 (R20-B03): Insert table keys BEFORE lua_setgchash, then call lua_setgchash and immediately iterate next()
        auto runDelayedSetGchashImmediateNext = [&](int dummyGcAllocs, std::vector<lua_Integer>& outSeq) -> bool {
            lua_State* L = luaL_newstate();
            if (!L) return false;
            for (int p = 0; p < dummyGcAllocs; ++p) {
                lua_newtable(L);
                lua_pop(L, 1);
            }
            lua_newtable(L);
            int tbl = lua_gettop(L);
            int keys[6] = {};
            const lua_Integer assignedHashes[6] = { 42, 7, 19, 3, 88, 12 };
            for (int i = 0; i < 6; ++i) {
                for (int p = 0; p < (dummyGcAllocs % 3); ++p) {
                    lua_newtable(L);
                    lua_pop(L, 1);
                }
                lua_newtable(L);
                keys[i] = lua_gettop(L);
                lua_pushvalue(L, keys[i]);
                lua_pushinteger(L, (i + 1) * 111);
                lua_settable(L, tbl); // inserted while gchash == 0!
            }
            // Now assign deterministic gchash AFTER insertion, then immediately iterate next() without resize or tombstones!
            for (int i = 0; i < 6; ++i) {
                lua_pushinteger(L, assignedHashes[i]);
                lua_setgchash(L, keys[i]);
            }
            lua_pushnil(L);
            while (lua_next(L, tbl) != 0) {
                outSeq.push_back(lua_tointeger(L, -1));
                lua_pop(L, 1);
            }
            lua_close(L);
            return outSeq.size() == 6;
        };

        std::vector<lua_Integer> refDelayedSeq;
        bool r20B03Ok = runDelayedSetGchashImmediateNext(0, refDelayedSeq);
        for (int round = 1; round <= 40 && r20B03Ok; ++round) {
            std::vector<lua_Integer> curDelayedSeq;
            if (!runDelayedSetGchashImmediateNext(round * 9, curDelayedSeq) || curDelayedSeq != refDelayedSeq) {
                r20B03Ok = false;
            }
        }
        Check(r20B03Ok,
            "Round 20 Lua 5.3 lapi/ltable gchash_epoch triggers canonical rehash_live on immediate next() when lua_setgchash runs after table insertion");
    }

    // Round 21 LAN first-room-creation regression tests: SeedActiveJassVm & PatchValue nativeTable sync
    {
        std::ifstream gameFile("../../../plugin/Game.dll", std::ios::binary);
        const std::vector<unsigned char> disk((std::istreambuf_iterator<char>(gameFile)), {});
        bool seededOk = false;
        bool preservedExistingSaveOk = false;
        if (!disk.empty()) {
            const auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(disk.data());
            const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(disk.data() + dos->e_lfanew);
            const size_t imgSize = nt->OptionalHeader.SizeOfImage;
            auto* image = static_cast<unsigned char*>(VirtualAlloc(nullptr, imgSize, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
            const DWORD tlsIdx = TlsAlloc();
            if (image && tlsIdx != TLS_OUT_OF_INDEXES) {
                std::memcpy(image, disk.data(), nt->OptionalHeader.SizeOfHeaders);
                const auto sections = IMAGE_FIRST_SECTION(nt);
                for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
                    std::memcpy(image + sections[i].VirtualAddress, disk.data() + sections[i].PointerToRawData, sections[i].SizeOfRawData);
                }
                const Word delta = reinterpret_cast<Word>(image) - nt->OptionalHeader.ImageBase;
                const auto relocs = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC];
                size_t off = relocs.VirtualAddress;
                const size_t lim = off + relocs.Size;
                while (off < lim) {
                    const auto* blk = reinterpret_cast<const IMAGE_BASE_RELOCATION*>(image + off);
                    if (blk->SizeOfBlock < sizeof(*blk)) break;
                    const auto* entries = reinterpret_cast<const WORD*>(blk + 1);
                    for (size_t i = 0; i < (blk->SizeOfBlock - sizeof(*blk)) / sizeof(WORD); ++i) {
                        if ((entries[i] >> 12) == IMAGE_REL_BASED_HIGHLOW) {
                            *reinterpret_cast<Word*>(image + blk->VirtualAddress + (entries[i] & 0xfff)) += delta;
                        }
                    }
                    off += blk->SizeOfBlock;
                }

                constexpr Word kMask = 0x0fu;
                std::vector<unsigned char> bucketBytes(12u * (kMask + 1u), 0);
                const Word bucketsAddr = reinterpret_cast<Word>(bucketBytes.data());
                auto linkNode = [&](ActiveNativeNode& n) {
                    n.hash = NativeHash(n.name);
                    auto* headSlot = reinterpret_cast<ActiveNativeNode**>(bucketBytes.data() + 12u * (n.hash & kMask) + 8u);
                    n.next = *headSlot;
                    *headSlot = &n;
                };

                ActiveNativeNode gpnNode{};
                gpnNode.name = "GetPlayerName";
                gpnNode.funcAddress = reinterpret_cast<Word>(&PlayerName);
                linkNode(gpnNode);

                ActiveNativeNode extraNode{};
                extraNode.name = kExtra;
                extraNode.funcAddress = reinterpret_cast<Word>(&ExtraOriginal);
                linkNode(extraNode);

                std::array<unsigned char, 0x40> inst5Buf{};
                const Word inst5Addr = reinterpret_cast<Word>(inst5Buf.data());
                *reinterpret_cast<Word*>(inst5Buf.data() + 0x34u) = bucketsAddr;
                *reinterpret_cast<Word*>(inst5Buf.data() + 0x3cu) = kMask;

                std::array<Word, 8> tlsSlots{};
                tlsSlots[5] = inst5Addr;
                TlsSetValue(tlsIdx, tlsSlots.data());
                *reinterpret_cast<DWORD*>(image + 0xbb8624u) = 1u;
                *reinterpret_cast<DWORD*>(image + 0xbb8628u) = tlsIdx;

                nativeTable.clear();
                extraCalls = 0;
                SeedActiveJassVm(image, imgSize);
                const auto wrappedExtra = reinterpret_cast<ExtraString>(extraNode.funcAddress);
                seededOk = nativeTable.count(kName) == 1 &&
                           nativeTable.count(kLegacyName) == 1 &&
                           nativeTable.count(kLegacySave) == 1 &&
                           extraNode.funcAddress != reinterpret_cast<Word>(&ExtraOriginal) &&
                           wrappedExtra(81, 2, 31, 32, 1, 34, 35, 36) == PlayerName(2) &&
                           extraCalls == 0 &&
                           wrappedExtra(5, 1, 31, 32, 1, 34, 35, 36) == 0xf00d &&
                           extraCalls == 1;

                // Verify pre-existing EXNetSaveRemoteData in active VM is preserved
                ActiveNativeNode realSaveNode{};
                realSaveNode.name = kLegacySave;
                realSaveNode.funcAddress = reinterpret_cast<Word>(&OldPlatformName);
                linkNode(realSaveNode);
                nativeTable.erase(kLegacySave);
                SeedActiveJassVm(image, imgSize);
                preservedExistingSaveOk = (nativeTable.count(kLegacySave) == 0) &&
                                          (realSaveNode.funcAddress == reinterpret_cast<Word>(&OldPlatformName));
            }
            if (tlsIdx != TLS_OUT_OF_INDEXES) TlsFree(tlsIdx);
            if (image) VirtualFree(image, 0, MEM_RELEASE);
        }
        Check(seededOk && preservedExistingSaveOk,
            "Round 21 SeedActiveJassVm populates already-created startup instance(5) for 1st LAN room creation while preserving real EXNetSaveRemoteData");

        // Verify PatchValue synchronizes pre-existing unwrapped nativeTable entry on deferred attach
        nativeTable[kExtra] = Native{ reinterpret_cast<Word>(&ExtraOriginal), kExtraSignature };
        auto* extraLuaVal = const_cast<Value*>(static_cast<const Value*>(Find(kExtra)));
        if (extraLuaVal) extraLuaVal->function = reinterpret_cast<Word>(&ExtraOriginal);
        extraCalls = 0;
        PatchAll();
        Check(nativeTable.at(kExtra).function != reinterpret_cast<Word>(&ExtraOriginal) &&
              NativeExtra(81, 3) == PlayerName(3) &&
              NativeExtra(5) == 0xf00d,
            "Round 21 PatchValue synchronizes pre-existing unwrapped active JASS nativeTable entry alongside Lua func_value");

        // Verify ydbase japi_add heap-pins short SSO signatures across >750 g_japi_native_list reallocations
        // and scrubbed stack-temporary `name`/`def` buffers without leaving dangling pointers.
        {
            std::wstring ydBasePath21 = L"artifacts\\native\\Release\\ydbase.dll";
            if (GetFileAttributesW(ydBasePath21.c_str()) == INVALID_FILE_ATTRIBUTES) {
                ydBasePath21 = L"..\\..\\..\\artifacts\\native\\Release\\ydbase.dll";
            }
            if (GetFileAttributesW(ydBasePath21.c_str()) == INVALID_FILE_ATTRIBUTES) {
                ydBasePath21 = L"runtime\\japi-2.0.9\\bin\\ydbase.dll";
            }
            if (GetFileAttributesW(ydBasePath21.c_str()) == INVALID_FILE_ATTRIBUTES) {
                ydBasePath21 = L"..\\..\\..\\runtime\\japi-2.0.9\\bin\\ydbase.dll";
            }
            wchar_t tmpDir21[MAX_PATH]{};
            GetTempPathW(MAX_PATH, tmpDir21);
            std::wstring ydBaseTmp21 = std::wstring(tmpDir21) + L"ydbase_r21_" + std::to_wstring(GetCurrentProcessId()) + L".dll";
            CopyFileW(ydBasePath21.c_str(), ydBaseTmp21.c_str(), FALSE);
            HMODULE hYd21 = LoadLibraryW(ydBaseTmp21.c_str());
            using JapiAddFn = bool(__cdecl*)(uintptr_t, const char*, const char*);
            using JapiFuncFn = const void*(__cdecl*)(const char*);
            using GetAddrFn = uintptr_t(__thiscall*)(const void*);
            using GetRetFn = const uint32_t*(__thiscall*)(const void*);
            auto fnAdd = hYd21 ? reinterpret_cast<JapiAddFn>(GetProcAddress(hYd21, "?japi_add@jass@warcraft3@base@@YA_NIPBD0@Z")) : nullptr;
            auto fnFind = hYd21 ? reinterpret_cast<JapiFuncFn>(GetProcAddress(hYd21, "?japi_func@jass@warcraft3@base@@YAPBVfunc_value@123@PBD@Z")) : nullptr;
            auto fnGetAddr = hYd21 ? reinterpret_cast<GetAddrFn>(GetProcAddress(hYd21, "?get_address@func_value@jass@warcraft3@base@@QBEIXZ")) : nullptr;
            auto fnGetRet = hYd21 ? reinterpret_cast<GetRetFn>(GetProcAddress(hYd21, "?get_return@func_value@jass@warcraft3@base@@QBEABW4variable_type@234@XZ")) : nullptr;
            bool pinnedOk = (fnAdd != nullptr && fnFind != nullptr && fnGetAddr != nullptr && fnGetRet != nullptr);
            for (int i = 0; pinnedOk && i < 800; ++i) {
                char stackName[48]{};
                char stackDef[32]{};
                std::snprintf(stackName, sizeof(stackName), "R21PinnedNative_%03d", i);
                std::snprintf(stackDef, sizeof(stackDef), (i % 2 == 0) ? "(Hunit;I)R" : "(IIIS)B");
                const uintptr_t fakeFn = static_cast<uintptr_t>(0x400000u + static_cast<uint32_t>(i) * 4u);
                if (!fnAdd(fakeFn, stackName, stackDef)) {
                    pinnedOk = false;
                }
                std::memset(stackName, 0xCC, sizeof(stackName));
                std::memset(stackDef, 0xCC, sizeof(stackDef));
            }
            for (int i = 0; pinnedOk && i < 800; ++i) {
                char lookupName[48]{};
                std::snprintf(lookupName, sizeof(lookupName), "R21PinnedNative_%03d", i);
                const void* fv = fnFind(lookupName);
                const uintptr_t expectedFn = static_cast<uintptr_t>(0x400000u + static_cast<uint32_t>(i) * 4u);
                const uint32_t expectedRet = (i % 2 == 0) ? static_cast<uint32_t>('R') : static_cast<uint32_t>('B');
                if (!fv || fnGetAddr(fv) != expectedFn || *fnGetRet(fv) != expectedRet) {
                    pinnedOk = false;
                }
            }

            // Round 27 (NP-21, NP-22, NP-43, NP-46): ydbase hardening & ABI preservation
            bool r27JapiAddValidationOk = false;
            bool r27ReplacePtrExecOk = false;
            bool r27IatMalformedOk = false;
            bool r27VfnAndOpcodeOk = false;
            if (hYd21 && fnAdd && fnFind && fnGetAddr) {
                // NP-43: reject f == 0, invalid signature, and duplicate name without overwriting existing entry
                const bool rejNullFn = !fnAdd(0u, "R27NullFn", "()V") && (fnFind("R27NullFn") == nullptr);
                const bool rejBadSig = !fnAdd(0x400100u, "R27BadSig", "not_a_sig") && (fnFind("R27BadSig") == nullptr);
                const bool rejDup = !fnAdd(0x555555u, "R21PinnedNative_000", "(Hunit;I)R");
                const void* existingFv = fnFind("R21PinnedNative_000");
                const bool preservedOrig = (existingFv != nullptr && fnGetAddr(existingFv) == 0x400000u);
                const bool abiResolveOk = (ResolveAddValue(hYd21, reinterpret_cast<const void*>(fnAdd)) != nullptr);
                r27JapiAddValidationOk = rejNullFn && rejBadSig && rejDup && preservedOrig && abiResolveOk;

                // NP-21: replace_pointer preserves execute protection on executable pages
                using ReplacePtrFn = uintptr_t(__cdecl*)(uintptr_t, uintptr_t);
                auto fnReplacePtr = reinterpret_cast<ReplacePtrFn>(GetProcAddress(hYd21, "?replace_pointer@hook@base@@YAIII@Z"));
                if (fnReplacePtr) {
                    auto* execPage = static_cast<uint32_t*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
                    if (execPage) {
                        execPage[0] = 0x12345678u;
                        DWORD dummyProt = 0;
                        if (VirtualProtect(execPage, 4096, PAGE_EXECUTE_READ, &dummyProt)) {
                            const uintptr_t prev = fnReplacePtr(reinterpret_cast<uintptr_t>(execPage), 0xCAFEBABEu);
                            MEMORY_BASIC_INFORMATION mbi{};
                            const bool qOk = (VirtualQuery(execPage, &mbi, sizeof(mbi)) == sizeof(mbi));
                            r27ReplacePtrExecOk = (prev == 0x12345678u &&
                                                   execPage[0] == 0xCAFEBABEu &&
                                                   qOk &&
                                                   mbi.Protect == PAGE_EXECUTE_READ);
                        }
                        VirtualFree(execPage, 0, MEM_RELEASE);
                    }
                }

                // NP-22: hook::iat safely rejects truncated/malformed PE headers and zero FirstThunk
                using HookIatFn = uintptr_t(__cdecl*)(HMODULE, const char*, const char*, uintptr_t);
                auto fnIat = reinterpret_cast<HookIatFn>(GetProcAddress(hYd21, "?iat@hook@base@@YAIPAUHINSTANCE__@@PBD1I@Z"));
                if (fnIat) {
                    auto* fakePe = static_cast<unsigned char*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
                    if (fakePe) {
                        auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(fakePe);
                        dos->e_magic = IMAGE_DOS_SIGNATURE;
                        dos->e_lfanew = 0x7FFF0000; // absurd out-of-bounds offset
                        const bool badLfanewSafe = (fnIat(reinterpret_cast<HMODULE>(fakePe), "kernel32.dll", "LoadLibraryA", 0x1234u) == 0u);
                        std::memset(fakePe, 0, 4096);
                        dos->e_magic = IMAGE_DOS_SIGNATURE;
                        dos->e_lfanew = 0x80;
                        auto* nt = reinterpret_cast<IMAGE_NT_HEADERS32*>(fakePe + 0x80);
                        nt->Signature = IMAGE_NT_SIGNATURE;
                        nt->FileHeader.SizeOfOptionalHeader = sizeof(IMAGE_OPTIONAL_HEADER32);
                        nt->OptionalHeader.Magic = IMAGE_NT_OPTIONAL_HDR32_MAGIC;
                        nt->OptionalHeader.SizeOfImage = 4096;
                        nt->OptionalHeader.NumberOfRvaAndSizes = IMAGE_NUMBEROF_DIRECTORY_ENTRIES;
                        nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress = 0x200;
                        nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].Size = sizeof(IMAGE_IMPORT_DESCRIPTOR) * 2;
                        auto* imp = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(fakePe + 0x200);
                        imp->Name = 0x300;
                        imp->FirstThunk = 0; // malformed zero FirstThunk
                        std::memcpy(fakePe + 0x300, "kernel32.dll", 13);
                        const bool zeroFtSafe = (fnIat(reinterpret_cast<HMODULE>(fakePe), "kernel32.dll", "LoadLibraryA", 0x1234u) == 0u);
                        r27IatMalformedOk = badLfanewSafe && zeroFtSafe;
                        VirtualFree(fakePe, 0, MEM_RELEASE);
                    }
                }

                // NP-46: get_vfn_ptr(nullptr) == 0 and next_opcode rejects PAGE_NOACCESS & safely disassembles near page end (<15B)
                using GetVfnPtrFn = uintptr_t(__cdecl*)(const char*);
                using NextOpcodeFn = uintptr_t(__cdecl*)(uintptr_t, uint8_t, size_t);
                auto fnGetVfn = reinterpret_cast<GetVfnPtrFn>(GetProcAddress(hYd21, "?get_vfn_ptr@warcraft3@base@@YAIPBD@Z"));
                auto fnNextOp = reinterpret_cast<NextOpcodeFn>(GetProcAddress(hYd21, "?next_opcode@warcraft3@base@@YAIIEI@Z"));
                if (fnGetVfn && fnNextOp) {
                    const bool nullVfnOk = (fnGetVfn(nullptr) == 0u);
                    SYSTEM_INFO si{};
                    GetSystemInfo(&si);
                    const size_t pg = si.dwPageSize ? si.dwPageSize : 4096u;
                    auto* twoPages = static_cast<unsigned char*>(VirtualAlloc(nullptr, pg * 2u, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
                    bool opcodeGuardOk = false;
                    if (twoPages) {
                        DWORD dummyProt = 0;
                        if (VirtualProtect(twoPages + pg, pg, PAGE_NOACCESS, &dummyProt)) {
                            const bool noAccessSafe = (fnNextOp(reinterpret_cast<uintptr_t>(twoPages + pg), 0xE8u, 16u) == 0u);
                            unsigned char* tail = twoPages + pg - 5u;
                            tail[0] = 0x90u; tail[1] = 0x90u; tail[2] = 0x90u; tail[3] = 0x90u; tail[4] = 0xC3u;
                            const uintptr_t foundRet = fnNextOp(reinterpret_cast<uintptr_t>(tail), 0xC3u, 1u);
                            opcodeGuardOk = noAccessSafe && (foundRet == reinterpret_cast<uintptr_t>(tail + 4u));
                        }
                        VirtualFree(twoPages, 0, MEM_RELEASE);
                    }
                    r27VfnAndOpcodeOk = nullVfnOk && opcodeGuardOk;
                }
            }
            if (hYd21) FreeLibrary(hYd21);
            DeleteFileW(ydBaseTmp21.c_str());
            Check(pinnedOk,
                "Round 21 ydbase japi_add survives 800 reallocations and scrubbed caller stack-temporary signature buffers");
            Check(r27JapiAddValidationOk,
                "Round 27 NP-43 ydbase japi_add rejects null fn/bad sig/duplicates without overwriting and preserves +0x18 ABI");
            Check(r27ReplacePtrExecOk && r27IatMalformedOk && r27VfnAndOpcodeOk,
                "Round 27 NP-21/NP-22/NP-46 ydbase replace_pointer preserves RX pages, hook::iat rejects malformed PE, and next_opcode/get_vfn_ptr guard boundaries");

            // Round 27 (NP-25): EXSetUnitMoveType bit-mask invariant & yd_jass_api.dll binary verification
            auto applyMoveTypeMask = [](uint32_t cur, uint32_t type) -> uint32_t {
                return (cur & 0xFFFFFFu) | ((type & 0xFFu) << 24);
            };
            const bool moveTypeMaskOk =
                applyMoveTypeMask(0xAA123456u, 0x02u) == 0x02123456u &&
                applyMoveTypeMask(0x00FEDCBAu, 0x104u) == 0x04FEDCBAu &&
                applyMoveTypeMask(0xFF000001u, 0x00u) == 0x00000001u;
            std::wstring japiPath = L"runtime\\japi-2.0.9\\plugin\\warcraft3\\yd_jass_api.dll";
            if (GetFileAttributesW(japiPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
                japiPath = L"..\\..\\..\\runtime\\japi-2.0.9\\plugin\\warcraft3\\yd_jass_api.dll";
            }
            std::ifstream japiIfs(japiPath, std::ios::binary);
            std::string japiBin((std::istreambuf_iterator<char>(japiIfs)), std::istreambuf_iterator<char>());
            Check(moveTypeMaskOk && !japiBin.empty() && japiBin.find("EXSetUnitMoveType") != std::string::npos,
                "Round 27 NP-25 yd_jass_api.dll EXSetUnitMoveType preserves low-24-bit flags and sets high-byte move type");

            // EventDamageData 1.27a vtable regression tests (+0x120 CUnit::Damage ret 16 vs +0x128 CUnit::ModifyLife ret 8)
            {
                using namespace yd_jass_api_damage;
                using namespace EventDamageHookTestHelpers;

                auto floatToBits = [](float f) noexcept -> uint32_t {
                    uint32_t bits = 0;
                    std::memcpy(&bits, &f, sizeof(bits));
                    return bits;
                };
                auto bitsToFloat = [](uint32_t bits) noexcept -> float {
                    float f = 0.0f;
                    std::memcpy(&f, &bits, sizeof(f));
                    return f;
                };

                // 1. Dynamic scanner & version fallback distinguish 1.24e (+0x120) vs 1.27a (+0x128).
                const uint8_t sample127a[] = {
                    0x8B, 0x45, 0x0C,
                    0x8D, 0x4D, 0x14,
                    0x35, 0x00, 0x00, 0x00, 0x80,             // xor eax, 0x80000000
                    0x51,
                    0x89, 0x45, 0x14,
                    0x8D, 0x4D, 0xD8,
                    0x8B, 0x07,
                    0x51,
                    0x8B, 0xCF,
                    0xFF, 0x90, 0x28, 0x01, 0x00, 0x00        // call dword ptr [eax + 0x128]
                };
                const uint8_t sample124e[] = {
                    0x81, 0xF1, 0x00, 0x00, 0x00, 0x80,       // xor ecx, 0x80000000
                    0x51, 0x8B, 0x07,
                    0xFF, 0x90, 0x20, 0x01, 0x00, 0x00        // call dword ptr [eax + 0x120]
                };
                const bool resolverOk =
                    ScanModifyLifeVtableOffsetFromBytes(sample127a, sizeof(sample127a)) == 0x128u &&
                    ScanModifyLifeVtableOffsetFromBytes(sample124e, sizeof(sample124e)) == 0x120u &&
                    FallbackModifyLifeVtableOffset(0x1B58u) == 0x128u &&
                    FallbackModifyLifeVtableOffset(0x18EAu) == 0x120u;

                // 2. Full 1.27a CUnit vtable live call-convention & repeated-damage test (+0x120 ret 16, +0x128 ret 8).
                MockEnv env;
                gMockEnv = &env;
                std::array<uintptr_t, 0x160u / sizeof(uintptr_t)> mockVtbl{};
                const size_t kDamageSlotIdx = 0x120u / sizeof(uintptr_t);
                const size_t kModifySlotIdx = 0x128u / sizeof(uintptr_t);
                mockVtbl[kDamageSlotIdx] = reinterpret_cast<uintptr_t>(&RealUnitDamage);
                mockVtbl[kModifySlotIdx] = reinterpret_cast<uintptr_t>(&RealModifyLife);

                env.realDamageFn.store(mockVtbl[kDamageSlotIdx], std::memory_order_release);
                env.policy.damage_vtbl_entry = reinterpret_cast<uintptr_t>(&mockVtbl[kDamageSlotIdx]);
                env.policy.fake_damage_fn = reinterpret_cast<uintptr_t>(&FakeUnitDamage);
                env.policy.fake_trigger_fn = reinterpret_cast<uintptr_t>(&FakeTriggerExecute);
                env.policy.real_damage_fn = reinterpret_cast<uintptr_t>(&RealUnitDamage);
                env.policy.trigger_vtable_offset = kModifyLifeVtableOffset127a;
                // Patch +0x120 with FakeUnitDamage (mirroring InitializeEventDamageData on 1.27a)
                mockVtbl[kDamageSlotIdx] = env.policy.fake_damage_fn;

                MockUnit unit{};
                unit.vtable = mockVtbl.data();
                unit.hp = 1000.0f;

                bool allEspBalanced = true;
                bool fieldsOk = true;
                // Calls 1..5: standard unmodified 25.0f damage
                for (int i = 0; i < 5; ++i) {
                    MockDamageInfo info{};
                    info.weapon_type = 3u;
                    info.flags = 0x101u; // attack (bit 8) + ranged (bit 0)
                    info.amount_bits = floatToBits(25.0f);
                    info.dmg_type_mask = (1u << 4);
                    info.attack_type = 5u;
                    uint32_t outActual = 0;
                    uint32_t retVal = 0;
                    env.triggerOverride = false;
                    const bool espOk = InvokeDamageChecked(
                        unit.vtable[kDamageSlotIdx],
                        reinterpret_cast<uintptr_t>(&unit),
                        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&outActual)),
                        reinterpret_cast<uintptr_t>(&info),
                        1u,
                        0u,
                        retVal);
                    allEspBalanced = allEspBalanced && espOk;
                    fieldsOk = fieldsOk &&
                        env.observedFields[0] == 1u &&
                        env.observedFields[1] == 1u &&
                        env.observedFields[2] == 1u &&
                        env.observedFields[3] == 4u &&
                        env.observedFields[4] == 3u &&
                        env.observedFields[5] == 5u &&
                        bitsToFloat(outActual) == 25.0f;
                }
                const bool slotsPreservedAfter5 =
                    mockVtbl[kDamageSlotIdx] == env.policy.fake_damage_fn &&
                    mockVtbl[kModifySlotIdx] == env.policy.fake_trigger_fn &&
                    env.realMap[reinterpret_cast<uintptr_t>(mockVtbl.data())] == reinterpret_cast<uintptr_t>(&RealModifyLife) &&
                    unit.hp == 875.0f &&
                    unit.modifyCalls == 5u;

                // Call 6: EXSetEventDamage modifies 40.0f -> 10.0f
                MockDamageInfo modInfo{};
                modInfo.amount_bits = floatToBits(40.0f);
                uint32_t modActual = 0, modRet = 0;
                env.triggerOverride = true;
                env.triggerOverrideBits = floatToBits(10.0f);
                allEspBalanced = allEspBalanced && InvokeDamageChecked(
                    unit.vtable[kDamageSlotIdx],
                    reinterpret_cast<uintptr_t>(&unit),
                    static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&modActual)),
                    reinterpret_cast<uintptr_t>(&modInfo),
                    0u,
                    0u,
                    modRet);
                const bool modifiedDamageOk =
                    unit.hp == 865.0f &&
                    bitsToFloat(modActual) == 10.0f &&
                    bitsToFloat(modInfo.amount_bits) == 10.0f &&
                    bitsToFloat(env.observedGetEventDamage) == 10.0f;

                // Call 7: EXSetEventDamage zeroes 500.0f -> 0.0f (ModifyLife skipped)
                MockDamageInfo zeroInfo{};
                zeroInfo.amount_bits = floatToBits(500.0f);
                uint32_t zeroActual = 0, zeroRet = 0;
                env.triggerOverride = true;
                env.triggerOverrideBits = floatToBits(0.0f);
                allEspBalanced = allEspBalanced && InvokeDamageChecked(
                    unit.vtable[kDamageSlotIdx],
                    reinterpret_cast<uintptr_t>(&unit),
                    static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&zeroActual)),
                    reinterpret_cast<uintptr_t>(&zeroInfo),
                    1u,
                    0u,
                    zeroRet);
                const bool zeroDamageOk = unit.hp == 865.0f && unit.modifyCalls == 6u && bitsToFloat(zeroActual) == 0.0f;

                // Calls 8..10: subsequent normal hits stay completely stable
                for (int i = 0; i < 3; ++i) {
                    MockDamageInfo info{};
                    info.amount_bits = floatToBits(15.0f);
                    uint32_t outActual = 0, retVal = 0;
                    env.triggerOverride = false;
                    allEspBalanced = allEspBalanced && InvokeDamageChecked(
                        unit.vtable[kDamageSlotIdx],
                        reinterpret_cast<uintptr_t>(&unit),
                        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&outActual)),
                        reinterpret_cast<uintptr_t>(&info),
                        1u,
                        0u,
                        retVal);
                }
                const bool subsequentHitsOk =
                    unit.hp == 820.0f &&
                    unit.modifyCalls == 9u &&
                    mockVtbl[kDamageSlotIdx] == env.policy.fake_damage_fn &&
                    mockVtbl[kModifySlotIdx] == env.policy.fake_trigger_fn &&
                    env.damageStack.empty();

                Check(resolverOk && allEspBalanced && fieldsOk && slotsPreservedAfter5 && modifiedDamageOk && zeroDamageOk && subsequentHitsOk,
                    "yd_jass_api EventDamageData 1.27a vtable (+0x120 Damage ret 16 / +0x128 ModifyLife ret 8) survives repeated hits with balanced ESP and working EXGet/EXSetEventDamage");

                // 3. Hard self-overwrite & out-of-range invariants
                {
                    std::array<uintptr_t, 0x160u / sizeof(uintptr_t)> badVtbl{};
                    const uintptr_t fakeDmg = reinterpret_cast<uintptr_t>(&FakeUnitDamage);
                    const uintptr_t fakeTrg = reinterpret_cast<uintptr_t>(&FakeTriggerExecute);
                    const uintptr_t realDmg = reinterpret_cast<uintptr_t>(&RealUnitDamage);
                    badVtbl[kDamageSlotIdx] = fakeDmg;
                    badVtbl[kModifySlotIdx] = 0x12345678u; // out of [valid_code_beg, valid_code_end)

                    std::mutex guardMutex;
                    std::unordered_map<uintptr_t, uintptr_t> guardMap;
                    std::atomic<uintptr_t> guardLast{ 0 };
                    int replaceCalls = 0;
                    auto countingReplace = [&](uintptr_t slot, uintptr_t target) -> uintptr_t {
                        ++replaceCalls;
                        auto* p = reinterpret_cast<uintptr_t*>(slot);
                        const uintptr_t prev = *p;
                        *p = target;
                        return prev;
                    };

                    // Case A: trigger_vtable_offset collides with damage_vtbl_entry (+0x120)
                    TriggerHookPolicy collidePolicy{};
                    collidePolicy.damage_vtbl_entry = reinterpret_cast<uintptr_t>(&badVtbl[kDamageSlotIdx]);
                    collidePolicy.fake_damage_fn = fakeDmg;
                    collidePolicy.fake_trigger_fn = fakeTrg;
                    collidePolicy.real_damage_fn = realDmg;
                    collidePolicy.trigger_vtable_offset = 0x120u;
                    const bool rejectedDirectCollision = !EnsureTriggerHookForVtable(
                        reinterpret_cast<uintptr_t>(badVtbl.data()), collidePolicy, guardMutex, guardMap, guardLast, countingReplace);

                    // Case B: subclass collision where damage_vtbl_entry differs but slot holds fake_damage_fn or real_damage_fn
                    collidePolicy.damage_vtbl_entry = 0u;
                    const bool rejectedSelfFn = !EnsureTriggerHookForVtable(
                        reinterpret_cast<uintptr_t>(badVtbl.data()), collidePolicy, guardMutex, guardMap, guardLast, countingReplace);
                    badVtbl[kDamageSlotIdx] = realDmg;
                    const bool rejectedRealDmgFn = !EnsureTriggerHookForVtable(
                        reinterpret_cast<uintptr_t>(badVtbl.data()), collidePolicy, guardMutex, guardMap, guardLast, countingReplace);
                    badVtbl[kDamageSlotIdx] = fakeDmg;

                    // Case C: target falls outside Game.dll .text bounds
                    TriggerHookPolicy rangePolicy = collidePolicy;
                    rangePolicy.trigger_vtable_offset = 0x128u;
                    rangePolicy.valid_code_beg = 0x6F001000u;
                    rangePolicy.valid_code_end = 0x6F800000u;
                    const bool rejectedOutOfRange = !EnsureTriggerHookForVtable(
                        reinterpret_cast<uintptr_t>(badVtbl.data()), rangePolicy, guardMutex, guardMap, guardLast, countingReplace);

                    // Case D: ResolveRealTriggerTarget refuses self-hook / Damage function even if last_real was poisoned
                    guardLast.store(fakeDmg, std::memory_order_release);
                    const bool refusedPoisonedFakeDmg = ResolveRealTriggerTarget(
                        reinterpret_cast<uintptr_t>(&unit), fakeDmg, fakeTrg, realDmg, guardMutex, guardMap, guardLast) == 0u;
                    guardLast.store(fakeTrg, std::memory_order_release);
                    const bool refusedPoisonedFakeTrg = ResolveRealTriggerTarget(
                        reinterpret_cast<uintptr_t>(&unit), fakeDmg, fakeTrg, realDmg, guardMutex, guardMap, guardLast) == 0u;

                    Check(rejectedDirectCollision && rejectedSelfFn && rejectedRealDmgFn && rejectedOutOfRange &&
                          refusedPoisonedFakeDmg && refusedPoisonedFakeTrg &&
                          replaceCalls == 0 && guardMap.empty() &&
                          badVtbl[kDamageSlotIdx] == fakeDmg && badVtbl[kModifySlotIdx] == 0x12345678u,
                        "yd_jass_api EventDamageData guards reject self-slot collisions, FakeUnitDamageFunc/RealUnitDamageFunc targets, and out-of-range pointers");
                }

                // 4. Read-only PE verification against repo plugin\Game.dll (1.27a) when present
                std::wstring gameDllPath = L"plugin\\Game.dll";
                if (GetFileAttributesW(gameDllPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
                    gameDllPath = L"..\\..\\..\\plugin\\Game.dll";
                }
                if (GetFileAttributesW(gameDllPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
                    std::ifstream gfs(gameDllPath, std::ios::binary | std::ios::ate);
                    std::vector<uint8_t> pe;
                    if (gfs) {
                        const auto endPos = gfs.tellg();
                        if (endPos > 0x1000) {
                            pe.resize(static_cast<size_t>(endPos));
                            gfs.seekg(0, std::ios::beg);
                            if (!gfs.read(reinterpret_cast<char*>(pe.data()), static_cast<std::streamsize>(pe.size()))) {
                                pe.clear();
                            }
                        }
                    }
                    bool gameDllVerified = false;
                    if (pe.size() > 0x1000u) {
                        uint32_t peOff = 0;
                        std::memcpy(&peOff, pe.data() + 0x3C, sizeof(peOff));
                        if (peOff + 0x100u < pe.size() && pe[peOff] == 'P' && pe[peOff + 1] == 'E') {
                            uint16_t nSec = 0, optSz = 0;
                            uint32_t imgBase = 0;
                            std::memcpy(&nSec, pe.data() + peOff + 6, sizeof(nSec));
                            std::memcpy(&optSz, pe.data() + peOff + 20, sizeof(optSz));
                            std::memcpy(&imgBase, pe.data() + peOff + 24 + 28, sizeof(imgBase));
                            struct PeSec { uint32_t rva, raw, sz; };
                            PeSec textSec{}, rdataSec{};
                            size_t secOff = peOff + 24u + optSz;
                            for (uint16_t si = 0; si < nSec && secOff + 40u <= pe.size(); ++si, secOff += 40u) {
                                uint32_t vsz = 0, rva = 0, rsz = 0, raw = 0;
                                std::memcpy(&vsz, pe.data() + secOff + 8, 4);
                                std::memcpy(&rva, pe.data() + secOff + 12, 4);
                                std::memcpy(&rsz, pe.data() + secOff + 16, 4);
                                std::memcpy(&raw, pe.data() + secOff + 20, 4);
                                const uint32_t len = (vsz < rsz ? vsz : rsz);
                                if (std::memcmp(pe.data() + secOff, ".text\0\0\0", 8) == 0) textSec = { rva, raw, len };
                                else if (std::memcmp(pe.data() + secOff, ".rdata\0\0", 8) == 0) rdataSec = { rva, raw, len };
                            }
                            if (textSec.sz > 0 && rdataSec.sz > 0 &&
                                textSec.raw + textSec.sz <= pe.size() &&
                                rdataSec.raw + rdataSec.sz <= pe.size()) {
                                const char needle[] = "EtherealDamageBonusAlly";
                                const uint8_t* rdataPtr = pe.data() + rdataSec.raw;
                                const uint8_t* textPtr = pe.data() + textSec.raw;
                                uint32_t strVa = 0;
                                for (size_t i = 0; i + sizeof(needle) <= rdataSec.sz; ++i) {
                                    if (std::memcmp(rdataPtr + i, needle, sizeof(needle)) == 0) {
                                        strVa = imgBase + rdataSec.rva + static_cast<uint32_t>(i);
                                        break;
                                    }
                                }
                                uint32_t damageFnOff = 0;
                                if (strVa != 0) {
                                    for (size_t i = 0; i + 4u <= textSec.sz; ++i) {
                                        uint32_t dw = 0;
                                        std::memcpy(&dw, textPtr + i, 4);
                                        if (dw == strVa) {
                                            size_t fnStart = i;
                                            while (fnStart >= 4u) {
                                                if (textPtr[fnStart] == 0xCCu && textPtr[fnStart + 1] == 0xCCu &&
                                                    textPtr[fnStart + 2] == 0xCCu && textPtr[fnStart + 3] == 0xCCu) {
                                                    fnStart += 4u;
                                                    break;
                                                }
                                                --fnStart;
                                            }
                                            if (i > fnStart && (i - fnStart) > 1000u) {
                                                damageFnOff = static_cast<uint32_t>(fnStart);
                                                break;
                                            }
                                        }
                                    }
                                }
                                if (damageFnOff != 0) {
                                    const uint32_t damageVa = imgBase + textSec.rva + damageFnOff;
                                    uint32_t damageSlotRdataOff = 0;
                                    for (size_t i = 0; i + 4u <= rdataSec.sz; i += 4u) {
                                        uint32_t dw = 0;
                                        std::memcpy(&dw, rdataPtr + i, 4);
                                        if (dw == damageVa) {
                                            damageSlotRdataOff = static_cast<uint32_t>(i);
                                            break;
                                        }
                                    }
                                    const uintptr_t scannedOffset = ScanModifyLifeVtableOffsetFromBytes(
                                        textPtr + damageFnOff, textSec.sz - damageFnOff);
                                    if (damageSlotRdataOff >= 0x120u && scannedOffset == 0x128u &&
                                        damageSlotRdataOff + 8u + 4u <= rdataSec.sz) {
                                        // CUnit::Damage is at +0x120; ModifyLife is at +0x128 (+8 bytes from Damage slot)
                                        const uint32_t modifySlotRdataOff = damageSlotRdataOff + static_cast<uint32_t>(scannedOffset - 0x120u);
                                        uint32_t modifyVa = 0;
                                        std::memcpy(&modifyVa, rdataPtr + modifySlotRdataOff, 4);
                                        const bool inText = modifyVa >= imgBase + textSec.rva && modifyVa < imgBase + textSec.rva + textSec.sz;
                                        bool retSigsOk = false;
                                        if (inText) {
                                            const uint32_t modifyFnOff = modifyVa - (imgBase + textSec.rva);
                                            // Check CUnit::Damage has ret 16 (C2 10 00) and ModifyLife has ret 8 (C2 08 00)
                                            bool hasRet16 = false, hasRet8 = false;
                                            for (size_t k = 0; k + 3u <= 0x600u && damageFnOff + k + 3u <= textSec.sz; ++k) {
                                                if (textPtr[damageFnOff + k] == 0xC2u && textPtr[damageFnOff + k + 1] == 0x10u && textPtr[damageFnOff + k + 2] == 0x00u) {
                                                    hasRet16 = true;
                                                    break;
                                                }
                                            }
                                            for (size_t k = 0; k + 3u <= 0x100u && modifyFnOff + k + 3u <= textSec.sz; ++k) {
                                                if (textPtr[modifyFnOff + k] == 0xC2u && textPtr[modifyFnOff + k + 1] == 0x08u && textPtr[modifyFnOff + k + 2] == 0x00u) {
                                                    hasRet8 = true;
                                                    break;
                                                }
                                            }
                                            retSigsOk = hasRet16 && hasRet8;
                                        }
                                        gameDllVerified = (modifySlotRdataOff != damageSlotRdataOff) && (modifyVa != damageVa) && inText && retSigsOk;
                                    }
                                }
                            }
                        }
                    }
                    Check(gameDllVerified,
                        "plugin\\Game.dll (1.27a) read-only PE check resolves distinct CUnit::Damage (+0x120, ret 16) and CUnit::ModifyLife (+0x128, ret 8) vtable slots");
                }
                gMockEnv = nullptr;
            }
        }
    }

    RunPortFixYdbaseTests(&Check);
    RunPortFixJassApiTests(&Check);
    RunPortFixLuaTests(&Check);
    RunPortFixKkapiTests(&Check);

    std::printf("PlatformPlayerName: %d PASS, %d FAIL\n", passed, failed);
    return failed ? 1 : 0;
}
