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
    bool served=false;
    std::jthread thread([&]{
        served=serve(server.s,first,"RetrieveUserQuotaSummary",R"({"groups":[{"buckets":[{"bucketId":"3p-weekly","remainingFraction":0.75}]}]})") &&
               serve(server.s,second,"GetUserStatus",R"({"userStatus":{"email":"demo@example.com","userTier":{"name":"Ultra"}}})");
    });
    const auto q=provider::fetchAntigravity(false,{},[]()->std::string { throw std::runtime_error("unexpected CLI fallback"); });
    thread.join();
    check(served && q.error.empty() && q.tier=="Ultra" && q.email=="demo@example.com" && q.windows.size()==1 &&
          q.windows[0].name=="Claude/GPT Week" && q.windows[0].used==25,"daemon RPC pair and summary precedence");
}
}
void providerTests() {
    auto c=provider::parseUsage(Provider::Codex,Json::parse(R"({
        "rate_limit":{"primary_window":{"used_percent":0,"limit_window_seconds":18000,"reset_at":2000000000},
                      "secondary_window":{"used_percent":100,"limit_window_seconds":604800}},
        "rate_limit_reset_credits":{"available_count":2}})"));
    check(c.windows.size()==2 && c.windows[0].reset==2000000000 && c.windows[0].name=="5h" && c.windows[1].name=="Week" &&
          c.windows[0].used==0 && c.windows[1].used==100 && c.resets==2,"Codex quota windows and credits");
    provider::readIdentity(Provider::Codex,Json::parse(R"({"tokens":{"id_token":"x.eyJlbWFpbCI6InF1b3RhQGV4YW1wbGUuY29tIiwiaHR0cHM6Ly9hcGkub3BlbmFpLmNvbS9hdXRoIjp7ImNoYXRncHRfcGxhbl90eXBlIjoicHJvbGl0ZSJ9fQ.y"}})"),{},c);
    check(c.email=="quota@example.com" && c.tier=="Pro Lite","Codex JWT identity");
    const auto bad=provider::parseUsage(Provider::Codex,Json::parse(R"({"rate_limit":{"primary_window":{"used_percent":101}}})"));
    check(bad.windows.empty() && !bad.error.empty(),"invalid utilization");
    auto claude=provider::parseUsage(Provider::Claude,Json::parse(R"({"five_hour":{"utilization":55,"resets_at":"2030-01-01T02:00:00+02:00"},"seven_day":{"utilization":-1}})"));
    provider::readIdentity(Provider::Claude,Json::parse(R"({"claudeAiOauth":{"subscriptionType":"max","rateLimitTier":"default_claude_max_20x"}})"),
                           Json::parse(R"({"oauthAccount":{"emailAddress":"work@work.dev"}})"),claude);
    check(claude.windows.size()==1 && claude.windows[0].reset==1893456000 && claude.windows[0].used==55 &&
          claude.email=="work@work.dev" && claude.tier=="Max 20×","Claude utilization, expiry and identity");
    auto ag=provider::parseUsage(Provider::Antigravity,Json::parse(R"({"status":"SUCCESS","command":{"name":"usage","data":{"groups":[
        {"name":"Gemini Models","buckets":[{"window":"weekly","remaining_fraction":0.125},{"window":"5h","enabled":false,"remaining_fraction":0}]}
    ]}}})"));
    check(ag.windows.size()==1 && ag.windows[0].name=="Gemini Week" && ag.windows[0].used==87.5,"agy grouped quotas");
    auto hist=Json::parse(R"({"version":2,"samples":[{"t":9000000,"org":"test","u":{"sd":65}},{"t":8000000,"org":"test","u":{"sd":42}}]})");
    auto desktop=provider::historySample(hist,9001);
    check(desktop.windows.size()==1 && desktop.windows[0].used==65 && desktop.fetched==9000,"latest desktop history");
    check(provider::historySample(hist,19000).error=="Open Claude Desktop to refresh","stale desktop history");
    check(provider::displayTier(Json::parse(R"({"_meta":{"antigravity":{"tier":{"id":"g1-ultra-lite-tier"}}}})"))=="Ultra Lite","ACP tier");
    Temporary t;
    Variable profile(L"USERPROFILE",t.dir), local(L"LOCALAPPDATA",t.dir/L"local"), roaming(L"APPDATA",t.dir/L"roaming"),
             path(L"PATH",t.dir/L"bin");
    fs::create_directory(t.dir/L"bin");
    daemonFetch(t.dir);
    fs::remove(t.dir/L".gemini/antigravity/daemon/hub_fixture.json");
    auto agy=t.dir/L"bin/agy.cmd";
    writeAtomic(agy,
        "@echo off\r\nif \"%1\"==\"acp\" goto tier\r\n"
        "echo {\"status\":\"SUCCESS\",\"command\":{\"name\":\"usage\",\"data\":{\"groups\":[{\"name\":\"Gemini Models\",\"buckets\":[{\"window\":\"5h\",\"remaining_fraction\":0.8}]}]}}}\r\nexit /b 0\r\n"
        ":tier\r\necho x>>\"%~dp0tier-count.txt\"\r\nif exist \"%~dp0offline\" exit /b 3\r\nset /p req=\r\n"
        "echo {\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{}}\r\nset /p req=\r\n"
        "echo {\"jsonrpc\":\"2.0\",\"id\":2,\"result\":{\"_meta\":{\"antigravity\":{\"tier\":{\"id\":\"g1-ultra-tier\"}}}}}\r\n");
    auto email=[](){return std::string("fallback@example.com");};
    const auto fallback=provider::fetchAntigravity(false,{},email);
    check(fallback.windows.size()==1 && fallback.windows[0].name=="Gemini 5h" && fallback.tier=="Ultra","daemon absent falls back to usage and ACP");
    const auto count=t.dir/L"bin/tier-count.txt";
    auto first=readFile(count);
    check(provider::fetchAntigravity(false,{},email).tier=="Ultra" && readFile(count)==first,"background tier cache");
    writeAtomic(t.dir/L"bin/offline","1");
    check(provider::fetchAntigravity(true,{},email).tier=="Ultra" && readFile(count).size()>first.size(),"manual lookup retains tier across failure");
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
