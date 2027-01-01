#import "FNVWabbajackWindow.h"
#import "FNVWabbajackInstall.h"
#import "FNVWabbajack.h"
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import "FNVNexusClient.h"
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

static void WJOnMain(dispatch_block_t work) {
    CFRunLoopRef runLoop = CFRunLoopGetMain();
    CFRunLoopPerformBlock(runLoop, (__bridge CFArrayRef)@[NSRunLoopCommonModes, NSModalPanelRunLoopMode], work);
    CFRunLoopWakeUp(runLoop);
}

static void WJAlert(NSString *title, NSString *message) {
    NSAlert *alert = [[NSAlert alloc] init];
    alert.messageText = title;
    alert.informativeText = message ?: @"Unknown error.";
    [alert runModal];
}

static NSString *WJSize(long long bytes) {
    return [NSByteCountFormatter stringFromByteCount:bytes countStyle:NSByteCountFormatterCountStyleFile];
}

static NSArray *WJQueueDedupeKey(NSDictionary *entry) {
    id rawHash = entry[@"hash"];
    NSString *hash = [rawHash isKindOfClass:NSString.class] ? rawHash : @"";
    if (hash.length)
        return @[entry[@"game"] ?: @"", hash, entry[@"file"] ?: @""];
    return @[entry[@"game"] ?: @"", entry[@"verifyMode"] ?: @"", entry[@"sha256"] ?: @"",
             entry[@"mod"] ?: @0, entry[@"nexusFile"] ?: @0, entry[@"file"] ?: @""];
}

static NSURL *WJQueueFolder(void) {
    NSFileManager *fm = NSFileManager.defaultManager;
    NSURL *support = [fm URLsForDirectory:NSApplicationSupportDirectory inDomains:NSUserDomainMask].firstObject;
    NSURL *folder = [support URLByAppendingPathComponent:@"MacBeth" isDirectory:YES];
    [fm createDirectoryAtURL:folder withIntermediateDirectories:YES attributes:nil error:NULL];
    return folder;
}

static NSURL *WJQueueURL(void) {
    return [WJQueueFolder() URLByAppendingPathComponent:@"wabbajack-queue.json"];
}

static NSArray<NSDictionary *> *WJReadQueue(NSError **error) {
    NSURL *url = WJQueueURL();
    if (![NSFileManager.defaultManager fileExistsAtPath:url.path]) return @[];
    NSData *data = [NSData dataWithContentsOfURL:url options:0 error:error];
    id json = data ? [NSJSONSerialization JSONObjectWithData:data options:0 error:error] : nil;
    if ([json isKindOfClass:NSDictionary.class] && [json[@"version"] isEqual:@1] &&
        [json[@"entries"] isKindOfClass:NSArray.class]) {
        BOOL valid = YES;
        for (id row in json[@"entries"]) {
            if (![row isKindOfClass:NSDictionary.class] ||
                ![row[@"id"] isKindOfClass:NSString.class] || ![row[@"file"] isKindOfClass:NSString.class] ||
                ![row[@"game"] isKindOfClass:NSString.class] || ![row[@"status"] isKindOfClass:NSString.class]) {
                valid = NO;
                break;
            }
        }
        if (valid) return json[@"entries"];
    }
    if (error && !*error) *error = [NSError errorWithDomain:@"FNVWabbajackQueue" code:1 userInfo:
        @{NSLocalizedDescriptionKey: @"The saved queue is unreadable or uses an unsupported format."}];
    return nil;
}

static BOOL WJWriteQueue(NSArray<NSDictionary *> *entries, NSError **error) {
    NSData *data = [NSJSONSerialization dataWithJSONObject:@{@"version": @1, @"entries": entries}
                                                   options:0 error:error];
    return [data writeToURL:WJQueueURL() options:NSDataWritingAtomic error:error];
}

@interface FNVWabbajackQueue : NSObject
@property (nonatomic) int lock;
@property (nonatomic, strong) NSMutableArray<NSDictionary *> *entries;
@property (nonatomic, strong) NSProgress *progress;
@property (nonatomic, copy) NSString *message;
@property (nonatomic, copy) NSString *activeID;
@property (nonatomic, copy) NSString *batch;
@property (nonatomic, copy) NSString *targetGame;
@property (nonatomic, strong) FNVNexusUser *account;
@property (nonatomic) BOOL running;
+ (instancetype)shared;
- (BOOL)lockQueue:(BOOL)showError;
- (void)unlockQueue;
- (BOOL)save;
- (void)startGame:(NSString *)game batch:(NSString *)batch;
- (void)next;
- (void)openEntry:(NSDictionary *)entry;
- (void)transferEntry:(NSDictionary *)entry link:(FNVNxmLink *)link local:(NSURL *)file;
@end

@implementation FNVWabbajackQueue

+ (instancetype)shared {
    static FNVWabbajackQueue *queue;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        queue = [[self alloc] init];
        queue.lock = -1;
    });
    return queue;
}

- (BOOL)lockQueue:(BOOL)showError {
    if (self.lock >= 0) {
        if (showError) WJAlert(@"Downloads are running", @"Pause the queue before editing it.");
        return NO;
    }
    NSURL *lockURL = [WJQueueFolder() URLByAppendingPathComponent:@"wabbajack-queue.lock"];
    int fd = open(lockURL.fileSystemRepresentation, O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (fd < 0 || flock(fd, LOCK_EX | LOCK_NB) != 0) {
        if (fd >= 0) close(fd);
        if (showError) WJAlert(@"Queue unavailable", fd >= 0
            ? @"Another MacBeth window or app is using the queue."
            : @"Could not open the queue lock in Application Support.");
        return NO;
    }
    self.lock = fd;
    NSError *error = nil;
    self.entries = [WJReadQueue(&error) mutableCopy];
    if (self.entries) return YES;
    [self unlockQueue];
    if (showError) WJAlert(@"Could not open the queue", error.localizedDescription);
    return NO;
}

- (void)unlockQueue {
    self.activeID = nil;
    self.targetGame = nil;
    self.batch = nil;
    self.progress = nil;
    self.account = nil;
    self.running = NO;
    self.entries = nil;
    if (self.lock >= 0) close(self.lock);
    self.lock = -1;
}

- (BOOL)save {
    NSError *error = nil;
    if (WJWriteQueue(self.entries, &error)) return YES;
    self.message = error.localizedDescription ?: @"Could not write the saved queue.";
    return NO;
}

- (void)updateEntry:(NSDictionary *)entry status:(NSString *)status message:(NSString *)message {
    NSUInteger index = [self.entries indexOfObject:entry];
    if (index == NSNotFound) return;
    NSMutableDictionary *updated = [entry mutableCopy];
    updated[@"status"] = status;
    updated[@"error"] = message;
    if (![status isEqualToString:@"waiting"]) [updated removeObjectForKey:@"advanceAfterNxm"];
    self.entries[index] = updated;
}

- (BOOL)includesEntry:(NSDictionary *)entry {
    return [entry[@"game"] isEqual:self.targetGame] && (!self.batch || [entry[@"batch"] isEqual:self.batch]);
}

- (void)startGame:(NSString *)game batch:(NSString *)batch {
    if (![self lockQueue:YES]) return;
    self.running = YES;
    self.targetGame = game;
    self.batch = batch;
    for (NSDictionary *entry in [self.entries copy]) {
        if ([self includesEntry:entry] && [entry[@"status"] isEqualToString:@"waiting"] && [entry[@"advanceAfterNxm"] boolValue]) {
            [self openEntry:entry];
            return;
        }
    }
    [self next];
}

- (void)next {
    NSDictionary *pending = nil;
    for (NSDictionary *entry in self.entries) {
        if ([self includesEntry:entry] && [entry[@"status"] isEqualToString:@"queued"]) {
            pending = entry;
            break;
        }
    }
    if (!self.running || !pending) {
        self.message = self.running ? @"Finished this batch. Review any missing files before installing." : @"Queue paused.";
        [self unlockQueue];
        return;
    }
    [self transferEntry:pending link:nil local:nil];
}

// Called with the queue lock. Persist the exact file we expect before opening the browser.
- (void)openEntry:(NSDictionary *)entry {
    NSURL *url = [FNVWabbajack pageForEntry:entry];
    if (!url) {
        self.message = @"Choose the matching file from disk.";
        [self unlockQueue];
        return;
    }
    BOOL nexus = [entry[@"source"] isEqualToString:@"nexus"];
    if (nexus) {
        NSMutableDictionary *waiting = [entry mutableCopy];
        waiting[@"status"] = @"waiting";
        waiting[@"advanceAfterNxm"] = @(self.running);
        [waiting removeObjectForKey:@"error"];
        self.entries[[self.entries indexOfObject:entry]] = waiting;
    } else {
        [self updateEntry:entry status:@"manual" message:nil];
    }
    BOOL saved = [self save];
    [self unlockQueue];
    if (!saved) return;
    self.message = nexus
        ? @"Use Mod Manager Download on Nexus. You can also choose the downloaded file from disk."
        : @"Download the file in your browser, then use Choose File.";
    if (![NSWorkspace.sharedWorkspace openURL:url]) self.message = @"Could not open the source page.";
}

- (void)transferEntry:(NSDictionary *)entry link:(FNVNxmLink *)link local:(NSURL *)file {
    long long expected = [entry[@"size"] longLongValue];
    NSProgress *progress = [NSProgress progressWithTotalUnitCount:MAX(expected, 1)];
    self.progress = progress;
    self.activeID = entry[@"id"];
    self.message = [NSString stringWithFormat:@"Checking %@…", entry[@"file"]];
    FNVNexusUser *currentAccount = self.account;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        NSError *error = nil;
        FNVNexusUser *account = currentAccount;
        __block NSURL *savedURL = [FNVWabbajack verifiedArchive:entry progress:progress];
        BOOL ok = savedURL != nil;
        BOOL needsBrowser = NO;
        BOOL needsSettings = NO;
        NSString *source = entry[@"source"];
        if (!ok && !progress.cancelled && !file && !link && [source isEqualToString:@"nexus"]) {
            if (!account) {
                NSString *key = [FNVNexusClient apiKey];
                if (!key.length) needsSettings = YES;
                else if (![FNVNexusClient validateApiKey:key outUser:&account outError:&error])
                    needsSettings = YES;
            }
            needsBrowser = !needsSettings &&
                ((account && !account.isPremium) || [entry[@"nexusFile"] integerValue] <= 0);
        }
        BOOL automatic = [source isEqualToString:@"direct"] || [source isEqualToString:@"nexus"];
        if (!ok && !progress.cancelled && !needsBrowser && !needsSettings && (automatic || file || link)) {
            WJOnMain(^{
                self.message = [NSString stringWithFormat:@"Downloading and verifying %@…", entry[@"file"]];
            });
            ok = [FNVWabbajack cacheEntry:entry nexusLink:link localFile:file progress:progress
                                  outPath:&savedURL error:&error];
        }

        WJOnMain(^{
            if (needsSettings && !progress.cancelled) {
                self.message = error.localizedDescription ?: @"Add your Nexus API key in Nexus Settings to continue.";
                [self unlockQueue];
                return;
            }
            if (needsBrowser && !progress.cancelled) {
                [self openEntry:entry];
                return;
            }
            self.account = account;
            NSString *status = @"manual";
            NSString *failure = nil;
            if (ok) status = @"complete";
            else if (progress.cancelled) status = entry[@"status"];
            else if (file || link || automatic) {
                status = link ? @"waiting" : @"failed";
                failure = error.localizedDescription ?: @"The requested archive could not be verified.";
            }
            else if ([source isEqualToString:@"game"]) status = @"game";
            else if ([source isEqualToString:@"unverified"]) status = @"unverified";
            [self updateEntry:entry status:status message:failure];
            if (ok && savedURL.lastPathComponent.length) {
                NSUInteger index = [self.entries indexOfObjectPassingTest:
                    ^BOOL(NSDictionary *row, NSUInteger idx, BOOL *stop) {
                        (void)idx;
                        (void)stop;
                        return [row[@"id"] isEqual:entry[@"id"]];
                    }];
                if (index != NSNotFound) {
                    NSMutableDictionary *updated = [self.entries[index] mutableCopy];
                    updated[@"savedFile"] = savedURL.lastPathComponent;
                    if ([updated[@"filePlaceholder"] boolValue]) {
                        updated[@"file"] = savedURL.lastPathComponent;
                        updated[@"filePlaceholder"] = @NO;
                    }
                    self.entries[index] = updated;
                }
            }
            BOOL saved = [self save];
            // A missing archive can be reviewed after the rest of the list. Stop asking Nexus
            // for links when it has explicitly rejected the key or rate-limited the client.
            BOOL nexusBlocked = [source isEqualToString:@"nexus"] &&
                ([failure containsString:@"HTTP 401"] || [failure containsString:@"HTTP 429"]);
            if (saved && self.running && !progress.cancelled && !nexusBlocked && (!link || ok)) {
                [self next];
            } else {
                if (saved) self.message = progress.cancelled ? @"Queue paused." : (failure ?: @"Archive verified.");
                [self unlockQueue];
            }
        });
    });
}

