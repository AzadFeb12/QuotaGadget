#include "ProviderCommon.h"
#include "platform/Process.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <wincred.h>

namespace qg {

namespace {
using namespace provider;
bool enabled(const Json& j) {
    return !j["disabled"].flag() && j["enabled"].flag(true);
}
void addFraction(AccountQuota& q, const std::string& name, const Json& bucket, bool desktop) {
    const double n = bucket[desktop ? "remainingFraction" : "remaining_fraction"].number(-1);
    if (name.empty() || !enabled(bucket) || !(n >= 0 && n <= 1)) return;
    QuotaWindow w{name, 100 * (1 - n), parseIsoTimestamp(bucket[desktop ? "resetTime" : "reset_time"].text())};
    auto it =
        std::find_if(q.windows.begin(), q.windows.end(), [&](const QuotaWindow& a) { return a.name == name; });
    if (it == q.windows.end())
        q.windows.push_back(std::move(w));
    else if (it->usedPercent < w.usedPercent || (it->usedPercent == w.usedPercent && !it->resetEpoch))
        *it = std::move(w);
}
void groups(AccountQuota& q, const Json& data, bool desktop) {
    for (const auto& group : data.items) {
        auto pool = group[desktop ? "displayName" : "name"].text();
        if (pool == "Gemini Models")
            pool = "Gemini";
        else if (pool == "Claude and GPT models")
            pool = "Claude/GPT";
        else if (desktop || !plainText(pool))
            pool.clear();
        for (const auto& b : group["buckets"].items) {
            auto id = b["bucketId"].text(), period = b["window"].text();
            std::string name;
            if (desktop && id == "gemini-5h")
                name = "Gemini 5h";
            else if (desktop && id == "gemini-weekly")
                name = "Gemini Week";
            else if (desktop && id == "3p-5h")
                name = "Claude/GPT 5h";
            else if (desktop && id == "3p-weekly")
                name = "Claude/GPT Week";
            else if (!pool.empty() &&
                     (period == "5h" || period == "weekly" || (!desktop && !period.empty() && plainText(period))))
                name = pool + " " + (period == "weekly" ? "Week" : period);
            addFraction(q, name, b, desktop);
        }
    }
}
std::string formatTier(const Json& tier) {
    auto id = tier["id"].text();
    if (id.size() > 8 && id.starts_with("g1-") && id.ends_with("-tier")) {
        auto name = normalizePlan(id.substr(3, id.size() - 8));
        if (!name.empty()) return name;
    }
    auto name = tier["name"].text();
    constexpr std::string_view prefix = "Google AI ";
    if (name.starts_with(prefix)) name.erase(0, prefix.size());
    if (!plainText(name) || name == "Google AI") return {};
    if (name == "Ultra (5x)") return "Ultra 5×";
    if (name == "Ultra (20x)") return "Ultra 20×";
    return name;
}
std::vector<std::wstring> hubs() {
    std::vector<std::pair<uint64_t, std::wstring>> matches;
    for (auto dir : {under(L"USERPROFILE", L".gemini/antigravity/daemon"),
                     under(L"LOCALAPPDATA", L"Antigravity/daemon"), under(L"APPDATA", L"Antigravity/daemon")}) {
        if (dir.empty() || !isSafeIsolatedPath(dir)) continue;
        for (const auto& entry : listDirectory(dir)) {
            if (entry.directory || entry.reparsePoint || !entry.name.starts_with(L"hub_") ||
                fileExtension(entry.name) != L".json")
                continue;
            matches.emplace_back(entry.modified, joinPath(dir, entry.name));
        }
    }
    std::sort(matches.rbegin(), matches.rend());
    std::vector<std::wstring> files;
    for (const auto& [mtime, path] : matches) {
        files.push_back(path);
        if (files.size() == 10) break;
    }
    return files;
}
Json liveHub(const std::wstring& path) {
    try {
        if (!isSafeIsolatedPath(path) || fileSize(path) > 65536) return {};
        auto j = parseFileBytes(readFileBytes(path));
        auto pid = integer(j["pid"], UINT32_MAX);
        if (pid <= 0 || !visibleAscii(j["csrfToken"].text()) ||
            (integer(j["httpPort"], 65535) <= 0 && integer(j["httpsPort"], 65535) <= 0))
            return {};
        KernelHandle proc(OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(pid)));
        if (!proc) return {};
        const auto status = WaitForSingleObject(proc.value, 0);
        if (status == WAIT_TIMEOUT) return j;
    } catch (const std::exception&) {
    }
    return {};
}
} // namespace
void provider::parseAntigravityUsage(AccountQuota& quota, const Json& json) {
    if (json["status"].text() == "SUCCESS" && json["command"]["name"].text() == "usage")
        groups(quota, json["command"]["data"]["groups"], false);
}

