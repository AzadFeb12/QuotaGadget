#include "WorkerTask.h"
#include "providers/CliUpdater.h"
#include "providers/ProviderCommon.h"
#include <algorithm>

namespace qg {
namespace {

void executeTask(FetchResult& task, CancelToken stop) {
    task.quota = fetchQuota(task.account, task.home, task.manual, stop);
}

void executeTask(AddAccountResult& task, CancelToken stop) {
    const auto duplicate = [&](const AccountSpec& account) {
        if (account.provider == ProviderKind::Antigravity || task.existing.empty()) return false;
        const auto email = localEmail(account, task.home);
        return !email.empty() && std::any_of(task.existing.begin(), task.existing.end(), [&](const auto& entry) {
            const auto current = localEmail(entry.first, task.home);
            return sameAccountEmail(current.empty() ? entry.second : current, email);
        });
    };
    if (task.tryDefault && canImport(task.account, stop) && !duplicate(task.account)) {
        task.success = !stop.stop_requested();
        return;
    }
    if (stop.stop_requested()) return;
    if (task.account.provider != ProviderKind::Antigravity)
        task.account.profileDir = joinPath(joinPath(task.home, L"profiles"), randomPathId());
    task.success = login(task.account, task.home, stop);
    if (task.success && duplicate(task.account)) {
        task.success = false;
        task.error = "This account is already shown.";
    }
}

void executeTask(DiscoverResult& task, CancelToken stop) {
    for (const auto provider : cliUpdate::providers) {
        if (stop.stop_requested()) break;
        AccountSpec account{provider, defaultProfileDir(provider)};
        if (canImport(account, stop)) task.found.push_back(std::move(account));
    }
}

void executeTask(CliUpdateTaskResult& task, CancelToken stop) {
    task.summary = cliUpdate::summarizeCliUpdates(cliUpdate::run(task.targets, stop));
    task.success = !stop.stop_requested();
}

} // namespace

void executeWorkerTask(WorkerResult& result, CancelToken stop) {
    std::visit([&](auto& task) { executeTask(task, stop); }, result);
}

} // namespace qg
