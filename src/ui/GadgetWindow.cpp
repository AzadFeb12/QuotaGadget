#include "GadgetWindow.h"
#include <windowsx.h>
#include <algorithm>
#include <cmath>

namespace qg {

namespace {
constexpr wchar_t windowClass[] = L"QuotaGadget.Desktop.Cpp";
}

void GadgetWindow::close() {
    if (closing) return;
    closing = true;
    settings.stopReorder();
    for (UINT_PTR id : {pollTimer, clockTimer, spinTimer, cliTimer}) KillTimer(hwnd, id);
    jobs.cancelAll();
    menu.hide();
    clearTip();
    ShowWindow(hwnd, SW_HIDE);
    if (jobs.empty()) DestroyWindow(hwnd);
}

LRESULT GadgetWindow::message(UINT msg, WPARAM wp, LPARAM lp) {
    if (taskbar && msg == taskbar) {
        tray.reset();
        updateTray();
        return 0;
    }
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;
    case WM_NCHITTEST: {
        if (layout.height <= 0) break;
        POINT point{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ScreenToClient(hwnd, &point);
        return layout.acceptsPointer(dips(point.x), dips(point.y)) ? HTCLIENT : HTTRANSPARENT;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        BeginPaint(hwnd, &ps);
        bool ok = surface.paint(hwnd, layout, dpi);
        EndPaint(hwnd, &ps);
        if (!ok) view.status = L"Graphics device unavailable.";
        return 0;
    }
    case initialRefresh:
        if (firstLaunch && !options.isolated) jobs.start(hwnd, DiscoverResult{});
        refresh(false);
        return 0;
    case WorkerQueue::finishedMessage:
        done(lp);
        return 0;
    case WM_TIMER:
        if (closing) return 0;
        if (wp == pollTimer)
            refresh(false);
        else if (wp == cliTimer)
            updateClis(false);
        else if (wp == reorderTimer && animating)
            settings.animationFrame(GetTickCount64());
        else if (wp == spinTimer) {
            view.spin = std::fmod(view.spin + 14.4f, 360.0f);
            arrange();
        } else if (wp == clockTimer) {
            if (IsWindowVisible(hwnd))
                arrange();
            else
                view.now = nowEpochSeconds();
            updateTray();
        }
        return 0;
    case WM_SETTINGCHANGE:
    case WM_THEMECHANGED:
        theme();
        arrange();
        updateTray();
        return 0;
    case WM_DPICHANGED: {
        dpi = HIWORD(wp);
        if (!captured) {
            auto* suggested = reinterpret_cast<RECT*>(lp);
            if (hoverOffsetPx) hoverOffsetPx = pixels(normalHoverBand);
            SetWindowPos(hwnd, nullptr, suggested->left, suggested->top, 0, 0,
                         SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOREDRAW);
        }
        arrange(true);
        updateTray();
        return 0;
    }
    case WM_MOUSEHWHEEL:
        if (view.face != Face::Gadget || !config.compact) return 0;
        [[fallthrough]];
    case WM_MOUSEWHEEL: {
        clearTip();
        const float direction = msg == WM_MOUSEHWHEEL ? 1.0f : -1.0f;
        view.scroll = std::clamp(view.scroll + direction * 36.0f * GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA, 0.0f,
                                 layout.maxScroll);
        arrange();
        if (view.reorder.dragging()) {
            POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ScreenToClient(hwnd, &p);
            settings.moveRow(dips(p.y));
        }
        return 0;
    }
    case WM_LBUTTONDOWN:
        clearTip();
        start = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ClientToScreen(hwnd, &start);
        if (!view.hovered && showsHoverControls()) {
            view.hovered = true;
            arrange();
            POINT point = start;
            ScreenToClient(hwnd, &point);
            lp = MAKELPARAM(point.x, point.y);
        }
        pressed = hit(lp);
        captured = true;
        moved = false;
        if (pressed.action == Action::ReorderAccount && pressed.index >= 0)
            grabOffset =
                dips(GET_Y_LPARAM(lp)) - layout.cards.at(pressed.index).y - view.reorder.offset(pressed.index);
        GetWindowRect(hwnd, &atPress);
        atPress.top += hoverOffsetPx;
        SetCapture(hwnd);
        return 0;
    case WM_CONTEXTMENU:
        if (!captured) {
            POINT point{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            if (point.x == -1 && point.y == -1) {
                RECT bounds{};
                GetWindowRect(hwnd, &bounds);
                point = {bounds.left + pixels(12), bounds.top + hoverOffsetPx + pixels(12)};
            }
            widgetMenu(point);
        }
        return 0;
    case WM_RBUTTONDOWN:
        clearTip();
        break;
    case WM_ACTIVATEAPP:
        if (!wp) clearTip();
        break;
    case WM_RBUTTONUP:
        return DefWindowProcW(hwnd, msg, wp, lp);
    case WM_MOUSEMOVE:
        mouseMove(lp);
        return 0;
    case WM_MOUSEHOVER:
        if (!menu.visible()) hover(lp);
        return 0;
    case WM_MOUSELEAVE: {
        clearTip();
        if (captured) return 0;
        POINT point{};
        if (view.hovered && showsHoverControls() && GetCursorPos(&point) && WindowFromPoint(point) == hwnd) {
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE | TME_HOVER, hwnd, HOVER_DEFAULT};
            TrackMouseEvent(&track);
            return 0;
        }
        view.hovered = false;
        if (showsHoverControls()) arrange();
        return 0;
    }
    case WM_LBUTTONUP:
        mouseUp(lp);
        return 0;
    case WM_LBUTTONDBLCLK:
        if (layout.togglesOnDoubleClick(dips(GET_X_LPARAM(lp)), dips(GET_Y_LPARAM(lp)), view.face))
            activate({Action::ToggleCompact, -1, {}});
        return 0;
    case WM_CAPTURECHANGED:
        if (captured) {
            settings.cancelDrag();
            arrange();
        }
        return 0;
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) {
            if (captured) {
                settings.cancelDrag();
                arrange();
            } else if (view.face == Face::Settings)
                activate({Action::Done, -1, {}});
        }
        return 0;
    case trayEvent:
        if (lp == WM_LBUTTONUP)
            visibility(!IsWindowVisible(hwnd));
        else if (lp == WM_RBUTTONUP)
            trayMenu();
        return 0;
    case PopupMenuWindow::selected:
        if (!closing) activate({static_cast<Action>(wp), -1, {}});
        return 0;
    case WM_CLOSE:
        close();
        return 0;
    case WM_DESTROY: {
        tray.remove(hwnd);
        PostQuitMessage(0);
        return 0;
    }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
LRESULT CALLBACK GadgetWindow::proc(HWND window, UINT msg, WPARAM wp, LPARAM lp) noexcept {
    auto self = reinterpret_cast<GadgetWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        self = static_cast<GadgetWindow*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        self->hwnd = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (!self) return DefWindowProcW(window, msg, wp, lp);
    try {
        return self->message(msg, wp, lp);
    } catch (...) {
        self->view.status = L"Could not complete this operation.";
        return 0;
    }
}

GadgetWindow::GadgetWindow(AppOptions opt)
    : options(std::move(opt)), home(parentPath(options.config)), cache(joinPath(home, L"cache.json")),
      config(loadConfigFile(options.config)), cliSchedule(nowEpochSeconds(), config.lastCliUpdateUtc,
                                                          config.cliUpdateRetryUtc, config.cliUpdateRetryMask) {
    firstLaunch = !fileExists(options.config);
    loadCacheFile(cache, config);
    view.cliUpdateAvailable = !options.isolated;
}
int GadgetWindow::show(HINSTANCE module) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = proc;
    wc.hInstance = module;
    wc.style = CS_DBLCLKS;
    wc.lpszClassName = windowClass;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(module, MAKEINTRESOURCEW(101));
    if (!RegisterClassExW(&wc)) return 1;
    dpi = GetDpiForSystem();
    auto position = [&](std::optional<double> v, int fallback) {
        return v ? static_cast<int>(std::clamp(*v * dpi / 96.0, -1000000.0, 1000000.0)) : fallback;
    };
    const auto initial = makeLayout(config, view);
    const auto width = pixels(initial.width);
    DWORD style = WS_EX_TOOLWINDOW | WS_EX_NOREDIRECTIONBITMAP | (config.alwaysOnTop ? WS_EX_TOPMOST : 0);
    if (!CreateWindowExW(style, windowClass, L"QuotaGadget", WS_POPUP,
                         position(config.left, GetSystemMetrics(SM_CXSCREEN) - width - pixels(20)),
                         position(config.top, pixels(20)), width, pixels(initial.height), nullptr, nullptr, module,
                         this))
        return 1;
    dpi = GetDpiForWindow(hwnd);
    theme();
    arrange();
    updateTray();
    if (!(options.startup && config.startWithWindows && config.hidden && tray)) {
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        if (config.hidden && !options.startup) {
            config.hidden = false;
            save();
        }
    }
    UpdateWindow(hwnd);
    SetTimer(hwnd, pollTimer, 300000, nullptr);
    SetTimer(hwnd, clockTimer, 30000, nullptr);
    scheduleClis();
    PostMessageW(hwnd, initialRefresh, 0, 0);
    return windowMessageLoop();
}

} // namespace qg
