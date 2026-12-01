#include "PopupMenuWindow.h"
#include "LayoutBuilder.h"
#include <windowsx.h>
#include <cmath>

namespace qg {
namespace {

constexpr wchar_t popupClass[] = L"QuotaGadget.PopupMenu";
constexpr float padding = 5, rowHeight = 30, labelLeft = 31, labelRight = 32;

} // namespace

Layout makePopupMenuLayout(Surface& surface, const MenuItems& items, bool light, UINT dpi, int active) {
    AppConfig config;
    View view;
    view.light = light;
    Builder menu(config, view);
    // Reserve the first item for selection so changing it leaves the rest of the layout intact.
    menu.box({}, light ? Ink::Tonal : Ink::Elevated, 7);
    menu.out.cornerRadius = 12;
    menu.out.width = 164;
    float y = padding;
    for (int i = 0; i < static_cast<int>(items.size()); ++i) {
        const auto& item = items[i];
        if (!item.label) {
            menu.region({}, Action::Surface);
            const float scale = dpi / 96.0f;
            menu.box({padding + 8, std::floor((y + 4) * scale) / scale, 0, 1 / scale}, Ink::Divider);
            y += 9;
            continue;
        }
        menu.region({padding, y, 0, rowHeight}, item.action, {}, i);
        const Rect icon{padding + 7, y, 12, rowHeight};
        switch (item.action) {
        case Action::Refresh:
            menu.add(Mark::Refresh, icon, Ink::Secondary);
            break;
        case Action::ToggleCompact:
            menu.add(item.checked ? Mark::Expand : Mark::Collapse, icon, Ink::Secondary);
            break;
        case Action::Settings:
            menu.add(Mark::Gear, icon, Ink::Secondary);
            break;
        case Action::Quit:
            menu.add(Mark::Close, icon).rgb = light ? 0xdc2626 : 0xfca5a5;
            break;
        default: break;
        }
        auto& label = menu.text({labelLeft, y, 0, rowHeight}, item.label, 16);
        if (item.destructive) label.rgb = light ? 0xdc2626 : 0xfca5a5;
        const auto width = surface.measureText(label).widthIncludingTrailingWhitespace;
        menu.out.width = std::max(menu.out.width, std::ceil(width) + labelLeft + labelRight);
        if (item.checked) {
            auto& check = menu.text({0, y, 16, rowHeight}, L"✓", 16, Ink::Accent, true, Align::Center);
            if (light) check.rgb = 0x2563eb;
        }
        y += rowHeight;
    }
    menu.out.width = std::min(menu.out.width, 176.0f);
    menu.out.height = y + padding;
    for (auto& region : menu.out.regions) region.rect.w = menu.out.width - 2 * padding;
    for (auto& item : menu.out.items) {
        if (item.mark == Mark::Text) {
            if (item.ink == Ink::Accent)
                item.rect.x = menu.out.width - 28;
            else
                item.rect.w = menu.out.width - labelLeft - labelRight;
        } else if (item.ink == Ink::Divider) {
            item.rect.w = menu.out.width - 2 * item.rect.x;
        }
    }
    if (active >= 0 && active < static_cast<int>(items.size()) && items[active].label)
        menu.out.items.front().rect = menu.out.regions[active].rect;
    return std::move(menu.out);
}

RECT placePopupMenuRect(RECT work, POINT anchor, SIZE size, LONG gap, bool tray) {
    size.cx = std::min(size.cx, work.right - work.left);
    size.cy = std::min(size.cy, work.bottom - work.top);
    LONG x = anchor.x + (tray ? 0 : gap);
    LONG y = anchor.y + gap;
    if (!tray && x + size.cx > work.right) x = anchor.x - gap - size.cx;
    if (tray || y + size.cy > work.bottom) y = anchor.y - gap - size.cy;
    x = std::clamp(x, work.left, work.right - size.cx);
    y = std::clamp(y, work.top, work.bottom - size.cy);
    return {x, y, x + size.cx, y + size.cy};
}

int stepMenuIndex(const MenuItems& items, int active, WPARAM key) {
    const auto count = static_cast<int>(items.size());
    const int direction = key == VK_UP || key == VK_END ? -1 : 1;
    if (key == VK_HOME || key == VK_END || active < 0 || active >= count)
        active = direction < 0 ? 0 : count - 1;
    for (int remaining = count; remaining > 0; --remaining) {
        active = (active + direction + count) % count;
        if (items[active].label) return active;
    }
    return -1;
}

PopupMenuWindow::~PopupMenuWindow() {
    if (window) DestroyWindow(window);
}

void PopupMenuWindow::show(HWND parent, POINT anchor, bool tray, bool light, const MenuItems& model) {
    hide();
    MONITORINFO monitor{sizeof(monitor), {}, {}, 0};
    if (!GetMonitorInfoW(MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST), &monitor)) return;
    if (!window) {
        WNDCLASSW type{};
        type.hInstance = GetModuleHandleW(nullptr);
        type.lpfnWndProc = proc;
        type.lpszClassName = popupClass;
        type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        if (!RegisterClassW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return;
        window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOREDIRECTIONBITMAP, popupClass,
                                 L"", WS_POPUP, anchor.x, anchor.y, 1, 1, parent, nullptr, type.hInstance, this);
        if (!window) return;
        owner = parent;
    } else {
        // Position a hidden 1px window on the anchor monitor to get its per-monitor DPI.
        SetWindowPos(window, nullptr, anchor.x, anchor.y, 1, 1, SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOREDRAW);
    }
    dpi = GetDpiForWindow(window);
    items = model;
    active = -1;
    mouseActive = false;
    layout = makePopupMenuLayout(surface, items, light, dpi);
    const auto pixels = [this](float dip) { return static_cast<LONG>(std::ceil(dip * dpi / 96.0f)); };
    const auto r = placePopupMenuRect(monitor.rcWork, anchor, {pixels(layout.width), pixels(layout.height)},
                                      pixels(6), tray);
    applyFramelessChrome(window, light);
    SetWindowPos(window, HWND_TOPMOST, r.left, r.top, r.right - r.left, r.bottom - r.top,
                 SWP_NOACTIVATE | SWP_NOREDRAW);
    if (!surface.paint(window, layout, dpi, true)) return;
    showing = true;
    ShowWindow(window, SW_SHOWNOACTIVATE);
    SetForegroundWindow(window);
    if (GetForegroundWindow() == window)
        SetCapture(window);
    else
        hide();
}

