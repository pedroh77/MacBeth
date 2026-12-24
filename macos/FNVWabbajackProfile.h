#pragma once
#import <Foundation/Foundation.h>
#import "FNVWabbajackInstall.h"

// Shared profile persistence/activation backend used by the mod manager and by the headless
// Wabbajack installation tests. Keeping the commit and activation rules here means the integration
// driver exercises the same code path as the UI's final "Create Profile…" callback.
NS_ASSUME_NONNULL_BEGIN

FOUNDATION_EXPORT NSErrorDomain const FNVWabbajackProfileErrorDomain;

// MO2-compatible profile name sanitizing (strips path separators, rejects "." / "..").
NSString * _Nullable FNVProfileSanitizeName(NSString * _Nullable raw);
NSString *FNVProfileDirectory(NSString *storageRoot, NSString *profileName);
NSString *FNVWabbajackProfileModlistPath(NSString *storageRoot, NSString *profileName);
NSString *FNVWabbajackProfilePluginsPath(NSString *storageRoot, NSString *profileName);

NSString *FNVMasterPluginNameForGameDir(NSString *gameDir);
BOOL FNVProfileDefaultArchiveInvalidation(NSString *gameDir);

// Plain or "*"-prefixed plugin names, one per line, comments ignored; order and duplicates preserved
// exactly like the manager's reader (duplicates and blank/comment lines are dropped).
NSArray<NSString *> *FNVProfileReadPluginNames(NSString *path);
BOOL FNVProfileWritePluginNames(NSString *path, NSArray<NSString *> *names);
BOOL FNVProfileWriteLivePluginNames(NSString *gameDir, NSURL *userDir, NSArray<NSString *> *names);

BOOL FNVProfileExists(NSString *storageRoot, NSString *profileName);

// Commit a prepared Wabbajack plan into storageRoot/profiles/<profileName> and storageRoot/mods.
// Verifies all inputs before moving anything, reuses identical deterministic mod folders, and
// rolls back newly moved folders if publishing the profile fails.
BOOL FNVProfileCommitWabbajack(FNVWabbajackInstall *plan, NSString *profileName,
                               NSString *gameDir, NSURL *gameRoot, NSString *storageRoot,
                               NSError **error);

// Mark an existing profile active and synchronize its plugins.txt into the live game plugin file.
BOOL FNVProfileActivate(NSString *storageRoot, NSString *profileName, NSString *gameDir,
                        NSURL *userDir, NSError **error);

// Re-read and validate a persisted profile (used to verify persistence after closing the manager).
NSDictionary * _Nullable FNVProfileLoadModlist(NSString *storageRoot, NSString *profileName,
                                               NSError **error);

NS_ASSUME_NONNULL_END
