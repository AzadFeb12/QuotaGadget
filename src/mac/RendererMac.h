#pragma once

#include "ui/Layout.h"
#include <CoreGraphics/CoreGraphics.h>

namespace qg {

// Coordinates are logical points, with the origin at the top left.
void drawLayout(CGContextRef context, const Layout&);
Layout makeMacHoverBarLayout(bool light, bool compact, float spin, Action hovered = Action::Surface);
Layout makeMacTooltipLayout(std::wstring_view text, bool light, float maxWidth, float maxHeight);
// AppKit screen coordinates, with the origin at the bottom left.
CGPoint macTooltipOrigin(CGRect owner, CGRect visibleFrame, CGSize tooltip, bool compact);
std::array<MenuItem, 4> macQuickMenu(bool compact);
CGSize measureMacText(const Item& item, float width);
int renderMacPreviews(const char* directory);
void testMacRenderer();

} // namespace qg
