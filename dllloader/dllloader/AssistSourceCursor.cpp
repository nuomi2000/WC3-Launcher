#include "AssistSourceCursor.h"
#include "AssistSourceWindow.h"
#include "AssistSourceCommon.h"
#include "AssistSourceModel.h"
#include "AssistSourceAspectRatio.h"

namespace WfeSourceCursor {
namespace {
using namespace WfeSource;
using Matrix = WfeSourceModel::Matrix;
struct Target { uintptr_t root = 0, cursor = 0, slot = 0, model = 0, vtable = 0, matrix = 0; };
struct Written { Target target; Matrix input{}, value{}; float scale = 0; };
struct Host {
    decltype(&GetCurrentThreadId) thread = GetCurrentThreadId;
    HWND (*window)() = WfeSourceWindow::GameWindow;
    decltype(&MonitorFromWindow) monitor = MonitorFromWindow;
    decltype(&GetMonitorInfoW) info = GetMonitorInfoW;
    decltype(&GetTickCount) tick = GetTickCount;
} g_host;
GameImage g_image; WfeSettings g_settings; std::array<Written, 2> g_written{};
DWORD g_thread = 0; bool g_initialized = false;
constexpr const char* kSigErr = "Source cursor instructions do not match 1.27a";

bool Owner() { return g_initialized && g_thread && g_host.thread() == g_thread; }
float Scale(uint32_t ratio) { return ratio == 3 || ratio == 4 ? 0.5f : 0.75f; }
bool Transform(const Matrix& input, float scale, Matrix& output) { return WfeSourceModel::ScaleX(input, scale, output); }
bool Same(const Target& a, const Target& b) {
    return std::tie(a.root, a.cursor, a.slot, a.model, a.vtable, a.matrix) == std::tie(b.root, b.cursor, b.slot, b.model, b.vtable, b.matrix);
}
Target Discover(uintptr_t root, const Written* written = nullptr, const Written* peer = nullptr) {
    if (!Sig::VtableIn(g_image, Game::Ptr(root, 0), { 0x97C3F8, 0x98C3EC, 0x95C768 }) || !Game::Ptr(root, 0x16C) || Game::U32(root, 0xB8) != 9) return {};
    const auto cursor = Game::Ptr(root, 0x16C);
    if (!Game::U32(cursor, 0x174) || Game::Ptr(cursor, 0) != g_image.Address(0x95D0BC) || Game::Ptr(cursor, 0x44) != cursor || Game::U32(cursor, 0xB8) != 9) return {};
    if (written || peer) {
        const auto array = Game::Ptr(cursor, 0x178), model = array ? Game::Ptr(array, 0) : 0, vt = model ? Game::Ptr(model, 0) : 0;
        const auto offset = WfeSourceModel::MatrixOffset(g_image, vt);
        if (!offset) return {};
        const Target candidate{ root, cursor, array, model, vt, Memory::Add(model, offset) };
        if ((written && written->target.matrix && Same(candidate, written->target)) ||
            (peer && peer->target.matrix && Same(candidate, peer->target))) return candidate;
    }
    const auto target = WfeSourceModel::Discover(g_image, cursor);
    return target.matrix ? Target{ root, cursor, target.array, target.model, target.vtable, target.matrix } : Target{};
}
void Restore(Written& written) {
    const auto target = written.target;
    if (target.matrix && Owner() &&
        (target.root == Game::Global(g_image, 0xBE5384) || target.root == Game::Global(g_image, 0xBE6350)) &&
        Same(target, Discover(target.root))) {
        Matrix current{};
        if (Memory::FastRead(target.matrix, current) && current == written.value) Memory::FastWrite(target.matrix, written.input);
    }
    written = {};
}
void Apply(uintptr_t root, Written& written, const Written& peer, float scale) {
    const auto target = Discover(root, &written, &peer); Matrix current{};
    if (!target.matrix || !Memory::FastRead(target.matrix, current)) { written = {}; return; }
    Matrix input = current, result{};
    for (const Written* src : std::array<const Written*, 2>{ &written, &peer }) {
        if (src->target.model == target.model && src->target.vtable == target.vtable && src->target.matrix == target.matrix && current == src->value) {
            if (scale == src->scale) { written = { target, src->input, src->value, scale }; return; }
            input = src->input; break;
        }
    }
    const Written verifiedHint{ target, {}, {}, 0 };
    if (Transform(input, scale, result) && Owner() && Same(target, Discover(root, &verifiedHint, &peer)) && Memory::FastWrite(target.matrix, result))
        written = { target, input, result, scale };
}
bool Signatures(const GameImage& image) {
    return Sig::CodePtr(image, 0x2C0945, {0xA1}, 0xBE5384) && Sig::CodePtr(image, 0x34F3C8, {0xA1}, 0xBE6350) &&
        Sig::CodePtr(image, 0x2A7905, {0xC7,6}, 0x97C3F8) && Sig::CodePtr(image, 0xC9670, {0xC7,6}, 0x95D0BC);
}
void Reset() { g_initialized = false; g_image = {}; g_settings = {}; g_written = {}; g_thread = 0; }
}
const char* Initialize(const WfeSettings& settings, const GameImage& image) {
    if (!settings.Valid()) return "Invalid source cursor settings";
    if (g_initialized) return Owner() ? nullptr : "Source cursor requires the owning render thread";
    if (!image.base) return settings.InterfaceSlimCursor ? kSigErr : nullptr;
    if (settings.InterfaceSlimCursor && !Signatures(image)) return kSigErr;
    if (const auto error = WfeSourceAspectRatio::Initialize()) return error;
    g_image = image; g_settings = settings; g_thread = g_host.thread(); g_initialized = true;
    Hooks::OnRollback(Reset); return nullptr;
}
bool CanReload() { return Owner(); }
const char* PrepareReload(const WfeSettings& settings) {
    return !CanReload() ? "Source cursor requires the owning render thread" : settings.InterfaceSlimCursor && !Signatures(g_image) ? kSigErr : nullptr;
}
void PublishSettings(WfeSettings& settings) noexcept { using std::swap; swap(g_settings, settings); }
void Leaving() { if (Owner()) g_written = {}; }
void Retire(uintptr_t body) {
    if (Owner()) for (auto& w : g_written) if (Memory::Add(w.target.root, 0xB4) == body || Memory::Add(w.target.cursor, 0xB4) == body) w = {};
}
void Pulse() {
    if (!Owner()) return;
    if (!g_settings.InterfaceSlimCursor) { for (auto& w : g_written) Restore(w); return; }
    int ratio = 0;
    if (!WfeSourceAspectRatio::Read(g_settings, ratio, Owner, { g_host.window, g_host.monitor, g_host.info, g_host.tick }) || !Owner()) return;
    const auto menu = Game::Global(g_image, 0xBE5384), game = Game::Global(g_image, 0xBE6350);
    Apply(menu, g_written[0], g_written[1], Scale(ratio));
    if (game != menu) Apply(game, g_written[1], g_written[0], Scale(ratio)); else g_written[1] = {};
}
}
