// SI Screensaver.app: the settings window, full-screen signage (the Mac
// version of "SI Signage (full screen)"), starting at login, and installing
// the screensaver that is bundled inside it.
//
//   SI Screensaver                  opens Settings
//   SI Screensaver --signage        full-screen signage (used at login)
//   SI Screensaver --self-test DIR  CI check: renders screenshots into DIR
#import <Cocoa/Cocoa.h>
#import <IOKit/pwr_mgt/IOPMLib.h>
#import "SIConfig.h"
#import "SIClockView.h"
#import "SIDisplayView.h"
#import "SISettings.h"

#define AGENT_LABEL @"com.streamingidiot.siscreensaver.signage"

@interface SISignageWindow : NSWindow
@end
@implementation SISignageWindow
- (BOOL)canBecomeKeyWindow { return YES; }
- (BOOL)canBecomeMainWindow { return YES; }
@end

@interface SIAppDelegate : NSObject <NSApplicationDelegate>
@property (strong) SISettingsController *settings;
@property (strong) NSMutableArray<NSWindow *> *signage;
@property (strong) id monitor;
@property NSPoint mouseStart;
@property BOOL mouseKnown, launchedForSignage;
@property IOPMAssertionID awake;
@property (copy) NSString *selfTestDir;
@end

@implementation SIAppDelegate

/* ---- start at login ---- */

- (NSString *)agentPath
{
    return [NSHomeDirectory() stringByAppendingPathComponent:
        [NSString stringWithFormat:@"Library/LaunchAgents/%@.plist", AGENT_LABEL]];
}

// A per-user launch agent that opens the signage at login. Rewritten on every
// launch while it's on, so it follows the app if it's moved.
- (BOOL)applyAutostart:(BOOL)on
{
    NSString *path = [self agentPath];
    if (!on) {
        if ([[NSFileManager defaultManager] fileExistsAtPath:path]) {
            [[NSFileManager defaultManager] removeItemAtPath:path error:nil];
            [SIStore log:@"start at login: off"];
        }
        return YES;
    }
    NSDictionary *plist = @{
        @"Label": AGENT_LABEL,
        @"ProgramArguments": @[ [NSBundle mainBundle].executablePath, @"--signage" ],
        @"RunAtLoad": @YES,
        @"LimitLoadToSessionType": @"Aqua",
        @"ProcessType": @"Interactive",
    };
    NSDictionary *old = [NSDictionary dictionaryWithContentsOfFile:path];
    if ([old isEqualToDictionary:plist]) return YES;
    [[NSFileManager defaultManager] createDirectoryAtPath:[path stringByDeletingLastPathComponent]
                              withIntermediateDirectories:YES attributes:nil error:nil];
    NSError *err = nil;
    NSData *d = [NSPropertyListSerialization dataWithPropertyList:plist format:NSPropertyListXMLFormat_v1_0
                                                          options:0 error:&err];
    BOOL ok = d && [d writeToFile:path atomically:YES];
    [SIStore log:@"start at login: %@ (%@)", ok ? @"on" : @"couldn't write the launch agent", path];
    return ok;
}

/* ---- settings ---- */

- (void)showSettings
{
    if (self.settings && self.settings.window.isVisible) {
        [self.settings.window makeKeyAndOrderFront:nil];
        [NSApp activateIgnoringOtherApps:YES];
        return;
    }
    self.settings = [[SISettingsController alloc] initForScreenSaver:NO];
    __weak SIAppDelegate *weakSelf = self;
    self.settings.onApplyAutostart = ^BOOL(BOOL on) { return [weakSelf applyAutostart:on]; };
    self.settings.onStartSignage = ^{ [weakSelf startSignage]; };
    self.settings.onInstallSaver = ^{ [weakSelf installSaver]; };
    self.settings.onClose = ^(BOOL saved) {
        if (!weakSelf.signage.count) [NSApp terminate:nil];
    };
    [self.settings.window makeKeyAndOrderFront:nil];
    [NSApp activateIgnoringOtherApps:YES];
}

- (void)installSaver
{
    NSString *saver = [[NSBundle mainBundle] pathForResource:@"SI Screensaver" ofType:@"saver"];
    if (!saver) { NSBeep(); return; }
    // Opening a .saver makes System Settings offer to install it.
    [[NSWorkspace sharedWorkspace] openURL:[NSURL fileURLWithPath:saver]];
}

