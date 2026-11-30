#include "AppSurface.h"
#include "Providers.h"
#include "WinHandle.h"
#include <windowsx.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <algorithm>
#include <cmath>
#include <ctime>
#include <memory>
#include <thread>

namespace {
constexpr UINT finished=WM_APP+1, trayEvent=WM_APP+2, initialRefresh=WM_APP+3;
constexpr UINT_PTR pollTimer=1, clockTimer=2, spinTimer=3;
constexpr wchar_t windowClass[]=L"QuotaGadget.Desktop.Cpp";
constexpr wchar_t runKey[]=L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

bool systemLight(const wchar_t* value) {
    DWORD light=1, size=sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        value,RRF_RT_REG_DWORD,nullptr,&light,&size);
    return light!=0;
}
bool setStartup(bool enable) {
    HKEY key{};
    if (RegCreateKeyExW(HKEY_CURRENT_USER,runKey,0,nullptr,0,KEY_SET_VALUE,nullptr,&key,nullptr)!=ERROR_SUCCESS) return false;
    LSTATUS result=ERROR_INVALID_DATA;
    if (enable) {
        wchar_t path[32768];
        DWORD size=GetModuleFileNameW(nullptr,path,static_cast<DWORD>(std::size(path)));
        if (size && size<std::size(path)) {
            auto command=L"\""+std::wstring(path,size)+L"\" --startup";
            result=RegSetValueExW(key,L"QuotaGadget",0,REG_SZ,reinterpret_cast<const BYTE*>(command.c_str()),
                static_cast<DWORD>((command.size()+1)*sizeof(wchar_t)));
        }
    } else {
        result=RegDeleteValueW(key,L"QuotaGadget");
        if (result==ERROR_FILE_NOT_FOUND) result=ERROR_SUCCESS;
    }
    RegCloseKey(key);
    return result==ERROR_SUCCESS;
}
fs::path gadgetHome() {
    wchar_t path[32768];
    DWORD size=GetEnvironmentVariableW(L"APPDATA",path,static_cast<DWORD>(std::size(path)));
    if (!size || size>=std::size(path) || !fs::path(path).is_absolute()) throw std::runtime_error("Missing data folder");
    return fs::path(path)/L"QuotaGadget";
}
Account newAccount(Provider p,const fs::path& home) {
    if (p==Provider::Antigravity) return {p,{}};
    GUID id{};
    wchar_t buf[40]{};
    if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id,buf,40)) throw std::runtime_error("Profile creation failed");
    std::wstring key;
    for (wchar_t ch:std::wstring_view(buf)) if (iswxdigit(ch)) key+=ch;
    return {p,home/L"profiles"/key};
}
bool sameEmail(const std::string& a,const std::string& b) {
    return !a.empty() && !b.empty() && CompareStringOrdinal(wide(a).c_str(),-1,wide(b).c_str(),-1,TRUE)==CSTR_EQUAL;
}
struct Options {
    fs::path config, previews;
    bool isolated=false,noTray=false,startup=false;
};
Options arguments(int argc,wchar_t* argv[]) {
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
        auto home=gadgetHome();
        if (!safePath(o.config) || !safePath(o.config.parent_path()/L"cache.json"))
            throw std::runtime_error("Choose an isolated folder");
        for (auto p=o.config;;p=p.parent_path()) {
            if (CompareStringOrdinal(p.c_str(),-1,home.c_str(),-1,TRUE)==CSTR_EQUAL) throw std::runtime_error("Choose an isolated folder");
            if (p==p.root_path()) break;
        }
        if (_wcsicmp(o.config.filename().c_str(),L"cache.json")==0) throw std::runtime_error("Choose a distinct config file");
    } else o.config=gadgetHome()/L"accounts.json";
    return o;
}
enum class Operation { Fetch, Add, Discover };
struct Work {
    Operation op;
    Account account;
    Quota quota;
    std::vector<Account> found;
    bool success=false;
    bool manual=false, repeatManual=false;
    std::jthread thread;
    Work(Operation task,Account a):op(task),account(std::move(a)) {}
};

