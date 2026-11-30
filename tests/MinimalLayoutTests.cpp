#include "MinimalLayout.h"
#include "Renderer.h"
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
    if (it == layout.items.end()) throw std::runtime_error("missing Minimal text");
    return *it;
}
double luminance(uint32_t rgb) {
    auto linear = [&](int shift) {
        const double s = ((rgb >> shift) & 255) / 255.0;
        return s <= .04045 ? s/12.92 : std::pow((s+.055)/1.055,2.4);
    };
    return .2126*linear(16) + .7152*linear(8) + .0722*linear(0);
}
}
void minimalLayoutTests() {
    const int64_t now = 1000;
    Row codex{{Provider::Codex,{}},{}}, ag{{Provider::Antigravity,{}},{}};
    codex.quota.windows = {{"Week",62,now+6*86400+23*3600},{"5h",14,now+4*3600+48*60}};
    ag.quota.windows = {{"Claude/GPT 5h",99,now+42},{"Gemini Week",0,now+42*60}};
    auto layout = makeMinimalLayout({codex,ag}, false, now);
    std::vector<Item> arcs;
    for (const auto& e : layout.items) if (e.mark == Mark::Arc) arcs.push_back(e);
    require(layout.width >= 152 && layout.width <= 164 && layout.height == 104 && layout.cornerRadius == 12,
        "two compact groups with full-height gauges and separator gap");
    require(arcs.size() == 3 && arcs[0].angle == -168 && arcs[0].sweep == 156 &&
        arcs[1].angle == 168 && arcs[1].sweep == -156 && arcs[2].angle == -212 && arcs[2].sweep == 244,
        "dual 5h/Week in display order and single Gemini horseshoe");
    require(arcs[0].rect.y == 9 && arcs[0].rect.h == 38 && arcs[0].radius == 17 && arcs[0].size == 3.8f &&
        arcs[1].rect.y == arcs[0].rect.y && arcs[2].rect.y == 57, "arc positions and stroke");
    require(std::abs(arcs[0].fraction-.86f)<.0001f && std::abs(arcs[1].fraction-.38f)<.0001f &&
        arcs[2].fraction == 1, "arcs fill to remaining quota");
    const auto& pct = textItem(layout,L"100%");
    const auto& reset = textItem(layout,L"6d23h");
    require(pct.align == Align::Right && pct.bold && pct.mono && pct.rect.w >= 28 &&
        pct.rgb == 0x94e3aeu && pct.rect.x + pct.rect.w < reset.rect.x, "percentage width, gradient and spacing");
    require(reset.rect.w >= 35 && reset.align == Align::Right && reset.mono &&
        reset.rect.x + reset.rect.w == layout.width - 11 && textItem(layout,L"42m").rect.w == reset.rect.w &&
        textItem(layout,L"4h48m").rect.w == reset.rect.w, "compact reset text fits aligned right edges");
    ag.quota.windows = {{"Claude/GPT Week",44,now+60},{"Gemini",72,now+30}};
    layout = makeMinimalLayout({ag}, true, now);
    require(textItem(layout,L"<1m").rect.w > 0 && textItem(layout,L"28%").rgb == quotaGradient(true,.28f) &&
        std::count_if(layout.items.begin(),layout.items.end(),[](const Item& e) { return e.mark == Mark::Arc; }) == 1,
        "unqualified Gemini pool remains a single window");
    ag.quota.windows.resize(1);
    layout = makeMinimalLayout({ag}, false, now);
    require(layout.height == 42 && textItem(layout,L"Quota unavailable").rect.h == 24 &&
        std::none_of(layout.items.begin(),layout.items.end(),[](const Item& e) { return e.mark == Mark::Arc; }),
        "Claude/GPT-only Antigravity row has no gauge");
    layout = makeMinimalLayout({}, false, now);
    require(layout.width == 176 && layout.height == 40 && textItem(layout,L"Waiting for desktop apps…").align == Align::Center,
        "empty desktop pill");

    constexpr std::array positions{0.f,.2f,.42f,.68f,1.f};
    constexpr std::array<uint32_t,5> dark{0xf38ba8,0xfab387,0xf9e2af,0xaee4a2,0x94e3ae};
    constexpr std::array<uint32_t,5> light{0xa81f2d,0x904305,0x824b07,0x106236,0x035f48};
    for (bool theme : {false,true}) {
        const auto& colors = theme ? light : dark;
        for (size_t i = 0; i < colors.size(); ++i) {
            require(quotaGradient(theme,positions[i]) == colors[i], "exact angular gradient stop");
            if (i == 0) continue;
            const auto midpoint = quotaGradient(theme,(positions[i]+positions[i-1])/2);
            for (auto shift : {16,8,0}) {
                const int channel = (midpoint >> shift) & 255;
                const int sum = ((colors[i-1] >> shift) & 255) + ((colors[i] >> shift) & 255);
                require(std::abs(2*channel-sum) <= 1, "continuous interpolation between stops");
            }
        }
    }
    for (int p = 0; p <= 100; ++p) {
        const double ratio = (luminance(0xfcfdff)+.05)/(luminance(quotaGradient(true,static_cast<float>(p)/100))+.05);
        require(ratio >= 4.5, "light quota gradient meets label contrast across all percentages");
    }
}
