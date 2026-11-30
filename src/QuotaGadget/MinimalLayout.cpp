#include "MinimalLayout.h"
#include "Renderer.h"
#include <algorithm>
#include <cmath>

namespace {
constexpr float padLeft = 9, padRight = 11, padY = 9, gauge = 38, groupGap = 10;
// One column accommodates an 11-DIP tabular glyph in Cascadia Mono or Consolas.
constexpr float cell = 7, textX = padLeft + gauge + 7;
constexpr float percentX = textX + 2 * cell + 7, percentWidth = 4 * cell + 2;
constexpr float resetX = percentX + percentWidth + 7;

std::wstring countdown(int64_t reset, int64_t now) {
    if (reset <= 0) return {};
    if (reset <= now) return L"due";
    const auto seconds = reset - now;
    if (seconds < 60) return L"<1m";
    const auto minutes = seconds / 60, hours = minutes / 60;
    auto pair = [](int64_t n) { return (n < 10 ? L"0" : L"") + std::to_wstring(n); };
    if (hours >= 24) return std::to_wstring(hours / 24) + L"d" + pair(hours % 24) + L"h";
    if (hours) return std::to_wstring(hours) + L"h" + pair(minutes % 60) + L"m";
    return std::to_wstring(minutes) + L"m";
}
Item& add(Layout& layout, Mark mark, Rect rect) {
    auto& item = layout.items.emplace_back();
    item.mark = mark;
    item.rect = rect;
    item.ink = Ink::Primary;
    return item;
}
Item& label(Layout& layout, Rect rect, std::wstring value, Align align, bool mono = false) {
    auto& item = add(layout, Mark::Text, rect);
    item.text = std::move(value);
    item.ink = Ink::SecondaryText;
    item.align = align;
    item.size = 11;
    item.mono = mono;
    return item;
}
void metric(Layout& layout, const Window& w, std::wstring period, int64_t now,
            float rowY, float labelY, float start, float sweep) {
    const float fraction = std::isfinite(w.used) ?
        static_cast<float>(std::clamp(100.0 - w.used, 0.0, 100.0) / 100.0) : 0;
    auto& arc = add(layout, Mark::Arc, {padLeft,rowY,gauge,gauge});
    arc.radius = 17; arc.size = 3.8f; arc.angle = start; arc.sweep = sweep; arc.fraction = fraction;
    if (!period.empty()) label(layout, {textX,labelY,2*cell+2,19}, std::move(period), Align::Left, true);
    auto& percent = label(layout, {percentX,labelY,percentWidth,19},
        std::to_wstring(std::lround(100 * fraction)) + L"%", Align::Right, true);
    percent.bold = true;
    percent.rgb = quotaGradient(layout.light, fraction);
    auto reset = countdown(w.reset, now);
    // Reserve the widest countdown across rows so all right edges align, including longer periods.
    layout.width = std::max(layout.width, resetX + cell * static_cast<float>(reset.size()) + 2 + padRight);
    label(layout, {resetX,labelY,0,19}, std::move(reset), Align::Right, true);
}
}

Layout makeMinimalLayout(const std::vector<Row>& rows, bool light, int64_t now) {
    Layout layout;
    layout.light = light;
    layout.cornerRadius = 12;
    layout.width = 152;
    float y = padY;
    for (const auto& row : rows) {
        const auto provider = row.account.provider;
        if (provider != Provider::Codex && provider != Provider::Antigravity) continue;
        const Window *five = nullptr, *week = nullptr, *pool = nullptr;
        for (const auto& w : row.quota.windows) {
            if (provider == Provider::Antigravity && !w.name.starts_with("Gemini")) continue;
            if (w.name.ends_with("5h")) { if (!five) five = &w; }
            else if (w.name.ends_with("Week") || w.name.ends_with("Wk")) { if (!week) week = &w; }
            else if (!pool) pool = &w;
        }
        if (y != padY) {
            add(layout, Mark::Box, {padLeft,y+(groupGap-1)/2,0,1}).ink = Ink::Border;
            y += groupGap;
        }
        const bool active = five || week || pool;
        const float height = active ? gauge : 24;
        const float cx = padLeft + (active ? gauge / 2 : 8), cy = y + height / 2;
        if (five && week) {
            metric(layout, *five, L"5h", now, y, y, -168, 156);
            metric(layout, *week, L"Wk", now, y, y+19, 168, -156);
        } else if (active) {
            metric(layout, *(week ? week : five ? five : pool), week ? L"Wk" : five ? L"5h" : L"",
                now, y, y+9.5f, -212, 244);
        } else {
            auto status = row.quota.error.empty() ? (row.quota.windows.empty() && !row.quota.fetched ?
                L"Loading…" : L"Quota unavailable") : wide(row.quota.error);
            label(layout, {cx+14,y,0,height}, std::move(status), Align::Left);
        }
        auto& icon = add(layout, provider == Provider::Codex ? Mark::Codex : Mark::Antigravity, {cx-8,cy-8,16,16});
        if (provider == Provider::Codex) icon.rgb = light ? 0x14171f : 0xf3f5f8;
        y += height;
    }
    if (y == padY) {
        layout.width = 176; layout.height = 40; layout.cornerRadius = 20;
        label(layout, {padLeft,0,layout.width-2*padLeft,layout.height}, L"Waiting for desktop apps…", Align::Center);
    } else {
        layout.height = y + padY;
        for (auto& item : layout.items)
            if (item.rect.w == 0) item.rect.w = layout.width - padRight - item.rect.x;
    }
    return layout;
}
