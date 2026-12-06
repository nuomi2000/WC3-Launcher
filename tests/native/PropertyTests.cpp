// WC3 Native C++ Property-Based Test Suite Entry Point
// Runs:
//   - Framework self-verification (PROP-META-001 PRNG golden vector, PROP-META-002 Shrinker convergence)
//   - Core Native Properties (PROP-CPP-001 .. PROP-CPP-023) via PropertyTestsCore.inl
//   - Runtime/Lua/KKAPI/Loader/Window/WFE Properties (PROP-CPP-024 .. PROP-CPP-056) via PropertyTestsRuntime.inl
//   - Cross-Boundary JSONL Export/Verify (--export-xb / --verify-xb / --pbt-xb / --cross-boundary)
//
// Build targets: Release|Win32 (/MT, stdcpp17) AND scripts/Test-ASan.ps1 (/MD /EHa /fsanitize=address).
// Strictly zero modifications to repo files, FULLPACK/, desktop config.json, or Windows Registry.

#include "PropertyTestFramework.h"
#include "PropertyTestsCore.inl"
#include "PropertyTestsRuntime.inl"

#include <cstdio>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace PbtCrossBoundary {

inline std::string Base64Encode(const std::vector<uint8_t>& data) {
    static constexpr char kTab[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((data.size() + 2u) / 3u) * 4u);
    size_t i = 0;
    while (i + 3u <= data.size()) {
        const uint32_t n = (static_cast<uint32_t>(data[i]) << 16) |
                           (static_cast<uint32_t>(data[i + 1u]) << 8) |
                           static_cast<uint32_t>(data[i + 2u]);
        out.push_back(kTab[(n >> 18) & 63u]);
        out.push_back(kTab[(n >> 12) & 63u]);
        out.push_back(kTab[(n >> 6) & 63u]);
        out.push_back(kTab[n & 63u]);
        i += 3u;
    }
    if (i < data.size()) {
        uint32_t n = static_cast<uint32_t>(data[i]) << 16;
        out.push_back(kTab[(n >> 18) & 63u]);
        if (i + 1u < data.size()) {
            n |= static_cast<uint32_t>(data[i + 1u]) << 8;
            out.push_back(kTab[(n >> 12) & 63u]);
            out.push_back(kTab[(n >> 6) & 63u]);
            out.push_back('=');
        } else {
            out.push_back(kTab[(n >> 12) & 63u]);
            out.push_back('=');
            out.push_back('=');
        }
    }
    return out;
}

inline bool Base64Decode(std::string_view sv, std::vector<uint8_t>& out) {
    out.clear();
    auto val = [](unsigned char c) noexcept -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return 26 + (c - 'a');
        if (c >= '0' && c <= '9') return 52 + (c - '0');
        if (c == '+') return 62;
        if (c == '/') return 63;
        return -1;
    };
    uint32_t acc = 0;
    int bits = -8;
    for (unsigned char c : sv) {
        if (c == '=' || c == '\r' || c == '\n' || c == ' ') continue;
        const int v = val(c);
        if (v < 0) return false;
        acc = (acc << 6) | static_cast<uint32_t>(v);
        bits += 6;
        if (bits >= 0) {
            out.push_back(static_cast<uint8_t>((acc >> bits) & 0xFFu));
            bits -= 8;
        }
    }
    return true;
}

inline std::string FormatHex64(uint64_t v) {
    char buf[24]{};
    std::snprintf(buf, sizeof(buf), "0x%016llX", static_cast<unsigned long long>(v));
    return buf;
}

inline std::string FormatHex32(uint32_t v) {
    char buf[16]{};
    std::snprintf(buf, sizeof(buf), "0x%08X", static_cast<unsigned>(v));
    return buf;
}

