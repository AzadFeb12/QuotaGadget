#include "ProviderCommon.h"
#include "platform/Process.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <stdexcept>

namespace qg {

namespace {
using namespace provider;
void sortExpiries(std::vector<int64_t>& expiries) {
    if (expiries.size() < 2) return;
    std::qsort(expiries.data(), expiries.size(), sizeof(int64_t), [](const void* a, const void* b) {
        const auto left = *static_cast<const int64_t*>(a), right = *static_cast<const int64_t*>(b);
        return (left > right) - (left < right);
    });
}

Json claims(std::string_view jwt) {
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
        if (bits >= 8) {
            bits -= 8;
            payload += static_cast<char>((acc >> bits) & 255);
        }
    }
    try {
        return Json::parse(payload);
    } catch (const std::exception&) {
        return {};
    }
}

std::string windowName(int64_t seconds, bool primary) {
    if (seconds == 18000) return "5h";
    if (seconds == 604800) return "Week";
    if (seconds == 86400) return "Day";
    if (seconds <= 0) return primary ? "Primary" : "Secondary";
    const auto tenths = (seconds + 180) / 360;
    auto result = std::to_string(tenths / 10);
    if (tenths % 10) {
        result += '.';
        result += static_cast<char>('0' + tenths % 10);
    }
    result += 'h';
    return result;
}
} // namespace
void provider::parseCodexUsage(AccountQuota& q, const Json& j) {
    for (auto key : {"primary_window", "secondary_window"}) {
        const auto& w = j["rate_limit"][key];
        const auto seconds = integer(w["limit_window_seconds"], INT32_MAX);
        const auto name = windowName(seconds, std::string_view(key) == "primary_window");
        addPercent(q, name, w["used_percent"], (std::max)(int64_t{0}, integer(w["reset_at"], 253402300799LL)));
    }
    auto count = integer(j["rate_limit_reset_credits"]["available_count"], INT32_MAX);
    if (count > 0) q.savedResets = static_cast<int>(count);
}

void provider::readCodexIdentity(const Json& auth, AccountQuota& q) {
    const auto c = claims(auth["tokens"]["id_token"].stringView());
    q.email = address(c["email"]);
    q.tier = normalizePlan(c["https://api.openai.com/auth"]["chatgpt_plan_type"].stringView());
}

namespace {
using namespace provider;
std::wstring codexHeaders(const Json& auth) {
    const auto token = auth["tokens"]["access_token"].stringView(),
               account = auth["tokens"]["account_id"].stringView();
    if (!visibleAscii(token) || !visibleAscii(account)) return {};
    return joinText(
        {L"Authorization: Bearer ", utf8ToWide(token), L"\r\nChatGPT-Account-Id: ", utf8ToWide(account)});
}
} // namespace

provider::Reply provider::codexUsageRequest(const Json& auth, CancelToken stop, OAuthRequest send, bool details) {
    const auto headers = codexHeaders(auth);
    if (headers.empty()) return {};
    return send(L"chatgpt.com",
                details ? L"/backend-api/wham/rate-limit-reset-credits" : L"/backend-api/wham/usage", headers, "",
                stop);
}