/* ---- signage ---- */

- (void)startSignage
{
    [self stopSignageWindows];
    [SIStore logStart:@"signage"];
    [[SIServices shared] start];
    SIConfig *cfg = [SIServices shared].config;
    self.signage = [NSMutableArray array];
    NSArray<NSScreen *> *screens = SIOrderedScreens();
    for (NSUInteger i = 0; i < screens.count; i++) {
        NSRect f = screens[i].frame;
        SISignageWindow *w = [[SISignageWindow alloc] initWithContentRect:f styleMask:NSWindowStyleMaskBorderless
                                                                  backing:NSBackingStoreBuffered defer:NO];
        w.releasedWhenClosed = NO;
        w.level = NSMainMenuWindowLevel + 2;
        w.backgroundColor = [NSColor blackColor];
        w.collectionBehavior = NSWindowCollectionBehaviorCanJoinAllSpaces | NSWindowCollectionBehaviorStationary |
                               NSWindowCollectionBehaviorIgnoresCycle;
        w.hasShadow = NO;
        [w setFrame:f display:NO];
        SIDisplayView *d = [[SIDisplayView alloc] initWithFrame:NSMakeRect(0, 0, f.size.width, f.size.height)
                                                        monitor:(NSInteger)i];
        w.contentView = d;
        [w makeKeyAndOrderFront:nil];
        [d start];
        [self.signage addObject:w];
    }
    [NSApp setPresentationOptions:NSApplicationPresentationHideDock | NSApplicationPresentationHideMenuBar];
    [NSApp activateIgnoringOtherApps:YES];
    [NSCursor hide];
    self.mouseKnown = NO;
    if (!self.awake)
        IOPMAssertionCreateWithName(kIOPMAssertionTypePreventUserIdleDisplaySleep, kIOPMAssertionLevelOn,
                                    CFSTR("SI Screensaver signage is showing"), &_awake);
    SICloseOn mode = self.launchedForSignage && cfg.autostart ? SICloseOnHotkey : (SICloseOn)cfg.closeOn;
    [SIStore log:@"signage: %lu screen(s), closes on %@", (unsigned long)screens.count,
                 mode == SICloseOnAny ? @"mouse or key" : mode == SICloseOnKeyboard ? @"key" : @"Ctrl+Shift+Q only"];
    __weak SIAppDelegate *weakSelf = self;
    if (!self.monitor) {
        self.monitor = [NSEvent addLocalMonitorForEventsMatchingMask:
            NSEventMaskKeyDown | NSEventMaskMouseMoved | NSEventMaskLeftMouseDown | NSEventMaskRightMouseDown |
            NSEventMaskOtherMouseDown | NSEventMaskScrollWheel | NSEventMaskLeftMouseDragged
                                                             handler:^NSEvent *(NSEvent *e) {
            return [weakSelf signageEvent:e] ? nil : e;
        }];
    }
}

// Returns YES when the event closed the signage (and should be swallowed).
- (BOOL)signageEvent:(NSEvent *)e
{
    if (!self.signage.count) return NO;
    SIConfig *cfg = [SIServices shared].config;
    SICloseOn mode = self.launchedForSignage && cfg.autostart ? SICloseOnHotkey : (SICloseOn)cfg.closeOn;
    if (e.type == NSEventTypeKeyDown) {
        NSEventModifierFlags m = e.modifierFlags & NSEventModifierFlagDeviceIndependentFlagsMask;
        BOOL hotkey = (m & NSEventModifierFlagControl) && (m & NSEventModifierFlagShift) &&
                      [e.charactersIgnoringModifiers.lowercaseString isEqualToString:@"q"];
        if (hotkey || mode != SICloseOnHotkey) { [self stopSignage]; return YES; }
        return NO;
    }
    if (mode != SICloseOnAny) return NO;
    if (e.type == NSEventTypeMouseMoved || e.type == NSEventTypeLeftMouseDragged) {
        NSPoint p = [NSEvent mouseLocation];
        if (!self.mouseKnown) { self.mouseKnown = YES; self.mouseStart = p; return NO; }
        if (fabs(p.x - self.mouseStart.x) <= 12 && fabs(p.y - self.mouseStart.y) <= 12) return NO;
    }
    [self stopSignage];
    return YES;
}

