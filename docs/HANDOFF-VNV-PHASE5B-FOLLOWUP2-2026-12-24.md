# VNV Phase 5B Follow-Up Handoff — 2026-12-24 (Session 2)

This handoff continues [HANDOFF-VNV-PHASE5B-FOLLOWUP-2026-12-24.md](HANDOFF-VNV-PHASE5B-FOLLOWUP-2026-12-24.md)
and records the progress completed in this session plus the exact remaining work to finish Phase 5B.

## Repository, Build, and Environment State

- **No commits, pushes, resets, stashes, or submodule updates were made.** All prior uncommitted changes
  in `MacBeth` (`HEAD 7122620`) and `upstream/fme` (`HEAD d28e043`: `fme_expr.c`, `fme_jip.c`, `hooks.txt`)
  remain intact.
- **Zero `FalloutNewVegas` processes are running.** Free disk space is ~7.7 GiB.
- **No real installation, profile, save, INI, or download was touched.** All work stayed strictly inside
  disposable `build/vnv5b/{base,extended}` and `build/vnv5b/follow`.
- **Disposable test audio is muted** (per user request to run non-audio tests muted):
  - `FALLOUT.INI` (`fDefault*Volume`, `fPlayerFootVolume`, `fMainMenuMusicVolume` set to `0.0000`) and
    `FalloutPrefs.ini` (`[AudioMenu]` `fAudioMasterVolume=0.0000`, `fVal0..fVal6=0.0000`) in both
    `build/vnv5b/{base,extended}/user/My Games/FalloutNV/` and
    `build/vnv5b/{base,extended}/home/.../profiles/<profile>/ini/`.
  - Original unmuted copies were backed up alongside each file as `*.unmuted`.
- **Binary used**: existing `build/vnv5b/follow/fixed/Fallout New Vegas.app/Contents/MacOS/FalloutNewVegas`
  via `zsh build/vnv5b/follow/ui.sh <base|extended> <label> <abs_autorun> <abs_input> <quit_s> [frame]`.
  (Always pass **absolute paths** for `FME_AUTORUN_FILE` and `FNV_INPUT_SCRIPT`, since `FalloutNewVegas`
  chdirs to `FNV_ROOT`.)

## Completed in This Session

### 1. Closed: `LoveTesterMenu` dismissal (mode `1074`) — NOT a port bug

- **Root cause (from generated disassembly of `build/vnv5b/follow/generated/tu_000f2.c`)**:
  - `LoveTesterMenu::Update` (`0x791ab0`) polls DIK `0x1e` (`A`, or `0x10` `Q` for `FRENCH`) via
    `OSInputGlobals::GetKeyState(key, 1)` (`0xa24180`) and invokes `HandleClick(4, NULL)` (`0x791e40`
    case `id=4` → `0x791e95`).
  - `0x791e95` calls `0x794d80` (sum of all 7 SPECIAL stats, AV 5–11) and compares against `[this + 0x58]`
    (`40`). At VCG01 start, all 7 SPECIAL stats are `5` (sum `35`, 5 unspent points). While `sum != 40`,
    pressing `A` or clicking `LoveTesterMenu#4` plays `UIActivateNothing` and refuses to close. Once
    `sum == 40`, it plays `OBJBookSpecialNumberFinished` and calls `0x7917a0` to close the menu.
  - `0x791cf0` handles directional nav keys (`Up` arrow DIK `200` → `HandleClick(2)` `+1` SPECIAL;
    `Down` arrow DIK `208` → `HandleClick(3)` `-1` SPECIAL).
- **Live real-input verification** (`build/vnv5b/extended/logs/lovetester-real.log`, scripts
  `build/vnv5b/follow/lovetester-real.{ar,in}`):
  - Real `E` (`tap 18`) opened `LoveTesterMenu` (`0 → 1074`, `Strength = 5.00`).
  - 5× real `Up` arrow (`tap 200`) allocated all 5 SPECIAL points (`Strength: 5.00 → 8.00 → 10.00`).
  - Real `A` (`tap 30`) cleanly dismissed `LoveTesterMenu` (`1074 → 0`) and advanced `VCG01`
    `stage=65 → 70 → 79`. No port fix needed.

### 2. Closed: `VCG01` real-input couch sit, tag edit, traits, stand-up, `W` move, and stage-200 reload

