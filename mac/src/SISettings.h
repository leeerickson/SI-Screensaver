// The Settings window, used by both the screensaver (as its Options sheet)
// and the SI Screensaver app.
#import <Cocoa/Cocoa.h>
#import "SIConfig.h"

@interface SISettingsController : NSObject <NSWindowDelegate>
@property (readonly, strong) NSWindow *window;
@property (copy) void (^onClose)(BOOL saved);
@property (copy) void (^onStartSignage)(void);    // app only
@property (copy) void (^onInstallSaver)(void);    // app only
@property (copy) BOOL (^onApplyAutostart)(BOOL on); // app only
- (instancetype)initForScreenSaver:(BOOL)inSaver;
@end

void SIIdentifyMonitors(void);
void SIShowLog(BOOL canReveal);
