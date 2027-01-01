#import "FNVSaveDiagnostics.h"

#include "skyrim_bsa.h"
#include "skyrim_pex.h"
#include "skyrim_save_reader.h"
#ifdef WITH_SKSE
#include "skse_script_manifest.h"
#endif

#include <CommonCrypto/CommonDigest.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

static const NSInteger kFNVSaveDiagSchemaVersion = 1;

// ---- Model implementations ------------------------------------------------------------------

@implementation FNVSaveMetadata
@end

@implementation FNVSaveDiagnosticIssue
- (instancetype)init {
    if ((self = [super init])) {
        _savedPluginIndex = -1;
        _currentPluginIndex = -1;
        _occurrenceCount = 1;
        _logCorrelationState = FNVSaveLogCorrelationStateStaticOnly;
    }
    return self;
}
@end

@implementation FNVSavePluginComparison
- (instancetype)init {
    if ((self = [super init])) {
        _savedIndex = -1;
        _currentIndex = -1;
    }
    return self;
}
@end

@implementation FNVSaveScriptComparison
@end

@implementation FNVSaveVariableComparison
@end

@implementation FNVSaveStackComparison
@end

@implementation FNVSaveSidecarReport
@end

@implementation FNVSaveLogEntry
@end

@implementation FNVSaveAnalysisMetrics
@end

@implementation FNVSaveProfileSnapshot
@end

@implementation FNVSaveExportOptions
- (instancetype)init {
    if ((self = [super init])) {
        _redactIdentifyingInfo = NO;
        _includeTechnicalDetails = YES;
    }
    return self;
}
@end

@implementation FNVSaveDiagnosticReport
- (instancetype)init {
    if ((self = [super init])) {
        _overallStatus = FNVSaveAnalysisStatusNotAnalyzed;
        _issues = @[];
        _pluginComparisons = @[];
        _scriptComparisons = @[];
        _variableComparisons = @[];
        _stackComparisons = @[];
        _logEntries = @[];
        _metrics = [[FNVSaveAnalysisMetrics alloc] init];
    }
    return self;
}
@end

// ---- Exported label / CSV helpers -----------------------------------------------------------

NSString *FNVSaveSeverityLabel(FNVSaveDiagnosticSeverity severity) {
    switch (severity) {
    case FNVSaveDiagnosticSeverityInfo:     return @"Info";
    case FNVSaveDiagnosticSeverityWarning:  return @"Warning";
    case FNVSaveDiagnosticSeverityHigh:     return @"High";
    case FNVSaveDiagnosticSeverityCritical: return @"Critical";
    }
    return @"Unknown";
}

NSString *FNVSaveConfidenceLabel(FNVSaveDiagnosticConfidence confidence) {
    switch (confidence) {
    case FNVSaveDiagnosticConfidenceConfirmed: return @"Confirmed";
    case FNVSaveDiagnosticConfidenceProbable:  return @"Probable";
    case FNVSaveDiagnosticConfidenceUnknown:   return @"Unknown";
    }
    return @"Unknown";
}

NSString *FNVSaveCategoryLabel(FNVSaveDiagnosticCategory category) {
    switch (category) {
    case FNVSaveDiagnosticCategoryParser:   return @"Parser";
    case FNVSaveDiagnosticCategoryPlugin:   return @"Plugin";
    case FNVSaveDiagnosticCategoryScript:   return @"Script";
    case FNVSaveDiagnosticCategoryVariable: return @"Variable";
    case FNVSaveDiagnosticCategoryStack:    return @"Stack";
    case FNVSaveDiagnosticCategorySidecar:  return @"SKSE";
    case FNVSaveDiagnosticCategoryLog:      return @"Log";
    }
    return @"Other";
}

NSString *FNVSaveStatusLabel(FNVSaveAnalysisStatus status) {
    switch (status) {
    case FNVSaveAnalysisStatusNotAnalyzed:          return @"Not analyzed";
    case FNVSaveAnalysisStatusAnalyzing:            return @"Analyzing…";
    case FNVSaveAnalysisStatusNoDetectedIssues:     return @"No detected issues";
    case FNVSaveAnalysisStatusReviewRecommended:    return @"Review recommended";
    case FNVSaveAnalysisStatusHighRiskDependencies: return @"High-risk dependencies";
    case FNVSaveAnalysisStatusIncompleteAnalysis:   return @"Incomplete analysis";
    case FNVSaveAnalysisStatusUnsupportedFormat:    return @"Unsupported format";
    case FNVSaveAnalysisStatusFailedToParse:        return @"Failed to parse";
    }
    return @"Unknown";
}

NSString *FNVSaveCSVField(NSString *value) {
    NSString *s = value ?: @"";
    // Neutralize spreadsheet formula execution (OWASP CSV Injection mitigation).
    if (s.length > 0) {
        unichar first = [s characterAtIndex:0];
        if (first == '=' || first == '+' || first == '-' || first == '@' ||
            first == '\t' || first == '\r') {
            s = [@"'" stringByAppendingString:s];
        }
    }
    BOOL needsQuote = ([s rangeOfCharacterFromSet:
                        [NSCharacterSet characterSetWithCharactersInString:@",\"\r\n"]].location != NSNotFound);
    if (!needsQuote) return s;
    NSString *escaped = [s stringByReplacingOccurrencesOfString:@"\"" withString:@"\"\""];
    return [NSString stringWithFormat:@"\"%@\"", escaped];
}

// ---- Timing / memory helpers ----------------------------------------------------------------

static double SDNowMs(void) {
    static mach_timebase_info_data_t tb;
    if (tb.denom == 0) mach_timebase_info(&tb);
    return (double)mach_absolute_time() * (double)tb.numer / (double)tb.denom / 1e6;
}

static uint64_t SDResidentMemoryBytes(void) {
    struct mach_task_basic_info info;
    mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, (task_info_t)&info, &count) == KERN_SUCCESS) {
        return (uint64_t)info.resident_size;
    }
    return 0;
}

static NSString *SDFileStatKey(NSString *path) {
    struct stat st;
    if (!path.length || stat(path.fileSystemRepresentation, &st) != 0) return path ?: @"";
    return [NSString stringWithFormat:@"%@|%llu|%lld|%llu",
            path, (unsigned long long)st.st_size, (long long)st.st_mtimespec.tv_sec,
            (unsigned long long)st.st_ino];
}

static BOOL SDIsHiddenFileName(NSString *name) {
    return [[name ?: @"" pathExtension] caseInsensitiveCompare:@"mohidden"] == NSOrderedSame;
}

static BOOL SDIsDirectory(NSString *path) {
    BOOL isDir = NO;
    return path.length > 0 && [NSFileManager.defaultManager fileExistsAtPath:path isDirectory:&isDir] && isDir;
}

static BOOL SDFileExists(NSString *path) {
    BOOL isDir = NO;
    return path.length > 0 && [NSFileManager.defaultManager fileExistsAtPath:path isDirectory:&isDir] && !isDir;
}

static NSString *SDReadStringC(const char *s) {
    if (!s || !s[0]) return @"";
    NSString *out = [NSString stringWithUTF8String:s];
    if (out) return out;
    return [[NSString alloc] initWithBytes:s length:strlen(s) encoding:NSISOLatin1StringEncoding] ?: @"";
}

static NSString *SDFriendlyPropertyName(NSString *rawVar) {
    if (rawVar.length > 6 && [rawVar hasPrefix:@"::"] &&
        [[rawVar substringFromIndex:rawVar.length - 4] caseInsensitiveCompare:@"_var"] == NSOrderedSame) {
        return [rawVar substringWithRange:NSMakeRange(2, rawVar.length - 6)];
    }
    return nil;
}

static BOOL SDIsOfficialSkyrimPlugin(NSString *name) {
    static NSSet<NSString *> *sOfficial;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        sOfficial = [NSSet setWithArray:@[
            @"skyrim.esm", @"update.esm", @"dawnguard.esm",
            @"hearthfires.esm", @"dragonborn.esm",
        ]];
    });
    return [sOfficial containsObject:name.lowercaseString ?: @""];
}

static NSString *SDBaseTypeName(NSString *typeName, BOOL *outIsArray) {
    NSString *t = [typeName stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet] ?: @"";
    if ([t hasSuffix:@"[]"]) {
        if (outIsArray) *outIsArray = YES;
        return [t substringToIndex:t.length - 2];
    }
    if (outIsArray) *outIsArray = NO;
    return t;
}

static BOOL SDIsPrimitiveType(NSString *lowerBase) {
    static NSSet<NSString *> *sPrim;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        sPrim = [NSSet setWithArray:@[@"none", @"int", @"float", @"bool", @"string"]];
    });
    return [sPrim containsObject:lowerBase ?: @""];
}

// Vanilla Skyrim Classic native engine + SKSE native class hierarchy.
static NSDictionary<NSString *, NSString *> *SDVanillaClassParents(void) {
    static NSDictionary<NSString *, NSString *> *sMap;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        sMap = @{
            @"form": @"",
            @"objectreference": @"Form",
            @"actor": @"ObjectReference",
            @"activator": @"Form",
            @"talkingactivator": @"Activator",
            @"actorbase": @"Form",
            @"actorvalueinfo": @"Form",
            @"ammo": @"Form",
            @"apparatus": @"Form",
            @"armor": @"Form",
            @"armoraddon": @"Form",
            @"art": @"Form",
            @"associationtype": @"Form",
            @"book": @"Form",
            @"cell": @"Form",
            @"class": @"Form",
            @"colorform": @"Form",
            @"combatstyle": @"Form",
            @"constructibleobject": @"Form",
            @"container": @"Form",
            @"defaultobjectmanager": @"Form",
            @"door": @"Form",
            @"effectshader": @"Form",
            @"enchantment": @"Form",
            @"encounterzone": @"Form",
            @"equipslot": @"Form",
            @"explosion": @"Form",
            @"faction": @"Form",
            @"flora": @"Form",
            @"formlist": @"Form",
            @"furniture": @"Form",
            @"globalvariable": @"Form",
            @"hazard": @"Form",
            @"headpart": @"Form",
            @"idle": @"Form",
            @"imagespacemodifier": @"Form",
            @"impactdataset": @"Form",
            @"ingredient": @"Form",
            @"key": @"MiscObject",
            @"keyword": @"Form",
            @"leveledactor": @"Form",
            @"leveleditem": @"Form",
            @"leveledspell": @"Form",
            @"light": @"Form",
            @"location": @"Form",
            @"locationreftype": @"Form",
            @"magiceffect": @"Form",
            @"message": @"Form",
            @"miscobject": @"Form",
            @"musictype": @"Form",
            @"outfit": @"Form",
            @"package": @"Form",
            @"perk": @"Form",
            @"potion": @"Form",
            @"projectile": @"Form",
            @"quest": @"Form",
            @"race": @"Form",
            @"referencealias": @"Alias",
            @"locationalias": @"Alias",
            @"alias": @"",
            @"scene": @"Form",
            @"scroll": @"Form",
            @"shout": @"Form",
            @"soulgem": @"Form",
            @"sound": @"Form",
            @"soundcategory": @"Form",
            @"sounddescriptor": @"Form",
            @"spell": @"Form",
            @"static": @"Form",
            @"textureset": @"Form",
            @"topic": @"Form",
            @"topicinfo": @"Form",
            @"treeobject": @"Form",
            @"visualeffect": @"Form",
            @"voicetype": @"Form",
            @"weapon": @"Form",
            @"weather": @"Form",
            @"wordofpower": @"Form",
            @"worldspace": @"Form",
            @"activemagiceffect": @"",
            @"debug": @"",
            @"game": @"",
            @"input": @"",
            @"math": @"",
            @"utility": @"",
            @"ui": @"",
            @"uicallback": @"",
            @"skse": @"",
            @"modcallback": @"",
            @"netimmerse": @"",
            @"stringutil": @"",
            @"formtype": @"",
            @"colorcomponent": @"",
            @"spawner": @"",
            @"modevent": @"",
            @"gameplugin": @"",
            @"weresource": @"",
        };
    });
    return sMap;
}

static BOOL SDIsBuiltInOrNativeClass(NSString *lowerName) {
    if (!lowerName.length) return YES;
    return SDIsPrimitiveType(lowerName) || SDVanillaClassParents()[lowerName] != nil;
}

// ---- Minimal TES4/MAST parser (read-only) ---------------------------------------------------

static NSArray<NSString *> *SDReadPluginMasters(NSString *path) {
    if (!path.length) return @[];
    FILE *fp = fopen(path.fileSystemRepresentation, "rb");
    if (!fp) return @[];
    uint8_t hdr[24];
    if (fread(hdr, 1, 24, fp) != 24 || memcmp(hdr, "TES4", 4) != 0) {
        fclose(fp);
        return @[];
    }
    uint32_t dataSize = (uint32_t)hdr[4] | ((uint32_t)hdr[5] << 8) |
                        ((uint32_t)hdr[6] << 16) | ((uint32_t)hdr[7] << 24);
    if (dataSize == 0 || dataSize > 4u * 1024u * 1024u) {
        fclose(fp);
        return @[];
    }
    uint8_t *buf = malloc(dataSize);
    if (!buf) { fclose(fp); return @[]; }
    if (fread(buf, 1, dataSize, fp) != dataSize) {
        free(buf);
        fclose(fp);
        return @[];
    }
    fclose(fp);

    NSMutableArray<NSString *> *masters = [NSMutableArray array];
    size_t pos = 0;
    while (pos + 6 <= dataSize) {
        const uint8_t *sh = buf + pos;
        uint16_t ssz = (uint16_t)((uint16_t)sh[4] | ((uint16_t)sh[5] << 8));
        pos += 6;
        if (pos + ssz > dataSize) break;
        if (memcmp(sh, "MAST", 4) == 0 && ssz > 0) {
            size_t len = strnlen((const char *)(buf + pos), ssz);
            NSString *m = [[NSString alloc] initWithBytes:buf + pos length:len encoding:NSISOLatin1StringEncoding];
            if (m.length) [masters addObject:m];
        }
        pos += ssz;
    }
    free(buf);
    return masters;
}

