#import "FNVSaveDiagnosticsWindow.h"

#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include <stdatomic.h>

@interface FNVSaveDiagnosticsWindow ()
@property (nonatomic, strong) NSURL *gameRoot;
@property (nonatomic, strong) NSURL *userDir;
@property (nonatomic, strong) NSURL *modsStorageRoot;
@property (nonatomic) BOOL profileSpecificSaves;

@property (nonatomic, strong, readwrite) NSArray<FNVSaveMetadata *> *saves;
@property (nonatomic, strong, readwrite) FNVSaveMetadata *selectedSave;
@property (nonatomic, strong, readwrite) FNVSaveDiagnosticReport *currentReport;
@property (nonatomic, readwrite) BOOL analyzing;
@property (nonatomic, readwrite) NSUInteger analysisGeneration;
@property (nonatomic) BOOL closed;

@property (nonatomic, strong) dispatch_queue_t workQueue;
@property (nonatomic, strong) NSArray<FNVSaveDiagnosticIssue *> *filteredIssues;
@property (nonatomic, strong) NSURL *primaryLogURL;
@property (nonatomic, strong) NSURL *secondaryLogURL;

// UI controls
@property (nonatomic, strong) NSTextField *profileLabel;
@property (nonatomic, strong) NSTextField *statusLabel;
@property (nonatomic, strong) NSProgressIndicator *spinner;
@property (nonatomic, strong) NSButton *analyzeButton;
@property (nonatomic, strong) NSButton *cancelButton;

@property (nonatomic, strong) NSTableView *savesTable;
@property (nonatomic, strong) NSTextField *saveSummaryLabel;
@property (nonatomic, strong) NSImageView *screenshotView;

@property (nonatomic, strong) NSTabView *tabs;
@property (nonatomic, strong) NSTableView *overviewTable;
@property (nonatomic, strong) NSTableView *pluginsTable;
@property (nonatomic, strong) NSTableView *scriptsTable;
@property (nonatomic, strong) NSTableView *variablesTable;
@property (nonatomic, strong) NSTableView *stacksTable;
@property (nonatomic, strong) NSTextView *skseTextView;
@property (nonatomic, strong) NSTableView *logsTable;

@property (nonatomic, strong) NSSearchField *searchField;
@property (nonatomic, strong) NSPopUpButton *severityFilter;
@property (nonatomic, strong) NSPopUpButton *categoryFilter;
@property (nonatomic, strong) NSButton *actionableOnlyCheck;
@property (nonatomic, strong) NSButton *technicalDetailsCheck;
@property (nonatomic, strong) NSButton *redactCheck;
@property (nonatomic, strong) NSTextView *detailTextView;
@end

@implementation FNVSaveDiagnosticsWindow {
    _Atomic BOOL _cancelFlag;
}

static NSColor *SDSeverityColor(FNVSaveDiagnosticSeverity sev) {
    switch (sev) {
    case FNVSaveDiagnosticSeverityCritical: return NSColor.systemRedColor;
    case FNVSaveDiagnosticSeverityHigh:     return NSColor.systemOrangeColor;
    case FNVSaveDiagnosticSeverityWarning:  return NSColor.systemYellowColor;
    case FNVSaveDiagnosticSeverityInfo:     return NSColor.secondaryLabelColor;
    }
    return NSColor.labelColor;
}

static NSTableColumn *SDMakeColumn(NSString *ident, NSString *title, CGFloat width) {
    NSTableColumn *col = [[NSTableColumn alloc] initWithIdentifier:ident];
    col.title = title;
    col.width = width;
    col.minWidth = 48;
    col.resizingMask = NSTableColumnUserResizingMask | NSTableColumnAutoresizingMask;
    return col;
}

static NSScrollView *SDWrapTable(NSTableView *tv, NSRect frame) {
    NSScrollView *sv = [[NSScrollView alloc] initWithFrame:frame];
    sv.hasVerticalScroller = YES;
    sv.hasHorizontalScroller = YES;
    sv.autohidesScrollers = YES;
    sv.borderType = NSBezelBorder;
    sv.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    sv.documentView = tv;
    return sv;
}

- (instancetype)initWithGameRoot:(NSURL *)gameRoot
                         userDir:(NSURL *)userDir
                 modsStorageRoot:(NSURL *)modsStorageRoot
                     profileName:(NSString *)profileName
            profileSpecificSaves:(BOOL)profileSpecificSaves
                     skseEnabled:(BOOL)skseEnabled
                  skseScriptsDir:(NSString *)skseScriptsDir
                           cache:(FNVSaveInventoryCache *)cache {
    if ((self = [super initWithWindow:nil])) {
        _gameRoot = gameRoot;
        _userDir = userDir;
        _modsStorageRoot = modsStorageRoot;
        _profileName = profileName.length ? [profileName copy] : @"Default";
        _profileSpecificSaves = profileSpecificSaves;
        _skseEnabled = skseEnabled;
        _skseScriptsDir = [skseScriptsDir copy] ?: @"";
        _inventoryCache = cache ?: [[FNVSaveInventoryCache alloc] init];
        _saves = @[];
        _filteredIssues = @[];
        _workQueue = dispatch_queue_create("com.macbeth.savediagnostics", DISPATCH_QUEUE_SERIAL);
        atomic_init(&_cancelFlag, NO);
    }
    return self;
}

