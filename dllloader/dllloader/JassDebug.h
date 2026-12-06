#pragma once
#include <cstddef>
#include <cstdint>

// Built-in JASS and native crash tracker ("崩潰追蹤").
// On an unhandled exception it captures native exception details, CPU registers,
// EBP call stack, JASS VM state of Game.dll, and optional Lua stack traceback,
// writes <GameDir>\Logs\Crash-YYYYMMDD_HHMMSS_PID.log, and displays the zh-TW dialog.
namespace JassDebug {

struct Range { const uint8_t* begin = nullptr; const uint8_t* end = nullptr; };
struct Sections { Range text, rdata, data; };

// Installs the unhandled-exception filter (chains to the previous filter). Idempotent.
const char* Install();

// ---- Internals exposed for unit tests ----
// Address of the string (len includes the NUL) inside .rdata/.data, preferring a NUL-prefixed match.
const uint8_t* FindString(const Sections& s, const char* str, size_t len);
// First position in .text that holds the given absolute address as a dword.
const uint8_t* FindDwordRef(const Range& text, uint32_t value);
// Parses the digits after "Warcraft III (build " (0 when missing).
int FindBuild(const Sections& s);
// Formats the description of one 8-byte JASS op. nameOf(index) returns the symbol name.
typedef const char* (*NameResolver)(uint32_t index, void* ctx);
void FormatOp(const uint8_t op[8], NameResolver nameOf, void* ctx, char* out, size_t outSize);
// Overrides the crash-log output directory for isolated unit tests (pass nullptr/empty to reset).
void SetCrashLogDirectoryForTests(const wchar_t* directory) noexcept;

} // namespace JassDebug
