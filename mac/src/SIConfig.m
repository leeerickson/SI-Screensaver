#import "SIConfig.h"

NSString *const SIConfigChangedNotification = @"SIConfigChangedNotification";

/* ------------------------------------------------------------------ */
/* Playlist items                                                      */
/* ------------------------------------------------------------------ */

@implementation SIItem
- (BOOL)activeAtMinute:(NSInteger)m
{
    if (self.start < 0 || self.start == self.end) return YES;
    if (self.start < self.end) return m >= self.start && m < self.end;
    return m >= self.start || m < self.end;                 // e.g. 17:00-09:00
}
@end

/* ------------------------------------------------------------------ */
/* Colours and screens                                                 */
/* ------------------------------------------------------------------ */

NSColor *SIAccentColor(NSInteger index)
{
    static const int rgb[5][3] = {
        { 232, 80, 138 }, { 233, 236, 245 }, { 25, 167, 188 }, { 242, 194, 0 }, { 69, 168, 82 },
    };
    const int *c = rgb[((index % 5) + 5) % 5];
    return [NSColor colorWithSRGBRed:c[0] / 255.0 green:c[1] / 255.0 blue:c[2] / 255.0 alpha:1];
}

NSArray<NSString *> *SIColorNames(void)
{
    return @[ @"Pink", @"White", @"Cyan", @"Gold", @"Green" ];
}

NSArray<NSScreen *> *SIOrderedScreens(void)
{
    NSArray<NSScreen *> *all = [NSScreen screens];
    if (all.count == 0) return @[];
    NSScreen *main = all[0];                                // the one with the menu bar
    NSArray *rest = [[all subarrayWithRange:NSMakeRange(1, all.count - 1)]
        sortedArrayUsingComparator:^NSComparisonResult(NSScreen *a, NSScreen *b) {
            if (NSMinX(a.frame) != NSMinX(b.frame))
                return NSMinX(a.frame) < NSMinX(b.frame) ? NSOrderedAscending : NSOrderedDescending;
            // Cocoa's y grows upwards: the higher screen has the larger maxY.
            if (NSMaxY(a.frame) != NSMaxY(b.frame))
                return NSMaxY(a.frame) > NSMaxY(b.frame) ? NSOrderedAscending : NSOrderedDescending;
            return NSOrderedSame;
        }];
    return [@[ main ] arrayByAddingObjectsFromArray:rest];
}

static NSNumber *screen_id(NSScreen *s)
{
    return s.deviceDescription[@"NSScreenNumber"];
}

NSInteger SIMonitorIndexForScreen(NSScreen *screen)
{
    if (!screen) return 0;
    NSArray<NSScreen *> *ordered = SIOrderedScreens();
    for (NSUInteger i = 0; i < ordered.count; i++)
        if ([screen_id(ordered[i]) isEqual:screen_id(screen)]) return (NSInteger)i;
    for (NSUInteger i = 0; i < ordered.count; i++)
        if (NSEqualRects(ordered[i].frame, screen.frame)) return (NSInteger)i;
    return 0;
}

/* ------------------------------------------------------------------ */
/* INI files                                                           */
/* ------------------------------------------------------------------ */

static NSString *decode_text(NSData *data)
{
    const unsigned char *b = data.bytes;
    NSUInteger n = data.length;
    if (n >= 2 && b[0] == 0xFF && b[1] == 0xFE)
        return [[NSString alloc] initWithData:[data subdataWithRange:NSMakeRange(2, n - 2)]
                                     encoding:NSUTF16LittleEndianStringEncoding];
    if (n >= 2 && b[0] == 0xFE && b[1] == 0xFF)
        return [[NSString alloc] initWithData:[data subdataWithRange:NSMakeRange(2, n - 2)]
                                     encoding:NSUTF16BigEndianStringEncoding];
    if (n >= 3 && b[0] == 0xEF && b[1] == 0xBB && b[2] == 0xBF)
        return [[NSString alloc] initWithData:[data subdataWithRange:NSMakeRange(3, n - 3)]
                                     encoding:NSUTF8StringEncoding];
    // UTF-16 without a BOM: every other byte is zero for plain text.
    if (n >= 4 && b[1] == 0 && b[3] == 0 && b[0] && b[2])
        return [[NSString alloc] initWithData:data encoding:NSUTF16LittleEndianStringEncoding];
    NSString *s = [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding];
    if (!s) s = [[NSString alloc] initWithData:data encoding:NSWindowsCP1252StringEncoding];
    return s;
}

