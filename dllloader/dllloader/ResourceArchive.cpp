#include "ResourceArchive.h"
#include <algorithm>
#include <cstring>
#include <map>
#include <vector>
#include <wincrypt.h>
#pragma comment(lib, "Advapi32.lib")

namespace ResourceArchive {
namespace {
constexpr DWORD mpqSignature = 0x1a51504d;
constexpr size_t maxPeBytes = 16 * 1024 * 1024;
struct File {
    HANDLE handle;
    ULONGLONG size = 0;
    explicit File(const std::wstring& path) : handle(CreateFileW(path.c_str(), GENERIC_READ,
        FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)) {
        LARGE_INTEGER length{};
        if (handle != INVALID_HANDLE_VALUE && GetFileSizeEx(handle, &length) && length.QuadPart >= 0)
            size = static_cast<ULONGLONG>(length.QuadPart);
    }
    ~File() { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); }
    bool Read(ULONGLONG offset, void* buffer, DWORD length) {
        if (offset > size || length > size - offset) return false;
        LARGE_INTEGER position{}; position.QuadPart = offset;
        DWORD read = 0;
        return SetFilePointerEx(handle, position, nullptr, FILE_BEGIN) &&
            ReadFile(handle, buffer, length, &read, nullptr) && read == length;
    }
};
template<class T> T Value(const BYTE* data) { T value{}; memcpy(&value, data, sizeof(value)); return value; }

bool ValidMpq(File& file, ULONGLONG offset) {
    BYTE header[44]{};
    if (!file.Read(offset, header, 32) || Value<DWORD>(header) != mpqSignature) return false;
    const DWORD headerSize = Value<DWORD>(header + 4), archiveSize = Value<DWORD>(header + 8);
    const WORD version = Value<WORD>(header + 12);
    // Warcraft 1.27 resource packs use MPQ v1/v2 on-disk format (version fields 0/1).
    if (version > 1 || headerSize != (version ? 44u : 32u) ||
        archiveSize < headerSize || archiveSize > file.size - offset || Value<WORD>(header + 14) > 16)
        return false;
    if (version && (!file.Read(offset, header, 44) || Value<ULONGLONG>(header + 32) ||
        Value<WORD>(header + 40) || Value<WORD>(header + 42))) return false;
    const DWORD hashCount = Value<DWORD>(header + 24), blockCount = Value<DWORD>(header + 28);
    if (!hashCount || (hashCount & (hashCount - 1)) || hashCount > 0x100000 || blockCount > 0x100000)
        return false;
    const ULONGLONG hash = Value<DWORD>(header + 16), block = Value<DWORD>(header + 20);
    return hash >= headerSize && hash + 16ull * hashCount <= archiveSize &&
        block >= headerSize && block + 16ull * blockCount <= archiveSize;
}

struct Image {
    std::vector<BYTE> bytes;
    IMAGE_NT_HEADERS32 nt{};
    std::vector<IMAGE_SECTION_HEADER> sections;
    const BYTE* At(DWORD rva, size_t length) const {
        if (rva < nt.OptionalHeader.SizeOfHeaders)
            return rva <= bytes.size() && length <= bytes.size() - rva ? bytes.data() + rva : nullptr;
        for (const auto& section : sections) {
            if (rva < section.VirtualAddress) continue;
            const ULONGLONG delta = static_cast<ULONGLONG>(rva) - section.VirtualAddress;
            if (delta > section.SizeOfRawData || length > section.SizeOfRawData - delta) continue;
            const ULONGLONG offset = section.PointerToRawData + delta;
            if (offset <= bytes.size() && length <= bytes.size() - offset) return bytes.data() + offset;
        }
        return nullptr;
    }
    const BYTE* Va(DWORD va, size_t length) const {
        return va < nt.OptionalHeader.ImageBase ? nullptr : At(va - nt.OptionalHeader.ImageBase, length);
    }
    std::string String(DWORD rva) const {
        std::string value;
        for (DWORD i = 0; i < 128 && rva <= MAXDWORD - i; ++i) {
            const BYTE* byte = At(rva + i, 1);
            if (!byte) return {};
            if (!*byte) return value;
            value.push_back(static_cast<char>(*byte));
        }
        return {};
    }
};

bool LoadImage(File& file, Image& image, ULONGLONG& end) {
    IMAGE_DOS_HEADER dos{};
    if (!file.Read(0, &dos, sizeof(dos)) || dos.e_magic != IMAGE_DOS_SIGNATURE ||
        dos.e_lfanew <= 0 || dos.e_lfanew > 0x10000 || !file.Read(dos.e_lfanew, &image.nt, sizeof(image.nt)))
        return false;
    const auto& nt = image.nt;
    if (nt.Signature != IMAGE_NT_SIGNATURE || nt.FileHeader.Machine != IMAGE_FILE_MACHINE_I386 ||
        !(nt.FileHeader.Characteristics & IMAGE_FILE_DLL) ||
        nt.FileHeader.SizeOfOptionalHeader != sizeof(IMAGE_OPTIONAL_HEADER32) ||
        nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC ||
        nt.OptionalHeader.NumberOfRvaAndSizes != IMAGE_NUMBEROF_DIRECTORY_ENTRIES ||
        !nt.FileHeader.NumberOfSections || nt.FileHeader.NumberOfSections > 32) return false;
    image.sections.resize(nt.FileHeader.NumberOfSections);
    if (!file.Read(static_cast<ULONGLONG>(dos.e_lfanew) + sizeof(nt), image.sections.data(),
        static_cast<DWORD>(image.sections.size() * sizeof(IMAGE_SECTION_HEADER)))) return false;
    end = nt.OptionalHeader.SizeOfHeaders;
    for (const auto& section : image.sections)
        end = (std::max)(end, static_cast<ULONGLONG>(section.PointerToRawData) + section.SizeOfRawData);
    if (!end || end > maxPeBytes || end > file.size) return false;
    image.bytes.resize(static_cast<size_t>(end));
    return file.Read(0, image.bytes.data(), static_cast<DWORD>(end));
}

struct SectionProfile { DWORD rva, size, raw, flags; BYTE digest[32]; };

bool VerifyNormalizedSections(
    const Image& image,
    const SectionProfile (&profiles)[4],
    const unsigned (&sectionIndices)[4],
    DWORD relocRva,
    DWORD relocSize,
    const unsigned (&mutableTextOffsets)[3]) {
    const auto& optional = image.nt.OptionalHeader;
    HCRYPTPROV provider = 0;
    if (!CryptAcquireContextW(&provider, nullptr, nullptr, PROV_RSA_AES, CRYPT_VERIFYCONTEXT)) return false;
    bool verified = true;
    const DWORD relocEnd = relocRva + relocSize;
    for (unsigned index = 0; verified && index < 4; ++index) {
        const auto& profile = profiles[index];
        const auto& section = image.sections[sectionIndices[index]];
        const BYTE* source = image.At(profile.rva, profile.raw);
        if (!source || section.VirtualAddress != profile.rva || section.Misc.VirtualSize != profile.size ||
            section.SizeOfRawData != profile.raw || section.Characteristics != profile.flags) { verified = false; break; }
        std::vector<BYTE> bytes(source, source + profile.raw);
        if (index != 3) {
            DWORD cursor = relocRva;
            while (verified && cursor < relocEnd) {
                const BYTE* data = image.At(cursor, sizeof(IMAGE_BASE_RELOCATION));
                if (!data) { verified = false; break; }
                const auto block = Value<IMAGE_BASE_RELOCATION>(data);
                if (block.SizeOfBlock < sizeof(block) || block.SizeOfBlock > relocEnd - cursor || (block.SizeOfBlock & 1)) { verified = false; break; }
                data = image.At(cursor, block.SizeOfBlock);
                if (!data) { verified = false; break; }
                for (DWORD n = sizeof(block); n < block.SizeOfBlock; n += sizeof(WORD)) {
                    const WORD relocation = Value<WORD>(data + n);
                    if (!(relocation >> 12)) continue;
                    if ((relocation >> 12) != IMAGE_REL_BASED_HIGHLOW) { verified = false; break; }
                    const ULONGLONG target = static_cast<ULONGLONG>(block.VirtualAddress) + (relocation & 0xfff);
                    if (target >= profile.rva && target + 4 <= static_cast<ULONGLONG>(profile.rva) + bytes.size()) {
                        BYTE* operand = bytes.data() + static_cast<size_t>(target - profile.rva);
                        const DWORD rva = Value<DWORD>(operand) - optional.ImageBase;
                        memcpy(operand, &rva, sizeof(rva));
                    }
                }
                cursor += block.SizeOfBlock;
            }
        }
        if (index == 0) for (unsigned offset : mutableTextOffsets) bytes[offset] = 0;
        HCRYPTHASH hash = 0; BYTE digest[32]{}; DWORD length = sizeof(digest);
        if (!verified || !CryptCreateHash(provider, CALG_SHA_256, 0, 0, &hash)) { verified = false; break; }
        verified = CryptHashData(hash, bytes.data(), static_cast<DWORD>(bytes.size()), 0) &&
            CryptGetHashParam(hash, HP_HASHVAL, digest, &length, 0) && length == sizeof(digest) &&
            memcmp(digest, profile.digest, sizeof(digest)) == 0;
        CryptDestroyHash(hash);
    }
    CryptReleaseContext(provider, 0);
    return verified;
}

// The CRT can run callbacks before/after user DllMain. Checking just its call to
// DllMain is insufficient. Verify this compiler family's complete initialized
// code/data (including imports, callback tables and relocations), normalized to
// RVAs. MPQ payload, Windows resources, image base and the three supported user
// DllMain constants are deliberately excluded. Unknown compiler builds retain
// DLL execution rather than silently losing initialization behavior.
bool VerifiedCrtProfile(const Image& image) {
    static const SectionProfile profiles[4] = {
        {0x1000,0x6364,0x7000,0x60000020,{0xc7,0xb4,0x17,0xda,0x84,0x89,0x68,0xe9,0x19,0xa0,0x10,0x80,0xf7,0xa3,0x0d,0x64,0x2f,0x0b,0xa4,0xd7,0xff,0x34,0x7e,0x9a,0x41,0xa3,0x19,0xbb,0x9f,0x76,0xeb,0xf4}},
        {0x8000,0x1ab6,0x2000,0x40000040,{0xd2,0xd2,0x39,0xc9,0xc4,0x1e,0x0e,0x97,0xa6,0x79,0xab,0x64,0xdb,0x02,0x35,0x0f,0xd8,0x45,0xc3,0x3f,0x2d,0xbf,0xf4,0x7a,0x07,0xa9,0xd2,0xb5,0xfb,0x3b,0x3f,0xeb}},
        {0xa000,0x185c,0x1000,0xc0000040,{0xfb,0xcb,0xd1,0x54,0xfa,0x7a,0xb1,0xf8,0xe2,0x9a,0x04,0xe2,0x7b,0xbe,0xa7,0xe1,0xa7,0xc5,0xac,0x59,0xf7,0xb4,0x00,0xe7,0xf8,0xe1,0x8f,0x3d,0xde,0xd0,0x52,0xda}},
        {0xd000,0xc9c,0x1000,0x42000040,{0x33,0x2d,0x16,0x96,0x28,0x9a,0x28,0x4c,0xc4,0xf9,0x9f,0x0d,0x14,0x23,0xf3,0x0c,0x52,0xca,0xd7,0xe6,0x7f,0xf2,0x73,0xaf,0x28,0x1f,0x34,0xc4,0x8b,0x83,0xcd,0x1f}}
    };
    const auto& optional = image.nt.OptionalHeader;
    if (image.sections.size() != 5 || optional.AddressOfEntryPoint != 0x1386 || optional.SizeOfImage != 0xe000)
        return false;
    for (int i = 0; i < IMAGE_NUMBEROF_DIRECTORY_ENTRIES; ++i) {
        const auto& d = optional.DataDirectory[i];
        DWORD rva = 0, size = 0;
        if (i == IMAGE_DIRECTORY_ENTRY_RESOURCE || i == IMAGE_DIRECTORY_ENTRY_SECURITY) continue;
        if (i == IMAGE_DIRECTORY_ENTRY_IMPORT) { rva = 0x9514; size = 0x3c; }
        if (i == IMAGE_DIRECTORY_ENTRY_BASERELOC) { rva = 0xd000; size = 0x71c; }
        if (i == IMAGE_DIRECTORY_ENTRY_LOAD_CONFIG) { rva = 0x9220; size = 0x40; }
        if (i == IMAGE_DIRECTORY_ENTRY_IAT) { rva = 0x8000; size = 0x100; }
        if (d.VirtualAddress != rva || d.Size != size) return false;
    }
    const auto& resource = image.sections[3];
    if (resource.VirtualAddress != 0xc000 || resource.Misc.VirtualSize > 0x1000 ||
        resource.SizeOfRawData != 0x1000 || resource.Characteristics != 0x40000040) return false;
    static const unsigned sectionIndices[4] = { 0, 1, 2, 4 };
    static const unsigned mutableOffsets[3] = { 0x22u, 0x2bu, 0x6bu };
    return VerifyNormalizedSections(image, profiles, sectionIndices, 0xd000, 0x71c, mutableOffsets);
}

// Open-source minimal CRT-free PE32 resource-loader profile with the same
// relocation-normalized section verification and strict import/entry checks.
bool VerifiedMinimalProfile(const Image& image) {
    static const SectionProfile profiles[4] = {
        {0x1000,0xe6,0x200,0x60000020,{0x18,0xca,0x09,0x90,0x37,0xcf,0xc7,0x15,0x23,0x7a,0x81,0x39,0x25,0x78,0xb2,0xd4,0x75,0xd4,0xb3,0xf8,0x0b,0xe5,0x06,0x5c,0xdb,0xc2,0x4f,0xdc,0xf1,0x28,0x42,0x6e}},
        {0x2000,0x108,0x200,0x40000040,{0xbd,0x09,0x1a,0xff,0xcb,0xe7,0xe6,0x06,0x32,0x4c,0x36,0x19,0x98,0x1a,0x9d,0xcf,0x10,0xb7,0x45,0x58,0x90,0xaa,0x3d,0xa5,0xeb,0x12,0x0b,0x87,0x82,0x0d,0xa3,0x21}},
        {0x3000,0x8,0x200,0xc0000040,{0xc7,0x94,0xeb,0xe0,0x5c,0xcc,0xc1,0xfe,0x76,0x9a,0x5a,0x55,0xf6,0xad,0x77,0x86,0x47,0x16,0x13,0xb3,0x6f,0x0f,0x32,0xb5,0xed,0xf3,0xfa,0xf1,0x1c,0x77,0x35,0xd8}},
        {0x4000,0x1c,0x200,0x42000040,{0xb4,0xce,0x72,0xfb,0x2b,0xb3,0xca,0x79,0xbe,0x73,0x17,0xd4,0x4b,0x8e,0xa4,0xd8,0x35,0x80,0x4c,0x6b,0x3b,0xe4,0xe0,0x9a,0xb7,0x0a,0xec,0x89,0xdc,0x1d,0x07,0xcd}}
    };
    const auto& optional = image.nt.OptionalHeader;
    if (image.sections.size() != 4 || optional.AddressOfEntryPoint != 0x10c0 || optional.SizeOfImage != 0x5000)
        return false;
    for (int i = 0; i < IMAGE_NUMBEROF_DIRECTORY_ENTRIES; ++i) {
        const auto& d = optional.DataDirectory[i];
        DWORD rva = 0, size = 0;
        if (i == IMAGE_DIRECTORY_ENTRY_SECURITY) continue;
        if (i == IMAGE_DIRECTORY_ENTRY_IMPORT) { rva = 0x2020; size = 0x3c; }
        if (i == IMAGE_DIRECTORY_ENTRY_BASERELOC) { rva = 0x4000; size = 0x1c; }
        if (i == IMAGE_DIRECTORY_ENTRY_IAT) { rva = 0x2000; size = 0x1c; }
        if (d.VirtualAddress != rva || d.Size != size) return false;
    }
    static const unsigned sectionIndices[4] = { 0, 1, 2, 3 };
    static const unsigned mutableOffsets[3] = { 0x0eu, 0x13u, 0x4fu };
    return VerifyNormalizedSections(image, profiles, sectionIndices, 0x4000, 0x1c, mutableOffsets);
}

bool ValidateResourceImports(const Image& image, std::map<std::string, DWORD>& calls) {
    calls.clear();
    for (int directory : { IMAGE_DIRECTORY_ENTRY_EXPORT, IMAGE_DIRECTORY_ENTRY_TLS,
        IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT, IMAGE_DIRECTORY_ENTRY_COM_DESCRIPTOR })
        if (image.nt.OptionalHeader.DataDirectory[directory].Size) return false;
    const auto& imports = image.nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!imports.VirtualAddress || imports.Size < sizeof(IMAGE_IMPORT_DESCRIPTOR)) return false;
    bool terminated = false;
    for (DWORD index = 0; index < 32; ++index) {
        const ULONGLONG rva = static_cast<ULONGLONG>(imports.VirtualAddress) + index * sizeof(IMAGE_IMPORT_DESCRIPTOR);
        if (rva > MAXDWORD) return false;
        const BYTE* data = image.At(static_cast<DWORD>(rva), sizeof(IMAGE_IMPORT_DESCRIPTOR));
        if (!data) return false;
        const auto descriptor = Value<IMAGE_IMPORT_DESCRIPTOR>(data);
        if (!descriptor.Name) { terminated = true; break; }
        const auto name = image.String(descriptor.Name);
        const bool storm = _stricmp(name.c_str(), "Storm.dll") == 0;
        if (!storm && _stricmp(name.c_str(), "kernel32.dll") != 0) return false;
        if (!descriptor.OriginalFirstThunk || !descriptor.FirstThunk) return false;
        bool ended = false;
        for (DWORD n = 0; n < 256; ++n) {
            const ULONGLONG thunkRva = static_cast<ULONGLONG>(descriptor.OriginalFirstThunk) + n * 4;
            const ULONGLONG iat = static_cast<ULONGLONG>(image.nt.OptionalHeader.ImageBase) + descriptor.FirstThunk + n * 4;
            if (thunkRva > MAXDWORD || iat > MAXDWORD) return false;
            const BYTE* thunk = image.At(static_cast<DWORD>(thunkRva), 4);
            if (!thunk) return false;
            DWORD value = Value<DWORD>(thunk);
            if (!value) { ended = true; break; }
            std::string function;
            if (value & IMAGE_ORDINAL_FLAG32) {
                if (!storm || (IMAGE_ORDINAL32(value) != 252 && IMAGE_ORDINAL32(value) != 266)) return false;
                function = std::to_string(IMAGE_ORDINAL32(value));
            } else {
                if (storm || value > MAXDWORD - 2) return false;
                function = image.String(value + 2);
                if (function.empty()) return false;
            }
            if (!image.At(static_cast<DWORD>(iat - image.nt.OptionalHeader.ImageBase), 4) || !calls.emplace(function, static_cast<DWORD>(iat)).second)
                return false;
        }
        if (!ended) return false;
    }
    if (!terminated) return false;
    for (const auto* name : { "GetModuleHandleA", "GetModuleFileNameA", "DisableThreadLibraryCalls", "252", "266" })
        if (!calls.count(name)) return false;
    return true;
}

