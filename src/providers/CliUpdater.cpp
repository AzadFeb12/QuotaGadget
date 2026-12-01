#include "ProviderCommon.h"
#include "platform/Process.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include "CliUpdater.h"

namespace qg {

#ifdef _WIN32
bool provider::desktopManaged(const std::wstring& cli) {
    const auto path = normalizeFullPath(cli);
    constexpr RelativeToEnvironment roots[]{{L"LOCALAPPDATA", L"OpenAI/Codex"}, {L"APPDATA", L"Claude"}};
    for (const auto& location : roots) {
        const auto root = under(location.variable, location.path);
        if (root.empty()) continue;
        const auto prefix = normalizeFullPath(root) + L'\\';
        if (path.size() > prefix.size() && equalPath(std::wstring_view(path).substr(0, prefix.size()), prefix))
            return true;
    }
    return false;
}
#endif
namespace {
cliUpdate::CliUpdateResult updateCli(ProviderKind provider, CancelToken stop, bool (*busy)(ProviderKind)) {
    using cliUpdate::CliUpdateStatus;
    const auto cli = provider::findProviderCli(provider);
    if (cli.empty()) return {CliUpdateStatus::NotFound, {}, {}};
    if (provider::desktopManaged(cli)) return {CliUpdateStatus::DesktopManaged, {}, {}};
    SrwLockGuard lock(providerGate(provider), true);
    if (!lock || busy(provider)) return {CliUpdateStatus::SkippedInUse, {}, {}};
    const auto deadline = steadyMillis() + 120000;
    const auto dir = parentPath(cli);
    auto readVersion = [&] {
        const auto output = runHiddenProcess(cli, ProcessMode::Version, dir, {}, L"--version", stop, deadline);
        return output ? cliUpdate::parseCliVersion(provider, *output) : std::nullopt;
    };
    auto before = readVersion();
    if (!before) return {CliUpdateStatus::Failed, {}, {}};
    if (busy(provider)) return {CliUpdateStatus::SkippedInUse, std::move(*before), {}};
    // A failed or cancelled agy update can still have replaced the binary.
    if (provider == ProviderKind::Antigravity) provider::invalidateAntigravityTier();
    const auto output = provider == ProviderKind::Codex
                            ? provider::runCodexUpdate(cli, dir, stop, deadline)
                            : runHiddenProcess(cli, ProcessMode::Update, dir, {}, L"update", stop, deadline);
    if (!output) return {CliUpdateStatus::Failed, std::move(*before), {}};
    auto after = readVersion();
    if (!after) return {CliUpdateStatus::Failed, std::move(*before), {}};
    const auto order = cliUpdate::compareSemVer(*after, *before);
    return {order > 0    ? CliUpdateStatus::Upgraded
            : order == 0 ? CliUpdateStatus::UpToDate
                         : CliUpdateStatus::Failed,
            std::move(*before), std::move(*after)};
}
} // namespace

cliUpdate::Results cliUpdate::run(const Targets& targets, CancelToken stop, bool (*busy)(ProviderKind)) {
    Results results;
    for (size_t i = 0; i < targets.size() && !stop.stop_requested(); ++i) {
        if (!targets[i]) continue;
        try {
            results[i] = updateCli(providers[i], stop, busy);
        } catch (const std::exception&) {
            results[i].status = CliUpdateStatus::Failed;
        }
    }
    return results;
}

} // namespace qg