- (NSWindow *)makeWindow {
    NSRect frame = NSMakeRect(0, 0, 1120, 720);
    NSWindow *win = [[NSWindow alloc] initWithContentRect:frame
                                                styleMask:(NSWindowStyleMaskTitled |
                                                           NSWindowStyleMaskClosable |
                                                           NSWindowStyleMaskResizable |
                                                           NSWindowStyleMaskMiniaturizable)
                                                  backing:NSBackingStoreBuffered
                                                    defer:NO];
    win.title = @"Save Compatibility Diagnostics";
    win.minSize = NSMakeSize(960, 620);
    win.releasedWhenClosed = NO;
    win.delegate = self;
    self.window = win;

    NSView *root = win.contentView;
    root.autoresizesSubviews = YES;

    // --- Header bar ------------------------------------------------------------------------
    NSView *header = [[NSView alloc] initWithFrame:NSMakeRect(0, frame.size.height - 46, frame.size.width, 46)];
    header.autoresizingMask = NSViewWidthSizable | NSViewMinYMargin;
    [root addSubview:header];

    NSTextField *title = [NSTextField labelWithString:@"Save Compatibility Diagnostics"];
    title.frame = NSMakeRect(14, 14, 240, 20);
    title.font = [NSFont systemFontOfSize:14 weight:NSFontWeightSemibold];
    [header addSubview:title];

    self.profileLabel = [NSTextField labelWithString:[NSString stringWithFormat:@"Profile: %@", self.profileName]];
    self.profileLabel.frame = NSMakeRect(262, 15, 220, 18);
    self.profileLabel.font = [NSFont systemFontOfSize:12];
    self.profileLabel.textColor = NSColor.secondaryLabelColor;
    [header addSubview:self.profileLabel];

    self.spinner = [[NSProgressIndicator alloc] initWithFrame:NSMakeRect(frame.size.width - 420, 15, 16, 16)];
    self.spinner.style = NSProgressIndicatorStyleSpinning;
    self.spinner.controlSize = NSControlSizeSmall;
    self.spinner.displayedWhenStopped = NO;
    self.spinner.autoresizingMask = NSViewMinXMargin;
    [header addSubview:self.spinner];

    self.statusLabel = [NSTextField labelWithString:@"Ready (read-only)"];
    self.statusLabel.frame = NSMakeRect(frame.size.width - 398, 15, 120, 16);
    self.statusLabel.font = [NSFont systemFontOfSize:11];
    self.statusLabel.textColor = NSColor.secondaryLabelColor;
    self.statusLabel.alignment = NSTextAlignmentRight;
    self.statusLabel.autoresizingMask = NSViewMinXMargin;
    [header addSubview:self.statusLabel];

    NSButton *refreshBtn = [NSButton buttonWithTitle:@"Refresh" target:self action:@selector(refreshClicked:)];
    refreshBtn.frame = NSMakeRect(frame.size.width - 270, 9, 76, 28);
    refreshBtn.autoresizingMask = NSViewMinXMargin;
    [header addSubview:refreshBtn];

    self.analyzeButton = [NSButton buttonWithTitle:@"Analyze Selected" target:self action:@selector(analyzeClicked:)];
    self.analyzeButton.frame = NSMakeRect(frame.size.width - 190, 9, 118, 28);
    self.analyzeButton.autoresizingMask = NSViewMinXMargin;
    [header addSubview:self.analyzeButton];

    self.cancelButton = [NSButton buttonWithTitle:@"Cancel" target:self action:@selector(cancelClicked:)];
    self.cancelButton.frame = NSMakeRect(frame.size.width - 68, 9, 58, 28);
    self.cancelButton.enabled = NO;
    self.cancelButton.autoresizingMask = NSViewMinXMargin;
    [header addSubview:self.cancelButton];

    // --- Upper split (saves list + selected save metadata & screenshot) --------------------
    NSView *upper = [[NSView alloc] initWithFrame:NSMakeRect(12, frame.size.height - 206, frame.size.width - 24, 154)];
    upper.autoresizingMask = NSViewWidthSizable | NSViewMinYMargin;
    [root addSubview:upper];

    self.savesTable = [[NSTableView alloc] initWithFrame:NSMakeRect(0, 0, 420, 120)];
    self.savesTable.usesAlternatingRowBackgroundColors = YES;
    self.savesTable.dataSource = self;
    self.savesTable.delegate = self;
    self.savesTable.rowHeight = 20;
    [self.savesTable addTableColumn:SDMakeColumn(@"filename", @"Save", 210)];
    [self.savesTable addTableColumn:SDMakeColumn(@"char", @"Character", 110)];
    [self.savesTable addTableColumn:SDMakeColumn(@"sidecar", @"SKSE", 64)];
    NSScrollView *savesScroll = SDWrapTable(self.savesTable, NSMakeRect(0, 30, 420, 124));
    savesScroll.autoresizingMask = NSViewHeightSizable | NSViewMaxXMargin;
    [upper addSubview:savesScroll];

    NSButton *openSaveBtn = [NSButton buttonWithTitle:@"Open Save…" target:self action:@selector(openSaveClicked:)];
    openSaveBtn.frame = NSMakeRect(0, 0, 110, 26);
    [upper addSubview:openSaveBtn];

    NSBox *metaBox = [[NSBox alloc] initWithFrame:NSMakeRect(432, 0, upper.frame.size.width - 432, 154)];
    metaBox.title = @"Selected Save";
    metaBox.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    [upper addSubview:metaBox];

    self.saveSummaryLabel = [NSTextField wrappingLabelWithString:@"Select a save to inspect compatibility against the active profile."];
    self.saveSummaryLabel.frame = NSMakeRect(12, 10, metaBox.contentView.bounds.size.width - 240, 114);
    self.saveSummaryLabel.font = [NSFont systemFontOfSize:12];
    self.saveSummaryLabel.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    [metaBox.contentView addSubview:self.saveSummaryLabel];

    self.screenshotView = [[NSImageView alloc] initWithFrame:NSMakeRect(metaBox.contentView.bounds.size.width - 216, 10, 204, 116)];
    self.screenshotView.imageScaling = NSImageScaleProportionallyUpOrDown;
    self.screenshotView.imageFrameStyle = NSImageFrameGrayBezel;
    self.screenshotView.autoresizingMask = NSViewMinXMargin;
    [metaBox.contentView addSubview:self.screenshotView];

    // --- Filter bar ------------------------------------------------------------------------
    NSView *filterBar = [[NSView alloc] initWithFrame:NSMakeRect(12, frame.size.height - 240, frame.size.width - 24, 28)];
    filterBar.autoresizingMask = NSViewWidthSizable | NSViewMinYMargin;
    [root addSubview:filterBar];

    self.searchField = [[NSSearchField alloc] initWithFrame:NSMakeRect(0, 2, 220, 24)];
    self.searchField.placeholderString = @"Filter script, plugin, variable…";
    self.searchField.target = self;
    self.searchField.action = @selector(filtersChanged:);
    [filterBar addSubview:self.searchField];

    self.severityFilter = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(228, 2, 128, 24) pullsDown:NO];
    [self.severityFilter addItemsWithTitles:@[@"All Severities", @"Critical", @"High", @"Warning", @"Info"]];
    self.severityFilter.target = self;
    self.severityFilter.action = @selector(filtersChanged:);
    [filterBar addSubview:self.severityFilter];

    self.categoryFilter = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(364, 2, 132, 24) pullsDown:NO];
    [self.categoryFilter addItemsWithTitles:@[@"All Categories", @"Plugin", @"Script", @"Variable", @"Stack", @"SKSE", @"Parser"]];
    self.categoryFilter.target = self;
    self.categoryFilter.action = @selector(filtersChanged:);
    [filterBar addSubview:self.categoryFilter];

    self.actionableOnlyCheck = [NSButton checkboxWithTitle:@"Actionable only" target:self action:@selector(filtersChanged:)];
    self.actionableOnlyCheck.frame = NSMakeRect(508, 4, 126, 20);
    [filterBar addSubview:self.actionableOnlyCheck];

    self.technicalDetailsCheck = [NSButton checkboxWithTitle:@"Technical details" target:self action:@selector(filtersChanged:)];
    self.technicalDetailsCheck.frame = NSMakeRect(640, 4, 132, 20);
    self.technicalDetailsCheck.state = NSControlStateValueOn;
    [filterBar addSubview:self.technicalDetailsCheck];

    // --- Tab view --------------------------------------------------------------------------
    CGFloat tabsBottom = 160;
    CGFloat tabsHeight = frame.size.height - 246 - tabsBottom;
    self.tabs = [[NSTabView alloc] initWithFrame:NSMakeRect(12, tabsBottom, frame.size.width - 24, tabsHeight)];
    self.tabs.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    [root addSubview:self.tabs];

    // Overview tab
    self.overviewTable = [[NSTableView alloc] initWithFrame:NSMakeRect(0, 0, 1000, 200)];
    self.overviewTable.usesAlternatingRowBackgroundColors = YES;
    self.overviewTable.dataSource = self;
    self.overviewTable.delegate = self;
    [self.overviewTable addTableColumn:SDMakeColumn(@"severity", @"Severity", 78)];
    [self.overviewTable addTableColumn:SDMakeColumn(@"category", @"Category", 80)];
    [self.overviewTable addTableColumn:SDMakeColumn(@"title", @"Description", 440)];
    [self.overviewTable addTableColumn:SDMakeColumn(@"confidence", @"Confidence", 84)];
    [self.overviewTable addTableColumn:SDMakeColumn(@"provider", @"Provider", 220)];
    [self.overviewTable addTableColumn:SDMakeColumn(@"occurrences", @"Count", 60)];
    NSTabViewItem *ovItem = [[NSTabViewItem alloc] initWithIdentifier:@"overview"];
    ovItem.label = @"Overview";
    ovItem.view = SDWrapTable(self.overviewTable, NSMakeRect(0, 0, 1000, 200));
    [self.tabs addTabViewItem:ovItem];

    // Plugins tab
    self.pluginsTable = [[NSTableView alloc] initWithFrame:NSMakeRect(0, 0, 1000, 200)];
    self.pluginsTable.usesAlternatingRowBackgroundColors = YES;
    self.pluginsTable.dataSource = self;
    self.pluginsTable.delegate = self;
    [self.pluginsTable addTableColumn:SDMakeColumn(@"status", @"Status", 104)];
    [self.pluginsTable addTableColumn:SDMakeColumn(@"plugin", @"Plugin", 260)];
    [self.pluginsTable addTableColumn:SDMakeColumn(@"savedIdx", @"Saved", 64)];
    [self.pluginsTable addTableColumn:SDMakeColumn(@"curIdx", @"Current", 64)];
    [self.pluginsTable addTableColumn:SDMakeColumn(@"origin", @"Origin", 200)];
    [self.pluginsTable addTableColumn:SDMakeColumn(@"rec", @"Recommendation", 280)];
    NSTabViewItem *plItem = [[NSTabViewItem alloc] initWithIdentifier:@"plugins"];
    plItem.label = @"Plugins";
    plItem.view = SDWrapTable(self.pluginsTable, NSMakeRect(0, 0, 1000, 200));
    [self.tabs addTabViewItem:plItem];

    // Scripts tab
    self.scriptsTable = [[NSTableView alloc] initWithFrame:NSMakeRect(0, 0, 1000, 200)];
    self.scriptsTable.usesAlternatingRowBackgroundColors = YES;
    self.scriptsTable.dataSource = self;
    self.scriptsTable.delegate = self;
    [self.scriptsTable addTableColumn:SDMakeColumn(@"status", @"Status", 90)];
    [self.scriptsTable addTableColumn:SDMakeColumn(@"script", @"Script Class", 240)];
    [self.scriptsTable addTableColumn:SDMakeColumn(@"inst", @"Instances", 72)];
    [self.scriptsTable addTableColumn:SDMakeColumn(@"provider", @"Current Provider", 220)];
    [self.scriptsTable addTableColumn:SDMakeColumn(@"others", @"Other Providers", 180)];
    [self.scriptsTable addTableColumn:SDMakeColumn(@"parent", @"Parent Class", 140)];
    NSTabViewItem *scItem = [[NSTabViewItem alloc] initWithIdentifier:@"scripts"];
    scItem.label = @"Scripts";
    scItem.view = SDWrapTable(self.scriptsTable, NSMakeRect(0, 0, 1000, 200));
    [self.tabs addTabViewItem:scItem];

    // Variables tab
    self.variablesTable = [[NSTableView alloc] initWithFrame:NSMakeRect(0, 0, 1000, 200)];
    self.variablesTable.usesAlternatingRowBackgroundColors = YES;
    self.variablesTable.dataSource = self;
    self.variablesTable.delegate = self;
    [self.variablesTable addTableColumn:SDMakeColumn(@"script", @"Script", 220)];
    [self.variablesTable addTableColumn:SDMakeColumn(@"var", @"Variable", 210)];
    [self.variablesTable addTableColumn:SDMakeColumn(@"savedType", @"Saved Type", 130)];
    [self.variablesTable addTableColumn:SDMakeColumn(@"curType", @"Current Type", 130)];
    [self.variablesTable addTableColumn:SDMakeColumn(@"inst", @"Instances", 72)];
    [self.variablesTable addTableColumn:SDMakeColumn(@"compat", @"Compatibility", 110)];
    NSTabViewItem *vrItem = [[NSTabViewItem alloc] initWithIdentifier:@"variables"];
    vrItem.label = @"Variables";
    vrItem.view = SDWrapTable(self.variablesTable, NSMakeRect(0, 0, 1000, 200));
    [self.tabs addTabViewItem:vrItem];

    // Stacks tab
    self.stacksTable = [[NSTableView alloc] initWithFrame:NSMakeRect(0, 0, 1000, 200)];
    self.stacksTable.usesAlternatingRowBackgroundColors = YES;
    self.stacksTable.dataSource = self;
    self.stacksTable.delegate = self;
    [self.stacksTable addTableColumn:SDMakeColumn(@"script", @"Script", 160)];
    [self.stacksTable addTableColumn:SDMakeColumn(@"state", @"State", 100)];
    [self.stacksTable addTableColumn:SDMakeColumn(@"func", @"Function", 200)];
    [self.stacksTable addTableColumn:SDMakeColumn(@"frames", @"Frames", 60)];
    [self.stacksTable addTableColumn:SDMakeColumn(@"status", @"Status", 130)];
    [self.stacksTable addTableColumn:SDMakeColumn(@"expl", @"Explanation", 320)];
    NSTabViewItem *stItem = [[NSTabViewItem alloc] initWithIdentifier:@"stacks"];
    stItem.label = @"Stacks";
    stItem.view = SDWrapTable(self.stacksTable, NSMakeRect(0, 0, 1000, 200));
    [self.tabs addTabViewItem:stItem];

    // SKSE tab
    NSScrollView *skseScroll = [[NSScrollView alloc] initWithFrame:NSMakeRect(0, 0, 1000, 200)];
    skseScroll.hasVerticalScroller = YES;
    skseScroll.borderType = NSBezelBorder;
    self.skseTextView = [[NSTextView alloc] initWithFrame:skseScroll.bounds];
    self.skseTextView.editable = NO;
    self.skseTextView.font = [NSFont monospacedSystemFontOfSize:12 weight:NSFontWeightRegular];
    self.skseTextView.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    skseScroll.documentView = self.skseTextView;
    NSTabViewItem *skItem = [[NSTabViewItem alloc] initWithIdentifier:@"skse"];
    skItem.label = @"SKSE";
    skItem.view = skseScroll;
    [self.tabs addTabViewItem:skItem];

    // Logs tab
    NSView *logsView = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 1000, 200)];
    logsView.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    NSButton *pickPrimaryLog = [NSButton buttonWithTitle:@"Select Papyrus Log…" target:self action:@selector(selectPrimaryLogClicked:)];
    pickPrimaryLog.frame = NSMakeRect(4, 168, 160, 26);
    pickPrimaryLog.autoresizingMask = NSViewMinYMargin;
    [logsView addSubview:pickPrimaryLog];

    NSButton *pickSecondaryLog = [NSButton buttonWithTitle:@"Compare Reload Log…" target:self action:@selector(selectSecondaryLogClicked:)];
    pickSecondaryLog.frame = NSMakeRect(172, 168, 164, 26);
    pickSecondaryLog.autoresizingMask = NSViewMinYMargin;
    [logsView addSubview:pickSecondaryLog];

    self.logsTable = [[NSTableView alloc] initWithFrame:NSMakeRect(0, 0, 992, 160)];
    self.logsTable.usesAlternatingRowBackgroundColors = YES;
    self.logsTable.dataSource = self;
    self.logsTable.delegate = self;
    [self.logsTable addTableColumn:SDMakeColumn(@"cat", @"Category", 140)];
    [self.logsTable addTableColumn:SDMakeColumn(@"script", @"Script", 180)];
    [self.logsTable addTableColumn:SDMakeColumn(@"member", @"Var/Func", 170)];
    [self.logsTable addTableColumn:SDMakeColumn(@"count", @"Count", 60)];
    [self.logsTable addTableColumn:SDMakeColumn(@"state", @"Correlation", 140)];
    [self.logsTable addTableColumn:SDMakeColumn(@"msg", @"Message", 280)];
    NSScrollView *logsScroll = SDWrapTable(self.logsTable, NSMakeRect(0, 0, 992, 162));
    [logsView addSubview:logsScroll];

    NSTabViewItem *lgItem = [[NSTabViewItem alloc] initWithIdentifier:@"logs"];
    lgItem.label = @"Logs";
    lgItem.view = logsView;
    [self.tabs addTabViewItem:lgItem];

    // --- Detail pane -----------------------------------------------------------------------
    NSScrollView *detailScroll = [[NSScrollView alloc] initWithFrame:NSMakeRect(12, 48, frame.size.width - 24, 102)];
    detailScroll.hasVerticalScroller = YES;
    detailScroll.borderType = NSBezelBorder;
    detailScroll.autoresizingMask = NSViewWidthSizable | NSViewMaxYMargin;
    self.detailTextView = [[NSTextView alloc] initWithFrame:detailScroll.bounds];
    self.detailTextView.editable = NO;
    self.detailTextView.font = [NSFont systemFontOfSize:12];
    self.detailTextView.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    detailScroll.documentView = self.detailTextView;
    [root addSubview:detailScroll];

    // --- Bottom bar ------------------------------------------------------------------------
    NSView *bottom = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, frame.size.width, 42)];
    bottom.autoresizingMask = NSViewWidthSizable | NSViewMaxYMargin;
    [root addSubview:bottom];

    self.redactCheck = [NSButton checkboxWithTitle:@"Omit character & paths in exports" target:nil action:nil];
    self.redactCheck.frame = NSMakeRect(14, 11, 240, 20);
    [bottom addSubview:self.redactCheck];

    NSButton *copyIssueBtn = [NSButton buttonWithTitle:@"Copy Issue" target:self action:@selector(copyIssueClicked:)];
    copyIssueBtn.frame = NSMakeRect(frame.size.width - 498, 7, 94, 28);
    copyIssueBtn.autoresizingMask = NSViewMinXMargin;
    [bottom addSubview:copyIssueBtn];

    NSButton *copyBtn = [NSButton buttonWithTitle:@"Copy Report" target:self action:@selector(copyReportClicked:)];
    copyBtn.frame = NSMakeRect(frame.size.width - 398, 7, 100, 28);
    copyBtn.autoresizingMask = NSViewMinXMargin;
    [bottom addSubview:copyBtn];

    NSButton *jsonBtn = [NSButton buttonWithTitle:@"Export JSON…" target:self action:@selector(exportJSONClicked:)];
    jsonBtn.frame = NSMakeRect(frame.size.width - 292, 7, 106, 28);
    jsonBtn.autoresizingMask = NSViewMinXMargin;
    [bottom addSubview:jsonBtn];

    NSButton *csvBtn = [NSButton buttonWithTitle:@"Export CSV…" target:self action:@selector(exportCSVClicked:)];
    csvBtn.frame = NSMakeRect(frame.size.width - 180, 7, 98, 28);
    csvBtn.autoresizingMask = NSViewMinXMargin;
    [bottom addSubview:csvBtn];

    NSButton *closeBtn = [NSButton buttonWithTitle:@"Close" target:self action:@selector(closeClicked:)];
    closeBtn.frame = NSMakeRect(frame.size.width - 76, 7, 64, 28);
    closeBtn.keyEquivalent = @"\r";
    closeBtn.autoresizingMask = NSViewMinXMargin;
    [bottom addSubview:closeBtn];

    [self reloadSaves];
    return win;
}

