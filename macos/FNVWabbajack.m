#import "FNVWabbajack.h"
#import "FNVNexusClient.h"
#include <libkern/OSByteOrder.h>
#include <stdlib.h>
#include <zlib.h>
#import <ImageIO/ImageIO.h>

@implementation FNVWabbajackList
@end

static NSString *const FNVWJRoot = @"https://raw.githubusercontent.com/wabbajack-tools/mod-lists/master/";

static NSError *WJError(NSString *message) {
    return [NSError errorWithDomain:@"FNVWabbajack" code:1
                           userInfo:@{NSLocalizedDescriptionKey: message}];
}

static NSDictionary *WJDict(id value) {
    return [value isKindOfClass:NSDictionary.class] ? value : @{};
}

static NSArray *WJArray(id value) {
    return [value isKindOfClass:NSArray.class] ? value : @[];
}

static NSString *WJString(id value) {
    return [value isKindOfClass:NSString.class] ? value : @"";
}

static long long WJNumber(id value) {
    return [value respondsToSelector:@selector(longLongValue)] ? [value longLongValue] : 0;
}

static NSURL *WJWebURL(NSString *value) {
    NSURL *url = value.length ? [NSURL URLWithString:value] : nil;
    if (![url.scheme.lowercaseString isEqualToString:@"https"] || !url.host.length ||
        url.user || url.password) return nil;
    return url;
}

static BOOL WJSafeSegment(NSString *value) {
    NSCharacterSet *allowed = [NSCharacterSet characterSetWithCharactersInString:
        @"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_."];
    return value.length && ![value isEqualToString:@"."] && ![value isEqualToString:@".."] &&
        [value rangeOfCharacterFromSet:allowed.invertedSet].location == NSNotFound;
}

static BOOL WJSafeFilename(NSString *value) {
    return value.length && ![value hasPrefix:@"."] && [value isEqualToString:value.lastPathComponent] &&
        [value rangeOfString:@"\\"].location == NSNotFound &&
        [value rangeOfCharacterFromSet:NSCharacterSet.controlCharacterSet].location == NSNotFound;
}

static BOOL WJValidHash(NSString *value) {
    return [[[NSData alloc] initWithBase64EncodedString:value ?: @"" options:0] length] == 8;
}

// xxHash64 with seed zero. Wabbajack stores the little-endian digest as Base64.
static const uint64_t WJP1 = 11400714785074694791ULL, WJP2 = 14029467366897019727ULL;
static const uint64_t WJP3 = 1609587929392839161ULL, WJP4 = 9650029242287828579ULL;
static const uint64_t WJP5 = 2870177450012600261ULL;

static uint64_t WJRotate(uint64_t n, unsigned shift) {
    return (n << shift) | (n >> (64 - shift));
}

static uint64_t WJHashRound(uint64_t accumulator, uint64_t input) {
    return WJRotate(accumulator + input * WJP2, 31) * WJP1;
}

static NSString *WJHashFile(NSURL *file, NSProgress *progress, NSError **error) {
    NSFileHandle *handle = [NSFileHandle fileHandleForReadingFromURL:file error:error];
    if (!handle) return nil;
    uint64_t lanes[4] = {WJP1 + WJP2, WJP2, 0, 0 - WJP1};
    uint64_t length = 0;
    NSMutableData *buffer = [NSMutableData data];
    while (!progress.cancelled) {
        @autoreleasepool {
            NSError *readError = nil;
            NSData *chunk = [handle readDataUpToLength:65536 error:&readError];
            if (readError) {
                if (error) *error = readError;
                [handle closeFile];
                return nil;
            }
            if (!chunk.length) break;
            length += chunk.length;
            [buffer appendData:chunk];
            NSUInteger offset = 0;
            for (; offset + 32 <= buffer.length; offset += 32) {
                for (NSUInteger lane = 0; lane < 4; lane++)
                    lanes[lane] = WJHashRound(lanes[lane], OSReadLittleInt64(buffer.bytes, offset + lane * 8));
            }
            [buffer replaceBytesInRange:NSMakeRange(0, offset) withBytes:NULL length:0];
        }
    }
    [handle closeFile];
    if (progress.cancelled) return nil;
    uint64_t hash = WJP5;
    if (length >= 32) {
        hash = WJRotate(lanes[0], 1) + WJRotate(lanes[1], 7) +
               WJRotate(lanes[2], 12) + WJRotate(lanes[3], 18);
        for (NSUInteger lane = 0; lane < 4; lane++) {
            hash ^= WJHashRound(0, lanes[lane]);
            hash = hash * WJP1 + WJP4;
        }
    }
    hash += length;
    NSUInteger offset = 0;
    for (; offset + 8 <= buffer.length; offset += 8) {
        hash ^= WJHashRound(0, OSReadLittleInt64(buffer.bytes, offset));
        hash = WJRotate(hash, 27) * WJP1 + WJP4;
    }
    if (offset + 4 <= buffer.length) {
        hash ^= (uint64_t)OSReadLittleInt32(buffer.bytes, offset) * WJP1;
        hash = WJRotate(hash, 23) * WJP2 + WJP3;
        offset += 4;
    }
    for (; offset < buffer.length; offset++) {
        hash ^= ((const uint8_t *)buffer.bytes)[offset] * WJP5;
        hash = WJRotate(hash, 11) * WJP1;
    }
    hash ^= hash >> 33;
    hash *= WJP2;
    hash ^= hash >> 29;
    hash *= WJP3;
    hash ^= hash >> 32;
    uint64_t little = OSSwapHostToLittleInt64(hash);
    return [[NSData dataWithBytes:&little length:8] base64EncodedStringWithOptions:0];
}

