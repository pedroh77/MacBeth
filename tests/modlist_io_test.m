// Automated checks for Phase 3B: portable .macbethlist.json IO, streaming SHA-256, FOMOD headless
// replay and the Wabbajack / Nexus Collection ARM64 compatibility inspector
// (macos/FNVModlistIO.m + macos/FNVFomodInstaller.m + macos/FNVNexusClient.m).
//
// 100% offline: fixtures are written into a scratch directory, archives are packed with
// /usr/bin/bsdtar, and nothing ever touches the network.

#import <Foundation/Foundation.h>
#include <string.h>
#include <stdlib.h>

#import "FNVFomodInstaller.h"
#import "FNVModlistIO.h"
#import "FNVNexusClient.h"
#import "FNVWabbajack.h"
#import "FNVWabbajackInstall.h"
#import "FNVWabbajackProfile.h"

// Phase 3: only present when the native extension is compiled in (see FNVModlistIO.m).
#if __has_include("fme_macbeth_shim.h")
#include "fme_macbeth_shim.h"
#define FNV_TEST_HAS_FME 1
#endif

static NSUInteger gChecks = 0;
static NSUInteger gFailures = 0;

static void FNVCheck(BOOL condition, NSString *label) {
    gChecks++;
    if (condition) {
        printf("ok %lu - %s\n", (unsigned long)gChecks, label.UTF8String);
    } else {
        gFailures++;
        printf("not ok %lu - %s\n", (unsigned long)gChecks, label.UTF8String);
    }
}

#pragma mark - Fixture helpers

static NSString *gWorkRoot = nil;

static NSString *FNVWorkPath(NSString *relative) {
    return [gWorkRoot stringByAppendingPathComponent:relative];
}

static void FNVEnsureDirectory(NSString *path) {
    [NSFileManager.defaultManager createDirectoryAtPath:path
                            withIntermediateDirectories:YES
                                             attributes:nil
                                                  error:NULL];
}

static void FNVWriteData(NSString *path, NSData *data) {
    FNVEnsureDirectory(path.stringByDeletingLastPathComponent);
    if (![data writeToFile:path atomically:YES]) {
        fprintf(stderr, "fixture write failed %s\n", path.UTF8String);
        exit(2);
    }
}

static void FNVWriteText(NSString *path, NSString *text) {
    FNVWriteData(path, [text dataUsingEncoding:NSUTF8StringEncoding]);
}

static void FNVWriteJSON(NSString *path, id json) {
    NSError *error = nil;
    NSData *data = [NSJSONSerialization dataWithJSONObject:json
                                                   options:NSJSONWritingPrettyPrinted
                                                     error:&error];
    if (!data) {
        fprintf(stderr, "fixture JSON failed %s: %s\n", path.UTF8String,
                error.localizedDescription.UTF8String ?: "unknown");
        exit(2);
    }
    FNVWriteData(path, data);
}

// Packs `sourceLeaves` (files or directories inside `directory`) into a zip via /usr/bin/bsdtar.
static NSString *FNVZipItems(NSString *directory, NSArray<NSString *> *sourceLeaves, NSString *zipName) {
    NSString *zipPath = [directory stringByAppendingPathComponent:zipName];
    [NSFileManager.defaultManager removeItemAtPath:zipPath error:NULL];
    NSTask *task = [[NSTask alloc] init];
    task.executableURL = [NSURL fileURLWithPath:@"/usr/bin/bsdtar"];
    task.arguments = [@[@"-cf", zipPath, @"-C", directory] arrayByAddingObjectsFromArray:sourceLeaves];
    NSError *error = nil;
    if (![task launchAndReturnError:&error]) {
        fprintf(stderr, "bsdtar launch failed: %s\n",
                error.localizedDescription.UTF8String ?: "unknown");
        exit(2);
    }
    [task waitUntilExit];
    if (task.terminationStatus != 0) {
        fprintf(stderr, "bsdtar -cf failed for %s\n", zipPath.UTF8String);
        exit(2);
    }
    return zipPath;
}

// Packs `sourceLeaf` (a file or directory inside `directory`) into a zip via /usr/bin/bsdtar.
static NSString *FNVZipItem(NSString *directory, NSString *sourceLeaf, NSString *zipName) {
    return FNVZipItems(directory, @[sourceLeaf], zipName);
}

#pragma mark - Test 1: export -> parse round-trip

static void FNVTestExportImportRoundTrip(void) {
    NSDictionary *fomodChoices = @{
        @"Main": @{
            @"Core Files": @[@"Full HD"],
            @"Optional Patches": @[@"Patch B"],
        },
        @"Extras": @{
            @"Pick One": @[],
        },
    };

    FNVModlistEntry *first = [[FNVModlistEntry alloc] init];
    first.identifier = @"fellout";
    first.name = @"Fellout";
    first.enabled = YES;
    first.archive = @"Fellout_1_21R2-2672.7z";
    first.archiveSha256 = @"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
    first.nexusModId = 2672;
    first.nexusFileId = 1000123;
    first.version = @"1.21R2";
    first.author = @"Some Author";
    first.hasX86Dll = NO;

    FNVModlistEntry *second = [[FNVModlistEntry alloc] init];
    second.identifier = @"fomod-mod";
    second.name = @"FOMOD Mod";
    second.enabled = NO;
    second.archive = @"FomodMod-42-1.rar";
    second.nexusModId = 42;
    second.version = @"1.0";
    second.hasX86Dll = YES;
    second.fomodChoices = fomodChoices;

    FNVModlistDocument *doc = [[FNVModlistDocument alloc] init];
    doc.format = @"macbeth-modlist";
    doc.version = 1;
    doc.gameDir = @"FalloutNV";
    doc.profileName = @"Default";
    doc.exportedAt = @"2025-01-02T03:04:05Z";
    doc.archiveInvalidation = YES;
    doc.mods = @[first, second];
    doc.plugins = @[@"FalloutNV.esm", @"Fellout.esp"];
    doc.manualPlugins = @[@"Manual.esm"];

    NSError *error = nil;
    NSData *data = [FNVModlistIO exportModlistDocument:doc outError:&error];
    FNVCheck(data.length > 0 && error == nil, @"exportModlistDocument produces JSON");

    id json = data.length ? [NSJSONSerialization JSONObjectWithData:data options:0 error:NULL] : nil;
    FNVCheck([json isKindOfClass:NSDictionary.class], @"exported data is a JSON object");
    FNVCheck([json[@"format"] isEqualToString:@"macbeth-modlist"], @"exported format tag");
    FNVCheck([json[@"version"] integerValue] == 1, @"exported version is 1");

    FNVModlistDocument *parsed = [FNVModlistIO parseModlistData:data outError:&error];
    FNVCheck(parsed != nil, @"parseModlistData accepts the exported document");
    if (!parsed) return;

    FNVCheck([parsed.format isEqualToString:@"macbeth-modlist"], @"parsed format");
    FNVCheck(parsed.version == 1, @"parsed version");
    FNVCheck([parsed.gameDir isEqualToString:@"FalloutNV"], @"parsed gameDir");
    FNVCheck([parsed.profileName isEqualToString:@"Default"], @"parsed profileName");
    FNVCheck([parsed.exportedAt isEqualToString:@"2025-01-02T03:04:05Z"], @"parsed exportedAt");
    FNVCheck(parsed.archiveInvalidation, @"parsed archiveInvalidation");
    FNVCheck(parsed.mods.count == 2, @"parsed both mods (priority order preserved)");

    FNVModlistEntry *parsedFirst = parsed.mods.firstObject;
    FNVCheck([parsedFirst.identifier isEqualToString:@"fellout"], @"mod identifier round-trips");
    FNVCheck([parsedFirst.name isEqualToString:@"Fellout"], @"mod name round-trips");
    FNVCheck(parsedFirst.enabled, @"mod enabled flag round-trips");
    FNVCheck([parsedFirst.archive isEqualToString:@"Fellout_1_21R2-2672.7z"], @"archive round-trips");
    FNVCheck([parsedFirst.archiveSha256 isEqualToString:first.archiveSha256],
             @"archiveSha256 round-trips");
    FNVCheck(parsedFirst.nexusModId == 2672 && parsedFirst.nexusFileId == 1000123,
             @"Nexus ids round-trip");
    FNVCheck([parsedFirst.version isEqualToString:@"1.21R2"], @"version round-trips");
    FNVCheck([parsedFirst.author isEqualToString:@"Some Author"], @"author round-trips");
    FNVCheck(!parsedFirst.hasX86Dll, @"hasX86Dll=false round-trips");
    FNVCheck(parsedFirst.fomodChoices == nil, @"no fomodChoices key for a plain mod");

    FNVModlistEntry *parsedSecond = parsed.mods.lastObject;
    FNVCheck(!parsedSecond.enabled, @"disabled mod round-trips");
    FNVCheck(parsedSecond.hasX86Dll, @"hasX86Dll=true round-trips");
    FNVCheck([parsedSecond.fomodChoices isEqual:fomodChoices], @"fomodChoices round-trips verbatim");
    FNVCheck([[parsedSecond.fomodChoices[@"Extras"][@"Pick One"] description] isEqualToString:@"()"] ||
             [(NSArray *)parsedSecond.fomodChoices[@"Extras"][@"Pick One"] count] == 0,
             @"explicit None (empty array) survives the round-trip");

    FNVCheck([parsed.plugins isEqualToArray:(@[@"FalloutNV.esm", @"Fellout.esp"])],
             @"enabled plugins round-trip in order");
    FNVCheck([parsed.manualPlugins isEqualToArray:@[@"Manual.esm"]], @"manualPlugins round-trip");

    // A foreign / broken document must be rejected with an error, not a crash.
    NSError *badError = nil;
    NSData *bad = [NSData dataWithBytes:"{\"format\":\"other\",\"mods\":[]}" length:27];
    FNVCheck([FNVModlistIO parseModlistData:bad outError:&badError] == nil && badError != nil,
             @"unknown format is rejected with an error");
    badError = nil;
    FNVCheck([FNVModlistIO parseModlistData:[NSData data] outError:&badError] == nil &&
             badError != nil, @"empty data is rejected with an error");
}

#pragma mark - Test 1b: optional reshadePreset (backward-compatible v1)

static void FNVTestReShadePresetField(void) {
    FNVModlistDocument *doc = [[FNVModlistDocument alloc] init];
    doc.format = @"macbeth-modlist";
    doc.version = 1;
    doc.gameDir = @"FalloutNV";
    doc.profileName = @"Default";
    doc.mods = @[];
    doc.plugins = @[];
    doc.manualPlugins = @[];
    doc.reshadePreset = @"Cinematic.ini";

    NSError *error = nil;
    NSData *data = [FNVModlistIO exportModlistDocument:doc outError:&error];
    FNVCheck(data.length > 0 && error == nil, @"export with reshadePreset succeeds");
    id json = data.length ? [NSJSONSerialization JSONObjectWithData:data options:0 error:NULL] : nil;
    FNVCheck([json[@"reshadePreset"] isEqualToString:@"Cinematic.ini"], @"reshadePreset exported when set");
    FNVCheck([json[@"version"] integerValue] == 1, @"reshadePreset keeps schema version 1");

    FNVModlistDocument *parsed = [FNVModlistIO parseModlistData:data outError:&error];
    FNVCheck([parsed.reshadePreset isEqualToString:@"Cinematic.ini"], @"reshadePreset round-trips");

    doc.reshadePreset = @"";
    data = [FNVModlistIO exportModlistDocument:doc outError:&error];
    json = data.length ? [NSJSONSerialization JSONObjectWithData:data options:0 error:NULL] : nil;
    FNVCheck(json != nil && json[@"reshadePreset"] == nil, @"empty reshadePreset is omitted from JSON");

    NSData *legacy = [NSData dataWithBytes:"{\"format\":\"macbeth-modlist\",\"version\":1,"
                                           "\"mods\":[],\"plugins\":[],\"manualPlugins\":[]}"
                                    length:strlen("{\"format\":\"macbeth-modlist\",\"version\":1,"
                                                  "\"mods\":[],\"plugins\":[],\"manualPlugins\":[]}")];
    parsed = [FNVModlistIO parseModlistData:legacy outError:&error];
    FNVCheck(parsed != nil && error == nil, @"v1 JSON without reshadePreset parses");
    FNVCheck(parsed != nil && [parsed.reshadePreset isEqualToString:@""],
             @"v1 JSON without reshadePreset yields @\"\"");
}

#pragma mark - Test 2: streaming SHA-256 and local archive lookup

static void FNVTestSHA256AndLocate(void) {
    // Known-answer test: "abc" -> ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad
    NSString *abcPath = FNVWorkPath(@"hash/abc.txt");
    FNVWriteText(abcPath, @"abc");
    NSString *abcDigest = [FNVModlistIO sha256ForFileAtPath:abcPath];
    FNVCheck([abcDigest isEqualToString:
        @"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"],
        @"sha256ForFileAtPath matches the known SHA-256 of \"abc\"");

    // A payload larger than the 64 KiB streaming chunk (200000 bytes of 'a').
    NSMutableData *large = [NSMutableData dataWithLength:200000];
    memset(large.mutableBytes, 'a', large.length);
    NSString *largePath = FNVWorkPath(@"hash/large.bin");
    FNVWriteData(largePath, large);
    NSString *largeDigest = [FNVModlistIO sha256ForFileAtPath:largePath];
    FNVCheck(largeDigest.length == 64, @"chunked hashing of a 200 KB file yields 64 hex chars");
    FNVCheck([largeDigest isEqualToString:largeDigest.lowercaseString], @"digest is lowercase hex");

    NSTask *shasum = [[NSTask alloc] init];
    shasum.executableURL = [NSURL fileURLWithPath:@"/usr/bin/shasum"];
    shasum.arguments = @[@"-a", @"256", largePath];
    NSPipe *pipe = [NSPipe pipe];
    shasum.standardOutput = pipe;
    [shasum launch];
    NSData *out = [pipe.fileHandleForReading readDataToEndOfFile];
    [shasum waitUntilExit];
    NSString *expected = [[[NSString alloc] initWithData:out encoding:NSUTF8StringEncoding]
        componentsSeparatedByString:@" "].firstObject;
    FNVCheck(expected.length == 64 && [expected isEqualToString:largeDigest],
             @"chunked digest matches shasum -a 256 for a multi-chunk file");

    FNVCheck([FNVModlistIO sha256ForFileAtPath:FNVWorkPath(@"hash/missing.bin")] == nil,
             @"sha256ForFileAtPath returns nil for a missing file");
    FNVCheck([FNVModlistIO sha256ForFileAtPath:FNVWorkPath(@"hash")] == nil,
             @"sha256ForFileAtPath returns nil for a directory");

    // locateLocalArchiveForEntry: by (case-insensitive) file name, then by SHA-256 after a rename.
    NSString *downloads = FNVWorkPath(@"Downloads/FalloutNV");
    FNVEnsureDirectory(downloads);
    NSString *archivePath = [downloads stringByAppendingPathComponent:@"SomeMod-100-1.7z"];
    FNVWriteText(archivePath, @"archive-payload-for-sha-matching");
    NSString *archiveSha = [FNVModlistIO sha256ForFileAtPath:archivePath];
    FNVCheck(archiveSha.length == 64, @"fixture archive hashed");

    FNVModlistEntry *entry = [[FNVModlistEntry alloc] init];
    entry.identifier = @"somemod";
    entry.archive = @"SomeMod-100-1.7z";
    entry.archiveSha256 = archiveSha;
    NSString *found = [FNVModlistIO locateLocalArchiveForEntry:entry
                                                  downloadsDir:[NSURL fileURLWithPath:downloads]];
    FNVCheck([found isEqualToString:archivePath], @"locate by exact archive file name");

    entry.archive = @"SOMEMOD-100-1.7Z";
    found = [FNVModlistIO locateLocalArchiveForEntry:entry
                                        downloadsDir:[NSURL fileURLWithPath:downloads]];
    FNVCheck([found isEqualToString:archivePath], @"locate by case-insensitive archive file name");

    // Rename the cached file: only the SHA-256 can identify it now.
    NSString *renamed = [downloads stringByAppendingPathComponent:@"renamed-download.7z"];
    FNVCheck([NSFileManager.defaultManager moveItemAtPath:archivePath toPath:renamed error:NULL],
             @"fixture archive renamed");
    entry.archive = @"SomeMod-100-1.7z";
    found = [FNVModlistIO locateLocalArchiveForEntry:entry
                                        downloadsDir:[NSURL fileURLWithPath:downloads]];
    FNVCheck([found isEqualToString:renamed], @"locate falls back to the SHA-256 scan after a rename");

    entry.archiveSha256 = @"ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff";
    FNVCheck([FNVModlistIO locateLocalArchiveForEntry:entry
                                         downloadsDir:[NSURL fileURLWithPath:downloads]] == nil,
             @"locate returns nil when neither name nor digest matches");
}