+ (void)presentFromWindow:(NSWindow *)parentWindow
                 gameRoot:(NSURL *)gameRoot
                  userDir:(NSURL *)userDir
          modsStorageRoot:(NSURL *)modsStorageRoot
              profileName:(NSString *)profileName
     profileSpecificSaves:(BOOL)profileSpecificSaves
              skseEnabled:(BOOL)skseEnabled
           skseScriptsDir:(NSString *)skseScriptsDir
                    cache:(FNVSaveInventoryCache *)cache {
    (void)parentWindow;
    FNVSaveDiagnosticsWindow *wc = [[FNVSaveDiagnosticsWindow alloc] initWithGameRoot:gameRoot
                                                                              userDir:userDir
                                                                      modsStorageRoot:modsStorageRoot
                                                                          profileName:profileName
                                                                 profileSpecificSaves:profileSpecificSaves
                                                                          skseEnabled:skseEnabled
                                                                       skseScriptsDir:skseScriptsDir
                                                                                cache:cache];
    NSWindow *w = [wc makeWindow];
    [w center];
    [NSApp runModalForWindow:w];
    [wc closeDiagnostics];
    [w orderOut:nil];
}

// ---- Actions & programmatic API -----------------------------------------------------------

- (void)reloadSaves {
    NSURL *savesDir = [FNVSaveDiagnostics savesDirectoryForGameRoot:self.gameRoot
                                                            userDir:self.userDir
                                                    modsStorageRoot:self.modsStorageRoot
                                                        profileName:self.profileName
                                               profileSpecificSaves:self.profileSpecificSaves];
    self.saves = [FNVSaveDiagnostics discoverSavesInDirectory:savesDir];
    [self.savesTable reloadData];
    if (self.saves.count > 0) {
        [self.savesTable selectRowIndexes:[NSIndexSet indexSetWithIndex:0] byExtendingSelection:NO];
        self.selectedSave = self.saves.firstObject;
        [self updateSaveHeaderUI];
    } else {
        self.selectedSave = nil;
        self.currentReport = nil;
        self.filteredIssues = @[];
        self.saveSummaryLabel.stringValue = [NSString stringWithFormat:@"No Skyrim .ess saves found in %@.\nUse “Open Save…” to inspect any .ess file read-only.", savesDir.path ?: @"(unknown)"];
        self.screenshotView.image = nil;
        [self reloadAllResultTables];
    }
}

