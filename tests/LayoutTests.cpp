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
    auto layout=makeLayout(cfg,view);
    require(layout.hit(231,21).action==Action::Refresh && layout.hit(259,21).action==Action::Settings,
        "quota header hit targets");
    require(layout.hit(218,21).action==Action::Surface && std::count_if(layout.regions.begin(),layout.regions.end(),
        [](const Region& r) { return !r.clipped; })==2, "Card has exactly two header buttons");
    require(layout.skinOnDoubleClick(40,21,cfg.skin,view.face)==Skin::Radial &&
        !layout.skinOnDoubleClick(231,21,cfg.skin,view.face) &&
        !layout.skinOnDoubleClick(259,21,cfg.skin,view.face) &&
        !layout.skinOnDoubleClick(49,60,cfg.skin,view.face),
        "only the Card header surface switches skins on double-click");
    require(layout.hit(49,60).tip==L"studio@example.com" && layout.hit(49,60).action==Action::Detail &&
        !hasAction(layout, Action::Account), "account label exposes identity without capturing reorder");
    require(layout.hit(248,65).tip.find(L"Expires ")!=std::wstring::npos,"credit expiry tooltip");
    require(layout.hit(83,90).tip.find(L"22% remaining\nResets ")!=std::wstring::npos,"quota reset tooltip");
    require(layout.cards.empty() && std::count_if(layout.items.begin(),layout.items.end(),[](const Item& i) {
        return i.mark==Mark::Box && i.ink==Ink::Divider && (i.rect.h==1 || i.rect.w==1);
    })==2, "Card separates the two accounts and the two pool columns with hairlines");
    view.face=Face::Settings;
    layout=makeLayout(cfg,view);
    require(layout.hit(250,88).action==Action::Remove && layout.hit(27,88).action==Action::Account,"remove precedes row hit");
    require(layout.hit(27,88).index==0 && layout.hit(27,128).index==1 &&
        layout.cards.size()==2 && layout.cards[1].y-layout.cards[0].y==Reorder::pitch,
        "Settings exposes consecutive resting slots in config order");
    require(layout.hit(253,300).action!=Action::Remove &&
        hasAction(layout,Action::AlwaysOnTop) && hasAction(layout,Action::StartWithWindows) &&
        hasAction(layout,Action::SkinCard) && hasAction(layout,Action::SkinRadial) &&
        hasAction(layout,Action::ThemeAuto) && hasAction(layout,Action::ThemeDark) && hasAction(layout,Action::ThemeLight),
        "Settings prefers distinct control hit regions");
    const auto skinLabel=std::find_if(layout.items.begin(),layout.items.end(),[](const Item& i) {return i.text==L"Skin";});
    require(skinLabel!=layout.items.end(),"Settings labels the Skin row");
    const float skinY=skinLabel->rect.y+skinLabel->rect.h/2;
    require(layout.hit(140,skinY).action==Action::SkinCard && layout.hit(220,skinY).action==Action::SkinRadial &&
        std::count_if(layout.regions.begin(),layout.regions.end(),[&](const Region& r) {
            return r.rect.contains(r.rect.x,skinY);
        })==2, "Skin has exactly two buttons");
    require(!layout.skinOnDoubleClick(40,21,cfg.skin,view.face),"Settings does not switch skins on double-click");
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
    layout=makeLayout(cfg,view);
    require(layout.hit(53,64).tip.starts_with(wide(cfg.rows[0].quota.email)),
        "full Unicode identity remains available when label is clipped");
    require(std::any_of(layout.items.begin(),layout.items.end(),[](const Item& i){return i.text==L"Cached quota";}),
        "stale account shows cached status");
}
