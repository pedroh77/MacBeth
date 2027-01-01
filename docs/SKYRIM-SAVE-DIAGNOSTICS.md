# Skyrim Save Compatibility Diagnostics

MacBeth includes a **native, strictly read-only** save compatibility diagnostic tool integrated into the Skyrim Mod Manager (`macos/FNVSaveDiagnostics.{h,m}`, `macos/FNVSaveDiagnosticsWindow.{h,m}`, `upstream/recomp/host/skyrim_{bsa,pex,save_reader}.{h,c}`, `upstream/recomp/host/skse_sidecar_format.h`).

> **Read-only guarantee:** Save Diagnostics never modifies, cleans, repairs, rewrites, or deletes `.ess` save files, `.macbeth-skse` sidecars, `Skyrim.ini`, mod profiles, plugins, or installed mod directories. It does not suppress Papyrus warnings or alter the Papyrus VM.

## Opening Save Diagnostics

1. Launch the Skyrim Mod Manager (**Mods…** from the Skyrim launcher).
2. Click **Save Diagnostics…** in the bottom bar (visible for Skyrim only).
3. Select a discovered save from the list—or click **Open Save…** to inspect any `.ess` file outside the active save directory—and click **Analyze Selected**.

## Supported Versions & Formats

- **Game:** The Elder Scrolls V: Skyrim Classic / Legendary Edition (`1.9.32.0.8`).
- **Save format:** `TESV_SAVEGAME` version `9` (form version `74`). Skyrim Special Edition / Anniversary Edition (`version 12`) saves are explicitly detected and reported as **Unsupported format**.
- **SKSE sidecars:** Native MacBeth `.macbeth-skse` version `1` and version `2`. Windows `.skse` co-saves are detected and flagged as informational because they are not interchangeable with MacBeth's native sidecar format.
- **Archives & scripts:** Skyrim Classic BSA (`v103` / `v104`, compressed and uncompressed) and compiled Papyrus PEX (`0xFA57C0DE`).

## Mod Compatibility vs. Save Compatibility

- **Mod compatibility** (`skse_compat.c`) checks whether a mod's compiled `.pex` scripts call SKSE native functions implemented by MacBeth's runtime. A mod can be **Ready** with `0` missing native functions while still causing warnings when loaded onto an *older existing save*.
- **Save compatibility** (this tool) compares the plugins, Papyrus script types, variables, active execution stacks, and SKSE registrations recorded *inside a specific save* against your currently selected profile.

## Unique Issues vs. Affected Occurrences

Repeated findings are grouped to avoid inflating counts:
- **Unique issues:** distinct problems (e.g. `1` missing script class `AUAFollowerAliasScript`, or `1` missing stack function `CritterSpawn..OnLoad`).
- **Occurrences / affected instances / frames:** total saved references, instances, or stack frames impacted by that issue (e.g. `25` references to `AUAFollowerAliasScript`, `12` stack frames in `CritterSpawn..OnLoad`).

## Severity Levels

| Severity | Meaning |
|---|---|
| **Critical** | Unreadable/truncated essential save structures, missing `Skyrim.esm`, missing required official DLC, or missing master dependencies. |
| **High** | Missing script definitions with active saved instances/stacks, missing regular plugins, unresolvable active stacks, corrupted PEX, inheritance cycles, or malformed MacBeth SKSE sidecars. |
| **Warning** | Removed script variables, changed variable types (e.g. narrowing `ObjectReference -> Actor`), removed functions referenced by saved stacks, probable bytecode version differences, or SKSE registrations that would be dropped. |
| **Info** | Newly added plugins, reordered plugins (name-based remapping available), vanilla saves without a `.macbeth-skse` sidecar, or Windows `.skse` co-save notices. |

## How Script Providers Are Resolved