@end

static NSButton *WJButton(NSString *title, id target, SEL action) {
    return [NSButton buttonWithTitle:title target:target action:action];
}

static NSScrollView *WJTableScroll(NSTableView *table) {
    NSScrollView *scroll = [[NSScrollView alloc] init];
    scroll.documentView = table;
    scroll.hasVerticalScroller = YES;
    scroll.hasHorizontalScroller = YES;
    scroll.borderType = NSBezelBorder;
    table.usesAlternatingRowBackgroundColors = YES;
    table.columnAutoresizingStyle = NSTableViewLastColumnOnlyAutoresizingStyle;
    return scroll;
}

static void WJColumn(NSTableView *table, NSString *columnID, NSString *title, CGFloat width) {
    NSTableColumn *column = [[NSTableColumn alloc] initWithIdentifier:columnID];
    column.title = title;
    column.width = width;
    [table addTableColumn:column];
}

static NSTextField *WJCell(NSTableView *table, NSTableColumn *column, NSString *value) {
    NSTextField *cell = [table makeViewWithIdentifier:column.identifier owner:nil];
    if (!cell) {
        cell = [NSTextField labelWithString:@""];
        cell.lineBreakMode = NSLineBreakByTruncatingTail;
        cell.identifier = column.identifier;
    }
    cell.stringValue = value ?: @"";
    cell.toolTip = value;
    return cell;
}

static NSStackView *WJRow(NSArray<NSView *> *views) {
    NSStackView *row = [NSStackView stackViewWithViews:views];
    row.orientation = NSUserInterfaceLayoutOrientationHorizontal;
    row.alignment = NSLayoutAttributeCenterY;
    row.distribution = NSStackViewDistributionFill;
    return row;
}

static NSScrollView *WJDetails(NSTextView **output) {
    NSScrollView *scroll = [[NSScrollView alloc] init];
    scroll.borderType = NSBezelBorder;
    scroll.hasVerticalScroller = YES;
    NSTextView *details = [[NSTextView alloc] initWithFrame:NSMakeRect(0, 0, 800, 174)];
    details.editable = NO;
    details.verticallyResizable = YES;
    details.maxSize = NSMakeSize(CGFLOAT_MAX, CGFLOAT_MAX);
    details.autoresizingMask = NSViewWidthSizable;
    details.textContainer.widthTracksTextView = YES;
    details.textContainerInset = NSMakeSize(8, 6);
    scroll.documentView = details;
    *output = details;
    return scroll;
}

@interface FNVWabbajackPanel : NSWindowController <NSWindowDelegate>
- (void)buildPanel:(NSString *)title views:(NSArray<NSView *> *)views;
- (void)run;
@end

@implementation FNVWabbajackPanel

- (void)buildPanel:(NSString *)title views:(NSArray<NSView *> *)views {
    NSWindow *window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 900, 620)
        styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskResizable
        backing:NSBackingStoreBuffered defer:NO];
    window.title = title;
    window.contentMinSize = NSMakeSize(790, 480);
    window.releasedWhenClosed = NO;
    window.delegate = self;
    self.window = window;

    NSStackView *body = [NSStackView stackViewWithViews:views];
    body.orientation = NSUserInterfaceLayoutOrientationVertical;
    body.alignment = NSLayoutAttributeLeading;
    body.spacing = 9;
    body.distribution = NSStackViewDistributionFill;
    body.translatesAutoresizingMaskIntoConstraints = NO;
    NSView *content = window.contentView;
    [content addSubview:body];
    [NSLayoutConstraint activateConstraints:@[
        [body.leadingAnchor constraintEqualToAnchor:content.leadingAnchor constant:14],
        [body.trailingAnchor constraintEqualToAnchor:content.trailingAnchor constant:-14],
        [body.topAnchor constraintEqualToAnchor:content.topAnchor constant:14],
        [body.bottomAnchor constraintEqualToAnchor:content.bottomAnchor constant:-14]
    ]];
    for (NSView *view in views)
        [view.widthAnchor constraintEqualToAnchor:body.widthAnchor].active = YES;
}

- (void)run {
    [self.window.contentView layoutSubtreeIfNeeded];
    [self.window center];
    [self.window makeKeyAndOrderFront:nil];
    [NSApp runModalForWindow:self.window];
    [self.window orderOut:nil];
}

- (void)windowWillClose:(NSNotification *)notification {
    (void)notification;
    [NSApp stopModal];
}

@end

@interface FNVWabbajackQueuePanel : FNVWabbajackPanel <NSTableViewDataSource, NSTableViewDelegate>
@property (nonatomic, strong) NSTableView *table;
@property (nonatomic, strong) NSArray<NSDictionary *> *rows;
@property (nonatomic, strong) NSTextField *summary;
@property (nonatomic, strong) NSTextField *status;
@property (nonatomic, strong) NSProgressIndicator *bar;
@property (nonatomic, strong) NSProgressIndicator *spinner;
@property (nonatomic, copy) NSString *gameDir;
@property (nonatomic, copy) NSString *lastActiveID;
@property (nonatomic, strong) NSArray<NSButton *> *rowActions;
@property (nonatomic, strong) NSButton *startButton;
@property (nonatomic, strong) NSButton *pauseButton;
@property (nonatomic, strong) NSButton *installButton;
@property (nonatomic, copy) NSString *batch;
@property (nonatomic, copy) NSString *windowTitle;
@property (nonatomic, copy) NSString *actionTitle;
@property (nonatomic, copy) NSString *backTitle;
@property (nonatomic) BOOL installRequested;
@end

@implementation FNVWabbajackQueuePanel