#pragma mark - Test 3: FOMOD headless replay

static NSString *FNVReplayPackage(void) {
    NSString *pkg = FNVWorkPath(@"Pkg/ReplayMod");
    FNVWriteText([pkg stringByAppendingPathComponent:@"OptionA/a.esp"], @"a");
    FNVWriteText([pkg stringByAppendingPathComponent:@"OptionB/b.esp"], @"b");
    FNVWriteText([pkg stringByAppendingPathComponent:@"OptionB/b.ini"], @"b-ini");
    FNVWriteText([pkg stringByAppendingPathComponent:@"Base/base.esp"], @"base");
    FNVWriteText([pkg stringByAppendingPathComponent:@"fomod/info.xml"],
                 @"<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
                 @"<fomod><Name>Replay Mod</Name><Author>Replay Author</Author>"
                 @"<Version>3.1</Version></fomod>\n");
    FNVWriteText([pkg stringByAppendingPathComponent:@"fomod/ModuleConfig.xml"],
        @"<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
        @"<config>\n"
        @"  <moduleName>Replay Mod</moduleName>\n"
        @"  <requiredInstallFiles>\n"
        @"    <file source=\"Base/base.esp\" destination=\"\"/>\n"
        @"  </requiredInstallFiles>\n"
        @"  <installSteps order=\"Explicit\">\n"
        @"    <installStep name=\"Main Files\">\n"
        @"      <optionalFileGroups order=\"Explicit\">\n"
        @"        <group name=\"Core\" type=\"SelectExactlyOne\">\n"
        @"          <plugins order=\"Explicit\">\n"
        @"            <plugin name=\"Option A\">\n"
        @"              <description>Default choice.</description>\n"
        @"              <files><folder source=\"OptionA\" destination=\"\"/></files>\n"
        @"              <typeDescriptor><type name=\"Recommended\"/></typeDescriptor>\n"
        @"            </plugin>\n"
        @"            <plugin name=\"Option B\">\n"
        @"              <description>Non-default choice.</description>\n"
        @"              <files><folder source=\"OptionB\" destination=\"\"/></files>\n"
        @"              <conditionFlags><flag name=\"coreChoice\">b</flag></conditionFlags>\n"
        @"              <typeDescriptor><type name=\"Optional\"/></typeDescriptor>\n"
        @"            </plugin>\n"
        @"          </plugins>\n"
        @"        </group>\n"
        @"        <group name=\"Extras\" type=\"SelectAtMostOne\">\n"
        @"          <plugins>\n"
        @"            <plugin name=\"Extra A\">\n"
        @"              <description>Optional extra.</description>\n"
        @"              <files><file source=\"OptionA/a.esp\" destination=\"extras/\"/></files>\n"
        @"              <typeDescriptor><type name=\"Optional\"/></typeDescriptor>\n"
        @"            </plugin>\n"
        @"          </plugins>\n"
        @"        </group>\n"
        @"      </optionalFileGroups>\n"
        @"    </installStep>\n"
        @"  </installSteps>\n"
        @"  <conditionalFileInstalls>\n"
        @"    <patterns>\n"
        @"      <pattern>\n"
        @"        <dependencies>\n"
        @"          <flagDependency flag=\"coreChoice\" value=\"b\"/>\n"
        @"        </dependencies>\n"
        @"        <files><file source=\"OptionB/b.ini\" destination=\"config/\"/></files>\n"
        @"      </pattern>\n"
        @"    </patterns>\n"
        @"  </conditionalFileInstalls>\n"
        @"</config>\n");
    return pkg;
}

static BOOL FNVPlanHasSource(FNVFomodInstallPlan *plan, NSString *source) {
    for (FNVFomodCopyOp *op in plan.operations) {
        if ([op.source isEqualToString:source]) return YES;
    }
    return NO;
}

// True when the plan installs `relativePath`, either as a direct <file> operation or via a <folder>
// operation whose source directory contains it.
static BOOL FNVPlanInstalls(FNVFomodInstallPlan *plan, NSString *relativePath) {
    for (FNVFomodCopyOp *op in plan.operations) {
        if ([op.source isEqualToString:relativePath]) return YES;
        if (!op.isFolder) continue;
        if (op.source.length == 0) return YES;   // whole-package folder
        if ([relativePath hasPrefix:[op.source stringByAppendingString:@"/"]]) return YES;
    }
    return NO;
}

static void FNVTestFomodReplay(void) {
    NSString *pkg = FNVReplayPackage();
    NSString *config = [pkg stringByAppendingPathComponent:@"fomod/ModuleConfig.xml"];

    // Defaults first: Option A is the Recommended plugin, so it wins by default.
    NSError *error = nil;
    FNVFomodInstallPlan *defaultPlan = [FNVFomodInstaller evaluateDefaultPlanForPackageRoot:pkg
                                                                                 configPath:config
                                                                             fileStateBlock:nil
                                                                                   outError:&error];
    FNVCheck(defaultPlan != nil, @"default FOMOD plan parses");
    FNVCheck(FNVPlanInstalls(defaultPlan, @"OptionA/a.esp"),
             @"default selection installs Option A");
    FNVCheck(!FNVPlanInstalls(defaultPlan, @"OptionB/b.esp"),
             @"default selection skips Option B");
    FNVCheck([defaultPlan.selectedChoices[@"Main Files"][@"Core"] isEqualToArray:@[@"Option A"]],
             @"plan.selectedChoices records the default pick");
    FNVCheck([(NSArray *)defaultPlan.selectedChoices[@"Main Files"][@"Extras"] count] == 0,
             @"empty array records the explicit None of SelectAtMostOne");

    // Replay a recorded non-default selection: Option B everywhere + explicit None for Extras.
    NSDictionary *choices = @{
        @"Main Files": @{
            @"Core": @[@"Option B"],
            @"Extras": @[],
        },
    };
    error = nil;
    FNVFomodInstallPlan *replay =
        [FNVFomodInstaller replayPlanForPackageRoot:pkg
                                         configPath:config
                                    selectedChoices:choices
                                     fileStateBlock:nil
                                           outError:&error];
    FNVCheck(replay != nil && error == nil, @"replayPlanForPackageRoot returns a plan");
    if (!replay) return;

    FNVCheck(FNVPlanInstalls(replay, @"OptionB/b.esp"), @"replay installs Option B's files");
    FNVCheck(!FNVPlanInstalls(replay, @"OptionA/a.esp"),
             @"replay skips the default Option A files");
    FNVCheck(FNVPlanHasSource(replay, @"Base/base.esp"), @"replay keeps requiredInstallFiles");
    FNVCheck(FNVPlanHasSource(replay, @"OptionB/b.ini"),
             @"replay applies condition flags so conditionalFileInstalls run");
    FNVCheck([replay.modName isEqualToString:@"Replay Mod"], @"replay keeps the module name");
    FNVCheck([replay.author isEqualToString:@"Replay Author"], @"replay keeps info.xml author");
    FNVCheck([replay.version isEqualToString:@"3.1"], @"replay keeps info.xml version");
    FNVCheck([replay.selectedChoices[@"Main Files"][@"Core"] isEqualToArray:@[@"Option B"]],
             @"replayed plan records the replayed selection");

    // Case-insensitive matching of group and plugin names, plus a stringified step index key.
    NSDictionary *loose = @{
        @"0": @{@"core": @[@"option b"]},
    };
    FNVFomodInstallPlan *loosePlan =
        [FNVFomodInstaller replayPlanForPackageRoot:pkg
                                         configPath:config
                                    selectedChoices:loose
                                     fileStateBlock:nil
                                           outError:&error];
    FNVCheck(loosePlan != nil && FNVPlanInstalls(loosePlan, @"OptionB/b.esp"),
             @"replay matches step by index, group/plugin names case-insensitively");

    // An unknown/other selection falls back to the default for that group instead of failing.
    NSDictionary *partial = @{ @"Main Files": @{ @"Core": @[@"No Such Option"] } };
    FNVFomodInstallPlan *partialPlan =
        [FNVFomodInstaller replayPlanForPackageRoot:pkg
                                         configPath:config
                                    selectedChoices:partial
                                     fileStateBlock:nil
                                           outError:&error];
    FNVCheck(partialPlan != nil && FNVPlanInstalls(partialPlan, @"OptionA/a.esp"),
             @"an unsatisfiable record falls back to the group default");

    error = nil;
    FNVCheck([FNVFomodInstaller replayPlanForPackageRoot:pkg
                                             configPath:[pkg stringByAppendingPathComponent:@"nope.xml"]
                                        selectedChoices:choices
                                         fileStateBlock:nil
                                               outError:&error] == nil && error != nil,
             @"replay of a missing ModuleConfig.xml fails with an error");

    // Materialize the replayed plan and check the files on disk.
    NSString *destination = FNVWorkPath(@"Pkg/installed");
    FNVEnsureDirectory(destination);
    NSMutableArray<NSString *> *plugins = [NSMutableArray array];
    BOOL applied = [FNVFomodInstaller applyPlan:replay
                                   packageRoot:pkg
                                destinationDir:destination
                              installedPlugins:plugins];
    FNVCheck(applied, @"replayed plan materializes");
    FNVCheck([NSFileManager.defaultManager fileExistsAtPath:
                  [destination stringByAppendingPathComponent:@"b.esp"]],
             @"Option B's esp is copied into the destination");
    FNVCheck(![NSFileManager.defaultManager fileExistsAtPath:
                  [destination stringByAppendingPathComponent:@"a.esp"]],
             @"Option A's esp is not copied into the destination");
    FNVCheck([NSFileManager.defaultManager fileExistsAtPath:
                  [destination stringByAppendingPathComponent:@"config/b.ini"]],
             @"conditional file lands in config/");
}

#pragma mark - Test 4: Nexus Collection inspection

static NSDictionary *FNVCollectionFixture(void) {
    return @{
        @"info": @{
            @"name": @"FNV ARM64 Essentials",
            @"author": @"Collection Curator",
            @"domainName": @"newvegas",
            @"summary": @"A small synthetic collection for offline tests.",
            @"version": @"1.4",
        },
        @"mods": @[
            @{
                @"name": @"JIP LN NVSE Plugin",
                @"version": @"57.3",
                @"author": @"jazzisparis",
                @"source": @{@"type": @"nexus", @"modId": @(58277), @"fileId": @(100001),
                             @"logicalFilename": @"JIP_LN_NVSE-58277-57-3.7z",
                             @"url": @"https://www.nexusmods.com/newvegas/mods/58277"},
            },
            @{
                @"name": @"ENBSeries",
                @"version": @"0.496",
                @"author": @"BorisVorontsov",
                @"source": @{@"type": @"nexus", @"modId": @(55606), @"fileId": @(100002),
                             @"logicalFilename": @"ENBSeries-55606-0-496.7z"},
            },
            @{
                @"name": @"Stewie Tweaks",
                @"version": @"8.1",
                @"author": @"Stewie",
                @"source": @{@"type": @"nexus", @"modId": @(74359), @"fileId": @(100003),
                             @"logicalFilename": @"StewieTweaks-74359-8-1.7z"},
            },
            @{
                @"name": @"Fellout",
                @"version": @"1.21R2",
                @"author": @"Hattix",
                @"source": @{@"type": @"nexus", @"modId": @(2672), @"fileId": @(100004),
                             @"logicalFilename": @"Fellout_1_21R2-2672.7z"},
            },
            @{
                @"name": @"NMC Textures",
                @"version": @"1.0",
                @"author": @"NeilMc",
                @"source": @{@"type": @"nexus", @"modId": @(43135), @"fileId": @(100005),
                             @"logicalFilename": @"NMC_Textures-43135-1-0.7z"},
            },
        ],
    };
}

static FNVExternalModItem *FNVFindItem(FNVExternalModlistReport *report, NSString *nameFragment) {
    for (FNVExternalModItem *item in report.items) {
        if ([item.name rangeOfString:nameFragment options:NSCaseInsensitiveSearch].location != NSNotFound) {
            return item;
        }
    }
    return nil;
}

