#include <Windows.h>
#include <string>
static unsigned suppressedDialogs = 0;
static std::wstring lastDialogBody;
static std::wstring lastDialogTitle;
static int WINAPI QuietMessageBox(HWND, LPCWSTR text, LPCWSTR caption, UINT) {
    ++suppressedDialogs;
    lastDialogBody = text ? text : L"";
    lastDialogTitle = caption ? caption : L"";
    return IDOK;
}
#define MessageBoxW QuietMessageBox
#include "../../dllloader/dllloader/JassDebug.cpp"
#undef MessageBoxW
#include "../../dllloader/dllloader/DeflateDecode.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

static const char* Names(uint32_t index, void*) {
    static const char* const table[] = { "main", "udg_Hero", "InitTrig" };
    return index < 3 ? table[index] : nullptr;
}

static std::string Op(uint8_t b1, uint8_t b2, uint8_t code, uint32_t arg) {
    uint8_t op[8] = { 0, b1, b2, code };
    memcpy(op + 4, &arg, 4);
    char out[256];
    JassDebug::FormatOp(op, &Names, nullptr, out, sizeof(out));
    return out;
}

static LONG previousResult = EXCEPTION_CONTINUE_EXECUTION;
static EXCEPTION_POINTERS* expectedPointers = nullptr;
static unsigned previousCalls = 0;
static LONG WINAPI Previous(EXCEPTION_POINTERS* ep) {
    ++previousCalls;
    if (ep == expectedPointers) ep->ContextRecord->Eax = 0x12345678;
    return previousResult;
}

