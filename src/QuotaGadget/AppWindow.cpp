#include "AppSurface.h"
#include "WindowCommon.h"
#include "Providers.h"
#include "CliUpdater.h"
#include <windowsx.h>
#include <commctrl.h>
#include <algorithm>
#include <cmath>
#include <ctime>
#include <memory>
#include <thread>

namespace {
constexpr UINT finished=WM_APP+1, trayEvent=WM_APP+2, initialRefresh=WM_APP+3;
constexpr UINT_PTR pollTimer=1, clockTimer=2, spinTimer=3, reorderTimer=4, cliTimer=5;
constexpr wchar_t windowClass[]=L"QuotaGadget.Desktop.Cpp";
constexpr wchar_t runKey[]=L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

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
enum class Operation { Fetch, Add, Discover, UpdateClis };
struct Work {
    Operation op;
    Account account;
    Quota quota;
    std::vector<Account> found;
    bool success=false;
    bool manual=false, repeatManual=false;
    bool fullCliPass=false;
    cliUpdate::Summary cliSummary;
    std::jthread thread;
    Work(Operation task,Account a):op(task),account(std::move(a)) {}
};

class Gadget {
    Options options;
    fs::path home,cache;
    Config config;
    cliUpdate::Schedule cliSchedule;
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
    bool captured=false,moved=false,animating=false;
    float grabOffset=0;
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
    void arrange(bool transition=false) {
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
        const bool resized=w!=r.right-r.left || h!=r.bottom-r.top;
        if (resized || x!=r.left || y!=r.top)
            SetWindowPos(hwnd,nullptr,x,y,w,h,SWP_NOZORDER|SWP_NOACTIVATE|(resized ? SWP_NOREDRAW : SWP_NOSIZE));
        if ((resized || transition) && surface.paint(hwnd,layout,dpi,true)) ValidateRect(hwnd,nullptr);
        else InvalidateRect(hwnd,nullptr,FALSE);
    }
    void theme() {
        view.light=config.lightTheme(systemLight(L"AppsUseLightTheme"));
        lightTray=systemLight(L"SystemUsesLightTheme");
        applyWindowChrome(hwnd,view.light);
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
        tray=updateTrayIcon(hwnd,dpi,trayEvent,lightTray,summary().c_str(),install || !tray);
    }
    void visibility(bool show) {
        if (!show && !tray) {view.status=L"The notification area is unavailable."; arrange(); return;}
        if (!show) {
            stopReorder();
            view.hovered=false;
            clearTip();
            arrange();
        }
        ShowWindow(hwnd,show?SW_SHOW:SW_HIDE);
        config.hidden=!show; save();
        if (show) SetForegroundWindow(hwnd);
    }
    void trayMenu() {
        HMENU menu=CreatePopupMenu();
        if (!menu) return;
        AppendMenuW(menu,MF_STRING,1,IsWindowVisible(hwnd)?L"Hide gadget":L"Show gadget");
        AppendMenuW(menu,MF_STRING,2,L"Refresh");
        AppendMenuW(menu,MF_STRING,3,L"Settings");
        AppendMenuW(menu,MF_STRING,4,L"Quit");
        POINT p{}; GetCursorPos(&p); SetForegroundWindow(hwnd);
        int choice=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_NONOTIFY|TPM_RIGHTBUTTON,p.x,p.y,0,hwnd,nullptr);
        DestroyMenu(menu); PostMessageW(hwnd,WM_NULL,0,0);
        if (choice==1) visibility(!IsWindowVisible(hwnd));
        if (choice==2) refresh(true);
        if (choice==3) {
            if (!IsWindowVisible(hwnd)) visibility(true);
            activate({Action::Settings,-1,{}});
        }
        if (choice==4) close();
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
    void scheduleClis() {
        KillTimer(hwnd,cliTimer);
        if (!options.isolated && config.autoUpdateClis && !view.updatingClis) {
            const auto seconds=std::clamp<int64_t>(cliSchedule.due()-nowSeconds(),1,cliUpdate::interval);
            SetTimer(hwnd,cliTimer,static_cast<UINT>(seconds*1000),nullptr);
        }
    }
    void updateClis(bool manual) {
        if (closing || options.isolated || view.updatingClis || (!manual && !config.autoUpdateClis)) return;
        const auto now=nowSeconds();
        const bool fullPass=manual || now>=cliSchedule.fullDue;
        const auto targets=manual ? cliUpdate::all : cliSchedule.targets(now);
        if (targets==cliUpdate::Targets{}) { scheduleClis(); return; }
        try {
            run(Operation::UpdateClis,{},[targets](Work& w,std::stop_token stop) {
                w.cliSummary=cliUpdate::summarize(cliUpdate::run(targets,stop));
                w.success=true;
            });
        } catch (...) {
            view.cliUpdateStatus=L"Could not start CLI updates";
            cliUpdate::Summary retry;
            retry.busy=cliSchedule.pending;
            cliSchedule.complete(now,fullPass,retry);
            scheduleClis();
            if (view.face==Face::Settings) arrange();
            return;
        }
        jobs.back()->fullCliPass=fullPass;
        view.updatingClis=true;
        view.cliUpdateStatus=L"Checking for CLI updates…";
        scheduleClis();
        if (view.face==Face::Settings) arrange();
    }
    void insert(const Account& a) {
        if (contains(a)) return;
        if (view.reorder.lifted()>=0 || (captured && pressed.action==Action::Account)) stopReorder();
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
            if (tryDefault && canImport(w.account,stop) && !duplicate(w.account)) { w.success=!stop.stop_requested(); return; }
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
        if (result->op==Operation::UpdateClis) {
            view.updatingClis=false;
            view.cliUpdateStatus=result->success ? std::move(result->cliSummary.message) : L"CLI update check failed";
            const auto now=nowSeconds();
            cliSchedule.complete(now,result->fullCliPass,result->cliSummary);
            config.cliUpdateRetryUtc=cliSchedule.retryDue;
            config.cliUpdateRetryMask=cliSchedule.retryMask();
            if (result->success && !result->cliSummary.allInUse) config.lastCliUpdateUtc=now;
            save();
            scheduleClis();
            if (view.face==Face::Settings) arrange();
            return;
        }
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
        stopReorder();
        for (UINT_PTR id:{pollTimer,clockTimer,spinTimer,cliTimer}) KillTimer(hwnd,id);
        for (auto& job:jobs) job->thread.request_stop();
        ShowWindow(hwnd,SW_HIDE);
        if (jobs.empty()) DestroyWindow(hwnd);
    }
    void releasePointer() {
        captured=false; moved=false;
        if (GetCapture()==hwnd) ReleaseCapture();
    }
    void stopReorder() {
        if (animating) KillTimer(hwnd,reorderTimer);
        animating=false;
        view.reorder={};
        releasePointer();
    }
    void animationFrame(uint64_t now) {
        bool active=view.reorder.advance(now);
        if (active && !animating) animating=SetTimer(hwnd,reorderTimer,16,nullptr)!=0;
        if (!active && animating) { KillTimer(hwnd,reorderTimer); animating=false; }
        if (active && !animating) view.reorder={};
        layout=makeLayout(config,view);
        InvalidateRect(hwnd,nullptr,FALSE);
    }
    void cancelDrag() {
        auto now=GetTickCount64();
        view.reorder.finish(false,now);
        releasePointer();
        animationFrame(now);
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
        clearTip();
        const auto previousFace=view.face;
        const bool previousCompact=config.compact;
        switch (button.action) {
        case Action::Refresh: refresh(true); return;
        case Action::ToggleCompact:
            config.compact=!config.compact;
            if (save()) view.scroll=0;
            else config.compact=previousCompact;
            break;
        case Action::Settings: view.face=Face::Settings; view.scroll=0; break;
        case Action::Done: stopReorder(); view.face=Face::Gadget; view.scroll=0; break;
        case Action::Remove:
            if (button.index>=0 && static_cast<size_t>(button.index)<config.rows.size()) {
                stopReorder();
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
        case Action::AutoUpdateClis:
            config.autoUpdateClis=!config.autoUpdateClis;
            if (!save()) config.autoUpdateClis=!config.autoUpdateClis;
            scheduleClis();
            break;
        case Action::UpdateClis: updateClis(true); return;
        case Action::Hide: visibility(false); return;
        case Action::Quit: close(); return;
        default: return;
        }
        arrange(view.face!=previousFace || config.compact!=previousCompact); updateTray();
    }
    bool showsHoverControls() const { return view.face==Face::Gadget && !config.compact; }
    bool movable(Action action) const {
        return view.face==Face::Gadget || action==Action::Surface;
    }
    void moveRow(float clientY) {
        if (layout.cards.empty()) return;
        auto now=GetTickCount64();
        view.reorder.move(clientY-layout.cards.front().y,grabOffset,now);
        animationFrame(now);
    }
    void mouseMove(LPARAM lp) {
        if (!captured) {
            if (!view.hovered) {
                view.hovered=true;
                if (showsHoverControls()) arrange();
            }
            if (!tip.empty() && hit(lp).tip!=tip) clearTip();
            if (tip.empty()) {
                TRACKMOUSEEVENT track{sizeof(track),TME_HOVER|TME_LEAVE,hwnd,HOVER_DEFAULT};
                TrackMouseEvent(&track);
            }
            return;
        }
        POINT p{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)}; ClientToScreen(hwnd,&p);
        if (!moved && (std::abs(dips(p.x-start.x))>4 || std::abs(dips(p.y-start.y))>4)) moved=true;
        if (!moved) return;
        if (pressed.action==Action::Account && view.face==Face::Settings) {
            if (!view.reorder.dragging()) view.reorder.begin(config.rows.size(),pressed.index);
            moveRow(dips(GET_Y_LPARAM(lp)));
        } else if (movable(pressed.action)) {
            SetWindowPos(hwnd,nullptr,atPress.left+p.x-start.x,atPress.top+p.y-start.y,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
        }
    }
    void mouseUp(LPARAM lp) {
        if (!captured) return;
        Hit released=hit(lp);
        if (!Rect{0,0,layout.width,layout.height}.contains(dips(GET_X_LPARAM(lp)),dips(GET_Y_LPARAM(lp))))
            view.hovered=false;
        const bool savePosition=moved && movable(pressed.action);
        if (view.reorder.dragging()) {
            view.reorder.move(dips(GET_Y_LPARAM(lp))-layout.cards.front().y,grabOffset,GetTickCount64());
            auto& rows=config.rows;
            int from=view.reorder.lifted(),to=view.reorder.target();
            bool commit=true;
            if (from!=to) {
                Reorder::moveToSlot(rows,from,to);
                commit=save();
                if (!commit) Reorder::moveToSlot(rows,to,from);
            }
            const auto now=GetTickCount64();
            view.reorder.finish(commit,now);
            animationFrame(now);
        }
        bool click=!moved && released.action==pressed.action && released.index==pressed.index;
        releasePointer();
        if (click) activate(released);
        arrange();
        if (savePosition) {
            RECT r{}; GetWindowRect(hwnd,&r);
            double scale=GetDpiForSystem()/96.0;
            config.left=r.left/scale; config.top=r.top/scale; save();
        }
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
                        if (!stop.stop_requested() && canImport(a,stop)) w.found.push_back(std::move(a));
                    }
                });
            }
            refresh(false); return 0;
        case finished: done(reinterpret_cast<Work*>(lp)); return 0;
        case WM_TIMER:
            if (closing) return 0;
            if (wp==pollTimer) refresh(false);
            else if (wp==cliTimer) updateClis(false);
            else if (wp==reorderTimer && animating) animationFrame(GetTickCount64());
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
        case WM_MOUSEHWHEEL:
            if (view.face!=Face::Gadget || !config.compact) return 0;
            [[fallthrough]];
        case WM_MOUSEWHEEL: {
            clearTip();
            const float direction=msg==WM_MOUSEHWHEEL?1.0f:-1.0f;
            view.scroll=std::clamp(view.scroll+direction*36.0f*GET_WHEEL_DELTA_WPARAM(wp)/WHEEL_DELTA,0.0f,layout.maxScroll);
            arrange();
            if (view.reorder.dragging()) {
                POINT p{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)}; ScreenToClient(hwnd,&p);
                moveRow(dips(p.y));
            }
            return 0;
        }
        case WM_LBUTTONDOWN:
            clearTip();
            if (!view.hovered && showsHoverControls()) {
                view.hovered=true;
                arrange();
            }
            pressed=hit(lp); captured=true; moved=false;
            if (pressed.action==Action::Account && pressed.index>=0)
                grabOffset=dips(GET_Y_LPARAM(lp))-layout.cards.at(pressed.index).y-view.reorder.offset(pressed.index);
            start={GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
            ClientToScreen(hwnd,&start); GetWindowRect(hwnd,&atPress); SetCapture(hwnd); return 0;
        case WM_MOUSEMOVE: mouseMove(lp); return 0;
        case WM_MOUSEHOVER: hover(lp); return 0;
        case WM_MOUSELEAVE:
            clearTip();
            if (captured) return 0;
            view.hovered=false;
            if (showsHoverControls()) arrange();
            return 0;
        case WM_LBUTTONUP: mouseUp(lp); return 0;
        case WM_LBUTTONDBLCLK:
            if (layout.togglesOnDoubleClick(dips(GET_X_LPARAM(lp)),dips(GET_Y_LPARAM(lp)),view.face))
                activate({Action::ToggleCompact,-1,{}});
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
                removeTrayIcon(hwnd); tray=false;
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
        config(loadConfig(options.config)),
        cliSchedule(nowSeconds(),config.lastCliUpdateUtc,config.cliUpdateRetryUtc,config.cliUpdateRetryMask) {
        firstLaunch=!fs::exists(options.config);
        loadCache(cache,config);
        view.cliUpdateAvailable=!options.isolated;
    }
    int show(HINSTANCE module) {
        INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_WIN95_CLASSES}; InitCommonControlsEx(&controls);
        WNDCLASSEXW wc{}; wc.cbSize=sizeof(wc); wc.lpfnWndProc=proc; wc.hInstance=module; wc.style=CS_DBLCLKS;
        wc.lpszClassName=windowClass; wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
        wc.hIcon=LoadIconW(module,MAKEINTRESOURCEW(101));
        if (!RegisterClassExW(&wc)) return 1;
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
        scheduleClis();
        PostMessageW(hwnd,initialRefresh,0,0);
        return windowMessageLoop();
    }
};

