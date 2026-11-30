#include "Providers.h"
#include <windows.h>
#include <objbase.h>
#include <stdexcept>

namespace {
void check(bool passed,const char* message) {
    if (!passed) throw std::runtime_error(message);
}
struct Directory {
    fs::path path;
    Directory() {
        GUID id{};
        wchar_t name[40]{};
        check(SUCCEEDED(CoCreateGuid(&id)) && StringFromGUID2(id,name,40),"desktop fixture id");
        path=fs::temp_directory_path()/(std::wstring(L"quota-desktop-")+name);
        check(fs::create_directory(path),"desktop fixture directory");
    }
    ~Directory() { std::error_code ec; fs::remove_all(path,ec); }
};
struct Redirect {
    const wchar_t* key;
    std::wstring previous;
    Redirect(const wchar_t* variable,const fs::path& target) : key(variable) {
        wchar_t value[32768]{};
        const auto size=GetEnvironmentVariableW(key,value,static_cast<DWORD>(std::size(value)));
        check(size<std::size(value),"fixture environment fits");
        previous=value;
        check(SetEnvironmentVariableW(key,target.c_str())!=FALSE,"redirect fixture environment");
    }
    ~Redirect() { SetEnvironmentVariableW(key,previous.empty()?nullptr:previous.c_str()); }
};
provider::Reply nextResponse;
int calls{};
bool correctRequest{};
provider::Reply usage(const wchar_t* host,const std::wstring& path,const std::wstring& headers,
                      const std::string& body,std::stop_token) {
    ++calls;
    correctRequest=std::wstring_view(host)==L"chatgpt.com" && path==L"/backend-api/wham/usage" &&
        headers==L"Authorization: Bearer synthetic\r\nChatGPT-Account-Id: fixture" && body.empty();
    return nextResponse;
}
}

void desktopProviderTests() {
    Directory fixture;
    Redirect user(L"USERPROFILE",fixture.path),local(L"LOCALAPPDATA",fixture.path/L"local"),
        roaming(L"APPDATA",fixture.path/L"roaming");
    calls=0;
    check(!hasDesktopProvider(Provider::Claude) && !hasDesktopProvider(Provider::Codex) &&
        !hasDesktopProvider(Provider::Antigravity),"no synthetic desktop providers");
    check(fetchDesktopQuota(Provider::Codex,{}).error=="Open Codex to sign in","missing desktop Codex profile");
    check(fetchDesktopQuota(Provider::Antigravity,{}).error=="Open Antigravity","missing desktop daemon");
    const auto auth=fixture.path/L".codex/auth.json";
    writeAtomic(auth,"{}");
    check(hasDesktopProvider(Provider::Codex) && provider::fetchDesktopCodex({},usage).error=="Open Codex to sign in" &&
        calls==0,"desktop presence and missing token");
    writeAtomic(auth,"{");
    check(provider::fetchDesktopCodex({},usage).error=="Offline" && calls==0,"invalid credential JSON");
    const std::string original=R"({"tokens":{"access_token":"synthetic","account_id":"fixture","refresh_token":"unused"}})";
    writeAtomic(auth,original);
    const auto originalTime=fs::last_write_time(auth);
    nextResponse={200,Json::parse(R"({"rate_limit":{"primary_window":{"used_percent":14,"limit_window_seconds":18000}},
        "rate_limit_reset_credits":{"available_count":2}})")};
    auto q=provider::fetchDesktopCodex({},usage);
    check(correctRequest && calls==1 && q.windows.size()==1 && q.windows[0].name=="5h" && q.windows[0].used==14,
        "one read-only Codex usage request despite reset credits");
    struct Error { DWORD status; const char* message; };
    for (const auto [status,expected] : {Error{401,"Open Codex to refresh"},Error{429,"Rate limited"},
                                          Error{0,"Offline"},Error{200,"Offline"}}) {
        calls=0; correctRequest=false;
        nextResponse={status,{}};
        check(provider::fetchDesktopCodex({},usage).error==expected && correctRequest && calls==1,
            "desktop quota maps failed requests without retry or refresh");
    }
    check(readFile(auth)==original && fs::last_write_time(auth)==originalTime,"desktop Codex leaves auth file untouched");
    const auto hub=fixture.path/L".gemini/antigravity/daemon/hub_fixture.json";
    auto info=Json::parse(R"({"pid":0,"csrfToken":"synthetic","httpPort":1})");
    writeAtomic(hub,info.dump());
    check(!hasDesktopProvider(Provider::Antigravity),"stale daemon registration");
    info.set("pid",Json::num(GetCurrentProcessId()));
    writeAtomic(hub,info.dump());
    check(hasDesktopProvider(Provider::Antigravity),"detect live registered daemon");
}

