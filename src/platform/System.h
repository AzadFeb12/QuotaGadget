#pragma once

#include "Handles.h"

namespace qg {

#ifdef __APPLE__
bool setLaunchAtLogin(bool enable);
#else
bool setWindowsStartup(bool enable);
bool systemUsesLightTheme(const wchar_t* value);

class TrayIcon {
public:
    bool update(HWND window, UINT dpi, UINT message, bool light, const wchar_t* tip);
    void remove(HWND window);
    void reset() noexcept { installed = false; }
    explicit operator bool() const noexcept { return installed; }

private:
    bool installed = false;
};

int windowMessageLoop();
#endif

} // namespace qg
