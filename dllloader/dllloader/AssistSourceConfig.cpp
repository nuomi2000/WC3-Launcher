#include "AssistSourceConfig.h"
#include <new>

namespace WfeSourceConfig {
namespace {
struct File {
    HANDLE value = INVALID_HANDLE_VALUE;
    explicit File(HANDLE handle) : value(handle) {}
    File(const File&) = delete; File& operator=(const File&) = delete;
    ~File() { if (value != INVALID_HANDLE_VALUE) CloseHandle(value); }
};
Result Failed(Failure f, const char* msg, DWORD code = 0) { return { std::nullopt, f, code, msg }; }
Result Invalid(Failure f, const std::exception& err) {
    const char* msg = err.what(); size_t len = 0;
    if (msg) while (len < 512 && msg[len]) ++len;
    return { std::nullopt, f, 0, msg ? std::string(msg, len) : std::string{} };
}
HANDLE Open(const std::wstring& path, DWORD& error) {
    const ULONGLONG started = GetTickCount64();
    for (unsigned attempt = 0;; ++attempt) {
        const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (file != INVALID_HANDLE_VALUE) { error = 0; return file; }
        error = GetLastError();
        if (attempt >= 7 || GetTickCount64() - started >= 16 ||
            (error != ERROR_FILE_NOT_FOUND && error != ERROR_SHARING_VIOLATION && error != ERROR_ACCESS_DENIED)) return INVALID_HANDLE_VALUE;
        Sleep(1);
    }
}
}
Result Read(const std::wstring& filePath) {
    try {
        std::string bytes;
        {
            DWORD error = 0; File file{ Open(filePath, error) };
            if (file.value == INVALID_HANDLE_VALUE) return Failed(Failure::Open, "Cannot open configuration", error);
            if (GetFileType(file.value) != FILE_TYPE_DISK) return Failed(Failure::Read, "Configuration is not a disk file");
            LARGE_INTEGER size{};
            if (!GetFileSizeEx(file.value, &size)) return Failed(Failure::Read, "Cannot read configuration size", GetLastError());
            if (size.QuadPart <= 0 || size.QuadPart > MaximumBytes) return Failed(Failure::Read, "Configuration size outside 1 MiB budget");
            bytes.resize(static_cast<size_t>(size.QuadPart));
            for (size_t offset = 0; offset < bytes.size();) {
                DWORD read = 0;
                if (!ReadFile(file.value, bytes.data() + offset, static_cast<DWORD>((std::min)(bytes.size() - offset, size_t{65536})), &read, nullptr))
                    return Failed(Failure::Read, "Cannot read configuration", GetLastError());
                if (!read) return Failed(Failure::Read, "Incomplete configuration read", ERROR_HANDLE_EOF);
                offset += read;
            }
        }
        nlohmann::json document;
        try {
            auto depth = [](int level, nlohmann::json::parse_event_t ev, nlohmann::json&) {
                if (level >= MaximumDepth && (ev == nlohmann::json::parse_event_t::object_start || ev == nlohmann::json::parse_event_t::array_start))
                    throw std::runtime_error("Configuration nesting exceeds 64 levels");
                return true;
            };
            document = nlohmann::json::parse(bytes.begin(), bytes.end(), depth);
            if (!document.is_object()) return Failed(Failure::Format, "Configuration must be an object");
        } catch (const std::bad_alloc&) { throw; }
        catch (const std::exception& err) { return Invalid(Failure::Format, err); }
        try {
            WfeSettings settings = document.contains("Wfe") ? WfeSettings::Parse(document["Wfe"]) : WfeSettings{};
            return { Snapshot{ std::move(document), std::move(settings) }, Failure::None, 0, {} };
        } catch (const std::bad_alloc&) { throw; }
        catch (const std::exception& err) { return Invalid(Failure::Settings, err); }
    } catch (const std::bad_alloc&) { return Failed(Failure::Read, "Out of memory"); }
    catch (...) { return Failed(Failure::Read, "Read failed"); }
}
}
