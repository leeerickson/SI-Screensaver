#import "SISettings.h"

@interface SIFlippedView : NSView
@end
@implementation SIFlippedView
- (BOOL)isFlipped { return YES; }
@end

static NSColor *rgb(int r, int g, int b) { return [NSColor colorWithSRGBRed:r / 255.0 green:g / 255.0 blue:b / 255.0 alpha:1]; }

@interface SISettingsController ()
@property (readwrite, strong) NSWindow *window;
@property BOOL inSaver, closed;
@property (strong) NSView *doc;
@property (strong) NSMutableArray<NSTextView *> *pageViews;
@property NSInteger monitors;
@property (strong) NSTextField *rotate, *reload, *city, *message, *logo, *shared;
@property (strong) NSButton *mute, *secs, *date, *autostart;
@property (strong) NSPopUpButton *timeFmt, *color, *size, *units, *closeOn;
@property (strong) SIConfig *base;     // settings the form started from
@end

@implementation SISettingsController

/* ---- small builders (top-down coordinates) ---- */

- (NSTextField *)label:(NSString *)t x:(CGFloat)x y:(CGFloat)y w:(CGFloat)w
{
    NSTextField *l = [NSTextField labelWithString:t];
    l.frame = NSMakeRect(x, y + 3, w, 18);
    l.lineBreakMode = NSLineBreakByTruncatingTail;
    [self.doc addSubview:l];
    return l;
}

- (NSTextField *)hint:(NSString *)t x:(CGFloat)x y:(CGFloat)y w:(CGFloat)w h:(CGFloat)h
{
    NSTextField *l = [NSTextField wrappingLabelWithString:t];
    l.frame = NSMakeRect(x, y, w, h);
    l.font = [NSFont systemFontOfSize:11.5];
    l.textColor = [NSColor secondaryLabelColor];
    l.selectable = NO;
    [self.doc addSubview:l];
    return l;
}

- (NSTextField *)field:(CGFloat)x y:(CGFloat)y w:(CGFloat)w
{
    NSTextField *f = [NSTextField textFieldWithString:@""];
    f.frame = NSMakeRect(x, y, w, 24);
    [self.doc addSubview:f];
    return f;
}

- (NSButton *)check:(NSString *)t x:(CGFloat)x y:(CGFloat)y w:(CGFloat)w
{
    NSButton *b = [NSButton checkboxWithTitle:t target:nil action:nil];
    b.frame = NSMakeRect(x, y + 2, w, 20);
    [self.doc addSubview:b];
    return b;
}

- (NSButton *)button:(NSString *)t x:(CGFloat)x y:(CGFloat)y w:(CGFloat)w action:(SEL)a
{
    NSButton *b = [NSButton buttonWithTitle:t target:self action:a];
    b.frame = NSMakeRect(x, y - 2, w, 30);
    [self.doc addSubview:b];
    return b;
}

- (NSPopUpButton *)popup:(NSArray<NSString *> *)items x:(CGFloat)x y:(CGFloat)y w:(CGFloat)w
{
    NSPopUpButton *p = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(x, y - 1, w, 26) pullsDown:NO];
    [p addItemsWithTitles:items];
    [self.doc addSubview:p];
    return p;
}

- (void)group:(NSString *)t x:(CGFloat)x y:(CGFloat)y w:(CGFloat)w h:(CGFloat)h
{
    NSBox *b = [[NSBox alloc] initWithFrame:NSMakeRect(x, y, w, h)];
    b.title = t;
    b.titleFont = [NSFont boldSystemFontOfSize:12];
    b.boxType = NSBoxPrimary;
    [self.doc addSubview:b positioned:NSWindowBelow relativeTo:nil];
}

/* ---- window ---- */