- (void)selectSaveAtURL:(NSURL *)essURL {
    if (!essURL) return;
    [self cancelAnalysis];
    FNVSaveMetadata *m = [FNVSaveDiagnostics readSaveMetadataAtURL:essURL];
    self.selectedSave = m;
    [self updateSaveHeaderUI];
}

- (void)switchProfile:(NSString *)profileName profileSpecificSaves:(BOOL)profileSpecificSaves {
    [self cancelAnalysis];
    self.profileName = profileName.length ? profileName : @"Default";
    self.profileSpecificSaves = profileSpecificSaves;
    [self.inventoryCache invalidateAll];
    self.profileLabel.stringValue = [NSString stringWithFormat:@"Profile: %@", self.profileName];
    [self reloadSaves];
}

- (void)cancelAnalysis {
    atomic_store(&_cancelFlag, YES);
    self.analysisGeneration++;
    self.analyzing = NO;
    [self.spinner stopAnimation:nil];
    self.cancelButton.enabled = NO;
    self.analyzeButton.enabled = YES;
    self.statusLabel.stringValue = @"Cancelled";
}

- (void)closeDiagnostics {
    self.closed = YES;
    [self cancelAnalysis];
}

- (void)analyzeSelectedSaveWithCompletion:(void (^)(FNVSaveDiagnosticReport *report))completion {
    if (!self.selectedSave || !self.selectedSave.fileURL) {
        if (completion) completion(nil);
        return;
    }
    [self cancelAnalysis];
    atomic_store(&_cancelFlag, NO);
    NSUInteger gen = ++self.analysisGeneration;
    self.analyzing = YES;
    self.cancelButton.enabled = YES;
    self.analyzeButton.enabled = NO;
    self.statusLabel.stringValue = @"Analyzing…";
    [self.spinner startAnimation:nil];

    NSURL *saveURL = self.selectedSave.fileURL;
    NSURL *gameRoot = self.gameRoot;
    NSURL *userDir = self.userDir;
    NSURL *storage = self.modsStorageRoot;
    NSString *profile = self.profileName;
    BOOL skseOn = self.skseEnabled;
    NSString *skseDir = self.skseScriptsDir;
    FNVSaveInventoryCache *cache = self.inventoryCache;
    NSURL *log1 = self.primaryLogURL;
    NSURL *log2 = self.secondaryLogURL;

    __weak FNVSaveDiagnosticsWindow *weakSelf = self;
    dispatch_async(self.workQueue, ^{
        BOOL (^isCancelled)(void) = ^BOOL {
            FNVSaveDiagnosticsWindow *s = weakSelf;
            return !s || s.closed || atomic_load(&s->_cancelFlag) || s.analysisGeneration != gen;
        };
        FNVSaveProfileSnapshot *snap = [FNVSaveDiagnostics buildProfileSnapshotWithGameRoot:gameRoot
                                                                                    userDir:userDir
                                                                            modsStorageRoot:storage
                                                                                profileName:profile
                                                                                skseEnabled:skseOn
                                                                             skseScriptsDir:skseDir];
        FNVSaveDiagnosticReport *rep = [FNVSaveDiagnostics analyzeSaveAtURL:saveURL
                                                            profileSnapshot:snap
                                                                      cache:cache
                                                                isCancelled:isCancelled];
        if (!isCancelled() && log1) {
            [FNVSaveDiagnostics correlateReport:rep withPrimaryLogURL:log1 secondaryLogURL:log2 error:NULL];
        }
        dispatch_async(dispatch_get_main_queue(), ^{
            FNVSaveDiagnosticsWindow *s = weakSelf;
            if (!s || s.closed || s.analysisGeneration != gen) {
                if (completion) completion(nil);
                return;
            }
            s.analyzing = NO;
            [s.spinner stopAnimation:nil];
            s.cancelButton.enabled = NO;
            s.analyzeButton.enabled = YES;
            s.currentReport = rep;
            s.statusLabel.stringValue = FNVSaveStatusLabel(rep.overallStatus);
            [s updateSaveHeaderUI];
            [s applyFilters];
            [s reloadAllResultTables];
            if (completion) completion(rep);
        });
    });
}

