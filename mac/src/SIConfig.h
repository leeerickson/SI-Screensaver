// SI Screensaver for macOS: settings, playlists, paths, log, weather and
// shared settings. The settings file is the same INI format as the Windows
// version (one [MonitorN] section per monitor), so an exported file works on
// both.
#import <Cocoa/Cocoa.h>

#define SI_APP_NAME    @"SI Screensaver"
#define SI_VERSION     @"2.5.0"
#define SI_BUILTIN_URL @"https://www.dancersinc.com/signage-display/"
#define SI_MAX_MONS    16
#define SI_MAX_ITEMS   24

typedef NS_ENUM(NSInteger, SICloseOn) {
    SICloseOnAny = 0,       // mouse moves or a key is pressed
    SICloseOnKeyboard = 1,  // a key is pressed (mouse ignored)
    SICloseOnHotkey = 2,    // only Ctrl+Shift+Q
};

// Posted on the main thread when the settings in use have changed (saved in
// Settings, or the shared settings file changed). Displays restart with them.
extern NSString *const SIConfigChangedNotification;

@interface SIItem : NSObject
@property (copy) NSString *url;
@property NSInteger start, end;   // minutes after midnight, -1 = always
@property NSInteger secs;         // 0 = use "show each page for"
- (BOOL)activeAtMinute:(NSInteger)minute;
@end

@interface SIConfig : NSObject <NSCopying>
@property (strong) NSMutableArray<NSString *> *playlists;  // SI_MAX_MONS entries, lines joined by \n
@property NSInteger rotateSecs, reloadMins;
@property BOOL mute;
@property NSInteger timeFormat;    // 0 system setting, 1 12-hour, 2 24-hour
@property BOOL showSeconds, showDate;
@property NSInteger color, size;   // colour index (Pink, White, Cyan, Gold, Green), 0-2
@property BOOL celsius;
@property (copy) NSString *city, *message, *logo;
@property NSInteger closeOn;
@property BOOL autostart;          // local only
@property (copy) NSString *shared; // local only

+ (instancetype)defaultConfig;
// Reads an INI file (UTF-16 or UTF-8). With localKeys NO the per-computer
// settings (start at login, shared settings) are left alone.
- (BOOL)readINIAtPath:(NSString *)path localKeys:(BOOL)localKeys;
- (BOOL)readINIData:(NSData *)data localKeys:(BOOL)localKeys;
// Writes UTF-16 with a BOM, the format the Windows version reads.
- (BOOL)writeINIToPath:(NSString *)path monitors:(NSInteger)monitors;
- (NSArray<SIItem *> *)itemsForMonitor:(NSInteger)index;
+ (NSArray<SIItem *> *)parsePlaylist:(NSString *)text;
+ (NSString *)normalizeURL:(NSString *)s;
@end

// Spike-tape colours shared by the studio tools.
NSColor *SIAccentColor(NSInteger index);
NSArray<NSString *> *SIColorNames(void);

// Screens in the same order as the Windows version numbers monitors:
// the main screen first, then left to right, then top to bottom.
NSArray<NSScreen *> *SIOrderedScreens(void);
NSInteger SIMonitorIndexForScreen(NSScreen *screen);

@interface SIStore : NSObject
+ (NSString *)directory;     // Application Support/SI Screensaver
+ (NSString *)iniPath;
+ (NSString *)sharedCachePath;
+ (NSString *)logPath;
+ (NSString *)previousLogPath;
+ (BOOL)insideScreenSaverHost;
+ (SIConfig *)loadLocal;
// Local settings, replaced by the last copy of the shared file when one is set.
+ (SIConfig *)loadEffective;
+ (void)logStart:(NSString *)mode;
+ (void)log:(NSString *)format, ... NS_FORMAT_FUNCTION(1, 2);
@end

// Weather for the clock and the shared-settings check, one per process.
@interface SIServices : NSObject
+ (instancetype)shared;
@property (readonly, strong) SIConfig *config;   // settings in use
@property (nonatomic, readonly, copy) NSString *weather;    // "51°F  Overcast  ·  Portland" or empty
@property (copy) NSString *weatherOverride;      // for screenshots
- (void)start;            // loads settings, starts the timers (safe to call again)
- (void)reloadConfig;     // after Settings saved: reload and notify
- (void)stop;
@end
