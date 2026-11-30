#include "AppSurface.h"
#include "MinimalLayout.h"
#include "Providers.h"
#include "WindowCommon.h"
#include <windowsx.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <thread>

namespace {
constexpr UINT refreshMessage=WM_APP+1, detectedMessage=WM_APP+2, finishedMessage=WM_APP+3, trayEvent=WM_APP+4;
constexpr UINT_PTR pollTimer=1, clockTimer=2;
constexpr wchar_t windowClass[]=L"QuotaGadget.Minimal.Cpp";
constexpr UINT resizeFlags=SWP_NOZORDER|SWP_NOACTIVATE;

int minimalPreviews(const fs::path& directory) {
    fs::create_directories(directory);
    constexpr int64_t now=1800000000;
    Quota codex,gemini;
    codex.windows={{"5h",14,now+4*3600+48*60},{"Week",62,now+6*86400+22*3600}};
    gemini.windows={{"Gemini Week",32,now+3*86400+7*3600}};
    std::vector<Row> rows{{{Provider::Codex,{}},codex},{{Provider::Antigravity,{}},gemini}};
    Renderer renderer;
    for (bool light:{false,true}) {
        auto layout=makeMinimalLayout(rows,light,now);
        savePreviewPng(renderer,layout,directory/(light?L"minimal-light.png":L"minimal-dark.png"),layout.cornerRadius);
    }
    auto waiting=makeMinimalLayout({},false,now);
    savePreviewPng(renderer,waiting,directory/L"minimal-waiting-dark.png",waiting.cornerRadius);
    return 0;
}

struct DesktopJob {
    Provider provider;
    std::optional<Quota> result;
    std::jthread thread;
};

class MinimalWindow {
    Options options;
    Config config;
    HWND hwnd{};
    UINT dpi=96,taskbar=RegisterWindowMessageW(L"TaskbarCreated");
    bool light=false,lightTray=false,tray=false,closing=false,captured=false,moved=false;
    POINT start{};
    RECT atPress{};
    AppSurface surface;
    Layout layout;
    std::vector<Row> rows;
    std::array<DesktopJob,2> jobs{{{Provider::Codex,{},{}},{Provider::Antigravity,{},{}}}};