- **Real `E` couch sit from valid standing position** (`vcg01-couch-aim.log`, `vcg01-complete.log`):
  - Standing at `(1297.96, 1945, 7361)` with `angz=180, angx=30` targets `DocMitchellCouchREF`
    (`xhair=00103E55`, `sit=0`).
  - Real `E` (`tap 18`) sits the player on the couch (`sit: 0 → 2 → 3`).
- **`CharGenMenu` (mode `1048`) real tag-skill swap** (`vcg01-complete.log`, `edit_tags.gek`):
  - Untagged `Melee Weapons` (`_CurrPoints: 3 → 2`) and tagged `Science` (`_CurrPoints: 2 → 3`),
    resulting in `Science=30` base (`35` with Early Bird) and `Melee=25` base (`28` with Vault 21 Jumpsuit
    + Early Bird).
- **`TraitMenu` (mode `1084`) selection & active effect** (`vcg01-complete.log`):
  - Clicked `TraitMenu/LUM_PerkList/*:3` and `*:4` (`_CurrPoints: 0 → 1 → 2`, `"0 TRAITS LEFT"`),
    clicked `TraitMenu/LUM_ContinueButton`.
  - Confirmed `Early Bird` active (`HasPerk NVDLC03TraitEarlyBird == 1`) with its daytime `+2` SPECIAL
    bonus (`str=12 per=7 end=7 cha=7 int=7 agi=7 lck=7`). (Note: `HasPerk NVDLC03TraitLogansLoophole`
    logged `0`; check whether VNV Extended overrides/reorders the first trait slot if needed.)
- **Natural stand-up & real `W` floor movement** (`vcg01-complete.log`):
  - After Doc Mitchell finished his couch speech, real `W` (`hold 17 60`) stood the player up (`sit: 3 → 0`,
    `pos=(1257.72, 1926.14, 7361.05)`).
  - Second real `W` (`hold 17 60`) walked `+224` units across the living room to `(1306.21, 2145.29, 7361.05)`.
- **Stage 200 completion & fresh save/reload persistence** (`vcg01-complete.log`, `vcg01-reload-exit.log`):
  - Completed `VCG01` (`stage=200, run=0`, `VMQ01=1`, `VCG02=1`, `VCG04=1`) and saved fresh
    `VNV5BVCG01Clean.{fos,fme}`.
  - Fresh reload in `vcg01-reload-exit.log` (`profile=Viva New Vegas Extended mods=123 plugins=43`,
    `VNV5BVCG01Clean.fme` restored `1125 strings, 874 arrays`) persisted `stage=200, run=0`,
    `str=12 per..lck=7`, `sci=35`, `early=1`, `q_vmq01/vcg02/vcg04=1`, and real post-reload `W`
    movement (`225` units to `(2171.93, 1511.81, 7361.03)`).

### 3. Closed: Goodsprings exterior transition + `VCG02` ("Back in the Saddle") branching dialogue & completion

- **Real `E` house exit & exterior reload** (`gs-exit-sunny2.log`, `gs-vcg02-step1.log`):
  - Aiming at `GSDocMitchellHouseIntDoorREF` (`xhair=00103E61`) from `(2380, 1560, 7361) angz=115.6` and
    pressing real `E` (`tap 18`) exited to Goodsprings exterior and saved fresh `VNV5BGoodspringsExt.{fos,fme}`.
  - Reloading `VNV5BGoodspringsExt` in `gs-vcg02-step1.log` confirmed `cell=000DAEBB`,
    `pos=(-73162.9, 1312.39, 8693.87)`, `xp=10`, `caps=18`, `stim=4`, `vmq01=1/vmq10=1`, `vcg02 st=5/obj3=1`.
