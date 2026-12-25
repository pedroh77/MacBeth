# Viva New Vegas compatibility audit

For current clean-install and runtime coverage, see [Phase 6C](#phase-6c),
[Phase 6B](#phase-6b),
[Phase 6A](#phase-6a),
[Phase 5B](#phase-5b) and
[VNV-PHASE5B-INSTALLATION-AUDIT.md](VNV-PHASE5B-INSTALLATION-AUDIT.md).
For Phase 5A rendering coverage, see [Phase 5A](#phase-5a).
Earlier sections record the behavior of the builds tested at the time.

<a id="phase-6c"></a>
## Phase 6C — Native Viewmodel Shading Fix, Climate Control, High-Res Screens/Water Fog, Moonlight, Cloud Upgrade, DiaMoveNVSE, and B42 Optics secondary cameras, 2026-12-25

Built on Phase 6B (`fa2e8a1` / `upstream/fme` `beaf2c9`). Phase 6C committed and pushed at
`f0ea616` (`upstream/fme` `0f55df6`), with B42 Optics live `"PRJ"` fixes at `96797c4`
(`upstream/fme` `fd394d1`).
No real installation, profile, save, INI, or download was touched; all live runs used the rebuilt
disposable `build/vnv6a/fixed/Fallout New Vegas.app`.

### 8 native subsystems and 11 new `hooks.txt` sites

Re-translated and rebuilt with **406 total hook sites** (93,510 emitted functions, `emit-6c.log`).

1. **Viewmodel Shading Fix - NVSE** (`b79019`, `87513f`, `874f76`, `87091f`; `ViewmodelShadingFix` v220):
   eye-position offset, player-light offset, 1st-person light bypass, and culler frustum sync.
2. **Climate Control NVSE** (`63ad84`; `ClimateControl` v1):
   interior weather advancement hook calling `Sky::UpdateWeather` (`0x0063D1D0`).
3. **High Resolution Screens (`HDPipboy`)** (`b6cd33` RT 49, `b6ceca` RT 48; `HDPipboy` v1):
   overrides hardcoded `0x500` (1280) width to display width (clamped `<= 4096`) so `FORenderedMenu`
   scales both dimensions.
4. **High Resolution Water Fog** (`b6c66d`; `HighResWaterFog` v11):
   scales water-fog render-target size.
5. **MoonlightNVSE** (`6422ee`, `64232a`; `MoonlightNVSE` v210):
   moon directional rotation and color hooks + `MoonlightNVSE.ini` loading.
6. **Cloud Upgrade** (`63439c`; `CloudUpgrade` v1):
   cloud movement delta hook + `CloudUpgrade.ini` loading.
7. **DiaMoveNVSE Patched** (`DiaMoveNVSE` v1):
   per-frame dialogue movement/camera support + `DiaMoveNVSE.ini` loading.
8. **B42 Optics secondary cameras (explicit architectural call: native implementation, not fallback):**
   Implemented `AttachExtraCamera` (`0x28FC`, alias `AttachCam`) and `ProjectExtraCamera` (`0x28FD`,
   alias `ProjCam`) natively in `upstream/fme/fme_jip.c` using FNV's `NiCamera` (`0xA71430`),
   `BSCullingProcess` (`0x4A0EB0`), `BSShaderAccumulator` (`0xB660D0`), and `BSTextureManager`
   offscreen render pipeline (`0xB6D170`/`0xB6B8D0`/`0xB6BEE0`/`0xB6C0D0`/`0xB6B790`), with
   `extra_cams[16]` lifecycle cleanup in `vnv_reset()`. Removed both commands from
   `optional_effects[]` in `upstream/fme/fme_nvse.c` so the compatibility scanner reports them as
   **Ready**.

Also added `MacBethVNV.ini` `[Fixes]` toggle support, the `native phase6c:` startup log line,
feature-gated `fme_plugin_version()` reporting in `upstream/fme/fme_nvse_strings.c`, and updated
`nativeServices` notes in `macos/FNVWabbajackInstall.m`.

### Live evidence on rebuilt `build/vnv6a/fixed/Fallout New Vegas.app`

* **`build/vnv6a/logs/phase6c-parity.log` (`RC=0`, 0 traps):**
  * `[fme] native phase6c: ViewmodelShading=1, WaterFog=1, HighResScreens=1, Moonlight=1, ClimateControl=1, CloudUpgrade=1, DiaMove=1, ExtraCameras=1`.
  * `IsPluginInstalled` returned `1` for all 7 plugin names.
  * `GetCurrentWeather` indoors (`00064609`) and outdoors (`001237D7`), nighttime `coc Goodsprings`
    (`gamehour 23`), and water `coc CallvilleBay`.
  * `Player.AttachExtraCamera "ISCM" 1 "ISCO" = 1`, `Player.ProjectExtraCamera "ISCM" "PRJ" 15 512 = 0`
    (**note:** failed closed cleanly because the probe did not have a drawn/aimed scoped weapon with
    a mounted `"PRJ"` lens block — the offscreen render body was **not** visually exercised live yet),
    and `Player.AttachExtraCamera "ISCM" 0 = 1`.
* **Post-6C Base & Extended live regressions (4/4 passed, `PHASE6C_LIVE_PASS`):**
  * Base: `phase6c-base-exercise.log`, `phase6c-base-roundtrip.log`.
  * Extended: `phase6c-ext-exercise.log`, `phase6c-ext-roundtrip.log`.

### Deterministic suites and audit (`PHASE6C_DET_PASS`)

* `tests/fme_vnv_test.c`: added `test_vnv_phase6c_native_providers()` and updated the
  `ProjectExtraCamera` assertion to verify it is implemented (no longer an optional stub).
* `python3 tests/fme_compat_bridge_test.py` — PASS (`WITH_FME` and no-FME builds;
  `[string ownership]` `live=0 high-water=2`).
* `python3 tests/vnv_caravan_test.py` — PASS (7/7).
* `emit_hooks_test.py`, `modlist_io_test.py`, `vnv_particle_trace_test.py`,
  `tickfix_discover_test.py` (expected `Fallout3.exe` skip), `heap_diagnostics_test.py` — PASS.
* `python3 tools/build.py host-check --game fnv` — PASS (71/71).
* `uv run tools/vnv_audit.py --check-render` — PASS (`153/153` sources; Base `64 mods`,
  `18 Vanilla / 4 Ready`, `276/276` loose shaders; Extended `143 mods`, `25 Vanilla / 18 Ready`,
  `292/292` loose shaders).

### Live B42 Optics aimed `"PRJ"` verification (`96797c4` / `fd394d1`)

After fixing three bugs in `upstream/fme/fme_jip.c`:
* `c_attach_model()`: split `model_tree_load(f, skip_ref)`, load once with `skip_ref = 0` (eliminating
  all 20 `LensN.nif` zero-ref-count warnings), clone per root via `NiCloningProcess` /
  `NiObject::Clone`, and attach to all `TESObjectWEAP` 1st-person `TESObjectSTAT` roots (`+0x250`).
* `nif_find_block()`: raised recursion depth cap from `24` to `64` so `"PRJ"` under
  `B42Lens -> B42LensS -> blrd [NiBillboardNode] -> PRJ` is reachable.
* `c_attach_extra_camera()`: fixed `NiNode::AttachChild` vtable offset (`0xDCu` instead of `0x8Cu`)
  and added `nif_update(targetNode)`.

Results on `WeapSniperRifle` (`00004353`):
* **`build/vnv6a/logs/b42-optics-live-mtld3d.log` (`RC=0`, 0 traps):** all 8 block probes `= 1`
  (`B42LensRoot`, `B42Lens`, `B42LensS`, `AGRD`, `blrd`, `PRJ`, `NewIS`, `ISCO`),
  `Player.ProjectExtraCamera "ISCM" "PRJ" 15 512 = 1`, `10 512 = 1` while aimed (`IsControlPressed 6 = 1`,
  `GetPCUsingIronSights = 1`).
* **`build/vnv6a/logs/b42-optics-live-legacy.log` (`RC=0`, 0 traps):** captured `frame_2041.png`
  (hip-fire), `frame_2281.png` & `frame_2461.png` (aimed live exterior scene through vignetted red
  mildot reticle), and `frame_2741.png` (return to hip-fire).

### 30-minute Extended headless soak test (`2026-12-25`)

* **Run:** `build/vnv6a/logs/vnv-soak-30m.log` (`RC=0`, **`1864s` / 31m 04s**, default `mtld3d`,
  `FNV_QUIT_AFTER=1830`), RSS sampled every 60s in `build/vnv6a/logs/vnv-soak-30m-rss.log`.
* **Coverage:** **40,200 frames**, **45 cell transitions** (`Goodsprings`,
  `GSProspectorSaloonInterior`, `CallvilleBay`, `GoodspringsSource`), **10 saves / 9 reload
  roundtrips** (`Soak00`, `SoakC05`..`SoakC45`), periodic Pip-Boy open/close, bloatfly spawns +
  `killall`, and periodic RMB aiming bursts.
* **Stability:** **0 traps / 0 crashes / 0 OOM**.
  * `ModelHasBlock Player "PRJ" = 1`: **45 / 45**.
  * `ProjectExtraCamera "ISCM" "PRJ" 15 512 = 1`: **47 / 54** (the 7 `= 0` hits occurred right
    after `load SoakC*` before B42 Optics re-attached `"ISCM"`).
  * `[gheap]`: `290 MB` (start) → `903 MB` (15m) → `934 MB` (31m); live bytes flat (`92–162 MB`
    mid vs `98–108 MB` end); `huge` flat at `172 MB`.
  * Host RSS: `237–266 MB` at 28–30m (no native leak).
* **Minor finding (low severity):** `Soak*.fme` co-saves kept `Aggression=0` and `distinct=49`
  flat, but grew by ~22.5 KB per 5-cycle reload roundtrip (`+8 S`, `+61 A`: `SoakC05.fme` 72 KB →
  `SoakC45.fme` 252 KB), matching `[fme] callbacks:` growing `14 → 26 → 32` main-loop and
  `150 → 198 → 222` key handlers.

### Remaining gaps / follow-ups

1. Deduplicate `postloadgame` callback/array re-registration to eliminate the ~22.5 KB per-reload
   co-save growth observed in the 30-minute soak test.
2. Caravan 30-card deck-builder automation (`CDG_MainRect/visible = 1` + cap transfer) and Better
   Caravan.
3. Remaining optional utility DLLs (Console Paste, Cell Offset Generator) if desired.
4. Disposable TTW regression fixture.

<a id="phase-6b"></a>
## Phase 6B — `0xFFFF` whole-list argument encoding, live VUI+ `StatsMenu`, and regressions, 2026-12-24

MacBeth pins `upstream/fme` `beaf2c9` (building on Phase 6A `0040bf4` / `798e315`).
No real installation, profile, save, INI or download was touched. All live runs used the rebuilt
disposable `build/vnv6a/fixed/Fallout New Vegas.app`.

### `0xFFFF` whole-list xNVSE argument encoding fix

* **Root cause:** `fme_parse_params()`, `expand_args()` and `extract_args()` only handled
  per-argument `0xFFFF` expression markers, not the xNVSE/compiler-override whole-list encoding
  (`[0xFF 0xFF] [u8 count] [u16 expr_len][expr_bytes]...`) emitted by scripts such as
  `VUIplusScript` (`begin _MenuMode 1003`).
* **Fix:**
  * `upstream/fme/fme_expr.c` (`expand_args()`, `fme_parse_params()`): detects `raw_n == 0xFFFF`,
    reads `u8` count (with 0-arg fast path advancing `*offp` by 3), evaluates each length-prefixed
    expression via `eval_at()`, and rewrites into the engine's plain parameter format.
  * `upstream/fme/fme.c` (`extract_args()`): handles `whole_expr` argument counts and post-parse
    full-precision float / `0x2d` script-variable recovery.
  * `tests/fme_vnv_test.c`: adds `test_vnv_whole_list_expr_args()` covering `ActorValueToStringC iS`
    (`Strength`/`Barter`/`Unarmed`, not `Aggression`) with bounded string high-water, 2-arg
    offsets, 0-arg offsets, and ActorValue type-5 (`GetAV iS`) emission.

### Live evidence on rebuilt `build/vnv6a/fixed`

* **VUI+ `StatsMenu` (`build/vnv6a/logs/vui-stats-6b.log`, `RC=0`):** with
  `GetActiveMenuMode == 1003` and `GetQuestRunning 24000900 == 1`, `StatsMenu` traits updated with
  real player values: `Strength\user1 = "5"`, `Luck\user1 = "5"`, `Barter\user1 = "15"`.
  `VNV6AVUIAfter.fme` stayed compact: `72,608` bytes, `S=63`, `distinct=58`, `Aggression=0`,
  `A=805`, `X=0`.
* **Post-6B regressions (4/4 passed):**
  * Base: `phase6b-base-exercise.log` (`verify`), `phase6b-base-roundtrip.log` (`verify-roundtrip`).
  * Extended: `phase6b-ext-exercise.log` (`verify`), `phase6b-ext-roundtrip.log` (`verify-roundtrip`).
* **Caravan replay update (`build/vnv6a/logs/caravan-live3.log`, `RC=0`):** updated
  `tests/vnv_gameplay.py` and `tests/vnv_caravan_test.py` to step explicitly through Bet
  (`CBM_AutoMatchButton = 1`, `CBM_AcceptButton = 1`), Deck Builder (`CDM_PlayButton = 1`), and
  generalize `verify_caravan()` to exact positive cap conservation. In `caravan-live3`,
  `CVBOARD visible=0` because the deck builder had not reached 30 cards yet, so
  `CGM_ForfeitGameButton` closed the deck builder without a cap transfer (`13 -> 13`). Completing
  the 30-card deck-builder automation remains open.

### Deterministic suites and audit

* `python3 tests/fme_compat_bridge_test.py` — PASS (both `WITH_FME` and no-FME builds;
  `[string ownership]` `live=0 high-water=2` across 8/32/128/1024 iterations).
* `python3 tests/vnv_caravan_test.py` — PASS (7/7).
* `emit_hooks_test.py`, `modlist_io_test.py`, `vnv_particle_trace_test.py`,
  `tickfix_discover_test.py` (expected `Fallout3.exe` skip), `heap_diagnostics_test.py` — PASS.
* `python3 tools/build.py host-check --game fnv` — PASS (71/71).
* `uv run tools/vnv_audit.py --check-render` — PASS (153/153 sources; Base 276/276, Extended
  292/292 loose shaders).
* `git diff --check` and `git -C upstream/fme diff --check` — clean.

### Next steps (Phase 6C)

1. Finish Caravan 30-card deck-builder automation so `CDG_MainRect/visible = 1` and
   `verify-caravan` passes live on Extended.
2. Automate VCG01/VCG02, crafting, and ISControl scenarios and repeat shared checks on Base.
3. Establish a disposable TTW regression fixture and continue Category F/C parity (Climate Control
   scheduling, Better Caravan, Viewmodel Shading Fix, B42 Optics secondary cameras).

<a id="phase-6a"></a>
## Phase 6A — FME string ownership fix, live VUI+ growth A/B, and regression matrix, 2026-12-24

MacBeth pins `upstream/fme` `798e315` (building on `1a7bbd1`). No real installation, profile, save,
INI or download was touched. All disposable evidence lives under `build/vnv6a/`. Earlier `build/vnv5b/`
artifacts and the original `VNV5BCaravan*` saves referenced in Phase 5B are historical and are no
longer locally present.

### Root cause and narrow fix

* **Root cause:** `upstream/fme/fme_expr.c` `run_command()` (`rt == 2`) copied the string returned
  by a string-returning command into an expression value (`EV`) without freeing the fresh store ID
  returned by the command. In Extended, `VUIplusQuest` (`24000900`, `Vanilla UI Plus.esp`) runs
  `begin _MenuMode 1003` (Pip-Boy Stats menu), calling `ActorValueToStringC iS` 19 times per tick.
  Because of the separate unfixed `fme_parse_params()` issue below, `iS` evaluates to `0`
  (`Aggression`), leaking thousands of `"Aggression"` `S` records owned by `Vanilla UI Plus.esp`.
* **Fix:** `upstream/fme/fme_expr.c` `run_command()` (`rt == 2`) now copies the store string into
  `EV` and immediately calls `fme_str_free(sid)` when `sid != 0`. No interning, `Aggression`
  blacklist, plugin-index special case, duplicate `S` dropping, blind ID freeing, or menu-close
  clearing was added.
* **Test hooks and verifier:** `upstream/fme/fme.c` adds `TEST_VNV` command-table hooks
  (`fme_test_set_api()`, `fme_test_set_command()`). `tests/fme_vnv_test.c` adds
  `test_vnv_string_ownership()`. `tests/vnv_gameplay.py` adds the portable Caravan replay
  generator/verifier (`CARAVAN_*`, `caravan()`, `parse_fme_strings()`, `verify_caravan()`,
  `verify-caravan`), `tests/vnv_caravan_test.py` adds 7 offline verifier tests, and
  `.github/workflows/game-host.yml` runs `tests/vnv_caravan_test.py`.

### Live baseline vs fixed A/B — `VUIplusQuest` (`24000900`) in `StatsMenu` (`1003`)

Both runs executed identical `build/vnv6a/scripts/vui-stats.{ar,in}` scripts against clean
Extended `GPStart` profiles, confirmed `GetActiveMenuMode == 1003` with
`GetQuestRunning 24000900 == 1`, closed back to `mode 0`, and saved `VNV6AVUIAfter.fme`:

| Build | Log | `VNV6AVUIAfter.fme` bytes | `S` records | Distinct | `Aggression` (owner 36) | `A` | `X` |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Baseline | `build/vnv6a/logs/vui-stats-baseline5.log` | 175,583 | 4,876 | 85 | 4,770 | 805 | 0 |
| Fixed | `build/vnv6a/logs/vui-stats-fixed5.log` | 72,540 | 57 | 56 | 0 | 805 | 0 |

Owner 36 in the baseline save maps to `Vanilla UI Plus.esp` (all 4,770 `Aggression` records).
Baseline `callbacks:` ranged `0.15–2.06 ms` a frame; fixed ranged `0.14–4.29 ms` a frame (saving
frame spike). Heap usage remained ~421–438 MB of 2,816 MB.

### Live Caravan replay (`caravan-live2`)

* `build/vnv6a/logs/caravan-live2.log` (`RC=0`) loaded `GPStart`, saved
  `VNV6ACaravanBefore.fme` in `mode 0` (`72,540` bytes, `S=57`, `distinct=56`, `Aggression=0`,
  `A=805`, `X=0`), advanced Ringo's dialogue (`I'm not an enemy`, `What are the rules of Caravan?`,
  `Let's play.`), opened `CaravanMenu` (`CVB mode=1083 caps=13 ringo=14 deck=1`), clicked
  `CGM_ForfeitGameButton` (`ok=1`), closed `1083 -> 0` cleanly, saved and reloaded
  `VNV6ACaravanSettled.fme` (`72,797` bytes, `S=63`, `distinct=61`, `Aggression=0`, `A=805`,
  `X=0`; +6 strings total, 0 `Aggression`). Both `.fos`/`.fme` pairs are backed up in
  `build/vnv6a/backup-saves/`.
* **Open Caravan nuance:** on that forfeit click, `CaravanMenu` closed directly without opening a
  confirmation `MessageMenu`, and caps stayed `13 -> 13` (Ringo `14 -> 14`). So `verify-caravan`
  still rejects the cap-transfer assertion until the forfeit confirmation flow is reproduced.

### Fresh-build gameplay regression matrix (fixed binary)

All 10/10 replays passed one at a time on `build/vnv6a/fixed/Fallout New Vegas.app`:

* **Base (`build/vnv6a/logs/phase6a-base-*.log`):** `verify` (`exercise`: health
  `200.0 -> 193.5`, ammo `120 -> 118`), `verify-combat` (rounds `240 -> 234`, casings `0 -> 2`),
  `verify-clip` (2 rounds, 2 casings), `verify-vats` (`[(1059, 2), (1056, 2), (0, 0)]`), and
  `verify-roundtrip` (`GPCombat` restored caps, quest stage, equipped weapon, HUD).
* **Extended (`build/vnv6a/logs/phase6a-ext-*.log`):** `verify` (`exercise`: health
  `100.0 -> 96.75`, ammo `120 -> 118`), `verify-combat --extended` (rounds `240 -> 234`, casings
  `0 -> 1`), `verify-clip` (2 rounds, 2 casings), `verify-vats` (`[(1059, 1), (1056, 2), (0, 0)]`),
  `verify-roundtrip` (`GPCombat` restored caps, quest stage, equipped weapon, HUD), and
  `tests/vnv_new_game.py verify build/vnv6a/logs/phase6a-ext-newgame.log` (`PASS: Extended New Game,
  name, Reflectron, autosave and level 1 reload`).

### Deterministic test and audit suites

* `python3 tests/fme_compat_bridge_test.py` — PASS (`[string ownership]` 8/32/128/1024 iterations:
  `live=0 high-water=2`, both `WITH_FME` and no-FME builds).
* `python3 tests/vnv_caravan_test.py` — PASS (7/7 tests).
* `python3 tests/emit_hooks_test.py`, `tests/modlist_io_test.py`,
  `tests/vnv_particle_trace_test.py`, `tests/tickfix_discover_test.py` (expected `Fallout3.exe`
  skip), `tests/heap_diagnostics_test.py` — PASS.
* `python3 tools/build.py host-check --game fnv` — PASS (71/71 public host sources).
* `uv run tools/vnv_audit.py --check-render` — PASS (153/153 sources; Base 276/276, Extended
  292/292 loose shaders).
* `git diff --check` and `git -C upstream/fme diff --check` — clean.

### Separate unfixed follow-up

* `fme_parse_params()` does not decode the xNVSE/plugin whole-list `0xFFFF` argument encoding
  (`u8` arg count followed by length-prefixed expressions), leaving `iS` absent/`0` (`Aggression`)
  in `VUIplusScript` compiler-override calls (`ActorValueToStringC iS`, `GetAV iS`, `GetPermAV iS`).
  This is a separate defect and was deliberately not broadened into Phase 6A.

### Prioritized next step (Phase 6B)

1. Fix `fme_parse_params()` `0xFFFF` argument-list encoding so `VUIplusScript` (`StatsMenu` 1003)
   and similar compiler-override calls receive actual AV arguments.
2. Complete live Caravan forfeit-confirmation/cap-transfer verification (plus Extended New Game,
   MCM, and Crafting reruns if not yet repeated on the latest binary).
3. Establish a disposable TTW regression fixture and continue tracking Category F/C parity items
   (Climate Control scheduling, Better Caravan, Viewmodel Shading Fix, B42 Optics secondary
   cameras).

<a id="phase-5b"></a>
## Phase 5B — clean Wabbajack installation and compatibility audit, 2026-12-24

Phase 5B installed Viva New Vegas 11.8.26 Base and Extended cleanly through the shared production
Objective-C installer/profile backend in isolated disposable environments. Base staged 46 mods
(8,455 files, 22 plugins) and Extended staged 123 mods (15,644 files, 43 plugins); all 153 package
sources matched, independent hash/priority/plugin/INI verification passed, and 0 plugins were
missing staged files. Clean profiles launched without manual config, loading 252/268 loose
shaders with Reverse-Z, Depth Resolve and Vanilla Plus Terrain auto-defaults. The full skipped
component audit classified every omitted item A–G: Base A=12, B=8, C=7, D=0, E=5, F=4, G=4;
Extended A=12, B=11, C=7, D=0, E=5, F=10, G=4. Category F functional gaps remain explicitly
listed in the Phase 5B audit.

Live clean-profile checks passed the gameplay exercise, combat, partial clip, VATS and
`GPCombat` save/reload on Base and Extended, the four render projection combinations
(37/252/73/268 loose shaders), four lighting replays, four depth replays, and Extended MCM
open/settings/persistence. FME resolves `CompileScript` file-script IDs as form arguments,
dispatches menu-open events after the menu tile tree is attached, and permits read-only
`../MCM/Translations/<leaf>.ini` cached-INI reads. LOD Flicker Fix follows the staged LOD
pack by default. See [VNV-PHASE5B-INSTALLATION-AUDIT.md](VNV-PHASE5B-INSTALLATION-AUDIT.md) for commands,
evidence, limitations and remaining work.

### Phase 5B interactive gameplay closure, 2026-12-24

**Closed for the documented Base and Extended scenarios.** MacBeth `0fb3ce1` contains
the installer and profile backend. MacBeth `26e8a2a` pins FME `1a7bbd1` and adds the
regression checks. The interactive follow-up used the isolated
`build/vnv5b/follow/fixed/Fallout New Vegas.app/Contents/MacOS/FalloutNewVegas` build (built
2026-12-24 11:16, including the `fme_ap_regen_weapon` hook at `0x88b6f4` and the earlier
`CompileScript` `0xFD`, menu-open/close queue, MCM translation allow-list and LOD auto-default
changes). Disposable test audio stays muted with
`*.unmuted` INI backups. Run games one at a time with
`zsh build/vnv5b/follow/ui.sh <base|extended> <label> <absolute.ar> <absolute.in> <quit_s> [frame]`
(absolute autorun/input paths are required because the game changes directory to `FNV_ROOT`).

**Live evidence in `build/vnv5b/extended/logs/` (Extended profile unless noted):**

* **VCG01 / Doc Mitchell intro:** `lovetester-real.log` closes LoveTesterMenu as **not a port
  defect** (SPECIAL starts at 35; 5 real Up-arrow points reach 40 and real A calls dismissal
  `1074 → 0`); `vcg01-couch-aim.log` and `vcg01-complete.log` show real E couch sit, CharGenMenu
  tag swap, TraitMenu Early Bird activation, W stand-up/walk, VCG01 stage 200 and
  `VNV5BVCG01Clean` persistence; `vcg01-reload-exit.log` reloads the save with SPECIAL/Science/
  Early Bird and real W movement preserved.
* **Goodsprings / VCG02:** `gs-exit-sunny2.log`, `gs-vcg02-step1.log`,
  `gs-vcg02-bottles.log`, `gs-vcg02-finish.log`, `gs-vcg02-complete3.log` and
  `gs-trudy-craft-real.log` cover the real-E house exit, exterior cell `000DAEBB`, Sunny Smiles
  dialogue acceptance, 3 real bottle shots, `[END TUTORIAL]`, Trudy completion and VCG02 reward
  (`xp 10 → 60`), with saves `VNV5BGoodspringsExt`, `VNV5BSunnyAccepted`, `VNV5BVCG02Done` and
  `VNV5BCrafted` reload-verified.
* **Crafting:** `craft-final1.log` and `craft-hover5.log` show `PlayerRef.ShowRecipeMenu
  CampfireRecipes` (mode `1077`), hovering the visible Healing Powder row through the screen-
  scaled cursor (`RecipeMenu` selection `1290946`; ingredients Xander Root 1/1 and Broc Flower
  1/1), QuantityMenu amount `"1"`, OK, and a real transaction (`broc 1→0`, `xand 1→0`,
  `heal 0→1`) persisted across save/reload `VNV5BCraftDone`. The earlier `-2147483648` amount was
  caused by selecting an offscreen/unhovered list row, **not** by `fme_recipe_quantity`
  (`INT32_MAX` when no recipe target is selected); no FME source fix was needed for crafting.
* **Caravan:** `caravan-explore*.log`, `caravan-game*.log` through `caravan-game15.log` record
  Ringo's rules dialogue granting `CaravanDeck`, building a 30/54-card deck with real Right-arrow
  navigation and A-key add, `CDM_PlayButton` starting the `CaravanMenu` mode `1083` game board
  (`CDG_MainRect` visible), and Forfeit opening `MessageMenu` mode `1001` (`Yes`/`No`). Clicking
  `Yes` (`MM_Button:0`) settled the ante (`caps 18 → 0`, Ringo caps `14 → 32`), then save/reload
  `VNV5BCaravan2` restored the cap state. The hand was forfeited rather than played to a natural
  win/loss. Better Caravan's Windows DLL remains a skipped category-F item.
* **ISControl:** `isc-test2.log` shows real aim + RShift (`DIK 54`) opening the editor UI
  component (`IsComponentLoaded "HUDMainMenu/ISControl"` `0 → 1`), mouse movement reaching
  `*ISCF`, Enter (`DIK 28`) saving the disposable VFS override
  `.../Mods/FalloutNV/overwrite/Config/ISControl/WeapNVVarmintRifle.ini` (`[0] X=-0.12 Y=0.06
  Z=0 tX=0 tY=0`) while the source mod INI stayed at its baseline (`X=0.00836 Y=0.01188
  tX=-0.0198 tY=-0.1397`), and releasing aim closing the component (`1 → 0`) without traps;
  `isc-reload*.log` reload the disposable profile cleanly. Full pixel-level iron-sight alignment
  and direct post-reload `*ISCF` readback were not obtained from the ad-hoc probe; the saved
  VFS override and trap-free reload are the persistence evidence.
* **Other Extended systems:** Enhanced Movement (`em-walk.log`, `em-sprint2.log`, `em-armed.log`,
  `em-sneak2.log`, `em-diag.log`: walk vs sprint speed, AP drain/recovery, armed/unarmed, sneak
  transition, diagonal `fDest` tilt); CC Rain / CC 3D Rain (`rain-probe.log`, `rain-refs2.log`:
  weather traits and forced dry→rain→dry transitions with references; natural Climate Control
  scheduling not tested because its DLL is skipped); Bad Touch (`badtouch2.log`: threshold/hazard
  keywords and spawned `FXFireSmall01` burn health 100→~76.4, hazard on/off, stable after expiry);
  AP regen (`ap-fixed.log`, `ap-weapon.log`, `ap-mcm-init.log`, `ap-mcm-toggle-{2,3}.log`, plus
  `tests/vnv_new_game.py verify build/vnv5b/extended/logs/ap-fixed.log` passing the fresh New
  Game/autosave/level-1 replay verifier); MCM (`mcm-*.log`, translated sidebar and
  `JDCEnabled=0` persistence); earlier clean-profile gameplay/render/lighting/depth logs remain
  under `final-*` and `clean-*`.
* **Base profile:** Base clean install/launch, new-game flow, exercise, render/lighting/depth and
  the final-build regression matrix are validated under `build/vnv5b/base/logs/`
  (`ap-base-exercise.log`, `final-base-*.log`, `clean-base-*.log`, `postfix-base-*.log`). The
  deep VCG01/VCG02/crafting/Caravan/ISControl-editor/Enhanced Movement/CC Rain/Bad Touch/MCM
  interactions above are **Extended live evidence**, not claimed as repeated on Base; Base does
  not include the Extended profile's MCM/Enhanced Movement/CC Rain/Better Caravan/etc mod set.

**Regression matrix and contract checks:**

* After the shared AP hook build, Base and Extended final-build replays were rerun one at a time
  with fresh labels (`postfix-base-{combat,clip,vats,roundtrip}.log`,
  `postfix-extended-{combat,clip,vats,roundtrip}.log`) and passed
  `python3 tests/vnv_gameplay.py verify-combat|verify-clip|verify-vats|verify-roundtrip` (with
  `--extended` for Extended). `python3 tests/vnv_gameplay.py verify
  build/vnv5b/base/logs/ap-base-exercise.log` also passed.
* Fixture-only deterministic checks (not live game evidence): `fme_compat_bridge_test.py`,
  `emit_hooks_test.py`, `modlist_io_test.py` (220 checks/0 failures),
  `vnv_particle_trace_test.py` (3 tests), `tickfix_discover_test.py` (expected skip for missing
  `Fallout3.exe`), `heap_diagnostics_test.py` all pass; `python3 tools/build.py host-check --game
  fnv` compiles 71/71 public host sources; `uv run tools/vnv_audit.py --check-render` verifies
  153/153 sources and all Base/Extended render policy configurations (default 276/276 and
  292/292 loose shaders). `git diff --check` and `git -C upstream/fme diff --check` are clean.
  TTW has fixture/plugin-scanner cases only; no disposable TTW game fixture was installed, so
  TTW live gameplay remains unvalidated.

**Remaining partial/absent features:** Category F skipped Windows-DLL items remain absent for
Base (`Console Paste`, `Climate Control NVSE`, `Viewmodel Shading Fix - NVSE`, `Cell Offset
Generator - NVSE`) and Extended (all Base items plus `High Resolution Screens`, `High Resolution
Water Fog`, `Better Caravan`, `MoonlightNVSE`, `DiaMoveNVSE Patched`, `Cloud Upgrade`). Category C
partial commands/switches and Category B data-only imports remain as classified in
[VNV-PHASE5B-INSTALLATION-AUDIT.md](VNV-PHASE5B-INSTALLATION-AUDIT.md). B42 Optics secondary
cameras are not implemented; natural Climate Control scheduling, Caravan natural hand
resolution, exhaustive recipe/quest coverage, pixel-exact iron-sight alignment and long-session
soak testing remain outside this evidence. These limits are explicit rather than claimed as full
Windows parity.

### Phase 6 starting point — co-save growth and native parity

The Extended Caravan saves passed settlement and reload checks, but their FME
string tables grew substantially. A read-only count of `S` records in the
disposable files gave the following results.

| Save | Bytes | String records | Records containing exactly `Aggression` |
| --- | ---: | ---: | ---: |
| `VNV5BCaravan1.fme` | 1,051,545 | 34,397 | 32,418 |
| `VNV5BCaravan2.fme` | 2,838,758 | 113,693 | 111,402 |

All of those `Aggression` records carry owner 36, mapped to `Vanilla UI Plus.esp`
in these files. This identifies the recorded owner only. Isolate the allocation
path and compare idle, normal gameplay and menu replays before assigning a cause.
Measure long-session behavior and protect existing saves and mutable string IDs.

Next, automate the VCG01/VCG02, crafting, Caravan and ISControl scenarios,
repeat shared interactions on Base, and establish a disposable TTW regression
fixture. Track Category F and C work separately, including Climate Control
scheduling, Better Caravan, viewmodel shading and B42 secondary cameras.
Require new behavior evidence before changing compatibility claims.

### Phase 5B follow-up — Extended New Game and perk handling, 2026-12-24

At that earlier checkpoint Phase 5B was kept open for interactive testing; the closure
results are recorded in the section above. The clean-install results above stand.
The earlier Extended replay selected New but missed Yes in the VUI+ confirmation
dialog. Moving the pointer by `-248 -53` at frame 1750 fixed that on the tested
16:10 display. The isolated Extended profile already had GPStart and GPCombat
on disk. The replay starts from the title screen without loading either save.

* `build/vnv5b/follow/flow.jpg` shows New → Yes, Doc Mitchell, Courier name entry,
  Reflectron and confirmation. In `build/vnv5b/extended/logs/fresh.log` the game
  wrote both autosave and VNV5BIntro (.fos and .fme). Reload restored 919 strings
  and 740 arrays, level 1, menu mode 0 and position (2264.15, 2313.79, 7361.06).
  This covers the first part of character creation, through the mirror.
* FME now queues a same-menu close behind a pending open. This preserves the
  deferred MCM open and avoids reporting a close first when both occur between
  frame hooks. Unrelated closes retain the normal dispatch path.
* The pre-fix run logged 5,133 invalid Action Point Regen argument warnings.
  Enhanced Movement registers a perk for entry point 39. With no weapon equipped
  the engine passes a null filter, so it rejects the modifier. The FME hook at
  `0x88b6f4` passes the default fists weapon from `0x011ca278` only for a null
  weapon on profiles with the Stewie Tweaks INI. This follows Stewie's
  `patchAllowAPRegenModifiersWithNoEquippedWeapon`. Equipped weapons are unchanged.
  The bridge fixture and hook emitter tests passed. The pre-fix log fails the
  new replay verifier on that warning.

**Build boundary.** `fresh.log` used the disposable `build/vnv5b/follow/app` build
with the menu ordering change and the previous 394-site translation. The corrected build under `follow/fixed` includes the AP hook.
The Extended New Game verifier passed on `ap-fixed.log` and both profiles passed
the post-fix regression matrix above.

**Weather and movement probes.** The pre-fix `extended/logs/weather.log` showed
all three queried quests running (NVDLC02RainQuest, RainEnableQuest, EMSprint).
The dry and rainy weather records returned trait 13 values 2 and 4. The current
weather changed from 0200EEB0 to 02010C78, with 0200EEB0 outgoing at 0.07 and
0.34. Forcing rain then dry weather produced 1.00 for each. The direct reference
and nested trait console probes failed to compile. This initial probe also recorded W without Shift or displacement,
with AP steady at 80. The later `rain-refs2.log` and `em-*.log` runs above
supersede these inconclusive results.

For reproduction, run `python3 tests/vnv_new_game.py prepare <dir>`. Use the
isolated launch environment in the installation audit, with `FME_AUTORUN_FRAME=1700`,
`FME_AUTORUN_FILE=<dir>/intro`, `FNV_INPUT_SCRIPT=<dir>/intro-inputs`,
`FME_ECHO_LOG=1` and sufficient time for 9,530 frames. This overwrites two
disposable saves. Run `python3 tests/vnv_new_game.py verify <fnv.log>`.

The [earlier continuation prompt](PROMPT-VNV-PHASE5B-2026-12-24.md) records the
original procedure. Its process and repository status predate the closure above.

## Extended profile before the Base runtime changes, 2026-12-18

The active Viva New Vegas Extended profile has 101 enabled mods and 42 plugins including the game and DLC. The manager's scanner now reports 25 Vanilla, 17 Ready, zero Partial and zero Not yet. Its verdict rules are unchanged. The package snapshot below records an earlier, different installation.

The twelve plugins that gained command coverage are TLD_Travelers, Better Brotherhood, Goodies, ExtraGoodies, AguaFria, DLC Enhancements, Bad Touch, Sunshine On My Shoulders, Vanilla UI Plus, Enhanced Movement, CC - Rain and CC - 3D Rain.

The bridge fixture checks compiled opcodes and exercises handlers against synthetic guest records. A separate headless run used a copy of the profile, isolated user data, the original mod directories and the full plugin order. It entered GSProspectorSaloonInterior, ran player.getav health and exited normally. The run exercised long compiled eval conditions in AguaFria and TLD, the KEYWORDS runner and the nested weather calls in the rain script. The missing-command log was empty.

All 24 recognized startup and load scripts compiled, including the ten that previously failed. The runner invokes the three `gr_` files at startup and logged all seven `ln_` files on postloadgame. These files are outside the plugin scan. The runner still skips `gx_MCMExtender.txt` because it does not recognize the prefix.

* B42Core, B42Optics, B42Inertia, B42Recoil and B42PatternEditor
* SleepWaitHardcoreNeeds, jipimprovedmenu, PipBoyUITweaks, UII and ISControl

The follow-up headless run entered the saloon, saved, reloaded the temporary save and FME co-save, queried health again and exited normally. Health was 200 before saving and 100 after loading. The query checks responsiveness. Save fidelity still needs investigation.

* The installed profile enables MCM Extender and disables The Mod Configuration Menu. Two calls to compile `MCMExtender/InputHandler.gek` then fail on the quest name `MCMScale`. Enabling the base mod alone reproduced the issue. Also adding `The Mod Configuration Menu.esp` to the isolated load order (102 mods, 43 plugins) removed both errors.
* B42 Optics, ISControl, Sleep Wait Hardcore Needs and Pip-Boy UI Tweaks check for UI Organizer 2.30. FME injects some menu extensions but reports version -1. Pip-Boy UI Tweaks also requires ShowOff 182, while FME reports 180. These checks can stop initialization.
* B42 Optics can compile calls to `AttachExtraCamera` and `ProjectExtraCamera`. The port has no secondary camera renderer. The scanner still flags these commands as unavailable.

This run did not verify individual menu, movement, quest or combat interactions.

## Earlier snapshot

Snapshot for Wabbajack package 11.8.26, 2026-12-17. Counts include the game and DLC in each plugin order. The installed profile was a subset of Base. Extended was analyzed offline.

| Profile | Enabled mods | Plugins | Vanilla | Ready | Partial | Not yet |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Installed Base | 21 | 19 | 15 | 4 | 0 | 0 |
| Package Base | 64 | 22 | 18 | 4 | 0 | 0 |
| Package Extended | 143 | 43 | 25 | 6 | 9 | 3 |

The manager's Ready verdict covers the extender calls detected in compiled plugin scripts. Native DLLs, script runner files, condition records, dynamic calls, dependency availability and runtime semantics need separate testing. The scanner's verdict rules are unchanged.

| Installed plugin | Missing commands before | Missing calls before | Missing calls now | Total calls |
| --- | ---: | ---: | ---: | ---: |
| Unofficial Patch NVSE Plus.esp | 52 | 110 | 0 | 586 |
| d20Fixes.esm | 3 | 9 | 0 | 165 |
| d20Consistency.esm | 1 | 1 | 0 | 22 |

There were 54 distinct commands across these plugins. ML Utilities Checker.esm already scanned Ready. It also checks for runtime plugins by name. Verify those checks in game before declaring Base playable.

## Reproduce

Run from the MacBeth root on macOS with the FME submodule, a C compiler, the VNV package, cached archives and original game files.

```sh
python3 tests/modlist_io_test.py
python3 tests/fme_compat_bridge_test.py
uv run tools/vnv_audit.py
```

Pass the package path if there is more than one download. Use `--downloads`, `--mods`, `--data` and `--out` for other installations. The audit writes to `build/vnv-audit` by default. It extracts target plugins to temporary storage, applies Octodiff v1 patches there, and checks output hashes before scanning. It never installs or runs the package.

* `archives.json` lists source hashes, sizes, Nexus IDs, versions and verification results. All 144 Nexus downloads, three HTTP downloads and six game sources matched the package.
* `vnv-base.json` and `vnv-extended.json` contain mod priority, load order, source links by hash and file inventories. The selections record resolved archive path mappings, including nested archives and FOMOD variants. They cannot recover the installer's original button labels. Counts cover loose files referenced by directives and exclude MO2 metadata and hidden files.
* `audit-base.json` and `audit-extended.json` report plugin hashes, masters, missing or late dependencies, scanner totals and top missing commands. The installed section compares the same-named local profile against the package.

| Mods containing | Base | Extended |
| --- | ---: | ---: |
| Binaries | 32 | 41 |
| Settings | 21 | 60 |
| Loose scripts | 3 | 18 |
| Shaders | 4 | 6 |
| Patched directives | 4 | 12 |
| Nested archive directives | 0 | 1 |

## Installation and runtime findings

Both package load orders satisfy all declared masters. The installed profile enables NVMIM - YUP Patch.esp without YUP - Base Game + All DLC.esm and NVMIM.esp. Placement Fixes.esm is also absent. Six original ESMs differ from the Fixed ESMs targets.

A read-only directory left behind by one extraction caused subsequent archives to fail intermittently. Isolating each extraction and repairing permissions on private scratch directories during cleanup staged 24 of the 64 Base mods in a dry run, including YUP and NVMIM. Remaining skips included 32 native or game-root mods, four mods with patches, three settings archives rejected by compatibility filtering and one empty mod. This was the Phase 1 baseline.

An isolated copy of the installed profile with just the two missing master plugins added loaded 21 plugins and exited normally after 40 seconds (2,140 frames). Adding condition evaluators for GetArmorClass, GetInFactionList, GetRadiationLevelAlt and IsSpellTargetAlt removed all eight invalid-condition warnings across six records. Two loose scripts still failed to compile.

* gr_NoExitToMainMenu.txt needs SetOnMenuClickEventHandler.
* ln_ISControl.txt reached ReloadModels after the AuxVar aliases were added. It also uses NIF manipulation commands.

Event callbacks are dispatched on a subsequent frame. Process changes are inferred on entry and some event flags still need parity testing. NPC radiation uses cached rates. The file cache implementation covers INI data. No full playthrough or save round trip was tested.

## Phase 2 installer validation

The installer staged 31 of 64 Base mods using only compatible downloads and read-only access to the six original game masters. A second pass verified all 8,093 staged mod files against the package hashes, including all 17 patched files. This also caught and fixed 13 YUP paths with literal tilde-prefixed subdirectories. The staged set supplies all 22 plugins in the Base order, counting the game's own files.

* Fixed ESMs supplied six patched masters and Placement Fixes supplied nine files.
* ShowOff INI and Stewie_Tweaks-VNV_INI each supplied one patched configuration file. The download filter also admitted standalone JIP LN, JohnnyGuitar and NVTF settings.
* The isolated profile received Fallout.ini and FalloutCustom.ini. The empty FalloutPrefs.ini template was omitted to allow the normal preferences seed.
* The review still excluded 32 mods containing native binaries or game-root files and the empty Cell Offsets entry. This test stopped before profile creation. Existing profiles were unchanged.

## Phase 2 Base runtime validation, 2026-12-18

The 11.8.26 Base profile staged 32 of 64 mods and loaded all 22 plugins in isolation. All 8,096 staged files matched their package hashes. One of the 32 mods is a scripts-only import. The other 31 binary-bearing mods and the empty Cell Offsets entry were skipped. No Windows DLLs were loaded. This check used a private copy of the game and a fresh profile with the package INIs. The installed Extended profile was left active.

The script runner compiled all three files. The two load scripts ran again on postloadgame.

* `gr_NoExitToMainMenu.txt` uses the menu click handler.
* `ln_ISControl.txt` passed the version checks. FME logged three key handlers after the load. Scope alignment and first-person animation quality still need gameplay testing.
* `ln_itr-nvse-mcm.txt` registers `OnMCMUpdate.gek`. Wabbajack imports the script, function and MCM JSON from one verified archive. It excludes the DLL and symbols. FME implements `bMessageBoxQuickClose` for Enter or Space on single-button messages. The other itr options remain unsupported. The Base test used Space on the utility checker's OK button. A separate run changed the isolated INI from 1 to 0, then sent `DispatchEventAlt "MCMExtUpdate" (ar_List "itr-nvse")`. The callback reloaded the setting. This exercised the event without installing the Extended MCM UI.

ML Utilities Checker displayed “All utilities installed!” with the default runtime. Disabling timing fixes with `FNV_NO_TICKFIX=1` made it flag NVTF. An unknown plugin also returned -1. The test measures what this checker requests. It does not establish full Windows plugin compatibility.

| Query | Native coverage |
| --- | --- |
| NVTF | Active frame timing and Havok fixes |
| CrashLogger | Active host fault handlers for SIGBUS and SIGSEGV, using the MacBeth log format |
| MLF | Host open-file limit of at least 4096 |
| Improved Console | Typed output for Get, Is and Has extender queries without their own output |
| UI Organizer Plugin | Menu XML hook with public and private prefabs, reporting the 230 interface for ISControl |

The first four report 0 for presence without a Windows release number. UI Organizer reports -1 until the menu hook runs. The existing JIP, JohnnyGuitar, ShowOff and kNVSE interfaces still supply their own version results.

After entering GSProspectorSaloonInterior and dismissing DLC messages, the game wrote a new .fos and FME wrote its .fme in the same profile Saves directory. Both were read back. Health was 200 before saving and after loading. With profile saves enabled, the VFS maps the exact MO2 `__MO_Saves` directory to the same location as `Saves`. No existing files are migrated.

## Phase 2 gameplay, Base 11.8.26

A headless exercise in GSProspectorSaloonInterior used simulated keyboard and mouse input with console queries. The HUD reported visible. Tab opened Stats (1003), F2 opened Inventory (1002), F3 switched to Data (1023) and Escape opened Pause (1013). Closing the menus returned to gameplay. The exercise dismissed tutorial messages through the message button. No screenshot comparison was performed.

* The test added 24 caps, removed 11, equipped the 9mm pistol and advanced VCG02 from stage 0 to 10 by console. Reloading GPStart restored 13 caps, the pistol and stage 10. This tests quest state persistence. Dialogue branches and quest completion remain untested.
* Before the fix, ModelHasBlock reported the registered request for `##trm`, but GetNifBlockScale returned 0 in first person. The parent `Bip01 Translate` existed only in that view. FME now tracks both player skeletons and reapplies the request when either changes. After the fix the first-person scale was 1. Holding aim, pressing right Shift and releasing aim added and removed the ISControl HUD component. This does not verify pixel alignment.
* Spawning a bloatfly in the saloon exercised combat. One run recorded nine hits, reduced health from 200 to 190.25 and consumed two rounds. Nearby NPCs also participate. Damage and shot counts vary.

### Replay

Run `python3 tests/vnv_gameplay.py prepare build/vnv-replay`. Use a disposable copy of the Base installation, isolated home, profile and user files. Set HOME and CFFIXED_USER_HOME to that home, FNV_ROOT and FNV_USER_DIR to those private copies, and FNV_HEADLESS, FNV_SKIP_LAUNCHER, FNV_SCRIPT_EXT, FME_ECHO_LOG, FME_EVENT_TRACE and FNV_STEAM_DISABLE to 1. Set FME_AUTORUN_FRAME to 600 and FNV_QUIT_AFTER to 100.

1. Launch the game executable with FME_AUTORUN_FILE pointing to the absolute path of the generated setup file. Confirm the GPStart save and co-save exist in the isolated profile.
2. Launch again with FME_AUTORUN_FILE pointing to exercise and FNV_INPUT_SCRIPT pointing to inputs. Run `python3 tests/vnv_gameplay.py verify /path/to/fnv.log` on the second run. The inputs use frame numbers and assume default key bindings and English console output.
3. For the combat save test, remove FNV_INPUT_SCRIPT and point FME_AUTORUN_FILE at roundtrip. This loads GPStart, spawns a bloatfly, adds seven caps, saves GPCombat, removes the caps and reloads GPCombat. Run `python3 tests/vnv_gameplay.py verify-roundtrip /path/to/fnv.log`. The check requires the GPCombat co-save, the restored caps, quest stage, equipped weapon and HUD.

## Next checks

1. Inspect sight alignment visually and test perks, dialogue, quest completion and long play sessions. Track remaining DLL-only rendering, engine and gameplay fixes separately.
2. Retest TTW in game once the two missing mod directories referenced by the local TTW profile are available. The TTW scanner and installer fixtures passed.
3. Retest Extended after the change to the UI Organizer version check. Exercise Enhanced Movement, Bad Touch hazards and CC rain during a weather transition.

## Native fixes in the translated runtime

The Wabbajack installer skips the Windows DLLs. For the nine standalone fixes below it describes the corresponding FME/host behavior in the installation review. Each row covers a specific behavior, and the Stewie row covers only the listed switches.

| Windows mod or INI key | MacBeth behavior |
| --- | --- |
| `FastWeaponLagFix` | Skips the minimum-frame sleep in the weapon HUD timer. It keeps the game's time clamp and leaves the main timer to MacBeth's Tick Fix. |
| `VATSLagFix` | Refreshes targets when VATS requests it, independently of the vanilla two-second check. |
| `MuzzleFlashLightFix` | Sets the light's visibility from the flash's active state each time the game updates that light. |
| `ActorCauseSaveBloatFix` | Omits transient ActorCause lists from new saves. On load, consumes the old records only when their count and version-specific stride fit the enclosing chunk. |
| `ExternalEmittanceFix` | Preserves the color index when cloning unlit shaders and applies sky colors and emissive multipliers during weather transitions. |
| `DepthOfFieldFix` | Runs the game's DoF pass before the first-person model, uses a floating-point target and suppresses the duplicate pass in image space. MacBeth's separate SceneFX DoF setting is unchanged. |
| `ViewmodelShakeFix` | Centers the viewmodel temporarily, aligns the camera to the eye node outside VATS when applicable, and restores the local and world translations before the engine updates the node again. |
| `AlphaFixes` (`Alpha Fixes.dll`) | Preserves engine blend factors/state cache when alpha blending is required and suppresses transparency MSAA on texture effects and `NiParticles` (`FART.ini` `bForcePatchParticles`). |
| `zlibUpdate` (`zlibUpdate.dll`) | Routes supported 32-bit `z_stream` inflate callers through macOS system `zlib` once activated, leaving earlier streams on the translated implementation. |
| Stewie Tweaks | Honors the INI switches for VATS cancellation, lockpick entry, hacking transition, save-menu close, and shorter dialogue and start-menu delays. It also honors NPC light update frequency, unscaled Pip-Boy light and holster holds, harmless-explosion indicator suppression, explosion knockback direction and kill-challenge weapon attribution. |

FME reads the winning Stewie INI at startup. Profiles containing ML Utilities Checker, d20Fixes and d20Consistency enable the nine standalone fixes by default. This detects existing VNV profiles even if their installer skipped every DLL-only mod. Other profiles default to off. Override individual keys under `[Fixes]` in `Data/Config/MacBethVNV.ini` with 0 or 1 and relaunch. For example, `DepthOfFieldFix=0` disables the change to the game's DoF pass. The Stewie switches remain independent of that file.

Additional host and FME updates in the same cycle:

* `upstream/recomp/host/d3dx9.c`: adds a macOS `ImageIO` fallback for TGA/PNG/BMP/JPG textures when a mod supplies non-DDS images.
* `upstream/recomp/host/input.c`: dynamically switches between keyboard/mouse and XInput gamepad on real activity (`input_prefer_keyboard`) so keyboard controls including VATS still respond with a controller connected.
* `upstream/fme/`: bumps reported versions to ShowOff 184, Stewie Tweaks 960 and `MCM Extensions` 1, adds `ToANSIChar` / `GetSpellUsageNumEx`, and deduplicates hoisted lambda/script parameter declarations in `fme_script.c`.

### Base validation on 2026-12-19

The Steam translation included 38 new hook sites. In an isolated 11.8.26 Base profile with all 22 plugins, the startup log reported all seven standalone fixes off with explicit zero overrides and on again after removing the test INI. Both runs retained the 0.25-second NPC light interval and Stewie hold and VATS settings.

The headless Goodsprings run passed the HUD, ISControl, menu, quest and combat checks. Health fell from 200 to 190.25 and ammunition from 120 to 118. The GPCombat test restored 20 caps after a temporary reduction to 13, stage 10 of quest 0010A214 and equipped form 000E3778. The game wrote and read the matching FME co-save. Both the initial and final runs warned about a missing `RagdollConstraint\Default.rdt`, an action link outside a menu trait and conflicting blend values in `2hlattackloop.kf`.

One earlier replay entered VATS mode 2 and reached menus 1056 and 1059. The final build's replay kept reporting mode 0 even with the weapon drawn. The crosshair reference stayed on 00107D91 while the spawned creature was in combat. Target refresh and cancellation still need a repeatable in-game test.

The guest-memory tests check weather colors, material parameters, DoF call ordering, viewmodel translation restoration, save chunk boundaries, timer selection, VATS refresh requests, light flags and hit attribution. These checks do not measure lighting parity, long-term save growth or differences in frame times with the Windows plugins.

Engine Optimizations, Depth Resolve, shader loading, viewmodel shading, climate, terrain and LOD still need dedicated work.

## Extended Phase 1 & Phase 2 validation, 2026-12-20

Phase 1 and Phase 2 closed the remaining script-runner, UIO 2.30, Wabbajack staging, and extender command gaps for Viva New Vegas Extended:

* **Wabbajack staging (`macos/FNVWabbajackInstall.m`, `macos/FNVWabbajack.m`)**: added nested archive extraction (`ArchiveHashPath` up to 5 segments) and allowed `The Mod Configuration Menu` data files on `FalloutNV` while skipping only `NVSE/Plugins/MCM.dll` (and `.pdb`).
* **FME Phase 1 (`upstream/fme/fme_expr.c`, `fme_jip.c`)**: added the `gx_` exit-game script-runner prefix, `SaveCachedIniFile` / `SaveCachedIni` with `../` path resolution and parent directory creation, `ini_loaded` capacity bumped to 128, automatic sorted merging of `Data/NVSE/Plugins/Tweaks/INIs/*.ini` over `nvse_stewie_tweaks.ini`, and UIO 2.30 manifest parsing (`;`, boolean conditions, `#..\ySI\ySI.xml`, `prefab::Menu::Elem`, and recursive `@Prefabs/...` injection).
* **FME Phase 2 (`upstream/fme/`)**:
  * **Enhanced Movement**: `ReleaseButton`, `IsHostilesNearby`, `IsAiming`, `IsBlockingOrAiming`.
  * **SleepWaitHardcoreNeeds**: `GetSleepWaitMenuState` (`SleepWaitMenu` `0x011da920 + 0x45`).
  * **MCMExtender**: full `AuxStringMapArray*` family (13 commands + short aliases, `AUX_STR = 4` aligned with `fme_cosave.c`), `GetJohnnyPatch`, `GetStringSetting`, `IsBaseForm`, `SetGlobalVariable`, `SetValueAlt`, `ClickMenuTile`, `SetScriptDisabled`, `GetStringUIDimensions`, `ListAddArray`, `RunScriptSnippet`, optional 2nd arg on `GetCursorPos`, and alias `GFFM` -> `GetFormFromMod`.
  * **PipBoyUITweaks & UII**: `GetBaseActorValueAlt`, `GetLevelUpMenuPoints`, `GetEquippedItemRefs`, `GetEquippedWeaponRef`, `GetCalculatedEquippedWeight`, `GetCalculatedItemValue`, `GetArmorEffectiveDT`, `GetArmorEffectiveDR`, `GetAddictionEffect`, `GetAddictionChance`, `GetIngestibleFlag`, and alias `GetGS` -> `GetNumericGameSetting`.
  * **Compiler/EDID**: added `TESForm::GetFormByEditorID` fallback in `fme_compile.c`, built-in `FalloutNV.exe` EDIDs (`BobbyPin` -> `0x0A`, `UMON` -> `0x14F`), and `if eval` routing for short `if`/`elseif` conditions with parenthesized NVSE arguments in `fme_script.c`.

In the isolated 103-mod / 43-plugin headless Extended run (95 s, 3,806 frames):

* All 26 startup/load scripts and all dynamic `.gek` scripts (`MCMExtender`, `PipBoyUITweaks`, `SleepWaitHardcoreNeeds`, `UII`) compiled with zero errors.
* `fme_missing.tsv` was empty (0 missing commands across all 43 plugins).
* `MCM Extender: Loaded 8 mod menus.` (`HUDMainMenu/_MCMExt+Version = 1.63`), 209 UIO 2.30 prefabs loaded and injected across 7 menus, and `Tweaks/INIs/*.ini` overrides returned `225`, `1`, `1`.
* `VNVExtPhase2.fme` co-save round-trip (114 strings, 2,685 arrays) restored caps `25 -> 15 -> 25` with `HUDMainMenu/visible = 1` and clean exit (`0`).
* The earlier `health 200 -> 100` change after reload matches `AguaFria.ini` (`iHealthEnduranceBonus = 10`) applying on `postloadgame`.

## Interactive gameplay fixes (Base & Extended), 2026-12-20

Interactive testing of Viva New Vegas Base reported no obvious bugs. Testing of Viva New Vegas Extended uncovered and resolved five runtime/engine issues:

* **Save/load freeze, stuck movement, and dark windows (`upstream/fme/fme_jip.c`, `fme_expr.c`, `fme_arrays.h`, `fme_nvse_arrays.c`)**:
  * `vnv_reset()` now preserves session-persistent JIP LN / non-flush-on-load JohnnyGuitar event handlers, descriptions, timer/click handlers, and `InsertNode` definitions across loads while still clearing transient state (`ntimers`, `controls_down`, `nlater`, `emittance_weather`, `npending`, `cells`, and `nodes[i].applied`).
  * Added `fme_delayed_clear()` on LoadGame/NewGame and transition-based `array_var` refcounting (`fme_arr_retain`/`fme_arr_release`, pinned co-save arrays, `free_hint` reuse) to stop per-frame array leaks.
* **Main-menu `MenuMode 4` (`upstream/fme/fme.c`)**: implemented JIP LN's `MenuMode 4` check (`StartMenu` `0x011daac0` non-null and `!(flags & 1)` at `+0x1a8`) on block table `0x0118e318` and `FME_TABLE` `MenuMode` (`0x1024`).
* **Long `if eval` expressions (`tools/script_ext_patches.py`)**: added `_FNV_140525_EVAL_BUFFER_FIXES` expanding vanilla `ScriptRunner::EvalExpression` (`0x00593db0`) frame from `0x34c` to `0x2400` (`exprCopy` at `[EBP-0x1400]`, `tokenBuf` 4096 B at `[EBP-0x2400]`), fixing `UPNVSEPQuestSCRIPT` aborting at line 54.
* **Lambda variable aliasing (`upstream/fme/fme_script.c`)**: seeded `s2 + 0x24` (`varCount`) and `s2 + 0x28` (`type/flags`) from `parent_cd` before `FNV_COMPILE` in `fme_compile_lambda()`, fixing duplicate variable IDs that aliased `aForE` onto `sMessage` in `gr_MCMExtender.txt` (eliminating the false `Requirements Checker` `SMSpineBreaker` popup), plus a NULL guard in `build_edids()`.
* **Flat brown terrain LOD in Goodsprings (`tools/script_ext_patches.py`)**: added `_FNV_140525_LOD_LANDSCAPE_FIXES` at `L_b68b19:` in `BSShaderPPLightingProperty::CheckSpecular` (`0x00b68b10`) to skip specular setup and clear `SF1_SPECULAR` when `SF2_LOD_LANDSCAPE` (`+0x24 & 0x2`) is set. Matches *LOD Fixes and Improvements* v1.3.0+ for DXT5 terrain LOD normal maps (`VNV Pre-Generated Terrain LOD`), preventing unclipped `level4` LOD meshes from rendering over loaded cells.

Verification:

* Unit tests (`tests/script_ext_patch_test.py`, `tests/fme_vnv_test.c` including `test_vnv_load_persistence_and_arrays()`, and `python3 tools/build.py host-check --game fnv`) pass.
* Headless Goodsprings verification with all 103 mods / 43 plugins (including `VNV Pre-Generated Terrain LOD`) confirmed ground `flat_ratio` dropped from `0.561` to `0.004`, and interactive testing confirmed exterior textures, save/load, movement, and Doc Mitchell's window lighting all work cleanly.

## Addendum, 2026-12-22 — coverage of the full Wabbajack package

At MacBeth `679a6c8` and FME `5e89f0e`, the remaining work centers on native behavior and the data shipped alongside DLLs. After the December 20 tests, `b33f24e` fixed DialogMenu collapse during UIO fragment injection, `bd1a27c` added deterministic folder IDs and install reuse, and `437b379` fixed kNVSE blend smoothing during lockpicking. The findings below come from a fresh package scan and a comparison with the installed Extended profile. Gameplay evidence comes from the earlier runs.

### Package 11.8.26 and the installed profile

`uv run tools/vnv_audit.py` verified all 153 sources. Both plugin orders satisfy their declared masters. The local Extended profile matches all 43 target plugin names, hashes and load positions. The Base installation counts come from the isolated run above. Only Extended had a local VNV profile at this check.

| Measure | Base | Extended, including Base features |
| --- | ---: | ---: |
| Enabled mod entries in the package | 64 | 143 |
| Entries staged, including data-only imports | 32 | 103 |
| Entire entries omitted due to native code | 31 | 39 |
| Empty Cell Offsets entry | 1 | 1 |
| Mixed entries imported selectively | 1 (itr) | 2 (itr and MCM) |
| Package ESP/ESM scan, including game and DLC | 18 Vanilla + 4 Ready | 25 Vanilla + 18 Ready |
| Mods with Windows DLLs | 32 | 41 |
| DLLs with some corresponding behavior identified | 21 | 22 |
| DLLs with no dedicated equivalent identified | 11 | 19 |

The last two rows are a source review by mod. One implemented behavior qualifies for the first group. The counts measure neither feature parity nor engineering effort. The scanner checks extender calls in compiled plugins. It cannot detect omitted DLL behavior, inactive settings or missing rendering assets.

### Native coverage by mod

* **Nine targeted fixes** are listed in the native runtime table above, including Alpha Fixes and zlib Update. Each covers the behavior described there.
* **Five host services** cover parts of NVTF, Mod Limit Fix, Crash Logger, Improved Console and UIO. The utility checker can detect those services.
* **Seven more Base mods** have partial equivalents. FME implements commands and runtime behavior for JIP LN, JohnnyGuitar, ShowOff and kNVSE, selected Stewie switches, and itr message quick-close. The landscape specular fix covers one part of LOD Fixes and Improvements.
* **Extended adds MCM** through the imported ESP, UI and configuration files plus FME commands. The earlier run loaded eight mod menus. Per-menu editing and persistence still need validation.
* **Eleven Base mods need dedicated review or implementation.** Engine and utilities include hNVSE, Engine Optimizations, Console Paste and Cell Offset Generator. Rendering and gameplay include Shader Loader, Depth Resolve, LOD Flicker Fix, Vanilla Plus Terrain, Climate Control, Viewmodel Shading Fix and Third Person Aim Fix.
* **Seven further Extended mods still need dedicated review or implementation.** They are High Res Local Maps, High Resolution Screens (HDPipboy), Better Caravan, MoonlightNVSE, High Resolution Water Fog, DiaMoveNVSE Patched and Cloud Upgrade. Vanilla Plus Particles was completed in Phase 5A below.

### Data and settings missed by a plugin scan

`macos/FNVWabbajackInstall.m` rejects an entire mod when it encounters native code or game-root files, with specific data import rules for itr and MCM. The `nativeServices` descriptions explain selected replacements in the review. The installer can still omit other files from those mods.

For a data comparison, resolve each visible `mods/` directive by case-insensitive relative path in MO2 priority order. Exclude `meta.ini`, hidden files, DLLs and PDBs. Compare the winning package hashes with the same paths in enabled local mod folders, including the itr scripts-only folder. This measures the mod layers before game files and overwrite.

* Extended had **13,174 matching paths, 362 absent and zero differing hashes**. The missing files include 284 compiled shaders (219 LOD Flicker Fix, 33 Vanilla Plus Terrain, 30 Vanilla Plus Particles and 2 Depth Resolve), 62 Stewie files and 16 other files. Base would omit 355 winning companion files under the same rules, including 274 compiled shaders. Shader counts account for overlapping paths.
* After applying the package's sorted `Tweaks/INIs` overrides, Stewie's `[Tweaks]` section has **103 Base and 175 Extended** distinct Boolean keys set to 1. `fme_load_native_fixes()` consumes ten of those directly. Other code paths may reproduce behavior independently. Some switches control related features. Review them by effect before estimating the work.
* Both profiles enable **18** Boolean keys in itr's `[Tweaks]`. `fme_reload_itr()` handles `bMessageBoxQuickClose`. Check `bVATSProjectileFix` separately from VATS target refresh, input switching and cancellation.
* The package supplies `NVSE/Plugins/jip_nvse.ini` under `[GamePatches]` with nine Boolean options enabled. `opt_patches_init()` reads `jip_ln_nvse.ini` under `[Patches]`. Also inspect `c_get_johnny_patch()`, which reports fixed patch IDs. Verify the actual effects as well as query results.

### Remaining work in priority order

1. **Track the full package in the installer and audit.** Show which files were imported, which behaviors the host provides, and which are partial or missing. Preserve compatible data from mixed archives with explicit per-mod rules, hash checks and original priority. Review `__Files Requiring Manual Install` and `__Vanilla BSAs Patcher` separately, including `nvse_config.ini` and `Fallout - Misc.vcdiff`. Determine which outputs the Mac runtime needs. Cell Offsets has no files in this manifest.
2. **Verify active settings and gameplay.** Resolve the JIP mismatch, then audit the enabled Stewie, itr, JohnnyGuitar, ShowOff and NVTF options against implementation and tests. Prioritize combat, movement, saves, camera and menus. Exercise Third Person Aim Fix and the outstanding engine utilities. Replay `vats` with `vats-inputs` from the replay generator and run `python3 tests/vnv_gameplay.py verify-vats /path/to/fnv.log`. A diagnostic run reached targeting, dismissed the tutorial and returned to play. Repeat on the current build with a controller connected, then test a queued attack and projectile impact.
3. **Restore the rendering path.** Verify loading and precedence of loose shaders, including Blood Decal Flashing Fix and Vanilla Plus Tonemapper already staged as data. Validate depth, distant terrain, viewmodel shading, particles, water, clouds and lighting against matched scenes. Check transitions and frame times alongside screenshots.
4. **Validate both lists end to end.** Install each profile afresh through the manager, rerun the package and gameplay checks, and exercise MCM persistence, ISControl sight alignment, Enhanced Movement, Bad Touch, CC rain, dialogue, quests, Caravan and repeated save/load cycles. Record results per feature and retest TTW for regressions in shared hooks.

### Phase 3 selective imports, 2026-12-22

The counts above describe the installation before selective imports. The Wabbajack installer now selects known data paths from 14 additional mixed mods in Base and 20 in Extended. The gallery uses **Load Package…** for the VNV compatible-only selection because the public archive report lacks destination paths. **Data only** identifies selected files from mixed mods. The review preserves MO2 names and priority and explains native coverage where available.

| Mixed mods in 11.8.26 | Base | Extended |
| --- | ---: | ---: |
| Previously imported (itr and, for Extended, MCM) | 1 | 2 |
| Newly imported mods | 14 | 20 |
| New files across individual mod folders | 359 | 395 |
| Additional winning paths after overrides | 355 | 362 |
| Total verified files from mixed mods, including previous imports | 362 | 421 |

The isolated check inspected the full package to build the compatible download queue, then staged the original mixed-mod directives with the cached archives for each profile. All selected paths and hashes matched, including both sources for Stewie Tweaks. Shared mods kept identical folder IDs. Removing the second Stewie source excluded that mod and preserved the other 21 mixed imports in Extended. The test covered staging through the installer API. Fresh profile creation, in-game shader loading and the runtime behavior of the omitted DLLs still need separate validation.

### Phase 3 runtime configs and loose shader loading, 2026-12-22

> [!NOTE]
> These changes supersede the earlier `jip_ln_nvse.ini` / fixed-`GetJohnnyPatch` / missing-shader-loader findings in the addendum above (those paragraphs are preserved as the pre-Phase-3 baseline). Phase 3 was committed and pushed (`MacBeth` `1bb66d9`, `upstream/fme` `3f8647d`).

FME now consumes the native plugin configurations and loose shaders staged by Phase 3 across both Viva New Vegas Base and Extended:

* **JIP LN & JohnnyGuitar configs (`upstream/fme/fme_jip.c`)**:
  * `opt_patches_init()` now reads `Data/NVSE/Plugins/jip_nvse.ini` (`[GamePatches]` and `[Patches]`) on top of the legacy `jip_ln_nvse.ini` fallback, adds the remaining standard keys (`bSneakBoundingBoxFix`, `bLoadScreenFix`, `bNPCWeaponMods`, `uWMChance*`, `bEnableNVACAlerts`), and aliases `bEnableBigGunsSkill` ↔ `bEnableBigGuns` and `bQttSelectShortKeys` ↔ `bQttSelect`.
  * `GetJohnnyPatch` follows the VNV JohnnyGuitar command table. IDs 1 and 2 return 1 and 0. IDs 3–8 read `[MAIN]` in `JohnnyGuitar.ini` in this order — `bFixFleeing`, `bFixItemStackCount`, `bFixNPCShootingAngle`, `bNoMuzzleFlashCooldown`, `bReset3rdPersonCamera`, `bJIPFixes`. Profiles without this file retain the previous FME defaults. These queries report preferences. Each corresponding engine fix needs its own implementation check.
* **Recovered native plugin configs (`upstream/fme/fme_jip.c`, `hooks.txt`, `fme_nvse_strings.c`)**:
  * **HighResLocalMaps (`Data/NVSE/Plugins/HighResLocalMaps.ini`)**: maps `[Main] iResScale` (`0 → 256`, `1 → 512`, `2 → 1024`) and applies it at startup via hooks `0xb6cfeb` and `0xb6d01c` (overridable via `MacBethVNV.ini` `[Fixes] HighResLocalMaps`), reporting version `12` in `fme_plugin_version()` / `IsDLLLoaded`.
  * **Alpha Fixes (`Data/NVSE/Plugins/FART.ini`)**: auto-enables when `FART.ini` is present (not only via the 3-ESM Base signature), still overridable via `MacBethVNV.ini` `AlphaFixes=0`.
  * **UIO (`Data/uio/settings.ini`)**: honors `[General] bDebugMode` to trace accepted prefab injections.
  * **itr (`Data/config/itr-nvse.ini`)**: additionally honors `bConsoleLogCleaner` on startup.
  * **Companion settings** include `LOD Fixes.ini`, `config/ThirdPersonAimFix.ini`, `hNVSE.ini`, `MoonlightNVSE.ini`, `ShowOffNVSE.ini`, `CloudUpgrade.ini`, `BetterCaravan.ini`, `DiaMoveNVSE.ini`, `improved_console.ini` and `NVTF.ini`. ShowOff cached reads accept both slash styles for INIs directly under `../NVSE/Plugins/`. The cache exposes settings to scripts independently of each DLL's gameplay or rendering behavior.
* **Loose shader loader & gated native `LODFlickerFix` (`upstream/fme/fme_jip.c`, `hooks.txt`, `fme_nvse_strings.c`)**:
  * Hooks `ShaderPackage::GetShader` (`0x00b7fac0`) to resolve `Data/Shaders/Loose/<name>` through the VFS in MO2 priority order, packing validated D3D9 bytecode inline into a cached guest `RawShader` (`0x104 + len`), initialized lazily before frame 0 (`fme_early_render_config_init()`), and reporting `Fallout Shader Loader` version `140`.
  * Validates stage, version, alignment, END token and bounds of leading CTAB records. The dependency filter defers `ISDOF` (Depth Resolve), terrain constants such as `LandSpec` and `LandLODSpec`, and particle variants using additional depth and transform parameters. Deferring an override lets the original package lookup run. Five Extended `NOLIGHT*SOFT.pso` names have no matching entry in `shaderpackage019.sdp`.
  * Implements the five **LODFlickerFix** Reverse-Z hooks (`0xe6b9b5`, `0xb4f938`, `0xe88780`, `0xe6cb0a`, `0xe6cbd0`) behind `[Fixes] LODFlickerFix=1` in `Data/Config/MacBethVNV.ini` (off by default until Reverse-Z is validated visually alongside terrain/particle shader overlaps), gating stripped-CTAB `.vso`/`.pso` shaders cleanly on the same switch.

### Session progress summary (2026-12-20 → 2026-12-22)

| Area | Status | Notes |
| --- | --- | --- |
| VUI+ `DialogMenu` 1-line collapse (`b33f24e` / FME `afb1b48`) | Done & verified in-game | Fixed UIO fragment injection for `@Prefabs/...` targets; pushed to `MacBeth` `main`, `FNV-Mac-Extension` `macbeth`, and PR #11 (`5d5cc82`). |
| Phase 3 selective Wabbajack imports | Done (uncommitted) | 14 new mixed mods in Base, 20 in Extended (`macos/FNVModlistIO.*`, `FNVWabbajack*`, `tests/modlist_io_test.m`). |
| Phase 3 native INI loading (`jip_nvse.ini`, `JohnnyGuitar.ini`, `HighResLocalMaps.ini`, `FART.ini`, `uio/settings.ini`, `itr-nvse.ini`, companion INIs) | Done (uncommitted) | Covered by `test_vnv_phase3_configs_and_shaders()`; pending runtime smoke test after rebuild. |
| Phase 3 loose shader loader (`0x00b7fac0`) + CTAB compatibility filter | Verified in the FME bridge | Standalone overrides load by default. The original lookup handles deferred names. Visual verification is pending. |
| Native `LODFlickerFix` Reverse-Z hooks | Implemented, gated off | Enable via `Data/Config/MacBethVNV.ini` `[Fixes] LODFlickerFix=1` for visual validation. |
| Companion-DLL shader constants (`DepthResolve`, `VanillaPlusTerrain`, `VanillaPlusParticles`) & remaining companion DLLs (`MoonlightNVSE`, `CloudUpgrade`, `BetterCaravan`, `DiaMoveNVSE`, `HDPipboy`, `HighResWaterFog`, `ViewmodelShadingFix`, `ClimateControl`, `ConsolePaste`) | Constants and particles implemented in Phase 5A | Depth Resolve, Vanilla Plus Terrain and Vanilla Plus Particles have native providers in Phase 5A below. The remaining companion DLLs still need dedicated implementation or verification (`hNVSE`, `ThirdPersonAimFix`, and `EngineOptimizations` resolved in Phase 4 below). |

Verification:

* `tests/fme_vnv_test.c` (`test_vnv_phase3_configs_and_shaders()`), `tests/fme_compat_bridge_test.py`, `tests/emit_hooks_test.py`, `tests/modlist_io_test.py` (200 checks), and `python3 tools/build.py host-check --game fnv` (70 arm64 host sources) all pass.
* Full translated app rebuild and in-game visual verification (Base & Extended profiles) remain the next step to exercise the new `hooks.txt` sites live.

### VNV 11.8.26 package verification

Run `uv run tools/vnv_audit.py --check-render` with the local Wabbajack downloads. The check uses the same archive and reconstructed-file hash checks as the plugin audit. It stages the winning files in temporary directories in profile order, points the bridge VFS at those directories, and runs each policy in a fresh guest. The test requests every staged name and compares the bytes of each returned `RawShader` to the source file. The installed profiles stay untouched.

| Profile | Winning shaders | Default | Experimental Reverse-Z | Diagnostic only | Local map |
| --- | ---: | ---: | ---: | ---: | --- |
| Base | 276 | 2 | 241 | 276 | Game default |
| Extended | 292 | 8 | 227 | 292 | 512 × 512 |

The default set contains Blood Decal Flashing Fix in both profiles and Vanilla Plus Tonemapper in Extended. Reverse-Z adds 239 LOD Flicker Fix files in Base and 219 in Extended. Twenty vertex shaders from Vanilla Plus Particles take precedence in Extended. Both profiles include 49 LOD pixel shaders with a 2.1 version token, also found in the original shader package.

The diagnostic run uses `AllowUnsafeLooseShaders=1` only in the temporary fixture. It bypasses dependency checks while preserving bytecode format checks. These counts measure loading in the bridge. Rendering still requires the native parameters for 2 Depth Resolve and 33 terrain shaders in both profiles, plus 30 particle shaders in Extended.

For live checks, rebuild the translated application with the updated hooks and start with the default policy. Compare decals, HDR transitions and local map detail. Use `FME_SHADER_TRACE=1` for per-file decisions in the log. Test `LODFlickerFix=1` separately against the same views, including distant terrain, water and particles. The loader reads the render settings once per process, so restart between policies. `ShaderLoader=0` disables both loose overrides and Reverse-Z.

### Phase 3 gameplay rendering checks, 2026-12-22

Tested disposable VNV 11.8.26 profiles on mtld3d at 1280×720 with MSAA 4x and MetalFX Spatial. For headless launches, copy the profile plugins.txt into the isolated FNV_USER_DIR/LocalAppData/FalloutNV before launching. The launcher normally synchronizes these files. Discarded initial runs where only the ten official plugins were active.

| Profile | Plugins read by FME | Standard overrides | Reverse-Z overrides |
| --- | ---: | ---: | ---: |
| Base | 22 | 2 | 217 |
| Extended | 43 | 8 | 203 |

Goodsprings terrain, distant hills, houses, fences and HUD remained visible through camera turns in both modes. Counts reflect actual engine requests. The dependency filter stayed on. SceneFX now reads the projection convention for depth linearization and sky masking, including MSAA. Apple frame generation converts its depth copy to forward depth. The Metal regression test compares the two depth debug images within one 8-bit level per channel.

The first Base saloon shots triggered dialogue and a DLC prompt. Extended COC placed the view outside the interior in both modes. The replay now uses the interior door reference and a floor position, checks the final height and flags interrupted runs.

Generate render-base and render-extended via the existing gameplay prepare command. Use a disposable GPStart in Goodsprings, FME_SHADER_TRACE=1, FNV_RECORD and the matching FME_AUTORUN_FILE. Run `python3 tests/vnv_gameplay.py verify-render fnv.log` with `--extended` and/or `--reverse-z` as applicable. Review the recording separately.

### Phase 3 door, water, particles, and combat matrix, 2026-12-22

Validated all four combinations (**VNV Base** and **VNV Extended**, each with `LODFlickerFix=0` Standard and `LODFlickerFix=1` Reverse-Z) in disposable profiles rebuilt with the fixes below (`0` traps across all four runs, SceneFX depth convention matching `reverse_z=0`/`1` in every frame):

| Matrix run | Plugins | Loose overrides | Door transition (`0010636F` → `00106185`) | Water (`CallvilleBay`, `XCLW=2600`) | Particles & combat (`GoodspringsSource`) |
| --- | ---: | ---: | --- | --- | --- |
| Base Standard (`LODFlickerFix=0`) | 22 | 2 (`GDECAL.*`) | `TapControl 5` → `GetInCell=1`, `Z=3456.57` | Clean water, reflections, shoreline, pier | Campfire, Flamer fire/smoke (`200→187`), 9mm (`60→58`), blood decals, 18 `HitMe` / 52 shots |
| Base Reverse-Z (`LODFlickerFix=1`) | 22 | 217 | `TapControl 5` → `GetInCell=1`, `Z=3456.57` | Clean water, reflections, shoreline, pier | Campfire, Flamer fire/smoke (`200→187`), 9mm (`60→58`), 12 `HitMe` / 48 shots |
| Extended Standard (`LODFlickerFix=0`) | 43 | 8 (`GDECAL.*` + 6 HDR) | `TapControl 5` → `GetInCell=1`, `Z=3456.65` | Clean water, reflections, shoreline, pier | Campfire, Flamer (`200→195` prior pass), 9mm (`77→76`), blood decals, 12 `HitMe` / 27 shots |
| Extended Reverse-Z (`LODFlickerFix=1`) | 43 | 203 | `TapControl 5` → `GetInCell=1`, `Z=3456.67` | Clean water + sharper Fortification Hill rock LODs without forward-Z terrain clipping | Campfire, Flamer fireball (`200→195` prior pass), 9mm (`77→76`), Barton Thorn plasma bolts, 15 `HitMe` / 35 shots |

* **Bug found and fixed during Extended `GoodspringsSource` validation:**
  * Entering `GoodspringsSource` in VNV Extended triggered a 100% reproducible `TRAP (thread 1)` at `0x4d043e` (`ExtraContainerChanges::Data::HasPlayableItems`) when iterating Barton Thorn's (`00157C8F`) inventory (`entry->type == 0x8`).
  * Hardware watchpoint traced the overwrite to `gmalloc_u` writing a `gheap` header (`size=8`, `class=1`) into `FormHeap` (`0x03070974`): `AguaFria.esm`'s `BaseRemoveItem` calls hit `vlist_erase` in `upstream/fme/fme_jip.c`, which passed game-owned `FormHeap` pointers (`< 0x40000000`) to `fx->free` (`gfree`), and `gfree_u` in `upstream/recomp/host/gheap.c` had no production range/alignment guard and pushed `0x03070974` onto `gheap`'s `freelist[1]`.
  * **Fixes applied:**
    * `upstream/recomp/host/gheap.c`: added `gheap_owns()` (`[HEAP_LO + HDR, brk_)` and 16-byte aligned) in production `gfree_u`, `gsize_u`, and `grealloc_u` (preserving `-DFNV_HEAP_DEBUG` `allocation_check` behavior).
    * `upstream/fme/fme_jip.c` (`vlist_erase`), `upstream/fme/fme_nvse_forms.c` (`gl_remove_next`, `GenericDeleteForm`), and `upstream/fme/fme_nvse_input.c` (`lremove_at`): release `< 0x40000000` game-owned `tList` nodes/entries through `FormHeap_Free` (`0x00401030`) when `fx->call` is active instead of `gfree`.
    * `upstream/fme/fme_nvse_refs.c` (`token_add`): avoid allocating an empty `ExtraDataList` when `health == -1.0f` and no owner/rank/script extra data is needed (`AddItemAlt` on ammo/misc/aid).
    * Added regression tests in `tests/heap_diagnostics_test.c`/`.py` (`foreign-free`) and `tests/fme_vnv_test.c` (`FormHeap_Free` dispatch in `c_baseremove`).
* **Visual comparison & policy:** Standard and Reverse-Z rendered door transitions, saloon interiors (including Extended volumetric window light shafts), Lake Mead water/reflections/shoreline, campfire/Flamer/plasma particles, blood decals (`GDECAL.*`), first-person viewmodels, and HUD cleanly with no depth-sorting or SceneFX artifacts; in Extended Reverse-Z, distant Fortification Hill rock object LODs rendered cleanly over landscape LOD without forward-Z clipping. Keep `LODFlickerFix` opt-in (`[Fixes] LODFlickerFix=1` in `Data/Config/MacBethVNV.ini`) while VATS/third-person/interior edge cases and the deferred Vanilla Plus Terrain/Particles native constant providers remain open.

### Phase 4 engine & gameplay audit and implementation, 2026-12-22

Audited every winning INI across VNV 11.8.26 **Base** and **Extended** (applying `modlist.json` priority + sorted `Tweaks/INIs/*.ini` overrides):

| Mod / INI | Active keys (Base / Extended) | Phase 4 resolution |
| --- | --- | --- |
| **hNVSE** (`NVSE/Plugins/hNVSE.ini`) | `[Main] bMergeRegionLists=1` | **Implemented natively** (`0x4151fd` in `ExtraDataList::Load` `XCLR`, `fme_hnvse_merge_xclr`): lazily loads `hNVSE.ini` before frame 0 and merges prior `ExtraRegionList` (`kExtraData_RegionList=4`) entries into the incoming `TESRegionList` via `TESRegionList::AddRegion` (`0x4f6600`) before `SetRegionList` (`0x41bbd0`). Verified live in VNV Extended (`hNVSE: merged 25 XCLR cell region list(s)` on Goodsprings load with `Strip Lights Region Fix.esm` + `YUP`). |
| **Third Person Aim Fix** (`config/ThirdPersonAimFix.ini`) | `[Main] iBlend=100` | **Implemented natively** (`0x5237f8` in `TESObjectWEAP::Fire`, `fme_third_person_aim_fix`): when `shooter == g_thePlayer`, 3rd-person (`+0x64b != 0`), VATS mode != 4, and `iBlend > 0`, blends muzzle yaw/pitch (`[ebp-0x20]`/`[ebp-0x60]`) toward player crosshair aim (`rot.z + f6e4`, `rot.x`, matching 1st-person `0x5237b0..0x5237d8`) with shortest-arc yaw wrap. |
| **Engine Optimizations** (`Tweaks/MenuConfig/InlineVanillaFunctions.json`) | 9 x86 inlining categories (0 gameplay keys) | **Superseded by MacBeth AOT arm64 + host optimizations**: the Windows DLL only micro-inlines vanilla x86 helpers at runtime and carries no gameplay/script semantics; MacBeth compiles the game AOT to arm64 (`-O1/-O2`) alongside native host O(1) topic lookup, system zlib, mtld3d, and gheap. |
| **NVTF** (`NVSE/Plugins/NVTF.ini`) | 12 keys (`bGTCFix`, `bFPSFix`, `bfMaxTime`, `iMaxFPSTolerance=300`, `bFastExit`, `bSpiderHandsFix`, `bModifyDirectXBehavior`, `bRedoHashtables`, `bResizeHashtables`, `bEnableThreadingTweaks`, etc.) | **Covered by MacBeth runtime + `rt_dispatch.c`**: `rt_fallout_tickfix` already covers `bGTCFix`, `bFPSFix`, `bfMaxTime` (300 Hz safe floor), and framerate-independent Z-key grab pull; Phase 4 adds `rt_tickfix_slowmo_fmaxtime` in `upstream/recomp/rt_dispatch.c` to scale `fMaxTime` proportionally during `TimeGlobal` slow motion (VATS / Turbo / Implant GRX / `sgtm < 1.0`, floored at `1/600 s`). DirectX/hashtable/fast-exit/threading keys are Windows/D3D9-specific and superseded by mtld3d + macOS host runtime. |
| **itr-nvse** (`config/itr-nvse.ini`) | 19 `[Tweaks]` keys (18 Boolean + `iInlineGlyphVisualScalePercent=88`) | **8 implemented natively** (the three combat fixes below, `bMessageBoxQuickClose`, `bConsoleLogCleaner`, `bSlowMotionPhysicsFix` via `rt_tickfix_slowmo_fmaxtime`, `bKillActorXPFix` at `0x5be379` preventing XP on already dead/dying or player targets, and `bGetLineOfSightCrashFix` at `0x59ca29` guarding null cells/SceneGraph/BaseProcess). Remaining 11 (`bAltTabMute`, `bSaveFileSize`, `bLockpickOwnerKarmaFix`, `bDoorPinchFix`, `bDoorPackageOwnershipFix`, `bMusicResetOnLoad`, `iInlineGlyphVisualScalePercent`, and 4 remaining null-deref guards) tracked for follow-up. |
| **JIP LN** (`NVSE/Plugins/jip_nvse.ini`) | 12 `[GamePatches]` keys (`bIgnoreDTDRFix`, `bDoublePrecision`, `bProjImpactDmgFix`, `bGameDaysPassedFix`, `bHardcoreNeedsFix`, `bNoFailedScriptLocks`, `bQttSelectShortKeys`, `bVoiceModulationFix`, `bSneakBoundingBoxFix`, `uWMChance*`) | **3 active natively** (`bProjImpactDmgFix` at `0x9b7e14`, `bIgnoreDTDRFix` at `0x9b5c2d` & `0x9b60ca` in `ActorHitData::CalculateDamage`, zeroing DR and DT when `weap->flags1 & 0x08` and synced with `SetOptionalPatch`; `bDoublePrecision` is already native in `fme_expr.c`). Remaining 9 optional patches tracked for follow-up. |
| **JohnnyGuitar** (`NVSE/Plugins/JohnnyGuitar.ini`) | 11 keys (`bNoMuzzleFlashCooldown`, `bFixFleeing`, `bFixItemStackCount`, `bFixNPCShootingAngle`, `bReset3rdPersonCamera`, `bFixDeathVoicelines`, `bRemovePlayerPainExpression`, `iFPSLimitLoadScreen=40`, `bMultipleAddItemMessages`, `bJIPFixes`, `bFixPositiveChemDuration`) | **`bNoMuzzleFlashCooldown` implemented natively** (`0x9bb225` in `MuzzleFlash::Init`, zeroing `0.1f` cooldown when `jg_patch[6]` is set). Remaining gameplay/camera patches tracked for follow-up. |
| **Stewie Tweaks** (`nvse_stewie_tweaks.ini` + `Tweaks/INIs/*.ini`) | 104 active `[Tweaks]` keys in Base and 176 in Extended (103 and 175 switches plus `fCraftedItemHealthPct=80` in each) | **25 implemented natively across the two profiles.** The first Phase 4 pass added four options to the previous ten. The follow-up below adds eleven more. The first four were `bWeightlessWornArmor` & `bWeightlessWornPowerArmor` at `0x4d0e8a` in `GetInventoryWeight` using `TESObjectARMO + 0x78` bit `0x20`, `bDifficultyDoesntAffectNPCToNPCDamage` at `0x8808c2` in `Actor::AdjustDamageByDifficulty`, and `bSkipIntroVideo` at `0x86b0ad` skipping startup `sIntroSequence` logos. The two profiles enable different subsets. Many UI and gameplay options still need native implementations. |
| **ShowOff** (`ShowOffNVSE.ini`) | `[INI] bPrependNewSettings=1`, `[Fixes] bFixCaravanCurrencyRemoval=1` | INI cached for script queries; `bFixCaravanCurrencyRemoval` tracked alongside `BetterCaravan`. |

* **Verification of the first Phase 4 pass**
  * Unit & bridge tests: `tests/emit_hooks_test.py` (all 10 new hooks + 4 `goto` targets validated), `tests/fme_compat_bridge_test.py` (`test_vnv_phase4_engine_gameplay` in `tests/fme_vnv_test.c`), `tests/tickfix_discover_test.py` (`test_slowmo_fmaxtime` in `tests/tickfix_discover_test.c`), `tests/heap_diagnostics_test.py`, `tests/modlist_io_test.py` (200/200), and `python3 tools/build.py host-check --game fnv` all pass.
  * Live disposable VNV Base & Extended runs (`build/vnv-render/test-build/Fallout New Vegas.app` with all 10 new Phase 4 hooks compiled into 9 TUs, `0` traps):
    * **VNV Base**: `native phase4: hNVSE=1, 3pAim=100, ignoreDTDR=1, noMuzzleCD=1, weightlessArmor=0/0, npcDiff=0, skipIntro=1, itrKillXP=1, itrLOS=1, itrSlowMo=1`. Equipping T-45d Power Armor (`00014e13`) kept inventory weight `89.50 → 134.50 → 134.50` (vanilla preserved). `sgtm 0.25` scaled `fMaxTime` live from `0.016000` → `0.004231` (`grab=0.515`) and restored `0.016000` at `sgtm 1`.
    * **VNV Extended**: `native phase4: hNVSE=1, 3pAim=100, ignoreDTDR=1, noMuzzleCD=1, weightlessArmor=1/1, npcDiff=1, skipIntro=1, itrKillXP=1, itrLOS=1, itrSlowMo=1`. `bSkipIntroVideo` reached main menu without pressing Space; `hNVSE` logged `merged 25 XCLR cell region list(s)` on Goodsprings load; equipping T-45d Power Armor dropped inventory weight from `53.50` → `9.50` (45 lb worn PA = `0.00` lb, unequipped 1 lb jumpsuit restored); 3rd-person firing, `GetLineOfSight`, and `sgtm 0.25` completed with `0` traps.

### Phase 4 combat and VATS follow-up, 2026-12-22

Phase 4 remains open. The following 11 Stewie options now use native FME hooks. Each reads its own INI setting with the existing override order and defaults to off. The profile columns describe the options enabled in the isolated VNV 11.8.26 copies.

| Setting in `[Tweaks]` | Base | Extended | Native behavior |
| --- | --- | --- | --- |
| `bCrouchWhileEquippingWeapons` | On | On | Treat equip and unequip as idle for the crouch check only. |
| `bAmmoBurstCaseCountFix` | On | On | Roll for each round up to the smaller of weapon ammo use and remaining clip count. |
| `bNPCsEarnAmmoCasings` | Off | On | Use the shooter's ammo and inventory. Apply the player's casing perk only to the player. |
| `bPlayerMeleeDamageIgnoresScale`, `bPlayerNonMeleeDamageIgnoresScale` | Off | On | Independently use a scale multiplier of one for the player's melee and ranged damage. |
| `bShiftIgnoresFriendlyVATS` | On | On | Filter non-hostile compass targets with either Shift key. The separate `[VATS] bHideFriendliesByDefault` setting inverts the filter. |
| `bVATSStopFollowingDeadTargets` | On | On | Stop the VATS camera following a dying actor. |
| `bVATSStopBurstIfTargetDead` | Off | On | End the pending burst if ammo is missing or exhausted, or the target is dying. |
| `bVATSDequeueWeaponShotsOnDisarm` | Off | On | Destroy queued weapon shots for the disarmed target and retain other targets and body parts. |
| `bHideCrosshairInKillcams`, `bHideHealthbarInKillcams` | On | On | Recalculate HUD visibility on entry and exit. Suppress the selected reticle and enemy health bits only while the killcam timer is active. |

The bridge fixtures exercise INI loading, independent player multipliers, limited clips, deterministic casing rolls, both Shift keys and the inverse filter, camera and burst death queries, consecutive and trailing weapon shots, and HUD bit restoration. The generated hook tests check C expansion and branch labels. The fixtures do not demonstrate controller behavior or visual parity.

For a disposable profile with the `GPStart` save, run `python3 tests/vnv_gameplay.py prepare <dir>`. Set `FME_AUTORUN_FRAME=600`, `FME_AUTORUN_FILE=<dir>/combat` and `FNV_INPUT_SCRIPT=<dir>/combat-inputs`. Run `python3 tests/vnv_gameplay.py verify-combat <fnv.log>` and append `--extended` for Extended. The check requires the profile's combat flags, an equipped 9mm pistol, spent ammunition, plausible casing counts, a visible HUD and gameplay outside VATS. It permits zero recovered cases because the roll is random.

**Live checks.** All four disposable runs used Reverse-Z, the 22-plugin Base or 43-plugin Extended profile and the existing `GPStart` save. The test builds reused the local translation of the Steam executable. The 15 new hook blocks were emitted into private copies of eight translation units. The combat runs reused cached objects for unchanged guest code. The VATS runs used the full 452-object build. These runs did not exercise a fresh installer translation or replace the installed app.

| Profile | `verify-combat` at frame 2700 | `verify-vats` at frame 3250 |
| --- | --- | --- |
| Base | Six shots, 120 → 114 rounds, 0 → 2 cases, HUD visible | Target menu 1056 in mode 2, then menu 0 in mode 0 after cancel |
| Extended | Six shots, 137 → 131 rounds, 0 → 1 case, HUD visible | Target menu 1056 in mode 2, then menu 0 in mode 0 after cancel |

Both logs reported the expected per-profile settings. `tests/fme_compat_bridge_test.py`, `tests/emit_hooks_test.py`, `tests/tickfix_discover_test.py` and the FNV host check passed.

**Next Phase 4 work.** Exercise a multi-round weapon with a nearly empty clip, inspect NPC inventory after firing, compare damage at different player scales, and test crouching during draw and holster. Reproduce Shift filtering, disarm during queued attacks, target death mid-burst and the killcam HUD transitions in live combat. The pistol and VATS cancel runs do not establish those behaviors. Continue the remaining itr, JIP LN, JohnnyGuitar and Stewie work. Review the remaining ShowOff and save/menu settings before closing the phase.

### Phase 4 projectile, armor and combat item fixes, 2026-12-22

Both VNV 11.8.26 profiles enable these four fixes. Their behavior was checked against the locally cached itr-nvse 2.2.1 and JIP LN 57.30 plugin builds and the Steam executable. The game uses the native FME handlers. The DLLs are not loaded. The three itr settings follow `ReloadPluginConfig` and the JIP flag follows `SetOptionalPatch`. Missing keys leave the original behavior intact.

| Option | Guest site | Behavior |
| --- | --- | --- |
| itr `bVATSProjectileFix` | `0x7ed34e` | After a successful menu update, refresh the hit chance and validity of each part of a type 2 projectile target. Consume the floating result of each UI update. Other target kinds retain their calculated chances. |
| itr `bArmorDTDRFix` | `0x8d4ea5` | After the normal armor reset, invalidate the high process's cached actor values for DT (76) and DR (18). Skip actors with no form ID, no process or a lower process level. |
| itr `bCombatItemTimerFix` | `0x99a89e` | Prevent slot zero from falling through to the second item's setting for the combat use call at `0x9dab61`. Keep the game's GMST read and timer reset. |
| JIP `bProjImpactDmgFix` | `0x9b7e14` | Restore direct impact damage by restricting the missile's `0x8000` flag to the requested limb-pinning case. Leave the separate explosion flag and damage calculation intact. |

`test_vnv_combat_fixes` in `tests/fme_vnv_test.c` covers the handlers. An isolated probe also executed the translated timer, missile and armor reset routines with controlled guest memory and simulated external calls. Given timer values 4.5 and 17.25, the original first slot used 17.25. With the fix the first slot used 4.5, while slot one and a different caller kept 17.25. The missile test checked the flag on ordinary explosive and pinning projectiles and verified stack balance on both paths.

The full translation emitted 262 hook sites. Base and Extended both passed `verify-combat` and `verify-vats` with all four flags active and Reverse-Z enabled. Both consumed six rounds. Base recovered one casing and Extended three.

**Live A/B gameplay validation (2026-12-23):** Built a disposable translated app (`build/p4-val/test-build/Fallout New Vegas.app`, all 262 hooks) and ran controlled OFF vs ON A/B probes across isolated copies of VNV 11.8.26 **Base** (22 plugins) and **Extended** (43 plugins) with Reverse-Z enabled (`0` traps/crashes across all runs; zero bugs found in the four implementations):

| Option | Live gameplay scenario | OFF (`=0`) | ON (`=1`) |
| --- | --- | --- | --- |
| itr `bArmorDTDRFix` (`0x8d4ea5`) | High-process Settler (`00104f02`) equipping & unequipping T-45d Power Armor (`00014e13`, DT 22) via `GetFormFromMod` NVSE script | Base: `DT 2.00 → 2.00 → 2.00` (stale cache on equip and unequip) | Base & Extended: `DT 2.00 → 22.00` immediately on equip, `→ 0.00` on unequip |
| JIP `bProjImpactDmgFix` (`0x9b7e14`) | Missile Launcher (`00004340` + `00029383`, `Explosives 100`) fired at stationary 5000-HP NPC (`DT=0, DR=0`, dist 180) | Base: `212.19` dmg (`5000 → 4787.81`); Extended: `209.13` dmg (`5000 → 4790.87`) | Base: `462.20` dmg (`+250.01` direct impact); Extended: `462.31` dmg (`+253.18` direct impact) |
| itr `bCombatItemTimerFix` (`0x99a89e`) | Hostile combat NPC (`hp=80/600`, 6 Stimpaks, live GMSTs `fCombatItemRestoreTimer=3.00`, `fCombatItemBuffTimer=45.00`) in empty `GSShackVictorInt` | Extended: Stimpak #1 at `poll=18` (`stims=5`), then locked out for 45 s (`stims=5` through `poll=75`) | Extended: Stimpak #1 at `poll=18` (`stims=5`), **Stimpak #2 at `poll=60`** (`stims=4`; also `poll=38` in saloon pass). Base verified live GMSTs (`3.00`/`45.00`) and Stimpak #1 trigger (`poll=18`), sharing the identical `0x99a89e` hook. |
| itr `bVATSProjectileFix` (`0x7ed34e`) | Hostile NPC firing live `WeapGrenadeFrag` (`00004330`, type `0xa`) in `GSShackVictorInt`, then entering VATS (`menu=1056`, `mode=2`) onto type-2 `GrenadeProjectile` | Base & Extended: `chance=0.00`, `valid=0`, UI `chance_to_hit` = **`0%`** | Base & Extended: `parts=1`, `chance=1.00`, UI `chance_to_hit` = **`94%`** (clean x87 stack) |

### Phase 4 follow-up on GOG, 2026-12-23

**Status remains open.** The previous combat A/B work was already on both remotes at MacBeth `f86d159` and FME `ece3c95`. The following additions supersede the option counts above for this working tree. Loading an INI and exercising the corresponding behavior in game are tracked separately.

| Component | Native additions | Evidence and limits |
| --- | --- | --- |
| itr-nvse | Nine switches cover save sizes, music after load, lockpick karma, door package ownership, temporary door collision suppression, and guards for follower detection, null pathing actors, navmesh info and Havok initialization. | Bridge tests cover profile-relative sizes and malformed names, ownership and faction membership, restoring only collision bits changed by FME, and music calls. The host already suspends media on loss of focus independently of `bAltTabMute`. The glyph scale has no effect while `bInlineGlyphFix=0`. Confirm labels, music and moving doors in live interiors. |
| JIP LN | Six more active switches cover fractional time accumulation and calendar rollover, Hardcore need deltas, recovery after script failures, Shift/Ctrl stack transfers in three menus, voice modulation and player crouch collision. | The bridge covers high day counts, year rollover, external hour changes, negative needs, key priority, voice flags and vertex restoration. Test live Hardcore, audio, script retry, weightless container items, and low ceilings. The three `uWMChance*` values configure the disabled NPC weapon mod feature. |
| JohnnyGuitar | Fleeing, splitting large drops, NPC shooting angle, third-person camera recovery, death voices, player pain expression, 40 FPS load screens, per-stack add messages and the JIP positive chem duration rule. | Bridge tests include a drop of 30,007 items, camera bounds and actor-specific voice and pain logic. `bJIPFixes` gates the chem rule. The separate Windows binary patches to JIP 57.30 need individual review against FME behavior. |
| Stewie Tweaks | Seven more switches bring the total implemented across both profiles to 32. Base and Extended enable `bLeftAndRightCancelEachOther`, `bInstantContinueButton` and `bNoPlayerNameLimit`. Extended adds `bSkipLoadSaveConfirmationPrompt`, `bFasterSleepWait`, `bFasterTitleMenu` and `bNoLockEncounterZoneLevels`. | Tests cover the main-menu-only option and preserve save and delete confirmations. The zone hook calls the existing level calculator without overwriting a saved level. The two profiles have 104 and 176 active keys respectively. The 32 is a union, not a per-profile count. |
| ShowOff | Reviewed `bFixCaravanCurrencyRemoval` in the reference source and the matching DLL. | The source leaves the implementation under `#if 0` in `GameFixes.cpp`. The DLL reads the setting. No working change-making path was identified. Keep the Caravan payout test open. |

**Verification.** Used isolated APFS copies of both profiles, GameData, saves and user files. GOG executable cache key `89e7020487e8`. The disposable build reuses the cached translation with the emitter's hook blocks inserted at the new instruction labels. Separately ran the normal emitter on all 37 affected functions from a fresh Ghidra export. All 54 new sites were emitted and passed Clang syntax checks. A full clean translation remains to be run. The bridge, hook emitter and tickfix tests passed.

The initial Base combat run hit a delayed message menu and fired no shots. The replay now allows 1,000 more frames for delayed dialogs and exits at frame 3700. Regenerate both the commands and inputs together. For the partial clip check, use the generated `clip` and `clip-inputs` pair and run `python3 tests/vnv_gameplay.py verify-clip /path/to/fnv.log`. Keep the generated directory in place as the replay references the absolute path to `clip.txt`. Its temporary 9mm edits apply for that process only. It requests three rounds per shot, forces a 100% casing roll and places two rounds in the clip.

**Live runs** in `build/vnv-review` used Reverse-Z and isolated copies with 22 and 43 plugins. Both profiles created `GPStart.fos` and `GPStart.fme` with quest stage 10. The new itr, JIP and JohnnyGuitar settings were active in both logs. With the longer dialog window, `verify-combat` passed on both profiles. Each consumed six rounds (240 → 234). Base recovered zero casings and Extended recovered two under the normal random roll. These runs preceded the final adjustments to the player collision constructor's radius argument and handling of hours beyond 24. Used the rebuilt app for VATS and clip runs. Base passed VATS targeting, tutorial dismissal and cancellation. Neither of two Extended VATS sweeps entered targeting. Both profiles passed the controlled clip check (240 → 238 rounds, 0 → 2 casings) with an advancing clock.

### Phase 4 Extended VATS diagnosis, NVSE compiler fix, 10 Stewie tweaks & clean 336-hook build, 2026-12-23

* **Extended VATS root cause & replay fixes (`tests/vnv_gameplay.py`):**
  * Controlled A/B against the previous commit build (`ece3c95`) reproduced the same `[(0, 0)]` VATS failure on `build/vnv-review/extended`, ruling out a regression from the 54 new hooks.
  * Position/LOS diagnostics showed `coc GSProspectorSaloonInterior` in VNV Extended spawns the player at `(270.5, -1238.1, 3949.8)` — **493 units above the saloon ceiling** (`z = 3456.9`), so `PlaceAtMe` snapped the 3 settlers to the floor below (`los = 0` across all 360°).
  * Updated `setup()`, `vats()`, and `roundtrip()` in `tests/vnv_gameplay.py` to move the player onto the saloon floor `(-195, -460, 3462)` (matching `render()`) and dismiss delayed `MessageMenu` popups before `save GPCombat` in `roundtrip()`.
* **Extended `array element not found` diagnosis & NVSE compiler fix (`upstream/fme/fme_compile.c`, `tests/fme_vnv_test.c`):**
  * `FD000021` (`MCMExtender/CheckRequirements.gek`, 8 occurrences — one per `MCM/*.json`) was a real FME compiler bug: inside `command()`, `fme_compile.c` parsed `kind == 1` NVSE commands (`Ar_HasKey`, `ar_Size`, `sv_Length`, etc.) with `operands = 0` (`minprec = 0`), causing `Ar_HasKey aEntry "notify" && aEntry["notify"] == 1` to swallow `&& aEntry["notify"] == 1` into the 2nd argument of `Ar_HasKey` instead of short-circuiting.
  * Fixed `command()` so `eval` (`0x153a`) and `TestExpr` (`0x1542`) parse 1 full expression, `ar_Map` (`0x1568`) parses `key::value` operand pairs via `args_map()`, all other `kind == 1` commands inside expressions parse operands (`minprec = 25`), and comma-separated arguments allow unary `-` (`ar_List 1, -2`). Added `test_vnv_expr_compile_precedence()`. Eliminated all 8 `FD000021` errors live (`MCM Extender: Loaded 8 mod menus.`, 0 errors).
  * Confirmed the remaining post-load `FE000059` (`ln_B42Optics.txt:277`) and `FE0000C7` (`ln_B42Recoil.txt:329`) lookups are expected mod fallback paths for unscoped/unmodified weapons (`000E3778`).
* **10 additional active Stewie Tweaks (`upstream/fme/fme_jip.c`, `upstream/fme/hooks.txt`, `tests/fme_vnv_test.c`) — 32 → 42 implemented across Base & Extended:**
  * Base & Extended: `bRemoveDownloadsButton` (`0x7cca43`), `bHiddenFragsFix` (`0x891488`, `0x89175e`), `bSkipSkillMenuIfNoPointsToAssign` (`0x7850e2`).
  * Extended: `bNoMinCompanionMapDistance` (`0x79ecd2`), `bStrengthAffectsAllThrowables` (`0x9bce85`), `bReloadJamsAffectedByAgility` (`0x491c19`, `0x5f2d27`, `0x5f30ef`), `bAgilityScalesMovementSpeed` (`0x647f2e`, `0x647f76`, `0x885b8d`, reading `[Agility Scales Movement Speed]` `bPlayer`/`bNPCs`/`fAgilityMovementSpeedMult` — picked up Extended's `0.005`), `bNPCsTakeLimbFallDamage` (`0x8a64a5`, plus 2D→3D sound flags at `0x8a64ec`/`0x8a652d`), `bNoXPBarInCombat` (`0x77c7c0`, `[Combat XP] iCombatXPDelayMS`), `bNoDisarmCompanions` (`0x89bc72`, `0x89bfaa`, `0x8daee0`, `0x89195e`).
* **Full clean Ghidra emission & 8/8 live matrix verification:**
  * Emitted all **336 hook sites** cleanly from `build/vnv-review/all.jsonl` (`emitted 93510`, `452` objects compiled cleanly into `build/vnv-review/final-build/Fallout New Vegas.app`).
  * All 8 replays passed with **0 traps** and **0 `FD000021` errors**:
    * **Base (22 plugins):** `combat` (`240 → 234` rounds, `0 → 2` casings), `clip` (`2` rounds, `2` casings, clock `5.5119 → 5.5165`), `vats` (`[(0, 0), (1059, 2), (1056, 2), (0, 0)]`), `roundtrip` (`GPCombat` caps/stage/weapon/HUD restored).
    * **Extended (43 plugins):** `combat` (`240 → 234` rounds, `0 → 1` casing), `clip` (`2` rounds, `2` casings, clock `5.5153 → 5.5199`), `vats` (`[(0, 0), (1059, 2), (1056, 2), (0, 0)]`), `roundtrip` (`GPCombat` caps/stage/weapon/HUD restored).

**Remaining before closing Phase 4.** Exercise the remaining Stewie switches in the actual profiles (42 implemented out of 104 Base / 176 Extended active keys; remaining keys are predominantly HUD/UI/console/QoL tweaks plus combat/movement items such as `bPartialReloads`, `bRunSlowerInWater`, `bSlowBreathRegen`, `bLightStepAffectsCompanions`, `bReloadingWithNoAmmoSwapsAmmoTypes`, `bVatsExitKey`, `bDelayPostCombatLevelUp`/`ReputationPopup`). Keep dedicated live tests for NPC casings, scaled damage, crouching during draw/holster, Shift target filtering, companion disarm, death mid-burst, killcam HUD, agility movement scaling, and TTW shared-hook regression open. Keep end-to-end clean install and Phase 5 work separate.

### Phase 4 Stewie Tweaks batch 2, 2026-12-23

Resolved the active values for the enabled profile INI plus the sorted `Tweaks/INIs/*.ini` union (no
override sets any of these keys). Base enables 8 of the 11 targets and leaves `bRunSlowerInWater`,
`bSlowBreathRegen` and `bLightStepAffectsCompanions` at 0; Extended enables all 11. Sub-sections:
`[VATS Exit Key] bInstantEnd=1` (both), `[Water Breath] fBreathRegainRate=0.20` and
`bShowBreathMeterOutOfWater=1` (both), and `[Water Scales Movement Speed] fWadingMovementMult=0`
Base / `0.7` Extended. Every switch and sub-option is read from `stewie_path` in
`fme_load_native_fixes()`; the main switches default off, while the sub-options use the Stewie
defaults (`bInstantEnd=1`, `fBreathRegainRate=0.20`, `bShowBreathMeterOutOfWater=1`,
`fWadingMovementMult=0.4` with the old `bWadingMovementMult` fallback). **10 of the 11 targets are
implemented; `bPartialReloads` is documented as blocked below.**

| Setting in `[Tweaks]` | Base | Extended | Guest hook sites | Native behavior |
| --- | --- | --- | --- | --- |
| `bRunSlowerInWater` | 0 | 1 | `0x647ee0`, `0x8899ec` | Wading speed scale from `Actor::IsPointDeepUnderWater` (`0x885560`, deep/0.7 × `fWadingMovementMult`), and the water-state block clears the cached walk/run speed flags. |
| `bSlowBreathRegen` | 0 | 1 | `0x889a88`, `0x77e5f1` | Player breath regains `fBreathRegainRate` × max per second through the process vtable (`GetDiveBreath` 0x300 / `SetDiveBreath` 0x2fc); the meter stays visible out of water after a dive until full. |
| `bLightStepAffectsCompanions` | 0 | 1 | `0x9c3bd1` | A teammate's mine reaction rerolls the player's `CalculateMineExplodeChance` entry point (4) and sets `Projectile::projFlags` 0x4000 on failure. |
| `bReloadingWithNoAmmoSwapsAmmoTypes` | 1 | 1 | `0x95db98`, `0x95d675` | A reload with no ammo runs `HasAmmoForWeapon` → `PlayerCharacter::SelectDefaultAmmo` (`0x9462c0`) instead. `bStewiesControls` is off in both profiles (no last-weapon fallback hook or unequip hook). |
| `bVatsExitKey` | 1 | 1 | `0x86f3fc`, `0x940c7d` | Captures MenuMode/LT state and ends a VATS killcam from right mouse, MenuMode or LT. `bInstantEnd=1`: AP charge, Grim Reaper's Sprint reward and `ForceEndKillcam` (`0x93e770`); `0`: loop `VATS::Unclick` (`0x9c88a0`). Sets the MenuMode debounce bit. |
| `bDelayPostCombatLevelUp` | 1 | 1 | `0x943990` | Uses the shared 3000 ms `timeGlobals->msPassed` combat latch instead of the level-up predicate. |
| `bDelayPostCombatReputationPopup` | 1 | 1 | `0x943a05`, `0x615f32`, `0x61622a`, `0x615973`, `0x615c2b` | Same 3000 ms latch at all five reputation call sites. |
| `bNoDespawnVisibleStuckProjectiles` | 1 | 1 | `0x9b8146` | In view (3rd person `WorldPtToScreenPt` 0xa6fc50, 1st person `AdjustRot` vtable 0x2bc + angle) resets lifetime (`+0x158`) to 10 s; otherwise the original `Projectile::Kill` (`0x9bc8f0`). |
| `bPowerArmorPreventsScreenBlood` | 1 | 1 | `0x88e9d6` | Skips the player's screen splatter when the hit-part power-armor result (`[ebp-0x23]`) is set. |
| `bArmorPreventsBloodDecals` | 1 | 1 | `0x88edc2`, `0x88f37d`, `0x88fd54`, `0x9b6335` | Suppresses actor, environment and weapon blood for organic hits whose `ActorHitData::flags` (`+0x58`) sign bit says the armor was not penetrated, and applies the reference's 28-byte `0x9b6335` hook that sets the JIP armor-penetrated flag. |

* **Blocked: `bPartialReloads` (on in both profiles).** The reference creates a new
  `AnimSequenceMultipleEx` (0xC bytes instead of 8, with a `partialReloadAnim` member and a new
  vtable) by replacing the 5-byte `GameHeapAlloc` call at `0x4906F2`, and overrides
  `GetSequenceByIndex` (`0x48F450`), `AddAnimGroupSequence` (`0x48F3A0`) and
  `RemoveAnimGroupSequence` (`0x48F3D0`). Its clip-size test also needs
  `GetWeaponInfoClipSize`: `ContChangesEntry::extendData` → `ExtraWeaponModFlags` (extra-data type
  0x8D), `effectMods` (`+0x180`) and `value1Mod` (`+0x18C`), including the IncreaseClipCapacity
  bonus. All hook instruction addresses exist in the emitted functions, but `hooks.txt` only
  injects instruction blocks inside existing functions: it cannot allocate the larger C++ object,
  build its vtable, or install the overridden virtual methods (the host trampolines are cdecl).
  Doing this needs new guest-side class/vtable machinery beyond declarative hooks, so no hook was
  added rather than guessing. The option is still read and visible in the log
  (`partialReloads=1`) and a distinct `native stewie blocked:` line names the blocker.
* **Unit tests.** `test_vnv_stewie_batch2_handlers()` (called from
  `test_vnv_phase4_engine_gameplay()`) covers the water speed and water-state flag clear, breath
  regen/meter and underwater latch, the LightStep entry-point roll and flags, the reload swap
  decision (names, ammo lists, timer), the VATS store plus instant/non-instant callback, AP charge
  path and debounce bit, the 3 s combat latch boundary/wraparound, stuck-projectile angle and
  screen tests, power-armor screen blood, all three armor blood decisions and the 0x9b6335 helper.
  It restores every modified global and guest-memory region. The INI block adds all 11 switches
  and the sub-section values, then verifies the sub-option defaults and the all-off default with a
  rewritten temporary INI.
* **Tests / build.** `emit_hooks_test.py`, `fme_compat_bridge_test.py`, `tickfix_discover_test.py`,
  `heap_diagnostics_test.py`, `modlist_io_test.py` (200/200), `tools/build.py host-check --game fnv`
  (70 sources), both `git diff --check`s, and the `-Wall -Wextra` `fme_jip.c` compile passed. The
  clean emission from `build/vnv-review/all.jsonl` emitted **357 hook sites** (336 + 21 new),
  `emitted 93510`, skipped 6 unchanged; the build reused 367 objects and compiled 85, writing
  `build/vnv-review/final-build/Fallout New Vegas.app`.
* **8/8 live gameplay matrix**, disposable Base (22 plugins) and Extended (43 plugins) copies,
  `0` traps and `0` `FD000021` in every log, and the new `native stewie:` flags show the expected
  per-profile values (Base `slowerInWater=0 (mult=0.0000), slowBreath=0, lightStepCompanions=0`;
  Extended `slowerInWater=1 (mult=0.7000), slowBreath=1 (rate=0.200, meter=1),
  lightStepCompanions=1`; `partialReloads=1` in both):

  | Profile | `combat` | `clip` | `vats` | `roundtrip` |
  | --- | --- | --- | --- | --- |
  | Base | rounds 240 → 234, casings 0 → 1 | 2 rounds, 2 casings, clock 5.51214075 → 5.51674414 | `[(0, 0), (1059, 2), (1056, 2), (0, 0)]` | `GPCombat` caps/stage/weapon/HUD restored |
  | Extended | rounds 240 → 234, casings 0 → 0 | 2 rounds, 2 casings, clock 5.51542425 → 5.52002716 | `[(0, 0), (1059, 2), (1056, 2), (0, 0)]` | `GPCombat` caps/stage/weapon/HUD restored |

<a id="phase-5a"></a>

### Phase 5A — Depth Resolve, Vanilla Plus Terrain and Vanilla Plus Particles, 2026-12-23

Continue Phase 5A. The Phase 4 gameplay matrix is a useful regression baseline. Its remaining
Stewie switches and TTW cases are still open. The first Phase 5A handoff describes the earlier
368-hook build. Its four successful shader checks did not establish outdoor coverage. In these
copies, `GPStart` loads inside the saloon.

* **Depth Resolve 1.3.1.** The native RESZ path owns a reference to an INTZ texture, supplies
  ISDOF c2 for both projection conventions and detaches its own texture from DoF slot 4 before
  borrowed textures return to the pool. The getter accounts for the guest return address.
  Skip obsolete depth geometry and aiming blur. Move the first alpha group after the first
  depth snapshot, retain the engine's refraction copy and water batches, then take the second
  snapshot before releasing the water target. The engine still draws the second alpha group.
  The resolve reads POINTSIZE and binds the texture before disabling writes. A failed point
  draw restores the render states and skips the RESZ token.
* **Vanilla Plus Terrain 1.0.1.** LandSpec, LandHeight, LandLODSpec, standard fog, EyePosition and
  the 24-pointlight terrain pass extension are implemented. The earlier 372-hook build wired
  the constants and kept PointlightCount at zero; the final build replaces AddPass_Landscape
  and the landscape UpdateLights call. Results are below.
* **Vanilla Plus Particles 1.0.3.** Native particle support covers the wider vertex layouts,
  packing, lock scaling, soft pixel shaders, depth stage binding and size/depth constants. The
  engine's `GetDecl_Particles` (`0xE69790`) and `GetDecl_ParticlesSubTexture` (`0xE696A0`) now
  declare the extra TEXCOORD1 float2/float1 at offset 36 and cache the declarations in the
  renderer at `+0x284`/`+0x280`. `PackPoints` (`0xE6AB40`, stride 44), `PackPointsSubTexture`
  (`0xE69EA0`, stride 40) and `PackParticleStrips` (`0xE6D3A0`) reproduce the reference camera
  axes, color conversion, rotation, white fallback, texcoord/index and strip topology. Four
  stride immediate patches (`0xE704DB`, `0xE70580`, `0xE708BA`, `0xE708FB`) replace the
  engine's 36/40 stride constants; the three `LockVBParticles` call sites
  (`0xE7052D`, `0xE705D0`, `0xE709F3`) scale lock sizes `40→44` with texture indices and
  `36→40` without them on the same thread-local declaration state.
* **Soft particle shaders and constants.** `BSShaderNoLighting::LoadShaders` call sites
  (`0xBC8D33`, `0xBC9A06`) load `NOLIGHTTEXSOFT.pso`, `NOLIGHTVCONLYSOFT.pso`,
  `NOLIGHTTEXVCSOFT.pso`, `NOLIGHTTEXVCPMASOFT.pso` and `NOLIGHTMATSOFT.pso` through the loose
  shader loader, create `NiD3DPixelShader` objects through the device
  `CreatePixelShader`/`SetShaderHandle`/`SetName` path with one reference, and release replaced
  wrappers via `DeleteThis`. The two `LoadStagesAndPasses` paths (`0xBC8D3B`, `0xBC9A0D`)
  append twenty-two `NiD3DTextureStage` objects per pass (stage index `m_uiCurrentStage`,
  `CLAMP_S_CLAMP_T`, `D3DTEXF_POINT`). `SetupTextures` (`0xBC8D40`, pass types `66..87`)
  binds the Depth Resolve INTZ texture to the pass's last stage with nearest filtering and
  configures the stage. `UpdateConstants` (`0xBC9A50`) selects the matching soft shader when
  the pass is soft (shader property `BSSP_UNK9` bit 62 or particle pass types `82..87`) and
  alpha blending is enabled, uploads geometry radius to vertex c41, `(soft scale, 0,
  1/width, 1/height)` to pixel c8, and `DepthConstants` to pixel c9 using Reverse-Z
  `(near, far, far-near, near*far)` or Forward-Z `(far, near, near-far, near*far)` for
  `viewZ = w / (depth*z + x)`. `VPSoftScale` `NiFloatExtraData` overrides the 0.25 default.
  `PostRenderSetup` (`0xBC8D90`) restores the matching base pixel shader handle after a pass.
  The particle provider is gated on `ShaderLoader`, its staged `NOLIGHTTEXSOFT.pso`/
  `NOLIGHT000.vso` pack and native `DepthResolve`; `[Fixes] VanillaPlusParticles=0/1` controls
  it, while Base has no soft pack and stays off. Offline traces stay silent unless
  `FME_VPP_TRACE=1`; the bounded 256-line deduplicated trace reports declarations, packing,
  shader loads, stage creation, stage setup, lock scaling and update constants.
* **Shader policy.** With the loader enabled and the corresponding loose assets present,
  `[Fixes]` accepts `DepthResolve=0`, `VanillaPlusTerrain=0` and `VanillaPlusParticles=0/1`
  independently. The CTAB scan checks each unmet dependency, even after a satisfied one.
  `AllowUnsafeLooseShaders=0` remains required for normal gameplay.

`uv run tools/vnv_audit.py --check-render` verified 153/153 sources and compared the filenames
in each case against the VNV 11.8.26 manifest. The diagnostic column bypasses safety checks;
the explicit `VanillaPlusParticles=1` case with `DepthResolve=0` stays at the Depth-off counts
because particle soft shaders require the native depth texture provider.

| Manifest | Default | Depth off | Terrain off | Particles off | Reverse-Z | Diagnostic |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Base (276 shaders) | 37 | 35 | 4 | 37 | 276 | 276 |
| Extended (292 shaders) | 73 | 41 | 40 | 43 | 292 | 292 |

**Replay procedure.** Use disposable game, home, profile and save copies with `GPStart`.
Run `python3 tests/vnv_gameplay.py prepare <dir>`. Pair `FME_AUTORUN_FILE=<dir>/render-<profile>`
with `FNV_INPUT_SCRIPT=<dir>/render-<profile>-inputs`, using `base` or `extended`. Set
`FME_AUTORUN_FRAME=600`, `FME_SHADER_TRACE=1`, `RUST_LOG=info`, `FNV_MTLD3D_LOG_DIR=<run>`
and `FNV_RECORD=<run>/rec.mov`. Run both values of `LODFlickerFix` with `ShaderLoader=1`.
These Extended tests enable the four rendering mods in the disposable copy and override
`HighResLocalMaps=512` for comparison with earlier runs.

Run `python3 tests/vnv_gameplay.py verify-render <run>/fnv.log --mtld3d-log <run>/FalloutNewVegas-*.log`
with `--extended` and/or `--reverse-z` as appropriate. The verifier checks actual plugin scans,
the three native flags, shader names and counts, scene depth convention, player positions,
interior state, menus, seven shot requests, Flamer equipment and fuel use, and scripted exit.
The driver log adds evidence of a RESZ transfer. Inspect the recording separately. The headless
shot requests alone do not produce evidence of the rendered image.

**Live results.** The GOG input in `build/vnv-review/all.jsonl` emitted 86,062 functions,
six unchanged skips and 372 hook sites. The build reused 378 objects and compiled 74.
The final app is in the `fixed/` subdirectory. Logs and recordings are under `build/vnv5-review/` (ignored by Git).
The table shows the post-VATS-fix replays. These are the unique loose overrides requested at runtime, which can be a subset of
the manifest's eligible shaders.

| Replay directory | Mods / plugins | Loose shaders loaded | Flamer fuel | Driver |
| --- | ---: | ---: | ---: | --- |
| `validated-base-0` | 46 / 22 | 37 | 200 → 182 | RESZ 4× |
| `validated-base-1` | 46 / 22 | 252 | 200 → 182 | RESZ 4× |
| `validated-extended-0` | 107 / 43 | 43 | 200 → 177 | RESZ 4× |
| `validated-extended-1` | 107 / 43 | 238 | 200 → 177 | RESZ 4× |

All four game processes and verifiers exited successfully. Each driver reported a transfer
from the 1088×612 multisampled depth attachment to the stage-0 texture. No trap or
`FD000021` was found. Eight sampled frames per recording show the Goodsprings exterior,
Callville Bay water and pier, Goodsprings Source rocks and Flamer burst, then the saloon.
One Goodsprings angle can face a wall. There was no obvious missing terrain, water or
Flamer effect in the samples. These views do not measure per-pixel depth accuracy,
prove soft-particle blending or exercise the underwater camera. The earlier indoor-only
replay now fails verification, as do test log mutations for a wrong position, unchanged
fuel, missing terrain shader, disabled provider and trap.

**VATS regression and fix.** The first 372-hook app (`final-*` directories) passed the outdoor checks but both VATS
runs aborted with MSVC `R6025` on entering menu 1056. The return address `0xC03CD5` follows
the image-space code's virtual height call. The base NiTexture table at `0x109B944` points
both dimension slots at the pure-call handler. The INTZ wrapper now has a private copy of the
41 slots. Slots 37 and 38 use the engine's width and height accessors at `0xA5F940` and
`0xA5F970`, reading the bound renderer data. Their optional fallback pointers remain null.
No global vtable or shader bypass is needed.

The bridge test checks the private table, the other 39 entries, the two depth passes and the
error paths. The VATS verifier diagnoses the runtime error explicitly. The corrected app in
`build/vnv5-review/fixed/` reused 451 objects and rebuilt one. Both `fix-base-vats` and
`fix-extended-vats` ran to frame 3250 with depth, terrain and Reverse-Z enabled. The menu
and mode sequence in both was `(0,0) → (1059,2) → (1056,2) → (0,0)`.

**Regression checks.** Both disposable profiles passed combat (240 → 234 rounds), partial
clip (two rounds and two casings), VATS and the `GPCombat` reload (caps, quest stage, weapon
and HUD). Combat and clip ran on the first 372-hook build. VATS and reload ran on the corrected
build. All eight passing logs have Reverse-Z, Depth Resolve and Terrain on, unsafe shaders and
Vanilla Plus Particles off, and no trap, `R6025` or `FD000021`. Keep the failed `game-*-vats`
logs distinct from the successful `fix-*-vats` replays.

The two translations produced identical generated trees. The bridge, hook emission, tick
fix, heap diagnostics, mod list I/O (200 checks), FNV host compilation (70 sources) and both
Git whitespace checks passed. A fresh post-fix manifest audit reproduced the table above.

**Terrain lighting completion (2026-12-23).**

* **Pass generation.** The seven `BSShaderPPLightingProperty::AddPasses` vtable entries route
  through `0xBDF790` to capture the camera world translation (`NiCamera::m_kWorld.m_Translate`)
  and radius 70 in the camera bound. `AddPass_Landscape` (`0xBDF3E0`, `ret 0x1c`, hook
  advances `R_esp += 0x20`) is replaced for valid landscape arguments. It calls `ResortLights`
  (`0xB70390`), walks the active light iterator (`0xB70600`/`0xB70700`) up to 24 lit, in-bound
  point lights (`0xC382B0`), clamps the runtime landscape pass count to 0..6 and emits pass
  numbers 503–558 with the canopy and >6/>12-light offsets. The engine's landscape texture
  loaders read index 0 plus a 1..6 loop, so the reference's 7 clamp could emit 561–566 and
  collide with unrelated engine passes; this implementation never emits a landscape pass above
  558. The separate LOD blend pass 560 follows its own flag and is added afterward. Non-empty passes call `RenderPass::SetLights`
  (`0xBA8C50`) with the selected scene lights; empty passes create the original empty pass.
  LOD blend pass 560 follows the reference flag/pass-number rules, including the
  `*apusPassCount` increment when no pass is added. Invalid arguments return 0 so the original
  engine function runs.
* **Lighting update.** The `ShadowLightShader::UpdateLights` call at `0xB7DBAC` (`0xB78A90`,
  `ret 0x54`) is intercepted for pass types 503–558. The native path transforms up to 24
  point/directional lights through the stack matrix, applies radius/scale, dimmer, fade, LOD
  dimmer, HDR/non-HDR capping, forced darkness, exterior sunlight dimmer and magic night-eye
  ambient, then fills `PointlightColors` c39–c62, `PointlightPositions` c63–c86 and
  `PointlightCount` c88. Sun/directional constants c27 keep the engine's single-sun behavior.
  `PointlightColors` registration is enabled with `pix2`; `PointlightPositions` is enabled
  when `(pix2 || pix7)` because the SLS2 terrain shaders use PointLightPosition without the
  engine's PSLightPosition entry 7. Non-landscape passes (including the LOD pass 560),
  initialization and reinitialization clear the 24-slot state and disable the two array
  entries, then fall back to the original `0xB78A90` call. Pointer/size, finite-value,
  positive-scale and stale-state guards prevent writes outside the allocated 24-entry buffers.
* **Gate and trace.** All terrain hooks are gated by `fme_vp_terrain` and all particle hooks
  by `fme_vp_particles`. `ShaderLoader=0` forces all native providers off;
  `AllowUnsafeLooseShaders=0` remains required for normal gameplay and non-VNV/vanilla
  fallback behavior is unchanged. `FME_VPT_TRACE=1` enables an opt-in 256-line trace with
  signature deduplication covering pass type, eligible/selected/uploaded counts, registers,
  maximum simultaneous point lights and native vs original path; when unset no trace is
  emitted.

**Deterministic and live coverage.** `tests/fme_vnv_test.c` adds fifteen Phase 5A suites
(six depth/terrain suites plus nine particle suites for declarations/stride, point packing,
lock scaling, strip packing, soft shader load/reload/release, stage creation, texture setup,
post-render restore and update constants), run by `tests/fme_compat_bridge_test.py`. The
terrain tests cover pass counts 0/1/3/4/6/7/12/13/24/27, canopy and pass-count/LOD-560
semantics, bounds/sorting/eligibility, invalid light records, null/NaN/zero-scale pointers,
full-matrix transforms and radius/scale, HDR/forced darkness, directional last-wins, magic
ambient, register enable combinations, 24→0/3 stale-state clearing, 502/559/560 fallback,
503/558 boundaries, reinitialize reset, guard bytes, and bounded/deduplicated/opt-in trace.
The particle tests cover D3D vertex elements and declaration caching/failure, the 44/40-byte
vertex layouts, colors, rotations, UVs, strip indices and sentinel bytes, 40→44/36→40 lock
sizes, five soft shader objects with reload/release/driver-failure paths, 22-stage creation
and property calls, pass-type/last-stage/depth-texture/filter selection, base-shader restore
on post-render setup, both depth conventions and all missing-renderer/device/geometry/camera/
screen/extra-data paths, plus bounded/deduplicated/opt-in `FME_VPP_TRACE`. `tests/vnv_gameplay.py`
adds the night exterior `lighting()` replay (`gamehour 22`, 9 spawned `LIGH` scene lights,
6 shot requests), `verify-lighting`, particle shader/trace verification and the
`--particles-off` check; `tools/vnv_audit.py` checks the independent DepthResolve,
VanillaPlusTerrain, particle-default and particle-disabled shader cases.

The revised translation emits 86,062 functions, 6 unchanged skips and 375 hook sites; the
final app is in `build/vnv5-terrain/app/Fallout New Vegas.app`.

| Run (`build/vnv5-terrain/`) | Profile | Depth convention | Terrain | Loose shaders | `verify-lighting` |
| --- | --- | --- | ---: | ---: | --- |
| `light-base-0-on` | Base | Forward-Z | 1 | 37 | pass |
| `light-base-0-off` | Base | Forward-Z | 0 | 4 | pass |
| `light-base-1-on` | Base | Reverse-Z | 1 | 252 | pass |
| `light-base-1-off` | Base | Reverse-Z | 0 | 219 | pass |
| `light-extended-0-on` | Extended | Forward-Z | 1 | 43 | pass |
| `light-extended-0-off` | Extended | Forward-Z | 0 | 10 | pass |
| `light-extended-1-on` | Extended | Reverse-Z | 1 | 238 | pass |
| `light-extended-1-off` | Extended | Reverse-Z | 0 | 205 | pass |

All eight runs exited normally with no trap, `R6025` or `FD000021`; each driver log had a
RESZ transfer from the 1088×612 depth attachment. All eight logs verified with
`verify-lighting` (including `--extended`, `--reverse-z` or `--no-terrain` as applicable).
Each Terrain=1 replay showed 22 AddPass trace entries, 41 native lighting updates,
`max_points=6 max_lights=7`, colors/positions register counts matching the uploaded 6
point lights, both sun registers set, and `path=original pass=560` fallback for the LOD blend
pass. Each Terrain=0 replay loaded no `SLS2` shaders and emitted no `vpt` trace.

The 1280×720 night recordings were compared with `ffmpeg` at steady frames matched before and
after spawning scene lights (frames near camera/scene transitions were excluded because the
recordings can differ by a frame or two around a transition). Difference metrics are mean
absolute per-channel byte delta over all 921,600 pixels and percentage of pixels with RGB
delta sum >12:

| Profile / convention | Pre-spawn frames | Pre-spawn mean / changed | Post-spawn frames | Post-spawn mean / changed |
| --- | --- | --- | --- | --- |
| Base Forward-Z | 3100–3400 | 1.23–1.47 / 2.5–4.4% | 3700–3800 | 13.52–14.12 / 65.2–65.6% |
| Base Reverse-Z | 3100–3400 | 1.13–1.36 / 1.8–3.1% | 3700–3800 | 14.49–15.48 / 65.6–67.9% |
| Extended Forward-Z | 2300 | 1.25 / 1.8% | 2700–3300 | 8.69–10.21 / 58.0–60.5% |
| Extended Reverse-Z | 2300 | 1.57 / 3.3% | 2700–3300 | 14.68–15.53 / 70.8–74.0% |

Sampled Goodsprings Source frames show warm point-light pools across the rocky terrain with
Terrain=1 and visibly less/absent illumination with Terrain=0 (for example Base Forward-Z
frames 3600 and 3700, peak channel deltas 103 and 211). Peak deltas in the post-spawn table
ranged from 201 to 251. No missing terrain, menu blockage, trap or visual corruption was
observed in the sampled frames.

**Final regression checks (2026-12-23).** The standard render matrix re-ran the updated
three-exterior + saloon replay on the final 375-hook build with Terrain on:
Base Forward-Z 37 loose shaders, Base Reverse-Z 252, Extended Forward-Z 43, Extended
Reverse-Z 238. All four passed `verify-render` with a RESZ 4× transfer, Flamer fuel
200→182/179 (Base) and 200→161/175 (Extended), and no trap markers. The bridge test
(including the six Phase 5A deterministic suites), emit-hooks test, tickfix discovery test,
heap diagnostics test, modlist I/O test (200 checks), FNV host compilation (70 sources),
`uv run tools/vnv_audit.py --check-render` (153/153 sources, both profiles and all six
provider cases) and both `git diff --check` whitespace checks passed.

**Final particle validation and depth replays, 2026-12-23**

The 394-hook build contains 86,063 emitted functions, including the secondary
`g_bc8d40` entry for SetupTextures. The normal FNV installer passes the checked-in
`symbols/fnv/extra_entries.json`, which already includes this entry. The smaller
development translation used the single relevant pair documented in the handoff.

The first trace with depth bound still produced an overexposed, speckled Flamer.
Both particle declarations at byte offset 24 now use D3DDECLTYPE_D3DCOLOR (4,
normalized BGRA). The old type UBYTE4 (5) fed raw bytes to the shader. The previous
unit test had encoded the same wrong value. The soft shader is selected only after
checking that the last stage holds this pass's INTZ texture and that the c41, c8
and c9 uploads succeeded. The bridge tests cover stale depth, oversized stage counts
and a failed upload at each register.

Use `FME_VPP_TRACE=1` and `verify-render --extended --require-particle-trace` for
positive Extended runs. It requires the shader loads, 22 stages, a nonempty lock and
vertex pack, and a real soft shader swap on a pass with prior depth setup. The old
zero-setup run would fail. Use `--particles-off` for controls. The optional
`--recording <rec.mov>` check samples 15 frames (3180–3320) from the Extended
Flamer replay at 160×90. It flags a missing warm burst or excessive white clipping.
This is a scene-specific regression check, not a per-pixel comparison with Windows.

| Extended replay | Loaded loose shaders | Peak warm pixels | Peak near-white pixels | Result |
| --- | ---: | ---: | ---: | --- |
| Reverse-Z before color fix | 268 | 694 | 3358 | Rejected |
| Forward-Z, particles on | 73 | 905 | 0 | Pass |
| Reverse-Z, particles on | 268 | 1056 | 2 | Pass |
| Forward-Z, particles off | 43 | 1261 | 4 | Pass |
| Reverse-Z, particles off | 238 | 1191 | 2 | Pass |

Each corrected particle replay recorded 11 setup signatures, five updates, two lock
formats and three packing paths. The selected shaders rendered a yellow-orange flame
against the rocks. Both depth conventions passed the strict trace and driver checks.
The opt-out recordings came from the preceding build with the particle path inactive.
The manifest check verified 153/153 sources. Extended accepts 73/292 by default and
292/292 under Reverse-Z. The 30 additional shaders are eligible with the provider.
The Base manifest lacks the soft pack and remains at 37/276 and 276/276 respectively.

An earlier Extended Forward-Z process trapped during the move to Goodsprings
(`0xA5DC23`, stack return `0xC4EF05`, invalid indirect call). It overlapped with a
second game process. The isolated replay passed. The cause is unconfirmed.
Do not count the trapped process as a pass or mask the trap in the runtime.

**Focused depth checks.** Use `python3 tests/vnv_gameplay.py prepare <dir>` and the
same disposable launch settings as the render replay, with `FME_DEPTH_TRACE=1`,
`FME_AUTORUN_FILE=<dir>/depth-<profile>` and `FNV_INPUT_SCRIPT=<dir>/depth-<profile>-inputs`.
Use `verify-depth <run>/fnv.log --mtld3d-log <driver-log>` with `--extended` and/or
`--reverse-z`. All four replays passed. Each recorded eight ISDOF samples during
`VATScamDOFCloseBlur` (IMAD 00053BCD). Check the c2 tuple against the measured
camera frustum for each projection. The driver recorded a 4× RESZ transfer in each
run. On the Callville Bay pier the near boards blurred during the modifier and
returned to focus on removal. At x=69800, y=66950, moving from z=2920 to 2370 and
back produced underwater flags 0 → 1 → 0 with first alpha group 1 → 0 → 1.
The four recordings agree on a pale horizontal band at the underside of the water.
The replay uses collision-free camera movement. It verifies the renderer transition
and recovery but does not establish swimming physics, underwater fog parity or
a Windows visual match. The Base depth runs preceded the color correction, which
only affects the Extended particle path. The verifier rejected 28 negative mutations.

**Reproduction.** The original ignored `build/vnv-review/` tree disappeared during
testing. The remaining runs used an APFS clone of the installed GameData and copies
of `build/p4-val/{base,extended}` under `build/vnv5-particles/review/profiles/`.
The disposable Extended list re-enables Depth Resolve, LOD Flicker Fix, Vanilla Plus
Terrain and Vanilla Plus Particles. No real profile, save or application was edited.
The corrected app is under `build/vnv5-particles/review/normalized/`. Use
`retry-extended-{0,1}` and `depth-{base,extended}-{0,1}` for the passing recordings.
The old `render-extended-1` is the negative color control. The earlier interrupted
and unsuccessful runs have been retained separately.

**Final terrain and Base controls.** The corrected build passed the Extended night
stress test in both projections with 24 selected point lights and 25 total lights
including the sun. Pass 560 retained the original path. The Base render replay
passed with 37 and 252 loose shaders respectively and a 4× RESZ transfer.
See `review/matrix_highlights.log` and `review/base-check.log`.

All eight final gameplay regressions passed on the corrected build with no failure markers. Both profiles passed combat, partial clip, VATS and GPCombat reload (see `review/matrix_gameplay.log`).

**Next work.** Preserve the rendering checks when moving to fresh Wabbajack installation
tests for both profiles. Follow with MCM persistence, ISControl, Enhanced Movement, Bad
Touch, rain, dialogue, quests and Caravan. External post-depth effect registration
and a TTW regression remain separate. No claim of full native DLL parity is made.