static NSURLSession *WJSession(void) {
    static NSURLSession *session;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        NSURLSessionConfiguration *config = NSURLSessionConfiguration.ephemeralSessionConfiguration;
        config.timeoutIntervalForRequest = 30;
        config.timeoutIntervalForResource = 60 * 60 * 12;
        config.HTTPMaximumConnectionsPerHost = 8;
        config.HTTPShouldSetCookies = NO;
        session = [NSURLSession sessionWithConfiguration:config];
    });
    return session;
}

static BOOL WJCheckResponse(NSURLResponse *response, NSError **error) {
    NSInteger status = [response isKindOfClass:NSHTTPURLResponse.class]
        ? [(NSHTTPURLResponse *)response statusCode] : 0;
    if (status == 200 && WJWebURL(response.URL.absoluteString)) return YES;
    if (error) *error = WJError([NSString stringWithFormat:@"Download failed (HTTP %ld).", (long)status]);
    return NO;
}

// NSURLSession owns the temporary file until the completion handler returns.
static NSData *WJFetch(NSURL *url, NSURL *destination, NSUInteger limit, NSProgress *progress,
                       NSError **error) {
    if (!url || progress.cancelled) {
        if (error) *error = WJError(@"Download unavailable or paused.");
        return nil;
    }
    dispatch_semaphore_t finished = dispatch_semaphore_create(0);
    __block NSData *result;
    __block NSError *failure;
    NSURLSessionDownloadTask *task = [WJSession() downloadTaskWithURL:url
        completionHandler:^(NSURL *file, NSURLResponse *response, NSError *networkError) {
            failure = networkError;
            if (!failure && WJCheckResponse(response, &failure)) {
                if (destination) {
                    if ([NSFileManager.defaultManager moveItemAtURL:file toURL:destination error:&failure])
                        result = [NSData data];
                } else {
                    NSNumber *size;
                    if ([file getResourceValue:&size forKey:NSURLFileSizeKey error:&failure]) {
                        if (size.unsignedLongLongValue > limit)
                            failure = WJError(@"The server returned an unexpectedly large file.");
                        else result = [NSData dataWithContentsOfURL:file options:0 error:&failure];
                    }
                }
            }
            dispatch_semaphore_signal(finished);
        }];
    [task resume];
    while (dispatch_semaphore_wait(finished, dispatch_time(DISPATCH_TIME_NOW, 150 * NSEC_PER_MSEC))) {
        if (progress.cancelled) [task cancel];
        if (destination && progress) progress.completedUnitCount = task.countOfBytesReceived;
    }
    if (error) *error = failure;
    return result;
}

static id WJJSON(NSURL *url, NSError **error) {
    NSData *data = WJFetch(url, nil, 32 * 1024 * 1024, nil, error);
    return data ? [NSJSONSerialization JSONObjectWithData:data options:0 error:error] : nil;
}

