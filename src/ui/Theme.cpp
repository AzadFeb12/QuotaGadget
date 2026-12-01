#include "Theme.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace qg {

uint32_t quotaGradient(bool light, float fraction, bool arcStroke) {
    static constexpr std::array positions{0.0f, .20f, .42f, .68f, 1.0f};
    static constexpr std::array<uint32_t, 5> dark{0xf38ba8, 0xfab387, 0xf9e2af, 0xaee4a2, 0x94e3ae};
    static constexpr std::array<uint32_t, 5> lightText{0xc81e40, 0xbd3c18, 0xb45309, 0x27753b, 0x047857};
    static constexpr std::array<uint32_t, 5> lightArc{0xdc264f, 0xee6034, 0xe7970a, 0x72ac41, 0x059669};
    const auto& colors = light ? (arcStroke ? lightArc : lightText) : dark;
    const float t = std::clamp(fraction, 0.0f, 1.0f);
    size_t i = 1;
    while (i + 1 < positions.size() && t > positions[i]) ++i;
    const float blend = (t - positions[i - 1]) / (positions[i] - positions[i - 1]);
    uint32_t rgb = 0;
    for (auto shift : {16, 8, 0}) {
        const float start = static_cast<float>((colors[i - 1] >> shift) & 255);
        const float end = static_cast<float>((colors[i] >> shift) & 255);
        rgb |= static_cast<uint32_t>(std::lround(std::lerp(start, end, blend))) << shift;
    }
    return rgb;
}

#ifdef _WIN32
D2D1_COLOR_F paletteColor(Ink ink, bool light) {
    using D2D1::ColorF;
#else
ColorF paletteColor(Ink ink, bool light) {
#endif
    switch (ink) {
    case Ink::Glass:
        return light ? ColorF(0xfafbfe, .88f) : ColorF(0x16181e, .86f);
    case Ink::Primary:
        return ColorF(light ? 0x14171f : 0xf3f5f8);
    case Ink::Secondary:
        return light ? ColorF(0x0f172a, .54f) : ColorF(0xffffff, .52f);
    // Small text needs more contrast than the muted control glyphs on light glass.
    case Ink::SecondaryText:
        return light ? ColorF(0x0f172a, .69f) : ColorF(0xffffff, .52f);
    case Ink::Divider:
        return ColorF(light ? 0x0f172a : 0xffffff, .07f);
    case Ink::Elevated:
        return ColorF(0xffffff, light ? .92f : .15f);
    case Ink::Tonal:
        return light ? ColorF(0x0f172a, .06f) : ColorF(0xffffff, .08f);
    case Ink::Track:
        return light ? ColorF(0x0f172a, .10f) : ColorF(0x03060b, .36f);
    case Ink::Accent:
        return ColorF(light ? 0x003cff : 0x38bdf8);
    case Ink::DarkTaskbar:
        return ColorF(0x1c1f27);
    case Ink::LightTaskbar:
        return ColorF(0xeef2f8);
    case Ink::DarkInk:
        return ColorF(0x14171f);
    case Ink::LightInk:
        return ColorF(0xf8fafc);
    default:
        return ColorF(0xffffff);
    }
}

} // namespace qg
