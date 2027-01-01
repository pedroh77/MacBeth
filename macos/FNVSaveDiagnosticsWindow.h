#pragma once

#import <AppKit/AppKit.h>
#import "FNVSaveDiagnostics.h"

// Native AppKit window controller for Skyrim Classic save compatibility diagnostics.
// Strictly read-only: never modifies saves, sidecars, mods, profiles, or Skyrim.ini.
@interface FNVSaveDiagnosticsWindow : NSWindowController <NSWindowDelegate,
                                                          NSTableViewDataSource,
                                                          NSTableViewDelegate>

@property (nonatomic, readonly, strong) NSArray<FNVSaveMetadata *> *saves;
@property (nonatomic, readonly, strong) FNVSaveMetadata *selectedSave;
@property (nonatomic, readonly, strong) FNVSaveDiagnosticReport *currentReport;
@property (nonatomic, readonly) BOOL analyzing;
@property (nonatomic, readonly) NSUInteger analysisGeneration;
@property (nonatomic, copy) NSString *profileName;
@property (nonatomic) BOOL skseEnabled;
@property (nonatomic, copy) NSString *skseScriptsDir;
@property (nonatomic, strong) FNVSaveInventoryCache *inventoryCache;

- (instancetype)initWithGameRoot:(NSURL *)gameRoot
                         userDir:(NSURL *)userDir
                 modsStorageRoot:(NSURL *)modsStorageRoot
                     profileName:(NSString *)profileName
            profileSpecificSaves:(BOOL)profileSpecificSaves
                     skseEnabled:(BOOL)skseEnabled
                  skseScriptsDir:(NSString *)skseScriptsDir
                           cache:(FNVSaveInventoryCache *)cache;

- (NSWindow *)makeWindow;

// Modal presentation entry point from FNVModManager.
+ (void)presentFromWindow:(NSWindow *)parentWindow
                 gameRoot:(NSURL *)gameRoot
                  userDir:(NSURL *)userDir
          modsStorageRoot:(NSURL *)modsStorageRoot
              profileName:(NSString *)profileName
     profileSpecificSaves:(BOOL)profileSpecificSaves
              skseEnabled:(BOOL)skseEnabled
           skseScriptsDir:(NSString *)skseScriptsDir
                    cache:(FNVSaveInventoryCache *)cache;

// Programmatic control (also used by headless UI concurrency tests).
- (void)reloadSaves;
- (void)selectSaveAtURL:(NSURL *)essURL;
- (void)analyzeSelectedSaveWithCompletion:(void (^)(FNVSaveDiagnosticReport *report))completion;
- (void)cancelAnalysis;
- (void)switchProfile:(NSString *)profileName
 profileSpecificSaves:(BOOL)profileSpecificSaves;
- (void)closeDiagnostics;

@end
