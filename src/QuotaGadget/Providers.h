#pragma once
#include "Storage.h"
#include <stop_token>

Quota fetchQuota(const Account&, const fs::path& home, bool manual, std::stop_token);
bool canImport(const Account&);
std::string localEmail(const Account&, const fs::path& home);
bool login(const Account&, const fs::path& home, std::stop_token);

// Shared response decoders for recorded synthetic fixtures and the live transports.
namespace provider {
struct Reply { unsigned long status{}; Json data; };
using OAuthRequest = Reply (*)(const wchar_t* host, const std::wstring& path, const std::wstring& headers,
                              const std::string& body, std::stop_token);
Quota fetchOAuth(const Account&, const fs::path& home, std::stop_token, OAuthRequest);
Quota fetchAntigravity(bool manual, std::stop_token, std::string (*cliEmail)(), int64_t (*epoch)() = nowSeconds);
Quota parseUsage(Provider, const Json&);
Quota parseDaemon(const Json& summary, const Json& status);
void readIdentity(Provider, const Json& auth, const Json& metadata, Quota&);
std::string displayTier(const Json& acpSession);
Quota historySample(const Json&, int64_t now);
fs::path findCli(Provider);
std::string agyCommand(bool tier, std::stop_token);
}
