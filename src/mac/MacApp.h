#pragma once
#import <AppKit/AppKit.h>
#include "RendererMac.h"
#include "ui/AppModel.h"
#include "platform/Handles.h"
#include <memory>

struct MacJob {
    qg::WorkerResult result;
    qg::CancelSource cancel;
    explicit MacJob(qg::WorkerResult work) : result(std::move(work)) {}
};

@class GadgetView;
@interface MacApp : NSObject <NSApplicationDelegate, NSPopoverDelegate> {
@public
    std::optional<qg::AppModel> model;
    qg::Layout layout, toolbar;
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
- (void)startJob:(qg::WorkerResult)work;
- (void)refresh:(BOOL)manual;
- (void)add:(qg::ProviderKind)provider;
- (void)updateClis:(BOOL)manual;
@end
