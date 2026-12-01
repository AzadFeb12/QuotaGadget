#pragma once
#include "core/Scheduler.h"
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

class CancelToken;
void executeWorkerTask(WorkerResult&, CancelToken);
bool mergeRefresh(WorkerResult&, const AccountSpec&, bool manual);

} // namespace qg
