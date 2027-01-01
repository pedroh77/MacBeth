#pragma once

#import <Foundation/Foundation.h>

// Read-only Skyrim Classic / Legendary Edition (.ess) save compatibility diagnostic engine.
// Foundation-only (no AppKit, no guest memory, no GPU) so it runs headlessly in tests and CLI tools.

typedef NS_ENUM(NSInteger, FNVSaveDiagnosticSeverity) {
    FNVSaveDiagnosticSeverityInfo = 0,
    FNVSaveDiagnosticSeverityWarning = 1,
    FNVSaveDiagnosticSeverityHigh = 2,
    FNVSaveDiagnosticSeverityCritical = 3,
};

typedef NS_ENUM(NSInteger, FNVSaveDiagnosticConfidence) {
    FNVSaveDiagnosticConfidenceConfirmed = 0,
    FNVSaveDiagnosticConfidenceProbable = 1,
    FNVSaveDiagnosticConfidenceUnknown = 2,
};

typedef NS_ENUM(NSInteger, FNVSaveDiagnosticCategory) {
    FNVSaveDiagnosticCategoryParser = 0,
    FNVSaveDiagnosticCategoryPlugin = 1,
    FNVSaveDiagnosticCategoryScript = 2,
    FNVSaveDiagnosticCategoryVariable = 3,
    FNVSaveDiagnosticCategoryStack = 4,
    FNVSaveDiagnosticCategorySidecar = 5,
    FNVSaveDiagnosticCategoryLog = 6,
};

typedef NS_ENUM(NSInteger, FNVSaveAnalysisStatus) {
    FNVSaveAnalysisStatusNotAnalyzed = 0,
    FNVSaveAnalysisStatusAnalyzing = 1,
    FNVSaveAnalysisStatusNoDetectedIssues = 2,
    FNVSaveAnalysisStatusReviewRecommended = 3,
    FNVSaveAnalysisStatusHighRiskDependencies = 4,
    FNVSaveAnalysisStatusIncompleteAnalysis = 5,
    FNVSaveAnalysisStatusUnsupportedFormat = 6,
    FNVSaveAnalysisStatusFailedToParse = 7,
};

typedef NS_ENUM(NSInteger, FNVSaveLogCorrelationState) {
    FNVSaveLogCorrelationStateStaticOnly = 0,
    FNVSaveLogCorrelationStatePredictedAndConfirmed = 1,
    FNVSaveLogCorrelationStateRuntimeLogOnly = 2,
    FNVSaveLogCorrelationStateResolvedInLaterLog = 3,
    FNVSaveLogCorrelationStatePersistedInLaterLog = 4,
};

@interface FNVSaveMetadata : NSObject
@property (nonatomic, strong) NSURL *fileURL;
@property (nonatomic, copy) NSString *filename;
@property (nonatomic) NSUInteger saveNumber;
@property (nonatomic, copy) NSString *characterName;
@property (nonatomic) NSUInteger characterLevel;
@property (nonatomic, copy) NSString *location;
@property (nonatomic, copy) NSString *gameDate;
@property (nonatomic, strong) NSDate *modifiedDate;
@property (nonatomic) uint64_t fileSize;
@property (nonatomic) NSUInteger saveVersion;
@property (nonatomic) NSUInteger formVersion;
@property (nonatomic) NSUInteger pluginCount;
@property (nonatomic) NSUInteger screenshotWidth;
@property (nonatomic) NSUInteger screenshotHeight;
@property (nonatomic) uint64_t screenshotOffset;
@property (nonatomic) uint64_t screenshotSize;
@property (nonatomic) BOOL hasMacBethSidecar;
@property (nonatomic, strong) NSURL *sidecarURL;
@property (nonatomic) NSUInteger sidecarVersion;
@property (nonatomic) BOOL hasWindowsSkseSidecar;
@property (nonatomic) BOOL supportedFormat;
@property (nonatomic, copy) NSString *parseError;
@end