// section (lower case) -> key (lower case) -> value
static NSDictionary<NSString *, NSDictionary<NSString *, NSString *> *> *parse_ini(NSString *text)
{
    NSMutableDictionary *all = [NSMutableDictionary dictionary];
    NSMutableDictionary *sec = nil;
    NSCharacterSet *ws = [NSCharacterSet whitespaceCharacterSet];
    for (NSString *raw in [text componentsSeparatedByCharactersInSet:[NSCharacterSet newlineCharacterSet]]) {
        NSString *line = [raw stringByTrimmingCharactersInSet:ws];
        if (!line.length || [line hasPrefix:@";"]) continue;
        if ([line hasPrefix:@"["]) {
            NSRange close = [line rangeOfString:@"]"];
            if (close.location == NSNotFound) continue;
            NSString *name = [[line substringWithRange:NSMakeRange(1, close.location - 1)]
                stringByTrimmingCharactersInSet:ws].lowercaseString;
            sec = all[name];
            if (!sec) { sec = [NSMutableDictionary dictionary]; all[name] = sec; }
            continue;
        }
        NSRange eq = [line rangeOfString:@"="];
        if (!sec || eq.location == NSNotFound) continue;
        NSString *key = [[line substringToIndex:eq.location] stringByTrimmingCharactersInSet:ws].lowercaseString;
        NSString *val = [[line substringFromIndex:eq.location + 1] stringByTrimmingCharactersInSet:ws];
        // Like GetPrivateProfileString: matching quotes around a value are removed.
        if (val.length >= 2 && (([val hasPrefix:@"\""] && [val hasSuffix:@"\""]) ||
                                ([val hasPrefix:@"'"] && [val hasSuffix:@"'"])))
            val = [val substringWithRange:NSMakeRange(1, val.length - 2)];
        if (!sec[key]) sec[key] = val;
    }
    return all;
}

static NSInteger ini_int(NSDictionary *ini, NSString *sec, NSString *key, NSInteger def)
{
    NSString *v = ini[sec.lowercaseString][key.lowercaseString];
    if (!v.length) return def;
    NSScanner *sc = [NSScanner scannerWithString:v];
    NSInteger n;
    return [sc scanInteger:&n] ? n : def;
}

static NSString *ini_str(NSDictionary *ini, NSString *sec, NSString *key, NSString *def)
{
    NSString *v = ini[sec.lowercaseString][key.lowercaseString];
    return v ? v : def;
}

/* ------------------------------------------------------------------ */
/* Settings                                                            */
/* ------------------------------------------------------------------ */

@implementation SIConfig

+ (instancetype)defaultConfig
{
    SIConfig *c = [SIConfig new];
    c.playlists = [NSMutableArray array];
    for (int i = 0; i < SI_MAX_MONS; i++) [c.playlists addObject:SI_BUILTIN_URL];
    c.rotateSecs = 60;
    c.reloadMins = 60;
    c.mute = NO;
    c.timeFormat = 0;
    c.showSeconds = NO;
    c.showDate = YES;
    c.color = 0;
    c.size = 1;
    c.celsius = NO;
    c.city = @"";
    c.message = @"";
    c.logo = @"";
    c.closeOn = SICloseOnAny;
    c.autostart = NO;
    c.shared = @"";
    return c;
}

- (id)copyWithZone:(NSZone *)zone
{
    SIConfig *c = [SIConfig new];
    c.playlists = [self.playlists mutableCopy];
    c.rotateSecs = self.rotateSecs;
    c.reloadMins = self.reloadMins;
    c.mute = self.mute;
    c.timeFormat = self.timeFormat;
    c.showSeconds = self.showSeconds;
    c.showDate = self.showDate;
    c.color = self.color;
    c.size = self.size;
    c.celsius = self.celsius;
    c.city = self.city;
    c.message = self.message;
    c.logo = self.logo;
    c.closeOn = self.closeOn;
    c.autostart = self.autostart;
    c.shared = self.shared;
    return c;
}

- (BOOL)readINIAtPath:(NSString *)path localKeys:(BOOL)localKeys
{
    NSData *d = [NSData dataWithContentsOfFile:path];
    return d ? [self readINIData:d localKeys:localKeys] : NO;
}

