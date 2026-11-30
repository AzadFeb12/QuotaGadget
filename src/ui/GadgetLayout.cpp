#include "LayoutBuilder.h"
#include "core/Scheduler.h"
#include <cmath>
#include <ctime>

namespace qg {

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
std::wstring percent(const QuotaWindow& window) {
    return std::to_wstring(remainingPercent(window)) + L"%";
}

std::wstring period(std::string_view name) {
    if (name == "Week" || name == "Weekly" || name == "Wk") return L"Wk";
    return utf8ToWide(name);
}
struct PrimaryWindows {
    const QuotaWindow* five{};
    const QuotaWindow* week{};
    const QuotaWindow* other{};
    const QuotaWindow* single() const { return five ? five : week ? week : other; }
};

PrimaryWindows primaryWindows(const AccountRow& row) {
    PrimaryWindows result;
    for (const auto& window : row.quota.windows) {
        if (row.account.provider == ProviderKind::Antigravity && !window.name.starts_with("Gemini")) continue;
        if (window.name.ends_with("5h"))
            result.five = &window;
        else if (window.name.ends_with("Week") || window.name.ends_with("Wk") || window.name.ends_with("Weekly"))
            result.week = &window;
        else if (!result.other)
            result.other = &window;
    }
    return result;
}
struct GadgetBuilder : Builder {
    using Builder::Builder;
    void quotaPercent(Rect r, const QuotaWindow& w, Align align, float size = 12) {
        auto& pct = text(r, percent(w), size, Ink::Primary, true, align);
        pct.mono = true;
        pct.rgb = quotaGradient(v.light, static_cast<float>(remainingPercent(w)) / 100);
    }
    void radialValue(const QuotaWindow& w, std::wstring label, float x, float y) {
        text({x, y, 21, 19}, std::move(label), 11, Ink::SecondaryText).mono = true;
        quotaPercent({99, y, 31, 19}, w, Align::Right);
        text({132, y, 36, 19}, formatCountdown(w.resetEpoch, v.now), 11, Ink::SecondaryText, false, Align::Right)
            .mono = true;
    }
    void gaugeIcon(ProviderKind provider, const PrimaryWindows& windows, Rect gauge, float stroke, float icon) {
        auto arc = [&](const QuotaWindow& w, float start, float sweep) {
            auto& item = add(Mark::Arc, gauge);
            item.radius = (gauge.w - stroke) / 2;
            item.size = stroke;
            item.angle = start;
            item.sweep = sweep;
            item.fraction = std::isfinite(w.usedPercent)
                                ? static_cast<float>(std::clamp(100.0 - w.usedPercent, 0.0, 100.0) / 100)
                                : 0;
        };
        if (windows.five && windows.week) {
            arc(*windows.five, -168, 156);
            arc(*windows.week, 168, -156);
        } else if (const auto* single = windows.single()) {
            arc(*single, -212, 244);
        }
        const float inset = (gauge.w - icon) / 2;
        add(providerMark(provider), {gauge.x + inset, gauge.y + inset, icon, icon});
    }
    void normal() {
        out.width = 180;
        clipped = true;
        float y = 27;
        for (size_t i = 0; i < cfg.rows.size(); ++i) {
            if (i > 0) {
                box({13, y + 5, 154, 1}, Ink::Divider);
                y += 11;
            }
            const auto& row = cfg.rows[i];
            const bool ag = row.account.provider == ProviderKind::Antigravity;
            const auto windows = primaryWindows(row);
            const float top = y;
            gaugeIcon(row.account.provider, windows, {13, y, 38, 38}, 4, 16);
            if (windows.five && windows.week) {
                radialValue(*windows.five, L"5h", 62, y);
                radialValue(*windows.week, L"Wk", 62, y + 19);
            } else if (const auto* single = windows.single()) {
                radialValue(*single,
                            windows.five   ? L"5h"
                            : windows.week ? L"Wk"
                                           : period(single->name),
                            62, y + 9.5f);
            } else {
                std::wstring status;
                if (ag && !row.quota.windows.empty())
                    status = L"Gemini unavailable";
                else if (row.quota.fetchedEpoch || !row.quota.error.empty())
                    status = L"Quota unavailable";
                else
                    status = L"Loading…";
                text({62, y, 106, 38}, std::move(status), 11, Ink::SecondaryText);
            }
            y += 38;
            if (ag) {
                bool first = true;
                for (const auto& w : row.quota.windows) {
                    if (!w.name.starts_with("Claude/GPT")) continue;
                    if (first) text({15, y, 64, 19}, L"Claude/GPT", 11, Ink::SecondaryText, true);
                    const auto space = w.name.find(' ');
                    radialValue(w, space != w.name.npos ? period(w.name.substr(space + 1)) : L"", 79, y);
                    first = false;
                    y += 19;
                }
            }
            region({0, top, out.width, y - top}, Action::Detail, formatAccountTooltip(row, v.now),
                   static_cast<int>(i));
        }
        if (cfg.rows.empty()) {
            text({13, y, 154, 28}, L"Add an account in Settings", 12, Ink::SecondaryText);
            y += 28;
        }
        vertical(25, y + 11);
        clipped = false;
        if (v.hovered) {
            control({102, 4, 22, 21}, Mark::Refresh, Action::Refresh, L"Refresh");
            control({124, 4, 22, 21}, Mark::Collapse, Action::ToggleCompact, L"Compact");
            control({146, 4, 22, 21}, Mark::Gear, Action::Settings, L"Settings");
        }
    }
    void compact() {
        constexpr float pitch = 67;
        const float content = cfg.rows.empty() ? 80.0f : pitch * static_cast<float>(cfg.rows.size());
        out.width = std::min(content + 34, std::max(101.0f, v.maxWidth));
        out.height = 42;
        out.cornerRadius = out.height / 2;
        out.viewport = {9, 0, out.width - 34, out.height};
        out.maxScroll = content - out.viewport.w;
        out.scroll = std::clamp(v.scroll, 0.0f, out.maxScroll);
        clipped = true;
        float x = 9 - out.scroll;
        for (size_t i = 0; i < cfg.rows.size() && x < out.width - 25; ++i, x += pitch) {
            if (x + pitch <= out.viewport.x) continue;
            const auto& row = cfg.rows[i];
            const auto windows = primaryWindows(row);
            gaugeIcon(row.account.provider, windows, {x, 8, 26, 26}, 2.8f, 13);
            const Rect value{x + 31, 0, 34, out.height};
            if (const auto* primary = windows.week ? windows.week : windows.single())
                quotaPercent(value, *primary, Align::Left, 13);
            else
                text(value, L"—", 12, Ink::SecondaryText);
            region({x, 0, pitch, out.height}, Action::Detail, formatAccountTooltip(row, v.now),
                   static_cast<int>(i));
        }
        if (cfg.rows.empty()) text({x, 0, 80, out.height}, L"No accounts", 11, Ink::SecondaryText);
        clipped = false;
        control({out.width - 25, 0, 22, out.height}, Mark::Expand, Action::ToggleCompact, L"Expand");
    }
};
} // namespace

