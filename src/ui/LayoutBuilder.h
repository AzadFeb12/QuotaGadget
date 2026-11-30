#pragma once
#include "Layout.h"
#include <algorithm>

namespace qg {

Mark providerMark(ProviderKind provider);

struct Builder {
    const AppConfig& cfg;
    const View& v;
    Layout out;
    bool clipped = false;

    explicit Builder(const AppConfig& config, const View& view);
    Item& add(Mark mark, Rect rect, Ink ink = Ink::Primary, float radius = 0);
    void box(Rect rect, Ink ink, float radius = 0);
    Item& text(Rect rect, std::wstring_view value, float size = 12, Ink ink = Ink::Primary, bool bold = false,
               Align align = Align::Left);
    void region(Rect rect, Action action, std::wstring_view tip = {}, int index = -1);
    void control(Rect rect, Mark mark, Action action, const wchar_t* tip);
    void chip(Rect rect, std::wstring_view name, Ink ink = Ink::Primary);
    void vertical(float clipTop, float contentHeight);
};

} // namespace qg
