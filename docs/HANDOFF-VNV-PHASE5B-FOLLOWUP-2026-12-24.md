# Handoff — Viva New Vegas Phase 5B follow-up (2026-12-24, later session)

This handoff continues `docs/HANDOFF-VNV-PHASE5B-2026-12-24.md`. Phase 5B is still
open: installation, launch, render/lighting/depth, combat, MCM and several gameplay
features are proven, but the remaining live gameplay gaps below still need evidence
before claiming full compatibility.

## Repository and worktree state

- MacBeth HEAD remains `7122620` (`docs: record VNV Phase 5B clean-install audit and handoff`),
  one local docs commit ahead of `origin/main`.
- Do **not** reset, clean, stash, commit, push, or update the `upstream/fme` submodule.
- All code and doc work stays uncommitted in the existing tree. No source edits were made in
  this particular continuation; it added disposable probes/logs under `build/vnv5b/` and this
  handoff document.
- Existing uncommitted source changes to preserve:
  - `docs/VNV-AUDIT.md`
  - `macos/FNVModManager.m`, `macos/FNVWabbajackInstall.{h,m}`, `macos/FNVWabbajackWindow.m`
  - new `macos/FNVWabbajackProfile.{h,m}`
  - `tests/fme_compat_bridge_test.py`, `tests/fme_vnv_test.c`, `tests/modlist_io_test.{m,py}`,
    `tests/vnv_install_driver.{m,py}`, new `tests/vnv_new_game.py`
  - `tools/build.py`, `tools/vnv_audit.py`
  - dirty submodule `upstream/fme` (`fme_jip.c`, `fme_expr.c`, related FME controls/tests).
- Earlier uncommitted FME work (already built into
  `build/vnv5b/follow/fixed/Fallout New Vegas.app/Contents/MacOS/FalloutNewVegas`):
  `CompileScript` `0xFD` file-script resolution, deferred menu-open events, cached
  `../MCM/Translations/<leaf>.ini` allow-list, LOD pack auto-default, AP regen fallback
  (`fme_ap_regen_weapon` at hook `0x88b6f4`) and menu open/close queues.
- No FalloutNewVegas process is running. Keep one game at a time and use only the disposable
  environments under `build/vnv5b/{base,extended}`.

## Environments, binaries and reusable probes

- Runners: `build/vnv5b/follow/fixed.sh` and `build/vnv5b/follow/ui.sh`:
  `zsh build/vnv5b/follow/ui.sh <base|extended> <label> <autorun.ar> <input.in> <quit_after_s> [autorun_frame]`.
  `ui.sh` adds click-hover/UI diagnostics; `fixed.sh` is the plain runner. Input script syntax is
  `<frame> tap <dik>`, `key <dik> down|up`, `quit`, etc. Autorun `.ar` commands include
  `@wait <frames>`, `@t <console command>`, `@script <absolute.gek>`, and ordinary console lines
  such as `player.setpos`, `save <name>`, `load <name>`.
- Fixed executable: `build/vnv5b/follow/fixed/Fallout New Vegas.app/Contents/MacOS/FalloutNewVegas`.
  Rebuild with `zsh build/vnv5b/follow/build-fixed.sh` only if shared code changes.
- Disposable Extended profile saves
  (`build/vnv5b/extended/home/.../profiles/Viva New Vegas Extended/Saves/`):
  - `VNV5BIntro` — VCG01 stage 55/60 start fixture.
  - `VNV5BStage80` — stage 80, objective 40 displayed (not completed), `sit=0`.
  - `VNV5BStage95` — stage 95, skill/tag-skill screen passed, objective 50 displayed.
  - `VNV5BStage110` — stage 110 after trait selection, player saved while `sit=3`.
  - `VNV5BProg` — stage 200: VCG01 stopped; VMQ01, VCG02 and VCG04 started; pip-boy/suit/18 caps/4 stimpaks.
  - `GPStart` and `GPCombat` for the existing clean gameplay checks.
