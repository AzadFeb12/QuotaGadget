#include "LayoutBuilder.h"
#include "core/Scheduler.h"
#include <cmath>
#include <ctime>

namespace qg {

bool Rect::contains(float px, float py) const {
    return px >= x && py >= y && px < x + w && py < y + h;
}

Hit Layout::hit(float x, float y) const {
    for (auto it = regions.rbegin(); it != regions.rend(); ++it) {
        if ((!it->clipped || viewport.contains(x, y)) && it->rect.contains(x, y))
            return it->hit;
    }
    return {};
}

bool Layout::togglesOnDoubleClick(float x, float y, Face face) const {
    if (face != Face::Gadget || !Rect{0, 0, width, height}.contains(x, y)) return false;
    const auto action = hit(x, y).action;
    return action == Action::Surface || action == Action::Detail;
}

namespace {
std::tm localTime(int64_t epoch) {
    std::tm local{};
#ifdef _WIN32
    if (epoch > 0) localtime_s(&local, &epoch);
#else
    const time_t seconds = epoch;
    if (epoch > 0) localtime_r(&seconds, &local);
#endif
    return local;
}
std::wstring timeText(const std::tm& time, const wchar_t* format) {
    wchar_t buffer[32]{};
    if (time.tm_mday) std::wcsftime(buffer, std::size(buffer), format, &time);
    return buffer;
}
std::wstring dateText(const std::tm& time) {
    auto date = timeText(time, L"%b");
    if (!date.empty()) {
        date += L' ';
        appendNumber(date, time.tm_mday);
    }
    return date;
}
std::wstring percent(const QuotaWindow& window) {
    auto label = wideNumber(remainingPercent(window));
    label += L'%';
    return label;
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
        if (row.account.provider == ProviderKind::Antigravity && quotaPool(window.name) != "Gemini") continue;
        if (quotaPeriod(window.name) == QuotaPeriod::FiveHour)
            result.five = &window;
        else if (quotaPeriod(window.name) == QuotaPeriod::Weekly)
            result.week = &window;
        else if (!result.other)
            result.other = &window;
    }
    return result;
}
struct GadgetBuilder : Builder {
    const AppConfig& cfg;
    const View& v;
    GadgetBuilder(const AppConfig& config, const View& view) : Builder(view.light), cfg(config), v(view) {}
    void quotaPercent(Rect r, const QuotaWindow& w, Align align, float size = 12) {
        auto& pct = text(r, percent(w), size, Ink::Primary, true, align);
        pct.mono = true;
        pct.rgb = quotaGradient(v.light, static_cast<float>(remainingPercent(w)) / 100);
    }
    void radialValue(const QuotaWindow& w, std::wstring_view label, float y) {
        text({52, y, 18, 19}, label, 11, Ink::SecondaryText).mono = true;
        quotaPercent({73, y, 31, 19}, w, Align::Right);
        text({107, y, 38, 19}, formatCountdown(w.resetEpoch, v.now), 11, Ink::SecondaryText, false, Align::Right)
            .mono = true;
    }
    void gaugeIcon(ProviderKind provider, const PrimaryWindows& windows, Rect gauge, float stroke, float icon,
                   int savedResets) {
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
        if (savedResets > 0) resetBadge(gauge, savedResets);
    }
    void resetBadge(Rect gauge, int count) {
        struct Style {
            float right, bottom, height, overflowWidth, fontSize;
        };
        // The halo ends at the adjacent text column in each mode.
        static constexpr Style styles[]{{39.5f, 39.5f, 14, 6, 9}, {27.5f, 28, 12, 5, 8}};
        const bool compact = gauge.w == 26;
        const auto& style = styles[compact];
        const bool capped = count > 9;
        const float radius = style.height / 2;
        const float width = style.height + (capped ? style.overflowWidth : 0);
        const float right = gauge.x + style.right;
        const Rect pill{right - width, gauge.y + style.bottom - style.height, width, style.height};
        const Rect halo{pill.x - 1.5f, pill.y - 1.5f, pill.w + 3, pill.h + 3};
        if (compact && (halo.x < out.viewport.x || right + 1.5f > out.viewport.x + out.viewport.w)) return;
        box(halo, Ink::Glass, radius + 1.5f);
        auto& fill = add(Mark::Box, pill, Ink::Accent, radius);
        if (v.light) fill.rgb = 0x2563eb;
        static constexpr wchar_t digits[] = L"0123456789+";
        const std::wstring_view label{digits + (capped ? 9 : count), capped ? 2u : 1u};
        text(pill, label, style.fontSize, v.light ? Ink::White : Ink::DarkInk, true, Align::Center).mono = true;
    }
    void normal() {
        out.width = 156;
        clipped = true;
        constexpr float firstRow = 12.0f;
        float y = firstRow;
        for (size_t i = 0; i < cfg.rows.size(); ++i) {
            if (i > 0) {
                box({11, y + 5, 134, 1}, Ink::Divider);
                y += 11;
            }
            const auto& row = cfg.rows[i];
            const bool ag = row.account.provider == ProviderKind::Antigravity;
            const auto windows = primaryWindows(row);
            const float top = y;
            const bool hovered = static_cast<int>(i) == v.hoveredRow;
            const auto highlight = out.items.size();
            if (hovered) box({5, top - 4, out.width - 10, 0}, Ink::Tonal, 9);
            gaugeIcon(row.account.provider, windows, {11, y, 38, 38}, 4, 16, row.quota.savedResets);
            if (windows.five && windows.week) {
                radialValue(*windows.five, L"5h", y);
                radialValue(*windows.week, L"Wk", y + 19);
            } else if (const auto* single = windows.single()) {
                radialValue(*single,
                            windows.five   ? std::wstring_view{L"5h"}
                            : windows.week ? std::wstring_view{L"Wk"}
                                           : quotaWindowLabel(single->name),
                            y + 9.5f);
            } else {
                std::wstring_view status;
                if (ag && !row.quota.windows.empty())
                    status = L"Gemini unavailable";
                else if (row.quota.fetchedEpoch || !row.quota.error.empty())
                    status = L"Quota unavailable";
                else
                    status = L"Loading…";
                text({52, y, 93, 38}, status, 11, Ink::SecondaryText);
            }
            y += 38;
            if (ag) {
                bool first = true;
                forEachQuotaWindow(row.quota, [&](const QuotaWindow& w) {
                    if (quotaPool(w.name) != "Claude") return;
                    if (first) {
                        y += 4;
                        text({11, y, 40, 19}, L"Claude", 11, Ink::SecondaryText, true);
                    }
                    const auto kind = quotaPeriod(w.name);
                    radialValue(w,
                                kind == QuotaPeriod::FiveHour ? L"5h"
                                : kind == QuotaPeriod::Weekly ? L"Wk"
                                                              : L"",
                                y);
                    first = false;
                    y += 19;
                });
            }
            if (hovered) out.items[highlight].rect.h = y - top + 8;
            const float hitTop = i == 0 ? top : top - 5.5f;
            const float hitBottom = i + 1 == cfg.rows.size() ? y : y + 5.5f;
            region({0, hitTop, out.width, hitBottom - hitTop}, Action::Detail, {}, static_cast<int>(i));
        }
        if (cfg.rows.empty()) {
            text({11, y, 134, 28}, L"Add an account in Settings", 11, Ink::SecondaryText);
            y += 28;
        }
        vertical(firstRow - 4, y + 12, v);
    }
    void compact() {
        constexpr float pitch = 61;
        const float content = cfg.rows.empty() ? 80.0f : pitch * static_cast<float>(cfg.rows.size());
        out.width = std::min(content + 34, std::max(95.0f, v.maxWidth));
        out.height = 40;
        out.cornerRadius = out.height / 2;
        out.viewport = {6, 0, out.width - 31, out.height};
        out.maxScroll = content - (out.width - 34);
        out.scroll = std::clamp(v.scroll, 0.0f, out.maxScroll);
        clipped = true;
        float x = 9 - out.scroll;
        for (size_t i = 0; i < cfg.rows.size() && x < out.width - 25; ++i, x += pitch) {
            if (x + pitch <= out.viewport.x) continue;
            const auto& row = cfg.rows[i];
            const auto windows = primaryWindows(row);
            if (static_cast<int>(i) == v.hoveredRow) box({x - 3, 4, pitch - 2, 32}, Ink::Tonal, 14);
            gaugeIcon(row.account.provider, windows, {x, 7, 26, 26}, 2.8f, 13, row.quota.savedResets);
            const Rect value{x + 29, 0, 32, out.height};
            if (const auto* primary = windows.week ? windows.week : windows.single())
                quotaPercent(value, *primary, Align::Left, 13);
            else
                text(value, L"—", 12, Ink::SecondaryText);
            region({x, 0, pitch, out.height}, Action::Detail, {}, static_cast<int>(i));
        }
        if (cfg.rows.empty()) text({x, 0, 80, out.height}, L"No accounts", 11, Ink::SecondaryText);
        clipped = false;
        control({out.width - 25, 0, 22, out.height}, Mark::Expand, Action::ToggleCompact, L"Expand");
    }
};
} // namespace

