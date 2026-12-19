// The macOS screensaver (SI Screensaver.saver). macOS makes one of these views
// for each screen; each one shows that monitor's pages, or the clock.
#import <ScreenSaver/ScreenSaver.h>
#import "SIConfig.h"
#import "SIClockView.h"
#import "SIDisplayView.h"
#import "SISettings.h"

@interface SIScreensaverView : ScreenSaverView
@property (strong) SIDisplayView *display;
@property (strong) SIClockView *previewClock;
@property (strong) SISettingsController *settings;
@property BOOL started;
@end

@implementation SIScreensaverView

- (instancetype)initWithFrame:(NSRect)frame isPreview:(BOOL)isPreview
{
    if ((self = [super initWithFrame:frame isPreview:isPreview])) {
        self.animationTimeInterval = 1.0;     // our own timers do the drawing
        self.wantsLayer = YES;
        self.layer.backgroundColor = CGColorGetConstantColor(kCGColorBlack);
        // Since macOS 14 the screensaver host keeps running (and playing the
        // pages' sound) after the screensaver is dismissed; this tells us when.
        [[NSDistributedNotificationCenter defaultCenter] addObserver:self selector:@selector(willStop:)
                                                                name:@"com.apple.screensaver.willstop" object:nil];
    }
    return self;
}

- (void)dealloc
{
    [[NSDistributedNotificationCenter defaultCenter] removeObserver:self];
}

- (BOOL)isOpaque { return YES; }

- (void)drawRect:(NSRect)rect
{
    [[NSColor blackColor] setFill];
    NSRectFill(rect);
}

- (void)startAnimation
{
    [super startAnimation];
    if (self.started) return;
    self.started = YES;
    static BOOL logged;
    if (!logged && !self.isPreview) { logged = YES; [SIStore logStart:@"screensaver"]; }
    [[SIServices shared] start];
    if (self.isPreview) {
        // The small preview in System Settings: just the clock.
        self.previewClock = [[SIClockView alloc] initWithFrame:self.bounds];
        self.previewClock.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
        [self addSubview:self.previewClock];
        [self.previewClock startAnimating];
        return;
    }
    NSScreen *screen = self.window.screen ?: [NSScreen mainScreen];
    NSInteger idx = SIMonitorIndexForScreen(screen);
    self.display = [[SIDisplayView alloc] initWithFrame:self.bounds monitor:idx];
    self.display.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    [self addSubview:self.display];
    [self.display start];
}

- (void)teardown
{
    self.started = NO;
    [self.display stop];
    [self.display removeFromSuperview];
    self.display = nil;
    [self.previewClock stopAnimating];
    [self.previewClock removeFromSuperview];
    self.previewClock = nil;
}

- (void)stopAnimation
{
    [self teardown];
    [super stopAnimation];
}

- (void)willStop:(NSNotification *)n
{
    if (self.isPreview) return;
    [self teardown];
    // The host process isn't ended by macOS 14+; leaving it running keeps
    // web pages alive in the background, so end it once we're hidden.
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(1.0 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        if ([SIStore insideScreenSaverHost]) exit(0);
    });
}

- (void)animateOneFrame
{
}

- (BOOL)hasConfigureSheet { return YES; }

- (NSWindow *)configureSheet
{
    [[SIServices shared] start];
    self.settings = [[SISettingsController alloc] initForScreenSaver:YES];
    __weak SIScreensaverView *weakSelf = self;
    self.settings.onClose = ^(BOOL saved) {
        if (saved && weakSelf.previewClock) [weakSelf.previewClock settingsChanged];
    };
    return self.settings.window;
}

@end