- (void)presentForGame:(NSString *)gameDir {
    self.gameDir = gameDir;
    if (!self.windowTitle) self.windowTitle = @"Download Queue";
    if (!self.actionTitle) self.actionTitle = @"Install in New Profile…";
    if (!self.backTitle) self.backTitle = @"Close";
    self.table = [[NSTableView alloc] init];
    self.table.delegate = self;
    self.table.dataSource = self;
    WJColumn(self.table, @"state", @"Status", 124);
    WJColumn(self.table, @"file", @"Archive", 320);
    WJColumn(self.table, @"size", @"Size", 85);
    WJColumn(self.table, @"game", @"Game", 93);
    WJColumn(self.table, @"list", @"Modlist", 185);
    self.summary = [NSTextField labelWithString:@""];
    self.status = [NSTextField wrappingLabelWithString:@""];
    [self.status.heightAnchor constraintEqualToConstant:45].active = YES;
    self.spinner = [[NSProgressIndicator alloc] init];
    self.spinner.style = NSProgressIndicatorStyleSpinning;
    self.spinner.controlSize = NSControlSizeSmall;
    self.spinner.displayedWhenStopped = NO;
    [self.spinner sizeToFit];
    NSStackView *statusRow = WJRow(@[self.spinner, self.status]);
    statusRow.spacing = 6;
    [self.status setContentHuggingPriority:100 forOrientation:NSLayoutConstraintOrientationHorizontal];
    [self.summary.heightAnchor constraintEqualToConstant:20].active = YES;
    self.bar = [[NSProgressIndicator alloc] init];
    self.bar.indeterminate = NO;
    self.bar.maxValue = 1;
    self.startButton = WJButton(@"Start / Continue", self, @selector(start:));
    self.pauseButton = WJButton(@"Pause", self, @selector(pause:));
    self.rowActions = @[WJButton(@"Retry", self, @selector(retry:)),
                        WJButton(@"Open Source", self, @selector(openSource:)),
                        WJButton(@"Choose File…", self, @selector(pickFile:)),
                        WJButton(@"Remove", self, @selector(remove:))];
    NSArray *controls = [@[self.startButton, self.pauseButton] arrayByAddingObjectsFromArray:self.rowActions];
    NSStackView *buttons = WJRow([controls arrayByAddingObjectsFromArray:@[
        WJButton(@"Downloads Folder", self, @selector(reveal:)),
        WJButton(@"Nexus Settings…", self, @selector(settings:))]]);
    NSButton *back = WJButton(self.backTitle, self, @selector(back:));
    self.installButton = WJButton(self.actionTitle, self, @selector(install:));
    self.installButton.bezelColor = NSColor.controlAccentColor;
    self.installButton.hidden = !self.batch;
    NSStackView *heading = WJRow(@[back,self.summary,self.installButton]);
    [self.summary setContentHuggingPriority:100 forOrientation:NSLayoutConstraintOrientationHorizontal];
    [self buildPanel:self.windowTitle views:@[heading, WJTableScroll(self.table),
                                              statusRow, self.bar, buttons]];
    self.window.contentMinSize = NSMakeSize(920, 480);
    [self.window setContentSize:NSMakeSize(980, 620)];
    NSTimer *timer = [NSTimer timerWithTimeInterval:0.6 target:self selector:@selector(refresh:)
                                         userInfo:nil repeats:YES];
    [NSRunLoop.mainRunLoop addTimer:timer forMode:NSModalPanelRunLoopMode];
    [self refresh:nil];
    [self run];
    [timer invalidate];
}

- (void)back:(id)sender { [self.window close]; }

- (void)install:(id)sender {
    self.installRequested = YES;
    [self.window close];
}

- (NSDictionary *)selectedEntry {
    NSInteger index = self.table.selectedRow;
    return index >= 0 && index < (NSInteger)self.rows.count ? self.rows[index] : nil;
}

- (void)refresh:(NSTimer *)timer {
    (void)timer;
    FNVWabbajackQueue *queue = FNVWabbajackQueue.shared;
    NSError *error = nil;
    NSArray *rows = [(WJReadQueue(&error) ?: @[]) filteredArrayUsingPredicate:
                     [NSPredicate predicateWithFormat:@"game == %@", self.gameDir]];
    if (![rows isEqualToArray:self.rows ?: @[]] || ![(queue.activeID ?: @"") isEqual:self.lastActiveID]) {
        NSString *selection = self.selectedEntry[@"id"];
        self.rows = rows;
        self.lastActiveID = queue.activeID ?: @"";
        [self.table reloadData];
        NSUInteger row = [rows indexOfObjectPassingTest:^BOOL(NSDictionary *entry, NSUInteger index, BOOL *stop) {
            return [entry[@"id"] isEqual:selection];
        }];
        if (row != NSNotFound) [self.table selectRowIndexes:[NSIndexSet indexSetWithIndex:row]
                                      byExtendingSelection:NO];
    }
    NSUInteger complete = 0;
    NSUInteger queued = 0;
    NSUInteger waiting = 0;
    NSUInteger review = 0;
    BOOL browserPending = NO;
    BOOL batchReady = NO;
    BOOL batchPending = NO;
    for (NSDictionary *entry in rows) {
        NSString *status = entry[@"status"];
        if ([status isEqualToString:@"complete"]) complete++;
        else if ([status isEqualToString:@"queued"]) queued++;
        else if ([status isEqualToString:@"waiting"]) waiting++;
        else review++;
        browserPending |= [entry[@"advanceAfterNxm"] boolValue];
        if (self.batch && [entry[@"batch"] isEqual:self.batch]) {
            batchReady |= [status isEqual:@"complete"];
            batchPending |= [status isEqual:@"queued"] || [status isEqual:@"waiting"];
        }
    }
    self.summary.stringValue = [NSString stringWithFormat:
        @"%lu verified    •    %lu queued    •    %lu waiting for Nexus    •    %lu need attention",
        (unsigned long)complete, (unsigned long)queued, (unsigned long)waiting, (unsigned long)review];
    NSDictionary *entry = self.selectedEntry;
    self.status.stringValue = error.localizedDescription ?: (queue.activeID ? queue.message :
        (entry[@"error"] ?: entry[@"reason"] ?: queue.message)) ?: @"Choose Start / Continue to process queued archives.";
    if (queue.activeID != nil || queue.progress != nil) [self.spinner startAnimation:nil];
    else [self.spinner stopAnimation:nil];
    if (queue.activeID != nil && queue.progress.totalUnitCount <= 1) {
        self.bar.indeterminate = YES;
        [self.bar startAnimation:nil];
    } else {
        [self.bar stopAnimation:nil];
        self.bar.indeterminate = NO;
        self.bar.doubleValue = queue.progress.fractionCompleted;
    }
    self.installButton.enabled = batchReady && !batchPending && queue.lock < 0;
    self.pauseButton.enabled = queue.progress != nil || browserPending;
    self.startButton.enabled = queue.lock < 0 && (queued > 0 || browserPending);
    for (NSButton *button in self.rowActions) button.enabled = entry != nil && queue.lock < 0;
    self.rowActions[1].enabled &= [FNVWabbajack pageForEntry:entry] != nil &&
                                  ![entry[@"status"] isEqualToString:@"complete"];
    self.rowActions[2].enabled &= ![entry[@"source"] isEqualToString:@"unverified"];
}

- (NSInteger)numberOfRowsInTableView:(NSTableView *)tableView {
    return (NSInteger)self.rows.count;
}

- (NSView *)tableView:(NSTableView *)table viewForTableColumn:(NSTableColumn *)column row:(NSInteger)row {
    NSDictionary *entry = self.rows[row];
    NSString *key = column.identifier;
    NSString *value = entry[key];
    if ([key isEqualToString:@"size"])
        value = [entry[key] longLongValue] < 0 ? @"—" : WJSize([entry[key] longLongValue]);
    if ([key isEqualToString:@"state"]) {
        NSDictionary *labels = @{@"queued": @"Queued", @"waiting": @"Confirm on Nexus",
            @"manual": @"Manual download", @"game": @"Original game file", @"complete": @"Verified",
            @"unverified": @"No verifiable file", @"failed": @"Failed"};
        value = [entry[@"id"] isEqual:FNVWabbajackQueue.shared.activeID]
            ? @"In progress" : labels[entry[@"status"]];
    }
    return WJCell(table, column, value);
}

- (void)tableViewSelectionDidChange:(NSNotification *)notification {
    [self refresh:nil];
}

- (void)start:(id)sender {
    [FNVWabbajackQueue.shared startGame:self.gameDir batch:nil];
    [self refresh:nil];
}

- (void)pause:(id)sender {
    FNVWabbajackQueue *queue = FNVWabbajackQueue.shared;
    if (queue.progress) {
        [queue.progress cancel];
        return;
    }
    if (![queue lockQueue:YES]) return;
    for (NSUInteger i = 0; i < queue.entries.count; i++) {
        if (![queue.entries[i][@"game"] isEqual:self.gameDir] ||
            ![queue.entries[i][@"advanceAfterNxm"] boolValue]) continue;
        NSMutableDictionary *entry = [queue.entries[i] mutableCopy];
        [entry removeObjectForKey:@"advanceAfterNxm"];
        queue.entries[i] = entry;
    }
    if ([queue save]) queue.message = @"Queue paused.";
    [queue unlockQueue];
    [self refresh:nil];
}

- (void)mutateSelected:(BOOL)remove {
    NSString *identifier = self.selectedEntry[@"id"];
    FNVWabbajackQueue *queue = FNVWabbajackQueue.shared;
    if (!identifier || ![queue lockQueue:YES]) return;
    for (NSDictionary *entry in [queue.entries copy]) {
        if (![entry[@"id"] isEqual:identifier]) continue;
        if (remove) [queue.entries removeObject:entry];
        else [queue updateEntry:entry status:@"queued" message:nil];
        break;
    }
    if ([queue save]) queue.message = nil;
    [queue unlockQueue];
    [self refresh:nil];
}

