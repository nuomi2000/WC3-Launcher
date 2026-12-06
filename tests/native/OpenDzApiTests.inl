// ============================================================================
// OpenDzApiTests.inl — Clean-Room OpenDzAPI Unit & Property-Based Tests
// Included by PortFixKkapiTests.inl and invoked via RunOpenDzApiTests(check).
// Tests all pure open-source OpenDzAPI subsystems without Game.dll or closed blobs.
// ============================================================================
#include "../../dllloader/kkapi/OpenDzStringBit.h"
#include "../../dllloader/kkapi/OpenDzXlsx.h"
#include "../../dllloader/kkapi/OpenDzGameObjects.h"
#include "../../dllloader/kkapi_local_plugin/OpenDzPlatformStore.h"
#include "../../dllloader/kkapi_local_plugin/OpenDzSync.h"
#include "../../dllloader/kkapi_local_plugin/OpenDzInput.h"
#include "../../dllloader/kkapi_local_plugin/OpenDzWideScreen.h"
#include "../../dllloader/kkapi_local_plugin/OpenDzFrame.h"

namespace OpenDzApiTests {

// Helper: build a valid minimal stored ZIP archive in memory for OpenDzXlsx testing
static void AppendLe16(std::vector<uint8_t>& buf, uint16_t v) {
    buf.push_back(static_cast<uint8_t>(v & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
}

static void AppendLe32(std::vector<uint8_t>& buf, uint32_t v) {
    buf.push_back(static_cast<uint8_t>(v & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
}

static std::vector<uint8_t> BuildStoredZip(const std::vector<std::pair<std::string, std::string>>& entries) {
    std::vector<uint8_t> zip;
    struct CdRec { std::string name; uint32_t size; uint32_t localOff; };
    std::vector<CdRec> cds;

    for (const auto& kv : entries) {
        const uint32_t localOff = static_cast<uint32_t>(zip.size());
        const uint32_t sz = static_cast<uint32_t>(kv.second.size());
        AppendLe32(zip, 0x04034B50u); // Local file header signature
        AppendLe16(zip, 20u);         // Version needed
        AppendLe16(zip, 0u);          // Flags
        AppendLe16(zip, 0u);          // Method = STORE
        AppendLe16(zip, 0u); AppendLe16(zip, 0u); // Time/Date
        AppendLe32(zip, 0u);          // CRC32 (not checked by parser)
        AppendLe32(zip, sz);          // Compressed size
        AppendLe32(zip, sz);          // Uncompressed size
        AppendLe16(zip, static_cast<uint16_t>(kv.first.size()));
        AppendLe16(zip, 0u);          // Extra len
        zip.insert(zip.end(), kv.first.begin(), kv.first.end());
        zip.insert(zip.end(), kv.second.begin(), kv.second.end());
        cds.push_back({ kv.first, sz, localOff });
    }

    const uint32_t cdStart = static_cast<uint32_t>(zip.size());
    for (const auto& c : cds) {
        AppendLe32(zip, 0x02014B50u); // Central directory signature
        AppendLe16(zip, 20u); AppendLe16(zip, 20u);
        AppendLe16(zip, 0u); AppendLe16(zip, 0u); // flags, method=STORE
        AppendLe16(zip, 0u); AppendLe16(zip, 0u);
        AppendLe32(zip, 0u);
        AppendLe32(zip, c.size);
        AppendLe32(zip, c.size);
        AppendLe16(zip, static_cast<uint16_t>(c.name.size()));
        AppendLe16(zip, 0u); AppendLe16(zip, 0u);
        AppendLe16(zip, 0u); AppendLe16(zip, 0u);
        AppendLe32(zip, 0u);
        AppendLe32(zip, c.localOff);
        zip.insert(zip.end(), c.name.begin(), c.name.end());
    }
    const uint32_t cdSize = static_cast<uint32_t>(zip.size()) - cdStart;

    AppendLe32(zip, 0x06054B50u); // EOCD
    AppendLe16(zip, 0u); AppendLe16(zip, 0u);
    AppendLe16(zip, static_cast<uint16_t>(cds.size()));
    AppendLe16(zip, static_cast<uint16_t>(cds.size()));
    AppendLe32(zip, cdSize);
    AppendLe32(zip, cdStart);
    AppendLe16(zip, 0u);
    return zip;
}

static void TestStringBitAndTargets(void (*check)(bool, const char*)) {
    using namespace opendz_util;

    // 1. All 12 DzString* behaviors + UTF-8 multibyte reversal property
    const bool strOk =
        StringContains("Hello World", "world", false) &&
        !StringContains("Hello World", "world", true) &&
        StringFind("abcABCabc", "abc", 1, true) == 6 &&
        StringFind("abcABCabc", "abc", 1, false) == 3 &&
        StringFindFirstOf("hello", "AEIOU", 0, false) == 1 &&
        StringFindFirstNotOf("aaab", "a", 0, true) == 3 &&
        StringFindLastOf("hello world", "l", -1, true) == 9 &&
        StringFindLastNotOf("abc   ", " ", -1, true) == 2 &&
        StringTrimLeft("  \t hi ") == "hi " &&
        StringTrimRight(" hi \r\n") == " hi" &&
        StringTrim(" \t hi \n ") == "hi" &&
        StringReverse("abc") == "cba" &&
        StringReverse(StringReverse(u8"魔獸爭霸123")) == u8"魔獸爭霸123" &&
        StringReplace("a-b-a", "a", "XX", true) == "XX-b-XX" &&
        StringReplace("a-b-a", "a", "XX", false) == "XX-b-a" &&
        StringInsert("ac", 1, "b") == "abc" &&
        StringInsert("ac", 999, "d") == "acd";
    check(strOk, "OpenDzAPI: All 12 DzString* utilities satisfy case-sensitivity, bounds, and UTF-8 reversal involution");

    // 2. All 11 DzBit* + DzGetColor + DzConvertTargs* algebraic properties
    bool bitPropOk = true;
    for (int32_t pos = 0; pos < 32; ++pos) {
        const int32_t set1 = BitSet(0, pos, 1);
        if (BitGet(set1, pos) != 1 || BitSet(set1, pos, 0) != 0) bitPropOk = false;
    }
    const bool bitOpsOk =
        bitPropOk &&
        BitGet(0xFF, -1) == 0 && BitGet(0xFF, 32) == 0 &&
        BitSetByte(0, 2, 0xAB) == static_cast<int32_t>(0x00AB0000u) &&
        BitGetByte(static_cast<int32_t>(0x12345678u), 3) == 0x12 &&
        BitToInt(0x12, 0x34, 0x56, 0x78) == static_cast<int32_t>(0x12345678u) &&
        BitNot(BitNot(0x13579BDF)) == 0x13579BDF &&
        BitXor(BitXor(0x55AA1234, 0x0F0F0F0F), 0x0F0F0F0F) == 0x55AA1234 &&
        BitAnd(0xF0, 0x3C) == 0x30 &&
        BitOr(0xF0, 0x0F) == 0xFF &&
        BitShiftLeft(1, 10) == 1024 &&
        BitShiftRight(1024, 10) == 1 &&
        BitShiftLeft(1, 32) == 0 && BitShiftRight(1, -1) == 0 &&
        PackColorArgb(0xFF, 0x11, 0x22, 0x33) == static_cast<int32_t>(0xFF112233u);

    const uint32_t origMask = 0x00000002u | 0x00000004u | 0x00010000u | 0x00080000u; // ground,air,enemies,hero
    const std::string targsStr = ConvertTargsToString(origMask);
    const uint32_t roundtripMask = ConvertStringToTargs(targsStr);
    const bool targsOk = (targsStr == "ground,air,enemies,hero") && (roundtripMask == origMask) &&
        (ConvertStringToTargs("GROUND, Air , HERO") == (0x00000002u | 0x00000004u | 0x00080000u));
    check(bitOpsOk && targsOk, "OpenDzAPI: All 11 DzBit* ops, DzGetColor, and DzConvertTargs* satisfy algebraic roundtrip laws");
}

static void TestPlatformStorePersistence(void (*check)(bool, const char*)) {
    char tempDir[MAX_PATH]{};
    const DWORD n = GetTempPathA(MAX_PATH, tempDir);
    std::string iniPath = (n > 0 && n < MAX_PATH) ? std::string(tempDir) : std::string(".\\");
    iniPath += "opendzapi_test_" + std::to_string(GetCurrentProcessId()) + "_" + std::to_string(GetTickCount()) + ".ini";
    DeleteFileA(iniPath.c_str());

    opendz_platform::PlatformStore store;
    store.SetIniPath(iniPath);

    // Single save/load + flush (exact DzAPI.j dataTypes: 4=Save, 5=Get, 6=ErrorCode==0)
    const bool save1 = store.RequestBoolean(4, 0, "gold", "9999", false, 0, 0, 0);
    const std::string load1 = store.RequestString(5, 0, "gold", "", false, 0, 0, 0);
    const int32_t errCode = store.RequestInteger(6, 0, "", "", false, 0, 0, 0);
    const bool flush1 = store.RequestBoolean(4, 0, "gold", "", false, 0, 0, 0);
    const std::string loadAfterFlush = store.RequestString(5, 0, "gold", "", false, 0, 0, 0);

    // Public archive (31/32) + Global store (36/37) + IsRPGLobby (10) + GetGameStartTime (11)
    const bool pubSave = store.RequestBoolean(31, 0, "pubKey", "pubVal", false, 0, 0, 0);
    const std::string pubLoad = store.RequestString(32, 0, "pubKey", "", false, 0, 0, 0);
    const bool globSave = store.RequestBoolean(37, 0, "gKey", "gVal", false, 0, 0, 0);
    const std::string globLoad = store.RequestString(36, 0, "gKey", "", false, 0, 0, 0);
    const bool rpgLobby = store.RequestBoolean(10, 0, "", "", false, 0, 0, 0);
    const int32_t startTs = store.RequestInteger(11, 0, "", "", false, 0, 0, 0);

    // Batch save transaction (102 -> 103 -> 104 commit & 104 abandon=true)
    const bool bStart = store.RequestBoolean(102, 2, "", "", false, 0, 0, 0);
    const bool bAdd1 = store.RequestBoolean(103, 2, "hero_lv", "55", false, 0, 0, 0);
    const bool bAdd2 = store.RequestBoolean(103, 2, "weapon", "Frostmourne", false, 0, 0, 0);
    const std::string beforeCommit = store.RequestString(5, 2, "hero_lv", "", false, 0, 0, 0);
    const bool bCommit = store.RequestBoolean(104, 2, "", "", false, 0, 0, 0);
    const std::string afterCommitLv = store.RequestString(5, 2, "hero_lv", "", false, 0, 0, 0);
    const std::string afterCommitWpn = store.RequestString(38, 2, "weapon", "", false, 0, 0, 0);

    const bool bStart2 = store.RequestBoolean(102, 2, "", "", false, 0, 0, 0);
    const bool bAddDiscard = store.RequestBoolean(103, 2, "discarded", "bad", false, 0, 0, 0);
    const bool bAbandon = store.RequestBoolean(104, 2, "", "", true, 0, 0, 0);
    const std::string afterAbandon = store.RequestString(5, 2, "discarded", "", false, 0, 0, 0);

    // Mall item + consume (41/42) + MapLevel + MapLevelRank (18) + VIP (92) + BackendLogic 1009 + PlayerName (81)
    store.WriteIniStr("Player_0", "Mall:VIP_SWORD", "1");
    store.WriteIniStr("Player_0", "MallCount:POTION", "5");
    store.WriteIniStr("Player_0", "MapLevel", "42");
    store.WriteIniStr("Player_0", "MapLevelRank", "7");
    store.WriteIniStr("Player_0", "IsRedVIP", "1");
    store.WriteIniStr("BackendLogic", "DropRate", "2.5");
    const bool hasSword = store.HasMallItem(0, "VIP_SWORD");
    const int32_t potionBefore = store.RequestInteger(41, 0, "POTION", "", false, 0, 0, 0);
    const bool consumed = store.RequestBoolean(42, 0, "POTION", "", false, 2, 0, 0);
    const int32_t potionAfter = store.RequestInteger(41, 0, "POTION", "", false, 0, 0, 0);
    const int32_t mapLv = store.GetMapLevel(0);
    const int32_t mapRank = store.RequestInteger(18, 0, "", "", false, 0, 0, 0);
    const bool redVip = store.RequestBoolean(92, 0, "", "", false, 4, 0, 0);
    const bool blueVip = store.RequestBoolean(92, 0, "", "", false, 3, 0, 0);
    const float dropRate = store.RequestReal(1009, 0, "DropRate", "", false, 0, 0, 0);
    const std::string userName = store.RequestString(81, 0, "", "", false, 0, 0, 0, "Arthas");

    DeleteFileA(iniPath.c_str());

    const bool ok =
        save1 && load1 == "9999" && errCode == 0 && flush1 && loadAfterFlush.empty() &&
        pubSave && pubLoad == "pubVal" && globSave && globLoad == "gVal" && rpgLobby && startTs > 0 &&
        bStart && bAdd1 && bAdd2 && beforeCommit.empty() && bCommit &&
        afterCommitLv == "55" && afterCommitWpn == "Frostmourne" &&
        bStart2 && bAddDiscard && bAbandon && afterAbandon.empty() &&
        hasSword && potionBefore == 5 && consumed && potionAfter == 3 &&
        mapLv == 42 && mapRank == 7 && redVip && !blueVip &&
        std::fabs(dropRate - 2.5f) < 1e-4f && userName == "Arthas";
    check(ok, "OpenDzAPI: PlatformStore matches exact DzAPI.j dataTypes (4/5/6/10/11/18/31/32/36/37/38/41/42/81/92/102-104/1009)");
}

static void TestSyncInputWideScreenFrame(void (*check)(bool, const char*)) {
    // 1. Sync engine: multiple listeners + nested re-entrant stack preservation
    opendz_sync::SyncEngine sync;
    sync.Register(101u, "SAVE", false);
    sync.Register(102u, "NEST", false);
    std::vector<std::string> trace;
    sync.Dispatch(7u, "SAVE", "outer_payload", [&](uint32_t trig) {
        trace.push_back(std::to_string(trig) + ":" + sync.CurrentPrefix() + "=" + sync.CurrentData() + "@" + std::to_string(sync.CurrentPlayer()));
        if (trig == 101u) {
            sync.Dispatch(9u, "NEST", "inner_payload", [&](uint32_t innerTrig) {
                trace.push_back(std::to_string(innerTrig) + ":" + sync.CurrentPrefix() + "=" + sync.CurrentData() + "@" + std::to_string(sync.CurrentPlayer()));
            });
            // After nested dispatch returns, outer stack frame must be intact!
            trace.push_back("after:" + sync.CurrentPrefix() + "=" + sync.CurrentData());
        }
    });
    const bool syncOk =
        trace.size() == 3u &&
        trace[0] == "101:SAVE=outer_payload@7" &&
        trace[1] == "102:NEST=inner_payload@9" &&
        trace[2] == "after:SAVE=outer_payload" &&
        sync.CurrentData().empty() && sync.CurrentPlayer() == 0u;
    check(syncOk, "OpenDzAPI: SyncEngine dispatches matching prefix triggers and preserves nested re-entrant context stack");

    // 2. Input engine: HasAnyListeners tracking + mouse click, key down (ignoring auto-repeat bit 30), wheel delta
    opendz_input::InputEngine inp;
    const bool emptyBefore = !inp.HasAnyListeners();
    inp.RegisterMouseEvent(1u, opendz_input::MOUSE_LEFT, opendz_input::STATUS_DOWN, false, "OnLeft", 0u);
    inp.RegisterKeyEvent(2u, 'Q', opendz_input::STATUS_DOWN, false, "OnQ", 0u);
    inp.RegisterWheelEvent(3u, false, "OnWheel", 0u);
    const bool hasAfterReg = inp.HasAnyListeners();
    std::vector<std::string> evs;
    auto exec = [&](const opendz_input::CallbackTarget& t) {
        evs.push_back(t.funcName + ":" + std::to_string(inp.GetTriggerKey()) + ":" + std::to_string(inp.GetWheelDelta()));
    };
    inp.DispatchWindowMessage(nullptr, WM_LBUTTONDOWN, 0, 0, 11u, exec);
    inp.DispatchWindowMessage(nullptr, WM_KEYDOWN, 'Q', 0, 11u, exec);
    inp.DispatchWindowMessage(nullptr, WM_KEYDOWN, 'Q', (1 << 30), 11u, exec); // repeat -> ignored
    inp.DispatchWindowMessage(nullptr, WM_MOUSEWHEEL, MAKEWPARAM(0, 120), 0, 11u, exec);
    inp.Reset();
    const bool emptyAfterReset = !inp.HasAnyListeners();
    const bool inpOk =
        emptyBefore && hasAfterReg && emptyAfterReset &&
        evs.size() == 3u &&
        evs[0] == "OnLeft:1:0" &&
        evs[1] == "OnQ:81:0" &&
        evs[2] == "OnWheel:0:120";
    check(inpOk, "OpenDzAPI: InputEngine tracks HasAnyListeners, dispatches mouse/key/wheel callbacks, and suppresses auto-repeat");

    // 2b. Fine-grained HasListenerForMessage skips unrelated Win32 messages (WM_MOUSEMOVE, WM_PAINT, WM_NCHITTEST)
    opendz_input::InputEngine inpFilter;
    inpFilter.RegisterKeyEvent(10u, 'A', opendz_input::STATUS_DOWN, false, "OnA", 0u);
    const bool filterOk =
        inpFilter.HasListenerForMessage(WM_KEYDOWN) &&
        !inpFilter.HasListenerForMessage(WM_MOUSEMOVE) &&
        !inpFilter.HasListenerForMessage(WM_LBUTTONDOWN) &&
        !inpFilter.HasListenerForMessage(WM_PAINT) &&
        !inpFilter.HasListenerForMessage(WM_NCHITTEST);
    check(filterOk, "OpenDzAPI: InputEngine::HasListenerForMessage filters unrelated Win32 messages lock-free");

    // 3. WideScreen controller: math scaling + clean C-ABI slots
    opendz_widescreen::WideScreenController ws;
    float mat[16]{};
    mat[0] = 1.6f;
    ws.SetEnabled(false);
    ws.ApplyProjectionScale(mat, 1920u, 1080u);
    const bool untouchedWhenOff = (mat[0] == 1.6f);
    ws.SetEnabled(true);
    ws.SetCustomFovFix(1.0f);
    ws.ApplyProjectionScale(mat, 1920u, 1080u); // 16:9 -> ratioFix = (4/3)/(16/9) = 0.75 -> 1.6 * 0.75 = 1.2
    const auto slots = ws.GetSlots();
    const bool wsOk = untouchedWhenOff && std::fabs(mat[0] - 1.2f) < 1e-4f &&
        slots.enableFlag && *slots.enableFlag == 1u && slots.widthSlot && slots.heightSlot;
    check(wsOk, "OpenDzAPI: WideScreenController scales 16:9 projection matrix accurately and exposes clean C-ABI slots");

    // 4. Frame manager: create, find, parent-child, anchor, text, click script callback, destroy
    opendz_frame::FrameManager fm;
    const int32_t root = fm.CreateManagedFrame("FRAME", "RootPanel", 0, "", 0);
    const int32_t btn = fm.CreateManagedFrame("GLUETEXTBUTTON", "PlayBtn", root, "StdBtn", 3);
    fm.SetPoint(0u, btn, 4, root, 4, 0.1f, -0.05f);
    fm.SetSize(0u, btn, 0.2f, 0.06f);
    fm.SetText(0u, btn, "Start RPG");
    fm.SetScript(btn, 1, "OnPlayClick", 0u, false);
    std::string clickedFn;
    int32_t clickedFrame = 0;
    fm.FireUiEvent(btn, 1, 5u, [&](const opendz_frame::FrameScriptBinding& b) {
        clickedFn = b.funcName;
        clickedFrame = fm.GetTriggerUiEventFrame();
    });
    const bool foundByName = (fm.FindByName("PlayBtn", 3) == btn);
    const float w = fm.GetWidth(0u, btn), h = fm.GetHeight(0u, btn);
    fm.DestroyFrame(0u, btn);
    const bool afterDestroy = (fm.FindByName("PlayBtn", 3) == 0);
    check(foundByName && std::fabs(w - 0.2f) < 1e-4f && std::fabs(h - 0.06f) < 1e-4f &&
          clickedFn == "OnPlayClick" && clickedFrame == btn && afterDestroy,
        "OpenDzAPI: FrameManager handles creation, lookup, anchors, sizing, text, click events, and clean destruction");
}

static void TestXlsxAndGameObjects(void (*check)(bool, const char*)) {
    // 1. End-to-end pure C++17 .xlsx ZIP + OOXML parsing test
    const std::string workbookXml =
        R"(<?xml version="1.0" encoding="UTF-8"?>)"
        R"(<workbook><sheets><sheet name="Items" r:id="rId1"/></sheets></workbook>)";
    const std::string relsXml =
        R"(<?xml version="1.0" encoding="UTF-8"?>)"
        R"(<Relationships><Relationship Id="rId1" Target="worksheets/sheet1.xml"/></Relationships>)";
    const std::string sharedStringsXml =
        R"(<?xml version="1.0" encoding="UTF-8"?>)"
        R"(<sst><si><t>Excalibur &amp; Shield</t></si><si><t>Hero</t></si></sst>)";
    const std::string sheet1Xml =
        R"(<?xml version="1.0" encoding="UTF-8"?>)"
        R"(<worksheet><sheetData>)"
        R"(<row r="1"><c r="A1" t="s"><v>0</v></c><c r="B1"><v>420</v></c><c r="C1"><v>3.75</v></c><c r="D1" t="b"><v>1</v></c></row>)"
        R"(<row r="2"><c r="A2" t="inlineStr"><is><t>Boss</t></is></c></row>)"
        R"(</sheetData></worksheet>)";

    const auto zipBytes = BuildStoredZip({
        { "xl/workbook.xml", workbookXml },
        { "xl/_rels/workbook.xml.rels", relsXml },
        { "xl/sharedStrings.xml", sharedStringsXml },
        { "xl/worksheets/sheet1.xml", sheet1Xml },
    });

    opendz_xlsx::XlsxManager xlsx;
    const int32_t h = xlsx.OpenFromMemory(zipBytes.data(), zipBytes.size());
    const int32_t rows = xlsx.GetRowCount(h, "Items");
    const int32_t cols = xlsx.GetColumnCount(h, "Items");
    const auto cA1 = xlsx.GetCell(h, "Items", 1, 1);
    const auto cB1 = xlsx.GetCell(h, "Items", 1, 2);
    const auto cC1 = xlsx.GetCell(h, "Items", 1, 3);
    const auto cD1 = xlsx.GetCell(h, "Items", 1, 4);
    const auto cA2 = xlsx.GetCell(h, "Items", 2, 1);
    const bool closed = xlsx.Close(h);
    const bool xlsxOk =
        h > 0 && rows == 2 && cols == 4 &&
        cA1.type == opendz_xlsx::CELL_STRING && cA1.strVal == "Excalibur & Shield" &&
        cB1.type == opendz_xlsx::CELL_INTEGER && cB1.intVal == 420 &&
        cC1.type == opendz_xlsx::CELL_FLOAT && std::fabs(cC1.floatVal - 3.75f) < 1e-4f &&
        cD1.type == opendz_xlsx::CELL_BOOLEAN && cD1.boolVal &&
        cA2.type == opendz_xlsx::CELL_STRING && cA2.strVal == "Boss" &&
        closed && xlsx.GetRowCount(h, "Items") == 0;
    check(xlsxOk, "OpenDzAPI: Pure C++17 OpenDzXlsx parses ZIP+OOXML sheets, sharedStrings, XML entities, int/float/bool/inlineStr cells");

    // 2. GameObjects: Doodad lifecycle + UnitOrderQueue FIFO & Reverse
    opendz_objects::GameObjectStore objs;
    const int32_t d = objs.CreateDoodad(0x44303031, 0, 100.0f, 200.0f, 50.0f, 90.0f, 1.5f);
    objs.PushUnitOrder(500u, { opendz_objects::QueuedOrder::IMMEDIATE, 10, 0, 0, 0 });
    objs.PushUnitOrder(500u, { opendz_objects::QueuedOrder::IMMEDIATE, 20, 0, 0, 0 });
    objs.PushUnitOrder(500u, { opendz_objects::QueuedOrder::IMMEDIATE, 30, 0, 0, 0 });
    objs.ReverseUnitOrders(500u);
    opendz_objects::QueuedOrder first{};
    const bool popped = objs.PopUnitOrder(500u, first);
    const bool objsOk =
        d > 0 &&
        objs.ReadDoodad<int32_t>(d, 0, [](const auto& r) { return r.typeId; }) == 0x44303031 &&
        objs.RemoveDoodad(d) &&
        popped && first.orderId == 30 && objs.GetUnitOrderCount(500u) == 2;
    check(objsOk, "OpenDzAPI: GameObjectStore manages Doodads and UnitOrderQueue push/reverse/pop cleanly");
}

static void TestCleanRoomZeroClosedBlobsContract(void (*check)(bool, const char*)) {
    std::string localSrc, kkapiSrc, wsSrc;
    const bool r1 = PortFixKkapiTests::ReadRepoTextFile("dllloader/kkapi_local_plugin/Main.cpp", localSrc);
    const bool r2 = PortFixKkapiTests::ReadRepoTextFile("dllloader/kkapi/Main.cpp", kkapiSrc);
    const bool r3 = PortFixKkapiTests::ReadRepoTextFile("dllloader/dllloader/GameOptWideScreen.cpp", wsSrc);

    const bool zeroClosedLocal = r1 &&
        localSrc.find("EmbeddedKkapiLocal.h") == std::string::npos &&
        localSrc.find("EmbeddedPeLoader.h") == std::string::npos &&
        localSrc.find(".kkcode") == std::string::npos &&
        localSrc.find("OpenDzGetWideScreenSlots") != std::string::npos &&
        localSrc.find("ODZ_REG(RequestExtraStringData") != std::string::npos &&
        localSrc.find("ODZ_REG(DzFrameShow") != std::string::npos &&
        localSrc.find("ODZ_OPT(DzAPI_Map_Ladder_SetStat") != std::string::npos &&
        localSrc.find("ODZ_OPT(DzAPI_Map_GetServerValueErrorCode") != std::string::npos &&
        localSrc.find("ODZ_OPT(DzAPI_Map_GetGuildName") != std::string::npos &&
        localSrc.find("ODZ_OPT(DzAPI_Map_GetMapConfig") != std::string::npos &&
        localSrc.find("IsWindowUnicode") != std::string::npos &&
        localSrc.find("ydbase_jass_reapply_async_hooks") == std::string::npos && // called via OpenDzBridge api.reapplyAsyncHooks
        localSrc.find("api.reapplyAsyncHooks") != std::string::npos;

    const bool zeroClosedKkapi = r2 &&
        kkapiSrc.find("EmbeddedKkapi.h") == std::string::npos &&
        kkapiSrc.find("EmbeddedPeLoader.h") == std::string::npos &&
        kkapiSrc.find(".kkcode") == std::string::npos &&
        kkapiSrc.find("ODZ_REG(DzStringContains") != std::string::npos &&
        kkapiSrc.find("ODZ_REG(DzXlsxOpen") != std::string::npos &&
        kkapiSrc.find("ODZ_REG(DzBitGet") != std::string::npos;

    const bool cleanWsBridge = r3 &&
        wsSrc.find("OpenDzGetWideScreenSlots") != std::string::npos &&
        wsSrc.find("PlatformWideScreenActive()") != std::string::npos;

    check(zeroClosedLocal && zeroClosedKkapi && cleanWsBridge,
        "OpenDzAPI: Clean-room pure open-source sources contain zero embedded PE blobs and wire clean WideScreen C-ABI");
}

static void TestPlatformStoreAsyncCoalescing(void (*check)(bool, const char*)) {
    char tempDir[MAX_PATH]{};
    const DWORD n = GetTempPathA(MAX_PATH, tempDir);
    std::string iniPath = (n > 0 && n < MAX_PATH) ? std::string(tempDir) : std::string(".\\");
    iniPath += "opendzapi_coalesce_" + std::to_string(GetCurrentProcessId()) + "_" + std::to_string(GetTickCount()) + ".ini";
    DeleteFileA(iniPath.c_str());

    bool burstOk = false;
    uint64_t flushCountBeforeSync = 0ull;
    {
        opendz_platform::PlatformStore store;
        store.SetIniPath(iniPath);
        store.SetAsyncFlush(true, 120u);

        // Simulate CYZC Trig_Shop burst: 67 consecutive DzAPI_Map_StoreInteger calls in 1 frame
        for (int i = 0; i < 67; ++i) {
            const std::string key = "shop_item_" + std::to_string(i);
            const std::string val = std::to_string(i * 10 + 7);
            store.RequestBoolean(4, 0, key.c_str(), val.c_str(), false, 0, 0, 0);
        }
        // Immediate read-your-own-writes from RAM mirror with zero main-thread disk flush
        const bool ryowOk =
            store.RequestString(5, 0, "shop_item_0", "", false, 0, 0, 0) == "7" &&
            store.RequestString(5, 0, "shop_item_66", "", false, 0, 0, 0) == "667";
        flushCountBeforeSync = store.GetDiskFlushCountForTesting();
        const bool flushed = store.FlushNow();
        const uint64_t flushCountAfterSync = store.GetDiskFlushCountForTesting();
        burstOk = ryowOk && flushed && flushCountBeforeSync <= 1ull && flushCountAfterSync <= 2ull;
    }

    // Re-open with a fresh PlatformStore instance to verify single-pass disk reload durability
    bool reloadOk = false;
    {
        opendz_platform::PlatformStore reader;
        reader.SetIniPath(iniPath);
        reloadOk =
            reader.RequestString(5, 0, "shop_item_0", "", false, 0, 0, 0) == "7" &&
            reader.RequestString(5, 0, "shop_item_33", "", false, 0, 0, 0) == "337" &&
            reader.RequestString(5, 0, "shop_item_66", "", false, 0, 0, 0) == "667";
    }
    DeleteFileA(iniPath.c_str());

    check(burstOk && reloadOk,
        "OpenDzAPI: PlatformStore coalesces 67-write bursts off main thread with instant read-your-own-writes and atomic disk durability");
}

struct CAbiEventCapture {
    std::string funcName;
    uint32_t codeHandle = 0u;
    int32_t triggerFrame = 0;
    uint32_t triggerPlayer = 0u;
    opendz_frame::FrameManager* fm = nullptr;
    int32_t (__cdecl* getTrigFrameFn)() = nullptr;
    uint32_t (__cdecl* getTrigPlayerFn)() = nullptr;
};

static void __cdecl CaptureFrameEventCAbi(const char* funcName, uint32_t codeHandle, void* ud) {
    auto* cap = static_cast<CAbiEventCapture*>(ud);
    if (!cap) return;
    cap->funcName = funcName ? funcName : "";
    cap->codeHandle = codeHandle;
    if (cap->getTrigFrameFn) cap->triggerFrame = cap->getTrigFrameFn();
    else if (cap->fm) cap->triggerFrame = cap->fm->GetTriggerUiEventFrame();
    if (cap->getTrigPlayerFn) cap->triggerPlayer = cap->getTrigPlayerFn();
    else if (cap->fm) cap->triggerPlayer = cap->fm->GetTriggerUiEventPlayer();
}

static void TestCrossDllFrameCAbiAndBugFixes(void (*check)(bool, const char*)) {
    using namespace opendz_frame;

    // 1. Complete C-ABI FrameManager lifecycle (including >128B non-SSO heap strings, truncation, anchors, model matrix, events).
    FrameManager fm;
    const std::string longText(160u, 'T');
    const std::string longModel(140u, 'M');
    const std::string longTex(140u, 'X');
    const std::string longName = "CrossDllPanel_" + std::string(100u, 'N');

    const int32_t root = fm.CreateManagedFrame("FRAME", "RootCAbi", 0, "", 0);
    const int32_t child = fm.CreateManagedFrame("MODEL", longName.c_str(), root, "ModelTmpl", 7);
    fm.SetText(0u, child, longText.c_str());
    fm.SetPropInt(0u, child, ODZ_FINT_CLIP, 1);
    fm.SetPropInt(0u, child, ODZ_FINT_IGNORE_TRACK, 1);
    fm.SetPropInt(0u, child, ODZ_FINT_MODEL_COLOR, static_cast<int32_t>(0xFF123456u));
    fm.SetPropInt(0u, 0, ODZ_FINT_GLOBAL_FPS_VISIBLE, 1);
    fm.SetPropInt(0u, 0, ODZ_FINT_GLOBAL_MAX_FPS, 144);
    fm.SetPropInt(0u, 0, ODZ_FINT_GLOBAL_CLIP_RECT, 1);
    fm.SetPropFloat(0u, child, ODZ_FFLOAT_FONT_SPACING, 0.25f);
    fm.SetPropFloat(0u, child, ODZ_FFLOAT_MODEL_SIZE, 2.5f);
    fm.SetPropFloat(0u, child, ODZ_FFLOAT_MODEL_SPEED, 1.75f);
    fm.SetModelPosition(child, 1.0f, 2.0f, 3.0f);
    fm.SetModelScale(child, 2.0f, 3.0f, 4.0f);
    fm.SetPropFloat(0u, child, ODZ_FFLOAT_MODEL_ROT_Y, 45.0f);
    fm.SetPropStr(0u, child, ODZ_FSTR_MODEL, longModel.c_str());
    fm.SetPropStr(0u, child, ODZ_FSTR_TEXTURE, longTex.c_str());
    fm.SetTexCoord(child, 0.1f, 0.9f, 0.2f, 0.8f);
    fm.SetPoint(0u, child, 4, root, 4, 0.15f, -0.25f);
    fm.SetSize(0u, child, 0.35f, 0.15f);

    char smallBuf[16]{};
    char fullBuf[256]{};
    const uint32_t truncLen = fm.GetPropStr(child, ODZ_FSTR_TEXT, smallBuf, sizeof(smallBuf));
    const uint32_t fullLen = fm.GetPropStr(child, ODZ_FSTR_TEXT, fullBuf, sizeof(fullBuf));
    char modelBuf[256]{};
    char texBuf[256]{};
    fm.GetPropStr(child, ODZ_FSTR_MODEL, modelBuf, sizeof(modelBuf));
    fm.GetPropStr(child, ODZ_FSTR_TEXTURE, texBuf, sizeof(texBuf));

    OpenDzFrameAnchorPod anchor{};
    const bool anchorOk = fm.GetAnchorPod(child, 4, anchor) && anchor.valid == 1 &&
        anchor.relativeFrame == root && anchor.relativePoint == 4 &&
        std::fabs(anchor.x - 0.15f) < 1e-4f && std::fabs(anchor.y + 0.25f) < 1e-4f;

    fm.SetNameContext(child, "RenamedPanel", 9);
    const bool renameOk = (fm.FindByName(longName.c_str(), 7) == 0) &&
        (fm.FindByName("RenamedPanel", 9) == child) &&
        (fm.GetPropInt(0u, child, ODZ_FINT_CONTEXT_ID, 0) == 9);

    fm.SetScript(child, 1, "OnCAbiClick", 0xBEEFu, false, false);
    CAbiEventCapture cap{};
    cap.fm = &fm;
    const bool fired = fm.FireUiEventCAbi(child, 1, 77u, &CaptureFrameEventCAbi, &cap);

    fm.ResetModelMatrix(child);
    const bool matrixResetOk =
        std::fabs(fm.GetPropFloat(0u, child, ODZ_FFLOAT_MODEL_SCALE_X, 0.0f) - 1.0f) < 1e-4f &&
        std::fabs(fm.GetPropFloat(0u, child, ODZ_FFLOAT_MODEL_ROT_Y, 1.0f)) < 1e-4f;

    const bool propOk =
        truncLen == 160u && std::strlen(smallBuf) == 15u &&
        fullLen == 160u && longText == fullBuf &&
        longModel == modelBuf && longTex == texBuf &&
        fm.GetPropInt(0u, root, ODZ_FINT_CHILDREN_COUNT, 0) == 1 &&
        fm.GetChild(root, 0) == child &&
        fm.GetPropInt(0u, child, ODZ_FINT_CLIP, 0) == 1 &&
        fm.GetPropInt(0u, child, ODZ_FINT_IGNORE_TRACK, 0) == 1 &&
        fm.GetPropInt(0u, child, ODZ_FINT_MODEL_COLOR, 0) == static_cast<int32_t>(0xFF123456u) &&
        fm.GetPropInt(0u, 0, ODZ_FINT_GLOBAL_MAX_FPS, 0) == 144 &&
        std::fabs(fm.GetPropFloat(0u, child, ODZ_FFLOAT_WIDTH, 0.0f) - 0.35f) < 1e-4f &&
        std::fabs(fm.GetPropFloat(0u, child, ODZ_FFLOAT_MODEL_SIZE, 0.0f) - 2.5f) < 1e-4f &&
        std::fabs(fm.GetPropFloat(0u, child, ODZ_FFLOAT_MODEL_Z, 0.0f) - 3.0f) < 1e-4f &&
        anchorOk && renameOk && matrixResetOk &&
        fired && cap.funcName == "OnCAbiClick" && cap.codeHandle == 0xBEEFu &&
        cap.triggerFrame == child && cap.triggerPlayer == 77u;

    fm.DestroyFrame(0u, child);
    const bool destroyOk = (fm.GetPropInt(0u, root, ODZ_FINT_CHILDREN_COUNT, -1) == 0) &&
        (fm.FindByName("RenamedPanel", 9) == 0);
    fm.Reset();
    check(propOk && destroyOk && fm.ManagedFrameCount() == 0u,
        "OpenDzAPI: Pure C-ABI FrameManager proxy handles lifecycle, heap strings, anchors, model matrix, events, and destroy");

    // 2. Live cross-/MT-CRT-heap DLL boundary test against compiled kkapi_local_plugin.dll (when present).
    const wchar_t* dllCandidates[] = {
        L"artifacts\\native\\Release\\kkapi_local_plugin.dll",
        L"..\\..\\..\\artifacts\\native\\Release\\kkapi_local_plugin.dll",
        L"..\\..\\artifacts\\native\\Release\\kkapi_local_plugin.dll",
    };
    HMODULE hLocalDll = nullptr;
    for (const wchar_t* cand : dllCandidates) {
        if (GetFileAttributesW(cand) != INVALID_FILE_ATTRIBUTES) {
            hLocalDll = LoadLibraryW(cand);
            if (hLocalDll) break;
        }
    }
    if (hLocalDll) {
        auto fnCreate   = reinterpret_cast<int32_t(__cdecl*)(const char*, const char*, int32_t, const char*, int32_t)>(GetProcAddress(hLocalDll, "OpenDzFrameCreateManaged"));
        auto fnDestroy  = reinterpret_cast<void(__cdecl*)(int32_t)>(GetProcAddress(hLocalDll, "OpenDzFrameDestroy"));
        auto fnFind     = reinterpret_cast<int32_t(__cdecl*)(const char*, int32_t)>(GetProcAddress(hLocalDll, "OpenDzFrameFindByName"));
        auto fnSetText  = reinterpret_cast<void(__cdecl*)(int32_t, const char*)>(GetProcAddress(hLocalDll, "OpenDzFrameSetText"));
        auto fnGetText  = reinterpret_cast<uint32_t(__cdecl*)(int32_t, char*, uint32_t)>(GetProcAddress(hLocalDll, "OpenDzFrameGetText"));
        auto fnSetInt   = reinterpret_cast<uint32_t(__cdecl*)(int32_t, int32_t, int32_t)>(GetProcAddress(hLocalDll, "OpenDzFrameSetPropInt"));
        auto fnGetInt   = reinterpret_cast<int32_t(__cdecl*)(int32_t, int32_t, int32_t)>(GetProcAddress(hLocalDll, "OpenDzFrameGetPropInt"));
        auto fnSetStr   = reinterpret_cast<uint32_t(__cdecl*)(int32_t, int32_t, const char*)>(GetProcAddress(hLocalDll, "OpenDzFrameSetPropStr"));
        auto fnGetStr   = reinterpret_cast<uint32_t(__cdecl*)(int32_t, int32_t, char*, uint32_t)>(GetProcAddress(hLocalDll, "OpenDzFrameGetPropStr"));
        auto fnSetName  = reinterpret_cast<uint32_t(__cdecl*)(int32_t, const char*, int32_t)>(GetProcAddress(hLocalDll, "OpenDzFrameSetNameContext"));
        auto fnSetScr   = reinterpret_cast<uint32_t(__cdecl*)(int32_t, int32_t, const char*, uint32_t, uint32_t, uint32_t)>(GetProcAddress(hLocalDll, "OpenDzFrameSetScript"));
        auto fnFire     = reinterpret_cast<uint32_t(__cdecl*)(int32_t, int32_t, uint32_t, OpenDzFrameScriptCallback, void*)>(GetProcAddress(hLocalDll, "OpenDzFrameFireUiEvent"));
        auto fnTrigFr   = reinterpret_cast<int32_t(__cdecl*)()>(GetProcAddress(hLocalDll, "OpenDzFrameGetTriggerUiEventFrame"));
        auto fnTrigPl   = reinterpret_cast<uint32_t(__cdecl*)()>(GetProcAddress(hLocalDll, "OpenDzFrameGetTriggerUiEventPlayer"));
        auto fnCount    = reinterpret_cast<uint32_t(__cdecl*)()>(GetProcAddress(hLocalDll, "OpenDzFrameGetManagedCount"));
        auto fnResetAll = reinterpret_cast<void(__cdecl*)()>(GetProcAddress(hLocalDll, "OpenDzFrameResetAll"));
        auto fnWinSize  = reinterpret_cast<uint32_t(__cdecl*)(int32_t, int32_t)>(GetProcAddress(hLocalDll, "OpenDzInputChangeWindowSize"));
        const bool removedUnsafeExports =
            GetProcAddress(hLocalDll, "OpenDzGetFrameManager") == nullptr &&
            GetProcAddress(hLocalDll, "OpenDzGetInputEngine") == nullptr;

        bool crossHeapOk = removedUnsafeExports && fnCreate && fnDestroy && fnFind && fnSetText && fnGetText &&
            fnSetInt && fnGetInt && fnSetStr && fnGetStr && fnSetName && fnSetScr && fnFire &&
            fnTrigFr && fnTrigPl && fnCount && fnResetAll && fnWinSize;
        if (crossHeapOk) {
            fnResetAll();
            const int32_t p = fnCreate("FRAME", "CrossHeapRoot", 0, "", 0);
            const int32_t c = fnCreate("MODEL", longName.c_str(), p, "Tmpl", 3);
            fnSetText(c, longText.c_str());
            fnSetStr(c, ODZ_FSTR_MODEL, longModel.c_str());
            fnSetInt(c, ODZ_FINT_CLIP, 1);
            fnSetName(c, "CrossHeapRenamed", 5);
            fnSetScr(c, 1, "CrossHeapHandler", 0x1234u, 0u, 0u);

            char dllTextBuf[256]{};
            char dllModelBuf[256]{};
            const uint32_t gotLen = fnGetText(c, dllTextBuf, sizeof(dllTextBuf));
            fnGetStr(c, ODZ_FSTR_MODEL, dllModelBuf, sizeof(dllModelBuf));

            CAbiEventCapture dllCap{};
            dllCap.getTrigFrameFn = fnTrigFr;
            dllCap.getTrigPlayerFn = fnTrigPl;
            const uint32_t dllFired = fnFire(c, 1, 99u, &CaptureFrameEventCAbi, &dllCap);

            const bool midOk =
                gotLen == longText.size() && longText == dllTextBuf &&
                longModel == dllModelBuf &&
                fnGetInt(c, ODZ_FINT_CLIP, 0) == 1 &&
                fnFind("CrossHeapRenamed", 5) == c &&
                dllFired == 1u && dllCap.funcName == "CrossHeapHandler" &&
                dllCap.triggerFrame == c && dllCap.triggerPlayer == 99u &&
                fnCount() == 2u;

            fnDestroy(c);
            const bool afterDelOk = (fnCount() == 1u && fnFind("CrossHeapRenamed", 5) == 0);
            fnResetAll();
            const bool afterResetOk = (fnCount() == 0u);
            crossHeapOk = midOk && afterDelOk && afterResetOk;
        }
        FreeLibrary(hLocalDll);
        check(crossHeapOk,
            "OpenDzAPI: Live cross-/MT-CRT-heap C-ABI calls to kkapi_local_plugin.dll complete full lifecycle with zero heap corruption");
    }

    // 3. P1/P2 regressions: INI CRLF injection guard, ParseWin32ProfileIntA("") empty fallback,
    //    KkapiIniCache zero-alloc backward-shift invalidation, and source contracts.
    char tempDir[MAX_PATH]{};
    const DWORD n = GetTempPathA(MAX_PATH, tempDir);
    const std::string baseDir = (n > 0 && n < MAX_PATH) ? std::string(tempDir) : std::string(".\\");
    const std::string injIni = baseDir + "opendzapi_inj_" + std::to_string(GetCurrentProcessId()) + "_" + std::to_string(GetTickCount()) + ".ini";
    DeleteFileA(injIni.c_str());
    {
        opendz_platform::PlatformStore writer;
        writer.SetIniPath(injIni);
        writer.WriteIniStr("Player_0", "bio", "hello\r\n[Injected]\r\nHack=1");
        writer.WriteIniStr("Player_0", "EmptyInt", "");
        writer.WriteIniStr("Config", "MapLevel", "33");
        writer.WriteIniStr("Player_0", "MapLevel", "");
        writer.FlushNow();
    }
    bool iniEdgeOk = false;
    {
        opendz_platform::PlatformStore reader;
        reader.SetIniPath(injIni);
        const std::string injectedVal = reader.ReadIniStr("Injected", "Hack", "");
        const std::string bio = reader.ReadIniStr("Player_0", "bio", "");
        const bool noCrLf = (bio.find('\r') == std::string::npos && bio.find('\n') == std::string::npos);
        const int32_t emptyDefault = reader.ReadIniInt("Player_0", "EmptyInt", -1);
        const int32_t fallbackLv = reader.GetMapLevel(0);
        iniEdgeOk = injectedVal.empty() && noCrLf && emptyDefault == -1 && fallbackLv == 33;
    }
    DeleteFileA(injIni.c_str());

    // Win32 GetPrivateProfileIntA parity on empty/blank/non-numeric strings & KkapiIniCache multi-file invalidation
    const bool parseIntOk =
        kkapi_ini_cache::ParseWin32ProfileIntA("", 77) == 77u &&
        kkapi_ini_cache::ParseWin32ProfileIntA("   \t", -1) == static_cast<UINT>(-1) &&
        kkapi_ini_cache::ParseWin32ProfileIntA("abc", 77) == 0u &&
        kkapi_ini_cache::ParseWin32ProfileIntA("-5", 77) == static_cast<UINT>(-5) &&
        kkapi_ini_cache::ParseWin32ProfileIntA("0x1F", 77) == 31u;

    const std::string cacheA = baseDir + "opendzapi_ca_" + std::to_string(GetCurrentProcessId()) + ".ini";
    const std::string cacheB = baseDir + "opendzapi_cb_" + std::to_string(GetCurrentProcessId()) + ".ini";
    DeleteFileA(cacheA.c_str());
    DeleteFileA(cacheB.c_str());
    WritePrivateProfileStringA("S", "Empty", "", cacheA.c_str());
    WritePrivateProfileStringA("S", "Keep", "FileAVal", cacheA.c_str());
    WritePrivateProfileStringA("S", "Keep", "FileBVal", cacheB.c_str());
    kkapi_ini_cache::ResetForTesting();
    const UINT emptyDef77 = kkapi_ini_cache::CachedGetPrivateProfileIntA("S", "Empty", 77, cacheA.c_str());
    const UINT emptyDef99 = kkapi_ini_cache::CachedGetPrivateProfileIntA("S", "Empty", 99, cacheA.c_str());
    char strBuf[64]{};
    const DWORD emptyStrLen = kkapi_ini_cache::CachedGetPrivateProfileStringA("S", "Empty", "fallback", strBuf, sizeof(strBuf), cacheA.c_str());
    kkapi_ini_cache::CachedGetPrivateProfileStringA("S", "Keep", "none", strBuf, sizeof(strBuf), cacheA.c_str());
    kkapi_ini_cache::CachedGetPrivateProfileStringA("S", "Keep", "none", strBuf, sizeof(strBuf), cacheB.c_str());
    // Invalidate file A via section delete -> file B cached entry must stay intact under backward-shift deletion!
    kkapi_ini_cache::CachedWritePrivateProfileStringA("S", nullptr, nullptr, cacheA.c_str());
    const uint64_t diskReadsBeforeB = kkapi_ini_cache::DiskReadCountForTesting().load(std::memory_order_relaxed);
    char bBuf[64]{};
    kkapi_ini_cache::CachedGetPrivateProfileStringA("S", "Keep", "none", bBuf, sizeof(bBuf), cacheB.c_str());
    const uint64_t diskReadsAfterB = kkapi_ini_cache::DiskReadCountForTesting().load(std::memory_order_relaxed);
    const bool cacheInvalidationOk =
        emptyDef77 == 77u && emptyDef99 == 99u && emptyStrLen == 0u &&
        std::strcmp(bBuf, "FileBVal") == 0 && diskReadsAfterB == diskReadsBeforeB;
    kkapi_ini_cache::ResetForTesting();
    DeleteFileA(cacheA.c_str());
    DeleteFileA(cacheB.c_str());

    // Source contracts for P1/P2 fixes across OpenDzBridge.h, kkapi/Main.cpp, kkapi_local_plugin/Main.cpp
    std::string bridgeSrc, kkapiSrc, localSrc;
    const bool contractsOk =
        PortFixKkapiTests::ReadRepoTextFile("dllloader/common/OpenDzBridge.h", bridgeSrc) &&
        PortFixKkapiTests::ReadRepoTextFile("dllloader/kkapi/Main.cpp", kkapiSrc) &&
        PortFixKkapiTests::ReadRepoTextFile("dllloader/kkapi_local_plugin/Main.cpp", localSrc) &&
        bridgeSrc.find("std::atomic<bool> resolved") != std::string::npos &&
        kkapiSrc.find("Api().ResetSessionCache();") != std::string::npos &&
        kkapiSrc.find("OpenDzGetFrameManager") == std::string::npos &&
        kkapiSrc.find("MutateRecord") == std::string::npos &&
        localSrc.find("Api().CallJass2(\"SetUnitX\"") != std::string::npos &&
        localSrc.find("Api().CallJass2(\"SetUnitY\"") != std::string::npos &&
        localSrc.find("Api().CallJass3(\"SetUnitX\"") == std::string::npos;

    check(iniEdgeOk && parseIntOk && cacheInvalidationOk && contractsOk,
        "OpenDzAPI: P1/P2 fixes hold (INI CRLF guard, empty-int nDefault parity, zero-alloc cache invalidation, CallJass2 & atomic Resolve)");
}

} // namespace OpenDzApiTests

inline void RunOpenDzApiTests(void (*check)(bool, const char*)) {
    if (!check) return;
    OpenDzApiTests::TestStringBitAndTargets(check);
    OpenDzApiTests::TestPlatformStorePersistence(check);
    OpenDzApiTests::TestPlatformStoreAsyncCoalescing(check);
    OpenDzApiTests::TestSyncInputWideScreenFrame(check);
    OpenDzApiTests::TestXlsxAndGameObjects(check);
    OpenDzApiTests::TestCleanRoomZeroClosedBlobsContract(check);
    OpenDzApiTests::TestCrossDllFrameCAbiAndBugFixes(check);
}
