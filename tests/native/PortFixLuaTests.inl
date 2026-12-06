// Phase 2 / Loop 1 Track 3 (audit-lua) regression tests.
// Covers LU-02, LU-04, LU-05, LU-06, LU-07, LU-08, LU-09, LU-10, LU-11, LU-12, LU-13, and YB-03 (yd_lua_engine side).
// Included by PlatformPlayerNameTests.cpp and invoked from main() via RunPortFixLuaTests(&Check).

#include <atomic>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace PortFixLuaTests {

struct SrNativeHost {
    std::atomic<int> tickHits{ 0 };
    std::atomic<int> eventHits{ 0 };
    std::string lastEvent;
    std::string lastData;
    std::string lastLog;
    CRITICAL_SECTION cs{};

    SrNativeHost() { InitializeCriticalSection(&cs); }
    virtual ~SrNativeHost() { DeleteCriticalSection(&cs); }

    virtual void Log(int, const char* msg) {
        if (!msg) return;
        EnterCriticalSection(&cs);
        lastLog = msg;
        LeaveCriticalSection(&cs);
    }
    virtual const char* MsGetPlayerName(int) { return "PortFixTester"; }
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
    virtual int MsSendMlEvent(int, const char* ev, const char* data) {
        if (ev) {
            if (std::strcmp(ev, "TICK_HIT") == 0) {
                tickHits.fetch_add(1, std::memory_order_relaxed);
            } else if (std::strcmp(ev, "EVENT_HIT") == 0) {
                eventHits.fetch_add(1, std::memory_order_relaxed);
            } else {
                EnterCriticalSection(&cs);
                lastEvent = ev;
                lastData = data ? data : "";
                LeaveCriticalSection(&cs);
            }
        }
        return 1;
    }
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

struct SrIface {
    virtual ~SrIface() = default;
    virtual bool Start(const char* rootDir) = 0;
    virtual void Tick() = 0;
    virtual void OnEvent(const char*, const char*, int) = 0;
    virtual uint64_t GetMemoryUsage() = 0;
};

static std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), len, nullptr, nullptr);
    return out;
}

static bool ReadFileBytes(const std::wstring& path, std::vector<uint8_t>& out) {
    out.clear();
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open()) return false;
    out.assign((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    return !out.empty();
}

static std::wstring LocateRepoFile(const wchar_t* rel) {
    const std::wstring candidates[] = {
        std::wstring(rel),
        std::wstring(L"..\\..\\..\\") + rel,
        std::wstring(L"..\\..\\") + rel,
    };
    for (const auto& c : candidates) {
        if (GetFileAttributesW(c.c_str()) != INVALID_FILE_ATTRIBUTES) {
            return c;
        }
    }
    return {};
}

static bool PeRvaToOffset(const std::vector<uint8_t>& bin, uint32_t rva, size_t& outOff) {
    if (bin.size() < sizeof(IMAGE_DOS_HEADER)) return false;
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(bin.data());
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0) return false;
    const size_t ntOff = static_cast<size_t>(dos->e_lfanew);
    if (ntOff + sizeof(IMAGE_NT_HEADERS32) > bin.size()) return false;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(bin.data() + ntOff);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
    const size_t secOff = ntOff + offsetof(IMAGE_NT_HEADERS32, OptionalHeader) + nt->FileHeader.SizeOfOptionalHeader;
    const uint16_t nsec = nt->FileHeader.NumberOfSections;
    if (secOff + static_cast<size_t>(nsec) * sizeof(IMAGE_SECTION_HEADER) > bin.size()) return false;
    const auto* secs = reinterpret_cast<const IMAGE_SECTION_HEADER*>(bin.data() + secOff);
    for (uint16_t i = 0; i < nsec; ++i) {
        const uint32_t va = secs[i].VirtualAddress;
        const uint32_t span = (secs[i].Misc.VirtualSize > secs[i].SizeOfRawData)
            ? secs[i].Misc.VirtualSize
            : secs[i].SizeOfRawData;
        if (rva >= va && rva - va < span && rva - va < secs[i].SizeOfRawData) {
            outOff = static_cast<size_t>(secs[i].PointerToRawData) + static_cast<size_t>(rva - va);
            return outOff < bin.size();
        }
    }
    return false;
}

static bool CollectPeImportedSymbols(const std::vector<uint8_t>& bin, std::vector<std::string>& outSyms) {
    outSyms.clear();
    if (bin.size() < sizeof(IMAGE_DOS_HEADER)) return false;
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(bin.data());
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0) return false;
    const size_t ntOff = static_cast<size_t>(dos->e_lfanew);
    if (ntOff + sizeof(IMAGE_NT_HEADERS32) > bin.size()) return false;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(bin.data() + ntOff);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
    const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (dir.VirtualAddress == 0 || dir.Size == 0) return false;
    size_t descOff = 0;
    if (!PeRvaToOffset(bin, dir.VirtualAddress, descOff)) return false;

    while (descOff + sizeof(IMAGE_IMPORT_DESCRIPTOR) <= bin.size()) {
        IMAGE_IMPORT_DESCRIPTOR desc{};
        std::memcpy(&desc, bin.data() + descOff, sizeof(desc));
        if (desc.Name == 0 && desc.FirstThunk == 0) break;
        const uint32_t thunkRva = desc.OriginalFirstThunk ? desc.OriginalFirstThunk : desc.FirstThunk;
        size_t thunkOff = 0;
        if (thunkRva != 0 && PeRvaToOffset(bin, thunkRva, thunkOff)) {
            while (thunkOff + 4u <= bin.size()) {
                uint32_t entry = 0;
                std::memcpy(&entry, bin.data() + thunkOff, 4u);
                if (entry == 0) break;
                if ((entry & 0x80000000u) == 0u) {
                    size_t nameOff = 0;
                    if (PeRvaToOffset(bin, entry + 2u, nameOff)) {
                        size_t end = nameOff;
                        while (end < bin.size() && bin[end] != 0 && end - nameOff < 512u) ++end;
                        outSyms.emplace_back(reinterpret_cast<const char*>(bin.data() + nameOff), end - nameOff);
                    }
                }
                thunkOff += 4u;
            }
        }
        descOff += sizeof(IMAGE_IMPORT_DESCRIPTOR);
    }
    return !outSyms.empty();
}

static void AppendU32(std::string& buf, uint32_t v) {
    char b[4];
    std::memcpy(b, &v, 4);
    buf.append(b, 4);
}

