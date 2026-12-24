#import "FNVWabbajackProfile.h"

NSErrorDomain const FNVWabbajackProfileErrorDomain = @"FNVWabbajackProfile";

static NSError *ProfileError(NSString *message) {
    return [NSError errorWithDomain:FNVWabbajackProfileErrorDomain code:1
                           userInfo:@{NSLocalizedDescriptionKey: message ?: @"Profile error"}];
}

static NSString *Trimmed(NSString *raw) {
    return [(raw ?: @"") stringByTrimmingCharactersInSet:
            NSCharacterSet.whitespaceAndNewlineCharacterSet];
}

NSString *FNVProfileSanitizeName(NSString *raw) {
    NSString *trimmed = Trimmed(raw);
    if (trimmed.length == 0) return nil;
    NSMutableString *out = [NSMutableString stringWithCapacity:trimmed.length];
    for (NSUInteger i = 0; i < trimmed.length; i++) {
        unichar c = [trimmed characterAtIndex:i];
        if (c == '/' || c == ':' || c == '\\' || c == 0) continue;
        [out appendFormat:@"%C", c];
    }
    NSString *name = Trimmed(out);
    if (name.length == 0) return nil;
    if ([name isEqualToString:@"."] || [name isEqualToString:@".."]) return nil;
    return name;
}

// Commit/activation must never reinterpret a path-like profile name. The UI sanitizes the field
// before calling in; direct callers get a clear error instead of silently writing a different name.
static NSString *StrictProfileName(NSString *raw) {
    NSString *trimmed = Trimmed(raw);
    if (trimmed.length == 0) return nil;
    if ([trimmed isEqualToString:@"."] || [trimmed isEqualToString:@".."]) return nil;
    if ([trimmed rangeOfCharacterFromSet:
            [NSCharacterSet characterSetWithCharactersInString:@"/:\\"]].location != NSNotFound) return nil;
    return trimmed;
}

NSString *FNVProfileDirectory(NSString *storageRoot, NSString *profileName) {
    NSString *name = FNVProfileSanitizeName(profileName) ?: @"Default";
    return [[storageRoot stringByAppendingPathComponent:@"profiles"]
            stringByAppendingPathComponent:name];
}

NSString *FNVWabbajackProfileModlistPath(NSString *storageRoot, NSString *profileName) {
    return [FNVProfileDirectory(storageRoot, profileName)
            stringByAppendingPathComponent:@"modlist.json"];
}

NSString *FNVWabbajackProfilePluginsPath(NSString *storageRoot, NSString *profileName) {
    return [FNVProfileDirectory(storageRoot, profileName)
            stringByAppendingPathComponent:@"plugins.txt"];
}

static BOOL IsSkyrim(NSString *gameDir) {
    return gameDir.length > 0 && [gameDir caseInsensitiveCompare:@"Skyrim"] == NSOrderedSame;
}

static BOOL IsOblivion(NSString *gameDir) {
    return gameDir.length > 0 && [gameDir caseInsensitiveCompare:@"Oblivion"] == NSOrderedSame;
}

static BOOL IsFallout3(NSString *gameDir) {
    return gameDir.length > 0 && [gameDir caseInsensitiveCompare:@"Fallout3"] == NSOrderedSame;
}

NSString *FNVMasterPluginNameForGameDir(NSString *gameDir) {
    if (IsOblivion(gameDir)) return @"Oblivion.esm";
    if (IsSkyrim(gameDir)) return @"Skyrim.esm";
    if (IsFallout3(gameDir)) return @"Fallout3.esm";
    return @"FalloutNV.esm";
}

BOOL FNVProfileDefaultArchiveInvalidation(NSString *gameDir) {
    return !IsSkyrim(gameDir);
}

static NSArray<NSString *> *ProfilePluginFilePaths(NSString *gameDir, NSURL *userDir) {
    NSString *base = userDir.path ?: @"";
    if (IsOblivion(gameDir)) {
        return @[
            [base stringByAppendingPathComponent:@"LocalAppData/Oblivion/Plugins.txt"],
            [base stringByAppendingPathComponent:@"My Games/Oblivion/Plugins.txt"],
            [base stringByAppendingPathComponent:@"Oblivion/Plugins.txt"],
        ];
    }
    NSString *dir = [base stringByAppendingPathComponent:
                     [NSString stringWithFormat:@"LocalAppData/%@", gameDir ?: @"FalloutNV"]];
    return @[[dir stringByAppendingPathComponent:@"plugins.txt"]];
}

