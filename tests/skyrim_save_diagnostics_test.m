// Comprehensive synthetic test suite for FNVSaveDiagnostics (plugins, scripts, variables,
// inheritance, Hearthfire subtype regression, stacks, SKSE sidecars, 202->131 log correlation,
// JSON/CSV exports with formula-injection escaping & redaction, cache invalidation).
#import <Foundation/Foundation.h>
#import "FNVSaveDiagnostics.h"
#include "skse_sidecar_format.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void writeBytes(NSString *path, NSData *data) {
    assert([data writeToFile:path atomically:YES]);
}

static void appendU8(NSMutableData *d, uint8_t v) { [d appendBytes:&v length:1]; }
static void appendU16LE(NSMutableData *d, uint16_t v) { uint8_t b[2] = {v, v >> 8}; [d appendBytes:b length:2]; }
static void appendU32LE(NSMutableData *d, uint32_t v) { uint8_t b[4] = {v, v >> 8, v >> 16, v >> 24}; [d appendBytes:b length:4]; }
static void appendU64LE(NSMutableData *d, uint64_t v) { appendU32LE(d, (uint32_t)v); appendU32LE(d, (uint32_t)(v >> 32)); }
static void appendWStrLE(NSMutableData *d, NSString *s) {
    NSData *u = [s dataUsingEncoding:NSUTF8StringEncoding];
    appendU16LE(d, (uint16_t)u.length);
    [d appendData:u];
}
static void appendU16BE(NSMutableData *d, uint16_t v) { uint8_t b[2] = {v >> 8, v}; [d appendBytes:b length:2]; }
static void appendU32BE(NSMutableData *d, uint32_t v) { uint8_t b[4] = {v >> 24, v >> 16, v >> 8, v}; [d appendBytes:b length:4]; }
static void appendU64BE(NSMutableData *d, uint64_t v) { appendU32BE(d, (uint32_t)(v >> 32)); appendU32BE(d, (uint32_t)v); }
static void appendWStrBE(NSMutableData *d, NSString *s) {
    NSData *u = [s dataUsingEncoding:NSUTF8StringEncoding];
    appendU16BE(d, (uint16_t)u.length);
    [d appendData:u];
}
static void patchU32LE(NSMutableData *d, NSUInteger off, uint32_t v) {
    uint8_t b[4] = {v, v >> 8, v >> 16, v >> 24};
    [d replaceBytesInRange:NSMakeRange(off, 4) withBytes:b];
}
static void patchU32BE(NSMutableData *d, NSUInteger off, uint32_t v) {
    uint8_t b[4] = {v >> 24, v >> 16, v >> 8, v};
    [d replaceBytesInRange:NSMakeRange(off, 4) withBytes:b];
}

static NSData *makeTES4(NSArray<NSString *> *masters) {
    NSMutableData *sub = [NSMutableData data];
    for (NSString *m in masters) {
        NSData *u = [m dataUsingEncoding:NSISOLatin1StringEncoding];
        [sub appendBytes:"MAST" length:4];
        appendU16LE(sub, (uint16_t)(u.length + 1));
        [sub appendData:u];
        appendU8(sub, 0);
    }
    NSMutableData *d = [NSMutableData data];
    [d appendBytes:"TES4" length:4];
    appendU32LE(d, (uint32_t)sub.length);
    for (int i = 0; i < 4; i++) appendU32LE(d, 0);
    [d appendData:sub];
    return d;
}

