#import "FNVWabbajackInstall.h"
#include <fcntl.h>
#include <unistd.h>
#include <CommonCrypto/CommonDigest.h>
#include <sys/stat.h>

// Some archives restore read-only directories. Only repair private staging
// directories, never regular files (possibly hard links) or symlink targets.
static void RemoveScratch(NSURL *root) {
    NSFileManager *fm = NSFileManager.defaultManager;
    if (!root || [fm removeItemAtURL:root error:NULL]) return;
    NSDirectoryEnumerator *items = [fm enumeratorAtURL:root includingPropertiesForKeys:nil
                                               options:0 errorHandler:nil];
    for (NSURL *item in items) {
        struct stat info;
        if (lstat(item.fileSystemRepresentation, &info) == 0 && S_ISDIR(info.st_mode))
            fchmodat(AT_FDCWD, item.fileSystemRepresentation, 0700, AT_SYMLINK_NOFOLLOW);
    }
    [fm removeItemAtURL:root error:NULL];
}

static NSError *InstallError(NSString *text) {
    return [NSError errorWithDomain:@"FNVWabbajackInstall" code:1 userInfo:@{NSLocalizedDescriptionKey:text}];
}

static NSString *SanitizedModSlug(NSString *name) {
    NSMutableString *out = [NSMutableString string];
    BOOL lastUnderscore = NO;
    for (NSUInteger i = 0; i < name.length && out.length < 64; i++) {
        unichar c = [name characterAtIndex:i];
        BOOL ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') || c == '-' || c == '.';
        if (ok) {
            [out appendFormat:@"%C", c];
            lastUnderscore = NO;
        } else if (!lastUnderscore && out.length > 0) {
            [out appendString:@"_"];
            lastUnderscore = YES;
        }
    }
    while ([out hasPrefix:@"."] || [out hasPrefix:@"_"] || [out hasPrefix:@"-"]) {
        [out deleteCharactersInRange:NSMakeRange(0, 1)];
    }
    while ([out hasSuffix:@"."] || [out hasSuffix:@"_"] || [out hasSuffix:@"-"]) {
        [out deleteCharactersInRange:NSMakeRange(out.length - 1, 1)];
    }
    return out.length ? out : @"mod";
}

// Deterministic folder name: <ReadableModName>-<8-hex content hash>.
// Identical mods across profiles or reinstalls map to the exact same folder on disk,
// while different versions or patched variants of the same mod stay isolated.
static NSString *DeterministicModIdentifier(NSString *name, NSArray<NSString *> *manifestLines) {
    NSArray<NSString *> *sorted = [manifestLines sortedArrayUsingSelector:@selector(compare:)];
    NSData *data = [[sorted componentsJoinedByString:@"\n"] dataUsingEncoding:NSUTF8StringEncoding];
    unsigned char digest[CC_SHA256_DIGEST_LENGTH];
    CC_SHA256(data.bytes, (CC_LONG)data.length, digest);
    return [NSString stringWithFormat:@"%@-%02x%02x%02x%02x",
            SanitizedModSlug(name), digest[0], digest[1], digest[2], digest[3]];
}

static BOOL Extract(NSURL *archive, NSURL *folder, BOOL inlineOnly, NSError **error) {
    if (![NSFileManager.defaultManager createDirectoryAtURL:folder withIntermediateDirectories:YES
                                                attributes:nil error:error]) return NO;
    NSTask *task = [[NSTask alloc] init];
    task.executableURL = [NSURL fileURLWithPath:@"/usr/bin/bsdtar"];
    NSMutableArray *args = [@[@"-xf", archive.path, @"-C", folder.path] mutableCopy];
    if (inlineOnly) [args addObjectsFromArray:@[@"--", @"[0-9a-fA-F]*-*-*-*-*"]];
    task.arguments = args;
    task.standardError = NSFileHandle.fileHandleWithNullDevice;
    if (![task launchAndReturnError:error]) return NO;
    [task waitUntilExit];
    if (task.terminationStatus == 0) return YES;
    if (error) *error = InstallError([NSString stringWithFormat:@"Could not extract %@.", archive.lastPathComponent]);
    return NO;
}

static NSURL *RegularFile(NSURL *folder, NSString *relative) {
    if (!FNVWabbajackPathParts(relative).count) return nil;
    NSURL *file = [folder URLByAppendingPathComponent:relative];
    if (![file.URLByResolvingSymlinksInPath.path hasPrefix:
          [folder.URLByResolvingSymlinksInPath.path stringByAppendingString:@"/"]]) return nil;
    NSDictionary *attrs = [NSFileManager.defaultManager attributesOfItemAtPath:file.path error:NULL];
    return [attrs.fileType isEqual:NSFileTypeRegular] ? file : nil;
}

