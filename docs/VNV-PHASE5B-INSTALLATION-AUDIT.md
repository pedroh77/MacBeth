# Viva New Vegas Phase 5B — clean Wabbajack installation audit (2026-12-24)

This report covers the clean-install validation of the Viva New Vegas 11.8.26 Wabbajack
package after Phase 5A was published. Phase 5B implementation changes remain **uncommitted**;
this document records the clean-install results, skipped-component audit, compatibility fixes
found and fixed during live testing, and the remaining functional gaps. It does **not** claim
that all Viva New Vegas gameplay or every Windows DLL behavior has been validated.

## Published Phase 5A baseline

Phase 5A was committed and pushed before any Phase 5B changes were made:

| Repository | Branch | Commit | Message |
| --- | --- | --- | --- |
| `MacBeth` | `origin/main` | `f791c538c10364abd22ded12071645272ab974c0` | `vnv phase5a: integrate native rendering support and validate Base and Extended` |
| `upstream/fme` | `origin/macbeth` | `d28e04353093e461dfc046161bf995231869d62f` | `vnv phase5a: implement native depth resolve, terrain lighting and soft particles` |

`git ls-remote` verified both remote refs, and the MacBeth gitlink points at
`d28e04353093e461dfc046161bf995231869d62f`. All Phase 5B work below is in the working tree
and has not been committed or pushed.

## Package, environment and scope

* **Package:** `/Users/pedro/Library/Application Support/MacBeth/Downloads/FalloutNV/S4fFrzk98TE=.wabbajack`
  — `Viva New Vegas` 11.8.26 by ModdingLinked, 17,630 manifest directives, 153 package sources
  (147 non-game archives plus six game files).
* **Disposable environments:** `build/vnv5b/base` and `build/vnv5b/extended` (gitignored),
  each with its own app copy, isolated `HOME`/`CFFIXED_USER_HOME`, `FNV_ROOT`, `FNV_USER_DIR`,
  `TMPDIR`, and `FNV_MTLD3D_LOG_DIR`. No real app, profile, INI, download or save was edited.
* **Game app:** production-equivalent build from the Phase 5A tree with cache key
  `89e7020487e8`; the final Phase 5B FME fixes were built incrementally into
  `build/vnv5b/build-v2/Fallout New Vegas.app` and copied into the disposable app copies before
  the final live checks. The final working tree therefore includes the fixes described below.
* **Installer scope:** clean installs were driven through the shared production Objective-C
  backend using `tests/vnv_install_driver.m` (compiled and launched by
  `tests/vnv_install_driver.py`): `FNVWabbajack inspectPackage`/open list, compatible queue
  creation, `FNVWabbajackInstall` `prepareProfile`/`stageINIsAtURL`, `FNVProfileCommitWabbajack`,
  `FNVProfileActivate`, and `FNVProfileLoadModlist`. This is the same backend used by the AppKit
  Wabbajack window's Create Profile path, **not** a Python reimplementation of the installer.
  It did not click through the interactive WKWebView/AppKit wizard; that UI shares these backend
  calls (`macos/FNVWabbajackWindow.m`, `macos/FNVModManager.m`).
* **No real-profile migration:** saves and INIs stayed inside each disposable environment;
  the VFS reported `saves_iso=1` and `ini_iso=1` for both active profiles.

## Clean installation results

Reports are in `build/vnv5b/{base,extended}/reports/install.json` and were checked independently
by `build/vnv5b/reports/verify_profiles.py` (`verify-profiles.json`).

| Result | Base | Extended |
| --- | ---: | ---: |
| Package profile | `Viva New Vegas` | `Viva New Vegas Extended` |
| Installed mods | 46 | 123 |
| Enabled mods installed | 46 | 123 |
| Enabled mods upstream | 64 | 143 |
| Staged files | 8,455 | 15,644 |
| Staged bytes | 3,392,372,485 | 8,308,085,762 |
| Plugins in profile / live | 22 / 22 | 43 / 43 |
| Package archives verified | 147 / 147 | 147 / 147 |
| Game files verified | 6 | 6 |
| Unverified package sources | 0 | 0 |
| Skipped enabled mods | 18 | 20 |
| Mixed mods with selective import | 15 | 22 |
| Upstream-disabled mods (not installed) | 4 | 4 |
| Plugins with no staged/game file | 0 | 0 |
| Profile INI files | `fallout.ini`, `falloutcustom.ini` | `fallout.ini`, `falloutcustom.ini` |
| Active profile reload | pass | pass |