inline uint32_t WfeModsToWin32(uint32_t wfeMods) noexcept {
    // HotSettingsKeys::WindowsChatKey uses WFE bit order (CTRL=1, ALT=2, SHIFT=4),
    // whereas Win32 RegisterHotKey / C# ChatKey.Parse uses MOD_* (ALT=1, CTRL=2, SHIFT=4, WIN=8).
    return ((wfeMods & 1u) << 1) | ((wfeMods & 2u) >> 1) | (wfeMods & 4u);
}

inline std::string GenSharedWindowsHotkeyExpr(pbt::Rng& rng, size_t idx) {
    // Shared common invalid corpus (both C++ WindowsChatKey and C# ChatKey.Parse MUST reject all of these).
    static constexpr std::array<const char*, 12> kCommonInvalid = {
        "", "   ", "F0", "F01", "F13", "F+1",
        "Ctrl+Ctrl", "Ctrl+Ctrl+A", "Alt+Alt+Q", "F1+Ctrl", "Windows+F1", "Numpad10"
    };
    if (idx < kCommonInvalid.size()) {
        return kCommonInvalid[idx];
    }
    // Shared valid Windows chat hotkey domain: subset of [Ctrl, Alt, Shift] + (A-Z | 0-9 | F1-F12 | Space | Enter | Escape).
    static constexpr std::array<const char*, 3> kModNames = { "Ctrl", "Alt", "Shift" };
    std::string expr;
    const uint32_t modMask = rng.NextRangeU32(0u, 7u);
    std::array<size_t, 3> order = { 0u, 1u, 2u };
    if (rng.NextBool(0.5)) std::swap(order[0], order[1]);
    if (rng.NextBool(0.5)) std::swap(order[1], order[2]);
    for (size_t ordIdx : order) {
        if ((modMask & (1u << ordIdx)) != 0u) {
            std::string tok = kModNames[ordIdx];
            if (rng.NextBool(0.25)) {
                for (char& ch : tok) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
            }
            if (!expr.empty()) expr += rng.NextBool(0.2) ? " + " : "+";
            expr += tok;
        }
    }
    if (!expr.empty()) expr += rng.NextBool(0.2) ? " + " : "+";

    const int kind = rng.NextRangeInt(0, 3);
    if (kind == 0) {
        char ch = static_cast<char>('A' + rng.NextRangeInt(0, 25));
        if (rng.NextBool(0.25)) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        expr.push_back(ch);
    } else if (kind == 1) {
        expr.push_back(static_cast<char>('0' + rng.NextRangeInt(0, 9)));
    } else if (kind == 2) {
        expr += "F" + std::to_string(rng.NextRangeInt(1, 12));
    } else {
        static constexpr std::array<const char*, 3> kSpecial = { "Space", "Enter", "Escape" };
        expr += rng.Pick(kSpecial);
    }
    return expr;
}

