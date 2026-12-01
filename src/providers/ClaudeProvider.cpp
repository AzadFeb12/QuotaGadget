#include "ProviderCommon.h"
#include "platform/Process.h"
#ifdef __APPLE__
#include "mac/ProvidersMac.h"
#endif
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace qg {

void provider::parseClaudeUsage(AccountQuota& q, const Json& j) {
    for (const auto& [key, name] : {std::pair{"five_hour", "5h"}, {"seven_day", "Week"}})
        addPercent(q, name, j[key]["utilization"], parseIsoTimestamp(j[key]["resets_at"].stringView()));
}

void provider::readClaudeIdentity(const Json& auth, const Json& metadata, AccountQuota& q) {
    const auto& oauth = auth["claudeAiOauth"];
    q.email = address(metadata["oauthAccount"]["emailAddress"]);
    auto plan = oauth["subscriptionType"].stringView(), tier = oauth["rateLimitTier"].stringView();
    if (plan == "max")
        q.tier = tier == "default_claude_max_5x" ? "Max 5×" : tier == "default_claude_max_20x" ? "Max 20×" : "Max";
    else
        q.tier = normalizePlan(plan);
}

AccountQuota provider::historySample(const Json& history, int64_t now) {
    const auto v = integer(history["version"], 2);
    const Json* sample = nullptr;
    double newest = -1;
    if (v == 1 || v == 2)
        for (auto& s : history["samples"].items()) {
            auto t = s["t"].number(-1);
            if (t > newest) {
                newest = t;
                sample = &s;
            }
        }
    if (!sample || newest / 1000 > static_cast<double>(now + 60) || (*sample)["org"].stringView().empty())
        return failed("Quota unavailable");
    AccountQuota q;
    addPercent(q, "5h", (*sample)["u"]["fh"], 0);
    addPercent(q, "Week", (*sample)["u"]["sd"], 0);
    if (q.windows.empty()) return failed("Quota unavailable");
    q.fetchedEpoch = static_cast<int64_t>(newest / 1000);
    if (now - q.fetchedEpoch > 7200) {
        q.windows.clear();
        q.error = "Open Claude Desktop to refresh";
    }
    return q;
}
namespace {
using namespace provider;
std::vector<std::wstring> histories() {
    std::vector<std::wstring> paths;
    auto add = [&](const std::wstring& root) {
        if (root.empty()) return;
        auto path = joinPath(root, L"plan-usage-history.json");
        if (fileExists(path) && isSafeIsolatedPath(path)) paths.push_back(path);
    };
#ifdef __APPLE__
    add(under(L"HOME", L"Library/Application Support/Claude"));
#else
    add(under(L"APPDATA", L"Claude"));
    const auto packages = under(L"LOCALAPPDATA", L"Packages");
    if (!packages.empty()) {
        visitDirectory(packages, [&](const DirectoryEntry& entry) {
            if (entry.directory && entry.name.starts_with(L"Claude_"))
                add(joinPath(joinPath(packages, entry.name), L"LocalCache/Roaming/Claude"));
        });
    }
#endif
    return paths;
}
} // namespace

AccountQuota provider::claudeDesktopHistory(CancelToken stop) {
    auto files = histories();
    AccountQuota best = failed(files.empty() ? "Sign in to load quota" : "Quota unavailable");
    for (const auto& f : files) {
        if (stop.stop_requested()) break;
        try {
            if (fileSize(f) > 4 * 1024 * 1024) continue;
            auto q = provider::historySample(parseFileBytes(readFileBytes(f)), nowEpochSeconds());
            if (q.fetchedEpoch > best.fetchedEpoch) best = std::move(q);
        } catch (const std::exception&) {
        }
    }
    return best;
}
bool provider::hasClaudeHistory() {
    return !histories().empty();
}

provider::Reply provider::claudeUsageRequest(const Json& auth, CancelToken stop, OAuthRequest send) {
    auto token = auth["claudeAiOauth"]["accessToken"].stringView();
    if (!visibleAscii(token)) return {};
    return send(L"api.anthropic.com", L"/api/oauth/usage",
                joinText({L"Authorization: Bearer ", utf8ToWide(token), L"\r\nanthropic-beta: oauth-2025-04-20"}),
                "", stop);
}
std::wstring provider::findDesktopClaude() {
#ifdef __APPLE__
    const auto root = under(L"HOME", L"Library/Application Support/Claude/claude-code");
#else
    const auto root = under(L"APPDATA", L"Claude/claude-code");
#endif
    if (root.empty() || !isSafeIsolatedPath(root)) return {};
    std::wstring latestPath;
    uint64_t latest = 0;
    const auto search = [&](const auto& self, const std::wstring& dir, int depth) -> void {
        visitDirectory(dir, [&](const DirectoryEntry& entry) {
            if (entry.reparsePoint) return;
            const auto path = joinPath(dir, entry.name);
#ifdef __APPLE__
            if (entry.directory) self(self, path, depth + 1);
            if (!entry.directory && entry.name == L"claude" && entry.modified >= latest && mac::isExecutable(path)) {
#else
            if (entry.directory && depth < 4) self(self, path, depth + 1);
            if (!entry.directory && equalPath(entry.name, L"claude.exe") && entry.modified >= latest) {
#endif
                latest = entry.modified;
                latestPath = path;
            }
        });
    };
    search(search, root, 0);
    return latestPath;
}

bool provider::signInClaude(const std::wstring& cli, const std::wstring& profile, CancelToken stop) {
    if (!isSafeIsolatedPath(joinPath(profile, L".claude.json"))) return false;
#ifdef __APPLE__
    return runHiddenProcess(cli, ProcessMode::Login, profile,
                            {{L"CLAUDE_CONFIG_DIR", profile}, {L"CLAUDE_SECURESTORAGE_CONFIG_DIR", profile}},
#else
    return runHiddenProcess(cli, ProcessMode::Login, profile, {{L"CLAUDE_CONFIG_DIR", profile}},
#endif
                            L"auth login --claudeai", stop)
        .has_value();
}
} // namespace qg
