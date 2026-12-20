# Viva New Vegas compatibility audit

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
