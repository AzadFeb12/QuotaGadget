#import <AppKit/AppKit.h>
#import "MacApp.h"
#include <algorithm>
#include <stdexcept>

namespace qg::test {
int runAll();
namespace {
void checkPopoverControls() {
    [NSApplication sharedApplication];
    [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
    [NSApp finishLaunching];
    MacApp* app = [MacApp new];
    app->options.isolated = true;
    app->home = joinPath(temporaryDirectory(), L"quota-ui-" + randomPathId());
    struct Cleanup {
        MacApp* app;
        ~Cleanup() {
            [app->timer invalidate];
            [app->animation invalidate];
            [app->popover close];
            [NSStatusBar.systemStatusBar removeStatusItem:app->statusItem];
            removeTemporaryTree(app->home);
        }
    } cleanup{app};
    app->options.config = joinPath(app->home, L"accounts.json");
    app->config.rows.push_back({{ProviderKind::Antigravity, {}}, {}});
    app->schedule.emplace(nowEpochSeconds(), 0);
    [app applicationDidFinishLaunching:[NSNotification notificationWithName:NSApplicationDidFinishLaunchingNotification
                                                                    object:NSApp]];
    app->popover.animates = NO;
    auto button = app->statusItem.button;
    auto settle = [] {
        [NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.15]];
    };
    settle();
    auto clickStatus = [&] {
        if (![NSApp sendAction:button.action to:button.target from:button])
            throw std::runtime_error("status button has no action target");
        settle();
    };
    if (!button.image.isTemplate) throw std::runtime_error("menu bar lacks a template image");
    if (app->layout.width != 156) throw std::runtime_error("Normal face width");
    if (app->popover.behavior != NSPopoverBehaviorTransient) throw std::runtime_error("outside click dismissal");
    clickStatus();
    if (!app->popover.shown) throw std::runtime_error("status action did not present popover");
    auto surface = app->popover.contentViewController.view.subviews.firstObject;
    auto click = [&](NSPoint point, NSEventType type, NSInteger count) {
        return [NSEvent mouseEventWithType:type location:[surface convertPoint:point toView:nil] modifierFlags:0
                  timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:surface.window.windowNumber
                  context:nil eventNumber:1 clickCount:count pressure:1];
    };
    [surface mouseDown:click(NSMakePoint(25, 25), NSEventTypeLeftMouseDown, 2)];
    if (!app->config.compact || !loadConfigFile(app->options.config).compact)
        throw std::runtime_error("double click persists Compact mode");
    [app activate:{Action::Settings, -1, {}}];
    const NSPoint done = NSMakePoint(240, 24);
    [surface mouseDown:click(done, NSEventTypeLeftMouseDown, 1)];
    [surface mouseUp:click(done, NSEventTypeLeftMouseUp, 1)];
    if (app->state.face != Face::Gadget || !app->jobs.empty())
        throw std::runtime_error("Settings Done hit target and isolated work suppression");
    clickStatus();
    if (app->popover.shown) throw std::runtime_error("second status click closes the popover");
}
}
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
    checkPopoverControls();
}
}
int main(int argc, char** argv) {
    @autoreleasepool {
        if (argc == 3 && std::string_view(argv[1]) == "--render-previews") return qg::renderMacPreviews(argv[2]);
        return argc == 1 ? qg::test::runAll() : 2;
    }
}
