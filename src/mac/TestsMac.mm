#import <AppKit/AppKit.h>
#include "RendererMac.h"
#include <algorithm>
#include <stdexcept>

namespace qg::test {
int runAll();
void macPresentationTests() {
    testMacRenderer();
    const auto config = parseConfigJson(R"({"startWithWindows":true,"launchAtLogin":false,"unknown":42})");
    const auto saved = serializeConfigJson(config);
    if (config.startWithWindows || !saved["startWithWindows"].flag() || saved["unknown"].number() != 42)
        throw std::runtime_error("login item preference round trip");
    const auto settings = makeSettingsLayout(config, {});
    for (const auto* label : {L"Close", L"Launch at login"})
        if (std::none_of(settings.items.begin(), settings.items.end(), [&](const Item& i){ return i.text == label; }))
            throw std::runtime_error("macOS Settings labels");
    for (bool compact : {false, true}) {
        const auto menu = macQuickMenu(compact);
        if (menu[1].action != Action::ToggleCompact || menu[1].checked != compact || menu.back().action != Action::Quit)
            throw std::runtime_error("quick menu state");
        const auto tip = makeMacTooltipLayout(L"Codex · Pro\nfixture@example.test\n5h · 90%", false, 800, 600);
        const CGRect owner = CGRectMake(-180, 540, 156, 40), screen = CGRectMake(-800, 0, 800, 600);
        const CGRect placed{macTooltipOrigin(owner, screen, {tip.width, tip.height}, compact), {tip.width, tip.height}};
        if (!CGRectContainsRect(screen, placed) || CGRectIntersectsRect(placed, owner))
            throw std::runtime_error("tooltip screen placement");
    }
}
}
int main(int argc, char** argv) {
    @autoreleasepool {
        if (argc == 3 && std::string_view(argv[1]) == "--render-previews") return qg::renderMacPreviews(argv[2]);
        return argc == 1 ? qg::test::runAll() : 2;
    }
}