- (BOOL)readINIData:(NSData *)data localKeys:(BOOL)localKeys
{
    NSString *text = decode_text(data);
    if (!text || [text rangeOfString:@"["].location == NSNotFound) return NO;
    NSDictionary *ini = parse_ini(text);
    self.rotateSecs  = ini_int(ini, @"General", @"RotateSeconds", 60);
    self.reloadMins  = ini_int(ini, @"General", @"ReloadMinutes", 60);
    self.mute        = ini_int(ini, @"General", @"Mute", 0) != 0;
    self.closeOn     = ini_int(ini, @"General", @"CloseOn", SICloseOnAny);
    self.timeFormat  = ini_int(ini, @"Clock", @"TimeFormat", 0);
    self.showSeconds = ini_int(ini, @"Clock", @"Seconds", 0) != 0;
    self.showDate    = ini_int(ini, @"Clock", @"Date", 1) != 0;
    self.color       = ini_int(ini, @"Clock", @"Color", 0);
    self.size        = ini_int(ini, @"Clock", @"Size", 1);
    self.celsius     = ini_int(ini, @"Clock", @"Celsius", 0) != 0;
    self.city        = ini_str(ini, @"Clock", @"WeatherCity", @"");
    self.message     = ini_str(ini, @"Clock", @"Message", @"");
    // A Windows path ("C:\...") means nothing here; only keep Mac paths.
    NSString *logo   = ini_str(ini, @"Clock", @"Logo", @"");
    self.logo        = [logo hasPrefix:@"/"] ? logo : @"";
    if (localKeys) {
        self.autostart = (ini_int(ini, @"General", @"StartAtLogin", -1) >= 0
                              ? ini_int(ini, @"General", @"StartAtLogin", 0)
                              : ini_int(ini, @"General", @"StartWithWindows", 0)) != 0;
        self.shared = ini_str(ini, @"General", @"SharedSettings", @"");
    }
    if (self.rotateSecs < 5) self.rotateSecs = 5;
    if (self.reloadMins < 0) self.reloadMins = 0;
    if (self.timeFormat < 0 || self.timeFormat > 2) self.timeFormat = 0;
    if (self.closeOn < 0 || self.closeOn > 2) self.closeOn = SICloseOnAny;
    self.color = ((self.color % 5) + 5) % 5;
    self.size = ((self.size % 3) + 3) % 3;

    BOOL has[SI_MAX_MONS] = { NO };
    for (int i = 0; i < SI_MAX_MONS; i++) {
        NSString *sec = [NSString stringWithFormat:@"Monitor%d", i + 1];
        NSInteger n = ini_int(ini, sec, @"Items", -1);
        if (n < 0) continue;
        has[i] = YES;
        NSMutableArray *lines = [NSMutableArray array];
        for (NSInteger k = 0; k < n && k < SI_MAX_ITEMS; k++) {
            NSString *line = ini_str(ini, sec, [NSString stringWithFormat:@"Item%ld", (long)k + 1], @"");
            if (line.length) [lines addObject:line];
        }
        self.playlists[i] = [lines componentsJoinedByString:@"\n"];
    }
    for (int i = 1; i < SI_MAX_MONS; i++)
        if (!has[i]) self.playlists[i] = has[0] ? self.playlists[0] : SI_BUILTIN_URL;
    return YES;
}

