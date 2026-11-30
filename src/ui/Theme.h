#pragma once
#include <cstdint>
#include <d2d1.h>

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
D2D1_COLOR_F paletteColor(Ink ink, bool light);

} // namespace qg
