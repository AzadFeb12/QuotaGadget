#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace qg {

enum class ProviderKind { Codex, Claude, Antigravity };

struct AccountSpec {
    ProviderKind provider{};
    std::wstring profileDir;
    bool operator==(const AccountSpec&) const;
};

struct QuotaWindow {
    std::string name;
    double usedPercent{};
    int64_t resetEpoch{};
};

struct AccountQuota {
    std::vector<QuotaWindow> windows;
    std::string tier;
    std::string email;
    std::string error;
    int savedResets = -1;
    std::vector<int64_t> resetExpiries;
    int64_t fetchedEpoch{};
};

struct AccountRow {
    AccountSpec account;
    AccountQuota quota;
};

std::wstring utf8ToWide(std::string_view text);
std::string wideToUtf8(std::wstring_view text);
std::wstring joinPath(std::wstring_view parent, std::wstring_view child);
std::wstring parentPath(std::wstring_view path);
std::wstring fileName(std::wstring_view path);
std::wstring fileExtension(std::wstring_view path);
std::wstring_view pathRoot(std::wstring_view path);
std::string providerName(ProviderKind);
std::string shortAccountLabel(const std::vector<AccountRow>&, size_t index);

} // namespace qg
