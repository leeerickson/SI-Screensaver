#import "SIDisplayView.h"
#import "SIConfig.h"
#import <WebKit/WebKit.h>
#import <QuartzCore/QuartzCore.h>
#import <objc/message.h>

enum { OV_HIDE = 0, OV_CLOCK = 1, OV_RECONNECT = 2 };

static CFTimeInterval now_s(void) { return CACurrentMediaTime(); }

// Mutes every audio and video element, including ones added later.
static NSString *const kMuteScript =
    @"(function(){"
     "function m(e){try{e.muted=true;e.volume=0;}catch(x){}}"
     "var p=HTMLMediaElement.prototype,o=p.play;"
     "p.play=function(){m(this);return o.apply(this,arguments);};"
     "function all(){document.querySelectorAll('audio,video').forEach(m);}"
     "document.addEventListener('DOMContentLoaded',all);"
     "new MutationObserver(all).observe(document.documentElement||document,{childList:true,subtree:true});"
     "})();";

@interface SIDisplayView () <WKNavigationDelegate>
@property (readwrite) NSInteger monitorIndex;
@property (readwrite, strong) SIClockView *clock;
@property (strong) WKWebView *webA, *webB;
@property (weak) WKWebView *visible;            // the one on screen
@property BOOL visibleHasPage;
@property (strong) NSArray<SIItem *> *items;
@property (strong) NSTimer *timer;
@property NSInteger cur;                         // item on screen, -1 = none
@property CFTimeInterval shownAt, loadedAt, holdUntil, healthAt;
@property BOOL loadFailed, running;
@property (nonatomic) int overlay;
// The page loading in the background.
@property (weak) WKWebView *pendingWeb;
@property (strong) WKNavigation *pendingNav;
@property NSInteger pendingItem;
@property CFTimeInterval pendingAt;
@property BOOL pendingCommitted;
// Frozen-page check.
@property NSInteger hung, pingGen;
@property BOOL pingOutstanding;
@end

@implementation SIDisplayView

- (instancetype)initWithFrame:(NSRect)frame monitor:(NSInteger)index
{
    if ((self = [super initWithFrame:frame])) {
        _monitorIndex = index;
        _cur = -1;
        _overlay = -1;
        self.wantsLayer = YES;
        self.layer.backgroundColor = CGColorGetConstantColor(kCGColorBlack);
        _clock = [[SIClockView alloc] initWithFrame:self.bounds];
        _clock.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
        [self addSubview:_clock];
        [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(configChanged)
                                                     name:SIConfigChangedNotification object:nil];
    }
    return self;
}

- (void)dealloc
{
    [[NSNotificationCenter defaultCenter] removeObserver:self];
    [_timer invalidate];
}

- (BOOL)isOpaque { return YES; }

- (void)note:(NSString *)what
{
    if (self.onEvent) self.onEvent(what);
}

- (WKWebView *)makeWebView
{
    WKWebViewConfiguration *cfg = [WKWebViewConfiguration new];
    cfg.websiteDataStore = [WKWebsiteDataStore defaultDataStore];
    cfg.mediaTypesRequiringUserActionForPlayback = WKAudiovisualMediaTypeNone;
    cfg.suppressesIncrementalRendering = NO;
    if ([SIServices shared].config.mute) {
        WKUserScript *s = [[WKUserScript alloc] initWithSource:kMuteScript
                                                 injectionTime:WKUserScriptInjectionTimeAtDocumentStart
                                              forMainFrameOnly:NO];
        [cfg.userContentController addUserScript:s];
    }
    WKWebView *w = [[WKWebView alloc] initWithFrame:self.bounds configuration:cfg];
    w.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    w.navigationDelegate = self;
    w.hidden = YES;
    w.allowsBackForwardNavigationGestures = NO;
    w.allowsMagnification = NO;
    if ([SIServices shared].config.mute) {
        // Also mute the whole page where WebKit offers it (WKMediaAudioMuted = 1).
        SEL sel = NSSelectorFromString(@"_setPageMuted:");
        if ([w respondsToSelector:sel]) ((void (*)(id, SEL, NSUInteger))objc_msgSend)(w, sel, 1);
    }
    [self addSubview:w positioned:NSWindowBelow relativeTo:self.clock];
    return w;
}