Layout iconSheet() {
    Layout sheet;
    sheet.width = 336; sheet.height = 346;
    for (int theme = 0; theme < 2; ++theme) {
        const float top = theme == 0 ? 0.0f : 173.0f;
        Item bg; bg.mark = Mark::Box; bg.rect = {0,top,336,173}; bg.ink = theme ? Ink::LightTaskbar : Ink::DarkTaskbar;
        sheet.items.push_back(bg);
        const Ink ink = theme ? Ink::DarkInk : Ink::LightInk;
        Item heading; heading.mark = Mark::Text; heading.rect = {12,top+3,300,18}; heading.ink = ink;
        heading.size = 10; heading.bold = true; heading.text = theme ? L"Light taskbar" : L"Dark taskbar";
        sheet.items.push_back(heading);
        const int sizes[] = {256,64,32,16};
        const float centers[] = {78,185,248,301};
        for (int j=0; j<4; ++j) {
            const float side = static_cast<float>(sizes[j])/2;
            Item icon; icon.mark = theme ? Mark::TrayLight : Mark::TrayDark;
            icon.rect = {centers[j]-side/2,top+87-side/2,side,side};
            sheet.items.push_back(icon);
            Item size; size.mark=Mark::Text; size.rect={centers[j]-26,top+150,52,18}; size.ink=ink;
            size.size=9; size.align=Align::Center; size.text=std::to_wstring(sizes[j])+L" px";
            sheet.items.push_back(std::move(size));
        }
    }
    return sheet;
}