std::wstring formatAccountTooltip(const AccountRow& row, int64_t now) {
    const auto provider = utf8ToWide(providerName(row.account.provider));
    auto tip = row.quota.email.empty() ? provider : utf8ToWide(row.quota.email) + L" · " + provider;
    if (row.quota.email.empty() && !row.account.profileDir.empty())
        tip += L" · " + fileName(row.account.profileDir);
    const auto& quota = row.quota;
    if (!quota.tier.empty()) tip += L" · " + utf8ToWide(quota.tier);
    if (row.account.provider == ProviderKind::Codex && quota.savedResets >= 0) {
        tip += L"\n" + std::to_wstring(quota.savedResets) +
               (quota.savedResets == 1 ? L" saved reset" : L" saved resets");
        const wchar_t* separator = L" · exp. ";
        for (const auto expiry : quota.resetExpiries) {
            auto date = timeText(expiry, L"%b %#d");
            if (date.empty()) continue;
            tip += separator + date;
            separator = L", ";
        }
    }
    for (const auto& window : quota.windows) {
        auto label = utf8ToWide(window.name);
        const auto week = label.find(L"Week");
        if (week != label.npos && (label.substr(week) == L"Week" || label.substr(week) == L"Weekly"))
            label.replace(week, label.npos, L"7d");
        else if (label.ends_with(L"Wk"))
            label.replace(label.size() - 2, 2, L"7d");
        tip += L"\n" + label + L" · " + percent(window) + L" remaining";
        if (auto reset = timeText(window.resetEpoch); !reset.empty()) tip += L" · Resets " + reset + L" (local)";
        if (const auto countdown = formatCountdown(window.resetEpoch, now); !countdown.empty())
            tip += L" · " + (countdown == L"due" ? countdown : L"in " + countdown);
    }
    if (!quota.windows.empty() && isQuotaStale(quota, now)) {
        tip += L"\nCached quota";
        if (const auto fetched = timeText(quota.fetchedEpoch); !fetched.empty()) tip += L" · " + fetched;
    }
    if (!quota.error.empty()) tip += L"\n" + utf8ToWide(quota.error);
    return tip;
}

std::array<MenuItem, 6> buildWidgetContextMenu(bool compact) {
    return {{{Action::Refresh, L"Refresh"},
             {Action::ToggleCompact, L"Compact mode", compact},
             {Action::Settings, L"Settings"},
             {Action::Surface, nullptr},
             {Action::Hide, L"Hide"},
             {Action::Quit, L"Quit"}}};
}

Layout makeLayout(const AppConfig& config, const View& view) {
    if (view.face == Face::Settings) return makeSettingsLayout(config, view);
    GadgetBuilder builder(config, view);
    if (config.compact)
        builder.compact();
    else
        builder.normal();
    return std::move(builder.out);
}

} // namespace qg