- (BOOL)writeINIToPath:(NSString *)path monitors:(NSInteger)monitors
{
    if (monitors < 1) monitors = 1;
    if (monitors > SI_MAX_MONS) monitors = SI_MAX_MONS;
    NSMutableString *s = [NSMutableString string];
    void (^put)(NSString *, id) = ^(NSString *k, id v) { [s appendFormat:@"%@=%@\r\n", k, v]; };
    [s appendString:@"[Info]\r\n"];
    put(@"App", [NSString stringWithFormat:@"%@ %@ (Mac)", SI_APP_NAME, SI_VERSION]);
    [s appendString:@"[General]\r\n"];
    put(@"RotateSeconds", @(self.rotateSecs));
    put(@"ReloadMinutes", @(self.reloadMins));
    put(@"Mute", @(self.mute ? 1 : 0));
    put(@"CloseOn", @(self.closeOn));
    put(@"StartAtLogin", @(self.autostart ? 1 : 0));
    put(@"SharedSettings", self.shared ?: @"");
    [s appendString:@"[Clock]\r\n"];
    put(@"TimeFormat", @(self.timeFormat));
    put(@"Seconds", @(self.showSeconds ? 1 : 0));
    put(@"Date", @(self.showDate ? 1 : 0));
    put(@"Color", @(self.color));
    put(@"Size", @(self.size));
    put(@"Celsius", @(self.celsius ? 1 : 0));
    put(@"WeatherCity", self.city ?: @"");
    put(@"Message", self.message ?: @"");
    put(@"Logo", self.logo ?: @"");
    for (NSInteger i = 0; i < monitors; i++) {
        [s appendFormat:@"[Monitor%ld]\r\n", (long)i + 1];
        int n = 0;
        for (NSString *raw in [self.playlists[i] componentsSeparatedByCharactersInSet:
                                                      [NSCharacterSet newlineCharacterSet]]) {
            NSString *line = [raw stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceCharacterSet]];
            if (!line.length || n >= SI_MAX_ITEMS) continue;
            put([NSString stringWithFormat:@"Item%d", ++n], line);
        }
        put(@"Items", @(n));
    }
    NSMutableData *d = [NSMutableData dataWithBytes:"\xFF\xFE" length:2];
    [d appendData:[s dataUsingEncoding:NSUTF16LittleEndianStringEncoding]];
    [[NSFileManager defaultManager] createDirectoryAtPath:[path stringByDeletingLastPathComponent]
                              withIntermediateDirectories:YES attributes:nil error:nil];
    return [d writeToFile:path atomically:YES];
}

- (NSArray<SIItem *> *)itemsForMonitor:(NSInteger)index
{
    if (index < 0 || index >= SI_MAX_MONS) index = 0;
    return [SIConfig parsePlaylist:self.playlists[index]];
}

+ (NSString *)normalizeURL:(NSString *)s
{
    s = [s stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
    if (!s.length) return s;
    if ([s rangeOfString:@"://"].location == NSNotFound && ![s hasPrefix:@"about:"] &&
        ![s hasPrefix:@"file:"] && ![s hasPrefix:@"data:"])
        s = [@"https://" stringByAppendingString:s];
    return s;
}

// Each line: [HH:MM-HH:MM] URL [seconds]   (# starts a comment)
+ (NSArray<SIItem *> *)parsePlaylist:(NSString *)text
{
    NSMutableArray *items = [NSMutableArray array];
    NSCharacterSet *ws = [NSCharacterSet whitespaceCharacterSet];
    for (NSString *raw in [text componentsSeparatedByCharactersInSet:[NSCharacterSet newlineCharacterSet]]) {
        if (items.count >= SI_MAX_ITEMS) break;
        NSString *line = [raw stringByTrimmingCharactersInSet:ws];
        if (!line.length || [line hasPrefix:@"#"]) continue;
        SIItem *it = [SIItem new];
        it.start = it.end = -1;
        NSScanner *sc = [NSScanner scannerWithString:line];
        sc.charactersToBeSkipped = nil;
        int h1, m1, h2, m2;
        if ([sc scanInt:&h1] && [sc scanString:@":" intoString:NULL] && [sc scanInt:&m1] &&
            [sc scanString:@"-" intoString:NULL] && [sc scanInt:&h2] &&
            [sc scanString:@":" intoString:NULL] && [sc scanInt:&m2]) {
            it.start = (abs(h1) % 24) * 60 + abs(m1) % 60;
            it.end = (abs(h2) % 24) * 60 + abs(m2) % 60;
            line = [[line substringFromIndex:sc.scanLocation] stringByTrimmingCharactersInSet:ws];
        }
        NSRange sp = [line rangeOfCharacterFromSet:ws];
        if (sp.location != NSNotFound) {
            NSString *rest = [line substringFromIndex:sp.location];
            line = [line substringToIndex:sp.location];
            NSInteger secs = [rest stringByTrimmingCharactersInSet:ws].integerValue;
            if (secs > 0) it.secs = secs < 5 ? 5 : secs;
        }
        it.url = [SIConfig normalizeURL:line];
        if (it.url.length) [items addObject:it];
    }
    return items;
}

@end

/* ------------------------------------------------------------------ */
/* Paths and log                                                       */
/* ------------------------------------------------------------------ */

static dispatch_queue_t log_queue(void)
{
    static dispatch_queue_t q;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ q = dispatch_queue_create("si.log", DISPATCH_QUEUE_SERIAL); });
    return q;
}