std::optional<AccountQuota> provider::fetchCodexCli(const AccountSpec& account, const std::wstring& home,
                                                    CancelToken stop) {
    if (stop.stop_requested() || !ownedProfilePath(home, account.profileDir)) return {};
    const auto path = joinPath(account.profileDir, L"auth.json");
    if (!isSafeIsolatedPath(path) || !fileExists(path)) return {};
    const auto auth = parseFileBytes(readFileBytes(path));
    const auto expectedAccount = auth["tokens"]["account_id"].stringView();
    if (expectedAccount.empty()) return {};

    constexpr RpcHandshake handshake{
        R"({"id":1,"method":"initialize","params":{"clientInfo":{"name":"quota-gadget","title":null,"version":"1.0"},"capabilities":null}})",
        [](const Json&, const std::wstring&) -> std::optional<std::string> {
            return "{\"method\":\"initialized\"}\n{\"id\":2,\"method\":\"account/rateLimits/read\"}";
        }};
    const auto result =
        runHiddenProcess(findProviderCli(ProviderKind::Codex), ProcessMode::Usage, account.profileDir,
                         {{L"CODEX_HOME", account.profileDir}, {L"OPENAI_API_KEY", L""}, {L"CODEX_API_KEY", L""}},
                         L"app-server --listen stdio://", stop, GetTickCount64() + 20000, &handshake);
    if (!result || stop.stop_requested()) return {};
    const auto json = Json::parse(*result);
    const auto reportedAccount = json["accountId"].stringView();
    if (!reportedAccount.empty() && reportedAccount != expectedAccount) return {};

    const auto& metered = json["rateLimitsByLimitId"]["codex"];
    const auto& limits = metered.kind == Json::Object ? metered : json["rateLimits"];
    AccountQuota quota;
    for (auto key : {"primary", "secondary"}) {
        const auto& window = limits[key];
        const auto minutes = integer(window["windowDurationMins"], INT32_MAX / 60);
        const auto reset = std::max(int64_t{0}, integer(window["resetsAt"], 253402300799LL));
        addPercent(quota, windowName(minutes * 60, std::string_view(key) == "primary"), window["usedPercent"],
                   reset);
    }
    if (quota.windows.empty()) return {};
    orderQuotaWindows(quota);
    readCodexIdentity(auth, quota);
    if (quota.tier.empty()) quota.tier = normalizePlan(limits["planType"].stringView());
    const auto& credits = json["rateLimitResetCredits"];
    if (const auto count = integer(credits["availableCount"], INT32_MAX); count > 0) {
        quota.savedResets = static_cast<int>(count);
        for (const auto& credit : credits["credits"].items()) {
            const auto expiry = integer(credit["expiresAt"], 253402300799LL);
            if (expiry > 0 && credit["status"].stringView() == "available") quota.resetExpiries.push_back(expiry);
        }
        sortExpiries(quota.resetExpiries);
    }
    return quota;
}

void provider::loadCodexResetCredits(AccountQuota& q, const Json& auth, CancelToken stop, OAuthRequest send) {
    if (q.savedResets > 0 && !stop.stop_requested()) {
        const auto detail = codexUsageRequest(auth, stop, send, true).data;
        auto count = integer(detail["available_count"], INT32_MAX);
        if (count >= 0) {
            q.savedResets = count == 0 ? -1 : static_cast<int>(count);
            for (const auto& credit : detail["credits"].items()) {
                auto expiry = parseIsoTimestamp(credit["expires_at"].stringView());
                if (count && expiry && credit["status"].stringView() == "available")
                    q.resetExpiries.push_back(expiry);
            }
            sortExpiries(q.resetExpiries);
        }
    }
}

bool provider::signInCodex(const std::wstring& cli, const std::wstring& profile, CancelToken stop) {
#ifdef __APPLE__
    return runHiddenProcess(cli, ProcessMode::Login, profile, {{L"CODEX_HOME", profile}},
                            L"-c cli_auth_credentials_store=file login", stop)
#else
    return runHiddenProcess(cli, ProcessMode::Login, profile, {{L"CODEX_HOME", profile}}, L"login", stop)
#endif
        .has_value();
}

#ifdef _WIN32
std::optional<std::string> provider::runCodexUpdate(const std::wstring& cli, const std::wstring& dir,
                                                    CancelToken stop, ULONGLONG deadline) {
    if (!equalPath(fileName(cli), L"codex.cmd") ||
        !fileExists(joinPath(dir, L"node_modules/@openai/codex/bin/codex.js")))
        return runHiddenProcess(cli, ProcessMode::Update, dir, {}, L"update", stop, deadline);

    auto npm = findExecutableOnPath(L"npm");
    if (npm.empty()) npm = under(L"APPDATA", L"npm/npm.cmd");
    if (!fileExists(npm)) return std::nullopt;
    return runHiddenProcess(npm, ProcessMode::Update, dir, {{L"npm_config_prefix", dir}},
                            L"install -g @openai/codex@latest", stop, deadline);
}
#endif
} // namespace qg
