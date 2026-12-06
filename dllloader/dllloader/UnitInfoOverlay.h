// ---------------- overlay window ----------------
LRESULT CALLBACK OverlayProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_PAINT) { ValidateRect(hwnd, nullptr); return 0; }
    if (msg == WM_NCHITTEST) return HTTRANSPARENT;
    if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    return DefWindowProcW(hwnd, msg, w, l);
}

bool EnsureOverlay() {
    if (g_overlay) return true;
    const HINSTANCE inst = reinterpret_cast<HINSTANCE>(&__ImageBase);
    WNDCLASSW wc{}; wc.lpfnWndProc = OverlayProc; wc.hInstance = inst; wc.lpszClassName = L"War3LauncherUnitInfo";
    RegisterClassW(&wc);
    g_overlay = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        wc.lpszClassName, L"", WS_POPUP, 0, 0, 10, 10, g_gameWnd, nullptr, inst, nullptr);
    return g_overlay != nullptr;
}

POINT g_lastLocation{ -32768, -32768 };

void HideOverlay() { if (g_overlay && IsWindowVisible(g_overlay)) ShowWindow(g_overlay, SW_HIDE); g_renderedKey.clear(); g_lastLocation = { -32768, -32768 }; }

void ResetSurface() {
    if (g_surface) {
        SelectObject(g_surface, g_oldBitmap);
        DeleteObject(g_bitmap); DeleteDC(g_surface);
    }
    g_surface = nullptr; g_bitmap = nullptr; g_pixels = nullptr; g_oldBitmap = nullptr;
    if (g_shape) DeleteObject(g_shape);
    g_shape = nullptr; g_surfaceSize = {};
    g_clipMask.clear();
}

bool RenderSurface(const PanelLayout& layout) {
    if (!g_surface || g_surfaceSize.cx != layout.width || g_surfaceSize.cy != layout.height) {
        ResetSurface();
        g_surface = CreateCompatibleDC(nullptr);
        if (!g_surface) return false;
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = layout.width; info.bmiHeader.biHeight = -layout.height;
        info.bmiHeader.biPlanes = 1; info.bmiHeader.biBitCount = 32; info.bmiHeader.biCompression = BI_RGB;
        g_bitmap = CreateDIBSection(g_surface, &info, DIB_RGB_COLORS, reinterpret_cast<void**>(&g_pixels), nullptr, 0);
        if (!g_bitmap) { DeleteDC(g_surface); g_surface = nullptr; return false; }
        g_oldBitmap = SelectObject(g_surface, g_bitmap);
        g_shape = CreateRoundRectRgn(0, 0, layout.width, layout.height, 10, 10);
        if (!g_shape) { ResetSurface(); return false; }
        const DWORD bytes = GetRegionData(g_shape, 0, nullptr);
        if (!bytes) { ResetSurface(); return false; }
        std::vector<BYTE> data(bytes);
        auto region = reinterpret_cast<RGNDATA*>(data.data());
        const BOOL ok = GetRegionData(g_shape, bytes, region);
        DeleteObject(g_shape); g_shape = nullptr;
        if (!ok || bytes < sizeof(RGNDATAHEADER) || layout.width <= 0 || layout.height <= 0) {
            ResetSurface();
            return false;
        }
        g_clipMask.assign(static_cast<size_t>(layout.width) * static_cast<size_t>(layout.height), 0);
        const size_t maxRects = (bytes - sizeof(RGNDATAHEADER)) / sizeof(RECT);
        const DWORD rectCount = (std::min)(region->rdh.nCount, static_cast<DWORD>(maxRects));
        const auto rectangles = reinterpret_cast<const RECT*>(region->Buffer);
        for (DWORD i = 0; i < rectCount; ++i) {
            const auto& r = rectangles[i];
            const int left = (std::clamp)(static_cast<int>(r.left), 0, layout.width);
            const int right = (std::clamp)(static_cast<int>(r.right), left, layout.width);
            const int top = (std::clamp)(static_cast<int>(r.top), 0, layout.height);
            const int bottom = (std::clamp)(static_cast<int>(r.bottom), top, layout.height);
            if (right > left) {
                for (int y = top; y < bottom; ++y) {
                    std::memset(
                        g_clipMask.data() + static_cast<size_t>(y) * static_cast<size_t>(layout.width) + static_cast<size_t>(left),
                        1,
                        static_cast<size_t>(right - left));
                }
            }
        }
        g_surfaceSize = { layout.width, layout.height };
    }
    std::memset(g_pixels, 0, layout.width * layout.height * sizeof(DWORD));
    auto font = SelectObject(g_surface, g_font);
    PaintPanel(g_surface, layout);
    SelectObject(g_surface, font);
    GdiFlush();
    const DWORD background = 0x0012171E;
    const unsigned alpha = static_cast<unsigned>(g_settings.backgroundOpacity * 255 / 100);
    for (int y = 0; y < layout.height; ++y) for (int x = 0; x < layout.width; ++x) {
        auto& pixel = g_pixels[y * layout.width + x];
        if (!g_clipMask[y * layout.width + x]) { pixel = 0; continue; }
        const unsigned a = (pixel & 0xFFFFFF) == background ? alpha : 255;
        // Layered windows require premultiplied BGRA. Keep glyphs opaque, applying
        // the selected transparency to the background instead of fading all text.
        pixel = (a << 24) | (((pixel >> 16) & 255) * a / 255 << 16) |
            (((pixel >> 8) & 255) * a / 255 << 8) | ((pixel & 255) * a / 255);
    }
    return true;
}

constexpr DWORD kOverlayStructuralRefreshMs = 80u;
constexpr DWORD kOverlayStatsRefreshMs = 150u;

