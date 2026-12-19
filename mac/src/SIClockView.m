#import "SIClockView.h"
#import "SIConfig.h"
#import <QuartzCore/QuartzCore.h>

static const int SIZE_PCT[] = { 8, 12, 16 };

@interface SIClockView ()
@property (strong) CALayer *card;
@property (strong) NSTimer *timer;
@property (strong) NSImage *logo;
@property (copy) NSString *shown;          // text of the card last drawn
@property double x, y, vx, vy;             // position of the card's body, points per second
@property CFTimeInterval last;
@property CGFloat tpx, spx, logoH, margin;
@property NSSize cardSize, lastSize;
@property CFTimeInterval lastText;
@end

@implementation SIClockView

- (instancetype)initWithFrame:(NSRect)frame
{
    if ((self = [super initWithFrame:frame])) {
        self.wantsLayer = YES;
        self.layer.backgroundColor = CGColorGetConstantColor(kCGColorBlack);
        self.layerContentsRedrawPolicy = NSViewLayerContentsRedrawNever;
        _card = [CALayer layer];
        _card.anchorPoint = CGPointZero;
        _card.actions = @{ @"position": [NSNull null], @"bounds": [NSNull null], @"contents": [NSNull null] };
        [self.layer addSublayer:_card];
        _vx = arc4random_uniform(2) ? 1 : -1;
        _vy = arc4random_uniform(2) ? 1 : -1;
        _x = arc4random_uniform((uint32_t)MAX(1, frame.size.width / 2));
        _y = arc4random_uniform((uint32_t)MAX(1, frame.size.height / 2));
        [self settingsChanged];
    }
    return self;
}

- (BOOL)isOpaque { return YES; }

- (void)dealloc { [_timer invalidate]; }

- (void)setStatus:(SIClockStatus)status
{
    if (_status == status) return;
    _status = status;
    self.shown = nil;
}

- (void)settingsChanged
{
    SIConfig *c = [SIServices shared].config;
    NSImage *img = nil;
    if (c.logo.length) img = [[NSImage alloc] initWithContentsOfFile:c.logo];
    if (!img || img.size.width < 1 || img.size.height < 1) {
        NSBundle *b = [NSBundle bundleForClass:[SIClockView class]];
        img = [[NSImage alloc] initWithContentsOfFile:[b pathForResource:@"logo" ofType:@"png"]];
    }
    self.logo = img;
    self.lastSize = NSZeroSize;
    self.shown = nil;
}

- (void)setupForSize:(NSSize)size
{
    self.lastSize = size;
    CGFloat base = MIN(size.width, size.height);
    SIConfig *c = [SIServices shared].config;
    CGFloat tpx = floor(base * SIZE_PCT[((c.size % 3) + 3) % 3] / 100.0);
    if (tpx < 8) tpx = 8;
    CGFloat spx = floor(tpx / 3);
    if (spx < 5) spx = 5;
    self.tpx = tpx;
    self.spx = spx;
    self.logoH = floor(tpx * 3 / 2);
    double speed = base / 6.0;
    if (speed < 8) speed = 8;
    self.vx = (self.vx < 0 ? -1 : 1) * speed;
    self.vy = (self.vy < 0 ? -1 : 1) * speed * 0.75;
    self.margin = floor(speed * 0.1) + 4;
    self.shown = nil;
}