static NSArray<NSString *> *SDReadPluginsTxt(NSString *path) {
    NSString *text = [NSString stringWithContentsOfFile:path encoding:NSISOLatin1StringEncoding error:NULL];
    if (!text.length) return @[];
    NSMutableArray<NSString *> *out = [NSMutableArray array];
    for (NSString *raw in [text componentsSeparatedByCharactersInSet:NSCharacterSet.newlineCharacterSet]) {
        NSString *line = [raw stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
        if (!line.length || [line hasPrefix:@"#"]) continue;
        if ([line hasPrefix:@"*"]) line = [line substringFromIndex:1];
        if (line.length) [out addObject:line];
    }
    return out;
}

static NSArray<NSString *> *SDReadOfficialBSAsFromIni(NSString *iniPath) {
    NSArray<NSString *> *defaults = @[
        @"Skyrim - Misc.bsa", @"Skyrim - Shaders.bsa", @"Skyrim - Textures.bsa",
        @"Skyrim - Interface.bsa", @"Skyrim - Animations.bsa", @"Skyrim - Meshes.bsa",
        @"Skyrim - Sounds.bsa", @"Skyrim - Voices.bsa", @"Skyrim - VoicesExtra.bsa",
    ];
    NSString *text = [NSString stringWithContentsOfFile:iniPath encoding:NSISOLatin1StringEncoding error:NULL];
    if (!text.length) return defaults;
    NSMutableArray<NSString *> *list1 = [NSMutableArray array];
    NSMutableArray<NSString *> *list2 = [NSMutableArray array];
    BOOL inArchive = NO;
    for (NSString *raw in [text componentsSeparatedByCharactersInSet:NSCharacterSet.newlineCharacterSet]) {
        NSString *line = [raw stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
        if (!line.length || [line hasPrefix:@";"]) continue;
        if ([line hasPrefix:@"["] && [line hasSuffix:@"]"]) {
            inArchive = ([[line substringWithRange:NSMakeRange(1, line.length - 2)]
                          caseInsensitiveCompare:@"Archive"] == NSOrderedSame);
            continue;
        }
        if (!inArchive) continue;
        NSRange eq = [line rangeOfString:@"="];
        if (eq.location == NSNotFound) continue;
        NSString *k = [[line substringToIndex:eq.location] stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet];
        NSString *v = [[line substringFromIndex:eq.location + 1] stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet];
        NSMutableArray *dest = nil;
        if ([k caseInsensitiveCompare:@"sResourceArchiveList"] == NSOrderedSame) dest = list1;
        else if ([k caseInsensitiveCompare:@"sResourceArchiveList2"] == NSOrderedSame) dest = list2;
        if (dest) {
            for (NSString *part in [v componentsSeparatedByString:@","]) {
                NSString *t = [part stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet];
                if (t.length) [dest addObject:t];
            }
        }
    }
    NSMutableArray<NSString *> *combined = [NSMutableArray array];
    [combined addObjectsFromArray:list1];
    [combined addObjectsFromArray:list2];
    return combined.count ? combined : defaults;
}

static NSString *SDFindChildCaseInsensitive(NSString *dir, NSString *target) {
    if (!dir.length || !target.length) return nil;
    for (NSString *leaf in [NSFileManager.defaultManager contentsOfDirectoryAtPath:dir error:NULL]) {
        if ([leaf caseInsensitiveCompare:target] == NSOrderedSame) {
            return [dir stringByAppendingPathComponent:leaf];
        }
    }
    return nil;
}

// ---- Cached BSA wrapper & PEX metadata wrapper ----------------------------------------------

@interface SDBsaWrapper : NSObject {
@public
    SkyrimBsaIndex index;
    BOOL valid;
}
@end
@implementation SDBsaWrapper
- (void)dealloc {
    if (valid) skyrim_bsa_close(&index);
}
@end

@interface SDPexWrapper : NSObject {
@public
    SkyrimPexMeta meta;
    BOOL valid;
    NSString *parseError;
}
@end
@implementation SDPexWrapper
- (void)dealloc {
    if (valid) skyrim_pex_free(&meta);
}
@end

@interface FNVSaveInventoryCache ()
@property (nonatomic, strong) NSLock *lock;
@property (nonatomic, copy) NSString *fingerprint;
@property (nonatomic, strong) NSMutableDictionary<NSString *, SDBsaWrapper *> *bsaCache;
@property (nonatomic, strong) NSMutableDictionary<NSString *, SDPexWrapper *> *pexCache;
@end

@implementation FNVSaveInventoryCache
- (instancetype)init {
    if ((self = [super init])) {
        _lock = [[NSLock alloc] init];
        _bsaCache = [NSMutableDictionary dictionary];
        _pexCache = [NSMutableDictionary dictionary];
    }
    return self;
}
- (void)invalidateAll {
    [self.lock lock];
    [self.bsaCache removeAllObjects];
    [self.pexCache removeAllObjects];
    self.fingerprint = nil;
    [self.lock unlock];
}
- (void)invalidateIfFingerprintDiffers:(NSString *)fingerprint {
    [self.lock lock];
    if (!self.fingerprint || ![self.fingerprint isEqualToString:fingerprint ?: @""]) {
        [self.bsaCache removeAllObjects];
        [self.pexCache removeAllObjects];
        self.fingerprint = fingerprint ?: @"";
    }
    [self.lock unlock];
}
- (NSUInteger)cachedBsaCount {
    [self.lock lock];
    NSUInteger c = self.bsaCache.count;
    [self.lock unlock];
    return c;
}
- (NSUInteger)cachedPexCount {
    [self.lock lock];
    NSUInteger c = self.pexCache.count;
    [self.lock unlock];
    return c;
}
- (SDBsaWrapper *)bsaForPath:(NSString *)path metrics:(FNVSaveAnalysisMetrics *)metrics {
    if (!path.length) return nil;
    NSString *key = SDFileStatKey(path);
    [self.lock lock];
    SDBsaWrapper *w = self.bsaCache[key];
    [self.lock unlock];
    if (w) {
        if (metrics) metrics.cacheHits++;
        return w->valid ? w : nil;
    }
    if (metrics) metrics.cacheMisses++;
    w = [[SDBsaWrapper alloc] init];
    char err[256] = {0};
    w->valid = skyrim_bsa_open(path.fileSystemRepresentation, &w->index, err, sizeof err) ? YES : NO;
    if (metrics) metrics.bsaIndexesRead++;
    [self.lock lock];
    self.bsaCache[key] = w;
    [self.lock unlock];
    return w->valid ? w : nil;
}
- (SDPexWrapper *)pexFromLoosePath:(NSString *)path metrics:(FNVSaveAnalysisMetrics *)metrics {
    NSString *key = [NSString stringWithFormat:@"L:%@:v%ld", SDFileStatKey(path), (long)kFNVSaveDiagSchemaVersion];
    [self.lock lock];
    SDPexWrapper *w = self.pexCache[key];
    [self.lock unlock];
    if (w) {
        if (metrics) metrics.cacheHits++;
        return w;
    }
    if (metrics) metrics.cacheMisses++;
    w = [[SDPexWrapper alloc] init];
    NSData *data = [NSData dataWithContentsOfFile:path options:0 error:NULL];
    if (data.length > 0 && data.length <= SKYRIM_BSA_DEFAULT_MAX_UNCOMPRESSED) {
        char err[256] = {0};
        if (skyrim_pex_parse(data.bytes, data.length, &w->meta, err, sizeof err)) {
            w->valid = YES;
        } else {
            w->parseError = SDReadStringC(err);
        }
        if (metrics) metrics.pexParsed++;
    } else {
        w->parseError = @"Unable to read loose PEX file.";
    }
    [self.lock lock];
    self.pexCache[key] = w;
    [self.lock unlock];
    return w;
}
- (SDPexWrapper *)pexFromBsa:(SDBsaWrapper *)bsa
                     bsaPath:(NSString *)bsaPath
                  entryIndex:(int)entryIdx
                     metrics:(FNVSaveAnalysisMetrics *)metrics {
    if (!bsa || !bsa->valid || entryIdx < 0) return nil;
    NSString *key = [NSString stringWithFormat:@"B:%@:%d:v%ld",
                     SDFileStatKey(bsaPath), entryIdx, (long)kFNVSaveDiagSchemaVersion];
    [self.lock lock];
    SDPexWrapper *w = self.pexCache[key];
    [self.lock unlock];
    if (w) {
        if (metrics) metrics.cacheHits++;
        return w;
    }
    if (metrics) metrics.cacheMisses++;
    w = [[SDPexWrapper alloc] init];
    uint8_t *buf = NULL;
    size_t len = 0;
    char err[256] = {0};
    if (skyrim_bsa_extract_entry(&bsa->index, (size_t)entryIdx, &buf, &len,
                                 SKYRIM_BSA_DEFAULT_MAX_UNCOMPRESSED, err, sizeof err)) {
        if (metrics) metrics.pexExtracted++;
        if (skyrim_pex_parse(buf, len, &w->meta, err, sizeof err)) {
            w->valid = YES;
        } else {
            w->parseError = SDReadStringC(err);
        }
        if (metrics) metrics.pexParsed++;
        free(buf);
    } else {
        w->parseError = SDReadStringC(err);
    }
    [self.lock lock];
    self.pexCache[key] = w;
    [self.lock unlock];
    return w;
}
@end

// Resolved script provider record
@interface SDResolvedScript : NSObject
@property (nonatomic, copy) NSString *scriptKey;      // lowercase
@property (nonatomic, copy) NSString *winningProvider;
@property (nonatomic, copy) NSString *winningPath;
@property (nonatomic) BOOL isLoose;
@property (nonatomic) BOOL precedenceUncertain;
@property (nonatomic, strong) SDPexWrapper *pex;
@property (nonatomic, copy) NSArray<NSString *> *otherProviders;
@property (nonatomic, strong) NSArray<SDPexWrapper *> *overriddenPex;
@end
@implementation SDResolvedScript
@end

// ---- Main diagnostics implementation --------------------------------------------------------

@implementation FNVSaveDiagnostics

+ (NSURL *)savesDirectoryForGameRoot:(NSURL *)gameRoot
                             userDir:(NSURL *)userDir
                     modsStorageRoot:(NSURL *)modsStorageRoot
                         profileName:(NSString *)profileName
                profileSpecificSaves:(BOOL)profileSpecificSaves {
    (void)gameRoot;
    const char *envSaves = getenv("FNV_SAVES_DIR");
    if (envSaves && envSaves[0]) {
        return [NSURL fileURLWithPath:@(envSaves) isDirectory:YES];
    }
    if (profileSpecificSaves && modsStorageRoot.path.length && profileName.length) {
        NSString *pSaves = [[modsStorageRoot.path stringByAppendingPathComponent:@"profiles"]
                            stringByAppendingPathComponent:
                            [profileName stringByAppendingPathComponent:@"Saves"]];
        return [NSURL fileURLWithPath:pSaves isDirectory:YES];
    }
    NSString *u = userDir.path;
    if (!u.length) {
        const char *envUser = getenv("SKYRIM_USER_DIR");
        if (!envUser || !envUser[0]) envUser = getenv("FNV_USER_DIR");
        if (envUser && envUser[0]) {
            u = @(envUser);
        } else {
            u = [@"~/Library/Application Support/Skyrim/UserDocuments" stringByExpandingTildeInPath];
        }
    }
    return [NSURL fileURLWithPath:[u stringByAppendingPathComponent:@"My Games/Skyrim/Saves"]
                      isDirectory:YES];
}

+ (FNVSaveMetadata *)readSaveMetadataAtURL:(NSURL *)essURL {
    FNVSaveMetadata *m = [[FNVSaveMetadata alloc] init];
    m.fileURL = essURL;
    m.filename = essURL.lastPathComponent ?: @"";
    if (!essURL.isFileURL || !SDFileExists(essURL.path)) {
        m.parseError = @"Save file does not exist.";
        return m;
    }

    NSDictionary *attrs = [NSFileManager.defaultManager attributesOfItemAtPath:essURL.path error:NULL];
    m.fileSize = [attrs[NSFileSize] unsignedLongLongValue];
    m.modifiedDate = attrs[NSFileModificationDate];

    NSString *base = [essURL.path stringByDeletingPathExtension];
    NSString *macbethSidecar = [base stringByAppendingPathExtension:@"macbeth-skse"];
    NSString *winSidecar = [base stringByAppendingPathExtension:@"skse"];
    if (SDFileExists(macbethSidecar)) {
        m.hasMacBethSidecar = YES;
        m.sidecarURL = [NSURL fileURLWithPath:macbethSidecar];
        SkyrimSidecarData sc;
        if (skyrim_sidecar_read(macbethSidecar.fileSystemRepresentation, &sc)) {
            m.sidecarVersion = sc.version;
            skyrim_sidecar_free(&sc);
        }
    }
    m.hasWindowsSkseSidecar = SDFileExists(winSidecar);

    SkyrimSaveHeader hdr;
    SkyrimSaveError err;
    memset(&err, 0, sizeof err);
    if (skyrim_save_read_header(essURL.path.fileSystemRepresentation, &hdr, &err)) {
        m.supportedFormat = YES;
        m.saveVersion = hdr.save_version;
        m.saveNumber = hdr.save_number;
        m.characterName = SDReadStringC(hdr.player_name);
        m.characterLevel = hdr.player_level;
        m.location = SDReadStringC(hdr.player_location);
        m.gameDate = SDReadStringC(hdr.game_date);
        m.formVersion = hdr.form_version;
        m.pluginCount = hdr.plugin_count;
        m.screenshotWidth = hdr.screenshot_width;
        m.screenshotHeight = hdr.screenshot_height;
        m.screenshotOffset = hdr.screenshot_offset;
        m.screenshotSize = hdr.screenshot_size;
        skyrim_save_free_header(&hdr);
    } else {
        m.supportedFormat = (err.code != SKYRIM_SAVE_ERR_UNSUPPORTED_VERSION &&
                             err.code != SKYRIM_SAVE_ERR_INVALID_MAGIC);
        m.saveVersion = hdr.save_version;
        m.parseError = SDReadStringC(err.message);
        skyrim_save_free_header(&hdr);
    }
    return m;
}

+ (NSArray<FNVSaveMetadata *> *)discoverSavesInDirectory:(NSURL *)savesDir {
    if (!savesDir.path.length || !SDIsDirectory(savesDir.path)) return @[];
    NSArray<NSString *> *items = [NSFileManager.defaultManager contentsOfDirectoryAtPath:savesDir.path error:NULL];
    NSMutableArray<FNVSaveMetadata *> *out = [NSMutableArray array];
    for (NSString *leaf in items) {
        if ([leaf hasPrefix:@"."]) continue;
        if ([leaf.pathExtension caseInsensitiveCompare:@"ess"] != NSOrderedSame) continue;
        NSString *lower = leaf.lowercaseString;
        if ([lower hasSuffix:@".ess.tmp"] || [lower hasSuffix:@".ess.bak"]) continue;
        NSString *full = [savesDir.path stringByAppendingPathComponent:leaf];
        if (!SDFileExists(full)) continue;
        [out addObject:[self readSaveMetadataAtURL:[NSURL fileURLWithPath:full]]];
    }
    [out sortUsingComparator:^NSComparisonResult(FNVSaveMetadata *a, FNVSaveMetadata *b) {
        NSDate *da = a.modifiedDate ?: NSDate.distantPast;
        NSDate *db = b.modifiedDate ?: NSDate.distantPast;
        NSComparisonResult r = [db compare:da];
        return r != NSOrderedSame ? r : [a.filename compare:b.filename];
    }];
    return out;
}

+ (NSData *)readScreenshotRGBDataAtURL:(NSURL *)essURL
                              metadata:(FNVSaveMetadata *)metadata {
    if (!essURL.path.length || !metadata || metadata.screenshotWidth == 0 ||
        metadata.screenshotHeight == 0 || metadata.screenshotSize == 0) {
        return nil;
    }
    SkyrimSaveHeader hdr;
    memset(&hdr, 0, sizeof hdr);
    hdr.screenshot_width = (uint32_t)metadata.screenshotWidth;
    hdr.screenshot_height = (uint32_t)metadata.screenshotHeight;
    hdr.screenshot_offset = metadata.screenshotOffset;
    hdr.screenshot_size = metadata.screenshotSize;
    uint8_t *rgb = NULL;
    size_t len = 0;
    if (!skyrim_save_read_screenshot(essURL.path.fileSystemRepresentation, &hdr, &rgb, &len, NULL)) {
        return nil;
    }
    return [NSData dataWithBytesNoCopy:rgb length:len freeWhenDone:YES];
}

+ (FNVSaveProfileSnapshot *)buildProfileSnapshotWithGameRoot:(NSURL *)gameRoot
                                                     userDir:(NSURL *)userDir
                                             modsStorageRoot:(NSURL *)modsStorageRoot
                                                 profileName:(NSString *)profileName
                                                 skseEnabled:(BOOL)skseEnabled
                                              skseScriptsDir:(NSString *)skseScriptsDir {
    FNVSaveProfileSnapshot *snap = [[FNVSaveProfileSnapshot alloc] init];
    NSFileManager *fm = NSFileManager.defaultManager;
    snap.gameRoot = gameRoot;
    snap.userDir = userDir;
    snap.modsStorageRoot = modsStorageRoot;

    NSString *storage = modsStorageRoot.path ?: @"";
    NSString *active = profileName;
    if (!active.length && storage.length) {
        NSString *ap = [NSString stringWithContentsOfFile:[storage stringByAppendingPathComponent:@"active_profile.txt"]
                                                 encoding:NSUTF8StringEncoding error:NULL];
        active = [ap stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    }
    if (!active.length) active = @"Default";
    snap.profileName = active;

    NSString *profileDir = [[storage stringByAppendingPathComponent:@"profiles"] stringByAppendingPathComponent:active];
    NSString *modsRoot = [storage stringByAppendingPathComponent:@"mods"];
    NSString *overwriteDir = [storage stringByAppendingPathComponent:@"overwrite"];
    NSString *dataDir = [gameRoot.path stringByAppendingPathComponent:@"Data"];

    NSDictionary *modlist = @{};
    NSData *mlData = [NSData dataWithContentsOfFile:[profileDir stringByAppendingPathComponent:@"modlist.json"]];
    if (mlData) {
        id parsed = [NSJSONSerialization JSONObjectWithData:mlData options:0 error:NULL];
        if ([parsed isKindOfClass:NSDictionary.class]) modlist = parsed;
    }
    snap.profileSpecificSaves = [modlist[@"profileSpecificSaves"] boolValue];
    snap.profileSpecificIni = [modlist[@"profileSpecificIni"] boolValue];

    NSMutableArray<NSDictionary *> *enabledMods = [NSMutableArray array];
    NSMutableArray<NSDictionary *> *disabledMods = [NSMutableArray array];
    NSArray *rawMods = [modlist[@"mods"] isKindOfClass:NSArray.class] ? modlist[@"mods"] : @[];
    for (NSDictionary *item in rawMods) {
        if (![item isKindOfClass:NSDictionary.class]) continue;
        if ([item[@"separator"] boolValue]) continue;
        NSString *mid = [item[@"id"] isKindOfClass:NSString.class] ? item[@"id"] : @"";
        if (!mid.length) continue;
        NSString *mname = ([item[@"name"] isKindOfClass:NSString.class] && [item[@"name"] length]) ? item[@"name"] : mid;
        NSString *mpath = [modsRoot stringByAppendingPathComponent:mid];
        if (!SDIsDirectory(mpath)) continue;
        BOOL en = item[@"enabled"] ? [item[@"enabled"] boolValue] : YES;
        NSDictionary *rec = @{@"id": mid, @"name": mname, @"path": mpath};
        if (en) [enabledMods addObject:rec];
        else [disabledMods addObject:rec];
    }
    snap.enabledMods = enabledMods;
    snap.disabledMods = disabledMods;

    // Validate SKSE scripts directory (only mounted if SKSE is enabled and manifest checks pass).
    snap.skseEnabled = skseEnabled;
    snap.skseScriptsDir = skseScriptsDir ?: @"";
    snap.skseScriptsValid = NO;
#ifdef WITH_SKSE
    if (skseEnabled && snap.skseScriptsDir.length) {
        char err[256] = {0};
        snap.skseScriptsValid = skse_validate_scripts_dir(snap.skseScriptsDir.fileSystemRepresentation, err, sizeof err) ? YES : NO;
    }
#endif

    // Discover plugins across Data/ -> enabled mods (ascending) -> overwrite/.
    NSMutableDictionary<NSString *, NSString *> *pluginPathByKey = [NSMutableDictionary dictionary];
    NSMutableDictionary<NSString *, NSString *> *pluginOriginByKey = [NSMutableDictionary dictionary];
    NSMutableDictionary<NSString *, NSString *> *pluginNameByKey = [NSMutableDictionary dictionary];
    NSMutableDictionary<NSString *, NSString *> *disabledOriginByKey = [NSMutableDictionary dictionary];

    void (^scanPluginsInDir)(NSString *, NSString *, BOOL) = ^(NSString *dir, NSString *origin, BOOL activeLayer) {
        if (!SDIsDirectory(dir)) return;
        for (NSString *leaf in [fm contentsOfDirectoryAtPath:dir error:NULL]) {
            if (SDIsHiddenFileName(leaf)) {
                NSString *base = [leaf stringByDeletingPathExtension];
                NSString *ext = base.pathExtension.lowercaseString;
                if ([ext isEqualToString:@"esm"] || [ext isEqualToString:@"esp"]) {
                    NSString *k = base.lowercaseString;
                    if (!disabledOriginByKey[k]) {
                        disabledOriginByKey[k] = [NSString stringWithFormat:@"Hidden (.mohidden) in %@", origin];
                    }
                }
                continue;
            }
            NSString *ext = leaf.pathExtension.lowercaseString;
            if (![ext isEqualToString:@"esm"] && ![ext isEqualToString:@"esp"]) continue;
            NSString *full = [dir stringByAppendingPathComponent:leaf];
            if (SDIsDirectory(full)) continue;
            NSString *k = leaf.lowercaseString;
            if (activeLayer) {
                pluginPathByKey[k] = full;
                pluginOriginByKey[k] = origin;
                pluginNameByKey[k] = leaf;
            } else if (!disabledOriginByKey[k]) {
                disabledOriginByKey[k] = [NSString stringWithFormat:@"Disabled mod: %@", origin];
            }
        }
    };

    scanPluginsInDir(dataDir, @"Base Game", YES);
    for (NSDictionary *m in enabledMods) scanPluginsInDir(m[@"path"], m[@"name"], YES);
    scanPluginsInDir(overwriteDir, @"Overwrite", YES);
    for (NSDictionary *m in disabledMods) scanPluginsInDir(m[@"path"], m[@"name"], NO);

    // Enabled plugin load order.
    NSString *profilePlugins = [profileDir stringByAppendingPathComponent:@"plugins.txt"];
    NSString *fallbackPlugins = [userDir.path stringByAppendingPathComponent:@"LocalAppData/Skyrim/plugins.txt"];
    NSString *pluginListPath = SDFileExists(profilePlugins) ? profilePlugins : fallbackPlugins;

    NSMutableArray<NSString *> *enabledPlugins = [NSMutableArray array];
    NSMutableSet<NSString *> *seen = [NSMutableSet set];
    NSString *masterName = pluginNameByKey[@"skyrim.esm"] ?: @"Skyrim.esm";
    if (pluginPathByKey[@"skyrim.esm"]) {
        [enabledPlugins addObject:masterName];
        [seen addObject:@"skyrim.esm"];
    }
    for (NSString *name in SDReadPluginsTxt(pluginListPath)) {
        NSString *k = name.lowercaseString;
        if ([seen containsObject:k]) continue;
        [seen addObject:k];
        if (pluginPathByKey[k]) [enabledPlugins addObject:pluginNameByKey[k] ?: name];
        else [enabledPlugins addObject:name];
    }

    NSMutableArray<NSString *> *disabledPlugins = [NSMutableArray array];
    for (NSString *k in pluginNameByKey) {
        if (![seen containsObject:k]) {
            [disabledPlugins addObject:pluginNameByKey[k]];
            disabledOriginByKey[k] = [NSString stringWithFormat:@"Installed but disabled (%@)", pluginOriginByKey[k]];
        }
    }
    [disabledPlugins sortUsingSelector:@selector(localizedCaseInsensitiveCompare:)];

    NSMutableDictionary<NSString *, NSArray<NSString *> *> *masters = [NSMutableDictionary dictionary];
    for (NSString *p in enabledPlugins) {
        NSString *k = p.lowercaseString;
        NSString *pp = pluginPathByKey[k];
        if (pp.length) masters[k] = SDReadPluginMasters(pp);
    }

    snap.enabledPlugins = enabledPlugins;
    snap.disabledPlugins = disabledPlugins;
    snap.pluginOrigins = pluginOriginByKey;
    snap.pluginPaths = pluginPathByKey;
    snap.pluginMasters = masters;
    snap.disabledPluginOrigins = disabledOriginByKey;

    // Resolve INI for official BSAs.
    NSString *iniPath = snap.profileSpecificIni
        ? [profileDir stringByAppendingPathComponent:@"ini/Skyrim.ini"]
        : [userDir.path stringByAppendingPathComponent:@"My Games/Skyrim/Skyrim.ini"];
    snap.officialBSAs = SDReadOfficialBSAsFromIni(iniPath);

    // Build ordered VFS layer list for loose Scripts/ and BSA file resolution.
    NSMutableArray<NSDictionary *> *looseLayers = [NSMutableArray array];
    NSString *dataScripts = SDFindChildCaseInsensitive(dataDir, @"Scripts");
    if (dataScripts) [looseLayers addObject:@{@"path": dataScripts, @"origin": @"Base Game"}];
    if (snap.skseScriptsValid) {
        NSString *skseScripts = SDFindChildCaseInsensitive(snap.skseScriptsDir, @"scripts");
        if (skseScripts) [looseLayers addObject:@{@"path": skseScripts, @"origin": @"SKSE 1.7.3 (MacBeth)"}];
    }
    for (NSDictionary *m in enabledMods) {
        NSString *sdir = SDFindChildCaseInsensitive(m[@"path"], @"Scripts");
        if (sdir) [looseLayers addObject:@{@"path": sdir, @"origin": m[@"name"]}];
    }
    NSString *owScripts = SDFindChildCaseInsensitive(overwriteDir, @"Scripts");
    if (owScripts) [looseLayers addObject:@{@"path": owScripts, @"origin": @"Overwrite"}];
    snap.looseLayers = looseLayers;

    // Resolve active BSAs by VFS precedence: official BSAs first, then plugin-associated BSAs
    // in enabled plugin load order.
    NSMutableDictionary<NSString *, NSDictionary *> *vfsBsaByKey = [NSMutableDictionary dictionary];
    void (^scanBsaLayer)(NSString *, NSString *) = ^(NSString *dir, NSString *origin) {
        if (!SDIsDirectory(dir)) return;
        for (NSString *leaf in [fm contentsOfDirectoryAtPath:dir error:NULL]) {
            if (SDIsHiddenFileName(leaf)) continue;
            if ([leaf.pathExtension caseInsensitiveCompare:@"bsa"] != NSOrderedSame) continue;
            NSString *full = [dir stringByAppendingPathComponent:leaf];
            if (SDIsDirectory(full)) continue;
            vfsBsaByKey[leaf.lowercaseString] = @{@"path": full, @"name": leaf, @"origin": origin};
        }
    };
    scanBsaLayer(dataDir, @"Base Game");
    for (NSDictionary *m in enabledMods) scanBsaLayer(m[@"path"], m[@"name"]);
    scanBsaLayer(overwriteDir, @"Overwrite");

    NSMutableArray<NSDictionary *> *activeBSAs = [NSMutableArray array];
    NSMutableSet<NSString *> *mountedBsaKeys = [NSMutableSet set];
    for (NSString *name in snap.officialBSAs) {
        NSString *k = name.lowercaseString;
        NSDictionary *rec = vfsBsaByKey[k];
        if (rec && ![mountedBsaKeys containsObject:k]) {
            [mountedBsaKeys addObject:k];
            [activeBSAs addObject:@{@"path": rec[@"path"], @"name": rec[@"name"],
                                    @"origin": rec[@"origin"], @"plugin": @"Skyrim.esm",
                                    @"uncertain": @NO}];
        }
    }
    for (NSString *plugin in enabledPlugins) {
        NSString *stem = [plugin stringByDeletingPathExtension].lowercaseString;
        NSString *exactKey = [stem stringByAppendingString:@".bsa"];
        NSString *prefix = [stem stringByAppendingString:@" - "];
        NSDictionary *exact = vfsBsaByKey[exactKey];
        if (exact && ![mountedBsaKeys containsObject:exactKey]) {
            [mountedBsaKeys addObject:exactKey];
            [activeBSAs addObject:@{@"path": exact[@"path"], @"name": exact[@"name"],
                                    @"origin": exact[@"origin"], @"plugin": plugin,
                                    @"uncertain": @NO}];
        }
        NSMutableArray<NSString *> *extras = [NSMutableArray array];
        for (NSString *k in vfsBsaByKey) {
            if (![mountedBsaKeys containsObject:k] && [k hasPrefix:prefix]) {
                [extras addObject:k];
            }
        }
        [extras sortUsingSelector:@selector(compare:)];
        BOOL uncertain = (extras.count > 1);
        for (NSString *k in extras) {
            NSDictionary *rec = vfsBsaByKey[k];
            [mountedBsaKeys addObject:k];
            [activeBSAs addObject:@{@"path": rec[@"path"], @"name": rec[@"name"],
                                    @"origin": rec[@"origin"], @"plugin": plugin,
                                    @"uncertain": @(uncertain)}];
        }
    }
    snap.activeBSAs = activeBSAs;

    // Inactive providers (used lazily only for scripts missing from active inventory).
    NSMutableArray<NSDictionary *> *inactiveBSAs = [NSMutableArray array];
    NSMutableArray<NSDictionary *> *inactiveLoose = [NSMutableArray array];
    for (NSDictionary *m in disabledMods) {
        NSString *mpath = m[@"path"];
        NSString *mname = m[@"name"];
        for (NSString *leaf in [fm contentsOfDirectoryAtPath:mpath error:NULL]) {
            if ([leaf.pathExtension caseInsensitiveCompare:@"bsa"] == NSOrderedSame) {
                [inactiveBSAs addObject:@{@"path": [mpath stringByAppendingPathComponent:leaf],
                                          @"name": leaf, @"origin": mname}];
            }
        }
        NSString *sdir = SDFindChildCaseInsensitive(mpath, @"Scripts");
        if (sdir) [inactiveLoose addObject:@{@"path": sdir, @"origin": mname}];
    }
    snap.inactiveBSAs = inactiveBSAs;
    snap.inactiveLooseLayers = inactiveLoose;

    // Compute profile fingerprint for cache invalidation.
    NSMutableString *fpSrc = [NSMutableString stringWithFormat:@"v%ld|%@|%d|%@|",
                              (long)kFNVSaveDiagSchemaVersion, active,
                              snap.skseScriptsValid ? 1 : 0, snap.skseScriptsDir];
    for (NSString *p in enabledPlugins) [fpSrc appendFormat:@"P:%@|", p];
    for (NSDictionary *m in enabledMods) [fpSrc appendFormat:@"M:%@|", m[@"id"]];
    for (NSDictionary *b in activeBSAs) [fpSrc appendFormat:@"B:%@|", b[@"path"]];
    for (NSDictionary *l in looseLayers) [fpSrc appendFormat:@"L:%@|", l[@"path"]];
    NSData *fpData = [fpSrc dataUsingEncoding:NSUTF8StringEncoding];
    unsigned char sha[CC_SHA256_DIGEST_LENGTH];
    CC_SHA256(fpData.bytes, (CC_LONG)fpData.length, sha);
    NSMutableString *hex = [NSMutableString stringWithCapacity:CC_SHA256_DIGEST_LENGTH * 2];
    for (int i = 0; i < 16; i++) [hex appendFormat:@"%02x", sha[i]];
    snap.fingerprint = hex;
    return snap;
}

// ---- Script resolution & inheritance helpers ------------------------------------------------

static SDResolvedScript *SDResolveScript(NSString *scriptName,
                                         FNVSaveProfileSnapshot *snap,
                                         FNVSaveInventoryCache *cache,
                                         NSMutableDictionary<NSString *, NSString *> *looseIndex,
                                         NSMutableDictionary<NSString *, NSMutableArray<NSDictionary *> *> *looseAllByKey,
                                         FNVSaveAnalysisMetrics *metrics) {
    NSString *key = scriptName.lowercaseString;
    if (!key.length) return nil;

    SDResolvedScript *res = [[SDResolvedScript alloc] init];
    res.scriptKey = key;
    NSMutableArray<NSString *> *others = [NSMutableArray array];
    NSMutableArray<SDPexWrapper *> *overridden = [NSMutableArray array];

    // Check loose files first (highest priority wins).
    NSArray<NSDictionary *> *looseHits = looseAllByKey[key];
    if (looseHits.count > 0) {
        NSDictionary *winner = looseHits.lastObject; // ascending priority -> last wins
        res.isLoose = YES;
        res.winningPath = winner[@"path"];
        res.winningProvider = winner[@"origin"];
        res.pex = [cache pexFromLoosePath:winner[@"path"] metrics:metrics];
        for (NSInteger i = (NSInteger)looseHits.count - 2; i >= 0; i--) {
            NSDictionary *o = looseHits[(NSUInteger)i];
            [others addObject:[NSString stringWithFormat:@"%@ (loose)", o[@"origin"]]];
            SDPexWrapper *op = [cache pexFromLoosePath:o[@"path"] metrics:metrics];
            if (op && op->valid) [overridden addObject:op];
        }
    }

    // Also inspect active BSAs (in reverse precedence order if loose already won, to record overrides).
    for (NSInteger i = (NSInteger)snap.activeBSAs.count - 1; i >= 0; i--) {
        NSDictionary *binfo = snap.activeBSAs[(NSUInteger)i];
        NSString *bpath = binfo[@"path"];
        SDBsaWrapper *bsa = [cache bsaForPath:bpath metrics:metrics];
        if (!bsa) continue;
        int eidx = skyrim_bsa_find_script(&bsa->index, key.UTF8String);
        if (eidx < 0) continue;
        NSString *label = [NSString stringWithFormat:@"%@ (%@)", binfo[@"origin"], binfo[@"name"]];
        SDPexWrapper *pw = [cache pexFromBsa:bsa bsaPath:bpath entryIndex:eidx metrics:metrics];
        if (!res.pex) {
            res.winningPath = [NSString stringWithFormat:@"%@#scripts/%@.pex", bpath, key];
            res.winningProvider = label;
            res.isLoose = NO;
            res.precedenceUncertain = [binfo[@"uncertain"] boolValue];
            res.pex = pw;
        } else {
            [others addObject:label];
            if (pw && pw->valid) [overridden addObject:pw];
        }
    }
    (void)looseIndex;

    if (!res.pex) return nil;
    res.otherProviders = others;
    res.overriddenPex = overridden;
    return res;
}

static NSString *SDFindInactiveProvider(NSString *scriptKey,
                                        FNVSaveProfileSnapshot *snap,
                                        FNVSaveInventoryCache *cache,
                                        FNVSaveAnalysisMetrics *metrics) {
    NSFileManager *fm = NSFileManager.defaultManager;
    // Check .mohidden scripts in enabled loose layers.
    for (NSDictionary *layer in snap.looseLayers) {
        NSString *dir = layer[@"path"];
        NSString *target = [scriptKey stringByAppendingString:@".pex.mohidden"];
        for (NSString *leaf in [fm contentsOfDirectoryAtPath:dir error:NULL]) {
            if ([leaf caseInsensitiveCompare:target] == NSOrderedSame) {
                return [NSString stringWithFormat:@"Hidden (.mohidden) in %@", layer[@"origin"]];
            }
        }
    }
    // Check disabled mods' loose Scripts/.
    for (NSDictionary *layer in snap.inactiveLooseLayers) {
        NSString *dir = layer[@"path"];
        NSString *target = [scriptKey stringByAppendingString:@".pex"];
        for (NSString *leaf in [fm contentsOfDirectoryAtPath:dir error:NULL]) {
            if ([leaf caseInsensitiveCompare:target] == NSOrderedSame) {
                return [NSString stringWithFormat:@"Disabled mod: %@ (loose)", layer[@"origin"]];
            }
        }
    }
    // Check disabled mods' BSAs.
    for (NSDictionary *binfo in snap.inactiveBSAs) {
        SDBsaWrapper *bsa = [cache bsaForPath:binfo[@"path"] metrics:metrics];
        if (!bsa) continue;
        if (skyrim_bsa_find_script(&bsa->index, scriptKey.UTF8String) >= 0) {
            return [NSString stringWithFormat:@"Disabled mod: %@ (%@)", binfo[@"origin"], binfo[@"name"]];
        }
    }
    return nil;
}

static BOOL SDIsSubtypeOf(NSString *subLower,
                          NSString *superLower,
                          NSMutableDictionary<NSString *, SDResolvedScript *> *resolved,
                          FNVSaveProfileSnapshot *snap,
                          FNVSaveInventoryCache *cache,
                          NSMutableDictionary<NSString *, NSString *> *looseIndex,
                          NSMutableDictionary<NSString *, NSMutableArray<NSDictionary *> *> *looseAllByKey,
                          FNVSaveAnalysisMetrics *metrics) {
    if (!subLower.length || !superLower.length) return NO;
    if ([subLower isEqualToString:superLower]) return YES;
    NSDictionary<NSString *, NSString *> *vanilla = SDVanillaClassParents();
    NSMutableSet<NSString *> *visited = [NSMutableSet set];
    NSString *cur = subLower;
    for (int depth = 0; depth < 32 && cur.length; depth++) {
        if ([visited containsObject:cur]) return NO;
        [visited addObject:cur];
        NSString *parent = vanilla[cur];
        if (parent == nil) {
            SDResolvedScript *rs = resolved[cur];
            if (!rs) {
                rs = SDResolveScript(cur, snap, cache, looseIndex, looseAllByKey, metrics);
                if (rs) resolved[cur] = rs;
            }
            if (rs && rs.pex && rs.pex->valid && rs.pex->meta.parent_name) {
                parent = SDReadStringC(rs.pex->meta.parent_name);
            }
        }
        NSString *parentLower = parent.lowercaseString;
        if (!parentLower.length) return NO;
        if ([parentLower isEqualToString:superLower]) return YES;
        cur = parentLower;
    }
    return NO;
}

static const SkyrimPexVar *SDFindVarInChain(NSString *scriptKey,
                                            NSString *varName,
                                            NSMutableDictionary<NSString *, SDResolvedScript *> *resolved,
                                            FNVSaveProfileSnapshot *snap,
                                            FNVSaveInventoryCache *cache,
                                            NSMutableDictionary<NSString *, NSString *> *looseIndex,
                                            NSMutableDictionary<NSString *, NSMutableArray<NSDictionary *> *> *looseAllByKey,
                                            FNVSaveAnalysisMetrics *metrics,
                                            SDResolvedScript **outOwner) {
    NSMutableSet<NSString *> *visited = [NSMutableSet set];
    NSString *cur = scriptKey.lowercaseString;
    for (int depth = 0; depth < 32 && cur.length; depth++) {
        if ([visited containsObject:cur]) break;
        [visited addObject:cur];
        SDResolvedScript *rs = resolved[cur];
        if (!rs) {
            rs = SDResolveScript(cur, snap, cache, looseIndex, looseAllByKey, metrics);
            if (rs) resolved[cur] = rs;
        }
        if (!rs || !rs.pex || !rs.pex->valid) break;
        const SkyrimPexVar *v = skyrim_pex_find_var(&rs.pex->meta, varName.UTF8String);
        if (v) {
            if (outOwner) *outOwner = rs;
            return v;
        }
        NSString *p = SDReadStringC(rs.pex->meta.parent_name).lowercaseString;
        if (!p.length || SDIsBuiltInOrNativeClass(p)) break;
        cur = p;
    }
    return NULL;
}

static const SkyrimPexFunc *SDFindFuncInChain(NSString *scriptKey,
                                              NSString *stateName,
                                              NSString *funcName,
                                              NSMutableDictionary<NSString *, SDResolvedScript *> *resolved,
                                              FNVSaveProfileSnapshot *snap,
                                              FNVSaveInventoryCache *cache,
                                              NSMutableDictionary<NSString *, NSString *> *looseIndex,
                                              NSMutableDictionary<NSString *, NSMutableArray<NSDictionary *> *> *looseAllByKey,
                                              FNVSaveAnalysisMetrics *metrics,
                                              BOOL *outStateExists,
                                              BOOL *outAnyClassMissing) {
    NSMutableSet<NSString *> *visited = [NSMutableSet set];
    NSString *cur = scriptKey.lowercaseString;
    if (outStateExists) *outStateExists = (stateName.length == 0);
    if (outAnyClassMissing) *outAnyClassMissing = NO;

    for (int depth = 0; depth < 32 && cur.length; depth++) {
        if ([visited containsObject:cur]) break;
        [visited addObject:cur];
        SDResolvedScript *rs = resolved[cur];
        if (!rs) {
            rs = SDResolveScript(cur, snap, cache, looseIndex, looseAllByKey, metrics);
            if (rs) resolved[cur] = rs;
        }
        if (!rs || !rs.pex || !rs.pex->valid) {
            if (depth == 0 && outAnyClassMissing) *outAnyClassMissing = YES;
            break;
        }
        if (stateName.length && skyrim_pex_find_state(&rs.pex->meta, stateName.UTF8String) != NULL) {
            if (outStateExists) *outStateExists = YES;
        }
        const SkyrimPexFunc *f = skyrim_pex_find_func(&rs.pex->meta, stateName.UTF8String, funcName.UTF8String);
        if (f) return f;
        NSString *p = SDReadStringC(rs.pex->meta.parent_name).lowercaseString;
        if (!p.length || SDIsBuiltInOrNativeClass(p)) break;
        cur = p;
    }
    return NULL;
}

// ---- Core analysis --------------------------------------------------------------------------

+ (FNVSaveDiagnosticReport *)analyzeSaveAtURL:(NSURL *)essURL
                              profileSnapshot:(FNVSaveProfileSnapshot *)snapshot
                                        cache:(FNVSaveInventoryCache *)cache
                                  isCancelled:(BOOL (^)(void))cancelBlock {
    double t0 = SDNowMs();
    FNVSaveDiagnosticReport *report = [[FNVSaveDiagnosticReport alloc] init];
    FNVSaveInventoryCache *useCache = cache ?: [[FNVSaveInventoryCache alloc] init];
    if (snapshot.fingerprint) [useCache invalidateIfFingerprintDiffers:snapshot.fingerprint];

    FNVSaveMetadata *meta = [self readSaveMetadataAtURL:essURL];
    report.metadata = meta;
    report.profileName = snapshot.profileName ?: @"Default";
    report.activePluginCount = snapshot.enabledPlugins.count;

    NSMutableArray<FNVSaveDiagnosticIssue *> *issues = [NSMutableArray array];
    NSMutableArray<FNVSavePluginComparison *> *pluginRows = [NSMutableArray array];
    NSMutableArray<FNVSaveScriptComparison *> *scriptRows = [NSMutableArray array];
    NSMutableArray<FNVSaveVariableComparison *> *varRows = [NSMutableArray array];
    NSMutableArray<FNVSaveStackComparison *> *stackRows = [NSMutableArray array];

    if (cancelBlock && cancelBlock()) {
        report.overallStatus = FNVSaveAnalysisStatusIncompleteAnalysis;
        report.completenessNote = @"Analysis cancelled.";
        return report;
    }

    SkyrimSaveData save;
    int fullOK = skyrim_save_read_full(essURL.path.fileSystemRepresentation, &save);
    if (!fullOK && !save.error.partial_usable) {
        report.supportedFormat = (save.error.code != SKYRIM_SAVE_ERR_UNSUPPORTED_VERSION &&
                                  save.error.code != SKYRIM_SAVE_ERR_INVALID_MAGIC);
        report.analysisComplete = NO;
        report.overallStatus = report.supportedFormat
            ? FNVSaveAnalysisStatusFailedToParse
            : FNVSaveAnalysisStatusUnsupportedFormat;
        report.completenessNote = SDReadStringC(save.error.message);

        FNVSaveDiagnosticIssue *pi = [[FNVSaveDiagnosticIssue alloc] init];
        pi.issueId = @"parser.fatal";
        pi.category = FNVSaveDiagnosticCategoryParser;
        pi.severity = FNVSaveDiagnosticSeverityCritical;
        pi.confidence = FNVSaveDiagnosticConfidenceConfirmed;
        pi.title = report.supportedFormat ? @"Failed to parse save file" : @"Unsupported save format";
        pi.explanation = report.completenessNote;
        pi.recommendedAction = report.supportedFormat
            ? @"Verify the .ess file is not truncated or corrupted."
            : @"Use a Skyrim Classic / Legendary Edition (1.9.32, save version 9) save file.";
        pi.technicalEvidence = [NSString stringWithFormat:@"section=%s offset=0x%llx code=%d",
                                save.error.section, (unsigned long long)save.error.offset, (int)save.error.code];
        [issues addObject:pi];
        skyrim_save_free(&save);
        report.issues = issues;
        report.uniqueIssuesCount = issues.count;
        report.totalOccurrencesCount = issues.count;
        report.metrics.elapsedMs = SDNowMs() - t0;
        report.metrics.residentMemoryBytes = SDResidentMemoryBytes();
        return report;
    }

    report.supportedFormat = YES;
    report.analysisComplete = (fullOK != 0);
    if (!fullOK && save.error.message[0]) {
        report.completenessNote = SDReadStringC(save.error.message);
        FNVSaveDiagnosticIssue *pi = [[FNVSaveDiagnosticIssue alloc] init];
        pi.issueId = @"parser.partial";
        pi.category = FNVSaveDiagnosticCategoryParser;
        pi.severity = FNVSaveDiagnosticSeverityWarning;
        pi.confidence = FNVSaveDiagnosticConfidenceConfirmed;
        pi.title = @"Partial save analysis";
        pi.explanation = report.completenessNote;
        pi.recommendedAction = @"Earlier sections remain usable; treat missing downstream checks as incomplete.";
        pi.technicalEvidence = [NSString stringWithFormat:@"section=%s offset=0x%llx",
                                save.error.section, (unsigned long long)save.error.offset];
        [issues addObject:pi];
    }

    // ---- Phase D: Plugin compatibility analysis --------------------------------------------
    NSMutableDictionary<NSString *, NSNumber *> *activeIdxByKey = [NSMutableDictionary dictionary];
    for (NSUInteger i = 0; i < snapshot.enabledPlugins.count; i++) {
        activeIdxByKey[snapshot.enabledPlugins[i].lowercaseString] = @(i);
    }
    NSMutableSet<NSString *> *savedPluginKeys = [NSMutableSet set];
    NSMutableSet<NSString *> *missingPluginKeys = [NSMutableSet set];

    for (uint32_t i = 0; i < save.header.plugin_count; i++) {
        NSString *pname = SDReadStringC(save.header.plugins[i]);
        NSString *key = pname.lowercaseString;
        [savedPluginKeys addObject:key];
        NSNumber *curIdxNum = activeIdxByKey[key];
        FNVSavePluginComparison *row = [[FNVSavePluginComparison alloc] init];
        row.pluginName = pname;
        row.savedIndex = (NSInteger)i;
        row.currentIndex = curIdxNum ? curIdxNum.integerValue : -1;

        if (!curIdxNum) {
            [missingPluginKeys addObject:key];
            report.missingPluginsCount++;
            BOOL isOfficial = SDIsOfficialSkyrimPlugin(pname);
            NSString *originReason = snapshot.disabledPluginOrigins[key];
            row.origin = originReason ?: @"Not installed";
            row.status = isOfficial ? (([key isEqualToString:@"skyrim.esm"]) ? @"Missing" : @"Missing DLC")
                                    : (originReason ? @"Disabled" : @"Missing");
            row.severity = isOfficial ? FNVSaveDiagnosticSeverityCritical : FNVSaveDiagnosticSeverityHigh;
            row.recommendation = isOfficial
                ? @"Restore the missing official game master or DLC file before loading this save."
                : (originReason ? @"Re-enable the plugin or its providing mod in the current profile."
                                : @"Restore the missing mod from your local archive, or test in a separate save slot.");

            FNVSaveDiagnosticIssue *di = [[FNVSaveDiagnosticIssue alloc] init];
            di.issueId = [NSString stringWithFormat:@"plugin.missing.%@", key];
            di.category = FNVSaveDiagnosticCategoryPlugin;
            di.severity = row.severity;
            di.confidence = FNVSaveDiagnosticConfidenceConfirmed;
            di.title = [NSString stringWithFormat:@"%@ plugin: %@", isOfficial ? @"Missing official" : (originReason ? @"Disabled" : @"Missing"), pname];
            di.explanation = [NSString stringWithFormat:@"Save references %@ at index 0x%02X, which is not active in profile '%@'.",
                              pname, i, report.profileName];
            di.affectedPlugin = pname;
            di.savedPluginIndex = (NSInteger)i;
            di.sourceProvider = row.origin;
            di.recommendedAction = row.recommendation;
            [issues addObject:di];
        } else if (curIdxNum.unsignedIntegerValue != i) {
            report.reorderedPluginsCount++;
            row.status = @"Reordered";
            row.origin = snapshot.pluginOrigins[key] ?: @"Active";
            row.severity = FNVSaveDiagnosticSeverityInfo;
            row.recommendation = @"Load order changed; Skyrim and MacBeth SKSE v2 sidecars remap by plugin name.";

            FNVSaveDiagnosticIssue *di = [[FNVSaveDiagnosticIssue alloc] init];
            di.issueId = [NSString stringWithFormat:@"plugin.reordered.%@", key];
            di.category = FNVSaveDiagnosticCategoryPlugin;
            di.severity = FNVSaveDiagnosticSeverityInfo;
            di.confidence = FNVSaveDiagnosticConfidenceConfirmed;
            di.title = [NSString stringWithFormat:@"Reordered plugin: %@", pname];
            di.explanation = [NSString stringWithFormat:@"%@ moved from save index 0x%02X to active index 0x%02lX.",
                              pname, i, (unsigned long)curIdxNum.unsignedIntegerValue];
            di.affectedPlugin = pname;
            di.savedPluginIndex = (NSInteger)i;
            di.currentPluginIndex = curIdxNum.integerValue;
            di.sourceProvider = row.origin;
            di.recommendedAction = row.recommendation;
            [issues addObject:di];
        } else {
            row.status = @"OK";
            row.origin = snapshot.pluginOrigins[key] ?: @"Active";
            row.severity = FNVSaveDiagnosticSeverityInfo;
            row.recommendation = @"No action needed.";
        }
        [pluginRows addObject:row];
    }

    // Added plugins (enabled now, absent from save).
    NSMutableSet<NSString *> *addedPluginKeys = [NSMutableSet set];
    for (NSUInteger i = 0; i < snapshot.enabledPlugins.count; i++) {
        NSString *pname = snapshot.enabledPlugins[i];
        NSString *key = pname.lowercaseString;
        if ([savedPluginKeys containsObject:key]) continue;
        [addedPluginKeys addObject:key];
        report.addedPluginsCount++;
        FNVSavePluginComparison *row = [[FNVSavePluginComparison alloc] init];
        row.pluginName = pname;
        row.savedIndex = -1;
        row.currentIndex = (NSInteger)i;
        row.status = @"Added";
        row.origin = snapshot.pluginOrigins[key] ?: @"Active";
        row.severity = FNVSaveDiagnosticSeverityInfo;
        row.recommendation = @"Verify the mod author supports installing on an existing save.";
        [pluginRows addObject:row];
    }

    // Missing master dependencies (grouped by missing master).
    NSMutableDictionary<NSString *, NSMutableArray<NSString *> *> *dependentsByMissingMaster = [NSMutableDictionary dictionary];
    for (NSString *p in snapshot.enabledPlugins) {
        NSArray<NSString *> *masters = snapshot.pluginMasters[p.lowercaseString];
        for (NSString *m in masters) {
            if (!activeIdxByKey[m.lowercaseString]) {
                NSMutableArray *deps = dependentsByMissingMaster[m];
                if (!deps) { deps = [NSMutableArray array]; dependentsByMissingMaster[m] = deps; }
                [deps addObject:p];
            }
        }
    }
    for (NSString *mm in [dependentsByMissingMaster.allKeys sortedArrayUsingSelector:@selector(compare:)]) {
        NSArray<NSString *> *deps = dependentsByMissingMaster[mm];
        FNVSaveDiagnosticIssue *di = [[FNVSaveDiagnosticIssue alloc] init];
        di.issueId = [NSString stringWithFormat:@"plugin.master.%@", mm.lowercaseString];
        di.category = FNVSaveDiagnosticCategoryPlugin;
        di.severity = FNVSaveDiagnosticSeverityCritical;
        di.confidence = FNVSaveDiagnosticConfidenceConfirmed;
        di.title = [NSString stringWithFormat:@"Missing master: %@", mm];
        di.explanation = [NSString stringWithFormat:@"Required by %lu active plugin(s): %@.",
                          (unsigned long)deps.count, [deps componentsJoinedByString:@", "]];
        di.affectedPlugin = mm;
        di.occurrenceCount = deps.count;
        di.recommendedAction = @"Enable or restore the missing master plugin before loading.";
        [issues addObject:di];
    }

    if (cancelBlock && cancelBlock()) {
        skyrim_save_free(&save);
        report.overallStatus = FNVSaveAnalysisStatusIncompleteAnalysis;
        report.completenessNote = @"Analysis cancelled.";
        return report;
    }

    // ---- Build loose Scripts/*.pex index once for active layers ----------------------------
    NSMutableDictionary<NSString *, NSMutableArray<NSDictionary *> *> *looseAllByKey = [NSMutableDictionary dictionary];
    NSMutableDictionary<NSString *, NSString *> *looseIndex = [NSMutableDictionary dictionary];
    NSFileManager *fm = NSFileManager.defaultManager;
    for (NSDictionary *layer in snapshot.looseLayers) {
        NSString *dir = layer[@"path"];
        for (NSString *leaf in [fm contentsOfDirectoryAtPath:dir error:NULL]) {
            if (SDIsHiddenFileName(leaf)) continue;
            if ([leaf.pathExtension caseInsensitiveCompare:@"pex"] != NSOrderedSame) continue;
            NSString *stem = [leaf stringByDeletingPathExtension].lowercaseString;
            NSString *full = [dir stringByAppendingPathComponent:leaf];
            NSMutableArray *arr = looseAllByKey[stem];
            if (!arr) { arr = [NSMutableArray array]; looseAllByKey[stem] = arr; }
            [arr addObject:@{@"path": full, @"origin": layer[@"origin"]}];
            looseIndex[stem] = full;
        }
    }

    // Build quick lookup of var runtime info from ScriptData.
    NSMutableDictionary<NSString *, NSValue *> *varRtMap = [NSMutableDictionary dictionary];
    for (uint32_t i = 0; i < save.var_runtime_count; i++) {
        NSString *k = [NSString stringWithFormat:@"%u:%u",
                       save.var_runtime[i].script_def_idx, save.var_runtime[i].var_idx];
        varRtMap[k] = [NSValue valueWithPointer:&save.var_runtime[i]];
    }

    // Count reference & array occurrences per lowercase type name.
    NSMutableDictionary<NSString *, NSNumber *> *refCountByType = [NSMutableDictionary dictionary];
    for (uint32_t i = 0; i < save.ref_count; i++) {
        NSString *t = SDReadStringC(skyrim_save_string(&save, save.refs[i].type_name_idx)).lowercaseString;
        if (t.length) refCountByType[t] = @([refCountByType[t] unsignedIntegerValue] + 1);
    }
    NSMutableDictionary<NSString *, NSNumber *> *arrCountByType = [NSMutableDictionary dictionary];
    for (uint32_t i = 0; i < save.array_count; i++) {
        if (save.arrays[i].elem_type == 1 || save.arrays[i].elem_type == 11) {
            NSString *t = SDReadStringC(skyrim_save_string(&save, save.arrays[i].ref_type_idx)).lowercaseString;
            if (t.length) arrCountByType[t] = @([arrCountByType[t] unsignedIntegerValue] + 1);
        }
    }

    // ---- Phase E: Papyrus scripts, variables, inheritance ----------------------------------
    NSMutableDictionary<NSString *, SDResolvedScript *> *resolved = [NSMutableDictionary dictionary];
    NSMutableSet<NSString *> *seenMissingScripts = [NSMutableSet set];
    NSMutableDictionary<NSString *, NSNumber *> *missingStackFramesByScript = [NSMutableDictionary dictionary];

    for (uint32_t s = 0; s < save.active_stack_count; s++) {
        const SkyrimSaveActiveStack *st = &save.active_stacks[s];
        for (uint32_t f = 0; f < st->frame_count; f++) {
            const SkyrimSaveStackFrame *fr = &st->frames[f];
            NSString *bn = SDReadStringC(skyrim_save_string(&save, fr->base_name_idx));
            if (!bn.length) bn = SDReadStringC(skyrim_save_string(&save, fr->script_name_idx));
            NSString *bk = bn.lowercaseString;
            if (bk.length) missingStackFramesByScript[bk] = @([missingStackFramesByScript[bk] unsignedIntegerValue] + 1);
        }
    }

    for (uint32_t i = 0; i < save.script_count; i++) {
        if ((i & 0x3FF) == 0 && cancelBlock && cancelBlock()) {
            skyrim_save_free(&save);
            report.overallStatus = FNVSaveAnalysisStatusIncompleteAnalysis;
            report.completenessNote = @"Analysis cancelled.";
            return report;
        }
        const SkyrimSaveScriptDef *sd = &save.scripts[i];
        NSString *scriptName = SDReadStringC(skyrim_save_string(&save, sd->name_idx));
        NSString *scriptKey = scriptName.lowercaseString;
        if (!scriptKey.length) continue;

        if (SDIsBuiltInOrNativeClass(scriptKey)) continue;

        SDResolvedScript *rs = resolved[scriptKey];
        if (!rs) {
            rs = SDResolveScript(scriptName, snapshot, useCache, looseIndex, looseAllByKey, report.metrics);
            if (rs) resolved[scriptKey] = rs;
        }

        NSUInteger instCount = sd->instance_count;
        NSUInteger refCount = [refCountByType[scriptKey] unsignedIntegerValue];
        NSUInteger arrCount = [arrCountByType[scriptKey] unsignedIntegerValue];
        NSUInteger stackCount = [missingStackFramesByScript[scriptKey] unsignedIntegerValue];

        if (!rs) {
            if ([seenMissingScripts containsObject:scriptKey]) continue;
            [seenMissingScripts addObject:scriptKey];

            NSString *inactive = SDFindInactiveProvider(scriptKey, snapshot, useCache, report.metrics);
            FNVSaveScriptComparison *sr = [[FNVSaveScriptComparison alloc] init];
            sr.status = @"Missing";
            sr.scriptClass = scriptName;
            sr.savedInstances = instCount;
            sr.currentProvider = inactive ?: @"None";
            sr.otherProviders = @[];
            sr.parentClass = SDReadStringC(skyrim_save_string(&save, sd->type_idx));
            sr.confidence = FNVSaveDiagnosticConfidenceConfirmed;
            [scriptRows addObject:sr];

            NSUInteger occ = instCount > 0 ? instCount : (refCount + arrCount + stackCount);
            if (occ == 0) occ = 1;
            report.missingScriptTypesCount++;
            report.missingScriptOccurrencesCount += occ;

            FNVSaveDiagnosticIssue *di = [[FNVSaveDiagnosticIssue alloc] init];
            di.issueId = [NSString stringWithFormat:@"script.missing.%@", scriptKey];
            di.category = FNVSaveDiagnosticCategoryScript;
            di.severity = (instCount > 0 || stackCount > 0) ? FNVSaveDiagnosticSeverityHigh : FNVSaveDiagnosticSeverityWarning;
            di.confidence = FNVSaveDiagnosticConfidenceConfirmed;
            di.title = [NSString stringWithFormat:@"Missing script: %@", scriptName];
            di.explanation = [NSString stringWithFormat:
                              @"Script definition '%@' is referenced by the save (%lu instance(s), %lu ref(s), %lu array(s), %lu stack frame(s)) "
                              @"but no active .pex exists in the selected profile.%@",
                              scriptName, (unsigned long)instCount, (unsigned long)refCount,
                              (unsigned long)arrCount, (unsigned long)stackCount,
                              inactive ? [NSString stringWithFormat:@" Found inactive source: %@.", inactive] : @""];
            di.affectedScript = scriptName;
            di.affectedInstanceCount = instCount;
            di.affectedStackCount = stackCount;
            di.occurrenceCount = occ;
            di.sourceProvider = inactive ?: @"None";
            di.recommendedAction = inactive
                ? @"Enable the mod providing this script (or unhide the .mohidden file) if you still intend to use it."
                : @"Restore the previously installed mod providing this script, or use a save created before removing it. "
                  @"Do not disable unrelated patch mods like USLEEP unless specifically proven to cause this issue.";
            [issues addObject:di];
            continue;
        }

        if (!rs.pex || !rs.pex->valid) {
            FNVSaveScriptComparison *sr = [[FNVSaveScriptComparison alloc] init];
            sr.status = @"Corrupted";
            sr.scriptClass = scriptName;
            sr.savedInstances = instCount;
            sr.currentProvider = rs.winningProvider;
            sr.otherProviders = rs.otherProviders;
            sr.confidence = FNVSaveDiagnosticConfidenceConfirmed;
            [scriptRows addObject:sr];

            FNVSaveDiagnosticIssue *di = [[FNVSaveDiagnosticIssue alloc] init];
            di.issueId = [NSString stringWithFormat:@"script.corrupt.%@", scriptKey];
            di.category = FNVSaveDiagnosticCategoryScript;
            di.severity = FNVSaveDiagnosticSeverityHigh;
            di.confidence = FNVSaveDiagnosticConfidenceConfirmed;
            di.title = [NSString stringWithFormat:@"Corrupted script: %@", scriptName];
            di.explanation = [NSString stringWithFormat:@"Winning script %@ from %@ failed to parse: %@",
                              scriptName, rs.winningProvider, rs.pex ? rs.pex->parseError : @"unknown error"];
            di.affectedScript = scriptName;
            di.sourceProvider = rs.winningProvider;
            di.otherProviders = rs.otherProviders;
            di.recommendedAction = @"Reinstall the mod providing this script or verify the archive integrity.";
            [issues addObject:di];
            continue;
        }

        // Check inheritance cycle or missing parent.
        NSString *parentName = SDReadStringC(rs.pex->meta.parent_name);
        NSString *parentLower = parentName.lowercaseString;
        if (parentLower.length && !SDIsBuiltInOrNativeClass(parentLower)) {
            if ([parentLower isEqualToString:scriptKey]) {
                FNVSaveDiagnosticIssue *di = [[FNVSaveDiagnosticIssue alloc] init];
                di.issueId = [NSString stringWithFormat:@"script.cycle.%@", scriptKey];
                di.category = FNVSaveDiagnosticCategoryScript;
                di.severity = FNVSaveDiagnosticSeverityHigh;
                di.confidence = FNVSaveDiagnosticConfidenceConfirmed;
                di.title = [NSString stringWithFormat:@"Inheritance cycle: %@", scriptName];
                di.explanation = [NSString stringWithFormat:@"Script '%@' inherits from itself.", scriptName];
                di.affectedScript = scriptName;
                di.sourceProvider = rs.winningProvider;
                di.recommendedAction = @"Check mod load order and script overrides for conflicting script versions.";
                [issues addObject:di];
            } else if (!resolved[parentLower] &&
                       !SDResolveScript(parentName, snapshot, useCache, looseIndex, looseAllByKey, report.metrics)) {
                FNVSaveDiagnosticIssue *di = [[FNVSaveDiagnosticIssue alloc] init];
                di.issueId = [NSString stringWithFormat:@"script.missingparent.%@", scriptKey];
                di.category = FNVSaveDiagnosticCategoryScript;
                di.severity = FNVSaveDiagnosticSeverityHigh;
                di.confidence = FNVSaveDiagnosticConfidenceConfirmed;
                di.title = [NSString stringWithFormat:@"Missing parent script: %@ -> %@", scriptName, parentName];
                di.explanation = [NSString stringWithFormat:@"Active script '%@' (%@) extends '%@', which is unavailable in the active profile.",
                                  scriptName, rs.winningProvider, parentName];
                di.affectedScript = scriptName;
                di.sourceProvider = rs.winningProvider;
                di.recommendedAction = @"Install or enable the dependency providing the parent script.";
                [issues addObject:di];
            }
        }

        // Compare saved variables against active PEX inheritance chain.
        for (uint32_t v = 0; v < sd->var_count; v++) {
            NSString *varName = SDReadStringC(skyrim_save_string(&save, sd->vars[v].name_idx));
            NSString *savedType = SDReadStringC(skyrim_save_string(&save, sd->vars[v].type_idx));
            if (!varName.length) continue;

            SDResolvedScript *owner = nil;
            const SkyrimPexVar *curVar = SDFindVarInChain(scriptKey, varName, resolved, snapshot,
                                                          useCache, looseIndex, looseAllByKey,
                                                          report.metrics, &owner);
            NSString *friendly = SDFriendlyPropertyName(varName);
            if (!curVar) {
                report.removedVariablesCount++;
                FNVSaveVariableComparison *vr = [[FNVSaveVariableComparison alloc] init];
                vr.scriptClass = scriptName;
                vr.variableName = varName;
                vr.friendlyPropertyName = friendly;
                vr.savedType = savedType;
                vr.currentType = @"(removed)";
                vr.affectedInstances = instCount > 0 ? instCount : 1;
                vr.compatibility = @"Removed";
                vr.provider = rs.winningProvider;
                vr.severity = FNVSaveDiagnosticSeverityWarning;
                vr.confidence = FNVSaveDiagnosticConfidenceConfirmed;
                [varRows addObject:vr];

                FNVSaveDiagnosticIssue *di = [[FNVSaveDiagnosticIssue alloc] init];
                di.issueId = [NSString stringWithFormat:@"var.removed.%@.%@", scriptKey, varName.lowercaseString];
                di.category = FNVSaveDiagnosticCategoryVariable;
                di.severity = FNVSaveDiagnosticSeverityWarning;
                di.confidence = FNVSaveDiagnosticConfidenceConfirmed;
                di.title = [NSString stringWithFormat:@"Removed variable: %@.%@", scriptName, friendly ?: varName];
                di.explanation = [NSString stringWithFormat:
                                  @"Saved variable '%@' (type %@) on script '%@' does not exist in active script (%@). "
                                  @"Papyrus skips removed variables on load; they are often cleared on resave.",
                                  varName, savedType, scriptName, rs.winningProvider];
                di.affectedScript = scriptName;
                di.affectedVariable = varName;
                di.friendlyPropertyName = friendly;
                di.savedType = savedType;
                di.currentType = @"";
                di.affectedInstanceCount = instCount;
                di.occurrenceCount = instCount > 0 ? instCount : 1;
                di.sourceProvider = rs.winningProvider;
                di.otherProviders = rs.otherProviders;
                di.recommendedAction = @"Usually benign after a script update; test on a separate save slot and verify in-game behavior.";
                [issues addObject:di];
                continue;
            }

            // Type comparison
            NSString *curType = SDReadStringC(curVar->type_name);
            if ([savedType isEqualToString:curType]) continue;
            if ([savedType caseInsensitiveCompare:curType] == NSOrderedSame) continue;

            BOOL savedIsArr = NO, curIsArr = NO;
            NSString *sBase = SDBaseTypeName(savedType, &savedIsArr);
            NSString *cBase = SDBaseTypeName(curType, &curIsArr);
            NSString *sLow = sBase.lowercaseString;
            NSString *cLow = cBase.lowercaseString;

            NSString *compat = @"Incompatible";
            FNVSaveDiagnosticSeverity sev = FNVSaveDiagnosticSeverityWarning;
            FNVSaveDiagnosticConfidence conf = FNVSaveDiagnosticConfidenceConfirmed;
            NSMutableString *extraNote = [NSMutableString string];

            if (savedIsArr != curIsArr) {
                compat = @"Array Mismatch";
                sev = FNVSaveDiagnosticSeverityHigh;
            } else if (SDIsPrimitiveType(sLow) || SDIsPrimitiveType(cLow)) {
                compat = @"Incompatible";
                sev = FNVSaveDiagnosticSeverityWarning;
            } else if (SDIsSubtypeOf(sLow, cLow, resolved, snapshot, useCache, looseIndex, looseAllByKey, report.metrics)) {
                // Widening upcast (e.g. Actor -> ObjectReference): safe.
                compat = @"Widening";
                sev = FNVSaveDiagnosticSeverityInfo;
                continue;
            } else if (SDIsSubtypeOf(cLow, sLow, resolved, snapshot, useCache, looseIndex, looseAllByKey, report.metrics)) {
                // Narrowing downcast (e.g. ObjectReference -> Actor): check saved runtime values if available!
                compat = @"Narrowing";
                sev = FNVSaveDiagnosticSeverityWarning;
                NSValue *rtVal = varRtMap[[NSString stringWithFormat:@"%u:%u", i, v]];
                if (rtVal) {
                    const SkyrimSaveVarRuntimeInfo *rti = (const SkyrimSaveVarRuntimeInfo *)rtVal.pointerValue;
                    if (rti && rti->non_null_object_count > 0) {
                        NSMutableArray<NSString *> *rtNames = [NSMutableArray array];
                        for (uint8_t k = 0; k < rti->runtime_type_count; k++) {
                            [rtNames addObject:SDReadStringC(skyrim_save_string(&save, rti->runtime_type_idxs[k]))];
                        }
                        [extraNote appendFormat:@" Saved runtime object count: %u (types: %@).",
                         rti->non_null_object_count, [rtNames componentsJoinedByString:@", "]];
                    }
                }
            } else {
                compat = @"Incompatible";
                conf = FNVSaveDiagnosticConfidenceProbable;
            }

            report.changedVariableTypesCount++;
            FNVSaveVariableComparison *vr = [[FNVSaveVariableComparison alloc] init];
            vr.scriptClass = scriptName;
            vr.variableName = varName;
            vr.friendlyPropertyName = friendly;
            vr.savedType = savedType;
            vr.currentType = curType;
            vr.affectedInstances = instCount > 0 ? instCount : 1;
            vr.compatibility = compat;
            vr.provider = owner ? owner.winningProvider : rs.winningProvider;
            vr.severity = sev;
            vr.confidence = conf;
            [varRows addObject:vr];

            FNVSaveDiagnosticIssue *di = [[FNVSaveDiagnosticIssue alloc] init];
            di.issueId = [NSString stringWithFormat:@"var.type.%@.%@", scriptKey, varName.lowercaseString];
            di.category = FNVSaveDiagnosticCategoryVariable;
            di.severity = sev;
            di.confidence = conf;
            di.title = [NSString stringWithFormat:@"Changed variable type: %@.%@ (%@ -> %@)",
                        scriptName, friendly ?: varName, savedType, curType];
            di.explanation = [NSString stringWithFormat:
                              @"Variable '%@' on script '%@' changed from %@ (saved) to %@ (active, %@).%@ "
                              @"Papyrus will skip incompatible saved values when loading.",
                              varName, scriptName, savedType, curType, vr.provider, extraNote];
            di.affectedScript = scriptName;
            di.affectedVariable = varName;
            di.friendlyPropertyName = friendly;
            di.savedType = savedType;
            di.currentType = curType;
            di.affectedInstanceCount = instCount;
            di.occurrenceCount = instCount > 0 ? instCount : 1;
            di.sourceProvider = vr.provider;
            di.otherProviders = rs.otherProviders;
            di.recommendedAction = @"Verify whether the mod update supports mid-save upgrades; test on a separate save slot.";
            [issues addObject:di];
        }
    }

    // ---- Phase E5 sanity check: derived runtime elements inside base-class arrays -----------
    // Intentionally does NOT emit corruption warnings when a runtime element's class is a
    // subtype of the array's declared element type (e.g. BYOHWorkbenchScript inside ObjectReference[]).

    // ---- Phase F: Active scripts & stack frames --------------------------------------------
    NSMutableDictionary<NSString *, FNVSaveStackComparison *> *stackGroup = [NSMutableDictionary dictionary];
    NSMutableDictionary<NSString *, FNVSaveDiagnosticIssue *> *stackIssues = [NSMutableDictionary dictionary];

    for (uint32_t s = 0; s < save.active_stack_count; s++) {
        const SkyrimSaveActiveStack *st = &save.active_stacks[s];
        for (uint32_t f = 0; f < st->frame_count; f++) {
            const SkyrimSaveStackFrame *fr = &st->frames[f];
            if (fr->frame_flag & 0x01u) continue; // native frame (e.g. Utility.Wait)
            NSString *baseName = SDReadStringC(skyrim_save_string(&save, fr->base_name_idx));
            if (!baseName.length) baseName = SDReadStringC(skyrim_save_string(&save, fr->script_name_idx));
            NSString *stateName = SDReadStringC(skyrim_save_string(&save, fr->state_name_idx));
            NSString *funcName = SDReadStringC(skyrim_save_string(&save, fr->func_name_idx));
            NSString *baseKey = baseName.lowercaseString;
            if (!baseKey.length || SDIsBuiltInOrNativeClass(baseKey)) continue;

            BOOL stateExists = NO;
            BOOL classMissing = NO;
            const SkyrimPexFunc *curFn = SDFindFuncInChain(baseKey, stateName, funcName,
                                                           resolved, snapshot, useCache,
                                                           looseIndex, looseAllByKey,
                                                           report.metrics, &stateExists, &classMissing);
            NSString *status = nil;
            NSString *explanation = nil;
            FNVSaveDiagnosticSeverity sev = FNVSaveDiagnosticSeverityWarning;
            FNVSaveDiagnosticConfidence conf = FNVSaveDiagnosticConfidenceConfirmed;

            if (classMissing) {
                status = @"Missing Script";
                sev = FNVSaveDiagnosticSeverityHigh;
                explanation = [NSString stringWithFormat:@"Active stack frame references missing script '%@'.", baseName];
            } else if (!curFn && stateName.length && !stateExists) {
                status = @"Missing State";
                explanation = [NSString stringWithFormat:@"Named state '%@' no longer exists on script '%@'.", stateName, baseName];
            } else if (!curFn) {
                status = @"Missing Function";
                explanation = [NSString stringWithFormat:@"Function '%@.%@.%@' no longer exists in active resource files; "
                               @"Skyrim will continue running the version saved inside the .ess.",
                               baseName, stateName, funcName];
            } else if (curFn->signature_hash != fr->signature_hash) {
                status = @"Signature Changed";
                explanation = [NSString stringWithFormat:@"Function '%@.%@.%@' changed parameter/return signature since the save was created.",
                               baseName, stateName, funcName];
            } else if (curFn->opcode_count > 0 && fr->instruction_ptr >= curFn->opcode_count) {
                status = @"Invalid IP";
                explanation = [NSString stringWithFormat:@"Saved instruction pointer (%u) exceeds active opcode count (%u).",
                               fr->instruction_ptr, curFn->opcode_count];
            } else if (fr->opcodes_parsed && curFn->canonical_code_hash != fr->canonical_code_hash) {
                status = @"Modified Bytecode";
                conf = FNVSaveDiagnosticConfidenceProbable;
                explanation = [NSString stringWithFormat:@"Function '%@.%@.%@' differs from the active compiled .pex (save will use its embedded version).",
                               baseName, stateName, funcName];
            } else {
                continue;
            }

            NSString *gk = [NSString stringWithFormat:@"%@|%@|%@|%@", baseKey, stateName.lowercaseString,
                            funcName.lowercaseString, status];
            FNVSaveStackComparison *sc = stackGroup[gk];
            if (!sc) {
                sc = [[FNVSaveStackComparison alloc] init];
                sc.scriptClass = baseName;
                sc.stateName = stateName;
                sc.functionName = funcName;
                sc.status = status;
                sc.explanation = explanation;
                sc.severity = sev;
                sc.confidence = conf;
                sc.affectedFrames = 0;
                stackGroup[gk] = sc;
                [stackRows addObject:sc];

                FNVSaveDiagnosticIssue *di = [[FNVSaveDiagnosticIssue alloc] init];
                di.issueId = [NSString stringWithFormat:@"stack.%@.%@.%@.%@",
                              [status stringByReplacingOccurrencesOfString:@" " withString:@"_"].lowercaseString,
                              baseKey, stateName.lowercaseString, funcName.lowercaseString];
                di.category = FNVSaveDiagnosticCategoryStack;
                di.severity = sev;
                di.confidence = conf;
                di.title = [NSString stringWithFormat:@"%@: %@.%@.%@", status, baseName, stateName, funcName];
                di.explanation = explanation;
                di.affectedScript = baseName;
                di.affectedState = stateName;
                di.affectedFunction = funcName;
                di.sourceProvider = resolved[baseKey] ? resolved[baseKey].winningProvider : @"None";
                di.recommendedAction = @"Do not blindly terminate active stacks; monitor behavior in-game or test from a separate save slot.";
                stackIssues[gk] = di;
                [issues addObject:di];
                report.affectedStackIssuesCount++;
            }
            sc.affectedFrames++;
            FNVSaveDiagnosticIssue *di = stackIssues[gk];
            di.affectedStackCount = sc.affectedFrames;
            di.occurrenceCount = sc.affectedFrames;
            report.affectedStackFramesCount++;
        }
    }

    // ---- Phase G: SKSE sidecar diagnostics -------------------------------------------------
    FNVSaveSidecarReport *scr = [[FNVSaveSidecarReport alloc] init];
    scr.hasWindowsSkseSidecar = meta.hasWindowsSkseSidecar;
    if (meta.hasMacBethSidecar && meta.sidecarURL) {
        scr.present = YES;
        SkyrimSidecarData sc;
        if (!skyrim_sidecar_read(meta.sidecarURL.path.fileSystemRepresentation, &sc)) {
            scr.valid = NO;
            scr.validationMessage = SDReadStringC(sc.error.message);
            FNVSaveDiagnosticIssue *di = [[FNVSaveDiagnosticIssue alloc] init];
            di.issueId = @"sidecar.invalid";
            di.category = FNVSaveDiagnosticCategorySidecar;
            di.severity = FNVSaveDiagnosticSeverityHigh;
            di.confidence = FNVSaveDiagnosticConfidenceConfirmed;
            di.title = @"Invalid MacBeth SKSE sidecar";
            di.explanation = scr.validationMessage;
            di.technicalEvidence = [NSString stringWithFormat:@"section=%s offset=0x%llx",
                                    sc.error.section, (unsigned long long)sc.error.offset];
            di.recommendedAction = @"Keep the original sidecar untouched; investigate why the sidecar is malformed or truncated.";
            [issues addObject:di];
        } else {
            scr.valid = YES;
            scr.version = sc.version;
            scr.savedPluginCount = sc.plugin_count;
            scr.menuRegistrations = sc.menu_count;
            scr.keyRegistrations = sc.key_count;
            scr.controlRegistrations = sc.control_count;
            scr.modEventRegistrations = sc.mod_count;
            scr.validationMessage = [NSString stringWithFormat:@"Valid MacBeth SKSE sidecar (v%u).", sc.version];

            if (sc.version == 2 && sc.plugin_count > 0) {
                int16_t remap[256];
                for (int i = 0; i < 255; i++) remap[i] = -1;
                remap[255] = 0xFF;
                NSMutableArray<NSDictionary *> *pmap = [NSMutableArray array];
                for (uint32_t i = 0; i < sc.plugin_count; i++) {
                    NSString *pn = SDReadStringC(sc.plugins[i].name);
                    NSNumber *cur = activeIdxByKey[pn.lowercaseString];
                    int16_t newIdx = cur ? (int16_t)cur.intValue : -1;
                    remap[sc.plugins[i].mod_index] = newIdx;
                    [pmap addObject:@{
                        @"plugin": pn,
                        @"savedIndex": @(sc.plugins[i].mod_index),
                        @"currentIndex": @(newIdx),
                        @"status": cur ? (newIdx == sc.plugins[i].mod_index ? @"Unchanged" : @"Remapped") : @"Missing",
                    }];
                }
                scr.pluginMap = pmap;

                const int16_t *remapPtr = remap;
                void (^tallyHandle)(uint64_t) = ^(uint64_t h) {
                    uint8_t oldMod = (uint8_t)((uint32_t)h >> 24);
                    int16_t newMod = remapPtr[oldMod];
                    if (newMod < 0) scr.registrationsDropped++;
                    else if ((uint8_t)newMod != oldMod) scr.registrationsRemapped++;
                    else scr.registrationsValid++;
                };
                for (uint32_t i = 0; i < sc.menu_count; i++) tallyHandle(sc.menus[i].handle);
                for (uint32_t i = 0; i < sc.key_count; i++) tallyHandle(sc.keys[i].handle);
                for (uint32_t i = 0; i < sc.control_count; i++) tallyHandle(sc.controls[i].handle);
                for (uint32_t i = 0; i < sc.mod_count; i++) tallyHandle(sc.mods[i].handle);

                if (scr.registrationsDropped > 0) {
                    FNVSaveDiagnosticIssue *di = [[FNVSaveDiagnosticIssue alloc] init];
                    di.issueId = @"sidecar.dropped";
                    di.category = FNVSaveDiagnosticCategorySidecar;
                    di.severity = FNVSaveDiagnosticSeverityWarning;
                    di.confidence = FNVSaveDiagnosticConfidenceConfirmed;
                    di.title = [NSString stringWithFormat:@"%lu SKSE registration(s) would be dropped", (unsigned long)scr.registrationsDropped];
                    di.explanation = @"Registrations belong to plugins that are no longer enabled in the active profile.";
                    di.occurrenceCount = scr.registrationsDropped;
                    di.recommendedAction = @"Re-enable the originating plugin(s) if you expect those SKSE events/hotkeys to remain active.";
                    [issues addObject:di];
                } else if (scr.registrationsRemapped > 0) {
                    FNVSaveDiagnosticIssue *di = [[FNVSaveDiagnosticIssue alloc] init];
                    di.issueId = @"sidecar.remapped";
                    di.category = FNVSaveDiagnosticCategorySidecar;
                    di.severity = FNVSaveDiagnosticSeverityInfo;
                    di.confidence = FNVSaveDiagnosticConfidenceConfirmed;
                    di.title = [NSString stringWithFormat:@"%lu SKSE registration(s) can be remapped", (unsigned long)scr.registrationsRemapped];
                    di.explanation = @"Plugin order changed, and all affected sidecar registrations match active plugins by name.";
                    di.occurrenceCount = scr.registrationsRemapped;
                    di.recommendedAction = @"No action required.";
                    [issues addObject:di];
                }
            } else if (sc.version == 1) {
                NSUInteger totalRegs = (NSUInteger)sc.menu_count + sc.key_count + sc.control_count + sc.mod_count;
                if (report.reorderedPluginsCount > 0 || report.missingPluginsCount > 0) {
                    scr.registrationsUncertain = totalRegs;
                    FNVSaveDiagnosticIssue *di = [[FNVSaveDiagnosticIssue alloc] init];
                    di.issueId = @"sidecar.v1.remap_uncertain";
                    di.category = FNVSaveDiagnosticCategorySidecar;
                    di.severity = FNVSaveDiagnosticSeverityWarning;
                    di.confidence = FNVSaveDiagnosticConfidenceUnknown;
                    di.title = @"Sidecar v1 lacks plugin map for load-order remapping";
                    di.explanation = @"This v1 .macbeth-skse sidecar does not store plugin names, so index remapping cannot be verified.";
                    di.occurrenceCount = totalRegs;
                    di.recommendedAction = @"Resaving under MacBeth's current SKSE runtime upgrades the sidecar to v2 automatically.";
                    [issues addObject:di];
                } else {
                    scr.registrationsValid = totalRegs;
                }
            }
            skyrim_sidecar_free(&sc);
        }
    } else {
        scr.present = NO;
        scr.valid = YES;
        scr.validationMessage = snapshot.skseEnabled
            ? @"No MacBeth SKSE sidecar (.macbeth-skse) found (normal for vanilla or pre-SKSE saves)."
            : @"No MacBeth SKSE sidecar found (SKSE mode is disabled).";
        if (scr.hasWindowsSkseSidecar) {
            FNVSaveDiagnosticIssue *di = [[FNVSaveDiagnosticIssue alloc] init];
            di.issueId = @"sidecar.windows_skse";
            di.category = FNVSaveDiagnosticCategorySidecar;
            di.severity = FNVSaveDiagnosticSeverityInfo;
            di.confidence = FNVSaveDiagnosticConfidenceConfirmed;
            di.title = @"Windows .skse co-save detected";
            di.explanation = @"Windows .skse co-saves are not interchangeable with MacBeth's native .macbeth-skse sidecar format.";
            di.recommendedAction = @"No action needed; do not rename .skse to .macbeth-skse.";
            [issues addObject:di];
        }
    }
    report.sidecarReport = scr;

    skyrim_save_free(&save);

    // Sort issues by severity desc, then occurrence count desc, then title asc.
    [issues sortUsingComparator:^NSComparisonResult(FNVSaveDiagnosticIssue *a, FNVSaveDiagnosticIssue *b) {
        if (a.severity != b.severity) return (a.severity > b.severity) ? NSOrderedAscending : NSOrderedDescending;
        if (a.occurrenceCount != b.occurrenceCount) return (a.occurrenceCount > b.occurrenceCount) ? NSOrderedAscending : NSOrderedDescending;
        return [a.title compare:b.title];
    }];

    report.issues = issues;
    report.pluginComparisons = pluginRows;
    report.scriptComparisons = scriptRows;
    report.variableComparisons = varRows;
    report.stackComparisons = stackRows;

    NSUInteger totalOcc = 0;
    BOOL hasCritOrHigh = NO;
    BOOL hasWarn = NO;
    for (FNVSaveDiagnosticIssue *di in issues) {
        totalOcc += MAX((NSUInteger)1, di.occurrenceCount);
        if (di.severity == FNVSaveDiagnosticSeverityCritical || di.severity == FNVSaveDiagnosticSeverityHigh) hasCritOrHigh = YES;
        else if (di.severity == FNVSaveDiagnosticSeverityWarning) hasWarn = YES;
    }
    report.uniqueIssuesCount = issues.count;
    report.totalOccurrencesCount = totalOcc;

    if (!report.analysisComplete) {
        report.overallStatus = FNVSaveAnalysisStatusIncompleteAnalysis;
    } else if (hasCritOrHigh) {
        report.overallStatus = FNVSaveAnalysisStatusHighRiskDependencies;
    } else if (hasWarn) {
        report.overallStatus = FNVSaveAnalysisStatusReviewRecommended;
    } else {
        report.overallStatus = FNVSaveAnalysisStatusNoDetectedIssues;
    }

    report.metrics.elapsedMs = SDNowMs() - t0;
    report.metrics.residentMemoryBytes = SDResidentMemoryBytes();
    return report;
}

// ---- Phase K: Papyrus log parser & correlation ----------------------------------------------

static NSString *SDStripTimestampPrefix(NSString *line) {
    if (![line hasPrefix:@"["]) return line;
    NSRange close = [line rangeOfString:@"]"];
    if (close.location == NSNotFound) return line;
    return [[line substringFromIndex:close.location + 1]
            stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet];
}

static NSString *SDNormalizeStackIds(NSString *msg) {
    static NSRegularExpression *re;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        re = [NSRegularExpression regularExpressionWithPattern:@"\\bin stack \\d+\\b" options:0 error:NULL];
    });
    return [re stringByReplacingMatchesInString:msg ?: @"" options:0
                                          range:NSMakeRange(0, msg.length)
                                   withTemplate:@"in stack <STACK_ID>"];
}

+ (NSArray<FNVSaveLogEntry *> *)parsePapyrusLogAtURL:(NSURL *)logURL
                                               error:(NSError **)outError {
    NSString *text = [NSString stringWithContentsOfURL:logURL encoding:NSUTF8StringEncoding error:NULL];
    if (!text) {
        text = [NSString stringWithContentsOfURL:logURL encoding:NSISOLatin1StringEncoding error:outError];
    }
    if (!text) return nil;

    static NSRegularExpression *reUnable, *reCouldNot, *reVarMiss, *reVarType, *reFunc;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        reUnable = [NSRegularExpression regularExpressionWithPattern:@"^Unable to get type\\s+(\\S+)" options:0 error:NULL];
        reCouldNot = [NSRegularExpression regularExpressionWithPattern:@"^Could not find type\\s+(\\S+)" options:0 error:NULL];
        reVarMiss = [NSRegularExpression regularExpressionWithPattern:@"^Variable\\s+(\\S+)\\s+on script\\s+(\\S+)" options:0 error:NULL];
        reVarType = [NSRegularExpression regularExpressionWithPattern:@"^Type of variable\\s+(\\S+)\\s+on script\\s+(\\S+)" options:0 error:NULL];
        reFunc = [NSRegularExpression regularExpressionWithPattern:@"^Function\\s+(\\S+)\\s+in stack frame\\s+\\d+" options:0 error:NULL];
    });

    NSMutableDictionary<NSString *, FNVSaveLogEntry *> *byKey = [NSMutableDictionary dictionary];
    NSMutableArray<FNVSaveLogEntry *> *ordered = [NSMutableArray array];

    for (NSString *raw in [text componentsSeparatedByCharactersInSet:NSCharacterSet.newlineCharacterSet]) {
        NSString *line = SDStripTimestampPrefix([raw stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet]);
        if (!line.length) continue;

        BOOL isErr = NO;
        NSString *msg = line;
        NSRange wRange = [line rangeOfString:@"warning:" options:NSCaseInsensitiveSearch];
        NSRange eRange = [line rangeOfString:@"error:" options:NSCaseInsensitiveSearch];
        if (wRange.location != NSNotFound) {
            msg = [[line substringFromIndex:NSMaxRange(wRange)]
                   stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet];
        } else if (eRange.location != NSNotFound) {
            isErr = YES;
            msg = [[line substringFromIndex:NSMaxRange(eRange)]
                   stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet];
        } else {
            continue;
        }

        NSString *cat = isErr ? @"Error" : @"Other Warning";
        NSString *script = @"";
        NSString *member = @"";
        NSTextCheckingResult *m = nil;
        if ((m = [reUnable firstMatchInString:msg options:0 range:NSMakeRange(0, msg.length)])) {
            cat = @"Unable to get type";
            script = [msg substringWithRange:[m rangeAtIndex:1]];
        } else if ((m = [reCouldNot firstMatchInString:msg options:0 range:NSMakeRange(0, msg.length)])) {
            cat = @"Could not find type";
            script = [msg substringWithRange:[m rangeAtIndex:1]];
        } else if ((m = [reVarMiss firstMatchInString:msg options:0 range:NSMakeRange(0, msg.length)])) {
            cat = @"Variable not found";
            member = [msg substringWithRange:[m rangeAtIndex:1]];
            script = [msg substringWithRange:[m rangeAtIndex:2]];
        } else if ((m = [reVarType firstMatchInString:msg options:0 range:NSMakeRange(0, msg.length)])) {
            cat = @"Type of variable";
            member = [msg substringWithRange:[m rangeAtIndex:1]];
            script = [msg substringWithRange:[m rangeAtIndex:2]];
        } else if ((m = [reFunc firstMatchInString:msg options:0 range:NSMakeRange(0, msg.length)])) {
            cat = @"Function";
            NSString *fullFn = [msg substringWithRange:[m rangeAtIndex:1]];
            NSRange dot = [fullFn rangeOfString:@"."];
            script = (dot.location != NSNotFound) ? [fullFn substringToIndex:dot.location] : fullFn;
            member = (dot.location != NSNotFound) ? [fullFn substringFromIndex:dot.location + 1] : @"";
        } else if ([msg rangeOfString:@"property" options:NSCaseInsensitiveSearch].location != NSNotFound &&
                   [msg rangeOfString:@"Cannot" options:NSCaseInsensitiveSearch].location != NSNotFound) {
            cat = @"Property Init";
        } else if ([msg rangeOfString:@"Cannot bind" options:NSCaseInsensitiveSearch].location != NSNotFound ||
                   [msg rangeOfString:@"Unable to bind" options:NSCaseInsensitiveSearch].location != NSNotFound) {
            cat = @"Script Binding";
        } else if ([msg rangeOfString:@"Mismatched types" options:NSCaseInsensitiveSearch].location != NSNotFound) {
            cat = @"Type Assignment";
        } else if ([msg rangeOfString:@"native function" options:NSCaseInsensitiveSearch].location != NSNotFound) {
            cat = @"Missing Native";
        }

        NSString *norm = SDNormalizeStackIds(msg);
        NSString *gk = [NSString stringWithFormat:@"%d|%@|%@|%@", isErr ? 1 : 0, cat, script.lowercaseString, norm];
        FNVSaveLogEntry *entry = byKey[gk];
        if (!entry) {
            entry = [[FNVSaveLogEntry alloc] init];
            entry.category = cat;
            entry.script = script;
            entry.variableOrFunction = member;
            entry.normalizedMessage = norm;
            entry.sampleLine = line;
            entry.isError = isErr;
            entry.occurrences = 0;
            entry.correlationState = FNVSaveLogCorrelationStateRuntimeLogOnly;
            byKey[gk] = entry;
            [ordered addObject:entry];
        }
        entry.occurrences++;
    }
    return ordered;
}

