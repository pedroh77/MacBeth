# VNV Phase 6A Handoff — 2026-12-24

This handoff records the Phase 6A progress completed so far and the work still needed to close the
phase. Phase 6A starts from the co-save growth observation at the end of
[VNV-AUDIT.md](VNV-AUDIT.md#phase-6-starting-point--co-save-growth-and-native-parity) and the Phase 5B
handoff. Nothing described here closes Phase 6A; the live Caravan replay, final regressions and audit
update remain outstanding.

## Repository and publication state

- **No commits, pushes, resets, stashes or submodule updates were made.** Phase 6A changes are
  uncommitted by design.
- MacBeth `main` is at `81ecf99` (`docs: close VNV Phase 5B gameplay checks and record co-save
  growth`). `upstream/fme` is at `1a7bbd1`.
- Uncommitted MacBeth changes:
  - modified `.github/workflows/game-host.yml`, `tests/fme_vnv_test.c`, `tests/vnv_gameplay.py`;
  - new `tests/vnv_caravan_test.py` (portable Caravan verifier tests);
  - new `docs/HANDOFF-VNV-PHASE6A-2026-12-24.md` (this handoff).
- Uncommitted `upstream/fme` changes: `fme.c` (TEST_VNV command-table hooks) and `fme_expr.c` (narrow
  string-ownership fix), plus the prior Phase 5B uncommitted source changes.
- `docs/VNV-AUDIT.md` and `docs/VNV-PHASE5B-INSTALLATION-AUDIT.md` have **not** yet been updated with
  Phase 6A results.
- No real installation, profile, save, INI or download was touched. All work stayed under disposable
  `build/vnv6a/`.

## Build and disposable environment state

The previous `build/` tree, including `build/vnv5b` and the original `VNV5B*` evidence saves, vanished
between 20:06 and 20:09 on 2026-12-24; no cause was established. Everything below was recreated under
`build/vnv6a/` and is the current local evidence. The old Caravan table in `docs/VNV-AUDIT.md`
(34,397 and 113,693 `S` records) remains historical documentation but its files are not locally
available for re-inspection.

- **Fresh translation:** Ghidra `ApplyMetadataAndDump` exported 86,068 functions, then `emit.py`
  generated `build/vnv6a/generated/` with `395 hook sites emitted` and `emitted 93510, skipped 6`
  (`build/vnv6a/trans/logs/emit.log`). The temporary Ghidra project/JSONL was removed; generated
  sources remain (~928 MiB).
- **Codecs:** `python3 tools/build_codecs.py macos --out build/vnv6a/codecs` succeeded; prefix is
  `build/vnv6a/codecs/prefix`.
- **Clean disposable installs:** `tests/vnv_install_driver.py install` produced fresh Base
  (`Viva New Vegas`, 46 mods / 22 plugins) and Extended (`Viva New Vegas Extended`, 123 mods / 43
  plugins) environments under `build/vnv6a/{base,extended}`. Reports are
  `build/vnv6a/{base,extended}/reports/install.json`.
- **Fresh `GPStart` saves:** made by running `build/vnv6a/scripts/setup.ar` in each profile.
  Extended `GPStart.fme` has 8 strings / 737 arrays; Base `GPStart.fme` has 0 strings / 0 arrays.
  Both `.fos`/`.fme` pairs are backed up in `build/vnv6a/backup-saves/`.
- **App clones:** `build/vnv6a/{base,extended}/app/Fallout New Vegas.app` are APFS clones of the
  installed app (`/bin/cp -cR`), with no change to the real app.
- **Builds:**
  - Fixed binary: `build/vnv6a/fixed/Fallout New Vegas.app/Contents/MacOS/FalloutNewVegas`
    (`RC=0`, 453 objects compiled, `build/vnv6a/build.log`).
  - Baseline binary (same generated translation, fix temporarily reverted before building, then
    source restored): `build/vnv6a/baseline/Fallout New Vegas.app/Contents/MacOS/FalloutNewVegas`
    (`RC=0`, 452 objects reused, 1 compiled, `build/vnv6a/baseline-build.log`).
  - Both executables are 103,902,560 bytes. The working `upstream/fme/fme_expr.c` was restored and
    verified identical to `build/vnv6a/fme_expr.fixed.c` after the baseline build.
- **Disposable helpers (not in Git):** `build/vnv6a/ui.sh`, `build/vnv6a/analyze_save.py`,
  `build/vnv6a/scripts/{setup,stats,stats-menu}.{ar,in}`, and replay scripts under
  `build/vnv6a/replay/`. `ui.sh` forces isolated `HOME`, `CFFIXED_USER_HOME`, `FNV_ROOT`,
  `FNV_USER_DIR` and `TMPDIR`, headless/Steam-disabled/muted settings, and runs one process at a time:
  ```sh
  VNV6A_BIN="/abs/path/to/FalloutNewVegas" \
    ./build/vnv6a/ui.sh <base|extended|extended-baseline> <label> \
    <absolute.ar> <absolute.in> <quit_seconds> [autorun_frame]
  ```
- At handoff time there are zero `FalloutNewVegas` processes and approximately 16 GiB free.

## Completed progress

### 1. Narrow string-ownership defect proved and fixed

- **Deterministic failure before the fix:** `tests/fme_compat_bridge_test.py` failed at
  `tests/fme_vnv_test.c:6246` (`string_test_live_count() == 0 && fme_str_count() == before_high`)
  when evaluating the real expression path `(ActorValueToStringC 0) == "Aggression"`. The pre-fix log
  is `build/vnv6a/trans/logs/bridge-prefix.log`.
- **Fix:** in `upstream/fme/fme_expr.c`, `run_command()` (`rt == 2`) now copies the store string into
  the expression value and immediately calls `fme_str_free(sid)` for the fresh ID returned by a
  string-returning command. This fixes the demonstrated ownership leak only: independent equal
  mutable strings remain independent, borrowed strings and persistent script strings are untouched,
  and no interning, `Aggression` blacklist, plugin-index special case, duplicate `S` dropping,
  blind ID freeing or menu-close clearing was added.
- **Test hook:** `upstream/fme/fme.c` adds `TEST_VNV` `fme_test_set_api()` and
  `fme_test_set_command()` hooks used to install and restore minimal command-table entries in the
  deterministic test. The test saves/restores the affected command entries, DataHandler and
  AV globals; keep that in mind if test ordering changes.

### 2. Deterministic string ownership and co-save coverage

`tests/fme_vnv_test.c` adds `test_vnv_string_ownership()` with coverage for:

- repeated temporary command evaluation, measured at 8, 32, 128 and 1024 iterations
  (`live=0 high-water=2` in every case);
- independent equal mutable strings with one mutated;
- the actual failed ownership path using `ActorValueToStringC` / AV `0` (`Aggression`) and a seeded
  high-water slot;
- nested/reentrant expression evaluation;
- a persistent `sName := (ActorValueToStringC 0)` string surviving 320 temporary evaluations and a
  co-save save/load cycle;
- explicit `sv_Destruct` destruction and ID reuse;
- loading different saves with overlapping IDs (`VNV6AOverlapA` / `VNV6AOverlapB`), including
  DataHandler mod-table and temporary `FNV_SAVES_DIR` setup.

The bridge test passes both the `WITH_FME` and no-FME builds after the fix
(`build/vnv6a/trans/logs/bridge-postfix.log`). Only the bridge test and the new portable verifier
test have been run in this Phase 6A session; the other deterministic suites still need a final rerun.

### 3. Portable Caravan settlement/string-growth verifier

- `tests/vnv_gameplay.py` now has `CARAVAN_BEFORE_SAVE`, `CARAVAN_SETTLED_SAVE`,
  `CARAVAN_INPUT_EVENTS`, Caravan fixture script generation, `caravan(directory)`,
  `parse_fme_strings()`, `verify_caravan()` and a `verify-caravan` mode. `prepare` writes
  `caravan` and `caravan-inputs`; `verify-caravan` accepts `--before-save`, `--settled-save`,
  `--max-growth` (default 4096) and `--max-aggression-growth` (default 64).
- `verify_caravan()` requires mode `1083` before settlement, an actual forfeit/settlement transfer
  (`caps 18 -> 0`, `Ringo 14 -> 32` in the fixture), a post-settlement save and reload with matching
  co-save string count, ordered `CVB`/`CVS`/`CVR` markers, no trap markers, and bounded total and
  `Aggression` growth when both `.fme` files are supplied. It rejects reaching the board without
  settlement, missing/stale reload evidence, wrong caps transfer, string growth over the limit and
  excessive `Aggression` growth.
- `tests/vnv_caravan_test.py` has seven portable tests covering valid settlement/reload, missing
  settlement, board mode/wrong cap transfer, stale/incomplete reload, string/Aggression growth and
  file-count mismatches, bad ordering/runtime failure markers, and generated replay/script contents.
  All seven pass (`python3 tests/vnv_caravan_test.py`, `Ran 7 tests ... OK`).
- `.github/workflows/game-host.yml` now runs `python3 tests/vnv_caravan_test.py`.
- The generated live replay in `build/vnv6a/replay/caravan` and its input file are **not yet validated
  in the game**. Dialogue timing, Ringo targeting (`00104c7d`), menu clicks, deck setup and
  forfeit/confirm paths are still speculative.

### 4. Baseline control runs so far (hypothesis vs measured)

These are baseline-binary measurements on fresh clean-profile saves, not a reproduction of the
original 34k/113k Caravan saves:

- `build/vnv6a/logs/baseline-stats.log`: load `GPStart` then repeated saves with a Tab-key probe.
  `GetActiveMenuMode` was `0` at all probe points; all five saves were 105 strings, 805 arrays,
  `Agg=0` (76,286 bytes). This test did **not** open the intended Stats menu.
- `build/vnv6a/logs/baseline-stats-menu.log`: after the menu click, mode was `1003`; the close path
  returned to `0`. `VNV6AOpen360` and `VNV6APostMenu` were 106 strings, 805 arrays, `Agg=0`
  (76,306 bytes). This also did **not** exercise the State/Stats menu tied to the Vanilla UI Plus
  `Aggression` allocations.
- Therefore the live menu path that produced the old growth has not yet been reproduced on the new
  baseline build, and no pre/post live comparison of that path exists yet. The deterministic test is
  the positive proof of the ownership fix so far.

Historical note from the earlier, now-lost `build/vnv5b` baseline session: loading the old
`VNV5BCaravan1` save and immediately saving showed 34,397 -> 34,484 strings (1,345 -> 1,412 arrays);
three subsequent idle saves were byte-identical at 1,079,537 bytes (`S=34,484`, distinct=227,
`Aggression=32,418`, `A=1,412`, `X=0`) with no `Aggression` log events while no menu was active.
Those files are no longer present locally, so this cannot be re-inspected from the current tree.

### 5. Separate confirmed finding, deliberately not fixed in Phase 6A

`fme_parse_params()` does not accept the xNVSE/plugin whole-list `0xFFFF` argument encoding
(`u8` arg count followed by length-prefixed expressions); it falls back to the original parser
(`n <= 0`), leaving the argument absent/0. That explains why `ActorValueToStringC iS`,
`GetAV iS` and `GetPermAV iS` receive AV `0` (`Aggression`) in the observed menu path. The ownership
leak is proved independently with AV `0`; fixing argument parsing is a separate defect and was not
broadened into this patch.

## Left undone — remaining work for Phase 6A

1. **Validate and finish the live Caravan replay (highest priority).**
   - Run `tests/vnv_gameplay.py prepare build/vnv6a/replay` (already generated) on the fresh
     Extended fixed build and observe the actual Ringo dialogue, deck-grant rules topic, deck
     construction UI keys, Caravan board (mode `1083`), forfeit/`MessageMenu` confirmation, cap
     transfer, `CloseAllMenus`, save and reload.
   - Replace speculative timing/targets in `tests/vnv_gameplay.py` `caravan()` and constants if the
     observed flow differs; keep generated `.gek` scripts in the replay directory and preserve both
     `.fos`/`.fme` pairs for `VNV6ACaravanBefore` and `VNV6ACaravanSettled`.
   - Produce a passing `verify-caravan` result against the live log and both `.fme` files on the
     fresh fixed build. The offline verifier passing is not live evidence until this runs.
2. **Reproduce the real high-growth menu path on baseline vs fixed, live.**
   - Find the actual Extended menu/Stats interaction that executes the Vanilla UI Plus
     `ActorValueToStringC` expression and allocates `Aggression` strings (the two baseline controls
     above did not reach it). Record menu modes, string counts, `Aggression` counts, co-save sizes,
     memory and frame-time behavior on both builds.
   - Keep the baseline/fixed comparison controlled and one process at a time; do not truncate or
     clear existing saves. Only then decide whether an allocator hint or other broader string-store
     optimization is warranted; no interning or allocation hint has been added yet.
3. **Rerun the full required deterministic suites after the final source edits.**
   - `python3 tests/fme_compat_bridge_test.py`
   - `python3 tests/vnv_caravan_test.py`
   - `python3 tests/emit_hooks_test.py`
   - `python3 tests/modlist_io_test.py`
   - `python3 tests/vnv_particle_trace_test.py`
   - `python3 tests/tickfix_discover_test.py`
   - `python3 tests/heap_diagnostics_test.py`
   - `python3 tools/build.py host-check --game fnv`
   - `uv run tools/vnv_audit.py --check-render`
   - `git diff --check` and `git -C upstream/fme diff --check`
4. **Run fresh-build gameplay validation on the fixed binary.**
   - Re-run the Base and Extended gameplay replay matrix (`exercise`, `verify-combat`,
     `verify-clip`, `verify-vats`, `verify-roundtrip`) and the Caravan replay on the fresh build.
   - Because shared FME string handling changed, re-check Extended MCM, New Game flow, crafting and
     ISControl as required by the Phase 6A acceptance criteria; rerun Base equivalents where shared
     behavior is involved. Render/lighting/depth only need rerunning if rendering code changes,
     unless the final validation plan includes them.
5. **Update audit documentation.**
   - Add the Phase 6A section to `docs/VNV-AUDIT.md` preserving all prior history: hypotheses vs
     measured results, deterministic fixtures vs live gameplay, exact changes in MacBeth and
     `upstream/fme`, evidence paths, uncommitted state, remaining partial/absent items and the
     prioritized next step.
   - Record the separate `fme_parse_params` argument-sentinel finding as unfixed follow-up rather
     than implying it is part of the ownership fix.
6. **Report final state to Pedro.** Keep all code and documentation uncommitted; do not commit or
   push unless explicitly asked. Report zero running game processes, evidence paths, and any
   blockers caused by the lost old `build/vnv5b` evidence or disk space (~16 GiB available).