- (void)updateSaveHeaderUI {
    FNVSaveMetadata *m = self.selectedSave;
    if (!m) {
        self.saveSummaryLabel.stringValue = @"No save selected.";
        self.screenshotView.image = nil;
        return;
    }
    NSMutableString *txt = [NSMutableString string];
    [txt appendFormat:@"File: %@\n", m.filename ?: @""];
    if (m.supportedFormat && m.saveVersion == 9) {
        [txt appendFormat:@"Character: %@ (Level %lu)   Location: %@\n",
         m.characterName.length ? m.characterName : @"(unknown)",
         (unsigned long)m.characterLevel,
         m.location.length ? m.location : @"(unknown)"];
        [txt appendFormat:@"Saved plugins: %lu   Save version: %lu (form %lu)\n",
         (unsigned long)m.pluginCount, (unsigned long)m.saveVersion, (unsigned long)m.formVersion];
    } else {
        [txt appendFormat:@"Format issue: %@\n", m.parseError ?: @"Unsupported or unreadable save"];
    }
    [txt appendFormat:@"SKSE sidecar: %@\n",
     m.hasMacBethSidecar ? [NSString stringWithFormat:@"Present (v%lu)", (unsigned long)m.sidecarVersion]
                         : (m.hasWindowsSkseSidecar ? @"None (Windows .skse present)" : @"None")];
    if (self.currentReport) {
        [txt appendFormat:@"Assessment: %@  —  %lu unique issue(s), %lu occurrence(s)  (%.0f ms)",
         FNVSaveStatusLabel(self.currentReport.overallStatus),
         (unsigned long)self.currentReport.uniqueIssuesCount,
         (unsigned long)self.currentReport.totalOccurrencesCount,
         self.currentReport.metrics.elapsedMs];
    }
    self.saveSummaryLabel.stringValue = txt;

    // Lazy screenshot decoding on background queue (only for selected save).
    NSURL *url = m.fileURL;
    if (url && m.screenshotWidth > 0 && m.screenshotHeight > 0) {
        __weak FNVSaveDiagnosticsWindow *weakSelf = self;
        dispatch_async(self.workQueue, ^{
            NSData *rgb = [FNVSaveDiagnostics readScreenshotRGBDataAtURL:url metadata:m];
            NSImage *img = nil;
            if (rgb.length == (NSUInteger)(m.screenshotWidth * m.screenshotHeight * 3)) {
                CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
                CGDataProviderRef prov = CGDataProviderCreateWithCFData((__bridge CFDataRef)rgb);
                CGImageRef cg = CGImageCreate((size_t)m.screenshotWidth, (size_t)m.screenshotHeight,
                                              8, 24, (size_t)m.screenshotWidth * 3, cs,
                                              kCGBitmapByteOrderDefault | kCGImageAlphaNone,
                                              prov, NULL, true, kCGRenderingIntentDefault);
                if (cg) {
                    img = [[NSImage alloc] initWithCGImage:cg size:NSMakeSize(m.screenshotWidth, m.screenshotHeight)];
                    CGImageRelease(cg);
                }
                CGDataProviderRelease(prov);
                CGColorSpaceRelease(cs);
            }
            dispatch_async(dispatch_get_main_queue(), ^{
                FNVSaveDiagnosticsWindow *s = weakSelf;
                if (s && !s.closed && s.selectedSave == m) {
                    s.screenshotView.image = img;
                }
            });
        });
    } else {
        self.screenshotView.image = nil;
    }
}

