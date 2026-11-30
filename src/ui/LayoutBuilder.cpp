#include "LayoutBuilder.h"

namespace qg {

Item::Item() = default;
Item::Item(const Item&) = default;
Item::Item(Item&&) noexcept = default;
Item& Item::operator=(const Item&) = default;
Item& Item::operator=(Item&&) noexcept = default;
Item::~Item() = default;

Layout::Layout() = default;
Layout::Layout(Layout&&) noexcept = default;
Layout& Layout::operator=(Layout&&) noexcept = default;
Layout::~Layout() = default;

Mark providerMark(ProviderKind p) {
    if (p == ProviderKind::Codex) return Mark::Codex;
    return p == ProviderKind::Claude ? Mark::Claude : Mark::Antigravity;
}
Builder::Builder(const AppConfig& config, const View& view) : cfg(config), v(view) {
    out.light = v.light;
}
Item& Builder::add(Mark mark, Rect r, Ink ink, float radius) {
    auto& e = out.items.emplace_back();
    e.mark = mark;
    e.rect = r;
    e.ink = ink;
    e.radius = radius;
    e.clipped = clipped;
    return e;
}
void Builder::box(Rect r, Ink ink, float radius) {
    add(Mark::Box, r, ink, radius);
}
Item& Builder::text(Rect r, std::wstring_view value, float size, Ink ink, bool bold, Align align) {
    auto& e = add(Mark::Text, r, ink);
    e.text = value;
    e.size = size;
    e.bold = bold;
    e.align = align;
    return e;
}
void Builder::region(Rect r, Action action, std::wstring_view tip, int i) {
    out.regions.push_back({r, {action, i, tip}, clipped});
}
void Builder::control(Rect r, Mark m, Action a, const wchar_t* tip) {
    add(m, r, Ink::Secondary).angle = m == Mark::Refresh ? v.spin : 0;
    region(r, a, tip);
}
void Builder::chip(Rect r, std::wstring_view name, Ink ink) {
    box(r, Ink::Tonal, r.h / 2);
    text(r, name, 10.5f, ink, true, Align::Center);
}
void Builder::vertical(float clipTop, float contentHeight) {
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

} // namespace qg