static NSURL *WJCDNURL(NSURL *url) {
    NSDictionary *remap = @{@"wabbajack.b-cdn.net": @"authored-files.wabbajack.org",
                            @"wabbajack-mirror.b-cdn.net": @"mirror.wabbajack.org",
                            @"wabbajack-patches.b-cdn.net": @"patches.wabbajack.org",
                            @"wabbajacktest.b-cdn.net": @"test-files.wabbajack.org"};
    if ([remap.allValues containsObject:url.host.lowercaseString]) return url;
    NSString *host = remap[url.host.lowercaseString ?: @""];
    if (!host) return nil;
    NSURLComponents *components = [NSURLComponents componentsWithURL:url resolvingAgainstBaseURL:NO];
    components.host = host;
    return components.URL;
}

static NSDictionary *WJReadDefinition(NSData *data, NSError **error) {
    if (!data) return nil;
    // Servers can serve the file as gzip bytes or let NSURLSession decode Content-Encoding.
    NSMutableData *decoded = [NSMutableData data];
    if (data.length >= 2 && ((const uint8_t *)data.bytes)[0] == 0x1f &&
        ((const uint8_t *)data.bytes)[1] == 0x8b) {
        z_stream stream = {0};
        stream.next_in = (Bytef *)data.bytes;
        stream.avail_in = (uInt)data.length;
        if (inflateInit2(&stream, 16 + MAX_WBITS) != Z_OK) {
            if (error) *error = WJError(@"Could not initialize gzip decoding.");
            return nil;
        }
        int status;
        do {
            uint8_t bytes[16384];
            stream.next_out = bytes;
            stream.avail_out = sizeof bytes;
            status = inflate(&stream, Z_NO_FLUSH);
            [decoded appendBytes:bytes length:sizeof bytes - stream.avail_out];
        } while (status == Z_OK && decoded.length < 8 * 1024 * 1024);
        inflateEnd(&stream);
        if (status != Z_STREAM_END) {
            if (error) *error = WJError(@"Invalid Wabbajack CDN definition.");
            return nil;
        }
        data = decoded;
    }
    return WJDict([NSJSONSerialization JSONObjectWithData:data options:0 error:error]);
}

static BOOL WJDownload(NSURL *url, NSURL *file, long long size, NSString *hash, NSProgress *progress,
                       NSError **error) {
    NSURL *cdn = WJCDNURL(url);
    if (!cdn) return WJFetch(url, file, 0, progress, error) != nil;

    NSURL *definitionURL = [cdn URLByAppendingPathComponent:@"definition.json.gz"];
    NSData *compressed = WJFetch(definitionURL, nil, 8 * 1024 * 1024, progress, error);
    NSDictionary *definition = WJReadDefinition(compressed, error);
    if (!definition) return NO;
    if (![hash isEqualToString:definition[@"Hash"]] || size != WJNumber(definition[@"Size"])) {
        if (error) *error = WJError(@"The CDN file differs from the manifest.");
        return NO;
    }
    [NSFileManager.defaultManager createFileAtPath:file.path contents:nil attributes:nil];
    NSFileHandle *output = [NSFileHandle fileHandleForWritingToURL:file error:error];
    if (!output) return NO;
    long long offset = 0;
    BOOL ok = YES;
    for (id rawPart in WJArray(definition[@"Parts"])) {
        @autoreleasepool {
            NSDictionary *part = WJDict(rawPart);
            long long count = WJNumber(part[@"Size"]);
            if (WJNumber(part[@"Offset"]) != offset || count <= 0 || count > 16 * 1024 * 1024 ||
                count > size - offset || WJNumber(part[@"Index"]) < 0) {
                if (error) *error = WJError(@"Invalid part in the Wabbajack CDN definition.");
                ok = NO;
                break;
            }
            NSURL *partURL = [[cdn URLByAppendingPathComponent:@"parts"]
                URLByAppendingPathComponent:[NSString stringWithFormat:@"%lld", WJNumber(part[@"Index"])]];
            NSData *bytes = WJFetch(partURL, nil, (NSUInteger)count, progress, error);
            if (!bytes || bytes.length != (NSUInteger)count || ![output writeData:bytes error:error]) {
                ok = NO;
                break;
            }
            offset += count;
            progress.completedUnitCount = offset;
        }
    }
    if (![output closeAndReturnError:ok ? error : NULL]) ok = NO;
    return ok && offset == size;
}

