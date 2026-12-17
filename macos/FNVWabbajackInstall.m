#import "FNVWabbajackInstall.h"

static NSError *InstallError(NSString *text) {
    return [NSError errorWithDomain:@"FNVWabbajackInstall" code:1 userInfo:@{NSLocalizedDescriptionKey:text}];
}

static NSArray<NSString *> *PathParts(id path) {
    if (![path isKindOfClass:NSString.class]) return nil;
    NSArray *parts = [[path stringByReplacingOccurrencesOfString:@"\\" withString:@"/"]
                      componentsSeparatedByString:@"/"];
    for (NSString *part in parts) {
        if (!part.length || [part isEqual:@"."] || [part isEqual:@".."] || [part hasPrefix:@"~"] ||
            [part containsString:@":"] ||
            [part rangeOfCharacterFromSet:NSCharacterSet.controlCharacterSet].location != NSNotFound) return nil;
    }
    return parts;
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
    if (!PathParts(relative).count) return nil;
    NSURL *file = [folder URLByAppendingPathComponent:relative];
    if (![file.URLByResolvingSymlinksInPath.path hasPrefix:
          [folder.URLByResolvingSymlinksInPath.path stringByAppendingString:@"/"]]) return nil;
    NSDictionary *attrs = [NSFileManager.defaultManager attributesOfItemAtPath:file.path error:NULL];
    return [attrs.fileType isEqual:NSFileTypeRegular] ? file : nil;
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
@property (nonatomic, strong) NSDictionary *profileFiles;
@property (nonatomic, strong) NSArray *mods;
@property (nonatomic, strong) NSArray *plugins;
@property (nonatomic, strong) NSArray *skipped;
@end

@implementation FNVWabbajackInstall

- (void)dealloc {
    if (_root) [NSFileManager.defaultManager removeItemAtURL:_root error:NULL];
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
    NSURL *scratch = [NSURL fileURLWithPath:NSTemporaryDirectory() isDirectory:YES];
    plan.root = [scratch URLByAppendingPathComponent:NSUUID.UUID.UUIDString isDirectory:YES];
    NSURL *embedded = [plan.root URLByAppendingPathComponent:@"embedded"];
    if (!Extract(list.localPackage, embedded, YES, error)) return nil;
    NSMutableDictionary *profiles = [NSMutableDictionary dictionary];
    for (id directive in plan.directives) {
        if (![directive isKindOfClass:NSDictionary.class]) continue;
        NSArray<NSString *> *parts = PathParts(directive[@"To"]);
        if (parts.count != 3 || ![parts.firstObject.lowercaseString isEqual:@"profiles"]) continue;
        NSString *leaf = parts.lastObject.lowercaseString;
        if (![@[@"plugins.txt", @"modlist.txt"] containsObject:leaf]) continue;
        NSURL *file = RegularFile(embedded, directive[@"SourceDataID"]);
        if (!file) continue;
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
    NSArray *lines = ReadLines(self.profileFiles[profile][@"modlist.txt"]);
    NSMutableOrderedSet *order = [NSMutableOrderedSet orderedSet];
    NSMutableDictionary *names = [NSMutableDictionary dictionary];
    for (NSString *line in lines.reverseObjectEnumerator) {
        if (![line hasPrefix:@"+"] || line.length < 2) continue;
        NSString *name = [line substringFromIndex:1];
        [order addObject:name.lowercaseString];
        names[name.lowercaseString] = name;
    }
    NSMutableDictionary *groups = [NSMutableDictionary dictionary];
    NSMutableDictionary *directories = [NSMutableDictionary dictionary];
    NSMutableDictionary *rejected = [NSMutableDictionary dictionary];
    NSMutableSet *populated = [NSMutableSet set];
    for (id directive in self.directives) {
        if (![directive isKindOfClass:NSDictionary.class]) continue;
        NSArray<NSString *> *parts = PathParts(directive[@"To"]);
        if (parts.count < 3 || ![parts[0].lowercaseString isEqual:@"mods"]) continue;
        NSString *key = parts[1].lowercaseString;
        if (!names[key] || [parts[2].lowercaseString isEqual:@"meta.ini"]) continue;
        NSString *leaf = parts.lastObject.lowercaseString;
        if ([leaf hasSuffix:@".mohidden"]) continue;
        if ([@[@"dll",@"asi",@"exe",@"dylib",@"so",@"bundle",@"bat",@"cmd",@"sh"] containsObject:leaf.pathExtension] ||
            [parts[2].lowercaseString isEqual:@"root"] || [parts[2].lowercaseString isEqual:@"fme"]) {
            rejected[key] = @"native code or game-root files";
            continue;
        }
        NSString *type = directive[@"$type"];
        NSArray *path = directive[@"ArchiveHashPath"];
        NSString *source = nil;
        NSString *group = nil;
        if ([type isEqual:@"InlineFile"]) {
            source = directive[@"SourceDataID"];
            group = @"embedded";
        } else if ([type isEqual:@"FromArchive"] && [path isKindOfClass:NSArray.class] &&
                   path.count == 2 && [path[0] isKindOfClass:NSString.class]) {
            source = [PathParts(path[1]) componentsJoinedByString:@"/"];
            group = path[0];
        }
        if (!group.length || !PathParts(source).count) {
            rejected[key] = @"unsupported patch or nested archive";
            continue;
        }
        if (!directories[key]) directories[key] = [@"wj-" stringByAppendingString:NSUUID.UUID.UUIDString];
        NSString *relative = [[parts subarrayWithRange:NSMakeRange(2, parts.count - 2)] componentsJoinedByString:@"/"];
        if (!groups[group]) groups[group] = [NSMutableArray array];
        [groups[group] addObject:@{@"key":key, @"source":source, @"target":relative,
                                   @"hash":directive[@"Hash"] ?: @""}];
    }

    NSMutableDictionary *archives = [NSMutableDictionary dictionary];
    for (NSDictionary *entry in entries)
        if ([entry[@"compatible"] boolValue]) archives[entry[@"hash"]] = entry;
    NSFileManager *fm = NSFileManager.defaultManager;
    progress.totalUnitCount = groups.count;
    for (NSString *group in groups) {
        @autoreleasepool {
            if (progress.cancelled) return NO;
            BOOL embedded = [group isEqual:@"embedded"];
            NSURL *sourceRoot = [self.root URLByAppendingPathComponent:embedded ? @"embedded" : @"archive"];
            NSDictionary *entry = archives[group];
            NSURL *archive = entry ? [FNVWabbajack verifiedArchive:entry progress:progress] : nil;
            BOOL available = embedded || (archive && Extract(archive, sourceRoot, NO, NULL));
            for (NSDictionary *record in groups[group]) {
                if (progress.cancelled) return NO;
                NSString *key = record[@"key"];
                if (rejected[key]) continue;
                NSURL *file = available ? RegularFile(sourceRoot, record[@"source"]) : nil;
                if (!file || ![[FNVWabbajack hashForFile:file error:NULL] isEqual:record[@"hash"]]) {
                    rejected[key] = available ? @"missing or modified file" : @"archive missing or incompatible";
                    continue;
                }
                NSURL *folder = [self.root URLByAppendingPathComponent:directories[key]];
                NSURL *target = [folder URLByAppendingPathComponent:record[@"target"]];
                if (![fm createDirectoryAtURL:target.URLByDeletingLastPathComponent withIntermediateDirectories:YES
                                    attributes:nil error:error] ||
                    ![fm copyItemAtURL:file toURL:target error:error]) return NO;
                [populated addObject:key];
            }
            if (!embedded) [fm removeItemAtURL:sourceRoot error:NULL];
            progress.completedUnitCount++;
        }
    }
    NSMutableArray *mods = [NSMutableArray array];
    NSMutableArray *skipped = [NSMutableArray array];
    for (NSString *key in order) {
        if (rejected[key] || ![populated containsObject:key]) {
            [skipped addObject:[NSString stringWithFormat:@"%@ — %@", names[key], rejected[key] ?: @"no data files"]];
        } else {
            [mods addObject:@{@"name":names[key], @"id":directories[key]}];
        }
    }
    self.mods = mods;
    self.skipped = skipped;
    self.plugins = ReadLines(self.profileFiles[profile][@"plugins.txt"]);
    return YES;
}
@end