@implementation SIStore

+ (NSString *)directory
{
    // Inside the screensaver host (a sandboxed process) this resolves to its
    // own container, which is the only place it may write.
    NSString *base = NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory, NSUserDomainMask, YES).firstObject;
    if (!base) base = [NSHomeDirectory() stringByAppendingPathComponent:@"Library/Application Support"];
    NSString *dir = [base stringByAppendingPathComponent:SI_APP_NAME];
    [[NSFileManager defaultManager] createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil];
    return dir;
}

+ (NSString *)iniPath { return [[self directory] stringByAppendingPathComponent:@"settings.ini"]; }
+ (NSString *)sharedCachePath { return [[self directory] stringByAppendingPathComponent:@"shared-settings.ini"]; }
+ (NSString *)logPath { return [[self directory] stringByAppendingPathComponent:@"log.txt"]; }
+ (NSString *)previousLogPath { return [[self directory] stringByAppendingPathComponent:@"log-previous.txt"]; }

+ (BOOL)insideScreenSaverHost
{
    NSString *name = [NSProcessInfo processInfo].processName.lowercaseString;
    return [name containsString:@"screensaver"] || [name containsString:@"legacyscreensaver"];
}

+ (SIConfig *)loadLocal
{
    SIConfig *c = [SIConfig defaultConfig];
    [c readINIAtPath:[self iniPath] localKeys:YES];
    return c;
}

+ (SIConfig *)loadEffective
{
    SIConfig *c = [self loadLocal];
    if (!c.shared.length) return c;
    SIConfig *s = [SIConfig defaultConfig];
    if ([s readINIAtPath:[self sharedCachePath] localKeys:NO]) {
        s.shared = c.shared;
        s.autostart = c.autostart;
        return s;
    }
    return c;
}

+ (void)logStart:(NSString *)mode
{
    dispatch_sync(log_queue(), ^{
        NSFileManager *fm = [NSFileManager defaultManager];
        NSDictionary *a = [fm attributesOfItemAtPath:[self logPath] error:nil];
        if (a && a.fileSize > 256 * 1024) {
            [fm removeItemAtPath:[self previousLogPath] error:nil];
            [fm moveItemAtPath:[self logPath] toPath:[self previousLogPath] error:nil];
        }
    });
    NSOperatingSystemVersion v = [NSProcessInfo processInfo].operatingSystemVersion;
    NSMutableArray *scr = [NSMutableArray array];
    for (NSScreen *s in SIOrderedScreens())
        [scr addObject:[NSString stringWithFormat:@"%.0fx%.0f", s.frame.size.width, s.frame.size.height]];
    [self log:@"==== %@ %@ (Mac) started: %@ | macOS %ld.%ld.%ld | screens: %@", SI_APP_NAME, SI_VERSION,
              mode, (long)v.majorVersion, (long)v.minorVersion, (long)v.patchVersion,
              [scr componentsJoinedByString:@", "]];
}

+ (void)log:(NSString *)format, ...
{
    va_list ap;
    va_start(ap, format);
    NSString *msg = [[NSString alloc] initWithFormat:format arguments:ap];
    va_end(ap);
    NSDateFormatter *f = [NSDateFormatter new];
    f.dateFormat = @"yyyy-MM-dd HH:mm:ss";
    NSString *line = [NSString stringWithFormat:@"%@  %@\n", [f stringFromDate:[NSDate date]], msg];
    NSString *path = [self logPath];
    dispatch_async(log_queue(), ^{
        NSFileHandle *h = [NSFileHandle fileHandleForWritingAtPath:path];
        if (!h) {
            [[NSFileManager defaultManager] createFileAtPath:path contents:nil attributes:nil];
            h = [NSFileHandle fileHandleForWritingAtPath:path];
        }
        [h seekToEndOfFile];
        [h writeData:[line dataUsingEncoding:NSUTF8StringEncoding]];
        [h closeFile];
    });
    if (getenv("SI_LOG_STDERR")) fprintf(stderr, "%s", line.UTF8String);
}

@end

/* ------------------------------------------------------------------ */
/* Weather and shared settings                                         */
/* ------------------------------------------------------------------ */

