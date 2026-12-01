#pragma once
#include "platform/FileSystem.h"
#include "platform/Http.h"

namespace qg {

AccountQuota fetchQuota(const AccountSpec&, const std::wstring& home, bool manual, CancelToken);
bool canImport(const AccountSpec&, CancelToken = {});
std::string localEmail(const AccountSpec&, const std::wstring& home);
bool login(const AccountSpec&, const std::wstring& home, CancelToken);

// Shared response decoders for recorded synthetic fixtures and the live transports.
namespace provider {
bool visibleAscii(std::string_view);
bool plainText(std::string_view);
std::string address(const Json&);
int64_t integer(const Json&, int64_t max);
void addPercent(AccountQuota&, std::string_view, const Json&, int64_t reset);
std::string_view normalizePlan(std::string_view);
Json parseFileBytes(std::string_view);
Json readJsonFile(const std::wstring& path);
std::wstring under(const wchar_t*, std::wstring_view);
struct RelativeToEnvironment {
    const wchar_t* variable;
    const wchar_t* path;
};
std::wstring findExecutableOnPath(const std::wstring&);
void parseCodexUsage(AccountQuota&, const Json&);
void parseClaudeUsage(AccountQuota&, const Json&);
void parseAntigravityUsage(AccountQuota&, const Json&);
void readCodexIdentity(const Json&, AccountQuota&);
void readClaudeIdentity(const Json&, const Json&, AccountQuota&);
std::wstring findDesktopClaude();
bool desktopManaged(const std::wstring& cli);
bool hasClaudeHistory();
AccountQuota claudeDesktopHistory(CancelToken);
bool hasAntigravityDaemon();
bool authenticateAntigravity(const std::wstring& cli, const std::wstring& home, CancelToken);
bool signInCodex(const std::wstring& cli, const std::wstring& profile, CancelToken);
bool signInClaude(const std::wstring& cli, const std::wstring& profile, CancelToken);
std::optional<std::string> runCodexUpdate(const std::wstring& cli, const std::wstring& dir, CancelToken,
                                          uint64_t deadline);
using Reply = HttpReply;
using OAuthRequest = Reply (*)(const wchar_t* host, const std::wstring& path, const std::wstring& headers,
                               const std::string& body, CancelToken);
Reply codexUsageRequest(const Json&, CancelToken, OAuthRequest, bool details);
std::optional<AccountQuota> fetchCodexCli(const AccountSpec&, const std::wstring& home, CancelToken);
void loadCodexResetCredits(AccountQuota&, const Json&, CancelToken, OAuthRequest);
Reply claudeUsageRequest(const Json&, CancelToken, OAuthRequest);
using ClaudeKeychainReader = Json (*)(const std::wstring& isolatedProfile);
#ifdef __APPLE__
inline char lowerAscii(char c) noexcept {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c;
}
bool hasDefaultClaudeKeychainItem();
Json claudeKeychainCredentials(const std::wstring& isolatedProfile);
inline constexpr ClaudeKeychainReader defaultClaudeKeychain = claudeKeychainCredentials;
#else
inline constexpr ClaudeKeychainReader defaultClaudeKeychain = nullptr;
#endif
AccountQuota fetchOAuth(const AccountSpec&, const std::wstring& home, CancelToken, OAuthRequest = httpsRequest,
                        ClaudeKeychainReader = defaultClaudeKeychain);
std::optional<AccountQuota> daemonQuota(CancelToken);
AccountQuota failed(const char* reason);
bool hasDefaultLogin(const AccountSpec&);
std::string agyEmail();
AccountQuota fetchAntigravity(bool manual, CancelToken, std::string (*cliEmail)(),
                              int64_t (*epoch)() = nowEpochSeconds);
AccountQuota parseUsage(ProviderKind, const Json&);
AccountQuota parseDaemon(const Json& summary, const Json& status);
void readIdentity(ProviderKind, const Json& auth, const Json& metadata, AccountQuota&);
std::string displayTier(const Json& acpSession);
AccountQuota historySample(const Json&, int64_t now);
std::wstring findProviderCli(ProviderKind);
std::string agyCommand(bool tier, CancelToken);
void invalidateAntigravityTier();
} // namespace provider

SrwLock& providerGate(ProviderKind provider);

} // namespace qg