Independent file and priority verification passed on both profiles:

* Base: 8,455/8,455 files hash-verified, 0 missing, 0 extra, 0 hash mismatches; 7,417 winning
  paths with 0 winner mismatches; mod order exactly matched upstream; 22/22 plugin order and
  live `plugins.txt` order matched; `FalloutCustom.ini` byte-exact; `fallout.ini` preserved all
  upstream keys (0 changed, 0 missing); the launcher created `FalloutPrefs.ini` from the seed.
* Extended: 15,644/15,644 files hash-verified, 0 missing, 0 extra, 0 hash mismatches; 13,536
  winning paths with 0 winner mismatches; mod order exactly matched upstream; 43/43 plugin
  order and live `plugins.txt` order matched; `FalloutCustom.ini` byte-exact; `fallout.ini`
  preserved all upstream keys (0 changed, 0 missing); `FalloutPrefs.ini` was created.

Startup with no manual `MacBethVNV.ini` confirmed the profiles were picked up from the clean
install and the Phase 5A/5B render defaults followed the staged profile:

* Base: `[modmgr] ... profile=Viva New Vegas mods=46 plugins=22 loose_newer=1 saves_iso=1 ini_iso=1`;
  252 loose shaders in default mode; `native phase3: shader loader 1, LODFlickerFix 1, unsafe
  shaders 0, local map res 0, 3rd-person aim 100, LOD specular 0, hNVSE regions 1, moonlight
  phase 0`; `native phase5: DepthResolve=1, VanillaPlusTerrain=1, VanillaPlusParticles=0`.
* Extended: `[modmgr] ... profile=Viva New Vegas Extended mods=123 plugins=43 loose_newer=1
  saves_iso=1 ini_iso=1`; 268 loose shaders in default mode; `native phase3: ... LODFlickerFix 1,
  local map res 512, ... moonlight phase 1`; `native phase5: DepthResolve=1,
  VanillaPlusTerrain=1, VanillaPlusParticles=1`.

## Skipped-component audit

`build/vnv5b/reports/skipped_audit.py` resolved every package directive against the staged
profiles and classified each omitted component. Full per-item reasons, skipped file lists,
native replacement notes, and recommended actions are in
`build/vnv5b/reports/skipped-audit.json`. Categories used in that audit:

* **A** — Windows-only/binary-only mod whose VNV-relevant behavior is covered by MacBeth/FME/host
  runtime or is not applicable to the arm64 host.
* **B** — mixed mod where compatible data files were imported and the primary VNV behavior is
  provided natively or the remaining files are intentionally data-only/inapplicable.
* **C** — mixed or skipped extender/plugin with partial native coverage; remaining command, patch
  or feature gaps are tracked explicitly.
* **D** — missing required dependency or unclassified critical gap (none found in either profile).
* **E** — empty/no-op upstream mod, Windows packaging/tool/manual-install payload, or otherwise
  intentionally inapplicable.
* **F** — functional gap: the Windows DLL/plugin behavior is not implemented natively and the
  user-visible feature remains missing or unverified.
* **G** — upstream-disabled mod that the package intentionally did not enable; not installed by
  design and not counted as an installation failure.

| Category | Base | Extended |
| --- | ---: | ---: |
| A | 12 | 12 |
| B | 8 | 11 |
| C | 7 | 7 |
| D | 0 | 0 |
| E | 5 | 5 |
| F | 4 | 10 |
| G | 4 | 4 |
| **Total audited items** | **40** | **49** |

Base audited 18 skipped enabled mods, 15 mixed-import mods, four upstream-disabled mods, and
three package tool/manual payload categories; 27 files were omitted from skipped mods and 386
excluded files remained in mixed mods. Extended audited 20 skipped enabled mods, 22 mixed-import
mods, four upstream-disabled mods, and the same three package tool categories; 29 files were
omitted from skipped mods and 431 from mixed mods.

