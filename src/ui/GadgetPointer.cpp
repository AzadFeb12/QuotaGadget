#include "GadgetWindow.h"
#include <windowsx.h>
#include <cmath>

namespace qg {

void GadgetWindow::releasePointer() {
    captured = false;
    moved = false;
    if (GetCapture() == hwnd) ReleaseCapture();
    if (view.hovered) {
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd, HOVER_DEFAULT};
        TrackMouseEvent(&track);
    }
}
void GadgetWindow::clearTip() {
    tooltip.hide();
    setHoveredRow(-1);
}

void GadgetWindow::setHoveredRow(int row) {
    if (view.hoveredRow == row) return;
    view.hoveredRow = row;
    arrange();
}

void GadgetWindow::hover(LPARAM point, const Hit& target) {
    if (captured) return;
    POINT anchor{GET_X_LPARAM(point) + pixels(12), GET_Y_LPARAM(point) + pixels(18)};
    ClientToScreen(hwnd, &anchor);
    if (target.index >= 0 && (target.action == Action::Detail || target.action == Action::ReorderAccount)) {
        const auto& row = config.rows.at(static_cast<size_t>(target.index));
        auto placement = TooltipPlacement::Pointer;
        if (view.face == Face::Gadget && target.action == Action::Detail)
            placement = config.compact ? TooltipPlacement::HorizontalBar : TooltipPlacement::SideWing;
        tooltip.show(hwnd, anchor, dpi, view.light, formatAccountTooltip(row, view.now), placement);
    } else {
        const auto text = target.action == Action::CliStatus ? cliStatusText(config, view) : target.tip;
        tooltip.show(hwnd, anchor, dpi, view.light, text);
    }
}

bool GadgetWindow::showsHoverControls() const {
    return view.face == Face::Gadget && !config.compact;
}
void GadgetWindow::updateHoverBar() {
    hoverBar.show(hwnd, dpi, view.light, view.spin, config.alwaysOnTop);
}
void GadgetWindow::hideHoverBar() {
    cancelHoverCheck();
    hoverBar.hide();
}
void GadgetWindow::cancelHoverCheck() {
    if (!hoverCheckPending) return;
    KillTimer(hwnd, hoverTimer);
    hoverCheckPending = false;
}
HWND GadgetWindow::hoverWindow() const {
    POINT cursor{};
    if (!GetCursorPos(&cursor)) return nullptr;
    const auto target = WindowFromPoint(cursor);
    return target == hwnd || hoverBar.ownsPointWindow(target) ? target : nullptr;
}
void GadgetWindow::hoverBarLeave() {
    if (captured || !hoverBar.visible()) return;
    if (const auto sibling = hoverWindow()) {
        cancelHoverCheck();
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE | TME_HOVER, sibling, HOVER_DEFAULT};
        TrackMouseEvent(&track);
    } else if (!hoverCheckPending) {
        hoverCheckPending = SetTimer(hwnd, hoverTimer, 75, nullptr) != 0;
        if (!hoverCheckPending) hideHoverBar();
    }
}
bool GadgetWindow::movable(Action action) const {
    return view.face == Face::Gadget || action == Action::Surface;
}
void GadgetWindow::mouseMove(LPARAM lp) {
    if (!captured) {
        if (menu.visible()) return;
        view.hovered = true;
        cancelHoverCheck();
        if (showsHoverControls()) updateHoverBar();
        const auto target = hit(lp);
        setHoveredRow(view.face == Face::Gadget && target.action == Action::Detail ? target.index : -1);
        if (tooltip.visible()) hover(lp, target);
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd, HOVER_DEFAULT};
        if (!tooltip.visible()) track.dwFlags |= TME_HOVER;
        TrackMouseEvent(&track);
        return;
    }
    POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
    ClientToScreen(hwnd, &p);
    if (!moved && (std::abs(dips(p.x - start.x)) > 4 || std::abs(dips(p.y - start.y)) > 4)) {
        moved = true;
        hideHoverBar();
    }
    if (!moved) return;
    if (pressed.action == Action::ReorderAccount && view.face == Face::Settings) {
        if (!view.reorder.dragging()) view.reorder.begin(config.rows.size(), pressed.index);
        settings.moveRow(dips(GET_Y_LPARAM(lp)));
    } else if (movable(pressed.action)) {
        SetWindowPos(hwnd, nullptr, atPress.left + p.x - start.x, atPress.top + p.y - start.y, 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
}
void GadgetWindow::mouseUp(LPARAM lp) {
    if (!captured) return;
    Hit released = hit(lp);
    if (!Rect{0, 0, layout.width, layout.height}.contains(dips(GET_X_LPARAM(lp)), dips(GET_Y_LPARAM(lp))))
        view.hovered = false;
    const bool savePosition = moved && movable(pressed.action);
    if (view.reorder.dragging()) {
        view.reorder.move(dips(GET_Y_LPARAM(lp)) - layout.cards.front().y, grabOffset, GetTickCount64());
        auto& rows = config.rows;
        int from = view.reorder.lifted(), to = view.reorder.target();
        bool commit = true;
        if (from != to) {
            ReorderState::moveToSlot(rows, from, to);
            commit = save();
            if (!commit) ReorderState::moveToSlot(rows, to, from);
        }
        const auto now = GetTickCount64();
        view.reorder.finish(commit, now);
        settings.animationFrame(now);
    }
    bool click = !moved && released.action == pressed.action && released.index == pressed.index;
    releasePointer();
    hoverBarLeave();
    if (click) activate(released);
    arrange();
    if (savePosition) {
        RECT r{};
        GetWindowRect(hwnd, &r);
        double scale = GetDpiForSystem() / 96.0;
        config.left = r.left / scale;
        config.top = r.top / scale;
        save();
    }
}

} // namespace qg