static BOOL WJVerifyFile(NSURL *file, long long size, NSString *hash, NSProgress *progress, NSError **error) {
    NSNumber *regular;
    NSNumber *fileSize;
    if (![file getResourceValue:&regular forKey:NSURLIsRegularFileKey error:error] ||
        ![file getResourceValue:&fileSize forKey:NSURLFileSizeKey error:error]) return NO;
    if (regular.boolValue && fileSize.longLongValue == size &&
        [WJHashFile(file, progress, error) isEqualToString:hash]) return YES;
    if (error && !*error) *error = WJError(@"File size or xxHash64 differs from the manifest.");
    return NO;
}

static NSDictionary *WJPackageManifest(NSURL *file, NSError **error) {
    // Official packages store the JSON as "modlist" at their root. Leave the patches
    // and other package payloads compressed during gallery inspection.
    NSTask *task = [[NSTask alloc] init];
    task.executableURL = [NSURL fileURLWithPath:@"/usr/bin/bsdtar"];
    task.arguments = @[@"-xOf", file.path, @"--", @"modlist"];
    NSPipe *output = [NSPipe pipe];
    task.standardOutput = output;
    task.standardError = NSFileHandle.fileHandleWithNullDevice;
    if (![task launchAndReturnError:error]) return nil;
    NSMutableData *data = [NSMutableData data];
    const NSUInteger maximum = 128 * 1024 * 1024;
    while (data.length <= maximum) {
        @autoreleasepool {
            NSData *bytes = [output.fileHandleForReading readDataUpToLength:65536 error:error];
            if (!bytes.length) break;
            [data appendData:bytes];
        }
    }
    [output.fileHandleForReading closeFile];
    if (data.length > maximum && task.running) [task terminate];
    [task waitUntilExit];
    if (data.length > maximum || task.terminationStatus != 0 || !data.length) {
        if (error) *error = WJError(@"Could not read the modlist manifest from the .wabbajack package.");
        return nil;
    }
    return WJDict([NSJSONSerialization JSONObjectWithData:data options:0 error:error]);
}

static NSURL *WJCacheDestination(NSDictionary *entry) {
    NSString *game = [FNVWabbajack gameDirForListGame:WJString(entry[@"game"])];
    NSString *name = WJString(entry[@"file"]);
    if (!game || !WJSafeFilename(name)) return nil;
    const char *override = getenv("MACBETH_WABBAJACK_CACHE_DIR");
    if (override && override[0]) {
        NSString *base = [NSString stringWithUTF8String:override];
        [NSFileManager.defaultManager createDirectoryAtPath:base withIntermediateDirectories:YES
                                                 attributes:nil error:NULL];
        return [NSURL fileURLWithPath:[base stringByAppendingPathComponent:name]];
    }
    return [[FNVNexusClient downloadsDirectoryForGameDir:game] URLByAppendingPathComponent:name];
}

static NSURL *WJAlternateDestination(NSURL *destination, NSString *hash) {
    NSData *digest = [[NSData alloc] initWithBase64EncodedString:hash options:0];
    NSMutableString *leaf = [NSMutableString string];
    const uint8_t *bytes = digest.bytes;
    for (NSUInteger i = 0; i < digest.length; i++) [leaf appendFormat:@"%02x", bytes[i]];
    if (destination.pathExtension.length < 24 && destination.pathExtension.length)
        [leaf appendFormat:@".%@", destination.pathExtension];
    return [destination.URLByDeletingLastPathComponent URLByAppendingPathComponent:leaf];
}

@implementation FNVWabbajack

+ (NSString *)hashForFile:(NSURL *)file error:(NSError **)error {
    return WJHashFile(file, nil, error);
}

+ (NSString *)gameDirForListGame:(NSString *)game {
    return [FNVNexusClient gameDirForNexusDomain:[self nexusDomainForStateGame:game]];
}

+ (NSString *)nexusDomainForStateGame:(NSString *)game {
    NSString *value = game.lowercaseString ?: @"";
    NSDictionary *aliases = @{@"falloutnewvegas": @"newvegas", @"falloutnv": @"newvegas",
                              @"skyrimlegendaryedition": @"skyrim", @"moddingtools": @"site"};
    return aliases[value] ?: value;
}