Category F gaps are:

* **Base:** `Console Paste`, `Climate Control NVSE`, `Viewmodel Shading Fix - NVSE`,
  `Cell Offset Generator - NVSE`.
* **Extended:** all Base gaps plus `High Resolution Screens`, `High Resolution Water Fog`,
  `Better Caravan`, `MoonlightNVSE`, `DiaMoveNVSE Patched`, and `Cloud Upgrade`.

Notable Category C partial gaps include remaining ShowOff/LOD Fixes/itr/JIP LN/JohnnyGuitar/kNVSE/
Stewie Tweaks commands and switches. Category B includes the Phase 5A native providers (Depth
Resolve, Vanilla Plus Terrain, Vanilla Plus Particles, LOD Flicker Fix), the data-only MCM
import, High Res Local Maps, and other mixed imports whose compatible data is installed while
the Windows DLL is skipped.

## Phase 5B installer/profile changes (uncommitted)

The clean-install work is backed by code in the working tree:

* **`macos/FNVWabbajackProfile.h/.m` (new)** — shared profile commit, activation, plugin-name
  synchronization and persistence reload helpers. `FNVProfileCommitWabbajack` validates the plan,
  preserves upstream mod priority and plugin order, stages profile INIs, reuses deterministic
  shared mod folders, rejects duplicate or invalid profile names before moving files, and rolls
  back newly moved folders if publishing fails. `FNVProfileActivate` updates active profile
  state and synchronizes live plugins. `FNVProfileLoadModlist` re-reads the persisted profile.
* **`macos/FNVModManager.m`** — delegates Wabbajack commit/activation paths and profile file
  location helpers to the shared profile backend; VFS uses the active profile's plugin snapshot.
* **`macos/FNVWabbajackInstall.h/.m`** — filters MO2 metadata/profile INIs (`savepath.ini`,
  `settings.ini`, `initweaks.ini`, etc.) and zero-byte templates; reports upstream-disabled
  mods separately; reports plugins with no staged or game file; shares mixed-mod skipped/note
  information; marks MCM and itr as data-only with explicit native notes; expands native notes
  for skipped Windows DLLs (including Climate Control, Viewmodel Shading Fix, Console Paste,
  High Resolution Screens/Water Fog, Better Caravan, DiaMoveNVSE, Cloud Upgrade, MoonlightNVSE,
  MCM, itr, UOF/UIO, JIP LN, JohnnyGuitar, kNVSE, hNVSE, Stewie Tweaks, ShowOff, Third Person
  Aim Fix, Engine Optimizations, Cell Offset Generator and the other standalone fixes).

Review notes: the available native notes are populated in the working-tree implementation; the
clean reports above predate the final note additions for some skipped DLLs (JIP LN, kNVSE,
hNVSE, Stewie Tweaks, Engine Optimizations, Third Person Aim Fix and Cell Offset Generator),
while observed data-only notes and counts are present. The installed files and hash checks are
unaffected.

* **`macos/FNVWabbajackWindow.m`** — review dialog now shows staged mod count, skipped count,
  upstream-disabled count, missing plugin list, and per-mod data-only/native notes.
* **`tools/build.py`** — includes `FNVWabbajackProfile.m` in the FNV Objective-C sources.
* **`tests/vnv_install_driver.m` / `tests/vnv_install_driver.py` (new)** — optional real-package
  integration driver that compiles the production Objective-C backend and exposes `install` and
  `verify` modes. It was used for the clean installs above; synthetic tests remain offline.
* **`tests/modlist_io_test.m/.py`** — adds a synthetic profile backend fixture covering reverse
  MO2 priority, disabled-mod reporting, metadata INI filtering, duplicate/invalid name rejection,
  rollback, deterministic folder reuse, activation/persistence reload and missing plugins.
  `tests/modlist_io_test.py` passes 220 checks with 0 failures.

Documentation and tests that live only in `docs/` are committed separately; Phase 5B application
code remains uncommitted.

## Runtime bugs found during Phase 5B live checks and fixed (uncommitted)