+ (void)correlateReport:(FNVSaveDiagnosticReport *)report
      withPrimaryLogURL:(NSURL *)primaryLogURL
        secondaryLogURL:(NSURL *)secondaryLogURL
                  error:(NSError **)outError {
    if (!report || !primaryLogURL) return;
    NSArray<FNVSaveLogEntry *> *primary = [self parsePapyrusLogAtURL:primaryLogURL error:outError];
    if (!primary) return;

    NSArray<FNVSaveLogEntry *> *secondary = nil;
    NSMutableDictionary<NSString *, NSNumber *> *secCounts = [NSMutableDictionary dictionary];
    if (secondaryLogURL) {
        secondary = [self parsePapyrusLogAtURL:secondaryLogURL error:NULL];
        for (FNVSaveLogEntry *e in secondary) {
            NSString *k = [NSString stringWithFormat:@"%@|%@|%@", e.category, e.script.lowercaseString, e.normalizedMessage];
            secCounts[k] = @(e.occurrences);
        }
    }

    NSMutableSet<NSString *> *staticScripts = [NSMutableSet set];
    for (FNVSaveDiagnosticIssue *di in report.issues) {
        if (di.affectedScript.length) [staticScripts addObject:di.affectedScript.lowercaseString];
    }

    NSUInteger warns = 0, errs = 0, resolved = 0, persisted = 0;
    for (FNVSaveLogEntry *e in primary) {
        if (e.isError) errs += e.occurrences;
        else warns += e.occurrences;

        BOOL inStatic = [staticScripts containsObject:e.script.lowercaseString];
        if (secondary) {
            NSString *k = [NSString stringWithFormat:@"%@|%@|%@", e.category, e.script.lowercaseString, e.normalizedMessage];
            NSUInteger sc = [secCounts[k] unsignedIntegerValue];
            e.secondaryOccurrences = sc;
            if (sc == 0) {
                e.correlationState = FNVSaveLogCorrelationStateResolvedInLaterLog;
                resolved += e.occurrences;
            } else {
                e.correlationState = FNVSaveLogCorrelationStatePersistedInLaterLog;
                persisted += MIN(e.occurrences, sc);
                if (e.occurrences > sc) resolved += (e.occurrences - sc);
            }
        } else {
            e.correlationState = inStatic
                ? FNVSaveLogCorrelationStatePredictedAndConfirmed
                : FNVSaveLogCorrelationStateRuntimeLogOnly;
        }
    }

    report.logEntries = primary;
    report.primaryLogFilename = primaryLogURL.lastPathComponent;
    report.secondaryLogFilename = secondaryLogURL.lastPathComponent;
    report.logWarningTotal = warns;
    report.logErrorTotal = errs;
    report.logResolvedTotal = resolved;
    report.logPersistedTotal = persisted;
}