    int pixels(double dip) const { return static_cast<int>(std::lround(dip*dpi/96.0)); }
    void arrange() {
        layout=makeMinimalLayout(rows,light,nowSeconds());
        RECT bounds{};
        GetWindowRect(hwnd,&bounds);
        int w=pixels(layout.width), h=pixels(layout.height);
        LONG x=bounds.left,y=bounds.top;
        MONITORINFO monitor{sizeof(monitor),{},{},0};
        if (!captured && GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&monitor)) {
            const auto& work=monitor.rcWork;
            x=std::clamp(x,work.left,std::max(work.left,work.right-w));
            y=std::clamp(y,work.top,std::max(work.top,work.bottom-h));
        }
        if (x!=bounds.left || y!=bounds.top || w!=bounds.right-bounds.left || h!=bounds.bottom-bounds.top)
            SetWindowPos(hwnd,nullptr,x,y,w,h,resizeFlags);
        InvalidateRect(hwnd,nullptr,FALSE);
    }
    void updateTray() {
        if (!closing && !options.noTray)
            tray=updateTrayIcon(hwnd,dpi,trayEvent,lightTray,L"QuotaGadget",!tray);
    }
    void theme() {
        light=config.lightTheme(systemLight(L"AppsUseLightTheme"));
        lightTray=systemLight(L"SystemUsesLightTheme");
        applyAcrylic(hwnd,light);
        arrange(); updateTray();
    }
    void refresh() {
        if (closing) return;
        if (options.isolated) {
            rows=loadDesktopCache(options.config.parent_path()/L"cache.json");
            arrange();
            return;
        }
        for (size_t index=0;index<jobs.size();++index) {
            auto& job=jobs[index];
            if (job.thread.joinable()) continue;
            job.thread=std::jthread([window=hwnd,&job,index](std::stop_token stop) {
                try {
                    if (!stop.stop_requested() && hasDesktopProvider(job.provider)) {
                        PostMessageW(window,detectedMessage,index,0);
                        job.result=fetchDesktopQuota(job.provider,stop);
                    }
                } catch (...) {
                    job.result.emplace().error="Offline";
                }
                PostMessageW(window,finishedMessage,index,0);
            });
        }
    }
    void updateRow(DesktopJob& job,bool finished) {
        if (!job.thread.joinable()) return;
        if (finished) job.thread.join();
        if (closing) {
            if (std::none_of(jobs.begin(),jobs.end(),[](const auto& j){return j.thread.joinable();}))
                DestroyWindow(hwnd);
            return;
        }
        auto it=std::lower_bound(rows.begin(),rows.end(),job.provider,
            [](const Row& row,Provider p){return row.account.provider<p;});
        bool found=it!=rows.end() && it->account.provider==job.provider;
        if (!finished || job.result) {
            if (!found) it=rows.emplace(it,Row{{job.provider,{}},{}});
            if (finished) { it->quota=std::move(*job.result); job.result.reset(); }
        } else if (found) rows.erase(it);
        arrange();
    }
    void close() {
        if (closing) return;
        closing=true;
        KillTimer(hwnd,pollTimer); KillTimer(hwnd,clockTimer);
        ShowWindow(hwnd,SW_HIDE);
        bool pending=false;
        for (auto& job:jobs) if (job.thread.joinable()) {
            pending=true; job.thread.request_stop();
        }
        if (!pending) DestroyWindow(hwnd);
    }
    void trayMenu() {
        HMENU menu=CreatePopupMenu();
        if (!menu) return;
        AppendMenuW(menu,MF_STRING,1,L"Exit");
        POINT p{}; GetCursorPos(&p); SetForegroundWindow(hwnd);
        int choice=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_NONOTIFY|TPM_RIGHTBUTTON,p.x,p.y,0,hwnd,nullptr);
        DestroyMenu(menu); PostMessageW(hwnd,WM_NULL,0,0);
        if (choice==1) close();
    }
    void drag(POINT p) {
        if (!captured) return;
        ClientToScreen(hwnd,&p);
        LONG dx=p.x-start.x,dy=p.y-start.y;
        if (!moved && std::abs(dx)<pixels(4) && std::abs(dy)<pixels(4)) return;
        moved=true;
        SetWindowPos(hwnd,nullptr,atPress.left+dx,atPress.top+dy,0,0,resizeFlags|SWP_NOSIZE);
    }
    void endDrag() {
        if (!captured) return;
        captured=false; ReleaseCapture();
        if (!moved) return;
        arrange();
        RECT r{}; GetWindowRect(hwnd,&r);
        // Full and Minimal persist absolute virtual-desktop coordinates in system DIPs.
        double scale=GetDpiForSystem()/96.0;
        saveMinimalPosition(options.config,r.left/scale,r.top/scale);
    }
    LRESULT message(UINT msg,WPARAM wp,LPARAM lp) {
        if (taskbar && msg==taskbar) {tray=false; updateTray(); return 0;}
        switch (msg) {
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{}; BeginPaint(hwnd,&ps);
            surface.paint(hwnd,layout,dpi);
            EndPaint(hwnd,&ps); return 0;
        }
        case refreshMessage: case WM_LBUTTONDBLCLK: refresh(); return 0;
        case detectedMessage: case finishedMessage:
            if (wp<jobs.size()) updateRow(jobs[wp],msg==finishedMessage);
            return 0;
        case WM_TIMER:
            if (!closing && wp==pollTimer) refresh();
            if (!closing && wp==clockTimer) {arrange(); if (!tray) updateTray();}
            return 0;
        case WM_SETTINGCHANGE: case WM_THEMECHANGED: theme(); return 0;
        case WM_DPICHANGED: {
            dpi=HIWORD(wp);
            auto r=reinterpret_cast<const RECT*>(lp);
            SetWindowPos(hwnd,nullptr,r->left,r->top,0,0,resizeFlags|SWP_NOSIZE);
            arrange(); updateTray(); return 0;
        }
        case WM_LBUTTONDOWN:
            start={GET_X_LPARAM(lp),GET_Y_LPARAM(lp)}; ClientToScreen(hwnd,&start);
            GetWindowRect(hwnd,&atPress); captured=true; moved=false; SetCapture(hwnd); return 0;
        case WM_MOUSEMOVE: drag({GET_X_LPARAM(lp),GET_Y_LPARAM(lp)}); return 0;
        case WM_LBUTTONUP: endDrag(); return 0;
        case WM_CAPTURECHANGED: captured=false; return 0;
        case trayEvent:
            if (closing) return 0;
            if (lp==WM_LBUTTONUP) {
                config.hidden=IsWindowVisible(hwnd)!=FALSE;
                ShowWindow(hwnd,config.hidden?SW_HIDE:SW_SHOWNOACTIVATE);
                saveMinimalHidden(options.config,config.hidden);
            } else if (lp==WM_RBUTTONUP) trayMenu();
            return 0;
        case WM_CLOSE: close(); return 0;
        case WM_DESTROY:
            if (tray) removeTrayIcon(hwnd);
            PostQuitMessage(0); return 0;
        }
        return DefWindowProcW(hwnd,msg,wp,lp);
    }
    static LRESULT CALLBACK proc(HWND window,UINT msg,WPARAM wp,LPARAM lp) noexcept {
        auto self=reinterpret_cast<MinimalWindow*>(GetWindowLongPtrW(window,GWLP_USERDATA));
        if (msg==WM_NCCREATE) {
            self=static_cast<MinimalWindow*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            self->hwnd=window;
            SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
        }
        if (!self) return DefWindowProcW(window,msg,wp,lp);
        try { return self->message(msg,wp,lp); }
        catch (...) {
            // The card has no settings view. Never expose provider or configuration data.
            return 0;
        }
    }
