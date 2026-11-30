#include "ui/Surface.h"
#include <dwmapi.h>
#include <stdexcept>

namespace qg::test {

void windowChrome() {
    const auto require = [](bool condition, const char* message) {
        if (!condition) throw std::runtime_error(message);
    };
    struct Popup {
        HWND hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOREDIRECTIONBITMAP, L"STATIC", L"", WS_POPUP, -3200,
                                    -3200, 128, 128, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        ~Popup() {
            if (hwnd) DestroyWindow(hwnd);
        }
    } popup;
    require(popup.hwnd && !IsWindowVisible(popup.hwnd), "create hidden popup for the DWM test");
    for (bool light : {false, true}) {
        applyFramelessChrome(popup.hwnd, light);
        require((GetWindowLongPtrW(popup.hwnd, GWL_EXSTYLE) & WS_EX_NOREDIRECTIONBITMAP) != 0,
                "chrome preserves the DirectComposition no-redirection style");
        BOOL enabled = TRUE;
        require(
            SUCCEEDED(DwmGetWindowAttribute(popup.hwnd, DWMWA_NCRENDERING_ENABLED, &enabled, sizeof(enabled))) &&
                enabled == FALSE,
            "DWM non-client rendering is disabled");
    }
}

} // namespace qg::test
