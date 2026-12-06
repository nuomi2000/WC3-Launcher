#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace wc3_common {

inline std::wstring MultiByteToWide(UINT codePage, std::string_view src) {
    if (src.empty()) return {};
    const int needed = ::MultiByteToWideChar(
        codePage, 0, src.data(), static_cast<int>(src.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<size_t>(needed), L'\0');
    ::MultiByteToWideChar(codePage, 0, src.data(), static_cast<int>(src.size()), out.data(), needed);
    return out;
}

inline std::string WideToMultiByte(UINT codePage, std::wstring_view src) {
    if (src.empty()) return {};
    const int needed = ::WideCharToMultiByte(
        codePage, 0, src.data(), static_cast<int>(src.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    ::WideCharToMultiByte(
        codePage, 0, src.data(), static_cast<int>(src.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

inline std::wstring Utf8ToWide(std::string_view src) { return MultiByteToWide(CP_UTF8, src); }
inline std::string WideToUtf8(std::wstring_view src) { return WideToMultiByte(CP_UTF8, src); }
inline std::string WideToAnsi(std::wstring_view src) { return WideToMultiByte(CP_ACP, src); }

inline unsigned char FoldLowerAscii(unsigned char ch) noexcept {
    return (static_cast<unsigned>(ch - 'A') <= ('Z' - 'A')) ? static_cast<unsigned char>(ch | 0x20u) : ch;
}

inline void ToLowerAsciiInPlace(std::string& s) noexcept {
    for (char& ch : s) ch = static_cast<char>(FoldLowerAscii(static_cast<unsigned char>(ch)));
}

inline std::string ToLowerAscii(std::string_view src) {
    std::string out(src);
    ToLowerAsciiInPlace(out);
    return out;
}

inline std::string_view TrimAsciiView(std::string_view sv) noexcept {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r' || sv.front() == '\n')) {
        sv.remove_prefix(1);
    }
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r' || sv.back() == '\n')) {
        sv.remove_suffix(1);
    }
    return sv;
}

inline std::string TrimAscii(std::string_view sv) {
    return std::string(TrimAsciiView(sv));
}

inline std::wstring Utf8OrAcpToWide(std::string_view src) {
    if (src.empty()) return {};
    int len = ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, src.data(), static_cast<int>(src.size()), nullptr, 0);
    UINT cp = CP_UTF8;
    DWORD flags = MB_ERR_INVALID_CHARS;
    if (len <= 0) {
        cp = CP_ACP;
        flags = 0;
        len = ::MultiByteToWideChar(cp, 0, src.data(), static_cast<int>(src.size()), nullptr, 0);
    }
    if (len <= 0) return {};
    std::wstring out(static_cast<size_t>(len), L'\0');
    ::MultiByteToWideChar(cp, flags, src.data(), static_cast<int>(src.size()), out.data(), len);
    return out;
}

template <typename CharT>
inline std::basic_string<CharT> TrimAndUnquote(std::basic_string_view<CharT> s) {
    size_t start = 0;
    size_t end = s.size();
    while (start < end && (s[start] == CharT(' ') || s[start] == CharT('\t') || s[start] == CharT('\r') || s[start] == CharT('\n'))) {
        ++start;
    }
    while (end > start && (s[end - 1] == CharT(' ') || s[end - 1] == CharT('\t') || s[end - 1] == CharT('\r') || s[end - 1] == CharT('\n'))) {
        --end;
    }
    if (end >= start + 2 &&
        ((s[start] == CharT('"') && s[end - 1] == CharT('"')) ||
         (s[start] == CharT('\'') && s[end - 1] == CharT('\'')))) {
        return std::basic_string<CharT>(s.substr(start + 1, end - start - 2));
    }
    return std::basic_string<CharT>(s.substr(start, end - start));
}

inline std::string StripInlineIniCommentAndTrim(std::string_view rawAfterEq) {
    size_t cut = std::string_view::npos;
    for (size_t i = 0; i < rawAfterEq.size(); ) {
        const unsigned char ch = static_cast<unsigned char>(rawAfterEq[i]);
        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\v' || ch == '\f') {
            const size_t wsStart = i;
            while (i < rawAfterEq.size()) {
                const unsigned char w = static_cast<unsigned char>(rawAfterEq[i]);
                if (w != ' ' && w != '\t' && w != '\r' && w != '\v' && w != '\f') break;
                ++i;
            }
            if (i < rawAfterEq.size() && (rawAfterEq[i] == ';' || rawAfterEq[i] == '#')) {
                cut = wsStart;
                break;
            }
        } else {
            ++i;
        }
    }
    return TrimAndUnquote<char>(cut == std::string_view::npos ? rawAfterEq : rawAfterEq.substr(0, cut));
}

inline uint32_t Fnv1a32(const void* data, size_t len) noexcept {
    const auto* p = static_cast<const unsigned char*>(data);
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < len; ++i) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

inline uint32_t JenkinsHashWar3(const char* str) noexcept {
    if (!str) return 0u;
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
    auto mix = [&]() noexcept {
        a -= b; a -= c; a ^= (c >> 13);
        b -= c; b -= a; b ^= (a << 8);
        c -= a; c -= b; c ^= (b >> 13);
        a -= b; a -= c; a ^= (c >> 12);
        b -= c; b -= a; b ^= (a << 16);
        c -= a; c -= b; c ^= (b >> 5);
        a -= b; a -= c; a ^= (c >> 3);
        b -= c; b -= a; b ^= (a << 10);
        c -= a; c -= b; c ^= (b >> 15);
    };
    while (len >= 12u) {
        uint32_t w0, w1, w2;
        std::memcpy(&w0, k, 4u);
        std::memcpy(&w1, k + 4u, 4u);
        std::memcpy(&w2, k + 8u, 4u);
        a += w0; b += w1; c += w2;
        mix();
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
    mix();
    return c;
}

inline std::wstring ReadWideEnvVar(const wchar_t* name) {
    DWORD needed = ::GetEnvironmentVariableW(name, nullptr, 0);
    if (needed == 0) return {};
    std::wstring buf(needed, L'\0');
    DWORD written = ::GetEnvironmentVariableW(name, buf.data(), needed);
    if (written == 0 || written >= needed) return {};
    buf.resize(written);
    return buf;
}

inline void PrependToPathEnv(const std::wstring& dir) {
    if (dir.empty()) return;
    const std::wstring currentPath = ReadWideEnvVar(L"PATH");
    const std::wstring newPath = currentPath.empty() ? dir : (dir + L';' + currentPath);
    ::SetEnvironmentVariableW(L"PATH", newPath.c_str());
}

inline std::vector<std::wstring> TokenizeWideCommandLine(const wchar_t* cmdLine) {
    std::vector<std::wstring> args;
    if (!cmdLine) return args;
    const wchar_t* p = cmdLine;
    while (*p) {
        while (*p == L' ' || *p == L'\t') ++p;
        if (!*p) break;
        std::wstring arg;
        bool inQuotes = false;
        while (*p) {
            if (!inQuotes && (*p == L' ' || *p == L'\t')) break;
            size_t bs = 0;
            while (*p == L'\\') { ++bs; ++p; }
            if (*p == L'"') {
                arg.append(bs / 2, L'\\');
                if (bs % 2 == 0) {
                    if (inQuotes && p[1] == L'"') { arg.push_back(L'"'); ++p; }
                    else inQuotes = !inQuotes;
                } else {
                    arg.push_back(L'"');
                }
                ++p;
            } else {
                arg.append(bs, L'\\');
                if (*p) { arg.push_back(*p); ++p; }
            }
        }
        args.push_back(std::move(arg));
    }
    return args;
}

template <typename OnEntryFn>
inline bool ParseSimpleIniFile(const std::wstring& path, OnEntryFn&& onEntry) {
    HANDLE hFile = ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                 nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER fsz{};
    std::string content;
    DWORD readBytes = 0;
    const bool ok = ::GetFileSizeEx(hFile, &fsz) && fsz.QuadPart > 0 && fsz.QuadPart <= (4 * 1024 * 1024) &&
                    (content.resize(static_cast<size_t>(fsz.QuadPart)),
                     ::ReadFile(hFile, content.data(), static_cast<DWORD>(content.size()), &readBytes, nullptr) != FALSE);
    ::CloseHandle(hFile);
    if (!ok || readBytes == 0) return false;
    content.resize(readBytes);

    size_t pos = 0;
    if (content.size() >= 3 && static_cast<unsigned char>(content[0]) == 0xEF &&
        static_cast<unsigned char>(content[1]) == 0xBB && static_cast<unsigned char>(content[2]) == 0xBF) {
        pos = 3;
    }
    std::string section;
    while (pos < content.size()) {
        size_t nl = content.find('\n', pos);
        if (nl == std::string::npos) nl = content.size();
        const std::string line = TrimAndUnquote<char>(std::string_view(content.data() + pos, nl - pos));
        pos = nl + 1;
        if (line.empty() || line[0] == ';' || line[0] == '#') continue;
        if (line.front() == '[') {
            const std::string secLine = StripInlineIniCommentAndTrim(line);
            if (secLine.size() >= 2 && secLine.back() == ']') {
                section = TrimAndUnquote<char>(std::string_view(secLine.data() + 1, secLine.size() - 2));
                continue;
            }
        }
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = TrimAndUnquote<char>(std::string_view(line.data(), eq));
        if (!key.empty()) onEntry(section, key, StripInlineIniCommentAndTrim(std::string_view(line.data() + eq + 1, line.size() - eq - 1)));
    }
    return true;
}

inline bool IsCommittedReadableInModule(const void* addr, HMODULE hMod, size_t minBytes = 1u) noexcept {
    if (!addr || !hMod || minBytes == 0u) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    constexpr DWORD kReadMask = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY |
                                PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    if (::VirtualQuery(addr, &mbi, sizeof(mbi)) != sizeof(mbi) || mbi.State != MEM_COMMIT ||
        mbi.AllocationBase != reinterpret_cast<PVOID>(hMod) ||
        (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0 || (mbi.Protect & kReadMask) == 0) {
        return false;
    }
    const uintptr_t regEnd = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
    const uintptr_t p = reinterpret_cast<uintptr_t>(addr);
    return regEnd >= p && (regEnd - p) >= minBytes;
}

} // namespace wc3_common