static void FNVTestNexusCollection(void) {
    NSString *dir = FNVWorkPath(@"Collection");
    FNVEnsureDirectory(dir);
    NSString *collectionPath = [dir stringByAppendingPathComponent:@"collection.json"];
    FNVWriteJSON(collectionPath, FNVCollectionFixture());

    NSString *downloads = FNVWorkPath(@"Downloads/FalloutNV");
    FNVEnsureDirectory(downloads);
    // Fellout is already cached: its inspection must resolve the local archive.
    FNVWriteText([downloads stringByAppendingPathComponent:@"Fellout_1_21R2-2672.7z"], @"fellout");

    NSError *error = nil;
    FNVExternalModlistReport *report =
        [FNVModlistIO inspectExternalModlistAtURL:[NSURL fileURLWithPath:collectionPath]
                                          gameDir:@"FalloutNV"
                                     downloadsDir:[NSURL fileURLWithPath:downloads]
                                         outError:&error];
    FNVCheck(report != nil && error == nil, @"collection.json is inspected");
    if (!report) return;

    FNVCheck([report.sourceFormat isEqualToString:@"Nexus Collection"], @"source format is Nexus Collection");
    FNVCheck([report.title isEqualToString:@"FNV ARM64 Essentials"], @"collection name parsed");
    FNVCheck([report.author isEqualToString:@"Collection Curator"], @"collection author parsed");
    FNVCheck([report.game isEqualToString:@"newvegas"], @"collection domainName parsed");
    FNVCheck([report.version isEqualToString:@"1.4"], @"collection version parsed");
    FNVCheck([report.summary containsString:@"synthetic collection"], @"collection summary parsed");
    FNVCheck(report.totalCount == 5, @"collection counts all five mods");

    FNVExternalModItem *jip = FNVFindItem(report, @"JIP LN");
    FNVCheck(jip != nil && jip.compatibility == FNVModCompatWarningX86Dll,
             @"JIP LN NVSE is flagged as an x86 DLL mod");
    FNVCheck(jip.nexusModId == 58277 && jip.nexusFileId == 100001, @"JIP LN Nexus ids parsed");
    FNVCheck([jip.archiveName isEqualToString:@"JIP_LN_NVSE-58277-57-3.7z"],
             @"JIP LN logicalFilename parsed");
    FNVCheck(jip.compatReason.length > 0, @"JIP LN carries an explanation");

    FNVExternalModItem *enb = FNVFindItem(report, @"ENBSeries");
    FNVCheck(enb != nil && enb.compatibility == FNVModCompatWarningX86Dll,
             @"ENBSeries is flagged as an x86 DLL mod");

    FNVExternalModItem *stewie = FNVFindItem(report, @"Stewie");
    FNVCheck(stewie != nil && stewie.compatibility == FNVModCompatWarningX86Dll,
             @"Stewie Tweaks is flagged as an x86 DLL mod");

    FNVExternalModItem *fellout = FNVFindItem(report, @"Fellout");
    FNVCheck(fellout != nil && fellout.compatibility == FNVModCompatCompatible,
             @"Fellout is compatible");
    FNVCheck([fellout.localArchivePath isEqualToString:
                  [downloads stringByAppendingPathComponent:@"Fellout_1_21R2-2672.7z"]],
             @"Fellout's cached archive is detected in Downloads/");

    FNVExternalModItem *nmc = FNVFindItem(report, @"NMC Textures");
    FNVCheck(nmc != nil && nmc.compatibility == FNVModCompatCompatible, @"NMC Textures is compatible");
    FNVCheck(nmc.localArchivePath.length == 0, @"NMC Textures has no cached archive");

    FNVCheck(report.compatibleCount == 2, @"collection compatible count is 2");
    FNVCheck(report.incompatibleCount == 3, @"collection x86 warning count is 3");
    FNVCheck(report.localAvailableCount == 1, @"collection local cache count is 1");

    NSString *text = [FNVModlistIO formatExternalReport:report];
    FNVCheck([text containsString:@"Nexus Collection"], @"report text has the source format");
    FNVCheck([text containsString:@"JIP LN NVSE"], @"report text lists the mods");
    FNVCheck([text containsString:@"[cached]"], @"report text marks cached archives");

    // A .7z/.zip that merely contains collection.json must resolve the same way.
    NSString *zipPath = FNVZipItem(dir, @"collection.json", @"collection.zip");
    error = nil;
    FNVExternalModlistReport *zipReport =
        [FNVModlistIO inspectExternalModlistAtURL:[NSURL fileURLWithPath:zipPath]
                                          gameDir:@"FalloutNV"
                                     downloadsDir:[NSURL fileURLWithPath:downloads]
                                         outError:&error];
    FNVCheck(zipReport != nil && zipReport.totalCount == 5,
             @"collection.json inside a .zip archive is inspected");
    FNVCheck([zipReport.title isEqualToString:@"FNV ARM64 Essentials"],
             @"zipped collection keeps its metadata");
}

#pragma mark - Test 5: synthetic Wabbajack package

static NSDictionary *FNWabbajackFixture(void) {
    return @{
        @"Name": @"NV Test List",
        @"Author": @"Wabbajack Tester",
        @"Version": @"2.5.1",
        @"GameType": @"FalloutNV",
        @"Description": @"Synthetic Wabbajack modlist for offline tests.",
        @"Archives": @[
            @{
                @"Name": @"JIP_LN_NVSE-58277-57-3.7z",
                @"Hash": @"AAAA1111",
                @"State": @{@"$type": @"NexusDownloader+State,Nexus",
                            @"ModID": @58277, @"FileID": @100001, @"GameName": @"FalloutNV",
                            @"Author": @"jazzisparis", @"Name": @"JIP LN NVSE Plugin",
                            @"Version": @"57.3",
                            @"Url": @"https://www.nexusmods.com/newvegas/mods/58277"},
            },
            @{
                @"Name": @"Fellout_1_21R2-2672.7z",
                @"Hash": @"BBBB2222",
                @"State": @{@"$type": @"NexusDownloader+State,Nexus",
                            @"ModID": @2672, @"FileID": @100004, @"GameName": @"FalloutNV",
                            @"Author": @"Hattix", @"Name": @"Fellout", @"Version": @"1.21R2"},
            },
            @{
                @"Name": @"NMC_Textures-43135-1-0.7z",
                @"Hash": @"CCCC3333",
                @"State": @{@"$type": @"HttpDownloader+State,Http",
                            @"Url": @"https://example.invalid/NMC_Textures-43135-1-0.7z"},
            },
            @{
                @"Name": @"Engine_Fixes-99999-1-0.7z",
                @"Hash": @"DDDD4444",
                @"State": @{@"$type": @"NexusDownloader+State,Nexus",
                            @"ModID": @99999, @"FileID": @100099, @"GameName": @"FalloutNV",
                            @"Author": @"someone", @"Name": @"Unofficial Engine Fixes",
                            @"Version": @"1.0"},
            },
        ],
        @"Directives": @[
            @{@"$type": @"PatchedFromArchive+Directive,Directives",
              @"ArchiveName": @"Fellout_1_21R2-2672.7z",
              @"PatchFileName": @"patches/fellout.patch"},
            @{@"$type": @"CreateBSA+Directive,Directives",
              @"TempFile": @"temp.bsa"},
            @{@"$type": @"PatchedFromArchive+Directive,Directives",
              @"ArchiveName": @"JIP_LN_NVSE-58277-57-3.7z",
              @"PatchFileName": @"patches/jip.patch"},
        ],
    };
}

static void FNVTestWabbajack(void) {
    NSString *dir = FNVWorkPath(@"Wabbajack");
    FNVEnsureDirectory(dir);

    // Wabbajack writes its "-modlist" JSON under the literal name "modlist".
    NSString *staging = [dir stringByAppendingPathComponent:@"staging"];
    FNVWriteJSON([staging stringByAppendingPathComponent:@"modlist"], FNWabbajackFixture());
    NSString *packagePath = FNVZipItem(dir, @"staging", @"NV_Test_List.wabbajack");
    FNVCheck([[NSFileManager defaultManager] fileExistsAtPath:packagePath],
             @"synthetic .wabbajack package created with bsdtar");

    NSString *downloads = FNVWorkPath(@"Downloads/Wabbajack");
    FNVEnsureDirectory(downloads);
    NSString *cachedFallout = [downloads stringByAppendingPathComponent:@"Fellout_1_21R2-2672.7z"];
    FNVWriteText(cachedFallout, @"wabbajack-cached-fellout");

    NSError *error = nil;
    FNVExternalModlistReport *report =
        [FNVModlistIO inspectExternalModlistAtURL:[NSURL fileURLWithPath:packagePath]
                                          gameDir:@"FalloutNV"
                                     downloadsDir:[NSURL fileURLWithPath:downloads]
                                         outError:&error];
    FNVCheck(report != nil && error == nil, @".wabbajack package is inspected");
    if (!report) return;

    FNVCheck([report.sourceFormat isEqualToString:@"Wabbajack"], @"source format is Wabbajack");
    FNVCheck([report.title isEqualToString:@"NV Test List"], @"Wabbajack Name parsed");
    FNVCheck([report.author isEqualToString:@"Wabbajack Tester"], @"Wabbajack Author parsed");
    FNVCheck([report.version isEqualToString:@"2.5.1"], @"Wabbajack Version parsed");
    FNVCheck([report.game isEqualToString:@"FalloutNV"], @"Wabbajack GameType parsed");
    FNVCheck(report.totalCount == 4, @"Wabbajack counts every archive");

    FNVExternalModItem *fellout = FNVFindItem(report, @"Fellout");
    FNVCheck(fellout != nil, @"Fellout archive parsed from the Wabbajack list");
    if (fellout) {
        FNVCheck([fellout.localArchivePath isEqualToString:cachedFallout],
                 @"Wabbajack item matches the local Downloads cache");
        FNVCheck(fellout.compatibility == FNVModCompatWarningPatchOrTool,
                 @"a PatchedFromArchive target is reported as a patch warning");
    }

    FNVExternalModItem *jip = FNVFindItem(report, @"JIP LN");
    FNVCheck(jip != nil, @"JIP LN archive parsed");
    if (jip) {
        FNVCheck(jip.nexusModId == 58277 && jip.nexusFileId == 100001,
                 @"Wabbajack State ModID/FileID parsed");
        FNVCheck(jip.compatibility != FNVModCompatCompatible,
                 @"JIP LN is counted as needing attention");
        FNVCheck(jip.compatReason.length > 0, @"JIP LN carries a reason");
    }

    FNVExternalModItem *nmc = FNVFindItem(report, @"NMC");
    FNVCheck(nmc != nil && nmc.compatibility == FNVModCompatCompatible,
             @"NMC Textures stays compatible");
    if (nmc) {
        FNVCheck([nmc.directURL isEqualToString:@"https://example.invalid/NMC_Textures-43135-1-0.7z"],
                 @"Wabbajack direct URL parsed");
    }

    FNVExternalModItem *fixes = FNVFindItem(report, @"Engine Fixes");
    FNVCheck(fixes != nil && fixes.compatibility == FNVModCompatWarningX86Dll,
             @"Engine Fixes is flagged as an x86 DLL mod");

    FNVCheck(report.patchWarningCount == 2, @"two PatchedFromArchive directives are counted");
    FNVCheck(report.localAvailableCount == 1, @"one Wabbajack archive is cached locally");
    FNVCheck(report.compatibleCount + report.incompatibleCount == report.totalCount,
             @"Wabbajack compatible + incompatible covers every item");

    NSString *text = [FNVModlistIO formatExternalReport:report];
    FNVCheck([text containsString:@"Wabbajack"], @"Wabbajack report text has the source format");
    FNVCheck([text containsString:@"binary patch directive"], @"Wabbajack report mentions patches");

    // A raw (unpacked) Wabbajack JSON must be recognized by its Archives/Directives keys.
    NSString *rawPath = [dir stringByAppendingPathComponent:@"modlist.json"];
    FNVWriteJSON(rawPath, FNWabbajackFixture());
    error = nil;
    FNVExternalModlistReport *rawReport =
        [FNVModlistIO inspectExternalModlistAtURL:[NSURL fileURLWithPath:rawPath]
                                          gameDir:@"FalloutNV"
                                     downloadsDir:[NSURL fileURLWithPath:downloads]
                                         outError:&error];
    FNVCheck(rawReport != nil && [rawReport.sourceFormat isEqualToString:@"Wabbajack"],
             @"a raw Wabbajack modlist.json is recognized");
    FNVCheck(rawReport.totalCount == 4, @"raw Wabbajack JSON keeps all archives");

    // Unsupported input must fail cleanly with an error.
    NSString *junkPath = [dir stringByAppendingPathComponent:@"junk.json"];
    FNVWriteJSON(junkPath, @{@"hello": @"world"});
    error = nil;
    FNVCheck([FNVModlistIO inspectExternalModlistAtURL:[NSURL fileURLWithPath:junkPath]
                                              gameDir:@"FalloutNV"
                                         downloadsDir:[NSURL fileURLWithPath:downloads]
                                             outError:&error] == nil && error != nil,
             @"an unrecognized JSON list is rejected with an error");
}

#pragma mark - Test 6: compatibility keyword table

static void FNVTestCompatibilityKeywords(void) {
    NSArray<NSString *> *flagged = @[
        @"xNVSE", @"JIP LN NVSE", @"JohnnyGuitar NVSE", @"Stewie Tweaks", @"lStewieAl's Tweaks",
        @"NVTF", @"New Vegas Tick Fix", @"NVHR", @"Heap Replacer", @"Crash Logger", @"ENBSeries",
        @"ReShade", @"DXVK", @"Command Extender", @"kNVSE", @"ShowOff", @"Yvileaps Engine Fixes",
        @"Address Library", @"MCM Helper", @"SkyUI", @"OBGE", @"4GB Patch", @"Mod Limit Fix",
        @"F4SE Script Extender", @"some dll plugin",
    ];
    // With the native extension compiled in, the families it supplies itself are reported as
    // FNVModCompatProvidedByFme instead of an x86 warning; both are "flagged, with a reason".
    BOOL fme = NO;
#ifdef FNV_TEST_HAS_FME
    fme = fme_macbeth_compat_available() != 0;
#endif
    NSMutableArray<NSString *> *failures = [NSMutableArray array];
    for (NSString *name in flagged) {
        NSString *reason = nil;
        FNVModCompatStatus status =
            [FNVModlistIO analyzeCompatibilityForModName:name archiveName:nil reason:&reason];
        BOOL flaggedOk = status == FNVModCompatWarningX86Dll ||
                         (fme && status == FNVModCompatProvidedByFme);
        if (!flaggedOk || reason.length == 0) [failures addObject:name];
    }
    FNVCheck(failures.count == 0, [NSString stringWithFormat:@"all x86 DLL keyword families are flagged%@",
        failures.count ? [NSString stringWithFormat:@" (missed: %@)",
                          [failures componentsJoinedByString:@", "]] : @""]);

    NSArray<NSString *> *plain = @[@"Fellout", @"NMC Textures", @"Weapon Retexture Project",
                                  @"Nevada Skies", @"Interior Lighting Overhaul"];
    failures = [NSMutableArray array];
    for (NSString *name in plain) {
        NSString *reason = nil;
        if ([FNVModlistIO analyzeCompatibilityForModName:name archiveName:nil reason:&reason] !=
            FNVModCompatCompatible) {
            [failures addObject:name];
        }
    }
    FNVCheck(failures.count == 0, @"pure asset mods stay compatible");

    FNVCheck([FNVModlistIO analyzeCompatibilityForModName:@"ENB Binary"
                                              archiveName:@"Some-ENB-Preset.7z"
                                                   reason:NULL] == FNVModCompatWarningX86Dll,
             @"ENB/ReShade mods are flagged from the mod name");
    FNVCheck([FNVModlistIO analyzeCompatibilityForModName:@"Texture Pack"
                                              archiveName:@"Texture-Pack-ENB-Hint.7z"
                                                   reason:NULL] == FNVModCompatCompatible,
             @"an ENB-ish archive name alone does not flag a pure texture pack");
    FNVCheck([FNVModlistIO analyzeCompatibilityForModName:@"Binary Blob"
                                              archiveName:@"just-a-dll.dll"
                                                   reason:NULL] == FNVModCompatWarningX86Dll,
             @"a bare .dll download is flagged");
}