static BOOL ArrayContainsCaseInsensitive(NSArray<NSString *> *array, NSString *value) {
    for (NSString *item in array) {
        if ([item caseInsensitiveCompare:value] == NSOrderedSame) return YES;
    }
    return NO;
}

NSArray<NSString *> *FNVProfileReadPluginNames(NSString *path) {
    NSString *text = path.length ? [NSString stringWithContentsOfFile:path
                                                            encoding:NSISOLatin1StringEncoding
                                                               error:NULL] : nil;
    if (text.length == 0) return @[];
    NSMutableArray<NSString *> *out = [NSMutableArray array];
    for (NSString *raw in [text componentsSeparatedByCharactersInSet:NSCharacterSet.newlineCharacterSet]) {
        NSString *line = Trimmed(raw);
        if (line.length == 0 || [line hasPrefix:@"#"]) continue;
        if ([line hasPrefix:@"*"]) line = [line substringFromIndex:1];
        line = line.lastPathComponent;
        if (line.length == 0) continue;
        if (ArrayContainsCaseInsensitive(out, line)) continue;
        [out addObject:line];
    }
    return out;
}

BOOL FNVProfileWritePluginNames(NSString *path, NSArray<NSString *> *names) {
    if (path.length == 0) return NO;
    NSArray<NSString *> *list = names ?: @[];
    NSString *body = [[list componentsJoinedByString:@"\r\n"] stringByAppendingString:@"\r\n"];
    if (![NSFileManager.defaultManager
            createDirectoryAtPath:path.stringByDeletingLastPathComponent
      withIntermediateDirectories:YES attributes:nil error:NULL]) return NO;
    NSData *data = [body dataUsingEncoding:NSISOLatin1StringEncoding];
    if ([data writeToFile:path atomically:YES]) return YES;
    return [body writeToFile:path atomically:YES encoding:NSUTF8StringEncoding error:NULL];
}

BOOL FNVProfileWriteLivePluginNames(NSString *gameDir, NSURL *userDir, NSArray<NSString *> *names) {
    if (!userDir.path.length) return NO;
    BOOL ok = YES;
    for (NSString *path in ProfilePluginFilePaths(gameDir, userDir))
        if (!FNVProfileWritePluginNames(path, names)) ok = NO;
    return ok;
}

BOOL FNVProfileExists(NSString *storageRoot, NSString *profileName) {
    NSString *name = FNVProfileSanitizeName(profileName);
    if (!storageRoot.length || !name.length) return NO;
    NSString *profilesDir = [storageRoot stringByAppendingPathComponent:@"profiles"];
    for (NSString *leaf in [NSFileManager.defaultManager contentsOfDirectoryAtPath:profilesDir error:NULL]) {
        if ([leaf caseInsensitiveCompare:name] != NSOrderedSame) continue;
        BOOL isDir = NO;
        NSString *full = [profilesDir stringByAppendingPathComponent:leaf];
        if ([NSFileManager.defaultManager fileExistsAtPath:full isDirectory:&isDir] && isDir) return YES;
    }
    return NO;
}

