#pragma once

#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

namespace qg {

enum class ProviderKind { Codex, Claude, Antigravity };

struct AccountSpec {
    ProviderKind provider{};
    std::wstring profileDir;
    AccountSpec();
    AccountSpec(ProviderKind provider, std::wstring_view profile);
    AccountSpec(const AccountSpec&);
    AccountSpec(AccountSpec&&) noexcept;
    AccountSpec& operator=(const AccountSpec&);
    AccountSpec& operator=(AccountSpec&&) noexcept;
    ~AccountSpec();
    bool operator==(const AccountSpec&) const;
};

struct QuotaWindow {
    std::string name;
    double usedPercent{};
    int64_t resetEpoch{};
    QuotaWindow(std::string_view name, double usedPercent, int64_t resetEpoch);
    QuotaWindow(const QuotaWindow&);
    QuotaWindow(QuotaWindow&&) noexcept;
    QuotaWindow& operator=(const QuotaWindow&);
    QuotaWindow& operator=(QuotaWindow&&) noexcept;
    ~QuotaWindow();
};

struct AccountQuota {
    std::vector<QuotaWindow> windows;
    std::string tier;
    std::string email;
    std::string error;
    int savedResets = -1;
    std::vector<int64_t> resetExpiries;
    int64_t fetchedEpoch{};
    AccountQuota();
    AccountQuota(const AccountQuota&);
    AccountQuota(AccountQuota&&) noexcept;
    AccountQuota& operator=(const AccountQuota&);
    AccountQuota& operator=(AccountQuota&&) noexcept;
    ~AccountQuota();
};

struct AccountRow {
    AccountSpec account;
    AccountQuota quota;
};

bool sameAccountEmail(const std::string&, const std::string&);

enum class QuotaPeriod { FiveHour, Weekly, Other };
QuotaPeriod quotaPeriod(std::string_view name);
std::string_view quotaPool(std::string_view name);
unsigned quotaWindowOrder(std::string_view name);
void orderQuotaWindows(AccountQuota&);

template <class Visit> void forEachQuotaWindow(const AccountQuota& quota, Visit visit) {
    for (unsigned order = 0; order < 9; ++order)
        for (const auto& window : quota.windows)
            if (quotaWindowOrder(window.name) == order) visit(window);
}

std::wstring utf8ToWide(std::string_view text);
std::string wideToUtf8(std::wstring_view text);
std::wstring joinText(std::initializer_list<std::wstring_view> parts);
void appendNumber(std::wstring& text, uint64_t value, unsigned minDigits = 1);
std::wstring wideNumber(uint64_t value);
std::wstring joinPath(std::wstring_view parent, std::wstring_view child);
std::wstring parentPath(std::wstring_view path);
std::wstring_view fileName(std::wstring_view path);
std::wstring_view fileExtension(std::wstring_view path);
std::wstring_view pathRoot(std::wstring_view path);
std::string_view providerName(ProviderKind);
std::string_view shortAccountLabel(const std::vector<AccountRow>&, size_t index);

} // namespace qg