AccountQuota provider::parseDaemon(const Json& summary, const Json& data) {
    AccountQuota q;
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
            if (label.starts_with("gemini") && label.find("argon") == label.npos)
                addFraction(q, "Gemini", m["quotaInfo"], true);
            if (label.starts_with("claude") || label.starts_with("gpt"))
                addFraction(q, "Claude/GPT", m["quotaInfo"], true);
        }
    }
    if (q.windows.empty()) q.error = "Quota unavailable";
    return q;
}
std::string provider::displayTier(const Json& data) {
    return formatTier(data["_meta"]["antigravity"]["tier"]);
}
std::string provider::agyEmail() {
    PCREDENTIALW cred{};
    if (!CredReadW(L"gemini:antigravity", CRED_TYPE_GENERIC, 0, &cred)) return {};
    struct Release {
        PCREDENTIALW p;
        ~Release() {
            if (p->CredentialBlob) SecureZeroMemory(p->CredentialBlob, p->CredentialBlobSize);
            CredFree(p);
        }
    } release{cred};
    if (!cred->CredentialBlob || !cred->CredentialBlobSize) return {};
    try {
        auto blob = std::string_view(reinterpret_cast<char*>(cred->CredentialBlob), cred->CredentialBlobSize);
        return address(Json::parse(blob)["id_token_email"]);
    } catch (const std::exception&) {
        return {};
    }
}
std::optional<AccountQuota> provider::daemonQuota(CancelToken stop) {
    const auto deadline = GetTickCount64() + 14000;
    for (const auto& f : hubs()) {
        if (stop.stop_requested() || GetTickCount64() >= deadline) break;
        const auto j = liveHub(f);
        if (j.kind != Json::Object) continue;
        auto headers = L"Content-Type: application/json\r\nConnect-Protocol-Version: 1\r\nX-Codeium-Csrf-Token: " +
                       utf8ToWide(j["csrfToken"].text());
        for (bool tls : {false, true}) {
            const auto port = integer(j[tls ? "httpsPort" : "httpPort"], 65535);
            if (port < 1 || stop.stop_requested() || GetTickCount64() >= deadline) continue;
            auto rpc = [&](const wchar_t* method) {
                return loopbackRequest(
                           static_cast<unsigned short>(port), tls,
                           std::wstring(L"/exa.language_server_pb.LanguageServerService/") + method, headers,
                           R"({"metadata":{"ideName":"antigravity","extensionName":"quota-gadget","locale":"en"}})",
                           stop)
                    .data;
            };
            auto summary = rpc(L"RetrieveUserQuotaSummary");
            auto status = rpc(L"GetUserStatus");
            auto q = provider::parseDaemon(summary, status);
            // Recognized daemon replies stay authoritative even when this account has no quota windows.
            if (status["userStatus"].kind == Json::Object || summary["groups"].kind == Json::Array ||
                summary["response"]["groups"].kind == Json::Array)
                return q;
        }
    }
    return {};
}
bool provider::hasAntigravityDaemon() {
    for (const auto& path : hubs())
        if (liveHub(path).kind == Json::Object) return true;
    return false;
}