- **Sunny Smiles branching dialogue, bottle shooting, and quest completion**
  (`gs-exit-sunny2.log`, `gs-vcg02-step1.log`, `gs-vcg02-bottles.log`, `gs-vcg02-finish.log`,
  `gs-vcg02-complete3.log`, `gs-trudy-craft-real.log`, `gs-craft-real.log`):
  - In Prospector Saloon, opened Sunny's `DialogMenu` (`1009`) and selected
    `"Doc Mitchell said you could teach me to survive in the desert."` → saved & reloaded `VNV5BSunnyAccepted`
    (`vcg02=1, st=10, obj5=1`).
  - Behind Prospector Saloon (`0010a201`), Sunny advanced `VCG02` to `st=20, obj10=1` and granted
    `WeapNVVarmintRifle` + `30×` 5.56mm ammo.
  - Aimed at and shot Sarsaparilla bottles (`0010A207..0010A209`, `0010A202`, `0010A203`) with real
    left-clicks (`click 0`), reaching `VCG02.nTargetCount=3`, `obj10c=1`.
  - Opened Sunny's post-bottle branching dialogue (`"Okay, I'm in."` vs
    `"[END TUTORIAL] I think I've learned enough."`), selected `[END TUTORIAL]` → `obj70d=1`
    (`"Go and meet Trudy at the Prospector Saloon."`), saved & reloaded `VNV5BVCG02Done`.
  - Talked to Trudy (`TrudyRef` `00104c6d`) in `GSProspectorSaloonInterior` → completed `VCG02`
    (`vcg02=0, obj70c=1`, **`xp: 10 → 60`** +50 XP reward), saved `VNV5BCrafted`, and verified reload
    persistence across `.fos/.fme` in `gs-craft-real.log` and `gs-craft-caravan3.log`.

## In Progress & Newly Discovered Defect

### 4. Crafting (`RecipeMenu` / `QuantityMenu`) & Caravan (`CaravanMenu`)

- **REAL FME BUG FOUND during Campfire crafting (`gs-craft-caravan3.log` + partial `gs-craft-caravan4` log)**:
  - Opening `RecipeMenu` (mode `1077`, 6 prefabs injected, 70 recipes) via `openrecipe.gek`
    (`ShowRecipeMenu CampfireRecipes`), finding `"Healing Powder"` at row `*:41` (`craft_heal.gek`),
    and clicking `RecipeMenu/RM_ButtonX` (`id=7`) opens `QuantityMenu` (mode `1016`).
  - However, inside `QuantityMenu`:
    ```
    GetUIString "QuantityMenu/QM_AmountChosen/string" = "-2147483648"
    ClickMenuButton "QuantityMenu/QM_IncreaseArrow" = 1
    GetUIString "QuantityMenu/QM_AmountChosen/string" = "0"
    ClickMenuButton "QuantityMenu/QM_OKButton" = 1
    ```
    `0x7284f0` (`RecipeMenu` craft callback) sees `count == 0` (`CMP [ebp+8], 0; JZ 0x728a11`), closes
    `QuantityMenu` + `RecipeMenu`, and crafts **nothing** (`broc=3, xand=3, heal=0` unchanged).
  - **Root cause to investigate immediately**:
    - `upstream/fme/fme_jip.c:11361–11364` (`hooks.txt:277` at `0x727979`) implements
      `EnableImprovedRecipeMenu` (`gr_jipimprovedmenu.txt`) via:
      ```c
      void fme_recipe_quantity(void) {
          if (improved_recipes) wrs32(0x11d8ea8, INT32_MAX);
      }
      ```
    - In `tu_000e4.c:46544` (`0x7274f9`), `RM_ButtonX` passes `[0x011d8ea8]` to `ShowQuantityMenu`
      (`0x7aba00`). Check why `[0x011d8ea8]` is still `INT32_MAX` (or overflows 32-bit float
      `2147483647 → 2147483648.0f → -2147483648` in `QuantityMenu`), AND check whether
      `ClickMenuButton "RecipeMenu/RM_Items_InventoryList/*:41"` actually updated the selected recipe
      pointer at `[0x011d8e90] + 0x9c` (note `RM_ContainerTitle/string` stayed `"Made at ..."`!).
    - If `fme_recipe_quantity` / `0x11d8ea8` is a real FME bug (e.g. `INT32_MAX` overflows `float`
      in `QuantityMenu` or `0x727979` runs after/without clamping), add a failing unit test, apply the
      minimal fix (via `pi-executor`), rebuild `build/vnv5b/follow/fixed` via
      `zsh build/vnv5b/follow/build-fixed.sh`, and verify a real Campfire/Workbench crafting transaction
      (`BrocFlower` + `XanderRoot` → `NVHealingPowder`) + save/reload persistence.
- **Caravan (`CaravanMenu` mode `1083`)**:
  - `RingoRef` (`00104c7d`) in `GSGasStationInterior` grants `CaravanDeck` (`0015f8c3`, `deck: 0 → 1`)
    via `"What are the rules of Caravan?"`.
  - Next: after Ringo finishes his rules explanation (close/re-open dialogue with `CaravanDeck` in
    inventory), select `"How about a hand of Caravan?"` to open `CaravanMenu` (`1083`), bet
    (`CaravanMenu#37` `CBM_AutoMatchButton`, `#7` `CBM_AcceptButton`), start (`#14` `CDM_PlayButton`),
    play/resolve or forfeit (`#38` `CBM_ExitButton` + `MessageMenu/MM_Button`) for an actual cap delta
    (`caps < 118`), and verify persistence across a fresh save/reload. Document Better Caravan Windows
    DLL skip separately.