1. **CompileScript file-script arguments became null.** In `upstream/fme/fme_expr.c`,
   `form_or_lambda()` resolved `0xFE` lambdas but sent `0xFD` file-script ids through
   `fx->lookup_form()`, which returns 0. Passing `(CompileScript "...")` to commands such as
   `SetOnMenuOpenEventHandler` therefore produced a null argument; handlers like MCM Extender's
   `OnPauseMenuOpen` were never registered. `form_or_lambda()` now resolves `0xFD` ids through
   `file_script()`. Affected handlers (`Pip-Boy UI Tweaks`, MCM Extender, UII, Sleep Wait Hardcore
   Needs, B42, etc.) now register and fire.
2. **Menu-open event ran before the menu tile tree was attached.** Hook `0x7079a8` fires while the
   engine constructs the menu object; MCM Extender's `OnPauseMenuOpen` queried `StartMenu` tiles
   and received `-999` (truthy in `if eval GetUIFloatAlt`), causing an early return.
   `fme_ev_menu_open()` now queues the event for the next frame hook so handlers see the opened
   menu tree. Menu-close dispatch remains synchronous.
3. **MCM Extender translation INIs were blocked by the cached-INI path guard.** Its translation
   reads use `..\MCM\Translations\<mod>.ini` relative to `Data/Config`; `cached_setting()` only
   allowed `../NVSE/Plugins/`. It now also permits a single leaf `.ini` under
   `../MCM/Translations/` while rejecting `..` traversal and non-`.ini` leaves. All nine Extended
   MCM sidebar entries now display translated names instead of `$modName`/`$modDisplayName`.
4. **LOD Flicker Fix policy follows the staged pack.** `fme_early_render_config_init()` enables
   native `LODFlickerFix` by default when the staged reverse-Z pack marker
   `Shaders/Loose/GRASS2000.vso` is present; explicit `[Fixes] LODFlickerFix=0` opts out and
   profiles without the pack stay in the engine's original Forward-Z convention. Clean Base and
   Extended installs therefore run Reverse-Z without a manual `MacBethVNV.ini`.

Deterministic coverage added in `tests/fme_vnv_test.c` and
`tests/fme_compat_bridge_test.py`: FD file-script resolution, deferred menu-open queueing,
allowed MCM translation path with traversal rejection, LOD auto-detect/opt-out, and the existing
Phase 5A render/provider suites. `tests/fme_compat_bridge_test.py` passes; it compiles FME
objects with `-DTEST_VNV` so the test-only resolution helpers are available.

## Live validation on clean installations

Evidence logs are under `build/vnv5b/{base,extended}/logs/` (`final-*.log`, `clean-*.log`,
`gpstart-setup.log`, MCM logs); MCM screenshots are in
`build/vnv5b/extended/reports/screenshots/`.

### Gameplay and profile behavior

Core clean-profile checks passed on the Phase 5B app prior to the late MCM fixes, and the final
build was rerun for the gameplay matrix:

* Base final build: `verify` (HUD/Pip-Boy/inventory/quest/combat/ISControl exercise),
  `verify-combat` (240→234 rounds, 1 casing), `verify-clip` (2 rounds/2 casings, clock advanced),
  `verify-vats` (menus `1059 → 1056 → 0`, mode 2), `verify-roundtrip` (`GPCombat` restored caps,
  quest stage, equipped weapon and HUD). No trap/R6025/missing command markers.
* Extended final build: `verify` (HUD/Pip-Boy/inventory/quest/combat/ISControl exercise;
  passed on retry after an initial no-damage run), `verify-combat` (240→234 rounds, 2 casings),
  `verify-clip` (2 rounds/2 casings, clock advanced), `verify-vats` (menus `1059 → 1056 → 0`,
  modes `1 → 2 → 0`), `verify-roundtrip` (`GPCombat` restored caps, quest stage, equipped weapon
  and HUD). No trap/R6025/missing-command markers.
