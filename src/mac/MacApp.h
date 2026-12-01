#pragma once
#import <AppKit/AppKit.h>
#include "RendererMac.h"
#include "platform/FileSystem.h"
#include "ui/WorkerQueue.h"

struct MacJob {
    qg::WorkerResult result;
    qg::CancelSource cancel;
    bool repeat = false;
    explicit MacJob(qg::WorkerResult work) : result(std::move(work)) {}
};

@class GadgetView;
@interface MacApp : NSObject <NSApplicationDelegate, NSPopoverDelegate> {
@public
    qg::AppOptions options;
    qg::AppConfig config;
    qg::View state;
    qg::Layout layout, toolbar;
    std::wstring home, cache;
    std::optional<qg::cliUpdate::CliUpdateSchedule> schedule;
    std::vector<std::shared_ptr<MacJob>> jobs;
    bool closing;
    NSPopover *popover;
    NSStatusItem *statusItem;
    GadgetView *card, *bar;
    NSPanel *barPanel, *tooltip, *isolatedPanel;
    NSTimer *timer, *animation;
}
- (void)setNeedsThemeUpdate;
- (void)arrange;
- (void)animate;
- (void)showCard;
- (void)closeCard;
- (void)activate:(qg::Hit)hit;
- (void)quickMenu:(NSEvent *)event inView:(NSView *)source;
- (void)pointerChanged;
@end

@interface MacApp (Tasks)
- (BOOL)save;
- (void)saveCache;
- (void)startJob:(qg::WorkerResult)work;
- (void)refresh:(BOOL)manual;
- (void)add:(qg::ProviderKind)provider;
- (void)updateClis:(BOOL)manual;
@end