BOOL FNVProfileCommitWabbajack(FNVWabbajackInstall *plan, NSString *profileName,
                               NSString *gameDir, NSURL *gameRoot, NSString *storageRoot,
                               NSError **error) {
    if (![plan isKindOfClass:FNVWabbajackInstall.class] || !plan.root) {
        if (error) *error = ProfileError(@"No prepared installation to commit.");
        return NO;
    }
    NSString *name = StrictProfileName(profileName);
    if (!name.length) {
        if (error) *error = ProfileError(@"Invalid profile name.");
        return NO;
    }
    if (!storageRoot.length) {
        if (error) *error = ProfileError(@"Missing mod manager storage directory.");
        return NO;
    }
    NSFileManager *fm = NSFileManager.defaultManager;
    if (FNVProfileExists(storageRoot, name)) {
        if (error) *error = ProfileError([NSString stringWithFormat:@"Profile “%@” already exists.", name]);
        return NO;
    }
    if (!plan.mods.count) {
        if (error) *error = ProfileError(@"No compatible mods were staged for this profile.");
        return NO;
    }
    if (!gameRoot.path.length) {
        if (error) *error = ProfileError(@"Missing game Data directory.");
        return NO;
    }

    NSString *modsDir = [storageRoot stringByAppendingPathComponent:@"mods"];
    if (![fm createDirectoryAtPath:modsDir withIntermediateDirectories:YES attributes:nil error:error])
        return NO;

    // Build and validate every record before touching the shared mods directory.
    NSString *stamp = [[NSISO8601DateFormatter new] stringFromDate:NSDate.date];
    NSMutableArray<NSDictionary *> *mods = [NSMutableArray array];
    NSMutableSet<NSString *> *available = [NSMutableSet set];
    NSString *vanillaData = [gameRoot.path stringByAppendingPathComponent:@"Data"];
    for (NSString *leaf in [fm contentsOfDirectoryAtPath:vanillaData error:NULL])
        [available addObject:leaf.lowercaseString];
    NSMutableSet<NSString *> *seenIDs = [NSMutableSet set];
    for (NSDictionary *record in plan.mods) {
        NSString *identifier = record[@"id"];
        NSString *displayName = record[@"name"];
        if (![identifier isKindOfClass:NSString.class] || !identifier.length ||
            ![displayName isKindOfClass:NSString.class] || !displayName.length) {
            if (error) *error = ProfileError(@"The prepared plan contains an invalid mod record.");
            return NO;
        }
        if ([identifier isEqualToString:@"."] || [identifier isEqualToString:@".."] ||
            [identifier rangeOfCharacterFromSet:
                [NSCharacterSet characterSetWithCharactersInString:@"/:\\"]].location != NSNotFound) {
            if (error) *error = ProfileError(@"The prepared plan contains an invalid mod identifier.");
            return NO;
        }
        NSString *idKey = identifier.lowercaseString;
        if ([seenIDs containsObject:idKey]) {
            if (error) *error = ProfileError([NSString stringWithFormat:
                @"Duplicate prepared mod identifier: %@", identifier]);
            return NO;
        }
        [seenIDs addObject:idKey];
        NSString *folder = [plan.root.path stringByAppendingPathComponent:identifier];
        BOOL isDir = NO;
        if (![fm fileExistsAtPath:folder isDirectory:&isDir] || !isDir) {
            if (error) *error = ProfileError([NSString stringWithFormat:
                @"Prepared mod folder is missing: %@", displayName]);
            return NO;
        }
        NSArray<NSString *> *leaves = [fm contentsOfDirectoryAtPath:folder error:error];
        if (!leaves) return NO;
        for (NSString *leaf in leaves) [available addObject:leaf.lowercaseString];
        [mods addObject:@{
            @"id": identifier,
            @"name": displayName,
            @"enabled": @YES,
            @"archive": @"",
            @"installedAt": stamp,
            @"hasX86Dll": @NO,
            @"archivePath": @"",
            @"nexusModId": @0,
            @"nexusFileId": @0,
            @"version": @"",
            @"author": @"",
        }];
    }

    NSString *master = FNVMasterPluginNameForGameDir(gameDir);
    NSMutableArray<NSString *> *plugins = [NSMutableArray arrayWithObject:master];
    BOOL starred = NO;
    for (NSString *line in plan.plugins)
        if ([line hasPrefix:@"*"]) { starred = YES; break; }
    for (NSString *line in plan.plugins) {
        if (starred && ![line hasPrefix:@"*"]) continue;
        NSString *plugin = starred ? [line substringFromIndex:1] : line;
        if (![@[@"esm", @"esp"] containsObject:plugin.pathExtension.lowercaseString]) continue;
        if ([available containsObject:plugin.lowercaseString] &&
            !ArrayContainsCaseInsensitive(plugins, plugin)) [plugins addObject:plugin];
    }

    NSString *staged = [plan.root.path stringByAppendingPathComponent:
        [NSString stringWithFormat:@"profile-%@", NSUUID.UUID.UUIDString]];
    if (![fm createDirectoryAtPath:staged withIntermediateDirectories:NO attributes:nil error:error])
        return NO;
    NSDictionary *json = @{
        @"version": @1,
        @"archiveInvalidation": @(FNVProfileDefaultArchiveInvalidation(gameDir)),
        @"mods": mods,
        @"profileSpecificSaves": @YES,
        @"profileSpecificIni": @YES,
        @"manualPlugins": @[],
        @"reshadePreset": @"",
    };
    NSData *data = [NSJSONSerialization dataWithJSONObject:json
                                                   options:NSJSONWritingPrettyPrinted | NSJSONWritingSortedKeys
                                                     error:error];
    if (!data || ![data writeToFile:[staged stringByAppendingPathComponent:@"modlist.json"]
                           options:NSDataWritingAtomic error:error]) {
        [fm removeItemAtPath:staged error:NULL];
        return NO;
    }
    NSURL *iniURL = [NSURL fileURLWithPath:[staged stringByAppendingPathComponent:@"ini"] isDirectory:YES];
    if (![plan stageINIsAtURL:iniURL error:error] ||
        !FNVProfileWritePluginNames([staged stringByAppendingPathComponent:@"plugins.txt"], plugins)) {
        if (error && !*error) *error = ProfileError(@"Could not write the prepared profile files.");
        [fm removeItemAtPath:staged error:NULL];
        return NO;
    }

    // Reuse identical deterministic folders already in the shared mods/ tree. Publish the profile
    // directory last and undo only the directories created by this commit if publishing fails.
    NSMutableArray<NSString *> *moved = [NSMutableArray array];
    BOOL ok = YES;
    for (NSDictionary *record in plan.mods) {
        NSString *identifier = record[@"id"];
        NSString *destination = [modsDir stringByAppendingPathComponent:identifier];
        BOOL isDir = NO;
        if ([fm fileExistsAtPath:destination isDirectory:&isDir]) {
            if (!isDir) {
                if (error) *error = ProfileError([NSString stringWithFormat:
                    @"A file blocks the mod folder %@.", identifier]);
                ok = NO;
                break;
            }
            continue;
        }
        NSString *source = [plan.root.path stringByAppendingPathComponent:identifier];
        if (![fm moveItemAtPath:source toPath:destination error:error]) { ok = NO; break; }
        [moved addObject:destination];
    }
    NSString *profilesDir = [storageRoot stringByAppendingPathComponent:@"profiles"];
    if (ok) {
        ok = [fm createDirectoryAtPath:profilesDir withIntermediateDirectories:YES attributes:nil error:error];
    }
    NSString *destinationProfile = [profilesDir stringByAppendingPathComponent:name];
    if (ok && [fm fileExistsAtPath:destinationProfile]) {
        if (error) *error = ProfileError([NSString stringWithFormat:@"Profile “%@” already exists.", name]);
        ok = NO;
    }
    if (ok && ![fm moveItemAtPath:staged toPath:destinationProfile error:error]) ok = NO;
    if (!ok) {
        for (NSString *path in moved) [fm removeItemAtPath:path error:NULL];
        [fm removeItemAtPath:staged error:NULL];
        return NO;
    }
    return YES;
}

