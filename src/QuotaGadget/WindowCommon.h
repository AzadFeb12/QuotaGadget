#pragma once
#include "Storage.h"
#include "WinHandle.h"
#include <windows.h>
#include <dwmapi.h>
#include <shellapi.h>

inline bool systemLight(const wchar_t* value) {
    DWORD light=1, size=sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        value,RRF_RT_REG_DWORD,nullptr,&light,&size);
    return light!=0;
}

inline fs::path gadgetHome() {
    wchar_t path[32768];
    DWORD size=GetEnvironmentVariableW(L"APPDATA",path,static_cast<DWORD>(std::size(path)));
    if (!size || size>=std::size(path) || !fs::path(path).is_absolute()) throw std::runtime_error("Missing data folder");
    return fs::path(path)/L"QuotaGadget";
}

struct Options {
    fs::path config, previews;
    bool isolated=false,noTray=false,startup=false;
};
inline Options arguments(int argc,wchar_t* argv[]) {
    Options o;
    for (int i=1;i<argc;++i) {
        std::wstring_view a=argv[i];
        if (a==L"--isolated") o.isolated=true;
        else if (a==L"--no-tray") o.noTray=true;
        else if (a==L"--startup") o.startup=true;
        else if (a==L"--config" && i+1<argc) o.config=fs::absolute(argv[++i]).lexically_normal();
        else if (a==L"--render-previews" && i+1<argc) o.previews=fs::absolute(argv[++i]);
        else throw std::runtime_error("Invalid arguments");
    }
    if (o.isolated==o.config.empty() || (o.noTray && !o.isolated)) throw std::runtime_error("Isolated mode requires a config path");
    if (!o.previews.empty()) return o;
    if (o.isolated) {
        const fs::path protectedDirs[]{gadgetHome(),defaultProfile(Provider::Codex),defaultProfile(Provider::Claude)};
        if (!safePath(o.config) || !safePath(o.config.parent_path()/L"cache.json"))
            throw std::runtime_error("Choose an isolated folder");
        for (auto p=o.config;;p=p.parent_path()) {
            for (const auto& dir : protectedDirs)
                if (CompareStringOrdinal(p.c_str(),-1,dir.c_str(),-1,TRUE)==CSTR_EQUAL) throw std::runtime_error("Choose an isolated folder");
            if (p==p.root_path()) break;
        }
        if (_wcsicmp(o.config.filename().c_str(),L"cache.json")==0) throw std::runtime_error("Choose a distinct config file");
    } else o.config=gadgetHome()/L"accounts.json";
    return o;
}

inline void applyAcrylic(HWND hwnd,bool light) {
    BOOL dark=!light;
    DWORD corner=DWMWCP_ROUND,backdrop=DWMSBT_TRANSIENTWINDOW;
    DwmSetWindowAttribute(hwnd,DWMWA_USE_IMMERSIVE_DARK_MODE,&dark,sizeof(dark));
    DwmSetWindowAttribute(hwnd,DWMWA_WINDOW_CORNER_PREFERENCE,&corner,sizeof(corner));
    DwmSetWindowAttribute(hwnd,DWMWA_SYSTEMBACKDROP_TYPE,&backdrop,sizeof(backdrop));
    MARGINS glass{-1,-1,-1,-1}; DwmExtendFrameIntoClientArea(hwnd,&glass);
}

inline bool updateTrayIcon(HWND hwnd,UINT dpi,UINT message,bool lightTray,const wchar_t* tip,bool install) {
    NOTIFYICONDATAW data{};
    data.cbSize=sizeof(data); data.hWnd=hwnd; data.uID=1;
    data.uFlags=NIF_ICON|NIF_MESSAGE|NIF_TIP;
    data.uCallbackMessage=message;
    data.hIcon=static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(lightTray?103:102),
        IMAGE_ICON,GetSystemMetricsForDpi(SM_CXSMICON,dpi),GetSystemMetricsForDpi(SM_CYSMICON,dpi),LR_SHARED));
    wcscpy_s(data.szTip,tip);
    return Shell_NotifyIconW(install ? NIM_ADD : NIM_MODIFY,&data)!=FALSE;
}

inline void removeTrayIcon(HWND hwnd) {
    NOTIFYICONDATAW data{};
    data.cbSize=sizeof(data); data.hWnd=hwnd; data.uID=1;
    Shell_NotifyIconW(NIM_DELETE,&data);
}

inline int windowMessageLoop() {
    MSG msg{}; BOOL status;
    while ((status=GetMessageW(&msg,nullptr,0,0))>0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    return status<0?1:0;
}

template<class T> int runWindow(HINSTANCE instance,const wchar_t* mutexName,
                                int (*renderPreviews)(const fs::path&),bool allowStartup) {
    int argc=0;
    auto argv=CommandLineToArgvW(GetCommandLineW(),&argc);
    if (!argv) return 1;
    Options options;
    try { options=arguments(argc,argv); }
    catch (...) { LocalFree(argv); return 2; }
    LocalFree(argv);
    if (options.startup && !allowStartup) return 2;
    if (FAILED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED))) return 1;
    int result=1;
    const bool interactive=!options.isolated && options.previews.empty();
    try {
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        if (!options.previews.empty()) result=renderPreviews(options.previews);
        else {
            WinHandle mutex(options.isolated ? nullptr : CreateMutexW(nullptr,FALSE,mutexName));
            if (!options.isolated && (!mutex.value || GetLastError()==ERROR_ALREADY_EXISTS)) result=mutex.value?0:1;
            else { T app(std::move(options)); result=app.show(instance); }
        }
    } catch (...) {
        if (interactive)
            MessageBoxW(nullptr,L"Could not load gadget settings. Check accounts.json and reopen the gadget.",L"QuotaGadget",MB_OK|MB_ICONERROR);
    }
    CoUninitialize();
    return result;
}