static void AppendFourCC(std::string& buf, const char fourcc[4]) {
    buf.append(fourcc, 4);
}

static void AppendW3aStrMod(std::string& buf, const char meta[4], uint32_t level, uint32_t dataInd, const std::string& val) {
    AppendFourCC(buf, meta);
    AppendU32(buf, 3u); // string
    AppendU32(buf, level);
    AppendU32(buf, dataInd);
    buf.append(val.data(), val.size());
    buf.push_back('\0');
    AppendU32(buf, 0u); // end marker
}

static void AppendW3aIntMod(std::string& buf, const char meta[4], uint32_t level, uint32_t dataInd, int32_t val) {
    AppendFourCC(buf, meta);
    AppendU32(buf, 0u); // int
    AppendU32(buf, level);
    AppendU32(buf, dataInd);
    AppendU32(buf, static_cast<uint32_t>(val));
    AppendU32(buf, 0u);
}

static void AppendW3aRealMod(std::string& buf, const char meta[4], uint32_t level, uint32_t dataInd, float val) {
    AppendFourCC(buf, meta);
    AppendU32(buf, 2u); // unreal
    AppendU32(buf, level);
    AppendU32(buf, dataInd);
    uint32_t bits = 0;
    std::memcpy(&bits, &val, 4);
    AppendU32(buf, bits);
    AppendU32(buf, 0u);
}

