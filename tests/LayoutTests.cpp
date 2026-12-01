#include "ui/HoverBarWindow.h"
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

void hoverBarLayoutTests() {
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
    for (bool below : {false, true}) {
        const auto bar = makeHoverBarLayout(below, below, 57, Action::ToggleCompact);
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
    require(layout.hit(253, 300).action != Action::Remove && hasAction(layout, Action::AlwaysOnTop) &&
                hasAction(layout, Action::StartWithWindows) && hasAction(layout, Action::ThemeAuto) &&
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
    hoverBarLayoutTests();
}

} // namespace qg::test