## Remaining Work to Finish Phase 5B

1. **Resolve Crafting (`RecipeMenu` / `QuantityMenu` `-2147483648`) and complete Crafting + Caravan**:
   - Diagnose `fme_recipe_quantity` (`upstream/fme/fme_jip.c:11361`) + `RecipeMenu` row selection (`0x72796f..0x727b20`, `0x7aba00`). Fix if it is a real FME defect (with failing test + minimal fix + `build-fixed.sh`).
   - Verify Campfire/Workbench crafting ingredient deduction + output creation + save/reload persistence.
   - Verify Caravan match with Ringo (`CaravanMenu` `1083`) through a real cap delta + save/reload persistence.
2. **ISControl / HUD / editor alignment & persistence + regressions**:
   - `ln_ISControl.txt` bindings are already mapped: equip gun (type 3–9, e.g. `WeapNVVarmintRifle`),
     hold Aim (mouse button 1), press `RShift` (DIK `54`) to open editor (`*ISCEd=1`,
     `HUDMainMenu\ISControl` injected), move mouse to adjust `*ISCF` (`X/Y/Z/tX/tY`), press `Enter`
     (DIK `28`) to save to `config/ISControl/<WeaponEditorID>.ini`, release Aim to close cleanly
     (`*ISCEd` erased, UI unloaded, controls restored), reload and verify saved INI values reload into `*ISCF`.
   - **If shared code changed** (e.g. `fme_jip.c`), rebuild `build/vnv5b/follow/fixed` and re-run Base and
     Extended `combat`, `clip`, `vats`, and `GPCombat` roundtrip (render/lighting/depth only if rendering
     code changed).
3. **Run full deterministic test suite**:
   - `python3 tests/fme_compat_bridge_test.py`
   - `python3 tests/emit_hooks_test.py`
   - `python3 tests/modlist_io_test.py`
   - `python3 tests/vnv_particle_trace_test.py`
   - `python3 tests/tickfix_discover_test.py`
   - `python3 tests/heap_diagnostics_test.py`
   - `python3 tools/build.py host-check --game fnv`
   - `uv run tools/vnv_audit.py --check-render`
   - `git diff --check` and `git -C upstream/fme diff --check`
4. **Update audit docs**:
   - Update opening section of [VNV-AUDIT.md](VNV-AUDIT.md) (and
     [VNV-PHASE5B-INSTALLATION-AUDIT.md](VNV-PHASE5B-INSTALLATION-AUDIT.md) if A–G/gap classification
     changes) with exact builds/commands, all new evidence logs and saves, Base vs Extended coverage,
     fixture-only vs real-game cases, remaining partial/absent features, TTW status (blocked without
     disposable fixture), Phase 6 recommendation, uncommitted state, and zero running processes.
   - Optionally restore `*.unmuted` disposable INI backups once all game runs are complete.

## Key Disposable Saves Ready for Reuse

Under `build/vnv5b/extended/home/Library/Application Support/MacBeth/Mods/FalloutNV/profiles/Viva New Vegas Extended/Saves/`:

- `VNV5BVCG01Clean.{fos,fme}` — VCG01 stage 200 completed (`Strength=10` base / `12` Early Bird, `Science=35`, `Early Bird` active).
- `VNV5BGoodspringsExt.{fos,fme}` — Goodsprings exterior right after real-`E` exit from Doc Mitchell's house (`xp=10`, `VMQ01` obj 10).
- `VNV5BSunnyAccepted.{fos,fme}` — Sunny Smiles `VCG02` accepted in Prospector Saloon (`st=10, obj5=1`).
- `VNV5BVCG02Done.{fos,fme}` — 3 bottles shot (`tgt=3, obj10c=1`), `[END TUTORIAL]` selected (`obj70d=1`).
- `VNV5BCrafted.{fos,fme}` — `VCG02` completed via Trudy (`vcg02=0, obj70c=1, xp=60`), standing at Goodsprings Source Campfire (`000cdb95`) with `BrocFlower=1, XanderRoot=1`.
