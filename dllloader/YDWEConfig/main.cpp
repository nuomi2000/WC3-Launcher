#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>
#include "../common/WinString.h"

namespace {

std::wstring Trim(const std::wstring& s) { return wc3_common::TrimAndUnquote<wchar_t>(s); }
std::wstring Utf8ToWide(const std::string& utf8) { return wc3_common::Utf8OrAcpToWide(utf8); }
std::string WideToUtf8(const std::wstring& wide) { return wc3_common::WideToUtf8(wide); }

bool EqualsIgnoreCase(const std::wstring& a, const std::wstring& b) {
    return a.size() == b.size() && _wcsnicmp(a.c_str(), b.c_str(), a.size()) == 0;
}

bool EndsWithIgnoreCase(const std::wstring& s, const std::wstring& suffix) {
    return s.size() >= suffix.size() &&
           _wcsnicmp(s.c_str() + (s.size() - suffix.size()), suffix.c_str(), suffix.size()) == 0;
}

bool PathAttrMatches(const std::wstring& path, bool wantDir) {
    if (path.empty()) return false;
    const DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (((attr & FILE_ATTRIBUTE_DIRECTORY) != 0) == wantDir);
}
bool FileExists(const std::wstring& path) { return PathAttrMatches(path, false); }
bool DirectoryExists(const std::wstring& path) { return PathAttrMatches(path, true); }

std::wstring GetParentDir(const std::wstring& path) {
    size_t end = path.size();
    while (end > 0 && (path[end - 1] == L'\\' || path[end - 1] == L'/')) --end;
    if (end == 0) return {};
    const size_t pos = path.find_last_of(L"\\/", end - 1);
    if (pos == std::wstring::npos) return {};
    if (pos == 0) return L"\\";
    if (pos == 2 && path[1] == L':') return path.substr(0, 2) + L'\\';
    return path.substr(0, pos);
}

std::wstring CombinePath(const std::wstring& dir, const std::wstring& rel) {
    if (dir.empty()) return rel;
    if (rel.empty()) return dir;
    if ((rel.size() >= 2 && rel[1] == L':') || rel[0] == L'\\' || rel[0] == L'/') return rel;
    return (dir.back() == L'\\' || dir.back() == L'/') ? (dir + rel) : (dir + L'\\' + rel);
}

std::wstring GetModulePath() {
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        const DWORD len = GetModuleFileNameW(nullptr, &buf[0], static_cast<DWORD>(buf.size()));
        if (len == 0) return {};
        if (len < buf.size() - 1) { buf.resize(len); return buf; }
        buf.resize(buf.size() * 2);
    }
}

struct IniEntry { std::string section, key, value; };
using IniTable = std::vector<IniEntry>;

IniTable ParseIniFile(const std::wstring& path) {
    IniTable table;
    wc3_common::ParseSimpleIniFile(path, [&](const std::string& sec, const std::string& key, const std::string& val) {
        for (auto& e : table) {
            if (e.section == sec && e.key == key) { e.value = val; return; }
        }
        table.push_back({ sec, key, val });
    });
    return table;
}

std::string GetIniValue(const IniTable& table, const std::string& section, const std::string& key, const std::string& defaultVal = "") {
    for (const auto& e : table) {
        if (e.section == section && e.key == key) return e.value;
    }
    return defaultVal;
}

std::wstring QuoteArgumentAlways(const std::wstring& arg) {
    std::wstring quoted = L"\"";
    for (size_t i = 0; ; ++i) {
        size_t bs = 0;
        while (i < arg.size() && arg[i] == L'\\') { ++bs; ++i; }
        if (i == arg.size()) { quoted.append(bs * 2, L'\\'); break; }
        if (arg[i] == L'"') { quoted.append(bs * 2 + 1, L'\\'); quoted.push_back(L'"'); }
        else { quoted.append(bs, L'\\'); quoted.push_back(arg[i]); }
    }
    quoted.push_back(L'"');
    return quoted;
}