int main() {
    std::cout << std::unitbuf;
    int failures = 0;
    auto check = [&](bool ok, const char* label) {
        std::cout << (ok ? "PASS " : "FAIL ") << label << '\n';
        if (!ok) ++failures;
    };

    namespace fs = std::filesystem;
    wchar_t tempDirBuf[MAX_PATH]{};
    GetTempPathW(MAX_PATH, tempDirBuf);
    fs::path crashLogDir = fs::path(tempDirBuf) / (L"WC3-jassdebug-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
    fs::create_directories(crashLogDir);
    JassDebug::SetCrashLogDirectoryForTests(crashLogDir.c_str());

    check(Op(0, 0, 0x03, 0) == u8"定義函式：main", "function header uses dword symbol index (zh-TW)");
    check(Op(2, 0, 0x08, 1) == u8"將函式2號參數賦值給變數udg_Hero", "param assign uses byte1 and name (zh-TW)");
    check(Op(0, 3, 0x0c, 0xABC) == u8"為3號暫存器賦值ABC", "literal uses register byte and hex arg (zh-TW)");
    check(Op(0, 4, 0x0e, 1) == u8"將變數udg_Hero的值存入4號暫存器", "load variable keeps original arg order (zh-TW)");
    check(Op(0, 5, 0x11, 1) == u8"將5號暫存器賦值給變數udg_Hero", "store register keeps original arg order (zh-TW)");
    check(Op(0, 0, 0x16, 2) == u8"呼叫JASS函式：InitTrig", "jass call (zh-TW)");
    check(Op(0, 0, 0x17, 0) == u8"整數轉實數" && Op(0, 0, 0x27, 0) == u8"回傳" && Op(0, 0, 0x2b, 0) == u8"跳轉",
        "plain opcodes follow the original jump table (0x17..0x2b, zh-TW)");
    check(Op(0, 0, 0x02, 0) == u8"未定義語句" && Op(0, 0, 0x09, 0) == u8"未定義語句" && Op(0, 0, 0x2c, 0) == u8"未定義語句",
        "gaps and out-of-range opcodes are undefined (zh-TW)");
    check(Op(0, 0, 0x05, 99) == u8"宣告區域變數：(null)", "missing symbol does not crash (zh-TW)");

    // Synthetic sections: a "config" substring inside another string must lose to the NUL-bounded one.
    std::vector<uint8_t> rdata(80, 0), text(32, 0x90);
    memcpy(&rdata[1], "xconfig", 8);
    memcpy(&rdata[20], "config", 7);
    memcpy(&rdata[40], "Warcraft III (build 6059)", 25);
    JassDebug::Sections s;
    s.rdata = { rdata.data(), rdata.data() + rdata.size() };
    s.text = { text.data(), text.data() + text.size() };
    const uint8_t* str = JassDebug::FindString(s, "config", 7);
    check(str == &rdata[20], "string search prefers NUL-prefixed match");
    uint32_t addr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(str));
    memcpy(&text[9], &addr, 4);
    check(JassDebug::FindDwordRef(s.text, addr) == &text[9], "xref finder locates dword reference in text");
    check(JassDebug::FindBuild(s) == 6059, "build number parsed from version banner");
    check(JassDebug::FindString(s, "missing", 8) == nullptr, "absent string returns null");

    // Length decoder walk: nop; mov eax,imm32; call rel32 -> target.
    uint8_t code[16] = { 0x90, 0xB8, 1, 2, 3, 4, 0xE8, 0x10, 0, 0, 0 };
    check(JassDebug::NextCallTarget(code) == code + 6 + 5 + 0x10, "instruction walk finds first rel32 call");

    // Round 17 (R17-06): cmp eax, imm32 (0x3D) / sub eax, imm32 (0x2D) / xor al, imm8 (0x34) / and al, imm8 (0x24)
    // with 0xE8 inside immediates must decode full immediate widths before reaching the real CALL rel32.
    uint8_t aluImmCode[24] = {
        0x3D, 0xE8, 0x01, 0x00, 0x00, // cmp eax, 0x1E8 (5 bytes)
        0x2D, 0xE8, 0x02, 0x00, 0x00, // sub eax, 0x2E8 (5 bytes)
        0x34, 0xE8,                   // xor al, 0xE8   (2 bytes)
        0x24, 0xE8,                   // and al, 0xE8   (2 bytes)
        0xE8, 0x18, 0x00, 0x00, 0x00  // call +0x18     (5 bytes)
    };
    check(JassDebug::NextCallTarget(aluImmCode) == aluImmCode + 14 + 5 + 0x18,
        "Round 17 hde32 decodes AND/SUB/XOR/CMP AL/eAX immediates without desyncing on embedded 0xE8 bytes");

    // Round 22: DeflateDecode SFZ1 + Zlib Z_SYNC_FLUSH tests
    {
        const std::string rawText = "Hello SFZ1 Warcraft III Embedded Asset Test Payload!";
        const uint32_t rawLen = static_cast<uint32_t>(rawText.size());
        const uint32_t crc = DeflateDecode::Crc32(reinterpret_cast<const uint8_t*>(rawText.data()), rawLen);
        std::vector<uint8_t> sfz1(12 + 5 + rawLen);
        memcpy(sfz1.data(), "SFZ1", 4);
        memcpy(sfz1.data() + 4, &rawLen, 4);
        memcpy(sfz1.data() + 8, &crc, 4);
        sfz1[12] = 0x01; // BFINAL=1, BTYPE=00 (stored block)
        const uint16_t len16 = static_cast<uint16_t>(rawLen);
        const uint16_t nlen16 = static_cast<uint16_t>(len16 ^ 0xFFFFu);
        memcpy(sfz1.data() + 13, &len16, 2);
        memcpy(sfz1.data() + 15, &nlen16, 2);
        memcpy(sfz1.data() + 17, rawText.data(), rawLen);

        std::vector<uint8_t> out(rawLen);
        check(DeflateDecode::UnpackSfz1ToBuffer(sfz1.data(), sfz1.size(), out.data(), out.size()) &&
              memcmp(out.data(), rawText.data(), rawLen) == 0,
            "Round 22 DeflateDecode unpacks SFZ1 container and verifies IEEE CRC32");
        sfz1[17] ^= 0xFFu;
        check(!DeflateDecode::UnpackSfz1ToBuffer(sfz1.data(), sfz1.size(), out.data(), out.size()),
            "Round 22 DeflateDecode rejects corrupted SFZ1 payload on CRC32 mismatch");

        // Z_SYNC_FLUSH non-final zlib block (BFINAL=0, BTYPE=00)
        std::vector<uint8_t> zlibSync(2 + 5 + rawLen);
        zlibSync[0] = 0x78; zlibSync[1] = 0x01;
        zlibSync[2] = 0x00; // BFINAL=0, BTYPE=00
        memcpy(zlibSync.data() + 3, &len16, 2);
        memcpy(zlibSync.data() + 5, &nlen16, 2);
        memcpy(zlibSync.data() + 7, rawText.data(), rawLen);
        std::vector<uint8_t> zout(rawLen, 0);
        size_t actualZOut = 0;
        check(DeflateDecode::InflateZlib(zlibSync.data(), zlibSync.size(), zout.data(), zout.size(), &actualZOut, true) &&
              actualZOut == rawLen && memcmp(zout.data(), rawText.data(), rawLen) == 0,
            "Round 22 DeflateDecode InflateZlib decodes Z_SYNC_FLUSH non-final .w3g blocks cleanly");
    }

    uintptr_t fakeStack[4] = {
        0, reinterpret_cast<uintptr_t>(&Op),
        0, reinterpret_cast<uintptr_t>(&Names)
    };
    fakeStack[0] = reinterpret_cast<uintptr_t>(&fakeStack[2]);

    EXCEPTION_RECORD record{};
    record.ExceptionCode = EXCEPTION_ACCESS_VIOLATION;
    record.ExceptionAddress = reinterpret_cast<PVOID>(&Previous);
    record.NumberParameters = 2;
    record.ExceptionInformation[0] = 0; // read
    record.ExceptionInformation[1] = 0xDEADBEEFu;

    CONTEXT context{};
    context.Eip = static_cast<DWORD>(reinterpret_cast<uintptr_t>(&Previous));
    context.Ebp = static_cast<DWORD>(reinterpret_cast<uintptr_t>(&fakeStack[0]));
    context.Esp = static_cast<DWORD>(reinterpret_cast<uintptr_t>(&fakeStack[0]));
    context.Ebx = 0xCAFEBABEu;

    EXCEPTION_POINTERS ep{&record, &context};
    expectedPointers = &ep;
    check(JassDebug::Filter(&ep) == EXCEPTION_EXECUTE_HANDLER, "20261006 S1 no preceding filter retains the original fallback disposition");

    const auto initialFilter = SetUnhandledExceptionFilter(&Previous);
    check(JassDebug::Install() == nullptr && JassDebug::Install() == nullptr, "install is idempotent");
    const auto installed = SetUnhandledExceptionFilter(initialFilter);
    check(installed && installed != &Previous && !GetModuleHandleW(L"Game.dll"), "20261006 S1 fixture obtains the real installed filter without game/CPU exceptions");
    if (installed) for (LONG result : {static_cast<LONG>(EXCEPTION_CONTINUE_EXECUTION), static_cast<LONG>(EXCEPTION_CONTINUE_SEARCH), static_cast<LONG>(EXCEPTION_EXECUTE_HANDLER)}) {
        previousResult = result;
        check(installed(&ep) == result, "20261006 S1 chained filter preserves the previous disposition");
    }
    check(previousCalls == 3 && context.Eax == 0x12345678 && suppressedDialogs == 4, "20261006 S1 report preserves exception pointers/context and calls the preceding filter once");

    // Verify Crash-*.log persistence & zh-TW native stack/register dump
    size_t logCount = 0;
    std::string sampleLog;
    for (const auto& entry : fs::directory_iterator(crashLogDir)) {
        if (entry.is_regular_file() && entry.path().extension() == L".log") {
            ++logCount;
            if (sampleLog.empty()) {
                std::ifstream in(entry.path(), std::ios::binary);
                sampleLog.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
            }
        }
    }
    check(logCount == 4 &&
          lastDialogTitle == L"崩潰追蹤診斷" &&
          sampleLog.find(u8"[原生例外資訊]") != std::string::npos &&
          sampleLog.find("0xC0000005") != std::string::npos &&
          sampleLog.find("0xDEADBEEF") != std::string::npos &&
          sampleLog.find("CAFEBABE") != std::string::npos &&
          sampleLog.find(u8"[原生呼叫堆疊]") != std::string::npos &&
          sampleLog.find("#0 ") != std::string::npos &&
          sampleLog.find("#1 ") != std::string::npos &&
          sampleLog.find("#2 ") != std::string::npos,
        "Round 22 JassDebug persists Crash-*.log with zh-TW sections, registers, access-violation target, and EBP stack walk");

    JassDebug::SetCrashLogDirectoryForTests(nullptr);
    std::error_code ec;
    fs::remove_all(crashLogDir, ec);
    return failures ? 1 : 0;
}