static NSString *weather_text(int code)
{
    if (code == 0) return @"Clear";
    if (code == 1) return @"Mostly clear";
    if (code == 2) return @"Partly cloudy";
    if (code == 3) return @"Overcast";
    if (code == 45 || code == 48) return @"Fog";
    if (code >= 51 && code <= 57) return @"Drizzle";
    if (code >= 61 && code <= 67) return @"Rain";
    if (code >= 71 && code <= 77) return @"Snow";
    if (code >= 80 && code <= 82) return @"Showers";
    if (code >= 85 && code <= 86) return @"Snow showers";
    if (code >= 95) return @"Thunderstorms";
    return @"";
}

@interface SIServices ()
@property (readwrite, strong) SIConfig *config;
@property (nonatomic, readwrite, copy) NSString *weather;
@property (strong) NSTimer *timer;
@property (copy) NSString *locatedCity;
@property double lat, lon;
@property (copy) NSString *place;
@property (strong) NSDate *lastWeather, *lastShared;
@property (strong) NSURLSession *session;
@end

@implementation SIServices

+ (instancetype)shared
{
    static SIServices *s;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ s = [SIServices new]; });
    return s;
}

- (instancetype)init
{
    if ((self = [super init])) {
        NSURLSessionConfiguration *cfg = [NSURLSessionConfiguration ephemeralSessionConfiguration];
        cfg.timeoutIntervalForRequest = 15;
        cfg.requestCachePolicy = NSURLRequestReloadIgnoringLocalCacheData;
        _session = [NSURLSession sessionWithConfiguration:cfg];
        _weather = @"";
        _config = [SIConfig defaultConfig];
    }
    return self;
}

- (NSString *)weather
{
    if (self.weatherOverride) return self.weatherOverride;
    @synchronized(self) { return _weather ?: @""; }
}

- (void)start
{
    self.config = [SIStore loadEffective];
    if (self.timer) return;
    self.lastShared = nil;
    self.lastWeather = nil;
    self.timer = [NSTimer timerWithTimeInterval:5 target:self selector:@selector(tick)
                                       userInfo:nil repeats:YES];
    [[NSRunLoop mainRunLoop] addTimer:self.timer forMode:NSRunLoopCommonModes];
    [self tick];
}

- (void)stop
{
    [self.timer invalidate];
    self.timer = nil;
}

- (void)reloadConfig
{
    NSString *oldCity = self.config.city;
    BOOL oldC = self.config.celsius;
    self.config = [SIStore loadEffective];
    if (![oldCity isEqualToString:self.config.city] || oldC != self.config.celsius) {
        self.locatedCity = nil;
        self.lastWeather = nil;
        @synchronized(self) { _weather = @""; }
    }
    [[NSNotificationCenter defaultCenter] postNotificationName:SIConfigChangedNotification object:nil];
    [self tick];
}

- (void)tick
{
    NSDate *now = [NSDate date];
    if (self.config.city.length && (!self.lastWeather || [now timeIntervalSinceDate:self.lastWeather] > 15 * 60)) {
        self.lastWeather = now;
        [self updateWeather];
    }
    // Shared settings: straight away, then every 10 minutes.
    if (self.config.shared.length && (!self.lastShared || [now timeIntervalSinceDate:self.lastShared] > 10 * 60)) {
        self.lastShared = now;
        [self checkShared];
    }
}

- (void)getJSON:(NSString *)url done:(void (^)(NSDictionary *))done
{
    NSURL *u = [NSURL URLWithString:url];
    if (!u) { done(nil); return; }
    [[self.session dataTaskWithURL:u completionHandler:^(NSData *data, NSURLResponse *resp, NSError *err) {
        NSDictionary *j = nil;
        if (data && !err && [(NSHTTPURLResponse *)resp statusCode] == 200) {
            id o = [NSJSONSerialization JSONObjectWithData:data options:0 error:nil];
            if ([o isKindOfClass:[NSDictionary class]]) j = o;
        }
        dispatch_async(dispatch_get_main_queue(), ^{ done(j); });
    }] resume];
}