void PopupMenuWindow::hide() {
    if (!showing) return;
    showing = false;
    if (tracking) {
        TRACKMOUSEEVENT leave{sizeof(leave), TME_CANCEL | TME_LEAVE, window, 0};
        TrackMouseEvent(&leave);
        tracking = false;
    }
    if (GetCapture() == window) ReleaseCapture();
    ShowWindow(window, SW_HIDE);
}

int PopupMenuWindow::hit(LPARAM point) const {
    const float scale = 96.0f / dpi;
    return layout.hit(GET_X_LPARAM(point) * scale, GET_Y_LPARAM(point) * scale).index;
}

void PopupMenuWindow::highlight(int index) {
    if (index == active) return;
    active = index;
    layout.items.front().rect = index < 0 ? Rect{} : layout.regions[index].rect;
    InvalidateRect(window, nullptr, FALSE);
}

void PopupMenuWindow::choose(int index) {
    if (index < 0) return;
    hide();
    PostMessageW(owner, selected, static_cast<WPARAM>(items[index].action), 0);
}

LRESULT PopupMenuWindow::message(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        BeginPaint(window, &paint);
        const bool ok = !showing || surface.paint(window, layout, dpi);
        EndPaint(window, &paint);
        if (!ok) hide();
        return 0;
    }
    case WM_MOUSEMOVE:
        if (showing) {
            if (!tracking) {
                TRACKMOUSEEVENT leave{sizeof(leave), TME_LEAVE, window, 0};
                tracking = TrackMouseEvent(&leave) != FALSE;
            }
            mouseActive = true;
            highlight(hit(lp));
        }
        return 0;
    case WM_MOUSELEAVE:
        tracking = false;
        if (showing && mouseActive) highlight(-1);
        return 0;
    case WM_LBUTTONUP:
        if (showing) choose(hit(lp));
        return 0;
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
    case WM_MBUTTONDOWN:
    case WM_XBUTTONDOWN: {
        RECT bounds{};
        GetClientRect(window, &bounds);
        if (!PtInRect(&bounds, {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)})) hide();
        return 0;
    }
    case WM_KEYDOWN:
        if (!showing) return 0;
        switch (wp) {
        case VK_ESCAPE: hide(); break;
        case VK_RETURN:
        case VK_SPACE: choose(active); break;
        case VK_DOWN:
        case VK_UP:
        case VK_HOME:
        case VK_END:
            mouseActive = false;
            highlight(stepMenuIndex(items, active, wp));
            break;
        }
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE) hide();
        break;
    case WM_CANCELMODE:
    case WM_CAPTURECHANGED:
    case WM_CLOSE:
        hide();
        return 0;
    }
    return DefWindowProcW(window, msg, wp, lp);
}

LRESULT CALLBACK PopupMenuWindow::proc(HWND window, UINT msg, WPARAM wp, LPARAM lp) {
    auto* self = reinterpret_cast<PopupMenuWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        self = static_cast<PopupMenuWindow*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        self->window = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else if (self && msg == WM_NCDESTROY) {
        self->window = nullptr;
        return DefWindowProcW(window, msg, wp, lp);
    }
    return self ? self->message(msg, wp, lp) : DefWindowProcW(window, msg, wp, lp);
}

} // namespace qg
