# SKSE mode for Skyrim Classic

This experimental mode targets [SkyUI 5.1](https://www.nexusmods.com/skyrim/mods/3863) on Skyrim LE 1.9.32. It implements the subset of [SKSE Classic 1.7.3](https://skse.silverlock.org/) used by SkyUI in the native MacBeth host. It does not run the Windows loader or SKSE DLL plugins. Skyrim Special Edition, SKSE64, and Windows `.skse` interoperability are outside the current scope.

## Setup

1. Build Skyrim with the updated installer. The build validates the TESV executable SHA-256 against `symbols/skyrim/metadata.json` and checks 23 translated hook sites (including pre+post hooks on `0x856cdd`, `0x84e1cd`, and `0x84e5e0`, plus pre-hook `0x84fc93` for `ExtendAlchemyCategories`). Existing app binaries must be rebuilt.
2. The installer stages all 60 official Classic 1.7.3 compiled Papyrus scripts under `~/Library/Application Support/MacBeth/SKSE/1.7.3/scripts`. To verify or retry separately, run `python3 tools/skse_scripts.py --verify` or `python3 tools/skse_scripts.py` (pass `--root /path` to target an isolated root or `--archive /path/to/skse_1_07_03.7z` for a local official archive). Both `tools/skse_scripts.py` and the launcher VFS (`macos/FNVModManager.m` + `macos/skse_script_manifest.h`) validate all 60 `.pex` files by exact SHA-256, refuse symlinks, unsafe collisions, and in-place hard-link edits, stage atomically with rollback and post-swap verification while preserving unrelated nested files, subdirectories, hidden/empty directories, and temp-like filenames without touching pre-existing PID-named backups, and never write into the game's Data directory. If the script set is missing or damaged, the VFS refuses to mount it and vanilla Skyrim remains available. For isolated QA, `SKYRIM_SKSE_SCRIPTS_DIR` overrides the script root path.
3. In **Mods…**, enable SkyUI 5.1 and **SkyUI.esp** in the intended profile. Keep its matching BSA and check for loose scripts or interface files that override it.
4. Open the launcher (hold **Option** if you normally skip it), enable **SKSE mode**, and play. The checkbox defaults to off. The environment variable `SKYRIM_SCRIPT_EXT=1` or `0` overrides the saved preference for that launch.
5. Load a separate test save and allow SkyUI time to initialize. Check Inventory and **System → Mod Configuration → Sky UI**. For diagnostics, set `SKYRIM_TRACE_SKSE=1` and `FNV_STDERR=1` before launching. Look for the Papyrus registration line (`67` functions), installed movies, translations, and responses from the Journal Menu.

`macos/OptionsSkyrim.m` persists the checkbox as `SkyrimSKSEMode` (default off), lets `SKYRIM_SCRIPT_EXT=0/1` override it for one launch, and preserves an explicit `bGamepadEnable=0` (preferring `[MAIN]` over other sections).

The dedicated SKSE mode row in `OptionsSkyrim.m` is reflected by the Mod Manager's **SKSE: On/Off** summary indicator. Its Papyrus **Scripts** compatibility column is implemented by `upstream/recomp/host/skse_compat.c` and `skse_compat_table.h`, routed through `fme_macbeth_shim.c` under `WITH_SKSE`; it reports mod compatibility, not save compatibility. **Save Diagnostics…** is a separate, read-only tool for save compatibility; see [Skyrim Save Diagnostics](SKYRIM-SAVE-DIAGNOSTICS.md), including the USLEEP 3.0.16 troubleshooting example. That example found 27 missing script types and 119 runtime warnings from previously removed scripted mods identically with or without USLEEP; resaving/reloading a disposable test cleared 52 removed variables and 15 `ObjectReference` → `Actor` type changes, while 12 `CritterSpawn..OnLoad` stack warnings persisted. The native Papyrus implementation includes `Game.GetModByName`, `StringUtil.Find`, `Book.GetSkill`/`GetSpell`/`IsRead`/`IsTakeable`, and the object-array element assignment fix covered by `tests/skyrim_array_assignment_test.py`. Scaleform translations are loaded per active mod from `Interface/Translations/<mod>_<lang>.txt`, falling back to `_ENGLISH.txt` when the active language is missing.

To return to vanilla, disable both SKSE mode and SkyUI and use an unmodified save. Keep each `.macbeth-skse` sidecar file next to its matching `.ess` save. Version 2 `.macbeth-skse` sidecars record the active plugin table alongside event registrations and remap mod-index bytes on load (dropping handles from uninstalled plugins while preserving `0xFF` dynamic forms); legacy v1 sidecars remain readable without remapping.

## Audio muting and isolation

- Automated launches set `FNV_MUTE_AUDIO=1` in the filtered child environment and abort via `verify_mute_env()` (`tests/skse_qa_harness.py`) if that exact value is missing or differs from `"1"`.
- Muting covers `AVAudioEngine` / `AVAudioSourceNode` output in `macos/FNVNativeMedia.m` (atomic mute flag checked before node setup, zeroed buffers, `*silence = YES`, and `mainMixerNode.outputVolume = 0.0f`), `AVPlayer` video audio in `macos/FNVNativeVideo.m` (`muted = YES` and `volume = 0.0f` on open/resume), and DirectShow `AVAudioPlayer` graphs in `upstream/recomp/host/dshow.m` (`prepare_player`, `BA_put_Volume`, and `MC_Run`). All three use strict `strcmp(v, "1") == 0` matching and never modify system volume or audio routing.
- `tests/audio_mute_test.py` compiles the real `macos/FNVNativeMedia.m` against an offline `AVAudioEngine` manual-rendering graph (no speaker output) to verify strictly zero PCM samples when muted and intact non-zero samples when unmuted.
- Each scenario stages a fresh temporary `SKYRIM_USER_DIR` and `SKYRIM_MODS_ROOT` (reused only for intentional save/reload tests) while treating `GameData`, original saves, active profiles, and installed apps as read-only.
- `macos/OptionsSkyrim.m` preserves an explicit `bGamepadEnable=0` in `SkyrimPrefs.ini` (preferring the last value under `[MAIN]`, falling back to the last value anywhere) so an attached `GCController` does not force gamepad mode and disable keyboard bindings.

## Automated checks

Run these from the repository root (no game assets required):

```sh
for t in skse_scripts_test skse_test skse_qa_test skse_crafting_qa_test \
         skyrim_array_assignment_test skyrim_save_reader_test \
         skyrim_save_diagnostics_test skyrim_save_diagnostics_ui_test audio_mute_test \
         mtld3d_fastpath_test script_ext_patch_test script_ext_test fose_test \
         fme_shim_test fme_compat_bridge_test fme_binary_classify_test \
         fme_ui_path_test modlist_io_test; do
  python3 "tests/$t.py"
done
for game in skyrim fallout3 fnv oblivion; do
  python3 tools/build.py host-check --game "$game"
done
bash -n quick-install.sh
```

The opt-in GUI check `python3 tests/skse_launcher_test.py` compiles the real `macos/OptionsSkyrim.m` with an isolated `NSUserDefaults` suite, stubbed external dependencies, and AppKit `performClick:`. It is distinct from a physical mouse test; CI runs noninteractive regressions only.

`tests/skse_scripts_test.py` verifies the pinned 60-script manifest consistency between `tools/skse_scripts.py` and `macos/skse_script_manifest.h`, offline reuse of valid caches, rejection of empty/missing/corrupt/symlinked files (including files outside the original 11), archive checksum mismatch, interrupted extraction/copy/swap/post-swap-verification rollback, preservation of unrelated nested trees (including deep, hidden, empty, and temp-like entries), hard-link isolation, unsafe collision refusal, preservation of pre-existing PID-named backups across repeated repairs, and the native C `skse_validate_scripts_dir()` helper.

`tests/skse_test.py` verifies disabled mode, console-table rejection, all 23 hook sites (including missing-site, duplicate-label, and altered-instruction rejection), archive checksum and partial-install rejection, item info / disenchant / magic IDs, duplicate `BaseExtraList` instances, absolute container/gold counts, favorites and equipment helpers (including `Actor.EquipItemById` swapping a worn plain weapon or armor for a tempered/enchanted duplicate of the same base form), case-insensitive mod events, duplicate registration prevention, queued UI calls on destroyed menus, input clamping, `skse_active_effects_reset()`, Crafting Menu key suppression for `SKIFM_groupAdd` subscribers (rebound keys, unrelated listeners, close/reset), and sidecar persistence (v2 load-order remapping across plugin shifts, `0xFF` dynamic form preservation, uninstalled-plugin dropping, legacy v1 compatibility, and malformed sidecar rejection).

`tests/skse_qa_test.py` and `tests/skse_crafting_qa_test.py` verify the harness, `parse_sidecar()`, shared load-segment parsing (`parse_load_segments` / `validate_valid_load_segment`), strict `--expect` / `CAPTURE ONLY` behavior, `check_smoke()`, authoritative `[skse:barter]` / explicit `--vendor-evidence-json` merchant validation (rejecting bare ambiguous logs, `offered` price contradicting the cap dialog across all transaction events, overpayment, underpayment, vendor mismatch, placeholder offers on selected items, and altered cancel balances), end-to-end `SKIFM_groupAdd` → `Actor.EquipItemById` → instance ID binding in `check_enchanted()`, strict sidecar/profile/reload registration checks in `check_sidecars()`, `check_loads()`, and `check_groups(reload=True)` (requiring exactly one valid `loaded_keys` record per valid load segment, rejecting missing/duplicate/contradictory/leaked key lists, enforcing remapped `{60,61,62,64}` semantics on `reload`, and handling explicit zero-key fixtures with `loaded_keys none`), ordered station-specific Crafting Menu interaction checks across all seven stations (including forge cancel, depletion retry, and alchemy recipe-derived `Potion of Fortify Health` verification independently on both the creation modal — parsed separately from `Discovered effects:` — and the newly created dynamic inventory instance, rejecting wrong products, failed brews, stale/duplicate dynamic forms, and missing modal or item-name evidence), `combinations`, `spells`, `hud`, `remap`, `tempered-group` (weapons and armor across restart), and negative-fixture rejection for missing, restrictions, stolen, icons, and synthetic BSA extraction / translation-fallback validation.

## Opt-in live gameplay commands

Use a packaged experimental `Skyrim.app` (never `~/Applications/Skyrim.app`), English Skyrim LE 1.9.32 with all official DLC, SkyUI 5.1, default bindings, and a disposable copy of a manual save (`--save` is always required):

```sh
export FNV_MUTE_AUDIO=1
APP="$PWD/build/SKSE-Validated/Skyrim.app"
SKYUI="$HOME/Library/Application Support/MacBeth/Mods/Skyrim/mods/SkyUI_5_1-3863-5-1"
SAVE="/path/to/Save 9 - Helgen Keep.ess"
GROUP="/path/to/p5grpreal.ess"
ENCH="/path/to/p4enchfinal.ess"

python3 tests/skse_qa_harness.py vanilla-off --app "$APP" --save "$SAVE"
python3 tests/skse_skyui_smoke.py --app "$APP" --save "$SAVE" --skyui "$SKYUI"
python3 tests/skse_skyui_scenarios.py merchant --app "$APP" --save "$SAVE"
python3 tests/skse_skyui_scenarios.py alchemy --app "$APP" --save "$SAVE"
python3 tests/skse_skyui_scenarios.py combinations --app "$APP" --save "$SAVE"
python3 tests/skse_skyui_scenarios.py spells --app "$APP" --save "$SAVE"
python3 tests/skse_skyui_scenarios.py hud --app "$APP" --save "$SAVE"
# Use the appropriate fixture saves (p5grpreal.ess, remapcheck.ess, p4enchfinal.ess):
python3 tests/skse_skyui_scenarios.py remap --app "$APP" --save "$GROUP"
python3 tests/skse_skyui_scenarios.py reload --app "$APP" --save "/path/to/remapcheck.ess"
python3 tests/skse_skyui_scenarios.py behavior --app "$APP" --save "$GROUP"
python3 tests/skse_skyui_scenarios.py sidecars --app "$APP" --save "$GROUP"
python3 tests/skse_skyui_scenarios.py enchanted --app "$APP" --save "$ENCH"
python3 tests/skse_skyui_extended.py profiles --app "$APP" --save "$GROUP" --alternate "$ENCH"
python3 tests/skse_skyui_extended.py renderer --renderer legacy --app "$APP" --save "$GROUP"
python3 tests/skse_skyui_extended.py renderer --renderer mtld3d --app "$APP" --save "$GROUP"
python3 tests/skse_skyui_extended.py enchanting --app "$APP" --save "$SAVE"
python3 tests/skse_skyui_extended.py tempered-group --app "$APP" --save "$SAVE"
python3 tests/skse_skyui_extended.py restrictions --app "$APP" --save "$ENCH"
python3 tests/skse_skyui_extended.py stolen --app "$APP" --save "$GROUP"
python3 tests/skse_skyui_extended.py icons --app "$APP" --save "$GROUP"
python3 tests/skse_skyui_extended.py translation-fallback --app "$APP" --save "$GROUP"
```

Required fixture saves:

- Helgen Keep manual save (`$SAVE`): fresh vanilla/crafting/smoke/enchanting/merchant/alchemy/spells/hud/combinations baseline.
- `p5grpreal.ess` (+ matching `.macbeth-skse`): group 1 shield, group 2 greatsword + armor; used for remap, armor/hands/conflict/missing, behavior, sidecars, icons, stolen, renderer, profiles, translation-fallback.
- `p4enchfinal.ess` (+ matching `.macbeth-skse`): renamed enchanted sword + plain copies + learned Fire Damage; used for enchanted, restrictions, profiles (`--alternate`).

Visual-only manual checks:

- `stolen`: red stolen-hand icons and the `Stolen` label.
- `restrictions`: already-known and incompatible-effect messages.
- `icons`: Celtic theme and `Disable Item Colors` before/after reload.
- `translation-fallback`: raw `$KEY` tokens on screen.
- `EnchantConstructMenu`: `1024x640` vs `1280x720` `FILTER`/help boundary.
- Active Effects HUD icon bar.

All seven crafting stations (`forge`, `grindstone`, `workbench`, `smelter`, `tanning`, `cooking`, `alchemy`) are supported via `python3 tests/skse_skyui_scenarios.py <station> --app "$APP" --save "$SAVE"`. Pass `--width` / `--height` (for example `1280` × `720`) or `--renderer mtld3d` as needed.

## QA fixture and input notes

- For disposable crafting, enchanting, barter, container, and favorites checks, stage items via console inside `QASmoke` or `WhiterunBelethorsGeneralGoods` and activate stations/NPCs with `prid <ref>; activate player`. Wait ~90 frames after `set gamehour to 12` before activating Belethor.
- Clear the SkyUI `Search` box between `EnchantConstructMenu` tabs.
- In `Alchemy` and `Enchanting`, `Tab` opens a confirmation `MessageBoxMenu` (`Quit Alchemy?` / `Quit Enchanting?`) that closes with `Y`.
- One-button `Ok` modals in Alchemy are resolution/height dependent at `1024x640` after `mouse -180 -180` (which moves from center `(512, 320)` to `(373, 204)`): `"Potion creation failed"` → `mouse 174 215`, 2-ingredient potion → `mouse 174 324`, 3-ingredient potion (6 effects) → `mouse 174 360`.
- In `FavoritesMenu`, `F` starts group assignment at index `-1` and assigning resets the list selection to row `0`, so scripted runs normalize with `Up` presses before `Down × row`. Removing items from a group uses a single `Space` (focus group bar) → `Down` → `F` (`SKIFM_groupRemove`).
- Under `mtld3d` (`upstream/recomp/host/d3d9_mtld3d.c`), the host calls `input_frame_draws(__atomic_exchange_n(&g_script_draws, 0, __ATOMIC_RELAXED))`, counting DrawPrimitive, DrawIndexedPrimitive, DrawPrimitiveUP (slot 83), and DrawIndexedPrimitiveUP (slot 84), so `waitsteady` works under `mtld3d`; PNG dumps remain legacy-only. Start `FavoritesMenu` tests from a save with at least one favorited item.
- Belethor's starting vendor gold can vary across fresh loads (for example 757, 759, 761, or 762 observed). With `SKYRIM_TRACE_SKSE=1`, `skse_ui.c` logs read-only `[skse:barter]` state (vendor label, vendor gold, player gold, selected item/count/offer, and cap confirmation text), and `check_merchant` validates exact `min(offered, vendorGold)` player/vendor deltas, cancellation invariance, item removal, and vendor identity. For replaying older logs that predate `[skse:barter]` traces, pass `--vendor-evidence-json` backed by inspected frames; bare logs without independent vendor evidence are rejected.
- `tests/skse_skyui_scenarios.py` uses `FNV_MAX_FPS=60` and `FNV_LSFG=2`, which is required for time-based tests like the 60-second HUD potion expiration (running at 120 FPS can expire frame-count delays early).

## Verified limitations

- No interchange with Windows `.skse` files (load-order remapping is supported for v2 `.macbeth-skse` sidecars; legacy v1 sidecars load without remapping).
- No Windows DLL plugins, SKSE64, or Skyrim SE support.
- `UnequipItemEx` reads `entryData->countDelta`, matching Classic SKSE 1.7.3.
- `upstream/recomp/host/skse_events.c` tracks Crafting Menu open/close (reset in `skse_events_reset()`) and suppresses key events (including rebound keys) for handles subscribed to `SKIFM_groupAdd` (case-insensitive), while unrelated listeners continue to receive keys.
- Native Skyrim LE `EnchantConstructMenu` rename still does not call `skse.AllowTextInput(true)`; live probe confirmed `Esc` does not cancel the rename box (focus stays in rename), whereas `Tab` cancels rename, restores the original item name, and keeps Crafting Menu open.
- Overriding `sLanguage` to an unsupported base-game locale traps inside Skyrim's own startup loader before Main Menu because the game's `.STRINGS` are absent. Missing SkyUI translation fallback is validated both synthetically (`tests/skse_test.c`) and live via `tests/skse_skyui_extended.py translation-fallback` (extracting `SkyUI.bsa` v104 flags=27 without `interface/translations/skyui_english.txt` while keeping `sLanguage=ENGLISH` and the base `.STRINGS` intact; visual check confirms raw `$KEY` tokens).
- At `1024x640` in `EnchantConstructMenu`, `skse_layout_enchanting` wraps the help header to 3 lines cleanly without overlapping `FILTER`, though the text sits close to the right edge; at `1280x720` it sits cleanly inside the right column with comfortable margin.
- `trace_player_state` prints up to `256` inventory items (gold is always computed directly via `skse_item_total_count`).

## Live verification notes

Keep detailed QA evidence (logs, screenshots, hashes, and JSON summaries) outside Git in a durable local directory (for example `~/Library/Logs/MacBeth-SKSE-Final`). Do not commit or distribute game assets or personal saves.