int renderPreviews(const fs::path& directory) {
    try {
        fs::create_directories(directory);
        Renderer renderer;
        std::tm local{};
        local.tm_year = 126; local.tm_mon = 2; local.tm_mday = 18;
        local.tm_hour = 17; local.tm_min = 28; local.tm_isdst = -1;
        View view;
        view.now = static_cast<int64_t>(std::mktime(&local));
        const auto now = view.now;
        Config config;
        config.rows = {
            {{Provider::Codex,{}}, {{{"5h",14,now+17280},{"Week",34,now+597600}},
                "Pro","alex@example.com","",2,{now+86400*7,now+86400*14},now}},
            {{Provider::Claude,{}}, {{{"5h",62,now+7980},{"Week",18,now+363600}},
                "Max 5×","studio@example.com","",-1,{},now}},
            {{Provider::Antigravity,{}}, {{{"Gemini 5h",8,now+10980},{"Gemini Week",26,now+532800},
                {"Claude/GPT 5h",83,now+3120},{"Claude/GPT Week",59,now+342000}},
                "Ultra","orbit@example.com","",-1,{},now}}
        };
        for (bool light : {false,true}) {
            view.light = light;
            const std::wstring prefix = light ? L"light-" : L"dark-";
            view.face=Face::Gadget;
            for (bool compact : {false,true}) {
                config.compact=compact;
                auto name = prefix + (compact ? L"compact.png" : L"radial.png");
                savePreviewPng(renderer,makeLayout(config,view),directory/name);
            }
            config.theme=light?"light":"dark";
            view.face=Face::Settings;
            savePreviewPng(renderer,makeLayout(config,view),directory/(prefix+L"settings.png"));
        }
        savePreviewPng(renderer,iconSheet(),directory/L"icon-b1-sheet.png");
        return 0;
    } catch (...) { return 1; }
}
}

int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int) {
    int argc=0;
    auto argv=CommandLineToArgvW(GetCommandLineW(),&argc);
    if (!argv) return 1;
    Options options;
    try { options=arguments(argc,argv); }
    catch (...) { LocalFree(argv); return 2; }
    LocalFree(argv);
    if (FAILED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED))) return 1;
    int result=1;
    const bool interactive=!options.isolated && options.previews.empty();
    try {
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        if (!options.previews.empty()) result=renderPreviews(options.previews);
        else {
            WinHandle mutex(options.isolated ? nullptr : CreateMutexW(nullptr,FALSE,L"Local\\QuotaGadget.Desktop"));
            if (!options.isolated && (!mutex.value || GetLastError()==ERROR_ALREADY_EXISTS)) result=mutex.value?0:1;
            else { Gadget app(std::move(options)); result=app.show(instance); }
        }
    } catch (...) {
        if (interactive)
            MessageBoxW(nullptr,L"Could not load gadget settings. Check accounts.json and reopen the gadget.",L"QuotaGadget",MB_OK|MB_ICONERROR);
    }
    CoUninitialize();
    return result;
}
