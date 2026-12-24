// Headless driver for the production Wabbajack installation backend.
//
// Usage:
//   vnv-install-driver install <package> <source-profile> <game-data-dir> <game-root> \
//       <storage-root> <user-dir> <new-profile-name> <report.json>
//   vnv-install-driver verify <game-root> <storage-root> <user-dir> <profile-name> <report.json>
//
// The install mode calls the same production objects as the Mods window:
// FNVWabbajack inspectPackage / queueEntriesForReport, FNVWabbajackInstall openList /
// prepareProfile / stageINIsAtURL, FNVProfileCommitWabbajack and FNVProfileActivate.
// verify mode reloads the persisted profile from disk in a fresh process.

#import <Foundation/Foundation.h>
#import "FNVModlistIO.h"
#import "FNVWabbajack.h"
#import "FNVWabbajackInstall.h"
#import "FNVWabbajackProfile.h"

static BOOL WriteJSON(NSString *path, id object) {
    NSData *data = [NSJSONSerialization dataWithJSONObject:object
                                                   options:NSJSONWritingPrettyPrinted | NSJSONWritingSortedKeys
                                                     error:NULL];
    if (!data) return NO;
    return [data writeToFile:path atomically:YES];
}

static NSDictionary *PersistedProfile(NSString *storage, NSString *profile) {
    NSError *error = nil;
    NSDictionary *json = FNVProfileLoadModlist(storage, profile, &error);
    if (!json) return @{@"loaded": @NO, @"error": error.localizedDescription ?: @"unknown"};
    NSArray *mods = [json[@"mods"] isKindOfClass:NSArray.class] ? json[@"mods"] : @[];
    NSMutableArray *enabled = [NSMutableArray array];
    NSMutableArray *missingFolders = [NSMutableArray array];
    NSString *modsRoot = [storage stringByAppendingPathComponent:@"mods"];
    for (NSDictionary *mod in mods) {
        if (![mod isKindOfClass:NSDictionary.class]) continue;
        if ([mod[@"enabled"] boolValue]) [enabled addObject:mod[@"name"] ?: mod[@"id"] ?: @""];
        NSString *folder = [modsRoot stringByAppendingPathComponent:mod[@"id"] ?: @""];
        BOOL isDir = NO;
        if (![NSFileManager.defaultManager fileExistsAtPath:folder isDirectory:&isDir] || !isDir)
            [missingFolders addObject:mod[@"id"] ?: @""];
    }
    NSString *profileDir = [storage stringByAppendingPathComponent:@"profiles"];
    profileDir = [profileDir stringByAppendingPathComponent:profile];
    NSArray *iniLeaves = [[NSFileManager.defaultManager
                           contentsOfDirectoryAtPath:[profileDir stringByAppendingPathComponent:@"ini"]
                                             error:NULL] sortedArrayUsingSelector:@selector(compare:)];
    NSArray<NSString *> *plugins = FNVProfileReadPluginNames(FNVWabbajackProfilePluginsPath(storage, profile));
    NSString *active = [NSString stringWithContentsOfFile:
                        [storage stringByAppendingPathComponent:@"active_profile.txt"]
                                                 encoding:NSUTF8StringEncoding error:NULL];
    active = [active stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet] ?: @"";
    return @{
        @"loaded": @YES,
        @"modCount": @(mods.count),
        @"enabledCount": @(enabled.count),
        @"enabledMods": enabled,
        @"missingModFolders": missingFolders,
        @"modPriorityOrder": [mods valueForKey:@"name"] ?: @[],
        @"profileSpecificSaves": json[@"profileSpecificSaves"] ?: @NO,
        @"profileSpecificIni": json[@"profileSpecificIni"] ?: @NO,
        @"archiveInvalidation": json[@"archiveInvalidation"] ?: @NO,
        @"plugins": plugins,
        @"iniFiles": iniLeaves ?: @[],
        @"activeProfile": active,
        @"fileCount": @0,
    };
}

