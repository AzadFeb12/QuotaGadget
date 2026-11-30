#include "Layout.h"
#include <algorithm>
#include <stdexcept>

namespace {
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
bool hasAction(const Layout& l, Action a) {
    return std::any_of(l.regions.begin(),l.regions.end(),[&](const Region& r) { return r.hit.action == a; });
}
}
void layoutTests() {
    Config cfg;
    Quota q;
    q.email="studio@example.com"; q.tier="Pro"; q.windows={{"5h",78,36000},{"Week",12,86400}};
    q.resets=2; q.expiries={86700}; q.fetched=35000;
    cfg.rows.push_back({{Provider::Codex,{}},q});
    Quota ag;
    ag.windows={{"Gemini 5h",10,37000},{"Claude/GPT Week",88,86400}}; ag.fetched=35000;
    cfg.rows.push_back({{Provider::Antigravity,{}},ag});
    View view; view.now=35000;
    view.face=Face::Settings;
    auto layout=makeLayout(cfg,view);
    require(layout.width==286,"Settings retains its 286 DIP width");
    require(layout.hit(250,88).action==Action::Remove && layout.hit(27,88).action==Action::Account,"remove precedes row hit");
    require(layout.hit(27,88).index==0 && layout.hit(27,128).index==1 &&
        layout.cards.size()==2 && layout.cards[1].y-layout.cards[0].y==Reorder::pitch,
        "Settings exposes consecutive resting slots in config order");
    require(layout.hit(253,300).action!=Action::Remove &&
        hasAction(layout,Action::AlwaysOnTop) && hasAction(layout,Action::StartWithWindows) &&
        hasAction(layout,Action::ThemeAuto) && hasAction(layout,Action::ThemeDark) && hasAction(layout,Action::ThemeLight),
        "Settings prefers distinct control hit regions");
    require(std::none_of(layout.items.begin(),layout.items.end(),[](const Item& i) {
        return i.text==L"Skin" || i.text==L"Card" || i.text==L"Radial";
    }) && !hasAction(layout,Action::ToggleCompact), "Settings shows only current preferences");
    require(!layout.togglesOnDoubleClick(40,21,view.face),"Settings ignores gadget double-click");
    require(!hasAction(layout,Action::AddAntigravity) && hasAction(layout,Action::AddClaude),"singleton add availability");
    view.reorder.begin(cfg.rows.size(),0);
    view.reorder.move(53,17,1000);
    layout=makeLayout(cfg,view);
    const auto lifted=std::find_if(layout.items.begin(),layout.items.end(),[](const Item& i) {return i.mark==Mark::Shadow;});
    const auto sibling=std::find_if(layout.items.begin(),layout.items.end(),[](const Item& i) {return i.mark==Mark::Antigravity;});
    require(lifted!=layout.items.end() && sibling<lifted && lifted->rect.y==layout.cards[0].y+36 &&
        layout.hit(27,layout.cards[1].y+8).index==0, "lifted row follows pointer and paints and hits above its sibling");
    view.reorder.finish(false,1000);
    view.reorder.advance(1140);
    view.signingIn=true; view.maxHeight=190; view.scroll=9999;
    layout=makeLayout(cfg,view);
    require(layout.height==190 && layout.scroll==layout.maxScroll && layout.maxScroll>0,"scroll bound");
    require(hasAction(layout,Action::Cancel) && !hasAction(layout,Action::AddCodex),"sign-in cancellation target");
    require(layout.hit(245,23).action==Action::Done && layout.hit(246,layout.height-24).action==Action::Quit,
        "scrolled viewport keeps header and footer accessible");
    view.face=Face::Gadget;
    view.now+=901;
    cfg.rows[0].quota.email="あおい・ソフトウェア開発チーム・国際アカウント@example.com";
    view.scroll=0;
    view.maxHeight=960;
    layout=makeLayout(cfg,view);
    const auto tip=layout.hit(25,46).tip;
    require(tip.starts_with(wide(cfg.rows[0].quota.email)+L" · Pro"),
        "full Unicode identity and tier are present");
    require(tip.find(L"2 saved resets · exp. ")!=tip.npos &&
        tip.find(L"22% remaining · Resets ")!=tip.npos && tip.find(L"(local)")!=tip.npos,
        "saved reset history and exact local times are present");
    require(tip.find(L"Cached quota")!=tip.npos,"stale data is identified in the account tooltip");
}