class Gadget {
    Options options;
    fs::path home,cache;
    Config config;
    HWND hwnd{},tooltip{};
    UINT taskbar=RegisterWindowMessageW(L"TaskbarCreated");
    bool tray=false,lightTray=false,closing=false,firstLaunch=false;
    View view;
    Layout layout;
    AppSurface surface;
    std::wstring tip;
    TOOLINFOW tool{};
    Hit pressed;
    POINT start{};
    RECT atPress{};
    bool captured=false,moved=false;
    UINT dpi=96;
    std::vector<std::unique_ptr<Work>> jobs;

    bool save() {
        try { saveConfig(options.config,config); return true; }
        catch (...) { view.status=L"Could not save settings. Check folder permissions."; return false; }
    }
    bool cached() {
        try { saveCache(cache,config); return true; }
        catch (...) { view.status=L"Could not save the latest quotas."; return false; }
    }
    auto find(const Account& a) {
        return std::find_if(config.rows.begin(),config.rows.end(),[&](const Row& r){return r.account==a;});
    }
    bool contains(const Account& a) { return find(a)!=config.rows.end(); }
    int pixels(float dip) const { return static_cast<int>(std::lround(dip*dpi/96.0f)); }
    float dips(int px) const { return static_cast<float>(px)*96.0f/dpi; }
    Hit hit(LPARAM lp) const { return layout.hit(dips(GET_X_LPARAM(lp)),dips(GET_Y_LPARAM(lp))); }
    void arrange() {
        if (!hwnd || closing) return;
        RECT r{}; GetWindowRect(hwnd,&r);
        MONITORINFO info{sizeof(info),{},{},0};
        bool monitor=GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&info)!=FALSE;
        if (monitor) {
            view.maxHeight=dips(info.rcWork.bottom-info.rcWork.top)-8;
            view.maxWidth=dips(info.rcWork.right-info.rcWork.left)-8;
        }
        view.now=nowSeconds();
        layout=makeLayout(config,view); view.scroll=layout.scroll;
        int w=pixels(layout.width),h=pixels(layout.height);
        int x=r.left,y=r.top;
        if (monitor && !captured) {
            x=std::clamp<LONG>(x,info.rcWork.left,std::max(info.rcWork.left,info.rcWork.right-w));
            y=std::clamp<LONG>(y,info.rcWork.top,std::max(info.rcWork.top,info.rcWork.bottom-h));
        }
        if (w!=r.right-r.left || h!=r.bottom-r.top || x!=r.left || y!=r.top)
            SetWindowPos(hwnd,nullptr,x,y,w,h,SWP_NOZORDER|SWP_NOACTIVATE);
        InvalidateRect(hwnd,nullptr,FALSE);
    }
    void theme() {
        view.light=config.lightTheme(systemLight(L"AppsUseLightTheme"));
        lightTray=systemLight(L"SystemUsesLightTheme");
        BOOL dark=!view.light;
        DWORD corner=DWMWCP_ROUND,backdrop=DWMSBT_TRANSIENTWINDOW;
        DwmSetWindowAttribute(hwnd,DWMWA_USE_IMMERSIVE_DARK_MODE,&dark,sizeof(dark));
        DwmSetWindowAttribute(hwnd,DWMWA_WINDOW_CORNER_PREFERENCE,&corner,sizeof(corner));
        DwmSetWindowAttribute(hwnd,DWMWA_SYSTEMBACKDROP_TYPE,&backdrop,sizeof(backdrop));
        MARGINS glass{-1,-1,-1,-1}; DwmExtendFrameIntoClientArea(hwnd,&glass);
    }
    std::wstring summary() const {
        std::wstring result=L"Quota";
        for (size_t i=0;i<config.rows.size() && result.size()<127;++i) {
            auto& row=config.rows[i];
            result+=L"\n"+wide(shortLabel(config.rows,i))+L" ";
            if (row.quota.windows.empty()) {result+=L"—"; continue;}
            int64_t next=0;
            for (auto& w:row.quota.windows) {
                result+=wide(w.name)+L" "+std::to_wstring(std::lround(100-w.used))+L"% ";
                if (w.reset>view.now && (!next || w.reset<next)) next=w.reset;
            }
            if (next) {
                tm local{};
                if (localtime_s(&local,&next)==0) {
                    wchar_t stamp[32];
                    if (wcsftime(stamp,32,L"%a %H:%M",&local)) result+=L"· "+std::wstring(stamp);
                }
            }
        }
        return result.substr(0,127);
    }
    void updateTray(bool install=false) {
        if (options.noTray || closing) return;
        NOTIFYICONDATAW data{};
        data.cbSize=sizeof(data); data.hWnd=hwnd; data.uID=1;
        data.uFlags=NIF_ICON|NIF_MESSAGE|NIF_TIP;
        data.uCallbackMessage=trayEvent;
        data.hIcon=static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(lightTray?103:102),
            IMAGE_ICON,GetSystemMetricsForDpi(SM_CXSMICON,dpi),GetSystemMetricsForDpi(SM_CYSMICON,dpi),LR_SHARED));
        auto message=summary(); wcscpy_s(data.szTip,message.c_str());
        if (install || !tray) tray=Shell_NotifyIconW(NIM_ADD,&data)!=FALSE;
        else Shell_NotifyIconW(NIM_MODIFY,&data);
    }
    void visibility(bool show) {
        if (!show && !tray) {view.status=L"The notification area is unavailable."; arrange(); return;}
        ShowWindow(hwnd,show?SW_SHOW:SW_HIDE);
        config.hidden=!show; save();
        if (show) SetForegroundWindow(hwnd);
    }
    void trayMenu() {
        HMENU menu=CreatePopupMenu();
        if (!menu) return;
        AppendMenuW(menu,MF_STRING,1,IsWindowVisible(hwnd)?L"Hide gadget":L"Show gadget");
        AppendMenuW(menu,MF_STRING,2,L"Refresh"); AppendMenuW(menu,MF_STRING,3,L"Quit");
        POINT p{}; GetCursorPos(&p); SetForegroundWindow(hwnd);
        int choice=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_NONOTIFY|TPM_RIGHTBUTTON,p.x,p.y,0,hwnd,nullptr);
        DestroyMenu(menu); PostMessageW(hwnd,WM_NULL,0,0);
        if (choice==1) visibility(!IsWindowVisible(hwnd));
        if (choice==2) refresh(true);
        if (choice==3) close();
    }
    template<class F> void run(Operation op,Account a,F execute) {
        auto job=std::make_unique<Work>(op,std::move(a));
        auto* work=job.get();
        jobs.push_back(std::move(job));
        try {
            work->thread=std::jthread([window=hwnd,work,fn=std::move(execute)](std::stop_token stop) {
                try { fn(*work,stop); } catch (...) { work->quota.error="Could not load quota"; }
                PostMessageW(window,finished,0,reinterpret_cast<LPARAM>(work));
            });
        } catch (...) { jobs.pop_back(); throw; }
    }
    void fetch(const Account& a,bool manual) {
        if (options.isolated || closing) return;
        for (const auto& j:jobs) if (j->op==Operation::Fetch && j->account==a) {
            if (manual && !j->manual) j->repeatManual=true;
            return;
        }
        run(Operation::Fetch,a,[dir=home,manual](Work& w,std::stop_token stop) {
            w.quota=fetchQuota(w.account,dir,manual,stop);
        });
        jobs.back()->manual=manual;
        SetTimer(hwnd,spinTimer,40,nullptr);
    }
    void refresh(bool manual) {
        for (auto& row:config.rows) fetch(row.account,manual);
        arrange();
    }
    void insert(const Account& a) {
        if (contains(a)) return;
        config.rows.push_back({a,{}});
        if (!save()) {config.rows.pop_back(); return;}
        fetch(a,false);
    }
    void add(Provider provider) {
        Account local{provider,defaultProfile(provider)};
        if (view.signingIn || (provider==Provider::Antigravity && contains(local))) return;
        if (options.isolated) {view.status=L"Sign-in is unavailable in isolated mode."; arrange(); return;}
        bool tryDefault=!contains(local);
        std::vector<std::pair<Account,std::string>> existing;
        for (auto& row:config.rows) if (row.account.provider==provider) existing.emplace_back(row.account,row.quota.email);
        view.signingIn=true; view.status=L"Checking sign-in…";
        run(Operation::Add,local,[dir=home,tryDefault,existing=std::move(existing)](Work& w,std::stop_token stop) {
            auto duplicate=[&](const Account& a) {
                if (a.provider==Provider::Antigravity || existing.empty()) return false;
                const auto email=localEmail(a,dir);
                return !email.empty() && std::any_of(existing.begin(),existing.end(),[&](const auto& entry) {
                    const auto current=localEmail(entry.first,dir);
                    return sameEmail(current.empty()?entry.second:current,email);
                });
            };
            if (tryDefault && canImport(w.account) && !duplicate(w.account)) { w.success=!stop.stop_requested(); return; }
            if (stop.stop_requested()) return;
            w.account=newAccount(w.account.provider,dir);
            w.success=login(w.account,dir,stop);
            if (w.success && duplicate(w.account)) {
                w.success=false; w.quota.error="This account is already shown.";
            }
        });
        view.status=L"Waiting for sign-in…"; arrange();
    }
    void done(Work* work) {
        auto job=std::find_if(jobs.begin(),jobs.end(),[&](const auto& p){return p.get()==work;});
        if (job==jobs.end()) return;
        // Joining establishes visibility of worker results before accessing them.
        (*job)->thread.join();
        auto result=std::move(*job); jobs.erase(job);
        if (closing) { if (jobs.empty()) DestroyWindow(hwnd); return; }
        if (result->op==Operation::Discover) {
            for (auto& a:result->found) insert(a);
        } else if (result->op==Operation::Add) {
            view.signingIn=false;
            if (result->thread.get_stop_token().stop_requested()) view.status=L"Sign-in cancelled.";
            else if (result->success) {view.status.clear(); insert(result->account);}
            else view.status=result->quota.error.empty()?L"Sign-in failed. Check the installed CLI.":wide(result->quota.error);
        } else if (auto row=find(result->account); row!=config.rows.end()) {
            if (!result->quota.windows.empty()) {
                if (!result->quota.fetched) result->quota.fetched=nowSeconds();
                row->quota=std::move(result->quota); cached();
            } else if (!result->quota.email.empty() && !row->quota.email.empty() && !sameEmail(row->quota.email,result->quota.email)) {
                row->quota=std::move(result->quota); cached();
            } else row->quota.error=result->quota.error.empty()?"Quota unavailable":result->quota.error;
            if (result->repeatManual) fetch(result->account,true);
        }
        if (std::none_of(jobs.begin(),jobs.end(),[](const auto& j){return j->op==Operation::Fetch;})) {
            KillTimer(hwnd,spinTimer); view.spin=0;
        }
        arrange(); updateTray();
    }
    void close() {
        if (closing) return;
        closing=true;
        for (UINT_PTR id:{pollTimer,clockTimer,spinTimer}) KillTimer(hwnd,id);
        for (auto& job:jobs) job->thread.request_stop();
        ShowWindow(hwnd,SW_HIDE);
        if (jobs.empty()) DestroyWindow(hwnd);
    }
    void cancelDrag() {
        captured=false; moved=false; view.drag=-1; view.slot=-1;
        if (GetCapture()==hwnd) ReleaseCapture();
    }
    void clearTip() {
        if (tooltip && !tip.empty()) SendMessageW(tooltip,TTM_TRACKACTIVATE,FALSE,reinterpret_cast<LPARAM>(&tool));
        tip.clear();
    }
    void hover(LPARAM lp) {
        if (captured || !tooltip) return;
        auto next=hit(lp).tip;
        if (next.empty()) {clearTip(); return;}
        tip=std::move(next); tool.lpszText=tip.data();
        SendMessageW(tooltip,TTM_UPDATETIPTEXTW,0,reinterpret_cast<LPARAM>(&tool));
        POINT p{GET_X_LPARAM(lp)+pixels(12),GET_Y_LPARAM(lp)+pixels(18)};
        ClientToScreen(hwnd,&p);
        SendMessageW(tooltip,TTM_TRACKPOSITION,0,MAKELPARAM(p.x,p.y));
        SendMessageW(tooltip,TTM_TRACKACTIVATE,TRUE,reinterpret_cast<LPARAM>(&tool));
    }
    void activate(Hit button) {
        switch (button.action) {
        case Action::Refresh: refresh(true); return;
        case Action::Collapse:
            config.collapsed=!config.collapsed;
            view.face=config.collapsed?Face::Compact:Face::Expanded; view.scroll=0; save(); break;
        case Action::Settings: view.face=Face::Settings; view.scroll=0; break;
        case Action::Done: view.face=config.collapsed?Face::Compact:Face::Expanded; view.scroll=0; break;
        case Action::Remove:
            if (button.index>=0 && static_cast<size_t>(button.index)<config.rows.size()) {
                auto it=config.rows.begin()+button.index;
                auto old=std::move(*it); config.rows.erase(it);
                if (!save()) config.rows.insert(config.rows.begin()+button.index,std::move(old));
                else cached();
            }
            break;
        case Action::AddCodex: add(Provider::Codex); return;
        case Action::AddClaude: add(Provider::Claude); return;
        case Action::AddAntigravity: add(Provider::Antigravity); return;
        case Action::Cancel:
            for (const auto& j:jobs) if (j->op==Operation::Add) j->thread.request_stop();
            view.status=L"Cancelling sign-in…"; break;
        case Action::AlwaysOnTop:
            config.alwaysOnTop=!config.alwaysOnTop;
            if (!save()) config.alwaysOnTop=!config.alwaysOnTop;
            SetWindowPos(hwnd,config.alwaysOnTop?HWND_TOPMOST:HWND_NOTOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
            break;
        case Action::StartWithWindows: {
            bool wanted=!config.startWithWindows;
            if (!options.isolated && !setStartup(wanted)) {view.status=L"Could not change Windows startup."; break;}
            config.startWithWindows=wanted;
            if (!save()) {config.startWithWindows=!wanted; if (!options.isolated) setStartup(!wanted);}
            break;
        }
        case Action::ThemeAuto: case Action::ThemeDark: case Action::ThemeLight:
            config.theme=button.action==Action::ThemeDark?"dark":button.action==Action::ThemeLight?"light":"auto";
            save(); theme(); break;
        case Action::Hide: visibility(false); return;
        case Action::Quit: close(); return;
        default: return;
        }
        arrange(); updateTray();
    }
    void mouseMove(LPARAM lp) {
        if (!captured) {
            if (!tip.empty() && hit(lp).tip!=tip) clearTip();
            if (tip.empty()) {
                TRACKMOUSEEVENT track{sizeof(track),TME_HOVER|TME_LEAVE,hwnd,HOVER_DEFAULT};
                TrackMouseEvent(&track);
            }
            return;
        }
        POINT p{}; GetCursorPos(&p);
        if (!moved && (abs(p.x-start.x)>=GetSystemMetrics(SM_CXDRAG) || abs(p.y-start.y)>=GetSystemMetrics(SM_CYDRAG))) moved=true;
        if (!moved) return;
        if (pressed.action==Action::Account && view.face!=Face::Compact) {
            view.drag=pressed.index; view.slot=layout.dropSlot(dips(GET_Y_LPARAM(lp))); arrange();
        } else if (pressed.action==Action::Surface) {
            SetWindowPos(hwnd,nullptr,atPress.left+p.x-start.x,atPress.top+p.y-start.y,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
        }
    }
    void mouseUp(LPARAM lp) {
        if (!captured) return;
        Hit released=hit(lp);
        if (view.drag>=0 && view.slot>=0) {
            auto& rows=config.rows;
            int from=view.drag,to=layout.dropDestination(from,view.slot);
            if (from!=to && static_cast<size_t>(from)<rows.size() && static_cast<size_t>(to)<rows.size()) {
                auto move=[&](int a,int b) {
                    auto row=std::move(rows[a]); rows.erase(rows.begin()+a);
                    rows.insert(rows.begin()+b,std::move(row));
                };
                move(from,to); if (!save()) move(to,from);
            }
        } else if (moved && pressed.action==Action::Surface) {
            RECT r{}; GetWindowRect(hwnd,&r);
            double scale=GetDpiForSystem()/96.0;
            config.left=r.left/scale; config.top=r.top/scale; save();
        }
        bool click=!moved && released.action==pressed.action && released.index==pressed.index;
        cancelDrag();
        if (click) activate(released);
        arrange();
    }
    LRESULT message(UINT msg,WPARAM wp,LPARAM lp) {
        if (taskbar && msg==taskbar) {tray=false; updateTray(true); return 0;}
        switch (msg) {
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{}; BeginPaint(hwnd,&ps);
            bool ok=surface.paint(hwnd,layout,dpi);
            EndPaint(hwnd,&ps);
            if (!ok) view.status=L"Graphics device unavailable.";
            return 0;
        }
        case initialRefresh:
            if (firstLaunch && !options.isolated) {
                run(Operation::Discover,{},[](Work& w,std::stop_token stop) {
                    for (auto p:{Provider::Codex,Provider::Claude,Provider::Antigravity}) {
                        Account a{p,defaultProfile(p)};
                        if (!stop.stop_requested() && canImport(a)) w.found.push_back(std::move(a));
                    }
                });
            }
            refresh(false); return 0;
        case finished: done(reinterpret_cast<Work*>(lp)); return 0;
        case WM_TIMER:
            if (closing) return 0;
            if (wp==pollTimer) refresh(false);
            else if (wp==spinTimer) {view.spin=std::fmod(view.spin+14.4f,360.0f); arrange();}
            else if (wp==clockTimer) {arrange(); updateTray();}
            return 0;
        case WM_SETTINGCHANGE: case WM_THEMECHANGED:
            theme(); arrange(); updateTray(); return 0;
        case WM_DPICHANGED: {
            dpi=HIWORD(wp); auto* suggested=reinterpret_cast<RECT*>(lp);
            SetWindowPos(hwnd,nullptr,suggested->left,suggested->top,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
            arrange(); updateTray(); return 0;
        }
        case WM_MOUSEWHEEL:
            view.scroll=std::clamp(view.scroll-36.0f*GET_WHEEL_DELTA_WPARAM(wp)/WHEEL_DELTA,0.0f,layout.maxScroll);
            arrange(); return 0;
        case WM_LBUTTONDOWN:
            clearTip();
            pressed=hit(lp); captured=true; moved=false;
            GetCursorPos(&start); GetWindowRect(hwnd,&atPress); SetCapture(hwnd); return 0;
        case WM_MOUSEMOVE: mouseMove(lp); return 0;
        case WM_MOUSEHOVER: hover(lp); return 0;
        case WM_MOUSELEAVE: clearTip(); return 0;
        case WM_LBUTTONUP: mouseUp(lp); return 0;
        case WM_LBUTTONDBLCLK:
            if (hit(lp).action==Action::Surface && view.face!=Face::Settings) activate({Action::Collapse,-1,{}});
            return 0;
        case WM_CAPTURECHANGED: if (captured) {cancelDrag(); arrange();} return 0;
        case WM_KEYDOWN:
            if (wp==VK_ESCAPE) {
                if (captured) {cancelDrag(); arrange();}
                else if (view.face==Face::Settings) activate({Action::Done,-1,{}});
            }
            return 0;
        case trayEvent:
            if (lp==WM_LBUTTONUP) visibility(!IsWindowVisible(hwnd));
            else if (lp==WM_RBUTTONUP) trayMenu();
            return 0;
        case WM_CLOSE: close(); return 0;
        case WM_DESTROY: {
            if (tray) {
                NOTIFYICONDATAW data{}; data.cbSize=sizeof(data); data.hWnd=hwnd; data.uID=1;
                Shell_NotifyIconW(NIM_DELETE,&data); tray=false;
            }
            PostQuitMessage(0); return 0;
        }
        }
        return DefWindowProcW(hwnd,msg,wp,lp);
    }
    static LRESULT CALLBACK proc(HWND window,UINT msg,WPARAM wp,LPARAM lp) noexcept {
        auto self=reinterpret_cast<Gadget*>(GetWindowLongPtrW(window,GWLP_USERDATA));
        if (msg==WM_NCCREATE) {
            self=static_cast<Gadget*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            self->hwnd=window;
            SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
        }
        if (!self) return DefWindowProcW(window,msg,wp,lp);
        try { return self->message(msg,wp,lp); }
        catch (...) { self->view.status=L"Could not complete this operation."; return 0; }
    }
public:
    explicit Gadget(Options opt):options(std::move(opt)),home(options.config.parent_path()),cache(home/L"cache.json"),
        config(loadConfig(options.config)) {
        firstLaunch=!fs::exists(options.config);
        loadCache(cache,config);
        view.face=config.collapsed?Face::Compact:Face::Expanded;
    }
    int show(HINSTANCE module) {
        INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_WIN95_CLASSES}; InitCommonControlsEx(&controls);
        WNDCLASSW wc{}; wc.lpfnWndProc=proc; wc.hInstance=module; wc.style=CS_DBLCLKS;
        wc.lpszClassName=windowClass; wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
        wc.hIcon=LoadIconW(module,MAKEINTRESOURCEW(101));
        if (!RegisterClassW(&wc)) return 1;
        dpi=GetDpiForSystem();
        auto position=[&](std::optional<double> v,int fallback) {
            return v ? static_cast<int>(std::clamp(*v*dpi/96.0,-1000000.0,1000000.0)) : fallback;
        };
        DWORD style=WS_EX_TOOLWINDOW|WS_EX_NOREDIRECTIONBITMAP|(config.alwaysOnTop?WS_EX_TOPMOST:0);
        if (!CreateWindowExW(style,windowClass,L"QuotaGadget",WS_POPUP,position(config.left,GetSystemMetrics(SM_CXSCREEN)-pixels(306)),
            position(config.top,pixels(20)),pixels(286),pixels(80),nullptr,nullptr,module,this)) return 1;
        dpi=GetDpiForWindow(hwnd); theme(); arrange();
        tooltip=CreateWindowExW(WS_EX_TOPMOST,TOOLTIPS_CLASSW,nullptr,WS_POPUP|TTS_ALWAYSTIP|TTS_NOPREFIX,
            CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,hwnd,nullptr,module,nullptr);
        if (tooltip) {
            tool.cbSize=sizeof(tool); tool.hwnd=hwnd; tool.uId=reinterpret_cast<UINT_PTR>(hwnd);
            tool.uFlags=TTF_IDISHWND|TTF_TRACK; tool.lpszText=tip.data();
            SendMessageW(tooltip,TTM_ADDTOOLW,0,reinterpret_cast<LPARAM>(&tool));
            SendMessageW(tooltip,TTM_SETMAXTIPWIDTH,0,pixels(340));
        }
        updateTray(true);
        if (!(options.startup && config.startWithWindows && config.hidden && tray)) {
            ShowWindow(hwnd,SW_SHOWNOACTIVATE);
            if (config.hidden) {config.hidden=false; save();}
        }
        UpdateWindow(hwnd);
        SetTimer(hwnd,pollTimer,300000,nullptr); SetTimer(hwnd,clockTimer,30000,nullptr);
        PostMessageW(hwnd,initialRefresh,0,0);
        MSG msg{}; BOOL status;
        while ((status=GetMessageW(&msg,nullptr,0,0))>0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
        return status<0?1:0;
    }
};
}

int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int) {
    int argc=0;
    auto argv=CommandLineToArgvW(GetCommandLineW(),&argc);
    if (!argv) return 1;
    Options options;
    try { options=arguments(argc,argv); }
    catch (...) { LocalFree(argv); return 2; }
    LocalFree(argv);
    HRESULT hr=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    if (FAILED(hr)) return 1;
    int result=1;
    try {
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        if (!options.previews.empty()) result=renderPreviews(options.previews);
        else {
            WinHandle mutex(options.isolated ? nullptr : CreateMutexW(nullptr,FALSE,L"Local\\QuotaGadget.Desktop"));
            if (!options.isolated && (!mutex.value || GetLastError()==ERROR_ALREADY_EXISTS)) result=mutex.value?0:1;
            else { Gadget app(std::move(options)); result=app.show(instance); }
        }
    } catch (...) {
        // Startup errors never disclose paths, account identities or provider payloads.
        if (!options.isolated && options.previews.empty())
            MessageBoxW(nullptr,L"Could not load gadget settings. Check accounts.json and reopen the gadget.",L"QuotaGadget",MB_OK|MB_ICONERROR);
    }
    CoUninitialize();
    return result;
}