// ---- Phase M: JSON / CSV / Text exports -----------------------------------------------------

+ (NSData *)exportJSONReport:(FNVSaveDiagnosticReport *)report
                     options:(FNVSaveExportOptions *)options
                       error:(NSError **)outError {
    FNVSaveExportOptions *opts = options ?: [[FNVSaveExportOptions alloc] init];
    NSMutableArray<NSDictionary *> *issueList = [NSMutableArray array];
    for (FNVSaveDiagnosticIssue *di in report.issues) {
        NSMutableDictionary *d = [NSMutableDictionary dictionary];
        d[@"id"] = di.issueId ?: @"";
        d[@"category"] = FNVSaveCategoryLabel(di.category);
        d[@"severity"] = FNVSaveSeverityLabel(di.severity);
        d[@"confidence"] = FNVSaveConfidenceLabel(di.confidence);
        d[@"title"] = di.title ?: @"";
        d[@"explanation"] = di.explanation ?: @"";
        d[@"plugin"] = di.affectedPlugin ?: @"";
        d[@"script"] = di.affectedScript ?: @"";
        d[@"variable"] = di.affectedVariable ?: @"";
        d[@"friendlyProperty"] = di.friendlyPropertyName ?: @"";
        d[@"state"] = di.affectedState ?: @"";
        d[@"function"] = di.affectedFunction ?: @"";
        d[@"savedType"] = di.savedType ?: @"";
        d[@"currentType"] = di.currentType ?: @"";
        d[@"provider"] = opts.redactIdentifyingInfo ? @"(redacted)" : (di.sourceProvider ?: @"");
        d[@"occurrences"] = @(di.occurrenceCount);
        d[@"affectedInstances"] = @(di.affectedInstanceCount);
        d[@"affectedStacks"] = @(di.affectedStackCount);
        d[@"recommendedAction"] = di.recommendedAction ?: @"";
        d[@"evidenceSource"] = di.fromRuntimeLog ? @"runtime-log" : @"static-analysis";
        if (opts.includeTechnicalDetails && di.technicalEvidence.length) {
            d[@"technicalEvidence"] = di.technicalEvidence;
        }
        [issueList addObject:d];
    }

    NSDictionary *saveDict = @{
        @"filename": opts.redactIdentifyingInfo ? @"(redacted).ess" : (report.metadata.filename ?: @""),
        @"characterName": opts.redactIdentifyingInfo ? @"" : (report.metadata.characterName ?: @""),
        @"saveVersion": @(report.metadata.saveVersion),
        @"formVersion": @(report.metadata.formVersion),
        @"pluginCount": @(report.metadata.pluginCount),
    };
    NSDictionary *root = @{
        @"schemaVersion": @(kFNVSaveDiagSchemaVersion),
        @"game": @"Skyrim",
        @"save": saveDict,
        @"profile": @{
            @"name": opts.redactIdentifyingInfo ? @"(redacted)" : (report.profileName ?: @"Default"),
            @"pluginCount": @(report.activePluginCount),
        },
        @"analysis": @{
            @"complete": @(report.analysisComplete),
            @"supportedFormat": @(report.supportedFormat),
            @"overallStatus": FNVSaveStatusLabel(report.overallStatus),
            @"note": report.completenessNote ?: @"",
        },
        @"summary": @{
            @"missingPlugins": @(report.missingPluginsCount),
            @"reorderedPlugins": @(report.reorderedPluginsCount),
            @"addedPlugins": @(report.addedPluginsCount),
            @"missingScriptTypes": @(report.missingScriptTypesCount),
            @"missingScriptOccurrences": @(report.missingScriptOccurrencesCount),
            @"removedVariables": @(report.removedVariablesCount),
            @"changedVariableTypes": @(report.changedVariableTypesCount),
            @"affectedStackIssues": @(report.affectedStackIssuesCount),
            @"affectedStackFrames": @(report.affectedStackFramesCount),
            @"uniqueIssues": @(report.uniqueIssuesCount),
            @"totalOccurrences": @(report.totalOccurrencesCount),
        },
        @"metrics": @{
            @"elapsedMs": @(report.metrics.elapsedMs),
            @"residentMemoryBytes": @(report.metrics.residentMemoryBytes),
            @"bsaIndexesRead": @(report.metrics.bsaIndexesRead),
            @"pexExtracted": @(report.metrics.pexExtracted),
            @"pexParsed": @(report.metrics.pexParsed),
            @"cacheHits": @(report.metrics.cacheHits),
            @"cacheMisses": @(report.metrics.cacheMisses),
        },
        @"issues": issueList,
    };
    return [NSJSONSerialization dataWithJSONObject:root
                                           options:NSJSONWritingPrettyPrinted | NSJSONWritingSortedKeys
                                             error:outError];
}

