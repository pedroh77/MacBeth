#pragma once

#import <AppKit/AppKit.h>
#import "FNVModlistIO.h"
@class FNVWabbajackInstall;
typedef BOOL (^FNVWabbajackCommit)(FNVWabbajackInstall *plan, NSString *name);

@interface FNVWabbajackWindow : NSObject
+ (void)showGalleryForGame:(NSString *)gameDir gameData:(NSURL *)gameData commit:(FNVWabbajackCommit)commit;
+ (void)showQueueForGame:(NSString *)gameDir;
+ (BOOL)downloadEntries:(NSArray<NSDictionary *> *)entries gameDir:(NSString *)gameDir;
+ (BOOL)downloadEntries:(NSArray<NSDictionary *> *)entries
                gameDir:(NSString *)gameDir
                  title:(NSString *)windowTitle
            actionTitle:(NSString *)actionTitle
              backTitle:(NSString *)backTitle;
+ (void)applyCompletedFilesToModlistEntries:(NSArray<FNVModlistEntry *> *)modlistEntries
                               queueEntries:(NSArray<NSDictionary *> *)queueEntries;
// Call before the normal cross-game handoff or install workflow.
+ (BOOL)acceptNxmURL:(NSURL *)url;
@end
