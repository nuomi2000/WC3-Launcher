#pragma once
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

// No game memory or window access here: formatting, wrapping and positioning can
// be verified independently and the same renderer is used by the in-game panel.
namespace UnitInfo {
struct Line { std::wstring text; COLORREF color; };
struct Row {
    std::vector<Line> segments;
    bool separator = false;
    bool bar = false;
    double ratio = 0;
    COLORREF barColor = 0;
};
struct PlacedText { std::wstring text; COLORREF color; int x, y; };
struct PlacedBar { int y; double ratio; COLORREF color; };
struct PanelLayout {
    std::vector<PlacedText> text;
    std::vector<PlacedBar> bars;
    std::vector<int> separators;
    int width = 0, height = 0, padding = 10;
    bool truncated = false;
};
inline COLORREF Rgb(uint32_t argb) { return RGB((argb >> 16) & 0xFF, (argb >> 8) & 0xFF, argb & 0xFF); }
inline std::wstring FormatValue(double value, int style) {
    if (!std::isfinite(value)) return L"—";
    if (std::abs(value) < 0.0005) value = 0;
    wchar_t buffer[96]{};
    const double magnitude = std::abs(value);
    if (style == 1 && magnitude >= 99999999.5) {
        swprintf_s(buffer, L"%.2f億", value / 100000000.0);
    } else if (style == 1 && magnitude >= 9999.995) {
        swprintf_s(buffer, L"%.2f萬", value / 10000.0);
    } else if (magnitude >= 1e15) {
        swprintf_s(buffer, L"%.3e", value);
    } else {
        swprintf_s(buffer, style == 2 ? L"%.3f" : L"%.2f", value);
    }
    return buffer;
}
inline std::wstring Hex(DWORD value) { wchar_t b[16]; swprintf_s(b, L"0x%08X", value); return b; }
inline double Ratio(double value, double max) {
    return std::isfinite(value) && std::isfinite(max) && max > 0
        ? (std::clamp)(value / max, 0.0, 1.0) : 0.0;
}
inline std::vector<Line> GameText(const std::wstring& text, COLORREF base) {
    std::vector<Line> result;
    COLORREF color = base;
    std::wstring part;
    auto flush = [&]() { if (!part.empty()) { result.push_back({ part, color }); part.clear(); } };
    for (size_t i = 0; i < text.size();) {
        if (text.compare(i, 2, L"|c") == 0 && i + 10 <= text.size()) {
            uint32_t argb = 0;
            bool valid = true;
            for (size_t j = i + 2; j < i + 10; ++j) {
                const wchar_t c = text[j];
                const int digit = c >= L'0' && c <= L'9' ? c - L'0' :
                    c >= L'a' && c <= L'f' ? c - L'a' + 10 : c >= L'A' && c <= L'F' ? c - L'A' + 10 : -1;
                if (digit < 0) { valid = false; break; }
                argb = (argb << 4) | digit;
            }
            if (valid) { flush(); color = Rgb(argb); i += 10; continue; }
        }
        if (text.compare(i, 2, L"|r") == 0) { flush(); color = base; i += 2; continue; }
        if (text.compare(i, 2, L"||") == 0) { part += L'|'; i += 2; continue; }
        // Names may contain map-provided controls; never allow extra panel lines.
        part += text[i] == L'\r' || text[i] == L'\n' || text[i] == L'\t' ? L' ' : text[i];
        ++i;
    }
    flush();
    return result;
}
inline PanelLayout LayoutPanel(HDC dc, const std::vector<Row>& rows, int maxWidth, int maxHeight, double scale) {
    PanelLayout layout;
    layout.padding = (std::max)(2, static_cast<int>(10 * scale));
    const int pad = layout.padding;
    maxWidth = (std::max)(2 * pad + 1, maxWidth);
    TEXTMETRICW metrics{}; GetTextMetricsW(dc, &metrics);
    const int lineHeight = (std::max)(1L, metrics.tmHeight) + (std::max)(2, static_cast<int>(3 * scale));
    const int contentWidth = maxWidth - pad * 2;
    int y = pad, usedWidth = (std::min)(static_cast<int>(210 * scale), contentWidth);
    const int bottom = (std::max)(pad, maxHeight - pad - lineHeight);
    for (const auto& row : rows) {
        if (row.separator) {
            if (y + 8 > bottom) { layout.truncated = true; break; }
            layout.separators.push_back(y + 2); y += 8;
        }
        int x = pad;
        for (const auto& seg : row.segments) {
            size_t offset = 0;
            while (offset < seg.text.size()) {
                if (y > bottom) { layout.truncated = true; break; }
                const int remaining = static_cast<int>(seg.text.size() - offset);
                int fit = 0; SIZE size{};
                GetTextExtentExPointW(dc, seg.text.c_str() + offset, remaining, contentWidth - (x - pad), &fit, nullptr, &size);
                if (!fit && x != pad) { x = pad; y += lineHeight; continue; }
                if (!fit) fit = 1;
                // Do not split a UTF-16 surrogate pair at the wrap boundary.
                if (fit < remaining && seg.text[offset + fit - 1] >= 0xD800 && seg.text[offset + fit - 1] <= 0xDBFF) {
                    if (fit == 1 && x != pad) { x = pad; y += lineHeight; continue; }
                    fit += fit == 1 ? 1 : -1;
                }
                std::wstring part = seg.text.substr(offset, fit);
                GetTextExtentPoint32W(dc, part.c_str(), static_cast<int>(part.size()), &size);
                layout.text.push_back({ std::move(part), seg.color, x, y });
                x += size.cx; usedWidth = (std::max)(usedWidth, (std::min)(contentWidth, x - pad));
                offset += fit;
                if (offset < seg.text.size()) { x = pad; y += lineHeight; }
            }
            if (layout.truncated) break;
        }
        if (layout.truncated) break;
        y += lineHeight;
        if (row.bar && y + 7 <= maxHeight - pad) { layout.bars.push_back({ y, row.ratio, row.barColor }); y += 7; }
    }
    if (layout.truncated) {
        // Reserve a clear final indicator instead of silently placing text off-screen.
        const int footer = (std::max)(pad, maxHeight - pad - lineHeight);
        layout.text.erase(std::remove_if(layout.text.begin(), layout.text.end(),
            [=](const PlacedText& p) { return p.y >= footer; }), layout.text.end());
        layout.bars.erase(std::remove_if(layout.bars.begin(), layout.bars.end(),
            [=](const PlacedBar& p) { return p.y >= footer; }), layout.bars.end());
        layout.separators.erase(std::remove_if(layout.separators.begin(), layout.separators.end(),
            [=](int value) { return value >= footer; }), layout.separators.end());
        layout.text.push_back({ L"…", RGB(190, 198, 205), pad, footer });
        y = footer + lineHeight;
    }
    layout.width = (std::min)(maxWidth, usedWidth + 2 * pad);
    layout.height = (std::min)(maxHeight, y + pad);
    return layout;
}
inline POINT PanelPosition(RECT bounds, POINT cursor, int width, int height, int position) {
    const int pad = 8;
    POINT p{ bounds.left + 12, bounds.top + 48 };
    if (position == 0) {
        p = { cursor.x + 18, cursor.y + 22 };
        if (p.x + width > bounds.right - pad) p.x = cursor.x - width - 12;
        if (p.y + height > bounds.bottom - pad) p.y = cursor.y - height - 12;
    }
    p.x = (std::clamp)(p.x, bounds.left + pad, (std::max)(bounds.left + pad, bounds.right - width - pad));
    p.y = (std::clamp)(p.y, bounds.top + pad, (std::max)(bounds.top + pad, bounds.bottom - height - pad));
    return p;
}
inline void PaintPanel(HDC dc, const PanelLayout& layout) {
    const auto dcBrush = static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
    const auto dcPen = static_cast<HPEN>(GetStockObject(DC_PEN));
    auto oldBrush = SelectObject(dc, dcBrush), oldPen = SelectObject(dc, dcPen);
    SetDCBrushColor(dc, RGB(18, 23, 30));
    SetDCPenColor(dc, RGB(172, 145, 75));
    RoundRect(dc, 0, 0, layout.width, layout.height, 10, 10);
    SelectObject(dc, oldBrush); SelectObject(dc, oldPen);
    SetBkMode(dc, TRANSPARENT);
    if (!layout.separators.empty()) {
        SetDCBrushColor(dc, RGB(51, 61, 71));
        for (int y : layout.separators) {
            RECT rc{ layout.padding, y, layout.width - layout.padding, y + 1 };
            FillRect(dc, &rc, dcBrush);
        }
    }
    if (!layout.bars.empty()) {
        for (const auto& bar : layout.bars) {
            RECT rc{ layout.padding, bar.y, layout.width - layout.padding, bar.y + 3 };
            SetDCBrushColor(dc, RGB(42, 50, 59));
            FillRect(dc, &rc, dcBrush);
            rc.right = rc.left + static_cast<int>((rc.right - rc.left) * bar.ratio);
            SetDCBrushColor(dc, bar.color);
            FillRect(dc, &rc, dcBrush);
        }
    }
    for (const auto& text : layout.text) {
        SetTextColor(dc, text.color);
        TextOutW(dc, text.x, text.y, text.text.c_str(), static_cast<int>(text.text.size()));
    }
}
} // namespace UnitInfo
