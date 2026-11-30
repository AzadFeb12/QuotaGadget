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
    require(layout.hit(203,21).action==Action::Refresh && layout.hit(259,21).action==Action::Settings,
        "quota header hit targets");
    require(layout.hit(215,21).action==Action::Surface,"button boundary");
    require(layout.hit(49,60).tip==L"studio@example.com" && layout.hit(49,60).action==Action::Account,
        "account label exposes full identity and allows drag");
    require(layout.hit(248,65).tip.find(L"Expires ")!=std::wstring::npos,"credit expiry tooltip");
    require(layout.hit(83,90).tip.find(L"22% remaining\nResets ")!=std::wstring::npos,"quota reset tooltip");
    require(layout.dropSlot(0)==0 && layout.dropSlot(layout.cards[1].y)==1 &&
        layout.dropSlot(layout.height)==2,"midpoint insertion slot");
    auto midpoint=layout.cards[0].y+layout.cards[0].h/2;
    require(layout.dropSlot(midpoint-1)==0 && layout.dropSlot(midpoint)==1 &&
        layout.dropDestination(0,layout.dropSlot(midpoint))==0 &&
        layout.dropDestination(0,layout.dropSlot(layout.height))==1 &&
        layout.dropDestination(1,layout.dropSlot(0))==0,"Expanded midpoint and destination math");
    view.drag=0; view.slot=2;
    layout=makeLayout(cfg,view);
    require(std::any_of(layout.items.begin(),layout.items.end(),[](const Item& i){return i.ink==Ink::Accent && i.rect.h==2;}),
        "active drag shows insertion line");
    view.drag=view.slot=-1; view.face=Face::Settings;
    layout=makeLayout(cfg,view);
    require(layout.hit(250,88).action==Action::Remove && layout.hit(27,88).action==Action::Account,"remove precedes row hit");
    require(layout.hit(27,88).index==0 && layout.hit(27,128).index==1 &&
        layout.dropDestination(0,layout.dropSlot(layout.cards[1].y+32))==1 &&
        layout.dropDestination(1,layout.dropSlot(layout.cards[0].y))==0 &&
        layout.dropDestination(1,layout.dropSlot(layout.cards[1].y))==1 &&
        layout.dropDestination(2,0)==-1 && layout.dropDestination(0,3)==-1,"Settings reorder boundaries");
    require(layout.hit(253,300).action!=Action::Remove &&
        hasAction(layout,Action::AlwaysOnTop) && hasAction(layout,Action::StartWithWindows) &&
        hasAction(layout,Action::ThemeAuto) && hasAction(layout,Action::ThemeDark) && hasAction(layout,Action::ThemeLight),
        "Settings prefers distinct control hit regions");
    require(!hasAction(layout,Action::AddAntigravity) && hasAction(layout,Action::AddClaude),"singleton add availability");
    view.signingIn=true; view.maxHeight=190; view.scroll=9999;
    layout=makeLayout(cfg,view);
    require(layout.height==190 && layout.scroll==layout.maxScroll && layout.maxScroll>0,"scroll bound");
    require(hasAction(layout,Action::Cancel) && !hasAction(layout,Action::AddCodex),"sign-in cancellation target");
    require(layout.hit(245,23).action==Action::Done && layout.hit(246,layout.height-24).action==Action::Quit,
        "scrolled viewport keeps header and footer accessible");
    view.face=Face::Compact; view.maxWidth=138;
    layout=makeLayout(cfg,view);
    require(layout.height==36 && layout.width==138 && layout.maxScroll>0,"bounded compact pill");
    require(layout.hit(16,19).tip.find(L"Claude/GPT Week")!=std::wstring::npos,"compact pool details after scroll");
    require(layout.hit(120,18).action==Action::Collapse,"compact expand");
    view.now+=901;
    layout=makeLayout(cfg,view);
    require(layout.hit(16,19).tip.find(L"Cached quota")!=std::wstring::npos,"stale summary indicates cached data");
    cfg.rows[0].quota.email="あおい・ソフトウェア開発チーム・国際アカウント@example.com";
    view.face=Face::Expanded; view.scroll=0;
    layout=makeLayout(cfg,view);
    require(layout.hit(53,64).tip.starts_with(wide(cfg.rows[0].quota.email)),
        "full Unicode identity remains available when label is clipped");
    require(std::any_of(layout.items.begin(),layout.items.end(),[](const Item& i){return i.text==L"Cached quota";}),
        "stale account shows cached status");
}