static NSUInteger CountFiles(NSString *root) {
    NSUInteger count = 0;
    NSDirectoryEnumerator *e = [NSFileManager.defaultManager enumeratorAtPath:root];
    for (NSString *path in e) {
        BOOL isDir = NO;
        NSString *full = [root stringByAppendingPathComponent:path];
        if ([NSFileManager.defaultManager fileExistsAtPath:full isDirectory:&isDir] && !isDir) count++;
    }
    return count;
}

static int RunInstall(NSArray<NSString *> *args) {
    if (args.count != 9) {
        fprintf(stderr, "usage: install <package> <source-profile> <game-data-dir> <game-root> "
                        "<storage-root> <user-dir> <new-profile> <report.json>\n");
        return 2;
    }
    NSString *packagePath = args[1], *sourceProfile = args[2], *gameDataPath = args[3];
    NSString *gameRootPath = args[4], *storageRoot = args[5], *userDirPath = args[6];
    NSString *newProfile = args[7], *reportPath = args[8];

    NSMutableDictionary *report = [NSMutableDictionary dictionary];
    report[@"package"] = packagePath;
    report[@"sourceProfile"] = sourceProfile;
    report[@"newProfile"] = newProfile;
    report[@"gameDataDir"] = gameDataPath;
    report[@"storageRoot"] = storageRoot;
    report[@"downloadsOverride"] = [NSString stringWithUTF8String:getenv("MACBETH_WABBAJACK_CACHE_DIR") ?: ""];
    report[@"method"] = @"production Objective-C backend (FNVWabbajack/FNVWabbajackInstall/FNVProfileCommitWabbajack)";

    NSDate *t0 = NSDate.date;
    NSError *error = nil;
    FNVWabbajackList *list = [FNVWabbajackList new];
    list.identifier = [@"local:" stringByAppendingString:packagePath];
    list.localPackage = [NSURL fileURLWithPath:packagePath];
    list.gameDir = @"FalloutNV";
    FNVExternalModlistReport *pkgReport = [FNVWabbajack inspectPackage:list progress:nil error:&error];
    report[@"inspectSeconds"] = @(-[t0 timeIntervalSinceNow]);
    if (!pkgReport) {
        report[@"error"] = error.localizedDescription ?: @"inspectPackage failed";
        WriteJSON(reportPath, report);
        return 1;
    }
    list.title = pkgReport.title;
    list.version = pkgReport.version;
    report[@"packageTitle"] = pkgReport.title ?: @"";
    report[@"packageVersion"] = pkgReport.version ?: @"";
    report[@"packageAuthor"] = pkgReport.author ?: @"";
    report[@"archiveTotal"] = @(pkgReport.totalCount);
    report[@"archiveCompatible"] = @(pkgReport.compatibleCount);
    report[@"archiveIncompatible"] = @(pkgReport.incompatibleCount);
    report[@"archiveLocalAvailable"] = @(pkgReport.localAvailableCount);
    report[@"archivePatchWarnings"] = @(pkgReport.patchWarningCount);

    NSArray<NSDictionary *> *entries =
        [FNVWabbajack queueEntriesForReport:pkgReport gameDir:@"FalloutNV" compatibleOnly:NO];
    report[@"queueEntries"] = @(entries.count);
    NSMutableArray *incompatible = [NSMutableArray array];
    NSMutableArray *nonGameEntries = [NSMutableArray array];
    for (NSDictionary *entry in entries) {
        if (![entry[@"compatible"] boolValue])
            [incompatible addObject:@{@"name": entry[@"name"] ?: @"", @"support": entry[@"support"] ?: @"",
                                      @"reason": entry[@"reason"] ?: @""}];
        if (![entry[@"source"] isEqualToString:@"game"]) [nonGameEntries addObject:entry];
    }
    report[@"incompatibleArchives"] = incompatible;

    // Verify every non-game archive exactly as the installer's archive resolver does.
    NSDate *tv0 = NSDate.date;
    NSUInteger located = 0, verified = 0;
    NSMutableArray *unverified = [NSMutableArray array];
    for (NSDictionary *entry in nonGameEntries) {
        NSURL *url = [FNVWabbajack verifiedArchive:entry progress:nil];
        if (url) { verified++; located++; }
        else {
            NSString *cacheDir = [NSString stringWithUTF8String:getenv("MACBETH_WABBAJACK_CACHE_DIR") ?: ""];
            NSString *candidate = cacheDir.length
                ? [cacheDir stringByAppendingPathComponent:entry[@"file"] ?: @""] : nil;
            if (candidate.length && [NSFileManager.defaultManager fileExistsAtPath:candidate]) located++;
            [unverified addObject:@{@"name": entry[@"name"] ?: @"", @"file": entry[@"file"] ?: @"",
                                    @"support": entry[@"support"] ?: @""}];
        }
    }
    report[@"archivesExpected"] = @(nonGameEntries.count);
    report[@"archivesLocated"] = @(located);
    report[@"archivesVerified"] = @(verified);
    report[@"archivesUnverified"] = unverified;
    report[@"verifySeconds"] = @(-[tv0 timeIntervalSinceNow]);

    NSDictionary *manifest = [FNVWabbajack manifestAtURL:[NSURL fileURLWithPath:packagePath] error:NULL];
    report[@"manifestDirectives"] = @([manifest[@"Directives"] count]);
    report[@"manifestArchives"] = @([manifest[@"Archives"] count]);
    report[@"manifestProfiles"] = @[];

    NSDate *t1 = NSDate.date;
    FNVWabbajackInstall *plan = [FNVWabbajackInstall openList:list error:&error];
    report[@"openSeconds"] = @(-[t1 timeIntervalSinceNow]);
    if (!plan) {
        report[@"error"] = error.localizedDescription ?: @"openList failed";
        WriteJSON(reportPath, report);
        return 1;
    }
    plan.gameData = [NSURL fileURLWithPath:gameDataPath isDirectory:YES];
    report[@"profiles"] = plan.profiles ?: @[];
    if (![plan.profiles containsObject:sourceProfile]) {
        report[@"error"] = [NSString stringWithFormat:@"source profile %@ not found", sourceProfile];
        WriteJSON(reportPath, report);
        return 1;
    }

    NSDate *t2 = NSDate.date;
    NSProgress *progress = [NSProgress progressWithTotalUnitCount:1];
    BOOL prepared = [plan prepareProfile:sourceProfile entries:entries progress:progress error:&error];
    report[@"prepareSeconds"] = @(-[t2 timeIntervalSinceNow]);
    if (!prepared) {
        report[@"error"] = error.localizedDescription ?: @"prepareProfile failed";
        WriteJSON(reportPath, report);
        return 1;
    }

    NSMutableArray *stageRecords = [NSMutableArray array];
    NSUInteger stagedFiles = 0;
    unsigned long long stagedBytes = 0;
    for (NSDictionary *mod in plan.mods) {
        NSString *folder = [plan.root.path stringByAppendingPathComponent:mod[@"id"]];
        NSUInteger n = CountFiles(folder);
        stagedFiles += n;
        NSDirectoryEnumerator *en = [NSFileManager.defaultManager enumeratorAtPath:folder];
        for (NSString *rel in en) {
            NSDictionary *attrs = [NSFileManager.defaultManager
                attributesOfItemAtPath:[folder stringByAppendingPathComponent:rel] error:NULL];
            if ([attrs[NSFileType] isEqual:NSFileTypeRegular]) stagedBytes += attrs.fileSize;
        }
        NSMutableDictionary *record = [@{@"name": mod[@"name"] ?: @"", @"id": mod[@"id"] ?: @"",
                                         @"files": @(n)} mutableCopy];
        if ([mod[@"dataOnly"] boolValue]) record[@"dataOnly"] = @YES;
        if (mod[@"nativeNote"]) record[@"nativeNote"] = mod[@"nativeNote"];
        [stageRecords addObject:record];
    }
    report[@"stagedMods"] = @(plan.mods.count);
    report[@"stagedFiles"] = @(stagedFiles);
    report[@"stagedBytes"] = @(stagedBytes);
    report[@"mods"] = stageRecords;
    report[@"skipped"] = plan.skipped ?: @[];
    report[@"skippedCount"] = @(plan.skipped.count);
    report[@"disabled"] = plan.disabled ?: @[];
    report[@"disabledCount"] = @(plan.disabled.count);
    report[@"missingPlugins"] = plan.missingPlugins ?: @[];
    report[@"profileINIs"] = plan.profileINIs ?: @[];
    report[@"profilePlugins"] = plan.plugins ?: @[];
    report[@"profilePluginsCount"] = @(plan.plugins.count);

    NSDate *t3 = NSDate.date;
    error = nil;
    BOOL committed = FNVProfileCommitWabbajack(plan, newProfile, @"FalloutNV",
        [NSURL fileURLWithPath:gameRootPath isDirectory:YES], storageRoot, &error);
    report[@"commitSeconds"] = @(-[t3 timeIntervalSinceNow]);
    report[@"committed"] = @(committed);
    if (!committed) {
        report[@"commitError"] = error.localizedDescription ?: @"commit failed";
        WriteJSON(reportPath, report);
        return 1;
    }
    error = nil;
    BOOL activated = FNVProfileActivate(storageRoot, newProfile, @"FalloutNV",
        [NSURL fileURLWithPath:userDirPath isDirectory:YES], &error);
    report[@"activated"] = @(activated);
    if (!activated) report[@"activateError"] = error.localizedDescription ?: @"activate failed";

    NSDictionary *persisted = PersistedProfile(storageRoot, newProfile);
    NSMutableDictionary *withFiles = [persisted mutableCopy];
    NSUInteger installedFiles = 0;
    for (NSDictionary *mod in plan.mods)
        installedFiles += CountFiles([storageRoot stringByAppendingPathComponent:
                                      [@"mods/" stringByAppendingString:mod[@"id"] ?: @""]]);
    withFiles[@"fileCount"] = @(installedFiles);
    report[@"persisted"] = withFiles;
    report[@"completed"] = @YES;
    BOOL wrote = WriteJSON(reportPath, report);
    return wrote ? 0 : 1;
}