- (void)applyFilters {
    FNVSaveDiagnosticReport *rep = self.currentReport;
    if (!rep) {
        self.filteredIssues = @[];
        return;
    }
    NSString *q = self.searchField.stringValue.lowercaseString;
    NSString *sevSel = self.severityFilter.titleOfSelectedItem;
    NSString *catSel = self.categoryFilter.titleOfSelectedItem;
    BOOL actionable = (self.actionableOnlyCheck.state == NSControlStateValueOn);

    NSMutableArray<FNVSaveDiagnosticIssue *> *out = [NSMutableArray array];
    for (FNVSaveDiagnosticIssue *di in rep.issues) {
        if (actionable && di.severity == FNVSaveDiagnosticSeverityInfo) continue;
        if (sevSel.length && ![sevSel isEqualToString:@"All Severities"] &&
            ![FNVSaveSeverityLabel(di.severity) isEqualToString:sevSel]) continue;
        if (catSel.length && ![catSel isEqualToString:@"All Categories"] &&
            ![FNVSaveCategoryLabel(di.category) isEqualToString:catSel]) continue;
        if (q.length) {
            NSString *blob = [[NSString stringWithFormat:@"%@ %@ %@ %@ %@ %@",
                               di.title ?: @"", di.affectedPlugin ?: @"", di.affectedScript ?: @"",
                               di.affectedVariable ?: @"", di.affectedFunction ?: @"",
                               di.sourceProvider ?: @""] lowercaseString];
            if (![blob containsString:q]) continue;
        }
        [out addObject:di];
    }
    self.filteredIssues = out;
}

- (void)reloadAllResultTables {
    [self.overviewTable reloadData];
    [self.pluginsTable reloadData];
    [self.scriptsTable reloadData];
    [self.variablesTable reloadData];
    [self.stacksTable reloadData];
    [self.logsTable reloadData];

    FNVSaveSidecarReport *scr = self.currentReport.sidecarReport;
    if (scr) {
        NSMutableString *s = [NSMutableString string];
        [s appendFormat:@"Status: %@\n", scr.validationMessage ?: @""];
        if (scr.present && scr.valid) {
            [s appendFormat:@"Version: v%lu\nSaved plugins in sidecar: %lu\n",
             (unsigned long)scr.version, (unsigned long)scr.savedPluginCount];
            [s appendFormat:@"Registrations: menus=%lu keys=%lu controls=%lu mods=%lu\n",
             (unsigned long)scr.menuRegistrations, (unsigned long)scr.keyRegistrations,
             (unsigned long)scr.controlRegistrations, (unsigned long)scr.modEventRegistrations];
            [s appendFormat:@"Remapping: valid=%lu remapped=%lu dropped=%lu uncertain=%lu\n\n",
             (unsigned long)scr.registrationsValid, (unsigned long)scr.registrationsRemapped,
             (unsigned long)scr.registrationsDropped, (unsigned long)scr.registrationsUncertain];
            if (scr.pluginMap.count > 0) {
                [s appendString:@"Plugin Index Map:\n"];
                for (NSDictionary *p in scr.pluginMap) {
                    [s appendFormat:@"  0x%02X -> %@  [%@]  %@\n",
                     [p[@"savedIndex"] unsignedIntValue],
                     [p[@"currentIndex"] intValue] >= 0 ? [NSString stringWithFormat:@"0x%02X", [p[@"currentIndex"] unsignedIntValue]] : @"----",
                     p[@"status"], p[@"plugin"]];
                }
            }
        }
        self.skseTextView.string = s;
    } else {
        self.skseTextView.string = @"Analyze a save to view MacBeth SKSE sidecar diagnostics.";
    }
    [self updateDetailText];
}

- (void)updateDetailText {
    NSInteger row = self.overviewTable.selectedRow;
    if (row >= 0 && (NSUInteger)row < self.filteredIssues.count) {
        FNVSaveDiagnosticIssue *di = self.filteredIssues[(NSUInteger)row];
        NSMutableString *txt = [NSMutableString string];
        [txt appendFormat:@"[%@] [%@] %@\n", FNVSaveSeverityLabel(di.severity),
         FNVSaveConfidenceLabel(di.confidence), di.title ?: @""];
        [txt appendFormat:@"%@\n", di.explanation ?: @""];
        if (di.recommendedAction.length) {
            [txt appendFormat:@"\nRecommended action: %@\n", di.recommendedAction];
        }
        if (self.technicalDetailsCheck.state == NSControlStateValueOn) {
            [txt appendFormat:@"\nIssue ID: %@ | Occurrences: %lu | Provider: %@",
             di.issueId ?: @"", (unsigned long)di.occurrenceCount, di.sourceProvider ?: @"(none)"];
            if (di.technicalEvidence.length) {
                [txt appendFormat:@" | Evidence: %@", di.technicalEvidence];
            }
        }
        self.detailTextView.string = txt;
    } else {
        self.detailTextView.string = @"Select an issue in Overview to inspect its explanation and recommended action.";
    }
}