#pragma mark - Test 7: the FME-aware verdict (only where the extension is compiled in)

// With the native FNV-Mac-Extension, xNVSE/MCM/UIO mods are supplied natively rather than blocked,
// and JIP LN / JohnnyGuitar are partial. Where the extension is absent (every other game, and the
// bare-source build this test compiles) the verdicts must stay exactly as they were.
static void FNVTestFmeAwareCompatibility(void) {
    BOOL fme = NO;
#ifdef FNV_TEST_HAS_FME
    fme = fme_macbeth_compat_available() != 0;
#endif
    if (!fme) {
        FNVCheck([FNVModlistIO analyzeCompatibilityForModName:@"xNVSE"
                                                  archiveName:nil
                                                       reason:NULL] == FNVModCompatWarningX86Dll,
                 @"without FME, xNVSE stays an x86 warning");
        FNVCheck([FNVModlistIO analyzeCompatibilityForModName:@"The Mod Configuration Menu"
                                                  archiveName:nil
                                                       reason:NULL] == FNVModCompatWarningX86Dll,
                 @"without FME, MCM stays an x86 warning");
        return;
    }

    NSString *reason = nil;
    FNVCheck([FNVModlistIO analyzeCompatibilityForModName:@"xNVSE" archiveName:nil reason:&reason] ==
                 FNVModCompatProvidedByFme, @"with FME, xNVSE is provided natively");
    FNVCheck([reason containsString:@"natively"], @"the xNVSE verdict explains why");
    FNVCheck([FNVModlistIO analyzeCompatibilityForModName:@"The Mod Configuration Menu"
                                              archiveName:nil
                                                   reason:&reason] == FNVModCompatProvidedByFme,
             @"with FME, MCM is provided natively");
    FNVCheck([FNVModlistIO analyzeCompatibilityForModName:@"UI Organizer"
                                              archiveName:nil
                                                   reason:&reason] == FNVModCompatProvidedByFme,
             @"with FME, UIO is provided natively");
    FNVCheck([FNVModlistIO analyzeCompatibilityForModName:@"JIP LN NVSE"
                                              archiveName:nil
                                                   reason:&reason] == FNVModCompatWarningX86Dll,
             @"with FME, JIP LN stays a partial-support warning");
    FNVCheck([reason containsString:@"partial"] || [reason containsString:@"Partial"],
             @"the JIP LN verdict says the support is partial");
    FNVCheck([FNVModlistIO analyzeCompatibilityForModName:@"JohnnyGuitar NVSE"
                                              archiveName:nil
                                                   reason:&reason] == FNVModCompatWarningX86Dll,
             @"with FME, JohnnyGuitar stays a partial-support warning");
    // Everything FME has nothing to do with keeps its old verdict — including third-party NVSE DLL
    // plugins whose names mention "xNVSE" or "NVSE", and innocent FNV mods mentioning other games.
    FNVCheck([FNVModlistIO analyzeCompatibilityForModName:@"ENBSeries" archiveName:nil reason:NULL] ==
                 FNVModCompatWarningX86Dll, @"ENBSeries is still flagged with FME present");
    FNVCheck([FNVModlistIO analyzeCompatibilityForModName:@"ShowOff xNVSE Plugin"
                                              archiveName:nil
                                                   reason:NULL] == FNVModCompatWarningX86Dll,
             @"ShowOff xNVSE Plugin stays an x86 warning (not claimed by xNVSE rule)");
    FNVCheck([FNVModlistIO analyzeCompatibilityForModName:@"MCM Helper"
                                              archiveName:nil
                                                   reason:NULL] == FNVModCompatWarningX86Dll,
             @"Skyrim MCM Helper stays an x86 warning");
    FNVCheck([FNVModlistIO analyzeCompatibilityForModName:@"Fallout 4 Quickloot"
                                              archiveName:nil
                                                   reason:NULL] == FNVModCompatCompatible,
             @"FNV mod mentioning Fallout 4 is not falsely flagged as an x86 DLL");
    FNVCheck([FNVModlistIO analyzeCompatibilityForModName:@"Fellout" archiveName:nil reason:NULL] ==
                 FNVModCompatCompatible, @"pure asset mods are still compatible with FME present");
}

static void FNVTestWabbajackDownloadEntries(void) {
    NSString *path = FNVWorkPath(@"xxhash-fixture");
    NSMutableData *bytes = [NSMutableData dataWithLength:200003];
    uint8_t *buffer = bytes.mutableBytes;
    for (NSUInteger i = 0; i < bytes.length; i++) buffer[i] = i % 251;
    [bytes writeToFile:path atomically:YES];
    NSString *hash = [FNVWabbajack hashForFile:[NSURL fileURLWithPath:path] error:NULL];
    FNVCheck([hash isEqualToString:@"FQTiwJAD21Q="], @"xxHash64 matches xxhsum across read boundaries");

    FNVExternalModlistReport *report = [FNVModlistIO inspectWabbajackJSON:@{
        @"Name": @"Download fixture",
        @"GameType": @"FalloutNewVegas",
        @"Archives": @[
            @{@"Name": @"Textures.7z", @"Hash": hash ?: @"", @"Size": @(bytes.length),
              @"State": @{@"$type": @"NexusDownloader, Wabbajack.Lib",
                          @"GameName": @"Fallout3", @"ModID": @123, @"FileID": @456}},
            @{@"Name": @"Patched.7z", @"Hash": @"mQl3rfUsvEQ=", @"Size": @3,
              @"State": @{@"$type": @"Http", @"Url": @"https://example.invalid/Patched.7z"}},
            @{@"Name": @"FalloutNV.exe", @"Hash": @"menYUTfbRu8=", @"Size": @0,
              @"State": @{@"$type": @"GameFileSource"}},
        ],
        @"Directives": @[
            @{@"$type": @"PatchedFromArchive", @"ArchiveHashPath": @[@"mQl3rfUsvEQ=", @"Data/patch.esp"]},
        ],
    } gameDir:@"FalloutNV" downloadsDir:nil];
    NSArray *all = [FNVWabbajack queueEntriesForReport:report gameDir:@"FalloutNV" compatibleOnly:NO];
    NSArray *filtered = [FNVWabbajack queueEntriesForReport:report gameDir:@"FalloutNV" compatibleOnly:YES];
    NSDictionary *nexus = filtered.firstObject;
    FNVCheck(all.count == 3 && filtered.count == 1, @"compatible mode skips patched archives and original game files");
    FNVCheck([nexus[@"game"] isEqual:@"FalloutNV"] && [nexus[@"domain"] isEqual:@"fallout3"],
             @"the cache uses the list's game and the API uses the archive's Nexus domain");
    FNVCheck([nexus[@"hash"] isEqual:hash] && [nexus[@"size"] unsignedIntegerValue] == bytes.length,
             @"the queue records the archive size and hash");
    FNVNxmLink *link = [FNVNexusClient parseNxmURLString:@"nxm://fallout3/mods/123/files/456?key=x&expires=42"];
    FNVCheck([FNVWabbajack entry:nexus matchesNxmLink:link], @"the exact free-account link matches the queue");
    link.fileId++;
    FNVCheck(![FNVWabbajack entry:nexus matchesNxmLink:link], @"a different file version cannot fulfill the queue entry");

    NSDictionary *mixed = @{
        @"GameType":@"FalloutNewVegas",
        @"Archives":@[@{@"Name":@"itr nvse.zip", @"Hash":hash, @"Size":@3}],
        @"Directives":@[
            @{@"$type":@"FromArchive", @"ArchiveHashPath":@[hash, @"ln_itr-nvse-mcm.txt"],
              @"To":@"mods/itr nvse/NVSE/Plugins/scripts/ln_itr-nvse-mcm.txt"},
            @{@"$type":@"FromArchive", @"ArchiveHashPath":@[hash, @"itr-nvse.dll"],
              @"To":@"mods/itr nvse/NVSE/Plugins/itr-nvse.dll"}
        ]};
    FNVExternalModlistReport *itr = [FNVModlistIO inspectWabbajackJSON:mixed gameDir:@"FalloutNV" downloadsDir:nil];
    NSDictionary *entry = [FNVWabbajack queueEntriesForReport:itr gameDir:@"FalloutNV" compatibleOnly:NO].firstObject;
#ifdef FNV_TEST_HAS_FME
    FNVCheck([entry[@"itrScripts"] boolValue] && [entry[@"compatible"] boolValue] &&
             [entry[@"support"] isEqual:@"Scripts only"], @"the mixed itr archive offers only scripts with FME");
#else
    FNVCheck(![entry[@"itrScripts"] boolValue], @"no itr override without FME");
#endif

    FNVExternalModlistReport *config = [FNVModlistIO inspectWabbajackJSON:@{
        @"GameType":@"FalloutNewVegas",
        @"Archives":@[@{@"Name":@"NVTF - INI.zip", @"Hash":hash, @"Size":@3},
                      @{@"Name":@"Placement.zip", @"Hash":@"mQl3rfUsvEQ=", @"Size":@3}],
        @"Directives":@[
            @{@"$type":@"FromArchive", @"ArchiveHashPath":@[hash, @"NVTF.ini"],
              @"To":@"mods/NVTF - INI/NVSE/Plugins/NVTF.ini"},
            @{@"$type":@"PatchedFromArchive", @"ArchiveHashPath":@[@"mQl3rfUsvEQ=", @"Base.esm"],
              @"To":@"mods/Placement/Fixed.esm", @"PatchID":NSUUID.UUID.UUIDString,
              @"FromHash":@"mQl3rfUsvEQ=", @"Hash":hash, @"Size":@4}
        ]} gameDir:@"FalloutNV" downloadsDir:nil];
    NSArray *eligible = [FNVWabbajack queueEntriesForReport:config gameDir:@"FalloutNV" compatibleOnly:YES];
    FNVCheck([[eligible valueForKey:@"support"] isEqual:@[@"Settings", @"Binary patch"]],
             @"settings-only archives and verifiable patch sources are eligible for download");
}