@interface FNVSaveDiagnosticIssue : NSObject
@property (nonatomic, copy) NSString *issueId;
@property (nonatomic) FNVSaveDiagnosticCategory category;
@property (nonatomic) FNVSaveDiagnosticSeverity severity;
@property (nonatomic) FNVSaveDiagnosticConfidence confidence;
@property (nonatomic, copy) NSString *title;
@property (nonatomic, copy) NSString *explanation;
@property (nonatomic, copy) NSString *affectedPlugin;
@property (nonatomic, copy) NSString *affectedMod;
@property (nonatomic, copy) NSString *affectedScript;
@property (nonatomic, copy) NSString *affectedVariable;
@property (nonatomic, copy) NSString *friendlyPropertyName;
@property (nonatomic, copy) NSString *affectedFunction;
@property (nonatomic, copy) NSString *affectedState;
@property (nonatomic, copy) NSString *savedType;
@property (nonatomic, copy) NSString *currentType;
@property (nonatomic) NSInteger savedPluginIndex;    // -1 if absent
@property (nonatomic) NSInteger currentPluginIndex;  // -1 if absent
@property (nonatomic) NSUInteger affectedInstanceCount;
@property (nonatomic) NSUInteger affectedStackCount;
@property (nonatomic) NSUInteger occurrenceCount;
@property (nonatomic, copy) NSArray<NSString *> *relevantFormIDs;
@property (nonatomic, copy) NSString *sourceProvider;
@property (nonatomic, copy) NSArray<NSString *> *otherProviders;
@property (nonatomic, copy) NSArray<NSString *> *relatedIssueIds;
@property (nonatomic, copy) NSString *recommendedAction;
@property (nonatomic, copy) NSString *technicalEvidence;
@property (nonatomic) BOOL fromRuntimeLog;
@property (nonatomic) FNVSaveLogCorrelationState logCorrelationState;
@end

@interface FNVSavePluginComparison : NSObject
@property (nonatomic, copy) NSString *status;        // @"OK", @"Reordered", @"Added", @"Disabled", @"Missing", @"Missing DLC", @"Missing Master"
@property (nonatomic, copy) NSString *pluginName;
@property (nonatomic) NSInteger savedIndex;          // -1 if not in save
@property (nonatomic) NSInteger currentIndex;        // -1 if not active
@property (nonatomic, copy) NSString *origin;
@property (nonatomic, copy) NSString *recommendation;
@property (nonatomic) FNVSaveDiagnosticSeverity severity;
@end

@interface FNVSaveScriptComparison : NSObject
@property (nonatomic, copy) NSString *status;        // @"OK", @"Missing", @"Missing Parent", @"Cycle", @"Corrupted"
@property (nonatomic, copy) NSString *scriptClass;
@property (nonatomic) NSUInteger savedInstances;
@property (nonatomic, copy) NSString *currentProvider;
@property (nonatomic, copy) NSArray<NSString *> *otherProviders;
@property (nonatomic, copy) NSString *parentClass;
@property (nonatomic) FNVSaveDiagnosticConfidence confidence;
@property (nonatomic) BOOL precedenceUncertain;
@end

@interface FNVSaveVariableComparison : NSObject
@property (nonatomic, copy) NSString *scriptClass;
@property (nonatomic, copy) NSString *variableName;
@property (nonatomic, copy) NSString *friendlyPropertyName;
@property (nonatomic, copy) NSString *savedType;
@property (nonatomic, copy) NSString *currentType;
@property (nonatomic) NSUInteger affectedInstances;
@property (nonatomic, copy) NSString *compatibility; // @"Removed", @"Narrowing", @"Widening", @"Incompatible", @"Array Mismatch", @"Case Only"
@property (nonatomic, copy) NSString *provider;
@property (nonatomic) FNVSaveDiagnosticSeverity severity;
@property (nonatomic) FNVSaveDiagnosticConfidence confidence;
@end

@interface FNVSaveStackComparison : NSObject
@property (nonatomic, copy) NSString *scriptClass;
@property (nonatomic, copy) NSString *stateName;
@property (nonatomic, copy) NSString *functionName;
@property (nonatomic) NSUInteger affectedFrames;
@property (nonatomic, copy) NSString *status;        // @"Missing Script", @"Missing State", @"Missing Function", @"Signature Changed", @"Invalid IP", @"Modified Bytecode", @"OK"
@property (nonatomic, copy) NSString *explanation;
@property (nonatomic) FNVSaveDiagnosticSeverity severity;
@property (nonatomic) FNVSaveDiagnosticConfidence confidence;
@end

@interface FNVSaveSidecarReport : NSObject
@property (nonatomic) BOOL present;
@property (nonatomic) BOOL valid;
@property (nonatomic) NSUInteger version;
@property (nonatomic) BOOL hasWindowsSkseSidecar;
@property (nonatomic, copy) NSString *validationMessage;
@property (nonatomic) NSUInteger savedPluginCount;
@property (nonatomic) NSUInteger menuRegistrations;
@property (nonatomic) NSUInteger keyRegistrations;
@property (nonatomic) NSUInteger controlRegistrations;
@property (nonatomic) NSUInteger modEventRegistrations;
@property (nonatomic) NSUInteger registrationsValid;
@property (nonatomic) NSUInteger registrationsRemapped;
@property (nonatomic) NSUInteger registrationsDropped;
@property (nonatomic) NSUInteger registrationsUncertain;
@property (nonatomic, copy) NSArray<NSDictionary *> *pluginMap;
@end

