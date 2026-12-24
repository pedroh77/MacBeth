#pragma once
#import "FNVWabbajack.h"

// All extracted files stay in scratch storage until the manager commits a new profile.
@interface FNVWabbajackInstall : NSObject
@property (nonatomic, readonly) NSURL *root;
@property (nonatomic, strong) NSURL *gameData;
@property (nonatomic, readonly) NSArray<NSString *> *profileINIs;
- (BOOL)stageINIsAtURL:(NSURL *)dir error:(NSError **)error;
@property (nonatomic, readonly) NSArray<NSString *> *profiles;
@property (nonatomic, readonly) NSArray<NSDictionary *> *mods;
@property (nonatomic, readonly) NSArray<NSString *> *plugins;
@property (nonatomic, readonly) NSArray<NSString *> *skipped;
// Upstream disabled mods (not installed, but retained for review/audit fidelity).
@property (nonatomic, readonly) NSArray<NSString *> *disabled;
// Profile plugins with no staged mod or game Data file; empty when everything resolved.
@property (nonatomic, readonly) NSArray<NSString *> *missingPlugins;
+ (instancetype)openList:(FNVWabbajackList *)list error:(NSError **)error;
- (BOOL)prepareProfile:(NSString *)profile entries:(NSArray<NSDictionary *> *)entries
              progress:(NSProgress *)progress error:(NSError **)error;
@end
