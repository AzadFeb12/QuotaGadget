#pragma once

#include "Surface.h"

namespace qg {

POINT tooltipOrigin(RECT owner, RECT work, POINT anchor, SIZE size, LONG gap);
Layout makeTooltipLayout(Surface&, std::wstring_view, bool light, float maxWidth, float maxHeight);

class TooltipWindow {
public:
    ~TooltipWindow();
    void show(HWND owner, POINT anchor, UINT dpi, bool light, std::wstring_view text);
    void hide();
    bool visible() const noexcept { return showing; }

private:
    static LRESULT CALLBACK windowProc(HWND, UINT, WPARAM, LPARAM);
    HWND window{};
    Surface surface;
    std::wstring shownText;
    bool showing = false;
    bool lightTheme = false;
    UINT shownDpi = 0;
};

} // namespace qg