- (void)stopSignageWindows
{
    for (NSWindow *w in self.signage) {
        [(SIDisplayView *)w.contentView stop];
        [w orderOut:nil];
    }
    [self.signage removeAllObjects];
}

- (void)stopSignage
{
    [SIStore log:@"signage closed"];
    [self stopSignageWindows];
    [NSApp setPresentationOptions:NSApplicationPresentationDefault];
    [NSCursor unhide];
    if (self.awake) { IOPMAssertionRelease(self.awake); self.awake = 0; }
    if (self.launchedForSignage) [NSApp terminate:nil];
    else [self showSettings];
}

- (void)screensChanged:(NSNotification *)n
{
    if (!self.signage.count) return;
    [SIStore log:@"screens changed; restarting the signage"];
    [self startSignage];
}

/* ---- app ---- */

- (void)buildMenu
{
    NSMenu *bar = [NSMenu new];
    NSMenuItem *appItem = [NSMenuItem new];
    [bar addItem:appItem];
    NSMenu *app = [NSMenu new];
    [app addItemWithTitle:[@"About " stringByAppendingString:SI_APP_NAME]
                   action:@selector(orderFrontStandardAboutPanel:) keyEquivalent:@""];
    [app addItem:[NSMenuItem separatorItem]];
    [app addItemWithTitle:@"Start signage" action:@selector(menuStartSignage:) keyEquivalent:@"s"].keyEquivalentModifierMask =
        NSEventModifierFlagCommand | NSEventModifierFlagShift;
    [app addItemWithTitle:@"Settings\u2026" action:@selector(menuSettings:) keyEquivalent:@","];
    [app addItem:[NSMenuItem separatorItem]];
    [app addItemWithTitle:[@"Quit " stringByAppendingString:SI_APP_NAME] action:@selector(terminate:) keyEquivalent:@"q"];
    appItem.submenu = app;
    NSMenuItem *editItem = [NSMenuItem new];
    [bar addItem:editItem];
    NSMenu *edit = [[NSMenu alloc] initWithTitle:@"Edit"];
    [edit addItemWithTitle:@"Undo" action:NSSelectorFromString(@"undo:") keyEquivalent:@"z"];
    [edit addItemWithTitle:@"Redo" action:NSSelectorFromString(@"redo:") keyEquivalent:@"Z"];
    [edit addItem:[NSMenuItem separatorItem]];
    [edit addItemWithTitle:@"Cut" action:@selector(cut:) keyEquivalent:@"x"];
    [edit addItemWithTitle:@"Copy" action:@selector(copy:) keyEquivalent:@"c"];
    [edit addItemWithTitle:@"Paste" action:@selector(paste:) keyEquivalent:@"v"];
    [edit addItemWithTitle:@"Select All" action:@selector(selectAll:) keyEquivalent:@"a"];
    editItem.submenu = edit;
    NSApp.mainMenu = bar;
}

- (void)menuStartSignage:(id)sender
{
    [self.settings.window orderOut:nil];
    self.settings = nil;
    [self startSignage];
}

- (void)menuSettings:(id)sender
{
    if (self.signage.count) return;
    [self showSettings];
}

- (void)applicationDidFinishLaunching:(NSNotification *)n
{
    [self buildMenu];
    [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(screensChanged:)
                                                 name:NSApplicationDidChangeScreenParametersNotification object:nil];
    SIConfig *local = [SIStore loadLocal];
    if (local.autostart) [self applyAutostart:YES];
    if (self.selfTestDir) { [self runSelfTest]; return; }
    if (self.launchedForSignage) [self startSignage];
    else [self showSettings];
}

- (BOOL)applicationShouldHandleReopen:(NSApplication *)app hasVisibleWindows:(BOOL)flag
{
    if (!self.signage.count) [self showSettings];
    return YES;
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)app { return NO; }

/* ------------------------------------------------------------------ */
/* Self-test for CI: renders the clock, Settings, a live web page, the */
/* reconnecting screen, and checks the settings file round trip.       */
/* ------------------------------------------------------------------ */