inline bool ExportCrossBoundaryJsonl(const std::string& path, const pbt::Options& opts) {
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) {
        std::cout << "FAIL PROP-XB-EXPORT unable to open output JSONL: " << path << "\n";
        return false;
    }

    // 1. PRNG golden alignment record (matches C# BugPropertyTests.CrossBoundary.cs bit-for-bit!)
    {
        uint64_t sm0 = 0ULL;
        const uint64_t splitMixZero = pbt::SplitMix64Next(sm0);
        pbt::Rng prng(opts.seed);
        nlohmann::json rec = nlohmann::json::object();
        rec["kind"] = "prng_golden";
        rec["id"] = "PRNG-GOLDEN";
        rec["seed"] = FormatHex64(opts.seed);
        rec["splitmix0"] = FormatHex64(splitMixZero);
        nlohmann::json first8 = nlohmann::json::array();
        for (int i = 0; i < 8; ++i) first8.push_back(FormatHex64(prng.NextU64()));
        rec["first8"] = std::move(first8);
        ofs << rec.dump() << "\n";
    }

    // 2. PROP-XB-001 ComputeFolderHash vectors
    {
        static const std::array<std::wstring, 12> kFixedPaths = {
            L"C:\\War3", L"C:\\War3\\", L"\\\\?\\C:\\War3", L"C:\\WAR3\\\\\\", L"C:/War3/",
            L"D:\\", L"D:", L"\\\\?\\D:\\", L"\\\\server\\share\\War3", L"\\\\?\\UNC\\server\\share\\War3",
            L"C:\\\x9B54\x7378\x722D\x9738III\\Frozen Throne", L"D:\\\x65E5\x672C\x8A9E\x30B2\x30FC\x30E0\\\x9B54\x7378 1.27a\\"
        };
        for (size_t i = 0; i < kFixedPaths.size(); ++i) {
            const std::wstring h = JapiEmbeddedRuntime::ComputeFolderHash(kFixedPaths[i]);
            nlohmann::json rec = nlohmann::json::object();
            rec["kind"] = "folder_hash";
            char idBuf[24]{};
            std::snprintf(idBuf, sizeof(idBuf), "XB001-%03zu", i);
            rec["id"] = idBuf;
            rec["input"] = pbt::Sys::WideToUtf8(kFixedPaths[i]);
            rec["hash"] = pbt::Sys::WideToUtf8(h);
            ofs << rec.dump() << "\n";
        }
    }

    // 3. PROP-XB-002 Hotkey grammar vectors (shared Windows chat hotkey domain + common invalid samples, Win32 MOD_* bit order)
    {
        pbt::Rng rng2(pbt::DerivePropertySeed(opts.seed, "PROP-XB-002"));
        for (size_t i = 0; i < 60u; ++i) {
            const std::string expr = GenSharedWindowsHotkeyExpr(rng2, i);
            const auto parsed = HotSettingsKeys::WindowsChatKey(expr);
            nlohmann::json rec = nlohmann::json::object();
            rec["kind"] = "hotkey_parse";
            char idBuf[24]{};
            std::snprintf(idBuf, sizeof(idBuf), "XB002-%03zu", i);
            rec["id"] = idBuf;
            rec["input"] = expr;
            rec["accepted"] = static_cast<bool>(parsed);
            rec["vk"] = parsed.code;
            rec["modifiers"] = parsed ? WfeModsToWin32(parsed.modifiers) : 0u;
            ofs << rec.dump() << "\n";
        }
    }

    // 4. PROP-XB-003 PlayerName normalization & placeholder parity vectors
    {
        static const std::array<std::string, 12> kFixedNames = {
            "",
            "   ",
            "\xE5\xA1\xAB\xE5\x85\xA5ID",             // 填入ID
            "  \xE5\xA1\xAB\xE5\x85\xA5ID  ",         // "  填入ID  "
            "\t\xE5\xA1\xAB\xE5\x85\xA5ID\r\n",       // "\t填入ID\r\n"
            "\xE7\x8E\xA9\xE5\xAE\xB6",               // 玩家
            " \xE7\x8E\xA9\xE5\xAE\xB6 ",             // " 玩家 " (preserves outer spaces for non-placeholder!)
            "Arthas",
            "Hero_127a",
            "Player\xE6\xB8\xAC\xE8\xA9\xA6",         // Player測試
            "AB",
            "ValidName123"
        };
        auto isAsciiBlank = [](std::string_view sv) noexcept -> bool {
            for (unsigned char c : sv) {
                if (c != ' ' && c != '\t' && c != '\r' && c != '\n') return false;
            }
            return true;
        };
        for (size_t i = 0; i < kFixedNames.size(); ++i) {
            const std::string& rawName = kFixedNames[i];
            const bool isPlaceholder = isAsciiBlank(rawName) || PlayerNameBridge::Detail::IsDefaultPlaceholder(rawName);
            const std::string normalized = isPlaceholder ? std::string("\xE7\x8E\xA9\xE5\xAE\xB6") : rawName;
            nlohmann::json rec = nlohmann::json::object();
            rec["kind"] = "player_name";
            char idBuf[24]{};
            std::snprintf(idBuf, sizeof(idBuf), "XB003-%03zu", i);
            rec["id"] = idBuf;
            rec["input"] = rawName;
            rec["normalized"] = normalized;
            rec["placeholder"] = isPlaceholder;
            ofs << rec.dump() << "\n";
        }
    }

    // 5. PROP-XB-005 SFZ1 round-trip vectors
    {
        pbt::Rng rng5(pbt::DerivePropertySeed(opts.seed, "PROP-XB-005"));
        static constexpr std::array<size_t, 5> kSizes = { 1u, 16u, 64u, 512u, 2048u };
        for (size_t i = 0; i < 12u; ++i) {
            const size_t sz = rng5.Pick(kSizes);
            const std::vector<uint8_t> raw = pbt::Gen::Bytes(rng5, sz, sz);
            const std::vector<uint8_t> sfz = pbt::Sys::BuildSfz1Payload(raw);
            nlohmann::json rec = nlohmann::json::object();
            rec["kind"] = "sfz1_roundtrip";
            char idBuf[24]{};
            std::snprintf(idBuf, sizeof(idBuf), "XB005-%03zu", i);
            rec["id"] = idBuf;
            rec["rawSize"] = raw.size();
            rec["crc32"] = FormatHex32(DeflateDecode::Crc32(raw.data(), raw.size()));
            rec["sfz1Base64"] = Base64Encode(sfz);
            rec["rawBase64"] = Base64Encode(raw);
            ofs << rec.dump() << "\n";
        }
    }

    std::cout << "PASS PROP-XB-EXPORT exported native cross-boundary JSONL vectors to " << path << "\n";
    return true;
}