- (NSArray<NSAttributedString *> *)lines
{
    SIConfig *c = [SIServices shared].config;
    NSDate *now = [NSDate date];
    NSMutableArray *out = [NSMutableArray array];
    NSFont *ft = [NSFont systemFontOfSize:self.tpx weight:NSFontWeightSemibold];
    NSFont *fs = [NSFont systemFontOfSize:self.spx weight:NSFontWeightRegular];
    NSFont *fb = [NSFont systemFontOfSize:self.spx weight:NSFontWeightSemibold];
    NSColor *accent = SIAccentColor(c.color);
    void (^add)(NSString *, NSFont *, NSColor *) = ^(NSString *t, NSFont *f, NSColor *col) {
        [out addObject:[[NSAttributedString alloc] initWithString:t attributes:@{
            NSFontAttributeName: f, NSForegroundColorAttributeName: col }]];
    };

    NSDateFormatter *tf = [NSDateFormatter new];
    if (c.timeFormat == 1) {
        tf.locale = [NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"];
        tf.dateFormat = c.showSeconds ? @"h:mm:ss a" : @"h:mm a";
    } else if (c.timeFormat == 2) {
        tf.dateFormat = c.showSeconds ? @"HH:mm:ss" : @"HH:mm";
    } else {
        tf.timeStyle = c.showSeconds ? NSDateFormatterMediumStyle : NSDateFormatterShortStyle;
        tf.dateStyle = NSDateFormatterNoStyle;
    }
    add([tf stringFromDate:now], ft, [NSColor whiteColor]);
    if (c.showDate) {
        NSDateFormatter *df = [NSDateFormatter new];
        df.dateStyle = NSDateFormatterFullStyle;
        df.timeStyle = NSDateFormatterNoStyle;
        add([df stringFromDate:now], fs, accent);
    }
    NSString *w = [SIServices shared].weather;
    if (w.length) add(w, fs, [NSColor colorWithSRGBRed:210 / 255.0 green:210 / 255.0 blue:210 / 255.0 alpha:1]);
    if (c.message.length) add(c.message, fs, [NSColor whiteColor]);
    if (self.status == SIClockStatusReconnecting) add(@"Reconnecting\u2026", fb, accent);
    return out;
}

// Draws the card (logo + lines on black) into an image at the screen's scale.
- (void)renderCard:(NSArray<NSAttributedString *> *)lines
{
    NSSize size = self.bounds.size;
    CGFloat textW = 0, textH = 0;
    NSMutableArray *sizes = [NSMutableArray array];
    for (NSAttributedString *l in lines) {
        NSSize s = l.size;
        s.width = ceil(s.width);
        s.height = ceil(s.height);
        [sizes addObject:[NSValue valueWithSize:s]];
        textW = MAX(textW, s.width);
        textH += s.height;
    }
    CGFloat logoH = self.logoH;
    CGFloat logoW = self.logo ? logoH * self.logo.size.width / self.logo.size.height : logoH;
    CGFloat maxLogoW = size.width / 3;
    if (logoW > maxLogoW) { logoH = logoH * maxLogoW / logoW; logoW = maxLogoW; }
    CGFloat gap = floor(self.logoH / 5);
    CGFloat bodyW = logoW + gap + textW, bodyH = MAX(logoH, textH);
    CGFloat m = self.margin;
    NSSize card = NSMakeSize(ceil(bodyW + 2 * m), ceil(bodyH + 2 * m));
    self.cardSize = card;

    CGFloat scale = self.window ? self.window.backingScaleFactor : 2;
    if (scale < 1) scale = 1;
    NSBitmapImageRep *rep = [[NSBitmapImageRep alloc]
        initWithBitmapDataPlanes:NULL pixelsWide:(NSInteger)(card.width * scale) pixelsHigh:(NSInteger)(card.height * scale)
                   bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO
                  colorSpaceName:NSCalibratedRGBColorSpace bytesPerRow:0 bitsPerPixel:0];
    if (!rep) return;
    rep.size = card;
    [NSGraphicsContext saveGraphicsState];
    NSGraphicsContext *g = [NSGraphicsContext graphicsContextWithBitmapImageRep:rep];
    [NSGraphicsContext setCurrentContext:g];
    g.imageInterpolation = NSImageInterpolationHigh;
    [[NSColor blackColor] setFill];
    NSRectFill(NSMakeRect(0, 0, card.width, card.height));
    // Cocoa draws bottom-up: the first line goes at the top.
    CGFloat ly = m + (bodyH - logoH) / 2;
    [self.logo drawInRect:NSMakeRect(m, ly, logoW, logoH) fromRect:NSZeroRect
                operation:NSCompositingOperationSourceOver fraction:1];
    CGFloat tx = m + logoW + gap;
    CGFloat ty = card.height - m - (bodyH - textH) / 2;
    for (NSUInteger i = 0; i < lines.count; i++) {
        NSSize s = [sizes[i] sizeValue];
        ty -= s.height;
        [lines[i] drawAtPoint:NSMakePoint(tx, ty)];
    }
    [NSGraphicsContext restoreGraphicsState];

    self.card.contents = (__bridge id)rep.CGImage;
    self.card.contentsScale = scale;
    self.card.bounds = CGRectMake(0, 0, card.width, card.height);
}

- (void)frameTick
{
    NSSize size = self.bounds.size;
    if (size.width < 1 || size.height < 1) return;
    if (!NSEqualSizes(size, self.lastSize)) [self setupForSize:size];

    CFTimeInterval now = CACurrentMediaTime();
    if (!self.shown || now - self.lastText >= 0.25) {
        self.lastText = now;
        NSArray *lines = [self lines];
        NSMutableString *key = [NSMutableString string];
        for (NSAttributedString *l in lines) [key appendFormat:@"%@|", l.string];
        if (![key isEqualToString:self.shown]) {
            [self renderCard:lines];
            self.shown = key;
        }
    }

    double dt = self.last ? now - self.last : 0;
    self.last = now;
    if (dt > 0.1) dt = 0.1;
    CGFloat m = self.margin;
    double bw = self.cardSize.width - 2 * m, bh = self.cardSize.height - 2 * m;
    double W = size.width, H = size.height;
    double x = self.x + self.vx * dt, y = self.y + self.vy * dt;
    if (x < 0)      { x = 0;      self.vx =  fabs(self.vx); }
    if (x > W - bw) { x = W - bw; self.vx = -fabs(self.vx); }
    if (y < 0)      { y = 0;      self.vy =  fabs(self.vy); }
    if (y > H - bh) { y = H - bh; self.vy = -fabs(self.vy); }
    if (bw > W) x = (W - bw) / 2.0;
    if (bh > H) y = (H - bh) / 2.0;
    self.x = x;
    self.y = y;
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    self.card.position = CGPointMake(round(x - m), round(y - m));
    [CATransaction commit];
}

- (void)renderNow
{
    self.last = 0;
    [self frameTick];
}

- (void)centerCard
{
    [self renderNow];
    CGFloat m = self.margin;
    self.x = (self.bounds.size.width - (self.cardSize.width - 2 * m)) / 2;
    self.y = (self.bounds.size.height - (self.cardSize.height - 2 * m)) / 2;
    self.vx = 0;
    self.vy = 0;
    [self renderNow];
}

- (void)startAnimating
{
    if (self.timer) return;
    self.last = 0;
    self.timer = [NSTimer timerWithTimeInterval:1.0 / 60 target:self selector:@selector(frameTick)
                                       userInfo:nil repeats:YES];
    [[NSRunLoop mainRunLoop] addTimer:self.timer forMode:NSRunLoopCommonModes];
    [self frameTick];
}

- (void)stopAnimating
{
    [self.timer invalidate];
    self.timer = nil;
}

- (void)viewDidChangeBackingProperties
{
    [super viewDidChangeBackingProperties];
    self.shown = nil;
}

- (void)setHidden:(BOOL)hidden
{
    [super setHidden:hidden];
    if (hidden) [self stopAnimating];
    else [self startAnimating];
}

@end