- (void)retry:(id)sender { [self mutateSelected:NO]; }
- (void)remove:(id)sender { [self mutateSelected:YES]; }

- (NSDictionary *)lockSelectedEntry {
    NSString *identifier = self.selectedEntry[@"id"];
    FNVWabbajackQueue *queue = FNVWabbajackQueue.shared;
    if (!identifier || ![queue lockQueue:YES]) return nil;
    for (NSDictionary *entry in queue.entries)
        if ([entry[@"id"] isEqual:identifier]) return entry;
    [queue unlockQueue];
    return nil;
}

- (void)openSource:(id)sender {
    NSDictionary *entry = [self lockSelectedEntry];
    if (entry) [FNVWabbajackQueue.shared openEntry:entry];
    [self refresh:nil];
}

- (void)pickFile:(id)sender {
    NSOpenPanel *panel = [NSOpenPanel openPanel];
    panel.title = @"Choose the matching archive";
    panel.message = self.selectedEntry[@"file"];
    panel.canChooseDirectories = NO;
    if ([panel runModal] != NSModalResponseOK) return;
    NSDictionary *entry = [self lockSelectedEntry];
    if (entry) [FNVWabbajackQueue.shared transferEntry:entry link:nil local:panel.URL];
    [self refresh:nil];
}

- (void)reveal:(id)sender {
    NSString *game = self.selectedEntry[@"game"] ?: self.gameDir;
    [NSWorkspace.sharedWorkspace openURL:[FNVNexusClient downloadsDirectoryForGameDir:game]];
}

- (void)settings:(id)sender {
    [FNVNexusClient presentSettingsFromWindow:self.window];
}

@end

@interface WJCoverItem : NSCollectionViewItem
@property (nonatomic, strong) NSTextField *subtitle;
@end

@implementation WJCoverItem
- (void)loadView {
    NSView *view = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 300, 220)];
    view.wantsLayer = YES;
    view.layer.cornerRadius = 9;
    view.layer.masksToBounds = YES;
    self.view = view;
    NSImageView *cover = [[NSImageView alloc] initWithFrame:NSMakeRect(0, 52, 300, 168)];
    cover.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    cover.imageScaling = NSImageScaleProportionallyUpOrDown;
    [view addSubview:cover];
    self.imageView = cover;
    NSTextField *title = [NSTextField labelWithString:@""];
    title.frame = NSMakeRect(10, 26, 280, 19);
    title.font = [NSFont systemFontOfSize:14 weight:NSFontWeightSemibold];
    self.subtitle = [NSTextField labelWithString:@""];
    self.subtitle.frame = NSMakeRect(10, 6, 280, 17);
    self.subtitle.font = [NSFont systemFontOfSize:12];
    for (NSTextField *label in @[title, self.subtitle]) {
        label.autoresizingMask = NSViewWidthSizable | NSViewMaxYMargin;
        label.lineBreakMode = NSLineBreakByTruncatingTail;
        [view addSubview:label];
    }
    self.textField = title;
    self.selected = NO;
}
- (void)setSelected:(BOOL)selected {
    [super setSelected:selected];
    if (!self.isViewLoaded) return;
    self.view.layer.backgroundColor = (selected ? NSColor.controlAccentColor : NSColor.controlBackgroundColor).CGColor;
    self.textField.textColor = selected ? NSColor.whiteColor : NSColor.labelColor;
    self.subtitle.textColor = selected ? NSColor.whiteColor : NSColor.secondaryLabelColor;
}
@end

@interface FNVWabbajackGallery : FNVWabbajackPanel <NSTableViewDelegate, NSTableViewDataSource,
    NSCollectionViewDataSource, NSCollectionViewDelegateFlowLayout, NSSearchFieldDelegate>
@property (nonatomic, strong) NSURL *gameData;
@property (nonatomic, copy) NSString *gameDir;
@property (nonatomic, copy) FNVWabbajackCommit commit;
@property (nonatomic, strong) NSArray<FNVWabbajackList *> *catalog, *visible;
@property (nonatomic, strong) FNVWabbajackList *selected;
@property (nonatomic, strong) NSMutableDictionary<NSString *, NSArray *> *entries;
@property (nonatomic, strong) NSMutableDictionary<NSString *, NSString *> *failures;
@property (nonatomic, strong) NSMutableDictionary<NSString *, NSImage *> *covers;
@property (nonatomic, strong) NSMutableSet *requested;
@property (nonatomic, strong) NSOperationQueue *workers;
@property (nonatomic, strong) NSArray<NSDictionary *> *archives;
@property (nonatomic, strong) NSCollectionView *grid;
@property (nonatomic, strong) NSTableView *table, *files;
@property (nonatomic, strong) NSScrollView *gridScroll, *tableScroll;
@property (nonatomic, strong) NSSearchField *search, *modSearch, *fileSearch;
@property (nonatomic, strong) NSSegmentedControl *mode;
@property (nonatomic, strong) NSPopUpButton *tag, *size, *scope;
@property (nonatomic, strong) NSButton *exclude, *featured, *adult, *download, *install, *readme, *refresh;
@property (nonatomic, strong) NSTextField *titleField, *info, *status, *support, *reason;
@property (nonatomic, strong) NSProgressIndicator *spinner;
@property (nonatomic, copy) NSString *progressPrefix;
@property (nonatomic, strong) NSTextView *details;
@property (nonatomic, strong) NSProgress *progress;
@property (nonatomic) NSInteger missed;
@property (nonatomic) BOOL loading, closed;
@end

@implementation FNVWabbajackGallery

- (NSSearchField *)searchField:(NSString *)placeholder {
    NSSearchField *field = [[NSSearchField alloc] init];
    field.placeholderString = placeholder;
    field.delegate = self;
    [field setContentHuggingPriority:100 forOrientation:NSLayoutConstraintOrientationHorizontal];
    [field.widthAnchor constraintGreaterThanOrEqualToConstant:130].active = YES;
    return field;
}

- (NSPopUpButton *)popup:(NSArray *)titles {
    NSPopUpButton *popup = [[NSPopUpButton alloc] init];
    [popup addItemsWithTitles:titles];
    popup.target = self;
    popup.action = @selector(filter:);
    return popup;
}

- (NSButton *)check:(NSString *)title {
    return [NSButton checkboxWithTitle:title target:self action:@selector(filter:)];
}

- (NSView *)browser {
    self.table = [NSTableView new];
    self.table.dataSource = self;
    self.table.delegate = self;
    WJColumn(self.table, @"title", @"List", 185);
    WJColumn(self.table, @"author", @"Author", 105);
    WJColumn(self.table, @"bytes", @"Download", 82);
    WJColumn(self.table, @"estimate", @"Compatible", 92);
    self.tableScroll = WJTableScroll(self.table);
    self.grid = [NSCollectionView new];
    self.grid.selectable = YES;
    self.grid.allowsMultipleSelection = NO;
    self.grid.dataSource = self;
    self.grid.delegate = self;
    self.grid.backgroundColors = @[NSColor.windowBackgroundColor];
    NSCollectionViewFlowLayout *layout = [NSCollectionViewFlowLayout new];
    layout.minimumInteritemSpacing = 12;
    layout.minimumLineSpacing = 14;
    layout.sectionInset = NSEdgeInsetsMake(1, 2, 8, 2);
    self.grid.collectionViewLayout = layout;
    [self.grid registerClass:WJCoverItem.class forItemWithIdentifier:@"cover"];
    self.gridScroll = [NSScrollView new];
    self.gridScroll.hasVerticalScroller = YES;
    self.gridScroll.documentView = self.grid;
    self.gridScroll.drawsBackground = NO;
    NSView *container = [NSView new];
    for (NSView *view in @[self.gridScroll, self.tableScroll]) {
        view.translatesAutoresizingMaskIntoConstraints = NO;
        [container addSubview:view];
        [NSLayoutConstraint activateConstraints:@[
            [view.leadingAnchor constraintEqualToAnchor:container.leadingAnchor],
            [view.trailingAnchor constraintEqualToAnchor:container.trailingAnchor],
            [view.topAnchor constraintEqualToAnchor:container.topAnchor],
            [view.bottomAnchor constraintEqualToAnchor:container.bottomAnchor]]];
    }
    [self changeMode:nil];
    return container;
}

