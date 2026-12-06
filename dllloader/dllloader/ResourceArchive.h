#pragma once
#include <Windows.h>
#include <string>

// Read-only recognition of data archives and legacy MPQ-only DLL containers.
// Unknown executable plugins keep their normal LoadLibrary/Initialize behavior.
namespace ResourceArchive {
enum class Kind { Plugin, Archive, InvalidArchive };
struct Description {
    Kind kind = Kind::Plugin;
    DWORD priority = 10;
    ULONGLONG offset = 0;
};
Description Inspect(const std::wstring& path);
bool Mount(const std::wstring& path, const Description& description, HANDLE* archive);
}
