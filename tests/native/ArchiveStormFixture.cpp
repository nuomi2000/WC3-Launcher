// Test-only Storm API. Invalid closes are recorded instead of freezing a game.
#include <Windows.h>
#include <string>
#include <vector>

static LONG opens = 0, closes = 0, nullCloses = 0;
static DWORD priority = 0;
static HMODULE mpq = nullptr;
using Open = DWORD(__cdecl*)(const wchar_t*, DWORD, HANDLE*);
using Close = DWORD(__cdecl*)(HANDLE);
using Read = DWORD(__cdecl*)(HANDLE, const char*, DWORD, BYTE*, DWORD, DWORD*);
static Open openMpq = nullptr;
static Close closeMpq = nullptr;
static Read readMpq = nullptr;
static HANDLE lastArchive = nullptr;
static bool failOpen = false;
static LONG initializes = 0;
extern "C" __declspec(dllexport) void __cdecl Initialize() { ++initializes; }
extern "C" __declspec(dllexport) LONG __cdecl InitializeCount() { return initializes; }

extern "C" BOOL WINAPI OpenArchive(const char* path, DWORD order, DWORD, HANDLE* result) {
    ++opens; priority = order;
    if (failOpen) { *result = nullptr; SetLastError(ERROR_INVALID_DATA); return FALSE; }
    if (!mpq) {
        mpq = LoadLibraryW(L"MapArchiveNative.dll");
        if (!mpq) return FALSE;
        openMpq = reinterpret_cast<Open>(GetProcAddress(mpq, "MpqOpen"));
        closeMpq = reinterpret_cast<Close>(GetProcAddress(mpq, "MpqClose"));
        readMpq = reinterpret_cast<Read>(GetProcAddress(mpq, "MpqRead"));
    }
    if (!openMpq || !closeMpq || !readMpq) return FALSE;
    wchar_t wide[MAX_PATH]{};
    if (!MultiByteToWideChar(CP_ACP, 0, path, -1, wide, MAX_PATH)) return FALSE;
    const DWORD error = openMpq(wide, 0x100, result);
    if (error) { SetLastError(error); return FALSE; }
    lastArchive = *result;
    return TRUE;
}
extern "C" BOOL WINAPI CloseArchive(HANDLE archive) {
    ++closes;
    if (!archive) { ++nullCloses; return FALSE; }
    return closeMpq && closeMpq(archive) == 0;
}
extern "C" __declspec(dllexport) LONG __cdecl OpenCount() { return opens; }
extern "C" __declspec(dllexport) LONG __cdecl CloseCount() { return closes; }
extern "C" __declspec(dllexport) LONG __cdecl NullCloseCount() { return nullCloses; }
extern "C" __declspec(dllexport) DWORD __cdecl LastPriority() { return priority; }
extern "C" __declspec(dllexport) void __cdecl FailNextOpen(bool fail) { failOpen = fail; }
extern "C" __declspec(dllexport) bool __cdecl ResourceReadable() {
    BYTE buffer[128]{}; DWORD length = 0;
    return readMpq && lastArchive && readMpq(lastArchive, "compatibility.txt", 0, buffer, sizeof(buffer), &length) == 0 &&
        std::string(reinterpret_cast<char*>(buffer), length) == "resource pack stays mounted after worker exits";
}
extern "C" __declspec(dllexport) bool __cdecl NamedResourceReadable(const char* name) {
    DWORD length = 0;
    if (!readMpq || !lastArchive) return false;
    readMpq(lastArchive, name, 0, nullptr, 0, &length);
    if (!length || length > 32 * 1024 * 1024) return false;
    std::vector<BYTE> data(length);
    return readMpq(lastArchive, name, 0, data.data(), length, &length) == 0;
}