BOOL FNVProfileActivate(NSString *storageRoot, NSString *profileName, NSString *gameDir,
                        NSURL *userDir, NSError **error) {
    NSString *name = StrictProfileName(profileName);
    if (!name.length) {
        if (error) *error = ProfileError(@"Invalid profile name.");
        return NO;
    }
    NSString *profileDir = FNVProfileDirectory(storageRoot, name);
    BOOL isDir = NO;
    if (![NSFileManager.defaultManager fileExistsAtPath:profileDir isDirectory:&isDir] || !isDir) {
        if (error) *error = ProfileError([NSString stringWithFormat:@"Profile “%@” does not exist.", name]);
        return NO;
    }
    NSString *active = [storageRoot stringByAppendingPathComponent:@"active_profile.txt"];
    if (![NSFileManager.defaultManager createDirectoryAtPath:storageRoot
                                withIntermediateDirectories:YES attributes:nil error:error])
        return NO;
    if (![[name stringByAppendingString:@"\n"] writeToFile:active atomically:YES
                                               encoding:NSUTF8StringEncoding error:error]) return NO;
    NSArray<NSString *> *plugins = FNVProfileReadPluginNames(FNVWabbajackProfilePluginsPath(storageRoot, name));
    if (!plugins.count) plugins = @[FNVMasterPluginNameForGameDir(gameDir)];
    if (!FNVProfileWriteLivePluginNames(gameDir, userDir, plugins)) {
        if (error) *error = ProfileError(@"Could not synchronize plugins.txt for the active profile.");
        return NO;
    }
    return YES;
}

NSDictionary *FNVProfileLoadModlist(NSString *storageRoot, NSString *profileName, NSError **error) {
    NSString *name = StrictProfileName(profileName);
    if (!name.length) {
        if (error) *error = ProfileError(@"Invalid profile name.");
        return nil;
    }
    NSString *path = FNVWabbajackProfileModlistPath(storageRoot, name);
    NSData *data = [NSData dataWithContentsOfFile:path options:0 error:NULL];
    if (!data.length) {
        if (error) *error = ProfileError([NSString stringWithFormat:
            @"Could not read the profile modlist: %@", name]);
        return nil;
    }
    id json = [NSJSONSerialization JSONObjectWithData:data options:0 error:error];
    if (![json isKindOfClass:NSDictionary.class]) {
        if (error && !*error) *error = ProfileError(@"The profile modlist is not a JSON object.");
        return nil;
    }
    return json;
}