- (NSView *)inspector {
    self.titleField = [NSTextField labelWithString:@"Select a list"];
    self.titleField.font = [NSFont systemFontOfSize:20 weight:NSFontWeightBold];
    self.info = [NSTextField labelWithString:@""];
    self.info.textColor = NSColor.secondaryLabelColor;
    self.readme = WJButton(@"Readme", self, @selector(readme:));
    NSTextView *text;
    NSScrollView *description = WJDetails(&text);
    self.details = text;
    text.font = [NSFont systemFontOfSize:13];
    text.drawsBackground = NO;
    text.textContainerInset = NSMakeSize(0, 2);
    description.drawsBackground = NO;
    description.borderType = NSNoBorder;
    [description.heightAnchor constraintEqualToConstant:82].active = YES;
    self.support = [NSTextField wrappingLabelWithString:@""];
    self.support.font = [NSFont systemFontOfSize:12 weight:NSFontWeightMedium];
    self.fileSearch = [self searchField:@"Search archives or compatibility"];
    self.files = [NSTableView new];
    self.files.delegate = self;
    self.files.dataSource = self;
    WJColumn(self.files, @"name", @"Mod", 167);
    WJColumn(self.files, @"support", @"MacBeth", 126);
    WJColumn(self.files, @"size", @"Size", 72);
    WJColumn(self.files, @"file", @"Archive", 260);
    NSScrollView *files = WJTableScroll(self.files);
    [files setContentHuggingPriority:1 forOrientation:NSLayoutConstraintOrientationVertical];
    [files.heightAnchor constraintGreaterThanOrEqualToConstant:120].active = YES;
    self.reason = [NSTextField wrappingLabelWithString:@""];
    self.reason.font = [NSFont systemFontOfSize:12];
    self.reason.textColor = NSColor.secondaryLabelColor;
    self.reason.maximumNumberOfLines = 3;
    [self.reason.heightAnchor constraintEqualToConstant:46].active = YES;
    self.scope = [self popup:@[@"Compatible only", @"All archives"]];
    self.scope.action = @selector(scopeChanged:);
    [self.scope.widthAnchor constraintEqualToConstant:165].active = YES;
    self.download = WJButton(@"Download", self, @selector(downloadList:));
    self.download.bezelColor = NSColor.controlAccentColor;
    [self.download setContentHuggingPriority:100 forOrientation:NSLayoutConstraintOrientationHorizontal];
    self.download.controlSize = NSControlSizeLarge;
    self.install = WJButton(@"Install in New Profile…", self, @selector(installList:));
    self.install.controlSize = NSControlSizeLarge;
    self.install.toolTip = @"Review compatible mods and selected data files from verified downloads.";
    for (NSTextField *field in @[self.titleField,self.info]) {
        field.lineBreakMode = NSLineBreakByTruncatingTail;
        [field setContentCompressionResistancePriority:200 forOrientation:NSLayoutConstraintOrientationHorizontal];
    }
    NSArray *views = @[self.titleField, WJRow(@[self.info,self.readme]), description, self.support,
                       self.fileSearch, files, self.reason, WJRow(@[self.scope,self.download]), self.install];
    NSStackView *stack = [NSStackView stackViewWithViews:views];
    stack.orientation = NSUserInterfaceLayoutOrientationVertical;
    stack.alignment = NSLayoutAttributeLeading;
    stack.distribution = NSStackViewDistributionFill;
    [stack.widthAnchor constraintEqualToConstant:404].active = YES;
    for (NSView *view in views) [view.widthAnchor constraintEqualToAnchor:stack.widthAnchor].active = YES;
    return stack;
}

- (void)presentForGame:(NSString *)gameDir {
    self.gameDir = gameDir;
    self.entries = [NSMutableDictionary dictionary];
    self.failures = [NSMutableDictionary dictionary];
    self.covers = [NSMutableDictionary dictionary];
    self.requested = [NSMutableSet set];
    self.workers = [NSOperationQueue new];
    self.workers.maxConcurrentOperationCount = 4;
    self.mode = [NSSegmentedControl segmentedControlWithLabels:@[@"Gallery", @"List"]
        trackingMode:NSSegmentSwitchTrackingSelectOne target:self action:@selector(changeMode:)];
    self.mode.selectedSegment = [NSUserDefaults.standardUserDefaults boolForKey:@"WabbajackListMode"] ? 1 : 0;
    self.search = [self searchField:@"Search lists or authors"];
    self.modSearch = [self searchField:@"Contains mod"];
    self.exclude = [self check:@"Exclude"];
    self.adult = [self check:@"Show adult lists"];
    self.featured = [self check:@"Featured only"];
    self.tag = [self popup:@[@"All tags"]];
    [self.tag.widthAnchor constraintEqualToConstant:145].active = YES;
    self.size = [self popup:@[@"Any size", @"Up to 5 GB", @"Up to 20 GB", @"Up to 50 GB", @"Up to 100 GB"]];
    self.size.toolTip = @"Maximum archive download size";
    self.refresh = WJButton(@"Refresh", self, @selector(refreshCatalog:));
    NSStackView *top = WJRow(@[self.mode,self.search,self.refresh,
        WJButton(@"Open .wabbajack…", self, @selector(openLocal:)),
        WJButton(@"Downloads…", self, @selector(showQueue:))]);
    NSStackView *filters = WJRow(@[self.tag,self.size,self.featured,self.adult,self.modSearch,self.exclude,
                                  WJButton(@"Reset", self, @selector(reset:))]);
    NSView *browser = [self browser];
    NSView *inspector = [self inspector];
    NSView *divider = [NSView new];
    divider.wantsLayer = YES;
    divider.layer.backgroundColor = NSColor.separatorColor.CGColor;
    NSStackView *body = WJRow(@[browser,divider,inspector]);
    body.spacing = 16;
    [divider.widthAnchor constraintEqualToConstant:1].active = YES;
    for (NSView *view in body.arrangedSubviews) [view.heightAnchor constraintEqualToAnchor:body.heightAnchor].active = YES;
    self.status = [NSTextField labelWithString:@""];
    self.status.textColor = NSColor.secondaryLabelColor;
    self.status.lineBreakMode = NSLineBreakByTruncatingTail;
    [self.status.heightAnchor constraintEqualToConstant:18].active = YES;
    self.spinner = [[NSProgressIndicator alloc] init];
    self.spinner.style = NSProgressIndicatorStyleSpinning;
    self.spinner.controlSize = NSControlSizeSmall;
    self.spinner.displayedWhenStopped = NO;
    [self.spinner sizeToFit];
    NSStackView *statusRow = WJRow(@[self.spinner, self.status]);
    statusRow.spacing = 6;
    [self.status setContentHuggingPriority:100 forOrientation:NSLayoutConstraintOrientationHorizontal];
    [body setContentHuggingPriority:1 forOrientation:NSLayoutConstraintOrientationVertical];
    NSString *game = [gameDir isEqual:@"FalloutNV"] ? @"Fallout: New Vegas" : gameDir;
    [self buildPanel:[@"Wabbajack Lists — " stringByAppendingString:game] views:@[top, filters, body, statusRow]];
    [self.window.contentView layoutSubtreeIfNeeded];
    self.window.contentMinSize = NSMakeSize(960, 610);
    NSSize screen = NSScreen.mainScreen.visibleFrame.size;
    [self.window setContentSize:NSMakeSize(MIN(1190,screen.width-50), MIN(760,screen.height-66))];
    [self showSelection];
    [self refreshCatalog:nil];
    NSTimer *timer = [NSTimer timerWithTimeInterval:0.5 target:self selector:@selector(updateProgress:)
                                          userInfo:nil repeats:YES];
    [NSRunLoop.mainRunLoop addTimer:timer forMode:NSModalPanelRunLoopMode];
    [self run];
    [timer invalidate];
}

- (void)syncActivityIndicator {
    if (self.loading || self.progress != nil) [self.spinner startAnimation:nil];
    else [self.spinner stopAnimation:nil];
}

- (void)updateProgress:(NSTimer *)timer {
    (void)timer;
    [self syncActivityIndicator];
    if (self.progress && self.progress.totalUnitCount > 0 && self.progress.completedUnitCount > 0) {
        double pct = MIN(100.0, MAX(0.0, self.progress.fractionCompleted * 100.0));
        NSString *prefix = self.progressPrefix.length ? self.progressPrefix : @"Preparing installation files…";
        self.status.stringValue = [NSString stringWithFormat:@"%@ %.0f%%", prefix, pct];
    }
}

- (void)changeMode:(id)sender {
    self.gridScroll.hidden = self.mode.selectedSegment == 1;
    self.tableScroll.hidden = !self.gridScroll.hidden;
    if (sender) {
        [NSUserDefaults.standardUserDefaults setBool:self.gridScroll.hidden forKey:@"WabbajackListMode"];
        [self syncSelection];
    }
}

- (void)windowDidResize:(NSNotification *)notification {
    [self.grid.collectionViewLayout invalidateLayout];
}

- (void)refreshCatalog:(id)sender {
    if (self.loading || self.progress) return;
    self.loading = YES;
    self.refresh.enabled = NO;
    self.status.stringValue = @"Loading Wabbajack lists…";
    [self syncActivityIndicator];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        NSInteger missed = 0;
        NSError *error = nil;
        NSArray *catalog = [FNVWabbajack loadCatalogWithFailures:&missed error:&error];
        WJOnMain(^{
            if (self.closed) return;
            self.loading = NO;
            self.refresh.enabled = YES;
            [self syncActivityIndicator];
            if (!catalog) {
                self.status.stringValue = error.localizedDescription ?: @"Could not load the catalog.";
                return;
            }
            NSMutableArray *lists = [NSMutableArray array];
            NSMutableSet *tags = [NSMutableSet set];
            for (FNVWabbajackList *list in self.catalog)
                if ([list.identifier hasPrefix:@"local:"]) [lists addObject:list];
            for (FNVWabbajackList *list in catalog) {
                if (![list.gameDir isEqual:self.gameDir]) continue;
                [lists addObject:list];
                [tags addObjectsFromArray:list.tags];
            }
            self.catalog = lists;
            self.missed = missed;
            NSString *previous = self.tag.titleOfSelectedItem;
            [self.tag removeAllItems];
            [self.tag addItemWithTitle:@"All tags"];
            [self.tag addItemsWithTitles:[tags.allObjects sortedArrayUsingSelector:@selector(localizedStandardCompare:)]];
            [self.tag selectItemWithTitle:previous];
            for (FNVWabbajackList *list in lists)
                if (!list.localPackage) [self.entries removeObjectForKey:list.identifier];
            [self.failures removeAllObjects];
            [self.requested removeAllObjects];
            [self filter:nil];
        });
    });
}

