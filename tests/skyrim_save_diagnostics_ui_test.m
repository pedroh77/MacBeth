// Headless AppKit UI & concurrency test for FNVSaveDiagnosticsWindow.
#import <AppKit/AppKit.h>
#import "FNVSaveDiagnosticsWindow.h"
#include <assert.h>
#include <stdio.h>

int main(void) {
    @autoreleasepool {
        [NSApplication sharedApplication];
        NSFileManager *fm = NSFileManager.defaultManager;
        NSString *root = [NSTemporaryDirectory() stringByAppendingPathComponent:
                          [NSString stringWithFormat:@"macbeth-sdui-test-%@", NSUUID.UUID.UUIDString]];
        NSString *gameRoot = [root stringByAppendingPathComponent:@"GameData"];
        NSString *userDir = [root stringByAppendingPathComponent:@"User"];
        NSString *savesDir = [userDir stringByAppendingPathComponent:@"My Games/Skyrim/Saves"];
        NSString *modsRoot = [root stringByAppendingPathComponent:@"Mods"];
        [fm createDirectoryAtPath:[gameRoot stringByAppendingPathComponent:@"Data"] withIntermediateDirectories:YES attributes:nil error:nil];
        [fm createDirectoryAtPath:savesDir withIntermediateDirectories:YES attributes:nil error:nil];
        [fm createDirectoryAtPath:[modsRoot stringByAppendingPathComponent:@"profiles/Default"] withIntermediateDirectories:YES attributes:nil error:nil];

        FNVSaveInventoryCache *cache = [[FNVSaveInventoryCache alloc] init];
        FNVSaveDiagnosticsWindow *wc = [[FNVSaveDiagnosticsWindow alloc] initWithGameRoot:[NSURL fileURLWithPath:gameRoot]
                                                                                  userDir:[NSURL fileURLWithPath:userDir]
                                                                          modsStorageRoot:[NSURL fileURLWithPath:modsRoot]
                                                                              profileName:@"Default"
                                                                     profileSpecificSaves:NO
                                                                              skseEnabled:YES
                                                                           skseScriptsDir:@""
                                                                                    cache:cache];
        NSWindow *win = [wc makeWindow];
        assert(win != nil);
        // 1. Empty saves directory handled cleanly
        assert(wc.saves.count == 0 && wc.selectedSave == nil);

        // 2. Malformed save does not crash UI and reports failure status
        NSString *bad = [savesDir stringByAppendingPathComponent:@"Corrupt.ess"];
        [@"NOT_A_SAVE" writeToFile:bad atomically:YES encoding:NSUTF8StringEncoding error:nil];
        [wc reloadSaves];
        assert(wc.saves.count == 1 && wc.selectedSave != nil);

        __block FNVSaveDiagnosticReport *doneReport = nil;
        __block BOOL finished = NO;
        [wc analyzeSelectedSaveWithCompletion:^(FNVSaveDiagnosticReport *report) {
            doneReport = report;
            finished = YES;
        }];
        NSDate *deadline = [NSDate dateWithTimeIntervalSinceNow:5.0];
        while (!finished && [deadline timeIntervalSinceNow] > 0) {
            [NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.01]];
        }
        assert(finished && doneReport != nil);
        assert(doneReport.overallStatus == FNVSaveAnalysisStatusFailedToParse);

        // 3. Cancellation and profile switch mid-flight
        [wc analyzeSelectedSaveWithCompletion:nil];
        [wc cancelAnalysis];
        assert(!wc.analyzing);

        [wc switchProfile:@"AltProfile" profileSpecificSaves:YES];
        assert([wc.profileName isEqualToString:@"AltProfile"]);
        assert(wc.saves.count == 0);

        [wc closeDiagnostics];
        [win close];
        [fm removeItemAtPath:root error:nil];
        printf("PASS: skyrim_save_diagnostics_ui_test (empty, malformed, cancel, profile switch, close)\n");
    }
    return 0;
}