- (instancetype)initForScreenSaver:(BOOL)inSaver
{
    if (!(self = [super init])) return nil;
    _inSaver = inSaver;
    _pageViews = [NSMutableArray array];
    NSArray<NSScreen *> *screens = SIOrderedScreens();
    _monitors = MAX(1, MIN((NSInteger)screens.count, SI_MAX_MONS));

    const CGFloat W = 780, P = 16, IW = W - 2 * P;
    CGFloat eh = _monitors <= 2 ? 72 : (_monitors <= 4 ? 52 : 36);
    self.doc = [[SIFlippedView alloc] initWithFrame:NSMakeRect(0, 0, W, 2000)];

    CGFloat y = 12;
    NSTextField *title = [self label:SI_APP_NAME x:P y:y w:300];
    title.font = [NSFont systemFontOfSize:22 weight:NSFontWeightBold];
    title.frame = NSMakeRect(P, y, 300, 30);
    NSTextField *ver = [self label:[NSString stringWithFormat:@"Version %@ for Mac", SI_VERSION] x:W - P - 200 y:y + 8 w:200];
    ver.alignment = NSTextAlignmentRight;
    ver.textColor = [NSColor secondaryLabelColor];
    y += 40;
    [self hint:@"Pages for each monitor: one web address per line; several lines take turns. Optional time range "
               @"before the address and seconds after it, e.g. 09:00-17:00 https://example.com 30. "
               @"Lines starting with # are ignored. An empty box shows the clock screen."
             x:P y:y w:IW h:34];
    y += 42;

    for (NSInteger i = 0; i < _monitors; i++) {
        NSScreen *s = i < (NSInteger)screens.count ? screens[i] : nil;
        NSString *lab = s ? [NSString stringWithFormat:@"Monitor %ld  \u00B7  %.0f \u00D7 %.0f%@", (long)i + 1,
                                                       s.frame.size.width, s.frame.size.height, i == 0 ? @"  \u00B7  main" : @""]
                          : @"Monitor 1";
        NSTextField *l = [self label:lab x:P y:y w:IW];
        l.font = [NSFont boldSystemFontOfSize:12];
        y += 22;
        NSScrollView *sv = [[NSScrollView alloc] initWithFrame:NSMakeRect(P, y, IW, eh)];
        sv.hasVerticalScroller = YES;
        sv.borderType = NSBezelBorder;
        NSSize cs = sv.contentSize;
        NSTextView *tv = [[NSTextView alloc] initWithFrame:NSMakeRect(0, 0, cs.width, cs.height)];
        tv.minSize = NSMakeSize(0, cs.height);
        tv.maxSize = NSMakeSize(FLT_MAX, FLT_MAX);
        tv.verticallyResizable = YES;
        tv.horizontallyResizable = NO;
        tv.autoresizingMask = NSViewWidthSizable;
        tv.textContainer.widthTracksTextView = YES;
        tv.richText = NO;
        tv.font = [NSFont monospacedSystemFontOfSize:12 weight:NSFontWeightRegular];
        tv.automaticQuoteSubstitutionEnabled = NO;
        tv.automaticDashSubstitutionEnabled = NO;
        tv.automaticTextReplacementEnabled = NO;
        tv.automaticSpellingCorrectionEnabled = NO;
        tv.automaticLinkDetectionEnabled = NO;
        tv.continuousSpellCheckingEnabled = NO;
        tv.textContainerInset = NSMakeSize(4, 4);
        sv.documentView = tv;
        [self.doc addSubview:sv];
        [_pageViews addObject:tv];
        y += eh + 8;
    }

    // Pages
    y += 4;
    [self group:@"Pages" x:P y:y w:IW h:88];
    CGFloat x = P + 14, gy = y + 26;
    [self label:@"Show each page for" x:x y:gy w:130];
    self.rotate = [self field:x + 132 y:gy w:56];
    [self label:@"seconds" x:x + 194 y:gy w:60];
    [self label:@"Reload pages every" x:x + 300 y:gy w:130];
    self.reload = [self field:x + 432 y:gy w:56];
    [self label:@"minutes (0 = never)" x:x + 494 y:gy w:160];
    gy += 30;
    self.mute = [self check:@"Mute sound" x:x y:gy w:200];
    y += 88 + 10;

    // Clock screen
    [self group:@"Clock screen" x:P y:y w:IW h:156];
    gy = y + 26;
    [self label:@"Time" x:x y:gy w:40];
    self.timeFmt = [self popup:@[ @"System setting", @"12-hour", @"24-hour" ] x:x + 40 y:gy w:140];
    self.secs = [self check:@"Seconds" x:x + 192 y:gy w:84];
    self.date = [self check:@"Date" x:x + 278 y:gy w:64];
    [self label:@"Colour" x:x + 350 y:gy w:48];
    self.color = [self popup:SIColorNames() x:x + 400 y:gy w:96];
    [self label:@"Size" x:x + 512 y:gy w:34];
    self.size = [self popup:@[ @"Small", @"Medium", @"Large" ] x:x + 548 y:gy w:96];
    gy += 32;
    [self label:@"Weather for" x:x y:gy w:84];
    self.city = [self field:x + 86 y:gy w:250];
    self.city.placeholderString = @"City, e.g. Portland";
    self.units = [self popup:@[ @"\u00B0F", @"\u00B0C" ] x:x + 344 y:gy w:70];
    [self hint:@"Current temperature and conditions from Open-Meteo, every 15 minutes. Empty = no weather."
             x:x + 424 y:gy - 1 w:IW - 450 h:30];
    gy += 32;
    [self label:@"Message" x:x y:gy w:84];
    self.message = [self field:x + 86 y:gy w:IW - 116];
    self.message.placeholderString = @"e.g. Welcome to Dancers Inc";
    gy += 32;
    [self label:@"Logo image" x:x y:gy w:84];
    CGFloat right = P + IW - 14;      // inner right edge of the groups
    self.logo = [self field:x + 86 y:gy w:right - 216 - 8 - (x + 86)];
    self.logo.editable = NO;
    self.logo.placeholderString = @"SI logo";
    [self button:@"Browse\u2026" x:right - 216 y:gy w:100 action:@selector(browseLogo:)];
    [self button:@"Use SI logo" x:right - 110 y:gy w:110 action:@selector(clearLogo:)];
    y += 156 + 10;

    // Behaviour
    CGFloat bh = inSaver ? 96 : 160;
    [self group:@"Behaviour" x:P y:y w:IW h:bh];
    gy = y + 26;
    if (inSaver) {
        [self hint:@"The screensaver closes when the mouse moves or a key is pressed, like every Mac screensaver. "
                   @"For signage that only closes with Ctrl+Shift+Q, use the SI Screensaver app."
                 x:x y:gy w:IW - 28 h:30];
        gy += 34;
    } else {
        [self label:@"Close when" x:x y:gy w:84];
        self.closeOn = [self popup:@[ @"the mouse moves or a key is pressed", @"a key is pressed (mouse ignored)",
                                      @"only Ctrl+Shift+Q" ] x:x + 86 y:gy w:300];
        [self hint:@"Ctrl+Shift+Q always closes the signage." x:x + 396 y:gy + 4 w:300 h:18];
        gy += 30;
        self.autostart = [self check:@"Start as full-screen signage when you log in (closes only with Ctrl+Shift+Q)"
                                   x:x y:gy w:IW - 28];
        gy += 30;
    }
    [self label:@"Shared settings" x:x y:gy w:110];
    self.shared = [self field:x + 112 y:gy w:right - 226 - 8 - (x + 112)];
    self.shared.placeholderString = @"https://example.com/si-settings.ini or a file path";
    [self button:@"Export\u2026" x:right - 226 y:gy w:110 action:@selector(exportSettings:)];
    [self button:@"Import\u2026" x:right - 110 y:gy w:110 action:@selector(importSettings:)];
    gy += 34;
    if (!inSaver) {
        NSButton *go = [self button:@"Start signage now" x:x y:gy w:170 action:@selector(startSignage:)];
        go.bezelColor = rgb(143, 137, 255);
        [self button:@"Install screensaver\u2026" x:x + 178 y:gy w:180 action:@selector(installSaver:)];
        [self hint:@"Saves these settings first." x:x + 368 y:gy + 5 w:300 h:18];
    } else {
        [self hint:@"Each PC or Mac then uses that file and checks it for changes every 10 minutes."
                 x:x y:gy - 4 w:IW - 28 h:18];
    }
    y += bh + 14;

    // Buttons
    CGFloat bx = P;
    [self button:@"Identify monitors" x:bx y:y w:140 action:@selector(identify:)];
    bx += 146;
    if (_monitors > 1) {
        [self button:@"Copy Monitor 1 to all" x:bx y:y w:170 action:@selector(copyAll:)];
        bx += 176;
    }
    [self button:@"Reset pages" x:bx y:y w:110 action:@selector(resetPages:)];
    bx += 116;
    [self button:@"View log" x:bx y:y w:90 action:@selector(viewLog:)];
    NSButton *cancel = [self button:@"Cancel" x:W - P - 192 y:y w:90 action:@selector(cancel:)];
    cancel.keyEquivalent = @"\033";
    NSButton *ok = [self button:@"OK" x:W - P - 96 y:y w:96 action:@selector(ok:)];
    ok.keyEquivalent = @"\r";
    y += 30 + P;

    self.doc.frame = NSMakeRect(0, 0, W, y);
    NSRect vis = ([NSScreen mainScreen] ?: screens.firstObject).visibleFrame;
    CGFloat winH = MIN(y, MAX(400, vis.size.height - 60));
    NSScrollView *outer = [[NSScrollView alloc] initWithFrame:NSMakeRect(0, 0, W, winH)];
    outer.hasVerticalScroller = y > winH;
    outer.drawsBackground = NO;
    outer.documentView = self.doc;
    outer.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;

    self.window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, W, winH)
                                              styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                                                        NSWindowStyleMaskMiniaturizable
                                                backing:NSBackingStoreBuffered defer:NO];
    self.window.title = [SI_APP_NAME stringByAppendingString:@" Settings"];
    self.window.releasedWhenClosed = NO;
    self.window.delegate = self;
    self.window.appearance = [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
    self.window.backgroundColor = rgb(22, 26, 37);
    self.window.contentView = outer;
    [self.doc scrollPoint:NSZeroPoint];
    [self.window center];

    self.base = [SIStore loadLocal];
    [self configToForm:self.base];
    return self;
}

