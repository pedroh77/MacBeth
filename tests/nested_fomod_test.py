"""Nested-.fomod archive unwrapping in macos/FNVModManager.m.

Classic FNV/FO3 Nexus packages are double-packed: "The Mod Configuration Menu-42507-1-5.7z" holds
only Readme.txt and "The Mod Configuration Menu.fomod", and that .fomod (itself a zip or 7z) is what
contains The Mod Configuration Menu.esp, menus/, textures/, Config/, NVSE/ and the C#-scripted
fomod/ metadata MCM 1.5 ships instead of a ModuleConfig.xml.

FNVUnwrapNestedFomodIfNeeded() is the helper that unpacks such an inner archive in place. This suite
extracts the real code from FNVModManager.m — the Data-root normaliser, FOMOD detection, the archive
extractor and the unwrapper, byte-identical to the shipped source — and compiles it against a small
harness that builds genuine double-packed zips with Python's zipfile and then inspects the result.
No game data, no AppKit, no display.
"""
import subprocess
import tempfile
import zipfile
from pathlib import Path

root = Path(__file__).resolve().parents[1]
macos = root / 'macos'
source_path = macos / 'FNVModManager.m'

# (start marker, end marker) regions copied verbatim out of FNVModManager.m, in dependency order.
REGIONS = [
    ('static NSArray<NSString *> *FNVKnownDataDirNames(void) {',
     'return exts;\n}'),
    ('static BOOL FNVIsDirectory(NSString *path) {',
     'return [NSFileManager.defaultManager fileExistsAtPath:path isDirectory:&isDir] && isDir;\n}'),
    # FNVContentEntries through FNVDirHasKnownDataContent (the two are adjacent in the source).
    ('static NSMutableArray<NSString *> *FNVContentEntries(NSString *dir) {',
     '    return NO;\n}'),
    ('static NSString *FNVNormalizeDataRoot(NSString *root) {',
     '    return cur;\n}'),
    ('static NSString *FNVFindCaseInsensitiveChild(NSString *dir, NSString *name) {',
     '#pragma mark - Archive extraction'),
    ('#pragma mark - Archive extraction',
     '#pragma mark - Nested (.fomod) archives'),
    ('#pragma mark - Nested (.fomod) archives',
     '#pragma mark - TES4 plugin header parsing'),
]


def extract_regions():
    """Copies each (start, end) region verbatim, then emits them in file order, so the code under
    test is byte-identical to the shipped source."""
    source = source_path.read_text()
    spans = []
    for start, end in REGIONS:
        at = source.index(start)
        stop = source.index(end, at) + len(end)
        spans.append((at, stop))
    spans.sort()
    return '\n\n'.join(source[a:b] for a, b in spans)


PRELUDE = '''\
#import <Foundation/Foundation.h>
#import <dispatch/dispatch.h>
#include <stdio.h>
#include <string.h>

// FNVFileExists sits outside the copied regions (it lives with the plugin-file helpers above them).
static BOOL FNVFileExists(NSString *path) {
    return path.length > 0 && [NSFileManager.defaultManager fileExistsAtPath:path];
}
'''