std::wstring quotaWindowLabel(std::string_view name) {
    const auto pool = quotaPool(name);
    const auto period = quotaPeriod(name);
    if (period == QuotaPeriod::Other) {
        if (name.starts_with("Claude/GPT")) {
            std::wstring legacy = L"Claude";
            legacy += utf8ToWide(name.substr(10));
            return legacy;
        }
        return utf8ToWide(name);
    }
    const auto label = period == QuotaPeriod::FiveHour ? L"5h" : L"Wk";
    const auto split = name.rfind(' ');
    if (split == name.npos) return label;
    auto result = utf8ToWide(pool.empty() ? name.substr(0, split) : pool);
    result += L' ';
    result += label;
    return result;
}

std::wstring formatAccountTooltip(const AccountRow& row, int64_t now) {
    auto tip = utf8ToWide(providerName(row.account.provider));
    const auto& quota = row.quota;
    if (!quota.tier.empty()) {
        tip += L" · ";
        tip += utf8ToWide(quota.tier);
    }
    if (!quota.email.empty() || !row.account.profileDir.empty()) {
        tip += L'\n';
        tip += quota.email.empty() ? row.account.profileDir : utf8ToWide(quota.email);
    }
    const auto today = localTime(now);
    forEachQuotaWindow(quota, [&](const QuotaWindow& window) {
        tip += L'\n';
        tip += quotaWindowLabel(window.name);
        tip += L" · ";
        tip += percent(window);
        const auto countdown = formatCountdown(window.resetEpoch, now);
        if (countdown.empty()) return;
        tip += L" · ";
        if (countdown != L"due") tip += L"in ";
        tip += countdown;
        const auto reset = localTime(window.resetEpoch);
        const bool sameDay = reset.tm_year == today.tm_year && reset.tm_yday == today.tm_yday;
        const auto stamp = timeText(reset, L"%H:%M");
        if (!stamp.empty()) {
            tip += L" (";
            if (!sameDay) {
                const auto date = dateText(reset);
                if (!date.empty()) {
                    tip += date;
                    tip += L' ';
                }
            }
            tip += stamp;
            tip += L')';
        }
    });
    if (quota.savedResets > 0 || (quota.savedResets == 0 && row.account.provider == ProviderKind::Codex)) {
        tip += L'\n';
        appendNumber(tip, quota.savedResets);
        tip += quota.savedResets == 1 ? L" saved reset" : L" saved resets";
        const wchar_t* separator = L" · exp. ";
        for (const auto expiry : quota.resetExpiries) {
            const auto date = dateText(localTime(expiry));
            if (date.empty()) continue;
            tip += separator;
            tip += date;
            separator = L", ";
        }
    }
    if (!quota.windows.empty() && isQuotaStale(quota, now)) tip += L"\nCached quota";
    if (!quota.error.empty()) {
        tip += L'\n';
        tip += utf8ToWide(quota.error);
    }
    return tip;
}

