#include <Windows.h>
#include <filesystem>
#include <chrono>
#include <cstring>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>
#include "../../dllloader/dllloader/GameOptReplay.cpp"

// Only the real save hook and an inert file callback run; no game is loaded.
Game::Game() {}
Game::~Game() {}
Game* GetGameInstance() { static Game value; return &value; }
Version Game::GetGameVersion() { return Version::v127a; }
DWORD Game::GetGameDllBase() { return 0; }
void Game::InlineHook(void*, void*, void*&) {}
Config::Config() { m_autoRep = true; }
Config::~Config() {}
Config* GetConfig() { static Config value; return &value; }
namespace fs = std::filesystem;
static int failures = 0, calls = 0;
static bool failSave = false, nwg = false, noWrite = false;
static std::string requested;
static std::string activePayload = "Warcraft III recorded game fixture";

static std::string EncodeW3gStatString(const std::vector<uint8_t>& decoded) {
    std::string out;
    size_t i = 0;
    while (i < decoded.size()) {
        size_t chunk = (std::min)(static_cast<size_t>(7), decoded.size() - i);
        uint8_t mask = 1u;
        uint8_t bytes[7]{};
        for (size_t j = 0; j < chunk; ++j) {
            uint8_t b = decoded[i + j];
            if ((b & 1u) != 0) {
                mask |= static_cast<uint8_t>(1u << (j + 1));
                bytes[j] = b;
            } else {
                bytes[j] = static_cast<uint8_t>(b + 1u);
            }
        }
        out.push_back(static_cast<char>(mask));
        for (size_t j = 0; j < chunk; ++j) {
            out.push_back(static_cast<char>(bytes[j]));
        }
        i += chunk;
    }
    out.push_back('\0');
    return out;
}

static std::string BuildSyntheticValidW3g(const std::string& mapRelPath) {
    // Build decoded StatString: 13 setting bytes + mapRelPath\0 + creator\0
    std::vector<uint8_t> statRaw(13, 0x01);
    statRaw.insert(statRaw.end(), mapRelPath.begin(), mapRelPath.end());
    statRaw.push_back(0);
    const std::string creator = "Creator";
    statRaw.insert(statRaw.end(), creator.begin(), creator.end());
    statRaw.push_back(0);
    const std::string encodedStat = EncodeW3gStatString(statRaw);

    // Build Block 0 uncompressed payload:
    // 4 unknown bytes + HostPlayer (0x00, id=1, "Host\0", ext=0x01, pad=0x00) + GameName ("Room\0") + 0x00 + encodedStat
    std::string block0Raw;
    block0Raw.append("\x00\x00\x00\x00", 4);
    block0Raw.push_back('\x00');
    block0Raw.push_back('\x01');
    block0Raw.append("Host", 4);
    block0Raw.push_back('\0');
    block0Raw.push_back('\x01');
    block0Raw.push_back('\x00');
    block0Raw.append("TestRoom", 8);
    block0Raw.push_back('\0');
    block0Raw.push_back('\0');
    block0Raw += encodedStat;

    // Wrap block0Raw in a Z_SYNC_FLUSH zlib stored block (0x78 0x01 + BFINAL=0 BTYPE=00 + len + ~len + data)
    const uint16_t rawLen = static_cast<uint16_t>(block0Raw.size());
    const uint16_t nlen = static_cast<uint16_t>(rawLen ^ 0xFFFFu);
    std::string zlibBlock;
    zlibBlock.push_back('\x78');
    zlibBlock.push_back('\x01');
    zlibBlock.push_back('\x00');
    zlibBlock.append(reinterpret_cast<const char*>(&rawLen), 2);
    zlibBlock.append(reinterpret_cast<const char*>(&nlen), 2);
    zlibBlock += block0Raw;

    const uint16_t compSize = static_cast<uint16_t>(zlibBlock.size());
    const uint16_t decompSize = rawLen;
    const uint32_t blockChecksum = 0;

    // 68-byte Warcraft III 1.27a .w3g header
    std::string header(68, '\0');
    std::memcpy(&header[0], "Warcraft III recorded game\x1A\x00", 28);
    const uint32_t hdrSize = 68;
    const uint32_t compFileSize = static_cast<uint32_t>(68 + 8 + zlibBlock.size());
    const uint32_t hdrVersion = 1;
    const uint32_t totalDecomp = rawLen;
    const uint32_t numBlocks = 1;
    const uint32_t verNumber = 10027;
    std::memcpy(&header[28], &hdrSize, 4);
    std::memcpy(&header[32], &compFileSize, 4);
    std::memcpy(&header[36], &hdrVersion, 4);
    std::memcpy(&header[40], &totalDecomp, 4);
    std::memcpy(&header[44], &numBlocks, 4);
    std::memcpy(&header[48], "PX3W", 4); // little-endian 'W3XP'
    std::memcpy(&header[52], &verNumber, 4);

    std::string blockHdr(8, '\0');
    std::memcpy(&blockHdr[0], &compSize, 2);
    std::memcpy(&blockHdr[2], &decompSize, 2);
    std::memcpy(&blockHdr[4], &blockChecksum, 4);

    return header + blockHdr + zlibBlock;
}