static void FNVTestModlistBatchDownloadQueue(void) {
    NSString *payload = @"verified archive bytes";
    NSString *payloadPath = FNVWorkPath(@"batch-payload.zip");
    FNVWriteText(payloadPath, payload);
    NSString *sha256 = [FNVModlistIO sha256ForFileAtPath:payloadPath];

    FNVModlistEntry *verified = [FNVModlistEntry new];
    verified.identifier = @"verified-mod";
    verified.name = @"Verified Mod";
    verified.archive = @"archives/verified.zip";
    verified.archiveSha256 = sha256;
    verified.nexusModId = 101;
    verified.nexusFileId = 202;

    FNVModlistEntry *placeholder = [FNVModlistEntry new];
    placeholder.identifier = @"dll-mod";
    placeholder.name = @"DLL Mod";
    placeholder.archive = @"";
    placeholder.nexusModId = 303;
    placeholder.nexusFileId = 404;
    placeholder.hasX86Dll = YES;

    FNVModlistEntry *modOnly = [FNVModlistEntry new];
    modOnly.identifier = @"mod-only";
    modOnly.name = @"Mod Only";
    modOnly.archive = @"mod-only.zip";
    modOnly.nexusModId = 505;

    FNVModlistEntry *manual = [FNVModlistEntry new];
    manual.identifier = @"manual-id";
    manual.name = @"Manual";
    manual.archive = @"";

    FNVModlistDocument *doc = [FNVModlistDocument new];
    doc.profileName = @"Fixture List";
    doc.gameDir = @"FalloutNewVegas";
    NSArray<FNVModlistEntry *> *input = @[verified, placeholder, modOnly, manual, verified];
    NSArray<NSDictionary *> *queue = [FNVWabbajack queueEntriesForModlistDocument:doc entries:input
                                                                           gameDir:@"FalloutNV"];
    FNVCheck(queue.count == 4, @"batch queue deduplicates identical Nexus mod/file entries");
    NSDictionary *shaEntry = queue[0];
    NSDictionary *placeholderEntry = queue[1];
    NSDictionary *modEntry = queue[2];
    NSDictionary *manualEntry = queue[3];
    FNVCheck([shaEntry[@"verifyMode"] isEqual:@"sha256"] &&
             [shaEntry[@"sha256"] isEqual:sha256] && [shaEntry[@"file"] isEqual:@"verified.zip"] &&
             [shaEntry[@"source"] isEqual:@"nexus"], @"Nexus mod/file entries carry SHA-256 verification");
    FNVCheck([placeholderEntry[@"filePlaceholder"] boolValue] &&
             [placeholderEntry[@"file"] isEqual:@"nexus-303-404.archive"] &&
             [placeholderEntry[@"support"] isEqual:@"Review (DLL)"] &&
             ![placeholderEntry[@"compatible"] boolValue],
             @"missing filenames get safe placeholders and preserve the DLL review flag");
    FNVCheck([modEntry[@"nexusFile"] integerValue] == 0 &&
             [modEntry[@"support"] isEqual:@"Pick file on Nexus"] &&
             [modEntry[@"verifyMode"] isEqual:@"none"], @"mod-only Nexus entries require a file choice");
    FNVCheck([manualEntry[@"source"] isEqual:@"manual"] &&
             [manualEntry[@"file"] isEqual:@"manual-id.archive"], @"manual entries receive safe placeholders");

    NSURL *page = [FNVWabbajack pageForEntry:shaEntry];
    FNVCheck([page.absoluteString containsString:@"/mods/101?tab=files&file_id=202"],
             @"Nexus page link selects the recorded file");
    page = [FNVWabbajack pageForEntry:modEntry];
    FNVCheck([page.absoluteString containsString:@"/mods/505?tab=files"],
             @"mod-only Nexus page link opens the files tab");
    FNVCheck([FNVWabbajack pageForEntry:manualEntry] == nil, @"manual queue entries have no Nexus page");

    FNVNxmLink *link = [FNVNexusClient parseNxmURLString:
        @"nxm://newvegas/mods/101/files/202?key=x&expires=42"];
    FNVCheck([FNVWabbajack entry:shaEntry matchesNxmLink:link], @"NXM exact file ID matches the queue entry");
    link.fileId++;
    FNVCheck(![FNVWabbajack entry:shaEntry matchesNxmLink:link], @"NXM mismatched file ID is rejected");
    link = [FNVNexusClient parseNxmURLString:@"nxm://newvegas/mods/505/files/606?key=x&expires=42"];
    FNVCheck([FNVWabbajack entry:modEntry matchesNxmLink:link],
             @"a mod-only queue entry accepts the selected Nexus file");
    link.modId++;
    FNVCheck(![FNVWabbajack entry:modEntry matchesNxmLink:link],
             @"a mod-only queue entry rejects links for another mod");
    link = [FNVNexusClient parseNxmURLString:
        @"https://www.nexusmods.com/newvegas/mods/505?file_id=606"];
    FNVCheck(![FNVWabbajack entry:modEntry matchesNxmLink:link],
             @"web URLs cannot fulfill a waiting NXM queue entry");

    NSString *cacheDir = FNVWorkPath(@"batch-cache");
    FNVEnsureDirectory(cacheDir);
    setenv("MACBETH_WABBAJACK_CACHE_DIR", cacheDir.UTF8String, 1);
    NSProgress *progress = [NSProgress progressWithTotalUnitCount:1];
    FNVCheck(![FNVWabbajack isEntryCached:shaEntry progress:progress],
             @"SHA-256 archive is initially uncached");
    NSString *wrongPath = FNVWorkPath(@"wrong.zip");
    FNVWriteText(wrongPath, @"wrong bytes");
    NSURL *saved = nil;
    NSError *error = nil;
    FNVCheck(![FNVWabbajack cacheEntry:shaEntry nexusLink:nil
                             localFile:[NSURL fileURLWithPath:wrongPath] progress:progress
                               outPath:&saved error:&error] && saved == nil &&
             ![[NSFileManager.defaultManager contentsOfDirectoryAtPath:cacheDir error:NULL]
                 containsObject:@"verified.zip"],
             @"a mismatched SHA-256 archive is rejected and staging is removed");
    error = nil;
    FNVCheck([FNVWabbajack cacheEntry:shaEntry nexusLink:nil
                            localFile:[NSURL fileURLWithPath:payloadPath] progress:progress
                              outPath:&saved error:&error] &&
             [saved.lastPathComponent isEqual:@"verified.zip"] &&
             [FNVWabbajack isEntryCached:shaEntry progress:progress],
             @"matching SHA-256 file is cached and its destination is returned");
    NSString *renamed = [cacheDir stringByAppendingPathComponent:@"renamed.7z"];
    [[NSFileManager defaultManager] moveItemAtPath:saved.path toPath:renamed error:NULL];
    FNVCheck([[FNVWabbajack verifiedArchive:shaEntry progress:progress].path isEqual:renamed],
             @"renamed archive is located by SHA-256");

    NSString *otherPath = FNVWorkPath(@"other-payload.zip");
    FNVWriteText(otherPath, @"a different valid archive");
    NSString *otherSha = [FNVModlistIO sha256ForFileAtPath:otherPath];
    FNVModlistEntry *collisionEntryModel = [FNVModlistEntry new];
    collisionEntryModel.identifier = @"collision";
    collisionEntryModel.name = @"Collision";
    collisionEntryModel.archive = @"verified.zip";
    collisionEntryModel.archiveSha256 = otherSha;
    collisionEntryModel.nexusModId = 707;
    collisionEntryModel.nexusFileId = 808;
    NSDictionary *collisionEntry = [FNVWabbajack queueEntriesForModlistDocument:doc
        entries:@[collisionEntryModel] gameDir:@"FalloutNV"].firstObject;
    NSString *occupied = [cacheDir stringByAppendingPathComponent:@"verified.zip"];
    FNVWriteText(occupied, @"unrelated");
    saved = nil;
    NSString *alternateLeaf = [[otherSha substringToIndex:16].lowercaseString
        stringByAppendingPathExtension:@"zip"];
    FNVCheck([FNVWabbajack cacheEntry:collisionEntry nexusLink:nil
                            localFile:[NSURL fileURLWithPath:otherPath] progress:progress
                              outPath:&saved error:&error] &&
             [saved.lastPathComponent isEqual:alternateLeaf] &&
             [[NSString stringWithContentsOfFile:occupied encoding:NSUTF8StringEncoding error:NULL]
                 isEqual:@"unrelated"] &&
             [[FNVWabbajack verifiedArchive:collisionEntry progress:progress].path isEqual:saved.path],
             @"SHA-256 collisions use the digest filename without overwriting and remain discoverable");

    NSDictionary *noneEntry = @{
        @"game": @"FalloutNV", @"file": @"nexus-909.archive", @"filePlaceholder": @YES,
        @"verifyMode": @"none", @"sha256": @"", @"hash": @"", @"size": @(-1),
        @"source": @"nexus", @"mod": @909, @"nexusFile": @910,
    };
    NSString *emptyPath = FNVWorkPath(@"empty.zip");
    FNVWriteData(emptyPath, [NSData data]);
    saved = nil;
    FNVCheck(![FNVWabbajack cacheEntry:noneEntry nexusLink:nil
                              localFile:[NSURL fileURLWithPath:emptyPath] progress:progress
                                outPath:&saved error:&error] && saved == nil,
             @"unverified mode rejects empty archive files");
    NSString *realPath = FNVWorkPath(@"Real Archive.zip");
    FNVWriteText(realPath, @"non-empty archive");
    error = nil;
    BOOL acceptedNone = [FNVWabbajack cacheEntry:noneEntry nexusLink:nil
                                        localFile:[NSURL fileURLWithPath:realPath] progress:progress
                                          outPath:&saved error:&error];
    NSMutableDictionary *savedNoneEntry = [noneEntry mutableCopy];
    savedNoneEntry[@"savedFile"] = saved.lastPathComponent ?: @"";
    savedNoneEntry[@"file"] = saved.lastPathComponent ?: @"";
    savedNoneEntry[@"filePlaceholder"] = @NO;
    FNVCheck(acceptedNone && [saved.lastPathComponent isEqual:@"Real Archive.zip"] &&
             [[FNVWabbajack verifiedArchive:savedNoneEntry progress:progress].path isEqual:saved.path],
             @"unverified mode accepts a nonempty file and adopts its real filename");

    NSDictionary *collisionNone = @{
        @"game": @"FalloutNV", @"file": @"Collision Real.zip", @"filePlaceholder": @YES,
        @"verifyMode": @"none", @"sha256": @"", @"hash": @"", @"size": @(-1),
        @"source": @"nexus", @"mod": @911, @"nexusFile": @912,
    };
    NSString *collisionReal = FNVWorkPath(@"Collision Real.zip");
    FNVWriteText(collisionReal, @"another archive");
    NSString *noneOccupied = [cacheDir stringByAppendingPathComponent:@"Collision Real.zip"];
    FNVWriteText(noneOccupied, @"unrelated none");
    saved = nil;
    FNVCheck([FNVWabbajack cacheEntry:collisionNone nexusLink:nil
                            localFile:[NSURL fileURLWithPath:collisionReal] progress:progress
                              outPath:&saved error:&error] &&
             ![saved.lastPathComponent isEqual:@"Collision Real.zip"] &&
             [[NSString stringWithContentsOfFile:noneOccupied encoding:NSUTF8StringEncoding error:NULL]
                 isEqual:@"unrelated none"],
             @"unverified filename collisions use a unique path without overwriting");
    unsetenv("MACBETH_WABBAJACK_CACHE_DIR");
}

static void FNVTestWabbajackMixedInspectionQueue(void) {
    NSString *ini = @"mQl3rfUsvEQ=", *dll = @"AQIDBAUGBwg=", *patch = @"AgMEBQYHCAk=";
    NSMutableArray *archives = [NSMutableArray array];
    for (NSString *hash in @[ini, dll, patch]) {
        [archives addObject:@{@"Name":[NSString stringWithFormat:@"JohnnyGuitar NVSE-%lu.zip",
                                       (unsigned long)archives.count],
                              @"Hash":hash, @"Size":@42, @"State":@{@"$type":@"HttpDownloader"}}];
    }
    // The DLL can be listed last and sourced from a different archive.
    NSArray *directives = @[
        @{@"$type":@"FromArchive", @"To":@"mods\\JohnnyGuitar NVSE\\NVSE\\Plugins\\JohnnyGuitar.ini",
          @"ArchiveHashPath":@[ini, @"config.ini"]},
        @{@"$type":@"FromArchive", @"To":@"mods/JOHNNYGUITAR NVSE/NVSE/Plugins/other.ini",
          @"ArchiveHashPath":@[dll, @"other.ini"]},
        @{@"$type":@"PatchedFromArchive", @"To":@"mods/hNVSE/NVSE/Plugins/hNVSE.ini",
          @"ArchiveHashPath":@[patch, @"source.ini"]},
        @{@"$type":@"FromArchive", @"To":@"mods/hNVSE/NVSE/Plugins/hNVSE.dll",
          @"ArchiveHashPath":@[dll, @"hNVSE.dll"]},
        @{@"$type":@"FromArchive", @"To":@"mods/johnnyguitar nvse/NVSE/Plugins/JohnnyGuitar.dll",
          @"ArchiveHashPath":@[dll, @"JohnnyGuitar.dll"]}
    ];
    NSDictionary *manifest = @{@"Archives":archives, @"Directives":directives};
    FNVExternalModlistReport *report = [FNVModlistIO inspectWabbajackJSON:manifest
                                                                gameDir:@"FalloutNV" downloadsDir:nil];
    NSArray *queue = [FNVWabbajack queueEntriesForReport:report gameDir:@"FalloutNV" compatibleOnly:YES];
    FNVCheck([[queue valueForKey:@"hash"] isEqual:@[ini]] &&
             [queue.firstObject[@"support"] isEqual:@"Data only"],
             @"only the selected companion source is eligible, excluding DLLs and unverified patches");
    FNVExternalModlistReport *other = [FNVModlistIO inspectWabbajackJSON:manifest
                                                               gameDir:@"Skyrim" downloadsDir:nil];
    FNVCheck(![[other.items valueForKey:@"dataOnly"] containsObject:@YES],
             @"other games keep the usual archive rules");
}


static void FNVTestWabbajackProfile(void) {
    NSString *dir = FNVWorkPath(@"ProfilePackage");
    FNVEnsureDirectory(dir);
    NSString *order = @"00000000-0000-0000-0000-000000000001";
    NSString *payload = @"00000000-0000-0000-0000-000000000002";
    NSArray *native = @[@"weapon_lag_fix", @"VATSLagFix", @"MuzzleFlashFix", @"ExternalEmittanceFix", @"DoF-Fix", @"ActorCauseSaveBloatFix", @"ViewmodelShakeFix", @"zlibUpdate", @"Alpha Fixes"];
    FNVWriteText([dir stringByAppendingPathComponent:order],
                 [@"+High\r\n-Disabled\r\n+Low\r\n+Incomplete\r\n+Crash Logger\r\n+itr nvse\r\n+"
                  stringByAppendingString:[native componentsJoinedByString:@"\r\n+"]]);
    FNVWriteText([dir stringByAppendingPathComponent:payload], @"abc");
    NSMutableArray *directives = [NSMutableArray arrayWithObject:
        @{@"$type":@"InlineFile", @"To":@"profiles\\Test\\modlist.txt", @"SourceDataID":order}];
    for (NSString *name in @[@"Low", @"High", @"Disabled", @"Incomplete"]) {
        [directives addObject:@{@"$type":@"InlineFile", @"SourceDataID":payload, @"Hash":@"mQl3rfUsvEQ=",
            @"To":[NSString stringWithFormat:@"mods\\%@\\textures\\test.dds",name]}];
    }
    [directives addObject:@{@"$type":@"FromArchive", @"To":@"mods/Crash Logger/NVSE/Plugins/CrashLogger.dll"}];
    for (NSString *name in native)
        [directives addObject:@{@"$type":@"FromArchive",
                                @"To":[NSString stringWithFormat:@"mods/%@/NVSE/Plugins/%@.dll", name, name]}];
    [directives addObject:@{@"$type":@"FromArchive", @"To":@"mods/itr nvse/NVSE/Plugins/itr-nvse.dll"}];
    [directives addObject:@{@"$type":@"FromArchive", @"To":@"mods/itr nvse/NVSE/Plugins/scripts/ln_itr-nvse-mcm.txt",
                            @"ArchiveHashPath":@[@"mQl3rfUsvEQ=", @"ln_itr-nvse-mcm.txt"]}];
    [directives addObject:@{@"$type":@"PatchedFromArchive", @"To":@"mods\\Incomplete\\patch.esp"}];
    [directives addObject:@{@"$type":@"InlineFile", @"SourceDataID":payload, @"Hash":@"mQl3rfUsvEQ=",
                            @"To":@"mods/Low/Sound/fx/amb/~casinos/sample.wav"}];
    [directives addObject:@{@"$type":@"InlineFile", @"SourceDataID":payload, @"Hash":@"mQl3rfUsvEQ=",
                            @"To":@"mods\\Low\\..\\outside.dds"}];
    FNVWriteJSON([dir stringByAppendingPathComponent:@"modlist"],
                 @{@"GameType":@"FalloutNewVegas", @"Archives":@[], @"Directives":directives});
    NSString *path = FNVZipItem(dir, @".", @"../TestProfile.wabbajack");
    FNVWabbajackList *list = [FNVWabbajackList new];
    list.localPackage = [NSURL fileURLWithPath:path];
    list.gameDir = @"Skyrim";
    FNVCheck(![FNVWabbajack inspectPackage:list progress:nil error:NULL], @"local package must match the launcher");
    list.gameDir = @"FalloutNV";
    FNVCheck([FNVWabbajack inspectPackage:list progress:nil error:NULL] != nil, @"matching local package loads");
    FNVWabbajackInstall *plan = [FNVWabbajackInstall openList:list error:NULL];
    FNVCheck([plan.profiles isEqual:@[@"Test"]], @"embedded MO2 profile found");
    NSDictionary *itr = @{@"game":@"FalloutNV", @"compatible":@YES, @"itrScripts":@YES, @"hash":@"mQl3rfUsvEQ="};
    FNVCheck([plan prepareProfile:@"Test" entries:@[itr] progress:[NSProgress progressWithTotalUnitCount:1] error:NULL],
             @"stages verified inline assets");
    FNVCheck([[plan.mods valueForKey:@"name"] isEqual:@[@"Low", @"High"]] && plan.skipped.count == 3 + native.count,
             @"MO2 priority, disabled mods and incomplete mod exclusion");
    NSString *skipped = [plan.skipped componentsJoinedByString:@" "];
    FNVCheck([skipped containsString:@"incomplete itr script files"], @"a missing companion excludes the itr runner");
    FNVCheck([skipped containsString:@"logs memory faults"], @"review describes native coverage for skipped DLLs");
    for (NSString *feature in @[@"weapon HUD timer", @"VATS targets", @"muzzle flash light", @"sky colors", @"depth of field", @"ActorCause lists", @"viewmodel position", @"system zlib", @"alpha blending"])
        FNVCheck([skipped containsString:feature], [@"review describes " stringByAppendingString:feature]);
    NSString *lowId = plan.mods.firstObject[@"id"];
    FNVCheck([lowId hasPrefix:@"Low-"], @"Wabbajack mod folder ID starts with a readable mod name");
    NSURL *low = [plan.root URLByAppendingPathComponent:lowId];
    FNVCheck([NSFileManager.defaultManager fileExistsAtPath:
              [low URLByAppendingPathComponent:@"Sound/fx/amb/~casinos/sample.wav"].path],
             @"literal tilde in nested YUP paths is preserved");
    FNVWabbajackInstall *repeatPlan = [FNVWabbajackInstall openList:list error:NULL];
    FNVCheck([repeatPlan prepareProfile:@"Test" entries:@[itr] progress:[NSProgress progressWithTotalUnitCount:1] error:NULL] &&
             [[repeatPlan.mods valueForKey:@"id"] isEqual:[plan.mods valueForKey:@"id"]],
             @"identical Wabbajack mods produce deterministic folder IDs for cross-profile reuse");
    FNVCheck(plan && ![NSFileManager.defaultManager fileExistsAtPath:
        [plan.root.path stringByAppendingPathComponent:@"outside.dds"]], @"rejects traversal in a directive");
    NSString *scratch;
    @autoreleasepool {
        FNVWabbajackInstall *temporary = [FNVWabbajackInstall openList:list error:NULL];
        scratch = temporary.root.path;
        NSString *locked = [scratch stringByAppendingPathComponent:@"archive/meshes/clutter"];
        FNVEnsureDirectory(locked);
        FNVWriteText([locked stringByAppendingPathComponent:@"asset.nif"], @"abc");
        FNVCheck([NSFileManager.defaultManager setAttributes:@{NSFilePosixPermissions:@0555}
                                               ofItemAtPath:locked error:NULL], @"simulate read-only archive directories");
    }
    FNVCheck(scratch && ![NSFileManager.defaultManager fileExistsAtPath:scratch],
             @"clean up staging after archives with read-only directories");
}

