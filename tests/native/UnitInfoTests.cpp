#include "../../dllloader/dllloader/UnitInfo.cpp"
#include <iostream>
#include <limits>
#include <filesystem>
#include <gdiplus.h>
#include <chrono>
#pragma comment(lib, "Gdiplus.lib")

namespace {
DWORD tipObject[0x150 / 4]{}, descriptionFrame[0xC4 / 4]{};
DWORD replacementFrame[0xC4/4]{};
std::string fixtureDescription, measuredDescription;
UnitInfo::Snapshot fixtureSnapshot{};
uintptr_t requestedUnit = 0, forwardedTip = 0;
int measuredCount = 0, textSetCount = 0;
DWORD measuredVisible = 0;
bool gatherOk = true, setterReenters = false;
bool changeTargetOnGather=false,changeTargetOnSet=false,replaceFrameOnSet=false;
bool hideTipOnGather=false,hideTipOnSet=false;
void ChangeFixtureTarget(){tipObject[0x124/4]=0xABCDE;tipObject[0x13C/4]=0;fixtureDescription="新目標提示";descriptionFrame[0x9C/4]=reinterpret_cast<DWORD>(fixtureDescription.c_str());}

bool GatherFixture(UnitInfo::Snapshot& snapshot, uintptr_t unit) {
    requestedUnit = unit;
    snapshot = fixtureSnapshot;
    snapshot.unit = unit;
    if(changeTargetOnGather){changeTargetOnGather=false;ChangeFixtureTarget();}
    if(hideTipOnGather){hideTipOnGather=false;tipObject[0x94/4]=0;}
    return gatherOk && unit != 0;
}
void __fastcall SetTextFixture(uintptr_t frame, uintptr_t, const char* text) {
    ++textSetCount;
    fixtureDescription = text;
    *reinterpret_cast<const char**>(frame + 0x9C) = fixtureDescription.c_str();
    if(changeTargetOnSet){changeTargetOnSet=false;ChangeFixtureTarget();}
    if(replaceFrameOnSet){replaceFrameOnSet=false;tipObject[0x130/4]=reinterpret_cast<DWORD>(replacementFrame);tipObject[0x13C/4]=0;replacementFrame[0x9C/4]=reinterpret_cast<DWORD>("替換框提示");}
    if(hideTipOnSet){hideTipOnSet=false;tipObject[0x94/4]=0;}
    if (setterReenters) {
        setterReenters = false;
        UnitInfo::NativeLayoutHook(reinterpret_cast<uintptr_t>(tipObject), 0);
    }
}
void __fastcall MeasureFixture(uintptr_t tip, uintptr_t) {
    ++measuredCount; forwardedTip = tip;
    measuredDescription = fixtureDescription;
    measuredVisible = tipObject[0x13C / 4];
}
void ForwardFixture(BYTE* code, const BYTE* prefix, size_t count, const std::vector<BYTE>& unwind, void* target) {
    std::memcpy(code, prefix, count);
    std::memcpy(code + count, unwind.data(), unwind.size());
    code += count + unwind.size();
    code[0] = 0xE9;
    const intptr_t delta = reinterpret_cast<BYTE*>(target) - code - 5;
    std::memcpy(code + 1, &delta, 4);
}
}