- (void)start
{
    if (self.running) return;
    self.running = YES;
    self.items = [[SIServices shared].config itemsForMonitor:self.monitorIndex];
    NSMutableArray *urls = [NSMutableArray array];
    for (SIItem *it in self.items) [urls addObject:it.url];
    [SIStore log:@"monitor %ld: %lu page(s): %@", (long)self.monitorIndex + 1,
                 (unsigned long)self.items.count, urls.count ? [urls componentsJoinedByString:@" | "] : @"(clock only)"];
    self.webA = [self makeWebView];
    self.webB = [self makeWebView];
    self.cur = -1;
    self.visibleHasPage = NO;
    self.loadFailed = NO;
    self.overlay = -1;
    [self setOverlay:OV_CLOCK];
    self.timer = [NSTimer timerWithTimeInterval:1 target:self selector:@selector(tick) userInfo:nil repeats:YES];
    [[NSRunLoop mainRunLoop] addTimer:self.timer forMode:NSRunLoopCommonModes];
    [self tick];
}

- (void)stop
{
    self.running = NO;
    [self.timer invalidate];
    self.timer = nil;
    [self.clock stopAnimating];
    NSMutableArray<WKWebView *> *views = [NSMutableArray array];
    if (self.webA) [views addObject:self.webA];
    if (self.webB) [views addObject:self.webB];
    for (WKWebView *w in views) {
        w.navigationDelegate = nil;
        [w stopLoading];
        [w loadHTMLString:@"" baseURL:nil];   // stops any sound straight away
        [w removeFromSuperview];
    }
    self.webA = self.webB = nil;
    self.pendingWeb = nil;
    self.pendingNav = nil;
}

- (void)configChanged
{
    if (!self.running) { [self.clock settingsChanged]; return; }
    [self stop];
    [self.clock settingsChanged];
    [self start];
}

- (void)setOverlay:(int)state
{
    if (state == _overlay) return;
    _overlay = state;
    if (state == OV_HIDE) {
        self.clock.hidden = YES;
        [self note:@"page"];
    } else {
        self.clock.status = state == OV_RECONNECT ? SIClockStatusReconnecting : SIClockStatusClock;
        self.clock.hidden = NO;
        [self note:state == OV_RECONNECT ? @"reconnecting" : @"clock"];
    }
}

- (NSInteger)minuteNow
{
    NSDateComponents *c = [[NSCalendar currentCalendar] components:NSCalendarUnitHour | NSCalendarUnitMinute
                                                          fromDate:[NSDate date]];
    return c.hour * 60 + c.minute;
}

- (void)blankVisible
{
    WKWebView *v = self.visible;
    if (!v) return;
    v.hidden = YES;
    [v stopLoading];
    [v loadHTMLString:@"" baseURL:nil];
    self.visible = nil;
    self.visibleHasPage = NO;
}

- (void)cancelPending
{
    if (!self.pendingWeb) return;
    [self.pendingWeb stopLoading];
    self.pendingWeb = nil;
    self.pendingNav = nil;
}