HARNESS = r'''
static NSUInteger gChecks, gFailures;
static void FNVCheck(BOOL ok, NSString *label) {
    gChecks++;
    if (!ok) gFailures++;
    printf("%s: %s\n", ok ? "PASS" : "FAIL", label.UTF8String);
}

static NSString *gRoot;
static NSFileManager *gFM;

static NSString *FNVScratch(NSString *name) {
    NSString *dir = [gRoot stringByAppendingPathComponent:name];
    [gFM createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:NULL];
    return dir;
}

static void FNVWrite(NSString *path) {
    [gFM createDirectoryAtPath:path.stringByDeletingLastPathComponent
   withIntermediateDirectories:YES attributes:nil error:NULL];
    [@"" writeToFile:path atomically:YES encoding:NSUTF8StringEncoding error:NULL];
}

// Sorted, dot-file-free leaf list of a directory (not recursive).
static NSArray<NSString *> *FNVLeaves(NSString *dir) {
    NSMutableArray<NSString *> *out = [NSMutableArray array];
    for (NSString *leaf in [gFM contentsOfDirectoryAtPath:dir error:NULL]) {
        if ([leaf hasPrefix:@"."]) continue;
        [out addObject:leaf];
    }
    [out sortUsingSelector:@selector(compare:)];
    return out;
}

int main(void) {
    @autoreleasepool {
        gFM = NSFileManager.defaultManager;
        gRoot = [NSTemporaryDirectory() stringByAppendingPathComponent:
                    [NSString stringWithFormat:@"fnv-nested-fomod-%@", NSUUID.UUID.UUIDString]];
        [gFM createDirectoryAtPath:gRoot withIntermediateDirectories:YES attributes:nil error:NULL];

        // The archives themselves are built by the Python driver; it passes their paths in argv.
        NSArray<NSString *> *argv = NSProcessInfo.processInfo.arguments;
        if (argv.count < 4) {
            printf("FAIL: expected <double-packed.zip> <plain.zip> <fomod.zip> on the command line\n");
            return 1;
        }
        NSString *doublePacked = argv[1];
        NSString *plainArchive = argv[2];
        NSString *fomodArchive = argv[3];

        // ---- 1. a double-packed archive (Readme.txt + Inner.fomod) is unwrapped ----
        NSString *outer = FNVScratch(@"outer");
        NSString *failure = nil;
        BOOL extracted = FNVExtractArchive(doublePacked, outer, &failure);
        FNVCheck(extracted, @"double-packed archive extracts");
        FNVCheck([FNVLeaves(outer) containsObject:@"Readme.txt"], @"wrapper still has Readme.txt after extraction");
        NSString *normBefore = FNVNormalizeDataRoot(outer);
        FNVCheck(!FNVDirHasKnownDataContent(normBefore),
                 @"the wrapper's own root has no Data content (that is why unwrapping is needed)");
        FNVCheck(FNVDetectFomod(outer) == nil, @"the wrapper has no ModuleConfig.xml");

        failure = nil;
        BOOL unwrapped = FNVUnwrapNestedFomodIfNeeded(outer, &failure);
        FNVCheck(unwrapped, [NSString stringWithFormat:@"FNVUnwrapNestedFomodIfNeeded returns YES (failure: %@)",
                                                       failure ?: @"none"]);

        NSString *norm = FNVNormalizeDataRoot(outer);
        FNVCheck(FNVDirHasKnownDataContent(norm), @"unwrapped root carries Data content");
        FNVCheck([norm isEqualToString:outer], @"unwrapped root is the extraction directory itself");
        FNVCheck(FNVFileExists([outer stringByAppendingPathComponent:@"The Mod Configuration Menu.esp"]),
                 @"The Mod Configuration Menu.esp sits at the unwrapped root");
        FNVCheck(FNVFileExists([outer stringByAppendingPathComponent:@"menus/options/start_menu.xml"]),
                 @"menus/options/start_menu.xml survived the unwrap");
        FNVCheck(FNVFileExists([outer stringByAppendingPathComponent:@"fomod/script.cs"]),
                 @"the inner fomod/ metadata is kept for FOMOD detection");
        BOOL leftoverFomod = NO;
        for (NSString *leaf in FNVLeaves(outer))
            if ([leaf.pathExtension.lowercaseString isEqualToString:@"fomod"]) leftoverFomod = YES;
        FNVCheck(!leftoverFomod, @"the inner .fomod archive itself is gone from the root");
        // Idempotent: running it again on the unwrapped root must be a no-op.
        FNVCheck(FNVUnwrapNestedFomodIfNeeded(outer, &failure), @"second pass is a no-op");
        FNVCheck(FNVFileExists([outer stringByAppendingPathComponent:@"The Mod Configuration Menu.esp"]),
                 @"second pass left the unwrapped content alone");

        // ---- 2. an ordinary archive is never touched ----
        NSString *plain = FNVScratch(@"plain");
        failure = nil;
        FNVCheck(FNVExtractArchive(plainArchive, plain, &failure), @"plain archive extracts");
        NSArray<NSString *> *plainBefore = FNVLeaves(plain);
        FNVCheck(FNVUnwrapNestedFomodIfNeeded(plain, &failure), @"plain archive reports nothing to unwrap");
        FNVCheck([FNVLeaves(plain) isEqualToArray:plainBefore], @"plain archive content is untouched");
        FNVCheck(FNVFileExists([plain stringByAppendingPathComponent:@"Something.esp"]),
                 @"plain archive still has its plugin");
        FNVCheck(FNVFileExists([plain stringByAppendingPathComponent:@"textures/thing.dds"]),
                 @"plain archive still has its asset folder");

        // ---- 3. a real FOMOD archive (fomod/ModuleConfig.xml) is never unwrapped ----
        NSString *fomod = FNVScratch(@"fomod");
        failure = nil;
        FNVCheck(FNVExtractArchive(fomodArchive, fomod, &failure), @"FOMOD archive extracts");
        FNVCheck(FNVDetectFomod(fomod) != nil, @"FOMOD archive has a ModuleConfig.xml");
        NSArray<NSString *> *fomodBefore = FNVLeaves(fomod);
        FNVCheck(FNVUnwrapNestedFomodIfNeeded(fomod, &failure), @"FOMOD archive reports nothing to unwrap");
        FNVCheck([FNVLeaves(fomod) isEqualToArray:fomodBefore], @"FOMOD archive content is untouched");

        [gFM removeItemAtPath:gRoot error:NULL];
        printf("%lu checks, %lu failures\n", (unsigned long)gChecks, (unsigned long)gFailures);
        return gFailures ? 1 : 0;
    }
}
'''


