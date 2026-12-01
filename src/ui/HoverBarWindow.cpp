#include "HoverBarWindow.h"
#include "LayoutBuilder.h"
#ifdef _WIN32
#include <windowsx.h>
#endif
#include <algorithm>
#include <cmath>

namespace qg {
namespace {
#ifdef _WIN32
constexpr wchar_t hoverBarClass[] = L"QuotaGadget.HoverBar";
#endif
constexpr float barWidth = 76, barHeight = 26;
}

#ifdef _WIN32
HoverBarPlacement placeHoverBarRect(RECT card, RECT work, LONG width, LONG height) {
    const LONG x = std::clamp(card.right - width, work.left, std::max(work.left, work.right - width));
    const bool below = card.top - height < work.top;
    const LONG y = std::clamp(below ? card.bottom : card.top - height, work.top,
                              std::max(work.top, work.bottom - height));
    return {{x, y, x + width, y + height}, below};
}

#endif

Layout makeHoverBarLayout(bool light, bool below, float spin, Action hoveredAction) {
    View view;
    view.light = light;
    view.spin = spin;
    Builder bar(view);
    bar.out.width = barWidth;
    bar.out.height = barHeight;
    bar.out.glass = false;
    const float y = below ? 4.0f : 0.0f;
    bar.box({0, y, barWidth, 22}, Ink::Glass, 11);

    struct Control {
        Mark mark;
        Action action;
        const wchar_t* label;
    };
    constexpr Control controls[] = {{Mark::Refresh, Action::Refresh, L"Refresh"},
                                    {Mark::Collapse, Action::ToggleCompact, L"Compact"},
                                    {Mark::Gear, Action::Settings, L"Settings"}};
    float x = 5;
    for (const auto& control : controls) {
        if (hoveredAction == control.action)
            bar.box({x + 1, y + 2, 20, 18}, light ? Ink::Tonal : Ink::Elevated, 7);
        bar.control({x, y, 22, 22}, control.mark, control.action, control.label);
        x += 22;
    }
    return std::move(bar.out);
}

#ifdef _WIN32
HoverBarWindow::~HoverBarWindow() {
    if (window) DestroyWindow(window);
}

void HoverBarWindow::show(HWND parent, UINT scaleDpi, bool light, float angle, bool onTop) {
    RECT card{};
    MONITORINFO monitor{sizeof(monitor), {}, {}, 0};
    if (!GetWindowRect(parent, &card) ||
        !GetMonitorInfoW(MonitorFromWindow(parent, MONITOR_DEFAULTTONEAREST), &monitor))
        return;
    const auto size = [scaleDpi](float dip) { return std::lround(dip * scaleDpi / 96.0f); };
    const auto next = placeHoverBarRect(card, monitor.rcWork, size(barWidth), size(barHeight));
    const auto& r = next.rect;
    const bool reposition = !showing || !EqualRect(&r, &placement.rect) || topmost != onTop;
    const bool restyle = !window || layout.light != light;
    if (!reposition && !restyle && dpi == scaleDpi && spin == angle && next.below == placement.below)
        return;
    if (!window) {
        owner = parent;
        const DWORD style = WS_EX_NOACTIVATE | (onTop ? WS_EX_TOPMOST : 0);
        if (!createFramelessPopup(parent, hoverBarClass, proc, style, r, this)) return;
        topmost = onTop;
    }
    if (restyle) applyFramelessChrome(window, light);
    if (reposition) {
        UINT flags = SWP_NOACTIVATE | SWP_NOREDRAW;
        if (topmost == onTop) flags |= SWP_NOZORDER;
        if (!SetWindowPos(window, onTop ? HWND_TOPMOST : HWND_NOTOPMOST, r.left, r.top, r.right - r.left,
                          r.bottom - r.top, flags))
            return;
        topmost = onTop;
        tooltip.hide();
    }
    placement = next;
    dpi = scaleDpi;
    spin = angle;
    layout = makeHoverBarLayout(light, next.below, spin, hovered);
    if (paint(reposition) && !showing) {
        showing = true;
        ShowWindow(window, SW_SHOWNOACTIVATE);
    }
}

void HoverBarWindow::hide() {
    if (!showing) return;
    showing = false;
    tooltip.hide();
    hovered = pressed = Action::Surface;
    TRACKMOUSEEVENT cancel{sizeof(cancel), TME_CANCEL | TME_LEAVE | TME_HOVER, window, 0};
    TrackMouseEvent(&cancel);
    ShowWindow(window, SW_HIDE);
}

Hit HoverBarWindow::hit(LPARAM point) const {
    const float scale = 96.0f / dpi;
    return layout.hit(GET_X_LPARAM(point) * scale, GET_Y_LPARAM(point) * scale);
}

bool HoverBarWindow::paint(bool commit) {
    if (surface.paint(window, layout, dpi, commit)) return true;
    hide();
    return false;
}

LRESULT HoverBarWindow::message(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        BeginPaint(window, &paint);
        EndPaint(window, &paint);
        return 0;
    }
    case WM_MOUSEMOVE:
        if (showing) {
            SendMessageW(owner, pointer, TRUE, 0);
            const auto action = hit(lp).action;
            if (action != hovered) {
                tooltip.hide();
                hovered = action;
                layout = makeHoverBarLayout(layout.light, placement.below, spin, hovered);
                if (!paint()) return 0;
            }
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, window, HOVER_DEFAULT};
            if (!tooltip.visible()) track.dwFlags |= TME_HOVER;
            TrackMouseEvent(&track);
        }
        return 0;
    case WM_MOUSEHOVER:
        if (showing && pressed == Action::Surface) {
            POINT anchor{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ClientToScreen(window, &anchor);
            tooltip.show(owner, anchor, dpi, layout.light, hit(lp).tip);
        }
        return 0;
    case WM_MOUSELEAVE:
        if (showing) {
            tooltip.hide();
            pressed = Action::Surface;
            if (hovered != Action::Surface) {
                hovered = Action::Surface;
                layout = makeHoverBarLayout(layout.light, placement.below, spin, hovered);
                paint();
            }
            SendMessageW(owner, pointer, FALSE, 0);
        }
        return 0;
    case WM_LBUTTONDOWN:
        if (showing) {
            tooltip.hide();
            pressed = hit(lp).action;
        }
        return 0;
    case WM_LBUTTONUP:
        if (showing) {
            const auto action = hit(lp).action;
            if (action != Action::Surface && action == pressed)
                PostMessageW(owner, selected, static_cast<WPARAM>(action), 0);
            pressed = Action::Surface;
        }
        return 0;
    }
    return DefWindowProcW(window, msg, wp, lp);
}

LRESULT CALLBACK HoverBarWindow::proc(HWND window, UINT msg, WPARAM wp, LPARAM lp) noexcept {
    auto* self = reinterpret_cast<HoverBarWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        self = static_cast<HoverBarWindow*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        self->window = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else if (self && msg == WM_NCDESTROY) {
        self->window = nullptr;
        return DefWindowProcW(window, msg, wp, lp);
    }
    if (!self) return DefWindowProcW(window, msg, wp, lp);
    try {
        return self->message(msg, wp, lp);
    } catch (...) {
        self->hide();
        return 0;
    }
}

#endif
} // namespace qg