@interface FNVSaveLogEntry : NSObject
@property (nonatomic, copy) NSString *category;
@property (nonatomic, copy) NSString *script;
@property (nonatomic, copy) NSString *variableOrFunction;
@property (nonatomic, copy) NSString *normalizedMessage;
@property (nonatomic, copy) NSString *sampleLine;
@property (nonatomic) NSUInteger occurrences;
@property (nonatomic) BOOL isError;
@property (nonatomic) FNVSaveLogCorrelationState correlationState;
@property (nonatomic) NSUInteger secondaryOccurrences;
@end

@interface FNVSaveAnalysisMetrics : NSObject
@property (nonatomic) double elapsedMs;
@property (nonatomic) uint64_t residentMemoryBytes;
@property (nonatomic) NSUInteger bsaIndexesRead;
@property (nonatomic) NSUInteger pexExtracted;
@property (nonatomic) NSUInteger pexParsed;
@property (nonatomic) NSUInteger cacheHits;
@property (nonatomic) NSUInteger cacheMisses;
@end

@interface FNVSaveProfileSnapshot : NSObject
@property (nonatomic, copy) NSString *profileName;
@property (nonatomic, copy) NSString *fingerprint;
@property (nonatomic, strong) NSURL *gameRoot;
@property (nonatomic, strong) NSURL *userDir;
@property (nonatomic, strong) NSURL *modsStorageRoot;
@property (nonatomic) BOOL skseEnabled;
@property (nonatomic) BOOL skseScriptsValid;
@property (nonatomic, copy) NSString *skseScriptsDir;
@property (nonatomic) BOOL profileSpecificSaves;
@property (nonatomic) BOOL profileSpecificIni;
@property (nonatomic, copy) NSArray<NSString *> *enabledPlugins;     // load order, Skyrim.esm first
@property (nonatomic, copy) NSArray<NSString *> *disabledPlugins;
@property (nonatomic, copy) NSDictionary<NSString *, NSString *> *pluginOrigins;   // lowercase -> label
@property (nonatomic, copy) NSDictionary<NSString *, NSString *> *pluginPaths;     // lowercase -> path
@property (nonatomic, copy) NSDictionary<NSString *, NSArray<NSString *> *> *pluginMasters; // lowercase -> masters
@property (nonatomic, copy) NSDictionary<NSString *, NSString *> *disabledPluginOrigins; // lowercase -> reason
@property (nonatomic, copy) NSArray<NSDictionary *> *enabledMods;    // {id, name, path} ascending priority
@property (nonatomic, copy) NSArray<NSDictionary *> *disabledMods;   // {id, name, path}
@property (nonatomic, copy) NSArray<NSString *> *officialBSAs;       // ordered names
@property (nonatomic, copy) NSArray<NSDictionary *> *activeBSAs;     // {path, name, origin, plugin, uncertain}
@property (nonatomic, copy) NSArray<NSDictionary *> *looseLayers;    // {path, origin, priority} ascending
@property (nonatomic, copy) NSArray<NSDictionary *> *inactiveBSAs;   // disabled mods' BSAs (lazy)
@property (nonatomic, copy) NSArray<NSDictionary *> *inactiveLooseLayers; // disabled mods' Scripts/
@end

// Thread-safe reusable cache for BSA directory indices and parsed PEX metadata.
@interface FNVSaveInventoryCache : NSObject
- (void)invalidateAll;
- (void)invalidateIfFingerprintDiffers:(NSString *)fingerprint;
@property (nonatomic, readonly) NSUInteger cachedBsaCount;
@property (nonatomic, readonly) NSUInteger cachedPexCount;
@end

@interface FNVSaveDiagnosticReport : NSObject
@property (nonatomic, strong) FNVSaveMetadata *metadata;
@property (nonatomic, copy) NSString *profileName;
@property (nonatomic) NSUInteger activePluginCount;
@property (nonatomic) FNVSaveAnalysisStatus overallStatus;
@property (nonatomic) BOOL analysisComplete;
@property (nonatomic) BOOL supportedFormat;
@property (nonatomic, copy) NSString *completenessNote;
@property (nonatomic, copy) NSArray<FNVSaveDiagnosticIssue *> *issues;
@property (nonatomic, copy) NSArray<FNVSavePluginComparison *> *pluginComparisons;
@property (nonatomic, copy) NSArray<FNVSaveScriptComparison *> *scriptComparisons;
@property (nonatomic, copy) NSArray<FNVSaveVariableComparison *> *variableComparisons;
@property (nonatomic, copy) NSArray<FNVSaveStackComparison *> *stackComparisons;
@property (nonatomic, strong) FNVSaveSidecarReport *sidecarReport;
@property (nonatomic, copy) NSArray<FNVSaveLogEntry *> *logEntries;
@property (nonatomic, copy) NSString *primaryLogFilename;
@property (nonatomic, copy) NSString *secondaryLogFilename;
@property (nonatomic, strong) FNVSaveAnalysisMetrics *metrics;

