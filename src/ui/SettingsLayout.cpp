#include "LayoutBuilder.h"

namespace qg {

namespace {
struct SettingsBuilder : Builder {
    const AppConfig& cfg;
    SettingsBuilder(const AppConfig& config, const View& view) : Builder(view), cfg(config) {}
    void section(float y, const wchar_t* label) { text({16, y, 244, 22}, label, 13, Ink::Primary, true); }
    void accountRow(int i, bool lifted) {
        const auto& row = cfg.rows[static_cast<size_t>(i)];
        auto r = out.cards[static_cast<size_t>(i)];
        r.y += v.reorder.offset(i);
        if (lifted) add(Mark::Shadow, r, Ink::Elevated, 8);
        box(r, lifted ? Ink::Elevated : Ink::Tonal, 8);
        add(Mark::Grip, {20, r.y + 6, 16, 22}, Ink::Secondary);
        add(providerMark(row.account.provider), {43, r.y + 9, 16, 16});
        text({67, r.y, 169, 34}, utf8ToWide(shortAccountLabel(cfg.rows, static_cast<size_t>(i))), 12, Ink::Primary,
             true);
        region(r, Action::ReorderAccount, {}, i);
        Rect remove{240, r.y + 4, 28, 26};
        add(Mark::Close, remove, Ink::Secondary);
        region(remove, Action::Remove, L"Remove account", i);
    }
    template <size_t N>
    void segments(float y, const wchar_t* titleText, const wchar_t* const (&labels)[N], const Action (&actions)[N],
                  size_t selected) {
        text({16, y, 62, 34}, titleText);
        Rect group{101, y + 4, 171, 26};
        box(group, Ink::Tonal, 8);
        const float width = (group.w - 5) / N;
        for (size_t j = 0; j < N; ++j) {
            Rect r{group.x + 2 + static_cast<float>(j) * width, group.y + 2, width, 22};
            const bool chosen = j == selected;
            if (chosen) box(r, Ink::Elevated, 6);
            text(r, labels[j], 11, chosen ? Ink::Primary : Ink::SecondaryText, chosen, Align::Center);
            region(r, actions[j]);
        }
    }
    void toggle(float x, float y, bool on) {
        box({x, y, 32, 18}, on ? Ink::Accent : Ink::Track, 9);
        box({x + (on ? 16.0f : 3.0f), y + 3, 12, 12}, on && !v.light ? Ink::DarkInk : Ink::White, 6);
    }
    void settings() {
        text({16, 10, 150, 29}, L"Settings", 20, Ink::Primary, true);
        Rect done{220, 12, 52, 25};
        chip(done, L"Done");
        region(done, Action::Done);
        clipped = true;
        section(47, L"Accounts");
        float y = 72;
        const int lifted = v.reorder.lifted(), count = static_cast<int>(cfg.rows.size());
        for (int i = 0; i < count; ++i) {
            out.cards.push_back({14, y, 258, ReorderState::height});
            if (i != lifted) accountRow(i, false);
            y += ReorderState::pitch;
        }
        if (lifted >= 0 && lifted < count) accountRow(lifted, true);
        if (cfg.rows.empty()) {
            text({16, y, 250, 22}, L"No accounts added", 12, Ink::SecondaryText);
            y += 24;
        }
        y += 8;
        section(y, L"Add account");
        y += 25;
        const bool hasAg = std::any_of(cfg.rows.begin(), cfg.rows.end(), [](const AccountRow& r) {
            return r.account.provider == ProviderKind::Antigravity;
        });
        float x = 14;
        for (int j = 0; j < 3; ++j) {
            const bool disabled = v.signingIn || (j == 2 && hasAg);
            Rect r{x, y, j == 0 ? 69.0f : j == 1 ? 74.0f : 103.0f, 27};
            chip(r,
                 j == 0   ? L"+ Codex"
                 : j == 1 ? L"+ Claude"
                 : hasAg  ? L"Antigravity ✓"
                          : L"+ Antigravity",
                 disabled ? Ink::Secondary : Ink::Primary);
            if (!disabled)
                region(r, j == 0 ? Action::AddCodex : j == 1 ? Action::AddClaude : Action::AddAntigravity);
            x += r.w + 6;
        }
        y += 31;
        if (v.signingIn || !v.status.empty()) {
            text({16, y, v.signingIn ? 186.0f : 250.0f, 27}, v.status.empty() ? L"Signing in…" : v.status, 11,
                 Ink::SecondaryText);
            if (v.signingIn) {
                Rect cancel{214, y, 58, 25};
                chip(cancel, L"Cancel");
                region(cancel, Action::Cancel);
            }
            y += 29;
        }
        y += 9;
        section(y, L"Preferences");
        y += 25;
#ifdef __APPLE__
        text({16, y, 170, 34}, L"Launch at login");
        toggle(240, y + 8, cfg.startWithWindows);
        region({16, y, 256, 34}, Action::StartWithWindows);
        box({16, y + 33, 256, 1}, Ink::Divider);
        y -= 34;
#else
        for (int j = 0; j < 2; ++j) {
            const float cy = y + static_cast<float>(j * 34);
            text({16, cy, 170, 34}, j == 0 ? L"Always on top" : L"Start with Windows");
            const bool on = j == 0 ? cfg.alwaysOnTop : cfg.startWithWindows;
            toggle(240, cy + 8, on);
            region({16, cy, 256, 34}, j == 0 ? Action::AlwaysOnTop : Action::StartWithWindows);
            box({16, cy + 33, 256, 1}, Ink::Divider);
        }
#endif
        segments(y + 68, L"Theme", {L"Auto", L"Dark", L"Light"},
                 {Action::ThemeAuto, Action::ThemeDark, Action::ThemeLight},
                 cfg.theme == "light"  ? 2
                 : cfg.theme == "dark" ? 1
                                       : 0);
        y += 113;
        section(y, L"CLIs");
        y += 25;
        text({16, y, 208, 34}, L"Auto-update CLIs");
        toggle(240, y + 8, cfg.autoUpdateClis);
        box({16, y + 33, 256, 1}, Ink::Divider);
        region({16, y, 256, 34}, Action::AutoUpdateClis,
               cfg.autoUpdateClis ? L"Auto-updates on" : L"Auto-updates off");
        Rect update{189, y + 41, 83, 26};
        const bool canUpdate = v.cliUpdateAvailable && !v.updatingClis;
        chip(update, v.updatingClis ? L"Updating…" : L"Update now", canUpdate ? Ink::Primary : Ink::Secondary);
        if (canUpdate) region(update, Action::UpdateClis);
        const auto status = cliStatusText(cfg, v);
        text({16, y + 38, 163, 32}, status, 11, Ink::SecondaryText).wrap = true;
        region({16, y + 38, 163, 32}, Action::CliStatus);
        y += 76;
        Rect hide{16, y, 89, 24}, quit{222, y, 50, 24};
#ifdef __APPLE__
        text(hide, L"Close", 11, Ink::SecondaryText);
#else
        text(hide, L"Hide to tray", 11, Ink::SecondaryText);
#endif
        region(hide, Action::Hide);
        text(quit, L"Quit", 11, Ink::SecondaryText, false, Align::Right);
        region(quit, Action::Quit);
        vertical(44, y + 38);
    }
};
} // namespace
std::wstring_view cliStatusText(const AppConfig& config, const View& view) {
    if (!view.cliUpdateStatus.empty()) return view.cliUpdateStatus;
    if (!view.cliUpdateAvailable) return L"Updates unavailable in isolated mode";
    return config.autoUpdateClis ? L"Auto-updates every 12h" : L"Auto-updates off";
}

Layout makeSettingsLayout(const AppConfig& config, const View& view) {
    SettingsBuilder builder(config, view);
    builder.settings();
    return std::move(builder.out);
}

} // namespace qg
