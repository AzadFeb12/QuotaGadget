#pragma once
#include "Storage.h"
#include <stop_token>

Quota fetchQuota(const Account&, const fs::path& home, bool manual, std::stop_token);
bool canImport(const Account&);
std::string localEmail(const Account&, const fs::path& home);
bool login(const Account&, const fs::path& home, std::stop_token);

// Shared response decoders for recorded synthetic fixtures and the live transports.
namespace provider {
Quota fetchAntigravity(bool manual, std::stop_token, std::string (*cliEmail)());
Quota parseUsage(Provider, const Json&);
Quota parseDaemon(const Json& summary, const Json& status);
void readIdentity(Provider, const Json& auth, const Json& metadata, Quota&);
std::string displayTier(const Json& acpSession);
Quota historySample(const Json&, int64_t now);
fs::path findCli(Provider);
std::string agyCommand(bool tier, std::stop_token);
}