static void TestScriptRunnerFixes(void (*check)(bool, const char*)) {
    const std::wstring srDllPath = LocateRepoFile(L"runtime\\japi-2.0.9\\bin\\scriptrunner.dll");
    HMODULE hSr = !srDllPath.empty() ? LoadLibraryW(srDllPath.c_str()) : nullptr;
    check(hSr != nullptr, "LU-02/09/11/13: loads built scriptrunner.dll");
    if (!hSr) return;

    using CreateFn = SrIface* (__cdecl*)(SrNativeHost*);
    using DestroyFn = void (__cdecl*)(SrIface*);
    auto createFn = reinterpret_cast<CreateFn>(GetProcAddress(hSr, "?CreateScriptRunner@@YAPAVScriptRunner@CloudScript@@PAVNativeInterface@2@@Z"));
    auto destroyFn = reinterpret_cast<DestroyFn>(GetProcAddress(hSr, "?DestroyScriptRunner@@YAXPAVScriptRunner@CloudScript@@@Z"));
    check(createFn != nullptr && destroyFn != nullptr, "LU-02: resolves CreateScriptRunner/DestroyScriptRunner");
    if (!createFn || !destroyFn) {
        FreeLibrary(hSr);
        return;
    }

    wchar_t tempBase[MAX_PATH]{};
    GetTempPathW(MAX_PATH, tempBase);
    const std::filesystem::path root = std::filesystem::path(tempBase) /
        (L"portfix_lua_sr_" + std::to_wstring(GetCurrentProcessId()));
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    std::filesystem::create_directories(root / L"sub", ec);

    // 1) Functional end-to-end tests: LU-09 (Lua 5.1/5.2 compat + loadstring sandbox),
    //    LU-11 (load mode bt/tb, require sub/mod + bad-name blocking, _protoc sandbox parsefile + protoc alias),
    //    LU-13 (cjson + cjson.safe + encode_empty_table_as_object + pb.pack/pb.unpack/pb.typefmt)
    {
        {
            std::ofstream fSub(root / L"sub" / L"mod.lua", std::ios::binary | std::ios::trunc);
            fSub << "return { val = 42 }\n";
        }
        {
            std::ofstream fProto(root / L"hero.proto", std::ios::binary | std::ios::trunc);
            fProto << "syntax = \"proto3\";\n"
                   << "message HeroInfo {\n"
                   << "  int32 id = 1;\n"
                   << "  string name = 2;\n"
                   << "}\n";
        }
        {
            std::ofstream fMain(root / L"main.lua", std::ios::binary | std::ios::trunc);
            fMain <<
                "-- LU-09: Lua 5.1/5.2 compat (bit32, unpack, loadstring, math.*, table.maxn)\n"
                "assert(type(bit32) == 'table' and bit32.band(0xF3, 0x0F) == 3)\n"
                "assert(bit32.lshift(1, 5) == 32 and bit32.bxor(0xAA, 0x55) == 0xFF)\n"
                "local a, b, c = unpack({10, 20, 30})\n"
                "assert(a == 10 and b == 20 and c == 30)\n"
                "assert(math.pow(2, 6) == 64 and math.log10(1000) > 2.99 and math.log10(1000) < 3.01)\n"
                "assert(math.atan2(0, 1) == 0)\n"
                "assert(table.maxn({[7] = 'x'}) == 7)\n"
                "assert(assert(loadstring('return 6 * 7'))() == 42)\n"
                "assert(loadstring('\\27LuaS\\0') == nil)\n"
                "\n"
                "-- LU-11: sandboxed load bt/tb text allowed, binary rejected\n"
                "assert(assert(load('return 11', 'bt_ok', 'bt'))() == 11)\n"
                "assert(assert(load('return 12', 'tb_ok', 'tb'))() == 12)\n"
                "assert(load('\\27LuaS\\0', 'bt_bin', 'bt') == nil)\n"
                "assert(load('return 1', 'b_only', 'b') == nil)\n"
                "\n"
                "-- LU-11: SandboxedLuaSearcher supports relative '/' while rejecting traversal/bad names\n"
                "local m1 = require('sub/mod')\n"
                "local m2 = require('sub.mod')\n"
                "assert(m1 and m1.val == 42 and m2 and m2.val == 42)\n"
                "local badMods = { '/sub/mod', 'sub/mod/', 'sub//mod', 'sub/../mod', 'sub\\\\mod', '.sub', 'sub.', 'sub..mod', 'a:b' }\n"
                "for _, bad in ipairs(badMods) do\n"
                "  assert(pcall(require, bad) == false, 'must reject ' .. bad)\n"
                "end\n"
                "\n"
                "-- LU-11: _protoc sandboxed parsefile + protoc alias without exposing _G.io\n"
                "assert(_G.io == nil)\n"
                "local p1 = require('protoc')\n"
                "local p2 = require('_protoc')\n"
                "assert(p1 ~= nil and p1 == p2)\n"
                "assert(p1:loadfile('hero.proto'))\n"
                "local encHero = pb.encode('HeroInfo', { id = 99, name = 'Arthas' })\n"
                "local decHero = pb.decode('HeroInfo', encHero)\n"
                "assert(decHero and decHero.id == 99 and decHero.name == 'Arthas')\n"
                "assert(pcall(function() p1:loadfile('../../Windows/win.ini') end) == false)\n"
                "assert(pcall(function() p1:loadfile('C:/Windows/win.ini') end) == false)\n"
                "\n"
                "-- LU-13: cjson, cjson.safe, encode_empty_table_as_object\n"
                "local cj = require('cjson')\n"
                "local cjs = require('cjson.safe')\n"
                "assert(cj == cjson and type(cjs) == 'table')\n"
                "assert(cj.encode({}) == '{}')\n"
                "assert(cj.encode_empty_table_as_object(false) == false)\n"
                "assert(cj.encode({}) == '[]')\n"
                "assert(cj.encode_empty_table_as_object(true) == true)\n"
                "assert(cj.encode({}) == '{}')\n"
                "local badVal, badErr = cjs.decode('{broken')\n"
                "assert(badVal == nil and type(badErr) == 'string')\n"
                "\n"
                "-- LU-13: pb.typefmt, pb.pack, pb.unpack round-trip\n"
                "assert(pb.typefmt('int32') == 'i' and pb.typefmt('sint32') == 'x' and pb.typefmt('string') == 's')\n"
                "local packed = pb.pack('t v x F b s (i u)', 3, 'varint', 300, -42, 3.25, true, 'wc3', -7, 12345)\n"
                "assert(type(packed) == 'string' and #packed > 0)\n"
                "local fn, wt, v1, x1, f1, b1, s1, i1, u1 = pb.unpack('t v x F b s (i u)', packed)\n"
                "assert(fn == 3 and wt == 0 and v1 == 300 and x1 == -42)\n"
                "assert(f1 == 3.25 and b1 == true and s1 == 'wc3' and i1 == -7 and u1 == 12345)\n"
                "\n"
                "MsSendMlEvent(0, 'PORTFIX_SR_FEATURE_PASS', 'ok')\n";
        }

        SrNativeHost host;
        SrIface* runner = createFn(&host);
        bool preTickSafe = false;
        if (runner) {
            // LU-02: Tick() before Start() must early-return safely
            runner->Tick();
            preTickSafe = true;
        }
        const std::string rootUtf8 = WideToUtf8(root.wstring());
        const bool started = runner ? runner->Start(rootUtf8.c_str()) : false;
        if (runner) destroyFn(runner);
        if (!started || host.lastEvent != "PORTFIX_SR_FEATURE_PASS") {
            std::printf("  [diag PortFixLua] started=%d lastEvent='%s' lastLog='%s'\n",
                started ? 1 : 0, host.lastEvent.c_str(), host.lastLog.c_str());
        }
        check(preTickSafe && started && host.lastEvent == "PORTFIX_SR_FEATURE_PASS",
            "LU-09/LU-11/LU-13: scriptrunner Lua 5.1/5.2 compat, bt/tb load, sub/mod require, _protoc sandbox, cjson/cjson.safe, and pb.pack/unpack pass");
    }

    // 2) LU-02: Multi-threaded concurrent Start/Tick/OnEvent/GetMemoryUsage stress test
    {
        {
            std::ofstream fMain(root / L"main.lua", std::ios::binary | std::ios::trunc);
            fMain <<
                "local acc = 0\n"
                "for i = 1, 20000 do acc = acc + i end\n"
                "RegisterEvent('ping', function(id, ev, data, pid)\n"
                "  MsSendMlEvent(pid, 'EVENT_HIT', data)\n"
                "end)\n"
                "Timer.NewTicker(0.001, function()\n"
                "  MsSendMlEvent(0, 'TICK_HIT', '1')\n"
                "end)\n"
                "MsSendMlEvent(0, 'STRESS_STARTED', tostring(acc))\n";
        }

        SrNativeHost host;
        SrIface* runner = createFn(&host);
        bool stressOk = false;
        if (runner) {
            std::atomic<bool> stop{ false };
            std::atomic<uint64_t> memSamples{ 0 };
            std::thread bg([&]() {
                while (!stop.load(std::memory_order_acquire)) {
                    runner->Tick();
                    if (runner->GetMemoryUsage() > 0) {
                        memSamples.fetch_add(1, std::memory_order_relaxed);
                    }
                    runner->OnEvent("ping", "payload", 0);
                    Sleep(1);
                }
            });

            // Race Start() while background thread is already hammering Tick/GetMemoryUsage/OnEvent
            Sleep(5);
            const std::string rootUtf8 = WideToUtf8(root.wstring());
            const bool started = runner->Start(rootUtf8.c_str());
            Sleep(60);
            stop.store(true, std::memory_order_release);
            bg.join();
            destroyFn(runner);

            stressOk = started &&
                       host.lastEvent == "STRESS_STARTED" &&
                       host.tickHits.load(std::memory_order_relaxed) > 0 &&
                       host.eventHits.load(std::memory_order_relaxed) > 0 &&
                       memSamples.load(std::memory_order_relaxed) > 0;
            if (!stressOk) {
                std::printf("  [diag PortFixLua stress] started=%d lastEvent='%s' tickHits=%d eventHits=%d memSamples=%llu lastLog='%s'\n",
                    started ? 1 : 0,
                    host.lastEvent.c_str(),
                    host.tickHits.load(std::memory_order_relaxed),
                    host.eventHits.load(std::memory_order_relaxed),
                    static_cast<unsigned long long>(memSamples.load(std::memory_order_relaxed)),
                    host.lastLog.c_str());
            }
        }
        check(stressOk,
            "LU-02: scriptrunner Start/Tick/OnEvent/GetMemoryUsage concurrent background-thread stress test runs race-free");
    }

    std::filesystem::remove_all(root, ec);
    FreeLibrary(hSr);
}