* New game flow in clean Base: main menu → New/confirm → intro → Doc Mitchell wake → name entry
  → Reflectron appearance/confirmation → gameplay autosave. The profile generated
  `autosave.fos` (2,645,293 bytes) and matching `autosave.fme` (32,541 bytes); player position
  `(2257.04, 2318.22, 7360.00)`, day 5.27, level 1, SPECIAL 5s. Extended new-game automation was
  not completed (its main-menu timing differed under the larger load order); Extended was
  validated by loading the clean-install `GPStart` save created through the production flow.

### Rendering, lighting, particles and depth (clean profiles)

The Phase 5A replay matrix was repeated on the clean installations using separate Base and
Extended app copies and the clean `GPStart` saves; final-build reruns of all render, lighting
and depth configurations passed.

| Replay | Base Forward-Z | Base Reverse-Z | Extended Forward-Z | Extended Reverse-Z |
| --- | ---: | ---: | ---: | ---: |
| Loose shaders loaded | 37 | 252 | 73 | 268 |
| Flamer fuel (200→) | 143 | 143 | 164 | 164 |
| RESZ 4× driver transfer | pass | pass | pass | pass |
| `verify-render` | pass | pass | pass | pass |

All four standard render replays passed `verify-render`, including positions, exterior/interior
state, shader names/counts and SceneFX depth convention. The Extended Reverse-Z replay also
passed `--require-particle-trace` and the Flamer recording check: 11 setups, 5 updates, 2 lock
formats, 3 packing paths, peak warm pixels 1,615, peak near-white pixels 2 of 14,400. The
recorded video was deleted after verification to conserve disk.

All four night-lighting replay combinations passed `verify-lighting`: 22 AddPass traces, 41
native landscape updates (Extended Reverse-Z 42), `max_points=6`, `max_lights=7`, pass 560
fallback to the original path, expected terrain/particle shader counts, and RESZ transfer. All four focused depth replays
passed `verify-depth` with eight ISDOF samples, correct Forward/Reverse-Z c2 tuples, underwater
0→1→0 and first-alpha 1→0→1 transitions, and RESZ transfers.

These replays verify the clean-install render configuration and replay invariants; they are not
a per-pixel Windows visual match or a long-session stability test.

### MCM, ISControl, movement and other mod-specific checks

* **MCM (Extended only):** MCM 1.5 + MCM Extender 1.6.3 loaded eight JSON mod menus plus Just
  Mods. The pause menu showed **Mod Configuration**; the MCM list showed all nine translated
  entries: Just Mods, Agua Fria, B42 Inertia, Enhanced Movement, Extra Goodies, Goodies, Into
  the Rough - NVSE, Pip-Boy UI Tweaks, and Sunshine On My Shoulders. Just Mods settings opened
  and rendered checkboxes. Toggling "Enable Dynamic Crosshair" wrote `JDCEnabled=0` to the
  disposable profile's `overwrite/Config/JustMods.ini`; after a fresh process, the checkbox was
  still unchecked, demonstrating persisted MCM settings. The Enhanced Movement JSON menu opened
  and displayed its submenus (Animations, Dia-Move, Sprint – Main & Sounds, Sprint – Gameplay,
  Sprint – Resource Usage, Sneak & Prone, Leaning). Not every checkbox in every MCM submenu was
  toggled.
* **ISControl / weapon handling:** the gameplay exercise verified the HUD component and
  first-person scale/aim behavior (`IsComponentLoaded "HUDMainMenu/ISControl"`, `IsControlPressed`,
  `GetPCUsingIronSights`, `GetNifBlockScale`), menus 1002/1023/1013, and combat/ammunition use;
  full pixel alignment of iron sights was not measured.
* **Other Extended mods:** startup/load logs compiled the script runner files including
  `ln_Bad Touch.txt`, `gr_AguaFria.txt`, B42 scripts, `UII`, `PipBoyUITweaks`, `SleepWaitHardcoreNeeds`,
  `MCMExtender`, and the weather/rain plugins loaded. Strong functional claims for Bad Touch
  contact effects, Enhanced Movement movement modes, CC Rain weather transitions, dialogue
  branches/quest completion, crafting, or Caravan gameplay are **not** made: those require
  deeper interactive scenarios and were not fully exercised in this pass.

## Deterministic validation run after the Phase 5B changes