public:
    explicit MinimalWindow(Options opt):options(std::move(opt)),config(loadConfig(options.config)) {}
    int show(HINSTANCE module) {
        WNDCLASSW wc{}; wc.lpfnWndProc=proc; wc.hInstance=module; wc.style=CS_DBLCLKS;
        wc.lpszClassName=windowClass; wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
        wc.hIcon=LoadIconW(module,MAKEINTRESOURCEW(101));
        if (!RegisterClassW(&wc)) return 1;
        dpi=GetDpiForSystem();
        layout=makeMinimalLayout({},false,nowSeconds());
        auto position=[&](std::optional<double> v,int fallback) {
            return v ? pixels(std::clamp(*v,-1000000.0,1000000.0)) : fallback;
        };
        DWORD style=WS_EX_TOOLWINDOW|WS_EX_NOREDIRECTIONBITMAP|(config.alwaysOnTop?WS_EX_TOPMOST:0);
        if (!CreateWindowExW(style,windowClass,L"QuotaGadget",WS_POPUP,
            position(config.left,GetSystemMetrics(SM_CXSCREEN)-pixels(layout.width+20)),
            position(config.top,pixels(20)),pixels(layout.width),pixels(layout.height),nullptr,nullptr,module,this)) return 1;
        dpi=GetDpiForWindow(hwnd); theme();
        if (!config.hidden || !tray) ShowWindow(hwnd,SW_SHOWNOACTIVATE);
        UpdateWindow(hwnd);
        SetTimer(hwnd,pollTimer,300000,nullptr); SetTimer(hwnd,clockTimer,30000,nullptr);
        PostMessageW(hwnd,refreshMessage,0,0);
        return windowMessageLoop();
    }
};
}

int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int) {
    return runWindow<MinimalWindow>(instance,L"Local\\QuotaGadget.Minimal",minimalPreviews,false);
}
