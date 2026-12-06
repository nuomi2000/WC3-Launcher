// Included inside UnitInfo::(anonymous namespace) in UnitInfo.cpp.
// Extracted to keep UnitInfo.cpp focused on row/chat formatting, hooks, and lifecycle.
template <class T> T Read(uintptr_t address) { return *reinterpret_cast<const T*>(address); }
using Fast0 = uintptr_t(__fastcall*)(uintptr_t, uintptr_t);
using Fast1 = uintptr_t(__fastcall*)(uintptr_t, uintptr_t, uintptr_t);
using Fast2 = uintptr_t(__fastcall*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t);
// __thiscall(ecx, stack...) is ABI-identical to __fastcall(ecx, unused edx, stack...).
uintptr_t Call0(DWORD rva, uintptr_t ecx, uintptr_t edx = 0) { return reinterpret_cast<Fast0>(g_game + rva)(ecx, edx); }
uintptr_t Call1(DWORD rva, uintptr_t ecx, uintptr_t a) { return reinterpret_cast<Fast1>(g_game + rva)(ecx, 0, a); }
uintptr_t Call2(DWORD rva, uintptr_t ecx, uintptr_t a, uintptr_t b) { return reinterpret_cast<Fast2>(g_game + rva)(ecx, 0, a, b); }

uintptr_t PlayerBySlot(unsigned slot) {
    const auto gw = Read<uintptr_t>(g_game + kGameWar3);
    return gw && slot < 16 ? Read<uintptr_t>(gw + 0x58 + slot * 4) : 0;
}
uintptr_t LocalPlayer() {
    const auto gw = Read<uintptr_t>(g_game + kGameWar3);
    if (!gw) return 0;
    const bool observer = reinterpret_cast<int(__cdecl*)()>(g_game + kObserverFlag)() != 0;
    return PlayerBySlot(Read<WORD>(gw + (observer ? 0x2A : 0x28)));
}
unsigned PlayerId(uintptr_t p) { return Read<BYTE>(p + 0x30); }
bool IsPlayingHuman(uintptr_t p) { return p && Read<DWORD>(p + 0x268) == 0 && Read<DWORD>(p + 0x270) == 1; }
int PlayerState(uintptr_t p, int s) { return static_cast<int>(Call0(kIntValue, p + (s + 4) * 16)); }

bool OtherHumansPresent(uintptr_t local) {
    for (unsigned slot = 0; slot < 12; ++slot) {
        const auto p = PlayerBySlot(slot);
        if (p && p != local && IsPlayingHuman(p)) return true;
    }
    return false;
}

