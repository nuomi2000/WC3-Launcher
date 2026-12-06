// Included inside a resource namespace; configuration and archive state remain independent.
namespace {
using CloseArchive = BOOL(WINAPI*)(HANDLE);
CloseArchive FindStormClose() {
    const auto storm = GetModuleHandleW(L"Storm.dll");
    return storm ? reinterpret_cast<CloseArchive>(GetProcAddress(storm, MAKEINTRESOURCEA(252))) : nullptr;
}
bool NativeMount(const std::wstring& path, HANDLE* archive) {
    if (!FindStormClose()) return false;
    auto desc = ResourceArchive::Inspect(path); desc.priority = 15;
    return ResourceArchive::Mount(path, desc, archive);
}
bool NativeClose(HANDLE archive) { const auto close = FindStormClose(); return close && close(archive) != FALSE; }
struct Host {
    bool(*mount)(const std::wstring&, HANDLE*) = NativeMount;
    bool(*close)(HANDLE) = NativeClose;
    decltype(&GetCurrentThreadId) thread = GetCurrentThreadId;
} g_host;
HANDLE g_archive = nullptr, g_file = INVALID_HANDLE_VALUE;
DWORD g_thread = 0; std::wstring g_directory, g_path;

std::wstring Hash(const BYTE* data, DWORD count) {
    HCRYPTPROV provider = 0; HCRYPTHASH hash = 0; BYTE digest[32]{}; DWORD length = sizeof(digest);
    const bool ok = CryptAcquireContextW(&provider, nullptr, nullptr, PROV_RSA_AES, CRYPT_VERIFYCONTEXT) != FALSE &&
        CryptCreateHash(provider, CALG_SHA_256, 0, 0, &hash) != FALSE && CryptHashData(hash, data, count, 0) != FALSE &&
        CryptGetHashParam(hash, HP_HASHVAL, digest, &length, 0) != FALSE && length == sizeof(digest);
    if (hash) CryptDestroyHash(hash); if (provider) CryptReleaseContext(provider, 0);
    std::wstring result;
    if (ok) for (const auto b : digest) { result += L"0123456789abcdef"[b >> 4]; result += L"0123456789abcdef"[b & 15]; }
    return result;
}
bool IsDriveRoot(const std::wstring& path, bool withSlash) noexcept {
    const size_t p = (path.rfind(L"\\\\?\\", 0) == 0 || path.rfind(L"\\\\.\\", 0) == 0) ? 4 : 0;
    if (path.size() != p + 2 + (withSlash ? 1 : 0)) return false;
    const wchar_t c = path[p];
    return ((c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z')) && path[p + 1] == L':' &&
        (!withSlash || path[p + 2] == L'\\' || path[p + 2] == L'/');
}
bool Directory(const std::wstring& path) {
    if (!CreateDirectoryW(path.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) return false;
    const auto attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) && !(attr & FILE_ATTRIBUTE_REPARSE_POINT);
}
bool SameFile(HANDLE file, const BYTE* data, DWORD count) {
    BY_HANDLE_FILE_INFORMATION info{}; LARGE_INTEGER size{}, start{};
    if (!GetFileInformationByHandle(file, &info) || (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
        !GetFileSizeEx(file, &size) || size.QuadPart != count || !SetFilePointerEx(file, start, nullptr, FILE_BEGIN)) return false;
    std::vector<BYTE> buffer(count); DWORD read = 0;
    return ReadFile(file, buffer.data(), count, &read, nullptr) && read == count && std::memcmp(data, buffer.data(), count) == 0;
}
}
bool Ready() { return g_archive && g_file != INVALID_HANDLE_VALUE && g_thread == g_host.thread(); }
bool Clear() {
    if (g_thread && g_thread != g_host.thread()) return false;
    if (g_archive && !g_host.close(g_archive)) return false;
    g_archive = nullptr;
    if (g_file != INVALID_HANDLE_VALUE) CloseHandle(g_file);
    g_file = INVALID_HANDLE_VALUE; g_thread = 0; g_directory.clear(); g_path.clear(); return true;
}
const char* Prepare(HMODULE resources, const std::wstring& gameDirectory) {
    if (g_thread && g_thread != g_host.thread()) return "Asset owner thread mismatch";
    if (gameDirectory.empty()) return "Invalid asset directory";
    std::wstring normalized = gameDirectory;
    if (IsDriveRoot(normalized, false)) normalized.push_back(L'\\');
    wchar_t full[32768]{}; const auto length = GetFullPathNameW(normalized.c_str(), _countof(full), full, nullptr);
    if (!length || length >= _countof(full)) return "Invalid asset directory";
    std::wstring directory(full, length);
    while (!IsDriveRoot(directory, true) && !directory.empty() && (directory.back() == L'\\' || directory.back() == L'/')) directory.pop_back();
    if (g_archive) return g_directory == directory ? nullptr : "Asset directory mismatch";
    const auto attributes = GetFileAttributesW(directory.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY)) return "Asset game directory missing";
    const auto info = FindResourceW(resources, MAKEINTRESOURCEW(ResourceId), MAKEINTRESOURCEW(10));
    const auto bytes = info ? static_cast<const BYTE*>(LockResource(LoadResource(resources, info))) : nullptr;
    const auto size = info ? SizeofResource(resources, info) : 0;
    if (!bytes || size < 32 || size > MaximumArchiveBytes || std::memcmp(bytes, "MPQ\x1A", 4) != 0) return "Asset resource invalid";
    const auto hash = Hash(bytes, size);
    if (hash.empty()) return "Asset hash failed";
    constexpr const char* kCloseErr = "Asset close failed";
    auto prepareAndMount = [&](const std::wstring& cache) -> const char* {
        const auto path = cache + L"\\" + CachePrefix + hash + L".mpq";
        auto file = CreateFileW(path.c_str(), GENERIC_WRITE | DELETE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (file != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            const bool ok = WriteFile(file, bytes, size, &written, nullptr) && written == size && FlushFileBuffers(file);
            if (!ok) { FILE_DISPOSITION_INFO rm{ TRUE }; SetFileInformationByHandle(file, FileDispositionInfo, &rm, sizeof(rm)); }
            CloseHandle(file);
            if (!ok) return "Asset cache write failed";
        } else if (GetLastError() != ERROR_FILE_EXISTS) return "Asset cache create failed";
        file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (file == INVALID_HANDLE_VALUE) return "Asset cache lock failed";
        if (!SameFile(file, bytes, size)) { CloseHandle(file); return "Asset cache mismatch"; }
        g_file = file; g_thread = g_host.thread(); g_directory = directory; g_path = path;
        if (!g_host.mount(path, &g_archive)) { if (g_archive && !Clear()) return kCloseErr; Clear(); return "Asset mount failed"; }
        if (!g_archive) { Clear(); return "Asset archive handle missing"; }
        return nullptr;
    };
    const auto fallbackRuntime = ((directory.back() == L'\\' || directory.back() == L'/') ? directory : directory + L"\\") + L"war3launch";
#ifdef EMBED_JAPI_RUNTIME
    const char* primaryErr = "Asset cache prepare failed";
    const auto runtimePath = JapiEmbeddedRuntime::GetRuntimeDirectory(directory);
    const auto runtimeRoot = runtimePath.parent_path(), sodafatRoot = runtimeRoot.parent_path(), wc3Root = sodafatRoot.parent_path();
    std::error_code ec; std::filesystem::create_directories(wc3Root.parent_path(), ec);
    const auto runtime = runtimePath.wstring(), cache = runtime + L"\\cache";
    if (Directory(wc3Root.wstring()) && Directory(sodafatRoot.wstring()) && Directory(runtimeRoot.wstring()) && Directory(runtime) && Directory(cache)) {
        primaryErr = prepareAndMount(cache);
        if (!primaryErr || std::strcmp(primaryErr, kCloseErr) == 0) return primaryErr;
    }
    if (!(attributes & FILE_ATTRIBUTE_REPARSE_POINT) && Directory(fallbackRuntime) && Directory(fallbackRuntime + L"\\cache")) {
        const char* fbErr = prepareAndMount(fallbackRuntime + L"\\cache");
        if (!fbErr || std::strcmp(fbErr, kCloseErr) == 0) return fbErr;
        return primaryErr ? primaryErr : fbErr;
    }
    return primaryErr;
#else
    const auto cache = fallbackRuntime + L"\\cache";
    return Directory(fallbackRuntime) && Directory(cache) ? prepareAndMount(cache) : "Asset cache prepare failed";
#endif
}
