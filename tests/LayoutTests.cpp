#include "ui/Layout.h"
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

void floatingToolbar(const AppConfig& config, View view) {
    constexpr int cardTop = 520, band = static_cast<int>(normalHoverBand);
    require(normalHoverBelow(cardTop, cardTop - band + 1, band) &&
                !normalHoverBelow(cardTop, cardTop - band, band) && !normalHoverBelow(cardTop, -500, band) &&
                normalHoverBelow(-700, -700, 52),
            "flip below when the toolbar would cross the monitor work area, including negative origins");
    const auto idle = makeLayout(config, view);
    require(idle.surfaceRect.x == 0 && idle.surfaceRect.y == 0 && idle.surfaceRect.w == 156 &&
                idle.surfaceRect.h == idle.height && idle.hoverTopInset == 0 && idle.hoverRect.w == 0,
            "idle window matches the radial card");
    view.hovered = true;
    for (bool below : {false, true}) {
        view.hoverBelow = below;
        const auto hovered = makeLayout(config, view);
        const auto& card = hovered.surfaceRect;
        const auto windowY = cardTop - hovered.hoverTopInset;
        const auto contentTop = windowY + hovered.hoverTopInset;
        require(hovered.hoverTopInset == (below ? 0 : normalHoverBand) &&
                    hovered.height == idle.height + normalHoverBand && card.x == idle.surfaceRect.x &&
                    card.w == idle.surfaceRect.w && card.h == idle.surfaceRect.h &&
                    windowY + card.y == cardTop && windowY + card.y + card.h == cardTop + idle.surfaceRect.h,
                "card surface and bottom edge stay exactly at rest");
        for (size_t i = 0; i < idle.items.size(); ++i) {
            const auto& a = idle.items[i];
            const auto& b = hovered.items.at(i);
            require(a.mark == b.mark && a.text == b.text && a.rect.x == b.rect.x &&
                        contentTop + b.rect.y == cardTop + a.rect.y && a.rect.w == b.rect.w &&
                        a.rect.h == b.rect.h && b.clipped,
                    "every ring, label, and divider stays exactly at rest");
        }
        for (size_t i = 0; i < idle.regions.size(); ++i) {
            const auto& a = idle.regions[i];
            const auto& b = hovered.regions.at(i);
            require(a.hit.index == b.hit.index && contentTop + b.rect.y == cardTop + a.rect.y &&
                        hovered.hit(27, hovered.hoverTopInset + b.rect.y + 1).index == a.hit.index,
                    "every account hit region stays exactly at rest");
        }
        const float pillY = below ? card.h + 4 : 0;
        const auto& pill = hovered.items.at(idle.items.size());
        require(pill.mark == Mark::Box && pill.ink == Ink::Glass && pill.radius == 11 && pill.rect.x == 80 &&
                    pill.rect.y == pillY && pill.rect.w == 76 && pill.rect.h == 22,
                "pill uses the card glass with a four-DIP gap");
        require(hovered.hit(96, pillY + 11).action == Action::Refresh &&
                    hovered.hit(118, pillY + 11).action == Action::ToggleCompact &&
                    hovered.hit(140, pillY + 11).action == Action::Settings,
                "all three controls accept hits on both sides of the card");
        const float gapY = below ? card.h + 2 : 24;
        require(hovered.acceptsPointer(118, gapY) && hovered.acceptsPointer(118, pillY + 11) &&
                    !hovered.acceptsPointer(79, pillY + 11) &&
                    hovered.hit(79, pillY + 11).action == Action::Surface &&
                    !hovered.togglesOnDoubleClick(118, gapY, Face::Gadget),
                "the bridge receives pointer input and the empty band passes it through");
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
    floatingToolbar(cfg, view);
}

} // namespace qg::test
