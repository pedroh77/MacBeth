# DeepSeek task — finish the VNV Phase 5B gameplay checks

Work directly in `/Users/pedro/git/MacBeth` on this Apple Silicon Mac. Continue the implementation, run the game in the disposable profiles, fix reproducible defects, add regression tests and update the audit. Start with the in-progress build and the Extended New Game replay. Keep Phase 5B open until its gameplay evidence is sufficient. Give a separate recommendation about Phase 6 at the end.

## 1. Recover the working state

Read these files in order.

1. `docs/VNV-AUDIT.md`, especially the opening Phase 5B follow-up and the Phase 5A regression matrix.
2. `docs/VNV-PHASE5B-INSTALLATION-AUDIT.md`, especially the A–G classification, clean-install verification and limitations.
3. `docs/HANDOFF-VNV-PHASE5B-2026-12-24.md`. Its Extended New Game limitation predates the new evidence.
4. `tests/vnv_new_game.py`, the relevant parts of `tests/vnv_gameplay.py`, and the scripts under `build/vnv5b/follow/`.

Check both Git worktrees, including untracked files. MacBeth main was at local docs commit `7122620`, one commit ahead of published Phase 5A `f791c53`. The FME submodule at `upstream/fme` was on macbeth at `d28e043`. Both trees have intentional uncommitted Phase 5B work. Preserve the production installer, new FNVWabbajackProfile files, integration driver, FME changes, tests and documentation. Do not reset, clean, stash, update the submodule, commit or push. Do not edit another FME checkout by mistake.

Reuse the clean Viva New Vegas 11.8.26 installations in `build/vnv5b/{base,extended}`. Their installed counts are 46 mods / 22 plugins and 123 mods / 43 plugins. They came through the shared production Wabbajack backend. Check the active profile and plugin counts in every live log. Keep all experiments isolated. Never launch or modify the installed application, real saves, profiles, downloads or INIs. Check symlink targets before writing. Run one game at a time. Disk space was low. Avoid duplicate translations, long recordings and concurrent game/build runs. Do not remove another agent's evidence.

## 2. Inspect the already running translation first

Run these commands from the MacBeth root.

```sh
d="$PWD/build/vnv5b/follow"
ext="$PWD/build/vnv5b/extended"
ps -p 48457 -o pid,etime,%cpu,command
pgrep -fl 'tools/translate/emit.py|tools/build.py game|FalloutNewVegas' || true
df -h .
tail -n 12 "$d/emit.log"
test ! -f "$d/build-fixed.log" || tail -n 12 "$d/build-fixed.log"
cat "$d/emit.sh" "$d/build-fixed.sh" "$d/fixed.sh"
```

At 10:59 local time on December 24, the emitter was active. Its parent shell is set to run the build automatically on success. Wait for both stages if still active. A PID alone may be stale. Check the command line and logs. Do not start a second emitter or modify the inputs underneath the running one. The prior translation had 394 sites and 93,510 emitted functions. Expect 395 sites with the new hook. Confirm the emitted call and successful native link.

```sh
rg -n 'hooks:|emitted |skipped ' "$d/emit.log"
rg -n 'hooks.txt @ 0x88b6f4|fme_ap_regen_weapon' "$d/generated/tu_00111.c"
test -x "$d/fixed/Fallout New Vegas.app/Contents/MacOS/FalloutNewVegas"
```

If the emitter stopped early, inspect the failure, preserve the logs and rerun `zsh "$d/emit.sh"` with output captured in a fresh log. If emission succeeded and only the build failed or never ran, run `zsh "$d/build-fixed.sh"` alone. A hook change requires re-emission. A change to the FME helper body alone needs a rebuild. Never edit generated C to claim a production fix. The scripts use the cached GOG translation data keyed by `89e7020487e8`, the disposable game EXE, both hook lists and the standard host gate. Verify any unexpected differences against `quick-install.sh`. The old `follow/app`, `build-v2` and environment app executables lack the AP fix. The new runner `fixed.sh` selects the rebuilt binary and points it at the appropriate isolated GameData, HOME and user directory.

## 3. Prove the unarmed AP fix in a genuine Extended New Game

The earlier replay clicked New but missed Yes. The corrected pointer delta at frame 1750 is `-248 -53` for the tested 16:10 VUI+ menu. See `follow/flow.jpg`, `extended/logs/intro.log` and `extended/logs/fresh.log`. The last run entered the name Courier, confirmed the Reflectron, autosaved, saved VNV5BIntro and reloaded it at level 1. It logged 5,133 invalid Action Point Regen argument warnings. The pre-fix log must fail the new verifier.

Enhanced Movement registers EMPerkSprintAPRegen. With no equipped weapon the engine supplied a null filter to perk entry point 39 at the call near 0x88b6fb. Compare the local Stewie Tweaks 10.00 Source implementation of `patchAllowAPRegenModifiersWithNoEquippedWeapon`. FME now supplies the global fists weapon at 0x011ca278 at the PUSH EDX site 0x88b6f4 only when the filter is null and the Stewie INI is present. Review `upstream/fme/{hooks.txt,fme_jip.c}` and the fixture in `tests/fme_vnv_test.c`. Preserve equipped weapons, invalid-pointer guards and profiles without Stewie. Do not suppress warnings or loosen generic perk validation.