/* ---- form <-> settings ---- */

- (void)configToForm:(SIConfig *)c
{
    for (NSInteger i = 0; i < (NSInteger)self.pageViews.count; i++)
        self.pageViews[i].string = c.playlists[i] ?: @"";
    self.rotate.stringValue = [NSString stringWithFormat:@"%ld", (long)c.rotateSecs];
    self.reload.stringValue = [NSString stringWithFormat:@"%ld", (long)c.reloadMins];
    self.mute.state = c.mute ? NSControlStateValueOn : NSControlStateValueOff;
    [self.timeFmt selectItemAtIndex:c.timeFormat];
    self.secs.state = c.showSeconds ? NSControlStateValueOn : NSControlStateValueOff;
    self.date.state = c.showDate ? NSControlStateValueOn : NSControlStateValueOff;
    [self.color selectItemAtIndex:c.color];
    [self.size selectItemAtIndex:c.size];
    [self.units selectItemAtIndex:c.celsius ? 1 : 0];
    self.city.stringValue = c.city ?: @"";
    self.message.stringValue = c.message ?: @"";
    self.logo.stringValue = c.logo ?: @"";
    [self.closeOn selectItemAtIndex:c.closeOn];
    self.autostart.state = c.autostart ? NSControlStateValueOn : NSControlStateValueOff;
    self.shared.stringValue = c.shared ?: @"";
}