static BOOL save_png(NSBitmapImageRep *rep, NSString *path)
{
    NSData *d = [rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
    BOOL ok = [d writeToFile:path atomically:YES];
    printf("%s %s\n", ok ? "wrote" : "FAILED to write", path.UTF8String);
    return ok;
}

static NSBitmapImageRep *layer_png(NSView *v)
{
    NSSize s = v.bounds.size;
    NSBitmapImageRep *rep = [[NSBitmapImageRep alloc]
        initWithBitmapDataPlanes:NULL pixelsWide:(NSInteger)s.width pixelsHigh:(NSInteger)s.height
                   bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO
                  colorSpaceName:NSCalibratedRGBColorSpace bytesPerRow:0 bitsPerPixel:0];
    NSGraphicsContext *g = [NSGraphicsContext graphicsContextWithBitmapImageRep:rep];
    [v.layer renderInContext:g.CGContext];
    return rep;
}

static void spin(double secs, BOOL (^until)(void))
{
    NSDate *end = [NSDate dateWithTimeIntervalSinceNow:secs];
    while ([end timeIntervalSinceNow] > 0 && !(until && until())) {
        @autoreleasepool {
            [[NSRunLoop currentRunLoop] runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
        }
    }
}

- (void)runSelfTest
{
    NSString *dir = self.selfTestDir;
    [[NSFileManager defaultManager] createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil];
    int failures = 0;
    setenv("SI_LOG_STDERR", "1", 1);

    // 1. Settings file: write, read back, and read a Windows-style UTF-16 file.
    SIConfig *c = [SIConfig defaultConfig];
    c.playlists[0] = @"09:00-17:00 https://example.com/day 30\n# note\nexample.org";
    c.message = @"Welcome to Dancers Inc";
    c.city = @"Portland";
    c.color = 0;
    NSString *ini = [dir stringByAppendingPathComponent:@"roundtrip.ini"];
    [c writeINIToPath:ini monitors:2];
    SIConfig *r = [SIConfig defaultConfig];
    BOOL ok = [r readINIAtPath:ini localKeys:YES] && [r.playlists[0] isEqualToString:c.playlists[0]] &&
              [r.message isEqualToString:c.message] && [r.playlists[1] isEqualToString:SI_BUILTIN_URL];
    NSArray<SIItem *> *items = [r itemsForMonitor:0];
    ok = ok && items.count == 2 && items[0].start == 9 * 60 && items[0].end == 17 * 60 && items[0].secs == 30 &&
         [items[1].url isEqualToString:@"https://example.org"] && [items[0] activeAtMinute:12 * 60] &&
         ![items[0] activeAtMinute:18 * 60];
    NSString *win = @"[General]\r\nRotateSeconds=20\r\n[Clock]\r\nMessage=Hi from Windows\r\nLogo=C:\\logo.png\r\n"
                    @"[Monitor1]\r\nItems=1\r\nItem1=17:00-09:00 https://example.com/night\r\n";
    NSMutableData *w16 = [NSMutableData dataWithBytes:"\xFF\xFE" length:2];
    [w16 appendData:[win dataUsingEncoding:NSUTF16LittleEndianStringEncoding]];
    SIConfig *wc = [SIConfig defaultConfig];
    ok = ok && [wc readINIData:w16 localKeys:NO] && wc.rotateSecs == 20 && [wc.message isEqualToString:@"Hi from Windows"] &&
         wc.logo.length == 0 && [[wc itemsForMonitor:3][0] activeAtMinute:2 * 60];
    printf("settings file round trip: %s\n", ok ? "ok" : "FAILED");
    if (!ok) failures++;

    // 2. Clock screen, 1920x1080, with weather, message and "Reconnecting...".
    [[SIServices shared] start];
    SIConfig *shown = [SIServices shared].config;
    shown.message = @"Welcome to Dancers Inc";
    shown.timeFormat = 1;
    shown.color = 0;
    shown.size = 1;
    [SIServices shared].weatherOverride = @"51\u00B0F  Overcast  \u00B7  Portland";
    NSWindow *cw = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 1920, 1080) styleMask:NSWindowStyleMaskBorderless
                                                 backing:NSBackingStoreBuffered defer:NO];
    cw.releasedWhenClosed = NO;
    SIClockView *clock = [[SIClockView alloc] initWithFrame:NSMakeRect(0, 0, 1920, 1080)];
    cw.contentView = clock;
    [cw orderFrontRegardless];
    clock.status = SIClockStatusReconnecting;
    [clock centerCard];
    spin(0.3, nil);
    if (!save_png(layer_png(clock), [dir stringByAppendingPathComponent:@"clock-1920x1080.png"])) failures++;
    shown.color = 2;
    shown.size = 0;
    shown.showSeconds = YES;
    clock.status = SIClockStatusClock;
    [clock settingsChanged];
    [clock centerCard];
    if (!save_png(layer_png(clock), [dir stringByAppendingPathComponent:@"clock-cyan-small.png"])) failures++;
    [cw orderOut:nil];
    [SIServices shared].weatherOverride = nil;

    // 3. Settings window.
    SISettingsController *s = [[SISettingsController alloc] initForScreenSaver:NO];
    [s.window orderFrontRegardless];
    spin(0.5, nil);
    // The window's frame view, so the dark background is in the picture too.
    NSView *content = s.window.contentView.superview ?: s.window.contentView;
    NSBitmapImageRep *rep = [content bitmapImageRepForCachingDisplayInRect:content.bounds];
    [content cacheDisplayInRect:content.bounds toBitmapImageRep:rep];
    if (!save_png(rep, [dir stringByAppendingPathComponent:@"settings.png"])) failures++;
    [s.window orderOut:nil];

    // 4. A live page, then a page that can't load (Reconnecting...).
    shown.playlists[0] = @"https://example.com/";
    shown.reloadMins = 0;
    NSWindow *pw = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 1280, 720) styleMask:NSWindowStyleMaskBorderless
                                                 backing:NSBackingStoreBuffered defer:NO];
    pw.releasedWhenClosed = NO;
    SIDisplayView *d = [[SIDisplayView alloc] initWithFrame:NSMakeRect(0, 0, 1280, 720) monitor:0];
    pw.contentView = d;
    [pw orderFrontRegardless];
    __block NSMutableArray *events = [NSMutableArray array];
    d.onEvent = ^(NSString *what) { [events addObject:what]; printf("monitor 1: %s\n", what.UTF8String); };
    [d start];
    spin(25, ^BOOL { return [events containsObject:@"shown https://example.com/"]; });
    BOOL pageOK = [events containsObject:@"shown https://example.com/"];
    printf("live page: %s\n", pageOK ? "ok" : "FAILED");
    if (!pageOK) failures++;
    __block BOOL snapped = NO;
    [d snapshotVisiblePage:^(NSImage *img) {
        if (img) {
            NSBitmapImageRep *br = [NSBitmapImageRep imageRepWithData:img.TIFFRepresentation];
            save_png(br, [dir stringByAppendingPathComponent:@"page.png"]);
        }
        snapped = YES;
    }];
    spin(5, ^BOOL { return snapped; });
    [d stop];

    shown.playlists[0] = @"https://nothing-here.invalid/";
    [events removeAllObjects];
    [d start];
    spin(20, ^BOOL { return [events containsObject:@"reconnecting"]; });
    BOOL recOK = [events containsObject:@"reconnecting"];
    printf("unreachable page shows Reconnecting: %s\n", recOK ? "ok" : "FAILED");
    if (!recOK) failures++;
    [d.clock centerCard];
    save_png(layer_png(d), [dir stringByAppendingPathComponent:@"reconnecting.png"]);
    [d stop];

    printf("self-test: %s\n", failures ? "FAILED" : "passed");
    fflush(stdout);
    exit(failures ? 1 : 0);
}

@end

int main(int argc, const char *argv[])
{
    @autoreleasepool {
        NSApplication *app = [NSApplication sharedApplication];
        SIAppDelegate *delegate = [SIAppDelegate new];
        for (int i = 1; i < argc; i++) {
            if (!strcmp(argv[i], "--signage") || !strcmp(argv[i], "/signage") || !strcmp(argv[i], "/s"))
                delegate.launchedForSignage = YES;
            else if (!strcmp(argv[i], "--self-test") && i + 1 < argc)
                delegate.selfTestDir = [NSString stringWithUTF8String:argv[++i]];
        }
        app.delegate = delegate;
        app.activationPolicy = NSApplicationActivationPolicyRegular;
        [app run];
    }
    return 0;
}
