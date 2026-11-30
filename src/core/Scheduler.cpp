#include "Scheduler.h"
#include <algorithm>
#include <cmath>

#ifdef _WINDOWS_
#error "core must not include Win32 headers"
#endif

namespace qg {

namespace {
using namespace cliUpdate;

bool digit(char c) {
    return c >= '0' && c <= '9';
}
bool numeric(std::string_view id) {
    return !id.empty() && std::all_of(id.begin(), id.end(), digit);
}
bool validNumber(std::string_view id) {
    return numeric(id) && (id.size() == 1 || id.front() != '0');
}
std::string_view take(std::string_view& rest, char separator) {
    const auto end = rest.find(separator);
    const auto head = rest.substr(0, end);
    rest = end == rest.npos ? std::string_view{} : rest.substr(end + 1);
    return head;
}
bool validList(std::string_view ids, bool prerelease) {
    if (ids.empty() || ids.back() == '.') return false;
    while (!ids.empty()) {
        const auto id = take(ids, '.');
        if (id.empty() || !std::all_of(id.begin(), id.end(), [](char c) {
                return digit(c) || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '-';
            }))
            return false;
        if (prerelease && numeric(id) && !validNumber(id)) return false;
    }
    return true;
}
bool validVersion(std::string_view version) {
    const bool hasMetadata = version.find('+') != version.npos;
    const auto coreAndPre = take(version, '+');
    if (hasMetadata && !validList(version, false)) return false;
    auto prerelease = coreAndPre;
    auto core = take(prerelease, '-');
    if (core.size() != coreAndPre.size() && !validList(prerelease, true)) return false;
    return validNumber(take(core, '.')) && validNumber(take(core, '.')) && validNumber(core);
}
int numberOrder(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return a.size() < b.size() ? -1 : 1;
    return a.compare(b);
}
const wchar_t* name(ProviderKind provider) {
    if (provider == ProviderKind::Codex) return L"Codex";
    return provider == ProviderKind::Claude ? L"Claude" : L"agy";
}
} // namespace
namespace cliUpdate {
std::optional<std::string> parseCliVersion(ProviderKind provider, std::string_view output) {
    constexpr std::string_view prefix = "codex-cli ", suffix = " (Claude Code)", space = " \t\r";
    while (!output.empty()) {
        auto line = take(output, '\n');
        const auto start = line.find_first_not_of(space);
        if (start == line.npos) continue;
        line = line.substr(start, line.find_last_not_of(space) - start + 1);
        if (provider == ProviderKind::Codex && line.starts_with(prefix)) line.remove_prefix(prefix.size());
        if (provider == ProviderKind::Claude && line.ends_with(suffix)) line.remove_suffix(suffix.size());
        if (validVersion(line)) return std::string(line);
    }
    return std::nullopt;
}

int compareSemVer(std::string_view a, std::string_view b) {
    a = take(a, '+');
    b = take(b, '+');
    auto aCore = take(a, '-');
    auto bCore = take(b, '-');
    while (!aCore.empty()) {
        if (const int order = numberOrder(take(aCore, '.'), take(bCore, '.'))) return order;
    }
    if (a.empty() || b.empty()) return static_cast<int>(a.empty()) - static_cast<int>(b.empty());
    while (!a.empty() && !b.empty()) {
        const auto left = take(a, '.'), right = take(b, '.');
        const bool leftNumeric = numeric(left), rightNumeric = numeric(right);
        if (leftNumeric != rightNumeric) return leftNumeric ? -1 : 1;
        if (const int order = leftNumeric ? numberOrder(left, right) : left.compare(right)) return order;
    }
    return static_cast<int>(b.empty()) - static_cast<int>(a.empty());
}
CliUpdateSummary summarizeCliUpdates(const Results& results) {
    CliUpdateSummary summary;
    std::wstring skipped, upgrade;
    int updated = 0, current = 0, failed = 0;
    bool desktop = false;
    for (size_t i = 0; i < results.size(); ++i) {
        const auto& result = results[i];
        switch (result.status) {
        case CliUpdateStatus::Upgraded:
            ++updated;
            upgrade =
                joinText({name(providers[i]), L" ", utf8ToWide(result.before), L" → ", utf8ToWide(result.after)});
            break;
        case CliUpdateStatus::UpToDate:
            ++current;
            break;
        case CliUpdateStatus::SkippedInUse:
            summary.busy[i] = true;
            if (!skipped.empty()) skipped += L", ";
            skipped += name(providers[i]);
            break;
        case CliUpdateStatus::DesktopManaged:
            desktop = true;
            break;
        case CliUpdateStatus::Failed:
            ++failed;
            break;
        case CliUpdateStatus::NotFound:
            break;
        }
    }
    auto append = [&](std::wstring part) {
        if (!summary.message.empty()) summary.message += L" · ";
        summary.message += part;
    };
    if (updated)
        append(updated == 1 ? joinText({L"Updated ", upgrade})
                            : joinText({L"Updated ", wideNumber(updated), L" CLIs"}));
    if (!skipped.empty())
        append(joinText({summary.message.empty() ? L"Skipped " : L"skipped ", skipped, L" (in use)"}));
    if (failed) append(joinText({summary.message.empty() ? L"Failed " : L"failed ", wideNumber(failed)}));
    if (current && (!skipped.empty() || failed)) append(joinText({wideNumber(current), L" up to date"}));
    if (summary.message.empty())
        summary.message = current   ? L"CLIs up to date"
                          : desktop ? L"Desktop apps manage these CLIs"
                                    : L"No CLIs found";
    summary.allInUse = !skipped.empty() && !updated && !current && !failed;
    return summary;
}

CliUpdateSchedule::CliUpdateSchedule(int64_t now, int64_t last, int64_t retry, unsigned mask)
    : fullDue(!last || last > now || now - last >= interval ? now + startupDelay : last + interval),
      retryDue(retry > 0 && mask ? std::clamp(retry, now + 1, now + retryInterval) : 0) {
    if (retryDue)
        for (size_t i = 0; i < pending.size(); ++i) pending[i] = (mask & (1u << i)) != 0;
}
int64_t CliUpdateSchedule::due() const {
    return retryDue ? std::min(fullDue, retryDue) : fullDue;
}
Targets CliUpdateSchedule::targets(int64_t now) const {
    if (now >= fullDue) return all;
    return retryDue && now >= retryDue ? pending : Targets{};
}
unsigned CliUpdateSchedule::retryMask() const {
    unsigned mask{};
    for (size_t i = 0; i < pending.size(); ++i)
        if (pending[i]) mask |= 1u << i;
    return mask;
}
void CliUpdateSchedule::complete(int64_t now, bool fullPass, const CliUpdateSummary& summary) {
    if (fullPass) fullDue = now + interval;
    pending = summary.busy;
    retryDue =
        std::any_of(pending.begin(), pending.end(), [](bool busy) { return busy; }) ? now + retryInterval : 0;
}
} // namespace cliUpdate

std::wstring formatCountdown(int64_t end, int64_t now) {
    if (end <= 0) return {};
    if (end <= now) return L"due";
    const auto minutes = (end - now) / 60;
    if (!minutes) return L"<1m";
    std::wstring result;
    if (minutes >= 1440) {
        appendNumber(result, minutes / 1440);
        result += L'd';
        appendNumber(result, minutes / 60 % 24, 2);
        result += L'h';
    } else {
        if (minutes >= 60) {
            appendNumber(result, minutes / 60);
            result += L'h';
        }
        appendNumber(result, minutes % 60, minutes >= 60 ? 2 : 1);
        result += L'm';
    }
    return result;
}

int remainingPercent(const QuotaWindow& w) {
    return std::isfinite(w.usedPercent)
               ? static_cast<int>(std::lround(std::clamp(100.0 - w.usedPercent, 0.0, 100.0)))
               : 0;
}

} // namespace qg