Save Diagnostics resolves assets using the exact effective precedence of MacBeth's VFS:
1. Official BSAs from `Skyrim.ini` (`sResourceArchiveList` / `sResourceArchiveList2`).
2. Active plugin-associated BSAs in enabled plugin load order.
3. Loose `Scripts/*.pex` files (always outrank BSAs): `Data/Scripts/` < verified MacBeth SKSE 1.7.3 scripts (only when SKSE mode is enabled and passes manifest verification) < enabled mods (ascending priority) < `overwrite/Scripts/`.

Hidden `.mohidden` files and disabled mods never count as active providers. When a script is missing from the active profile, inactive/disabled/hidden sources are checked lazily so diagnostics can accurately report `"Disabled mod: …"` or `"Hidden (.mohidden) in …"`.

## Correlating a Papyrus Log

In the **Logs** tab, click **Select Papyrus Log…** (and optionally **Compare Reload Log…** to compare against a later resave/reload log). Save Diagnostics never enables Papyrus logging or modifies `Skyrim.ini` automatically.

Observed categories recognized include:
- `Unable to get type <SCRIPT> referenced by the save game.`
- `Could not find type <SCRIPT> in the type table in save`
- `Variable <VAR> on script <SCRIPT> loaded from save not found within the actual object.`
- `Type of variable <VAR> on script <SCRIPT> ... doesn't match the type loaded in the actual object.`
- `Function <SCRIPT>.<STATE>.<FUNC> in stack frame <N> in stack <ID> ...`
- Property initialization, script binding, runtime type assignment, missing native function errors, and unrecognized warnings/errors (never silently discarded).

Stack IDs (`in stack <N>`) and timestamps are normalized for grouping while keeping the original line available.

## Interpreting Common Warnings (USLEEP Troubleshooting Example)

When loading an existing Skyrim LE save with **Unofficial Skyrim Legendary Edition Patch 3.0.16** enabled:
- **27 missing script types (119 runtime warnings: 27 unable-to-get-type + 92 could-not-find-type):** Present identically *both with and without USLEEP enabled*. These come from previously removed scripted mods, not USLEEP—disabling USLEEP is **not** recommended.
- **52 removed variables & 15 `ObjectReference -> Actor` type changes:** Introduced by USLEEP script replacements. Papyrus skips these values on load; after resaving and reloading in a disposable test run, all `67` warnings disappeared (`0` on reload). *Note: resaving does not universally resolve script incompatibilities.*
- **12 `CritterSpawn..OnLoad` stack warnings:** USLEEP removed `OnLoad` from `CritterSpawn.pex`, while the save retains 12 active/suspended frames executing it. Skyrim continues running the embedded bytecode saved inside the `.ess`, so those warnings can persist across resaves.

## Exporting Reports

Click **Copy Issue**, **Copy Report**, **Export JSON…**, or **Export CSV…**:
- **JSON** uses `schemaVersion: 1` and includes summary counts, metrics, and structured issues.
- **CSV** uses RFC 4180 escaping and prefixes leading `=`, `+`, `-`, `@`, tab, or CR characters with `'` to prevent spreadsheet formula execution.
- Check **Omit character & paths in exports** to redact character names, save filenames, profile names, and provider paths before sharing.

## Safely Testing an Alternative Profile

Use **Profiles → Clone Current Profile…** and **Profile Settings → Profile-specific Save Games** in the Mod Manager to test plugin or mod changes without affecting your main save slot or profile.

## Known Limitations of Static Analysis

- **Optional trailing Papyrus subsections** (FunctionMessages, SuspendedStacks, QueuedUnbinds, WaitingTimers, EventRegistrations) are not fully decoded; only ActiveScriptData stacks (`[9]`) are inspected.
- **Canonical bytecode hash comparison** between big-endian PEX files and little-endian ESS StackFrame `FunctionData` can occasionally report `Modified Bytecode` (confidence: `Probable`) on unchanged vanilla scripts if compiler-emitted operand encodings differ.
- **Absence of detected issues** does not guarantee that every installed mod will behave correctly at runtime.
- **Do not blindly clean saves:** removing unattached instances or terminating suspended stacks is intentionally out of scope and is never recommended as a universal fix.