// Octodiff v1. Read unaligned lengths without assuming the host byte order.
static uint64_t ReadLength(const uint8_t *bytes) {
    uint64_t n;
    memcpy(&n, bytes, sizeof n);
    return CFSwapInt64LittleToHost(n);
}

// Stream the output into the private staging area. The game and cache are read-only.
static BOOL ApplyDelta(NSURL *file, NSURL *patch, NSURL *target, NSNumber *size, NSProgress *progress) {
    if (!patch || ![size isKindOfClass:NSNumber.class] || size.unsignedLongLongValue > UINT32_MAX) return NO;
    NSData *delta = [NSData dataWithContentsOfURL:patch options:NSDataReadingMappedIfSafe error:NULL];
    const uint8_t *p = delta.bytes;
    if (delta.length < 42 || memcmp(p, "OCTODELTA\x01\x04" "SHA1\x14\0\0\0", 19) ||
        memcmp(p + 39, ">>>", 3)) return NO;
    NSData *source = [NSData dataWithContentsOfURL:file options:NSDataReadingMappedIfSafe error:NULL];
    if (!source) return NO;
    int fd = open(target.fileSystemRepresentation, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0) return NO;
    NSUInteger left = size.unsignedIntegerValue, pos = 42;
    CC_SHA1_CTX sha;
    CC_SHA1_Init(&sha);
    BOOL valid = YES;
    while (valid && pos < delta.length) {
        uint8_t op = p[pos++];
        NSUInteger fields = op == 0x60 ? 16 : 8;
        if ((op != 0x60 && op != 0x80) || delta.length - pos < fields) { valid = NO; break; }
        uint64_t offset = op == 0x60 ? ReadLength(p + pos) : pos + fields;
        pos += fields;
        uint64_t count = ReadLength(p + pos - 8);
        NSData *input = op == 0x60 ? source : delta;
        if (offset > input.length || count > input.length - offset || count > left) { valid = NO; break; }
        if (op == 0x80) pos += count;
        left -= count;
        while (count) {
            if (progress.cancelled) { valid = NO; break; }
            const uint8_t *data = (const uint8_t *)input.bytes + offset;
            ssize_t n = write(fd, data, MIN(count, 1024 * 1024));
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) { valid = NO; break; }
            CC_SHA1_Update(&sha, data, (CC_LONG)n);
            offset += n;
            count -= n;
        }
    }
    uint8_t hash[CC_SHA1_DIGEST_LENGTH];
    CC_SHA1_Final(hash, &sha);
    return close(fd) == 0 && valid && left == 0 && !memcmp(hash, p + 19, sizeof hash);
}

static NSArray *ReadLines(NSURL *url) {
    if (!url) return @[];
    NSString *text = [NSString stringWithContentsOfURL:url encoding:NSUTF8StringEncoding error:NULL]
        ?: [NSString stringWithContentsOfURL:url encoding:NSISOLatin1StringEncoding error:NULL];
    NSMutableArray *lines = [NSMutableArray array];
    for (NSString *raw in [text componentsSeparatedByCharactersInSet:NSCharacterSet.newlineCharacterSet]) {
        NSString *line = [raw stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet];
        if (line.length && ![line hasPrefix:@"#"]) [lines addObject:line];
    }
    return lines;
}

@interface FNVWabbajackInstall ()
@property (nonatomic, strong) NSURL *root;
@property (nonatomic, strong) NSArray *directives;
@property (nonatomic, strong) NSDictionary *gameFiles;
@property (nonatomic) BOOL falloutNV;
@property (nonatomic, strong) NSArray *profileINIs;
@property (nonatomic, strong) NSDictionary *profileFiles;
@property (nonatomic, copy) NSString *selectedProfile;
@property (nonatomic, strong) NSArray *mods;
@property (nonatomic, strong) NSArray *plugins;
@property (nonatomic, strong) NSArray *skipped;
@property (nonatomic, copy) NSArray<NSString *> *disabled;
@property (nonatomic, copy) NSArray<NSString *> *missingPlugins;
@end

@implementation FNVWabbajackInstall

- (void)dealloc {
    RemoveScratch(_root);
}

- (NSArray *)profiles {
    return [self.profileFiles.allKeys sortedArrayUsingSelector:@selector(localizedStandardCompare:)];
}