static void TestSlkEngineFixes(void (*check)(bool, const char*)) {
    struct MockStorm final : slk::InterfaceStorm {
        std::unordered_map<std::string, std::string> files;
        bool has(const char* filename) override {
            return filename && files.find(filename) != files.end();
        }
        std::string load(const char* filename, int* err) override {
            if (err) *err = 0;
            auto it = filename ? files.find(filename) : files.end();
            return it != files.end() ? it->second : std::string();
        }
    } storm;

    // 1. AbilityData.slk with SYLK escaped double-semicolon ';;' and base Cool1 = 10
    storm.files["Units\\AbilityData.slk"] =
        "ID;PWXL;N;E\r\n"
        "B;X4;Y2;D0\r\n"
        "C;Y1;X1;K\"alias\"\r\n"
        "C;X2;K\"Cool1\"\r\n"
        "C;X3;K\"Note\"\r\n"
        "C;Y2;X1;K\"AHhb\"\r\n"
        "C;X2;K10\r\n"
        "C;X3;K\"Holy;;Light\"\r\n"
        "E\r\n";

    // 2. CommonAbilityStrings.txt (loaded with only_existing=true) containing multi-quoted CSV Tip
    //    and a single-quoted comma-bearing Researchubertip (R2L-06 regression case)
    storm.files["Units\\CommonAbilityStrings.txt"] =
        "[AHhb]\r\n"
        "Tip=\"Holy, Lv1\",\"Holy, Lv2\"\r\n"
        "Researchubertip=\"Base 10, 20\"\r\n"
        "Buttonpos=0,2\r\n";

    // 3. AbilityMetaData.slk with Profile Tip (atp1), SLK Cool (acdn), indexed Profile Buttonpos (abpx/abpy),
    //    and multi-level Profile Ubertip (aub1) / Researchubertip (arut)
    storm.files["Units\\AbilityMetaData.slk"] =
        "ID;PWXL;N;E\r\n"
        "B;X6;Y7;D0\r\n"
        "C;Y1;X1;K\"ID\"\r\n"
        "C;X2;K\"field\"\r\n"
        "C;X3;K\"slk\"\r\n"
        "C;X4;K\"index\"\r\n"
        "C;X5;K\"type\"\r\n"
        "C;Y2;X1;K\"atp1\"\r\n"
        "C;X2;K\"Tip\"\r\n"
        "C;X3;K\"Profile\"\r\n"
        "C;X4;K-1\r\n"
        "C;X5;K\"string\"\r\n"
        "C;Y3;X1;K\"acdn\"\r\n"
        "C;X2;K\"Cool\"\r\n"
        "C;X3;K\"AbilityData\"\r\n"
        "C;X4;K-1\r\n"
        "C;X5;K\"unreal\"\r\n"
        "C;Y4;X1;K\"abpx\"\r\n"
        "C;X2;K\"Buttonpos\"\r\n"
        "C;X3;K\"Profile\"\r\n"
        "C;X4;K0\r\n"
        "C;X5;K\"int\"\r\n"
        "C;Y5;X1;K\"abpy\"\r\n"
        "C;X2;K\"Buttonpos\"\r\n"
        "C;X3;K\"Profile\"\r\n"
        "C;X4;K1\r\n"
        "C;X5;K\"int\"\r\n"
        "C;Y6;X1;K\"aub1\"\r\n"
        "C;X2;K\"Ubertip\"\r\n"
        "C;X3;K\"Profile\"\r\n"
        "C;X4;K-1\r\n"
        "C;X5;K\"string\"\r\n"
        "C;Y7;X1;K\"arut\"\r\n"
        "C;X2;K\"Researchubertip\"\r\n"
        "C;X3;K\"Profile\"\r\n"
        "C;X4;K-1\r\n"
        "C;X5;K\"string\"\r\n"
        "E\r\n";

    // 4. war3map.w3a:
    //    tbl_idx==0 overrides original 'AHhb': Cool1 = 99.0, Tip level 1 = "Overridden, Lv1",
    //      and expands single-quoted TXT Researchubertip with level 2 = "Lv2 30, 40"
    //    tbl_idx==1 creates:
    //      'A000' from 'AHhb': Tip lv2, Buttonpos x = 3, and sequential Ubertip lv1 -> lv2 with commas (R2L-06)
    //      'A001' from 'AHhb': sequential Ubertip lv1 -> lv2 with embedded quotes and commas (R2L-06)
    std::string w3a;
    AppendU32(w3a, 2u); // version 2
    // tbl_idx == 0 (original table): 1 object ('AHhb') with 3 mods
    AppendU32(w3a, 1u);
    AppendFourCC(w3a, "AHhb");
    AppendU32(w3a, 0u);
    AppendU32(w3a, 3u);
    AppendW3aRealMod(w3a, "acdn", 1u, 0u, 99.0f);
    AppendW3aStrMod(w3a, "atp1", 1u, 0u, "Overridden, Lv1");
    AppendW3aStrMod(w3a, "arut", 2u, 0u, "Lv2 30, 40");
    // tbl_idx == 1 (custom table): 2 objects ('A000' and 'A001' based on 'AHhb')
    AppendU32(w3a, 2u);
    AppendFourCC(w3a, "AHhb");
    AppendFourCC(w3a, "A000");
    AppendU32(w3a, 4u);
    AppendW3aStrMod(w3a, "atp1", 2u, 0u, "Custom, Lv2");
    AppendW3aIntMod(w3a, "abpx", 0u, 0u, 3);
    AppendW3aStrMod(w3a, "aub1", 1u, 0u, "Deal 100, 200 damage");
    AppendW3aStrMod(w3a, "aub1", 2u, 0u, "Deal 200, 400 damage");
    AppendFourCC(w3a, "AHhb");
    AppendFourCC(w3a, "A001");
    AppendU32(w3a, 2u);
    AppendW3aStrMod(w3a, "aub1", 1u, 0u, "Say \"Hi\", Lv1");
    AppendW3aStrMod(w3a, "aub1", 2u, 0u, "Say \"Bye\", Lv2");
    storm.files["war3map.w3a"] = w3a;

    slk::ObjectManager mgr(storm);
    const auto& abilities = mgr.load(slk::CATALOG_TYPE::ABILITY);
    const uint32_t idOrig = slk::ObjectManager::str_to_id("AHhb");
    const uint32_t idCust = slk::ObjectManager::str_to_id("A000");
    const uint32_t idCustQ = slk::ObjectManager::str_to_id("A001");
    auto itOrig = abilities.find(idOrig);
    auto itCust = abilities.find(idCust);
    auto itCustQ = abilities.find(idCustQ);

    const bool hasAll = (itOrig != abilities.end() && itCust != abilities.end() && itCustQ != abilities.end());
    bool sylkOk = false;
    bool snapshotOk = false;
    bool profileCsvOk = false;
    bool indexedOk = false;
    bool r2l06MultiLevelCommaOk = false;
    if (hasAll) {
        const auto& orig = itOrig->second;
        const auto& cust = itCust->second;
        const auto& custQ = itCustQ->second;
        sylkOk = (orig.at("Note").to_string() == "Holy;Light") &&
                 (cust.at("Note").to_string() == "Holy;Light");
        // Custom A000 must inherit unmodified Cool1 == "10" (NOT tbl_idx==0's 99.000000)
        const double origCool = std::strtod(orig.at("Cool1").to_string().c_str(), nullptr);
        const double custCool = std::strtod(cust.at("Cool1").to_string().c_str(), nullptr);
        snapshotOk = (std::fabs(origCool - 99.0) < 0.01) && (std::fabs(custCool - 10.0) < 0.01);
        // Profile multi-level Tip updates both Tip (quote-aware CSV) and Tip1/Tip2
        profileCsvOk =
            (orig.at("Tip").to_string() == "\"Overridden, Lv1\",\"Holy, Lv2\"") &&
            (orig.at("Tip1").to_string() == "Overridden, Lv1") &&
            (cust.at("Tip").to_string() == "\"Holy, Lv1\",\"Custom, Lv2\"") &&
            (cust.at("Tip2").to_string() == "Custom, Lv2");
        indexedOk = (cust.at("Buttonpos").to_string() == "3,2");
        // R2L-06: sequential level 1 -> level 2 comma-bearing Ubertip, single-quoted TXT expansion,
        // and embedded-quote escaping must never truncate level 1 at commas.
        r2l06MultiLevelCommaOk =
            (cust.at("Ubertip").to_string() == "\"Deal 100, 200 damage\",\"Deal 200, 400 damage\"") &&
            (cust.at("Ubertip1").to_string() == "Deal 100, 200 damage") &&
            (cust.at("Ubertip2").to_string() == "Deal 200, 400 damage") &&
            (orig.at("Researchubertip").to_string() == "\"Base 10, 20\",\"Lv2 30, 40\"") &&
            (orig.at("Researchubertip2").to_string() == "Lv2 30, 40") &&
            (cust.at("Researchubertip").to_string() == "Base 10, 20") &&
            (custQ.at("Ubertip").to_string() == "\"Say \"\"Hi\"\", Lv1\",\"Say \"\"Bye\"\", Lv2\"") &&
            (custQ.at("Ubertip1").to_string() == "Say \"Hi\", Lv1") &&
            (custQ.at("Ubertip2").to_string() == "Say \"Bye\", Lv2");
    }
    check(hasAll && sylkOk && snapshotOk && profileCsvOk && indexedOk,
        "LU-10: SlkEngine unescapes SYLK ';;', preserves multi-quoted Profile TXT, snapshots base templates before tbl_idx==0, and updates Profile/indexed CSV fields");
    check(hasAll && r2l06MultiLevelCommaOk,
        "R2L-06: SlkEngine accumulates multi-level Profile fields per object so comma/quote-bearing level 1 -> level 2 mods and single-quoted TXT expansion never truncate");
}

