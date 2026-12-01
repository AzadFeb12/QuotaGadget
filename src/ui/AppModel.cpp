#include "AppModel.h"
#include <algorithm>

namespace qg {

AppModel::AppModel(AppOptions opt)
    : options(std::move(opt)), home(parentPath(options.config)), cache(joinPath(home, L"cache.json")),
      config(loadConfigFile(options.config)), cliSchedule(nowEpochSeconds(), config.lastCliUpdateUtc,
                                                          config.cliUpdateRetryUtc, config.cliUpdateRetryMask) {
    loadCacheFile(cache, config);
    view.cliUpdateAvailable = !options.isolated;
}

bool AppModel::saveConfigChecked() {
    try {
        saveConfigFile(options.config, config);
        return true;
    } catch (...) {
        view.status = L"Could not save settings. Check folder permissions.";
        return false;
    }
}
void AppModel::saveCacheChecked() {
    try {
        saveCacheFile(cache, config);
    } catch (...) {
        view.status = L"Could not save the latest quotas.";
    }
}

bool AppModel::insertAccountRow(const AccountSpec& account, bool* cancelReorder) {
    if (config.findAccount(account) != config.rows.end()) return false;
    if (cancelReorder) *cancelReorder = true;
    view.reorder.clear();
    config.rows.push_back({account, {}});
    if (saveConfigChecked()) return true;
    config.rows.pop_back();
    return false;
}
void AppModel::removeAccountRow(int index) {
    if (index < 0 || static_cast<size_t>(index) >= config.rows.size()) return;
    view.reorder.clear();
    auto& rows = config.rows;
    auto removed = std::move(rows[index]);
    auto next = rows.erase(rows.begin() + index);
    if (saveConfigChecked()) saveCacheChecked();
    else rows.insert(next, std::move(removed));
}
void AppModel::commitAccountReorder(uint64_t now) {
    auto& drag = view.reorder;
    if (!drag.dragging()) return;
    int from = drag.lifted(), to = drag.target();
    bool saved = true;
    if (from != to) {
        ReorderState::moveToSlot(config.rows, from, to);
        saved = saveConfigChecked();
        if (!saved) ReorderState::moveToSlot(config.rows, to, from);
    }
    drag.finish(saved, now);
}

std::optional<AddAccountResult> AppModel::prepareAddAccount(ProviderKind provider) {
    if (view.signingIn) return {};
    AccountSpec local{provider, defaultProfileDir(provider)};
    if (provider == ProviderKind::Antigravity && config.hasAntigravity()) return {};
    if (options.isolated) {
        view.status = L"Sign-in is unavailable in isolated mode.";
        return {};
    }
    bool tryDefault = config.findAccount(local) == config.rows.end();
    AddAccountResult task{std::move(local), home, tryDefault, {}, false, false, {}};
    for (const auto& row : config.rows)
        if (row.account.provider == provider) task.existing.emplace_back(row.account, row.quota.email);
    view.status = L"Waiting for sign-in…";
    view.signingIn = true;
    return task;
}
std::optional<CliUpdateTaskResult> AppModel::prepareCliUpdate(bool manual, int64_t now) {
    if (options.isolated || view.updatingClis || (!manual && !config.autoUpdateClis)) return {};
    auto targets = manual ? cliUpdate::all : cliSchedule.targets(now);
    if (targets == cliUpdate::Targets{}) return {};
    view.cliUpdateStatus = L"Checking for CLI updates…";
    view.updatingClis = true;
    return CliUpdateTaskResult{targets, manual || now >= cliSchedule.fullDue, false, {}};
}
void AppModel::cliUpdateStartFailed(bool fullPass, int64_t now) {
    view.updatingClis = false;
    view.cliUpdateStatus = L"Could not start CLI updates";
    cliUpdate::CliUpdateSummary retry;
    retry.busy = cliSchedule.pending;
    cliSchedule.complete(now, fullPass, retry);
}

bool mergeRefresh(WorkerResult& pending, const AccountSpec& account, bool manual) {
    auto* fetch = std::get_if<FetchResult>(&pending);
    if (!fetch || !(fetch->account == account)) return false;
    if (manual && !fetch->manual) fetch->repeatManual = true;
    return true;
}

WorkerEffects AppModel::acceptWorkerResult(WorkerResult& result, int64_t now) {
    return std::visit([&](auto& task) { return accept(task, now); }, result);
}
WorkerEffects AppModel::accept(FetchResult& task, int64_t now) {
    const auto row = config.findAccount(task.account);
    if (row == config.rows.end()) return {};
    auto& fresh = task.quota;
    if (!fresh.windows.empty() || (!row->quota.email.empty() && !fresh.email.empty() &&
                                  !sameAccountEmail(row->quota.email, fresh.email))) {
        if (!fresh.fetchedEpoch && !fresh.windows.empty()) fresh.fetchedEpoch = now;
        row->quota = std::move(fresh);
        saveCacheChecked();
    } else {
        row->quota.error = fresh.error.empty() ? "Quota unavailable" : fresh.error;
    }
    if (task.repeatManual) return {{&task.account, 1}, true};
    return {};
}
WorkerEffects AppModel::accept(AddAccountResult& task, int64_t) {
    view.signingIn = false;
    if (task.cancelled) view.status = L"Sign-in cancelled.";
    else if (task.success) {
        view.status.clear();
        WorkerEffects effects;
        if (insertAccountRow(task.account, &effects.cancelReorder)) effects.fetch = {&task.account, 1};
        return effects;
    } else view.status = task.error.empty() ? L"Sign-in failed. Check the installed CLI." : utf8ToWide(task.error);
    return {};
}
WorkerEffects AppModel::accept(DiscoverResult& task, int64_t) {
    bool changed = false;
    std::erase_if(task.found, [&](const AccountSpec& account) {
        return !insertAccountRow(account, &changed);
    });
    return {task.found, false, changed};
}
WorkerEffects AppModel::accept(CliUpdateTaskResult& task, int64_t now) {
    view.updatingClis = false;
    view.cliUpdateStatus = task.success ? std::move(task.summary.message) : L"CLI update check failed";
    cliSchedule.complete(now, task.fullPass, task.summary);
    config.cliUpdateRetryMask = cliSchedule.retryMask();
    config.cliUpdateRetryUtc = cliSchedule.retryDue;
    if (task.success && !task.summary.allInUse) config.lastCliUpdateUtc = now;
    saveConfigChecked();
    return {};
}

bool AppModel::toggleSetting(bool& setting) {
    setting = !setting;
    if (saveConfigChecked()) return true;
    setting = !setting;
    return false;
}
bool AppModel::toggleStartup(bool (*setStartup)(bool), std::wstring_view failureMessage) {
    const bool previous = config.launchAtStartup;
    if (!options.isolated && !setStartup(!previous)) {
        view.status = failureMessage;
        return false;
    }
    if (toggleSetting(config.launchAtStartup)) return true;
    if (!options.isolated) setStartup(previous);
    return false;
}
bool AppModel::setTheme(Action action, bool rollbackOnFailure) {
    auto previous = std::move(config.theme);
    config.theme = action == Action::ThemeDark ? "dark" : action == Action::ThemeLight ? "light" : "auto";
    if (saveConfigChecked()) return true;
    if (rollbackOnFailure) config.theme = std::move(previous);
    return false;
}

} // namespace qg
