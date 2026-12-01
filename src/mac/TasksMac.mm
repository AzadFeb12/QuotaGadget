#import "MacApp.h"
#include "providers/ProviderCommon.h"
#include <algorithm>

using namespace qg;

namespace {
auto findRow(AppConfig& config, const AccountSpec& account) {
    return std::find_if(config.rows.begin(), config.rows.end(),
                        [&](const AccountRow& row) { return row.account == account; });
}
}

@implementation MacApp (Tasks)
- (BOOL)save {
    try {
        saveConfigFile(options.config, config);
        return YES;
    } catch (...) {
        state.status = L"Could not save settings. Check folder permissions.";
        return NO;
    }
}
- (void)saveCache {
    try {
        saveCacheFile(cache, config);
    } catch (...) {
        state.status = L"Could not save the latest quotas.";
    }
}
- (void)fetch:(const AccountSpec&)account manual:(BOOL)manual {
    for (const auto& job : jobs) {
        const auto* pending = std::get_if<FetchResult>(&job->result);
        if (pending && pending->account == account) {
            if (manual && !pending->manual) job->repeat = true;
            return;
        }
    }
    [self startJob:FetchResult{account, home, static_cast<bool>(manual), false, {}}];
}
- (void)refresh:(BOOL)manual {
    if (options.isolated || closing) return;
    for (const auto& row : config.rows) [self fetch:row.account manual:manual];
}
- (void)insert:(const AccountSpec&)a {
    if (findRow(config, a) != config.rows.end()) return;
    state.reorder = {};
    config.rows.push_back({a, {}});
    if ([self save]) [self fetch:a manual:NO];
    else config.rows.pop_back();
}
- (void)add:(ProviderKind)p {
    if (state.signingIn) return;
    if (options.isolated) {
        state.status = L"Sign-in is unavailable in isolated mode.";
        return;
    }
    AccountSpec local{p, defaultProfileDir(p)};
    AddAccountResult task{local, home, findRow(config, local) == config.rows.end(), {}, false, false, {}};
    for (const auto& row : config.rows)
        if (row.account.provider == p) task.existing.emplace_back(row.account, row.quota.email);
    state.signingIn = true;
    state.status = L"Waiting for sign-in…";
    popover.behavior = NSPopoverBehaviorApplicationDefined;
    [self startJob:std::move(task)];
}
- (void)updateClis:(BOOL)manual {
    if (options.isolated || state.updatingClis || (!manual && !config.autoUpdateClis)) return;
    const auto now = nowEpochSeconds();
    const auto targets = manual ? cliUpdate::all : schedule->targets(now);
    if (targets == cliUpdate::Targets{}) return;
    state.updatingClis = true;
    state.cliUpdateStatus = L"Checking for CLI updates…";
    [self startJob:CliUpdateTaskResult{targets, manual || now >= schedule->fullDue, false, {}}];
}
- (void)finish:(const std::shared_ptr<MacJob>&)job {
    std::erase(jobs, job);
    if (closing) {
        if (jobs.empty()) [NSApp replyToApplicationShouldTerminate:YES];
        return;
    }
    if (auto* fetch = std::get_if<FetchResult>(&job->result)) {
        auto row = findRow(config, fetch->account);
        if (row != config.rows.end()) {
            auto& fresh = fetch->quota;
            if (!fresh.windows.empty() || (!row->quota.email.empty() && !fresh.email.empty() &&
                                           !sameAccountEmail(row->quota.email, fresh.email))) {
                if (!fresh.fetchedEpoch && !fresh.windows.empty()) fresh.fetchedEpoch = nowEpochSeconds();
                row->quota = std::move(fresh);
                [self saveCache];
            } else {
                row->quota.error = fresh.error.empty() ? "Quota unavailable" : fresh.error;
            }
            if (job->repeat) [self fetch:fetch->account manual:YES];
        }
    } else if (auto* add = std::get_if<AddAccountResult>(&job->result)) {
        state.signingIn = false;
        popover.behavior = NSPopoverBehaviorTransient;
        if (job->cancel.token().stop_requested()) state.status = L"Sign-in cancelled.";
        else if (add->success) {
            state.status.clear();
            [self insert:add->account];
        } else state.status = add->error.empty() ? L"Sign-in failed. Check the installed CLI." : utf8ToWide(add->error);
    } else if (auto* found = std::get_if<DiscoverResult>(&job->result)) {
        for (const auto& account : found->found) [self insert:account];
    } else if (auto* update = std::get_if<CliUpdateTaskResult>(&job->result)) {
        state.updatingClis = false;
        state.cliUpdateStatus = update->success ? update->summary.message : L"CLI update check failed";
        auto now = nowEpochSeconds();
        schedule->complete(now, update->fullPass, update->summary);
        config.cliUpdateRetryMask = schedule->retryMask();
        config.cliUpdateRetryUtc = schedule->retryDue;
        if (update->success && !update->summary.allInUse) config.lastCliUpdateUtc = now;
        [self save];
    }
    [self arrange];
}
- (void)startJob:(WorkerResult)work {
    auto job = std::make_shared<MacJob>(std::move(work));
    jobs.push_back(job);
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
        @autoreleasepool {
            try {
                executeWorkerTask(job->result, job->cancel.token());
            } catch (...) {
                // Each task's initial result represents failure.
            }
        }
        dispatch_async(dispatch_get_main_queue(), ^{ [self finish:job]; });
    });
    [self animate];
}
@end
