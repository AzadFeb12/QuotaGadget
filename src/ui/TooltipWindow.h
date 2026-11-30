#pragma once

#include "Surface.h"

namespace qg {

class TooltipWindow {
public:
    ~TooltipWindow();
    void show(HWND owner, POINT anchor, UINT dpi, bool light, const std::wstring& text);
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