std::wstring formatTraySummary(const std::vector<AccountRow>& rows, int64_t now) {
    std::wstring result = L"Quota";
    for (size_t i = 0; i < rows.size() && result.size() < 127; ++i) {
        const auto& row = rows[i];
        result += L'\n';
        result += utf8ToWide(shortAccountLabel(rows, i));
        result += L' ';
        if (row.quota.windows.empty()) {
            result += L"—";
            continue;
        }
        int64_t next = 0;
        forEachQuotaWindow(row.quota, [&](const QuotaWindow& w) {
            result += quotaWindowLabel(w.name);
            result += L' ';
            appendNumber(result, remainingPercent(w));
            result += L"% ";
            if (w.resetEpoch > now && (!next || w.resetEpoch < next)) next = w.resetEpoch;
        });
        if (next) {
            const auto stamp = timeText(localTime(next), L"%a %H:%M");
            if (!stamp.empty()) {
                result += L"· ";
                result += stamp;
            }
        }
    }
    if (result.size() > 127) result.resize(127);
    return result;
}

MenuItems buildTrayContextMenu(bool visible, bool compact) {
    return {{{Action::Refresh, L"Refresh"},
             {Action::ToggleCompact, L"Compact mode", compact},
             {Action::Settings, L"Settings"},
             {Action::Surface, nullptr},
             {visible ? Action::Hide : Action::Show, visible ? L"Hide gadget" : L"Show gadget"},
             {Action::Quit, L"Quit", false, true}}};
}

MenuItems buildWidgetContextMenu(bool compact) {
    return buildTrayContextMenu(true, compact);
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
