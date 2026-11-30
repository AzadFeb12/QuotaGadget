#include "GadgetWindow.h"
#include "core/Scheduler.h"
#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <ctime>

namespace qg {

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
    int w = pixels(layout.width), h = pixels(layout.height);
    int x = r.left, y = r.top;
    if (monitor && !captured) {
        x = std::clamp<LONG>(x, info.rcWork.left, std::max(info.rcWork.left, info.rcWork.right - w));
        y = std::clamp<LONG>(y, info.rcWork.top, std::max(info.rcWork.top, info.rcWork.bottom - h));
    }
    const bool resized = w != r.right - r.left || h != r.bottom - r.top;
    if (resized || x != r.left || y != r.top)
        SetWindowPos(hwnd, nullptr, x, y, w, h,
                     SWP_NOZORDER | SWP_NOACTIVATE | (resized ? SWP_NOREDRAW : SWP_NOSIZE));
    if ((resized || transition) && surface.paint(hwnd, layout, dpi, true))
        ValidateRect(hwnd, nullptr);
    else
        InvalidateRect(hwnd, nullptr, FALSE);
}
void GadgetWindow::theme() {
    view.light = config.lightTheme(systemUsesLightTheme(L"AppsUseLightTheme"));
    lightTray = systemUsesLightTheme(L"SystemUsesLightTheme");
    applyFramelessChrome(hwnd, view.light);
}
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
            if (localtime_s(&local, &next) == 0) {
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
        arrange();
    }
    ShowWindow(hwnd, show ? SW_SHOW : SW_HIDE);
    config.hidden = !show;
    save();
    if (show) SetForegroundWindow(hwnd);
}
void GadgetWindow::trayMenu() {
    MenuHandle menu(CreatePopupMenu());
    if (!menu) return;
    AppendMenuW(menu.value, MF_STRING, 1, IsWindowVisible(hwnd) ? L"Hide gadget" : L"Show gadget");
    AppendMenuW(menu.value, MF_STRING, 2, L"Refresh");
    AppendMenuW(menu.value, MF_STRING, 3, L"Settings");
    AppendMenuW(menu.value, MF_STRING, 4, L"Quit");
    POINT point{};
    GetCursorPos(&point);
    const auto choice = showPopupMenu(hwnd, menu.value, point);
    if (choice == 1) visibility(!IsWindowVisible(hwnd));
    if (choice == 2) refresh(true);
    if (choice == 3) {
        if (!IsWindowVisible(hwnd)) visibility(true);
        activate({Action::Settings, -1, {}});
    }
    if (choice == 4) close();
}

void GadgetWindow::widgetMenu(POINT point) {
    clearTip();
    MenuHandle menu(CreatePopupMenu());
    if (!menu) return;
    const auto items = buildWidgetContextMenu(config.compact);
    for (size_t i = 0; i < items.size(); ++i) {
        const auto& item = items[i];
        if (!item.label)
            AppendMenuW(menu.value, MF_SEPARATOR, 0, nullptr);
        else
            AppendMenuW(menu.value, MF_STRING | (item.checked ? MF_CHECKED : 0), i + 1, item.label);
    }
    const auto choice = showPopupMenu(hwnd, menu.value, point);
    if (choice > 0 && static_cast<size_t>(choice) <= items.size()) activate({items[choice - 1].action, -1, {}});
}

} // namespace qg