- (void)tick
{
    if (!self.running) return;
    CFTimeInterval now = now_s();
    NSInteger minute = [self minuteNow];
    SIConfig *cfg = [SIServices shared].config;

    NSMutableArray<NSNumber *> *active = [NSMutableArray array];
    for (NSUInteger k = 0; k < self.items.count; k++)
        if ([self.items[k] activeAtMinute:minute]) [active addObject:@(k)];
    if (!active.count) {                         // nothing scheduled now
        [self cancelPending];
        [self blankVisible];
        self.cur = -1;
        [self setOverlay:OV_CLOCK];
        return;
    }

    if (self.pendingWeb) {                       // a page is loading in the background
        if (now - self.pendingAt >= 30) {
            if (self.pendingCommitted) {
                [SIStore log:@"monitor %ld: page still loading after 30 s, showing it: %@",
                             (long)self.monitorIndex + 1, self.items[self.pendingItem].url];
                [self pageReady:self.pendingWeb];
            } else {
                [self pageFailed:self.pendingWeb error:@"timed out after 30 s"];
            }
        }
        return;
    }

    BOOL curActive = NO;
    NSUInteger pos = 0;
    for (NSUInteger a = 0; a < active.count; a++)
        if (active[a].integerValue == self.cur) { curActive = YES; pos = a; }
    NSInteger want = curActive ? self.cur : active[0].integerValue;

    // Frozen or crashed page: ask it every 10 seconds; reload it once it has
    // failed to answer twice in a row.
    if (self.visibleHasPage && now - self.healthAt >= 10) {
        self.healthAt = now;
        self.hung = self.pingOutstanding ? self.hung + 1 : 0;
        if (self.hung >= 2) {
            [SIStore log:@"monitor %ld: page not responding, reloading: %@", (long)self.monitorIndex + 1,
                         self.visible.URL.absoluteString ?: @"?"];
            self.hung = 0;
            self.pingOutstanding = NO;
            [self startLoad:want];
            return;
        }
        self.pingOutstanding = YES;
        NSInteger gen = ++self.pingGen;
        __weak SIDisplayView *weakSelf = self;
        [self.visible evaluateJavaScript:@"1" completionHandler:^(id r, NSError *e) {
            if (weakSelf.pingGen == gen) weakSelf.pingOutstanding = NO;
        }];
    }

    BOOL load = NO;
    if (!self.visibleHasPage || !curActive) {
        load = YES;
    } else if (active.count > 1) {
        SIItem *it = self.items[self.cur];
        NSInteger secs = it.secs ? it.secs : cfg.rotateSecs;
        if (now - self.shownAt >= secs) {
            want = active[(pos + 1) % active.count].integerValue;
            load = YES;
        }
    }
    if (!load && cfg.reloadMins > 0 && now - self.loadedAt >= cfg.reloadMins * 60.0) load = YES;
    if (!load) self.loadFailed = NO;

    // A page that failed to load with nothing usable behind it waits 15
    // seconds before the next try, showing "Reconnecting...".
    if (load && self.loadFailed && now < self.holdUntil) {
        [self setOverlay:OV_RECONNECT];
        return;
    }
    if (load) {
        [self startLoad:want];
        return;
    }
    [self setOverlay:self.visibleHasPage ? OV_HIDE : OV_CLOCK];
}

// Loads the page in the hidden view; it replaces the visible one once it has
// finished loading, so the screen never flashes white or shows half a page.
- (void)startLoad:(NSInteger)item
{
    NSURL *u = [NSURL URLWithString:self.items[item].url];
    if (!u) {
        // Not a valid address: try encoding it before giving up.
        u = [NSURL URLWithString:[self.items[item].url stringByAddingPercentEncodingWithAllowedCharacters:
                                                            [NSCharacterSet URLFragmentAllowedCharacterSet]]];
    }
    WKWebView *w = (self.visible == self.webA) ? self.webB : self.webA;
    self.pendingWeb = w;
    self.pendingItem = item;
    self.pendingAt = now_s();
    self.pendingCommitted = NO;
    if (!u) {
        self.pendingNav = nil;
        [self pageFailed:w error:@"not a valid web address"];
        return;
    }
    NSURLRequest *req = [NSURLRequest requestWithURL:u cachePolicy:NSURLRequestReloadIgnoringLocalCacheData
                                     timeoutInterval:30];
    self.pendingNav = [w loadRequest:req];
}

- (void)pageReady:(WKWebView *)w
{
    NSInteger item = self.pendingItem;
    BOOL wasFailing = self.loadFailed;
    self.pendingWeb = nil;
    self.pendingNav = nil;
    WKWebView *old = self.visible;
    [self addSubview:w positioned:NSWindowBelow relativeTo:self.clock];
    w.hidden = NO;
    if (old && old != w) {
        old.hidden = YES;
        [old stopLoading];
        [old loadHTMLString:@"" baseURL:nil];
    }
    self.visible = w;
    self.visibleHasPage = YES;
    if (self.cur != item || wasFailing)
        [SIStore log:@"monitor %ld: showing %@%@", (long)self.monitorIndex + 1, self.items[item].url,
                     wasFailing ? @" (page is back)" : @""];
    self.cur = item;
    self.shownAt = self.loadedAt = now_s();
    self.loadFailed = NO;
    self.hung = 0;
    self.pingOutstanding = NO;
    self.healthAt = now_s();
    [self setOverlay:OV_HIDE];
    [self note:[@"shown " stringByAppendingString:self.items[item].url]];
}