int main(int argc, char** argv) {
    int failures = 0;
    auto check = [&](bool passed, const char* name) {
        std::cout << (passed ? "PASS " : "FAIL ") << name << '\n';
        if (!passed) ++failures;
    };
    UnitInfo::Snapshot s{};
    UnitInfo::g_settings.disableSinglePlayerPause=true;
    UnitInfo::g_singlePlayerSafe=[](){return true;};
    UnitInfo::g_pauseOwner=[](){return true;};
    check(!UnitInfo::SuppressBackgroundPause(WM_ACTIVATEAPP,0),"resource fallback yields background pause to the active shared controller");
    UnitInfo::g_pauseOwner=[](){return false;};
    check(UnitInfo::SuppressBackgroundPause(WM_ACTIVATEAPP,0),"resource no-pause fallback remains available when the shared controller did not start");
    UnitInfo::g_settings.disableSinglePlayerPause=false;
    UnitInfo::g_pauseOwner=nullptr;UnitInfo::g_singlePlayerSafe=UnitInfo::SinglePlayerSafe;
    s.valid = true; s.level = 5; s.life = 420.4f; s.maxLife = 700; s.mana = 0; s.maxMana = 0;
    s.resources = true; s.gold = 1234; s.lumber = 56; s.food = 30; s.foodCap = 50; s.typeId = 'Hpal';
    const std::string text = UnitInfo::ExpandChat(u8"{owner}的{name} Lv{level} {life}/{maxlife} 金{gold} {food}/{foodcap} {x}", s, u8"聖騎士", "Bob");
    check(text == u8"Bob的聖騎士 Lv5 420/700 金1234 30/50 {x}", "chat template expands known placeholders and keeps unknown ones");
    s.resources = false;
    check(UnitInfo::ExpandChat("{gold}|{lumber}", s, "", "") == "?|?", "resources are hidden in chat without permission");
    check(UnitInfo::ExpandChat("a\r\nb", s, "", "") == "a  b", "line breaks cannot submit extra chat lines");
    std::string longText(300, 'x'); longText += u8"中";
    check(UnitInfo::ExpandChat(longText, s, "", "").size() == 250, "chat output is capped at 250 bytes");
    const std::string cjk = UnitInfo::ExpandChat(std::string(249, 'x') + u8"中", s, "", "");
    check(cjk == std::string(249, 'x'), "truncation never leaves a partial UTF-8 sequence");

    UnitInfo::g_settings = UnitInfoSettings{};
    s.resources = true;
    auto rows = UnitInfo::BuildRows(s, L"聖騎士", L"Bob");
    check(rows.size() == 5 && rows.back().segments[0].text == L"生命  420.40 / 700.00", "standard layout separates owner, name, resources, level and life");
    check(rows[3].segments[0].color == RGB(0xFF, 0, 0) && rows[2].segments[0].color == RGB(0xFF, 0xFF, 0), "configured level and gold colours are applied");
    s.maxMana = 300; s.mana = 120;
    rows = UnitInfo::BuildRows(s, L"聖騎士", L"Bob");
    check(rows.size() == 6 && rows[5].segments[0].text == L"魔法  120.00 / 300.00" &&
        rows[5].segments[0].color == RGB(0x2D, 0xFF, 0xFF), "mana uses its own labelled row and colour");
    UnitInfo::g_settings.style = 1;
    s.life = 123456; s.maxLife = 100000000;
    rows = UnitInfo::BuildRows(s, L"A", L"B");
    check(rows.size() == 5 && rows[3].segments[0].text == L"生命  12.35萬 / 1.00億", "abbreviated style uses readable large values and separate rows");
    UnitInfo::g_settings.style = 2;
    rows = UnitInfo::BuildRows(s, L"A", L"B");
    check(rows.size() == 11 && rows[6].segments[0].text.find(L"'Hpal'") != std::wstring::npos &&
        rows[8].segments[0].text.find(L"記憶體") == 0, "detailed style includes rawcode, handle, address, coordinates and custom value without debug switch");
    UnitInfo::g_settings.style = 0; UnitInfo::g_settings.debug = true;
    rows = UnitInfo::BuildRows(s, L"A", L"B");
    check(rows.size() == 11, "debug option also appends detailed fields to standard style");
    s.resources = false; UnitInfo::g_settings.debug = false;
    rows = UnitInfo::BuildRows(s, L"A", L"B");
    check(rows.size() == 5 && rows[2].segments[0].text.find(L"等級") == 0, "unavailable owner resources are omitted without fabricating values");
    check(UnitInfo::FormatValue(9999.995, 1) == L"1.00萬" && UnitInfo::FormatValue(99999999.5, 1) == L"1.00億" &&
        UnitInfo::FormatValue(0.125, 2) == L"0.125", "unit boundaries and detailed precision");
    check(UnitInfo::FormatValue(std::numeric_limits<double>::infinity(), 0) == L"—" &&
        UnitInfo::FormatValue(std::numeric_limits<double>::quiet_NaN(), 1) == L"—" &&
        UnitInfo::FormatValue(1e38, 0).size() < 16, "non-finite and extremely large stats have bounded output");
    auto colored = UnitInfo::GameText(L"|cffff0000紅色|r白色||結尾", RGB(255, 255, 255));
    check(colored.size() == 2 && colored[0].color == RGB(255, 0, 0) && colored[0].text == L"紅色" &&
        colored[1].text == L"白色|結尾", "Warcraft colour tags are rendered instead of leaked into the name");
    check(UnitInfo::GameText(L"|czz112233壞色碼\n名字", 0)[0].text == L"|czz112233壞色碼 名字",
        "malformed colour tags and newlines cannot corrupt the layout");
    check(UnitInfo::Ratio(-1, 100) == 0 && UnitInfo::Ratio(200, 100) == 1 &&
        UnitInfo::Ratio(1, 0) == 0, "bars are clamped and never divide by zero");

    HDC dc = CreateCompatibleDC(nullptr);
    auto font = CreateFontW(-16, 0, 0, 0, FW_MEDIUM, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
        ANTIALIASED_QUALITY, 0, L"Microsoft JhengHei UI");
    auto oldFont = SelectObject(dc, font);
    s.resources = true; s.unit = 0x0FAB1894; s.level = 5000; s.life = s.maxLife = 99999995904.f;
    s.mana = 800; s.maxMana = 1000; s.handle = 1050142; s.userData = 99999; s.x = -9596.5f; s.y = 1925.5f;
    UnitInfo::g_settings.style = 2;
    rows = UnitInfo::BuildRows(s, std::wstring(140, L'長') + L"😀", L"|cffff7f50玩家 16|r");
    auto layout = UnitInfo::LayoutPanel(dc, rows, 240, 700, 1);
    bool fits = !layout.truncated && layout.width <= 240 && layout.height <= 700;
    for (const auto& text : layout.text) {
        SIZE size{}; GetTextExtentPoint32W(dc, text.text.c_str(), static_cast<int>(text.text.size()), &size);
        fits = fits && text.x + size.cx <= layout.width - layout.padding && text.y + size.cy <= layout.height;
    }
    check(fits, "long CJK names, rawcodes and large stats wrap inside the panel");
    auto smallLayout = UnitInfo::LayoutPanel(dc, rows, 200, 120, 1);
    check(smallLayout.truncated && smallLayout.height <= 120 && smallLayout.text.back().text == L"…", "short viewport gets a visible truncation indicator");
    for (int position : { 0, 1 }) for (POINT cursor : { POINT{ 100, 100 }, POINT{ 1370, 810 }, POINT{ 100, 810 }, POINT{ 1370, 100 } }) {
        RECT bounds{ 100, 100, 1380, 820 };
        POINT p = UnitInfo::PanelPosition(bounds, cursor, 480, 400, position);
        check(p.x >= bounds.left && p.y >= bounds.top && p.x + 480 <= bounds.right && p.y + 400 <= bounds.bottom,
            "both positions keep the panel inside the game at all corners");
    }
    SelectObject(dc, oldFont); DeleteObject(font); DeleteDC(dc);
    auto legacy = UnitInfoSettings::Parse(nlohmann::json::parse(R"({"Style":1})"));
    check(legacy.style == 0 && legacy.position == 2, "legacy style migrates into the native unit name frame");
    check(UnitInfoSettings::Parse(nlohmann::json::parse(R"({"Style":2})")).style == 1, "legacy single-line style becomes abbreviated");
    auto modern = UnitInfoSettings::Parse(nlohmann::json::parse(R"({"PresentationVersion":3,"Style":2,"Position":1,"FontSize":20,"BackgroundOpacity":65,"ShowBars":false})"));
    check(modern.style == 2 && modern.position == 1 && modern.fontSize == 20 && modern.backgroundOpacity == 65 && !modern.showBars,
        "new presentation options use independent settings");
    check(UnitInfoSettings{}.position == 2 && UnitInfoSettings::Parse(nlohmann::json::parse(R"({"PresentationVersion":2,"Position":0,"Style":2})")).position == 2,
        "new and v2 configs use native name frames by default");
    for (const char* invalid : { R"({"FontSize":11})", R"({"FontSize":25})", R"({"Position":3})",
        R"({"BackgroundOpacity":24})", R"({"BackgroundOpacity":101})", R"({"ShowBars":1})", R"({"PresentationVersion":4})" }) {
        bool rejected = false; try { UnitInfoSettings::Parse(nlohmann::json::parse(invalid)); } catch (...) { rejected = true; }
        check(rejected, "invalid presentation settings rejected");
    }
    {
        if (argc == 2) std::filesystem::create_directories(argv[1]);
        Gdiplus::GdiplusStartupInput input; ULONG_PTR token = 0;
        Gdiplus::GdiplusStartup(&token, &input, nullptr);
        const CLSID png{ 0x557cf406, 0x1a04, 0x11d3, { 0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e } };
        UnitInfo::g_font = CreateFontW(-16, 0, 0, 0, FW_MEDIUM, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
            ANTIALIASED_QUALITY, 0, L"Microsoft JhengHei UI");
        for (int style = 0; style < 3; ++style) {
            UnitInfo::g_settings.style = style;
            HDC measure = CreateCompatibleDC(nullptr); auto old = SelectObject(measure, UnitInfo::g_font);
            auto panel = UnitInfo::LayoutPanel(measure, UnitInfo::BuildRows(s, L"阿克菲爾", L"|cffff7f50玩家 16|r"), 480, 720, 1);
            SelectObject(measure, old); DeleteDC(measure);
            check(UnitInfo::RenderSurface(panel), "native panel renders to per-pixel alpha surface");
            check((UnitInfo::g_pixels[panel.width * 10 + 10] >> 24) == 224 &&
                UnitInfo::g_pixels[0] == 0, "background opacity and rounded transparent corners use actual renderer");
            if (argc == 2) {
                Gdiplus::Bitmap bitmap(panel.width, panel.height, panel.width * 4, PixelFormat32bppPARGB, reinterpret_cast<BYTE*>(UnitInfo::g_pixels));
                auto path = std::filesystem::path(argv[1]) / (L"style-" + std::to_wstring(style) + L".png");
                check(bitmap.Save(path.c_str(), &png) == Gdiplus::Ok, "native panel preview PNG is saved");
            }
            auto cachedBitmap = UnitInfo::g_bitmap;
            // Windows may lazily allocate and later release its font fallback cache.
            // A falling count is not a leak; check consecutive batches for growth.
            for (int frame = 0; frame < 10; ++frame) UnitInfo::RenderSurface(panel);
            DWORD handlesBefore = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
            bool repeated = true, noGrowth = true;
            for (int batch = 0; batch < 2; ++batch) {
                for (int frame = 0; frame < 100; ++frame) repeated = UnitInfo::RenderSurface(panel) && repeated;
                const DWORD handlesAfter = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
                noGrowth = noGrowth && handlesAfter <= handlesBefore;
                handlesBefore = handlesAfter;
            }
            check(repeated && UnitInfo::g_bitmap == cachedBitmap && noGrowth,
                "repeated refresh reuses the bitmap and leaks no GDI objects");
        }
        UnitInfo::ResetSurface(); DeleteObject(UnitInfo::g_font); UnitInfo::g_font = nullptr;
        Gdiplus::GdiplusShutdown(token);
    }

    {
        UnitInfo::g_settings = UnitInfoSettings{};
        fixtureSnapshot = s;
        fixtureSnapshot.level = 5; fixtureSnapshot.life = 420.4f; fixtureSnapshot.maxLife = 700;
        fixtureSnapshot.mana = 120; fixtureSnapshot.maxMana = 300;
        auto image = static_cast<BYTE*>(VirtualAlloc(nullptr, UnitInfo::kMinImage, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
        if (!image) { check(false, "native tooltip fixture allocation"); return 1; }
        UnitInfo::g_game = reinterpret_cast<uintptr_t>(image);
        const auto tip = reinterpret_cast<uintptr_t>(tipObject);
        *reinterpret_cast<uintptr_t*>(image + UnitInfo::kNativeTip) = tip;
        tipObject[0] = UnitInfo::g_game + UnitInfo::kTipVtable;
        tipObject[0x124 / 4] = 0x12345;
        tipObject[0x130 / 4] = reinterpret_cast<DWORD>(descriptionFrame);
        tipObject[0x90 / 4] = tipObject[0x94 / 4] = 1;
        tipObject[0x13C / 4] = 1;
        descriptionFrame[0x9C / 4] = reinterpret_cast<DWORD>("原本提示");
        ForwardFixture(image + UnitInfo::kTipLayout, UnitInfo::kTipLayoutPrefix, sizeof(UnitInfo::kTipLayoutPrefix),
            { 0x5E, 0x83, 0xC4, 0x0C, 0x5D }, reinterpret_cast<void*>(MeasureFixture));
        ForwardFixture(image + UnitInfo::kTextSetText, UnitInfo::kTextSetPrefix, sizeof(UnitInfo::kTextSetPrefix),
            { 0x5E, 0x5D }, reinterpret_cast<void*>(SetTextFixture));
        *reinterpret_cast<uintptr_t*>(image + UnitInfo::kTipVtable + 0x6C) = UnitInfo::g_game + 0x3BC9F0;
        FlushInstructionCache(GetCurrentProcess(), image, UnitInfo::kMinImage);
        check(UnitInfo::NativeInstructionsMatch(UnitInfo::g_game), "verified native layout, text setter and vtable signatures are accepted");
        image[UnitInfo::kTextSetText] = 0xCC;
        check(!UnitInfo::NativeInstructionsMatch(UnitInfo::g_game) && !UnitInfo::NativeInstructionsMatch(1), "patched or unreadable native frame instructions are rejected");
        image[UnitInfo::kTextSetText] = 0x55;
        FlushInstructionCache(GetCurrentProcess(), image, UnitInfo::kMinImage);
        UnitInfo::g_setTipText = reinterpret_cast<UnitInfo::TextSetFn>(image + UnitInfo::kTextSetText);
        UnitInfo::g_gatherTipUnit = GatherFixture;
        const bool installed = UnitInfo::InstallNativeAt(image + UnitInfo::kTipLayout);
        check(installed, "actual Detours hook installs into an isolated native name-frame fixture");
        if (!installed) return 1;
        const auto invoke = reinterpret_cast<UnitInfo::TipLayoutFn>(image + UnitInfo::kTipLayout);
        DWORD beforeEsp = 0, afterEsp = 0;
        __asm mov beforeEsp, esp
        invoke(tip, 0);
        __asm mov afterEsp, esp
        check(beforeEsp == afterEsp && forwardedTip == tip && requestedUnit == 0x12345 && measuredCount == 1,
            "native hook preserves thiscall stack, forwards the frame and gathers its own retained unit");
        check(measuredVisible == 1 && measuredDescription.find("原本提示|n") == 0 && measuredDescription.find("|cffFFFF00金 1234|r") != std::string::npos &&
            measuredDescription.find("生命  420.40 / 700.00") != std::string::npos && measuredDescription.find("魔法  120.00 / 300.00") != std::string::npos,
            "coloured UTF-8 stats and original hint are set before Warcraft sizes its native backdrop");
        check(tipObject[0x12C / 4] == 0 && tipObject[0x134 / 4] == 0 && measuredDescription.find("未命名") == std::string::npos,
            "native player and unit name frames remain untouched and are not duplicated");
        const auto first = measuredDescription;
        const int sets = textSetCount;
        const unsigned copiesBefore = UnitInfo::g_nativeTextCopies;
        for (int i = 0; i < 100; ++i) invoke(tip, 0);
        check(measuredDescription == first && textSetCount == sets && UnitInfo::g_nativeTextCopies == copiesBefore,
            "M-04 repeated native refresh neither accumulates text nor reallocates unchanged descriptions or copies 8KB text");
        const auto idleLayouts=measuredCount;const auto idleStart=std::chrono::steady_clock::now();
        for(int i=0;i<2000;++i)UnitInfo::UpdateNativeTip();
        const auto idleTime=std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-idleStart).count();
        std::cout<<"PERF native_tooltip samples=2000 layout_calls="<<measuredCount-idleLayouts<<" microseconds="<<idleTime<<'\n';
        check(measuredCount==idleLayouts&&fixtureDescription==first&&UnitInfo::g_nativeTextCopies==copiesBefore,
            "M-04 unchanged tooltip timer samples avoid redundant native text layout and 8KB buffer copies without suppressing normal game callbacks");
        fixtureSnapshot.gold = 2345; fixtureSnapshot.life = 350;
        UnitInfo::UpdateNativeTip();
        check(measuredDescription.find("金 2345") != std::string::npos && measuredDescription.find("生命  350.00") != std::string::npos,
            "ordinary units without hero callbacks update resources and health while hovered");
        UnitInfo::g_settings.life=0xFF112233;UnitInfo::UpdateNativeTip();
        check(measuredDescription.find("|cff112233生命")!=std::string::npos,"native tooltip formatting cache invalidates immediately when saved colors change");
        UnitInfo::g_settings=UnitInfoSettings{};UnitInfo::g_settings.debug=true;fixtureSnapshot.x=123.25f;UnitInfo::UpdateNativeTip();
        const auto debugText=measuredDescription;fixtureSnapshot.x=456.5f;UnitInfo::UpdateNativeTip();
        check(debugText.find("Handle")!=std::string::npos&&measuredDescription!=debugText,"enabling debug and moving a unit refreshes cached detailed coordinates");
        UnitInfo::g_settings=UnitInfoSettings{};UnitInfo::UpdateNativeTip();
        auto restoreTip=[&]{tipObject[0x94/4]=1;tipObject[0x124/4]=0x12345;tipObject[0x130/4]=reinterpret_cast<DWORD>(descriptionFrame);tipObject[0x13C/4]=1;UnitInfo::g_nativeCache={};SetTextFixture(reinterpret_cast<uintptr_t>(descriptionFrame),0,"原本提示");invoke(tip,0);};
        auto beforeSwitch=measuredCount;fixtureSnapshot.gold++;changeTargetOnGather=true;UnitInfo::UpdateNativeTip();
        check(tipObject[0x124/4]==0xABCDE&&tipObject[0x13C/4]==0&&fixtureDescription=="新目標提示"&&measuredCount==beforeSwitch,"tooltip target changes during native data gathering cannot receive the previous target's text or timer layout");restoreTip();
        beforeSwitch=measuredCount;fixtureSnapshot.gold++;changeTargetOnSet=true;UnitInfo::UpdateNativeTip();
        check(tipObject[0x124/4]==0xABCDE&&tipObject[0x13C/4]==0&&fixtureDescription=="新目標提示"&&measuredCount==beforeSwitch,"native text callbacks that switch hover targets retain the new hidden state and cancel the obsolete timer layout");restoreTip();
        beforeSwitch=measuredCount;fixtureSnapshot.gold++;replaceFrameOnSet=true;UnitInfo::UpdateNativeTip();
        check(tipObject[0x130/4]==reinterpret_cast<DWORD>(replacementFrame)&&tipObject[0x13C/4]==0&&measuredCount==beforeSwitch,"native text callbacks that replace the description frame cannot force visibility or relayout the replacement");restoreTip();
        beforeSwitch=measuredCount;const auto beforeHiddenSet=textSetCount;const auto beforeHiddenText=fixtureDescription;fixtureSnapshot.gold++;hideTipOnGather=true;UnitInfo::UpdateNativeTip();
        check(!tipObject[0x94/4]&&textSetCount==beforeHiddenSet&&fixtureDescription==beforeHiddenText&&measuredCount==beforeSwitch,"tooltip hiding during data gathering cancels the pending text write and extra timer layout");restoreTip();
        beforeSwitch=measuredCount;fixtureSnapshot.gold++;hideTipOnSet=true;UnitInfo::UpdateNativeTip();
        check(!tipObject[0x94/4]&&measuredCount==beforeSwitch,"tooltip hiding inside the native text setter prevents an obsolete extra timer layout");restoreTip();
        const int previousCount = measuredCount;
        tipObject[0x90 / 4] = 0; UnitInfo::UpdateNativeTip(); tipObject[0x90 / 4] = 1;
        check(measuredCount == previousCount, "hidden native tooltips are not refreshed or shown by the timer");
        tipObject[0x124 / 4] = 0x67890; tipObject[0x13C / 4] = 0;
        invoke(tip, 0);
        check(requestedUnit == 0x67890 && measuredDescription.find("原本提示") == std::string::npos,
            "changing targets discards the previous unit's hint even if the game leaves old text in place");
        gatherOk = false; invoke(tip, 0);
        check(fixtureDescription.empty() && measuredVisible == 0, "unavailable or filtered units restore the original hidden description");
        gatherOk = true;
        SetTextFixture(reinterpret_cast<uintptr_t>(descriptionFrame), 0, "新的提示"); tipObject[0x13C / 4] = 1;
        invoke(tip, 0); gatherOk = false; invoke(tip, 0);
        check(fixtureDescription == "新的提示" && measuredVisible == 1, "original hints are restored exactly when native stats cannot be gathered");
        gatherOk = true; tipObject[0x14C / 4] = UnitInfo::g_game + UnitInfo::kHeroDescription;
        SetTextFixture(reinterpret_cast<uintptr_t>(descriptionFrame), 0, "Level 5"); invoke(tip, 0);
        check(measuredDescription.find("Level 5") == std::string::npos && measuredDescription.find("等級  5") != std::string::npos,
            "normal hero level is rendered once in its configured colour");
        tipObject[0x14C / 4] = 0;
        SetTextFixture(reinterpret_cast<uintptr_t>(descriptionFrame), 0, "another hint");
        const int reentrantCount = measuredCount; setterReenters = true; invoke(tip, 0);
        check(measuredCount == reentrantCount + 2 && !setterReenters && measuredDescription.find("生命") != std::string::npos,
            "layout invalidation cannot recursively inject stats");
        auto copy = fixtureDescription;
        invoke(1, 0);
        check(forwardedTip == 1 && fixtureDescription == copy, "unrelated or invalid frames forward without touching native unit text");
        tipObject[0] = 0; invoke(tip, 0);
        check(fixtureDescription == copy, "vtable mismatch skips injection safely"); tipObject[0] = UnitInfo::g_game + UnitInfo::kTipVtable;
        check(!UnitInfo::GatherUnit(fixtureSnapshot, 1), "real unit collector rejects an invalid native unit pointer");
        UnitInfo::g_settings.style = 1;
        fixtureSnapshot = s;
        auto abbreviated = UnitInfo::NativeStats(fixtureSnapshot);
        check(abbreviated.find("等級") != std::string::npos && abbreviated.find("億") != std::string::npos && abbreviated.find("未命名") == std::string::npos,
            "abbreviated native stats keep level and large-number formatting without a duplicate title");
        UnitInfo::g_settings.style = 2;
        check(UnitInfo::NativeStats(fixtureSnapshot).find("Handle") != std::string::npos, "detailed native stats include existing debug fields");
        UnitInfo::g_installed=true;UnitInfo::g_reloadThread=GetCurrentThreadId();
        // Round 27 (NC-13): reentrant reload while inside MessageHook callback marks CodePatchThreads::busy
        UnitInfo::g_callbacks=1;CodePatchThreads::busy=false;
        auto busyProbe=UnitInfo::g_settings;busyProbe.position=0;
        check(UnitInfo::Reload(busyProbe)!=nullptr&&CodePatchThreads::busy,
            "Round 27 NC-13 UnitInfo::Reload marks CodePatchThreads::busy when rejected during active callback");
        UnitInfo::g_callbacks=0;CodePatchThreads::busy=false;
        // Round 27 (NC-15): live switch out of native name frame (position 2 -> 0) relayouts and resets native cache
        UnitInfo::g_settings.position=2;UnitInfo::g_settings.style=0;
        restoreTip();
        const int layoutsBeforeLeave=measuredCount;
        auto live=UnitInfo::g_settings;live.position=0;live.fontSize=24;live.showBars=false;
        check(!UnitInfo::Reload(live)&&UnitInfo::g_settings.position==0&&UnitInfo::g_settings.fontSize==24&&!UnitInfo::g_settings.showBars&&
            !UnitInfo::g_nativeCache.statsReady&&UnitInfo::g_nativeCache.tip==0&&fixtureDescription=="原本提示"&&measuredCount==layoutsBeforeLeave+1,
            "Round 27 NC-15 resource information live update switches presentation font size and inner bars, relayouts restored native tip, and resets cache");
        live.position=2;live.style=0;
        check(!UnitInfo::Reload(live)&&UnitInfo::g_settings.position==2,"resource information can return to its already prepared native name-frame hook");
        // Round 27 (NC-02): HandleOf uses unsigned pointer traversal with exact sentinels and isolated SEH
        {
            DWORD fakeGw[4]{};
            DWORD fakeGs[0x200 / 4]{};
            DWORD fakeUnit[0x20 / 4]{};
            DWORD fakeBuckets[3]{};
            DWORD fakeNode[0x20 / 4]{};
            DWORD fakeHandleTable[12]{};
            *reinterpret_cast<uintptr_t*>(image + UnitInfo::kGameWar3) = reinterpret_cast<uintptr_t>(fakeGw);
            // Tiny thiscall stub: mov eax, <fakeGs>; ret
            BYTE* stub = image + UnitInfo::kGetGameState;
            stub[0] = 0xB8;
            const uintptr_t gsAddr = reinterpret_cast<uintptr_t>(fakeGs);
            std::memcpy(stub + 1, &gsAddr, sizeof(gsAddr));
            stub[5] = 0xC3;
            FlushInstructionCache(GetCurrentProcess(), stub, 6);

            fakeUnit[0x10 / 4] = 0x42u;
            fakeGs[0x1C8 / 4] = 0u; // mask = 0 -> bucket 0
            fakeGs[0x1C0 / 4] = reinterpret_cast<DWORD>(fakeBuckets);
            fakeGs[0x19C / 4] = reinterpret_cast<DWORD>(fakeHandleTable);
            fakeBuckets[0] = 4u; // linkOffset
            fakeBuckets[2] = reinterpret_cast<DWORD>(fakeNode);
            fakeNode[0] = 0x42u;
            fakeNode[2] = ~static_cast<DWORD>(reinterpret_cast<uintptr_t>(fakeBuckets) + 4u);
            fakeNode[0x18 / 4] = 0x100001u;
            fakeHandleTable[1 * 3 + 1] = reinterpret_cast<DWORD>(fakeUnit); // (h - 0x100000) * 12 + 4
            check(UnitInfo::HandleOf(reinterpret_cast<uintptr_t>(fakeUnit)) == 0x100001u,
                "Round 27 NC-02 HandleOf resolves matching handle entry with unsigned traversal");

            fakeNode[0] = 0x99u; // non-matching id -> advances to ~(bucket + 4) sentinel
            check(UnitInfo::HandleOf(reinterpret_cast<uintptr_t>(fakeUnit)) == 0u,
                "Round 27 NC-02 HandleOf terminates cleanly on TSExplicitList inverted sentinel ~(bucket + 4)");

            fakeBuckets[2] = 0x80000004u; // unmapped high-address node -> isolated SEH returns 0 safely
            check(UnitInfo::HandleOf(reinterpret_cast<uintptr_t>(fakeUnit)) == 0u,
                "Round 27 NC-02 HandleOf catches unreadable LAA high-address node via isolated SEH");
        }
        UnitInfo::g_installed=false;
        DetourTransactionBegin(); DetourUpdateThread(GetCurrentThread());
        DetourDetach(&UnitInfo::g_originalTipLayout, reinterpret_cast<void*>(UnitInfo::NativeLayoutHook));
        const bool detached = DetourTransactionCommit() == NO_ERROR;
        check(detached && std::memcmp(image + UnitInfo::kTipLayout, UnitInfo::kTipLayoutPrefix, sizeof(UnitInfo::kTipLayoutPrefix)) == 0,
            "fixture hook restores original layout instructions after testing");
        if (!detached) return 1;
        VirtualFree(image, 0, MEM_RELEASE);
        UnitInfo::g_game = 0; UnitInfo::g_originalTipLayout = nullptr; UnitInfo::g_setTipText = nullptr;
        UnitInfo::g_gatherTipUnit = UnitInfo::GatherUnit; UnitInfo::g_nativeCache = {};
    }

    UnitInfo::g_settings.runtimeChatKey='D';UnitInfo::g_settings.runtimeChatModifiers=3;
    check(UnitInfo::ChatShortcut(WM_SYSKEYDOWN,'D',0,3)&&!UnitInfo::ChatShortcut(WM_SYSKEYDOWN,'E',0,3)&&!UnitInfo::ChatShortcut(WM_SYSKEYDOWN,'D',0,2)&&!UnitInfo::ChatShortcut(WM_SYSKEYDOWN,'D',LPARAM{1}<<30,3),"unit chat uses the shared exact key and modifiers without retaining Alt E or repeated presses");
    check(UnitInfo::SupportedVersion(MAKELONG(27, 1), MAKELONG(52240, 0)) && !UnitInfo::SupportedVersion(MAKELONG(26, 1), MAKELONG(52240, 0)),
        "only Game.dll 1.27.0.52240 is accepted");
    check(UnitInfo::Initialize(UnitInfoSettings{}) != nullptr && !UnitInfo::g_installed, "initialize refuses to run without Game.dll");
    try { UnitInfoSettings::Parse(nlohmann::json::parse(R"({"ManaColor":"ff2dffff"})")); check(true, "lower-case hex colours accepted"); }
    catch (...) { check(false, "lower-case hex colours accepted"); }
    check(UnitInfo::ExpandChat(u8"{name}", s, u8"步兵", "") == u8"步兵", "short CJK text ending in a multibyte character is kept intact");
    // M-04: Overlay paint 80ms structural throttle (immediate first paint) and 2px deadzone for cursor-follow SetWindowPos.
    check(UnitInfo::ShouldPaintOverlay(true, true, false, 0) &&
          !UnitInfo::ShouldPaintOverlay(false, true, false, 79) &&
          UnitInfo::ShouldPaintOverlay(false, true, false, 80) &&
          !UnitInfo::ShouldPaintOverlay(false, false, true, 149) &&
          UnitInfo::ShouldPaintOverlay(false, false, true, 150),
        "M-04 UnitInfo overlay paints immediately on first appearance, throttles structural repaints to 80ms and stats repaints to 150ms");
    check(UnitInfo::ShouldMoveOverlay(false, 0, POINT{ 100, 100 }, POINT{ 100, 100 }) &&
          !UnitInfo::ShouldMoveOverlay(true, 0, POINT{ 100, 100 }, POINT{ 101, 101 }) &&
          !UnitInfo::ShouldMoveOverlay(true, 0, POINT{ 100, 100 }, POINT{ 99, 99 }) &&
          UnitInfo::ShouldMoveOverlay(true, 0, POINT{ 100, 100 }, POINT{ 102, 100 }) &&
          UnitInfo::ShouldMoveOverlay(true, 0, POINT{ 100, 100 }, POINT{ 100, 98 }) &&
          UnitInfo::ShouldMoveOverlay(true, 1, POINT{ 100, 100 }, POINT{ 101, 100 }),
        "M-04 UnitInfo follow-cursor overlay skips sub-2px SetWindowPos churn while preserving initial show and fixed-corner positioning");
    return failures == 0 ? 0 : 1;
}