static void FNVTestWabbajackMixedStaging(void) {
    NSString *dir = FNVWorkPath(@"MixedProfilePackage");
    FNVEnsureDirectory(dir);
    NSString *order = @"00000000-0000-0000-0000-000000000011";
    NSString *payload = @"00000000-0000-0000-0000-000000000012";
    NSString *badPayload = @"00000000-0000-0000-0000-000000000013";
    NSString *missingPayload = @"00000000-0000-0000-0000-000000000099";
    NSString *validHash = @"mQl3rfUsvEQ=";
    NSArray<NSString *> *profileOrder = @[
        @"JohnnyGuitar NVSE", @"Improved Console", @"Better Caravan", @"Stewie Tweaks",
        @"Depth Resolve - NVSE", @"Engine Optimizations", @"MoonlightNVSE",
        @"UIO - User Interface Organizer", @"Unknown Mixed Mod"
    ];
    FNVWriteText([dir stringByAppendingPathComponent:order],
                 [@"+" stringByAppendingString:
                  [profileOrder componentsJoinedByString:@"\r\n+"]]);
    FNVWriteText([dir stringByAppendingPathComponent:payload], @"abc");
    FNVWriteText([dir stringByAppendingPathComponent:badPayload], @"bad");

    NSMutableArray *directives = [NSMutableArray arrayWithObject:
        @{@"$type": @"InlineFile", @"To": @"profiles\\Test\\modlist.txt", @"SourceDataID": order}];
    void (^add)(NSString *, NSString *, NSString *) = ^(NSString *to, NSString *source, NSString *hash) {
        [directives addObject:@{@"$type": @"InlineFile", @"To": to,
                                @"SourceDataID": source, @"Hash": hash}];
    };
    // JohnnyGuitar NVSE: case/slash variations; DLL, PDB, scripts and unrelated files are omitted.
    add(@"mods/johnnyguitar nvse/NVSE\\Plugins\\JohnnyGuitar.ini", payload, validHash);
    add(@"mods/JohnnyGuitar NVSE/NVSE/Plugins/JohnnyGuitar.dll", payload, validHash);
    add(@"mods/JohnnyGuitar NVSE/NVSE/Plugins/JohnnyGuitar.pdb", payload, validHash);
    add(@"mods/JohnnyGuitar NVSE/Scripts/foo.txt", payload, validHash);
    add(@"mods/JohnnyGuitar NVSE/NVSE/Plugins/Extra.ini", payload, validHash);
    // Improved Console: mixed data companion with nativeServices coverage.
    add(@"mods/Improved Console/NVSE/Plugins/improved_console.ini", payload, validHash);
    add(@"mods/Improved Console/NVSE/Plugins/improved_console.dll", payload, validHash);
    // Better Caravan: first selected file succeeds, second fails hash -> whole mod rejected.
    add(@"mods/Better Caravan/NVSE/Plugins/BetterCaravan.ini", payload, validHash);
    add(@"mods/Better Caravan/menus/prefabs/lStewieAl/CaravanCardHelpDescription.xml", badPayload, validHash);
    add(@"mods/Better Caravan/NVSE/Plugins/BetterCaravan.dll", payload, validHash);
    // Stewie Tweaks: all allowed patterns, plus excluded paths.
    add(@"mods/STEWIE TWEAKS/menus/foo.xml", payload, validHash);
    add(@"mods/STEWIE TWEAKS/menus/sub/bar.xml", payload, validHash);
    add(@"mods/STEWIE TWEAKS/textures/foo.dds", payload, validHash);
    add(@"mods/STEWIE TWEAKS/textures/sub/bar.dds", payload, validHash);
    add(@"mods/STEWIE TWEAKS/textures/fonts/font.tex", payload, validHash);
    add(@"mods/STEWIE TWEAKS/textures/fonts/font.fnt", payload, validHash);
    add(@"mods/STEWIE TWEAKS/NVSE/plugins/Tweaks/MenuConfig/AllTweaks.json", payload, validHash);
    add(@"mods/STEWIE TWEAKS/NVSE/plugins/Stewie Tweaks Readme.txt", payload, validHash);
    add(@"mods/STEWIE TWEAKS/menus/notes.txt", payload, validHash);
    add(@"mods/STEWIE TWEAKS/textures/foo.png", payload, validHash);
    add(@"mods/STEWIE TWEAKS/textures/fonts/sub/font.tex", payload, validHash);
    add(@"mods/STEWIE TWEAKS/NVSE/Plugins/Stewie Tweaks.dll", payload, validHash);
    // Depth Resolve - NVSE: compiled shader companions only.
    add(@"mods/Depth Resolve - NVSE/Shaders/Loose/depth.vso", payload, validHash);
    add(@"mods/Depth Resolve - NVSE/Shaders/Loose/depth.pso", payload, validHash);
    add(@"mods/Depth Resolve - NVSE/Shaders/Loose/sub/nested.vso", payload, validHash);
    add(@"mods/Depth Resolve - NVSE/NVSE/Plugins/DepthResolve.dll", payload, validHash);
    // Engine Optimizations: nested JSON companion.
    add(@"mods/engine optimizations/NVSE/Plugins/Tweaks/MenuConfig/InlineVanillaFunctions.json",
        payload, validHash);
    add(@"mods/Engine Optimizations/NVSE/Plugins/EngineOptimizations.dll", payload, validHash);
    // MoonlightNVSE: selected file is absent from the embedded payload -> rejected.
    add(@"mods/MoonlightNVSE/NVSE/Plugins/MoonlightNVSE.ini", missingPayload, validHash);
    add(@"mods/MoonlightNVSE/NVSE/Plugins/MoonlightNVSE.dll", payload, validHash);
    // UIO with only its DLL stays a skipped DLL-only mod with native coverage explanation.
    add(@"mods/UIO - User Interface Organizer/NVSE/Plugins/ui_organizer.dll", payload, validHash);
    // Unknown folders retain the original whole-mod rejection.
    add(@"mods/Unknown Mixed Mod/NVSE/Plugins/JohnnyGuitar.ini", payload, validHash);
    add(@"mods/Unknown Mixed Mod/NVSE/Plugins/Unknown.dll", payload, validHash);

    FNVWriteJSON([dir stringByAppendingPathComponent:@"modlist"], @{
        @"Name": @"Mixed Staging Fixture", @"GameType": @"FalloutNewVegas",
        @"Archives": @[], @"Directives": directives});
    NSString *packagePath = FNVZipItem(dir, @".", @"../MixedProfile.wabbajack");
    FNVWabbajackList *list = [FNVWabbajackList new];
    list.localPackage = [NSURL fileURLWithPath:packagePath];
    list.gameDir = @"FalloutNV";
    FNVWabbajackInstall *plan = [FNVWabbajackInstall openList:list error:NULL];
    FNVCheck(plan != nil, @"mixed profile package opens");
    if (!plan) return;
    BOOL prepared = [plan prepareProfile:@"Test" entries:@[] progress:[NSProgress progressWithTotalUnitCount:1]
                                  error:NULL];
    NSArray *orderExpected = @[@"Engine Optimizations", @"Depth Resolve - NVSE", @"Stewie Tweaks",
                               @"Improved Console", @"JohnnyGuitar NVSE"];
    FNVCheck(prepared && [[plan.mods valueForKey:@"name"] isEqual:orderExpected] && plan.skipped.count == 4,
             @"mixed mods preserve reverse MO2 priority and exclude incomplete or unsupported mods");
    NSString *skipped = [plan.skipped componentsJoinedByString:@"\n"];
    FNVCheck([skipped containsString:@"Better Caravan — missing or modified file"] &&
             [skipped containsString:@"MoonlightNVSE — missing or modified file"],
             @"missing files and hash mismatches each reject the entire affected mod");
    FNVCheck([skipped containsString:@"menu prefabs"] &&
             [skipped containsString:@"Unknown Mixed Mod — native code or game-root files"],
             @"DLL-only and unknown mods keep the original skip reasons");

    NSDictionary *expected = @{
        @"Engine Optimizations": @[@"NVSE/Plugins/Tweaks/MenuConfig/InlineVanillaFunctions.json"],
        @"Depth Resolve - NVSE": @[@"Shaders/Loose/depth.vso", @"Shaders/Loose/depth.pso"],
        @"Stewie Tweaks": @[@"menus/foo.xml", @"menus/sub/bar.xml", @"textures/foo.dds",
                            @"textures/sub/bar.dds", @"textures/fonts/font.tex", @"textures/fonts/font.fnt",
                            @"NVSE/plugins/Tweaks/MenuConfig/AllTweaks.json", @"NVSE/plugins/Stewie Tweaks Readme.txt"],
        @"Improved Console": @[@"NVSE/Plugins/improved_console.ini"],
        @"JohnnyGuitar NVSE": @[@"NVSE/Plugins/JohnnyGuitar.ini"]
    };
    NSFileManager *fm = NSFileManager.defaultManager;
    for (NSDictionary *record in plan.mods) {
        NSString *name = record[@"name"];
        NSString *folder = [plan.root.path stringByAppendingPathComponent:record[@"id"]];
        NSMutableSet *files = [NSMutableSet set];
        for (NSString *path in [fm enumeratorAtPath:folder]) {
            BOOL directory = NO;
            if ([fm fileExistsAtPath:[folder stringByAppendingPathComponent:path] isDirectory:&directory] && !directory)
                [files addObject:path];
        }
        FNVCheck([record[@"dataOnly"] boolValue] && [files isEqual:[NSSet setWithArray:expected[name]]],
                 [NSString stringWithFormat:@"%@ stages exactly the selected data files", name]);
        if ([name isEqual:@"Improved Console"])
            FNVCheck([record[@"nativeNote"] containsString:@"typed results"], @"review explains native coverage");
        if ([name isEqual:@"Depth Resolve - NVSE"])
            FNVCheck([record[@"nativeNote"] containsString:@"native Depth Resolve provider"],
                     @"review distinguishes imported shaders from active overrides");
    }

    FNVWabbajackInstall *repeat = [FNVWabbajackInstall openList:list error:NULL];
    BOOL repeatOK = repeat &&
        [repeat prepareProfile:@"Test" entries:@[] progress:[NSProgress progressWithTotalUnitCount:1] error:NULL] &&
        [[repeat.mods valueForKey:@"id"] isEqual:[plan.mods valueForKey:@"id"]];
    FNVCheck(repeatOK, @"mixed companion staging keeps deterministic folder IDs");

    FNVWabbajackList *otherGame = [FNVWabbajackList new];
    otherGame.localPackage = [NSURL fileURLWithPath:packagePath];
    otherGame.gameDir = @"Skyrim";
    FNVWabbajackInstall *otherPlan = [FNVWabbajackInstall openList:otherGame error:NULL];
    BOOL otherPrepared = otherPlan &&
        [otherPlan prepareProfile:@"Test" entries:@[] progress:[NSProgress progressWithTotalUnitCount:1] error:NULL];
    FNVCheck(otherPrepared && otherPlan.mods.count == 0 &&
             [[otherPlan.skipped componentsJoinedByString:@"\n"]
              containsString:@"JohnnyGuitar NVSE — native code or game-root files"],
             @"mixed companion selection is isolated from other games");
}

