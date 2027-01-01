// Standalone AppKit integration test for the Skyrim launcher SKSE checkbox and Play handler.
// Exercises the real macos/OptionsSkyrim.m controller, with only display, mod-manager and
// unrelated LSFG/ReShade dependencies stubbed. NSUserDefaults is redirected to a unique suite
// that is removed before the process exits.
#import <Cocoa/Cocoa.h>
#import <objc/runtime.h>
#import <stdarg.h>
#import <stdio.h>
#import <stdlib.h>
#import <string.h>

#import "FNVDisplay.h"
#import "FNVLSFG.h"
#import "FNVModManager.h"
#import "FNVOptions.h"
#import "FNVReShade.h"

// ---- Isolated defaults suite -------------------------------------------------------------

static NSUserDefaults *gTestDefaults = nil;
static NSString *gTestSuiteName = nil;
static NSMutableArray<NSWindow *> *gOpenWindows = nil;

@interface NSUserDefaults (SKSELauncherTestIsolation)
+ (NSUserDefaults *)skse_test_standardUserDefaults;
@end

@implementation NSUserDefaults (SKSELauncherTestIsolation)
+ (NSUserDefaults *)skse_test_standardUserDefaults {
    return gTestDefaults;
}
@end

static void cleanupTestState(void) {
    for (NSWindow *window in [gOpenWindows copy]) {
        [window orderOut:nil];
        [window close];
    }
    [gOpenWindows removeAllObjects];
    if (gTestDefaults && gTestSuiteName) {
        [gTestDefaults removePersistentDomainForName:gTestSuiteName];
        [gTestDefaults synchronize];
        NSUserDefaults *fresh = [[NSUserDefaults alloc] initWithSuiteName:gTestSuiteName];
        [fresh removePersistentDomainForName:gTestSuiteName];
        [fresh synchronize];
        NSURL *library = [NSFileManager.defaultManager URLForDirectory:NSLibraryDirectory
                                                              inDomain:NSUserDomainMask
                                                     appropriateForURL:nil
                                                                create:NO
                                                                 error:NULL];
        if (library) {
            NSString *plist = [library.path stringByAppendingPathComponent:
                [@"Preferences" stringByAppendingPathComponent:
                    [gTestSuiteName stringByAppendingPathExtension:@"plist"]]];
            [NSFileManager.defaultManager removeItemAtPath:plist error:NULL];
        }
    }
}

static void testFail(int line, NSString *message) {
    fprintf(stderr, "tests/skse_launcher_test.m:%d: FAIL: %s\n", line, message.UTF8String);
    cleanupTestState();
    exit(1);
}

#define CHECK(condition, ...) \
    do { \
        if (!(condition)) testFail(__LINE__, (__VA_ARGS__)); \
    } while (0)

// ---- Stubbed external dependencies (display, mod manager, LSFG/ReShade) ----------------

unsigned fnv_display_width(void) { return 1920; }
unsigned fnv_display_height(void) { return 1080; }
const char *fnv_display_adapter_description(void) { return "Test Display"; }

void fnv_lsfg_set_dll_path(const char *path) { (void)path; }
const char *fnv_lsfg_find_dll(void) { return NULL; }

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wincomplete-implementation"

@implementation FNVModManager

+ (NSURL *)defaultGameRootForGameDir:(NSString *)gameDir {
    (void)gameDir;
    return [NSURL fileURLWithPath:NSTemporaryDirectory() isDirectory:YES];
}

+ (NSURL *)defaultUserDirForGameDir:(NSString *)gameDir {
    (void)gameDir;
    return [NSURL fileURLWithPath:NSTemporaryDirectory() isDirectory:YES];
}

+ (void)presentFromWindow:(NSWindow *)parentWindow
                  gameDir:(NSString *)gameDir
                 gameRoot:(NSURL *)gameRoot
                  userDir:(NSURL *)userDir {
    (void)parentWindow; (void)gameDir; (void)gameRoot; (void)userDir;
}

+ (void)setActiveReShadePreset:(NSString *)preset forGameDir:(NSString *)gameDir {
    (void)preset; (void)gameDir;
}

+ (NSString *)activeReShadePresetForGameDir:(NSString *)gameDir {
    (void)gameDir;
    return @"";
}

+ (BOOL)hasProfileReShadePresetKeyForGameDir:(NSString *)gameDir {
    (void)gameDir;
    return NO;
}

@end

@implementation FNVReShade

+ (NSArray<NSURL *> *)availablePresetsForGameDir:(NSString *)gameDir {
    (void)gameDir;
    return @[];
}