bool SinglePlayerSafe() {
    __try {
        const auto local = LocalPlayer();
        return local && !OtherHumansPresent(local);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

DWORD HandleOf(uintptr_t unit) {
    struct HandleCache {
        uintptr_t game = 0;
        uintptr_t gs = 0;
        uintptr_t unit = 0;
        uintptr_t node = 0;
        DWORD id = 0;
        DWORD handle = 0;
    };
    static HandleCache s_cache{};
    __try {
        // GetGameState is a thiscall on CGameWar3 in 1.27a.
        const auto gw = Read<uintptr_t>(g_game + kGameWar3);
        if (!gw) return 0;
        const auto gs = Call0(kGetGameState, gw);
        if (!gs) return 0;
        const DWORD id = Read<DWORD>(unit + 0x10);
        // O(1) validated cache hit skips the 4096-step hash-bucket traversal while
        // still detecting node/table mutations immediately.
        if (s_cache.handle >= 0x100000u && s_cache.game == g_game && s_cache.gs == gs &&
            s_cache.unit == unit && s_cache.id == id && s_cache.node >= 0x10000u) {
            const auto table = Read<uintptr_t>(gs + 0x19C);
            if (table >= 0x10000u && Read<DWORD>(s_cache.node) == id &&
                Read<DWORD>(s_cache.node + 0x18) == s_cache.handle) {
                const uint64_t entryOff = static_cast<uint64_t>(s_cache.handle - 0x100000u) * 12ull + 4ull;
                if (entryOff + sizeof(uintptr_t) <= 0xFFFFFFFFull - static_cast<uint64_t>(table) &&
                    Read<uintptr_t>(table + static_cast<uintptr_t>(entryOff)) == unit) {
                    return s_cache.handle;
                }
            }
            s_cache = {};
        }
        const DWORD mask = Read<DWORD>(gs + 0x1C8);
        if (mask == 0xFFFFFFFFu) return 0;
        const auto buckets = Read<uintptr_t>(gs + 0x1C0);
        if (buckets < 0x10000u) return 0;
        const uint64_t bucketOff = static_cast<uint64_t>(mask & id) * 12ull;
        if (bucketOff + 12ull > 0xFFFFFFFFull - static_cast<uint64_t>(buckets)) return 0;
        const auto bucket = buckets + static_cast<uintptr_t>(bucketOff);
        const auto linkOffset = Read<uintptr_t>(bucket);
        const uintptr_t sentinelHead = ~bucket;
        const uintptr_t sentinelTail = ~(bucket + 4u);
        uintptr_t node = Read<uintptr_t>(bucket + 8);
        for (int guard = 0; guard < 4096 && node >= 0x10000u && (node & 3u) == 0u &&
            node != sentinelHead && node != sentinelTail; ++guard) {
            if (Read<DWORD>(node) == id) {
                const DWORD h = Read<DWORD>(node + 0x18);
                const auto table = Read<uintptr_t>(gs + 0x19C);
                if (table < 0x10000u || h < 0x100000u) return 0;
                const uint64_t entryOff = static_cast<uint64_t>(h - 0x100000u) * 12ull + 4ull;
                if (entryOff + sizeof(uintptr_t) > 0xFFFFFFFFull - static_cast<uint64_t>(table)) return 0;
                if (Read<uintptr_t>(table + static_cast<uintptr_t>(entryOff)) == unit) {
                    s_cache = { g_game, gs, unit, node, id, h };
                    return h;
                }
                return 0;
            }
            const uintptr_t nextAddr = node + linkOffset + 4u;
            if (nextAddr < 0x10000u) break;
            node = Read<uintptr_t>(nextAddr);
        }
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        s_cache = {};
        return 0;
    }
}

bool GatherUnit(Snapshot& s, uintptr_t u) {
    std::memset(&s, 0, sizeof(s));
    __try {
        if (!g_game || !u) return false;
        const auto node = Call0(kNodeLookup, Read<DWORD>(u + 0xC), Read<DWORD>(u + 0x10));
        if (!node || Read<DWORD>(node + 0xC) != 0x2B61676C || Read<DWORD>(node + 0x20) != 0) return false;
        s.unit = u;
        s.typeId = Read<DWORD>(u + 0x30);
        s.userData = Read<DWORD>(u + 0x27C);
        s.hero = static_cast<unsigned>(Read<BYTE>(u + 0x33) - 'A') <= 25 && !(Read<DWORD>(u + 0x5C) & 0x40000000);
        if (!s.hero && !g_settings.allUnits) return false;
        s.name = reinterpret_cast<const char*>(Call0(kTypeName, s.typeId, 0));
        float value = 0;
        float* out[4] = { &s.life, &s.maxLife, &s.mana, &s.maxMana };
        for (int i = 0; i < 4; ++i) {
            value = 0;
            Call2(kUnitState, u, reinterpret_cast<uintptr_t>(&value), i);
            *out[i] = value;
        }
        s.level = static_cast<int>(Call0(s.hero ? kHeroLevel : kUnitLevel, u));
        if (g_settings.debug || g_settings.style == 2) {
            float buf[3]{};
            const auto vt = Read<uintptr_t>(u);
            const auto p = reinterpret_cast<Fast1>(Read<uintptr_t>(vt + 0xB8))(u, 0, reinterpret_cast<uintptr_t>(buf));
            if (p) Call0(kPosFinish, p);
            s.x = buf[0]; s.y = buf[1];
            s.handle = HandleOf(u);
        }
        const auto owner = Call0(kOwner, u);
        if (owner) {
            s.ownerSlot = PlayerId(owner);
            s.owner = reinterpret_cast<const char*>(Call1(kPlayerName, owner, 1));
            s.resources = true;
            s.gold = PlayerState(owner, 1) / 10; s.lumber = PlayerState(owner, 2) / 10;
            s.foodCap = PlayerState(owner, 4); s.food = PlayerState(owner, 5);
        }
        // Copy strings out while still protected; caller converts immediately on the same thread.
        s.valid = true;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool Gather(Snapshot& s) {
    uintptr_t u = 0;
    __try {
        if (!g_game) return false;
        const auto ui = Read<uintptr_t>(g_game + kGameUi);
        const auto a = ui ? Read<uintptr_t>(ui + 0x3BC) : 0;
        if (a) u = Read<uintptr_t>(a + 0x244);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    return GatherUnit(s, u);
}

std::wstring Wide(const char* utf8) {
    if (!utf8 || !*utf8) return L"";
    wchar_t buf[256]{};
    return MultiByteToWideChar(CP_UTF8, 0, utf8, -1, buf, 255) > 0 ? std::wstring(buf) : L"?";
}
std::wstring Wide(const std::string& s) { return Wide(s.c_str()); }
std::wstring Int(long long v) { return std::to_wstring(v); }
