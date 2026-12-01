#include "OverlayLayout.h"
#include "LayoutBuilder.h"
#include <cmath>

namespace qg {

Layout buildTooltipLayout(std::wstring_view text, bool light, float maxWidth, float maxHeight,
                          TextMeasureFn measure, void* context) {
    Layout result;
    result.light = light;
    result.cornerRadius = 9;
    constexpr float inset = 10;
    constexpr float padding = 6;
    float widest = 0;
    for (size_t start = 0; start < text.size();) {
        const auto end = text.find(L'\n', start);
        const auto line = text.substr(start, end == text.npos ? text.npos : end - start);
        auto& item = result.items.emplace_back();
        item.mark = Mark::Text;
        item.ink = start == 0 ? Ink::Primary : Ink::SecondaryText;
        item.size = start == 0 ? 12.0f : 11.5f;
        item.bold = start == 0;
        item.text = line;
        item.rect.w = measure(item, 65536, context).width;
        widest = std::max(widest, item.rect.w);
        if (end == text.npos) break;
        start = end + 1;
    }
    result.width = std::min({maxWidth, 320.0f, std::max(44.0f, std::ceil(widest) + 2.0f + inset * 2)});
    const auto width = std::max(1.0f, result.width - inset * 2);
    float y = padding;
    size_t count = 0;
    for (auto& item : result.items) {
        item.wrap = item.rect.w > width;
        const auto height = item.wrap ? std::max(18.0f, std::ceil(measure(item, width, context).height) + 2) : 18.0f;
        if (y + height + padding > maxHeight) break;
        item.rect = {inset, y, width, height};
        y += height;
        ++count;
    }
    while (result.items.size() > count) result.items.pop_back();
    result.height = y + padding;
    return result;
}

Layout makeHoverBarLayout(bool light, bool below, bool compact, float spin, Action hoveredAction) {
    Builder bar(light);
    bar.out.width = hoverBarWidth;
    bar.out.height = hoverBarHeight;
    bar.out.glass = false;
    const float y = below ? 4.0f : 0.0f;
    bar.box({0, y, hoverBarWidth, 22}, Ink::Glass, 11);

    float x = 5;
    const auto control = [&](Mark mark, Action action, const wchar_t* label, float angle = 0) {
        if (hoveredAction == action)
            bar.box({x + 1, y + 2, 20, 18}, light ? Ink::Tonal : Ink::Elevated, 7);
        bar.control({x, y, 22, 22}, mark, action, label, angle);
        x += 22;
    };
    control(Mark::Refresh, Action::Refresh, L"Refresh", spin);
    control(compact ? Mark::Expand : Mark::Collapse, Action::ToggleCompact, compact ? L"Expand" : L"Compact");
    control(Mark::Gear, Action::Settings, L"Settings");
    return std::move(bar.out);
}

} // namespace qg