- (SIConfig *)formToConfig
{
    SIConfig *c = [self.base copy];
    for (NSInteger i = 0; i < (NSInteger)self.pageViews.count; i++)
        c.playlists[i] = [self.pageViews[i].string stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
    // Monitors not connected right now keep their pages.
    NSInteger r = self.rotate.integerValue, l = self.reload.integerValue;
    c.rotateSecs = r < 5 ? 5 : r;
    c.reloadMins = l < 0 ? 0 : l;
    c.mute = self.mute.state == NSControlStateValueOn;
    c.timeFormat = MAX(0, self.timeFmt.indexOfSelectedItem);
    c.showSeconds = self.secs.state == NSControlStateValueOn;
    c.showDate = self.date.state == NSControlStateValueOn;
    c.color = MAX(0, self.color.indexOfSelectedItem);
    c.size = MAX(0, self.size.indexOfSelectedItem);
    c.celsius = self.units.indexOfSelectedItem == 1;
    c.city = [self.city.stringValue stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceCharacterSet]];
    c.message = self.message.stringValue;
    c.logo = self.logo.stringValue;
    if (self.closeOn) c.closeOn = MAX(0, self.closeOn.indexOfSelectedItem);
    if (self.autostart) c.autostart = self.autostart.state == NSControlStateValueOn;
    c.shared = [self.shared.stringValue stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceCharacterSet]];
    return c;
}

