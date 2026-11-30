#pragma once
#include "Types.h"
#include <array>
#include <optional>

namespace qg {

namespace cliUpdate {
constexpr std::array providers{ProviderKind::Codex, ProviderKind::Claude, ProviderKind::Antigravity};
using Targets = std::array<bool, providers.size()>;
constexpr Targets all{true, true, true};
constexpr int64_t interval = 12 * 60 * 60, retryInterval = 60 * 60, startupDelay = 10;

enum class CliUpdateStatus { Upgraded, UpToDate, SkippedInUse, DesktopManaged, NotFound, Failed };
struct CliUpdateResult {
    CliUpdateStatus status = CliUpdateStatus::NotFound;
    std::string before, after;
};
using Results = std::array<CliUpdateResult, providers.size()>;
struct CliUpdateSummary {
    Targets busy{};
    bool allInUse = false;
    std::wstring message;
};

struct CliUpdateSchedule {
    int64_t fullDue{}, retryDue{};
    Targets pending{};
    CliUpdateSchedule(int64_t now, int64_t last, int64_t retry = 0, unsigned mask = 0);
    int64_t due() const;
    Targets targets(int64_t now) const;
    unsigned retryMask() const;
    void complete(int64_t now, bool fullPass, const CliUpdateSummary&);
};

std::optional<std::string> parseCliVersion(ProviderKind, std::string_view);
int compareSemVer(std::string_view, std::string_view); // Inputs are validated SemVer.
CliUpdateSummary summarizeCliUpdates(const Results&);
} // namespace cliUpdate

int remainingPercent(const QuotaWindow& window);
std::wstring formatCountdown(int64_t end, int64_t now);

} // namespace qg
