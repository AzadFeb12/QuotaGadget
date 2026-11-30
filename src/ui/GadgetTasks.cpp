#include "GadgetWindow.h"
#include "providers/ProviderCommon.h"
#include <algorithm>

namespace qg {

void GadgetWindow::fetch(const AccountSpec& a, bool manual) {
    if (options.isolated || closing) return;
    if (jobs.mergeRefresh(a, manual)) return;
    jobs.start(hwnd, FetchResult{a, home, manual, false, {}});
    SetTimer(hwnd, spinTimer, 40, nullptr);
}
void GadgetWindow::refresh(bool manual) {
    for (auto& row : config.rows) fetch(row.account, manual);
    arrange();
}
void GadgetWindow::scheduleClis() {
    KillTimer(hwnd, cliTimer);
    if (!options.isolated && config.autoUpdateClis && !view.updatingClis) {
        const auto seconds = std::clamp<int64_t>(cliSchedule.due() - nowEpochSeconds(), 1, cliUpdate::interval);
        SetTimer(hwnd, cliTimer, static_cast<UINT>(seconds * 1000), nullptr);
    }
}
void GadgetWindow::updateClis(bool manual) {
    if (closing || options.isolated || view.updatingClis || (!manual && !config.autoUpdateClis)) return;
    const auto now = nowEpochSeconds();
    const bool fullPass = manual || now >= cliSchedule.fullDue;
    const auto targets = manual ? cliUpdate::all : cliSchedule.targets(now);
    if (targets == cliUpdate::Targets{}) {
        scheduleClis();
        return;
    }
    try {
        jobs.start(hwnd, CliUpdateTaskResult{targets, fullPass, false, {}});
    } catch (...) {
        view.cliUpdateStatus = L"Could not start CLI updates";
        cliUpdate::CliUpdateSummary retry;
        retry.busy = cliSchedule.pending;
        cliSchedule.complete(now, fullPass, retry);
        scheduleClis();
        if (view.face == Face::Settings) arrange();
        return;
    }
    view.updatingClis = true;
    view.cliUpdateStatus = L"Checking for CLI updates…";
    scheduleClis();
    if (view.face == Face::Settings) arrange();
}
void GadgetWindow::insert(const AccountSpec& a) {
    if (contains(a)) return;
    if (view.reorder.lifted() >= 0 || (captured && pressed.action == Action::ReorderAccount))
        settings.stopReorder();
    config.rows.push_back({a, {}});
    if (!save()) {
        config.rows.pop_back();
        return;
    }
    fetch(a, false);
}

void GadgetWindow::done(LPARAM message) {
    auto result = jobs.finish(message);
    if (!result) return;
    if (closing) {
        if (jobs.empty()) DestroyWindow(hwnd);
        return;
    }
    std::visit([this](auto& task) { accept(task); }, *result);
    if (!jobs.fetching()) {
        KillTimer(hwnd, spinTimer);
        view.spin = 0;
    }
    arrange();
    updateTray();
}

void GadgetWindow::accept(CliUpdateTaskResult& result) {
    view.updatingClis = false;
    view.cliUpdateStatus = result.success ? std::move(result.summary.message) : L"CLI update check failed";
    const auto now = nowEpochSeconds();
    cliSchedule.complete(now, result.fullPass, result.summary);
    config.cliUpdateRetryUtc = cliSchedule.retryDue;
    config.cliUpdateRetryMask = cliSchedule.retryMask();
    if (result.success && !result.summary.allInUse) config.lastCliUpdateUtc = now;
    save();
    scheduleClis();
}

void GadgetWindow::accept(DiscoverResult& result) {
    for (const auto& account : result.found) insert(account);
}

void GadgetWindow::accept(AddAccountResult& result) {
    view.signingIn = false;
    if (result.cancelled)
        view.status = L"Sign-in cancelled.";
    else if (result.success) {
        view.status.clear();
        insert(result.account);
    } else
        view.status =
            result.error.empty() ? L"Sign-in failed. Check the installed CLI." : utf8ToWide(result.error);
}

void GadgetWindow::accept(FetchResult& result) {
    const auto row = find(result.account);
    if (row == config.rows.end()) return;
    if (!result.quota.windows.empty()) {
        if (!result.quota.fetchedEpoch) result.quota.fetchedEpoch = nowEpochSeconds();
        row->quota = std::move(result.quota);
        cached();
    } else if (!row->quota.email.empty() && !result.quota.email.empty() &&
               !sameAccountEmail(row->quota.email, result.quota.email)) {
        row->quota = std::move(result.quota);
        cached();
    } else {
        row->quota.error = result.quota.error.empty() ? "Quota unavailable" : result.quota.error;
    }
    if (result.repeatManual) fetch(result.account, true);
}

} // namespace qg
