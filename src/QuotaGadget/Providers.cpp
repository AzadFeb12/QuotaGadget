#include "Providers.h"
#include <windows.h>
#include <wincred.h>
#include <winhttp.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>

Quota provider::failed(const char* reason) {
    Quota q;
    q.error = reason;
    return q;
}
namespace {
using provider::failed;
bool visibleAscii(std::string_view s) {
    return !s.empty() && s.size() <= 65536 && std::all_of(s.begin(), s.end(),
        [](unsigned char c) { return c >= '!' && c <= '~'; });
}
bool plainText(std::string_view s) {
    return s.size() <= 320 && std::none_of(s.begin(), s.end(), [](unsigned char c) { return c < 32 || c == 127; });
}
std::string address(const Json& j) {
    auto s = j.text();
    auto at = s.find('@');
    if (!plainText(s) || at == 0 || at == s.npos || at + 1 == s.size() || s.find('@', at + 1) != s.npos ||
        s.find_first_of(" <>") != s.npos) return {};
    return s;
}
int64_t integer(const Json& j, int64_t max) {
    const double n = j.number(-1);
    return n >= 0 && n <= static_cast<double>(max) && std::floor(n) == n ? static_cast<int64_t>(n) : -1;
}
void addPercent(Quota& q, std::string name, const Json& usage, int64_t reset) {
    auto n = usage.number(-1);
    if (n >= 0 && n <= 100) q.windows.push_back({std::move(name), n, reset});
}
bool enabled(const Json& j) {
    return !j["disabled"].flag() && j["enabled"].flag(true);
}
void addFraction(Quota& q, const std::string& name, const Json& bucket, bool desktop) {
    const double n = bucket[desktop ? "remainingFraction" : "remaining_fraction"].number(-1);
    if (name.empty() || !enabled(bucket) || !(n >= 0 && n <= 1)) return;
    Window w{name, 100 * (1 - n), timestamp(bucket[desktop ? "resetTime" : "reset_time"].text())};
    auto it = std::find_if(q.windows.begin(), q.windows.end(), [&](const Window& a) { return a.name == name; });
    if (it == q.windows.end()) q.windows.push_back(std::move(w));
    else if (it->used < w.used || (it->used == w.used && !it->reset)) *it = std::move(w);
}
void groups(Quota& q, const Json& data, bool desktop) {
    for (const auto& group : data.items) {
        auto pool = group[desktop ? "displayName" : "name"].text();
        if (pool == "Gemini Models") pool = "Gemini";
        else if (pool == "Claude and GPT models") pool = "Claude/GPT";
        else if (desktop || !plainText(pool)) pool.clear();
        for (const auto& b : group["buckets"].items) {
            auto id = b["bucketId"].text(), period = b["window"].text();
            std::string name;
            if (desktop && id == "gemini-5h") name = "Gemini 5h";
            else if (desktop && id == "gemini-weekly") name = "Gemini Week";
            else if (desktop && id == "3p-5h") name = "Claude/GPT 5h";
            else if (desktop && id == "3p-weekly") name = "Claude/GPT Week";
            else if (!pool.empty() && (period == "5h" || period == "weekly" ||
                     (!desktop && !period.empty() && plainText(period)))) name = pool + " " + (period == "weekly" ? "Week" : period);
            addFraction(q, name, b, desktop);
        }
    }
}
std::string normalizePlan(const std::string& plan) {
    for (const auto& [id, name] : {std::pair{"pro", "Pro"}, {"prolite", "Pro Lite"}, {"plus", "Plus"},
        {"free", "Free"}, {"team", "Team"}, {"business", "Business"}, {"enterprise", "Enterprise"},
        {"ultra", "Ultra"}, {"ultra-lite", "Ultra Lite"}}) if (plan == id) return name;
    return {};
}
std::string formatTier(const Json& tier) {
    auto id = tier["id"].text();
    if (id.size() > 8 && id.starts_with("g1-") && id.ends_with("-tier")) {
        auto name = normalizePlan(id.substr(3, id.size()-8));
        if (!name.empty()) return name;
    }
    auto name = tier["name"].text();
    constexpr std::string_view prefix = "Google AI ";
    if (name.starts_with(prefix)) name.erase(0,prefix.size());
    if (!plainText(name) || name == "Google AI") return {};
    if (name == "Ultra (5x)") return "Ultra 5×";
    if (name == "Ultra (20x)") return "Ultra 20×";
    return name;
}
Json claims(const std::string& jwt) {
    const auto a = jwt.find('.'), b = jwt.find('.', a == jwt.npos ? 0 : a + 1);
    if (a == jwt.npos || b == jwt.npos || jwt.find('.', b + 1) != jwt.npos || b - a > 65536) return {};
    constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string payload;
    unsigned bits = 0, acc = 0;
    for (auto i = a + 1; i < b; ++i) {
        const auto digit = alphabet.find(jwt[i]);
        if (digit == alphabet.npos) return {};
        acc = (acc << 6) | static_cast<unsigned>(digit);
        bits += 6;
        if (bits >= 8) { bits -= 8; payload += static_cast<char>((acc >> bits) & 255); }
    }
    try { return Json::parse(payload); } catch (const std::exception&) { return {}; }
}
}
Quota provider::parseUsage(Provider p, const Json& j) {
    Quota q;
    if (p == Provider::Codex) {
        for (auto key : {"primary_window", "secondary_window"}) {
            const auto& w = j["rate_limit"][key];
            const auto seconds = integer(w["limit_window_seconds"], INT32_MAX);
            std::string name;
            if (seconds == 18000) name = "5h";
            else if (seconds == 604800) name = "Week";
            else if (seconds == 86400) name = "Day";
            else if (seconds > 0) {
                char hours[32]{};
                snprintf(hours, sizeof(hours), "%.1f", static_cast<double>(seconds) / 3600);
                name = hours;
                if (name.ends_with(".0")) name.resize(name.size() - 2);
                name += "h";
            } else name = std::string_view(key) == "primary_window" ? "Primary" : "Secondary";
            addPercent(q, name, w["used_percent"], (std::max)(int64_t{0}, integer(w["reset_at"], 253402300799LL)));
        }
        auto count = integer(j["rate_limit_reset_credits"]["available_count"], INT32_MAX);
        if (count > 0) q.resets = static_cast<int>(count);
    } else if (p == Provider::Claude) {
        for (const auto& [key, name] : {std::pair{"five_hour","5h"}, {"seven_day","Week"}})
            addPercent(q, name, j[key]["utilization"], timestamp(j[key]["resets_at"].text()));
    } else if (j["status"].text() == "SUCCESS" && j["command"]["name"].text() == "usage") {
        groups(q, j["command"]["data"]["groups"], false);
    }
    if (q.windows.empty()) q.error = "Quota unavailable";
    return q;
}
Quota provider::parseDaemon(const Json& summary, const Json& data) {
    Quota q;
    const auto& nested = summary["response"]["groups"];
    groups(q, nested.kind == Json::Array ? nested : summary["groups"], true);
    const auto& status = data["userStatus"];
    q.email = address(status["email"]);
    q.tier = formatTier(status["userTier"]);
    if (q.tier.empty()) {
        auto plan = status["planStatus"]["planInfo"]["planName"].text();
        if (plainText(plan)) q.tier = std::move(plan);
    }
    if (q.windows.empty()) {
        for (const auto& m : status["cascadeModelConfigData"]["clientModelConfigs"].items) {
            if (!enabled(m)) continue;
            auto label = m["label"].text();
            CharLowerBuffA(label.data(), static_cast<DWORD>(label.size()));
            if (label.starts_with("gemini") && label.find("argon") == label.npos) addFraction(q,"Gemini",m["quotaInfo"],true);
            if (label.starts_with("claude") || label.starts_with("gpt")) addFraction(q,"Claude/GPT",m["quotaInfo"],true);
        }
    }
    if (q.windows.empty()) q.error = "Quota unavailable";
    return q;
}
void provider::readIdentity(Provider p, const Json& auth, const Json& metadata, Quota& q) {
    if (p == Provider::Codex) {
        const auto c = claims(auth["tokens"]["id_token"].text());
        q.email = address(c["email"]);
        q.tier = normalizePlan(c["https://api.openai.com/auth"]["chatgpt_plan_type"].text());
    } else if (p == Provider::Claude) {
        const auto& oauth = auth["claudeAiOauth"];
        q.email = address(metadata["oauthAccount"]["emailAddress"]);
        auto plan = oauth["subscriptionType"].text(), tier = oauth["rateLimitTier"].text();
        if (plan == "max") q.tier = tier == "default_claude_max_5x" ? "Max 5×" : tier == "default_claude_max_20x" ? "Max 20×" : "Max";
        else q.tier = normalizePlan(plan);
    }
}
std::string provider::displayTier(const Json& data) {
    return formatTier(data["_meta"]["antigravity"]["tier"]);
}
Quota provider::historySample(const Json& history, int64_t now) {
    const auto v = integer(history["version"], 2);
    const Json* sample = nullptr;
    double newest = -1;
    if (v == 1 || v == 2) for (auto& s : history["samples"].items) {
        auto t = s["t"].number(-1);
        if (t > newest) { newest = t; sample = &s; }
    }
    if (!sample || newest / 1000 > static_cast<double>(now + 60) || (*sample)["org"].text().empty())
        return failed("Quota unavailable");
    Quota q;
    addPercent(q,"5h",(*sample)["u"]["fh"],0);
    addPercent(q,"Week",(*sample)["u"]["sd"],0);
    if (q.windows.empty()) return failed("Quota unavailable");
    q.fetched = static_cast<int64_t>(newest / 1000);
    if (now - q.fetched > 7200) { q.windows.clear(); q.error = "Open Claude Desktop to refresh"; }
    return q;
}
namespace {
using Clock = std::chrono::steady_clock;
struct Internet {
    HINTERNET h{};
    ~Internet() { if (h) WinHttpCloseHandle(h); }
};
using provider::Reply;
Reply request(const wchar_t* host, const std::wstring& path, const std::wstring& headers,
              const std::string& body, std::stop_token stop, INTERNET_PORT port = 443, bool tls = true) {
    const bool local = wcscmp(host, L"127.0.0.1") == 0;
    const int timeout = local ? 1500 : 8000;
    const auto deadline = Clock::now() + std::chrono::seconds(local ? 4 : 20);
    if (stop.stop_requested() || (!local && !tls)) return {};
    Internet session{WinHttpOpen(L"QuotaGadget/1", local ? WINHTTP_ACCESS_TYPE_NO_PROXY : WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0)};
    if (!session.h || !WinHttpSetTimeouts(session.h,timeout,timeout,timeout,timeout)) return {};
    Internet conn{WinHttpConnect(session.h,host,port,0)};
    if (!conn.h) return {};
    Internet req{WinHttpOpenRequest(conn.h,body.empty() ? L"GET" : L"POST",path.c_str(),nullptr,nullptr,nullptr,
                                    tls ? WINHTTP_FLAG_SECURE : 0)};
    DWORD off = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
    if (!req.h || !WinHttpSetOption(req.h, WINHTTP_OPTION_DISABLE_FEATURE,&off,sizeof(off))) return {};
    if (local && tls) {
        // The loopback daemon signs its own certificate. Keep expiry and hostname validation.
        DWORD flags = SECURITY_FLAG_IGNORE_UNKNOWN_CA;
        if (!WinHttpSetOption(req.h, WINHTTP_OPTION_SECURITY_FLAGS,&flags,sizeof(flags))) return {};
    }
    auto size = static_cast<DWORD>(body.size());
    if (!WinHttpSendRequest(req.h,headers.c_str(),static_cast<DWORD>(headers.size()),
            body.empty() ? nullptr : const_cast<char*>(body.data()),size,size,0) ||
        stop.stop_requested() || !WinHttpReceiveResponse(req.h,nullptr)) return {};
    Reply r;
    DWORD bytes = sizeof(r.status);
    if (!WinHttpQueryHeaders(req.h,WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,nullptr,&r.status,&bytes,nullptr) ||
        r.status < 200 || r.status >= 300) return r;
    std::string output;
    char chunk[8192];
    do {
        if (stop.stop_requested() || Clock::now() >= deadline ||
            !WinHttpReadData(req.h,chunk,sizeof(chunk),&bytes) || output.size()+bytes > 4*1024*1024) return {};
        output.append(chunk,bytes);
    } while (bytes);
    try { r.data = Json::parse(output); } catch (const std::exception&) { return {}; }
    return r;
}
const wchar_t* credential(Provider p) { return p == Provider::Codex ? L"auth.json" : L".credentials.json"; }
fs::path under(const wchar_t* variable, const fs::path& suffix) {
    wchar_t value[32768]{};
    DWORD n = GetEnvironmentVariableW(variable,value,static_cast<DWORD>(std::size(value)));
    if (!n || n >= std::size(value) || !fs::path(value).is_absolute()) return {};
    return fs::path(value) / suffix;
}
Json parseFileBytes(std::string_view bytes) {
    if (bytes.starts_with("\xef\xbb\xbf")) bytes.remove_prefix(3);
    return Json::parse(bytes);
}
std::vector<fs::path> histories() {
    std::vector<fs::path> paths;
    auto add = [&](const fs::path& root) {
        if (root.empty()) return;
        auto path = root / L"plan-usage-history.json";
        std::error_code ec;
        if (fs::is_regular_file(path,ec) && safePath(path)) paths.push_back(path);
    };
    add(under(L"APPDATA",L"Claude"));
    const auto packages = under(L"LOCALAPPDATA",L"Packages");
    if (!packages.empty()) {
        std::error_code ec;
        for (fs::directory_iterator it(packages,ec), end; !ec && it != end; it.increment(ec))
            if (it->path().filename().wstring().starts_with(L"Claude_")) add(it->path()/L"LocalCache/Roaming/Claude");
    }
    return paths;
}
Quota desktopHistory(std::stop_token stop) {
    auto files = histories();
    Quota best = failed(files.empty() ? "Sign in to load quota" : "Quota unavailable");
    for (const auto& f : files) {
        if (stop.stop_requested()) break;
        try {
            if (fs::file_size(f) > 4*1024*1024) continue;
            auto q = provider::historySample(parseFileBytes(readFile(f)),nowSeconds());
            if (q.fetched > best.fetched) best = std::move(q);
        } catch (const std::exception&) {}
    }
    return best;
}
std::vector<fs::path> hubs() {
    std::vector<std::pair<fs::file_time_type,fs::path>> matches;
    for (auto dir : {under(L"USERPROFILE",L".gemini/antigravity/daemon"),under(L"LOCALAPPDATA",L"Antigravity/daemon"),
                     under(L"APPDATA",L"Antigravity/daemon")}) {
        if (dir.empty() || !safePath(dir)) continue;
        std::error_code ec;
        for (fs::directory_iterator it(dir,ec), end; !ec && it != end; it.increment(ec)) {
            auto file = it->path();
            if (!file.filename().wstring().starts_with(L"hub_") || file.extension() != L".json" || !safePath(file)) continue;
            std::error_code timeError;
            auto time = it->last_write_time(timeError);
            if (!timeError) matches.emplace_back(time,file);
        }
    }
    std::sort(matches.rbegin(),matches.rend());
    std::vector<fs::path> files;
    for (const auto& [mtime, path] : matches) {
        files.push_back(path);
        if (files.size() == 10) break;
    }
    return files;
}
Json liveHub(const fs::path& path) {
    try {
        if (!safePath(path) || fs::file_size(path) > 65536) return {};
        auto j = parseFileBytes(readFile(path));
        auto pid = integer(j["pid"],UINT32_MAX);
        if (pid <= 0 || !visibleAscii(j["csrfToken"].text()) ||
            (integer(j["httpPort"],65535) <= 0 && integer(j["httpsPort"],65535) <= 0)) return {};
        HANDLE proc = OpenProcess(SYNCHRONIZE,FALSE,static_cast<DWORD>(pid));
        if (!proc) return {};
        const auto status = WaitForSingleObject(proc,0);
        CloseHandle(proc);
        if (status == WAIT_TIMEOUT) return j;
    } catch (const std::exception&) {}
    return {};
}
}
provider::Reply provider::httpsRequest(const wchar_t* host,const std::wstring& path,const std::wstring& headers,
                   const std::string& body,std::stop_token stop) {
    return request(host,path,headers,body,stop);
}
std::string provider::agyEmail() {
    PCREDENTIALW cred{};
    if (!CredReadW(L"gemini:antigravity",CRED_TYPE_GENERIC,0,&cred)) return {};
    struct Release {
        PCREDENTIALW p;
        ~Release() {
            if (p->CredentialBlob) SecureZeroMemory(p->CredentialBlob,p->CredentialBlobSize);
            CredFree(p);
        }
    } release{cred};
    if (!cred->CredentialBlob || !cred->CredentialBlobSize) return {};
    try {
        auto blob = std::string_view(reinterpret_cast<char*>(cred->CredentialBlob),cred->CredentialBlobSize);
        return address(Json::parse(blob)["id_token_email"]);
    } catch (const std::exception&) { return {}; }
}
std::optional<Quota> provider::daemonQuota(std::stop_token stop) {
    const auto deadline = Clock::now()+std::chrono::seconds(14);
    for (const auto& f : hubs()) {
        if (stop.stop_requested() || Clock::now() >= deadline) break;
        const auto j = liveHub(f);
        if (j.kind != Json::Object) continue;
        auto headers = L"Content-Type: application/json\r\nConnect-Protocol-Version: 1\r\nX-Codeium-Csrf-Token: " + wide(j["csrfToken"].text());
        for (bool tls : {false,true}) {
            const auto port = integer(j[tls ? "httpsPort" : "httpPort"],65535);
            if (port < 1 || stop.stop_requested() || Clock::now() >= deadline) continue;
            auto rpc = [&](const wchar_t* method) {
                return request(L"127.0.0.1",std::wstring(L"/exa.language_server_pb.LanguageServerService/")+method,headers,
                    R"({"metadata":{"ideName":"antigravity","extensionName":"quota-gadget","locale":"en"}})",
                    stop,static_cast<INTERNET_PORT>(port),tls).data;
            };
            auto summary = rpc(L"RetrieveUserQuotaSummary");
            auto status = rpc(L"GetUserStatus");
            auto q = provider::parseDaemon(summary,status);
            // Recognized daemon replies stay authoritative even when this account has no quota windows.
            if (status["userStatus"].kind == Json::Object || summary["groups"].kind == Json::Array ||
                summary["response"]["groups"].kind == Json::Array) return q;
        }
    }
    return {};
}
namespace {
std::wstring codexHeaders(const Json& auth) {
    const auto token=auth["tokens"]["access_token"].text(), account=auth["tokens"]["account_id"].text();
    if (!visibleAscii(token) || !visibleAscii(account)) return {};
    return L"Authorization: Bearer "+wide(token)+L"\r\nChatGPT-Account-Id: "+wide(account);
}
Reply codexRequest(const std::wstring& headers,std::stop_token stop,provider::OAuthRequest send,bool details=false) {
    if (headers.empty()) return {};
    return send(L"chatgpt.com",details ? L"/backend-api/wham/rate-limit-reset-credits" : L"/backend-api/wham/usage",
                headers,"",stop);
}
Reply usageRequest(Provider p, const Json& auth, std::stop_token stop, provider::OAuthRequest send, bool details=false) {
    if (p==Provider::Codex) return codexRequest(codexHeaders(auth),stop,send,details);
    auto token=auth["claudeAiOauth"]["accessToken"].text();
    if (!visibleAscii(token)) return {};
    return send(L"api.anthropic.com",L"/api/oauth/usage",L"Authorization: Bearer "+wide(token)+
                L"\r\nanthropic-beta: oauth-2025-04-20","",stop);
}
bool exchange(Provider p, Json& auth, std::stop_token stop, provider::OAuthRequest send) {
    const bool codex = p == Provider::Codex;
    const auto section = codex ? "tokens" : "claudeAiOauth";
    Json tokens = auth[section];
    const auto key = codex ? "refresh_token" : "refreshToken";
    if (tokens[key].text().empty()) return false;
    Json form = Json::object();
    form.set("grant_type",Json::str("refresh_token"));
    form.set("client_id",Json::str(codex ? "app_EMoamEEZ73f0CkXaXp7hrann" : "9d1c250a-e61b-44d9-88ed-5944d1962f5e"));
    form.set("refresh_token",tokens[key]);
    auto res = send(codex ? L"auth.openai.com" : L"platform.claude.com",codex ? L"/oauth/token" : L"/v1/oauth/token",
                       L"Content-Type: application/json",form.dump(),stop);
    const auto& result = res.data;
    if (!visibleAscii(result["access_token"].text())) return false;
    tokens.set(codex ? "access_token" : "accessToken",result["access_token"]);
    if (!result["refresh_token"].text().empty()) tokens.set(key,result["refresh_token"]);
    if (codex) {
        if (result["id_token"].kind == Json::String) tokens.set("id_token",result["id_token"]);
        auth.set("last_refresh",Json::str(isoTime(nowSeconds())));
    } else {
        auto seconds = integer(result["expires_in"],INT32_MAX);
        if (seconds >= 0) tokens.set("expiresAt",Json::num(static_cast<double>((nowSeconds()+seconds)*1000)));
    }
    auth.set(section,std::move(tokens));
    return true;
}
void identity(const Account& a, bool owned, const Json& auth, Quota& q) {
    Json metadata;
    if (a.provider == Provider::Claude) {
        const auto meta = (owned ? a.profile : a.profile.parent_path()) / L".claude.json";
        try { if (!owned || safePath(meta)) metadata = parseFileBytes(readFile(meta)); } catch (const std::exception&) {}
    }
    provider::readIdentity(a.provider,auth,metadata,q);
}
}
Quota provider::fetchOAuth(const Account& a, const fs::path& home, std::stop_token stop, OAuthRequest send) {
    const bool owned = ownedProfile(home,a.profile);
    if (!owned && !(a == Account{a.provider,defaultProfile(a.provider)})) return failed("Invalid profile");
    const auto path = a.profile / credential(a.provider);
    if (owned && !safePath(path)) return failed("Invalid profile");
    if (!fs::exists(path)) {
        if (!owned && a.provider == Provider::Claude) return desktopHistory(stop);
        return failed("Sign in to load quota");
    }
    const auto original = readFile(path);
    Json auth = parseFileBytes(original);
    auto response = usageRequest(a.provider,auth,stop,send);
    if (response.status == 401 && owned && !stop.stop_requested()) {
        if (!exchange(a.provider,auth,stop,send)) return failed("Login expired — re-login");
        if (!ownedProfile(home,a.profile) || !safePath(path)) return failed("Invalid profile");
        const auto current = readFile(path);
        if (current == original) writeAtomic(path,auth.dump());
        else auth = parseFileBytes(current);
        response = usageRequest(a.provider,auth,stop,send);
    }
    if (response.status == 401) return failed("Login expired — re-login");
    if (response.status == 429) return failed("Rate limited — try again later");
    if (response.data.kind != Json::Object) return failed("Check login or connection");
    auto q = provider::parseUsage(a.provider,response.data);
    if (q.resets > 0 && !stop.stop_requested()) {
        const auto detail = usageRequest(a.provider,auth,stop,send,true).data;
        auto count = integer(detail["available_count"],INT32_MAX);
        if (count >= 0) {
            q.resets = count == 0 ? -1 : static_cast<int>(count);
            for (const auto& credit : detail["credits"].items) {
                auto expiry = timestamp(credit["expires_at"].text());
                if (count && expiry && credit["status"].text() == "available") q.expiries.push_back(expiry);
            }
            std::sort(q.expiries.begin(),q.expiries.end());
        }
    }
    identity(a,owned,auth,q);
    return q;
}
std::string localEmail(const Account& a, const fs::path& home) {
    if (a.provider == Provider::Antigravity) return {};
    try {
        bool owned = ownedProfile(home,a.profile);
        if (!owned && !(a == Account{a.provider,defaultProfile(a.provider)})) return {};
        auto path = a.profile/credential(a.provider);
        if (owned && !safePath(path)) return {};
        Json auth;
        try { auth = parseFileBytes(readFile(path)); } catch (const std::exception&) {}
        Quota q;
        identity(a,owned,auth,q);
        return q.email;
    } catch (const std::exception&) { return {}; }
}
bool provider::hasDefaultLogin(const Account& a) {
    try {
        if (!(a == Account{a.provider,defaultProfile(a.provider)})) return false;
        return fs::is_regular_file(a.profile/credential(a.provider)) ||
               (a.provider == Provider::Claude && !histories().empty());
    } catch (const std::exception&) { return false; }
}
bool hasDesktopProvider(Provider p) {
    try {
        if (p==Provider::Codex) {
            auto path=defaultProfile(p)/L"auth.json";
            return safePath(path) && fs::is_regular_file(path);
        }
        if (p==Provider::Antigravity) {
            for (const auto& path : hubs()) if (liveHub(path).kind==Json::Object) return true;
        }
    } catch (const std::exception&) {}
    return false;
}
Quota provider::fetchDesktopCodex(std::stop_token stop,OAuthRequest send) {
    if (stop.stop_requested()) return failed("Refresh cancelled");
    try {
        const auto path=defaultProfile(Provider::Codex)/L"auth.json";
        if (!safePath(path) || !fs::is_regular_file(path)) return failed("Open Codex to sign in");
        const auto auth=parseFileBytes(readFile(path));
        if (auth.kind!=Json::Object) return failed("Offline");
        const auto headers=codexHeaders(auth);
        if (headers.empty()) return failed("Open Codex to sign in");
        auto response=codexRequest(headers,stop,send);
        if (stop.stop_requested()) return failed("Refresh cancelled");
        if (response.status==401) return failed("Open Codex to refresh");
        if (response.status==429) return failed("Rate limited");
        if (response.status<200 || response.status>=300 || response.data.kind!=Json::Object) return failed("Offline");
        return parseUsage(Provider::Codex,response.data);
    } catch (const std::exception&) { return failed("Offline"); }
}
Quota fetchDesktopQuota(Provider p,std::stop_token stop) {
    if (stop.stop_requested()) return failed("Refresh cancelled");
    Quota q;
    if (p==Provider::Codex) q=provider::fetchDesktopCodex(stop,provider::httpsRequest);
    else if (p==Provider::Antigravity) {
        auto reply=provider::daemonQuota(stop);
        if (stop.stop_requested()) return failed("Refresh cancelled");
        if (!reply) return failed("Open Antigravity");
        q=std::move(*reply);
    } else return failed("Quota unavailable");
    if (q.error.empty()) q.fetched=nowSeconds();
    return q;
}