// ---- Button actions -----------------------------------------------------------------------

- (void)refreshClicked:(id)sender { (void)sender; [self reloadSaves]; }
- (void)analyzeClicked:(id)sender { (void)sender; [self analyzeSelectedSaveWithCompletion:nil]; }
- (void)cancelClicked:(id)sender { (void)sender; [self cancelAnalysis]; }
- (void)filtersChanged:(id)sender { (void)sender; [self applyFilters]; [self.overviewTable reloadData]; [self updateDetailText]; }

- (void)openSaveClicked:(id)sender {
    (void)sender;
    NSOpenPanel *panel = [NSOpenPanel openPanel];
    panel.allowedContentTypes = @[[UTType typeWithFilenameExtension:@"ess"]];
    panel.allowsMultipleSelection = NO;
    if ([panel runModal] == NSModalResponseOK && panel.URL) {
        [self selectSaveAtURL:panel.URL];
        [self analyzeSelectedSaveWithCompletion:nil];
    }
}

- (void)selectPrimaryLogClicked:(id)sender {
    (void)sender;
    NSOpenPanel *panel = [NSOpenPanel openPanel];
    panel.allowedContentTypes = @[[UTType typeWithFilenameExtension:@"log"], UTTypePlainText];
    if ([panel runModal] == NSModalResponseOK && panel.URL) {
        self.primaryLogURL = panel.URL;
        if (self.currentReport) {
            [FNVSaveDiagnostics correlateReport:self.currentReport
                              withPrimaryLogURL:self.primaryLogURL
                                secondaryLogURL:self.secondaryLogURL
                                          error:NULL];
            [self.logsTable reloadData];
        }
    }
}

- (void)selectSecondaryLogClicked:(id)sender {
    (void)sender;
    if (!self.primaryLogURL) return;
    NSOpenPanel *panel = [NSOpenPanel openPanel];
    panel.allowedContentTypes = @[[UTType typeWithFilenameExtension:@"log"], UTTypePlainText];
    if ([panel runModal] == NSModalResponseOK && panel.URL) {
        self.secondaryLogURL = panel.URL;
        if (self.currentReport) {
            [FNVSaveDiagnostics correlateReport:self.currentReport
                              withPrimaryLogURL:self.primaryLogURL
                                secondaryLogURL:self.secondaryLogURL
                                          error:NULL];
            [self.logsTable reloadData];
        }
    }
}

- (FNVSaveExportOptions *)exportOptions {
    FNVSaveExportOptions *opts = [[FNVSaveExportOptions alloc] init];
    opts.redactIdentifyingInfo = (self.redactCheck.state == NSControlStateValueOn);
    opts.includeTechnicalDetails = (self.technicalDetailsCheck.state == NSControlStateValueOn);
    return opts;
}

- (void)copyIssueClicked:(id)sender {
    (void)sender;
    [NSPasteboard.generalPasteboard clearContents];
    [NSPasteboard.generalPasteboard setString:self.detailTextView.string ?: @"" forType:NSPasteboardTypeString];
}

- (void)copyReportClicked:(id)sender {
    (void)sender;
    if (!self.currentReport) return;
    NSString *text = [FNVSaveDiagnostics formatTextReport:self.currentReport options:[self exportOptions]];
    [NSPasteboard.generalPasteboard clearContents];
    [NSPasteboard.generalPasteboard setString:text forType:NSPasteboardTypeString];
}

- (void)exportJSONClicked:(id)sender {
    (void)sender;
    if (!self.currentReport) return;
    NSSavePanel *panel = [NSSavePanel savePanel];
    panel.allowedContentTypes = @[UTTypeJSON];
    panel.nameFieldStringValue = @"skyrim-save-diagnostics.json";
    if ([panel runModal] == NSModalResponseOK && panel.URL) {
        NSData *data = [FNVSaveDiagnostics exportJSONReport:self.currentReport options:[self exportOptions] error:NULL];
        [data writeToURL:panel.URL atomically:YES];
    }
}

- (void)exportCSVClicked:(id)sender {
    (void)sender;
    if (!self.currentReport) return;
    NSSavePanel *panel = [NSSavePanel savePanel];
    panel.allowedContentTypes = @[UTTypeCommaSeparatedText];
    panel.nameFieldStringValue = @"skyrim-save-diagnostics.csv";
    if ([panel runModal] == NSModalResponseOK && panel.URL) {
        NSString *csv = [FNVSaveDiagnostics exportCSVReport:self.currentReport options:[self exportOptions]];
        [csv writeToURL:panel.URL atomically:YES encoding:NSUTF8StringEncoding error:NULL];
    }
}

- (void)closeClicked:(id)sender {
    (void)sender;
    [self closeDiagnostics];
    if (NSApp.modalWindow == self.window) [NSApp stopModal];
    [self.window close];
}

- (void)windowWillClose:(NSNotification *)notification {
    (void)notification;
    [self closeDiagnostics];
    if (NSApp.modalWindow == self.window) [NSApp stopModal];
}

// ---- NSTableViewDataSource / Delegate -----------------------------------------------------

- (NSInteger)numberOfRowsInTableView:(NSTableView *)tv {
    if (tv == self.savesTable) return (NSInteger)self.saves.count;
    if (tv == self.overviewTable) return (NSInteger)self.filteredIssues.count;
    if (tv == self.pluginsTable) return (NSInteger)self.currentReport.pluginComparisons.count;
    if (tv == self.scriptsTable) return (NSInteger)self.currentReport.scriptComparisons.count;
    if (tv == self.variablesTable) return (NSInteger)self.currentReport.variableComparisons.count;
    if (tv == self.stacksTable) return (NSInteger)self.currentReport.stackComparisons.count;
    if (tv == self.logsTable) return (NSInteger)self.currentReport.logEntries.count;
    return 0;
}