static void FNVTestWabbajackDelta(void) {
    NSString *dir = FNVWorkPath(@"DeltaPackage");
    NSString *data = FNVWorkPath(@"GameData");
    FNVEnsureDirectory(dir);
    FNVEnsureDirectory(data);
    NSString *original = [data stringByAppendingPathComponent:@"Game.esm"];
    FNVWriteText(original, @"abc");
    NSString *expected = FNVWorkPath(@"expected");
    FNVWriteText(expected, @"abc!");
    NSString *hash = [FNVWabbajack hashForFile:[NSURL fileURLWithPath:expected] error:NULL];
    NSString *input = @"mQl3rfUsvEQ=";
    NSString *order = NSUUID.UUID.UUIDString, *patch = NSUUID.UUID.UUIDString, *ini = NSUUID.UUID.UUIDString;
    FNVWriteText([dir stringByAppendingPathComponent:order], @"+Fixed\n+BadOutput\n+Truncated\n+WrongInput\n");
    FNVWriteText([dir stringByAppendingPathComponent:ini], @"abc");
    // Octodiff v1 copies the three bytes of "abc" then appends a literal '!'.
    NSData *delta = [[NSData alloc] initWithBase64EncodedString:
        @"T0NUT0RFTFRBAQRTSEExFAAAAFZ4+2imQvPGyABMG9wh5xQghyh7Pj4+YAAAAAAAAAAAAwAAAAAAAACAAQAAAAAAAAAh" options:0];
    [delta writeToFile:[dir stringByAppendingPathComponent:patch] atomically:YES];
    NSString *shortPatch = NSUUID.UUID.UUIDString;
    [[delta subdataWithRange:NSMakeRange(0, delta.length - 1)]
        writeToFile:[dir stringByAppendingPathComponent:shortPatch] atomically:YES];
    NSMutableArray *rows = [NSMutableArray arrayWithArray:@[
        @{@"$type":@"InlineFile", @"To":@"profiles/Test/modlist.txt", @"SourceDataID":order},
        @{@"$type":@"InlineFile", @"To":@"profiles/Test/FalloutCustom.ini", @"SourceDataID":ini, @"Hash":input},
        @{@"$type":@"InlineFile", @"To":@"profiles/Test/settings.ini", @"SourceDataID":ini, @"Hash":input}]];
    for (NSString *name in @[@"Fixed", @"BadOutput", @"Truncated", @"WrongInput"]) {
        [rows addObject:@{@"$type":@"PatchedFromArchive", @"ArchiveHashPath":@[input],
            @"PatchID":[name isEqual:@"Truncated"] ? shortPatch : patch,
            @"Hash":[name isEqual:@"BadOutput"] ? input : hash, @"Size":@4,
            @"FromHash":[name isEqual:@"WrongInput"] ? hash : input,
            @"To":[NSString stringWithFormat:@"mods/%@/Game.esm",name]}];
    }
    FNVWriteJSON([dir stringByAppendingPathComponent:@"modlist"], @{
        @"GameType":@"FalloutNewVegas", @"Directives":rows, @"Archives":@[
            @{@"Hash":input, @"State":@{@"$type":@"GameFileSourceDownloader", @"Game":@"FalloutNewVegas",
                                        @"GameFile":@"Data/Game.esm"}}]});
    FNVWabbajackList *list = [FNVWabbajackList new];
    list.localPackage = [NSURL fileURLWithPath:FNVZipItem(dir, @".", @"../Delta.wabbajack")];
    list.gameDir = @"FalloutNV";
    FNVWabbajackInstall *plan = [FNVWabbajackInstall openList:list error:NULL];
    plan.gameData = [NSURL fileURLWithPath:data];
    FNVCheck([plan prepareProfile:@"Test" entries:@[] progress:[NSProgress progressWithTotalUnitCount:1] error:NULL] &&
             [[plan.mods valueForKey:@"name"] isEqual:@[@"Fixed"]] && plan.skipped.count == 3,
             @"only a verified delta is staged, mismatches and truncated literals fail closed");
    if (plan.mods.count) {
        NSURL *out = [[plan.root URLByAppendingPathComponent:plan.mods.firstObject[@"id"]]
                      URLByAppendingPathComponent:@"Game.esm"];
        FNVCheck([[FNVWabbajack hashForFile:out error:NULL] isEqual:hash], @"copy and literal output matches");
    }
    FNVCheck([[FNVWabbajack hashForFile:[NSURL fileURLWithPath:original] error:NULL] isEqual:input],
             @"game source is never patched in place");
    NSURL *inis = [plan.root URLByAppendingPathComponent:@"profile/ini"];
    FNVCheck([plan.profileINIs isEqual:@[@"falloutcustom.ini"]] && [plan stageINIsAtURL:inis error:NULL] &&
             [[FNVWabbajack hashForFile:[inis URLByAppendingPathComponent:@"falloutcustom.ini"] error:NULL] isEqual:input],
             @"only verified game INIs are staged for the selected profile");
    FNVWriteText(original, @"bad");
    FNVCheck([plan prepareProfile:@"Test" entries:@[] progress:[NSProgress progressWithTotalUnitCount:1] error:NULL] &&
             plan.mods.count == 0, @"wrong game version prevents staging");
}

static void FNVTestWabbajackNestedMCM(void) {
    NSString *dir = FNVWorkPath(@"NestedMCMPackage");
    NSString *cacheDir = FNVWorkPath(@"NestedMCMCache");
    FNVEnsureDirectory(dir);
    FNVEnsureDirectory(cacheDir);
    setenv("MACBETH_WABBAJACK_CACHE_DIR", cacheDir.UTF8String, 1);

    // Build the inner archive contents.
    NSString *innerBuild = [dir stringByAppendingPathComponent:@"innerBuild"];
    FNVEnsureDirectory([innerBuild stringByAppendingPathComponent:@"Config"]);
    FNVEnsureDirectory([innerBuild stringByAppendingPathComponent:@"NVSE/Plugins"]);
    NSString *espPath = [innerBuild stringByAppendingPathComponent:@"The Mod Configuration Menu.esp"];
    NSString *iniPath = [innerBuild stringByAppendingPathComponent:@"Config/MCM.ini"];
    NSString *dllPath = [innerBuild stringByAppendingPathComponent:@"NVSE/Plugins/MCM.dll"];
    NSString *extraPath = [innerBuild stringByAppendingPathComponent:@"NVSE/Plugins/extra.dll"];
    FNVWriteText(espPath, @"esp-data");
    FNVWriteText(iniPath, @"[MCM]\n");
    FNVWriteText(dllPath, @"MZ-dll");
    FNVWriteText(extraPath, @"MZ-extra");

    NSString *espHash = [FNVWabbajack hashForFile:[NSURL fileURLWithPath:espPath] error:NULL];
    NSString *iniHash = [FNVWabbajack hashForFile:[NSURL fileURLWithPath:iniPath] error:NULL];
    FNVCheck(espHash.length && iniHash.length, @"nested MCM fixture hashes computed");

    // Inner zip named "The Mod Configuration Menu.fomod" containing the mod files.
    NSString *innerZip = FNVZipItems(innerBuild,
        @[@"The Mod Configuration Menu.esp", @"Config", @"NVSE"],
        @"The Mod Configuration Menu.fomod");

    // Outer zip named "MCM-outer.zip" containing the inner fomod.
    NSString *outerBuild = [dir stringByAppendingPathComponent:@"outerBuild"];
    FNVEnsureDirectory(outerBuild);
    [NSFileManager.defaultManager copyItemAtPath:innerZip
                                          toPath:[outerBuild stringByAppendingPathComponent:@"The Mod Configuration Menu.fomod"]
                                           error:NULL];
    NSString *outerZip = FNVZipItem(outerBuild, @".", @"MCM-outer.zip");
    NSString *cachedOuter = [cacheDir stringByAppendingPathComponent:@"MCM-outer.zip"];
    [NSFileManager.defaultManager removeItemAtPath:cachedOuter error:NULL];
    [NSFileManager.defaultManager copyItemAtPath:outerZip toPath:cachedOuter error:NULL];

    NSString *outerHash = [FNVWabbajack hashForFile:[NSURL fileURLWithPath:cachedOuter] error:NULL];
    NSNumber *outerSize = [[NSFileManager.defaultManager attributesOfItemAtPath:cachedOuter error:NULL]
                           objectForKey:NSFileSize];
    FNVCheck(outerHash.length && outerSize.longLongValue > 0, @"double-packed outer archive hash/size computed");

    NSDictionary *archiveEntry = @{@"game": @"FalloutNV", @"compatible": @YES,
                                   @"hash": outerHash ?: @"",
                                   @"size": outerSize ?: @0,
                                   @"file": @"MCM-outer.zip"};

    NSString *fomodName = @"The Mod Configuration Menu.fomod";
    NSString *(^makePackage)(NSString *, NSString *, NSArray *) = ^NSString *(NSString *name,
                                                                              NSString *modlistText,
                                                                              NSArray *directives) {
        NSString *pkg = [dir stringByAppendingPathComponent:name];
        FNVEnsureDirectory(pkg);
        NSString *order = NSUUID.UUID.UUIDString;
        FNVWriteText([pkg stringByAppendingPathComponent:order], modlistText);
        NSMutableArray *rows = [NSMutableArray arrayWithObject:
            @{@"$type": @"InlineFile", @"To": @"profiles/Test/modlist.txt", @"SourceDataID": order}];
        [rows addObjectsFromArray:directives];
        FNVWriteJSON([pkg stringByAppendingPathComponent:@"modlist"], @{
            @"Name": @"Nested MCM Test",
            @"Author": @"Tester",
            @"Version": @"1.0",
            @"GameType": @"FalloutNewVegas",
            @"Archives": @[@{@"Name": @"MCM-outer.zip", @"Hash": outerHash ?: @"",
                             @"Size": outerSize ?: @0,
                             @"State": @{@"$type": @"HttpDownloader+State,Http"}}],
            @"Directives": rows,
        });
        return FNVZipItem(pkg, @".", [@"../" stringByAppendingString:[name stringByAppendingString:@".wabbajack"]]);
    };
    FNVWabbajackList *(^makeList)(NSString *) = ^FNVWabbajackList *(NSString *packagePath) {
        FNVWabbajackList *list = [FNVWabbajackList new];
        list.localPackage = [NSURL fileURLWithPath:packagePath];
        list.gameDir = @"FalloutNV";
        return list;
    };

    // Main package: MCM should stage, BadNest traversal must be rejected, BadMCM listed.
    NSArray *mainDirectives = @[
        @{@"$type": @"FromArchive",
          @"To": @"mods/The Mod Configuration Menu/The Mod Configuration Menu.esp",
          @"ArchiveHashPath": @[outerHash ?: @"", fomodName, @"The Mod Configuration Menu.esp"],
          @"Hash": espHash ?: @""},
        @{@"$type": @"FromArchive",
          @"To": @"mods/The Mod Configuration Menu/Config/MCM.ini",
          @"ArchiveHashPath": @[outerHash ?: @"", fomodName, @"Config/MCM.ini"],
          @"Hash": iniHash ?: @""},
        @{@"$type": @"FromArchive",
          @"To": @"mods/The Mod Configuration Menu/NVSE/Plugins/MCM.dll",
          @"ArchiveHashPath": @[outerHash ?: @"", fomodName, @"NVSE/Plugins/MCM.dll"]},
        @{@"$type": @"FromArchive",
          @"To": @"mods/BadMCM/NVSE/Plugins/extra.dll",
          @"ArchiveHashPath": @[outerHash ?: @"", fomodName, @"NVSE/Plugins/extra.dll"]},
        @{@"$type": @"FromArchive",
          @"To": @"mods/BadNest/The Mod Configuration Menu.esp",
          @"ArchiveHashPath": @[outerHash ?: @"", @"../evil.fomod", @"The Mod Configuration Menu.esp"],
          @"Hash": espHash ?: @""},
    ];
    NSString *mainPackage = makePackage(@"main",
        @"+The Mod Configuration Menu\n+BadMCM\n+BadNest\n", mainDirectives);
    FNVWabbajackInstall *plan = [FNVWabbajackInstall openList:makeList(mainPackage) error:NULL];
    FNVCheck(plan != nil, @"nested MCM package opens");
    if (plan) {
        NSProgress *progress = [NSProgress progressWithTotalUnitCount:1];
        BOOL ok = [plan prepareProfile:@"Test" entries:@[archiveEntry] progress:progress error:NULL];
        FNVCheck(ok, @"nested MCM profile prepares");
        NSArray *modNames = [plan.mods valueForKey:@"name"];
        FNVCheck([modNames containsObject:@"The Mod Configuration Menu"],
                 @"The Mod Configuration Menu is staged in plan.mods");
        BOOL mcmSkipped = NO;
        BOOL badNestSkipped = NO;
        for (NSString *line in plan.skipped) {
            if ([line hasPrefix:@"The Mod Configuration Menu —"]) mcmSkipped = YES;
            if ([line hasPrefix:@"BadNest —"]) badNestSkipped = YES;
        }
        FNVCheck(!mcmSkipped, @"The Mod Configuration Menu is not in plan.skipped");
        FNVCheck(badNestSkipped, @"BadNest is in plan.skipped");

        NSDictionary *staged = nil;
        for (NSDictionary *mod in plan.mods)
            if ([mod[@"name"] isEqual:@"The Mod Configuration Menu"]) staged = mod;
        NSURL *modRoot = staged ? [plan.root URLByAppendingPathComponent:staged[@"id"]] : nil;
        NSFileManager *fm = NSFileManager.defaultManager;
        FNVCheck(modRoot && [fm fileExistsAtPath:
            [modRoot URLByAppendingPathComponent:@"The Mod Configuration Menu.esp"].path],
            @"nested The Mod Configuration Menu.esp is staged");
        FNVCheck(modRoot && [fm fileExistsAtPath:
            [modRoot URLByAppendingPathComponent:@"Config/MCM.ini"].path],
            @"nested Config/MCM.ini is staged");
        FNVCheck(modRoot && ![fm fileExistsAtPath:
            [modRoot URLByAppendingPathComponent:@"NVSE/Plugins/MCM.dll"].path],
            @"MCM.dll is not copied into the staged mod directory");
    }

    // Second check: The Mod Configuration Menu containing extra.dll is rejected.
    NSArray *badDirectives = @[
        @{@"$type": @"FromArchive",
          @"To": @"mods/The Mod Configuration Menu/The Mod Configuration Menu.esp",
          @"ArchiveHashPath": @[outerHash ?: @"", fomodName, @"The Mod Configuration Menu.esp"],
          @"Hash": espHash ?: @""},
        @{@"$type": @"FromArchive",
          @"To": @"mods/The Mod Configuration Menu/Config/MCM.ini",
          @"ArchiveHashPath": @[outerHash ?: @"", fomodName, @"Config/MCM.ini"],
          @"Hash": iniHash ?: @""},
        @{@"$type": @"FromArchive",
          @"To": @"mods/The Mod Configuration Menu/NVSE/Plugins/MCM.dll",
          @"ArchiveHashPath": @[outerHash ?: @"", fomodName, @"NVSE/Plugins/MCM.dll"]},
        @{@"$type": @"FromArchive",
          @"To": @"mods/The Mod Configuration Menu/NVSE/Plugins/extra.dll",
          @"ArchiveHashPath": @[outerHash ?: @"", fomodName, @"NVSE/Plugins/extra.dll"]},
    ];
    NSString *badPackage = makePackage(@"unknown-dll",
        @"+The Mod Configuration Menu\n", badDirectives);
    FNVWabbajackInstall *badPlan = [FNVWabbajackInstall openList:makeList(badPackage) error:NULL];
    if (badPlan) {
        BOOL ok = [badPlan prepareProfile:@"Test" entries:@[archiveEntry]
                                 progress:[NSProgress progressWithTotalUnitCount:1] error:NULL];
        NSArray *badNames = [badPlan.mods valueForKey:@"name"];
        BOOL badSkipped = NO;
        for (NSString *line in badPlan.skipped)
            if ([line hasPrefix:@"The Mod Configuration Menu —"]) badSkipped = YES;
        FNVCheck(ok && ![badNames containsObject:@"The Mod Configuration Menu"] && badSkipped,
                 @"The Mod Configuration Menu with an unknown DLL is rejected");
    } else {
        FNVCheck(NO, @"unknown DLL package opens");
    }

    unsetenv("MACBETH_WABBAJACK_CACHE_DIR");
}

#pragma mark - Test 12: profile commit / activation / persistence backend

