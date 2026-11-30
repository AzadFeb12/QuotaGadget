#include "System.h"
#include "core/Types.h"
#include <shellapi.h>
#include <string>

namespace qg {

bool setWindowsStartup(bool enable) {
    constexpr auto runKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
    RegKeyHandle key;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, runKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key.value, nullptr) !=
        ERROR_SUCCESS)
        return false;
    if (!enable) {
        const auto result = RegDeleteValueW(key.value, L"QuotaGadget");
        return result == ERROR_SUCCESS || result == ERROR_FILE_NOT_FOUND;
    }
    wchar_t path[32768];
    const auto size = GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path)));
    if (!size || size >= std::size(path)) return false;
    const auto command = joinText({L"\"", std::wstring_view(path, size), L"\" --startup"});
    return RegSetValueExW(key.value, L"QuotaGadget", 0, REG_SZ, reinterpret_cast<const BYTE*>(command.c_str()),
                          static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}

bool systemUsesLightTheme(const wchar_t* value) {
    DWORD light = 1;
    DWORD size = sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", value,
                 RRF_RT_REG_DWORD, nullptr, &light, &size);
    return light != 0;
}

bool TrayIcon::update(HWND window, UINT dpi, UINT message, bool light, const wchar_t* tip) {
    NOTIFYICONDATAW data{};
    data.cbSize = sizeof(data);
    data.hWnd = window;
    data.uID = 1;
    data.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    data.uCallbackMessage = message;
    IconHandle icon(static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(light ? 103 : 102),
                                                  IMAGE_ICON, GetSystemMetricsForDpi(SM_CXSMICON, dpi),
                                                  GetSystemMetricsForDpi(SM_CYSMICON, dpi), 0)));
    data.hIcon = icon.value;
    wcscpy_s(data.szTip, tip);
    installed = Shell_NotifyIconW(installed ? NIM_MODIFY : NIM_ADD, &data) != FALSE;
    return installed;
}

void TrayIcon::remove(HWND window) {
    if (!installed) return;
    NOTIFYICONDATAW data{};
    data.cbSize = sizeof(data);
    data.hWnd = window;
    data.uID = 1;
    Shell_NotifyIconW(NIM_DELETE, &data);
    installed = false;
}

int showPopupMenu(HWND window, HMENU menu, POINT screenPoint) {
    SetForegroundWindow(window);
    const auto result = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, screenPoint.x,
                                       screenPoint.y, 0, window, nullptr);
    PostMessageW(window, WM_NULL, 0, 0);
    return result;
}

int windowMessageLoop() {
    MSG message{};
    BOOL status;
    while ((status = GetMessageW(&message, nullptr, 0, 0)) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return status < 0 ? 1 : 0;
}

} // namespace qg