- (BOOL)save
{
    SIConfig *c = [self formToConfig];
    NSInteger keep = SI_MAX_MONS;   // write every monitor so unplugged ones keep their pages
    if (![c writeINIToPath:[SIStore iniPath] monitors:keep]) {
        NSAlert *a = [NSAlert new];
        a.messageText = @"Couldn't save the settings.";
        a.informativeText = [SIStore iniPath];
        [a beginSheetModalForWindow:self.window completionHandler:nil];
        return NO;
    }
    // Remove logo copies that are no longer used.
    NSString *dir = [SIStore directory];
    for (NSString *f in [[NSFileManager defaultManager] contentsOfDirectoryAtPath:dir error:nil]) {
        NSString *p = [dir stringByAppendingPathComponent:f];
        if ([f hasPrefix:@"logo-"] && ![p isEqualToString:c.logo])
            [[NSFileManager defaultManager] removeItemAtPath:p error:nil];
    }
    if (self.onApplyAutostart) self.onApplyAutostart(c.autostart);
    self.base = c;
    [SIStore log:@"settings saved"];
    // A new shared location is fetched straight away.
    [[SIServices shared] reloadConfig];
    return YES;
}

- (void)finish:(BOOL)saved
{
    if (self.closed) return;
    self.closed = YES;
    NSWindow *w = self.window;
    if (w.sheetParent) [w.sheetParent endSheet:w returnCode:saved ? NSModalResponseOK : NSModalResponseCancel];
    else if (w.isSheet) [NSApp endSheet:w];
    [w orderOut:nil];
    if (self.onClose) self.onClose(saved);
}

/* ---- actions ---- */

- (void)ok:(id)sender
{
    if ([self save]) [self finish:YES];
}

- (void)cancel:(id)sender { [self finish:NO]; }

- (BOOL)windowShouldClose:(NSWindow *)w
{
    [self finish:NO];
    return NO;
}

- (void)startSignage:(id)sender
{
    if (![self save]) return;
    void (^go)(void) = self.onStartSignage;
    [self finish:YES];
    if (go) go();
}

- (void)installSaver:(id)sender
{
    if (![self save]) return;
    if (self.onInstallSaver) self.onInstallSaver();
}

- (void)identify:(id)sender { SIIdentifyMonitors(); }

- (void)copyAll:(id)sender
{
    NSString *first = self.pageViews[0].string;
    for (NSTextView *tv in self.pageViews) tv.string = first;
}

- (void)resetPages:(id)sender
{
    for (NSTextView *tv in self.pageViews) tv.string = SI_BUILTIN_URL;
}

- (void)viewLog:(id)sender { SIShowLog(!self.inSaver); }

