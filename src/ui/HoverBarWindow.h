#pragma once
#ifdef _WIN32
#include "TooltipWindow.h"
#else
#include "Layout.h"
#endif

namespace qg {

Layout makeHoverBarLayout(bool light, bool below, float spin, Action hoveredAction = Action::Surface);

#ifdef _WIN32
struct HoverBarPlacement {
    RECT rect;
    bool below;
};
HoverBarPlacement placeHoverBarRect(RECT card, RECT work, LONG barWidth, LONG barHeight);

class HoverBarWindow {
public:
    static constexpr UINT pointer = WM_APP + 5;
    static constexpr UINT selected = WM_APP + 6;

    explicit HoverBarWindow(TooltipWindow& tooltips) : tooltip(tooltips) {}
    ~HoverBarWindow();
    void show(HWND owner, UINT dpi, bool light, float spin, bool topmost);
    void hide();
    bool visible() const { return showing; }
    bool ownsPointWindow(HWND target) const { return showing && target == window; }

private:
    static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM) noexcept;
    LRESULT message(UINT, WPARAM, LPARAM);
    Hit hit(LPARAM) const;
    bool paint(bool commit = false);

    HWND window{}, owner{};
    Surface surface;
    TooltipWindow& tooltip;
    HoverBarPlacement placement{};
    Layout layout;
    UINT dpi = 0;
    float spin = 0;
    Action hovered = Action::Surface, pressed = Action::Surface;
    bool showing = false, topmost = false;
};

#endif
} // namespace qg
