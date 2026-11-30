#include <winsock2.h>
#include "ProviderFixtures.h"
#include <windows.h>
#include <objbase.h>
#include <array>
#include <chrono>
#include <stdexcept>
#include <thread>
#include <filesystem>

namespace qg::test {

namespace fs = std::filesystem;

#pragma comment(lib, "ws2_32.lib")

namespace {

struct Socket {
    SOCKET s;
    ~Socket() {
        if (s != INVALID_SOCKET) closesocket(s);
    }
};
bool serve(SOCKET listener, Socket& client, const char* method, const std::string& response) {
    fd_set readers;
    FD_ZERO(&readers);
    FD_SET(listener, &readers);
    timeval timeout{5, 0};
    if (select(0, &readers, nullptr, nullptr, &timeout) != 1) return false;
    client.s = accept(listener, nullptr, nullptr);
    if (client.s == INVALID_SOCKET) return false;
    DWORD ms = 4000;
    setsockopt(client.s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<char*>(&ms), sizeof(ms));
    setsockopt(client.s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<char*>(&ms), sizeof(ms));
    std::string request;
    char bytes[2048];
    while (request.size() < 16384 && request.find("\r\n\r\n") == request.npos) {
        int n = recv(client.s, bytes, sizeof(bytes), 0);
        if (n <= 0) return false;
        request.append(bytes, static_cast<size_t>(n));
    }
    const auto boundary = request.find("\r\n\r\n");
    const auto lengthHeader = request.find("Content-Length: ");
    if (boundary == request.npos || lengthHeader == request.npos) return false;
    const auto length = std::strtoul(request.c_str() + lengthHeader + 16, nullptr, 10);
    if (length > 8192) return false;
    while (request.size() < boundary + 4 + length) {
        const auto n = recv(client.s, bytes, sizeof(bytes), 0);
        if (n <= 0) return false;
        request.append(bytes, static_cast<size_t>(n));
    }
    const bool valid =
        request.starts_with(std::string("POST /exa.language_server_pb.LanguageServerService/") + method + " ") &&
        request.find("X-Codeium-Csrf-Token: synthetic-test") != request.npos &&
        request.find("Connect-Protocol-Version: 1") != request.npos;
    const auto message =
        "HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Type: application/json\r\nContent-Length: " +
        std::to_string(response.size()) + "\r\n\r\n" + response;
    if (send(client.s, message.data(), static_cast<int>(message.size()), 0) != static_cast<int>(message.size()))
        return false;
    // The fixture owns both accepted sockets until the client has consumed both replies.
    return valid;
}
void daemonFetch(const fs::path& root) {
    WSADATA info{};
    check(WSAStartup(MAKEWORD(2, 2), &info) == 0, "start fixture sockets");
    struct Cleanup {
        ~Cleanup() { WSACleanup(); }
    } cleanup;
    Socket server{socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)};
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int size = sizeof(addr);
    check(server.s != INVALID_SOCKET && bind(server.s, reinterpret_cast<sockaddr*>(&addr), size) == 0 &&
              listen(server.s, 4) == 0 && getsockname(server.s, reinterpret_cast<sockaddr*>(&addr), &size) == 0,
          "loopback fixture");
    auto dir = root / L".gemini/antigravity/daemon";
    fs::create_directories(dir);
    auto hub = Json::object();
    hub.set("pid", Json::num(GetCurrentProcessId()));
    hub.set("csrfToken", Json::str("synthetic-test"));
    hub.set("httpPort", Json::num(ntohs(addr.sin_port)));
    writeFileAtomic(dir / L"hub_fixture.json", hub.dump());
    Socket first{INVALID_SOCKET}, second{INVALID_SOCKET};
    check(canImport({ProviderKind::Antigravity, {}}), "running daemon is available for import without CLI");
    bool served = false;
    std::jthread thread([&] {
        served = serve(server.s, first, "RetrieveUserQuotaSummary", R"({"response":{"groups":[{"buckets":[
            {"bucketId":"gemini-weekly","remainingFraction":1},
            {"bucketId":"gemini-5h","remainingFraction":0.5,"resetTime":"2030-01-01T00:00:00Z"},
            {"bucketId":"3p-weekly","remainingFraction":0.75},{"bucketId":"3p-5h","remainingFraction":0},{"bucketId":"3p-weekly","remainingFraction":0.9}]}]}})") &&
                 serve(server.s, second, "GetUserStatus", R"({"userStatus":{"email":"demo@example.com",
                   "planStatus":{"planInfo":{"planName":"Ultra"}},
                   "cascadeModelConfigData":{"clientModelConfigs":[{"label":"Gemini Pro","quotaInfo":{"remainingFraction":0}}]}}})");
    });
    const auto q = provider::fetchAntigravity(
        false, {}, []() -> std::string { throw std::runtime_error("unexpected CLI fallback"); });
    thread.join();
    check(served && q.error.empty() && q.tier == "Ultra" && q.email == "demo@example.com" &&
              q.windows.size() == 4 && q.windows[0].name == "Gemini 5h" && q.windows[0].usedPercent == 50 &&
              q.windows[0].resetEpoch == 1893456000 && q.windows[1].name == "Gemini Week" &&
              q.windows[1].usedPercent == 0 && q.windows[2].name == "Claude 5h" &&
              q.windows[2].usedPercent == 100 && q.windows[3].name == "Claude Week" &&
              q.windows[3].usedPercent == 25,
          "daemon RPC pair and dual-pool summary precedence");
}