+ (NSArray<FNVWabbajackList *> *)loadCatalogWithFailures:(NSInteger *)failures error:(NSError **)error {
    NSURL *root = [NSURL URLWithString:FNVWJRoot];
    NSDictionary *repositories = WJDict(WJJSON([root URLByAppendingPathComponent:@"repositories.json"], error));
    if (!repositories.count) {
        if (error && !*error) *error = WJError(@"The Wabbajack repository index is empty.");
        return nil;
    }

    NSMutableArray<FNVWabbajackList *> *lists = [NSMutableArray array];
    NSMutableSet<NSString *> *featured = [NSMutableSet set];
    NSOperationQueue *requests = [[NSOperationQueue alloc] init];
    requests.maxConcurrentOperationCount = 8;
    __block NSInteger missed = 0;
    [requests addOperationWithBlock:^{
        id data = WJJSON([root URLByAppendingPathComponent:@"featured_lists.json"], NULL);
        for (id identifier in WJArray(data)) [featured addObject:WJString(identifier).lowercaseString];
    }];
    for (NSString *repository in repositories) {
        NSURL *url = WJWebURL(WJString(repositories[repository]));
        if (!WJSafeSegment(repository) || !url) continue;
        [requests addOperationWithBlock:^{
            id data = WJJSON(url, NULL);
            if (![data isKindOfClass:NSArray.class]) {
                @synchronized (lists) { missed++; }
                return;
            }
            for (id rawList in WJArray(data)) {
                NSDictionary *json = WJDict(rawList);
                NSString *gameDir = [self gameDirForListGame:WJString(json[@"game"])];
                NSDictionary *links = WJDict(json[@"links"]);
                NSString *machineName = WJString(links[@"machineURL"]);
                if (!gameDir || !WJSafeSegment(machineName) || !WJString(json[@"title"]).length) continue;
                if (WJNumber(json[@"utility_list"])) continue;

                FNVWabbajackList *list = [[FNVWabbajackList alloc] init];
                list.identifier = [NSString stringWithFormat:@"%@/%@", repository, machineName];
                list.gameDir = gameDir;
                list.title = WJString(json[@"title"]);
                list.summary = WJString(json[@"description"]);
                list.author = WJString(json[@"author"]);
                list.version = WJString(json[@"version"]);
                list.nsfw = WJNumber(json[@"nsfw"]) != 0;
                list.unavailable = WJNumber(json[@"force_down"]) != 0;
                list.packageURL = WJWebURL(WJString(links[@"download"]));
                list.imageURL = WJWebURL(WJString(links[@"image"]));
                NSMutableOrderedSet *tags = [NSMutableOrderedSet orderedSet];
                for (id tag in WJArray(json[@"tags"])) {
                    if (WJString(tag).length) [tags addObject:tag];
                }
                list.tags = tags.array;
                list.readmeURL = WJWebURL(WJString(links[@"readme"]));
                NSDictionary *metadata = WJDict(json[@"download_metadata"]);
                list.packageHash = WJString(metadata[@"Hash"]);
                list.packageSize = WJNumber(metadata[@"Size"]);
                list.installedSize = WJNumber(metadata[@"SizeOfInstalledFiles"]);
                list.archivesSize = WJNumber(metadata[@"SizeOfArchives"]);
                @synchronized (lists) { [lists addObject:list]; }
            }
        }];
    }
    [requests waitUntilAllOperationsAreFinished];
    if (failures) *failures = missed;
    if (!lists.count && missed) {
        if (error) *error = WJError(@"Could not load any modlists for MacBeth games.");
        return nil;
    }
    for (FNVWabbajackList *list in lists) {
        list.featured = [featured containsObject:list.identifier.lowercaseString] ||
                        [list.identifier hasPrefix:@"wj-featured/"];
    }
    return [lists sortedArrayUsingComparator:^NSComparisonResult(FNVWabbajackList *a, FNVWabbajackList *b) {
        if (a.featured != b.featured) return a.featured ? NSOrderedAscending : NSOrderedDescending;
        return [a.title localizedStandardCompare:b.title];
    }];
}

