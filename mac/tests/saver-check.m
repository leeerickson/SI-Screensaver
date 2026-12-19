// CI check: loads SI Screensaver.saver the way the screensaver host does,
// shows its preview and saves a picture of it.
//   saver-check "SI Screensaver.saver" out.png
#import <Cocoa/Cocoa.h>
#import <ScreenSaver/ScreenSaver.h>

int main(int argc, const char *argv[])
{
    @autoreleasepool {
        if (argc < 3) { fprintf(stderr, "usage: saver-check BUNDLE OUT.png\n"); return 2; }
        [NSApplication sharedApplication];
        NSBundle *b = [NSBundle bundleWithPath:[NSString stringWithUTF8String:argv[1]]];
        NSError *err = nil;
        if (![b loadAndReturnError:&err]) { fprintf(stderr, "can't load: %s\n", err.description.UTF8String); return 1; }
        Class cls = b.principalClass;
        if (![cls isSubclassOfClass:[ScreenSaverView class]]) { fprintf(stderr, "principal class isn't a ScreenSaverView\n"); return 1; }
        NSRect r = NSMakeRect(0, 0, 640, 360);
        NSWindow *w = [[NSWindow alloc] initWithContentRect:r styleMask:NSWindowStyleMaskBorderless
                                                    backing:NSBackingStoreBuffered defer:NO];
        ScreenSaverView *v = [[cls alloc] initWithFrame:r isPreview:YES];
        w.contentView = v;
        [w orderFrontRegardless];
        [v startAnimation];
        if (![v hasConfigureSheet] || ![v configureSheet]) { fprintf(stderr, "no Options sheet\n"); return 1; }
        NSDate *end = [NSDate dateWithTimeIntervalSinceNow:1.0];
        while ([end timeIntervalSinceNow] > 0)
            [[NSRunLoop currentRunLoop] runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
        NSBitmapImageRep *rep = [[NSBitmapImageRep alloc]
            initWithBitmapDataPlanes:NULL pixelsWide:640 pixelsHigh:360 bitsPerSample:8 samplesPerPixel:4
                            hasAlpha:YES isPlanar:NO colorSpaceName:NSCalibratedRGBColorSpace bytesPerRow:0 bitsPerPixel:0];
        NSGraphicsContext *g = [NSGraphicsContext graphicsContextWithBitmapImageRep:rep];
        [v.layer renderInContext:g.CGContext];
        [[rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}]
            writeToFile:[NSString stringWithUTF8String:argv[2]] atomically:YES];
        [v stopAnimation];
        printf("saver loads, previews and has Options: ok (%s)\n", NSStringFromClass(cls).UTF8String);
    }
    return 0;
}
