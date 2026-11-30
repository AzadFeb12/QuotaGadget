#include "Storage.h"
#include "WinHandle.h"
#include <objbase.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace {
[[noreturn]] void bad() { throw std::runtime_error("Invalid gadget data"); }
bool equal(std::wstring_view x,std::wstring_view y) {
    if (x.empty() || y.empty()) return x.empty() && y.empty();
    return CompareStringOrdinal(x.data(),static_cast<int>(x.size()),y.data(),static_cast<int>(y.size()),TRUE)==CSTR_EQUAL;
}
std::string key(Provider p) {
    switch(p) {
    case Provider::Codex: return "codex";
    case Provider::Claude: return "claude";
    case Provider::Antigravity: return "antigravity";
    }
    bad();
}
const Json& member(const Json& obj,const char* a,const char* b) {
    return obj[a].kind!=Json::Null ? obj[a] : obj[b];
}
Account accountFrom(const Json& j) {
    const Json& k=member(j,"provider","Provider");
    const Json& dir=member(j,"profileDir","ProfileDir");
    if (dir.kind!=Json::String || dir.value.find('\0')!=std::string::npos) bad();
    for (Provider p : {Provider::Codex,Provider::Claude,Provider::Antigravity}) {
        if (k.text()==key(p) || k.text()==providerName(p) || k.number(-1)==static_cast<int>(p))
            return {p,wide(dir.value)};
    }
    bad();
}
Json fileJson(const fs::path& path) {
    auto bytes=readFile(path);
    std::string_view s(bytes);
    if (s.starts_with("\xef\xbb\xbf")) s.remove_prefix(3);
    return Json::parse(s);
}
bool existsChecked(const fs::path& p) {
    std::error_code ec;
    bool found=fs::exists(p,ec);
    if (ec) bad();
    return found;
}
std::optional<double> coordinate(const Json& value) {
    if (value.kind==Json::Number) return value.number();
    return {};
}
// Both editions replace accounts.json atomically. Serialize replacements with Minimal's
// read/modify/write so a simultaneous Full save cannot disappear between those steps.
struct ConfigWriteLock {
    WinHandle mutex{CreateMutexW(nullptr,FALSE,L"Local\\QuotaGadget.ConfigWriter")};
    ConfigWriteLock() {
        const DWORD result=WaitForSingleObject(mutex.value,2000);
        if (result!=WAIT_OBJECT_0 && result!=WAIT_ABANDONED) bad();
    }
    ~ConfigWriteLock() { ReleaseMutex(mutex.value); }
};
}