void minimalStorageTests() {
    Directory fixture;
    Redirect user(L"USERPROFILE",fixture.path);
    const auto file=fixture.path/L"accounts.json";
    writeAtomic(file,R"({"left":12.5,"top":-4,"alwaysOnTop":false})");
    auto minimal=loadConfig(file);
    check(minimal.rows.empty() && minimal.left==12.5 && minimal.top==-4 && !minimal.alwaysOnTop,
        "Full opens original Minimal preferences");
    minimal.rows={{{Provider::Codex,defaultProfile(Provider::Codex)},{}},
                  {{Provider::Claude,defaultProfile(Provider::Claude)},{}},{{Provider::Antigravity,{}},{}}};
    saveConfig(file,minimal);
    auto full=loadConfig(file);
    full.theme="light"; full.hidden=true; full.startWithWindows=true; full.collapsed=true;
    full.original.set("extension",Json::parse(R"({"array":[1.100e33,null,"new"]})"));
    saveConfig(file,full);
    // A legacy profile spelling and future account fields must survive a drag unchanged.
    auto latest=Json::parse(readFile(file));
    auto accounts=latest["accounts"];
    accounts.items[0].set("provider",Json::num(0));
    accounts.items[1].set("future",Json::parse(R"([false,{"x":-0.0}])"));
    latest.set("accounts",std::move(accounts));
    writeAtomic(file,latest.dump());
    saveMinimalPosition(file,-120.5,72);
    latest.set("left",Json::num(-120.5)); latest.set("top",Json::num(72));
    check(readFile(file)==latest.dump(),"Minimal drag preserves all fields from latest Full document");
    saveMinimalHidden(file,false);
    latest.set("hidden",Json::boolean(false));
    check(readFile(file)==latest.dump() && loadConfig(file).rows.size()==3,"tray toggle preserves profiles and preferences");
    full.theme="dark";
    saveConfig(file,full);
    auto merged=loadConfig(file);
    check(merged.left==-120.5 && merged.top==72 && !merged.hidden && merged.theme=="dark",
          "Full theme edit leaves newer Minimal position and visibility alone");
    full.left=44; full.top=-11; full.hidden=false;
    saveConfig(file,full);
    saveMinimalPosition(file,2,3); saveMinimalHidden(file,true);
    full.rows.pop_back();
    saveConfig(file,full);
    merged=loadConfig(file);
    check(merged.rows.size()==2 && merged.left==2 && merged.top==3 && merged.hidden,
          "subsequent Full account edit preserves the latest shared desktop values");
    full.left=12.5; full.top=-4; full.hidden=true;
    saveConfig(file,full);
    merged=loadConfig(file);
    check(merged.left==12.5 && merged.top==-4 && merged.hidden,"Full can move back to its original position");
    for (auto invalid : {"[","[]",R"({"accounts":false})",R"({"accounts":[{}]})"}) {
        writeAtomic(file,invalid);
        bool refused=false;
        try { saveMinimalHidden(file,true); } catch (const std::exception&) { refused=true; }
        check(refused && readFile(file)==invalid,"Minimal refuses to overwrite invalid configuration");
    }
    const auto cache=fixture.path/L"cache.json";
    check(loadDesktopCache(cache).empty(),"absent isolated cache");
    full.rows[0].quota.windows.push_back({"Week",10,0});
    full.rows[1].quota.windows.push_back({"Week",20,0});
    full.rows.push_back({{Provider::Antigravity,{}},{}});
    full.rows[2].quota.windows.push_back({"Gemini",30,0});
    for (auto& row:full.rows) row.quota.fetched=1893456000;
    full.rows.insert(full.rows.begin(),full.rows.back());
    saveCache(cache,full);
    const auto rows=loadDesktopCache(cache);
    check(rows.size()==2 && rows[0].account.provider==Provider::Codex && rows[0].quota.windows[0].used==10 &&
          rows[1].account.provider==Provider::Antigravity && rows[1].quota.windows[0].used==30,
          "isolated cache without accounts yields one row per desktop provider");
}