bool MinimalResourceLoader(const Image& image, DWORD& priority) {
    if (!VerifiedMinimalProfile(image)) return false;
    std::map<std::string, DWORD> calls;
    if (!ValidateResourceImports(image, calls)) return false;
    const DWORD start = 0x1000u;
    const BYTE* body = image.At(start, 0x7au);
    const DWORD entryRva = image.nt.OptionalHeader.AddressOfEntryPoint;
    const BYTE* entry = image.At(entryRva, 0x20u);
    if (!body || !entry) return false;
    if ((body[0x0e] != 1 && body[0x0e] != 2) || (body[0x13] != 0 && body[0x13] != 3)) return false;
    if (Value<DWORD>(body + 0x1e) != calls["DisableThreadLibraryCalls"] ||
        Value<DWORD>(body + 0x34) != calls["GetModuleFileNameA"] ||
        Value<DWORD>(body + 0x3f) != calls["GetModuleHandleA"] ||
        Value<DWORD>(body + 0x48) != Value<DWORD>(body + 0x62) ||
        !image.Va(Value<DWORD>(body + 0x48), 4)) return false;
    const DWORD gameVa = Value<DWORD>(body + 0x39);
    if (gameVa < image.nt.OptionalHeader.ImageBase ||
        _stricmp(image.String(gameVa - image.nt.OptionalHeader.ImageBase).c_str(), "Game.dll") != 0) return false;
    const long long dispatchRva = static_cast<long long>(entryRva) + 0x1d + Value<LONG>(entry + 0x19);
    const BYTE* dispatch = dispatchRva >= 0 && dispatchRva <= MAXDWORD ? image.At(static_cast<DWORD>(dispatchRva), 0x20u) : nullptr;
    if (!dispatch || dispatch[0x17] != 0xe8 || dispatchRva + 0x1c + Value<LONG>(dispatch + 0x18) != start) return false;
    auto thunk = [&](size_t callOffset, const char* name) {
        const long long target = static_cast<long long>(start) + callOffset + 5 + Value<LONG>(body + callOffset + 1);
        if (target < 0 || target > MAXDWORD) return false;
        const BYTE* instruction = image.At(static_cast<DWORD>(target), 6);
        return instruction && instruction[0] == 0xff && instruction[1] == 0x25 &&
            Value<DWORD>(instruction + 2) == calls[name];
    };
    if (!thunk(0x57, "266") || !thunk(0x67, "252")) return false;
    // PUSH imm8 sign-extends on x86; preserve the original priority exactly.
    priority = static_cast<DWORD>(static_cast<int>(static_cast<signed char>(body[0x4f])));
    return true;
}

