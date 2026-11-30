#pragma once
#include "Storage.h"
#include <array>
#include <stop_token>

namespace cliUpdate {
constexpr std::array providers{Provider::Codex, Provider::Claude, Provider::Antigravity};
using Targets = std::array<bool, providers.size()>;
constexpr Targets all{true, true, true};
constexpr int64_t interval = 12 * 60 * 60, retryInterval = 60 * 60, startupDelay = 10;

enum class Status { Upgraded, UpToDate, SkippedInUse, DesktopManaged, NotFound, Failed };
struct Result {
    Status status = Status::NotFound;
    std::string before, after;
};
using Results = std::array<Result, providers.size()>;
struct Summary {
    Targets busy{};
    bool allInUse = false;
    std::wstring message;
};

struct Schedule {
    int64_t fullDue{}, retryDue{};
    Targets pending{};
    Schedule(int64_t now, int64_t last, int64_t retry = 0, unsigned mask = 0);
    int64_t due() const;
    Targets targets(int64_t now) const;
    unsigned retryMask() const;
    void complete(int64_t now, bool fullPass, const Summary&);
};

std::optional<std::string> parseVersion(Provider, std::string_view);
int compareVersions(std::string_view, std::string_view); // Inputs are validated SemVer.
bool matchesProcess(Provider, std::wstring_view);
bool matchesCodexNode(std::wstring_view);
bool isInUse(Provider);
Summary summarize(const Results&);
Results run(const Targets&, std::stop_token, bool (*busy)(Provider) = isInUse);
}