* `python3 tests/fme_compat_bridge_test.py` — pass (including new file-script/menu-event/MCM
  translation/LOD tests and Phase 5A suites).
* `python3 tests/emit_hooks_test.py` — pass.
* `python3 tests/tickfix_discover_test.py` — pass.
* `python3 tests/heap_diagnostics_test.py` — pass.
* `python3 tests/vnv_particle_trace_test.py` — pass.
* `python3 tests/modlist_io_test.py` — 220 checks, 0 failures.
* `python3 tools/build.py host-check --game fnv` — pass, 71 public host sources compiled.
* `uv run tools/vnv_audit.py --check-render` — 153/153 sources; Base default/lod-disabled/
  no-depth/no-terrain/particles-disabled/particles-requested-no-depth/reverse-z/diagnostic and
  Extended equivalents all pass (new LOD auto-default expectations included).
* `git diff --check` and `git -C upstream/fme diff --check` — clean.

## Reproduction commands

Install and verify a clean profile with disposable paths (do the same for `"Viva New Vegas
Extended"` and the `extended` tree):

```sh
python3 tests/vnv_install_driver.py install \
  --package "$HOME/Library/Application Support/MacBeth/Downloads/FalloutNV/S4fFrzk98TE=.wabbajack" \
  --profile "Viva New Vegas" \
  --game-data "$PWD/build/vnv5b/base/app/Fallout New Vegas.app/Contents/Resources/GameData/Data" \
  --game-root "$PWD/build/vnv5b/base/app/Fallout New Vegas.app/Contents/Resources/GameData" \
  --storage "$PWD/build/vnv5b/base/home/Library/Application Support/MacBeth/Mods/FalloutNV" \
  --user-dir "$PWD/build/vnv5b/base/user" \
  --profile-name "Viva New Vegas" \
  --report "$PWD/build/vnv5b/base/reports/install.json" \
  --downloads "$PWD/build/vnv5b/inputs/downloads"

python3 tests/vnv_install_driver.py verify \
  --game-root "$PWD/build/vnv5b/base/app/Fallout New Vegas.app/Contents/Resources/GameData" \
  --storage "$PWD/build/vnv5b/base/home/Library/Application Support/MacBeth/Mods/FalloutNV" \
  --user-dir "$PWD/build/vnv5b/base/user" \
  --profile-name "Viva New Vegas" \
  --report "$PWD/build/vnv5b/base/reports/verify-install.json"
```

Independent verification and skipped audit:

```sh
uv run --with xxhash python3 build/vnv5b/reports/verify_profiles.py
uv run --with xxhash python3 build/vnv5b/reports/skipped_audit.py
```

Replay checks use `python3 tests/vnv_gameplay.py prepare <dir>`, the generated autorun/input
files and the isolated `HOME`/`CFFIXED_USER_HOME`/`FNV_ROOT`/`FNV_USER_DIR` variables with
`FNV_HEADLESS=1 FNV_SKIP_LAUNCHER=1 FNV_SCRIPT_EXT=1 FNV_STEAM_DISABLE=1`. Standard commands
are `python3 tests/vnv_gameplay.py verify|verify-combat|verify-clip|verify-vats|verify-roundtrip|verify-render|verify-lighting|verify-depth <log>`
with `--extended`, `--reverse-z`, `--mtld3d-log`, `--require-particle-trace` and `--recording`
as applicable. Use `LODFlickerFix=0` in `.../GameData/Data/Config/MacBethVNV.ini` for Forward-Z
and remove that file for the profile default Reverse-Z. Keep game processes sequential and only
run against the disposable clones.

## Remaining work / limits

Phase 5B installation is complete for Base and Extended, and the clean profiles launch, load
saves, render, fight, persist state and open the Extended MCM. Full functional compatibility is
still open: Category F gaps above, remaining Category C partial parity, deep interactive testing
of dialogue/quests/crafting/Caravan/Bad Touch/Enhanced Movement/CC Rain, a genuine new-game
pass on Extended, and any behavior that exists only in skipped Windows DLLs. Phase 5B code and
FME changes remain uncommitted by design; documentation is committed separately.