static NSData *makePex(NSString *name, NSString *parent,
                       NSArray<NSArray<NSString *> *> *vars,
                       NSArray<NSArray<NSString *> *> *funcs) {
    NSMutableArray<NSString *> *strs = [NSMutableArray arrayWithObject:@""];
    uint16_t (^intern)(NSString *) = ^uint16_t(NSString *s) {
        NSUInteger idx = [strs indexOfObject:s ?: @""];
        if (idx != NSNotFound) return (uint16_t)idx;
        [strs addObject:s ?: @""];
        return (uint16_t)(strs.count - 1);
    };
    uint16_t ni = intern(name), pi = intern(parent), nonei = intern(@"None");
    NSMutableArray *vidx = [NSMutableArray array];
    for (NSArray<NSString *> *v in vars) [vidx addObject:@[@(intern(v[0])), @(intern(v[1]))]];
    NSMutableArray *fidx = [NSMutableArray array];
    for (NSArray<NSString *> *f in funcs) [fidx addObject:@[@(intern(f[0])), @(intern(f[1]))]];

    NSMutableData *d = [NSMutableData data];
    appendU32BE(d, 0xFA57C0DEu);
    appendU8(d, 3); appendU8(d, 2); appendU16BE(d, 1); appendU64BE(d, 0);
    appendWStrBE(d, @"a.psc"); appendWStrBE(d, @"u"); appendWStrBE(d, @"m");
    appendU16BE(d, (uint16_t)strs.count);
    for (NSString *s in strs) appendWStrBE(d, s);
    appendU8(d, 0); appendU16BE(d, 0); appendU16BE(d, 1);
    appendU16BE(d, ni);
    NSUInteger szOff = d.length; appendU32BE(d, 0);
    appendU16BE(d, pi); appendU16BE(d, 0); appendU32BE(d, 0); appendU16BE(d, 0);
    appendU16BE(d, (uint16_t)vars.count);
    for (NSArray *pair in vidx) {
        appendU16BE(d, [pair[0] unsignedShortValue]);
        appendU16BE(d, [pair[1] unsignedShortValue]);
        appendU32BE(d, 0); appendU8(d, 0);
    }
    appendU16BE(d, 0); // props
    // Group funcs by state
    NSMutableDictionary<NSString *, NSMutableArray<NSNumber *> *> *byState = [NSMutableDictionary dictionary];
    for (NSUInteger i = 0; i < funcs.count; i++) {
        NSString *st = funcs[i][0];
        if (!byState[st]) byState[st] = [NSMutableArray array];
        [byState[st] addObject:@(i)];
    }
    appendU16BE(d, (uint16_t)byState.count);
    for (NSString *st in byState) {
        appendU16BE(d, intern(st));
        NSArray<NSNumber *> *arr = byState[st];
        appendU16BE(d, (uint16_t)arr.count);
        for (NSNumber *fi in arr) {
            appendU16BE(d, [fidx[fi.unsignedIntegerValue][1] unsignedShortValue]);
            appendU16BE(d, nonei); appendU16BE(d, 0); appendU32BE(d, 0); appendU8(d, 0);
            appendU16BE(d, 0); appendU16BE(d, 0); appendU16BE(d, 0); // 0 params, locals, ops
        }
    }
    patchU32BE(d, szOff, (uint32_t)(d.length - szOff));
    return d;
}

