#include "AssistIntegration.h"
#include "AssistSourceRuntime.h"
#include <vector>
#include <array>
#include <algorithm>
#include <utility>

namespace WfeIntegration {
namespace {
HMODULE g_resources = nullptr;
std::wstring g_gameDirectory;
struct Resource { const void* bytes; DWORD size; };
Resource ReadResource(HMODULE module, WORD id) {
    HRSRC info = FindResourceW(module, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10));
    if (!info) return {};
    return { LockResource(LoadResource(module, info)), SizeofResource(module, info) };
}
std::string Trim(const std::string& text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    return text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}
std::string Upper(std::string text) {
    for (char& c : text) if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
    return text;
}
using Labels = std::vector<std::pair<std::string, std::string>>;
Labels ParseLabels(const std::string& text) {
    Labels result;
    std::istringstream lines(text);
    std::string line;
    bool section = false;
    while (std::getline(lines, line)) {
        line = Trim(line);
        if (line.empty() || line.front() == ';' || line.front() == '#') continue;
        if (line.front() == '[') { section = Upper(line) == "[LOCALISATION]"; continue; }
        const auto equal = line.find('=');
        if (!section || equal == std::string::npos) continue;
        auto key = Upper(Trim(line.substr(0, equal)));
        auto value = Trim(line.substr(equal + 1));
        if (!key.empty() && !value.empty() && value.size() <= 2048)
            result.emplace_back(std::move(key), std::move(value));
    }
    return result;
}
std::string ReadLanguage(const std::wstring& path) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE) return {};
    LARGE_INTEGER size{};
    BY_HANDLE_FILE_INFORMATION info{};
    std::string text;
    if (GetFileInformationByHandle(file, &info) && !(info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) &&
        GetFileSizeEx(file, &size) && size.QuadPart > 0 && size.QuadPart <= 65536) {
        text.resize(static_cast<size_t>(size.QuadPart));
        DWORD read = 0;
        if (!ReadFile(file, text.data(), static_cast<DWORD>(text.size()), &read, nullptr) || read != text.size()) text.clear();
    }
    CloseHandle(file);
    if (text.compare(0, 3, "\xEF\xBB\xBF") == 0) text.erase(0, 3);
    if (text.empty() || text.find('\0') != std::string::npos ||
        !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), nullptr, 0)) return {};
    return text;
}
std::string Localisation(const Resource& defaults, const std::wstring& gameDirectory) {
    std::string text(static_cast<const char*>(defaults.bytes), defaults.size);
    if (gameDirectory.empty()) return text;
    auto labels = ParseLabels(text);
    for (const auto* relative : {L"\\Mods\\Localisation.ini", L"\\Localisation.ini"}) {
        // Reject a linked Mods directory as well as linked files; language import stays read-only.
        if (relative[1] == L'M') {
            const auto attributes = GetFileAttributesW((gameDirectory + L"\\Mods").c_str());
            if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) continue;
        }
        bool changed = false;
        for (const auto& item : ParseLabels(ReadLanguage(gameDirectory + relative)))
            for (auto& label : labels) if (label.first == item.first) { label.second = item.second; changed = true; break; }
        if (changed) {
            std::string merged = "[LOCALISATION]\r\n";
            for (const auto& label : labels) merged += label.first + " = " + label.second + "\r\n";
            return merged;
        }
    }
    return text;
}
bool SupportedGame() {
    HMODULE game = GetModuleHandleW(L"Game.dll");
    if (!game) return false;
    wchar_t path[32768]{};
    DWORD length = GetModuleFileNameW(game, path, _countof(path));
    if (!length || length >= _countof(path)) return false;
    DWORD ignored = 0;
    DWORD size = GetFileVersionInfoSizeW(path, &ignored);
    if (!size || size > 1024 * 1024) return false;
    std::vector<unsigned char> bytes(size);
    if (!GetFileVersionInfoW(path, 0, size, bytes.data())) return false;
    VS_FIXEDFILEINFO* version = nullptr; UINT count = 0;
    return VerQueryValueW(bytes.data(), L"\\", reinterpret_cast<void**>(&version), &count) &&
        count >= sizeof(*version) && version->dwSignature == 0xFEEF04BD &&
        version->dwFileVersionMS == MAKELONG(27, 1) && version->dwFileVersionLS == MAKELONG(52240, 0);
}
}

bool CanInitialize() {
    return SupportedGame() && !GetModuleHandleW(L"WFEDll.dll") && !GetModuleHandleW(L"WFE.mix");
}

const char* LoadLabels(HMODULE resources, const std::wstring& gameDirectory, WfeSourceTooltips::Labels& labels) {
    labels.clear();
    if (!resources) return "Source game-assistance translation module missing";
    const auto resource = ReadResource(resources, 5103);
    if (!resource.bytes || !resource.size || resource.size > 65536)
        return "Source game-assistance translations missing";
    for (const auto& item : ParseLabels(Localisation(resource, gameDirectory))) labels[item.first] = item.second;
    return labels.empty() ? "Source game-assistance translations invalid" : nullptr;
}

const char* Initialize(const WfeSettings& settings) {
#if !defined(_M_IX86)
    return "Source game assistance requires 32-bit Warcraft III";
#else
    if (!settings.Valid()) return "Invalid game-assistance settings";
    if (WfeSourceRuntime::Active()) return WfeSourceRuntime::Initialize(settings, {}, {});
    if (!SupportedGame()) return "Source game assistance supports Game.dll 1.27.0.52240 (1.27a) only";
    if (GetModuleHandleW(L"WFEDll.dll") || GetModuleHandleW(L"WFE.mix"))
        return "Standalone WFE is already loaded; source game assistance skipped to prevent duplicate hooks";
    HMODULE resources = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(&LoadLabels), &resources)) return "Cannot locate source game-assistance translations";
    wchar_t modulePath[32768]{};
    const DWORD moduleLength = GetModuleFileNameW(resources, modulePath, _countof(modulePath));
    if (!moduleLength || moduleLength >= _countof(modulePath)) return "Cannot locate the game directory for localisation";
    const std::wstring path(modulePath, moduleLength);
    const auto separator = path.find_last_of(L"\\/");
    if (separator == std::wstring::npos) return "Cannot locate the game directory for localisation";
    const auto gameDir = path.substr(0, separator);
    WfeSourceTooltips::Labels labels;
    if (const auto error = LoadLabels(resources, gameDir, labels)) return error;
    g_resources = resources;
    g_gameDirectory = gameDir;
    WfeSourceTooltips::SetLabelProvider([]() -> WfeSourceTooltips::Labels {
        WfeSourceTooltips::Labels fresh;
        if (g_resources && !LoadLabels(g_resources, g_gameDirectory, fresh) && !fresh.empty())
            return fresh;
        return {};
    });
    return WfeSourceRuntime::Initialize(settings, labels);
#endif
}
}
