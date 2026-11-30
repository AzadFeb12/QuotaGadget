#pragma once
#include "Layout.h"
#include <algorithm>

namespace qg {

inline Mark providerMark(ProviderKind p) {
    if (p == ProviderKind::Codex) return Mark::Codex;
    return p == ProviderKind::Claude ? Mark::Claude : Mark::Antigravity;
}
struct Builder {
    const AppConfig& cfg;
    const View& v;
    Layout out;
    bool clipped = false;
    explicit Builder(const AppConfig& config, const View& view) : cfg(config), v(view) { out.light = v.light; }
    Item& add(Mark mark, Rect r, Ink ink = Ink::Primary, float radius = 0) {
        auto& e = out.items.emplace_back();
        e.mark = mark;
        e.rect = r;
        e.ink = ink;
        e.radius = radius;
        e.clipped = clipped;
        return e;
    }
    void box(Rect r, Ink ink, float radius = 0) { add(Mark::Box, r, ink, radius); }
    Item& text(Rect r, std::wstring value, float size = 12, Ink ink = Ink::Primary, bool bold = false,
               Align align = Align::Left) {
        auto& e = add(Mark::Text, r, ink);
        e.text = std::move(value);
        e.size = size;
        e.bold = bold;
        e.align = align;
        return e;
    }
    void region(Rect r, Action action, std::wstring tip = {}, int i = -1) {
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
        for (auto& e : out.items)
            if (e.clipped) e.rect.y -= out.scroll;
        for (auto& r : out.regions)
            if (r.clipped) r.rect.y -= out.scroll;
        for (auto& c : out.cards) c.y -= out.scroll;
    }
};

} // namespace qg