static NSData *makeTestEss(NSArray<NSString *> *plugins, NSString *playerName) {
    NSMutableData *d = [NSMutableData data];
    [d appendBytes:"TESV_SAVEGAME" length:13];
    NSUInteger hszOff = d.length; appendU32LE(d, 0);
    NSUInteger hstart = d.length;
    appendU32LE(d, 9); appendU32LE(d, 56);
    appendWStrLE(d, playerName); appendU32LE(d, 10);
    appendWStrLE(d, @"Skyrim"); appendWStrLE(d, @"003.14.20"); appendWStrLE(d, @"NordRace");
    appendU16LE(d, 0); appendU32LE(d, 0); appendU32LE(d, 0); appendU64LE(d, 0);
    appendU32LE(d, 0); appendU32LE(d, 0);
    patchU32LE(d, hszOff, (uint32_t)(d.length - hstart));
    appendU8(d, 74);
    NSUInteger pszOff = d.length; appendU32LE(d, 0);
    NSUInteger pstart = d.length;
    appendU8(d, (uint8_t)plugins.count);
    for (NSString *p in plugins) appendWStrLE(d, p);
    patchU32LE(d, pszOff, (uint32_t)(d.length - pstart));

    NSUInteger fltOff = d.length;
    for (int i = 0; i < 10; i++) appendU32LE(d, 0);

    // G3 -> Papyrus
    uint32_t g3Off = (uint32_t)d.length;
    appendU32LE(d, 1001);
    NSUInteger papSzOff = d.length; appendU32LE(d, 0);
    NSUInteger papStart = d.length;
    appendU16LE(d, 4);

    NSMutableArray<NSString *> *strs = [NSMutableArray arrayWithObject:@""];
    uint16_t (^intern)(NSString *) = ^uint16_t(NSString *s) {
        NSUInteger idx = [strs indexOfObject:s ?: @""];
        if (idx != NSNotFound) return (uint16_t)idx;
        [strs addObject:s ?: @""];
        return (uint16_t)(strs.count - 1);
    };
    uint16_t sMissing = intern(@"MissingModScript");
    uint16_t sParent  = intern(@"ObjectReference");
    uint16_t sActor   = intern(@"Actor");
    uint16_t sVarTest = intern(@"VarTestScript");
    uint16_t sRemVar  = intern(@"::OldProp_var");
    uint16_t sNarVar  = intern(@"::GuardRef_var");
    uint16_t sMoved   = intern(@"MovedVar");
    uint16_t sCritter = intern(@"CritterSpawn");
    uint16_t sOnLoad  = intern(@"OnLoad");
    uint16_t sNone    = intern(@"None");
    uint16_t sByoh    = intern(@"BYOHWorkbenchScript");
    uint16_t sDisMod  = intern(@"DisabledModScript");
    uint16_t sHidMod  = intern(@"HiddenModScript");
    (void)sActor;

    appendU16LE(d, (uint16_t)strs.count);
    for (NSString *s in strs) appendWStrLE(d, s);

    // [1] Scripts (4): MissingModScript, VarTestScript, DisabledModScript, HiddenModScript
    appendU32LE(d, 4);
    appendU16LE(d, sMissing); appendU16LE(d, sParent); appendU32LE(d, 0);
    appendU16LE(d, sVarTest); appendU16LE(d, sParent); appendU32LE(d, 3);
    appendU16LE(d, sRemVar); appendU16LE(d, sParent);
    appendU16LE(d, sNarVar); appendU16LE(d, sParent);
    appendU16LE(d, sMoved);  appendU16LE(d, sParent);
    appendU16LE(d, sDisMod); appendU16LE(d, sParent); appendU32LE(d, 0);
    appendU16LE(d, sHidMod); appendU16LE(d, sParent); appendU32LE(d, 0);

    // [2] Instances (2): MissingModScript(1), VarTestScript(1)
    appendU32LE(d, 2);
    appendU32LE(d, 100); appendU16LE(d, sMissing); appendU16LE(d, 0); appendU16LE(d, 0); appendU8(d, 0x40); appendU8(d, 0); appendU8(d, 1); appendU8(d, 0);
    appendU32LE(d, 101); appendU16LE(d, sVarTest); appendU16LE(d, 0); appendU16LE(d, 0); appendU8(d, 0x40); appendU8(d, 0); appendU8(d, 2); appendU8(d, 0);

    // [3] Refs (0)
    appendU32LE(d, 0);
    // [4] Arrays (1): Hearthfire regression -> ObjectReference[] containing BYOHWorkbenchScript element
    appendU32LE(d, 1);
    appendU32LE(d, 500); appendU8(d, 1); appendU16LE(d, sParent); appendU32LE(d, 1);
    // [5] Runtime + 12 active CritterSpawn.OnLoad stacks
    appendU32LE(d, 1); appendU32LE(d, 12);
    for (uint32_t i = 0; i < 12; i++) { appendU32LE(d, 200 + i); appendU8(d, 1); }

    // [6] ScriptData
    appendU32LE(d, 100); appendU8(d, 0); appendU16LE(d, 0); appendU32LE(d, 0); appendU32LE(d, 0);
    appendU32LE(d, 101); appendU8(d, 0); appendU16LE(d, 0); appendU32LE(d, 0); appendU32LE(d, 3);
    appendU8(d, 0); appendU32LE(d, 0);
    appendU8(d, 1); appendU16LE(d, sParent); appendU32LE(d, 999);
    appendU8(d, 0); appendU32LE(d, 0);

    // [8] ArrayData: element is derived BYOHWorkbenchScript inside ObjectReference[]
    appendU32LE(d, 500);
    appendU8(d, 1); appendU16LE(d, sByoh); appendU32LE(d, 300);

    // [9] ActiveScriptData: 12 stacks referencing missing CritterSpawn..OnLoad
    for (uint32_t i = 0; i < 12; i++) {
        appendU32LE(d, 200 + i); appendU8(d, 3); appendU8(d, 1);
        appendU8(d, 5); appendU32LE(d, 0);
        appendU8(d, 2); appendU8(d, 0); appendU8(d, 0);
        appendU32LE(d, 1);
        appendU32LE(d, 0); appendU8(d, 2); appendU8(d, 0);
        appendU16LE(d, sCritter); appendU16LE(d, sCritter); appendU16LE(d, sOnLoad); appendU16LE(d, 0);
        appendU8(d, 3); appendU8(d, 2); appendU16LE(d, sNone); appendU16LE(d, 0); appendU32LE(d, 0); appendU8(d, 0);
        appendU16LE(d, 0); appendU16LE(d, 0); appendU16LE(d, 0);
        appendU32LE(d, 0); appendU8(d, 0); appendU32LE(d, 0);
        appendU8(d, 0);
    }
    patchU32LE(d, papSzOff, (uint32_t)(d.length - papStart));

    uint32_t fidOff = (uint32_t)d.length;
    appendU32LE(d, 1); appendU32LE(d, 0x000014);
    patchU32LE(d, fltOff + 0, fidOff);
    patchU32LE(d, fltOff + 20, g3Off);
    patchU32LE(d, fltOff + 32, 1);
    return d;
}