std::wstring QuoteArgument(const std::wstring& arg) {
    return (!arg.empty() && arg.find_first_of(L" \t\"") == std::wstring::npos) ? arg : QuoteArgumentAlways(arg);
}

std::wstring ExpandRegStringIfNeeded(const std::wstring& raw, DWORD type) {
    if (type != REG_EXPAND_SZ || raw.empty()) return raw;
    const DWORD needed = ExpandEnvironmentStringsW(raw.c_str(), nullptr, 0);
    if (needed == 0) return raw;
    std::wstring expanded(needed, L'\0');
    const DWORD written = ExpandEnvironmentStringsW(raw.c_str(), &expanded[0], needed);
    if (written == 0 || written > needed) return raw;
    if (!expanded.empty() && expanded.back() == L'\0') expanded.pop_back();
    return expanded;
}

std::wstring ReadHkcuStringValue(const wchar_t* subKey, const wchar_t* valueName) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, subKey, 0, KEY_READ, &hKey) != ERROR_SUCCESS) return {};
    wchar_t buf[MAX_PATH * 2] = {};
    DWORD cbData = sizeof(buf) - sizeof(wchar_t), type = 0;
    const LSTATUS st = RegQueryValueExW(hKey, valueName, nullptr, &type, reinterpret_cast<LPBYTE>(buf), &cbData);
    RegCloseKey(hKey);
    if (st != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ)) return {};
    return Trim(ExpandRegStringIfNeeded(std::wstring(buf), type));
}

std::wstring ReadInstallPathFromRegistry() {
    std::wstring res = ReadHkcuStringValue(L"Software\\Blizzard Entertainment\\Warcraft III", L"InstallPath");
    if (res.size() == 2 && res[1] == L':') res.push_back(L'\\');
    return res;
}

std::wstring ReadTestMapCopyLocationFromRegistry() {
    std::wstring val = ReadHkcuStringValue(L"Software\\Blizzard Entertainment\\WorldEdit", L"Test Map - Copy Location");
    return val.empty() ? std::wstring(L"Maps\\Test\\WorldEditTestMap") : val;
}

std::wstring ToFullPathOrEmpty(const std::wstring& p) {
    const DWORD needed = GetFullPathNameW(p.c_str(), 0, nullptr, nullptr);
    if (needed <= 1) return {};
    std::wstring full(needed, L'\0');
    const DWORD written = GetFullPathNameW(p.c_str(), needed, &full[0], nullptr);
    if (written == 0 || written >= needed) return {};
    full.resize(written);
    return full;
}

bool IsSafeRelativeSubpathWithin(const std::wstring& baseDir, const std::wstring& relCandidate, std::wstring* outFullPath) {
    if (baseDir.empty() || relCandidate.empty() ||
        relCandidate[0] == L'\\' || relCandidate[0] == L'/' ||
        (relCandidate.size() >= 2 && relCandidate[1] == L':')) {
        return false;
    }
    std::wstring basePrefix = ToFullPathOrEmpty(baseDir);
    if (basePrefix.empty()) return false;
    if (basePrefix.back() != L'\\' && basePrefix.back() != L'/') basePrefix.push_back(L'\\');
    const std::wstring fullTarget = ToFullPathOrEmpty(CombinePath(baseDir, relCandidate));
    if (fullTarget.size() <= basePrefix.size() || _wcsnicmp(fullTarget.c_str(), basePrefix.c_str(), basePrefix.size()) != 0) {
        return false;
    }
    if (outFullPath) *outFullPath = fullTarget;
    return true;
}

void EnsureDirectoryRecursive(const std::wstring& dirPath) {
    if (dirPath.empty() || DirectoryExists(dirPath)) return;
    const std::wstring parent = GetParentDir(dirPath);
    if (!parent.empty() && parent != dirPath) EnsureDirectoryRecursive(parent);
    CreateDirectoryW(dirPath.c_str(), nullptr);
}

