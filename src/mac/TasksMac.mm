#import "MacApp.h"

using namespace qg;

@implementation MacApp (Tasks)
- (void)fetch:(const AccountSpec&)account manual:(BOOL)manual {
    if (model->options.isolated || closing) return;
    for (const auto& job : jobs)
        if (mergeRefresh(job->result, account, manual)) return;
    [self startJob:FetchResult{account, model->home, static_cast<bool>(manual), false, {}}];
}
- (void)refresh:(BOOL)manual {
    for (const auto& row : model->config.rows) [self fetch:row.account manual:manual];
}
- (void)add:(ProviderKind)provider {
    if (auto task = model->prepareAddAccount(provider)) {
        [self startJob:std::move(*task)];
        popover.behavior = NSPopoverBehaviorApplicationDefined;
    }
}
- (void)updateClis:(BOOL)manual {
    if (auto task = model->prepareCliUpdate(manual, nowEpochSeconds()))
        [self startJob:std::move(*task)];
}
- (void)finish:(const std::shared_ptr<MacJob>&)job {
    std::erase(jobs, job);
    if (closing) {
        if (jobs.empty()) [NSApp replyToApplicationShouldTerminate:YES];
        return;
    }
    if (auto* add = std::get_if<AddAccountResult>(&job->result)) {
        add->cancelled = job->cancel.token().stop_requested();
        popover.behavior = NSPopoverBehaviorTransient;
    }
    const auto effects = model->acceptWorkerResult(job->result, nowEpochSeconds());
    for (const auto& account : effects.fetch) [self fetch:account manual:effects.manual];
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