static void FNVTestProfileBackend(void) {
    NSString *dir = FNVWorkPath(@"Backend");
    FNVEnsureDirectory(dir);
    NSString *validHash = @"mQl3rfUsvEQ="; // xxhash64 of "abc"
    NSString *payloadID = @"00000000-0000-0000-0000-000000000101";
    FNVWriteText([dir stringByAppendingPathComponent:payloadID], @"abc");

    NSMutableArray *directives = [NSMutableArray array];
    NSMutableDictionary *profileFiles = [NSMutableDictionary dictionary];
    void (^addProfile)(NSString *leaf, NSString *text) = ^(NSString *leaf, NSString *text) {
        NSString *uuid = [NSString stringWithFormat:@"00000000-0000-0000-0000-%012lu",
                          (unsigned long)(profileFiles.count + 200)];
        NSString *file = [dir stringByAppendingPathComponent:uuid];
        FNVWriteText(file, text);
        profileFiles[leaf] = text;
        NSString *hash = [FNVWabbajack hashForFile:[NSURL fileURLWithPath:file] error:NULL];
        [directives addObject:@{@"$type": @"InlineFile",
                                @"To": [@"profiles/Test/" stringByAppendingString:leaf],
                                @"SourceDataID": uuid, @"Hash": hash ?: @""}];
    };
    addProfile(@"modlist.txt", @"+High\n+Low\n-Disabled\n-Organization_separator\n");
    addProfile(@"plugins.txt", @"# generated\nFalloutNV.esm\nHighPlugin.esp\nLowPlugin.esp\nMissingPlugin.esp\n");
    addProfile(@"fallout.ini", @"[Display]\nbFull Screen=1\n");
    addProfile(@"falloutcustom.ini", @"[Archive]\nbInvalidateOlderFiles=1\n");
    addProfile(@"falloutprefs.ini", @"");
    addProfile(@"savepath.ini", @"MO2 metadata");
    addProfile(@"settings.ini", @"MO2 metadata");
    addProfile(@"initweaks.ini", @"MO2 metadata");
    void (^addModFile)(NSString *mod, NSString *relative) = ^(NSString *mod, NSString *relative) {
        [directives addObject:@{@"$type": @"InlineFile",
                                @"To": [NSString stringWithFormat:@"mods/%@/%@", mod, relative],
                                @"SourceDataID": payloadID, @"Hash": validHash}];
    };
    addModFile(@"Low", @"LowPlugin.esp");
    addModFile(@"Low", @"Textures/shared.dds");
    addModFile(@"High", @"HighPlugin.esp");
    addModFile(@"High", @"Textures/shared.dds");
    addModFile(@"High", @"meta.ini");
    addModFile(@"Disabled", @"Disabled.esp");
    FNVWriteJSON([dir stringByAppendingPathComponent:@"modlist"],
                 @{@"Name": @"Backend Fixture", @"GameType": @"FalloutNewVegas",
                   @"Archives": @[], @"Directives": directives});
    NSString *package = FNVZipItem(dir, @".", @"../BackendFixture.wabbajack");

    NSString *gameRoot = FNVWorkPath(@"BackendGame/GameData");
    NSString *gameData = [gameRoot stringByAppendingPathComponent:@"Data"];
    FNVEnsureDirectory(gameData);
    FNVWriteText([gameData stringByAppendingPathComponent:@"FalloutNV.esm"], @"abc");
    NSString *storage = FNVWorkPath(@"BackendStorage/FalloutNV");
    NSString *user = FNVWorkPath(@"BackendUser");
    FNVEnsureDirectory(user);

    FNVWabbajackList *(^makeList)(void) = ^FNVWabbajackList *{
        FNVWabbajackList *list = [FNVWabbajackList new];
        list.localPackage = [NSURL fileURLWithPath:package];
        list.gameDir = @"FalloutNV";
        return list;
    };
    FNVWabbajackInstall *(^prepare)(void) = ^FNVWabbajackInstall *{
        FNVWabbajackInstall *plan = [FNVWabbajackInstall openList:makeList() error:NULL];
        if (!plan) return nil;
        plan.gameData = [NSURL fileURLWithPath:gameData isDirectory:YES];
        if (![plan prepareProfile:@"Test" entries:@[] progress:[NSProgress progressWithTotalUnitCount:1]
                            error:NULL]) return nil;
        return plan;
    };

    FNVWabbajackInstall *plan = prepare();
    FNVCheck(plan != nil, @"backend fixture prepares");
    if (!plan) return;
    FNVCheck([[plan.mods valueForKey:@"name"] isEqual:@[@"Low", @"High"]],
             @"backend plan keeps reverse MO2 mod priority");
    FNVCheck([plan.disabled isEqual:@[@"Disabled"]],
             @"upstream disabled mods are reported separately from skipped mods");
    FNVCheck([plan.profileINIs isEqual:@[@"fallout.ini", @"falloutcustom.ini"]],
             @"MO2 metadata INIs and empty templates are not staged as game INIs");
    FNVCheck(plan.skipped.count == 0 && [plan.missingPlugins isEqual:@[@"MissingPlugin.esp"]],
             @"staged plugins are checked without rejecting the install");

    NSError *error = nil;
    BOOL committed = FNVProfileCommitWabbajack(plan, @"Clean", @"FalloutNV",
                                               [NSURL fileURLWithPath:gameRoot isDirectory:YES],
                                               storage, &error);
    FNVCheck(committed && error == nil, @"backend commits a new profile");
    NSString *profileDir = [storage stringByAppendingPathComponent:@"profiles/Clean"];
    NSString *modlistPath = [profileDir stringByAppendingPathComponent:@"modlist.json"];
    NSData *jsonData = [NSData dataWithContentsOfFile:modlistPath];
    NSDictionary *json = jsonData ? [NSJSONSerialization JSONObjectWithData:jsonData options:0 error:NULL] : nil;
    NSArray *mods = json[@"mods"];
    FNVCheck([json isKindOfClass:NSDictionary.class] && mods.count == 2 &&
             [mods[0][@"name"] isEqual:@"Low"] && [mods[1][@"name"] isEqual:@"High"] &&
             [mods[0][@"enabled"] boolValue] && [mods[1][@"enabled"] boolValue],
             @"committed modlist preserves enabled mods in ascending priority order");
    FNVCheck([json[@"profileSpecificIni"] boolValue] && [json[@"profileSpecificSaves"] boolValue] &&
             [json[@"archiveInvalidation"] boolValue],
             @"committed profile enables INI/save isolation and archive invalidation");
    FNVCheck([[FNVProfileReadPluginNames([profileDir stringByAppendingPathComponent:@"plugins.txt"])
               componentsJoinedByString:@","]
              isEqual:@"FalloutNV.esm,HighPlugin.esp,LowPlugin.esp"],
             @"committed plugins.txt preserves upstream order and omits missing files");
    NSString *iniDir = [profileDir stringByAppendingPathComponent:@"ini"];
    NSArray *iniLeaves = [[NSFileManager.defaultManager contentsOfDirectoryAtPath:iniDir error:NULL]
                          sortedArrayUsingSelector:@selector(compare:)];
    FNVCheck([iniLeaves isEqual:@[@"fallout.ini", @"falloutcustom.ini"]],
             @"committed profile INIs contain only the game configuration files");
    NSArray *modFolders = [NSFileManager.defaultManager contentsOfDirectoryAtPath:
                           [storage stringByAppendingPathComponent:@"mods"] error:NULL];
    FNVCheck(modFolders.count == 2, @"committed mods use deterministic shared folders");

    NSDictionary *loaded = FNVProfileLoadModlist(storage, @"Clean", &error);
    FNVCheck(loaded != nil && [loaded[@"mods"] count] == 2 && error == nil,
             @"committed profile reloads from disk");
    FNVCheck(FNVProfileActivate(storage, @"Clean", @"FalloutNV",
                                [NSURL fileURLWithPath:user isDirectory:YES], &error) && error == nil,
             @"backend activates a committed profile");
    NSString *active = [NSString stringWithContentsOfFile:
                        [storage stringByAppendingPathComponent:@"active_profile.txt"]
                                                 encoding:NSUTF8StringEncoding error:NULL];
    NSString *livePluginPath = [user stringByAppendingPathComponent:@"LocalAppData/FalloutNV/plugins.txt"];
    FNVCheck([active isEqualToString:@"Clean\n"] &&
             [[FNVProfileReadPluginNames(livePluginPath) componentsJoinedByString:@","]
              isEqual:@"FalloutNV.esm,HighPlugin.esp,LowPlugin.esp"],
             @"activation persists active profile and synchronizes live plugins");
    [NSFileManager.defaultManager removeItemAtPath:livePluginPath error:NULL];
    FNVProfileActivate(storage, @"Clean", @"FalloutNV",
                       [NSURL fileURLWithPath:user isDirectory:YES], &error);
    FNVCheck([FNVProfileReadPluginNames(livePluginPath) count] == 3,
             @"activation restores live plugins.txt after restart");

    // Duplicate profile name must fail before touching the existing profile or moving new mods.
    FNVWabbajackInstall *duplicate = prepare();
    error = nil;
    BOOL duplicateOK = FNVProfileCommitWabbajack(duplicate, @"Clean", @"FalloutNV",
        [NSURL fileURLWithPath:gameRoot isDirectory:YES], storage, &error);
    FNVCheck(!duplicateOK && error != nil && [error.localizedDescription containsString:@"already exists"],
             @"duplicate profile name is rejected");
    NSDictionary *stillThere = FNVProfileLoadModlist(storage, @"Clean", NULL);
    NSArray *modFoldersAfter = [NSFileManager.defaultManager contentsOfDirectoryAtPath:
                                [storage stringByAppendingPathComponent:@"mods"] error:NULL];
    FNVCheck(stillThere && [stillThere[@"mods"] count] == 2 && modFoldersAfter.count == 2,
             @"failed duplicate commit leaves the existing profile untouched");

    // Reinstall with a different profile name reuses the deterministic shared mod folders.
    FNVWabbajackInstall *second = prepare();
    error = nil;
    BOOL secondOK = FNVProfileCommitWabbajack(second, @"Clean 2", @"FalloutNV",
        [NSURL fileURLWithPath:gameRoot isDirectory:YES], storage, &error);
    NSArray *modFoldersAfterSecond = [NSFileManager.defaultManager contentsOfDirectoryAtPath:
                                      [storage stringByAppendingPathComponent:@"mods"] error:NULL];
    FNVCheck(secondOK && error == nil && modFoldersAfterSecond.count == 2 &&
             FNVProfileLoadModlist(storage, @"Clean 2", NULL) != nil,
             @"second profile reuses deterministic mod folders");

    // Invalid names and a blocked destination never create partial profiles or leaves mods behind.
    FNVWabbajackInstall *invalid = prepare();
    error = nil;
    FNVCheck(!FNVProfileCommitWabbajack(invalid, @"../evil", @"FalloutNV",
             [NSURL fileURLWithPath:gameRoot isDirectory:YES], storage, &error) && error != nil &&
             !FNVProfileCommitWabbajack(invalid, @"..", @"FalloutNV",
             [NSURL fileURLWithPath:gameRoot isDirectory:YES], storage, &error),
             @"invalid profile names are rejected");
    NSString *profilesDir = [storage stringByAppendingPathComponent:@"profiles"];
    FNVWriteText([profilesDir stringByAppendingPathComponent:@"Blocked"], @"not a directory");
    // A distinct mod ensures the commit really moves a new folder before the profile publish fails.
    NSString *blockDir = FNVWorkPath(@"BackendBlock");
    FNVEnsureDirectory(blockDir);
    NSString *blockPayload = @"00000000-0000-0000-0000-000000000901";
    NSString *blockOrder = @"00000000-0000-0000-0000-000000000902";
    FNVWriteText([blockDir stringByAppendingPathComponent:blockPayload], @"abc");
    FNVWriteText([blockDir stringByAppendingPathComponent:blockOrder], @"+RollbackOnly\n");
    NSArray *blockDirectives = @[
        @{@"$type": @"InlineFile", @"To": @"profiles/Test/modlist.txt",
          @"SourceDataID": blockOrder},
        @{@"$type": @"InlineFile", @"To": @"mods/RollbackOnly/Rollback.esp",
          @"SourceDataID": blockPayload, @"Hash": validHash},
    ];
    FNVWriteJSON([blockDir stringByAppendingPathComponent:@"modlist"],
                 @{@"Name": @"Blocked Fixture", @"GameType": @"FalloutNewVegas",
                   @"Archives": @[], @"Directives": blockDirectives});
    NSString *blockPkg = FNVZipItem(blockDir, @".", @"../BlockedFixture.wabbajack");
    FNVWabbajackList *blockList = [FNVWabbajackList new];
    blockList.localPackage = [NSURL fileURLWithPath:blockPkg];
    blockList.gameDir = @"FalloutNV";
    FNVWabbajackInstall *blockedPlan = [FNVWabbajackInstall openList:blockList error:NULL];
    blockedPlan.gameData = [NSURL fileURLWithPath:gameData isDirectory:YES];
    BOOL blockedPrepared = blockedPlan &&
        [blockedPlan prepareProfile:@"Test" entries:@[] progress:[NSProgress progressWithTotalUnitCount:1]
                              error:NULL];
    error = nil;
    BOOL blockedOK = blockedPrepared && FNVProfileCommitWabbajack(blockedPlan, @"Blocked", @"FalloutNV",
        [NSURL fileURLWithPath:gameRoot isDirectory:YES], storage, &error);
    BOOL rollbackClean = YES;
    for (NSString *leaf in [NSFileManager.defaultManager contentsOfDirectoryAtPath:
                            [storage stringByAppendingPathComponent:@"mods"] error:NULL])
        if (![modFoldersAfterSecond containsObject:leaf]) rollbackClean = NO;
    FNVCheck(blockedPrepared && !blockedOK && error != nil && rollbackClean &&
             FNVProfileLoadModlist(storage, @"Clean", NULL) != nil,
             @"failed final profile publish rolls back newly moved mod folders");
}

#pragma mark - main

int main(int argc, const char *argv[]) {
    (void)argc;
    (void)argv;
    @autoreleasepool {
        NSString *root = NSTemporaryDirectory();
        gWorkRoot = [root stringByAppendingPathComponent:
                         [NSString stringWithFormat:@"macbeth-modlist-test-%@", NSUUID.UUID.UUIDString]];
        FNVEnsureDirectory(gWorkRoot);
        printf("# work root: %s\n", gWorkRoot.UTF8String);

        FNVTestExportImportRoundTrip();
        FNVTestReShadePresetField();
        FNVTestSHA256AndLocate();
        FNVTestFomodReplay();
        FNVTestNexusCollection();
        FNVTestWabbajack();
        FNVTestWabbajackDownloadEntries();
        FNVTestModlistBatchDownloadQueue();
        FNVTestWabbajackMixedInspectionQueue();
        FNVTestWabbajackProfile();
        FNVTestWabbajackMixedStaging();
        FNVTestWabbajackDelta();
        FNVTestWabbajackNestedMCM();
        FNVTestProfileBackend();
        FNVTestCompatibilityKeywords();
        FNVTestFmeAwareCompatibility();

        [NSFileManager.defaultManager removeItemAtPath:gWorkRoot error:NULL];
        printf("\n%lu checks, %lu failures\n", (unsigned long)gChecks, (unsigned long)gFailures);
    }
    return gFailures == 0 ? 0 : 1;
}