- (NSView *)tableView:(NSTableView *)tv viewForTableColumn:(NSTableColumn *)col row:(NSInteger)row {
    NSString *ident = col.identifier;
    NSTextField *tf = [tv makeViewWithIdentifier:ident owner:self];
    if (!tf) {
        tf = [NSTextField labelWithString:@""];
        tf.identifier = ident;
        tf.lineBreakMode = NSLineBreakByTruncatingTail;
        tf.font = [NSFont systemFontOfSize:11.5];
    }
    tf.textColor = NSColor.labelColor;

    if (tv == self.savesTable && (NSUInteger)row < self.saves.count) {
        FNVSaveMetadata *m = self.saves[(NSUInteger)row];
        if ([ident isEqualToString:@"filename"]) tf.stringValue = m.filename ?: @"";
        else if ([ident isEqualToString:@"char"]) tf.stringValue = m.characterName.length ? [NSString stringWithFormat:@"%@ (Lv %lu)", m.characterName, (unsigned long)m.characterLevel] : @"?";
        else tf.stringValue = m.hasMacBethSidecar ? [NSString stringWithFormat:@"v%lu", (unsigned long)m.sidecarVersion] : @"-";
    } else if (tv == self.overviewTable && (NSUInteger)row < self.filteredIssues.count) {
        FNVSaveDiagnosticIssue *di = self.filteredIssues[(NSUInteger)row];
        if ([ident isEqualToString:@"severity"]) {
            tf.stringValue = FNVSaveSeverityLabel(di.severity);
            tf.textColor = SDSeverityColor(di.severity);
        } else if ([ident isEqualToString:@"category"]) tf.stringValue = FNVSaveCategoryLabel(di.category);
        else if ([ident isEqualToString:@"title"]) tf.stringValue = di.title ?: @"";
        else if ([ident isEqualToString:@"confidence"]) tf.stringValue = FNVSaveConfidenceLabel(di.confidence);
        else if ([ident isEqualToString:@"provider"]) tf.stringValue = di.sourceProvider ?: @"";
        else tf.stringValue = [NSString stringWithFormat:@"%lu", (unsigned long)di.occurrenceCount];
    } else if (tv == self.pluginsTable && (NSUInteger)row < self.currentReport.pluginComparisons.count) {
        FNVSavePluginComparison *p = self.currentReport.pluginComparisons[(NSUInteger)row];
        if ([ident isEqualToString:@"status"]) { tf.stringValue = p.status ?: @""; tf.textColor = SDSeverityColor(p.severity); }
        else if ([ident isEqualToString:@"plugin"]) tf.stringValue = p.pluginName ?: @"";
        else if ([ident isEqualToString:@"savedIdx"]) tf.stringValue = p.savedIndex >= 0 ? [NSString stringWithFormat:@"%02lX", (long)p.savedIndex] : @"-";
        else if ([ident isEqualToString:@"curIdx"]) tf.stringValue = p.currentIndex >= 0 ? [NSString stringWithFormat:@"%02lX", (long)p.currentIndex] : @"-";
        else if ([ident isEqualToString:@"origin"]) tf.stringValue = p.origin ?: @"";
        else tf.stringValue = p.recommendation ?: @"";
    } else if (tv == self.scriptsTable && (NSUInteger)row < self.currentReport.scriptComparisons.count) {
        FNVSaveScriptComparison *s = self.currentReport.scriptComparisons[(NSUInteger)row];
        if ([ident isEqualToString:@"status"]) tf.stringValue = s.status ?: @"";
        else if ([ident isEqualToString:@"script"]) tf.stringValue = s.scriptClass ?: @"";
        else if ([ident isEqualToString:@"inst"]) tf.stringValue = [NSString stringWithFormat:@"%lu", (unsigned long)s.savedInstances];
        else if ([ident isEqualToString:@"provider"]) tf.stringValue = s.currentProvider ?: @"";
        else if ([ident isEqualToString:@"others"]) tf.stringValue = [s.otherProviders componentsJoinedByString:@", "] ?: @"";
        else tf.stringValue = s.parentClass ?: @"";
    } else if (tv == self.variablesTable && (NSUInteger)row < self.currentReport.variableComparisons.count) {
        FNVSaveVariableComparison *v = self.currentReport.variableComparisons[(NSUInteger)row];
        if ([ident isEqualToString:@"script"]) tf.stringValue = v.scriptClass ?: @"";
        else if ([ident isEqualToString:@"var"]) tf.stringValue = v.friendlyPropertyName ? [NSString stringWithFormat:@"%@ (%@)", v.friendlyPropertyName, v.variableName] : (v.variableName ?: @"");
        else if ([ident isEqualToString:@"savedType"]) tf.stringValue = v.savedType ?: @"";
        else if ([ident isEqualToString:@"curType"]) tf.stringValue = v.currentType ?: @"";
        else if ([ident isEqualToString:@"inst"]) tf.stringValue = [NSString stringWithFormat:@"%lu", (unsigned long)v.affectedInstances];
        else tf.stringValue = v.compatibility ?: @"";
    } else if (tv == self.stacksTable && (NSUInteger)row < self.currentReport.stackComparisons.count) {
        FNVSaveStackComparison *st = self.currentReport.stackComparisons[(NSUInteger)row];
        if ([ident isEqualToString:@"script"]) tf.stringValue = st.scriptClass ?: @"";
        else if ([ident isEqualToString:@"state"]) tf.stringValue = st.stateName ?: @"";
        else if ([ident isEqualToString:@"func"]) tf.stringValue = st.functionName ?: @"";
        else if ([ident isEqualToString:@"frames"]) tf.stringValue = [NSString stringWithFormat:@"%lu", (unsigned long)st.affectedFrames];
        else if ([ident isEqualToString:@"status"]) tf.stringValue = st.status ?: @"";
        else tf.stringValue = st.explanation ?: @"";
    } else if (tv == self.logsTable && (NSUInteger)row < self.currentReport.logEntries.count) {
        FNVSaveLogEntry *e = self.currentReport.logEntries[(NSUInteger)row];
        if ([ident isEqualToString:@"cat"]) tf.stringValue = e.category ?: @"";
        else if ([ident isEqualToString:@"script"]) tf.stringValue = e.script ?: @"";
        else if ([ident isEqualToString:@"member"]) tf.stringValue = e.variableOrFunction ?: @"";
        else if ([ident isEqualToString:@"count"]) tf.stringValue = [NSString stringWithFormat:@"%lu", (unsigned long)e.occurrences];
        else if ([ident isEqualToString:@"state"]) {
            switch (e.correlationState) {
            case FNVSaveLogCorrelationStatePredictedAndConfirmed: tf.stringValue = @"Static + Log"; break;
            case FNVSaveLogCorrelationStateResolvedInLaterLog:    tf.stringValue = @"Resolved"; break;
            case FNVSaveLogCorrelationStatePersistedInLaterLog:   tf.stringValue = @"Persisted"; break;
            default:                                              tf.stringValue = @"Log Only"; break;
            }
        } else tf.stringValue = e.normalizedMessage ?: @"";
    }
    return tf;
}

- (void)tableViewSelectionDidChange:(NSNotification *)notification {
    NSTableView *tv = notification.object;
    if (tv == self.savesTable) {
        NSInteger r = self.savesTable.selectedRow;
        if (r >= 0 && (NSUInteger)r < self.saves.count) {
            [self cancelAnalysis];
            self.selectedSave = self.saves[(NSUInteger)r];
            self.currentReport = nil;
            self.filteredIssues = @[];
            [self updateSaveHeaderUI];
            [self reloadAllResultTables];
        }
    } else if (tv == self.overviewTable) {
        [self updateDetailText];
    }
}

@end
