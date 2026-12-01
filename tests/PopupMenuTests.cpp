#include "ui/PopupMenuWindow.h"
#include <algorithm>
#include <stdexcept>

namespace qg::test {
namespace {

void require(bool pass, const char* failure) {
    if (!pass) throw std::runtime_error(failure);
}

} // namespace

void popupMenuLayout() {
    Surface surface;
    for (bool light : {false, true}) {
        for (bool compact : {false, true}) {
            const auto widget = buildWidgetContextMenu(compact);
            const auto tray = buildTrayContextMenu(false, compact);
            const auto visible = buildTrayContextMenu(true, compact);
            require(visible[4].action == Action::Hide && std::wstring_view(visible[4].label) == L"Hide gadget" &&
                        tray[4].action == Action::Show && std::wstring_view(tray[4].label) == L"Show gadget",
                    "tray visibility reflects the gadget state");
            for (size_t i = 0; i < widget.size(); ++i) {
                require(widget[i].action == visible[i].action && (i == 4 || widget[i].action == tray[i].action) &&
                            widget[i].checked == (i == 1 && compact) && tray[i].checked == widget[i].checked &&
                            visible[i].checked == widget[i].checked && widget[i].destructive == (i == 5) &&
                            tray[i].destructive == widget[i].destructive &&
                            visible[i].destructive == widget[i].destructive,
                        "tray and widget share action order, check and destructive styling");
            }
            require(!widget[3].label && !tray[3].label && !visible[3].label, "all menus have a separator");
            auto layout = makePopupMenuLayout(surface, widget, light, 192, 0);
            require(layout.light == light && layout.cornerRadius == 12 && layout.width >= 164 &&
                        layout.width <= 176 && layout.height == 169,
                    "popup dimensions and theme");
            const auto& highlight = layout.items.front();
            require(highlight.mark == Mark::Box && highlight.radius == 7 && highlight.rect.contains(15, 20) &&
                        highlight.ink == (light ? Ink::Tonal : Ink::Elevated) &&
                        layout.hit(15, 20).action == Action::Refresh,
                    "refresh row has a rounded highlight and hit target");
            const auto divider = std::find_if(layout.items.begin(), layout.items.end(),
                                              [](const Item& item) { return item.ink == Ink::Divider; });
            require(divider != layout.items.end() && divider->rect.h == .5f &&
                        layout.hit(15, divider->rect.y).index == -1,
                    "one physical pixel divider has no hit target at 192 DPI");
            const auto check = std::find_if(layout.items.begin(), layout.items.end(),
                                            [](const Item& item) { return item.text == L"✓"; });
            require((check != layout.items.end()) == compact, "checkmark tracks compact mode");
            if (compact)
                require(check->ink == Ink::Accent && check->rect.x > 130 &&
                            (!light || check->rgb == 0x2563ebu),
                        "checkmark uses the trailing accent color");
            const auto quit = std::find_if(layout.items.begin(), layout.items.end(),
                                           [](const Item& item) { return item.text == L"Quit"; });
            require(quit != layout.items.end() && quit->size == 16 &&
                        quit->rgb == (light ? 0xdc2626u : 0xfca5a5u),
                    "Quit label uses 12pt text and the destructive theme tint");
        }
    }
}

void popupMenuNavigation() {
    constexpr RECT work{-1920, 48, 0, 1040};
    constexpr SIZE size{170, 169};
    auto rect = placePopupMenuRect(work, {-12, 1060}, size, 6, true);
    require(rect.left == -170 && rect.top == 871 && rect.right == 0 && rect.bottom == 1040,
            "tray placement clamps above the taskbar and inside the monitor's right edge");
    rect = placePopupMenuRect(work, {-12, 1032}, size, 6, false);
    require(rect.left == -188 && rect.top == 857 && rect.right == -18 && rect.bottom == 1026,
            "widget placement flips left and up by the cursor gap");
    rect = placePopupMenuRect(work, {-1920, 48}, size, 6, false);
    require(rect.left == -1914 && rect.top == 54, "widget placement opens right and down when it fits");
    rect = placePopupMenuRect(work, {-100, 1020}, size, 6, true);
    require(rect.bottom == 1014, "tray placement preserves the gap when it fits");

    const auto items = buildWidgetContextMenu(false);
    require(stepMenuIndex(items, -1, VK_DOWN) == 0 && stepMenuIndex(items, -1, VK_UP) == 5,
            "initial keyboard navigation starts at the nearest end");
    require(stepMenuIndex(items, 2, VK_DOWN) == 4 && stepMenuIndex(items, 4, VK_UP) == 2 &&
                stepMenuIndex(items, 5, VK_DOWN) == 0 && stepMenuIndex(items, 0, VK_UP) == 5,
            "arrows skip the divider and wrap");
    require(stepMenuIndex(items, 4, VK_HOME) == 0 && stepMenuIndex(items, 0, VK_END) == 5,
            "Home and End jump to first and last actions");
    auto gaps = items;
    gaps.front().label = gaps.back().label = nullptr;
    require(stepMenuIndex(gaps, 4, VK_HOME) == 1 && stepMenuIndex(gaps, 1, VK_END) == 4,
            "Home and End ignore separators at either end");
}

} // namespace qg::test