- Probe scripts in `build/vnv5b/follow/`: `introprobe2.gek`, `playprobe.gek`, `posprobe.gek`,
  `talkdoc2.gek`, `sitcouch.gek`, `enableall.gek`, `togglecouch.gek`, `em-*.gek`,
  `rain-refs2.gek`, `badtouchprobe.gek`, etc.
- Evidence logs: `build/vnv5b/extended/logs/`. New logs from this continuation are listed
  below; earlier clean-matrix logs remain untouched.

## Completed evidence in this continuation

### 1. VCG01 / Doc Mitchell intro progression (Extended fixed binary)

All render/dialogue steps below ran on the fixed binary in the disposable Extended environment.

- **Real E activates the Vigor Tester** (`intro-couch2.log`, `intro-love*.log`,
  `intro-keys.log`, `intro-A.log`, `intro-Q.log`, `intro-mouse.log`, `intro-trace.log`):
  - Actual DIK `18` (E) at the tester position advances VCG01 60 → 65 and opens
    `LoveTesterMenu` in menu mode `1074`.
  - `@t CloseAllMenus` via console closes mode `1074`; VCG01 then naturally progresses
    65 → 70 → 79/80, objective 30 completes, and objective 40 is displayed.
  - `intro-couch2.log` saved the resulting clean stage-80 state (`VNV5BStage80`).
- **Couch trigger and objective 40** (`intro-sit.log`, `intro-dlg.log`, `intro-dlg2.log`,
  `intro-psych.log`, `intro-psych2.log`):
  - `sitcouch.gek` calls `DocMitchellCouchREF.Activate PlayerRef` after teleporting next to
    the couch. The player enters furniture (`GetSitting` 2 → 3), objective 40 completes, the
    couch trigger starts dialogue, and `DialogMenu` mode `1009` opens.
  - This used scripted `Activate`, not a physical E-key sit. `intro-realsit*.log`,
    `intro-enabletest.log` and `intro-stand*.log` show that teleporting into the saved
    furniture position (`sit=3`) leaves movement keys ignored until the sitting state is
    released/transitioned; direct `setangle`/W/A/S/D did not stand the player up.
    Treat that as a harness/sitting-state ordering issue to isolate, not yet a mod defect.
- **Dialogue and CharGen tag menu** (`intro-95b.log`, `intro-tag.log`):
  - Repeated real DialogueMenu interactions (`@t ClickMenuButton "DialogMenu/DM_ClickRect"` then
    `DialogMenu/DM_TopicList/*:3`) with `talkdoc2.gek` advance the intro dialogue.
  - `CharGenMenu` opens in mode `1048` with `CGM_Headline_Title/string` =
    `"SKILLS:  3/3 Selected"`, item list 15 entries, Barter/Guns/Science etc.
  - `@t ClickMenuButton "CharGenMenu/CGM_DoneButton"` closes mode `1048`, advances VCG01 to
    stage 95 and allows objective 50 to display. `VNV5BStage95` was saved.
  - The menu already showed 3/3 tag points selected; individual tag-skill list picks were not
    separately exercised before accepting.
