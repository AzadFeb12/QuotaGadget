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
void GadgetWindow::updateHoverRegion(int width, int height, int cardHeight) {
    if (layout.hoverRect.w == 0) {
        SetWindowRgn(hwnd, nullptr, FALSE);
        return;
    }
    // HTTRANSPARENT alone only routes hit tests to other windows on this thread.
    const auto bandTop = hoverOffsetPx ? 0 : cardHeight;
    const auto bandBottom = hoverOffsetPx ? hoverOffsetPx : height;
    const auto card = CreateRectRgn(0, hoverOffsetPx, width, hoverOffsetPx + cardHeight);
    const auto band = CreateRectRgn(pixels(layout.hoverRect.x), bandTop, width, bandBottom);
    if (card && band && CombineRgn(card, card, band, RGN_OR) != ERROR && SetWindowRgn(hwnd, card, FALSE)) {
        DeleteObject(band);
        return;
    }
    if (card) DeleteObject(card);
    if (band) DeleteObject(band);
}
void GadgetWindow::arrange(bool transition) {
    if (!hwnd || closing) return;
    RECT r{};
    GetWindowRect(hwnd, &r);
    const int cardTop = r.top + hoverOffsetPx;
    MONITORINFO info{sizeof(info), {}, {}, 0};
    bool monitor = GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &info) != FALSE;
    if (monitor) {
        view.maxHeight = dips(info.rcWork.bottom - info.rcWork.top) - 8;
        view.maxWidth = dips(info.rcWork.right - info.rcWork.left) - 8;
    }
    view.now = nowEpochSeconds();
    const int bandPixels = pixels(normalHoverBand);
    view.hoverBelow = monitor && view.hovered && showsHoverControls() &&
                      normalHoverBelow(cardTop, info.rcWork.top, bandPixels);
    const bool hadHover = layout.hoverRect.w > 0;
    // Share the rounded physical inset between rendering and window placement at fractional DPI.
    layout = makeLayout(config, view, dips(bandPixels));
    view.scroll = layout.scroll;
    const bool hasHover = layout.hoverRect.w > 0;
    const int newOffset = pixels(layout.hoverTopInset);
    const int cardHeight = pixels(layout.cardBounds().h);
    const int w = pixels(layout.width), h = cardHeight + (hasHover ? bandPixels : 0);
    int x = r.left, y = cardTop - newOffset;
    if (monitor && !captured) {
        x = std::clamp<LONG>(x, info.rcWork.left, std::max(info.rcWork.left, info.rcWork.right - w));
        // Keep the card in bounds even when a tall card leaves no room for the extra band.
        y = std::clamp<LONG>(y, info.rcWork.top,
                             std::max(info.rcWork.top, info.rcWork.bottom - cardHeight - newOffset));
    }
    const bool resized = w != r.right - r.left || h != r.bottom - r.top;
    const bool shapeChanged = hadHover != hasHover || newOffset != hoverOffsetPx || (hasHover && resized);
    const bool redraw = resized || shapeChanged || transition;
    hoverOffsetPx = newOffset;
    if (resized || x != r.left || y != r.top) {
        UINT flags = SWP_NOZORDER | SWP_NOACTIVATE;
        if (redraw) flags |= SWP_NOREDRAW;
        if (!resized) flags |= SWP_NOSIZE;
        SetWindowPos(hwnd, nullptr, x, y, w, h, flags);
    }
    if (shapeChanged) updateHoverRegion(w, h, cardHeight);
    if (redraw && surface.paint(hwnd, layout, dpi, true))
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
    if (closing) return;
    clearTip();
    POINT point{};
    if (GetCursorPos(&point))
        menu.show(hwnd, point, true, config.theme == "auto" ? lightTray : view.light,
                  buildTrayContextMenu(IsWindowVisible(hwnd), config.compact));
}

void GadgetWindow::widgetMenu(POINT point) {
    if (closing) return;
    clearTip();
    menu.show(hwnd, point, false, view.light, buildWidgetContextMenu(config.compact));
}

} // namespace qg