- (void)browseLogo:(id)sender
{
    NSOpenPanel *p = [NSOpenPanel openPanel];
    p.allowsMultipleSelection = NO;
    p.canChooseDirectories = NO;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    p.allowedFileTypes = @[ @"png", @"jpg", @"jpeg", @"gif", @"bmp", @"tif", @"tiff", @"heic" ];
#pragma clang diagnostic pop
    p.message = @"Choose a picture to show instead of the SI logo";
    [p beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse r) {
        if (r != NSModalResponseOK || !p.URL) return;
        // Keep our own copy: the screensaver may not be allowed to open the
        // original later, and it keeps working if the original moves.
        NSString *ext = p.URL.pathExtension.lowercaseString ?: @"png";
        NSString *dest = [[SIStore directory] stringByAppendingPathComponent:
            [NSString stringWithFormat:@"logo-%ld.%@", (long)[NSDate date].timeIntervalSince1970, ext]];
        NSError *err = nil;
        if (![[NSFileManager defaultManager] copyItemAtURL:p.URL toURL:[NSURL fileURLWithPath:dest] error:&err]) {
            [[NSAlert alertWithError:err] beginSheetModalForWindow:self.window completionHandler:nil];
            return;
        }
        self.logo.stringValue = dest;
    }];
}

- (void)clearLogo:(id)sender { self.logo.stringValue = @""; }

- (void)exportSettings:(id)sender
{
    NSSavePanel *p = [NSSavePanel savePanel];
    p.nameFieldStringValue = @"si-settings.ini";
    p.message = @"Save the settings to share them with other computers (Windows or Mac)";
    [p beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse r) {
        if (r != NSModalResponseOK || !p.URL) return;
        SIConfig *c = [self formToConfig];
        c.logo = @"";      // a picture on this Mac means nothing elsewhere
        if (![c writeINIToPath:p.URL.path monitors:MAX(self.monitors, 1)]) NSBeep();
    }];
}

- (void)importSettings:(id)sender
{
    NSOpenPanel *p = [NSOpenPanel openPanel];
    p.message = @"Choose a settings file exported from SI Screensaver (Windows or Mac)";
    [p beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse r) {
        if (r != NSModalResponseOK || !p.URL) return;
        SIConfig *c = [self formToConfig];
        if (![c readINIAtPath:p.URL.path localKeys:NO]) {
            NSAlert *a = [NSAlert new];
            a.messageText = @"That file isn't an SI Screensaver settings file.";
            [a beginSheetModalForWindow:self.window completionHandler:nil];
            return;
        }
        [self configToForm:c];
    }];
}

@end

/* ------------------------------------------------------------------ */
/* Identify monitors                                                   */
/* ------------------------------------------------------------------ */

void SIIdentifyMonitors(void)
{
    static NSMutableArray *open;
    if (!open) open = [NSMutableArray array];
    for (NSWindow *w in open) [w orderOut:nil];
    [open removeAllObjects];
    NSArray<NSScreen *> *screens = SIOrderedScreens();
    for (NSUInteger i = 0; i < screens.count; i++) {
        NSScreen *s = screens[i];
        NSRect f = s.frame;
        CGFloat side = MIN(f.size.width, f.size.height) * 0.45;
        NSRect r = NSMakeRect(NSMidX(f) - side * 0.7, NSMidY(f) - side / 2, side * 1.4, side);
        NSWindow *w = [[NSWindow alloc] initWithContentRect:r styleMask:NSWindowStyleMaskBorderless
                                                    backing:NSBackingStoreBuffered defer:NO];
        w.releasedWhenClosed = NO;
        w.level = NSScreenSaverWindowLevel + 1;
        w.opaque = NO;
        w.backgroundColor = [NSColor clearColor];
        w.ignoresMouseEvents = YES;
        NSView *v = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, r.size.width, r.size.height)];
        v.wantsLayer = YES;
        v.layer.backgroundColor = [rgb(26, 31, 51) colorWithAlphaComponent:0.92].CGColor;
        v.layer.cornerRadius = side * 0.08;
        v.layer.borderColor = SIAccentColor(0).CGColor;
        v.layer.borderWidth = MAX(3, side * 0.015);
        NSTextField *n = [NSTextField labelWithString:[NSString stringWithFormat:@"%lu", (unsigned long)i + 1]];
        n.font = [NSFont systemFontOfSize:side * 0.55 weight:NSFontWeightBold];
        n.textColor = [NSColor whiteColor];
        n.alignment = NSTextAlignmentCenter;
        n.frame = NSMakeRect(0, side * 0.25, r.size.width, side * 0.7);
        [v addSubview:n];
        NSTextField *t = [NSTextField labelWithString:[NSString stringWithFormat:@"Monitor %lu  \u00B7  %.0f \u00D7 %.0f",
                                                                                 (unsigned long)i + 1, f.size.width, f.size.height]];
        t.font = [NSFont systemFontOfSize:side * 0.07 weight:NSFontWeightRegular];
        t.textColor = SIAccentColor(0);
        t.alignment = NSTextAlignmentCenter;
        t.frame = NSMakeRect(0, side * 0.1, r.size.width, side * 0.12);
        [v addSubview:t];
        w.contentView = v;
        [w orderFrontRegardless];
        [open addObject:w];
    }
    NSArray *these = [open copy];
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(4 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        for (NSWindow *w in these) [w orderOut:nil];
        [open removeObjectsInArray:these];
    });
}

