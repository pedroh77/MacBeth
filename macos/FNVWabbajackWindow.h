#pragma once

#import <AppKit/AppKit.h>
@class FNVWabbajackInstall;
typedef BOOL (^FNVWabbajackCommit)(FNVWabbajackInstall *plan, NSString *name);

@interface FNVWabbajackWindow : NSObject
+ (void)showGalleryForGame:(NSString *)gameDir gameData:(NSURL *)gameData commit:(FNVWabbajackCommit)commit;
+ (void)showQueueForGame:(NSString *)gameDir;
+ (BOOL)downloadEntries:(NSArray<NSDictionary *> *)entries gameDir:(NSString *)gameDir;
// Call before the normal cross-game handoff or install workflow.
+ (BOOL)acceptNxmURL:(NSURL *)url;
@end