def build_archives(work):
    """Writes Readme.txt + Inner.fomod (double-packed), a plain mod and a real FOMOD package."""
    # The inner .fomod: exactly what MCM 1.5 ships.
    inner_bytes = work / 'inner.fomod.zip'
    with zipfile.ZipFile(inner_bytes, 'w', zipfile.ZIP_DEFLATED) as zf:
        zf.writestr('The Mod Configuration Menu.esp', b'TES4' + b'\0' * 60)
        zf.writestr('menus/options/start_menu.xml', b'<menu name="MCM"/>')
        zf.writestr('textures/interface/mcm.dds', b'DDS ')
        zf.writestr('Config/MCM/config.ini', b'[General]\n')
        zf.writestr('NVSE/Plugins/MCM.dll', b'MZ')
        zf.writestr('fomod/info.xml', b'<fomod><Name>The Mod Configuration Menu</Name></fomod>')
        zf.writestr('fomod/script.cs', b'// MCM 1.5 C# installer')
    inner_bytes.rename(work / 'The Mod Configuration Menu.fomod')

    double_packed = work / 'double-packed.zip'
    with zipfile.ZipFile(double_packed, 'w', zipfile.ZIP_DEFLATED) as zf:
        zf.writestr('Readme.txt', b'The Mod Configuration Menu 1.5\n')
        zf.write(work / 'The Mod Configuration Menu.fomod', 'The Mod Configuration Menu.fomod')

    plain = work / 'plain.zip'
    with zipfile.ZipFile(plain, 'w', zipfile.ZIP_DEFLATED) as zf:
        zf.writestr('Something.esp', b'TES4' + b'\0' * 60)
        zf.writestr('textures/thing.dds', b'DDS ')
        zf.writestr('readme.txt', b'hello\n')

    fomod = work / 'fomod-package.zip'
    with zipfile.ZipFile(fomod, 'w', zipfile.ZIP_DEFLATED) as zf:
        zf.writestr('ModulePackage/Module.esp', b'TES4' + b'\0' * 60)
        zf.writestr('ModulePackage/fomod/ModuleConfig.xml',
                    b'<config><moduleName>Package</moduleName></config>')
    return double_packed, plain, fomod


def main():
    extracted = extract_regions()

    with tempfile.TemporaryDirectory(prefix='fnv-nested-fomod-') as temp:
        work = Path(temp)
        double_packed, plain, fomod = build_archives(work)

        source = work / 'nested_fomod_harness.m'
        source.write_text(PRELUDE + extracted + '\n' + HARNESS)

        binary = work / 'nested-fomod-test'
        subprocess.run(
            [
                'xcrun', 'clang',
                '-fobjc-arc',
                '-O1',
                '-Wall',
                '-Wextra',
                '-Wno-unused-function',
                '-Wno-covered-switch-default',
                '-Wno-deprecated-declarations',
                '-I', str(macos),
                '-framework', 'Foundation',
                str(source),
                '-o', str(binary),
            ],
            check=True,
        )
        result = subprocess.run([str(binary), str(double_packed), str(plain), str(fomod)],
                                text=True, capture_output=True)
        print(result.stdout.strip())
        if result.returncode:
            if result.stderr.strip():
                print(result.stderr.strip(), flush=True)
            raise SystemExit(f'nested fomod tests failed (exit {result.returncode})')


if __name__ == '__main__':
    main()