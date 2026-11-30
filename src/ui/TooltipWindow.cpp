#include "TooltipWindow.h"
#include <algorithm>
#include <cmath>

namespace qg {
namespace {

constexpr wchar_t tooltipClass[] = L"QuotaGadget.Tooltip";

} // namespace

Layout makeTooltipLayout(Surface& surface, std::wstring_view text, bool light, float maxWidth, float maxHeight) {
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
        item.rect.w = surface.measureText(item).widthIncludingTrailingWhitespace;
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
        const auto height =
            item.wrap ? std::max(18.0f, std::ceil(surface.measureText(item, width).height) + 2) : 18.0f;
        if (y + height + padding > maxHeight) break;
        item.rect = {inset, y, width, height};
        y += height;
        ++count;
    }
    while (result.items.size() > count) result.items.pop_back();
    result.height = y + padding;
    return result;
}

POINT tooltipOrigin(RECT owner, RECT work, POINT anchor, SIZE size, LONG gap) {
    const auto clampX = [&](LONG x) {
        return std::clamp(x, work.left, std::max(work.left, work.right - size.cx));
    };
    const auto clampY = [&](LONG y) { return std::clamp(y, work.top, std::max(work.top, work.bottom - size.cy)); };
    if (owner.right + gap + size.cx <= work.right) return {owner.right + gap, clampY(anchor.y)};
    if (owner.left - gap - size.cx >= work.left) return {owner.left - gap - size.cx, clampY(anchor.y)};
    if (owner.bottom + gap + size.cy <= work.bottom) return {clampX(anchor.x), owner.bottom + gap};
    return {clampX(anchor.x), clampY(owner.top - gap - size.cy)};
}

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

void TooltipWindow::show(HWND owner, POINT anchor, UINT dpi, bool light, std::wstring_view text) {
    if (text.empty()) {
        hide();
        return;
    }
    if (showing && light == lightTheme && dpi == shownDpi && text == shownText) return;
    if (!window) {
        WNDCLASSW type{};
        type.hInstance = GetModuleHandleW(nullptr);
        type.lpfnWndProc = windowProc;
        type.lpszClassName = tooltipClass;
        if (!RegisterClassW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return;
        window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT |
                                     WS_EX_NOREDIRECTIONBITMAP,
                                 tooltipClass, L"", WS_POPUP, 0, 0, 1, 1, owner, nullptr, type.hInstance, nullptr);
        if (!window) return;
    }

    MONITORINFO monitor{sizeof(monitor), {}, {}, 0};
    if (!GetMonitorInfoW(MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST), &monitor)) return;
    const auto work = monitor.rcWork;
    const auto scale = static_cast<float>(dpi) / 96.0f;
    auto layout = makeTooltipLayout(surface, text, light, (work.right - work.left) / scale,
                                    (work.bottom - work.top) / scale);
    const auto width = static_cast<LONG>(std::ceil(layout.width * scale));
    const auto height = static_cast<LONG>(std::ceil(layout.height * scale));
    RECT bounds{};
    if (!GetWindowRect(owner, &bounds)) return;
    const auto origin =
        tooltipOrigin(bounds, work, anchor, {width, height}, static_cast<LONG>(std::ceil(6 * scale)));
    applyFramelessChrome(window, light);
    SetWindowPos(window, HWND_TOPMOST, origin.x, origin.y, width, height, SWP_NOACTIVATE | SWP_NOREDRAW);
    if (!surface.paint(window, layout, dpi, true)) {
        hide();
        return;
    }
    ShowWindow(window, SW_SHOWNOACTIVATE);
    showing = true;
    shownText = text;
    shownDpi = dpi;
    lightTheme = light;
}

void TooltipWindow::hide() {
    if (showing) ShowWindow(window, SW_HIDE);
    showing = false;
    shownText.clear();
}

} // namespace qg