+ (FNVExternalModlistReport *)inspectCatalogList:(FNVWabbajackList *)list error:(NSError **)error {
    NSURL *reports = [[NSURL URLWithString:FNVWJRoot] URLByAppendingPathComponent:@"reports" isDirectory:YES];
    for (NSString *segment in [list.identifier componentsSeparatedByString:@"/"])
        reports = [reports URLByAppendingPathComponent:segment isDirectory:YES];
    NSDictionary *status = WJDict(WJJSON([reports URLByAppendingPathComponent:@"status.json"], error));
    if (!status.count) return nil;
    if (!WJValidHash(list.packageHash) || ![list.packageHash isEqualToString:status[@"ModListHash"]]) {
        if (error) *error = WJError(@"The public archive report is for a different version. Open the matching .wabbajack package to inspect this release.");
        return nil;
    }
    if (![status[@"Archives"] isKindOfClass:NSArray.class]) {
        if (error) *error = WJError(@"The public report has no archive manifest.");
        return nil;
    }
    NSMutableArray *archives = [NSMutableArray array];
    for (id entry in WJArray(status[@"Archives"])) {
        NSDictionary *archive = WJDict(WJDict(entry)[@"Original"]);
        if (!archive.count) {
            if (error) *error = WJError(@"The public archive manifest is incomplete.");
            return nil;
        }
        [archives addObject:archive];
    }
    return [FNVModlistIO inspectWabbajackJSON:@{@"Name": list.title, @"Author": list.author,
                @"Version": list.version, @"GameType": list.gameDir, @"Description": list.summary,
                @"Archives": archives} gameDir:list.gameDir downloadsDir:nil];
}

+ (NSImage *)coverForList:(FNVWabbajackList *)list {
    NSString *relative = [NSString stringWithFormat:@"reports/%@_large.webp", list.identifier];
    NSURL *thumbnail = [[NSURL URLWithString:FNVWJRoot] URLByAppendingPathComponent:relative];
    for (NSURL *url in @[thumbnail, list.imageURL ?: NSNull.null]) {
        if (![url isKindOfClass:NSURL.class]) continue;
        NSData *data = WJFetch(url, nil, 12 * 1024 * 1024, nil, NULL);
        if (!data.length) continue;
        CGImageSourceRef source = CGImageSourceCreateWithData((__bridge CFDataRef)data, NULL);
        if (!source) continue;
        NSDictionary *options = @{(id)kCGImageSourceCreateThumbnailFromImageAlways: @YES,
                                  (id)kCGImageSourceCreateThumbnailWithTransform: @YES,
                                  (id)kCGImageSourceThumbnailMaxPixelSize: @900};
        CGImageRef image = CGImageSourceCreateThumbnailAtIndex(source, 0, (__bridge CFDictionaryRef)options);
        CFRelease(source);
        if (!image) continue;
        NSImage *cover = [[NSImage alloc] initWithCGImage:image size:NSZeroSize];
        CGImageRelease(image);
        return cover;
    }
    return nil;
}

+ (NSDictionary *)manifestAtURL:(NSURL *)url error:(NSError **)error {
    return WJPackageManifest(url, error);
}

+ (FNVExternalModlistReport *)inspectPackage:(FNVWabbajackList *)list
                                   progress:(NSProgress *)progress error:(NSError **)error {
    NSURL *file = list.localPackage;
    if (!file) {
        if (!list.packageURL || !WJValidHash(list.packageHash) || list.packageSize <= 0) {
            if (error) *error = WJError(@"This list has no verifiable package download.");
            return nil;
        }
        NSURL *downloads = [FNVNexusClient downloadsDirectoryForGameDir:list.gameDir];
        NSString *leaf = [[list.packageHash stringByReplacingOccurrencesOfString:@"/" withString:@"_"]
                          stringByAppendingPathExtension:@"wabbajack"];
        file = [downloads URLByAppendingPathComponent:leaf];
        if (!WJVerifyFile(file, list.packageSize, list.packageHash, progress, NULL)) {
            NSURL *temp = [downloads URLByAppendingPathComponent:[@"." stringByAppendingString:NSUUID.UUID.UUIDString]];
            NSFileManager *fm = NSFileManager.defaultManager;
            if (!WJDownload(list.packageURL, temp, list.packageSize, list.packageHash, progress, error) ||
                !WJVerifyFile(temp, list.packageSize, list.packageHash, progress, error) || progress.cancelled ||
                ![fm moveItemAtURL:temp toURL:file error:error]) {
                [fm removeItemAtURL:temp error:NULL];
                return nil;
            }
        }
    }
    NSDictionary *manifest = WJPackageManifest(file, error);
    if (![manifest[@"Archives"] isKindOfClass:NSArray.class] ||
        ![[self gameDirForListGame:WJString(manifest[@"GameType"])] isEqual:list.gameDir]) {
        if (error && !*error) *error = WJError(@"Choose a Wabbajack package for the current game.");
        return nil;
    }
    list.localPackage = file;
    return [FNVModlistIO inspectWabbajackJSON:manifest gameDir:list.gameDir downloadsDir:nil];
}