- **Trait menu** (`intro-98.log`, `intro-trait2.log`):
  - From `VNV5BStage95`, talking to Doc reaches VCG01 stage 102 and opens `TraitMenu` in mode
    `1084` with title `"CHOOSE UP TO 2 TRAITS (OR NONE)"`, 18 entries, `_MaxPoints=2`.
  - Clicking entries `TraitMenu/LUM_PerkList/*:3` (Logan's Loophole) and `*:4` (Early Bird)
    decrements points 2 → 1 → 0 and updates the counter text.
  - Clicking `TraitMenu/LUM_ContinueButton` closes the menu, completes objective 50, and
    advances VCG01 to stage 110. `intro-110.log` repeated this flow and saved
    `VNV5BStage110`. Trait/perk records and character sheet persistence in save/reload still
    need explicit verification.
- **Exit dialogue and VCG01 completion** (`intro-natural-save.log`):
  - Loaded `VNV5BStage110`; after moving to the exit area, scripted dialogue clicks advance
    VCG01 115 → 200. VCG01 stops running; VMQ01, VCG02 and VCG04 are running; `VNV5BProg` was
    saved with co-save.
  - Real W movement (`key 17 down/up`) was used after the stage-115 transition; the player
    moved from the exit area to `(2325.12, 1606.89, 7361.01)`. Earlier `intro-move.log`
    showed W/A/S/D ignored when loading a save still in `sit=3`, confirming sitting-state
    persistence is a real case to verify rather than ignoring.
- **Post-intro reload and house exit** (`postintro-door2.log`):
  - Loaded `VNV5BProg`; walked through `GSDocMitchellHouseIntDoorREF`, changed cell to the
    Goodsprings exterior (world coordinates changed to about `(-73162.9, 1312.4, 8693.4)`),
    gained 10 XP, and `VCG02` stopped running while `VMQ01` stayed running with objective 10
    displayed. Inventory checks after reload: Pip-Boy 1, VaultSuit21 1, caps001 18,
    Stimpak 4.
  - Confirm the exterior transition and stage/reward persistence with a fresh save pair
    before treating this as final evidence.

### 2. Earlier-in-session gameplay evidence already captured

These remain valid and should be referenced in the final audit:

- **AP regen fix** (`ap-fixed.log`, `ap-weapon.log`, `ap-base-exercise.log`,
  `ap-mcm-init.log`, `ap-mcm-toggle-{2,3}.log`): pre-fix fresh gameplay failed
  `tests/vnv_new_game.py verify`; fixed binary passes fresh New Game, armed replay, Base
  exercise, MCM tree and MCM toggle persistence (`JDCEnabled` restored to `0`).
- **Enhanced Movement** (`em-walk.log`, `em-sprint2.log`, `em-armed.log`, `em-sneak2.log`,
  `em-diag.log`): W walk vs Shift+W sprint AP drain/recovery and speed, unarmed and armed,
  sneak transition, diagonal `fDest` NIF tilt (`1.4958 → 1.49999`, release resets to 0).
- **CC Rain / CC 3D Rain** (`rain-probe.log`, `rain-refs2.log`): HonestHearts weather trait
  swaps and named exterior rain/ambient/up ref positions/enabled state, forced dry→rain→dry
  transitions with `bRaining`/`fTimer` and player movement following references. Natural
  Climate Control scheduling was not tested because its Windows DLL is skipped.
- **Bad Touch** (`badtouch2.log`): compiled probe reads threshold and hazard keyword counts;
  spawned `FXFireSmall01` (`00070587`) burns health from 100 to ~76.4 over timed waits, fire
  hazard detection transitions on/off and leaves health stable after expiry, with no traps.
- Earlier clean-install/menu/render/lighting/depth/combat/clip/VATS/roundtrip results remain in
  `build/vnv5b/{base,extended}/logs/final-*` and `clean-*`; do not redo them unless shared code
  changes.

## Open issue: LoveTesterMenu dismissal

Status: **unresolved / likely harness or input-parity gap; not fixed**.

- Opened reliably by real E at the Vigor Tester (mode `1074`, `LoveTesterMenu`).
- Tested without closing the menu:
  - Real key taps and holds: A (DIK 30), Q (DIK 16), Enter (28), Space (57), Escape (1), E (18).
    `intro-A.log`, `intro-Q.log`, `intro-keys.log`, `intro-holdAQ.log`.
  - Mouse movement and clicks: `intro-mouse.log`, including `mouse` and `click`.
  - FME `ClickMenuButton` on `LoveTesterMenu/clickable`, `next_page`, `exit_menu`, and
    `LoveTesterMenu#4`: `intro-love2.log`, `intro-love3.log`, `intro-love4.log`.
  - Result: mode remains `1074`; none dismissed it.
  - `intro-keys.log` shows Enter (28) changed the active mode to `1013` (likely a pause/start
    menu) without completing VCG01; console `CloseAllMenus` closes mode `1074` and restores
    progression.
- Trace evidence (`intro-love-trace.log` with `FNV_TRACE_INPUT=1`):
  `[dinput] dev 0 delivered 1 event(s), first ofs 0x1e data 0x80` confirms A keydown reaches
  `GetDeviceData`, but the menu stays at `1074`.
- Engine side checked: LoveTesterMenu vtable entry `0x10701a0` points at `0x791ab0`; the
  polling code reads DIK `0x1e`/`0x10` via `0x877720`/`0xa24180`, and `0x791e40` handles
  menu input/click paths. No definitive defect or fix has been committed. Decide whether
  this is a real port input defect (DirectInput polling vs buffered queue/menu focus) or a
  harness limitation, then add a regression test/minimal fix only if a real defect is shown.
  Until then, use console `CloseAllMenus` only to continue scripted progression and document
  the limitation honestly.

## What remains to do

1. **Close out LoveTesterMenu**: reproduce with focused tracing around `0x791ab0`,
   `0x791e40`, `GetDeviceState`/`GetDeviceData`, and menu focus. Determine whether real
   user input in the actual app would dismiss it; if it is a port bug, add a failing test,
   smallest fix, rebuild and re-run a fresh VCG01 intro.
2. **Finish VCG01 with real player inputs**: sit on the couch using a real E key at a valid
   standing approach position (not scripted `Activate` or teleporting into `sit=3`), confirm
   standing up releases controls, verify a fresh save/reload at stage 200, and confirm trait
   effects (Logan's Loophole/Early Bird) and tag-skill selections persisted in `.fos/.fme`.
3. **Goodsprings branching conversation / quest completion**: exercise a concrete branch
   (e.g. Sunny Smiles “Back in the Saddle” / VCG02) with real dialogue UI, objective text,
   completion rewards, and save/reload. Confirm exterior cell transition and VCG02 state
   with a fresh save pair.
4. **Crafting and Caravan**: perform a campfire/recipe or workbench transaction and verify
   inventory/ingredient deltas and persistence; play a Caravan game through an inventory or
   currency delta. Note Better Caravan DLL parity separately (Windows DLL skipped).
5. **ISControl / HUD / editor** open/close alignment and persistence; capture objective/HUD
   state. Re-run Base and Extended combat, clip, VATS and `GPCombat` roundtrip if shared code
   changes; rerun render/lighting/depth only if shared code changes.
6. **Deterministic checks** after all edits:
   `tests/fme_compat_bridge_test.py`, `tests/emit_hooks_test.py`, `tests/modlist_io_test.py`,
   `tests/vnv_particle_trace_test.py`, `tests/tickfix_discover_test.py`,
   `tests/heap_diagnostics_test.py`, `tools/build.py host-check --game fnv`,
   `uv run tools/vnv_audit.py --check-render`, `git diff --check`, and status checks in both
   MacBeth and `upstream/fme`.
7. **Update audit/handoff docs**: update the opening section of `docs/VNV-AUDIT.md` with exact
   builds/commands, evidence paths, Base vs Extended coverage, fixture-only vs real-game cases,
   remaining partial/absent features, Phase 6 recommendation, uncommitted state, and no
   running processes. Update `docs/VNV-PHASE5B-INSTALLATION-AUDIT.md` if A–G/gap classification
   changes.
8. **TTW**: still pending/blocked unless a disposable TTW fixture is provided; do not touch
   real installations.

## Constraints to carry forward

- One game at a time; check for running processes before launching.
- Disk is tight (roughly 2–4 GiB free in this environment): avoid duplicate translations,
  long recordings, or large copies; reuse existing logs.
- Never touch the real app, real profiles, real saves, INIs or downloads; only
  `build/vnv5b/{base,extended}` and `build/vnv5b/follow`.
- Check symlink targets before writing and preserve other agents'/sessions' evidence.
- Use fresh save names and verify active profile/plugin counts in every live log.
- Keep Phase 5B open until the gameplay gaps above are genuinely covered; installation and
  launch alone are not full compatibility.
