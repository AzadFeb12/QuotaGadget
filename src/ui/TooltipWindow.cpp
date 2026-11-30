#include "TooltipWindow.h"
#include <algorithm>
#include <cmath>

namespace qg {
namespace {

constexpr wchar_t tooltipClass[] = L"QuotaGadget.Tooltip";

Layout tooltipLayout(const std::wstring& text, bool light, float maxWidth, float maxHeight) {
    Layout result;
    result.light = light;
    result.cornerRadius = 9;
    result.width = std::min(520.0f, maxWidth);
    float y = 7;
    size_t longest = 0;
    for (size_t start = 0; start < text.size() && y + 25 < maxHeight;) {
        const auto end = text.find(L'\n', start);
        const auto line = text.substr(start, end == text.npos ? text.npos : end - start);
        Item item;
        item.mark = Mark::Text;
        item.ink = start == 0 ? Ink::Primary : Ink::SecondaryText;
        item.size = start == 0 ? 13.0f : 12.0f;
        item.bold = start == 0;
        item.text = line;
        item.rect = {10, y, result.width - 20, 20};
        result.items.push_back(std::move(item));
        longest = std::max(longest, line.size());
        y += 20;
        if (end == text.npos) break;
        start = end + 1;
    }
    result.width = std::min(result.width, std::max(180.0f, 24 + static_cast<float>(longest) * 7.4f));
    for (auto& item : result.items) item.rect.w = result.width - 20;
    result.height = y + 7;
    return result;
}

} // namespace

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

void TooltipWindow::show(HWND owner, POINT anchor, UINT dpi, bool light, const std::wstring& text) {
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
    auto layout = tooltipLayout(text, light, (work.right - work.left) / scale, (work.bottom - work.top) / scale);
    const auto width = static_cast<LONG>(std::ceil(layout.width * scale));
    const auto height = static_cast<LONG>(std::ceil(layout.height * scale));
    const auto x = std::clamp(anchor.x, work.left, std::max(work.left, work.right - width));
    const auto y = std::clamp(anchor.y + height <= work.bottom ? anchor.y : anchor.y - height - 24, work.top,
                              std::max(work.top, work.bottom - height));
    applyFramelessChrome(window, light);
    SetWindowPos(window, HWND_TOPMOST, x, y, width, height, SWP_NOACTIVATE | SWP_NOREDRAW);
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
