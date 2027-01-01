#pragma once

#import "FNVModlistIO.h"

@class FNVNxmLink;

@interface FNVWabbajackList : NSObject
@property (nonatomic, copy) NSString *identifier;
@property (nonatomic, copy) NSString *title;
@property (nonatomic, copy) NSString *author;
@property (nonatomic, copy) NSString *version;
@property (nonatomic, copy) NSString *gameDir;
@property (nonatomic, copy) NSString *summary;
@property (nonatomic, copy) NSString *packageHash;
@property (nonatomic) long long packageSize;
@property (nonatomic) long long archivesSize;
@property (nonatomic, copy) NSArray<NSString *> *tags;
@property (nonatomic, strong) NSURL *imageURL;
@property (nonatomic, strong) NSURL *localPackage;
@property (nonatomic) long long installedSize;
@property (nonatomic) BOOL featured;
@property (nonatomic) BOOL nsfw;
@property (nonatomic) BOOL unavailable;
@property (nonatomic, strong) NSURL *packageURL;
@property (nonatomic, strong) NSURL *readmeURL;
@end

// Blocking operations for use on a worker queue.
@interface FNVWabbajack : NSObject
+ (NSArray<FNVWabbajackList *> *)loadCatalogWithFailures:(NSInteger *)failures error:(NSError **)error;
+ (FNVExternalModlistReport *)inspectCatalogList:(FNVWabbajackList *)list error:(NSError **)error;
+ (FNVExternalModlistReport *)inspectPackage:(FNVWabbajackList *)list
                                   progress:(NSProgress *)progress error:(NSError **)error;
+ (NSImage *)coverForList:(FNVWabbajackList *)list;
+ (NSURL *)verifiedArchive:(NSDictionary *)entry progress:(NSProgress *)progress;
+ (NSDictionary *)manifestAtURL:(NSURL *)url error:(NSError **)error;
+ (NSString *)hashForFile:(NSURL *)file error:(NSError **)error;
+ (NSString *)gameDirForListGame:(NSString *)game;
+ (NSString *)nexusDomainForStateGame:(NSString *)game;
+ (NSArray<NSDictionary *> *)queueEntriesForReport:(FNVExternalModlistReport *)report
                                         gameDir:(NSString *)gameDir compatibleOnly:(BOOL)compatibleOnly;
+ (NSArray<NSDictionary *> *)queueEntriesForModlistDocument:(FNVModlistDocument *)doc
                                                    entries:(NSArray<FNVModlistEntry *> *)entries
                                                    gameDir:(NSString *)gameDir;
+ (NSURL *)pageForEntry:(NSDictionary *)entry;
+ (BOOL)entry:(NSDictionary *)entry matchesNxmLink:(FNVNxmLink *)link;
+ (BOOL)isEntryCached:(NSDictionary *)entry progress:(NSProgress *)progress;
+ (BOOL)cacheEntry:(NSDictionary *)entry nexusLink:(FNVNxmLink *)link localFile:(NSURL *)localFile
          progress:(NSProgress *)progress error:(NSError **)error;
+ (BOOL)cacheEntry:(NSDictionary *)entry nexusLink:(FNVNxmLink *)link localFile:(NSURL *)localFile
          progress:(NSProgress *)progress outPath:(NSURL **)outPath error:(NSError **)error;
@end