std::wstring wide(std::string_view s) {
    if (s.empty()) return {};
    if (s.size()>INT_MAX) bad();
    int count=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),static_cast<int>(s.size()),nullptr,0);
    if (!count) bad();
    std::wstring w(count,0);
    if (!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),static_cast<int>(s.size()),w.data(),count)) bad();
    return w;
}
std::string utf8(std::wstring_view s) {
    if (s.empty()) return {};
    if (s.size()>INT_MAX) bad();
    int count=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,s.data(),static_cast<int>(s.size()),nullptr,0,nullptr,nullptr);
    if (!count) bad();
    std::string result(count,0);
    if (!WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,s.data(),static_cast<int>(s.size()),result.data(),count,nullptr,nullptr)) bad();
    return result;
}
int64_t nowSeconds() {
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}
int64_t timestamp(std::string_view text) {
    if (text.size()<19 || text[4]!='-' || text[7]!='-' || text[10]!='T' || text[13]!=':' || text[16]!=':') return 0;
    auto decimal=[&](size_t start,size_t len) {
        int n=0;
        for (size_t i=start;i<start+len;++i) {
            if (text[i]<'0' || text[i]>'9') return -1;
            n=n*10+text[i]-'0';
        }
        return n;
    };
    SYSTEMTIME st{};
    st.wYear=static_cast<WORD>(decimal(0,4)); st.wMonth=static_cast<WORD>(decimal(5,2));
    st.wDay=static_cast<WORD>(decimal(8,2)); st.wHour=static_cast<WORD>(decimal(11,2));
    st.wMinute=static_cast<WORD>(decimal(14,2)); st.wSecond=static_cast<WORD>(decimal(17,2));
    FILETIME ft{};
    if (!SystemTimeToFileTime(&st,&ft)) return 0;
    size_t pos=19;
    if (pos<text.size() && text[pos]=='.') {
        size_t first=++pos;
        while (pos<text.size() && text[pos]>='0' && text[pos]<='9') ++pos;
        if (first==pos) return 0;
    }
    int offset=0;
    auto zone=text.substr(pos);
    if (!zone.empty() && zone!="Z") {
        if (zone.size()!=6 || (zone[0]!='+' && zone[0]!='-') || zone[3]!=':') return 0;
        int h=decimal(pos+1,2), m=decimal(pos+4,2);
        if (h<0 || h>23 || m<0 || m>59) return 0;
        offset=(h*3600+m*60)*(zone[0]=='+' ? 1 : -1);
    }
    ULARGE_INTEGER ticks{}; ticks.LowPart=ft.dwLowDateTime; ticks.HighPart=ft.dwHighDateTime;
    return static_cast<int64_t>(ticks.QuadPart/10000000)-11644473600LL-offset;
}
std::string isoTime(int64_t t) {
    if (t < -11644473600LL || t > 253402300799LL) return {};
    ULARGE_INTEGER ticks{};
    ticks.QuadPart=static_cast<ULONGLONG>(t+11644473600LL)*10000000;
    FILETIME ft{ticks.LowPart,ticks.HighPart}; SYSTEMTIME st{};
    if (!FileTimeToSystemTime(&ft,&st)) return {};
    char buf[32];
    sprintf_s(buf,"%04u-%02u-%02uT%02u:%02u:%02uZ",static_cast<unsigned>(st.wYear),static_cast<unsigned>(st.wMonth),
        static_cast<unsigned>(st.wDay),static_cast<unsigned>(st.wHour),static_cast<unsigned>(st.wMinute),static_cast<unsigned>(st.wSecond));
    return buf;
}
bool Account::operator==(const Account& other) const {
    return provider==other.provider && equal(profile.native(),other.profile.native());
}
std::string providerName(Provider p) {
    switch (p) {
    case Provider::Codex: return "Codex";
    case Provider::Claude: return "Claude";
    case Provider::Antigravity: return "Antigravity";
    }
    bad();
}
fs::path defaultProfile(Provider p) {
    if (p==Provider::Antigravity) return {};
    wchar_t buf[32768];
    DWORD n=GetEnvironmentVariableW(L"USERPROFILE",buf,static_cast<DWORD>(std::size(buf)));
    if (!n || n>=std::size(buf) || !fs::path(buf).is_absolute()) bad();
    return fs::path(buf)/(p==Provider::Codex ? L".codex" : L".claude");
}
bool safePath(const fs::path& path) {
    if (!path.is_absolute() || path.native().find(L'\0')!=std::wstring::npos) return false;
    for (auto p=path;;p=p.parent_path()) {
        if (p.filename()==L".." || p.filename()==L".") return false;
        DWORD attr=GetFileAttributesW(p.c_str());
        if (attr==INVALID_FILE_ATTRIBUTES) {
            DWORD err=GetLastError();
            if (err!=ERROR_FILE_NOT_FOUND && err!=ERROR_PATH_NOT_FOUND) return false;
        } else if (attr & FILE_ATTRIBUTE_REPARSE_POINT) return false;
        if (p==p.root_path()) return true;
    }
}
bool ownedProfile(const fs::path& home,const fs::path& profile) {
    auto id=profile.filename().wstring();
    return id.size()==32 && id.find_first_not_of(L"0123456789abcdefABCDEF")==std::wstring::npos &&
        equal(profile.parent_path().native(),(home/L"profiles").native()) && safePath(profile);
}
std::string readFile(const fs::path& path) {
    WinHandle file(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
        nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr));
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file.value,&size) || size.QuadPart>32*1024*1024 || size.QuadPart<0) bad();
    std::string bytes(static_cast<size_t>(size.QuadPart),'\0');
    DWORD done{};
    if (!ReadFile(file.value,bytes.data(),static_cast<DWORD>(bytes.size()),&done,nullptr) || done!=bytes.size()) bad();
    return bytes;
}
void writeAtomic(const fs::path& path,std::string_view data) {
    if (!safePath(path) || data.size()>MAXDWORD) bad();
    fs::create_directories(path.parent_path());
    GUID id{};
    if (FAILED(CoCreateGuid(&id))) bad();
    wchar_t suffix[40]{};
    if (!StringFromGUID2(id,suffix,static_cast<int>(std::size(suffix)))) bad();
    fs::path temp=path;
    temp+=suffix; temp+=L".tmp";
    {
        WinHandle file(CreateFileW(temp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
        if (file.value==INVALID_HANDLE_VALUE) bad();
        DWORD done{};
        if (WriteFile(file.value,data.data(),static_cast<DWORD>(data.size()),&done,nullptr) &&
            done==data.size() && FlushFileBuffers(file.value)) {
            file.close();
            if (safePath(path) && MoveFileExW(temp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) return;
        }
    }
    DeleteFileW(temp.c_str());
    bad();
}
Config loadConfig(const fs::path& path) {
    Config c;
    if (!existsChecked(path)) return c;
    c.original=fileJson(path);
    const auto& root=c.original;
    if (root.kind!=Json::Object || (root["accounts"].kind!=Json::Null && root["accounts"].kind!=Json::Array)) bad();
    for (const auto& item : root["accounts"].items) {
        auto account=accountFrom(item);
        if (account.provider==Provider::Antigravity ? !account.profile.empty() :
            !(account==Account{account.provider,defaultProfile(account.provider)}) && !ownedProfile(path.parent_path(),account.profile)) bad();
        if (std::any_of(c.rows.begin(),c.rows.end(),[&](const Row& r){return r.account==account;})) bad();
        c.rows.push_back({std::move(account),{}});
    }
    c.left=coordinate(root["left"]);
    c.top=coordinate(root["top"]);
    c.alwaysOnTop=root["alwaysOnTop"].flag(true);
    c.startWithWindows=root["startWithWindows"].flag();
    c.collapsed=root["collapsed"].flag(); c.hidden=root["hidden"].flag();
    auto theme=root["theme"].text();
    if (theme=="dark" || theme=="light") c.theme=theme;
    return c;
}
void saveConfig(const fs::path& path,Config& c) {
    Json root=c.original, accounts=Json::array();
    for (const Row& row:c.rows) {
        Json item=Json::object();
        for (const Json& existing:c.original["accounts"].items) {
            if (accountFrom(existing)==row.account) { item=existing; break; }
        }
        item.set("provider",Json::str(key(row.account.provider)));
        item.set("profileDir",Json::str(utf8(row.account.profile.wstring())));
        accounts.items.push_back(std::move(item));
    }
    root.set("accounts",std::move(accounts));
    root.set("left",c.left ? Json::num(*c.left) : Json{});
    root.set("top",c.top ? Json::num(*c.top) : Json{});
    root.set("alwaysOnTop",Json::boolean(c.alwaysOnTop)); root.set("startWithWindows",Json::boolean(c.startWithWindows));
    root.set("collapsed",Json::boolean(c.collapsed)); root.set("hidden",Json::boolean(c.hidden));
    root.set("theme",Json::str(c.theme));
    ConfigWriteLock lock;
    // Keep Full's last local values as its edit baseline. Its visible window need
    // not move or hide when Minimal edits the shared preferences on disk.
    Json local=root;
    if (!safePath(path)) bad();
    if (existsChecked(path)) {
        const auto disk=fileJson(path);
        if (disk.kind!=Json::Object) bad();
        if (c.left==coordinate(c.original["left"]) && c.top==coordinate(c.original["top"])) {
            root.set("left",disk["left"]);
            root.set("top",disk["top"]);
        }
        if (c.hidden==c.original["hidden"].flag()) root.set("hidden",Json::boolean(disk["hidden"].flag()));
    }
    writeAtomic(path,root.dump());
    c.original=std::move(local);
}
namespace {
template<class Edit> void updateMinimalConfig(const fs::path& path,Edit edit) {
    ConfigWriteLock lock;
    if (!safePath(path)) bad();
    auto current=loadConfig(path);
    edit(current.original);
    writeAtomic(path,current.original.dump());
}
}
void saveMinimalPosition(const fs::path& path,double left,double top) {
    updateMinimalConfig(path,[&](Json& doc) {
        doc.set("left",Json::num(left));
        doc.set("top",Json::num(top));
    });
}
void saveMinimalHidden(const fs::path& path,bool hidden) {
    updateMinimalConfig(path,[&](Json& doc) { doc.set("hidden",Json::boolean(hidden)); });
}
namespace {
template<class Visit> void readCache(const fs::path& path,Visit visit) {
    Json cache;
    try { cache=fileJson(path); } catch(const std::exception&) { return; }
    for (const Json& entry:cache.items) {
        try {
            auto account=accountFrom(entry["Account"]);
            Quota q;
            q.fetched=timestamp(entry["FetchedAt"].text());
            q.tier=entry["Tier"].text(); q.email=entry["Email"].text();
            for (auto& w:entry["Windows"].items) {
                Window window{w["Name"].text(),w["UsedPercent"].number(-1),timestamp(w["ResetsAt"].text())};
                if (window.name.empty() || window.used<0 || window.used>100) bad();
                q.windows.push_back(std::move(window));
            }
            const auto& resets=entry["Resets"];
            double count=resets["Count"].number(-1);
            if (count>=0 && count<=INT_MAX && std::floor(count)==count) {
                q.resets=static_cast<int>(count);
                for (auto& date:resets["Expiries"].items) if (auto t=timestamp(date.text())) q.expiries.push_back(t);
            }
            if (q.fetched && !q.windows.empty()) visit(std::move(account),std::move(q));
        } catch (const std::exception&) { continue; }
    }
}
}
void loadCache(const fs::path& path,Config& c) {
    readCache(path,[&](Account account,Quota q) {
        auto it=std::find_if(c.rows.begin(),c.rows.end(),[&](const Row& r){return r.account==account;});
        if (it!=c.rows.end()) it->quota=std::move(q);
    });
}
std::vector<Row> loadDesktopCache(const fs::path& path) {
    std::vector<Row> rows;
    if (!safePath(path)) return rows;
    readCache(path,[&](Account account,Quota q) {
        if (account.provider==Provider::Claude || std::any_of(rows.begin(),rows.end(),
            [&](const Row& r){return r.account.provider==account.provider;})) return;
        rows.push_back({std::move(account),std::move(q)});
    });
    std::sort(rows.begin(),rows.end(),[](const Row& a,const Row& b){return a.account.provider<b.account.provider;});
    return rows;
}
void saveCache(const fs::path& path,const Config& c) {
    Json entries=Json::array();
    for (const auto& row:c.rows) {
        const auto& q=row.quota;
        if (!q.fetched || q.windows.empty()) continue;
        Json entry=Json::object(), a=Json::object(), windows=Json::array();
        // The legacy cache writer uses the default enum and property naming policies.
        a.set("Provider",Json::num(static_cast<int>(row.account.provider)));
        a.set("ProfileDir",Json::str(utf8(row.account.profile.wstring())));
        entry.set("Account",std::move(a));
        for (auto& w:q.windows) {
            Json win=Json::object();
            win.set("Name",Json::str(w.name)); win.set("UsedPercent",Json::num(w.used));
            win.set("ResetsAt",w.reset ? Json::str(isoTime(w.reset)) : Json{});
            windows.items.push_back(std::move(win));
        }
        entry.set("Windows",std::move(windows));
        entry.set("Tier",q.tier.empty()?Json{}:Json::str(q.tier)); entry.set("Email",q.email.empty()?Json{}:Json::str(q.email));
        entry.set("FetchedAt",Json::str(isoTime(q.fetched)));
        Json resets;
        if (q.resets>=0) {
            resets=Json::object(); Json dates=Json::array();
            for (auto t:q.expiries) dates.items.push_back(Json::str(isoTime(t)));
            resets.set("Count",Json::num(q.resets)); resets.set("Expiries",std::move(dates));
        }
        entry.set("Resets",std::move(resets));
        entries.items.push_back(std::move(entry));
    }
    writeAtomic(path,entries.dump());
}
bool stale(const Quota& q,int64_t now) { return !q.fetched || now-q.fetched>900; }
std::string shortLabel(const std::vector<Row>& rows,size_t index) {
    const auto& row=rows.at(index);
    auto& email=row.quota.email;
    if (email.empty()) return providerName(row.account.provider);
    auto prefix=email.substr(0,email.find('@'));
    for (auto& other:rows) {
        if (&row!=&other && equal(wide(prefix),wide(other.quota.email.substr(0,other.quota.email.find('@'))))) return email;
    }
    return prefix;
}
