#import "MacApp.h"
#include "platform/System.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace qg;

namespace {
NSString* stringValue(std::wstring_view s) {
    const auto bytes = wideToUtf8(s);
    return [[NSString alloc] initWithBytes:bytes.data() length:bytes.size() encoding:NSUTF8StringEncoding];
}
NSPanel* panel(NSView* content, BOOL interactive) {
    NSPanel* p = [[NSPanel alloc] initWithContentRect:content.bounds
        styleMask:NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel
        backing:NSBackingStoreBuffered defer:NO];
    p.opaque = NO;
    p.backgroundColor = NSColor.clearColor;
    p.releasedWhenClosed = NO;
    p.hasShadow = YES;
    p.hidesOnDeactivate = NO;
    p.ignoresMouseEvents = !interactive;
    p.contentView = content;
    return p;
}
void hideChild(NSPanel* p) {
    [p.parentWindow removeChildWindow:p];
    [p orderOut:nil];
}
}

@interface DrawingView : NSView {
@public
    Layout* drawing;
}
@end
@implementation DrawingView
- (BOOL)isFlipped { return YES; }
- (void)drawRect:(NSRect)dirty {
    (void)dirty;
    if (drawing) drawLayout(NSGraphicsContext.currentContext.CGContext, *drawing);
}
@end

@interface GadgetView : DrawingView {
@public
    __weak MacApp* app;
    BOOL isBar;
    Hit pressed;
    float grab;
    NSTrackingArea* tracking;
}
@end
@implementation GadgetView
- (BOOL)acceptsFirstResponder { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent*)event { (void)event; return YES; }
- (void)updateTrackingAreas {
    [super updateTrackingAreas];
    if (tracking) [self removeTrackingArea:tracking];
    tracking = [[NSTrackingArea alloc] initWithRect:NSZeroRect options:NSTrackingInVisibleRect |
        NSTrackingMouseEnteredAndExited | NSTrackingMouseMoved | NSTrackingActiveAlways owner:self userInfo:nil];
    [self addTrackingArea:tracking];
}
- (void)mouseEntered:(NSEvent*)event { (void)event; [app pointerChanged]; }
- (void)mouseMoved:(NSEvent*)event { (void)event; [app pointerChanged]; }
- (void)mouseExited:(NSEvent*)event {
    (void)event;
    // Let the pointer cross between the attached toolbar and the card.
    [app performSelector:@selector(pointerChanged) withObject:nil afterDelay:0.08];
}
- (void)rightMouseDown:(NSEvent*)event { [app quickMenu:event inView:self]; }
- (void)mouseDown:(NSEvent*)event {
    auto owner = app;
    if (event.modifierFlags & NSEventModifierFlagControl) {
        [self rightMouseDown:event];
        return;
    }
    [self.window makeFirstResponder:self];
    NSPoint p = [self convertPoint:event.locationInWindow fromView:nil];
    pressed = drawing->hit(p.x, p.y);
    if (!isBar && event.clickCount == 2 && drawing->togglesOnDoubleClick(p.x, p.y, owner->state.face)) {
        pressed = {};
        [owner activate:{Action::ToggleCompact, -1, {}}];
    } else if (pressed.action == Action::ReorderAccount) {
        const auto i = pressed.index;
        grab = p.y - drawing->cards.at(i).y - owner->state.reorder.offset(i);
        owner->state.reorder.begin(owner->config.rows.size(), i);
        [owner animate];
    }
}
- (void)mouseDragged:(NSEvent*)event {
    auto owner = app;
    if (owner->state.reorder.dragging() && !drawing->cards.empty()) {
        NSPoint p = [self convertPoint:event.locationInWindow fromView:nil];
        owner->state.reorder.move(p.y - drawing->cards.front().y, grab, GetTickCount64());
        [owner arrange];
    }
}
- (void)mouseUp:(NSEvent*)event {
    auto owner = app;
    auto& drag = owner->state.reorder;
    if (drag.dragging()) {
        const int from = drag.lifted(), to = drag.target();
        ReorderState::moveToSlot(owner->config.rows, from, to);
        BOOL saved = [owner save];
        if (!saved) ReorderState::moveToSlot(owner->config.rows, to, from);
        drag.finish(saved, GetTickCount64());
        [owner arrange];
    } else {
        const NSPoint p = [self convertPoint:event.locationInWindow fromView:nil];
        const Hit hit = drawing->hit(p.x, p.y);
        if (hit.action == pressed.action && hit.index == pressed.index) [owner activate:hit];
    }
    pressed = {};
}
- (void)cancelOperation:(id)sender {
    (void)sender;
    auto owner = app;
    if (owner->state.reorder.dragging()) {
        owner->state.reorder.finish(false, GetTickCount64());
        pressed = {};
        [owner animate];
        [owner arrange];
    } else if (owner->state.face == Face::Settings) [owner activate:{Action::Done, -1, {}}];
    else [owner closeCard];
}
- (void)keyDown:(NSEvent*)event {
    if (event.keyCode == 53) [self cancelOperation:self];
    else [super keyDown:event];
}
- (void)scrollWheel:(NSEvent*)event {
    auto owner = app;
    auto delta = event.scrollingDeltaY;
    if (owner->config.compact && owner->state.face == Face::Gadget && fabs(event.scrollingDeltaX) > fabs(delta))
        delta = event.scrollingDeltaX;
    owner->state.scroll -= delta * (event.hasPreciseScrollingDeltas ? 1 : 12);
    [owner arrange];
    [owner pointerChanged];
}
- (void)viewDidChangeEffectiveAppearance {
    [super viewDidChangeEffectiveAppearance];
    [app setNeedsThemeUpdate];
}
@end