/* ------------------------------------------------------------------ */
/* Log window                                                          */
/* ------------------------------------------------------------------ */

@interface SILogTarget : NSObject
@end
@implementation SILogTarget
- (void)reveal:(id)sender
{
    [[NSWorkspace sharedWorkspace] activateFileViewerSelectingURLs:@[ [NSURL fileURLWithPath:[SIStore logPath]] ]];
}
@end

void SIShowLog(BOOL canReveal)
{
    static NSWindow *win;
    static SILogTarget *target;
    if (!target) target = [SILogTarget new];
    NSString *text = [NSString stringWithContentsOfFile:[SIStore logPath] encoding:NSUTF8StringEncoding error:nil];
    if (!text.length) text = @"(The log is empty: it fills in once the screensaver or signage has run.)";
    if (!win) {
        win = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 820, 520)
                                          styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskResizable
                                            backing:NSBackingStoreBuffered defer:NO];
        win.releasedWhenClosed = NO;
        win.title = @"SI Screensaver log";
        win.appearance = [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
        NSView *root = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 820, 520)];
        NSScrollView *sv = [[NSScrollView alloc] initWithFrame:NSMakeRect(0, 44, 820, 476)];
        sv.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
        sv.hasVerticalScroller = YES;
        NSTextView *tv = [[NSTextView alloc] initWithFrame:NSMakeRect(0, 0, sv.contentSize.width, sv.contentSize.height)];
        tv.editable = NO;
        tv.font = [NSFont monospacedSystemFontOfSize:11 weight:NSFontWeightRegular];
        tv.autoresizingMask = NSViewWidthSizable;
        tv.verticallyResizable = YES;
        tv.maxSize = NSMakeSize(FLT_MAX, FLT_MAX);
        tv.textContainer.widthTracksTextView = YES;
        sv.documentView = tv;
        [root addSubview:sv];
        NSTextField *path = [NSTextField labelWithString:[SIStore logPath]];
        path.frame = NSMakeRect(12, 14, canReveal ? 640 : 800, 18);
        path.textColor = [NSColor secondaryLabelColor];
        path.selectable = YES;
        path.lineBreakMode = NSLineBreakByTruncatingMiddle;
        [root addSubview:path];
        if (canReveal) {
            NSButton *b = [NSButton buttonWithTitle:@"Show in Finder" target:target action:@selector(reveal:)];
            b.frame = NSMakeRect(668, 8, 140, 30);
            b.autoresizingMask = NSViewMinXMargin;
            [root addSubview:b];
        }
        win.contentView = root;
        [win center];
    }
    NSTextView *tv = (NSTextView *)((NSScrollView *)win.contentView.subviews[0]).documentView;
    tv.string = text;
    [tv scrollToEndOfDocument:nil];
    [win makeKeyAndOrderFront:nil];
    [NSApp activateIgnoringOtherApps:YES];
}
