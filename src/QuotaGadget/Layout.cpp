#include "Layout.h"
#include "Renderer.h"
#include <algorithm>
#include <cmath>
#include <ctime>

bool Rect::contains(float px, float py) const {
    return px >= x && py >= y && px < x + w && py < y + h;
}

Hit Layout::hit(float x, float y) const {
    for (auto it = regions.rbegin(); it != regions.rend(); ++it)
        if ((!it->clipped || viewport.contains(x, y)) && it->rect.contains(x, y)) return it->hit;
    return {};
}

bool Layout::togglesOnDoubleClick(float x, float y, Face face) const {
    if (face != Face::Gadget || !Rect{0, 0, width, height}.contains(x, y)) return false;
    const auto action = hit(x, y).action;
    return action == Action::Surface || action == Action::Detail;
}

namespace {
std::wstring timeText(int64_t epoch, const wchar_t* format = L"%Y-%m-%d %H:%M:%S") {
    if (epoch <= 0) return {};
    std::tm local{};
    time_t t = static_cast<time_t>(epoch);
    if (localtime_s(&local, &t)) return {};
    wchar_t buf[48]{};
    std::wcsftime(buf, 48, format, &local);
    return buf;
}

std::wstring radialCountdown(int64_t end, int64_t now) {
    if (end <= 0) return {};
    if (end <= now) return L"due";
    const auto minutes = (end - now) / 60;
    if (!minutes) return L"<1m";
    auto pair = [](int64_t n) { return (n < 10 ? L"0" : L"") + std::to_wstring(n); };
    if (minutes >= 1440) return std::to_wstring(minutes / 1440) + L"d" + pair(minutes / 60 % 24) + L"h";
    if (minutes >= 60) return std::to_wstring(minutes / 60) + L"h" + pair(minutes % 60) + L"m";
    return std::to_wstring(minutes) + L"m";
}

int remaining(const Window& w) {
    return std::isfinite(w.used) ? static_cast<int>(std::lround(std::clamp(100.0 - w.used, 0.0, 100.0))) : 0;
}
std::wstring percent(const Window& w) { return std::to_wstring(remaining(w)) + L"%"; }
std::wstring detail(const Window& w) {
    auto tip = wide(w.name) + L" · " + percent(w) + L" remaining";
    if (auto reset = timeText(w.reset); !reset.empty()) tip += L" · Resets " + reset + L" (local)";
    return tip;
}
std::wstring period(std::string_view name) {
    if (name == "Week" || name == "Weekly" || name == "Wk") return L"Wk";
    return wide(name);
}
Mark providerMark(Provider p) {
    if (p == Provider::Codex) return Mark::Codex;
    return p == Provider::Claude ? Mark::Claude : Mark::Antigravity;
}
std::wstring title(const Row& row) {
    if (!row.quota.email.empty()) return wide(row.quota.email);
    auto name = wide(providerName(row.account.provider));
    if (!row.account.profile.empty()) name += L" · " + row.account.profile.filename().wstring();
    return name;
}
std::wstring accountTip(const Row& row) {
    auto tip = title(row);
    const auto& quota = row.quota;
    if (!quota.tier.empty()) tip += L" · " + wide(quota.tier);
    if (row.account.provider == Provider::Codex && quota.resets >= 0) {
        tip += L"\n" + std::to_wstring(quota.resets) +
            (quota.resets == 1 ? L" saved reset" : L" saved resets");
        const wchar_t* separator = L" · exp. ";
        for (const auto expiry : quota.expiries) {
            auto date = timeText(expiry, L"%b %#d");
            if (date.empty()) continue;
            tip += separator + date;
            separator = L", ";
        }
    }
    for (const auto& w : quota.windows) tip += L"\n" + detail(w);
    if (!quota.error.empty()) tip += L"\n" + wide(quota.error);
    return tip;
}

struct PrimaryWindows {
    const Window* five{};
    const Window* week{};
    const Window* other{};
    const Window* single() const { return five ? five : week ? week : other; }
};

PrimaryWindows primaryWindows(const Row& row) {
    PrimaryWindows result;
    for (const auto& window : row.quota.windows) {
        if (row.account.provider == Provider::Antigravity && !window.name.starts_with("Gemini")) continue;
        if (window.name.ends_with("5h")) result.five = &window;
        else if (window.name.ends_with("Week") || window.name.ends_with("Wk") ||
                 window.name.ends_with("Weekly")) result.week = &window;
        else if (!result.other) result.other = &window;
    }
    return result;
}

struct Builder {
    const Config& cfg;
    const View& v;
    Layout out;
    bool clipped = false;
    explicit Builder(const Config& config, const View& view) : cfg(config), v(view) { out.light = v.light; }
    Item& add(Mark mark, Rect r, Ink ink = Ink::Primary, float radius = 0) {
        auto& e = out.items.emplace_back();
        e.mark = mark; e.rect = r; e.ink = ink; e.radius = radius; e.clipped = clipped;
        return e;
    }
    void box(Rect r, Ink ink, float radius = 0) { add(Mark::Box, r, ink, radius); }
    Item& text(Rect r, std::wstring value, float size = 12, Ink ink = Ink::Primary,
              bool bold = false, Align align = Align::Left) {
        auto& e = add(Mark::Text, r, ink);
        e.text = std::move(value); e.size = size; e.bold = bold; e.align = align;
        return e;
    }
    void region(Rect r, Action action, std::wstring tip = {}, int i = -1) {
        if (i >= 0 && (action == Action::Detail || action == Action::Account)) {
            const auto& quota = cfg.rows[static_cast<size_t>(i)].quota;
            if (!quota.windows.empty() && stale(quota, v.now)) {
                tip += L"\nCached quota";
                if (quota.fetched > 0) tip += L" · " + timeText(quota.fetched);
            }
        }
        out.regions.push_back({r, {action, i, std::move(tip)}, clipped});
    }
    void control(Rect r, Mark m, Action a, const wchar_t* tip) {
        add(m, r, Ink::Secondary).angle = m == Mark::Refresh ? v.spin : 0;
        region(r, a, tip);
    }
    void chip(Rect r, std::wstring name, Ink ink = Ink::Primary) {
        box(r, Ink::Tonal, r.h / 2);
        text(r, std::move(name), 10.5f, ink, true, Align::Center);
    }
    void vertical(float clipTop, float contentHeight) {
        out.height = std::min(contentHeight, std::max(94.0f, v.maxHeight));
        out.viewport = {0, clipTop, out.width, out.height - clipTop - 4};
        out.maxScroll = contentHeight - out.height;
        out.scroll = std::clamp(v.scroll, 0.0f, out.maxScroll);
        for (auto& e : out.items) if (e.clipped) e.rect.y -= out.scroll;
        for (auto& r : out.regions) if (r.clipped) r.rect.y -= out.scroll;
        for (auto& c : out.cards) c.y -= out.scroll;
    }
    void quotaPercent(Rect r, const Window& w, Align align, float size = 12) {
        auto& pct = text(r, percent(w), size, Ink::Primary, true, align);
        pct.mono = true;
        pct.rgb = quotaGradient(v.light, static_cast<float>(remaining(w)) / 100);
    }
    void radialValue(const Window& w, std::wstring label, float x, float y) {
        text({x,y,21,19}, std::move(label), 11, Ink::SecondaryText).mono = true;
        quotaPercent({99,y,31,19}, w, Align::Right);
        text({132,y,36,19}, radialCountdown(w.reset, v.now), 11, Ink::SecondaryText, false, Align::Right).mono = true;
    }
    void gaugeIcon(Provider provider, const PrimaryWindows& windows, Rect gauge, float stroke, float icon) {
        auto arc = [&](const Window& w, float start, float sweep) {
            auto& item = add(Mark::Arc, gauge);
            item.radius = (gauge.w - stroke) / 2;
            item.size = stroke;
            item.angle = start;
            item.sweep = sweep;
            item.fraction = std::isfinite(w.used) ? static_cast<float>(std::clamp(100.0 - w.used, 0.0, 100.0) / 100) : 0;
        };
        if (windows.five && windows.week) {
            arc(*windows.five, -168, 156);
            arc(*windows.week, 168, -156);
        } else if (const auto* single = windows.single()) {
            arc(*single, -212, 244);
        }
        const float inset = (gauge.w - icon) / 2;
        add(providerMark(provider), {gauge.x+inset,gauge.y+inset,icon,icon});
    }
    void normal() {
        out.width = 180;
        clipped = true;
        float y = 27;
        for (size_t i = 0; i < cfg.rows.size(); ++i) {
            if (i > 0) {
                box({13,y+5,154,1}, Ink::Divider);
                y += 11;
            }
            const auto& row = cfg.rows[i];
            const bool ag = row.account.provider == Provider::Antigravity;
            const auto windows = primaryWindows(row);
            const float top = y;
            gaugeIcon(row.account.provider, windows, {13,y,38,38}, 4, 16);
            if (windows.five && windows.week) {
                radialValue(*windows.five, L"5h", 62, y);
                radialValue(*windows.week, L"Wk", 62, y+19);
            } else if (const auto* single = windows.single()) {
                radialValue(*single, windows.five ? L"5h" : windows.week ? L"Wk" : period(single->name), 62, y+9.5f);
            } else {
                std::wstring status;
                if (ag && !row.quota.windows.empty()) status = L"Gemini unavailable";
                else if (row.quota.fetched || !row.quota.error.empty()) status = L"Quota unavailable";
                else status = L"Loading…";
                text({62,y,106,38}, std::move(status), 11, Ink::SecondaryText);
            }
            y += 38;
            if (ag) {
                bool first = true;
                for (const auto& w : row.quota.windows) {
                    if (!w.name.starts_with("Claude/GPT")) continue;
                    if (first) text({15,y,64,19}, L"Claude/GPT", 11, Ink::SecondaryText, true);
                    const auto space = w.name.find(' ');
                    radialValue(w, space != w.name.npos ? period(w.name.substr(space+1)) : L"", 79, y);
                    first = false;
                    y += 19;
                }
            }
            region({0,top,out.width,y-top}, Action::Detail, accountTip(row), static_cast<int>(i));
        }
        if (cfg.rows.empty()) {
            text({13,y,154,28}, L"Add an account in Settings", 12, Ink::SecondaryText);
            y += 28;
        }
        vertical(25, y + 11);
        clipped = false;
        if (v.hovered) {
            control({102,4,22,21}, Mark::Refresh, Action::Refresh, L"Refresh");
            control({124,4,22,21}, Mark::Collapse, Action::ToggleCompact, L"Compact");
            control({146,4,22,21}, Mark::Gear, Action::Settings, L"Settings");
        }
    }
    void compact() {
        constexpr float pitch = 67;
        const float content = cfg.rows.empty() ? 80.0f : pitch * static_cast<float>(cfg.rows.size());
        out.width = std::min(content + 34, std::max(101.0f, v.maxWidth));
        out.height = 42;
        out.cornerRadius = out.height / 2;
        out.viewport = {9,0,out.width-34,out.height};
        out.maxScroll = content - out.viewport.w;
        out.scroll = std::clamp(v.scroll, 0.0f, out.maxScroll);
        clipped = true;
        float x = 9 - out.scroll;
        for (size_t i = 0; i < cfg.rows.size() && x < out.width-25; ++i, x += pitch) {
            if (x + pitch <= out.viewport.x) continue;
            const auto& row = cfg.rows[i];
            const auto windows = primaryWindows(row);
            gaugeIcon(row.account.provider, windows, {x,8,26,26}, 2.8f, 13);
            const Rect value{x+31,0,34,out.height};
            if (const auto* primary = windows.week ? windows.week : windows.single())
                quotaPercent(value, *primary, Align::Left, 13);
            else
                text(value, L"—", 12, Ink::SecondaryText);
            region({x,0,pitch,out.height}, Action::Detail, accountTip(row), static_cast<int>(i));
        }
        if (cfg.rows.empty()) text({x,0,80,out.height}, L"No accounts", 11, Ink::SecondaryText);
        clipped = false;
        control({out.width-25,0,22,out.height}, Mark::Expand, Action::ToggleCompact, L"Expand");
    }
    void section(float y, const wchar_t* label) { text({16, y, 244, 22}, label, 13, Ink::Primary, true); }
    void accountRow(int i, bool lifted) {
        const auto& row = cfg.rows[static_cast<size_t>(i)];
        auto r = out.cards[static_cast<size_t>(i)];
        r.y += v.reorder.offset(i);
        if (lifted) add(Mark::Shadow, r, Ink::Elevated, 8);
        box(r, lifted ? Ink::Elevated : Ink::Tonal, 8);
        add(Mark::Grip, {20, r.y + 6, 16, 22}, Ink::Secondary);
        add(providerMark(row.account.provider), {43, r.y + 9, 16, 16});
        text({67, r.y, 169, 34}, wide(shortLabel(cfg.rows, static_cast<size_t>(i))), 12, Ink::Primary, true);
        region(r, Action::Account, title(row), i);
        Rect remove{240, r.y + 4, 28, 26};
        add(Mark::Close, remove, Ink::Secondary);
        region(remove, Action::Remove, L"Remove account", i);
    }
    template<size_t N>
    void segments(float y, const wchar_t* titleText, const wchar_t* const (&labels)[N],
                  const Action (&actions)[N], size_t selected) {
        text({25,y,62,34}, titleText);
        Rect group{100,y+4,161,26};
        box(group, Ink::Tonal, 8);
        const float width = (group.w - 5) / N;
        for (size_t j = 0; j < N; ++j) {
            Rect r{group.x + 2 + static_cast<float>(j)*width, group.y + 2, width, 22};
            const bool chosen = j == selected;
            if (chosen) box(r, Ink::Elevated, 6);
            text(r, labels[j], 11, chosen ? Ink::Primary : Ink::SecondaryText, chosen, Align::Center);
            region(r, actions[j]);
        }
    }
    void toggle(float x, float y, bool on) {
        box({x,y,32,18}, on ? Ink::Accent : Ink::Track, 9);
        box({x + (on ? 16.0f : 3.0f),y+3,12,12}, on && !v.light ? Ink::DarkInk : Ink::White, 6);
    }
    void settings() {
        text({15, 10, 150, 29}, L"Settings", 20, Ink::Primary, true);
        Rect done{219, 12, 52, 25};
        chip(done, L"Done"); region(done, Action::Done);
        clipped = true;
        section(47, L"Accounts");
        float y = 72;
        const int lifted = v.reorder.lifted(), count = static_cast<int>(cfg.rows.size());
        for (int i = 0; i < count; ++i) {
            out.cards.push_back({14, y, 258, Reorder::height});
            if (i != lifted) accountRow(i, false);
            y += Reorder::pitch;
        }
        if (lifted >= 0 && lifted < count) accountRow(lifted, true);
        if (cfg.rows.empty()) { text({18,y,250,22}, L"No accounts added", 12, Ink::SecondaryText); y += 24; }
        y += 8;
        section(y, L"Add account");
        y += 25;
        const bool hasAg = std::any_of(cfg.rows.begin(), cfg.rows.end(),
            [](const Row& r){ return r.account.provider == Provider::Antigravity; });
        float x = 14;
        for (int j = 0; j < 3; ++j) {
            const bool disabled = v.signingIn || (j == 2 && hasAg);
            Rect r{x, y, j == 0 ? 69.0f : j == 1 ? 74.0f : 103.0f, 27};
            chip(r, j == 0 ? L"+ Codex" : j == 1 ? L"+ Claude" : hasAg ? L"Antigravity ✓" : L"+ Antigravity",
                 disabled ? Ink::Secondary : Ink::Primary);
            if (!disabled) region(r, j == 0 ? Action::AddCodex : j == 1 ? Action::AddClaude : Action::AddAntigravity);
            x += r.w + 6;
        }
        y += 31;
        if (v.signingIn || !v.status.empty()) {
            text({18,y,v.signingIn ? 186.0f : 250.0f,27}, v.status.empty() ? L"Signing in…" : v.status, 11, Ink::SecondaryText);
            if (v.signingIn) {
                Rect cancel{213,y,58,25};
                chip(cancel, L"Cancel"); region(cancel, Action::Cancel);
            }
            y += 29;
        }
        y += 9;
        section(y, L"Preferences");
        y += 25;
        for (int j = 0; j < 2; ++j) {
            const float cy = y + static_cast<float>(j * 34);
            text({25,cy,170,34}, j == 0 ? L"Always on top" : L"Start with Windows");
            const bool on = j == 0 ? cfg.alwaysOnTop : cfg.startWithWindows;
            toggle(228, cy + 8, on);
            region({16,cy,254,34}, j == 0 ? Action::AlwaysOnTop : Action::StartWithWindows);
            box({25,cy + 33,235,1}, Ink::Divider);
        }
        segments(y+68, L"Theme", {L"Auto",L"Dark",L"Light"},
                 {Action::ThemeAuto,Action::ThemeDark,Action::ThemeLight}, cfg.theme == "light" ? 2 : cfg.theme == "dark" ? 1 : 0);
        y += 113;
        section(y, L"CLIs");
        y += 25;
        text({25,y,109,30}, L"Auto-update CLIs");
        toggle(131, y+6, cfg.autoUpdateClis);
        region({16,y,153,30}, Action::AutoUpdateClis, cfg.autoUpdateClis ? L"Auto-updates on" : L"Auto-updates off");
        Rect update{177,y+2,83,26};
        const bool canUpdate = v.cliUpdateAvailable && !v.updatingClis;
        chip(update, v.updatingClis ? L"Updating…" : L"Update now", canUpdate ? Ink::Primary : Ink::Secondary);
        if (canUpdate) region(update, Action::UpdateClis);
        std::wstring status = v.cliUpdateStatus;
        if (status.empty()) status = !v.cliUpdateAvailable ? L"Updates unavailable in isolated mode" :
            cfg.autoUpdateClis ? L"Auto-updates every 12h" : L"Auto-updates off";
        text({25,y+31,235,20}, status, 11, Ink::SecondaryText);
        region({25,y+31,235,20}, Action::Detail, status);
        y += 62;
        Rect hide{17,y,89,24}, quit{218,y,50,24};
        text(hide, L"Hide to tray", 11, Ink::SecondaryText); region(hide, Action::Hide);
        text(quit, L"Quit", 11, Ink::SecondaryText, false, Align::Right); region(quit, Action::Quit);
        vertical(44, y + 38);
    }
};
}

Layout makeLayout(const Config& config, const View& view) {
    Builder b(config, view);
    if (view.face == Face::Settings) b.settings();
    else if (config.compact) b.compact();
    else b.normal();
    return std::move(b.out);
}