+ (instancetype)openList:(FNVWabbajackList *)list error:(NSError **)error {
    NSDictionary *manifest = [FNVWabbajack manifestAtURL:list.localPackage error:error];
    if (!manifest) return nil;
    if (![manifest[@"Directives"] isKindOfClass:NSArray.class]) {
        if (error) *error = InstallError(@"The package has no installation directives.");
        return nil;
    }
    FNVWabbajackInstall *plan = [self new];
    plan.directives = manifest[@"Directives"];
    plan.falloutNV = [list.gameDir isEqual:@"FalloutNV"];
    NSMutableDictionary *gameFiles = [NSMutableDictionary dictionary];
    NSArray *archives = manifest[@"Archives"];
    if (![archives isKindOfClass:NSArray.class]) archives = @[];
    for (id archive in archives) {
        if (![archive isKindOfClass:NSDictionary.class]) continue;
        NSDictionary *state = archive[@"State"];
        if (![state isKindOfClass:NSDictionary.class] || ![state[@"$type"] isKindOfClass:NSString.class] ||
            ![state[@"$type"] hasPrefix:@"GameFileSource"] || ![archive[@"Hash"] isKindOfClass:NSString.class] ||
            ![state[@"Game"] isKindOfClass:NSString.class] ||
            ![[FNVWabbajack gameDirForListGame:state[@"Game"]] isEqual:list.gameDir]) continue;
        NSArray *parts = FNVWabbajackPathParts(state[@"GameFile"]);
        if (parts.count == 2 && [parts[0] caseInsensitiveCompare:@"Data"] == NSOrderedSame &&
            [@[@"esm",@"esp",@"bsa"] containsObject:[parts.lastObject pathExtension].lowercaseString])
            gameFiles[archive[@"Hash"]] = parts.lastObject;
    }
    plan.gameFiles = gameFiles;
    NSURL *scratch = [NSURL fileURLWithPath:NSTemporaryDirectory() isDirectory:YES];
    plan.root = [scratch URLByAppendingPathComponent:NSUUID.UUID.UUIDString isDirectory:YES];
    NSURL *embedded = [plan.root URLByAppendingPathComponent:@"embedded"];
    if (!Extract(list.localPackage, embedded, YES, error)) return nil;
    NSMutableDictionary *profiles = [NSMutableDictionary dictionary];
    for (id directive in plan.directives) {
        if (![directive isKindOfClass:NSDictionary.class]) continue;
        NSArray<NSString *> *parts = FNVWabbajackPathParts(directive[@"To"]);
        if (parts.count != 3 || ![parts.firstObject.lowercaseString isEqual:@"profiles"]) continue;
        NSString *leaf = parts.lastObject.lowercaseString;
        BOOL ini = [@[@"fallout.ini", @"falloutcustom.ini", @"falloutprefs.ini", @"oblivion.ini",
                      @"skyrim.ini", @"skyrimprefs.ini", @"skyrimcustom.ini"] containsObject:leaf];
        // MO2 profile metadata (settings.ini, savepath.ini, initweaks.ini, ...) is not a game
        // configuration file and must not be staged into the game's profile INI directory.
        if (parts.lastObject.pathExtension.length && [parts.lastObject.pathExtension.lowercaseString isEqual:@"ini"] && !ini)
            continue;
        if (!ini && ![@[@"plugins.txt", @"modlist.txt"] containsObject:leaf]) continue;
        if (![directive[@"$type"] isEqual:@"InlineFile"]) continue;
        NSURL *file = RegularFile(embedded, directive[@"SourceDataID"]);
        // Wabbajack can trim modlist.txt after recording its pre-export hash.
        // Use it only to select known directive names, never as a file payload.
        if (!file || ((ini || (![leaf isEqual:@"modlist.txt"] && directive[@"Hash"])) &&
            ![[FNVWabbajack hashForFile:file error:NULL] isEqual:directive[@"Hash"]])) {
            if (error) *error = InstallError([NSString stringWithFormat:@"Invalid profile file: %@", leaf]);
            return nil;
        }
        if (ini && ![[NSFileManager.defaultManager attributesOfItemAtPath:file.path error:NULL] fileSize]) continue;
        if (!profiles[parts[1]]) profiles[parts[1]] = [NSMutableDictionary dictionary];
        profiles[parts[1]][leaf] = file;
    }
    for (NSString *key in profiles.allKeys)
        if (!profiles[key][@"modlist.txt"]) [profiles removeObjectForKey:key];
    if (!profiles.count) {
        if (error) *error = InstallError(@"This package has no readable Mod Organizer profile.");
        return nil;
    }
    plan.profileFiles = profiles;
    return plan;
}

