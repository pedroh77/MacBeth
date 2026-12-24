# Handoff — Viva New Vegas Phase 5B (2026-12-24)

## Repository / publication state

* Published Phase 5A baseline (verified on remotes):
  * MacBeth `main` = `f791c538c10364abd22ded12071645272ab974c0` (`vnv phase5a: integrate native rendering support and validate Base and Extended`).
  * upstream/fme `macbeth` = `d28e04353093e461dfc046161bf995231869d62f` (`vnv phase5a: implement native depth resolve, terrain lighting and soft particles`); MacBeth gitlink matches.
* Phase 5B **code is uncommitted in the working tree by design**. Do not commit or push it until explicitly authorized.
* Documentation is committed separately under `docs/` (`docs/VNV-PHASE5B-INSTALLATION-AUDIT.md`, this handoff, and the Phase 5B pointer in `docs/VNV-AUDIT.md`).
* Do not touch the real app, real profiles or real saves. All Phase 5B work stayed under the
  gitignored `build/vnv5b/` tree.

## Uncommitted working-tree files

Main MacBeth repository:

* Modified: `macos/FNVModManager.m`, `macos/FNVWabbajackInstall.h`, `macos/FNVWabbajackInstall.m`,
  `macos/FNVWabbajackWindow.m`, `tests/fme_compat_bridge_test.py`, `tests/fme_vnv_test.c`,
  `tests/modlist_io_test.m`, `tests/modlist_io_test.py`, `tools/build.py`, `tools/vnv_audit.py`.
* New: `macos/FNVWabbajackProfile.h`, `macos/FNVWabbajackProfile.m`,
  `tests/vnv_install_driver.m`, `tests/vnv_install_driver.py`.
* Submodule `upstream/fme` dirty (uncommitted): `fme_expr.c` and `fme_jip.c`:
  * LOD Flicker Fix auto-default from staged `GRASS2000.vso` marker, with `LODFlickerFix=0` opt-out.
  * `form_or_lambda()` resolves `0xFD` `CompileScript` file-script ids for form/reference arguments.
  * Menu-open event queued to the next frame so handlers see the attached menu tile tree.
  * Cached-INI allow-list permits read-only `../MCM/Translations/<leaf>.ini` (traversal blocked).
  * Test hook helpers under `TEST_VNV` for deterministic FD resolution.
* Phase 5B code must remain uncommitted.

## Clean installations (production backend)

Package: `S4fFrzk98TE=.wabbajack`, Viva New Vegas 11.8.26, 17,630 directives, 153 package sources.

| | Base | Extended |
| --- | ---: | ---: |
| Installed mods / plugins | 46 / 22 | 123 / 43 |
| Staged files | 8,455 | 15,644 |
| Verified-staged hash cycle | 8,455/8,455 | 15,644/15,644 |
| Winning paths | 7,417 | 13,536 |
| Skipped enabled mods | 18 | 20 |
| Mixed selective imports | 15 | 22 |
| Upstream-disabled mods | 4 | 4 |
| Missing plugins | 0 | 0 |
| Package archives + game files | 147 + 6 | 147 + 6 |
| Hash/priority/plugin/INI verify | pass | pass |

Environments: `build/vnv5b/base`, `build/vnv5b/extended`; active profiles `Viva New Vegas` and
`Viva New Vegas Extended`; report inputs in `build/vnv5b/inputs`. Installation driver:
`tests/vnv_install_driver.m/.py` calling production
`FNVWabbajack`/`FNVWabbajackInstall`/`FNVWabbajackProfile`/`FNVModManager` backend paths.
Skipped-component audit: `build/vnv5b/reports/skipped_audit.py` →
`build/vnv5b/reports/skipped-audit.json` (A–G counts: Base A12 B8 C7 D0 E5 F4 G4; Extended
A12 B11 C7 D0 E5 F10 G4). Independent verifier: `build/vnv5b/reports/verify_profiles.py` →
`verify-profiles.json`.

## Live validation completed

* Clean launch with no manual config: Base 252 loose shaders, `LODFlickerFix 1`, Depth/terrain
  on, particles off; Extended 268 loose shaders, local map 512, particles on.
* Render matrix (clean profiles): Base Forward-Z 37, Base Reverse-Z 252, Extended Forward-Z 73,
  Extended Reverse-Z 268; all passed `verify-render`; Extended Reverse-Z passed strict particle
  trace and Flamer recording check; all four reported 4× RESZ transfer.
* Lighting matrix: all four (Base/Extended × Forward/Reverse-Z) passed `verify-lighting`
  (22 AddPass, 41 native updates, max_points=6, max_lights=7, pass 560 fallback).
* Depth matrix: all four passed `verify-depth` (8 ISDOF samples, correct c2, underwater and alpha
  transition recovery, RESZ transfer).
* Clean gameplay matrix: Base and Extended passed exercise, combat, partial clip, VATS and
  `GPCombat` round-trip; final-build Base units passed too. See logs in
  `build/vnv5b/{base,extended}/logs/final-*` and `clean-*`.
* Base genuine new-game flow automated: main menu → New/confirm → intro → Doc Mitchell wake →
  name → Reflectron appearance/confirmation → gameplay autosave (`autosave.fos` + `autosave.fme`,
  position 2257.04/2318.22/7360.00, day 5.27, level 1). Extended new-game automation was not
  completed due to main-menu timing under the larger load order; Extended was exercised via the
  clean `GPStart` save.
* Extended MCM live check: MCM 1.5 + MCM Extender 1.6.3 listed all nine mods with translated
  names; Just Mods settings opened; toggling Enable Dynamic Crosshair wrote `JDCEnabled=0` to
  disposable `overwrite/Config/JustMods.ini` and stayed unchecked after restart; Enhanced
  Movement JSON menu opened with its submenus.
* Deterministic checks passed after final source edits: `fme_compat_bridge_test.py`,
  `emit_hooks_test.py`, `tickfix_discover_test.py`, `heap_diagnostics_test.py`,
  `modlist_io_test.py` (220 checks), `vnv_particle_trace_test.py`, `host-check --game fnv`
  (71 sources), `uv run tools/vnv_audit.py --check-render` (153/153), both `git diff --check`.

## Remaining work / known gaps

* Category F gaps: Base `Console Paste`, `Climate Control NVSE`, `Viewmodel Shading Fix - NVSE`,
  `Cell Offset Generator - NVSE`; Extended adds `High Resolution Screens`, `High Resolution
  Water Fog`, `Better Caravan`, `MoonlightNVSE`, `DiaMoveNVSE Patched`, `Cloud Upgrade`.
* Category C partial parity remains for ShowOff, LOD Fixes, itr, JIP LN, JohnnyGuitar, kNVSE and
  Stewie Tweaks subsets.
* Not fully exercised interactively: Bad Touch hazard contact effects, Enhanced Movement modes,
  CC Rain/CC 3D Rain weather transitions, dialogue branches/quest completion, crafting, Caravan,
  Extended new-game flow, and pixel-accurate iron-sight alignment. Do not claim full functional
  compatibility from installation success.
* Final Phase 5B files remain uncommitted; docs are committed separately. A clean rebuild artifact
  is at `build/vnv5b/build-v2/Fallout New Vegas.app`; disposable env apps in
  `build/vnv5b/{base,extended}/app` currently carry the final FME executable.