std::wstring GetFileExtension(const std::wstring& path) {
    const size_t slash = path.find_last_of(L"\\/");
    const size_t dot = path.find_last_of(L'.');
    return (dot == std::wstring::npos || (slash != std::wstring::npos && dot < slash)) ? std::wstring() : path.substr(dot);
}

void WriteUserLocalToRegistry(const std::string& utf8UserName) {
    if (utf8UserName.empty()) return;
    HKEY hKey = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Blizzard Entertainment\\Warcraft III\\String", 0, nullptr,
                        REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &hKey, nullptr) == ERROR_SUCCESS) {
        RegSetValueExW(hKey, L"userlocal", 0, REG_BINARY,
                       reinterpret_cast<const BYTE*>(utf8UserName.c_str()),
                       static_cast<DWORD>(utf8UserName.size() + 1));
        RegCloseKey(hKey);
    }
}

void ClearReadOnlyAttr(const std::wstring& path) {
    const DWORD attr = GetFileAttributesW(path.c_str());
    if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_READONLY) != 0) {
        SetFileAttributesW(path.c_str(), attr & ~FILE_ATTRIBUTE_READONLY);
    }
}

bool CopyFileOverwriteReadOnly(const std::wstring& src, const std::wstring& dst) {
    const std::wstring fullSrc = ToFullPathOrEmpty(src);
    const std::wstring fullDst = ToFullPathOrEmpty(dst);
    if (!fullSrc.empty() && !fullDst.empty() && _wcsicmp(fullSrc.c_str(), fullDst.c_str()) == 0 && FileExists(dst)) {
        ClearReadOnlyAttr(dst);
        return true;
    }
    ClearReadOnlyAttr(dst);
    if (!CopyFileW(src.c_str(), dst.c_str(), FALSE)) return false;
    ClearReadOnlyAttr(dst);
    return true;
}