// This is a conservative code-structure profile for the widespread MSVC MPQ
// loader stub, not a filename/hash allowlist. Absolute addresses, image base,
// archive priority, and attach/detach constants may vary. Every non-CRT call in
// its complete user DllMain must be a verified resource operation. Unknown
// loaders, exported code plugins, TLS callbacks and mixed code/data plugins
// must never silently lose their executable behavior.
bool LegacyMsvcResourceLoader(const Image& image, DWORD& priority) {
    if (!VerifiedCrtProfile(image)) return false;
    std::map<std::string, DWORD> calls;
    if (!ValidateResourceImports(image, calls)) return false;
    // '?' bytes are relocation operands or semantically checked below.
    static const char pattern[] =
        "55 8b ec 81 ec 0c 04 00 00 a1 ?? ?? ?? ?? 33 c5 89 45 fc "
        "8b 45 0c 89 85 f4 fb ff ff 83 bd f4 fb ff ff ?? 74 0d "
        "83 bd f4 fb ff ff ?? 74 4c eb 56 eb 54 8b 4d 08 51 "
        "ff 15 ?? ?? ?? ?? 68 00 04 00 00 8d 95 f8 fb ff ff 52 "
        "8b 45 08 50 ff 15 ?? ?? ?? ?? 68 ?? ?? ?? ?? ff 15 ?? ?? ?? ?? "
        "85 c0 75 02 eb 23 68 ?? ?? ?? ?? 6a 00 6a ?? 8d 8d f8 fb ff ff "
        "51 e8 ?? ?? ?? ?? eb 0c 8b 15 ?? ?? ?? ?? 52 e8 ?? ?? ?? ?? "
        "b8 01 00 00 00 8b 4d fc 33 cd e8 ?? ?? ?? ?? 8b e5 5d c2 0c 00";
    std::vector<int> signature;
    for (const char* p = pattern; *p; p += *p == ' ' ? 1 : 2) {
        if (*p == ' ') continue;
        auto hex = [](char c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
        signature.push_back(*p == '?' ? -1 : hex(p[0]) * 16 + hex(p[1]));
    }
    for (const auto& section : image.sections) {
        if (!(section.Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        const BYTE* code = image.At(section.VirtualAddress, section.SizeOfRawData);
        if (!code) return false;
        for (size_t offset = 0; offset + signature.size() <= section.SizeOfRawData; ++offset) {
            const BYTE* body = code + offset;
            bool matches = true;
            for (size_t n = 0; n < signature.size(); ++n)
                if (signature[n] >= 0 && body[n] != signature[n]) { matches = false; break; }
            if (!matches) continue;
            if ((body[34] != 1 && body[34] != 2) || (body[43] != 0 && body[43] != 3))
                continue;
            if (Value<DWORD>(body + 56) != calls["DisableThreadLibraryCalls"] ||
                Value<DWORD>(body + 78) != calls["GetModuleFileNameA"] ||
                Value<DWORD>(body + 89) != calls["GetModuleHandleA"] ||
                Value<DWORD>(body + 100) != Value<DWORD>(body + 124)) continue;
            const DWORD start = section.VirtualAddress + static_cast<DWORD>(offset);
            const DWORD entryRva = image.nt.OptionalHeader.AddressOfEntryPoint;
            const BYTE* entry = image.At(entryRva, 33);
            static const BYTE wrapper[] = { 0x83,0x7c,0x24,0x08,0x01,0x75,0x05,0xe8 };
            static const BYTE arguments[] = { 0xff,0x74,0x24,0x04,0x8b,0x4c,0x24,0x10,0x8b,0x54,0x24,0x0c,0xe8 };
            if (!entry || memcmp(entry, wrapper, sizeof(wrapper)) || memcmp(entry + 12, arguments, sizeof(arguments)) ||
                entry[29] != 0x59 || entry[30] != 0xc2 || entry[31] != 0x0c || entry[32] != 0) continue;
            const long long dispatchRva = static_cast<long long>(entryRva) + 29 + Value<LONG>(entry + 25);
            const BYTE* dispatch = dispatchRva >= 0 && dispatchRva <= MAXDWORD ? image.At(static_cast<DWORD>(dispatchRva), 0x6c) : nullptr;
            // The actual CRT entry must call this resource DllMain with all three
            // notification arguments; an unused lookalike function is insufficient.
            if (!dispatch || dispatch[0x64] != 0x57 || dispatch[0x65] != 0x56 || dispatch[0x66] != 0x53 ||
                dispatch[0x67] != 0xe8 || dispatchRva + 0x6c + Value<LONG>(dispatch + 0x68) != start) continue;
            auto thunk = [&](size_t callOffset, const char* name) {
                const long long target = static_cast<long long>(start) + callOffset + 5 +
                    Value<LONG>(body + callOffset + 1);
                if (target < 0 || target > MAXDWORD) return false;
                const BYTE* instruction = image.At(static_cast<DWORD>(target), 6);
                return instruction && instruction[0] == 0xff && instruction[1] == 0x25 &&
                    Value<DWORD>(instruction + 2) == calls[name];
            };
            if (!thunk(115, "266") || !thunk(129, "252")) continue;
            const DWORD cookie = Value<DWORD>(body + 10);
            const long long checkRva = static_cast<long long>(start) + 0x95 + Value<LONG>(body + 0x91);
            const BYTE* check = checkRva >= 0 && checkRva <= MAXDWORD ? image.At(static_cast<DWORD>(checkRva), 10) : nullptr;
            if (!image.Va(cookie, 4) || !image.Va(Value<DWORD>(body + 100), 4) || !check ||
                check[0] != 0x3b || check[1] != 0x0d || Value<DWORD>(check + 2) != cookie ||
                check[6] != 0x75 || check[7] != 2 || check[8] != 0xf3 || check[9] != 0xc3) continue;
            const DWORD gameVa = Value<DWORD>(body + 83);
            if (gameVa < image.nt.OptionalHeader.ImageBase ||
                _stricmp(image.String(gameVa - image.nt.OptionalHeader.ImageBase).c_str(), "Game.dll") != 0) continue;
            // PUSH imm8 sign-extends on x86; preserve the original priority exactly.
            priority = static_cast<DWORD>(static_cast<int>(static_cast<signed char>(body[107])));
            return true;
        }
    }
    return false;
}

bool LegacyResourceLoader(const Image& image, DWORD& priority) {
    return LegacyMsvcResourceLoader(image, priority) || MinimalResourceLoader(image, priority);
}

bool AnsiPath(const std::wstring& path, std::string& ansi) {
    auto convert = [&](const std::wstring& input) {
        const bool utf8 = GetACP() == CP_UTF8;
        BOOL substituted = FALSE;
        int length = WideCharToMultiByte(CP_ACP, utf8 ? WC_ERR_INVALID_CHARS : WC_NO_BEST_FIT_CHARS,
            input.c_str(), -1, nullptr, 0, nullptr, utf8 ? nullptr : &substituted);
        if (!length || substituted || length > MAX_PATH) return false;
        std::vector<char> buffer(length);
        if (!WideCharToMultiByte(CP_ACP, utf8 ? WC_ERR_INVALID_CHARS : WC_NO_BEST_FIT_CHARS,
            input.c_str(), -1, buffer.data(), length, nullptr, utf8 ? nullptr : &substituted) || substituted) return false;
        ansi.assign(buffer.data()); return true;
    };
    if (convert(path)) return true;
    wchar_t shortPath[MAX_PATH]{};
    const DWORD length = GetShortPathNameW(path.c_str(), shortPath, MAX_PATH);
    if (length && length < MAX_PATH && convert(shortPath)) return true;
    SetLastError(ERROR_NO_UNICODE_TRANSLATION); return false;
}
using OpenArchive = BOOL(WINAPI*)(const char*, DWORD, DWORD, HANDLE*);
bool GuardedOpen(OpenArchive open, const char* path, DWORD priority, HANDLE* archive) {
    __try { return open(path, priority, 0, archive) != FALSE && *archive != nullptr; }
    __except (EXCEPTION_EXECUTE_HANDLER) { *archive = nullptr; SetLastError(ERROR_INVALID_DATA); return false; }
}
}

Description Inspect(const std::wstring& path) {
    Description result;
    File file(path);
    DWORD signature = 0;
    if (!file.Read(0, &signature, 4)) return result;
    if (signature == mpqSignature) {
        result.kind = ValidMpq(file, 0) ? Kind::Archive : Kind::InvalidArchive;
        return result;
    }
    Image image; ULONGLONG end = 0;
    if (!LoadImage(file, image, end) || !LegacyResourceLoader(image, result.priority)) return result;
    result.kind = Kind::InvalidArchive; // never fall back to this DLL's broken lifecycle
    const ULONGLONG first = (end + 511) & ~511ull;
    // Legacy Storm searches 512-byte boundaries; bound padding scans to 64 KiB.
    for (ULONGLONG offset = first; offset < first + 65536 && offset + 32 <= file.size; offset += 512) {
        if (!file.Read(offset, &signature, 4)) break;
        if (signature != mpqSignature) continue;
        result.offset = offset;
        result.kind = ValidMpq(file, offset) ? Kind::Archive : Kind::InvalidArchive;
        break;
    }
    return result;
}

bool Mount(const std::wstring& path, const Description& description, HANDLE* archive) {
    *archive = nullptr;
    if (description.kind != Kind::Archive) { SetLastError(ERROR_INVALID_DATA); return false; }
    HMODULE storm = GetModuleHandleW(L"Storm.dll");
    auto open = storm ? reinterpret_cast<OpenArchive>(GetProcAddress(storm, MAKEINTRESOURCEA(266))) : nullptr;
    if (!open) { SetLastError(ERROR_PROC_NOT_FOUND); return false; }
    std::string ansi;
    if (!AnsiPath(path, ansi)) return false;
    return GuardedOpen(open, ansi.c_str(), description.priority, archive);
}
}