struct OAuthFixture {
    ProviderKind provider = ProviderKind::Codex;
    int usage = 0, exchanges = 0, details = 0;
};
OAuthFixture oauth;
int64_t antigravityEpoch = 100000;
int64_t testEpoch() {
    return antigravityEpoch;
}

provider::Reply fakeOAuth(const wchar_t* host, const std::wstring& path, const std::wstring& headers,
                          const std::string& body, CancelToken) {
    const bool codex = oauth.provider == ProviderKind::Codex;
    const std::wstring_view domain = host;
    if (path == (codex ? L"/oauth/token" : L"/v1/oauth/token")) {
        check(domain == (codex ? L"auth.openai.com" : L"platform.claude.com"), "refresh transport host");
        check(Json::parse(body)["refresh_token"].text() == "fixture-refresh", "refresh uses profile token");
        check(++oauth.exchanges == 1, "at most one refresh exchange");
        return {
            200,
            Json::parse(
                R"({"access_token":"fixture-renewed","refresh_token":"fixture-replacement","expires_in":3600})")};
    }
    check(domain == (codex ? L"chatgpt.com" : L"api.anthropic.com") && body.empty(),
          "usage transport host and method");
    if (codex && path == L"/backend-api/wham/rate-limit-reset-credits") {
        check(++oauth.details == 1 && headers.find(L"Bearer fixture-renewed") != headers.npos,
              "credit detail uses renewed token");
        return {200, Json::parse(R"({"available_count":2,"credits":[
            {"status":"available","expires_at":"2030-02-01T00:00:00Z"},
            {"status":"consumed","expires_at":"2030-01-01T00:00:00Z"},
            {"status":"available","expires_at":"2030-01-03T00:00:00Z"},
            {"status":"available","expires_at":"invalid"}]})")};
    }
    check(path == (codex ? L"/backend-api/wham/usage" : L"/api/oauth/usage"), "usage API path");
    if (++oauth.usage == 1) {
        check(headers.find(L"Bearer fixture-expired") != headers.npos, "initial usage uses existing token");
        return {401, {}};
    }
    check(oauth.usage == 2 && headers.find(L"Bearer fixture-renewed") != headers.npos, "retry uses renewed token");
    return {200, Json::parse(codex ? R"({"rate_limit":{"primary_window":{"used_percent":70}},
        "rate_limit_reset_credits":{"available_count":3}})"
                                   : R"({"five_hour":{"utilization":55},"seven_day":{"utilization":10}})")};
}
} // namespace
void oauthTests() {
    Temporary t;
    Variable profile(L"USERPROFILE", t.dir / L"user");
    for (auto p : {ProviderKind::Codex, ProviderKind::Claude}) {
        const bool codex = p == ProviderKind::Codex;
        const auto* filename = codex ? L"auth.json" : L".credentials.json";
        const auto* auth =
            codex
                ? R"({"tokens":{"access_token":"fixture-expired","refresh_token":"fixture-refresh","account_id":"fixture-account"},"future":true})"
                : R"({"claudeAiOauth":{"accessToken":"fixture-expired","refreshToken":"fixture-refresh","subscriptionType":"pro"},"future":true})";
        const AccountSpec defaults{p, defaultProfileDir(p)};
        writeFileAtomic(joinPath(defaults.profileDir, filename), auth);
        oauth = {p};
        const auto expired = provider::fetchOAuth(defaults, t.dir, {}, fakeOAuth);
        check(expired.error == "Login expired — re-login" && oauth.usage == 1 && oauth.exchanges == 0 &&
                  readFileBytes(joinPath(defaults.profileDir, filename)) == auth,
              "401 never refreshes or writes a default profile");
        const AccountSpec owned{
            p, (t.dir / L"profiles" /
                (codex ? L"00112233445566778899aabbccddeeff" : L"11223344556677889900aabbccddeeff"))
                   .native()};
        writeFileAtomic(joinPath(owned.profileDir, filename), auth);
        oauth = {p};
        const auto quota = provider::fetchOAuth(owned, t.dir, {}, fakeOAuth);
        const auto saved = Json::parse(readFileBytes(joinPath(owned.profileDir, filename)));
        check(quota.error.empty() && oauth.usage == 2 && oauth.exchanges == 1 && saved["future"].flag(),
              "401 refreshes, persists and retries once for an owned profile");
        check(saved[codex ? "tokens" : "claudeAiOauth"][codex ? "refresh_token" : "refreshToken"].text() ==
                  "fixture-replacement",
              "persist replacement refresh token");
        if (codex)
            check(oauth.details == 1 && quota.savedResets == 2 &&
                      quota.resetExpiries == std::vector<int64_t>{1893628800, 1896134400},
                  "valid available Codex credit expiries are sorted");
        else
            check(quota.tier == "Pro" && quota.windows.size() == 2,
                  "Claude quota and plan survive credential refresh");
        check(readFileBytes(joinPath(defaults.profileDir, filename)) == auth,
              "owned refresh leaves synthetic default profile byte-for-byte intact");
    }
}
void desktopHistoryTests() {
    Temporary t;
    Variable profile(L"USERPROFILE", t.dir / L"user"), local(L"LOCALAPPDATA", t.dir / L"local"),
        roaming(L"APPDATA", t.dir / L"roaming");
    AccountSpec defaults{ProviderKind::Claude, defaultProfileDir(ProviderKind::Claude)};
    const auto file = t.dir / L"roaming/Claude/plan-usage-history.json";
    const auto packaged =
        t.dir / L"local/Packages/Claude_fixture/LocalCache/Roaming/Claude/plan-usage-history.json";
    auto writeHistory = [](const fs::path& path, int version, int64_t ago, int weekly) {
        auto history = Json::parse(R"({"samples":[{"org":"fixture","u":{"fh":14}}]})");
        history.set("version", Json::num(version));
        auto entry = history["samples"].items().front();
        entry.set("t", Json::num(static_cast<double>((nowEpochSeconds() - ago) * 1000)));
        entry.set("u", Json::parse("{\"fh\":14,\"sd\":" + std::to_string(weekly) + "}"));
        auto samples = Json::array();
        samples.push(std::move(entry));
        history.set("samples", std::move(samples));
        writeFileAtomic(path, history.dump());
    };
    writeHistory(file, 1, 120, 20);
    check(fetchQuota(defaults, t.dir, false, {}).windows.size() == 2,
          "default Claude falls back to v1 roaming history");
    writeHistory(packaged, 2, 30, 30);
    auto q = fetchQuota(defaults, t.dir, false, {});
    check(q.windows.size() == 2 && q.windows[1].usedPercent == 30, "newer packaged v2 history wins");
    writeHistory(file, 1, 7250, 20);
    writeHistory(packaged, 2, 7300, 30);
    q = fetchQuota(defaults, t.dir, false, {});
    check(q.windows.empty() && q.error == "Open Claude Desktop to refresh",
          "desktop fallback shows stale guidance");
    AccountSpec owned{ProviderKind::Claude, (t.dir / L"profiles/00112233445566778899aabbccddeeff").native()};
    check(fetchQuota(owned, t.dir, false, {}).error == "Sign in to load quota",
          "owned Claude never uses default history");
}
void antigravityTests() {
    Temporary t;
    Variable profile(L"USERPROFILE", t.dir), local(L"LOCALAPPDATA", t.dir / L"local"),
        roaming(L"APPDATA", t.dir / L"roaming"), path(L"PATH", t.dir / L"bin");
    fs::create_directory(t.dir / L"bin");
    daemonFetch(t.dir);
    const auto hub = t.dir / L".gemini/antigravity/daemon/hub_fixture.json";
    auto stopped = Json::parse(readFileBytes(hub));
    stopped.set("pid", Json::num(0));
    writeFileAtomic(hub, stopped.dump());
    check(!canImport({ProviderKind::Antigravity, {}}), "expired daemon registration is unavailable for import");
    fs::remove(hub);
    auto agy = t.dir / L"bin/agy.cmd";
    writeFileAtomic(
        agy,
        "@echo off\r\nif \"%1\"==\"acp\" goto tier\r\n"
        "echo {\"status\":\"SUCCESS\",\"command\":{\"name\":\"usage\",\"data\":{\"groups\":[{\"name\":\"Gemini "
        "Models\",\"buckets\":[{\"window\":\"5h\",\"remaining_fraction\":0.8}]}]}}}\r\nexit /b 0\r\n"
        ":tier\r\necho x>>\"%~dp0tier-count.txt\"\r\nif exist \"%~dp0offline\" exit /b 3\r\nset /p req=\r\n"
        "echo {\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{}}\r\nset /p req=\r\n"
        "echo "
        "{\"jsonrpc\":\"2.0\",\"id\":2,\"result\":{\"_meta\":{\"antigravity\":{\"tier\":{\"id\":\"g1-ultra-tier\"}"
        "}}}}\r\n");
    auto email = []() { return std::string("fallback@example.com"); };
    const auto fallback = provider::fetchAntigravity(false, {}, email, testEpoch);
    check(fallback.windows.size() == 1 && fallback.windows[0].name == "Gemini 5h" && fallback.tier == "Ultra",
          "daemon absent falls back to usage and ACP");
    const auto count = t.dir / L"bin/tier-count.txt";
    auto first = readFileBytes(count);
    antigravityEpoch += 21599;
    check(provider::fetchAntigravity(false, {}, email, testEpoch).tier == "Ultra" && readFileBytes(count) == first,
          "background tier cache remains valid just before six hours");
    ++antigravityEpoch;
    check(provider::fetchAntigravity(false, {}, email, testEpoch).tier == "Ultra" &&
              readFileBytes(count).size() > first.size(),
          "background lookup refreshes after six hours");
    first = readFileBytes(count);
    writeFileAtomic(t.dir / L"bin/offline", "1");
    check(provider::fetchAntigravity(true, {}, email, testEpoch).tier == "Ultra" &&
              readFileBytes(count).size() > first.size(),
          "manual lookup bypasses fresh cache and retains tier across failure");
    auto attempts = readFileBytes(count);
    fs::remove(t.dir / L"bin/offline");
    check(provider::fetchAntigravity(false, {}, email, testEpoch).tier == "Ultra" &&
              readFileBytes(count).size() > attempts.size(),
          "next background lookup retries transient tier failure");
    attempts = readFileBytes(count);
    check(provider::fetchAntigravity(
              false, {}, [] { return std::string("other@example.com"); }, testEpoch)
                      .tier == "Ultra" &&
              readFileBytes(count).size() > attempts.size(),
          "new CLI identity invalidates cached tier");
}

} // namespace qg::test