- (void)loadPreview:(FNVWabbajackList *)list {
    if ([list.identifier hasPrefix:@"local:"] || [self.requested containsObject:list.identifier]) return;
    [self.requested addObject:list.identifier];
    [self.workers addOperationWithBlock:^{
        NSImage *image = [FNVWabbajack coverForList:list];
        WJOnMain(^{
            if (self.closed || ![self.catalog containsObject:list] || !image) return;
            self.covers[list.identifier] = image;
            NSUInteger i = [self.visible indexOfObject:list];
            if (i == NSNotFound) return;
            WJCoverItem *item = (id)[self.grid itemAtIndexPath:[NSIndexPath indexPathForItem:i inSection:0]];
            item.imageView.image = image;
        });
    }];
    [self.workers addOperationWithBlock:^{
        NSError *error = nil;
        FNVExternalModlistReport *report = [FNVWabbajack inspectCatalogList:list error:&error];
        NSArray *entries = report ? [FNVWabbajack queueEntriesForReport:report gameDir:list.gameDir compatibleOnly:NO] : nil;
        WJOnMain(^{
            if (self.closed || ![self.catalog containsObject:list] || list.localPackage) return;
            if (entries) self.entries[list.identifier] = entries;
            else self.failures[list.identifier] = error.localizedDescription ?: @"No matching report.";
            if (self.modSearch.stringValue.length) [self filter:nil];
            else {
                NSUInteger i = [self.visible indexOfObject:list];
                if (i != NSNotFound) {
                    [self.table reloadDataForRowIndexes:[NSIndexSet indexSetWithIndex:i]
                                         columnIndexes:[NSIndexSet indexSetWithIndex:3]];
                    WJCoverItem *item = (id)[self.grid itemAtIndexPath:[NSIndexPath indexPathForItem:i inSection:0]];
                    item.subtitle.stringValue = [self subtitle:list];
                }
                if (list == self.selected) [self showSelection];
            }
        });
    }];
}

- (void)reset:(id)sender {
    self.search.stringValue = self.modSearch.stringValue = @"";
    self.exclude.state = self.adult.state = self.featured.state = NSControlStateValueOff;
    [self.size selectItemAtIndex:0];
    [self.tag selectItemAtIndex:0];
    [self filter:nil];
}

- (void)filter:(id)sender {
    NSString *search = self.search.stringValue;
    NSString *mod = self.modSearch.stringValue;
    long long limit = [@[@0,@5,@20,@50,@100][self.size.indexOfSelectedItem] longLongValue] * 1000000000LL;
    NSMutableArray *visible = [NSMutableArray array];
    NSUInteger pending = 0;
    for (FNVWabbajackList *list in self.catalog) {
        if ((list.nsfw && !self.adult.state) || (self.featured.state && !list.featured)) continue;
        if (self.tag.indexOfSelectedItem > 0 && ![list.tags containsObject:self.tag.titleOfSelectedItem]) continue;
        if (limit && list.archivesSize > limit) continue;
        if (search.length && ![list.title localizedCaseInsensitiveContainsString:search] &&
            ![list.author localizedCaseInsensitiveContainsString:search]) continue;
        [self loadPreview:list];
        if (mod.length) {
            NSArray *entries = self.entries[list.identifier];
            if (!entries) { pending++; continue; }
            BOOL matches = NO;
            for (NSDictionary *entry in entries) {
                if ([entry[@"name"] localizedCaseInsensitiveContainsString:mod] ||
                    [entry[@"file"] localizedCaseInsensitiveContainsString:mod]) { matches = YES; break; }
            }
            if (matches == (BOOL)self.exclude.state) continue;
        }
        [visible addObject:list];
    }
    self.visible = visible;
    if (![visible containsObject:self.selected]) self.selected = visible.firstObject;
    [self.grid reloadData];
    [self.table reloadData];
    [self syncSelection];
    [self showSelection];
    if (!self.progress && !self.loading) {
        NSMutableString *status = [NSMutableString stringWithFormat:@"%lu lists", (unsigned long)visible.count];
        if (pending) [status appendFormat:@"   ·   %lu manifests pending or unavailable", (unsigned long)pending];
        if (self.missed) [status appendFormat:@"   ·   %ld feeds unavailable", (long)self.missed];
        self.status.stringValue = status;
    }
}

- (void)syncSelection {
    NSUInteger i = [self.visible indexOfObject:self.selected];
    if (i == NSNotFound || !self.selected) return;
    NSIndexSet *indices = [NSIndexSet indexSetWithIndex:i];
    if (self.table.selectedRow != (NSInteger)i) [self.table selectRowIndexes:indices byExtendingSelection:NO];
    self.grid.selectionIndexes = indices;
}

- (void)controlTextDidChange:(NSNotification *)notification {
    if (notification.object == self.fileSearch) [self filterArchives];
    else [self filter:nil];
}

- (NSString *)estimate:(FNVWabbajackList *)list {
    if (list.unavailable) return @"Unavailable";
    NSArray *entries = self.entries[list.identifier];
    if (!entries.count) return self.failures[list.identifier] ? @"Check package" : @"Checking…";
    NSInteger count = 0;
    for (NSDictionary *entry in entries) count += [entry[@"compatible"] boolValue];
    return [NSString stringWithFormat:@"%.0f%% likely compatible", 100.0 * count / entries.count];
}

- (NSString *)subtitle:(FNVWabbajackList *)list {
    return [NSString stringWithFormat:@"%@   ·   %@", WJSize(list.archivesSize), [self estimate:list]];
}

- (NSInteger)collectionView:(NSCollectionView *)view numberOfItemsInSection:(NSInteger)section {
    return self.visible.count;
}

- (NSSize)collectionView:(NSCollectionView *)view layout:(NSCollectionViewLayout *)layout
  sizeForItemAtIndexPath:(NSIndexPath *)indexPath {
    CGFloat width = MAX(230, self.gridScroll.contentSize.width - 6);
    NSInteger columns = MAX(1, floor((width + 12) / 252));
    CGFloat tile = floor((width - 12 * (columns - 1)) / columns);
    return NSMakeSize(tile, round(tile * 9 / 16) + 52);
}

- (NSCollectionViewItem *)collectionView:(NSCollectionView *)view itemForRepresentedObjectAtIndexPath:(NSIndexPath *)path {
    WJCoverItem *item = (id)[view makeItemWithIdentifier:@"cover" forIndexPath:path];
    FNVWabbajackList *list = self.visible[path.item];
    item.imageView.image = self.covers[list.identifier] ?: [NSImage imageWithSystemSymbolName:@"photo" accessibilityDescription:nil];
    item.textField.stringValue = list.title;
    item.subtitle.stringValue = [self subtitle:list];
    item.view.toolTip = [NSString stringWithFormat:@"%@ · %@\n%@",list.title,list.author,list.summary];
    return item;
}

- (void)collectionView:(NSCollectionView *)view didSelectItemsAtIndexPaths:(NSSet<NSIndexPath *> *)paths {
    NSUInteger index = paths.anyObject.item;
    if (index < self.visible.count) {
        self.selected = self.visible[index];
        [self showSelection];
    }
}

- (NSInteger)numberOfRowsInTableView:(NSTableView *)table {
    return table == self.files ? self.archives.count : self.visible.count;
}

- (NSView *)tableView:(NSTableView *)table viewForTableColumn:(NSTableColumn *)column row:(NSInteger)row {
    NSString *key = column.identifier;
    if (table == self.files) {
        NSDictionary *entry = self.archives[row];
        NSString *value = [key isEqual:@"size"] ? WJSize([entry[key] longLongValue]) : entry[key];
        NSTextField *cell = WJCell(table, column, value);
        cell.toolTip = [NSString stringWithFormat:@"%@\n%@", entry[@"file"],entry[@"reason"]];
        cell.textColor = [key isEqual:@"support"] && ![entry[@"compatible"] boolValue]
            ? NSColor.systemOrangeColor : NSColor.labelColor;
        return cell;
    }
    FNVWabbajackList *list = self.visible[row];
    NSDictionary *values = @{@"title":list.title, @"author":list.author, @"bytes":WJSize(list.archivesSize),
                             @"estimate":[self estimate:list]};
    return WJCell(table, column, values[key]);
}

- (void)tableViewSelectionDidChange:(NSNotification *)notification {
    if (notification.object == self.files) {
        NSInteger row = self.files.selectedRow;
        if (row >= 0 && row < (NSInteger)self.archives.count) {
            self.reason.stringValue = self.archives[row][@"reason"];
            self.reason.toolTip = self.reason.stringValue;
        }
    } else if (self.table.selectedRow >= 0 && self.table.selectedRow < (NSInteger)self.visible.count &&
               !self.tableScroll.hidden) {
        self.selected = self.visible[self.table.selectedRow];
        [self showSelection];
    }
}

- (void)filterArchives {
    NSString *query = self.fileSearch.stringValue;
    NSMutableArray *rows = [NSMutableArray array];
    for (NSDictionary *entry in self.entries[self.selected.identifier ?: @""]) {
        if (!query.length || [entry[@"name"] localizedCaseInsensitiveContainsString:query] ||
            [entry[@"file"] localizedCaseInsensitiveContainsString:query] ||
            [entry[@"support"] localizedCaseInsensitiveContainsString:query]) [rows addObject:entry];
    }
    self.archives = rows;
    [self.files deselectAll:nil];
    [self.files reloadData];
}