```sh
python3 tests/vnv_new_game.py prepare "$d/replay"
python3 tests/vnv_new_game.py verify "$ext/logs/fresh.log"   # expected negative control
zsh "$d/fixed.sh" extended ap-fixed "$d/replay/intro" "$d/replay/intro-inputs" 480 1700
python3 tests/vnv_new_game.py verify "$ext/logs/ap-fixed.log"
```

Use a new label on retries. Require a fresh log, a normal scripted exit, no trap, R6025, missing command, compile error or AP warning, and fresh nonempty autosave and VNV5BIntro .fos/.fme pairs under the disposable Extended profile. Confirm the .fme read belongs to the same save and that the game returns to Doc Mitchell's house. The first verifier run is an intentional failure. Do not report a timeout as success. Check that each automated menu step matches the recorded state. If a click drifts, capture just the relevant frames with the fixed executable. Do not substitute GPStart, coc, forced quest stages or a previously created save for this test.

Also exercise the same configuration with a weapon equipped and check Base on the rebuilt executable. Verify that same-frame menu open/close ordering still works and that MCM Extender can access the attached menu tree. Repeat the Extended MCM setting persistence check, recording its original value and restoring it in the disposable profile. Distinguish an absence of warnings from evidence that gameplay modifiers work.

## 4. Finish the interactive checks in priority order

1. **Enhanced Movement.** Inspect the winning EnhancedMovement.ini and the actual EMSprint script. The previous probe in `follow/weather.py` saw W but never registered Shift, with unchanged coordinates and 80 AP. Treat it as inconclusive. Use FNV_INPUT_SCRIPT key-down/up events for DIK W 17 and left Shift 42 on open, level ground. Verify controls are enabled, no blocking menu is open, the actor can move, god mode is off, and an obstacle is not masking motion. Compare standing, ordinary movement, sprint and recovery over matching intervals. Record input state, displacement, AP, the sprint script state and the weapon state. Repeat unarmed and armed. Check the enabled sneak and diagonal behaviors. Do not enable disabled prone/lean settings just to claim default support.
2. **CC Rain and CC 3D Rain.** Read `extended/logs/weather.log` and inspect the unverified `follow/wet.py` and generated `wet.ar`, `wet.in`. The original direct reference and nested console expressions failed to compile. Check actual plugin indices before using the hardcoded IDs. Quest 0200EDE7 and RainEnableQuest 28001C0C were running. Weather 0200EEB0 returned trait 2 and 02010C78 returned 4. Use a real timed transition, sample both sides of 0.5, and check outgoing weather, completion and return to dry. Verify the quest variable and/or the actual effect reference 020101B3 through a working read-only probe. Confirm the selected reference before interpreting GetDisabled. Inspect the camera-dependent 3D rain effect and recovery. Separate forced weather from natural Climate Control scheduling. Never count a compiled command alone as functional proof.
3. **Bad Touch.** Read the winning minimalist preset and keywords. Find an enabled, reproducible hazard and a safe control. Compare health, active effect and recovery before, during and after contact. Avoid conflating ambient damage with the mod.
4. **Character and quest progression.** Continue through Doc Mitchell's dialogue and character creation, then exercise a real branching Goodsprings conversation and quest objective through completion, save and reload. Record natural quest stages, journal or objective updates and reward persistence. Include a crafting transaction and a Caravan game with checked inventory/currency deltas. Report Better Caravan DLL parity separately.
5. **ISControl and shared hooks.** Recheck HUD and editor open/close, alignment and persistence against a fixed target. Run Base and Extended combat, clip, VATS and save/reload regressions. Recheck render, lighting and depth if shared code changes. Include TTW if a disposable fixture is available and mark it pending otherwise.

For every defect, reproduce it in isolation, trace the winning data and script, add a focused failing test, implement the smallest compatible change and repeat the live case. Keep tests reproducible in the repository. Label partial or negative findings explicitly. If a test is blocked, preserve its evidence and continue independent checks.

## 5. Verification and handoff

Run the relevant checks after the final changes and report each result separately.

```sh
python3 tests/fme_compat_bridge_test.py
python3 tests/emit_hooks_test.py
python3 tests/modlist_io_test.py
python3 tests/vnv_particle_trace_test.py
python3 tests/tickfix_discover_test.py
python3 tests/heap_diagnostics_test.py
python3 tools/build.py host-check --game fnv
uv run tools/vnv_audit.py --check-render
git diff --check
git -C upstream/fme diff --check
git status -sb
git -C upstream/fme status -sb
```

Update the opening section of `docs/VNV-AUDIT.md` with exact builds, commands, observed results, evidence paths and remaining gaps. Preserve the original audit as historical evidence. State what is verified on each profile, what only has a fixture, and which native features remain partial or absent. Treat Phase 6 as a proposed follow-up for unresolved native parity and broader regressions unless a newer project plan defines it differently. Do not declare full compatibility from clean installation, scanner status, or a successful launch. End with a short prioritized recommendation and any running processes. Leave all changes uncommitted.
