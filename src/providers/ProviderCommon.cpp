#include "ProviderCommon.h"
#include "platform/Process.h"
#ifdef __APPLE__
#include "mac/ProvidersMac.h"
#endif
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace qg {

bool sameAccountEmail(const std::string& a, const std::string& b) {
#ifdef __APPLE__
    return !a.empty() && std::equal(a.begin(), a.end(), b.begin(), b.end(),
                                    [](char l, char r) { return mac::lowerAscii(l) == mac::lowerAscii(r); });
#else
    return !a.empty() && !b.empty() &&
           CompareStringOrdinal(utf8ToWide(a).c_str(), -1, utf8ToWide(b).c_str(), -1, TRUE) == CSTR_EQUAL;
#endif
}

AccountQuota provider::failed(const char* reason) {
    AccountQuota q;
    q.error = reason;
    return q;
}
namespace provider {
bool visibleAscii(std::string_view s) {
    return !s.empty() && s.size() <= 65536 &&
           std::all_of(s.begin(), s.end(), [](unsigned char c) { return c >= '!' && c <= '~'; });
}
bool plainText(std::string_view s) {
    return s.size() <= 320 && std::none_of(s.begin(), s.end(), [](unsigned char c) { return c < 32 || c == 127; });
}
std::string address(const Json& j) {
    auto s = j.stringView();
    auto at = s.find('@');
    if (!plainText(s) || at == 0 || at == s.npos || at + 1 == s.size() || s.find('@', at + 1) != s.npos ||
        s.find_first_of(" <>") != s.npos)
        return {};
    return std::string(s);
}
int64_t integer(const Json& j, int64_t max) {
    const double n = j.number(-1);
    return n >= 0 && n <= static_cast<double>(max) && std::floor(n) == n ? static_cast<int64_t>(n) : -1;
}
void addPercent(AccountQuota& q, std::string_view name, const Json& usage, int64_t reset) {
    auto n = usage.number(-1);
    if (n >= 0 && n <= 100) q.windows.emplace_back(name, n, reset);
}
std::string_view normalizePlan(std::string_view plan) {
    for (const auto& [id, name] : {std::pair{"pro", "Pro"},
                                   {"prolite", "Pro Lite"},
                                   {"plus", "Plus"},
                                   {"free", "Free"},
                                   {"team", "Team"},
                                   {"business", "Business"},
                                   {"enterprise", "Enterprise"},
                                   {"ultra", "Ultra"},
                                   {"ultra-lite", "Ultra Lite"}})
        if (plan == id) return name;
    return {};
}
Json parseFileBytes(std::string_view bytes) {
    if (bytes.starts_with("\xef\xbb\xbf")) bytes.remove_prefix(3);
    return Json::parse(bytes);
}
std::wstring under(const wchar_t* key, std::wstring_view relative) {
    const auto root = environment(key);
    return pathRoot(root).empty() ? std::wstring{} : joinPath(root, relative);
}
} // namespace provider

namespace {
constinit SrwLock gates[3];
#ifdef _WIN32
std::wstring installed(const wchar_t* var, const wchar_t* relative) {
    auto path = provider::under(var, relative);
    return fileExists(path) ? path : std::wstring{};
}
std::wstring onPath(std::wstring_view name) {
    auto dirs = environment(L"PATH");
    const std::wstring_view paths(dirs);
    for (size_t pos = 0; pos < dirs.size();) {
        auto end = paths.find(L';', pos);
        auto segment = paths.substr(pos, end == paths.npos ? paths.npos : end - pos);
        if (segment.size() > 1 && segment.front() == L'"' && segment.back() == L'"')
            segment = segment.substr(1, segment.size() - 2);
        const auto& dir = segment;
        if (!pathRoot(dir).empty())
            for (auto ext : {L".exe", L".cmd"}) {
                const auto separator = dir.ends_with(L'\\') || dir.ends_with(L'/') ? L"" : L"\\";
                auto path = joinText({dir, separator, name, ext});
                if (fileExists(path)) return path;
            }
        if (end == dirs.npos) break;
        pos = end + 1;
    }
    return {};
}
#endif
} // namespace

#ifdef _WIN32
std::wstring provider::findExecutableOnPath(const std::wstring& name) {
    return onPath(name);
}
#endif

SrwLock& providerGate(ProviderKind provider) {
    return gates[static_cast<size_t>(provider)];
}

#ifdef _WIN32
std::wstring provider::findProviderCli(ProviderKind p) {
    const wchar_t* name = p == ProviderKind::Codex ? L"codex" : p == ProviderKind::Claude ? L"claude" : L"agy";
    if (auto found = onPath(name); !found.empty()) return found;
    if (p == ProviderKind::Antigravity) return installed(L"LOCALAPPDATA", L"agy/bin/agy.exe");
    if (p == ProviderKind::Codex) {
        auto path = installed(L"LOCALAPPDATA", L"OpenAI/Codex/bin/codex.exe");
        return path.empty() ? installed(L"APPDATA", L"npm/codex.cmd") : path;
    }
    auto path = installed(L"USERPROFILE", L".local/bin/claude.exe");
    if (path.empty()) path = installed(L"LOCALAPPDATA", L"Programs/claude/claude.exe");
    if (!path.empty()) return path;
    return provider::findDesktopClaude();
}
#endif
AccountQuota provider::parseUsage(ProviderKind p, const Json& j) {
    AccountQuota q;
    if (p == ProviderKind::Codex)
        parseCodexUsage(q, j);
    else if (p == ProviderKind::Claude)
        parseClaudeUsage(q, j);
    else
        parseAntigravityUsage(q, j);
    orderQuotaWindows(q);
    if (q.windows.empty()) q.error = "Quota unavailable";
    return q;
}
void provider::readIdentity(ProviderKind p, const Json& auth, const Json& metadata, AccountQuota& q) {
    if (p == ProviderKind::Codex)
        readCodexIdentity(auth, q);
    else if (p == ProviderKind::Claude)
        readClaudeIdentity(auth, metadata, q);
}
namespace {
using provider::integer;
using provider::parseFileBytes;
using provider::Reply;
const wchar_t* credential(ProviderKind p) {
    return p == ProviderKind::Codex ? L"auth.json" : L".credentials.json";
}
Reply usageRequest(ProviderKind p, const Json& auth, CancelToken stop, provider::OAuthRequest send) {
    return p == ProviderKind::Codex ? provider::codexUsageRequest(auth, stop, send, false)
                                    : provider::claudeUsageRequest(auth, stop, send);
}

bool exchange(ProviderKind p, Json& auth, CancelToken stop, provider::OAuthRequest send) {
    const bool codex = p == ProviderKind::Codex;
    const auto section = codex ? "tokens" : "claudeAiOauth";
    Json tokens = auth[section];
    const auto key = codex ? "refresh_token" : "refreshToken";
    if (tokens[key].stringView().empty()) return false;
    Json form = Json::object();
    form.setString("grant_type", "refresh_token");
    form.setString("client_id", codex ? "app_EMoamEEZ73f0CkXaXp7hrann" : "9d1c250a-e61b-44d9-88ed-5944d1962f5e");
    form.set("refresh_token", tokens[key]);
    auto res =
        send(codex ? L"auth.openai.com" : L"platform.claude.com", codex ? L"/oauth/token" : L"/v1/oauth/token",
             L"Content-Type: application/json", form.dump(), stop);
    const auto& result = res.data;
    if (!provider::visibleAscii(result["access_token"].stringView())) return false;
    tokens.set(codex ? "access_token" : "accessToken", result["access_token"]);
    if (!result["refresh_token"].stringView().empty()) tokens.set(key, result["refresh_token"]);
    if (codex) {
        if (result["id_token"].kind == Json::String) tokens.set("id_token", result["id_token"]);
        auth.setString("last_refresh", formatIsoTimestamp(nowEpochSeconds()));
    } else {
        auto seconds = integer(result["expires_in"], INT32_MAX);
        if (seconds >= 0) tokens.setNumber("expiresAt", static_cast<double>((nowEpochSeconds() + seconds) * 1000));
    }
    auth.set(section, std::move(tokens));
    return true;
}
void identity(const AccountSpec& a, bool owned, const Json& auth, AccountQuota& q) {
    Json metadata;
    if (a.provider == ProviderKind::Claude) {
        const auto meta = joinPath(owned ? a.profileDir : parentPath(a.profileDir), L".claude.json");
        try {
            if (!owned || isSafeIsolatedPath(meta)) metadata = parseFileBytes(readFileBytes(meta));
        } catch (const std::exception&) {
        }
    }
    provider::readIdentity(a.provider, auth, metadata, q);
}
} // namespace
AccountQuota provider::fetchOAuth(const AccountSpec& a, const std::wstring& home, CancelToken stop,
#ifdef __APPLE__
                                  OAuthRequest send, ClaudeKeychainReader keychain) {
#else
                                  OAuthRequest send) {
#endif
    const bool owned = ownedProfilePath(home, a.profileDir);
    if (!owned && !isDefaultProfile(a)) return failed("Invalid profile");
    const auto path = joinPath(a.profileDir, credential(a.provider));
    if (owned && !isSafeIsolatedPath(path)) return failed("Invalid profile");
#ifdef __APPLE__
    const bool fromFile = fileExists(path);
    std::string original;
    Json auth;
    if (fromFile) {
        original = readFileBytes(path);
        auth = parseFileBytes(original);
    } else {
        if (a.provider != ProviderKind::Claude) return failed("Sign in to load quota");
        auth = keychain(owned ? a.profileDir : std::wstring{});
        if (auth.kind != Json::Object) return owned ? failed("Sign in to load quota") : claudeDesktopHistory(stop);
    }
#else
    if (!fileExists(path)) {
        if (!owned && a.provider == ProviderKind::Claude) return claudeDesktopHistory(stop);
        return failed("Sign in to load quota");
    }
    const auto original = readFileBytes(path);
    Json auth = parseFileBytes(original);
#endif
    auto response = usageRequest(a.provider, auth, stop, send);
#ifdef __APPLE__
    // Leave Keychain-backed token rotation to the signing CLI.
    if (!fromFile && response.status == 401) return failed("Login expired — re-login");
#endif
    if (response.status == 401 && owned && !stop.stop_requested()) {
        if (!exchange(a.provider, auth, stop, send)) return failed("Login expired — re-login");
        if (!ownedProfilePath(home, a.profileDir) || !isSafeIsolatedPath(path)) return failed("Invalid profile");
        const auto current = readFileBytes(path);
        if (current == original)
            writeFileAtomic(path, auth.dump());
        else
            auth = parseFileBytes(current);
        response = usageRequest(a.provider, auth, stop, send);
    }
    if (response.status == 401) return failed("Login expired — re-login");
    if (response.status == 429) return failed("Rate limited — try again later");
    if (response.data.kind != Json::Object) return failed("Check login or connection");
    auto q = provider::parseUsage(a.provider, response.data);
    if (a.provider == ProviderKind::Codex) loadCodexResetCredits(q, auth, stop, send);
    identity(a, owned, auth, q);
    return q;
}
std::string localEmail(const AccountSpec& a, const std::wstring& home) {
    if (a.provider == ProviderKind::Antigravity) return {};
    try {
        bool owned = ownedProfilePath(home, a.profileDir);
        if (!owned && !isDefaultProfile(a)) return {};
        auto path = joinPath(a.profileDir, credential(a.provider));
        if (owned && !isSafeIsolatedPath(path)) return {};
        Json auth;
        try {
            auth = parseFileBytes(readFileBytes(path));
        } catch (const std::exception&) {
        }
        AccountQuota q;
        identity(a, owned, auth, q);
        return q.email;
    } catch (const std::exception&) {
        return {};
    }
}
bool provider::hasDefaultLogin(const AccountSpec& a) {
    try {
        if (a.provider == ProviderKind::Antigravity) return hasAntigravityDaemon();
        if (!isDefaultProfile(a)) return false;
#ifdef __APPLE__
        if (a.provider == ProviderKind::Claude && !fileExists(joinPath(a.profileDir, credential(a.provider))))
            return hasClaudeHistory() || mac::hasDefaultClaudeKeychainItem();
#endif
        return fileExists(joinPath(a.profileDir, credential(a.provider))) ||
               (a.provider == ProviderKind::Claude && hasClaudeHistory());
    } catch (const std::exception&) {
        return false;
    }
}
bool login(const AccountSpec& a, const std::wstring& home, CancelToken stop) {
    try {
        SrwLockGuard lock(providerGate(a.provider), stop);
        if (stop.stop_requested() || !lock) return false;
        const auto cli = provider::findProviderCli(a.provider);
        if (cli.empty()) return false;
        if (a.provider == ProviderKind::Antigravity)
            return a.profileDir.empty() && provider::authenticateAntigravity(cli, home, stop);
        if (!ownedProfilePath(home, a.profileDir)) return false;
        createDirectories(a.profileDir);
        if (!ownedProfilePath(home, a.profileDir) ||
            !isSafeIsolatedPath(joinPath(a.profileDir, credential(a.provider))))
            return false;
        return a.provider == ProviderKind::Codex ? provider::signInCodex(cli, a.profileDir, stop)
                                                 : provider::signInClaude(cli, a.profileDir, stop);
    } catch (const std::exception&) {
        return false;
    }
}
bool canImport(const AccountSpec& a, CancelToken stop) {
    try {
        SrwLockGuard lock(providerGate(a.provider), stop);
        if (stop.stop_requested() || !lock) return false;
        if (a.provider != ProviderKind::Antigravity) return provider::hasDefaultLogin(a);
        return provider::hasDefaultLogin(a) ||
               (!provider::findProviderCli(a.provider).empty() && !provider::agyEmail().empty());
    } catch (const std::exception&) {
        return false;
    }
}

AccountQuota fetchQuota(const AccountSpec& a, const std::wstring& home, bool manual, CancelToken stop) {
    using provider::failed;
    if (stop.stop_requested()) return failed("Refresh cancelled");
    AccountQuota q;
    try {
        SrwLockGuard lock(providerGate(a.provider), stop);
        if (stop.stop_requested() || !lock) return failed("Refresh cancelled");
        q = a.provider == ProviderKind::Antigravity ? provider::fetchAntigravity(manual, stop, provider::agyEmail)
                                                    : provider::fetchOAuth(a, home, stop);
        if (a.provider == ProviderKind::Codex && q.windows.empty() &&
            (q.error == "Check login or connection" || q.error == "Quota unavailable")) {
            if (auto fallback = provider::fetchCodexCli(a, home, stop)) q = std::move(*fallback);
        }
        if (stop.stop_requested()) return failed("Refresh cancelled");
        if (!q.fetchedEpoch && q.error.empty()) q.fetchedEpoch = nowEpochSeconds();
    } catch (const std::exception&) {
        q = failed("Check login or quota data");
    }
    if (!q.error.empty() && q.email.empty() && !stop.stop_requested()) q.email = localEmail(a, home);
    return q;
}

} // namespace qg