+ (NSArray<NSDictionary *> *)queueEntriesForReport:(FNVExternalModlistReport *)report
                                         gameDir:(NSString *)gameDir compatibleOnly:(BOOL)compatibleOnly {
    NSMutableArray *entries = [NSMutableArray array];
    for (FNVExternalModItem *item in report.items) {
        NSString *type = [[[item.downloadType componentsSeparatedByString:@","] firstObject] lowercaseString] ?: @"";
        NSString *domain = [self nexusDomainForStateGame:item.nexusDomain];
        NSString *source = @"manual";
        NSURL *url = WJWebURL(item.directURL);
        BOOL nexus = [type hasPrefix:@"nexus"] || (!type.length && item.nexusFileId > 0);
        BOOL gameFile = [type hasPrefix:@"gamefilesource"];
        if (gameFile) source = @"game";
        else if (nexus && WJSafeSegment(domain) && item.nexusFileId > 0 && item.nexusModId > 0) source = @"nexus";
        else if (url && ([type hasPrefix:@"http"] || [type hasPrefix:@"wabbajackcdn"] ||
                         (!type.length && item.directURL.length))) source = @"direct";

        NSString *reason = item.compatReason ?: @"";
        NSString *name = item.name ?: item.archiveName ?: @"Archive";
        NSString *filename = item.archiveName ?: @"";
        BOOL windowsTool = [domain isEqualToString:@"site"] ||
                           [name.lowercaseString containsString:@"mod organizer 2"] ||
                           [name.lowercaseString containsString:@"wrye bash"];
        BOOL compatible = !gameFile && !windowsTool &&
            (item.compatibility == FNVModCompatCompatible ||
             (item.compatibility == FNVModCompatProvidedByFme && [gameDir isEqualToString:@"FalloutNV"]));
        NSString *support = compatible ? @"Likely compatible" : @"Review";
        if (item.compatibility == FNVModCompatProvidedByFme && compatible) support = @"Native FME";
        if (item.itrScripts && !gameFile && !windowsTool) {
            compatible = YES;
            support = @"Scripts only";
            reason = @"Imports itr menu scripts and settings. FME supports quick close for single-button messages. Other DLL tweaks are unavailable.";
        }
        if ([reason containsString:@"support is partial"]) support = @"Partial FME";
        if (item.compatibility == FNVModCompatWarningPatchOrTool) support = @"Patch required";
        if (compatible && item.settingsOnly) support = @"Settings";
        if (compatible && item.dataOnly && [gameDir isEqual:@"FalloutNV"]) support = @"Data only";
        if (compatible && item.hasBinaryPatch) {
            support = @"Binary patch";
            reason = @"MacBeth verifies the patch input and reconstructed file during installation.";
        }
        if (!item.settingsOnly && [gameDir isEqual:@"FalloutNV"] && ([name localizedCaseInsensitiveContainsString:@"NVTF"] ||
            [name localizedCaseInsensitiveContainsString:@"Tick Fix"])) {
            reason = @"MacBeth provides native frame timing and Havok fixes. Other NVTF features may differ.";
            support = @"Native timing";
            compatible = NO;
        }
        if (gameFile) support = @"Game file";
        if (windowsTool) support = @"Windows tool";
        if (gameFile) reason = @"Original game file. Use a matching file from your own game.";
        else if (windowsTool) reason = @"Windows modding tool or tool dependency.";
        else if (!compatible && item.compatibility == FNVModCompatProvidedByFme)
            reason = @"The native FNV-Mac-Extension is available for New Vegas.";
        if (!WJSafeFilename(filename) || !WJValidHash(item.wabbajackHash) || item.archiveSize < 0) {
            source = @"unverified";
            support = @"Unverified";
            compatible = NO;
            reason = @"Missing a valid filename, size or Wabbajack hash.";
        }
        if (compatibleOnly && !compatible) continue;
        [entries addObject:@{@"support": support, @"id": NSUUID.UUID.UUIDString, @"list": report.title ?: @"Wabbajack",
             @"name": name, @"file": filename, @"game": gameDir, @"hash": item.wabbajackHash ?: @"",
             @"size": @(item.archiveSize), @"source": source, @"url": url.absoluteString ?: @"",
             @"domain": domain, @"mod": @(item.nexusModId), @"nexusFile": @(item.nexusFileId),
             @"reason": reason, @"itrScripts": @(item.itrScripts), @"dataOnly": @(item.dataOnly),
             @"compatible": @(compatible), @"status": @"queued"}];
    }
    return entries;
}

