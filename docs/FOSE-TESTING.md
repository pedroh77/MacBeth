# Fallout 3 FOSE validation

Run the same checks on GOG 1.7.0.3 and Steam 1.7.0.4. The profiles use separate
addresses and translated instruction sites. The launcher enables the extension
only for a recognized build when **FOSE mode** is selected.

## Automated checks

From the MacBeth root with the pinned `upstream/fme` submodule present, run

```sh
python3 tests/fose_install_test.py
python3 tests/fose_test.py
python3 tests/script_ext_patch_test.py
python3 tests/script_ext_test.py
python3 tests/fme_shim_test.py
python3 tests/fme_compat_bridge_test.py
python3 tests/fme_binary_classify_test.py
python3 tests/fme_ui_path_test.py
python3 tests/vnv_caravan_test.py
python3 tests/modlist_io_test.py
python3 tools/build.py host-check --game fallout3
python3 tools/build.py host-check --game fnv
```

The installer test exercises the shell decision for a checkout missing FME.
The FOSE suite builds the callbacks for each executable profile, checks the
70 opcode/name pairs used by the surveyed FWE plugins, and exercises command
behavior with synthetic guest objects. It also covers disabled mode and an
invalid original table. The New Vegas checks cover NVSE integration, script
patches, compatibility reports and UI paths. Run the game checks separately.

## Game checks

Use a disposable profile with a copy of a post-Vault 101 save. Keep the original
save and load order intact. Start with Fallout 3, all five DLCs, CRAFT, CALIBR,
FWE 6.03a and its five DLC plugins. For the optional profile add Alternate Travel,
Followers Enhanced (BrokenSteel), Restore Tracers and VATS Halftime. Avoid
enabling multiple variants of any one feature.

1. With the extension off and FWE disabled, load the vanilla save. With the
   extension on, verify `GetFOSEVersion` returns 1. Start a new game, then
   launch a separate session and load the copied save.
2. In **Pip-Boy → Items → Apparel**, equip `< FWE Control Panel >`. Reopen
   the Pip-Boy once if needed. Under **Feature Settings**, disable ammo weight
   and set **Equipped Armor Weight** to 100%. Check both the carried weight
   and capacity. A character wearing 15 units of eligible armor should gain
   15 capacity. Re-enable ammo weight and turn the armor bonus off. Check that
   both readings return to the baseline. Allow the quests to update between
   changes. If the inventory refresh clears keyboard focus on **Option selected**,
   move the pointer over **OK** and click. Use `player.getav carryweight` to
   check the actor value.
3. On an isolated save, note `ListGetCount 4713c`. Run
   `ListAddForm 4713c 434f -2`, read the item at the former count with
   `ListGetNthForm`, and remove it with `ListRemoveNthForm` at that same
   index. Verify the count went up by one and returned to its initial value.
   The append result identifies the previous tail. Test invalid index
   `-1` separately and verify the count is unchanged.
4. In the optional profile, equip weapon `434f` and give the player two frag
   grenades (`4330`). Use FWE's quick grenade key (default **G**) twice.
   Check `player.getitemcount 4330`, `player.getequippedobject 5` and
   `player.getequippedcurrenthealth 5` after each throw. The count should
   fall from two to one to zero. The previous weapon and its condition should
   be restored each time. Save to a fresh slot, reload it and repeat the checks.
5. For diagnostics set `FNV_TRACE_SCRIPT=1`. Check for new load notifications
   after reload, missing opcodes and unexpected fallback to the vanilla table.
   The trace only covers the scripts reached during that run.

## Reference observations

The GOG and Steam runs used a post-Vault 101 save with Vault 101 security
armor equipped. The menu checks used the FWE Control Panel. A separate
repeatable save test set the same two globals in the console, resumed play
and reopened the Pip-Boy to let FWE recalculate the inventory.

| Observation | Baseline | Changed | Reloaded | Restored |
|---|---:|---:|---:|---:|
| `FWEConfigAmmoWeight` | 0 | 1 | 1 | 0 |
| `FWEConfigArmorWeight` | 0 | 1 | 1 | 0 |
| Ammo Supply item count | 1 | 0 | 0 | 1 |
| Carry capacity | 225 | 240 | 240 | 225 |

The Pip-Boy showed 121 weight units initially, 117 with ammo weight off
and 121 again after restoration. Actual values depend on equipment, stats
and ammunition. On both builds, the list test returned to six entries after
temporarily adding a seventh. The two grenade throws preserved weapon
`0000434F` at 250 condition, including after reload.

The command inventory is a registration check. Individual gameplay runs
exercise a subset and do not establish compatibility with arbitrary plugins.
Do not distribute game data, saves or FWE plugins with these tests.
