#include "WorkerQueue.h"
#include "core/Error.h"
#include "providers/CliUpdater.h"
#include "providers/ProviderCommon.h"
#include <algorithm>
#include <stdexcept>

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

#ifdef __APPLE__
void executeWorkerTask(WorkerResult& result, CancelToken stop) {
    std::visit([&](auto& task) { executeTask(task, stop); }, result);
}
#else
struct WorkerQueue::Job {
    HWND window;
    WorkerResult payload;
    CancelSource cancellation;
    KernelHandle thread;

    Job(HWND target, WorkerResult&& work) : window(target), payload(std::move(work)) {}
};

WorkerQueue::WorkerQueue() = default;

WorkerQueue::~WorkerQueue() {
    cancelAll();
    for (const auto& job : jobs) WaitForSingleObject(job->thread.value, INFINITE);
}

void WorkerQueue::start(HWND window, WorkerResult task) {
    jobs.push_back(std::make_unique<Job>(window, std::move(task)));
    auto& job = *jobs.back();
    job.thread.value = CreateThread(nullptr, 0, execute, &job, 0, nullptr);
    if (!job.thread) {
        jobs.pop_back();
        fail("Could not start the worker thread");
    }
}

DWORD WINAPI WorkerQueue::execute(LPVOID data) noexcept {
    auto& job = *static_cast<Job*>(data);
    const auto stop = job.cancellation.token();
    try {
        std::visit([&](auto& task) { executeTask(task, stop); }, job.payload);
    } catch (...) {
        // Default results carry an unsuccessful status for every task.
    }
    PostMessageW(job.window, finishedMessage, 0, reinterpret_cast<LPARAM>(&job));
    return 0;
}

bool WorkerQueue::mergeRefresh(const AccountSpec& account, bool manual) {
    for (const auto& job : jobs) {
        auto* fetch = std::get_if<FetchResult>(&job->payload);
        if (!fetch || !(fetch->account == account)) continue;
        if (manual && !fetch->manual) fetch->repeatManual = true;
        return true;
    }
    return false;
}

bool WorkerQueue::fetching() const {
    return std::any_of(jobs.begin(), jobs.end(),
                       [](const auto& job) { return std::holds_alternative<FetchResult>(job->payload); });
}

void WorkerQueue::cancelSignIn() noexcept {
    for (const auto& job : jobs) {
        if (std::holds_alternative<AddAccountResult>(job->payload)) job->cancellation.requestStop();
    }
}

void WorkerQueue::cancelAll() noexcept {
    for (const auto& job : jobs) job->cancellation.requestStop();
}

std::optional<WorkerResult> WorkerQueue::finish(LPARAM message) {
    const auto job = std::find_if(jobs.begin(), jobs.end(), [&](const auto& candidate) {
        return candidate.get() == reinterpret_cast<Job*>(message);
    });
    if (job == jobs.end()) return std::nullopt;
    auto completed = std::move(*job);
    jobs.erase(job);
    WaitForSingleObject(completed->thread.value, INFINITE);
    if (auto* add = std::get_if<AddAccountResult>(&completed->payload))
        add->cancelled = completed->cancellation.token().stop_requested();
    return std::optional<WorkerResult>(std::in_place, std::move(completed->payload));
}

#endif
} // namespace qg
