#include "Providers.h"
#include <winsock2.h>
#include <windows.h>
#include <objbase.h>
#include <array>
#include <chrono>
#include <stdexcept>
#include <thread>

#pragma comment(lib,"ws2_32.lib")

namespace {
void check(bool pass,const char* name) {
    if (!pass) throw std::runtime_error(name);
}
struct Temporary {
    fs::path dir;
    Temporary() {
        GUID id{};
        wchar_t name[40]{};
        check(SUCCEEDED(CoCreateGuid(&id)) && StringFromGUID2(id,name,40),"provider fixture id");
        dir = fs::temp_directory_path()/(std::wstring(L"quota-provider-")+name);
        check(fs::create_directory(dir),"provider fixture directory");
    }
    ~Temporary() { std::error_code ec; fs::remove_all(dir,ec); }
};
struct Variable {
    const wchar_t* key;
    std::wstring previous;
    Variable(const wchar_t* k,const fs::path& value) : key(k) {
        wchar_t old[32768]{};
        if (GetEnvironmentVariableW(key,old,static_cast<DWORD>(std::size(old)))) previous=old;
        check(SetEnvironmentVariableW(key,value.c_str())!=FALSE,"provider fixture environment");
    }
    ~Variable() { SetEnvironmentVariableW(key,previous.empty() ? nullptr : previous.c_str()); }
};
struct Socket {
    SOCKET s;
    ~Socket() { if (s != INVALID_SOCKET) closesocket(s); }
};
bool serve(SOCKET listener,Socket& client,const char* method,const std::string& response) {
    fd_set readers;
    FD_ZERO(&readers); FD_SET(listener,&readers);
    timeval timeout{5,0};
    if (select(0,&readers,nullptr,nullptr,&timeout)!=1) return false;
    client.s=accept(listener,nullptr,nullptr);
    if (client.s == INVALID_SOCKET) return false;
    DWORD ms=4000;
    setsockopt(client.s,SOL_SOCKET,SO_RCVTIMEO,reinterpret_cast<char*>(&ms),sizeof(ms));
    setsockopt(client.s,SOL_SOCKET,SO_SNDTIMEO,reinterpret_cast<char*>(&ms),sizeof(ms));
    std::string request;
    char bytes[2048];
    while (request.size()<16384 && request.find("\r\n\r\n")==request.npos) {
        int n=recv(client.s,bytes,sizeof(bytes),0);
        if (n <= 0) return false;
        request.append(bytes,static_cast<size_t>(n));
    }
    const auto boundary=request.find("\r\n\r\n");
    const auto lengthHeader=request.find("Content-Length: ");
    if (boundary==request.npos || lengthHeader==request.npos) return false;
    const auto length=std::strtoul(request.c_str()+lengthHeader+16,nullptr,10);
    if (length>8192) return false;
    while (request.size()<boundary+4+length) {
        const auto n=recv(client.s,bytes,sizeof(bytes),0);
        if (n<=0) return false;
        request.append(bytes,static_cast<size_t>(n));
    }
    const bool valid=request.starts_with(std::string("POST /exa.language_server_pb.LanguageServerService/")+method+" ") &&
        request.find("X-Codeium-Csrf-Token: synthetic-test")!=request.npos &&
        request.find("Connect-Protocol-Version: 1")!=request.npos;
    const auto message="HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Type: application/json\r\nContent-Length: "+
        std::to_string(response.size())+"\r\n\r\n"+response;
    if (send(client.s,message.data(),static_cast<int>(message.size()),0)!=static_cast<int>(message.size())) return false;
    // The fixture owns both accepted sockets until the client has consumed both replies.
    return valid;
}
void daemonFetch(const fs::path& root) {
    WSADATA info{};
    check(WSAStartup(MAKEWORD(2,2),&info)==0,"start fixture sockets");
    struct Cleanup { ~Cleanup(){WSACleanup();} } cleanup;
    Socket server{socket(AF_INET,SOCK_STREAM,IPPROTO_TCP)};
    sockaddr_in addr{};
    addr.sin_family=AF_INET;
    addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    int size=sizeof(addr);
    check(server.s!=INVALID_SOCKET && bind(server.s,reinterpret_cast<sockaddr*>(&addr),size)==0 &&
          listen(server.s,4)==0 && getsockname(server.s,reinterpret_cast<sockaddr*>(&addr),&size)==0,"loopback fixture");
    auto dir=root/L".gemini/antigravity/daemon";
    fs::create_directories(dir);
    auto hub=Json::object();
    hub.set("pid",Json::num(GetCurrentProcessId()));
    hub.set("csrfToken",Json::str("synthetic-test")); hub.set("httpPort",Json::num(ntohs(addr.sin_port)));
    writeAtomic(dir/L"hub_fixture.json",hub.dump());
    Socket first{INVALID_SOCKET}, second{INVALID_SOCKET};
    check(canImport({Provider::Antigravity,{}}),"running daemon is available for import without CLI");
    bool served=false;
    std::jthread thread([&]{
        served=serve(server.s,first,"RetrieveUserQuotaSummary",R"({"response":{"groups":[{"buckets":[
            {"bucketId":"gemini-5h","remainingFraction":0.5,"resetTime":"2030-01-01T00:00:00Z"},
            {"bucketId":"gemini-weekly","remainingFraction":1},{"bucketId":"3p-5h","remainingFraction":0},
            {"bucketId":"3p-weekly","remainingFraction":0.75},{"bucketId":"3p-weekly","remainingFraction":0.9}]}]}})") &&
               serve(server.s,second,"GetUserStatus",R"({"userStatus":{"email":"demo@example.com",
                   "planStatus":{"planInfo":{"planName":"Ultra"}},
                   "cascadeModelConfigData":{"clientModelConfigs":[{"label":"Gemini Pro","quotaInfo":{"remainingFraction":0}}]}}})");
    });
    const auto q=provider::fetchAntigravity(false,{},[]()->std::string { throw std::runtime_error("unexpected CLI fallback"); });
    thread.join();
    check(served && q.error.empty() && q.tier=="Ultra" && q.email=="demo@example.com" && q.windows.size()==4 &&
          q.windows[0].name=="Gemini 5h" && q.windows[0].used==50 && q.windows[0].reset==1893456000 &&
          q.windows[1].name=="Gemini Week" && q.windows[1].used==0 &&
          q.windows[2].name=="Claude/GPT 5h" && q.windows[2].used==100 &&
          q.windows[3].name=="Claude/GPT Week" && q.windows[3].used==25,"daemon RPC pair and dual-pool summary precedence");
}