static void TestYdLuaEngineBinaryAnd127aOffsets(void (*check)(bool, const char*)) {
    const std::wstring dllPath = LocateRepoFile(L"runtime\\japi-2.0.9\\plugin\\warcraft3\\yd_lua_engine.dll");
    std::vector<uint8_t> bin;
    const bool loaded = !dllPath.empty() && ReadFileBytes(dllPath, bin);
    check(loaded, "LU-04/YB-03: locates built yd_lua_engine.dll for PE import & feature audit");
    if (!loaded) return;

    std::vector<std::string> imports;
    const bool parsedImports = CollectPeImportedSymbols(bin, imports);
    auto hasImp = [&](const char* needle) -> bool {
        for (const auto& s : imports) {
            if (s.find(needle) != std::string::npos) return true;
        }
        return false;
    };

    const bool usesCapi =
        parsedImports &&
        hasImp("ydbase_register_game_reset_cb") &&
        hasImp("ydbase_jass_lookup_function") &&
        hasImp("ydbase_jass_call_capi") &&
        hasImp("ydbase_jass_global_read_scalar") &&
        hasImp("ydbase_jass_global_write_scalar") &&
        hasImp("ydbase_jass_global_read_array") &&
        hasImp("ydbase_jass_global_write_array") &&
        hasImp("ydbase_jass_string_unref") &&
        hasImp("ydbase_jass_trampoline_create_code") &&
        hasImp("ydbase_message_add_filter") &&
        hasImp("ydbase_message_remove_filter") &&
        hasImp("ydbase_player_selection");

    const bool noCrossHeapStl =
        parsedImports &&
        !hasImp("register_game_reset_event") &&
        !hasImp("?trampoline_create_code@") &&
        !hasImp("call_param@jass") &&
        !hasImp("func_value@jass") &&
        !hasImp("initialize_mapping@jass");

    check(usesCapi && noCrossHeapStl,
        "YB-03/LU-04/LU-05/LU-07: yd_lua_engine.dll imports pure C-ABI ydbase_* helpers and eliminates cross-CRT STL imports");

    std::string binStr(reinterpret_cast<const char*>(bin.data()), bin.size());
    const bool hasLuaFixes =
        binStr.find("world_to_screen") != std::string::npos &&
        binStr.find("screen_to_world") != std::string::npos &&
        binStr.find("unit_overhead") != std::string::npos &&
        binStr.find("mouse_ability") != std::string::npos &&
        binStr.find("OEM_SLASH") != std::string::npos &&
        binStr.find("__idiv") != std::string::npos &&
        binStr.find("scripts\\?\\init.lua") != std::string::npos &&
        binStr.find("bit32") != std::string::npos &&
        binStr.find("loadstring") != std::string::npos &&
        binStr.find("jass.hook.orig_fv") != std::string::npos;
    check(hasLuaFixes,
        "LU-04/LU-09/LU-11/LU-13: yd_lua_engine.dll embeds full jass.message, bit32/loadstring, init.lua path, and bignum __idiv");

    // Verify 1.27a plugin\Game.dll RVAs used by yd_lua_engine jass.message (read-only PE check)
    const std::wstring gamePath = LocateRepoFile(L"plugin\\Game.dll");
    std::vector<uint8_t> gameBin;
    if (!gamePath.empty() && ReadFileBytes(gamePath, gameBin)) {
        auto checkSig = [&](uint32_t rva, const uint8_t* sig, size_t n) -> bool {
            size_t off = 0;
            if (!PeRvaToOffset(gameBin, rva, off) || off + n > gameBin.size()) return false;
            return std::memcmp(gameBin.data() + off, sig, n) == 0;
        };
        static const uint8_t kSigScreenToWorld[] = { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x18 };
        static const uint8_t kSigWorldToScreen[] = { 0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8 };
        static const uint8_t kSigUnitOverhead[]  = { 0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8 };
        static const uint8_t kSigOrderBase[]     = { 0x55, 0x8B, 0xEC, 0x6A, 0xFF };
        static const uint8_t kSigS2wMask2[]      = { 0xC7, 0x45, 0xD4, 0x02, 0x00, 0x00, 0x00 }; // mov dword ptr [ebp-0x2c], 2
        static const uint8_t kSigS2wCall[]       = { 0xE8, 0xA5, 0x1C, 0x00, 0x00 };             // call 0x6f366950
        const bool allGameRvasOk =
            checkSig(0x366950u, kSigScreenToWorld, sizeof(kSigScreenToWorld)) &&
            checkSig(0x358F90u, kSigWorldToScreen, sizeof(kSigWorldToScreen)) &&
            checkSig(0x358CF0u, kSigUnitOverhead, sizeof(kSigUnitOverhead)) &&
            checkSig(0x69FFA0u, kSigOrderBase, sizeof(kSigOrderBase)) &&
            checkSig(0x69FCD0u, kSigOrderBase, sizeof(kSigOrderBase)) &&
            checkSig(0x69FEB0u, kSigOrderBase, sizeof(kSigOrderBase)) &&
            checkSig(0x364C9Au, kSigS2wMask2, sizeof(kSigS2wMask2)) &&
            checkSig(0x364CA6u, kSigS2wCall, sizeof(kSigS2wCall));
        check(allGameRvasOk,
            "LU-04/R2L-03: plugin\\Game.dll (1.27a) read-only PE check confirms ScreenToWorld (hit_buf[0]=2 wrapper), WorldToScreen, UnitOverhead, and Order* RVAs");
    }

    // Loop 2 source-level structural invariants on dllloader/yd_lua_engine/Main.cpp (R2L-01, R2L-02, R2L-03, R2L-05)
    const std::wstring mainCppPath = LocateRepoFile(L"dllloader\\yd_lua_engine\\Main.cpp");
    std::vector<uint8_t> mainCppBytes;
    if (!mainCppPath.empty() && ReadFileBytes(mainCppPath, mainCppBytes)) {
        const std::string src(reinterpret_cast<const char*>(mainCppBytes.data()), mainCppBytes.size());
        auto sliceBetween = [&](const char* startMarker, const char* endMarker) -> std::string {
            const size_t s = src.find(startMarker);
            if (s == std::string::npos) return {};
            const size_t e = src.find(endMarker, s);
            if (e == std::string::npos) return {};
            return src.substr(s, e - s);
        };

        // R2L-01: HookDescriptor uses single-match 0x08u|0x100u (never persistent japi_hook) and unhooks native+JAPI on uninstall
        const std::string hookInstallBlock = sliceBetween("void install(lua_State* L, int fn_idx)", "void uninstall(lua_State* L)");
        const std::string hookUninstallBlock = sliceBetween("void uninstall(lua_State* L)", "static std::unordered_map<std::string, std::unique_ptr<HookDescriptor>>");
        const bool r2l01Ok =
            !hookInstallBlock.empty() &&
            !hookUninstallBlock.empty() &&
            hookInstallBlock.find("0x08u | 0x100u") != std::string::npos &&
            hookInstallBlock.find("jass::japi_hook(") == std::string::npos &&
            hookUninstallBlock.find("jass::unhook(name.c_str(), &real_proc, thunk_addr, 0x02u | 0x08u | 0x100u)") != std::string::npos &&
            hookUninstallBlock.find("ydbase_jass_set_japi_entry(name.c_str(), nullptr, real_proc)") != std::string::npos;
        check(r2l01Ok,
            "R2L-01: HookDescriptor installs single-match JAPI hooks (0x08|0x100) and uninstalls both native table/sync/async lists and JAPI entry");

        // R2L-02: jass_code_call_closure decodes ret_val before releasing temporary arg strings and never unrefs ExecuteCode return value
        const std::string execCodeBlock = sliceBetween("game_base + 0x7F2B40u", "static void push_jass_code_closure");
        const std::string nativeInvokeBlock = sliceBetween("static int invoke_jass_func_info(", "static int jass_call_closure(");
        const size_t posDecode = execCodeBlock.find("jass_to_lua_value(L, rtype, ret_val)");
        const size_t posReleaseAfterDecode = (posDecode != std::string::npos)
            ? execCodeBlock.find("temp_str_guard.release_all()", posDecode)
            : std::string::npos;
        const bool r2l02Ok =
            !execCodeBlock.empty() &&
            posDecode != std::string::npos &&
            posReleaseAfterDecode != std::string::npos &&
            posDecode < posReleaseAfterDecode &&
            execCodeBlock.find("ydbase_jass_string_unref(ret_val)") == std::string::npos &&
            nativeInvokeBlock.find("ydbase_jass_string_unref(ret)") != std::string::npos;
        check(r2l02Ok,
            "R2L-02: jass_code_call_closure keeps temporary arg strings alive until jass_to_lua_value completes and never unrefs non-owning ExecuteCode return strings");

        // R2L-03: screen_to_world_127a_raw initializes hit_buf[0] = 2u (terrain raycast mask) before Game+0x366950
        const std::string s2wBlock = sliceBetween("static bool screen_to_world_127a_raw(", "static bool world_to_screen_127a_raw(");
        const bool r2l03Ok =
            !s2wBlock.empty() &&
            s2wBlock.find("hit_buf[0] = 2u;") != std::string::npos &&
            s2wBlock.find("fn(world_frame, 0u, ui_x, ui_y, hit_buf, 1u, 0u)") != std::string::npos;
        check(r2l03Ok,
            "R2L-03: screen_to_world_127a_raw initializes hit_buf[0] = 2u terrain mask matching Game+0x364C9A");

        // R2L-05: storm::load_file defaults search_scope=0; storm_load_fn and searcher_storm enforce is_safe_lua_mpq_path
        const std::string loadFileBlock = sliceBetween("bool load_file(const char* filename,", "bool load_file(HANDLE archive,");
        const std::string stormLoadBlock = sliceBetween("static int storm_load_fn(", "static int storm_save_fn(");
        const std::string searcherBlock = sliceBetween("static int searcher_storm(", "static void clear_lua_state()");
        const bool r2l05Ok =
            !loadFileBlock.empty() &&
            loadFileBlock.find("load_file(nullptr, filename, buffer_ptr, size_ptr, 0, 0, nullptr)") != std::string::npos &&
            !stormLoadBlock.empty() &&
            stormLoadBlock.find("is_safe_lua_mpq_path(") != std::string::npos &&
            stormLoadBlock.find("std::strlen(filename) != fn_len") != std::string::npos &&
            !searcherBlock.empty() &&
            searcherBlock.find("is_safe_lua_mpq_path(candidate)") != std::string::npos &&
            searcherBlock.find("std::strlen(candidate.c_str()) == candidate.size()") != std::string::npos;
        check(r2l05Ok,
            "R2L-05: storm::load_file uses search_scope=0 and storm_load_fn/searcher_storm enforce is_safe_lua_mpq_path + NUL checks in sandbox");

        // PP-02 / PP-09 / PP-13 / PP-15: yd_lua_engine hot-path caches & buffered log handle
        const bool ppLuaOk =
            src.find("struct JassCallSiteCache") != std::string::npos &&
            src.find("ydbase_jass_get_table_generation()") != std::string::npos &&
            src.find("ydbase_jass_lookup_function_slot(") != std::string::npos &&
            src.find("orig_closure_ref") != std::string::npos &&
            src.find("capture_game_msg_raw(msg, f)") != std::string::npos &&
            src.find("struct CachedLogFile") != std::string::npos &&
            src.find("g_cached_log_file.close();") != std::string::npos &&
            src.find("probe_war3_127a_game_base_raw()") != std::string::npos &&
            src.find("struct CachedNativeSlot") != std::string::npos &&
            src.find("s_inv_freq") != std::string::npos;
        check(ppLuaOk,
            "PP-02/09/13/15: yd_lua_engine caches call-sites via table/hook generation, reuses orig_closure_ref, buffers verified log handle, and caches storm/base/random/QPF");

        // R-06: LocalStringFake trivial POD layout, jass.slk proxy/field private upvalue caches, and JassCodeCallCache
        const std::string slkTableBlock = sliceBetween("static int slk_table_index(", "static int slk_table_pairs_iter(");
        const std::string slkSingleBlock = sliceBetween("static int slk_single_index(", "static const char* const kSlkSinglePairsMeta");
        const std::string codeNewIndexBlock = sliceBetween("static int jass_code_newindex(", "struct RawCodeNameList");
        const std::string pushCodeBlock = sliceBetween("static void push_jass_code_closure(", "static int jass_code_index(");
        const bool r06StringFakeOk =
            src.find("struct LocalStringFake") != std::string::npos &&
            src.find("static_assert(sizeof(LocalStringFake) == sizeof(jass::string_fake)") != std::string::npos &&
            src.find("static_assert(std::is_trivially_constructible_v<LocalStringFake>") != std::string::npos &&
            src.find("static_assert(std::is_trivially_destructible_v<LocalStringFake>") != std::string::npos &&
            nativeInvokeBlock.find("LocalStringFake str_slots[YDBASE_MAX_FUNC_PARAMS];") != std::string::npos &&
            nativeInvokeBlock.find("jass::string_fake str_slots[YDBASE_MAX_FUNC_PARAMS]") == std::string::npos;
        const bool r06SlkCacheOk =
            !slkTableBlock.empty() &&
            slkTableBlock.find("lua_upvalueindex(2)") != std::string::npos &&
            slkTableBlock.find("lua_rawgetp(L, cache_idx, found)") != std::string::npos &&
            slkTableBlock.find("lua_rawsetp(L, cache_idx, found)") != std::string::npos &&
            !slkSingleBlock.empty() &&
            slkSingleBlock.find("lua_upvalueindex(2)") != std::string::npos &&
            src.find("lua_pushcclosure(L, slk_table_index, 2);") != std::string::npos &&
            src.find("lua_pushcclosure(L, slk_single_index, 2);") != std::string::npos;
        const bool r06CodeCacheOk =
            src.find("struct JassCodeCallCache") != std::string::npos &&
            !pushCodeBlock.empty() &&
            pushCodeBlock.find("sizeof(JassCodeCallCache)") != std::string::npos &&
            pushCodeBlock.find("lua_pushcclosure(L, jass_code_call_closure, 3);") != std::string::npos &&
            !codeNewIndexBlock.empty() &&
            codeNewIndexBlock.find("g_jass_code_hooks.erase(it);") != std::string::npos &&
            codeNewIndexBlock.find("++g_jass_code_hook_seq;", codeNewIndexBlock.find("g_jass_code_hooks.erase(it);")) != std::string::npos;
        check(r06StringFakeOk && r06SlkCacheOk && r06CodeCacheOk,
            "R-06: yd_lua_engine replaces 64x cross-DLL string_fake with LocalStringFake, caches jass.slk proxies/fields in private upvalue tables, and caches jass.code signatures with hook/unhook invalidation");
    }

    // PP-10: scriptrunner CountHook step and wall-clock throttle preserve timeout/instruction budget
    const std::wstring srMainPath = LocateRepoFile(L"dllloader\\scriptrunner\\Main.cpp");
    std::vector<uint8_t> srBytes;
    if (!srMainPath.empty() && ReadFileBytes(srMainPath, srBytes)) {
        const std::string srSrc(reinterpret_cast<const char*>(srBytes.data()), srBytes.size());
        const bool srPerfOk =
            srSrc.find("kInstructionHookStep = 16384") != std::string::npos &&
            srSrc.find("kWallClockCheckInterval = 4u") != std::string::npos &&
            srSrc.find("kMaxInstructionsPerCall = 30000000u") != std::string::npos &&
            srSrc.find("kMaxWallTimePerCall{ 5000 }") != std::string::npos;
        check(srPerfOk,
            "PP-10: scriptrunner raises CountHook step to 16384 with wall-clock check throttle while keeping 30M instruction & 5000ms wall-time guards");
    }

    // P2 #5: yd_lua_engine CachedLogFile sharing-violation avoidance & orphaned-inode (nNumberOfLinks == 0) recovery
    {
        wchar_t tempBase[MAX_PATH]{};
        GetTempPathW(MAX_PATH, tempBase);
        const std::filesystem::path logDir = std::filesystem::path(tempBase) /
            (L"portfix_lua_log_" + std::to_wstring(GetCurrentProcessId()));
        std::error_code ec;
        std::filesystem::remove_all(logDir, ec);
        std::filesystem::create_directories(logDir, ec);
        const std::filesystem::path logFile = logDir / L"lua.log";

        // 1) Open log handle like write_lua_log_line (FILE_APPEND_DATA + shareAll)
        HANDLE hCached = CreateFileW(
            logFile.c_str(),
            FILE_APPEND_DATA | FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        DWORD written = 0;
        const bool wrote1 = (hCached != INVALID_HANDLE_VALUE) &&
            WriteFile(hCached, "line1\n", 6, &written, nullptr) && written == 6;

        // Attempting storm_save_fn (GENERIC_WRITE + FILE_SHARE_READ only) while hCached is open hits ERROR_SHARING_VIOLATION;
        // closing hCached first resolves the sharing violation cleanly.
        HANDLE hConflict = CreateFileW(
            logFile.c_str(), GENERIC_WRITE | FILE_READ_ATTRIBUTES, FILE_SHARE_READ,
            nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        const DWORD conflictErr = (hConflict == INVALID_HANDLE_VALUE) ? GetLastError() : ERROR_SUCCESS;
        if (hConflict != INVALID_HANDLE_VALUE) CloseHandle(hConflict);
        const bool reproducedConflict = (hConflict == INVALID_HANDLE_VALUE && conflictErr == ERROR_SHARING_VIOLATION);

        if (hCached != INVALID_HANDLE_VALUE) {
            CloseHandle(hCached);
            hCached = INVALID_HANDLE_VALUE;
        }
        HANDLE hSaved = CreateFileW(
            logFile.c_str(), GENERIC_WRITE | FILE_READ_ATTRIBUTES, FILE_SHARE_READ,
            nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        const bool saveAfterCloseOk = (hSaved != INVALID_HANDLE_VALUE) &&
            WriteFile(hSaved, "saved", 5, &written, nullptr) && written == 5;
        if (hSaved != INVALID_HANDLE_VALUE) CloseHandle(hSaved);

        // 2) Reopen cached log handle, externally DeleteFileW -> GetFileInformationByHandle reports nNumberOfLinks == 0 -> close & reopen recreates file!
        hCached = CreateFileW(
            logFile.c_str(),
            FILE_APPEND_DATA | FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        BY_HANDLE_FILE_INFORMATION beforeDel{}, afterDel{};
        const bool linksBeforeOk = (hCached != INVALID_HANDLE_VALUE) &&
            GetFileInformationByHandle(hCached, &beforeDel) && beforeDel.nNumberOfLinks > 0;
        const bool extDeleted = (DeleteFileW(logFile.c_str()) != FALSE);
        const bool orphanDetected = (hCached != INVALID_HANDLE_VALUE) &&
            GetFileInformationByHandle(hCached, &afterDel) && afterDel.nNumberOfLinks == 0;
        if (hCached != INVALID_HANDLE_VALUE) {
            CloseHandle(hCached);
            hCached = INVALID_HANDLE_VALUE;
        }
        HANDLE hReopened = CreateFileW(
            logFile.c_str(),
            FILE_APPEND_DATA | FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        const bool reopenedOk = (hReopened != INVALID_HANDLE_VALUE) &&
            WriteFile(hReopened, "after_reopen\n", 13, &written, nullptr) && written == 13;
        if (hReopened != INVALID_HANDLE_VALUE) CloseHandle(hReopened);
        std::vector<uint8_t> finalBytes;
        const bool visibleOnDisk = ReadFileBytes(logFile.wstring(), finalBytes) &&
            std::string(reinterpret_cast<const char*>(finalBytes.data()), finalBytes.size()) == "after_reopen\n";
        std::filesystem::remove_all(logDir, ec);

        bool luaLogSrcOk = false;
        if (!mainCppBytes.empty()) {
            const std::string src(reinterpret_cast<const char*>(mainCppBytes.data()), mainCppBytes.size());
            luaLogSrcOk =
                src.find("close_cached_log_if_same_file(relPath);") != std::string::npos &&
                src.find("GetFileInformationByHandle(g_cached_log_file.hFile, &bhfi)") != std::string::npos &&
                src.find("bhfi.nNumberOfLinks > 0") != std::string::npos;
        }
        check(wrote1 && reproducedConflict && saveAfterCloseOk &&
              linksBeforeOk && extDeleted && orphanDetected &&
              reopenedOk && visibleOnDisk && luaLogSrcOk,
            "P2 #5: yd_lua_engine closes matching CachedLogFile before storm_save_fn and reopens when GetFileInformationByHandle detects nNumberOfLinks == 0");
    }

    // P2 #6: YDWEConfig expands relative MlScriptFolder into -scriptrunnerfolder argument
    {
        const std::wstring ydweCfgPath = LocateRepoFile(L"dllloader\\YDWEConfig\\main.cpp");
        std::vector<uint8_t> cfgBytes;
        bool ydweCfgOk = false;
        if (!ydweCfgPath.empty() && ReadFileBytes(ydweCfgPath, cfgBytes)) {
            const std::string cfgSrc(reinterpret_cast<const char*>(cfgBytes.data()), cfgBytes.size());
            const size_t posEnv = cfgSrc.find("SetEnvironmentVariableW(L\"scriptrunnerfolder\", folderPath.c_str());");
            const size_t posArg = (posEnv != std::string::npos)
                ? cfgSrc.find("cmdLine += L\" -scriptrunnerfolder \";", posEnv)
                : std::string::npos;
            if (posArg != std::string::npos) {
                const std::string window = cfgSrc.substr(posArg, 140u);
                ydweCfgOk =
                    window.find("QuoteArgument(folderPath)") != std::string::npos &&
                    window.find("QuoteArgument(Utf8ToWide(mlScriptFolder))") == std::string::npos;
            }
        }
        check(ydweCfgOk,
            "P2 #6: YDWEConfig passes expanded folderPath to -scriptrunnerfolder instead of raw relative MlScriptFolder");
    }
}

} // namespace PortFixLuaTests

void RunPortFixLuaTests(void (*check)(bool, const char*)) {
    if (!check) return;
    PortFixLuaTests::TestScriptRunnerFixes(check);
    PortFixLuaTests::TestSlkEngineFixes(check);
    PortFixLuaTests::TestYdLuaEngineBinaryAnd127aOffsets(check);
}
