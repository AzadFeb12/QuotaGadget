#pragma once
#include <cstdint>
#ifdef _WIN32
#include <d2d1.h>
#endif

namespace qg {

enum class Ink {
    Glass,
    Primary,
    Secondary,
    SecondaryText,
    Track,
    Divider,
    Elevated,
    Accent,
    Tonal,
    White,
    DarkTaskbar,
    LightTaskbar,
    DarkInk,
    LightInk
};
uint32_t quotaGradient(bool light, float fraction, bool arcStroke = false);
#ifdef _WIN32
D2D1_COLOR_F paletteColor(Ink ink, bool light);
#else
struct ColorF {
    float r, g, b, a;
    ColorF(uint32_t rgb, float alpha = 1) :
        r(((rgb >> 16) & 255) / 255.f), g(((rgb >> 8) & 255) / 255.f), b((rgb & 255) / 255.f), a(alpha) {}
};
ColorF paletteColor(Ink ink, bool light);
#endif

} // namespace qg
