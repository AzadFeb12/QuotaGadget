#pragma once

#include "core/Scheduler.h"
#include "platform/Handles.h"
#include <memory>
#include <variant>

namespace qg {

struct FetchResult {
    AccountSpec account;
    std::wstring home;
    bool manual = false;
    bool repeatManual = false;
    AccountQuota quota;
};

struct AddAccountResult {
    AccountSpec account;
    std::wstring home;
    bool tryDefault = false;
    std::vector<std::pair<AccountSpec, std::string>> existing;
    bool success = false;
    bool cancelled = false;
    std::string error;
};

struct DiscoverResult {
    std::vector<AccountSpec> found;
};

struct CliUpdateTaskResult {
    cliUpdate::Targets targets;
    bool fullPass = false;
    bool success = false;
    cliUpdate::CliUpdateSummary summary;
};

using WorkerResult = std::variant<FetchResult, AddAccountResult, DiscoverResult, CliUpdateTaskResult>;

#ifdef __APPLE__
void executeWorkerTask(WorkerResult&, CancelToken);
#else
class WorkerQueue {
public:
    static constexpr UINT finishedMessage = WM_APP + 1;
    WorkerQueue();
    ~WorkerQueue();
    WorkerQueue(const WorkerQueue&) = delete;
    WorkerQueue& operator=(const WorkerQueue&) = delete;

    void start(HWND window, WorkerResult task);
    bool mergeRefresh(const AccountSpec& account, bool manual);
    bool fetching() const;
    bool empty() const noexcept { return jobs.empty(); }
    void cancelSignIn() noexcept;
    void cancelAll() noexcept;
    std::optional<WorkerResult> finish(LPARAM message);

private:
    struct Job;
    static DWORD WINAPI execute(LPVOID data) noexcept;
    std::vector<std::unique_ptr<Job>> jobs;
};

#endif
} // namespace qg