// Summary counts
@property (nonatomic) NSUInteger missingPluginsCount;
@property (nonatomic) NSUInteger reorderedPluginsCount;
@property (nonatomic) NSUInteger addedPluginsCount;
@property (nonatomic) NSUInteger missingScriptTypesCount;
@property (nonatomic) NSUInteger missingScriptOccurrencesCount;
@property (nonatomic) NSUInteger removedVariablesCount;
@property (nonatomic) NSUInteger changedVariableTypesCount;
@property (nonatomic) NSUInteger affectedStackIssuesCount;
@property (nonatomic) NSUInteger affectedStackFramesCount;
@property (nonatomic) NSUInteger uniqueIssuesCount;
@property (nonatomic) NSUInteger totalOccurrencesCount;
@property (nonatomic) NSUInteger logWarningTotal;
@property (nonatomic) NSUInteger logErrorTotal;
@property (nonatomic) NSUInteger logResolvedTotal;
@property (nonatomic) NSUInteger logPersistedTotal;
@end

@interface FNVSaveExportOptions : NSObject
@property (nonatomic) BOOL redactIdentifyingInfo;
@property (nonatomic) BOOL includeTechnicalDetails;
@end

// Helper functions exported for tests and UI formatting.
FOUNDATION_EXPORT NSString *FNVSaveSeverityLabel(FNVSaveDiagnosticSeverity severity);
FOUNDATION_EXPORT NSString *FNVSaveConfidenceLabel(FNVSaveDiagnosticConfidence confidence);
FOUNDATION_EXPORT NSString *FNVSaveCategoryLabel(FNVSaveDiagnosticCategory category);
FOUNDATION_EXPORT NSString *FNVSaveStatusLabel(FNVSaveAnalysisStatus status);
FOUNDATION_EXPORT NSString *FNVSaveCSVField(NSString *value);

@interface FNVSaveDiagnostics : NSObject

+ (NSURL *)savesDirectoryForGameRoot:(NSURL *)gameRoot
                             userDir:(NSURL *)userDir
                     modsStorageRoot:(NSURL *)modsStorageRoot
                         profileName:(NSString *)profileName
                profileSpecificSaves:(BOOL)profileSpecificSaves;

+ (NSArray<FNVSaveMetadata *> *)discoverSavesInDirectory:(NSURL *)savesDir;
+ (FNVSaveMetadata *)readSaveMetadataAtURL:(NSURL *)essURL;

// Lazy screenshot decoding (raw 24-bit RGB -> CGImageRef or nil). Caller releases returned CGImageRef.
+ (NSData *)readScreenshotRGBDataAtURL:(NSURL *)essURL
                              metadata:(FNVSaveMetadata *)metadata;

+ (FNVSaveProfileSnapshot *)buildProfileSnapshotWithGameRoot:(NSURL *)gameRoot
                                                     userDir:(NSURL *)userDir
                                             modsStorageRoot:(NSURL *)modsStorageRoot
                                                 profileName:(NSString *)profileName
                                                 skseEnabled:(BOOL)skseEnabled
                                              skseScriptsDir:(NSString *)skseScriptsDir;

+ (FNVSaveDiagnosticReport *)analyzeSaveAtURL:(NSURL *)essURL
                              profileSnapshot:(FNVSaveProfileSnapshot *)snapshot
                                        cache:(FNVSaveInventoryCache *)cache
                                  isCancelled:(BOOL (^)(void))cancelBlock;

+ (NSArray<FNVSaveLogEntry *> *)parsePapyrusLogAtURL:(NSURL *)logURL
                                               error:(NSError **)outError;

+ (void)correlateReport:(FNVSaveDiagnosticReport *)report
      withPrimaryLogURL:(NSURL *)primaryLogURL
        secondaryLogURL:(NSURL *)secondaryLogURL
                  error:(NSError **)outError;

+ (NSData *)exportJSONReport:(FNVSaveDiagnosticReport *)report
                     options:(FNVSaveExportOptions *)options
                       error:(NSError **)outError;

+ (NSString *)exportCSVReport:(FNVSaveDiagnosticReport *)report
                      options:(FNVSaveExportOptions *)options;

+ (NSString *)formatTextReport:(FNVSaveDiagnosticReport *)report
                       options:(FNVSaveExportOptions *)options;

@end