static NSData *makeSidecarV2(void) {
    NSMutableData *d = [NSMutableData data];
    appendU32LE(d, SKSE_SIDECAR_MAGIC); appendU32LE(d, SKSE_SIDECAR_VERSION_V2);
    appendU32LE(d, 3);
    appendU8(d, 0); appendWStrLE(d, @"Skyrim.esm");
    appendU8(d, 1); appendWStrLE(d, @"Reordered.esp");
    appendU8(d, 2); appendWStrLE(d, @"Removed.esp");
    appendU32LE(d, 2);
    appendU64LE(d, 0x01001234ULL); appendWStrLE(d, @"InventoryMenu"); // remapped
    appendU64LE(d, 0x02001234ULL); appendWStrLE(d, @"Journal Menu");  // dropped
    appendU32LE(d, 0); appendU32LE(d, 0); appendU32LE(d, 0);
    appendU32LE(d, SKSE_SIDECAR_TRAILER);
    return d;
}

int main(void) {
    @autoreleasepool {
        NSFileManager *fm = NSFileManager.defaultManager;
        NSString *root = [NSTemporaryDirectory() stringByAppendingPathComponent:
                          [NSString stringWithFormat:@"macbeth-sd-test-%@", NSUUID.UUID.UUIDString]];
        NSString *gameRoot = [root stringByAppendingPathComponent:@"GameData"];
        NSString *dataDir = [gameRoot stringByAppendingPathComponent:@"Data"];
        NSString *userDir = [root stringByAppendingPathComponent:@"User"];
        NSString *savesDir = [userDir stringByAppendingPathComponent:@"My Games/Skyrim/Saves"];
        NSString *modsRoot = [root stringByAppendingPathComponent:@"Mods"];
        NSString *profDir = [modsRoot stringByAppendingPathComponent:@"profiles/Default"];
        NSString *modWin = [modsRoot stringByAppendingPathComponent:@"mods/WinMod/Scripts"];
        NSString *modLose = [modsRoot stringByAppendingPathComponent:@"mods/LoseMod/Scripts"];
        NSString *modDis = [modsRoot stringByAppendingPathComponent:@"mods/DisMod/Scripts"];
        for (NSString *dir in @[dataDir, savesDir, profDir, modWin, modLose, modDis,
                                [modsRoot stringByAppendingPathComponent:@"overwrite"]]) {
            assert([fm createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil]);
        }

        // Plugins
        writeBytes([dataDir stringByAppendingPathComponent:@"Skyrim.esm"], makeTES4(@[]));
        writeBytes([dataDir stringByAppendingPathComponent:@"Reordered.esp"], makeTES4(@[@"Skyrim.esm"]));
        writeBytes([dataDir stringByAppendingPathComponent:@"NeedsMissing.esp"], makeTES4(@[@"Skyrim.esm", @"GhostMaster.esm"]));
        writeBytes([modsRoot stringByAppendingPathComponent:@"mods/DisMod/Disabled.esp"], makeTES4(@[@"Skyrim.esm"]));
        writeBytes([dataDir stringByAppendingPathComponent:@"Added.esp"], makeTES4(@[@"Skyrim.esm"]));

        // Scripts: inheritance (VarTestScript -> BaseVarScript with MovedVar), Win overrides Lose, Disabled, Hidden
        writeBytes([modLose stringByAppendingPathComponent:@"BaseVarScript.pex"],
                   makePex(@"BaseVarScript", @"ObjectReference", @[@[@"MovedVar", @"ObjectReference"]], @[]));
        writeBytes([modWin stringByAppendingPathComponent:@"VarTestScript.pex"],
                   makePex(@"VarTestScript", @"BaseVarScript", @[@[@"::GuardRef_var", @"Actor"]], @[]));
        writeBytes([modWin stringByAppendingPathComponent:@"CritterSpawn.pex"],
                   makePex(@"CritterSpawn", @"ObjectReference", @[], @[])); // OnLoad removed
        writeBytes([modWin stringByAppendingPathComponent:@"BYOHWorkbenchScript.pex"],
                   makePex(@"BYOHWorkbenchScript", @"ObjectReference", @[], @[]));
        writeBytes([modDis stringByAppendingPathComponent:@"DisabledModScript.pex"],
                   makePex(@"DisabledModScript", @"ObjectReference", @[], @[]));
        writeBytes([modWin stringByAppendingPathComponent:@"HiddenModScript.pex.mohidden"],
                   makePex(@"HiddenModScript", @"ObjectReference", @[], @[]));

        // Profile config (note: CSV formula test name "=EvilMod")
        NSDictionary *ml = @{
            @"version": @1,
            @"mods": @[
                @{@"id": @"LoseMod", @"name": @"LoseMod", @"enabled": @YES},
                @{@"id": @"WinMod", @"name": @"=WinMod", @"enabled": @YES},
                @{@"id": @"DisMod", @"name": @"DisMod", @"enabled": @NO},
            ],
        };
        writeBytes([profDir stringByAppendingPathComponent:@"modlist.json"],
                   [NSJSONSerialization dataWithJSONObject:ml options:0 error:nil]);
        writeBytes([profDir stringByAppendingPathComponent:@"plugins.txt"],
                   [@"Skyrim.esm\nAdded.esp\nReordered.esp\nNeedsMissing.esp\n" dataUsingEncoding:NSUTF8StringEncoding]);

        // Save + sidecar
        NSString *essPath = [savesDir stringByAppendingPathComponent:@"Save 56.ess"];
        writeBytes(essPath, makeTestEss(@[@"Skyrim.esm", @"Reordered.esp", @"Removed.esp", @"Disabled.esp"], @"Arya"));
        writeBytes([savesDir stringByAppendingPathComponent:@"Save 56.macbeth-skse"], makeSidecarV2());

        FNVSaveProfileSnapshot *snap = [FNVSaveDiagnostics buildProfileSnapshotWithGameRoot:[NSURL fileURLWithPath:gameRoot]
                                                                                    userDir:[NSURL fileURLWithPath:userDir]
                                                                            modsStorageRoot:[NSURL fileURLWithPath:modsRoot]
                                                                                profileName:@"Default"
                                                                                skseEnabled:YES
                                                                             skseScriptsDir:@""];
        FNVSaveInventoryCache *cache = [[FNVSaveInventoryCache alloc] init];
        FNVSaveDiagnosticReport *rep = [FNVSaveDiagnostics analyzeSaveAtURL:[NSURL fileURLWithPath:essPath]
                                                            profileSnapshot:snap
                                                                      cache:cache
                                                                isCancelled:nil];
        assert(rep.analysisComplete && rep.supportedFormat);
        assert(rep.missingPluginsCount == 2); // Removed.esp + Disabled.esp
        assert(rep.reorderedPluginsCount == 1); // Reordered.esp
        assert(rep.addedPluginsCount == 2);     // Added.esp + NeedsMissing.esp
        assert(rep.missingScriptTypesCount == 3); // MissingModScript, DisabledModScript, HiddenModScript
        assert(rep.removedVariablesCount == 1); // ::OldProp_var (NOT MovedVar!)
        assert(rep.changedVariableTypesCount == 1); // ::GuardRef_var ObjectReference -> Actor
        assert(rep.affectedStackIssuesCount == 1 && rep.affectedStackFramesCount == 12); // grouped 12x CritterSpawn.OnLoad
        assert(rep.sidecarReport.valid && rep.sidecarReport.registrationsRemapped == 1 && rep.sidecarReport.registrationsDropped == 1);

        // Ensure Hearthfire subtype did NOT trigger a false-positive issue
        for (FNVSaveDiagnosticIssue *di in rep.issues) {
            assert(![di.affectedScript isEqualToString:@"BYOHWorkbenchScript"]);
        }

        // Verify disabled & hidden providers identified
        BOOL sawDis = NO, sawHid = NO, sawMaster = NO;
        for (FNVSaveDiagnosticIssue *di in rep.issues) {
            if ([di.affectedScript isEqualToString:@"DisabledModScript"] && [di.sourceProvider containsString:@"Disabled mod"]) sawDis = YES;
            if ([di.affectedScript isEqualToString:@"HiddenModScript"] && [di.sourceProvider containsString:@"Hidden"]) sawHid = YES;
            if ([di.issueId isEqualToString:@"plugin.master.ghostmaster.esm"]) sawMaster = YES;
        }
        assert(sawDis && sawHid && sawMaster);

        // Synthetic 202 -> 131 Papyrus log correlation test
        NSMutableString *log1 = [NSMutableString string];
        for (int i = 0; i < 27; i++) [log1 appendFormat:@"[01/01/2027 - 12:00:00PM] warning: Unable to get type Missing%d referenced by the save game.\n", i];
        for (int i = 0; i < 92; i++) [log1 appendFormat:@"[01/01/2027 - 12:00:00PM] warning: Could not find type Missing%d in the type table in save\n", i % 27];
        for (int i = 0; i < 52; i++) [log1 appendFormat:@"[01/01/2027 - 12:00:00PM] warning: Variable ::Var%d_var on script VarTestScript loaded from save not found within the actual object.\n", i];
        for (int i = 0; i < 15; i++) [log1 appendFormat:@"[01/01/2027 - 12:00:00PM] warning: Type of variable ::T%d_var on script VarTestScript doesn't match the type loaded in the actual object.\n", i];
        for (int i = 0; i < 12; i++) [log1 appendFormat:@"[01/01/2027 - 12:00:00PM] warning: Function critterspawn..OnLoad in stack frame 0 in stack %d doesn't exist in the in-game resource files\n", 1000 + i];
        for (int i = 0; i < 4; i++)  [log1 appendFormat:@"[01/01/2027 - 12:00:00PM] warning: Function Critter..Fn%d in stack frame 0 in stack %d differs from the in-game resource files\n", i, 2000 + i];

        NSMutableString *log2 = [NSMutableString string];
        for (int i = 0; i < 27; i++) [log2 appendFormat:@"[01/01/2027 - 12:01:00PM] warning: Unable to get type Missing%d referenced by the save game.\n", i];
        for (int i = 0; i < 92; i++) [log2 appendFormat:@"[01/01/2027 - 12:01:00PM] warning: Could not find type Missing%d in the type table in save\n", i % 27];
        for (int i = 0; i < 12; i++) [log2 appendFormat:@"[01/01/2027 - 12:01:00PM] warning: Function critterspawn..OnLoad in stack frame 0 in stack %d doesn't exist in the in-game resource files\n", 9000 + i];

        NSString *l1Path = [root stringByAppendingPathComponent:@"p1.log"];
        NSString *l2Path = [root stringByAppendingPathComponent:@"p2.log"];
        writeBytes(l1Path, [log1 dataUsingEncoding:NSUTF8StringEncoding]);
        writeBytes(l2Path, [log2 dataUsingEncoding:NSUTF8StringEncoding]);
        [FNVSaveDiagnostics correlateReport:rep
                          withPrimaryLogURL:[NSURL fileURLWithPath:l1Path]
                            secondaryLogURL:[NSURL fileURLWithPath:l2Path]
                                      error:nil];
        assert(rep.logWarningTotal == 202);
        assert(rep.logResolvedTotal == 71);
        assert(rep.logPersistedTotal == 131);

        // JSON & CSV export + redaction + CSV formula injection mitigation
        FNVSaveExportOptions *opts = [[FNVSaveExportOptions alloc] init];
        opts.redactIdentifyingInfo = YES;
        NSData *jdata = [FNVSaveDiagnostics exportJSONReport:rep options:opts error:nil];
        assert(jdata.length > 0);
        NSDictionary *jobj = [NSJSONSerialization JSONObjectWithData:jdata options:0 error:nil];
        assert([jobj[@"schemaVersion"] integerValue] == 1);
        assert([jobj[@"save"][@"characterName"] isEqualToString:@""]);

        assert([FNVSaveCSVField(@"=CMD()") isEqualToString:@"'=CMD()"]);
        assert([FNVSaveCSVField(@"+1+2") isEqualToString:@"'+1+2"]);
        assert([FNVSaveCSVField(@"-1") isEqualToString:@"'-1"]);
        assert([FNVSaveCSVField(@"@SUM(A1)") isEqualToString:@"'@SUM(A1)"]);
        assert([FNVSaveCSVField(@"a,b\"c") isEqualToString:@"\"a,b\"\"c\""]);

        // Cache hit verification on warm run
        FNVSaveDiagnosticReport *warm = [FNVSaveDiagnostics analyzeSaveAtURL:[NSURL fileURLWithPath:essPath]
                                                             profileSnapshot:snap
                                                                       cache:cache
                                                                 isCancelled:nil];
        assert(warm.metrics.cacheHits > 0);

        [fm removeItemAtPath:root error:nil];
        printf("PASS: skyrim_save_diagnostics_test (plugins, scripts, vars, Hearthfire, stacks, sidecar, 202->131 log, export, cache)\n");
    }
    return 0;
}
