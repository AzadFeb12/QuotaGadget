#ifdef __APPLE__
#include "mac/RendererMac.h"
#else
#include "TooltipWindow.h"
#endif
#include <algorithm>
#include <cmath>

namespace qg {
namespace {

#ifdef __APPLE__
// Convert screen coordinates once, then use the same work-area placement as Windows.
struct Edges { CGFloat left, top, right, bottom; };
struct Extent { CGFloat cx, cy; };
Edges edges(CGRect r) {
    return {CGRectGetMinX(r), -CGRectGetMaxY(r), CGRectGetMaxX(r), -CGRectGetMinY(r)};
}
enum class TooltipPlacement { SideWing, HorizontalBar, Pointer };
#else
constexpr wchar_t tooltipClass[] = L"QuotaGadget.Tooltip";
#endif

} // namespace

#ifdef __APPLE__
Layout makeMacTooltipLayout(std::wstring_view text, bool light, float maxWidth, float maxHeight) {
    const auto textWidth = [](const Item& item) { return static_cast<float>(measureMacText(item, 65536).width); };
    const auto textHeight = [](const Item& item, float w) { return static_cast<float>(measureMacText(item, w).height); };
#else
Layout makeTooltipLayout(Surface& surface, std::wstring_view text, bool light, float maxWidth, float maxHeight) {
    const auto textWidth = [&](const Item& item) { return surface.measureText(item).widthIncludingTrailingWhitespace; };
    const auto textHeight = [&](const Item& item, float w) { return surface.measureText(item, w).height; };
#endif
    Layout result;
    result.light = light;
    result.cornerRadius = 9;
    constexpr float inset = 10;
    constexpr float padding = 6;
    float widest = 0;
    for (size_t start = 0; start < text.size();) {
        const auto end = text.find(L'\n', start);
        const auto line = text.substr(start, end == text.npos ? text.npos : end - start);
        Item item;
        item.mark = Mark::Text;
        item.ink = start == 0 ? Ink::Primary : Ink::SecondaryText;
        item.size = start == 0 ? 12.0f : 11.5f;
        item.bold = start == 0;
        item.text = line;
        item.rect.w = textWidth(item);
        widest = std::max(widest, item.rect.w);
        result.items.push_back(std::move(item));
        if (end == text.npos) break;
        start = end + 1;
    }
    result.width = std::min({maxWidth, 258.0f, std::max(44.0f, std::ceil(widest) + inset * 2)});
    const auto width = std::max(1.0f, result.width - inset * 2);
    float y = padding;
    size_t count = 0;
    for (auto& item : result.items) {
        item.wrap = item.rect.w > width;
        const auto height = item.wrap ? std::max(18.0f, std::ceil(textHeight(item, width)) + 2) : 18.0f;
        if (y + height + padding > maxHeight) break;
        item.rect = {inset, y, width, height};
        y += height;
        ++count;
    }
    while (result.items.size() > count) result.items.pop_back();
    result.height = y + padding;
    return result;
}

#ifdef __APPLE__
static CGPoint tooltipOrigin(Edges owner, Edges work, CGPoint anchor, Extent size, CGFloat gap,
                             TooltipPlacement placement) {
#else
POINT tooltipOrigin(RECT owner, RECT work, POINT anchor, SIZE size, LONG gap, TooltipPlacement placement) {
#endif
    const bool pointer = placement == TooltipPlacement::Pointer;
    const bool inwardLeft = !pointer && owner.left - work.left > work.right - owner.right;
    auto x = pointer ? anchor.x : inwardLeft ? owner.right - size.cx : owner.left;
    const auto maxX = work.right - size.cx, maxY = work.bottom - size.cy;
    const auto below = owner.bottom + gap;
    auto y = below <= maxY ? below : owner.top - gap - size.cy;
    if (placement != TooltipPlacement::HorizontalBar) {
        const auto left = owner.left - gap - size.cx, right = owner.right + gap;
        const bool useLeft = left >= work.left && (inwardLeft || right > maxX);
        if (useLeft || right <= maxX) {
            x = useLeft ? left : right;
            y = pointer ? anchor.y : owner.top;
        }
    }
    return {std::clamp(x, work.left, std::max(work.left, maxX)),
            std::clamp(y, work.top, std::max(work.top, maxY))};
}

#ifdef __APPLE__
CGPoint macTooltipOrigin(CGRect owner, CGRect visibleFrame, CGSize tooltip, bool compact) {
    auto p = tooltipOrigin(edges(owner), edges(visibleFrame), {}, {tooltip.width, tooltip.height}, 8,
                           compact ? TooltipPlacement::HorizontalBar : TooltipPlacement::SideWing);
    return {p.x, -p.y - tooltip.height};
}
#else
TooltipWindow::~TooltipWindow() {
    if (window && IsWindow(window)) DestroyWindow(window);
}

LRESULT CALLBACK TooltipWindow::windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_NCHITTEST) return HTTRANSPARENT;
    if (message == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (message == WM_ERASEBKGND) return 1;
    if (message == WM_PAINT) {
        PAINTSTRUCT paint;
        BeginPaint(window, &paint);
        EndPaint(window, &paint);
        return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

void TooltipWindow::show(HWND owner, POINT anchor, UINT dpi, bool light, std::wstring_view text,
                         TooltipPlacement placement) {
    if (text.empty()) {
        hide();
        return;
    }
    if (!window) {
        window = createFramelessPopup(owner, tooltipClass, windowProc,
                                      WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT, {0, 0, 1, 1});
        if (!window) return;
    }

    MONITORINFO monitor;
    monitor.cbSize = sizeof(monitor);
    const bool pointer = placement == TooltipPlacement::Pointer;
    const auto display = pointer ? MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST)
                                 : MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST);
    RECT bounds;
    if (!GetWindowRect(owner, &bounds) || !GetMonitorInfoW(display, &monitor)) return;
    const auto& work = monitor.rcWork;
    if (showing && light == lightTheme && dpi == shownDpi && text == shownText && placement == shownPlacement &&
        EqualRect(&bounds, &shownOwner) && EqualRect(&work, &shownWork))
        return;

    const auto scale = static_cast<float>(dpi) / 96.0f;
    const auto layout = makeTooltipLayout(surface, text, light, (work.right - work.left) / scale,
                                          (work.bottom - work.top) / scale);
    const SIZE size{static_cast<LONG>(std::ceil(layout.width * scale)), static_cast<LONG>(std::ceil(layout.height * scale))};
    const auto gap = static_cast<LONG>((dpi * (pointer ? 6 : 8) + 95) / 96);
    const auto origin = tooltipOrigin(bounds, work, anchor, size, gap, placement);
    if (!showing || light != lightTheme) applyFramelessChrome(window, light);
    if (!SetWindowPos(window, HWND_TOPMOST, origin.x, origin.y, size.cx, size.cy, SWP_NOACTIVATE | SWP_NOREDRAW))
        return;
    if (!surface.paint(window, layout, dpi, true)) {
        hide();
        return;
    }
    if (!showing) ShowWindow(window, SW_SHOWNOACTIVATE);
    showing = true;
    shownText = text;
    shownDpi = dpi;
    lightTheme = light;
    shownPlacement = placement;
    shownOwner = bounds;
    shownWork = work;
}

void TooltipWindow::hide() {
    if (showing) ShowWindow(window, SW_HIDE);
    showing = false;
    shownText.clear();
}

#endif
} // namespace qg
