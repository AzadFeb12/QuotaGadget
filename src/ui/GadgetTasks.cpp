#include "GadgetWindow.h"
#include <algorithm>

namespace qg {

void GadgetWindow::fetch(const AccountSpec& a, bool manual) {
    if (model.options.isolated || closing) return;
    if (jobs.mergeRefresh(a, manual)) return;
    jobs.start(hwnd, FetchResult{a, model.home, manual, false, {}});
    SetTimer(hwnd, spinTimer, 40, nullptr);
}
void GadgetWindow::refresh(bool manual) {
    for (auto& row : model.config.rows) fetch(row.account, manual);
    arrange();
}
void GadgetWindow::scheduleClis() {
    KillTimer(hwnd, cliTimer);
    if (!model.options.isolated && model.config.autoUpdateClis && !model.view.updatingClis) {
        const auto seconds = std::clamp<int64_t>(model.cliSchedule.due() - nowEpochSeconds(), 1, cliUpdate::interval);
        SetTimer(hwnd, cliTimer, static_cast<UINT>(seconds * 1000), nullptr);
    }
}
void GadgetWindow::updateClis(bool manual) {
    if (closing) return;
    const auto now = nowEpochSeconds();
    if (auto task = model.prepareCliUpdate(manual, now)) {
        const bool fullPass = task->fullPass;
        try {
            jobs.start(hwnd, std::move(*task));
        } catch (...) {
            model.cliUpdateStartFailed(fullPass, now);
        }
    }
    scheduleClis();
    if (model.view.face == Face::Settings) arrange();
}

void GadgetWindow::done(LPARAM message) {
    auto result = jobs.finish(message);
    if (!result) return;
    if (closing) {
        if (jobs.empty()) DestroyWindow(hwnd);
        return;
    }
    const bool reorder = model.view.reorder.lifted() >= 0 || (captured && pressed.action == Action::ReorderAccount);
    const auto effects = model.acceptWorkerResult(*result, nowEpochSeconds());
    if (reorder && effects.cancelReorder) settings.stopReorder();
    for (const auto& account : effects.fetch) fetch(account, effects.manual);
    if (std::holds_alternative<CliUpdateTaskResult>(*result)) scheduleClis();
    if (!jobs.fetching()) {
        KillTimer(hwnd, spinTimer);
        model.view.spin = 0;
    }
    arrange();
    updateTray();
}

} // namespace qg
