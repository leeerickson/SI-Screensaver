// One monitor's signage: its web pages (rotating, reloading, recovering) with
// the clock screen on top whenever there is nothing to show.
#import <Cocoa/Cocoa.h>
#import "SIClockView.h"

@interface SIDisplayView : NSView
@property (readonly) NSInteger monitorIndex;
@property (readonly, strong) SIClockView *clock;
@property (copy) void (^onEvent)(NSString *what);   // for the self-test
- (instancetype)initWithFrame:(NSRect)frame monitor:(NSInteger)index;
- (void)start;
- (void)stop;           // stops pages and timers (sound stops too)
- (void)snapshotVisiblePage:(void (^)(NSImage *image))done;
@end