static void Check(bool passed, const char* name) {
    std::cout << (passed ? "PASS " : "FAIL ") << "N1 " << name << '\n';
    if (!passed) ++failures;
}
static int __fastcall SaveFixture(DWORD, DWORD, const char* path) {
    ++calls; requested = path ? path : "<null>";
    if (failSave || !path) return 0;
    if (noWrite) { SetLastError(321); return 1; }
    std::string output = path;
    if (nwg) output.replace(output.size() - 3, 3, "nwg");
    HANDLE file = CreateFileA(output.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return 0;
    std::string bytes = (nwg ? "platform wrapper" : "") + activePayload;
    DWORD written = 0;
    bool ok = WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) && written == bytes.size();
    CloseHandle(file); SetLastError(321); return ok ? 1 : 0;
}
static std::string Read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
static size_t Archives() {
    fs::path folder = L"Replay/WHReplay";
    return fs::is_directory(folder) ? static_cast<size_t>(std::distance(fs::directory_iterator(folder), fs::directory_iterator())) : 0;
}
static int Child() {
    const std::string& payload = activePayload;
    orgSaveRep = SaveFixture;
    calls = 0;
    Check(!fs::exists(L"Replay") && SaveRep(0, 0, "LastReplay.w3g") == 1 && Archives() == 1,
        "Round 14 creates missing Replay and Replay\\WHReplay directories automatically");
    fs::remove_all(L"Replay");
    fs::remove(L"LastReplay.w3g");
    fs::create_directories(L"Replay");
    calls = 0;
    Check(SaveRep(0, 0, "Replay\\LastReplay.w3g") == 1 && calls == 1 && requested == "Replay\\LastReplay.w3g",
        "saves the original relative request exactly once in ASCII and Unicode folders");
    Check(Read(L"Replay/LastReplay.w3g") == payload && Archives() == 1, "preserves LastReplay and archives identical bytes");
    fs::last_write_time(L"Replay/LastReplay.w3g", fs::file_time_type::clock::now() - std::chrono::hours(1));
    Check(SaveRep(0, 0, "Replay\\LastReplay.w3g") == 1 && Archives() == 2, "consecutive saves retain separate archives");
    const size_t prior = Archives(); failSave = true;
    Check(SaveRep(0, 0, "Replay\\LastReplay.w3g") == 0 && Archives() == prior, "original failure does not archive stale bytes");
    failSave = false;
    fs::remove_all(L"Replay/WHReplay");
    { std::ofstream blocked(L"Replay/WHReplay"); blocked << "not a directory"; }
    calls = 0;
    Check(SaveRep(0, 0, "Replay\\LastReplay.w3g") == 1 && calls == 1 && Read(L"Replay/LastReplay.w3g") == payload,
        "archive failure retains the successful original save");
    fs::remove(L"Replay/WHReplay");
    { std::ofstream older(L"Replay/LastReplay.w3g"); older << "older recording"; }
    fs::last_write_time(L"Replay/LastReplay.w3g", fs::file_time_type::clock::now() - std::chrono::hours(24)); nwg = true;
    Check(SaveRep(0, 0, "Replay\\LastReplay.w3g") == 1 && Read(L"Replay/LastReplay.nwg") == "platform wrapper" + payload && Archives() == 1 &&
        Read(L"Replay/LastReplay.w3g") == "older recording",
        "archives platform NWG while retaining its original file");
    if (fs::is_directory(L"Replay/WHReplay")) {
        for (const auto& entry : fs::directory_iterator(L"Replay/WHReplay"))
            Check(Read(entry.path()) == payload, "NWG archive starts at the Warcraft replay header");
    }
    fs::remove_all(L"Replay/WHReplay");
    fs::last_write_time(L"Replay/LastReplay.nwg", fs::file_time_type::clock::now() - std::chrono::hours(1));
    fs::last_write_time(L"Replay/LastReplay.w3g", fs::file_time_type::clock::now() + std::chrono::hours(24));
    calls = 0;
    int result = SaveRep(0, 0, "Replay\\LastReplay.w3g"); DWORD error = GetLastError();
    Check(result == 1 && error == 321 && calls == 1 && Archives() == 1, "new NWG is archived despite an old W3G with a future timestamp");
    if (fs::is_directory(L"Replay/WHReplay")) {
        for (const auto& entry : fs::directory_iterator(L"Replay/WHReplay"))
            Check(Read(entry.path()) == payload, "future-dated W3G never substitutes the previous match for the new NWG");
    }
    Check(Read(L"Replay/LastReplay.w3g") == "older recording" && Read(L"Replay/LastReplay.nwg") == "platform wrapper" + payload,
        "source selection preserves both original recordings");
    fs::remove_all(L"Replay/WHReplay");
    fs::last_write_time(L"Replay/LastReplay.nwg", fs::file_time_type::clock::now() + std::chrono::hours(48));
    { std::ofstream stale(L"Replay/LastReplay.nwg"); stale << "platform wrapperWarcraft III recorded game STALE"; }
    fs::last_write_time(L"Replay/LastReplay.nwg", fs::file_time_type::clock::now() + std::chrono::hours(48));
    nwg = false;
    Check(SaveRep(0, 0, "Replay\\LastReplay.w3g") == 1 && Archives() == 1, "new W3G is archived despite a future-dated stale NWG");
    for (const auto& entry : fs::directory_iterator(L"Replay/WHReplay"))
        Check(Read(entry.path()) == payload, "unchanged NWG cannot replace the newly saved W3G");
    const size_t saved = Archives(); noWrite = true;
    result = SaveRep(0, 0, "Replay\\LastReplay.w3g"); error = GetLastError();
    Check(result == 1 && error == 321 && Archives() == saved, "successful callback without a changed recording does not archive stale files");
    noWrite = false;
    nwg = false; calls = 0;
    Check(SaveRep(0, 0, "Replay\\Manual.w3g") == 1 && calls == 1 && requested == "Replay\\Manual.w3g", "manual saves retain their original behavior");
    { std::ofstream wrapper(L"Replay/boundary.nwg", std::ios::binary); wrapper << std::string(4090, 'x') << payload; }
    Check(CheckNwgReplay(L"Replay/boundary.nwg", L"Replay/boundary.w3g") && Read(L"Replay/boundary.w3g") == payload,
        "NWG header scanning handles a header across read boundaries");
    Check(!CheckNwgReplay(L"Replay/boundary.nwg", L"Replay/boundary.w3g") && Read(L"Replay/boundary.w3g") == payload,
        "NWG conversion does not overwrite an existing recording");
    { std::ofstream invalid(L"Replay/invalid.nwg"); invalid << "not a replay"; }
    Check(!CheckNwgReplay(L"Replay/invalid.nwg", L"Replay/invalid.w3g") && !fs::exists(L"Replay/invalid.w3g"),
        "invalid NWG does not create a partial archive");
    Check(ExtendedReplayPath(L"\\\\.\\C:\\Replay\\LastReplay.w3g") == L"\\\\.\\C:\\Replay\\LastReplay.w3g" &&
          ExtendedReplayPath(L"\\\\?\\C:\\Replay\\LastReplay.w3g") == L"\\\\?\\C:\\Replay\\LastReplay.w3g",
        "Round 15 ExtendedReplayPath preserves \\\\.\\ and \\\\?\\ device prefixes without corrupting into \\\\?\\UNC\\.");

    // Round 22: Verify real .w3g & .nwg Block 0 StatString map leaf extraction, WC3 color code stripping, and filename sanitization
    fs::remove_all(L"Replay/WHReplay");
    fs::remove(L"Replay/LastReplay.w3g");
    fs::remove(L"Replay/LastReplay.nwg");
    const std::string richReplay = BuildSyntheticValidW3g(u8"Maps\\Download\\|cffffcc00守衛劍閣:終極版?v2|r.w3x");
    activePayload = richReplay;
    nwg = false;
    Check(SaveRep(0, 0, "Replay\\LastReplay.w3g") == 1 && Archives() == 1,
        "Round 22 archives valid .w3g with zlib Block 0 StatString");
    bool matchedW3gMapName = false;
    for (const auto& entry : fs::directory_iterator(L"Replay/WHReplay")) {
        const std::wstring fname = entry.path().filename().wstring();
        if (fname.find(L"_守衛劍閣_終極版_v2.w3g") != std::wstring::npos && Read(entry.path()) == richReplay) {
            matchedW3gMapName = true;
        }
    }
    Check(matchedW3gMapName, "Round 22 .w3g archive filename includes sanitized UTF-8 map name with WC3 color codes stripped");

    fs::remove_all(L"Replay/WHReplay");
    nwg = true;
    Check(SaveRep(0, 0, "Replay\\LastReplay.w3g") == 1 && Archives() == 1,
        "Round 22 archives valid platform .nwg with zlib Block 0 StatString");
    bool matchedNwgMapName = false;
    for (const auto& entry : fs::directory_iterator(L"Replay/WHReplay")) {
        const std::wstring fname = entry.path().filename().wstring();
        if (fname.find(L"_守衛劍閣_終極版_v2.w3g") != std::wstring::npos && Read(entry.path()) == richReplay) {
            matchedNwgMapName = true;
        }
    }
    Check(matchedNwgMapName, "Round 22 .nwg archive filename includes sanitized UTF-8 map name and strips platform wrapper");
    nwg = false;
    activePayload = "Warcraft III recorded game fixture";

    // Round 24: Verify reserved device stem with dot ("CON.v2"), UTF-16 surrogate boundary truncation, and 0-byte empty save guard
    Check(SanitizeReplayMapLeafName(L"Maps\\CON.v2.w3x") == L"_CON.v2" &&
          SanitizeReplayMapLeafName(L"Maps\\LPT1.test.w3m") == L"_LPT1.test",
        "Round 24 SanitizeReplayMapLeafName prefixes Windows reserved device stems even when followed by dot");
    std::wstring surrogateInput(47, L'A');
    surrogateInput.push_back(0xD83D); // high surrogate at index 47
    surrogateInput.push_back(0xDE80); // low surrogate at index 48 (beyond 48-wchar cap)
    const std::wstring surrogateCleaned = SanitizeReplayMapLeafName(surrogateInput + L".w3x");
    Check(surrogateCleaned.size() == 47 && !(surrogateCleaned.back() >= 0xD800 && surrogateCleaned.back() <= 0xDBFF),
        "Round 24 SanitizeReplayMapLeafName never leaves a dangling UTF-16 high surrogate at 48-unit truncation boundary");
    fs::remove_all(L"Replay/WHReplay");
    fs::remove(L"Replay/LastReplay.w3g");
    activePayload.clear(); // 0-byte empty file written by aborted save
    Check(SaveRep(0, 0, "Replay\\LastReplay.w3g") == 1 && Archives() == 0,
        "Round 24 RecordingChanged skips archiving 0-byte empty LastReplay.w3g stubs");
    activePayload = "Warcraft III recorded game fixture";

    return failures ? 1 : 0;
}
int wmain(int argc, wchar_t**) {
    if (argc > 1) return Child();
    wchar_t executable[32768]{}; GetModuleFileNameW(nullptr, executable, 32768);
    wchar_t temp[32768]{}; GetTempPathW(32768, temp);
    fs::path root = fs::path(temp) / (L"WC3-replay-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
    for (const wchar_t* name : { L"ascii", L"unicode-測試" }) {
        fs::path folder = root / name; fs::create_directories(folder);
        fs::path copy = folder / L"ReplayTests.exe"; fs::copy_file(executable, copy);
        std::wstring command = L"\"" + copy.wstring() + L"\" --child";
        STARTUPINFOW startup{}; startup.cb = sizeof(startup); PROCESS_INFORMATION process{};
        SECURITY_ATTRIBUTES attributes{sizeof(attributes), nullptr, TRUE};
        fs::path log = folder / L"result.log";
        HANDLE output = CreateFileW(log.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &attributes, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        startup.dwFlags = STARTF_USESTDHANDLES; startup.hStdOutput = startup.hStdError = output;
        startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
        bool started = CreateProcessW(copy.c_str(), command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, folder.c_str(), &startup, &process);
        Check(started, "starts only the owned replay fixture");
        if (started) {
            DWORD exit = 1;
            if (WaitForSingleObject(process.hProcess, 10000) == WAIT_OBJECT_0) GetExitCodeProcess(process.hProcess, &exit);
            else TerminateProcess(process.hProcess, 1);
            CloseHandle(process.hThread); CloseHandle(process.hProcess);
            Check(exit == 0, name[0] == L'a' ? "ASCII replay suite" : "Unicode replay suite");
        }
        CloseHandle(output); std::cout << Read(log);
    }
    fs::remove_all(root); return failures ? 1 : 0;
}
