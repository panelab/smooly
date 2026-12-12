#import <AppKit/AppKit.h>
#import <Sparkle/Sparkle.h>
#include "updater.h"

// smooly lives in the menu bar (LSUIElement), so Sparkle's windows would open behind the
// app in front. Bring smooly forward whenever Sparkle shows something, and let scheduled
// checks use Sparkle's gentle reminders instead of stealing focus.
@interface SmoolyUpdaterUI : NSObject <SPUStandardUserDriverDelegate>
@end
@implementation SmoolyUpdaterUI
- (BOOL)supportsGentleScheduledUpdateReminders { return YES; }
- (void)standardUserDriverWillHandleShowingUpdate:(BOOL)handleShowingUpdate forUpdate:(SUAppcastItem*)update state:(SPUUserUpdateState*)state {
    (void)update; (void)state;
    if (handleShowingUpdate) [NSApp activateIgnoringOtherApps:YES];
}
@end

static SPUStandardUpdaterController* s_ctl = nil;
static SmoolyUpdaterUI* s_ui = nil;

namespace smooly::updater {
bool available() { return true; }
QString unavailableReason() { return {}; }
void start(bool automatic) {
    if (s_ctl) return;
    s_ui = [SmoolyUpdaterUI new];
    s_ctl = [[SPUStandardUpdaterController alloc] initWithStartingUpdater:YES updaterDelegate:nil userDriverDelegate:s_ui];
    s_ctl.updater.automaticallyChecksForUpdates = automatic;
}
void setAutomatic(bool on) { if (s_ctl) s_ctl.updater.automaticallyChecksForUpdates = on; }
void checkNow() {
    if (!s_ctl) start(true);
    [NSApp activateIgnoringOtherApps:YES];
    [s_ctl checkForUpdates:nil];
}
}