inline bool VerifyCrossBoundaryJsonl(const std::string& path) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open()) {
        std::cout << "FAIL PROP-XB-VERIFY unable to open JSONL file: " << path << "\n";
        return false;
    }

    size_t checked = 0u;
    size_t mismatches = 0u;
    std::string firstErr;
    std::string line;

    while (std::getline(ifs, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;

        nlohmann::json doc;
        try {
            doc = nlohmann::json::parse(line);
        } catch (const std::exception& ex) {
            ++mismatches;
            if (firstErr.empty()) firstErr = std::string("JSON parse error: ") + ex.what();
            continue;
        }
        if (!doc.is_object() || !doc.contains("kind") || !doc["kind"].is_string()) continue;
        const std::string kind = doc["kind"].get<std::string>();

        if (kind == "prng_golden") {
            ++checked;
            uint64_t sm0 = 0ULL;
            const std::string expSm0 = FormatHex64(pbt::SplitMix64Next(sm0));
            const std::string gotSm0 = doc.value("splitmix0", "");
            if (_stricmp(gotSm0.c_str(), expSm0.c_str()) != 0) {
                ++mismatches;
                if (firstErr.empty()) firstErr = "prng_golden splitmix0 mismatch: " + gotSm0 + " vs " + expSm0;
            }
            if (doc.contains("seed") && doc["seed"].is_string() &&
                doc.contains("first8") && doc["first8"].is_array()) {
                uint64_t seedVal = 0ULL;
                if (pbt::TryParseU64(doc["seed"].get<std::string>().c_str(), seedVal)) {
                    pbt::Rng r(seedVal);
                    for (size_t i = 0; i < doc["first8"].size(); ++i) {
                        const std::string exp = FormatHex64(r.NextU64());
                        const std::string got = doc["first8"][i].get<std::string>();
                        if (_stricmp(got.c_str(), exp.c_str()) != 0) {
                            ++mismatches;
                            if (firstErr.empty()) firstErr = "prng_golden first8[" + std::to_string(i) + "] mismatch";
                            break;
                        }
                    }
                }
            }
        } else if (kind == "folder_hash") {
            ++checked;
            const std::string inputUtf8 = doc.value("input", "");
            const std::string expected = doc.value("hash", "");
            const std::wstring inputWide = JapiEmbeddedRuntime::Utf8ToWidePath(inputUtf8);
            const std::string actual = pbt::Sys::WideToUtf8(JapiEmbeddedRuntime::ComputeFolderHash(inputWide));
            if (_stricmp(actual.c_str(), expected.c_str()) != 0) {
                ++mismatches;
                if (firstErr.empty()) {
                    firstErr = "folder_hash mismatch on '" + inputUtf8 + "': C++=" + actual + " vs JSONL=" + expected;
                }
            }
        } else if (kind == "hotkey_parse") {
            ++checked;
            const std::string expr = doc.value("input", "");
            const bool csharpAccepted = doc.value("accepted", false);
            const uint32_t csharpVk = doc.value("vk", 0u);
            const uint32_t csharpMods = doc.value("modifiers", 0u);
            const auto nativeKey = HotSettingsKeys::WindowsChatKey(expr);
            const bool nativeAccepted = static_cast<bool>(nativeKey);
            const uint32_t nativeWin32Mods = nativeAccepted ? WfeModsToWin32(nativeKey.modifiers) : 0u;
            if (csharpAccepted && (csharpMods & 8u) == 0u) {
                // Non-Win accepted Windows chat key MUST be strictly accepted by native with identical (vk, Win32 MOD_*).
                if (!nativeAccepted || nativeKey.code != csharpVk || nativeWin32Mods != csharpMods) {
                    ++mismatches;
                    if (firstErr.empty()) {
                        firstErr = "hotkey_parse mismatch on '" + expr + "': C++=(acc=" +
                                   std::to_string(nativeAccepted ? 1 : 0) + ",vk=" + std::to_string(nativeKey.code) +
                                   ",mod=" + std::to_string(nativeWin32Mods) + ") vs C#=(acc=1,vk=" +
                                   std::to_string(csharpVk) + ",mod=" + std::to_string(csharpMods) + ")";
                    }
                }
            } else if (csharpAccepted && (csharpMods & 8u) != 0u) {
                // Win modifier (bit 8) is intentionally excluded from native chords in HotSettingsKeys::WindowsChatKey.
                if (nativeAccepted) {
                    ++mismatches;
                    if (firstErr.empty()) {
                        firstErr = "hotkey_parse Win+ modifier was unexpectedly accepted by native on '" + expr + "'";
                    }
                }
            }
        } else if (kind == "player_name") {
            ++checked;
            const std::string rawName = doc.value("input", "");
            const std::string expNorm = doc.value("normalized", "");
            const std::string_view trimmed = PlayerNameBridge::Detail::TrimWhitespaceView(rawName);
            const bool isSharedPlaceholder = trimmed.empty() || trimmed == "\xE5\xA1\xAB\xE5\x85\xA5ID";
            const bool isQuestionOnly = !trimmed.empty() && PlayerNameBridge::Detail::HasCorruptedQuestionMarks(trimmed);
            const bool isNativePlaceholder = PlayerNameBridge::Detail::IsDefaultPlaceholder(rawName);

            if (isSharedPlaceholder) {
                if (!isNativePlaceholder || expNorm != "\xE7\x8E\xA9\xE5\xAE\xB6") {
                    ++mismatches;
                    if (firstErr.empty()) {
                        firstErr = "player_name shared placeholder mismatch on '" + rawName +
                                   "': expected default player name, got '" + expNorm + "'";
                    }
                }
            } else if (isQuestionOnly) {
                // C++ treats pure '?' strings (corrupted ANSI registry) as placeholder, while C# ConfigValidator preserves them.
                if (expNorm != rawName) {
                    ++mismatches;
                    if (firstErr.empty()) {
                        firstErr = "player_name question-only mismatch on '" + rawName + "': got '" + expNorm + "'";
                    }
                }
            } else {
                // Non-placeholder with visible ASCII characters must be preserved unchanged by C# NormalizePlayerName.
                bool hasVisibleAscii = false;
                for (unsigned char c : rawName) {
                    if (c > 0x20u && c < 0x7Fu) { hasVisibleAscii = true; break; }
                }
                if (!isNativePlaceholder && hasVisibleAscii && expNorm != rawName) {
                    ++mismatches;
                    if (firstErr.empty()) {
                        firstErr = "player_name non-placeholder mismatch on '" + rawName + "': got '" + expNorm + "'";
                    }
                }
            }
        } else if (kind == "sfz1_roundtrip") {
            ++checked;
            std::vector<uint8_t> sfzBytes, rawExp;
            if (!Base64Decode(doc.value("sfz1Base64", ""), sfzBytes) ||
                !Base64Decode(doc.value("rawBase64", ""), rawExp)) {
                ++mismatches;
                if (firstErr.empty()) firstErr = "sfz1_roundtrip base64 decode failed";
                continue;
            }
            std::vector<uint8_t> actual(rawExp.size(), 0u);
            if (!DeflateDecode::UnpackSfz1ToBuffer(sfzBytes.data(), sfzBytes.size(), actual.data(), actual.size()) ||
                actual != rawExp) {
                ++mismatches;
                if (firstErr.empty()) firstErr = "sfz1_roundtrip C++ UnpackSfz1ToBuffer mismatch on " + doc.value("id", "");
            }
        }
    }

    if (mismatches == 0u && checked > 0u) {
        std::cout << "PASS PROP-XB-VERIFY verified " << checked << " cross-boundary JSONL vector(s) from " << path << "\n";
        return true;
    }
    std::cout << "FAIL PROP-XB-VERIFY checked=" << checked << " mismatches=" << mismatches
              << (firstErr.empty() ? "" : (": " + firstErr)) << "\n";
    return false;
}

} // namespace PbtCrossBoundary

