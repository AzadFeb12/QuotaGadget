#include "Layout.h"
#include "Renderer.h"
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

namespace {
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
const Item& textItem(const Layout& layout, std::wstring_view value) {
    auto it = std::find_if(layout.items.begin(), layout.items.end(), [&](const Item& e) {
        return e.mark == Mark::Text && e.text == value;
    });
    if (it == layout.items.end()) throw std::runtime_error("missing Radial text");
    return *it;
}
double luminance(uint32_t rgb) {
    auto linear = [&](int shift) {
        const double s = ((rgb >> shift) & 255) / 255.0;
        return s <= .04045 ? s/12.92 : std::pow((s+.055)/1.055,2.4);
    };
    return .2126*linear(16) + .7152*linear(8) + .0722*linear(0);
}
double contrast(uint32_t first, uint32_t second) {
    const auto [dark, light] = std::minmax({luminance(first), luminance(second)});
    return (light + .05) / (dark + .05);
}

void renderedInkContrast(bool light) {
    using Microsoft::WRL::ComPtr;
    const auto result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    require(SUCCEEDED(result), "initialize COM for Radial contrast");
    struct Uninitialize { ~Uninitialize() { CoUninitialize(); } } uninitialize;
    ComPtr<IWICImagingFactory> wic;
    ComPtr<IWICBitmap> bitmap;
    ComPtr<ID2D1Factory> d2d;
    ComPtr<ID2D1RenderTarget> target;
    require(SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) &&
        SUCCEEDED(wic->CreateBitmap(572, 800, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bitmap)) &&
        SUCCEEDED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d.GetAddressOf())) &&
        SUCCEEDED(d2d->CreateWicBitmapRenderTarget(bitmap.Get(), D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_SOFTWARE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 192, 192), &target)),
        "create offscreen 192-DPI contrast target");
    Config config; config.skin=Skin::Radial;
    View view; view.light=light;
    auto layout = makeLayout(config, view);
    require(textItem(layout, L"Add an account in Settings").ink == Ink::SecondaryText, "empty label uses secondary ink");
    // Draw a flat swatch with the same ink to measure composition without glyph antialiasing.
    layout.items.clear();
    Item swatch;
    swatch.mark = Mark::Box;
    swatch.rect = {76, 16, 24, 8};
    swatch.ink = Ink::SecondaryText;
    layout.items.push_back(swatch);
    Renderer renderer;
    auto sample = [&](int x, int y) {
        const WICRect rect{x,y,1,1};
        std::array<BYTE,4> bgra{};
        require(SUCCEEDED(bitmap->CopyPixels(&rect, 4, 4, bgra.data())), "read rendered alpha and ink");
        return bgra;
    };
    config.rows={{{Provider::Codex,{}},{}},{{Provider::Claude,{}},{}},{{Provider::Antigravity,{}},{}}};
    for (Skin skin : {Skin::Card,Skin::Radial}) {
        config.skin=skin;
        const auto gadget=makeLayout(config,view);
        require(gadget.cards.empty() && std::none_of(gadget.regions.begin(),gadget.regions.end(),
            [](const Region& region) { return region.hit.action==Action::Account; }),
            "all gadget skins leave account reordering to Settings");
    }
    constexpr std::array<std::pair<Face,Skin>,3> surfaces{{
        {Face::Gadget,Skin::Card}, {Face::Gadget,Skin::Radial},
        {Face::Settings,Skin::Card}
    }};
    for (const auto& [face,skin] : surfaces) {
        config.skin=skin;
        view.face=face;
        view.maxHeight=400;
        const auto surface=makeLayout(config,view);
        require(surface.width==286,"Card, Radial and Settings share a 286 DIP width");
        const int right=static_cast<int>(surface.width*2)-1, bottom=static_cast<int>(surface.height*2)-1;
        target->BeginDraw();
        target->Clear(D2D1::ColorF(0,0.f));
        const auto drawn=renderer.draw(target.Get(),surface);
        require(SUCCEEDED(target->EndDraw()) && SUCCEEDED(drawn),"draw transparent gadget or Settings");
        require(sample(0,0)[3]==0 && sample(right,0)[3]==0 &&
            sample(0,bottom)[3]==0 && sample(right,bottom)[3]==0,"all four surface corners are transparent");
        const auto glass=sample(3,bottom/2);
        require(std::abs(glass[3]-(light ? .88 : .86)*255)<=1 &&
            sample(0,bottom/2)==glass && sample(right,bottom/2)==glass &&
            sample(right/2,0)==glass && sample(right/2,bottom)==glass,
            "glass has the same color and opacity at all four edges, with no perimeter stroke");
    }
    target->BeginDraw();
    target->Clear(D2D1::ColorF(light ? 0xeef2f8 : 0x1c1f27));
    const auto draw = renderer.draw(target.Get(), layout);
    require(SUCCEEDED(target->EndDraw()) && SUCCEEDED(draw), "draw Radial secondary ink over glass");
    auto pixel = [&](int x) {
        const auto bgra=sample(x,40);
        require(bgra[3]==255, "opaque preview pixel");
        return (uint32_t(bgra[2]) << 16) | (uint32_t(bgra[1]) << 8) | bgra[0];
    };
    const auto glass = pixel(116);
    require(contrast(glass, pixel(176)) >= 4.5, "composited secondary ink meets 4.5:1 on preview glass");
    for (int p=0; p<=100; ++p)
        require(contrast(glass, quotaGradient(light, static_cast<float>(p)/100)) >= 4.5,
            "percentage ink meets 4.5:1 on composited preview glass");
}
}
void radialLayoutTests() {
    const int64_t now=1000;
    Config cfg;
    cfg.skin=Skin::Radial;
    cfg.rows={
        {{Provider::Claude,{}},{}}, {{Provider::Codex,{}},{}},
        {{Provider::Antigravity,{}},{}}, {{Provider::Codex,{}},{}}
    };
    cfg.rows[0].quota.tier="Max";
    cfg.rows[0].quota.windows={{"Week",62,now+6*86400+23*3600},{"5h",14,now+4*3600+48*60}};
    cfg.rows[1].quota.error="Sign in to see quota";
    cfg.rows[2].quota.windows={{"Claude/GPT 5h",99,now+42},{"Gemini Week",0,now+42*60},
        {"Claude/GPT Week",12,now+86400}};
    cfg.rows[3].quota.email="second@example.test";
    cfg.rows[3].quota.windows={{"5h",100,now+30}};
    View view; view.now=now;
    const auto layout=makeLayout(cfg,view);
    require(layout.width==286 && layout.cornerRadius==16 && layout.cards.empty(),
        "Radial shares Card width and keeps reorder in Settings");
    std::vector<Item> arcs,icons,dividers;
    for (const auto& e : layout.items) {
        if (e.mark==Mark::Arc) arcs.push_back(e);
        if (e.mark==Mark::Claude || e.mark==Mark::Codex || e.mark==Mark::Antigravity) icons.push_back(e);
        if (e.ink==Ink::Divider) dividers.push_back(e);
        require(e.mark!=Mark::Gear && e.mark!=Mark::Refresh,"radial at rest is chrome-free");
    }
    require(icons.size()==4 && icons[0].mark==Mark::Claude && icons[1].mark==Mark::Codex &&
        icons[2].mark==Mark::Antigravity && icons[3].mark==Mark::Codex,"every configured provider appears in order");
    require(arcs.size()==4 && arcs[0].angle==-168 && arcs[0].sweep==156 && arcs[1].angle==168 &&
        arcs[1].sweep==-156 && arcs[2].sweep==244 && arcs[3].sweep==244,"dual and single windows use distinct arcs");
    for (size_t i=0;i<arcs.size();++i) {
        const auto& arc=arcs[i];
        const auto& icon=icons[i<=1 ? 0 : i];
        require(arc.radius==17 && arc.size==3.8f && arc.rect.w==38 && arc.rect.h==38 &&
            icon.rect.w==16 && icon.rect.h==16 && icon.rect.x==arc.rect.x+11 && icon.rect.y==arc.rect.y+11,
            "centered provider artwork and gauge geometry");
    }
    require(std::abs(arcs[0].fraction-.86f)<.0001f && std::abs(arcs[1].fraction-.38f)<.0001f &&
        arcs[2].fraction==1 && arcs[3].fraction==0, "arcs represent remaining quota");
    require(dividers.size()==3 && std::all_of(dividers.begin(),dividers.end(),[](const Item& i) {
        return i.mark==Mark::Box && i.rect.h==1;
    }), "one hairline between adjacent accounts");
    const auto& longReset=textItem(layout,L"6d23h");
    const auto& week=textItem(layout,L"38%");
    const auto& lastPercent=textItem(layout,L"0%");
    require(longReset.mono && longReset.align==Align::Right && longReset.rect.w>=35 && week.bold && week.mono &&
        week.rect.y==longReset.rect.y && week.rect.x+week.rect.w<longReset.rect.x &&
        std::any_of(layout.items.begin(),layout.items.end(),[&](const Item& item) {
            return item.text==L"<1m" && item.rect.y==lastPercent.rect.y && item.rect.x==longReset.rect.x;
        }), "right-aligned metrics include full countdowns");
    require(textItem(layout,L"Sign in to see quota").ink==Ink::SecondaryText &&
        textItem(layout,L"Claude/GPT").rect.y==textItem(layout,L"1%").rect.y &&
        textItem(layout,L"1%").rect.x==textItem(layout,L"100%").rect.x &&
        textItem(layout,L"88%").rect.y>textItem(layout,L"1%").rect.y, "provider error and both secondary pool windows");
    require(textItem(layout,L"Max").rect.x==textItem(layout,L"Claude").rect.x &&
        textItem(layout,L"second").rect.x>icons.back().rect.x+icons.back().rect.w,
        "tier and short account name fit beside the provider gauge");
    auto lastTip=layout.hit(27,icons.back().rect.y+8);
    require(lastTip.action==Action::Detail && lastTip.index==3 && lastTip.tip.starts_with(L"second@example.test") &&
        lastTip.tip.find(L"Resets ")!=lastTip.tip.npos,"account identity and absolute reset timestamp");
    view.hovered=true;
    auto hovered=makeLayout(cfg,view);
    require(hovered.width==layout.width && hovered.height==layout.height && hovered.items.size()==layout.items.size()+2,
        "hover controls overlay unchanged geometry");
    for (const auto& control : hovered.regions) {
        if (control.hit.action==Action::Detail) continue;
        require(control.rect.x>=longReset.rect.x+longReset.rect.w &&
            hovered.hit(control.rect.x+control.rect.w/2,control.rect.y+control.rect.h/2).action==control.hit.action,
            "visible controls have priority and do not cover first-row metrics");
    }
    require(hovered.hit(270,16).action==Action::Refresh && hovered.hit(270,37).action==Action::Settings,
        "both radial actions accessible");
    require(layout.skinOnDoubleClick(270,16,cfg.skin,view.face)==Skin::Card &&
        hovered.skinOnDoubleClick(27,icons.back().rect.y+8,cfg.skin,view.face)==Skin::Card &&
        !hovered.skinOnDoubleClick(270,16,cfg.skin,view.face) &&
        !hovered.skinOnDoubleClick(270,37,cfg.skin,view.face),
        "Radial switches to Card across its surface while hover controls keep their actions");
    view.maxHeight=100; view.scroll=9999;
    const auto scrolled=makeLayout(cfg,view);
    require(scrolled.height==100 && scrolled.scroll==scrolled.maxScroll && scrolled.hit(27,77).index==3 &&
        scrolled.hit(270,16).action==Action::Refresh, "long account lists scroll under stationary hover controls");

    cfg.rows={cfg.rows[2]}; cfg.rows[0].quota.windows={{"Claude/GPT",44,now+60}};
    view.scroll=0;
    const auto secondaryOnly=makeLayout(cfg,view);
    require(textItem(secondaryOnly,L"Gemini unavailable").rect.h==38 &&
        textItem(secondaryOnly,L"56%").rect.y==textItem(secondaryOnly,L"Claude/GPT").rect.y,
        "a secondary-only Antigravity account honestly reports both pool states");
    constexpr std::array positions{0.f,.2f,.42f,.68f,1.f};
    constexpr std::array<uint32_t,5> dark{0xf38ba8,0xfab387,0xf9e2af,0xaee4a2,0x94e3ae};
    constexpr std::array<uint32_t,5> light{0xc81e40,0xbd3c18,0xb45309,0x27753b,0x047857};
    for (bool theme : {false,true}) {
        const auto& colors=theme ? light : dark;
        for (size_t i=0;i<colors.size();++i) {
            require(quotaGradient(theme,positions[i])==colors[i],"specified gradient stop color");
            if (i==0) continue;
            const auto midpoint=quotaGradient(theme,(positions[i]+positions[i-1])/2);
            for (int shift : {16,8,0}) {
                const int channel=(midpoint>>shift)&255;
                const int sum=((colors[i-1]>>shift)&255)+((colors[i]>>shift)&255);
                require(std::abs(2*channel-sum)<=1,"continuous interpolation between gradient stops");
            }
        }
        renderedInkContrast(theme);
    }
}