+ (NSString *)exportCSVReport:(FNVSaveDiagnosticReport *)report
                      options:(FNVSaveExportOptions *)options {
    FNVSaveExportOptions *opts = options ?: [[FNVSaveExportOptions alloc] init];
    NSMutableString *csv = [NSMutableString stringWithString:
        @"Severity,Confidence,Category,Script,Plugin,Variable,Function,SavedType,CurrentType,Provider,Occurrences,RecommendedAction,EvidenceSource\n"];
    for (FNVSaveDiagnosticIssue *di in report.issues) {
        NSArray<NSString *> *cols = @[
            FNVSaveSeverityLabel(di.severity),
            FNVSaveConfidenceLabel(di.confidence),
            FNVSaveCategoryLabel(di.category),
            di.affectedScript ?: @"",
            di.affectedPlugin ?: @"",
            di.affectedVariable ?: @"",
            di.affectedFunction ?: @"",
            di.savedType ?: @"",
            di.currentType ?: @"",
            opts.redactIdentifyingInfo ? @"(redacted)" : (di.sourceProvider ?: @""),
            [NSString stringWithFormat:@"%lu", (unsigned long)di.occurrenceCount],
            di.recommendedAction ?: @"",
            di.fromRuntimeLog ? @"runtime-log" : @"static-analysis",
        ];
        NSMutableArray<NSString *> *escaped = [NSMutableArray arrayWithCapacity:cols.count];
        for (NSString *c in cols) [escaped addObject:FNVSaveCSVField(c)];
        [csv appendFormat:@"%@\n", [escaped componentsJoinedByString:@","]];
    }
    return csv;
}

