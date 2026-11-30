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

namespace {
std::wstring timeText(int64_t epoch, bool clockOnly) {
    if (epoch <= 0) return L"";
    std::tm local{};
    time_t t = static_cast<time_t>(epoch);
    if (localtime_s(&local, &t)) return L"";
    wchar_t buf[48]{};
    std::wcsftime(buf, 48, clockOnly ? L"%H:%M" : L"%Y-%m-%d %H:%M", &local);
    return buf;
}

std::wstring countdown(int64_t end, int64_t now) {
    if (end <= 0) return L"";
    if (end <= now) return L"Due";
    int64_t minutes = (end - now - 1) / 60 + 1;
    if (minutes >= 1440)
        return std::to_wstring(minutes / 1440) + L"d " + std::to_wstring(minutes / 60 % 24) + L"h";
    if (minutes >= 60)
        return std::to_wstring(minutes / 60) + L"h " + std::to_wstring(minutes % 60) + L"m";
    return std::to_wstring(minutes) + L"m";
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
    if (auto reset = timeText(w.reset, false); !reset.empty()) tip += L"\nResets " + reset;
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
const Window* summary(const Quota& quota, std::string_view prefix = {}) {
    const Window* first = nullptr;
    for (const auto& w : quota.windows) {
        if (!w.name.starts_with(prefix)) continue;
        if (w.name.ends_with("Week") || w.name.ends_with("Wk")) return &w;
        if (!first) first = &w;
    }
    return first;
}
std::wstring title(const Row& row) {
    if (!row.quota.email.empty()) return wide(row.quota.email);
    auto name = wide(providerName(row.account.provider));
    if (!row.account.profile.empty()) name += L" · " + row.account.profile.filename().wstring();
    return name;
}
std::wstring accountTip(const Row& row) {
    auto tip = title(row);
    for (const auto& w : row.quota.windows) tip += L"\n" + detail(w);
    if (!row.quota.error.empty()) tip += L"\n" + wide(row.quota.error);
    return tip;
}
bool poolWindow(const Window& w) {
    return w.name == "Gemini 5h" || w.name == "Gemini Week" ||
        w.name == "Claude/GPT 5h" || w.name == "Claude/GPT Week";
}

struct Builder {
    const Config& cfg;
    const View& v;
    Layout out;
    bool clipped = false;
    float opacity = 1;
    explicit Builder(const Config& config, const View& view) : cfg(config), v(view) { out.light = v.light; }
    Item& add(Mark mark, Rect r, Ink ink = Ink::Primary, float radius = 0) {
        auto& e = out.items.emplace_back();
        e.mark = mark; e.rect = r; e.ink = ink; e.radius = radius; e.opacity = opacity; e.clipped = clipped;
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
                if (quota.fetched > 0) tip += L" · " + timeText(quota.fetched, false);
            }
        }
        out.regions.push_back({r, {action, i, std::move(tip)}, clipped});
    }
    void control(Rect r, Mark m, Action a, const wchar_t* tip) {
        add(m, r, Ink::Secondary).angle = m == Mark::Refresh ? v.spin : 0;
        region(r, a, tip);
    }
    void chip(Rect r, std::wstring name, Ink ink = Ink::Primary) {
        box(r, Ink::Pill, r.h / 2);
        text(r, std::move(name), 10.5f, ink, true, Align::Center);
    }
    void track(Rect r, const Window& w) {
        box(r, Ink::Track, 2.5f);
        const int left = remaining(w);
        if (left) {
            r.w *= static_cast<float>(left) / 100;
            add(Mark::Meter, r, left >= 50 ? Ink::Mint : left >= 20 ? Ink::Amber : Ink::Coral, 2.5f);
        }
    }
    void expandedHeader() {
        text({15, 10, 60, 27}, L"Quota", 20, Ink::Primary, true);
        int64_t latest = 0;
        for (const auto& row : cfg.rows) latest = std::max(latest, row.quota.fetched);
        text({80, 12, 65, 24}, timeText(latest, true), 11, Ink::SecondaryText);
        control({191, 12, 24, 24}, Mark::Refresh, Action::Refresh, L"Refresh");
        control({219, 12, 24, 24}, Mark::Up, Action::Collapse, L"Collapse");
        control({247, 12, 24, 24}, Mark::Gear, Action::Settings, L"Settings");
    }
    void regularMeter(const Window& w, float y, int i) {
        const std::wstring label = period(w.name);
        const bool longName = label.size() > 3;
        const float x = longName ? 80.0f : 48.0f;
        text({26, y, x - 30, 21}, label, 10.5f, Ink::SecondaryText, true);
        track({x, y + 9, 162 - x, 5}, w);
        text({164, y, 37, 21}, percent(w), 12, Ink::Primary, true, Align::Right);
        text({203, y, 57, 21}, countdown(w.reset, v.now), 10.5f, Ink::SecondaryText, false, Align::Right);
        region({24, y, 238, 22}, Action::Detail, detail(w), i);
    }
    void pools(const Quota& q, float y, int i) {
        for (int col = 0; col < 2; ++col) {
            const float x = col ? 151.0f : 26.0f;
            const std::string pool = col ? "Claude/GPT" : "Gemini";
            text({x, y, 108, 18}, wide(pool), 11, Ink::Primary, true);
            float cy = y + 20;
            for (const auto* name : {"5h", "Week"}) {
                const std::string key = pool + " " + name;
                auto it = std::find_if(q.windows.begin(), q.windows.end(), [&](const Window& w){ return w.name == key; });
                text({x, cy, 20, 16}, period(name), 10, Ink::SecondaryText);
                if (it != q.windows.end()) {
                    text({x + 20, cy, 56, 16}, countdown(it->reset, v.now), 10, Ink::SecondaryText);
                    text({x + 70, cy, 39, 16}, percent(*it), 11.5f, Ink::Primary, true, Align::Right);
                    track({x, cy + 18, 109, 5}, *it);
                    region({x, cy, 109, 26}, Action::Detail, detail(*it), i);
                } else {
                    text({x + 70, cy, 39, 16}, L"—", 11, Ink::SecondaryText, false, Align::Right);
                    box({x, cy + 18, 109, 5}, Ink::Track, 2.5f);
                }
                cy += 30;
            }
        }
        box({142.5f, y + 3, 1, 69}, Ink::Divider);
    }
    float card(int i, float top) {
        const auto& row = cfg.rows[static_cast<size_t>(i)];
        const auto& q = row.quota;
        const bool pooled = row.account.provider == Provider::Antigravity &&
            std::any_of(q.windows.begin(), q.windows.end(), poolWindow);
        const size_t standard = static_cast<size_t>(std::count_if(q.windows.begin(), q.windows.end(),
            [&](const Window& w) { return !pooled || !poolWindow(w); }));
        const bool cached = !q.windows.empty() && stale(q, v.now);
        const bool showStatus = q.windows.empty() || !q.error.empty() || cached;
        const float height = 42 + (pooled ? 79.0f : 0.0f) + static_cast<float>(standard) * 22 +
            (showStatus ? 18.0f : 0.0f);
        add(providerMark(row.account.provider), {26, top + 10, 16, 16});
        region({15, top, 256, 34}, Action::Detail, title(row), i);
        float right = 261;
        if (row.account.provider == Provider::Codex && q.resets >= 0) {
            auto count = std::to_wstring(q.resets);
            float width = 23 + static_cast<float>(count.size()) * 7;
            Rect r{right - width, top + 9, width, 18};
            chip(r, L"↺ " + count);
            auto tip = count + (q.resets == 1 ? L" saved reset" : L" saved resets");
            for (auto expiry : q.expiries) tip += L"\nExpires " + timeText(expiry, false);
            region(r, Action::Detail, tip, i);
            right -= width + 4;
        }
        if (!q.tier.empty()) {
            auto tier = wide(q.tier);
            const float width = std::min(94.0f, 15.0f + 6.0f * static_cast<float>(tier.size()));
            chip({right - width, top + 9, width, 18}, tier);
            right -= width + 5;
        }
        text({49, top + 6, right - 49, 23}, wide(shortLabel(cfg.rows, static_cast<size_t>(i))), 13, Ink::Primary, true);
        float y = top + 33;
        if (showStatus) {
            auto status = wide(q.error);
            if (cached) status = status.empty() ? L"Cached quota" : L"Cached · " + status;
            text({26, y, 232, 18}, status.empty() ? L"Waiting for quota" : status, 11, Ink::SecondaryText);
            y += 18;
        }
        if (cached) opacity *= .72f;
        if (pooled) { pools(q, y, i); y += 79; }
        for (const auto& w : q.windows) if (!pooled || !poolWindow(w)) {
            regularMeter(w, y, i);
            y += 22;
        }
        opacity = 1;
        return top + height;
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
    void expanded() {
        expandedHeader();
        clipped = true;
        float y = 47;
        for (size_t i = 0; i < cfg.rows.size(); ++i) {
            if (i > 0) {
                box({22, y + 6, 242, 1}, Ink::Divider);
                y += 13;
            }
            y = card(static_cast<int>(i), y);
        }
        if (cfg.rows.empty()) {
            text({26,y,238,43}, L"Add an account in Settings", 12, Ink::SecondaryText);
            y += 43;
        }
        vertical(44, y + 14);
    }
    void compact() {
        clipped = true;
        float x = 10;
        for (size_t i = 0; i < cfg.rows.size(); ++i) {
            const auto& row = cfg.rows[i];
            const auto& q = row.quota;
            auto gem = summary(q, "Gemini"), other = summary(q, "Claude/GPT");
            const bool dual = row.account.provider == Provider::Antigravity && (gem || other);
            const float width = dual ? 112.0f : 57.0f;
            add(providerMark(row.account.provider), {x, 10, 16, 16});
            if (!q.windows.empty() && stale(q, v.now)) opacity = .67f;
            if (dual) {
                text({x + 20, 5, 42, 26}, L"G " + (gem ? percent(*gem) : std::wstring(L"—")), 11, Ink::Primary, true);
                text({x + 64, 5, 45, 26}, L"C " + (other ? percent(*other) : std::wstring(L"—")), 11, Ink::Primary, true);
            } else {
                auto w = summary(q);
                text({x + 21, 5, 34, 26}, w ? percent(*w) : L"—", 12, Ink::Primary, true);
            }
            region({x, 1, width, 34}, Action::Detail, accountTip(row), static_cast<int>(i));
            opacity = 1;
            x += width;
        }
        if (cfg.rows.empty()) { text({10, 3, 48, 30}, L"Quota", 13, Ink::Primary, true); x += 48; }
        out.width = std::min(std::max(118.0f, v.maxWidth), x + 59);
        out.height = 36;
        out.cornerRadius = 18;
        out.viewport = {9, 1, out.width - 68, 34};
        out.maxScroll = x + 59 - out.width;
        out.scroll = std::clamp(v.scroll, 0.0f, out.maxScroll);
        for (auto& e : out.items) e.rect.x -= out.scroll;
        for (auto& r : out.regions) r.rect.x -= out.scroll;
        clipped = false;
        control({out.width - 58, 6, 24, 24}, Mark::Refresh, Action::Refresh, L"Refresh");
        control({out.width - 30, 6, 24, 24}, Mark::Down, Action::Collapse, L"Expand");
    }
    void radialMetric(const Window& w, std::wstring label, Rect gauge, float y, float start, float sweep) {
        const float fraction = std::isfinite(w.used) ? static_cast<float>(std::clamp(100.0 - w.used, 0.0, 100.0) / 100) : 0;
        auto& arc = add(Mark::Arc, gauge);
        arc.radius = 17; arc.size = 3.8f; arc.angle = start; arc.sweep = sweep; arc.fraction = fraction;
        text({53,y,18,19}, std::move(label), 11, Ink::SecondaryText).mono = true;
        auto& pct = text({72,y,30,19}, percent(w), 11, Ink::Primary, true, Align::Right);
        pct.mono = true; pct.rgb = quotaGradient(v.light, fraction);
        text({106,y,48,19}, radialCountdown(w.reset, v.now), 11, Ink::SecondaryText, false, Align::Right).mono = true;
    }
    void radial() {
        out.width = 180;
        clipped = true;
        float y = 9;
        for (size_t i = 0; i < cfg.rows.size(); ++i) {
            if (i > 0) {
                box({10,y+5,160,1}, Ink::Divider);
                y += 11;
            }
            const auto& row = cfg.rows[i];
            const bool ag = row.account.provider == Provider::Antigravity;
            const Window *five = nullptr, *week = nullptr, *other = nullptr;
            for (const auto& w : row.quota.windows) {
                if (ag && !w.name.starts_with("Gemini")) continue;
                if (w.name.ends_with("5h")) five = &w;
                else if (w.name.ends_with("Week") || w.name.ends_with("Wk") || w.name.ends_with("Weekly")) week = &w;
                else if (!other) other = &w;
            }
            const float top = y;
            Rect gauge{9,y,38,38};
            if (five && week) {
                radialMetric(*five, L"5h", gauge, y, -168, 156);
                radialMetric(*week, L"Wk", gauge, y+19, 168, -156);
            } else if (five || week || other) {
                radialMetric(*(five ? five : week ? week : other), five ? L"5h" : week ? L"Wk" : L"",
                             gauge, y+9.5f, -212, 244);
            } else {
                auto status = wide(row.quota.error);
                if (status.empty()) status = ag && !row.quota.windows.empty() ? L"Gemini unavailable" :
                    row.quota.fetched ? L"Quota unavailable" : L"Loading…";
                text({53,y,101,38}, std::move(status), 11, Ink::SecondaryText);
            }
            add(providerMark(row.account.provider), {20,y+11,16,16});
            y += 38;
            if (ag) {
                bool first = true;
                for (const auto& w : row.quota.windows) {
                    if (!w.name.starts_with("Claude/GPT")) continue;
                    if (first) text({12,y,75,17}, L"Claude/GPT", 10.5f, Ink::SecondaryText, true);
                    auto space = w.name.find(' ');
                    if (space != w.name.npos) text({84,y,30,17}, period(w.name.substr(space+1)), 10.5f, Ink::SecondaryText);
                    text({113,y,41,17}, percent(w), 11, Ink::Primary, true, Align::Right);
                    first = false;
                    y += 17;
                }
            }
            region({0,top,out.width,y-top}, Action::Detail, accountTip(row), static_cast<int>(i));
        }
        if (cfg.rows.empty()) {
            text({14,y,140,38}, L"Add an account in Settings", 11, Ink::SecondaryText);
            y += 38;
        }
        vertical(4, y + 9);
        clipped = false;
        if (v.hovered) {
            control({157,5,20,21}, Mark::Refresh, Action::Refresh, L"Refresh");
            control({157,26,20,21}, Mark::Gear, Action::Settings, L"Settings");
        }
    }
    void section(float y, const wchar_t* label) { text({16, y, 244, 22}, label, 13, Ink::Primary, true); }
    void accountRow(int i, bool lifted) {
        const auto& row = cfg.rows[static_cast<size_t>(i)];
        auto r = out.cards[static_cast<size_t>(i)];
        r.y += v.reorder.offset(i);
        if (lifted) add(Mark::Shadow, r, Ink::Elevated, 8);
        box(r, lifted ? Ink::Elevated : Ink::Pill, 8);
        add(Mark::Grip, {20, r.y + 6, 16, 22}, Ink::Secondary);
        add(providerMark(row.account.provider), {43, r.y + 9, 16, 16});
        text({67, r.y, 169, 34}, wide(shortLabel(cfg.rows, static_cast<size_t>(i))), 12, Ink::Primary, true);
        region(r, Action::Account, title(row), i);
        Rect remove{240, r.y + 4, 28, 26};
        add(Mark::Close, remove, Ink::Secondary);
        region(remove, Action::Remove, L"Remove account", i);
    }
    void segments(float y, const wchar_t* titleText, const wchar_t* const (&labels)[3],
                  const Action (&actions)[3], int selected) {
        text({25,y,62,34}, titleText);
        Rect group{100,y+4,161,26};
        box(group, Ink::Pill, 8);
        for (int j = 0; j < 3; ++j) {
            Rect r{group.x + 2 + static_cast<float>(j*52), group.y + 2, 52, 22};
            const bool chosen = j == selected;
            if (chosen) box(r, Ink::Elevated, 6);
            text(r, labels[j], 11, chosen ? Ink::Primary : Ink::SecondaryText, chosen, Align::Center);
            region(r, actions[j]);
        }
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
            Rect toggle{228, cy + 8, 32, 18};
            box(toggle, on ? Ink::Accent : Ink::Track, 9);
            box({on ? 244.0f : 231.0f,cy + 11,12,12}, on && !v.light ? Ink::DarkInk : Ink::White, 6);
            region({16,cy,254,34}, j == 0 ? Action::AlwaysOnTop : Action::StartWithWindows);
            box({25,cy + 33,235,1}, Ink::Divider);
        }
        segments(y+68, L"Skin", {L"Card",L"Radial",L"Pill"},
                 {Action::SkinCard,Action::SkinRadial,Action::SkinPill}, static_cast<int>(cfg.skin));
        segments(y+102, L"Theme", {L"Auto",L"Dark",L"Light"},
                 {Action::ThemeAuto,Action::ThemeDark,Action::ThemeLight}, cfg.theme == "light" ? 2 : cfg.theme == "dark" ? 1 : 0);
        y += 144;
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
    else switch (config.skin) {
    case Skin::Card: b.expanded(); break;
    case Skin::Radial: b.radial(); break;
    case Skin::Pill: b.compact(); break;
    }
    return std::move(b.out);
}