int main(int argc, char** argv) {
    // Ensure registry writes from PlayerNameBridge are permanently disabled during all tests.
    PlayerNameBridge::Detail::g_writeRegistryEnabled = false;

    const pbt::Options opts = pbt::ParseOptions(argc, argv);

    if (!opts.exportXbPath.empty()) {
        if (!PbtCrossBoundary::ExportCrossBoundaryJsonl(opts.exportXbPath, opts)) {
            return 1;
        }
        // If user only requested export with no verify/filter, allow exporting cleanly or continuing full suite
        if (opts.verifyXbPath.empty() && opts.filter == "XB-ONLY") {
            return 0;
        }
    }

    pbt::Runner runner(opts);

    // 1. Meta self-tests: deterministic PRNG golden vector & shrinker convergence proof
    runner.RunFrameworkSelfTests();

    // 2. Core Native Properties (PROP-CPP-001 .. PROP-CPP-023)
    PbtCore::RunAllCoreProperties(runner);

    // 3. Runtime / Lua / KKAPI / Loader / Window / WFE Properties (PROP-CPP-024 .. PROP-CPP-056)
    PbtRuntime::RunAllRuntimeProperties(runner);

    // 4. Optional Cross-Boundary JSONL verification against C# exported vectors
    bool xbOk = true;
    if (!opts.verifyXbPath.empty()) {
        xbOk = PbtCrossBoundary::VerifyCrossBoundaryJsonl(opts.verifyXbPath);
    }

    std::cout << "=== Native Property-Based Tests Summary: "
              << runner.Passed() << " PASSED, "
              << runner.Failed() << " FAILED, "
              << runner.Skipped() << " SKIPPED "
              << "(seed=0x" << std::hex << std::uppercase << opts.seed << std::dec
              << ", cases=" << opts.cases << ") ===\n";

    return (runner.Failed() == 0u && xbOk) ? 0 : 1;
}
