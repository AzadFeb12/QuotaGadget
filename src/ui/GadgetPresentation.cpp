#ifdef _WIN32
#include "GadgetWindow.h"
#include <windowsx.h>
#else
#include "Layout.h"
#endif
#include "core/Scheduler.h"
#include <algorithm>
#include <cmath>
#include <ctime>

namespace qg {

#ifdef _WIN32
int GadgetWindow::pixels(float dip) const {
    return static_cast<int>(std::lround(dip * dpi / 96.0f));
}
float GadgetWindow::dips(int px) const {
    return static_cast<float>(px) * 96.0f / dpi;
}
Hit GadgetWindow::hit(LPARAM lp) const {
    return layout.hit(dips(GET_X_LPARAM(lp)), dips(GET_Y_LPARAM(lp)));
}
void GadgetWindow::arrange(bool transition) {
    if (!hwnd || closing) return;
    if (!showsHoverControls()) hideHoverBar();
    RECT r{};
    GetWindowRect(hwnd, &r);
    MONITORINFO info{sizeof(info), {}, {}, 0};
    bool monitor = GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &info) != FALSE;
    if (monitor) {
        view.maxHeight = dips(info.rcWork.bottom - info.rcWork.top) - 8;
        view.maxWidth = dips(info.rcWork.right - info.rcWork.left) - 8;
    }
    view.now = nowEpochSeconds();
    layout = makeLayout(config, view);
    view.scroll = layout.scroll;
    const int w = pixels(layout.width), h = pixels(layout.height);
    int x = r.left, y = r.top;
    if (monitor && !captured) {
        x = std::clamp<LONG>(x, info.rcWork.left, std::max(info.rcWork.left, info.rcWork.right - w));
        y = std::clamp<LONG>(y, info.rcWork.top, std::max(info.rcWork.top, info.rcWork.bottom - h));
    }
    const bool resized = w != r.right - r.left || h != r.bottom - r.top;
    const bool redraw = resized || transition;
    if (resized || x != r.left || y != r.top) {
        UINT flags = SWP_NOZORDER | SWP_NOACTIVATE;
        if (redraw) flags |= SWP_NOREDRAW;
        if (!resized) flags |= SWP_NOSIZE;
        SetWindowPos(hwnd, nullptr, x, y, w, h, flags);
    }
    if (redraw && surface.paint(hwnd, layout, dpi, true))
        ValidateRect(hwnd, nullptr);
    else
        InvalidateRect(hwnd, nullptr, FALSE);
    if (hoverBar.visible()) updateHoverBar();
}
void GadgetWindow::theme() {
    view.light = config.lightTheme(systemUsesLightTheme(L"AppsUseLightTheme"));
    lightTray = systemUsesLightTheme(L"SystemUsesLightTheme");
    applyFramelessChrome(hwnd, view.light);
}
#endif
std::wstring formatTraySummary(const std::vector<AccountRow>& rows, int64_t now) {
    std::wstring result = L"Quota";
    for (size_t i = 0; i < rows.size() && result.size() < 127; ++i) {
        const auto& row = rows[i];
        result += L'\n';
        result += utf8ToWide(shortAccountLabel(rows, i));
        result += L' ';
        if (row.quota.windows.empty()) {
            result += L"—";
            continue;
        }
        int64_t next = 0;
        forEachQuotaWindow(row.quota, [&](const QuotaWindow& w) {
            result += quotaWindowLabel(w.name);
            result += L' ';
            appendNumber(result, remainingPercent(w));
            result += L"% ";
            if (w.resetEpoch > now && (!next || w.resetEpoch < next)) next = w.resetEpoch;
        });
        if (next) {
            tm local{};
#ifdef _WIN32
            if (localtime_s(&local, &next) == 0) {
#else
            const time_t seconds = next;
            if (localtime_r(&seconds, &local)) {
#endif
                wchar_t stamp[32];
                if (wcsftime(stamp, 32, L"%a %H:%M", &local)) {
                    result += L"· ";
                    result += stamp;
                }
            }
        }
    }
    return result.substr(0, 127);
}
#ifdef _WIN32
void GadgetWindow::updateTray() {
    if (options.noTray || closing) return;
    tray.update(hwnd, dpi, trayEvent, lightTray, formatTraySummary(config.rows, view.now).c_str());
}
void GadgetWindow::visibility(bool show) {
    if (!show && !tray) {
        view.status = L"The notification area is unavailable.";
        arrange();
        return;
    }
    if (!show) {
        settings.stopReorder();
        view.hovered = false;
        clearTip();
        hideHoverBar();
    }
    ShowWindow(hwnd, show ? SW_SHOW : SW_HIDE);
    config.hidden = !show;
    save();
    if (show) SetForegroundWindow(hwnd);
}
void GadgetWindow::trayMenu() {
    if (closing) return;
    clearTip();
    hideHoverBar();
    POINT point{};
    if (GetCursorPos(&point))
        menu.show(hwnd, point, true, config.theme == "auto" ? lightTray : view.light,
                  buildTrayContextMenu(IsWindowVisible(hwnd), config.compact));
}

void GadgetWindow::widgetMenu(POINT point) {
    if (closing) return;
    clearTip();
    hideHoverBar();
    menu.show(hwnd, point, false, view.light, buildWidgetContextMenu(config.compact));
}

#endif
} // namespace qg