+ (BOOL)isCompilerAvailable { return NO; }

@end

#pragma clang diagnostic pop

// Mirrors the helper in macos/FNVApp.m; FNVApp.m itself pulls in the whole game host.
void FNVApplyIniSettings(NSMutableArray<NSString *> *lines,
                         NSDictionary<NSString *, NSDictionary *> *settings) {
    for (NSString *section in settings) {
        NSDictionary *keys = settings[section];
        NSMutableSet *pending = [NSMutableSet setWithArray:keys.allKeys];
        BOOL inside = NO;
        NSInteger insert = -1;
        for (NSUInteger i = 0; i < lines.count; i++) {
            NSString *line = [lines[i] stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet];
            if ([line hasPrefix:@"["] && [line hasSuffix:@"]"]) {
                if (inside && insert < 0) insert = (NSInteger)i;
                inside = [[[line substringWithRange:NSMakeRange(1, line.length - 2)] lowercaseString] isEqualToString:section];
            } else if (inside) {
                NSRange equal = [line rangeOfString:@"="];
                if (equal.location != NSNotFound) {
                    NSString *key = [[[line substringToIndex:equal.location] stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet] lowercaseString];
                    NSArray *value = keys[key];
                    if (value) {
                        lines[i] = [NSString stringWithFormat:@"%@=%@", value[0], value[1]];
                        [pending removeObject:key];
                    }
                }
            }
        }
        if (pending.count > 0) {
            if (insert < 0) {
                insert = (NSInteger)lines.count;
                if (!inside) {
                    [lines addObject:[NSString stringWithFormat:@"[%@]", section]];
                    insert++;
                }
            }
            for (NSString *key in pending) {
                NSArray *value = keys[key];
                [lines insertObject:[NSString stringWithFormat:@"%@=%@", value[0], value[1]] atIndex:(NSUInteger)insert++];
            }
        }
    }
}

// ---- Test helpers ------------------------------------------------------------------------

static NSButton *findButton(NSView *view, NSString *title) {
    for (NSView *child in view.subviews) {
        if ([child isKindOfClass:[NSButton class]]) {
            NSButton *button = (NSButton *)child;
            if ([button.title isEqualToString:title]) return button;
        }
        NSButton *nested = findButton(child, title);
        if (nested) return nested;
    }
    return nil;
}

static NSButton *requireButton(NSWindow *window, NSString *title) {
    NSButton *button = findButton(window.contentView, title);
    CHECK(button != nil, [NSString stringWithFormat:@"missing NSButton titled '%@'", title]);
    CHECK(button.isEnabled, [NSString stringWithFormat:@"button '%@' is disabled", title]);
    CHECK(!button.isHidden, [NSString stringWithFormat:@"button '%@' is hidden", title]);
    CHECK(button.window == window, [NSString stringWithFormat:@"button '%@' is not in the presented window", title]);
    CHECK(button.superview != nil, [NSString stringWithFormat:@"button '%@' has no superview", title]);
    CHECK(button.alphaValue > 0.99, [NSString stringWithFormat:@"button '%@' is transparent", title]);
    return button;
}

static NSWindow *presentController(FNVOptionsController *controller, int *onPlayCount) {
    *onPlayCount = 0;
    NSWindow *window = [controller presentWindowWithDelegate:nil
                                                       onPlay:^(FNVLaunchSettings settings) {
        (void)settings;
        (*onPlayCount)++;
    }];
    CHECK(window != nil, @"presentWindowWithDelegate returned nil");
    CHECK(window.contentView != nil, @"presented window has no content view");
    [gOpenWindows addObject:window];
    return window;
}

static void closeWindow(NSWindow *window) {
    [window orderOut:nil];
    [window close];
    [gOpenWindows removeObject:window];
}

static BOOL savedSKSEValue(void) {
    id value = [gTestDefaults objectForKey:@"SkyrimSKSEMode"];
    CHECK(value != nil, @"SkyrimSKSEMode preference was not written");
    return [value boolValue];
}

static void createDirectory(NSString *path) {
    BOOL ok = [NSFileManager.defaultManager createDirectoryAtPath:path
                                     withIntermediateDirectories:YES
                                                      attributes:nil
                                                           error:NULL];
    CHECK(ok, [NSString stringWithFormat:@"could not create temp directory %@", path]);
}