+ (NSURL *)pageForEntry:(NSDictionary *)entry {
    if ([entry[@"source"] isEqualToString:@"nexus"]) {
        return [NSURL URLWithString:[NSString stringWithFormat:
                 @"https://www.nexusmods.com/%@/mods/%@?tab=files&file_id=%@", entry[@"domain"],
                 entry[@"mod"], entry[@"nexusFile"]]];
    }
    return WJWebURL(entry[@"url"]);
}

+ (BOOL)entry:(NSDictionary *)entry matchesNxmLink:(FNVNxmLink *)link {
    return [entry[@"source"] isEqualToString:@"nexus"] && !link.isWebURL && link.key.length &&
           link.expires.length && [entry[@"domain"] isEqualToString:[self nexusDomainForStateGame:link.domain]] &&
           [entry[@"mod"] integerValue] == link.modId && [entry[@"nexusFile"] integerValue] == link.fileId;
}

+ (BOOL)isEntryCached:(NSDictionary *)entry progress:(NSProgress *)progress {
    return [self verifiedArchive:entry progress:progress] != nil;
}

+ (NSURL *)verifiedArchive:(NSDictionary *)entry progress:(NSProgress *)progress {
    NSURL *destination = WJCacheDestination(entry);
    NSString *hash = WJString(entry[@"hash"]);
    if (!destination || !WJValidHash(hash)) return nil;
    long long size = WJNumber(entry[@"size"]);
    if (WJVerifyFile(destination, size, hash, progress, NULL)) return destination;
    NSURL *alternate = WJAlternateDestination(destination, hash);
    return WJVerifyFile(alternate, size, hash, progress, NULL) ? alternate : nil;
}

+ (BOOL)cacheEntry:(NSDictionary *)entry nexusLink:(FNVNxmLink *)link localFile:(NSURL *)localFile
          progress:(NSProgress *)progress error:(NSError **)error {
    NSString *name = WJString(entry[@"file"]);
    NSString *hash = WJString(entry[@"hash"]);
    long long size = WJNumber(entry[@"size"]);
    NSURL *destination = WJCacheDestination(entry);
    if (!destination || !WJValidHash(hash) || size < 0) {
        if (error) *error = WJError(@"This entry cannot be verified.");
        return NO;
    }

    NSURL *downloads = destination.URLByDeletingLastPathComponent;
    NSFileManager *fm = NSFileManager.defaultManager;
    if ([self isEntryCached:entry progress:progress]) return YES;
    if ([fm fileExistsAtPath:destination.path] || [name lengthOfBytesUsingEncoding:NSUTF8StringEncoding] > 255) {
        destination = WJAlternateDestination(destination, hash);
    }
    if (progress.cancelled) return NO;

    NSURL *url = WJWebURL(WJString(entry[@"url"]));
    if (!localFile && [entry[@"source"] isEqualToString:@"nexus"]) {
        FNVNxmLink *request = [[FNVNxmLink alloc] init];
        request.domain = entry[@"domain"];
        request.modId = [entry[@"mod"] integerValue];
        request.fileId = [entry[@"nexusFile"] integerValue];
        request.key = link.key;
        request.expires = link.expires;
        NSArray<FNVNexusDownloadLink *> *mirrors;
        if (![FNVNexusClient fetchDownloadLinksForLink:request outLinks:&mirrors outError:error]) return NO;
        url = WJWebURL(mirrors.firstObject.uri.absoluteString);
    }
    if (!localFile && !url) {
        if (error) *error = WJError(@"Choose the matching archive from disk.");
        return NO;
    }

    NSURL *staging = [downloads URLByAppendingPathComponent:
                      [@"." stringByAppendingString:NSUUID.UUID.UUIDString]];
    BOOL ready = localFile ? [fm copyItemAtURL:localFile toURL:staging error:error]
                           : WJDownload(url, staging, size, hash, progress, error);
    BOOL ok = ready && WJVerifyFile(staging, size, hash, progress, error) &&
              !progress.cancelled && [fm moveItemAtURL:staging toURL:destination error:error];
    if (!ok) [fm removeItemAtURL:staging error:NULL];
    return ok;
}

@end
