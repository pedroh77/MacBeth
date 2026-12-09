# Vendored Upstream: FNV-Mac-Extension (FME)

- **Repository:** https://github.com/bmbowdish/FNV-Mac-Extension
- **License:** GPL-3.0-or-later (Copyright (C) 2026 Braden Bowdish; see `LICENSE` and `CREDITS.md`)
- **Vendored commit:** `fa3b7ec56f4efb24fa4872deb6aed86d11f08bee`
- **Local MacBeth deltas (kept minimal for easy upstream sync):**
  1. `fme_jip.c`: `#ifdef MACBETH_HOST` in the two `fpop()` helpers to read Ghidra/MacBeth's shift-register x87 layout via `fme_x87_pop(cpu)` (`return fme_x87_pop(cpu);` in both).
  2. `plugin_names.txt`: a `#Project Nevada` section (base `2125`) for the eight `PN_*` commands below; nothing
     else in the file moved.
  3. `fme_nvse_input.c`: `fme_nvse_list_clear()`, a non-static entry point onto the file's own `ListClear` code, so
     `fme_jip.c` can give Project Nevada's `PN_ListClear` the same BGSListForm handling instead of a copy of it.
  4. `fme_jip.c`: 17 extender-plugin commands, written here (none copied from an extender; see the file header for the
     sources read for behaviour). Their layouts were checked against xNVSE's, JIP LN NVSE's and CommonLibNV's headers:
     * Project Nevada (`pn_nvse.dll`) — the eight commands Project Nevada Core and Rebalance call:
       `PN_GetProjectileExplosion`, `PN_GetExplosionDamage`, `PN_GetExplosionForce`, `PN_SetExplosionDamage`,
       `PN_SetExplosionForce`, `PN_ListClear`, `PN_GetConditionDamagePenalty`, `PN_SetConditionDamagePenalty`.
     * Just Assorted Mods (JAM) — its JIP LN NVSE and JohnnyGuitar NVSE commands: `SetIdleAnimPath`, `StopIdle`,
       `GetNifBlockTranslation`, `GetAnimSequenceFrequency`, `PlayAnimSequence`, `RefreshItemsList`,
       `GetSelectedItemRef`, `ShowQuantityMenu`, `HighlightBodyPartAlt`.
     With these registered, both mods scan as `Ready` in the mod manager instead of `Partial`.
  5. `fme_nvse_ui.c`: `fme_ui_put_float()` / `fme_ui_put_string()` call `ui_value(path, 1)`
     (`Tile::GetOrCreateValue`) instead of `ui_value(path, 0)` (`Tile::GetValue`). MCM 1.5 (and its
     companions) write menu traits whose values MCM's own XML never declared and read them back in the
     same frame, so upstream's read-only lookup made every `SetMCMFloat`/`SetMCMString` a silent no-op
     and the MCM list stayed blank. This matches what `upstream/recomp/host/script_ext.c`'s
     `ui_set_float` / `ui_set_string` do (they create the value on an existing tile once the trait name
     is valid, and still return 0 when the tile or the trait name is not there). `fme_ui_get_float()`
     keeps the read-only lookup, and `SetUIFloat`/`SetUIString`/`SetUIFloatAlt` are unchanged (they
     already used index 1).
  6. `fme_jip.c`: the MCM command set (`GetMCMFloat`, `SetMCMFloat`, `SetMCMFloatMass`, `SetMCMString`,
     `SetMCMStringMass`, `SetMCMModList`, `GetMCMListWidth`) is brought back in line with the legacy
     `script_ext.c` handlers MCM 1.5 was first made to work against:
     * `mcm_path()` now returns 0 for an element number outside the known table (0, 1, 2, 3, 4, 5, 9,
       15, 17) and for an empty trait, exactly like `build_mcm_path()`; those calls read/write nothing.
       The `MCM_ModList` cases also follow it: items 24..33 are `SubMenu1..SubMenu10`, items 1..23 are
       `Mod1..Mod23`, anything else is `MCM_ModList/<trait>`.
     * `SetMCMFloat` / `SetMCMString` / `SetMCMFloatMass` / `SetMCMStringMass` set the result to 1 when
       at least one `fme_ui_put_*` succeeded (`applied ? 1.0 : 0.0` in `script_ext.c`), and the mass
       forms run over at most 256 entries per call.
     * `SetMCMModList` only acts for n 1..23 and 24..33, sets `_enable`, `_modIndex`, `_modIndex2` on
       `MCM_ModList/Mod<n>/` (or `SubMenu<n-23>/`), and — only when a form was given — writes the form's
       name to both `Mod<n>/text/string` (or `SubMenu<n-23>/text/string`) and
       `MCM_ModTitle/Title<n>/string` (or `SubTitle<n-23>/string`). A zero form no longer blanks the
       entry's text (legacy leaves it alone), which is what made MCM's list lose its entries.
  7. `fme_nvse_ui.c`: `child_of()` follows the game's own child list and NVSE's index rules, because
     MCM 1.5, Project Nevada and Just Assorted Mods all address tiles by `"*:N"`/`"Name:N"`:
     * FNV's `Tile::AddChild` (0x00a0c9f0) **prepends** to `children.first` (`+0x04`), so XML declaration
       order is `children.last` (`+0x08`) walked back through `node->prev` (`+0x04`). Upstream walked
       forward from `+0x04`, which returned siblings in reverse declaration order.
     * NVSE's wildcard is 1-based while a named index is 0-based: `"*:1"` and `"*:0"` are both the first
       child, `"MCM:0"` is the first `MCM` and `"MCM:1"` the second. Upstream treated both as 0-based.
     * `"Menu/.../childcount"` is a virtual trait answered from `Tile::childCount` (`+0x0c`) when
       `Tile::GetValue` finds nothing — `Tile::TextToTrait` does not know the name, so a fallback is the
       only way it can produce a number at all. Implemented once as `ui_childcount()` and used by
       `GetUIFloat`/`fme_ui_get_float`/`GetUIFloatInherited`, matching `script_ext.c`'s `ui_get_float`.
       `MCMMainScript` line 167 calls `GetUIFloat "StartMenu/NOGLOW_BRANCH/main_container/childcount"`.
     * The plain-name fast path (`Tile::GetChildByName`) is kept unchanged: it is the game's own answer
       for a name unique in that subtree, and only the `":N"`/`"*"` forms need the ordered walk.
  8. `fme_jip.c`: `SetMCMModList` declares the parameter list `"01018181bd"` (slot int, enable int, then
     optional modIndex int, optional modIndex2 int, optional item any-form) as `script_ext.c`'s
     `p_mcm_mod_list` does, instead of five required parameters. `c_setmcmmodlist()` reads the optional
     arguments through `HAS()` so `SetMCMModList slot enable` (which MCM 1.5's own scripts call) no longer
     resolves absent arguments; `FME_TRACE_MCM=1` logs each written slot.
  9. `fme_nvse_input.c`: `ListAddForm` (0x1442, four parameters) and `ListAddReference` (0x1443, three)
     read the optional `checkForDup` argument and refuse a duplicate exactly as NVSE and `script_ext.c`'s
     `cmd_list_add_form` do (`*r` stays -1, the list is untouched) unless the script passes 0. The old
     code inserted duplicates at `a[1]`/`a[2]` positions that shifted meaning under the new arity.
 10. `fme_nvse_refs.c`: `InventoryChanges::GetCount(bool)` (0x004c8fd0) returns `count + 1`. The game's own
     `TESObjectREFR::GetInventoryCount` (0x00575590) subtracts 1 from that value, so `GetNumItems` now
     reports `n > 0 ? n - 1 : 0` like the game does (JAM and Project Nevada Rebalance size their loops
     from it, and one extra item made them read a form outside the player's inventory), and
     `fme_all_items` / `fme_inv_refs_for_item` subtract 1 from `total` before the
     `InventoryChanges::GetItembyIndex` loop so it no longer probes one slot past the end.
 11. Nothing else is modified. Everything else MacBeth needs lives outside this directory:
     - `upstream/recomp/host/fme_shim/` — the isolated runtime view (`rt32.h`, `cpu32.h`) the 18
       translation units here are compiled against, plus the declarative host hook list.
     - `upstream/recomp/host/fme_macbeth_shim.{h,c}` — the host side of that contract, including the
       Data/ VFS routing these sources expect (MacBeth's overlay resolver in `shims_files.c`).

## How MacBeth builds it

`tools/build.py` compiles the 18 `*.c` files listed in `fme.mk` with

    -DWITH_FME -DMACBETH_HOST -I upstream/recomp/host/fme_shim -I upstream/fme -I <tmp, plugin_names.inc>

and deliberately **not** with `-I upstream/recomp` or `-I upstream/recomp/host`: these sources must
never see `rt.h`/`host.h`, whose `CPU` and accessors differ from `fme_shim/cpu32.h` and
`fme_shim/rt32.h`. `plugin_names.inc` is generated from `plugin_names.txt` by the same rule `fme.mk`
uses, and the extension is linked with `-lz` (`fme_compat.c` unpacks plugin BSAs).

`--legacy-script-ext` (Fallout: New Vegas only) keeps the older `upstream/recomp/host/script_ext.c`
shim and skips this directory entirely. Fallout 3, Oblivion and Skyrim never compile it.

## Regression coverage for items 7-9

`tests/fme_ui_path_test.py` compiles `fme_nvse_ui.c` against synthetic guest Tile nodes (children added
with FNV's prepend semantics) and pins the declaration order, both `":N"` index rules and the
`childcount` fallback through `GetUIFloat` and `fme_ui_get_float`. `tests/fme_compat_bridge_test.py`
links every unit here, so the `SetMCMModList` parameter list and the `ListAddForm` arity are compiled in
`-Werror` builds too. Both run in `.github/workflows/game-host.yml`.