- (void)showSelection {
    FNVWabbajackList *list = self.selected;
    self.titleField.stringValue = list.title ?: @"No lists selected";
    self.titleField.toolTip = list.title;
    self.info.stringValue = list ? [NSString stringWithFormat:@"%@   ·   v%@%@", list.author,list.version,
                                    list.featured ? @"   ·   Featured" : @""] : @"";
    self.info.toolTip = self.info.stringValue;
    self.titleField.accessibilityLabel = self.titleField.stringValue;
    self.readme.enabled = list.readmeURL != nil;
    NSString *size = list.installedSize ? [NSString stringWithFormat:@"   ·   %@ installed",WJSize(list.installedSize)] : @"";
    self.details.string = list ? [NSString stringWithFormat:@"%@ download%@\n%@\n%@",
        WJSize(list.archivesSize),size,[list.tags componentsJoinedByString:@" · "] ?: @"",list.summary] : @"";
    [self.details scrollRangeToVisible:NSMakeRange(0,0)];
    NSArray *entries = self.entries[list.identifier ?: @""];
    NSUInteger compatible = 0, partial = 0, native = 0;
    for (NSDictionary *entry in entries) {
        compatible += [entry[@"compatible"] boolValue];
        partial += [entry[@"support"] isEqual:@"Partial FME"] || [entry[@"support"] isEqual:@"Data only"];
        native += [entry[@"support"] hasPrefix:@"Native"];
    }
    self.support.stringValue = entries ? [NSString stringWithFormat:
        @"%lu of %lu archives likely compatible   ·   %lu native   ·   %lu partial",
        (unsigned long)compatible,(unsigned long)entries.count,(unsigned long)native,(unsigned long)partial]
        : (list ? [self estimate:list] : @"");
    self.reason.stringValue = self.failures[list.identifier ?: @""] ?: (list ?
        @"Select an archive for details. Compatibility is estimated from metadata. Installation checks the package directives." : @"");
    if (list.unavailable) self.reason.stringValue = @"The list author marked this release unavailable.";
    [self filterArchives];
    [self updateDownload];
}

- (NSArray *)selectedEntries {
    NSArray *entries = self.entries[self.selected.identifier ?: @""];
    if (self.scope.indexOfSelectedItem == 1) return entries;
    return [entries filteredArrayUsingPredicate:[NSPredicate predicateWithFormat:@"compatible == YES"]];
}

- (void)scopeChanged:(id)sender { [self updateDownload]; }

// The public catalog only lists archives. VNV's compatible selection also
// depends on which files the package places in each mixed mod.
- (BOOL)needsPackageForDownload {
    if (self.failures[self.selected.identifier ?: @""]) return YES;
    return self.scope.indexOfSelectedItem == 0 && !self.selected.localPackage && self.selected.packageURL &&
           [self.gameDir isEqual:@"FalloutNV"] && [self.selected.title localizedCaseInsensitiveContainsString:@"Viva New Vegas"];
}

- (void)updateDownload {
    NSArray *entries = self.selectedEntries;
    long long total = 0;
    for (NSDictionary *entry in entries) total += MAX(0, [entry[@"size"] longLongValue]);
    BOOL fallback = [self needsPackageForDownload];
    self.download.title = fallback ? @"Load Package…" :
        (total ? [@"Download · " stringByAppendingString:WJSize(total)] : @"Download");
    self.download.enabled = !self.progress && !self.selected.unavailable && (entries.count || fallback);
    self.install.enabled = self.selected && !self.progress && !self.selected.unavailable &&
                           (self.selected.localPackage || self.selected.packageURL);
}

- (void)readme:(id)sender {
    if (self.selected.readmeURL) [NSWorkspace.sharedWorkspace openURL:self.selected.readmeURL];
}
- (void)showQueue:(id)sender { [FNVWabbajackWindow showQueueForGame:self.gameDir]; }

- (void)downloadList:(id)sender {
    if ([self needsPackageForDownload]) {
        [self loadPackage:self.selected install:NO];
        return;
    }
    if ([FNVWabbajackWindow downloadEntries:self.selectedEntries gameDir:self.gameDir])
        [self installList:nil];
}

- (void)openLocal:(id)sender {
    if (self.progress) return;
    NSOpenPanel *panel = [NSOpenPanel openPanel];
    panel.allowedContentTypes = @[[UTType typeWithFilenameExtension:@"wabbajack"]];
    if ([panel runModal] != NSModalResponseOK) return;
    FNVWabbajackList *list = [FNVWabbajackList new];
    list.identifier = [@"local:" stringByAppendingString:panel.URL.path];
    list.localPackage = panel.URL;
    list.gameDir = self.gameDir;
    [self loadPackage:list install:NO];
}

- (void)installList:(id)sender {
    [self loadPackage:self.selected install:YES];
}

- (void)loadPackage:(FNVWabbajackList *)list install:(BOOL)install {
    if (!list || self.progress) return;
    if (!list.localPackage) {
        NSAlert *alert = [NSAlert new];
        alert.messageText = [NSString stringWithFormat:@"Get the %@ installation package?",list.title];
        alert.informativeText = [NSString stringWithFormat:
            @"The %@ package contains profile order, file selections and bundled files. Installation uses verified mod downloads.", WJSize(list.packageSize)];
        [alert addButtonWithTitle:@"Download Package"];
        [alert addButtonWithTitle:@"Cancel"];
        if ([alert runModal] != NSAlertFirstButtonReturn) return;
    }
    self.progress = [NSProgress progressWithTotalUnitCount:MAX(1,list.packageSize)];
    self.progressPrefix = [NSString stringWithFormat:@"Reading %@…", list.title ?: list.localPackage.lastPathComponent];
    self.refresh.enabled = NO;
    self.status.stringValue = self.progressPrefix;
    [self syncActivityIndicator];
    [self updateDownload];
    NSProgress *progress = self.progress;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        NSError *error = nil;
        FNVExternalModlistReport *report = [FNVWabbajack inspectPackage:list progress:progress error:&error];
        NSArray *entries = report ? [FNVWabbajack queueEntriesForReport:report gameDir:list.gameDir compatibleOnly:NO] : nil;
        FNVWabbajackInstall *plan = report && install ? [FNVWabbajackInstall openList:list error:&error] : nil;
        WJOnMain(^{
            if (self.closed) return;
            self.progress = nil;
            self.progressPrefix = nil;
            self.refresh.enabled = !self.loading;
            [self syncActivityIndicator];
            [self updateDownload];
            if (!entries || (install && !plan)) {
                self.status.stringValue = @"Package unavailable";
                WJAlert(@"Could not read the package",error.localizedDescription);
                return;
            }
            if ([list.identifier hasPrefix:@"local:"]) {
                list.title = report.title;
                list.author = report.author;
                list.version = report.version;
                list.summary = report.summary;
                list.archivesSize = 0;
                for (FNVExternalModItem *item in report.items) list.archivesSize += MAX(0,item.archiveSize);
                NSMutableArray *all = [NSMutableArray arrayWithObject:list];
                for (FNVWabbajackList *other in self.catalog)
                    if (![other.identifier isEqual:list.identifier]) [all addObject:other];
                self.catalog = all;
                self.selected = list;
                [self reset:nil];
            }
            self.entries[list.identifier] = entries;
            [self.failures removeObjectForKey:list.identifier];
            [self filter:nil];
            if (install) [self prepare:plan list:list entries:entries];
        });
    });
}

