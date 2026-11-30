#include "MinimalLayout.h"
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
double contrast(uint32_t first, uint32_t second) {
    const auto [dark, light] = std::minmax({luminance(first), luminance(second)});
    return (light + .05) / (dark + .05);
}

void renderedInkContrast(bool light) {
    using Microsoft::WRL::ComPtr;
    const auto result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    require(SUCCEEDED(result), "initialize COM for Minimal contrast");
    struct Uninitialize { ~Uninitialize() { CoUninitialize(); } } uninitialize;
    ComPtr<IWICImagingFactory> wic;
    ComPtr<IWICBitmap> bitmap;
    ComPtr<ID2D1Factory> d2d;
    ComPtr<ID2D1RenderTarget> target;
    require(SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) &&
        SUCCEEDED(wic->CreateBitmap(352, 80, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bitmap)) &&
        SUCCEEDED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d.GetAddressOf())) &&
        SUCCEEDED(d2d->CreateWicBitmapRenderTarget(bitmap.Get(), D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_SOFTWARE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 192, 192), &target)),
        "create offscreen 192-DPI contrast target");
    auto layout = makeMinimalLayout({}, light, 0);
    require(textItem(layout, L"Waiting for desktop apps…").ink == Ink::SecondaryText, "waiting label uses secondary ink");
    // Draw a flat swatch with the same ink to measure composition without glyph antialiasing.
    layout.items.clear();
    Item swatch;
    swatch.mark = Mark::Box;
    swatch.rect = {76, 16, 24, 8};
    swatch.ink = Ink::SecondaryText;
    layout.items.push_back(swatch);
    Renderer renderer;
    target->BeginDraw();
    target->Clear(D2D1::ColorF(light ? 0xeef2f8 : 0x1c1f27));
    const auto draw = renderer.draw(target.Get(), layout);
    require(SUCCEEDED(target->EndDraw()) && SUCCEEDED(draw), "draw Minimal secondary text ink over glass");
    auto pixel = [&](int x) {
        const WICRect sample{x, 40, 1, 1};
        std::array<BYTE, 4> bgra{};
        require(SUCCEEDED(bitmap->CopyPixels(&sample, 4, 4, bgra.data())) && bgra[3] == 255,
            "sample opaque preview pixel");
        return (uint32_t(bgra[2]) << 16) | (uint32_t(bgra[1]) << 8) | bgra[0];
    };
    const auto glass = pixel(116);
    require(contrast(glass, pixel(176)) >= 4.5, "composited secondary ink meets 4.5:1 on preview glass");
    for (float stop : {0.f, .2f, .42f, .68f, 1.f})
        require(contrast(glass, quotaGradient(light, stop)) >= 4.5, "gradient stop meets 4.5:1 on preview glass");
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
    for (const auto [mark, index] : {std::pair{Mark::Codex, 0}, std::pair{Mark::Antigravity, 2}}) {
        const auto icon = std::find_if(layout.items.begin(), layout.items.end(), [mark](const Item& item) {
            return item.mark == mark;
        });
        require(icon != layout.items.end() && icon->rect.w == 16 && icon->rect.h == 16 &&
            icon->rect.x == arcs[index].rect.x + 11 && icon->rect.y == arcs[index].rect.y + 11,
            "provider icon centered in its 38-DIP gauge");
    }
    const auto divider = std::find_if(layout.items.begin(), layout.items.end(), [](const Item& item) {
        return item.mark == Mark::Box && item.ink == Ink::Border;
    });
    require(divider != layout.items.end() && divider->rect.h == 1 && divider->rect.x == 9 &&
        divider->rect.x + divider->rect.w == layout.width - 11 &&
        divider->rect.y + divider->rect.h / 2 == (arcs[0].rect.y + arcs[0].rect.h + arcs[2].rect.y) / 2,
        "one-DIP hairline centered between provider gauges and aligned to both insets");
    require(std::count_if(layout.items.begin(), layout.items.end(), [](const Item& item) {
        return item.mark == Mark::Box;
    }) == 1 && layout.regions.empty(), "one divider and no interactive controls");
    require(std::abs(arcs[0].fraction-.86f)<.0001f && std::abs(arcs[1].fraction-.38f)<.0001f &&
        arcs[2].fraction == 1, "arcs fill to remaining quota");
    const auto& pct = textItem(layout,L"100%");
    const auto& reset = textItem(layout,L"6d23h");
    require(pct.align == Align::Right && pct.bold && pct.mono && pct.rect.w >= 28 &&
        pct.rgb == 0x94e3aeu && pct.rect.x + pct.rect.w < reset.rect.x, "percentage width, gradient and spacing");
    require(reset.rect.w >= 35 && reset.align == Align::Right && reset.mono &&
        reset.rect.x + reset.rect.w == layout.width - 11 && textItem(layout,L"42m").rect.w == reset.rect.w &&
        textItem(layout,L"4h48m").rect.w == reset.rect.w, "compact reset text fits aligned right edges");
    codex.quota.windows = {{"5h",100,now+30},{"Week",0,now+6*86400+23*3600}};
    const auto extremes = makeMinimalLayout({codex}, true, now);
    codex.quota.windows[1].reset = now + 60;
    const auto shorter = makeMinimalLayout({codex}, true, now);
    require(extremes.width > shorter.width && extremes.width <= 164, "long countdown widens the compact card");
    for (auto value : {L"100%", L"0%", L"6d23h", L"<1m"}) {
        const auto& item = textItem(extremes, value);
        require(item.mono && item.align == Align::Right &&
            item.rect.w >= static_cast<float>(item.text.size()) * 7 &&
            item.rect.x + item.rect.w <= extremes.width - 11, "extreme metric fits its tabular column");
    }
    require(textItem(extremes, L"100%").rect.y == textItem(extremes, L"6d23h").rect.y &&
        textItem(extremes, L"0%").rect.y == textItem(extremes, L"<1m").rect.y,
        "extreme percentages align with their countdowns");

    ag.quota.windows = {{"Claude/GPT 5h",1,now+60},{"Claude/GPT Week",2,now+60},
        {"Gemini Week",29,now+60},{"Gemini 5h",73,now+60}};
    layout = makeMinimalLayout({ag}, false, now);
    require(textItem(layout,L"27%").rect.y == textItem(layout,L"5h").rect.y &&
        textItem(layout,L"71%").rect.y == textItem(layout,L"Wk").rect.y &&
        std::count_if(layout.items.begin(), layout.items.end(), [](const Item& e) { return e.mark == Mark::Arc; }) == 2,
        "both Gemini windows survive ahead of the excluded Claude/GPT pools");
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
    codex.quota = {};
    ag.quota = {};
    ag.quota.error = "Open Antigravity";
    layout = makeMinimalLayout({codex,ag}, true, now);
    const auto& loading = textItem(layout,L"Loading…");
    const auto& error = textItem(layout,L"Open Antigravity");
    require(layout.height == 76 && loading.rect.y == 9 && error.rect.y == 43 && loading.rect.h == 24 &&
        error.rect.h == 24 && loading.ink == Ink::SecondaryText && error.ink == Ink::SecondaryText &&
        std::none_of(layout.items.begin(), layout.items.end(), [](const Item& e) { return e.mark == Mark::Arc; }),
        "loading and provider errors remain compact and render no arcs");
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
    for (bool lightTheme : {false, true}) {
        const uint32_t glass = lightTheme ? 0xfcfdff : 0x181a20;
        for (int p = 0; p <= 100; ++p)
            require(contrast(glass, quotaGradient(lightTheme, static_cast<float>(p) / 100)) >= 4.5,
                "quota gradient meets label contrast across all percentages");
        renderedInkContrast(lightTheme);
    }
}