- (void)updateWeather
{
    NSString *city = self.config.city;
    BOOL celsius = self.config.celsius;
    void (^current)(void) = ^{
        NSString *url = [NSString stringWithFormat:
            @"https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
            @"&current=temperature_2m,weather_code&temperature_unit=%@",
            self.lat, self.lon, celsius ? @"celsius" : @"fahrenheit"];
        [self getJSON:url done:^(NSDictionary *j) {
            NSDictionary *cur = j[@"current"];
            if (![cur isKindOfClass:[NSDictionary class]] || !cur[@"temperature_2m"] || !cur[@"weather_code"]) {
                [SIStore log:@"weather: no answer for %@", city];
                return;
            }
            NSString *w = [NSString stringWithFormat:@"%ld\u00B0%@  %@  \u00B7  %@",
                           lround([cur[@"temperature_2m"] doubleValue]), celsius ? @"C" : @"F",
                           weather_text([cur[@"weather_code"] intValue]), self.place];
            @synchronized(self) { self->_weather = w; }
        }];
    };
    if ([self.locatedCity isEqualToString:city]) { current(); return; }
    NSString *enc = [city stringByAddingPercentEncodingWithAllowedCharacters:[NSCharacterSet URLQueryAllowedCharacterSet]];
    enc = [enc stringByReplacingOccurrencesOfString:@"&" withString:@"%26"];
    enc = [enc stringByReplacingOccurrencesOfString:@"+" withString:@"%2B"];
    NSString *url = [NSString stringWithFormat:
        @"https://geocoding-api.open-meteo.com/v1/search?count=1&format=json&name=%@", enc];
    [self getJSON:url done:^(NSDictionary *j) {
        NSArray *res = j[@"results"];
        if (![res isKindOfClass:[NSArray class]] || !res.count) {
            // "Portland, Oregon": the geocoder wants just the town name.
            NSRange comma = [city rangeOfString:@","];
            [SIStore log:@"weather: place not found: %@", city];
            if (comma.location != NSNotFound) {
                NSString *town = [city substringToIndex:comma.location];
                NSString *u2 = [NSString stringWithFormat:
                    @"https://geocoding-api.open-meteo.com/v1/search?count=1&format=json&name=%@",
                    [town stringByAddingPercentEncodingWithAllowedCharacters:[NSCharacterSet URLQueryAllowedCharacterSet]]];
                [self getJSON:u2 done:^(NSDictionary *j2) {
                    NSArray *r2 = j2[@"results"];
                    if (![r2 isKindOfClass:[NSArray class]] || !r2.count) return;
                    self.lat = [r2[0][@"latitude"] doubleValue];
                    self.lon = [r2[0][@"longitude"] doubleValue];
                    self.place = r2[0][@"name"] ?: town;
                    self.locatedCity = city;
                    current();
                }];
            }
            return;
        }
        self.lat = [res[0][@"latitude"] doubleValue];
        self.lon = [res[0][@"longitude"] doubleValue];
        self.place = res[0][@"name"] ?: city;
        self.locatedCity = city;
        current();
    }];
}

- (void)checkShared
{
    NSString *src = self.config.shared;
    void (^got)(NSData *) = ^(NSData *data) {
        SIConfig *probe = [SIConfig defaultConfig];
        if (!data || ![probe readINIData:data localKeys:NO]) {
            [SIStore log:@"shared settings: can't read %@ (using the last copy)", src];
            return;
        }
        NSString *cache = [SIStore sharedCachePath];
        NSData *old = [NSData dataWithContentsOfFile:cache];
        if ([old isEqualToData:data]) return;
        [data writeToFile:cache atomically:YES];
        [SIStore log:@"shared settings: new copy from %@", src];
        [self reloadConfig];
    };
    if ([src.lowercaseString hasPrefix:@"http://"] || [src.lowercaseString hasPrefix:@"https://"]) {
        NSURL *u = [NSURL URLWithString:src];
        if (!u) { got(nil); return; }
        [[self.session dataTaskWithURL:u completionHandler:^(NSData *data, NSURLResponse *resp, NSError *err) {
            NSData *ok = (!err && [(NSHTTPURLResponse *)resp statusCode] == 200) ? data : nil;
            dispatch_async(dispatch_get_main_queue(), ^{ got(ok); });
        }] resume];
    } else {
        NSString *path = [src hasPrefix:@"file://"] ? [NSURL URLWithString:src].path : src.stringByExpandingTildeInPath;
        got([NSData dataWithContentsOfFile:path]);
    }
}

@end