- (void)pageFailed:(WKWebView *)w error:(NSString *)why
{
    NSInteger item = self.pendingItem;
    [w stopLoading];
    self.pendingWeb = nil;
    self.pendingNav = nil;
    [self note:[@"failed " stringByAppendingString:self.items[item].url]];
    NSInteger minute = [self minuteNow];
    BOOL curActive = self.cur >= 0 && self.cur < (NSInteger)self.items.count &&
                     [self.items[self.cur] activeAtMinute:minute];
    if (self.visibleHasPage && curActive) {
        // The current page is fine: keep it and try again at the next
        // rotation or reload.
        [SIStore log:@"monitor %ld: couldn't load %@ (%@); keeping the current page",
                     (long)self.monitorIndex + 1, self.items[item].url, why];
        self.shownAt = self.loadedAt = now_s();
        return;
    }
    if (!self.loadFailed)
        [SIStore log:@"monitor %ld: page failed to load: %@ (%@)", (long)self.monitorIndex + 1,
                     self.items[item].url, why];
    [self blankVisible];
    self.loadFailed = YES;
    self.holdUntil = now_s() + 15;
    [self setOverlay:OV_RECONNECT];
}

/* WKNavigationDelegate */

- (void)webView:(WKWebView *)w didCommitNavigation:(WKNavigation *)nav
{
    if (w == self.pendingWeb && nav == self.pendingNav) self.pendingCommitted = YES;
}

- (void)webView:(WKWebView *)w didFinishNavigation:(WKNavigation *)nav
{
    if (w == self.pendingWeb && nav == self.pendingNav) [self pageReady:w];
}

- (void)failed:(WKWebView *)w nav:(WKNavigation *)nav error:(NSError *)err
{
    if (w != self.pendingWeb || nav != self.pendingNav) return;
    // Cancelled loads (a page replacing itself) and "plug-in handled load" aren't failures.
    if ([err.domain isEqualToString:NSURLErrorDomain] && err.code == NSURLErrorCancelled) return;
    if ([err.domain isEqualToString:@"WebKitErrorDomain"] && (err.code == 102 || err.code == 204)) {
        if (err.code == 204) [self pageReady:w];
        return;
    }
    [self pageFailed:w error:err.localizedDescription ?: @"error"];
}

- (void)webView:(WKWebView *)w didFailProvisionalNavigation:(WKNavigation *)nav withError:(NSError *)err
{
    [self failed:w nav:nav error:err];
}

- (void)webView:(WKWebView *)w didFailNavigation:(WKNavigation *)nav withError:(NSError *)err
{
    [self failed:w nav:nav error:err];
}

- (void)webViewWebContentProcessDidTerminate:(WKWebView *)w
{
    if (w == self.pendingWeb) {
        [self pageFailed:w error:@"web page process ended"];
    } else if (w == self.visible && self.visibleHasPage) {
        [SIStore log:@"monitor %ld: page crashed, loading it again", (long)self.monitorIndex + 1];
        self.visibleHasPage = NO;                // the next tick loads it again
        [self setOverlay:OV_CLOCK];
    }
}

// Pages that ask for a new window open in the same view instead.
- (void)webView:(WKWebView *)w decidePolicyForNavigationAction:(WKNavigationAction *)action
    decisionHandler:(void (^)(WKNavigationActionPolicy))handler
{
    if (!action.targetFrame && action.request.URL) {
        [w loadRequest:action.request];
        handler(WKNavigationActionPolicyCancel);
        return;
    }
    handler(WKNavigationActionPolicyAllow);
}

- (void)snapshotVisiblePage:(void (^)(NSImage *))done
{
    if (!self.visible || !self.visibleHasPage) { done(nil); return; }
    [self.visible takeSnapshotWithConfiguration:nil completionHandler:^(NSImage *img, NSError *e) {
        done(img);
    }];
}

@end