// Convert only the destinations in the selected MO2 profile. A missing file invalidates
// its entire mod, so a partly extracted mod never gets enabled.
- (BOOL)prepareProfile:(NSString *)profile entries:(NSArray<NSDictionary *> *)entries
              progress:(NSProgress *)progress error:(NSError **)error {
    self.profileINIs = @[];
    self.mods = @[];
    self.skipped = @[];
    self.plugins = @[];
    self.disabled = @[];
    self.missingPlugins = @[];
    if (!self.profileFiles[profile]) {
        if (error) *error = InstallError(@"Unknown Wabbajack profile.");
        return NO;
    }
    NSArray *lines = ReadLines(self.profileFiles[profile][@"modlist.txt"]);
    NSMutableOrderedSet *order = [NSMutableOrderedSet orderedSet];
    NSMutableDictionary *names = [NSMutableDictionary dictionary];
    NSMutableArray<NSString *> *disabledNames = [NSMutableArray array];
    for (NSString *line in lines.reverseObjectEnumerator) {
        if (![line hasPrefix:@"+"]) continue;
        NSString *name = [line substringFromIndex:1];
        [order addObject:name.lowercaseString];
        names[name.lowercaseString] = name;
    }
    for (NSString *line in lines) {
        if (![line hasPrefix:@"-"] || line.length < 2) continue;
        NSString *name = [line substringFromIndex:1];
        if ([name hasSuffix:@"_separator"]) continue;
        if (![disabledNames containsObject:name]) [disabledNames addObject:name];
    }
    self.disabled = disabledNames;
    NSMutableDictionary *groups = [NSMutableDictionary dictionary];
    NSMutableDictionary *directories = [NSMutableDictionary dictionary];
    NSMutableDictionary<NSString *, NSMutableArray<NSString *> *> *manifests = [NSMutableDictionary dictionary];
    NSMutableDictionary *rejected = [NSMutableDictionary dictionary];
    NSMutableSet *populated = [NSMutableSet set];
    // Only accept the known data companions from this mixed archive. Never
    // enable the DLL, its debug symbols, or an incomplete runner/function pair.
    NSSet *itrPaths = [NSSet setWithArray:@[@"nvse/plugins/scripts/ln_itr-nvse-mcm.txt",
                                            @"nvse/user_defined_functions/itr-nvse/onmcmupdate.gek",
                                            @"mcm/itr-nvse.json"]];
    NSMutableSet *selectedITR = [NSMutableSet set];
    NSDictionary *nativeServices = self.falloutNV ? @{
        @"nvse/plugins/nvtf.dll": @"Windows DLL skipped. MacBeth handles frame timing and Havok updates when enabled.",
        @"nvse/plugins/ui_organizer.dll": @"Windows DLL skipped. FME loads public and private menu prefabs.",
        @"nvse/plugins/mlf.dll": @"Windows DLL skipped. MacBeth raises the open-file limit when available.",
        @"nvse/plugins/crashlogger.dll": @"Windows DLL skipped. MacBeth logs memory faults in its own format.",
        @"nvse/plugins/improved_console.dll": @"Windows DLL skipped. FME prints typed results for console queries.",
        @"nvse/plugins/fallout shader loader.dll": @"FME loads compatible loose shaders in profile order; shaders that need extra provider parameters stay inactive unless the matching native provider is active.",
        @"nvse/plugins/highreslocalmaps.dll": @"FME reads HighResLocalMaps.ini and sets the local map resolution natively.",
        @"nvse/plugins/lodflickerfix.dll": @"FME imports the shaders and enables its native Reverse-Z LOD Flicker Fix when the staged pack is present; override with [Fixes] LODFlickerFix=0.",
        @"nvse/plugins/depthresolve.dll": @"The shaders are imported and the native Depth Resolve provider activates automatically.",
        @"nvse/plugins/vanillaplusterrain.dll": @"The shaders are imported and the native Vanilla Plus Terrain lighting provider activates automatically.",
        @"nvse/plugins/vanillaplusparticles.dll": @"The shaders are imported and the native Vanilla Plus Particles provider activates when the soft-shader pack and Depth Resolve are present.",
        @"nvse/plugins/lod fixes.dll": @"The LOD Fixes INI is imported; FME implements the landscape LOD specular fix and keeps the remaining LOD fixes unverified.",
        @"nvse/plugins/climatecontrol.dll": @"Windows DLL skipped. FME implements Climate Control's interior weather scheduling natively; its loose weather/rain assets and ESP plugins are imported.",
        @"nvse/plugins/viewmodel shading fix.dll": @"Windows DLL skipped. FME implements Viewmodel Shading Fix's eye offset, player-light, Pip-Boy light and culler-frustum patches natively.",
        @"nvse/plugins/viewmodelshadingfix.dll": @"Windows DLL skipped. FME implements Viewmodel Shading Fix's eye offset, player-light, Pip-Boy light and culler-frustum patches natively.",
        @"nvse/plugins/nvse_console_clipboard.dll": @"Windows DLL skipped. Console Paste clipboard commands are not implemented natively.",
        @"nvse/plugins/highreswaterdepth.dll": @"Windows DLL skipped. FME implements High Resolution Water Fog's framebuffer-sized water fog render targets natively.",
        @"nvse/plugins/highreswaterfog.dll": @"Windows DLL skipped. FME implements High Resolution Water Fog's framebuffer-sized water fog render targets natively.",
        @"nvse/plugins/hdppipboy.dll": @"Windows DLL skipped. FME implements High Resolution Screens' framebuffer-width override natively.",
        @"nvse/plugins/hdpipboy.dll": @"Windows DLL skipped. FME implements High Resolution Screens' framebuffer-width override natively.",
        @"nvse/plugins/diamovenvse.dll": @"Windows DLL skipped. FME reads DiaMoveNVSE.ini and implements its turn-frame state tracking natively.",
        @"nvse/plugins/cloudupgrade.dll": @"Windows DLL skipped. FME reads CloudUpgrade.ini and implements dynamic multi-layer cloud speed and volatility modulation natively.",
        @"nvse/plugins/bettercaravan.dll": @"Windows DLL skipped. FME reads BetterCaravan.ini; Caravan behavior changes are not implemented natively.",
        @"nvse/plugins/moonlightnvse.dll": @"Windows DLL skipped. FME reads MoonlightNVSE.ini and implements its moon rotation, interior north-angle fix, phase brightness and color behavior natively.",
        @"nvse/plugins/johnnyguitar.dll": @"FME reads JohnnyGuitar.ini and implements many script commands and selected fixes; some gameplay fixes are still pending.",
        @"nvse/plugins/jip_nvse.dll": @"Windows DLL skipped. FME implements JIP LN's script command surface and selected engine patches natively; some gameplay patches remain pending.",
        @"nvse/plugins/knvse.dll": @"Windows DLL skipped. FME implements kNVSE animation overrides and selected controller/sequence behavior natively; some features remain pending.",
        @"nvse/plugins/hnvse.dll": @"Windows DLL skipped. FME reads hNVSE.ini and implements the XCLR region-list merge natively.",
        @"nvse/plugins/nvse_stewie_tweaks.dll": @"Windows DLL skipped. FME reads the Stewie Tweaks INIs and implements the supported toggle subset natively; remaining toggles are pending.",
        @"nvse/plugins/showoffnvse.dll": @"Windows DLL skipped. FME implements the supported ShowOff script commands, JSON pointer queries and INI caching natively; other ShowOff features and fixes remain pending.",
        @"nvse/plugins/thirdpersonaimfix.dll": @"Windows DLL skipped. FME implements ThirdPersonAimFix.ini's iBlend correction natively.",
        @"nvse/plugins/engineoptimizations.dll": @"Windows DLL skipped. Its Windows x86 helper inlining is superseded by MacBeth's AOT arm64 build and native host optimizations.",
        @"nvse/plugins/celloffsetgenerator.dll": @"Windows DLL skipped. Cell Offset Generator has no native implementation; its menu prefab is imported.",
        @"nvse/plugins/weapon_lag_fix.dll": @"Windows DLL skipped. FME can bypass the minimum-frame sleep for the weapon HUD timer.",
        @"nvse/plugins/vatslagfix.dll": @"Windows DLL skipped. FME can refresh VATS targets when the menu requests an update.",
        @"nvse/plugins/muzzleflashfix.dll": @"Windows DLL skipped. FME can synchronize muzzle flash light visibility with flash activity.",
        @"nvse/plugins/externalemittancefix.dll": @"Windows DLL skipped. FME can apply sky colors to emissive materials during weather transitions.",
        @"nvse/plugins/dof-fix.dll": @"Windows DLL skipped. FME can apply depth of field before rendering the first-person model.",
        @"nvse/plugins/actorcausesavebloatfix.dll": @"Windows DLL skipped. FME can omit transient ActorCause lists from saves.",
        @"nvse/plugins/zlibupdate.dll": @"Windows DLL skipped. MacBeth can use system zlib for compressed game data after profile activation.",
        @"nvse/plugins/alpha fixes.dll": @"Windows DLL skipped. FME can adjust alpha blending and transparency multisampling for texture effects and particles.",
        @"nvse/plugins/viewmodelshakefix.dll": @"Windows DLL skipped. FME can stabilize the viewmodel position during rendering."
    } : nil;
    NSDictionary<NSString *, NSSet<NSString *> *> *mixed = self.falloutNV ?
        [FNVModlistIO falloutNVDataFilesForDirectives:self.directives] : nil;
    NSMutableDictionary *nativeNotes = [NSMutableDictionary dictionary];
    NSMutableDictionary *specialNotes = [NSMutableDictionary dictionary];
    NSMutableSet *specialDataOnly = [NSMutableSet set];
    NSString *itrHash = nil;
    for (NSDictionary *entry in entries)
        if (self.falloutNV && [entry[@"itrScripts"] boolValue] && [entry[@"compatible"] boolValue] &&
            [entry[@"game"] isEqual:@"FalloutNV"]) itrHash = entry[@"hash"];
    for (id directive in self.directives) {
        if (![directive isKindOfClass:NSDictionary.class]) continue;
        NSArray<NSString *> *parts = FNVWabbajackPathParts(directive[@"To"]);
        if (parts.count < 3 || ![parts[0].lowercaseString isEqual:@"mods"]) continue;
        NSString *key = parts[1].lowercaseString;
        if (!names[key] || [parts[2].lowercaseString isEqual:@"meta.ini"]) continue;
        NSString *leaf = parts.lastObject.lowercaseString;
        if ([leaf hasSuffix:@".mohidden"]) continue;
        NSString *relative = [[parts subarrayWithRange:NSMakeRange(2, parts.count - 2)] componentsJoinedByString:@"/"];
        if (itrHash && [key isEqual:@"itr nvse"]) {
            if (![itrPaths containsObject:relative.lowercaseString]) continue;
            NSArray *source = directive[@"ArchiveHashPath"];
            if (![directive[@"$type"] isEqual:@"FromArchive"] || ![source isKindOfClass:NSArray.class] ||
                source.count != 2 || ![source.firstObject isEqual:itrHash]) continue;
            [selectedITR addObject:relative.lowercaseString];
        }
        if (self.falloutNV && [key isEqual:@"the mod configuration menu"] &&
            ([relative.lowercaseString isEqual:@"nvse/plugins/mcm.dll"] ||
             [relative.lowercaseString isEqual:@"nvse/plugins/mcm.pdb"])) {
            specialNotes[key] = @"MCM ESP/UI files are imported. Windows MCM.dll skipped; FME provides its menu runtime natively.";
            [specialDataOnly addObject:key];
            continue;
        }
        if (mixed[key] && ![mixed[key] containsObject:relative.lowercaseString]) {
            NSString *note = nativeServices[relative.lowercaseString];
            if (note) nativeNotes[key] = note;
            continue;
        }
        if ([@[@"dll",@"asi",@"exe",@"dylib",@"so",@"bundle",@"bat",@"cmd",@"sh"] containsObject:leaf.pathExtension] ||
            [parts[2].lowercaseString isEqual:@"root"] || [parts[2].lowercaseString isEqual:@"fme"]) {
            NSString *note = nativeServices[relative.lowercaseString];
            rejected[key] = note ?: [NSString stringWithFormat:
                @"native code or game-root files skipped (%@); no compatible data files", relative];
            continue;
        }
        NSString *type = directive[@"$type"];
        NSArray *path = directive[@"ArchiveHashPath"];
        NSString *source = nil;
        NSString *group = nil;
        NSArray<NSString *> *nested = @[];
        if ([type isEqual:@"InlineFile"]) {
            source = directive[@"SourceDataID"];
            group = @"embedded";
        } else if (([type isEqual:@"FromArchive"] || [type isEqual:@"PatchedFromArchive"]) &&
                   [path isKindOfClass:NSArray.class] && path.count && [path[0] isKindOfClass:NSString.class] &&
                   (self.gameFiles[path[0]] ? path.count == 1 :
                    (path.count >= 2 && path.count <= 5))) {
            if (self.gameFiles[path[0]]) {
                source = self.gameFiles[path[0]];
                group = path[0];
            } else {
                NSMutableArray<NSString *> *validated = [NSMutableArray array];
                BOOL valid = YES;
                for (NSUInteger i = 1; i < path.count; i++) {
                    NSArray<NSString *> *segments = FNVWabbajackPathParts(path[i]);
                    if (!segments.count) { valid = NO; break; }
                    [validated addObject:[segments componentsJoinedByString:@"/"]];
                }
                if (valid) {
                    source = validated.lastObject;
                    nested = [validated subarrayWithRange:NSMakeRange(0, validated.count - 1)];
                    group = path[0];
                }
            }
        }
        if (!group.length || !FNVWabbajackPathParts(source).count) {
            rejected[key] = @"unsupported patch or nested archive";
            continue;
        }
        if (!manifests[key]) manifests[key] = [NSMutableArray array];
        NSString *targetHash = [directive[@"Hash"] isKindOfClass:NSString.class] ? directive[@"Hash"] : @"";
        [manifests[key] addObject:[NSString stringWithFormat:@"%@=%@", relative.lowercaseString, targetHash]];
        if (!groups[group]) groups[group] = [NSMutableArray array];
        [groups[group] addObject:@{@"key":key, @"source":source, @"target":relative,
                                   @"nested":nested, @"directive":directive}];
    }

    if (itrHash && names[@"itr nvse"]) {
        names[@"itr nvse"] = @"itr nvse (scripts only)";
        if (![selectedITR isEqualToSet:itrPaths]) {
            rejected[@"itr nvse"] = @"incomplete itr script files";
        } else {
            specialNotes[@"itr nvse"] = @"Selected itr scripts and MCM data are imported. Windows itr-nvse.dll skipped; FME implements supported message/menu behavior.";
            [specialDataOnly addObject:@"itr nvse"];
        }
    }
    for (NSString *key in manifests) {
        directories[key] = DeterministicModIdentifier(names[key] ?: key, manifests[key]);
    }
    NSMutableDictionary *archives = [NSMutableDictionary dictionary];
    for (NSDictionary *entry in entries)
        if ([entry[@"compatible"] boolValue] && !self.gameFiles[entry[@"hash"]]) archives[entry[@"hash"]] = entry;
    NSFileManager *fm = NSFileManager.defaultManager;
    progress.totalUnitCount = groups.count;
    for (NSString *group in groups) {
        @autoreleasepool {
            if (progress.cancelled) return NO;
            BOOL embedded = [group isEqual:@"embedded"];
            BOOL game = self.gameFiles[group] != nil;
            NSURL *scratch = !embedded && !game ? [self.root URLByAppendingPathComponent:NSUUID.UUID.UUIDString] : nil;
            NSURL *sourceRoot = game ? self.gameData : (scratch ?: [self.root URLByAppendingPathComponent:@"embedded"]);
            NSDictionary *entry = archives[group];
            NSURL *archive = entry ? [FNVWabbajack verifiedArchive:entry progress:progress] : nil;
            BOOL available = embedded || (game && sourceRoot) || (scratch && archive && Extract(archive, scratch, NO, NULL));
            NSMutableDictionary<NSString *, id> *nestedRoots = [NSMutableDictionary dictionary];
            NSMutableArray<NSURL *> *nestedScratches = [NSMutableArray array];
            for (NSDictionary *record in groups[group]) {
                if (progress.cancelled) return NO;
                NSString *key = record[@"key"];
                if (rejected[key]) continue;
                NSURL *curRoot = available ? sourceRoot : nil;
                NSArray<NSString *> *nested = record[@"nested"];
                if (nested.count && curRoot != nil) {
                    NSMutableString *cacheKey = [NSMutableString string];
                    for (NSString *nestPath in nested) {
                        if (cacheKey.length) [cacheKey appendString:@"\n"];
                        [cacheKey appendString:nestPath];
                        id cached = nestedRoots[cacheKey];
                        if (cached == NSNull.null) { curRoot = nil; break; }
                        if ([cached isKindOfClass:NSURL.class]) { curRoot = cached; continue; }
                        NSURL *inner = RegularFile(curRoot, nestPath);
                        if (!inner) {
                            nestedRoots[cacheKey] = NSNull.null;
                            curRoot = nil;
                            break;
                        }
                        NSURL *subScratch = [self.root URLByAppendingPathComponent:NSUUID.UUID.UUIDString];
                        [nestedScratches addObject:subScratch];
                        if (Extract(inner, subScratch, NO, NULL)) {
                            nestedRoots[cacheKey] = subScratch;
                            curRoot = subScratch;
                        } else {
                            nestedRoots[cacheKey] = NSNull.null;
                            curRoot = nil;
                            break;
                        }
                    }
                }
                NSURL *file = curRoot ? RegularFile(curRoot, record[@"source"]) : nil;
                NSDictionary *directive = record[@"directive"];
                BOOL patched = [directive[@"$type"] isEqual:@"PatchedFromArchive"];
                NSString *expected = directive[patched ? @"FromHash" : @"Hash"];
                if (!file || (game && ![group isEqual:expected]) ||
                    ![[FNVWabbajack hashForFile:file error:NULL] isEqual:expected]) {
                    rejected[key] = game ? @"original game file missing or wrong version" :
                        available ? @"missing or modified file" : @"archive missing or incompatible";
                    continue;
                }
                NSURL *folder = [self.root URLByAppendingPathComponent:directories[key]];
                NSURL *target = [folder URLByAppendingPathComponent:record[@"target"]];
                if (![fm createDirectoryAtURL:target.URLByDeletingLastPathComponent withIntermediateDirectories:YES
                                    attributes:nil error:error]) return NO;
                if (patched) {
                    NSURL *patch = RegularFile([self.root URLByAppendingPathComponent:@"embedded"], directive[@"PatchID"]);
                    if (!ApplyDelta(file, patch, target, directive[@"Size"], progress) ||
                        ![[FNVWabbajack hashForFile:target error:NULL] isEqual:directive[@"Hash"]]) {
                        rejected[key] = [@"unsupported or invalid patch for " stringByAppendingString:record[@"target"]];
                        continue;
                    }
                } else {
                    [fm removeItemAtURL:target error:NULL];
                    if (![fm copyItemAtURL:file toURL:target error:error]) return NO;
                }
                [populated addObject:key];
            }
            for (NSURL *nestedScratch in nestedScratches) RemoveScratch(nestedScratch);
            RemoveScratch(scratch);
            progress.completedUnitCount++;
        }
    }
    NSMutableArray *mods = [NSMutableArray array];
    NSMutableArray *skipped = [NSMutableArray array];
    for (NSString *key in order) {
        if (rejected[key] || ![populated containsObject:key]) {
            [skipped addObject:[NSString stringWithFormat:@"%@ — %@", names[key], rejected[key] ?: @"no data files"]];
        } else {
            NSMutableDictionary *record = [@{@"name":names[key], @"id":directories[key]} mutableCopy];
            BOOL dataOnly = mixed[key] != nil || [specialDataOnly containsObject:key];
            NSString *note = specialNotes[key] ?: nativeNotes[key];
            if (dataOnly) {
                record[@"dataOnly"] = @YES;
                if (note) record[@"nativeNote"] = note;
            }
            [mods addObject:record];
        }
    }
    if (progress.cancelled) return NO;
    NSMutableArray *inis = [NSMutableArray array];
    for (NSString *leaf in self.profileFiles[profile])
        if ([leaf.pathExtension isEqual:@"ini"]) [inis addObject:leaf];
    self.profileINIs = [inis sortedArrayUsingSelector:@selector(compare:)];
    self.selectedProfile = profile;
    self.mods = mods;
    self.skipped = skipped;
    self.plugins = ReadLines(self.profileFiles[profile][@"plugins.txt"]);
    NSMutableArray<NSString *> *missing = [NSMutableArray array];
    if (self.gameData.path.length) {
        NSMutableSet<NSString *> *available = [NSMutableSet set];
        for (NSString *leaf in [NSFileManager.defaultManager
                                contentsOfDirectoryAtPath:self.gameData.path
                                                  error:NULL]) [available addObject:leaf.lowercaseString];
        for (NSDictionary *modRecord in mods) {
            NSString *folder = [self.root.path stringByAppendingPathComponent:modRecord[@"id"]];
            for (NSString *leaf in [NSFileManager.defaultManager contentsOfDirectoryAtPath:folder error:NULL])
                [available addObject:leaf.lowercaseString];
        }
        BOOL starred = NO;
        for (NSString *line in self.plugins)
            if ([line hasPrefix:@"*"]) { starred = YES; break; }
        for (NSString *line in self.plugins) {
            if (starred && ![line hasPrefix:@"*"]) continue;
            NSString *plugin = starred ? [line substringFromIndex:1] : line;
            if (![@[@"esm", @"esp"] containsObject:plugin.pathExtension.lowercaseString]) continue;
            if (![available containsObject:plugin.lowercaseString]) [missing addObject:plugin];
        }
    }
    self.missingPlugins = missing;
    return YES;
}

- (BOOL)stageINIsAtURL:(NSURL *)dir error:(NSError **)error {
    NSFileManager *fm = NSFileManager.defaultManager;
    if (!self.profileINIs.count) return YES;
    if (![fm createDirectoryAtURL:dir withIntermediateDirectories:YES attributes:nil error:error]) return NO;
    for (NSString *leaf in self.profileINIs) {
        NSURL *source = self.profileFiles[self.selectedProfile][leaf];
        if (![fm copyItemAtURL:source toURL:[dir URLByAppendingPathComponent:leaf] error:error]) return NO;
    }
    return YES;
}
@end