- (void)prepare:(FNVWabbajackInstall *)plan list:(FNVWabbajackList *)list entries:(NSArray *)entries {
    NSPopUpButton *profiles = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(0,0,360,28)];
    [profiles addItemsWithTitles:plan.profiles];
    NSAlert *alert = [NSAlert new];
    alert.messageText = [@"Install " stringByAppendingString:list.title];
    alert.informativeText = @"Choose the source profile. MacBeth will verify the files and show data-only imports and skipped mods before creating a separate profile.";
    alert.accessoryView = profiles;
    [alert addButtonWithTitle:@"Prepare"];
    [alert addButtonWithTitle:@"Cancel"];
    if ([alert runModal] != NSAlertFirstButtonReturn) return;
    plan.gameData = self.gameData;
    NSString *profile = profiles.titleOfSelectedItem;
    NSProgress *progress = [NSProgress progressWithTotalUnitCount:1];
    self.progress = progress;
    self.progressPrefix = @"Preparing installation files…";
    self.refresh.enabled = NO;
    [self syncActivityIndicator];
    [self updateDownload];
    self.status.stringValue = [NSString stringWithFormat:@"Verifying and preparing %@…",profile];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0), ^{
        NSError *error = nil;
        BOOL ok = [plan prepareProfile:profile entries:entries progress:progress error:&error];
        WJOnMain(^{
            if (self.closed) return;
            self.progress = nil;
            self.progressPrefix = nil;
            self.refresh.enabled = YES;
            [self syncActivityIndicator];
            [self updateDownload];
            self.status.stringValue = @"Preparation finished";
            if (!ok) { WJAlert(@"Could not prepare the profile",error.localizedDescription); return; }
            NSAlert *review = [NSAlert new];
            review.messageText = [NSString stringWithFormat:@"%lu mods ready · %lu skipped%@",
                (unsigned long)plan.mods.count, (unsigned long)plan.skipped.count,
                plan.disabled.count ? [NSString stringWithFormat:@" · %lu disabled upstream",
                                       (unsigned long)plan.disabled.count] : @""];
            review.informativeText = plan.mods.count
                ? @"MacBeth imports the available mods in profile order. Missing dependencies can affect gameplay. Check the Plugins tab and the list readme."
                : @"Download compatible archives first. The list may also require unsupported tools or patches.";
            NSTextView *text;
            NSScrollView *scroll = WJDetails(&text);
            scroll.frame = NSMakeRect(0,0,510,240);
            NSMutableArray<NSString *> *ready = [NSMutableArray array];
            for (NSDictionary *mod in plan.mods) {
                NSString *line = mod[@"name"];
                if ([mod[@"dataOnly"] boolValue]) {
                    line = [line stringByAppendingString:@" — data only"];
                    NSString *note = mod[@"nativeNote"];
                    if (note.length) line = [line stringByAppendingFormat:@" (%@)", note];
                }
                [ready addObject:line];
            }
            NSMutableString *details = [NSMutableString stringWithFormat:@"Profile INIs\n%@\n\nReady (%lu)\n%@\n\nSkipped (%lu)\n%@",
                [plan.profileINIs componentsJoinedByString:@"\n"],
                (unsigned long)plan.mods.count,
                [ready componentsJoinedByString:@"\n"],
                (unsigned long)plan.skipped.count,
                [plan.skipped componentsJoinedByString:@"\n"]];
            if (plan.disabled.count)
                [details appendFormat:@"\n\nDisabled by the upstream profile — not installed (%lu)\n%@",
                    (unsigned long)plan.disabled.count,
                    [plan.disabled componentsJoinedByString:@"\n"]];
            if (plan.missingPlugins.count)
                [details appendFormat:@"\n\nPlugins listed upstream without a staged file (%lu)\n%@",
                    (unsigned long)plan.missingPlugins.count,
                    [plan.missingPlugins componentsJoinedByString:@"\n"]];
            text.string = details;
            review.accessoryView = scroll;
            if (plan.mods.count) [review addButtonWithTitle:@"Create Profile…"];
            [review addButtonWithTitle:@"Cancel"];
            if ([review runModal] == NSAlertFirstButtonReturn && plan.mods.count && self.commit &&
                self.commit(plan,plan.profiles.count > 1 ? profile : list.title)) [self.window close];
        });
    });
}

- (void)windowWillClose:(NSNotification *)notification {
    self.closed = YES;
    [self.workers cancelAllOperations];
    [self.progress cancel];
    [super windowWillClose:notification];
}
@end

@implementation FNVWabbajackWindow

+ (void)showGalleryForGame:(NSString *)gameDir gameData:(NSURL *)gameData commit:(FNVWabbajackCommit)commit {
    FNVWabbajackGallery *gallery = [FNVWabbajackGallery new];
    gallery.gameData = gameData;
    gallery.commit = commit;
    [gallery presentForGame:gameDir];
}

+ (void)showQueueForGame:(NSString *)gameDir {
    [[[FNVWabbajackQueuePanel alloc] init] presentForGame:gameDir];
}

+ (BOOL)downloadEntries:(NSArray<NSDictionary *> *)entries gameDir:(NSString *)gameDir {
    return [self downloadEntries:entries gameDir:gameDir title:@"Wabbajack Downloads"
                     actionTitle:@"Install in New Profile…" backTitle:@"Back to Lists"];
}

+ (BOOL)downloadEntries:(NSArray<NSDictionary *> *)entries gameDir:(NSString *)gameDir
                  title:(NSString *)windowTitle actionTitle:(NSString *)actionTitle
              backTitle:(NSString *)backTitle {
    if (!entries.count) {
        WJAlert(@"No matching archives", @"There are no archives for this selection.");
        return NO;
    }
    FNVWabbajackQueue *queue = FNVWabbajackQueue.shared;
    if (![queue lockQueue:YES]) return NO;
    NSString *batch = NSUUID.UUID.UUIDString;
    // Revalidate previous results, including files moved or removed outside MacBeth.
    // Keep unrelated pending downloads paused when the user requests a single list.
    NSMutableDictionary *indices = [NSMutableDictionary dictionary];
    for (NSUInteger i = 0; i < queue.entries.count; i++) {
        NSDictionary *entry = queue.entries[i];
        indices[WJQueueDedupeKey(entry)] = @(i);
    }
    for (NSDictionary *entry in entries) {
        NSArray *key = WJQueueDedupeKey(entry);
        NSMutableDictionary *row = [entry mutableCopy];
        row[@"batch"] = batch;
        NSNumber *existing = indices[key];
        if (existing) queue.entries[existing.unsignedIntegerValue] = row;
        else {
            indices[key] = @(queue.entries.count);
            [queue.entries addObject:row];
        }
    }
    BOOL saved = [queue save];
    [queue unlockQueue];
    if (saved) {
        [queue startGame:gameDir batch:batch];
        FNVWabbajackQueuePanel *panel = [FNVWabbajackQueuePanel new];
        panel.batch = batch;
        panel.windowTitle = windowTitle;
        panel.actionTitle = actionTitle;
        panel.backTitle = backTitle;
        [panel presentForGame:gameDir];
        return panel.installRequested;
    }
    WJAlert(@"Could not save the queue", queue.message);
    return NO;
}

+ (void)applyCompletedFilesToModlistEntries:(NSArray<FNVModlistEntry *> *)modlistEntries
                               queueEntries:(NSArray<NSDictionary *> *)queueEntries {
    NSArray<NSDictionary *> *savedRows = WJReadQueue(NULL);
    NSMutableDictionary<NSString *, NSDictionary *> *byID = [NSMutableDictionary dictionary];
    NSMutableDictionary<NSArray *, NSDictionary *> *byKey = [NSMutableDictionary dictionary];
    for (NSDictionary *row in savedRows) {
        if (![row[@"status"] isEqualToString:@"complete"]) continue;
        NSString *identifier = row[@"id"];
        if (identifier.length) byID[identifier] = row;
        byKey[WJQueueDedupeKey(row)] = row;
    }
    NSMutableDictionary<NSString *, NSDictionary *> *completed = [NSMutableDictionary dictionary];
    NSMutableDictionary<NSArray *, NSDictionary *> *completedByKey = [NSMutableDictionary dictionary];
    for (NSDictionary *entry in queueEntries) {
        NSDictionary *row = byID[entry[@"id"]] ?: byKey[WJQueueDedupeKey(entry)];
        if (![row[@"status"] isEqualToString:@"complete"]) continue;
        NSString *identifier = entry[@"id"];
        if (identifier.length) completed[identifier] = row;
        completedByKey[WJQueueDedupeKey(entry)] = row;
    }
    for (FNVModlistEntry *mod in modlistEntries) {
        if (mod.archive.length && mod.archiveSha256.length == 64) continue;
        NSDictionary *entry = nil;
        for (NSDictionary *candidate in queueEntries) {
            BOOL identifierMatch = mod.identifier.length > 0 &&
                [candidate[@"modlistId"] isEqualToString:mod.identifier];
            BOOL nexusMatch = mod.nexusModId > 0 &&
                [candidate[@"mod"] integerValue] == mod.nexusModId &&
                [candidate[@"nexusFile"] integerValue] == mod.nexusFileId;
            BOOL shaMatch = mod.archiveSha256.length == 64 &&
                [candidate[@"sha256"] caseInsensitiveCompare:mod.archiveSha256] == NSOrderedSame;
            if (identifierMatch || nexusMatch || shaMatch) {
                entry = candidate;
                break;
            }
        }
        if (!entry) continue;
        NSDictionary *row = completed[entry[@"id"]] ?: completedByKey[WJQueueDedupeKey(entry)];
        NSString *file = [row[@"savedFile"] isKindOfClass:NSString.class] ? row[@"savedFile"] : nil;
        if (!file.length && ![row[@"filePlaceholder"] boolValue] &&
            [row[@"file"] isKindOfClass:NSString.class]) file = row[@"file"];
        if (file.length) mod.archive = file;
    }
}

+ (BOOL)acceptNxmURL:(NSURL *)url {
    FNVNxmLink *link = [FNVNexusClient parseNxmURLString:url.absoluteString];
    if (!link.key.length || link.isWebURL) return NO;
    NSDictionary *match = nil;
    for (NSDictionary *entry in WJReadQueue(NULL)) {
        if ([entry[@"status"] isEqualToString:@"waiting"] && [FNVWabbajack entry:entry matchesNxmLink:link]) {
            match = entry;
            break;
        }
    }
    if (!match) return NO;
    FNVWabbajackQueue *queue = FNVWabbajackQueue.shared;
    if ([match[@"id"] isEqual:queue.activeID]) return YES;
    if (![queue lockQueue:NO]) {
        WJOnMain(^{ WJAlert(@"Download queue is busy",
                            @"Open the file link again once the current download finishes."); });
        return YES;
    }
    for (NSDictionary *entry in queue.entries) {
        if ([entry[@"id"] isEqual:match[@"id"]] && [entry[@"status"] isEqualToString:@"waiting"]) {
            queue.running = [entry[@"advanceAfterNxm"] boolValue];
            queue.targetGame = entry[@"game"];
            queue.batch = entry[@"batch"];
            [queue transferEntry:entry link:link local:nil];
            return YES;
        }
    }
    [queue unlockQueue];
    return YES;
}

@end