static int RunVerify(NSArray<NSString *> *args) {
    if (args.count != 6) {
        fprintf(stderr, "usage: verify <game-root> <storage-root> <user-dir> <profile> <report.json>\n");
        return 2;
    }
    NSString *gameRoot = args[1], *storage = args[2], *user = args[3];
    NSString *profile = args[4], *reportPath = args[5];
    NSMutableDictionary *report = [NSMutableDictionary dictionary];
    report[@"mode"] = @"verify";
    report[@"profile"] = profile;
    report[@"storageRoot"] = storage;
    report[@"gameRoot"] = gameRoot;
    report[@"userDir"] = user;
    NSDictionary *persisted = PersistedProfile(storage, profile);
    NSMutableDictionary *withFiles = [persisted mutableCopy];
    NSArray *mods = [FNVProfileLoadModlist(storage, profile, NULL) objectForKey:@"mods"];
    NSUInteger installedFiles = 0;
    if ([mods isKindOfClass:NSArray.class]) {
        for (NSDictionary *mod in mods) {
            if (![mod isKindOfClass:NSDictionary.class]) continue;
            installedFiles += CountFiles([storage stringByAppendingPathComponent:
                                          [@"mods/" stringByAppendingString:mod[@"id"] ?: @""]]);
        }
    }
    withFiles[@"fileCount"] = @(installedFiles);
    report[@"persisted"] = withFiles;
    NSString *livePlugins = [user stringByAppendingPathComponent:@"LocalAppData/FalloutNV/plugins.txt"];
    report[@"livePlugins"] = FNVProfileReadPluginNames(livePlugins) ?: @[];
    report[@"completed"] = @(persisted[@"loaded"] != nil && [persisted[@"loaded"] boolValue]);
    return WriteJSON(reportPath, report) ? 0 : 1;
}

int main(int argc, const char *argv[]) {
    @autoreleasepool {
        if (argc < 2) {
            fprintf(stderr, "usage: vnv-install-driver install|verify ...\n");
            return 2;
        }
        NSMutableArray<NSString *> *args = [NSMutableArray array];
        for (int i = 1; i < argc; i++) [args addObject:@(argv[i])];
        if ([args[0] isEqual:@"install"]) return RunInstall(args);
        if ([args[0] isEqual:@"verify"]) return RunVerify(args);
        fprintf(stderr, "unknown mode: %s\n", args[0].UTF8String);
        return 2;
    }
}