+ (NSString *)formatTextReport:(FNVSaveDiagnosticReport *)report
                       options:(FNVSaveExportOptions *)options {
    FNVSaveExportOptions *opts = options ?: [[FNVSaveExportOptions alloc] init];
    NSMutableString *out = [NSMutableString string];
    [out appendString:@"MacBeth — Skyrim Save Compatibility Diagnostics\n"];
    [out appendFormat:@"Save: %@\n", opts.redactIdentifyingInfo ? @"(redacted)" : (report.metadata.filename ?: @"")];
    [out appendFormat:@"Profile: %@ (%lu active plugins)\n",
                      opts.redactIdentifyingInfo ? @"(redacted)" : (report.profileName ?: @"Default"),
                      (unsigned long)report.activePluginCount];
    [out appendFormat:@"Status: %@ (complete=%@)\n",
                      FNVSaveStatusLabel(report.overallStatus), report.analysisComplete ? @"yes" : @"no"];
    [out appendFormat:@"Summary: %lu unique issues (%lu occurrences) | Missing plugins: %lu | "
                      @"Missing scripts: %lu | Removed vars: %lu | Changed var types: %lu | Stack issues: %lu (%lu frames)\n",
                      (unsigned long)report.uniqueIssuesCount, (unsigned long)report.totalOccurrencesCount,
                      (unsigned long)report.missingPluginsCount, (unsigned long)report.missingScriptTypesCount,
                      (unsigned long)report.removedVariablesCount, (unsigned long)report.changedVariableTypesCount,
                      (unsigned long)report.affectedStackIssuesCount, (unsigned long)report.affectedStackFramesCount];
    if (report.sidecarReport) {
        [out appendFormat:@"SKSE Sidecar: %@\n", report.sidecarReport.validationMessage ?: @""];
    }
    [out appendString:@"\nFindings:\n"];
    for (FNVSaveDiagnosticIssue *di in report.issues) {
        [out appendFormat:@"[%@] [%@] %@ (x%lu) — %@\n",
                          FNVSaveSeverityLabel(di.severity),
                          FNVSaveCategoryLabel(di.category),
                          di.title ?: @"",
                          (unsigned long)di.occurrenceCount,
                          di.recommendedAction ?: @""];
    }
    return out;
}

@end