@implementation MacApp {
    Layout detail;
    int64_t nextRefresh;
}
- (void)setNeedsThemeUpdate {
    [NSObject cancelPreviousPerformRequestsWithTarget:self selector:@selector(arrange) object:nil];
    [self performSelector:@selector(arrange) withObject:nil afterDelay:0];
}
- (void)applicationDidFinishLaunching:(NSNotification*)notification {
    (void)notification;
    card = [GadgetView new];
    card->app = self;
    card->drawing = &layout;
    auto effect = [NSVisualEffectView new];
    effect.material = NSVisualEffectMaterialPopover;
    effect.blendingMode = NSVisualEffectBlendingModeBehindWindow;
    effect.state = NSVisualEffectStateActive;
    [effect addSubview:card];
    card.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    bar = [GadgetView new];
    bar->app = self;
    bar->isBar = YES;
    bar->drawing = &toolbar;
    barPanel = panel(bar, YES);
    DrawingView* tip = [DrawingView new];
    tip->drawing = &detail;
    tooltip = panel(tip, NO);
    state.cliUpdateAvailable = !options.isolated;
    if (options.noTray) {
        isolatedPanel = panel(effect, YES);
        [self arrange];
        [isolatedPanel center];
        [isolatedPanel orderFrontRegardless];
    } else {
        statusItem = [NSStatusBar.systemStatusBar statusItemWithLength:NSSquareStatusItemLength];
        NSStatusBarButton* button = statusItem.button;
        button.image = [NSImage imageWithSystemSymbolName:@"gauge.medium" accessibilityDescription:@"QuotaGadget"];
        button.image.template = YES;
        button.target = self;
        button.action = @selector(statusClick:);
        [button sendActionOn:NSEventMaskLeftMouseUp | NSEventMaskRightMouseUp];
        popover = [NSPopover new];
        popover.behavior = NSPopoverBehaviorTransient;
        popover.delegate = self;
        popover.contentViewController = [NSViewController new];
        popover.contentViewController.view = effect;
        [self arrange];
    }
    if (!fileExists(options.config) && !options.isolated) [self startJob:DiscoverResult{}];
    [self refresh:NO];
    nextRefresh = nowEpochSeconds() + 300;
    timer = [NSTimer scheduledTimerWithTimeInterval:5 repeats:YES block:^(NSTimer* t) {
        (void)t;
        if (nowEpochSeconds() >= self->nextRefresh) {
            self->nextRefresh = nowEpochSeconds() + 300;
            [self refresh:NO];
        }
        [self updateClis:NO];
        [self arrange];
    }];
}
- (void)animate {
    if (animation) return;
    animation = [NSTimer timerWithTimeInterval:1./30 repeats:YES block:^(NSTimer* t) {
        bool moving = self->state.reorder.advance(GetTickCount64());
        bool spinning = self->barPanel.visible && !self->jobs.empty();
        self->state.spin = spinning ? std::fmod(self->state.spin + 12.f, 360.f) : 0;
        if (!moving && !spinning) {
            [t invalidate];
            self->animation = nil;
        }
        [self arrange];
    }];
    [NSRunLoop.mainRunLoop addTimer:animation forMode:NSRunLoopCommonModes];
}
- (void)arrange {
    if (!card || closing) return;
    auto screen = statusItem.button.window.screen ?: card.window.screen ?: NSScreen.mainScreen;
    NSRect work = screen.visibleFrame;
    state.maxWidth = std::max(95., work.size.width - 32);
    state.maxHeight = std::max(94., work.size.height - 62);
    state.now = nowEpochSeconds();
    auto appearance = [NSApp.effectiveAppearance bestMatchFromAppearancesWithNames:
        @[NSAppearanceNameAqua, NSAppearanceNameDarkAqua]];
    state.light = config.lightTheme([appearance isEqualToString:NSAppearanceNameAqua]);
    popover.appearance = [NSAppearance appearanceNamed:state.light ? NSAppearanceNameAqua : NSAppearanceNameDarkAqua];
    layout = makeLayout(config, state);
    state.scroll = layout.scroll;
    const NSSize size = NSMakeSize(layout.width, layout.height);
    if (!NSEqualSizes(size, card.frame.size)) {
        popover.contentSize = size;
        [isolatedPanel setContentSize:size];
        [card setFrame:NSMakeRect(0, 0, size.width, size.height)];
    }
    card.needsDisplay = YES;
    statusItem.button.toolTip = stringValue(formatTraySummary(config.rows, state.now));
    [self pointerChanged];
}
- (void)pointerChanged {
    if (!card.window.visible || (!popover.shown && !isolatedPanel.visible) || closing) {
        hideChild(barPanel);
        hideChild(tooltip);
        return;
    }
    NSPoint mouse = NSEvent.mouseLocation;
    NSPoint inCard = [card convertPoint:[card.window convertPointFromScreen:mouse] fromView:nil];
    const bool inside = NSPointInRect(inCard, card.bounds);
    const bool inBar = barPanel.visible && NSPointInRect(mouse, barPanel.frame);
    const auto hit = inside ? layout.hit(inCard.x, inCard.y) : Hit{};
    const int hovered = hit.action == Action::Detail ? hit.index : -1;
    if (state.hoveredRow != hovered) {
        state.hoveredRow = hovered;
        layout = makeLayout(config, state);
        card.needsDisplay = YES;
    }
    const NSRect owner = [card.window convertRectToScreen:[card convertRect:card.bounds toView:nil]];
    const NSRect work = card.window.screen.visibleFrame;
    if (state.face == Face::Gadget && (inside || inBar)) {
        const NSPoint p = [bar convertPoint:[barPanel convertPointFromScreen:mouse] fromView:nil];
        auto action = inBar ? toolbar.hit(p.x, p.y).action : Action::Surface;
        toolbar = makeMacHoverBarLayout(state.light, config.compact, state.spin, action);
        NSRect r = NSMakeRect(std::clamp(NSMaxX(owner) - toolbar.width, NSMinX(work), NSMaxX(work) - toolbar.width),
                              std::max(NSMinY(work), NSMinY(owner) - toolbar.height), toolbar.width, toolbar.height);
        [barPanel setFrame:r display:YES];
        if (!barPanel.parentWindow) [card.window addChildWindow:barPanel ordered:NSWindowAbove];
        [barPanel orderFront:nil];
        bar.needsDisplay = YES;
        if (!jobs.empty() && !animation) [self animate];
    } else hideChild(barPanel);
    if (hovered >= 0 && static_cast<size_t>(hovered) < config.rows.size()) {
        detail = makeMacTooltipLayout(formatAccountTooltip(config.rows[hovered], state.now), state.light,
                                      NSWidth(work), NSHeight(work));
        const auto size = CGSizeMake(detail.width, detail.height);
        // Keep the Compact tooltip clear of the attached control strip.
        const NSRect anchor = config.compact && barPanel.visible ? NSUnionRect(owner, barPanel.frame) : owner;
        const auto origin = macTooltipOrigin(anchor, work, size, config.compact);
        [tooltip setFrame:{origin, size} display:YES];
        if (!tooltip.parentWindow) [card.window addChildWindow:tooltip ordered:NSWindowAbove];
        [tooltip orderFront:nil];
        tooltip.contentView.needsDisplay = YES;
    } else hideChild(tooltip);
}
- (void)showCard {
    if (popover && !popover.shown) {
        [self arrange];
        [popover showRelativeToRect:statusItem.button.bounds ofView:statusItem.button preferredEdge:NSMinYEdge];
    }
    [card.window makeFirstResponder:card];
}
- (void)closeCard {
    [popover performClose:nil];
    if (isolatedPanel) [NSApp terminate:nil];
}
- (void)popoverDidClose:(NSNotification*)notification {
    (void)notification;
    state.reorder = {};
    state.hoveredRow = -1;
    hideChild(tooltip);
    hideChild(barPanel);
}
- (void)statusClick:(id)sender {
    (void)sender;
    NSEvent* event = NSApp.currentEvent;
    if (event.type == NSEventTypeRightMouseUp || (event.modifierFlags & NSEventModifierFlagControl)) {
        [self quickMenu:event inView:statusItem.button];
    } else if (popover.shown) [self closeCard];
    else [self showCard];
}
- (void)quickMenu:(NSEvent*)event inView:(NSView*)source {
    hideChild(tooltip);
    auto menu = [NSMenu new];
    for (const auto& entry : macQuickMenu(config.compact)) {
        auto item = [menu addItemWithTitle:stringValue(entry.label) action:@selector(menuAction:) keyEquivalent:@""];
        item.target = self;
        item.tag = static_cast<NSInteger>(entry.action);
        item.state = entry.checked ? NSControlStateValueOn : NSControlStateValueOff;
    }
    [NSMenu popUpContextMenu:menu withEvent:event forView:source];
}
- (void)menuAction:(NSMenuItem*)item {
    [self activate:{static_cast<Action>(item.tag), -1, {}}];
}
- (void)activate:(Hit)hit {
    switch (hit.action) {
    case Action::Refresh: [self refresh:YES]; break;
    case Action::ToggleCompact:
        config.compact = !config.compact;
        if (![self save]) config.compact = !config.compact;
        [[fallthrough]];
    case Action::Settings:
    case Action::Done:
        state.face = hit.action == Action::Settings ? Face::Settings : Face::Gadget;
        state.scroll = 0;
        state.reorder = {};
        [self showCard];
        break;
    case Action::Remove:
        if (hit.index >= 0 && static_cast<size_t>(hit.index) < config.rows.size()) {
            state.reorder = {};
            auto removed = std::move(config.rows[hit.index]);
            config.rows.erase(config.rows.begin() + hit.index);
            if ([self save]) [self saveCache];
            else config.rows.insert(config.rows.begin() + hit.index, std::move(removed));
        }
        break;
    case Action::AddCodex: [self add:ProviderKind::Codex]; break;
    case Action::AddClaude: [self add:ProviderKind::Claude]; break;
    case Action::AddAntigravity: [self add:ProviderKind::Antigravity]; break;
    case Action::Cancel:
        for (const auto& j : jobs)
            if (std::holds_alternative<AddAccountResult>(j->result)) j->cancel.requestStop();
        state.status = L"Cancelling sign-in…";
        break;
    case Action::StartWithWindows: {
        bool desired = !config.startWithWindows;
        if (!options.isolated && !setLaunchAtLogin(desired)) {
            state.status = L"Check Login Items in System Settings.";
            break;
        }
        config.startWithWindows = desired;
        if (![self save]) {
            config.startWithWindows = !desired;
            if (!options.isolated) setLaunchAtLogin(!desired);
        }
        break;
    }
    case Action::ThemeAuto:
    case Action::ThemeDark:
    case Action::ThemeLight: {
        auto old = config.theme;
        config.theme = hit.action == Action::ThemeLight ? "light" : hit.action == Action::ThemeDark ? "dark" : "auto";
        if (![self save]) config.theme = std::move(old);
        break;
    }
    case Action::AutoUpdateClis:
        config.autoUpdateClis = !config.autoUpdateClis;
        if (![self save]) config.autoUpdateClis = !config.autoUpdateClis;
        break;
    case Action::UpdateClis: [self updateClis:YES]; break;
    case Action::Hide: [self closeCard]; return;
    case Action::Quit: [NSApp terminate:nil]; return;
    default: return;
    }
    [self arrange];
}
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication*)sender {
    (void)sender;
    closing = true;
    [timer invalidate];
    [animation invalidate];
    for (const auto& job : jobs) job->cancel.requestStop();
    return jobs.empty() ? NSTerminateNow : NSTerminateLater;
}
@end

int main(int argc, char** argv) {
    @autoreleasepool {
        try {
            [NSApplication sharedApplication];
            __attribute__((objc_precise_lifetime)) MacApp* app = [MacApp new];
            std::vector<std::wstring> args;
            std::vector<wchar_t*> pointers;
            for (int i = 0; i < argc; ++i) args.push_back(utf8ToWide(argv[i]));
            for (auto& arg : args) pointers.push_back(arg.data());
            app->options = parseAppOptions(argc, pointers.data());
            app->home = parentPath(app->options.config);
            app->cache = joinPath(app->home, L"cache.json");
            app->config = loadConfigFile(app->options.config);
            loadCacheFile(app->cache, app->config);
            app->schedule.emplace(nowEpochSeconds(), app->config.lastCliUpdateUtc,
                                  app->config.cliUpdateRetryUtc, app->config.cliUpdateRetryMask);
            [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
            NSApp.delegate = app;
            [NSApp run];
            return 0;
        } catch (const std::exception&) {
            std::fputs("Unable to open QuotaGadget. Check the arguments and settings directory.\n", stderr);
            return 1;
        }
    }
}