inline bool ShouldPaintOverlay(bool firstPaint, bool structuralChanged, bool statsChanged, DWORD elapsedMs) noexcept {
    if (firstPaint) return true;
    if (structuralChanged && elapsedMs >= kOverlayStructuralRefreshMs) return true;
    if (statsChanged && elapsedMs >= kOverlayStatsRefreshMs) return true;
    return false;
}

inline bool ShouldMoveOverlay(bool wasVisible, int position, POINT lastLocation, POINT nextLocation) noexcept {
    if (!wasVisible) return true;
    if (position == 0) {
        const int64_t dx = static_cast<int64_t>(nextLocation.x) - static_cast<int64_t>(lastLocation.x);
        const int64_t dy = static_cast<int64_t>(nextLocation.y) - static_cast<int64_t>(lastLocation.y);
        return dx <= -2 || dx >= 2 || dy <= -2 || dy >= 2;
    }
    return nextLocation.x != lastLocation.x || nextLocation.y != lastLocation.y;
}

void UpdateOverlay() {
    if (!GameForeground(g_gameWnd)) { HideOverlay(); return; }
    RECT client{};
    if (!GetClientRect(g_gameWnd, &client) || client.right < 80 || client.bottom < 80) { HideOverlay(); return; }
    POINT origin{ 0, 0 }, cursor{};
    ClientToScreen(g_gameWnd, &origin); GetCursorPos(&cursor);
    RECT bounds{ origin.x, origin.y, origin.x + client.right, origin.y + client.bottom };
    if (!PtInRect(&bounds, cursor)) { HideOverlay(); return; }
    Snapshot s;
    if (!Gather(s)) { HideOverlay(); return; }
    if (!EnsureOverlay()) return;
    const double scale = (std::clamp)((std::min)(client.right / 1280.0, client.bottom / 720.0), 0.85, 1.5);
    const int fontPixels = (std::max)(10, static_cast<int>(g_settings.fontSize * scale));
    if (fontPixels != g_fontPixels || !g_font) {
        HFONT replacement = CreateFontW(-fontPixels, 0, 0, 0, FW_MEDIUM, 0, 0, 0, DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Microsoft JhengHei UI");
        if (!replacement) { HideOverlay(); return; }
        if (g_font) DeleteObject(g_font);
        g_font = replacement; g_fontPixels = fontPixels; g_renderedKey.clear();
    }
    std::array<char, 201> nameBuf{}, ownerBuf{};
    CopyRaw(s.name, nameBuf.data(), nameBuf.size());
    CopyRaw(s.owner, ownerBuf.data(), ownerBuf.size());
    auto structuralKey = std::make_tuple(client.right, client.bottom, nameBuf, ownerBuf,
        g_settings.showBars, g_settings.backgroundOpacity, g_settings.style, g_settings.debug);
    const auto statsKey = NativeStatsKey(s);
    static decltype(structuralKey) s_lastStructuralKey{};
    static decltype(NativeStatsKey(s)) s_lastStatsKey{};
    static DWORD s_lastOverlayPaintTick = 0;
    const DWORD nowTick = GetTickCount();
    const bool firstPaint = g_renderedKey.empty();
    const bool structuralChanged = (structuralKey != s_lastStructuralKey);
    const bool statsChanged = (statsKey != s_lastStatsKey);
    const DWORD elapsed = static_cast<DWORD>(nowTick - s_lastOverlayPaintTick);
    if (ShouldPaintOverlay(firstPaint, structuralChanged, statsChanged, elapsed)) {
        const std::string rawName(nameBuf.data()), rawOwner(ownerBuf.data());
        auto rows = BuildRows(s, Wide(rawName), Wide(rawOwner));
        HDC dc = GetDC(g_overlay);
        if (!dc) { HideOverlay(); return; }
        auto oldFont = SelectObject(dc, g_font);
        auto layout = LayoutPanel(dc, rows, (std::min)(static_cast<int>(480 * scale), static_cast<int>(client.right) - 16), client.bottom - 16, scale);
        SelectObject(dc, oldFont); ReleaseDC(g_overlay, dc);
        if (!RenderSurface(layout)) { HideOverlay(); return; }
        g_rows = std::move(rows); g_layout = std::move(layout); g_renderedKey = L"1";
        s_lastStructuralKey = structuralKey;
        s_lastStatsKey = statsKey;
        s_lastOverlayPaintTick = nowTick;
        POINT location = PanelPosition(bounds, cursor, g_layout.width, g_layout.height, g_settings.position);
        POINT source{ 0, 0 }; SIZE size{ g_layout.width, g_layout.height };
        BLENDFUNCTION blend{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
        if (!UpdateLayeredWindow(g_overlay, nullptr, &location, &size, g_surface, &source, 0, &blend, ULW_ALPHA)) {
            HideOverlay(); return;
        }
        if (IsWindowVisible(g_overlay)) g_lastLocation = location;
    }
    const POINT location = PanelPosition(bounds, cursor, g_layout.width, g_layout.height, g_settings.position);
    const bool wasVisible = IsWindowVisible(g_overlay) != FALSE;
    if (ShouldMoveOverlay(wasVisible, g_settings.position, g_lastLocation, location)) {
        // Avoid HWND_TOP Z-order churning while already visible; only raise on show.
        const UINT flags = SWP_NOACTIVATE | SWP_NOSIZE | (wasVisible ? SWP_NOZORDER : SWP_SHOWWINDOW);
        SetWindowPos(g_overlay, wasVisible ? nullptr : HWND_TOP, location.x, location.y, 0, 0, flags);
        g_lastLocation = location;
    }
}
