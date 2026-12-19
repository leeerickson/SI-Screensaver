// The clock screen: the SI logo with the time, date, weather and a message,
// bouncing around a black screen. Same layout and colours as the Windows clock.
#import <Cocoa/Cocoa.h>

typedef NS_ENUM(NSInteger, SIClockStatus) {
    SIClockStatusClock = 0,
    SIClockStatusReconnecting = 1,
};

@interface SIClockView : NSView
@property (nonatomic) SIClockStatus status;
- (void)startAnimating;
- (void)stopAnimating;
- (void)settingsChanged;        // re-reads the logo and sizes
- (void)centerCard;             // for screenshots
- (void)renderNow;              // draw one frame straight away
@end