std::string syntheticJwt(const char* plan) {
    auto json = Json::parse(R"({"email":"quota@example.com","https://api.openai.com/auth":{}})");
    auto claims = Json::object();
    claims.set("chatgpt_plan_type",Json::str(plan));
    json.set("https://api.openai.com/auth",std::move(claims));
    constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string token = "x.";
    unsigned buffer=0, bits=0;
    for (unsigned char byte : json.dump()) {
        buffer=(buffer << 8) | byte; bits+=8;
        while (bits>=6) { bits-=6; token+=alphabet[(buffer >> bits) & 63]; }
    }
    if (bits) token+=alphabet[(buffer << (6-bits)) & 63];
    return token+".y";
}

struct OAuthFixture {
    Provider provider = Provider::Codex;
    int usage = 0, exchanges = 0, details = 0;
};
OAuthFixture oauth;
int64_t antigravityEpoch = 100000;
int64_t testEpoch() { return antigravityEpoch; }

provider::Reply fakeOAuth(const wchar_t* host,const std::wstring& path,const std::wstring& headers,
                          const std::string& body,std::stop_token) {
    const bool codex=oauth.provider==Provider::Codex;
    const std::wstring_view domain=host;
    if (path==(codex ? L"/oauth/token" : L"/v1/oauth/token")) {
        check(domain==(codex ? L"auth.openai.com" : L"platform.claude.com"),"refresh transport host");
        check(Json::parse(body)["refresh_token"].text()=="fixture-refresh","refresh uses profile token");
        check(++oauth.exchanges==1,"at most one refresh exchange");
        return {200,Json::parse(R"({"access_token":"fixture-renewed","refresh_token":"fixture-replacement","expires_in":3600})")};
    }
    check(domain==(codex ? L"chatgpt.com" : L"api.anthropic.com") && body.empty(),"usage transport host and method");
    if (codex && path==L"/backend-api/wham/rate-limit-reset-credits") {
        check(++oauth.details==1 && headers.find(L"Bearer fixture-renewed")!=headers.npos,"credit detail uses renewed token");
        return {200,Json::parse(R"({"available_count":2,"credits":[
            {"status":"available","expires_at":"2030-02-01T00:00:00Z"},
            {"status":"consumed","expires_at":"2030-01-01T00:00:00Z"},
            {"status":"available","expires_at":"2030-01-03T00:00:00Z"},
            {"status":"available","expires_at":"invalid"}]})")};
    }
    check(path==(codex ? L"/backend-api/wham/usage" : L"/api/oauth/usage"),"usage API path");
    if (++oauth.usage==1) {
        check(headers.find(L"Bearer fixture-expired")!=headers.npos,"initial usage uses existing token");
        return {401,{}};
    }
    check(oauth.usage==2 && headers.find(L"Bearer fixture-renewed")!=headers.npos,"retry uses renewed token");
    return {200,Json::parse(codex ? R"({"rate_limit":{"primary_window":{"used_percent":70}},
        "rate_limit_reset_credits":{"available_count":3}})" :
        R"({"five_hour":{"utilization":55},"seven_day":{"utilization":10}})")};
}
}
void oauthTests() {
    Temporary t;
    Variable profile(L"USERPROFILE",t.dir/L"user");
    for (auto p : {Provider::Codex,Provider::Claude}) {
        const bool codex=p==Provider::Codex;
        const auto* filename=codex ? L"auth.json" : L".credentials.json";
        const auto* auth=codex ?
            R"({"tokens":{"access_token":"fixture-expired","refresh_token":"fixture-refresh","account_id":"fixture-account"},"future":true})" :
            R"({"claudeAiOauth":{"accessToken":"fixture-expired","refreshToken":"fixture-refresh","subscriptionType":"pro"},"future":true})";
        const Account defaults{p,defaultProfile(p)};
        writeAtomic(defaults.profile/filename,auth);
        oauth={p};
        const auto expired=provider::fetchOAuth(defaults,t.dir,{},fakeOAuth);
        check(expired.error=="Login expired — re-login" && oauth.usage==1 && oauth.exchanges==0 &&
              readFile(defaults.profile/filename)==auth,"401 never refreshes or writes a default profile");
        const Account owned{p,t.dir/L"profiles"/(codex ? L"00112233445566778899aabbccddeeff" : L"11223344556677889900aabbccddeeff")};
        writeAtomic(owned.profile/filename,auth);
        oauth={p};
        const auto quota=provider::fetchOAuth(owned,t.dir,{},fakeOAuth);
        const auto saved=Json::parse(readFile(owned.profile/filename));
        check(quota.error.empty() && oauth.usage==2 && oauth.exchanges==1 && saved["future"].flag(),
              "401 refreshes, persists and retries once for an owned profile");
        check(saved[codex ? "tokens" : "claudeAiOauth"][codex ? "refresh_token" : "refreshToken"].text()=="fixture-replacement",
              "persist replacement refresh token");
        if (codex) check(oauth.details==1 && quota.resets==2 &&
              quota.expiries==std::vector<int64_t>{1893628800,1896134400},"valid available Codex credit expiries are sorted");
        else check(quota.tier=="Pro" && quota.windows.size()==2,"Claude quota and plan survive credential refresh");
        check(readFile(defaults.profile/filename)==auth,"owned refresh leaves synthetic default profile byte-for-byte intact");
    }
}
void providerParserTests() {
    auto c=provider::parseUsage(Provider::Codex,Json::parse(R"({
        "rate_limit":{"primary_window":{"used_percent":0,"limit_window_seconds":18000,"reset_at":2000000000},
                      "secondary_window":{"used_percent":100,"limit_window_seconds":604800}},
        "rate_limit_reset_credits":{"available_count":2}})"));
    check(c.windows.size()==2 && c.windows[0].reset==2000000000 && c.windows[0].name=="5h" && c.windows[1].name=="Week" &&
          c.windows[0].used==0 && c.windows[1].used==100 && c.resets==2,"Codex quota windows and credits");
    for (const auto& [plan, label] : {std::pair{"pro","Pro"},{"prolite","Pro Lite"},{"plus","Plus"},
            {"free","Free"},{"team","Team"},{"business","Business"},{"enterprise","Enterprise"},{"unrecognized",""}}) {
        Json auth=Json::object(), tokens=Json::object();
        tokens.set("id_token",Json::str(syntheticJwt(plan)));
        auth.set("tokens",std::move(tokens));
        provider::readIdentity(Provider::Codex,auth,{},c);
        check(c.email=="quota@example.com" && c.tier==label,"Codex JWT identity and tier");
    }
    const auto bad=provider::parseUsage(Provider::Codex,Json::parse(R"({"rate_limit":{"primary_window":{"used_percent":101}}})"));
    check(bad.windows.empty() && !bad.error.empty(),"invalid utilization");
    auto claude=provider::parseUsage(Provider::Claude,Json::parse(R"({"five_hour":{"utilization":55,"resets_at":"2030-01-01T02:00:00+02:00"},
        "seven_day":{"utilization":100,"resets_at":"2030-01-02T00:00:00Z"}})"));
    check(claude.windows.size()==2 && claude.windows[0].name=="5h" && claude.windows[0].reset==1893456000 &&
          claude.windows[0].used==55 && claude.windows[1].name=="Week" && claude.windows[1].used==100 &&
          claude.windows[1].reset==1893542400,"Claude utilization and expiry");
    check(provider::parseUsage(Provider::Claude,Json::parse(R"({"five_hour":{"utilization":55},
        "seven_day":{"utilization":-1}})")).windows.size()==1,"discard invalid weekly utilization");
    auto claudeAuth=Json::parse(R"({"claudeAiOauth":{"subscriptionType":"max","rateLimitTier":"default_claude_max_20x"}})");
    const auto metadata=Json::parse(R"({"oauthAccount":{"emailAddress":"work@work.dev"}})");
    provider::readIdentity(Provider::Claude,claudeAuth,metadata,claude);
    check(claude.email=="work@work.dev" && claude.tier=="Max 20×","Claude Max 20× metadata");
    auto five=Json::parse(R"({"claudeAiOauth":{"subscriptionType":"max","rateLimitTier":"default_claude_max_5x"}})");
    provider::readIdentity(Provider::Claude,five,metadata,claude);
    check(claude.tier=="Max 5×","Claude Max 5× metadata");
    auto ag=provider::parseUsage(Provider::Antigravity,Json::parse(R"({"status":"SUCCESS","command":{"name":"usage","data":{"groups":[
        {"name":"Gemini Models","buckets":[{"window":"weekly","remaining_fraction":0.125},{"window":"5h","enabled":false,"remaining_fraction":0}]}
    ]}}})"));
    check(ag.windows.size()==1 && ag.windows[0].name=="Gemini Week" && ag.windows[0].used==87.5,"agy grouped quotas");
    const auto legacy=provider::parseDaemon({},Json::parse(R"({"userStatus":{"cascadeModelConfigData":{"clientModelConfigs":[
        {"label":"Gemini Pro","quotaInfo":{"remainingFraction":0.75}},
        {"label":"Gemini Argon","quotaInfo":{"remainingFraction":0}},
        {"label":"Claude Sonnet","quotaInfo":{"remainingFraction":0.5}},
        {"label":"GPT","quotaInfo":{"remainingFraction":0.2}},
        {"label":"Claude Disabled","disabled":true,"quotaInfo":{"remainingFraction":0}}]}}})"));
    check(legacy.windows.size()==2 && legacy.windows[0].name=="Gemini" && legacy.windows[0].used==25 &&
          legacy.windows[1].name=="Claude/GPT" && legacy.windows[1].used==80,"legacy daemon model pools");
    const auto paid=provider::parseDaemon({},Json::parse(R"({"userStatus":{
        "planStatus":{"planInfo":{"planName":"Pro"}},
        "userTier":{"id":"g1-ultra-tier","name":"Google AI Ultra"}}})"));
    check(paid.tier=="Ultra","daemon subscription tier takes precedence over the base plan");
    const auto named=provider::parseDaemon({},Json::parse(R"json({"userStatus":{
        "planStatus":{"planInfo":{"planName":"Pro"}},"userTier":{"name":"Google AI Ultra (5x)"}}})json"));
    check(named.tier=="Ultra 5×","daemon subscription tier name uses ACP formatting");
    auto hist=Json::parse(R"({"version":2,"samples":[{"t":9000000,"org":"test","u":{"sd":65}},{"t":8000000,"org":"test","u":{"sd":42}}]})");
    auto desktop=provider::historySample(hist,9001);
    check(desktop.windows.size()==1 && desktop.windows[0].used==65 && desktop.fetched==9000,"latest desktop history");
    check(provider::historySample(hist,16200).error.empty() &&
          provider::historySample(hist,16201).error=="Open Claude Desktop to refresh","two-hour desktop history boundary");
    hist.set("version",Json::num(1));
    check(provider::historySample(hist,9001).windows.size()==1,"legacy desktop history v1");
    hist.set("version",Json::num(3));
    check(provider::historySample(hist,9001).windows.empty(),"unsupported desktop history");
    check(provider::displayTier(Json::parse(R"({"_meta":{"antigravity":{"tier":{"id":"g1-ultra-lite-tier"}}}})"))=="Ultra Lite","ACP tier");
}
void desktopHistoryTests() {
    Temporary t;
    Variable profile(L"USERPROFILE",t.dir/L"user"), local(L"LOCALAPPDATA",t.dir/L"local"),
             roaming(L"APPDATA",t.dir/L"roaming");
    Account defaults{Provider::Claude,defaultProfile(Provider::Claude)};
    const auto file=t.dir/L"roaming/Claude/plan-usage-history.json";
    const auto packaged=t.dir/L"local/Packages/Claude_fixture/LocalCache/Roaming/Claude/plan-usage-history.json";
    auto writeHistory=[](const fs::path& path,int version,int64_t ago,int weekly) {
        auto history=Json::parse(R"({"samples":[{"org":"fixture","u":{"fh":14}}]})");
        history.set("version",Json::num(version));
        auto entry=history["samples"].items.front();
        entry.set("t",Json::num(static_cast<double>((nowSeconds()-ago)*1000)));
        entry.set("u",Json::parse("{\"fh\":14,\"sd\":"+std::to_string(weekly)+"}"));
        auto samples=Json::array(); samples.items.push_back(std::move(entry));
        history.set("samples",std::move(samples));
        writeAtomic(path,history.dump());
    };
    writeHistory(file,1,120,20);
    check(fetchQuota(defaults,t.dir,false,{}).windows.size()==2,"default Claude falls back to v1 roaming history");
    writeHistory(packaged,2,30,30);
    auto q=fetchQuota(defaults,t.dir,false,{});
    check(q.windows.size()==2 && q.windows[1].used==30,"newer packaged v2 history wins");
    writeHistory(file,1,7250,20); writeHistory(packaged,2,7300,30);
    q=fetchQuota(defaults,t.dir,false,{});
    check(q.windows.empty() && q.error=="Open Claude Desktop to refresh","desktop fallback shows stale guidance");
    Account owned{Provider::Claude,t.dir/L"profiles/00112233445566778899aabbccddeeff"};
    check(fetchQuota(owned,t.dir,false,{}).error=="Sign in to load quota","owned Claude never uses default history");
}
void antigravityTests() {
    Temporary t;
    Variable profile(L"USERPROFILE",t.dir), local(L"LOCALAPPDATA",t.dir/L"local"), roaming(L"APPDATA",t.dir/L"roaming"),
             path(L"PATH",t.dir/L"bin");
    fs::create_directory(t.dir/L"bin");
    daemonFetch(t.dir);
    const auto hub=t.dir/L".gemini/antigravity/daemon/hub_fixture.json";
    auto stopped=Json::parse(readFile(hub));
    stopped.set("pid",Json::num(0));
    writeAtomic(hub,stopped.dump());
    check(!canImport({Provider::Antigravity,{}}),"expired daemon registration is unavailable for import");
    fs::remove(hub);
    auto agy=t.dir/L"bin/agy.cmd";
    writeAtomic(agy,
        "@echo off\r\nif \"%1\"==\"acp\" goto tier\r\n"
        "echo {\"status\":\"SUCCESS\",\"command\":{\"name\":\"usage\",\"data\":{\"groups\":[{\"name\":\"Gemini Models\",\"buckets\":[{\"window\":\"5h\",\"remaining_fraction\":0.8}]}]}}}\r\nexit /b 0\r\n"
        ":tier\r\necho x>>\"%~dp0tier-count.txt\"\r\nif exist \"%~dp0offline\" exit /b 3\r\nset /p req=\r\n"
        "echo {\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{}}\r\nset /p req=\r\n"
        "echo {\"jsonrpc\":\"2.0\",\"id\":2,\"result\":{\"_meta\":{\"antigravity\":{\"tier\":{\"id\":\"g1-ultra-tier\"}}}}}\r\n");
    auto email=[](){return std::string("fallback@example.com");};
    const auto fallback=provider::fetchAntigravity(false,{},email,testEpoch);
    check(fallback.windows.size()==1 && fallback.windows[0].name=="Gemini 5h" && fallback.tier=="Ultra","daemon absent falls back to usage and ACP");
    const auto count=t.dir/L"bin/tier-count.txt";
    auto first=readFile(count);
    antigravityEpoch+=21599;
    check(provider::fetchAntigravity(false,{},email,testEpoch).tier=="Ultra" && readFile(count)==first,
          "background tier cache remains valid just before six hours");
    ++antigravityEpoch;
    check(provider::fetchAntigravity(false,{},email,testEpoch).tier=="Ultra" && readFile(count).size()>first.size(),
          "background lookup refreshes after six hours");
    first=readFile(count);
    writeAtomic(t.dir/L"bin/offline","1");
    check(provider::fetchAntigravity(true,{},email,testEpoch).tier=="Ultra" && readFile(count).size()>first.size(),
          "manual lookup bypasses fresh cache and retains tier across failure");
    auto attempts=readFile(count);
    fs::remove(t.dir/L"bin/offline");
    check(provider::fetchAntigravity(false,{},email,testEpoch).tier=="Ultra" && readFile(count).size()>attempts.size(),
          "next background lookup retries transient tier failure");
    attempts=readFile(count);
    check(provider::fetchAntigravity(false,{},[]{return std::string("other@example.com");},testEpoch).tier=="Ultra" &&
          readFile(count).size()>attempts.size(),"new CLI identity invalidates cached tier");
}
void providerLoginTests() {
    Temporary t;
    Variable profile(L"USERPROFILE",t.dir), path(L"PATH",t.dir/L"bin");
    fs::create_directory(t.dir/L"bin");
    const auto fake=t.dir/L"bin/codex.cmd";
    writeAtomic(fake,"@echo off\r\nif /i \"%CD%\" neq \"%CODEX_HOME%\" exit /b 1\r\nif /i \"%1\" neq \"login\" exit /b 2\r\necho ok>success.txt\r\n");
    Account a{Provider::Codex,t.dir/L"profiles"/L"00112233445566778899aabbccddeeff"};
    check(login(a,t.dir,{}) && fs::exists(a.profile/L"success.txt"),"isolated Codex login home");
    check(!login({Provider::Codex,t.dir/L".codex"},t.dir,{}),"refuse default login write");
    Account b{Provider::Claude,a.profile};
    writeAtomic(b.profile/L".claude.json",R"({"oauthAccount":{"emailAddress":"test@work.dev"}})");
    writeAtomic(b.profile/L".credentials.json","\xef\xbb\xbf{}");
    auto unavailable=fetchQuota(b,t.dir,false,{});
    check(unavailable.windows.empty() && !unavailable.error.empty() && unavailable.email=="test@work.dev" &&
          localEmail(b,t.dir)==unavailable.email,"identity retained on unavailable quota");
    writeAtomic(fake,"@echo off\r\necho ready>running.txt\r\n\"%SystemRoot%\\System32\\ping.exe\" -n 20 127.0.0.1 >nul\r\necho late>finished.txt\r\n");
    bool signedIn=true;
    std::jthread loginThread([&](std::stop_token stop){ signedIn=login(a,t.dir,stop); });
    auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(4);
    while (!fs::exists(a.profile/L"running.txt") && std::chrono::steady_clock::now()<deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    loginThread.request_stop(); loginThread.join();
    check(!signedIn && fs::exists(a.profile/L"running.txt") && !fs::exists(a.profile/L"finished.txt"),"cancel running login");
}