static NSString *writePrefsFixture(NSString *base,
                                   NSString *name,
                                   NSString *prefsBody,
                                   NSString **outRoot,
                                   NSString **outUser) {
    NSString *dir = [base stringByAppendingPathComponent:name];
    NSString *root = [dir stringByAppendingPathComponent:@"root"];
    NSString *user = [dir stringByAppendingPathComponent:@"user"];
    NSString *myGames = [user stringByAppendingPathComponent:@"My Games/Skyrim"];
    createDirectory([root stringByAppendingPathComponent:@"Data"]);
    createDirectory([root stringByAppendingPathComponent:@"Skyrim"]);
    createDirectory(myGames);
    NSString *prefs = [myGames stringByAppendingPathComponent:@"SkyrimPrefs.ini"];
    BOOL wrote = [prefsBody writeToFile:prefs atomically:YES encoding:NSISOLatin1StringEncoding error:NULL];
    CHECK(wrote, [NSString stringWithFormat:@"could not write fixture prefs %@", prefs]);
    *outRoot = root;
    *outUser = user;
    return prefs;
}

static NSString *iniValue(NSString *path, NSString *sectionName, NSString *keyName) {
    NSString *text = [NSString stringWithContentsOfFile:path
                                               encoding:NSISOLatin1StringEncoding
                                                  error:NULL];
    if (!text) return nil;
    NSString *section = nil;
    for (NSString *raw in [text componentsSeparatedByCharactersInSet:NSCharacterSet.newlineCharacterSet]) {
        NSString *trimmed = [raw stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet];
        if (trimmed.length >= 2 && [trimmed hasPrefix:@"["] && [trimmed hasSuffix:@"]"]) {
            section = [[trimmed substringWithRange:NSMakeRange(1, trimmed.length - 2)]
                stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet];
            continue;
        }
        NSRange eq = [trimmed rangeOfString:@"="];
        if (eq.location == NSNotFound) continue;
        NSString *key = [[trimmed substringToIndex:eq.location]
            stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet];
        if (section && [section caseInsensitiveCompare:sectionName] == NSOrderedSame &&
            [key caseInsensitiveCompare:keyName] == NSOrderedSame) {
            return [[trimmed substringFromIndex:eq.location + 1]
                stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet];
        }
    }
    return nil;
}

static void checkScriptExt(const char *expected, int line) {
    const char *actual = getenv("SKYRIM_SCRIPT_EXT");
    if (!actual || strcmp(actual, expected) != 0) {
        testFail(line, [NSString stringWithFormat:@"SKYRIM_SCRIPT_EXT expected '%s', got '%s'",
                        expected, actual ?: "(unset)"]);
    }
}

