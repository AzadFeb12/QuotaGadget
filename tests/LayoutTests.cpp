#include "ui/OverlayLayout.h"
#ifdef _WIN32
#include "ui/HoverBarWindow.h"
#endif
#include <algorithm>
#include <stdexcept>

namespace qg::test {

namespace {
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
bool hasAction(const Layout& l, Action a) {
    return std::any_of(l.regions.begin(), l.regions.end(), [&](const Region& r) { return r.hit.action == a; });
}

bool sameBounds(Rect a, Rect b) {
    return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}

void savedResetBadgeTests() {
    AppConfig config;
    View view;
    view.now = 1000;
    for (auto provider : {ProviderKind::Codex, ProviderKind::Claude, ProviderKind::Antigravity}) {
        auto& row = config.rows.emplace_back();
        row.account.provider = provider;
        row.quota.windows = {{provider == ProviderKind::Antigravity ? "Gemini Week" : "Week", 0, 86400}};
        row.quota.resetExpiries = {172800, 345600};
        row.quota.savedResets = 0;
        const auto emptyTip = formatAccountTooltip(row, view.now);
        require((emptyTip.find(L"\n0 saved resets") != emptyTip.npos) == (provider == ProviderKind::Codex),
                "only Codex includes a zero saved reset count in the tooltip");
        row.quota.savedResets = 2;
        const auto tip = formatAccountTooltip(row, view.now);
        const auto expiry = tip.find(L"\n2 saved resets · exp. ");
        require(expiry != tip.npos && tip.find(L", ", expiry) != tip.npos,
                "every provider includes the count and both expiry dates in the tooltip");
    }
    for (bool compact : {false, true}) {
        config.compact = compact;
        for (bool light : {false, true}) {
            view.light = light;
            for (auto& row : config.rows) row.quota.savedResets = -1;
            const auto unknown = makeLayout(config, view);
            for (auto& row : config.rows) row.quota.savedResets = 0;
            const auto empty = makeLayout(config, view);
            require(empty.items.size() == unknown.items.size() &&
                        std::none_of(empty.items.begin(), empty.items.end(), [](const Item& item) {
                            return item.ink == Ink::Glass || item.ink == Ink::Accent || item.text == L"0";
                        }),
                    "zero and unknown reset counts leave the rings bare");
            for (int count : {2, 12}) {
                for (auto& row : config.rows) row.quota.savedResets = count;
                const auto layout = makeLayout(config, view);
                require(layout.width == empty.width && layout.height == empty.height &&
                            (compact ? layout.height == 40 : layout.width == 156) &&
                            sameBounds(layout.viewport, empty.viewport) && layout.items.size() == empty.items.size() + 9,
                        "the three badges add only paint marks and preserve gadget dimensions");
                for (size_t i = 0; i < layout.items.size(); ++i) {
                    const auto& fill = layout.items[i];
                    if (fill.ink != Ink::Accent) continue;
                    const auto& icon = layout.items.at(i - 2);
                    const auto& halo = layout.items.at(i - 1);
                    const auto& label = layout.items.at(i + 1);
                    const float h = compact ? 12.0f : 14.0f;
                    const float w = count > 9 ? (compact ? 17.0f : 20.0f) : h;
                    const float right = icon.rect.x + (compact ? 21.0f : 28.5f);
                    const float bottom = icon.rect.y + (compact ? 21.5f : 28.5f);
                    require(fill.mark == Mark::Box && fill.radius == h / 2 &&
                                sameBounds(fill.rect, {right - w, bottom - h, w, h}) &&
                                fill.rgb == (light ? std::optional<uint32_t>{0x2563eb} : std::nullopt) &&
                                halo.mark == Mark::Box && halo.ink == Ink::Glass && halo.radius == h / 2 + 1.5f &&
                                sameBounds(halo.rect, {right - w - 1.5f, bottom - h - 1.5f, w + 3, h + 3}),
                            "badge pill and glass halo fit the bottom-right corner of each ring");
                    require(label.mark == Mark::Text && label.text == (count > 9 ? L"9+" : L"2") &&
                                label.size == (compact ? 8 : 9) && label.bold && label.mono &&
                                label.align == Align::Center && label.ink == (light ? Ink::White : Ink::DarkInk) &&
                                sameBounds(label.rect, fill.rect),
                            "saved reset count is centered in contrasting tabular text and caps at 9+");
                    const auto& next = layout.items.at(i + 2);
                    const auto& clip = layout.viewport;
                    require(halo.rect.x >= clip.x && halo.rect.y >= clip.y && right + 1.5f <= clip.x + clip.w &&
                                bottom + 1.5f <= clip.y + clip.h && right + 1.5f <= next.rect.x &&
                                bottom + 1.5f < icon.rect.y + (compact ? 26.5f : 32.0f),
                            "badges clear the text column, viewport edges and the normal row divider");
                }
                require(std::count_if(layout.items.begin(), layout.items.end(), [](const Item& item) {
                            return item.mark == Mark::Box && item.ink == Ink::Accent;
                        }) == 3,
                        "Codex, Claude and Antigravity each have a badge in both modes");
            }
        }
    }
    view.maxWidth = 95;
    view.scroll = 20;
    const auto partial = makeLayout(config, view);
    require(std::none_of(partial.items.begin(), partial.items.end(), [](const Item& item) {
                return item.ink == Ink::Accent;
            }),
            "a badge intersecting the compact viewport edge is hidden as a unit");
    view.scroll = 9999;
    const auto end = makeLayout(config, view);
    require(std::count_if(end.items.begin(), end.items.end(), [](const Item& item) {
                return item.ink == Ink::Accent;
            }) == 1 && end.hit(25, 21).index == 2,
            "the last compact account shows its complete badge at the scroll limit");
}

void hoverBarLayoutTests() {
#ifdef _WIN32
    constexpr RECT work{-1920, -100, 0, 900};
    const auto above = placeHoverBarRect({-170, -74, -14, 60}, work, 76, 26);
    const RECT expectedAbove{-90, -100, -14, -74};
    require(!above.below && EqualRect(&above.rect, &expectedAbove),
            "the bar fits exactly above the card and shares its right edge");
    const auto flipped = placeHoverBarRect({-170, -75, -14, 60}, work, 76, 26);
    const RECT expectedBelow{-90, 60, -14, 86};
    require(flipped.below && EqualRect(&flipped.rect, &expectedBelow),
            "one pixel less room flips the bar directly below");
    const auto left = placeHoverBarRect({-2020, 10, -1864, 90}, work, 76, 26);
    const auto right = placeHoverBarRect({-140, 10, 16, 90}, work, 76, 26);
    const auto tall = placeHoverBarRect({-312, -100, 0, 892}, work, 152, 52);
    require(left.rect.left == work.left && right.rect.right == work.right &&
                tall.below && tall.rect.bottom == work.bottom,
            "placement clamps both horizontal edges and stays inside a work area with a tall card");
#endif
    for (bool below : {false, true}) {
        const auto bar = makeHoverBarLayout(below, below, false, 57, Action::ToggleCompact);
        const float pillY = below ? 4.0f : 0.0f;
        const auto& pill = bar.items.front();
        require(bar.width == 76 && bar.height == 26 && !bar.glass && bar.light == below &&
                    pill.mark == Mark::Box && pill.ink == Ink::Glass && pill.radius == 11 &&
                    sameBounds(pill.rect, {0, pillY, 76, 22}),
                "the 76 by 26 window leaves four transparent DIPs on the card side of the pill");
        const auto refresh = bar.hit(16, pillY + 11), compact = bar.hit(38, pillY + 11),
                   settings = bar.hit(60, pillY + 11);
        require(refresh.action == Action::Refresh && refresh.tip == L"Refresh" &&
                    compact.action == Action::ToggleCompact && compact.tip == L"Compact" &&
                    settings.action == Action::Settings && settings.tip == L"Settings" &&
                    bar.hit(38, below ? 2.0f : 24.0f).action == Action::Surface,
                "the three controls have labeled hit targets and the touch strip has no action");
        const auto& refreshGlyph = bar.items.at(1);
        const auto& highlight = bar.items.at(2);
        require(bar.items.size() == 5 && refreshGlyph.mark == Mark::Refresh && refreshGlyph.angle == 57 &&
                    highlight.mark == Mark::Box && highlight.ink == (bar.light ? Ink::Tonal : Ink::Elevated) &&
                    highlight.radius == 7 && sameBounds(highlight.rect, {28, pillY + 2, 20, 18}),
                "only the hovered control has a highlight and the refresh glyph uses the live spin angle");
        const auto expandedControl = makeHoverBarLayout(below, below, true, 0);
        require(expandedControl.hit(38, pillY + 11).tip == L"Expand" && expandedControl.items.at(2).mark == Mark::Expand,
                "the compact hover bar offers the expand action");
    }
}
} // namespace
void layoutTests() {
    AppConfig cfg;
    AccountQuota q;
    q.email = "studio@example.com";
    q.tier = "Pro";
    q.windows = {{"5h", 78, 36000}, {"Week", 12, 86400}};
    q.savedResets = 2;
    q.resetExpiries = {86700};
    q.fetchedEpoch = 35000;
    cfg.rows.push_back({{ProviderKind::Codex, {}}, q});
    AccountQuota ag;
    ag.windows = {{"Gemini 5h", 10, 37000}, {"Claude/GPT Week", 88, 86400}};
    ag.fetchedEpoch = 35000;
    cfg.rows.push_back({{ProviderKind::Antigravity, {}}, ag});
    View view;
    view.now = 35000;
    view.face = Face::Settings;
    auto layout = makeLayout(cfg, view);
    require(layout.width == 286, "Settings retains its 286 DIP width");
    require(layout.hit(250, 88).action == Action::Remove && layout.hit(27, 88).action == Action::ReorderAccount,
            "remove precedes row hit");
    require(layout.hit(27, 88).index == 0 && layout.hit(27, 128).index == 1 && layout.cards.size() == 2 &&
                layout.cards[1].y - layout.cards[0].y == ReorderState::pitch,
            "Settings exposes consecutive resting slots in config order");
    require(layout.hit(253, 300).action != Action::Remove &&
#ifdef __APPLE__
                !hasAction(layout, Action::AlwaysOnTop) &&
#else
                hasAction(layout, Action::AlwaysOnTop) &&
#endif
                hasAction(layout, Action::ToggleStartup) && hasAction(layout, Action::ThemeAuto) &&
                hasAction(layout, Action::ThemeDark) && hasAction(layout, Action::ThemeLight),
            "Settings prefers distinct control hit regions");
    require(std::none_of(
                layout.items.begin(), layout.items.end(),
                [](const Item& i) { return i.text == L"Skin" || i.text == L"Card" || i.text == L"Radial"; }) &&
                !hasAction(layout, Action::ToggleCompact),
            "Settings shows only current preferences");
    require(!layout.togglesOnDoubleClick(40, 21, view.face), "Settings ignores gadget double-click");
    require(!hasAction(layout, Action::AddAntigravity) && hasAction(layout, Action::AddClaude),
            "singleton add availability");
    view.reorder.begin(cfg.rows.size(), 0);
    view.reorder.move(53, 17, 1000);
    layout = makeLayout(cfg, view);
    const auto lifted = std::find_if(layout.items.begin(), layout.items.end(),
                                     [](const Item& i) { return i.mark == Mark::Shadow; });
    const auto sibling = std::find_if(layout.items.begin(), layout.items.end(),
                                      [](const Item& i) { return i.mark == Mark::Antigravity; });
    require(lifted != layout.items.end() && sibling < lifted && lifted->rect.y == layout.cards[0].y + 36 &&
                layout.hit(27, layout.cards[1].y + 8).index == 0,
            "lifted row follows pointer and paints and hits above its sibling");
    view.reorder.finish(false, 1000);
    view.reorder.advance(1140);
    view.signingIn = true;
    view.maxHeight = 190;
    view.scroll = 9999;
    layout = makeLayout(cfg, view);
    require(layout.height == 190 && layout.scroll == layout.maxScroll && layout.maxScroll > 0, "scroll bound");
    require(hasAction(layout, Action::Cancel) && !hasAction(layout, Action::AddCodex),
            "sign-in cancellation target");
    require(layout.hit(245, 23).action == Action::Done &&
                layout.hit(246, layout.height - 24).action == Action::Quit,
            "scrolled viewport keeps header and footer accessible");
    view.face = Face::Gadget;
    view.now += 901;
    cfg.rows[0].quota.email = "あおい・ソフトウェア開発チーム・国際アカウント@example.com";
    view.scroll = 0;
    view.maxHeight = 960;
    layout = makeLayout(cfg, view);
    const auto account = layout.hit(25, 46);
    require(account.index == 0 && account.action == Action::Detail, "hover targets the first account");
    const auto tip = formatAccountTooltip(cfg.rows[account.index], view.now);
    require(tip.starts_with(L"Codex · Pro\n" + utf8ToWide(cfg.rows[0].quota.email)),
            "full Unicode identity and tier are present");
    require(tip.find(L"2 saved resets · exp. ") != tip.npos && tip.find(L"5h · 22% · in ") != tip.npos &&
                tip.find(L" (") != tip.npos,
            "saved reset history and exact local times are present");
    require(tip.find(L"Cached quota") != tip.npos, "stale data is identified in the account tooltip");
    savedResetBadgeTests();
    hoverBarLayoutTests();
}

} // namespace qg::test