bool LaunchViaWin32Fallback(
    const std::wstring& war3Exe, const std::wstring& commandLine,
    const std::wstring& war3Dir, const std::wstring& ydLoaderDll) {
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> mutableCmd(commandLine.begin(), commandLine.end());
    mutableCmd.push_back(L'\0');

    const bool hasLoader = !ydLoaderDll.empty() && FileExists(ydLoaderDll);
    if (!CreateProcessW(war3Exe.c_str(), mutableCmd.data(), nullptr, nullptr, FALSE,
                        CREATE_DEFAULT_ERROR_MODE | (hasLoader ? CREATE_SUSPENDED : 0),
                        nullptr, war3Dir.c_str(), &si, &pi)) {
        return false;
    }

    if (hasLoader) {
        bool injected = false;
        const size_t bytes = (ydLoaderDll.size() + 1) * sizeof(wchar_t);
        if (void* remoteBuf = VirtualAllocEx(pi.hProcess, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE)) {
            bool safeToFree = true;
            SIZE_T written = 0;
            HMODULE hKernel32 = GetModuleHandleW(L"kernel32.dll");
            auto pLoadLibraryW = reinterpret_cast<LPTHREAD_START_ROUTINE>(
                hKernel32 ? GetProcAddress(hKernel32, "LoadLibraryW") : nullptr);
            if (pLoadLibraryW && WriteProcessMemory(pi.hProcess, remoteBuf, ydLoaderDll.c_str(), bytes, &written) && written == bytes) {
                if (HANDLE hThread = CreateRemoteThread(pi.hProcess, nullptr, 0, pLoadLibraryW, remoteBuf, 0, nullptr)) {
                    if (WaitForSingleObject(hThread, 10000) == WAIT_OBJECT_0) {
                        DWORD remoteExit = 0;
                        injected = GetExitCodeThread(hThread, &remoteExit) && remoteExit != 0;
                    } else {
                        safeToFree = false;
                    }
                    CloseHandle(hThread);
                }
            }
            if (safeToFree) VirtualFreeEx(pi.hProcess, remoteBuf, 0, MEM_RELEASE);
        }
        if (!injected) {
            TerminateProcess(pi.hProcess, 1);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            return false;
        }
        ResumeThread(pi.hThread);
    }

    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

std::wstring ResolveLoadFileArg(const std::wstring& loadFileArg, const std::wstring& callerCwd, const std::wstring& war3Dir) {
    auto toFullOrKeep = [](const std::wstring& cand) -> std::wstring {
        std::wstring full = ToFullPathOrEmpty(cand);
        return full.empty() ? cand : full;
    };
    std::wstring resolved = loadFileArg;
    auto tryCand = [&](const std::wstring& raw) -> bool {
        std::wstring full = toFullOrKeep(raw);
        if (!FileExists(full)) return false;
        resolved = std::move(full);
        return true;
    };

    const bool startsSlash = loadFileArg[0] == L'\\' || loadFileArg[0] == L'/';
    const bool isUnc = loadFileArg.size() >= 2 && startsSlash && (loadFileArg[1] == L'\\' || loadFileArg[1] == L'/');
    const bool hasDrive = loadFileArg.size() >= 2 && loadFileArg[1] == L':';
    const bool isDriveRel = hasDrive && (loadFileArg.size() < 3 || (loadFileArg[2] != L'\\' && loadFileArg[2] != L'/'));

    if (!startsSlash && !hasDrive) {
        if (!(!callerCwd.empty() && tryCand(CombinePath(callerCwd, loadFileArg)))) {
            tryCand(CombinePath(war3Dir, loadFileArg));
        }
    } else if (startsSlash && !isUnc) {
        bool found = (callerCwd.size() >= 2 && callerCwd[1] == L':' && tryCand(callerCwd.substr(0, 2) + loadFileArg)) ||
                     tryCand(loadFileArg);
        if (!found) {
            size_t i = 0;
            while (i < loadFileArg.size() && (loadFileArg[i] == L'\\' || loadFileArg[i] == L'/')) ++i;
            if (i < loadFileArg.size()) tryCand(CombinePath(war3Dir, loadFileArg.substr(i)));
        }
    } else if (isDriveRel) {
        const wchar_t argDrive = static_cast<wchar_t>(towupper(loadFileArg[0]));
        const std::wstring rest = loadFileArg.substr(2);
        auto tryDriveDir = [&](const std::wstring& dir) {
            return dir.size() >= 2 && dir[1] == L':' &&
                   static_cast<wchar_t>(towupper(dir[0])) == argDrive &&
                   tryCand(CombinePath(dir, rest));
        };
        if (!tryDriveDir(callerCwd) && !tryDriveDir(war3Dir)) tryCand(loadFileArg);
    } else {
        resolved = toFullOrKeep(loadFileArg);
    }
    return resolved;
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int) {
    const auto args = wc3_common::TokenizeWideCommandLine(GetCommandLineW());
    bool launchWar3 = false;
    std::wstring loadFileArg;
    std::vector<std::wstring> extraArgs;

    for (size_t i = 1; i < args.size(); ++i) {
        if (EqualsIgnoreCase(args[i], L"-launchwar3")) launchWar3 = true;
        else if (EqualsIgnoreCase(args[i], L"-loadfile") && i + 1 < args.size()) loadFileArg = args[++i];
        else extraArgs.push_back(args[i]);
    }

    if (!launchWar3) {
        const std::wstring capturePath = wc3_common::ReadWideEnvVar(L"WC3_LAUNCH_CAPTURE_FILE");
        if (!capturePath.empty()) {
            const std::wstring scriptDir = wc3_common::ReadWideEnvVar(L"scriptrunnerfolder");
            const std::wstring kkweDir = wc3_common::ReadWideEnvVar(L"kkwe");
            HMODULE hYdLoader = GetModuleHandleW(L"yd_loader.dll");
            bool ydLoaderCfgParsed = false;
            if (hYdLoader) {
                auto fnIsConfigParsed = reinterpret_cast<uint8_t(__cdecl*)()>(GetProcAddress(hYdLoader, "IsConfigParsed"));
                if (fnIsConfigParsed) {
                    ydLoaderCfgParsed = fnIsConfigParsed() == 1;
                } else {
                    const auto* legacyFlag = reinterpret_cast<const uint8_t*>(reinterpret_cast<uintptr_t>(hYdLoader) + 0x1557A);
                    if (wc3_common::IsCommittedReadableInModule(legacyFlag, hYdLoader, 1u)) {
                        ydLoaderCfgParsed = (*legacyFlag == 1);
                    }
                }
            }
            const std::string report =
                "CMD=" + WideToUtf8(GetCommandLineW()) + "\n"
                "SCRIPTRUNNER=" + WideToUtf8(scriptDir) + "\n"
                "KKWE=" + WideToUtf8(kkweDir) + "\n"
                "YDLOADER=" + (hYdLoader ? "1" : "0") + "\n"
                "YDLOADER_CFG=" + (ydLoaderCfgParsed ? "1" : "0") + "\n";
            HANDLE hOut = CreateFileW(capturePath.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (hOut != INVALID_HANDLE_VALUE) {
                DWORD written = 0;
                WriteFile(hOut, report.data(), static_cast<DWORD>(report.size()), &written, nullptr);
                CloseHandle(hOut);
            }
        }
        return 0;
    }

    std::wstring callerCwd;
    if (const DWORD needed = GetCurrentDirectoryW(0, nullptr); needed > 1) {
        std::wstring buf(needed, L'\0');
        const DWORD written = GetCurrentDirectoryW(needed, &buf[0]);
        if (written > 0 && written < needed) { buf.resize(written); callerCwd = std::move(buf); }
    }

    const std::wstring binDir = GetParentDir(GetModulePath());
    const std::wstring ydweRoot = GetParentDir(binDir);
    std::wstring war3Dir = GetParentDir(ydweRoot);
    std::wstring war3Exe = CombinePath(war3Dir, L"war3.exe");
    auto tryWar3Dir = [&](const std::wstring& dir) {
        if (FileExists(war3Exe) || dir.empty()) return;
        const std::wstring cand = CombinePath(dir, L"war3.exe");
        if (FileExists(cand)) { war3Dir = dir; war3Exe = cand; }
    };
    tryWar3Dir(callerCwd);
    tryWar3Dir(ReadInstallPathFromRegistry());
    if (!FileExists(war3Exe)) return 1;

    wc3_common::PrependToPathEnv(binDir);
    SetCurrentDirectoryW(war3Dir.c_str());

    const IniTable cfg = ParseIniFile(CombinePath(binDir, L"EverConfig.cfg"));
    const std::string userName = GetIniValue(cfg, "MapTest", "UserName");
    if (!userName.empty()) {
        const std::wstring wideUser = Utf8ToWide(userName);
        WriteUserLocalToRegistry(wideUser.empty() ? userName : WideToUtf8(wideUser));
    }

    std::wstring cmdLine = QuoteArgumentAlways(war3Exe);
    const std::string launchWindowed = GetIniValue(cfg, "MapTest", "LaunchWindowed", "1");
    if (launchWindowed.empty() || launchWindowed != "0") cmdLine += L" -window";
    if (_stricmp(GetIniValue(cfg, "MapTest", "LaunchRenderingEngine").c_str(), "OpenGL") == 0) cmdLine += L" -opengl";
    const std::string launchFastLoad = GetIniValue(cfg, "MapTest", "LaunchFastLoad", "0");
    if (!launchFastLoad.empty() && launchFastLoad != "0") cmdLine += L" -fastload";

    const std::string enableMlScript = GetIniValue(cfg, "MapTest", "EnableMlScript", "0");
    const std::string mlScriptFolder = GetIniValue(cfg, "MapTest", "MlScriptFolder");
    if (!enableMlScript.empty() && enableMlScript != "0" && !mlScriptFolder.empty()) {
        const std::wstring folderPath = CombinePath(ydweRoot, Utf8ToWide(mlScriptFolder));
        SetEnvironmentVariableW(L"scriptrunnerfolder", folderPath.c_str());
        cmdLine += L" -scriptrunnerfolder ";
        cmdLine += QuoteArgument(folderPath);
    }

    const std::string virtualPath = GetIniValue(cfg, "MapTest", "VirtualPath");
    if (!virtualPath.empty()) {
        cmdLine += L" -vpath ";
        cmdLine += QuoteArgument(Utf8ToWide(virtualPath));
    }

    if (!loadFileArg.empty()) {
        const std::wstring resolvedLoad = ResolveLoadFileArg(loadFileArg, callerCwd, war3Dir);
        if (EndsWithIgnoreCase(resolvedLoad, L".w3g")) {
            const std::wstring replayDir = CombinePath(war3Dir, L"replay");
            EnsureDirectoryRecursive(replayDir);
            if (CopyFileOverwriteReadOnly(resolvedLoad, CombinePath(replayDir, L"LastReplay.w3g"))) {
                cmdLine += L" -loadfile \"replay\\LastReplay.w3g\"";
            } else {
                cmdLine += L" -loadfile ";
                cmdLine += QuoteArgument(resolvedLoad);
            }
        } else if (FileExists(resolvedLoad) &&
                   (EndsWithIgnoreCase(resolvedLoad, L".w3x") ||
                    EndsWithIgnoreCase(resolvedLoad, L".w3m") ||
                    EndsWithIgnoreCase(resolvedLoad, L".w3n"))) {
            const std::wstring ext = GetFileExtension(resolvedLoad);
            std::wstring testMapRel = ReadTestMapCopyLocationFromRegistry() + ext;
            std::wstring targetFull;
            if (!IsSafeRelativeSubpathWithin(war3Dir, testMapRel, &targetFull)) {
                testMapRel = std::wstring(L"Maps\\Test\\WorldEditTestMap") + ext;
                targetFull = CombinePath(war3Dir, testMapRel);
            }
            EnsureDirectoryRecursive(GetParentDir(targetFull));
            cmdLine += L" -loadfile ";
            cmdLine += CopyFileOverwriteReadOnly(resolvedLoad, targetFull)
                ? QuoteArgumentAlways(testMapRel) : QuoteArgument(resolvedLoad);
        } else {
            cmdLine += L" -loadfile ";
            cmdLine += QuoteArgument(FileExists(resolvedLoad) ? resolvedLoad : loadFileArg);
        }
    }

    for (const std::wstring& extra : extraArgs) {
        cmdLine.push_back(L' ');
        cmdLine += QuoteArgument(extra);
    }

    if (GetIniValue(cfg, "War3Patch", "Option", "0") == "2") {
        const std::string patchDirName = GetIniValue(cfg, "War3Patch", "DirName");
        if (!patchDirName.empty()) {
            const std::wstring wideDirName = Utf8ToWide(patchDirName);
            std::wstring patchDir = CombinePath(CombinePath(ydweRoot, L"share\\patch"), wideDirName);
            if (!DirectoryExists(patchDir) && !war3Dir.empty()) {
                const std::wstring fallbackPatchDir = CombinePath(CombinePath(war3Dir, L"war3launch\\share\\patch"), wideDirName);
                if (DirectoryExists(fallbackPatchDir)) patchDir = fallbackPatchDir;
            }
            if (DirectoryExists(patchDir)) SetEnvironmentVariableW(L"kkwe", patchDir.c_str());
        }
    }

    const std::wstring ydLoaderDll = CombinePath(ydweRoot, L"plugin\\warcraft3\\yd_loader.dll");
    if (!ydweRoot.empty()) {
        cmdLine += L" -kkwe ";
        cmdLine += QuoteArgumentAlways(ydweRoot);
    }
    return LaunchViaWin32Fallback(war3Exe, cmdLine, war3Dir, ydLoaderDll) ? 0 : 1;
}
