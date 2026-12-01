#pragma once
#include "Surface.h"

namespace qg {

Layout makePopupMenuLayout(Surface&, const MenuItems&, bool light, UINT dpi, int active = -1);
RECT placePopupMenuRect(RECT work, POINT anchor, SIZE size, LONG gap, bool tray);
int stepMenuIndex(const MenuItems&, int active, WPARAM key);

class PopupMenuWindow {
public:
    static constexpr UINT selected = WM_APP + 4;
    ~PopupMenuWindow();
    void show(HWND owner, POINT anchor, bool tray, bool light, const MenuItems&);
    void hide();
    bool visible() const { return showing; }

private:
    Surface surface;
    Layout layout;
    MenuItems items{};
    HWND window{}, owner{};
    UINT dpi = 96;
    int active = -1;
    bool showing = false, mouseActive = false, tracking = false;

    int hit(LPARAM) const;
    void highlight(int index);
    void choose(int index);
    LRESULT message(UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM);
};

} // namespace qg