int main(int argc, char **argv) {
    @autoreleasepool {
        NSString *base = (argc > 1) ? [NSString stringWithUTF8String:argv[1]] : NSTemporaryDirectory();
        NSString *suite = [NSString stringWithFormat:@"com.macbeth.tests.skse-launcher.%@",
                           NSProcessInfo.processInfo.globallyUniqueString];
        gTestSuiteName = [suite copy];
        gTestDefaults = [[NSUserDefaults alloc] initWithSuiteName:suite];
        CHECK(gTestDefaults != nil, @"could not create isolated NSUserDefaults suite");
        [gTestDefaults removePersistentDomainForName:suite];
        gOpenWindows = [NSMutableArray array];
        atexit(cleanupTestState);

        Method standard = class_getClassMethod([NSUserDefaults class], @selector(standardUserDefaults));
        Method isolated = class_getClassMethod([NSUserDefaults class], @selector(skse_test_standardUserDefaults));
        CHECK(standard != NULL && isolated != NULL, @"could not install NSUserDefaults test shim");
        method_exchangeImplementations(standard, isolated);

        // Deterministic renderer path; the SKSE controls are independent of the backend.
        setenv("FNV_RENDERER", "legacy", 1);
        unsetenv("FNV_MTLD3D_DYLIB");
        unsetenv("SKYRIM_SCRIPT_EXT");
        unsetenv("FNV_PROFILE_INI_DIR");

        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];

        // 1. Default: unchecked, visibly laid out, and enabled.
        FNVOptionsController *c1 = [[FNVOptionsController alloc] initWithNativeW:1920 nativeH:1080
                                                                       fullPanelH:1080 backingW:1920
                                                                         backingH:1080 refreshHz:60];
        int c1Plays = 0;
        NSWindow *w1 = presentController(c1, &c1Plays);
        NSButton *skse1 = requireButton(w1, @"SKSE mode");
        CHECK(NSEqualRects(skse1.frame, NSMakeRect(338, 68, 118, 18)),
              [NSString stringWithFormat:@"SKSE checkbox geometry changed: %@", NSStringFromRect(skse1.frame)]);
        CHECK(skse1.superview == w1.contentView, @"SKSE checkbox is not in the window content view");
        CHECK(NSContainsRect(w1.contentView.bounds, skse1.frame), @"SKSE checkbox frame is outside the content bounds");
        CHECK(skse1.state == NSControlStateValueOff, @"SKSE checkbox must default to off");
        CHECK([gTestDefaults objectForKey:@"SkyrimSKSEMode"] == nil,
              @"fresh isolated defaults unexpectedly contain SkyrimSKSEMode");

        NSButton *play1 = requireButton(w1, @"Play");
        [skse1 performClick:nil];
        CHECK(skse1.state == NSControlStateValueOn, @"clicking SKSE checkbox did not enable it");
        CHECK([gTestDefaults objectForKey:@"SkyrimSKSEMode"] == nil,
              @"SKSE checkbox should not save before Play is clicked");
        [play1 performClick:nil];
        CHECK(c1Plays == 1, @"Play callback was not invoked exactly once");
        CHECK(savedSKSEValue() == YES, @"Play did not persist SKSE mode on");
        closeWindow(w1);
        c1 = nil;

        // 2. Fresh controller loads on; turn it off and save through Play.
        FNVOptionsController *c2 = [[FNVOptionsController alloc] initWithNativeW:1920 nativeH:1080
                                                                       fullPanelH:1080 backingW:1920
                                                                         backingH:1080 refreshHz:60];
        int c2Plays = 0;
        NSWindow *w2 = presentController(c2, &c2Plays);
        NSButton *skse2 = requireButton(w2, @"SKSE mode");
        CHECK(skse2.state == NSControlStateValueOn, @"fresh controller did not load persisted SKSE on state");
        NSButton *play2 = requireButton(w2, @"Play");
        [skse2 performClick:nil];
        CHECK(skse2.state == NSControlStateValueOff, @"clicking SKSE checkbox did not disable it");
        CHECK(savedSKSEValue() == YES, @"toggling checkbox changed stored preference before Play");
        [play2 performClick:nil];
        CHECK(c2Plays == 1, @"Play callback was not invoked exactly once for off save");
        CHECK(savedSKSEValue() == NO, @"Play did not persist SKSE mode off");
        closeWindow(w2);

        // 3. Another fresh controller loads off; turn it on for the prepareGameFilesInRoot tests.
        FNVOptionsController *c3 = [[FNVOptionsController alloc] initWithNativeW:1920 nativeH:1080
                                                                       fullPanelH:1080 backingW:1920
                                                                         backingH:1080 refreshHz:60];
        int c3Plays = 0;
        NSWindow *w3 = presentController(c3, &c3Plays);
        NSButton *skse3 = requireButton(w3, @"SKSE mode");
        CHECK(skse3.state == NSControlStateValueOff, @"fresh controller did not load persisted SKSE off state");
        NSButton *play3 = requireButton(w3, @"Play");
        [skse3 performClick:nil];
        CHECK(skse3.state == NSControlStateValueOn, @"clicking SKSE checkbox did not re-enable it");
        [play3 performClick:nil];
        CHECK(c3Plays == 1, @"Play callback was not invoked exactly once for on save");
        CHECK(savedSKSEValue() == YES, @"Play did not persist re-enabled SKSE mode");
        closeWindow(w3);

        // 4. prepareGameFilesInRoot: explicit bGamepadEnable=0 is preserved, SKSE env follows off.
        NSString *root = nil, *user = nil;
        NSString *prefs = writePrefsFixture(base, @"prepare-auto-off",
            @"[Display]\n"
             "iSize W=1280\n"
             "iSize H=720\n"
             "bFull Screen=1\n"
             "\n"
             "[MAIN]\n"
             "bGamepadEnable=0\n", &root, &user);
        unsetenv("SKYRIM_SCRIPT_EXT");
        [c2 prepareGameFilesInRoot:[NSURL fileURLWithPath:root isDirectory:YES]
                           userDir:[NSURL fileURLWithPath:user isDirectory:YES]
                              outW:1920 outH:1080];
        checkScriptExt("0", __LINE__);
        NSString *gamepad = iniValue(prefs, @"MAIN", @"bGamepadEnable");
        CHECK([gamepad isEqualToString:@"0"],
              [NSString stringWithFormat:@"explicit bGamepadEnable=0 was not preserved (got %@)", gamepad]);

        // 5. Default gamepad value becomes 1; SKSE env follows on.
        prefs = writePrefsFixture(base, @"prepare-auto-on",
            @"[Display]\n"
             "iSize W=1280\n"
             "iSize H=720\n"
             "\n"
             "[MAIN]\n", &root, &user);
        unsetenv("SKYRIM_SCRIPT_EXT");
        [c3 prepareGameFilesInRoot:[NSURL fileURLWithPath:root isDirectory:YES]
                           userDir:[NSURL fileURLWithPath:user isDirectory:YES]
                              outW:1920 outH:1080];
        checkScriptExt("1", __LINE__);
        gamepad = iniValue(prefs, @"MAIN", @"bGamepadEnable");
        CHECK([gamepad isEqualToString:@"1"],
              [NSString stringWithFormat:@"default bGamepadEnable did not become 1 (got %@)", gamepad]);

        // 6. Explicit SKYRIM_SCRIPT_EXT values are never overwritten by prepareGameFilesInRoot.
        prefs = writePrefsFixture(base, @"prepare-override-one",
            @"[Display]\n"
             "iSize W=1280\n"
             "iSize H=720\n", &root, &user);
        setenv("SKYRIM_SCRIPT_EXT", "1", 1);
        [c2 prepareGameFilesInRoot:[NSURL fileURLWithPath:root isDirectory:YES]
                           userDir:[NSURL fileURLWithPath:user isDirectory:YES]
                              outW:1920 outH:1080];
        checkScriptExt("1", __LINE__);

        prefs = writePrefsFixture(base, @"prepare-override-zero",
            @"[Display]\n"
             "iSize W=1280\n"
             "iSize H=720\n", &root, &user);
        setenv("SKYRIM_SCRIPT_EXT", "0", 1);
        [c3 prepareGameFilesInRoot:[NSURL fileURLWithPath:root isDirectory:YES]
                           userDir:[NSURL fileURLWithPath:user isDirectory:YES]
                              outW:1920 outH:1080];
        checkScriptExt("0", __LINE__);

        // 7. bGamepadEnable precedence: [MAIN] explicit value wins over [Controls].
        prefs = writePrefsFixture(base, @"prepare-gamepad-explicit-one",
            @"[Display]\n"
             "iSize W=1280\n"
             "iSize H=720\n"
             "\n"
             "[MAIN]\n"
             "bGamepadEnable=1\n", &root, &user);
        [c2 prepareGameFilesInRoot:[NSURL fileURLWithPath:root isDirectory:YES]
                           userDir:[NSURL fileURLWithPath:user isDirectory:YES]
                              outW:1920 outH:1080];
        gamepad = iniValue(prefs, @"MAIN", @"bGamepadEnable");
        CHECK([gamepad isEqualToString:@"1"],
              [NSString stringWithFormat:@"explicit bGamepadEnable=1 in MAIN was not preserved (got %@)", gamepad]);

        prefs = writePrefsFixture(base, @"prepare-gamepad-main-zero-controls-one",
            @"[Display]\n"
             "iSize W=1280\n"
             "iSize H=720\n"
             "\n"
             "[MAIN]\n"
             "bGamepadEnable=0\n"
             "\n"
             "[Controls]\n"
             "bGamepadEnable=1\n", &root, &user);
        [c2 prepareGameFilesInRoot:[NSURL fileURLWithPath:root isDirectory:YES]
                           userDir:[NSURL fileURLWithPath:user isDirectory:YES]
                              outW:1920 outH:1080];
        gamepad = iniValue(prefs, @"MAIN", @"bGamepadEnable");
        CHECK([gamepad isEqualToString:@"0"],
              [NSString stringWithFormat:@"MAIN bGamepadEnable=0 did not beat Controls=1 (got %@)", gamepad]);

        prefs = writePrefsFixture(base, @"prepare-gamepad-main-one-controls-zero",
            @"[Display]\n"
             "iSize W=1280\n"
             "iSize H=720\n"
             "\n"
             "[MAIN]\n"
             "bGamepadEnable=1\n"
             "\n"
             "[Controls]\n"
             "bGamepadEnable=0\n", &root, &user);
        [c2 prepareGameFilesInRoot:[NSURL fileURLWithPath:root isDirectory:YES]
                           userDir:[NSURL fileURLWithPath:user isDirectory:YES]
                              outW:1920 outH:1080];
        gamepad = iniValue(prefs, @"MAIN", @"bGamepadEnable");
        CHECK([gamepad isEqualToString:@"1"],
              [NSString stringWithFormat:@"MAIN bGamepadEnable=1 did not beat Controls=0 (got %@)", gamepad]);

        w1 = nil;
        w2 = nil;
        w3 = nil;
        c2 = nil;
        c3 = nil;
        cleanupTestState();
        puts("skse_launcher_test: PASS");
    }
    return 0;
}