namespace {
constexpr std::string_view acpHello =
    R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":1,"clientCapabilities":{}}})";

std::optional<std::string> sessionRequest(const Json&, const std::wstring& cwd) {
    Json request = Json::parse(R"({"jsonrpc":"2.0","id":2,"method":"session/new"})");
    Json params = Json::object();
    params.set("cwd", Json::str(wideToUtf8(cwd)));
    params.set("mcpServers", Json::array());
    request.set("params", std::move(params));
    return request.dump();
}

std::optional<std::string> authRequest(const Json& result, const std::wstring&) {
    const auto& methods = result["authMethods"].items;
    if (std::none_of(methods.begin(), methods.end(),
                     [](const Json& method) { return method["id"].text() == "oauth-personal"; }))
        return std::nullopt;
    return R"({"jsonrpc":"2.0","id":2,"method":"authenticate","params":{"methodId":"oauth-personal"}})";
}

constexpr RpcHandshake tierHandshake{acpHello, sessionRequest};
constexpr RpcHandshake authHandshake{acpHello, authRequest};

struct TierCache {
    SrwLock gate;
    int64_t next{};
    std::string email, tier;
    void invalidate() {
        SrwLockGuard lock(gate);
        next = 0;
        tier.clear();
    }
};
TierCache tierCache;
} // namespace

void provider::invalidateAntigravityTier() {
    tierCache.invalidate();
}

bool provider::authenticateAntigravity(const std::wstring& cli, const std::wstring& home, CancelToken stop) {
    if (!isSafeIsolatedPath(home)) return false;
    createDirectories(home);
    return runHiddenProcess(cli, ProcessMode::Login, home, {}, L"acp --log-file NUL", stop,
                            GetTickCount64() + 600000, &authHandshake)
        .has_value();
}

std::string provider::agyCommand(bool tier, CancelToken stop) {
    const auto cli = findProviderCli(ProviderKind::Antigravity);
    if (!tier)
        return runHiddenProcess(cli, ProcessMode::Usage, temporaryDirectory(), {},
                                L"-p /usage --output-format json --log-file NUL", stop)
            .value_or("");
    auto dir = joinPath(temporaryDirectory(), L"QuotaGadget-" + randomPathId());
    if (!CreateDirectoryW(dir.c_str(), nullptr)) return {};
    struct Cleanup {
        const std::wstring& dir;
        ~Cleanup() { removeTemporaryTree(dir); }
    } cleanup{dir};
    Environment env{{L"USERPROFILE", dir}, {L"ANTIGRAVITY_GEMINI_DIR", L""}, {L"ANTIGRAVITY_APP_DATA_DIR", L""}};
    return runHiddenProcess(cli, ProcessMode::Usage, dir, std::move(env),
                            L"acp --log-file NUL --include-default-customizations=false --disable-telemetry", stop,
                            GetTickCount64() + 15000, &tierHandshake)
        .value_or("");
}
AccountQuota provider::fetchAntigravity(bool manual, CancelToken stop, std::string (*cliEmail)(),
                                        int64_t (*epoch)()) {
    if (auto q = daemonQuota(stop)) return std::move(*q);
    if (stop.stop_requested()) return failed("Refresh cancelled");
    if (provider::findProviderCli(ProviderKind::Antigravity).empty())
        return failed("Open Antigravity or install agy");
    const auto email = cliEmail();
    const auto usage = provider::agyCommand(false, stop);
    if (usage.empty()) {
        auto q = failed("Check agy login or connection");
        q.email = email;
        return q;
    }
    auto q = provider::parseUsage(ProviderKind::Antigravity, Json::parse(usage));
    q.email = email;
    if (!q.error.empty()) return q;
    auto& [gate, nextTier, cachedEmail, cachedTier] = tierCache;
    SrwLockGuard lock(gate);
    if (email != cachedEmail) {
        cachedEmail = email;
        cachedTier.clear();
        nextTier = 0;
    }
    if (manual || epoch() >= nextTier) {
        nextTier = 0;
        try {
            auto reply = provider::agyCommand(true, stop);
            if (!reply.empty()) {
                auto session = Json::parse(reply);
                if (session.kind == Json::Object) {
                    cachedTier = provider::displayTier(session);
                    nextTier = epoch() + 21600;
                }
            }
        } catch (const std::exception&) {
        }
    }
    q.tier = cachedTier;
    return q;
}

} // namespace qg
