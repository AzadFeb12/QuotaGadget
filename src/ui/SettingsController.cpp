#include "GadgetWindow.h"
#include <algorithm>

namespace qg {

bool GadgetWindow::save() {
    try {
        saveConfigFile(options.config, config);
        return true;
    } catch (...) {
        view.status = L"Could not save settings. Check folder permissions.";
        return false;
    }
}
bool GadgetWindow::cached() {
    try {
        saveCacheFile(cache, config);
        return true;
    } catch (...) {
        view.status = L"Could not save the latest quotas.";
        return false;
    }
}
std::vector<AccountRow>::iterator GadgetWindow::find(const AccountSpec& a) {
    return std::find_if(config.rows.begin(), config.rows.end(),
                        [&](const AccountRow& r) { return r.account == a; });
}
bool GadgetWindow::contains(const AccountSpec& a) {
    return find(a) != config.rows.end();
}

void GadgetWindow::activate(const Hit& button) {
    clearTip();
    const auto previousFace = view.face;
    const bool previousCompact = config.compact;
    switch (button.action) {
    case Action::Refresh:
        refresh(true);
        return;
    case Action::ToggleCompact:
        if (!IsWindowVisible(hwnd)) visibility(true);
        config.compact = !config.compact;
        if (save()) {
            if (view.face == Face::Settings) settings.stopReorder();
            view.face = Face::Gadget;
            view.scroll = 0;
        } else {
            config.compact = previousCompact;
        }
        break;
    case Action::Settings:
        if (!IsWindowVisible(hwnd)) visibility(true);
        view.face = Face::Settings;
        view.scroll = 0;
        break;
    case Action::Done:
        settings.stopReorder();
        view.face = Face::Gadget;
        view.scroll = 0;
        break;
    case Action::Hide:
        visibility(false);
        return;
    case Action::Show:
        visibility(true);
        return;
    case Action::Quit:
        close();
        return;
    default:
        if (!settings.apply(button)) return;
    }
    arrange(view.face != previousFace || config.compact != previousCompact);
    updateTray();
}

bool SettingsController::apply(const Hit& button) {
    auto& config = window.config;
    auto& view = window.view;
    const auto& options = window.options;
    const auto hwnd = window.hwnd;
    switch (button.action) {
    case Action::Remove:
        if (button.index >= 0 && static_cast<size_t>(button.index) < config.rows.size()) {
            stopReorder();
            auto it = config.rows.begin() + button.index;
            auto old = std::move(*it);
            config.rows.erase(it);
            if (!window.save())
                config.rows.insert(config.rows.begin() + button.index, std::move(old));
            else
                window.cached();
        }
        break;
    case Action::AddCodex:
        add(ProviderKind::Codex);
        return false;
    case Action::AddClaude:
        add(ProviderKind::Claude);
        return false;
    case Action::AddAntigravity:
        add(ProviderKind::Antigravity);
        return false;
    case Action::Cancel:
        window.jobs.cancelSignIn();
        view.status = L"Cancelling sign-in…";
        break;
    case Action::AlwaysOnTop:
        config.alwaysOnTop = !config.alwaysOnTop;
        if (!window.save()) config.alwaysOnTop = !config.alwaysOnTop;
        SetWindowPos(hwnd, config.alwaysOnTop ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        break;
    case Action::StartWithWindows: {
        bool wanted = !config.startWithWindows;
        if (!options.isolated && !setWindowsStartup(wanted)) {
            view.status = L"Could not change Windows startup.";
            break;
        }
        config.startWithWindows = wanted;
        if (!window.save()) {
            config.startWithWindows = !wanted;
            if (!options.isolated) setWindowsStartup(!wanted);
        }
        break;
    }
    case Action::ThemeAuto:
    case Action::ThemeDark:
    case Action::ThemeLight:
        config.theme = button.action == Action::ThemeDark    ? "dark"
                       : button.action == Action::ThemeLight ? "light"
                                                             : "auto";
        window.save();
        window.theme();
        break;
    case Action::AutoUpdateClis:
        config.autoUpdateClis = !config.autoUpdateClis;
        if (!window.save()) config.autoUpdateClis = !config.autoUpdateClis;
        window.scheduleClis();
        break;
    case Action::UpdateClis:
        window.updateClis(true);
        return false;
    default:
        return false;
    }
    return true;
}

void SettingsController::add(ProviderKind provider) {
    auto& view = window.view;
    const auto& options = window.options;
    const auto& config = window.config;
    AccountSpec local{provider, defaultProfileDir(provider)};
    if (view.signingIn || (provider == ProviderKind::Antigravity && window.contains(local))) return;
    if (options.isolated) {
        view.status = L"Sign-in is unavailable in isolated mode.";
        window.arrange();
        return;
    }
    bool tryDefault = !window.contains(local);
    std::vector<std::pair<AccountSpec, std::string>> existing;
    for (auto& row : config.rows)
        if (row.account.provider == provider) existing.emplace_back(row.account, row.quota.email);
    window.jobs.start(
        window.hwnd,
        AddAccountResult{std::move(local), window.home, tryDefault, std::move(existing), false, false, {}});
    view.signingIn = true;
    view.status = L"Waiting for sign-in…";
    window.arrange();
}

void SettingsController::stopReorder() {
    if (window.animating) KillTimer(window.hwnd, GadgetWindow::reorderTimer);
    window.animating = false;
    window.view.reorder = {};
    window.releasePointer();
}
void SettingsController::animationFrame(uint64_t now) {
    bool active = window.view.reorder.advance(now);
    if (active && !window.animating)
        window.animating = SetTimer(window.hwnd, GadgetWindow::reorderTimer, 16, nullptr) != 0;
    if (!active && window.animating) {
        KillTimer(window.hwnd, GadgetWindow::reorderTimer);
        window.animating = false;
    }
    if (active && !window.animating) window.view.reorder = {};
    window.layout = makeLayout(window.config, window.view);
    InvalidateRect(window.hwnd, nullptr, FALSE);
}
void SettingsController::cancelDrag() {
    auto now = GetTickCount64();
    window.view.reorder.finish(false, now);
    window.releasePointer();
    animationFrame(now);
}
void SettingsController::moveRow(float clientY) {
    if (window.layout.cards.empty()) return;
    auto now = GetTickCount64();
    window.view.reorder.move(clientY - window.layout.cards.front().y, window.grabOffset, now);
    animationFrame(now);
}
} // namespace qg
