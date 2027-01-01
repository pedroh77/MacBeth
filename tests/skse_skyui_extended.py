"""Opt-in SkyUI integration cases that require several processes or save profiles."""
from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import re
import shutil
import struct
import tempfile

import skse_qa_harness as qa
import skse_skyui_scenarios as ui
from skse_skyui_scenarios import require


def samples(log, tag='console'):
    return [s for s in qa.parse_state_snapshots(log) if s['meta'].get('tag') == tag]


def pair(saves, stem):
    return [saves / (stem + ext) for ext in ('.ess', '.macbeth-skse')]


def identities(paths):
    return {p: qa._file_identity(p) for p in paths}


def check_fresh(before):
    for path, previous in before.items():
        now = qa._file_identity(path)
        require(now and now[1] > 0 and now != previous, f'missing, empty or stale save: {path}')


def copy_pair(source, saves, stem):
    for dest in pair(saves, stem):
        shutil.copyfile(source.with_suffix(dest.suffix), dest)


def check_loads(log, saves, names, *, expected_counts=None, expected_keys=None):
    segments, tail = qa.parse_load_segments(log)
    require(len(segments) == len(names),
            f'unexpected load segment count {len(segments)} for {len(names)} names')
    qa.assert_no_leaked_registrations(tail, 'check_loads tail')
    for index, (segment, name) in enumerate(zip(segments, names)):
        want_counts = expected_counts
        if expected_counts is not None:
            if (isinstance(expected_counts, (list, tuple)) and expected_counts and
                    isinstance(expected_counts[0], (list, tuple))):
                require(len(expected_counts) == len(names),
                        'expected_counts list length mismatch')
                want_counts = expected_counts[index]
        want_keys = expected_keys
        if expected_keys is not None:
            if (isinstance(expected_keys, (list, tuple)) and expected_keys and
                    isinstance(expected_keys[0], (list, tuple, set, frozenset))):
                require(len(expected_keys) == len(names),
                        'expected_keys list length mismatch')
                want_keys = expected_keys[index]
        qa.validate_valid_load_segment(
            segment, label=f'load {name}', saves_dir=saves,
            expected_name=name, expected_counts=want_counts,
            expected_keys=want_keys)


def profiles(run, root, game, args):
    mods = root / 'mods'
    default = mods / 'profiles/Default'
    shared = game / 'Saves'
    for path in pair(shared, args.save.stem):
        path.unlink()  # Only the copy made by stage_profile in this new temporary root.
    folders = {}
    for name, source in [('ProfA', args.save), ('ProfB', args.alternate)]:
        profile = mods / 'profiles' / name
        shutil.copytree(default, profile)
        settings = profile / 'modlist.json'
        data = json.loads(settings.read_text())
        data['profileSpecificSaves'] = True
        settings.write_text(json.dumps(data))
        saves = profile / 'Saves'
        saves.mkdir(exist_ok=True)
        copy_pair(source, saves, 'same')
        folders[name] = saves

    def activate(name):
        (mods / 'active_profile.txt').write_text(name + '\n')
        return folders[name]

    for name, other in [('ProfA', 'ProfB'), ('ProfB', 'ProfA')]:
        saves = activate(name)
        before = identities(pair(saves, 'same') + pair(saves, 'quicksave'))
        untouched = identities(folders[other].iterdir())
        sidecar = qa.parse_sidecar(saves / 'same.macbeth-skse')
        script = ui.snapshot(ui.start()).console('save same', close_gap=95).tap('f5', 135).quit()
        log = run(name, script)
        check_loads(log, saves, ['same'], expected_counts=sidecar['counts'],
                    expected_keys=sidecar['key_codes'])
        check_fresh(before)
        require(not list(shared.iterdir()), 'profile leaked into shared saves')
        require(untouched == identities(folders[other].iterdir()), 'other profile changed')
        check_fixture(samples(log, 'load')[0], name == 'ProfA')

    saves = activate('ProfA')
    copy_pair(args.save, saves, 'slota')
    copy_pair(args.alternate, saves, 'slotb')
    # Both must be newer than the profile quicksave. Derive Continue's actual
    # selection from the trace instead of relying on the order of directory entries.
    stamp = max(p.stat().st_mtime_ns for p in saves.iterdir()) + 2_000_000_000
    for stem in ('slota', 'slotb'):
        os.utime(saves / (stem + '.ess'), ns=(stamp, stamp))
    slot_sidecars = {stem: qa.parse_sidecar(saves / (stem + '.macbeth-skse'))
                     for stem in ('slota', 'slotb')}
    b = ui.start()
    for stem in ('slota', 'slotb', 'slota'):
        b.console('load ' + stem, close=False, close_gap=240).waitsteady(1, 70, 100)
    log = run('switch', ui.snapshot(b).quit())
    first = re.search(r'loading registrations .*/(slota|slotb)\.macbeth-skse', log, re.I)
    require(first, 'missing initial Continue selection')
    names = [first[1].lower(), 'slota', 'slotb', 'slota']
    check_loads(log, saves, names,
                expected_counts=[slot_sidecars[n]['counts'] for n in names],
                expected_keys=[slot_sidecars[n]['key_codes'] for n in names])
    for sample, name in zip(samples(log, 'load'), names):
        check_fixture(sample, name == 'slota')
    require(not list(shared.iterdir()), 'shared saves changed during A/B/A')


def _ordered_events(text, patterns, label):
    pos = 0
    for pat in patterns:
        m = re.search(pat, text[pos:], re.M)
        require(m, f'missing ordered {label}: {pat}')
        pos += m.end()


def check_restrictions(log):
    require(re.search(r'menu Crafting Menu open.*key 28 down.*key 18 down.*'
                      r'menu Crafting Menu close', log, re.S), 'missing crafting attempts')
    states = samples(log)
    require(len(states) == 2, 'missing item counts')
    for state in states:
        check_fixture(state, False)
        for form in (0x49bb8, 0x12e49, 0x2e4ff):
            require(ui.item(state, form).get('count') == '1', f'expected one {form:x}')
        require(ui.item(state, 0x12e49).get('enchanted') == '0', 'armor was enchanted')


def check_stolen(log):
    require(re.search(r'menu ContainerMenu open.*key 19 down.*menu ContainerMenu close.*'
                      r'menu InventoryMenu open.*AllowTextInput +b=1.*AllowTextInput +b=0.*'
                      r'menu InventoryMenu close', log, re.S), 'missing transfer or search')
    states = samples(log)
    require(len(states) == 2, 'missing theft snapshots')
    before_daggers = int(ui.item(states[0], 0x1397e).get('count', 0))
    after_daggers = int(ui.item(states[1], 0x1397e).get('count', 0))
    require(after_daggers > before_daggers,
            f'iron dagger count did not increase ({before_daggers} -> {after_daggers})')
    return (before_daggers, after_daggers)


def check_icon_options(log1, log2, saves, *, before_saves=None,
                       expected_counts=None, expected_keys=None):
    _ordered_events(log1, [
        r'menu Journal Menu open', r'SendModEvent SKICP_menuSelected\b',
        r'SendModEvent SKICP_menuAccepted\b', r'SendModEvent SKICP_optionSelected\b',
        r'menu Journal Menu close', r'menu InventoryMenu open', r'menu InventoryMenu close',
    ], 'icon options save')
    pair_paths = pair(saves, 'iconcheck')
    if before_saves is not None:
        check_fresh(before_saves)
    else:
        for p in pair_paths:
            st = qa._file_identity(p)
            require(st and st[1] > 0, f'missing or empty save: {p}')
    sidecar = saves / 'iconcheck.macbeth-skse'
    if (expected_counts is None and expected_keys is None and
            sidecar.is_file()):
        sc = qa.parse_sidecar(sidecar)
        expected_counts = sc['counts']
        expected_keys = sc['key_codes']
    check_loads(log2, saves, ['iconcheck'], expected_counts=expected_counts,
                expected_keys=expected_keys)
    _ordered_events(log2, [
        r'menu Journal Menu open', r'menu Journal Menu close',
        r'menu InventoryMenu open', r'menu InventoryMenu close',
    ], 'icon options reload')


def icon_options(run, root, game, args):
    saves = game / 'Saves'
    before = identities(pair(saves, 'iconcheck'))
    log1 = run('icon-save', ui.icon_options())
    sc = qa.parse_sidecar(saves / 'iconcheck.macbeth-skse')
    b = ui.general(ui.start()).wait(80).dump()
    ui.close_mcm(b)
    b.tap('i', 80).dump().tap('tab', 45).quit()
    log2 = run('icon-reload', b)
    check_icon_options(log1, log2, saves, before_saves=before,
                       expected_counts=sc['counts'],
                       expected_keys=sc['key_codes'])
    print('Manual visual review required: verify Celtic theme, Disable Item Colors state, '
          'and rendered monochrome Celtic inventory icons before and after reload.')


def omit_skyui_translation(mod_dir: Path) -> Path:
    mod_dir = qa.assert_isolated_dir(Path(mod_dir))
    bsa = mod_dir / 'SkyUI.bsa'
    require(bsa.is_file(), f'missing SkyUI.bsa in {mod_dir}')
    data = bsa.read_bytes()
    require(len(data) >= 36, 'SkyUI.bsa truncated header')
    magic, version, start, flags, dirs, files, _, length, _ = struct.unpack_from('<4s8I', data)
    require((magic, version, flags) == (b'BSA\0', 104, 27),
            f'unexpected BSA header {(magic, version, flags)}')
    pos = start + 16 * dirs
    require(start >= 36 and pos <= len(data), 'BSA directory table out of bounds')
    rows = []
    for i in range(dirs):
        num = struct.unpack_from('<I', data, start + i * 16 + 8)[0]
        require(pos < len(data), 'BSA folder record truncated')
        n = data[pos]
        require(pos + 1 + n <= len(data) and n > 0, 'BSA folder name invalid')
        folder = data[pos + 1:pos + n].decode('ascii').replace('\\', '/')
        pos += n + 1
        require(pos + 16 * num <= len(data), 'BSA file record truncated')
        for _ in range(num):
            size, offset = struct.unpack_from('<II', data, pos + 8)
            rows.append((folder, offset, size))
            pos += 16
    require(pos + length <= len(data), 'BSA filename block out of bounds')
    names = data[pos:pos + length].rstrip(b'\0').decode('ascii').split('\0') if length else []
    require(len(names) == files == len(rows), 'BSA file count mismatch')
    missing = 0
    for (folder, offset, size), name in zip(rows, names):
        rel = Path(folder) / name
        if rel.is_absolute() or '..' in rel.parts or offset + size > len(data):
            raise ValueError(f'unsafe or out-of-bounds BSA entry: {rel}')
        if str(rel).lower() == 'interface/translations/skyui_english.txt':
            missing += 1
            continue
        dest = mod_dir / rel
        dest.parent.mkdir(exist_ok=True, parents=True)
        with dest.open('xb') as f:
            f.write(data[offset:offset + size])
    require(missing == 1, f'expected exactly 1 skyui_english.txt entry in BSA, got {missing}')
    backup = mod_dir.parent.parent / 'original.bsa'
    bsa.rename(backup)
    return backup


def _has_english_translation(mod_dir: Path) -> bool:
    translations = mod_dir / 'interface/translations'
    return translations.is_dir() and any(
        p.name.casefold() == 'skyui_english.txt' for p in translations.iterdir())


def check_translation_fallback(log: str, mod_dir: Path):
    require(not (mod_dir / 'SkyUI.bsa').exists(), 'SkyUI.bsa still present in staged mod')
    require(not _has_english_translation(mod_dir),
            'skyui_english.txt still present in staged mod')
    require(not re.search(r'\[skse\] ENGLISH: \d+ translations\b', log),
            'unexpected ENGLISH translation table loaded')
    require(re.search(r'\[skse:gfx\]\s*ExtendData\s+b=1\b', log), 'missing ExtendData b=1')
    require(any('widget.initCommit' in line and 'ok=1' in line for line in log.splitlines()),
            'missing widget.initCommit ok=1')
    _ordered_events(log, [r'menu InventoryMenu open', r'menu InventoryMenu close',
                          r'menu MagicMenu open', r'menu MagicMenu close'],
                    'translation fallback')


def translation_fallback(run, root, game, args):
    mod_dir = root / 'mods/mods/SkyUI'
    omit_skyui_translation(mod_dir)
    b = ui.start().tap('i', 90).dump().tap('tab', 70).tap(0x19, 75).dump().tap('tab', 70).quit()
    log = run('fallback', b)
    check_translation_fallback(log, mod_dir)
    print('Manual visual review required: verify untranslated $KEY tokens on screen in '
          'InventoryMenu and MagicMenu frames (distinct from synthetic lookup test in '
          'tests/skse_test.c).')


def check_fixture(sample, group):
    if group:
        require(ui.hands(sample) == (0x1359d, 0x1359d) and
                ui.item(sample, 0x12e49).get('equipped') == '1', 'expected group fixture')
    else:
        sword = ui.item(sample, 0x12eb7)
        require(sword.get('enchanted') == '1' and sword.get('renamed') == '1',
                'expected enchanting fixture')


def renderer_script():
    b = ui.start().tap('i', 90).tap('space', 30).type_text('iron', 6)
    b.tap('enter', 40).tap('tab', 90).tap(0x19, 90).tap('tab', 100)
    b.tap('q', 90).tap('tab', 90).tap('m', 120).wheel(120, 18).wheel(-120, 18).tap('esc', 120)
    ui.close_mcm(ui.general(b).wait(40))
    return ui.snapshot(b).tap('f5', 150).quit()


def renderer(run, root, game, args):
    saves = game / 'Saves'
    before = identities(pair(saves, 'quicksave'))
    log = run('menus', renderer_script())
    check_fresh(before)
    if args.renderer == 'mtld3d':
        require('[mtld3d-bridge] frame=' in log, 'mtld3d was not used')
    require(log.count('[input] waitsteady') >= 2, 'missing loading barriers')
    for menu in ('InventoryMenu', 'MagicMenu', 'FavoritesMenu', 'MapMenu', 'Journal Menu'):
        require(re.search(r'menu ' + menu + ' open.*?menu ' + menu + ' close', log, re.S),
                f'missing {menu} cycle')
    for token in ('configPanel.flushOptionBuffers', 'widget.initCommit'):
        require(any(token in line and 'ok=1' in line for line in log.splitlines()),
                f'no successful {token}')
    require('EnableMapMenuMouseWheel' in log and 'AllowTextInput' in log, 'missing Scaleform input')
    sidecar = qa.parse_sidecar(saves / 'quicksave.macbeth-skse')
    log = run('reload', ui.snapshot(ui.start()).quit())
    check_loads(log, saves, ['quicksave'], expected_counts=sidecar['counts'],
                expected_keys=sidecar['key_codes'])
    check_fixture(samples(log, 'load')[0], True)


def enchant_script():
    ib = qa.InputBuilder().load_continue().coc('qasmoke', 140)
    ib.console('player.additem 49bb8 1', 'player.additem 12eb7 2', 'player.additem 2e4ff 2',
               'getskseversion', close_gap=45)
    # Favorite Iron Sword to populate group 1 so we verify F1 suppression during rename.
    ib.tap('i', 55)
    ui.select(ib, 'iron sword').tap('f', 20).tap('tab', 45)
    ib.tap('q', 60).tap('down', 20).tap('f', 25).tap('d', 18).tap('enter', 30).tap('tab', 45)
    # Open Enchanting table.
    ib.console('prid 101971', 'activate player', close_gap=220).mouse(-180, -180, 10)
    # Disenchant cancel (N), then confirm (Y) + click Ok (169, 229).
    ui.select(ib, 'embers').tap('enter', 35).dump().tap('n', 35).dump()
    ib.tap('enter', 35).tap('y', 55).dump()
    ib.mouse(169, 229, 10).click(0, 35).dump()
    ui.clear_search(ib, 10)
    # ITEM -> Iron Sword
    ib.tap('right', 25)
    ui.select(ib, 'iron sword').tap('e', 25).dump()
    # ENCHANTMENT -> clear -> Fire Damage -> adjust slider -> Enter
    ib.tap('right', 25)
    ui.clear_search(ib, 14)
    ib.tap('down', 15).tap('e', 25).tap('right', 20).dump().tap('enter', 30)
    # SOUL GEM -> clear -> Grand Soul Gem
    ib.tap('right', 25)
    ui.clear_search(ib, 14)
    ib.tap('down', 15).tap('e', 25).dump()
    # Rename via F -> 'qablade' (also test F1 inside native rename box to record SkyUI behavior).
    ib.tap('f', 25).type_text('qa', 5).tap('f1', 20).type_text('blade', 5).tap('enter', 30).dump()
    ib.tap('r', 35).tap('y', 55).dump()
    ib.tap('tab', 45).tap('y', 180)
    # After the menu closes, F1 should work again.
    ui.press_groups(ui.snapshot(ib), 'f1')
    return ib.console('save p4enchfull', close_gap=90).quit()


def check_enchant(log):
    require(log.count('menu Crafting Menu open') == log.count('menu Crafting Menu close') == 1,
            'expected a single enchanting session')
    before, active = log.split('menu Crafting Menu open')
    active, after = active.split('menu Crafting Menu close')
    favorite = re.search(r'SKIFM_groupAdd group=0 formId=00012eb7 str=(-?\d+)', before)
    require(favorite and int(favorite[1]) != 0, 'group 1 was not populated')
    require(active.count('key 59 down') == 1 and 'key 59 skipped handle=' in active,
            'missing F1 in native rename or the favorites guard did not trigger')
    require('Actor.Equip' not in active and 'Actor.Unequip' not in active,
            'group shortcut activated in enchanting menu')
    require(re.search(r'key 59 down.*Actor.EquipItemById', after, re.S),
            'F1 did not recover after leaving enchanting')
    first = samples(before)
    last = samples(after)
    require(len(first) == 1 and len(last) == 2, 'missing enchanting snapshots')
    require(last[1]['meta']['rightId'] == favorite[1], 'wrong group instance after crafting')
    for form, initial, final in ((0x49bb8, 1, 0), (0x2e4ff, 2, 1), (0x12eb7, 3, 3)):
        require(int(ui.item(first[0], form).get('count', 0)) == initial and
                int(ui.item(last[0], form).get('count', 0)) == final, f'wrong count for {form:x}')
    check_fixture(last[0], False)
    ids = set(re.findall(r'\[skse:instance\] formId=00012eb7 itemId=(-?\d+)', after))
    require(len(ids) == 1 and not ids.intersection({'0', favorite[1]}),
            'missing distinct enchanted item identity')
    return ids.pop()


def enchanting(run, root, game, args):
    saves = game / 'Saves'
    before = identities(pair(saves, 'p4enchfull'))
    log = run('enchant', enchant_script())
    check_fresh(before)
    expected = check_enchant(log)
    b = ui.snapshot(ui.start()).tap('i', 55)
    ui.select(b, 'qablade').dump()
    ui.clear_search(b, 12)
    ui.select(b, 'iron sword').dump().tap('tab', 45).quit()
    sidecar = qa.parse_sidecar(saves / 'p4enchfull.macbeth-skse')
    loaded = run('reload', b)
    check_loads(loaded, saves, ['p4enchfull'], expected_counts=sidecar['counts'],
                expected_keys=sidecar['key_codes'])
    check_fixture(samples(loaded, 'load')[0], False)
    require(f'[skse:instance] formId=00012eb7 itemId={expected} ' in loaded,
            'enchanted identity changed across reload')


def restrictions(run, root, game, args):
    # The enchanting fixture has already learned Fire Damage.
    b = ui.start().console('player.additem 49bb8 1', 'player.additem 12e49 1',
                           'getskseversion', 'prid 101971', 'activate player', close_gap=250)
    b.mouse(-180, -180, 14)
    ui.select(b, 'embers').tap('enter', 32).dump()
    ui.clear_search(b).tap('right', 30)
    ui.select(b, 'iron armor').tap('e', 30).dump().tap('right', 30)
    ui.clear_search(b).tap('down', 18).dump().tap('e', 34).dump()
    b.tap('tab', 38).tap('y', 150).dump()
    log = run('restrictions', ui.snapshot(b).quit())
    check_restrictions(log)
    print('Inspect the already-known and incompatible-effect messages in frames 1 and 4.')


def stolen(run, root, game, args):
    b = ui.start().console('player.moveto e4cb1', close_gap=80)
    b.console('prid e4cb1', 'removeallitems', 'additem 1397e 1', 'setownership a2c8e',
              'getskseversion', close_gap=55)
    b.console('prid e4cb1', 'activate player', close_gap=140).dump()
    b.tap('r', 105).dump().tap('i', 85)
    ui.select(b, 'dagger').dump().tap('tab', 55)
    log = run('stolen', ui.snapshot(b).quit())
    before_d, after_d = check_stolen(log)
    print(f'Iron dagger count: {before_d} -> {after_d}. Inspect the last inventory frame for '
          'red stolen-hand icons next to the daggers and the item-card Stolen label.')


def tempered_group_save_script():
    ib = qa.InputBuilder().load_continue().coc('qasmoke', 140).tap('ctrl', 25)
    ib.console('player.removeallitems', 'player.additem 12eb7 2',
               'player.additem 12e49 2', 'player.additem 5ace4 2',
               'player.additem 1359d 1', 'player.additem 3619e 1',
               'getskseversion', close_gap=45)
    # Temper exactly one Iron Sword at the grindstone.
    ib.console('prid 101970', 'activate player', close_gap=220).mouse(-180, -180, 10)
    ui.select(ib, 'iron sword').dump()
    ib.tap('e', 25).tap('r', 25).tap(0x15, 30).wait(90).dump()
    ib.tap('tab', 200)
    # Temper exactly one Iron Armor at the workbench.
    ib.console('prid 10196e', 'activate player', close_gap=220).mouse(-180, -180, 10)
    ui.select(ib, 'iron armor').dump()
    ib.tap('e', 25).tap('r', 25).tap(0x15, 30).wait(90).dump()
    ib.tap('tab', 200)
    ui.snapshot(ib)
    # Favorite only the two temper-generated names.
    ib.tap('i', 65)
    ui.select(ib, 'fine').dump()
    ib.tap('f', 25).tap('down', 20).tap('f', 25).dump().tap('tab', 55)
    # Assign both favorites rows to Group 1.
    ib.tap('q', 65).mouse(-1000, -1000, 10).dump()
    ui.assign_row(ib, 0, 1).dump()
    ui.assign_row(ib, 1, 1).dump()
    ib.tap('tab', 55)
    # Equip a clearly different pre-activation state.
    ib.console('player.equipitem 1359d', 'player.equipitem 3619e',
               'getskseversion', close_gap=55).dump()
    ui.press_groups(ib, 'f1').dump()
    ib.console('player.equipitem 1359d', 'player.equipitem 3619e',
               'getskseversion', close_gap=55)
    return ib.console('save temperedgrp', close_gap=90).quit()


def tempered_group_reload_script():
    ib = ui.snapshot(ui.start()).dump()
    ui.press_groups(ib, 'f1').dump()
    return ib.quit()


def _signed32(v):
    return v - 0x100000000 if v >= 0x80000000 else v


def _find_inst(snap, form_hex):
    want = form_hex.lower()
    return [i for i in snap['instances']
            if i.get('formId', '').lower() == want]


def _find_plain(snap, form_hex):
    want = form_hex.lower()
    return [p for p in snap['plain_instances']
            if p.get('formId', '').lower() == want]


def check_tempered_group(log1, log2, saves, *, before_saves=None,
                         expected_counts=None, expected_keys=None):
    saves = Path(saves)
    require(log1.count('menu Crafting Menu open') == 2 and
            log1.count('menu Crafting Menu close') == 2,
            'expected two crafting sessions (grindstone and workbench)')
    adds = list(re.finditer(
        r'(?m)^\[skse:group\] SKIFM_groupAdd group=(\d+) '
        r'formId=([0-9a-fA-F]+) str=(-?\d+)$', log1))
    require(len(adds) == 2, 'expected exactly two Group 1 assignments')
    gids = {}
    for add in adds:
        require(add.group(1) == '0', 'favorite assignment used wrong group')
        form = add.group(2).lower()
        require(form in ('00012eb7', '00012e49'),
                f'unexpected favorite group member {form}')
        require(form not in gids, f'duplicate favorite group member {form}')
        gid = int(add.group(3))
        require(-2**31 <= gid < 2**31 and gid != 0,
                'invalid favorite instance id')
        gids[form] = gid
    require(set(gids) == {'00012eb7', '00012e49'},
            'missing sword or armor Group 1 assignment')
    sword_gid = gids['00012eb7']
    armor_gid = gids['00012e49']
    require(sword_gid != armor_gid, 'sword and armor share an instance id')

    before_adds = log1[:adds[-1].start()]
    after_adds = log1[adds[-1].end():]
    require(not re.search(r'(?m)^\[skse:ev\] key 59 down$', before_adds),
            'key 59 fired before favorite group registration')

    temper_snaps = [s for s in qa.parse_state_snapshots(before_adds)
                    if s['meta'].get('tag') == 'console']
    require(len(temper_snaps) >= 2, 'missing baseline or post-temper snapshot')
    baseline = temper_snaps[0]
    post_temper = temper_snaps[-1]
    require(post_temper != baseline, 'post-temper snapshot equals baseline')
    for form in (0x12eb7, 0x12e49):
        item = ui.item(baseline, form)
        require(item.get('count') == '2' and item.get('tempered') == '0' and
                item.get('enchanted') == '0',
                f'baseline item state mismatch for {form:x}')
        item = ui.item(post_temper, form)
        require(item.get('count') == '2' and item.get('tempered') == '1' and
                item.get('enchanted') == '0',
                f'post-temper item state mismatch for {form:x}')
    plain_ids = {}
    for fid_hex, gid in (('00012eb7', sword_gid), ('00012e49', armor_gid)):
        insts = _find_inst(post_temper, fid_hex)
        require(len(insts) == 1, f'expected one tempered instance for {fid_hex}')
        inst = insts[0]
        require(int(inst.get('itemId', '0')) == gid and
                inst.get('tempered') == '1' and inst.get('enchanted') == '0' and
                inst.get('equipped') == '0' and bool(inst.get('name')),
                f'post-temper tempered instance mismatch for {fid_hex}')
        plains = _find_plain(post_temper, fid_hex)
        require(len(plains) == 1, f'expected one plain instance for {fid_hex}')
        plain = plains[0]
        plain_id = int(plain.get('itemId', '0'))
        require(plain.get('count') == '1' and plain.get('equipped') == '0' and
                plain_id != 0 and plain_id != gid and bool(plain.get('name')) and
                plain['name'] != inst['name'],
                f'plain copy identity/name mismatch for {fid_hex}')
        plain_ids[fid_hex] = plain_id

    require(not re.search(r'(?m)^\[skse:ev\] key (?:60|61|64) down$', after_adds),
            'unexpected shortcut key during group activation')
    f1_match = re.search(r'(?m)^\[skse:ev\] key 59 down$', after_adds)
    require(f1_match is not None, 'missing key 59 press')
    f1_window, post_snap = ui.state_after(after_adds, 59, count=1)[0]

    def check_equip_calls(slice_text, label):
        vm_matches = list(re.finditer(
            r'(?m)^\[skse:vm\] Actor\.EquipItemById\s*$', slice_text))
        require(vm_matches, f'missing Actor.EquipItemById in {label}')
        favs = list(re.finditer(
            r'(?m)^\[skse:fav\] EquipItemById\b[^\n]*?'
            r'\bformId=([0-9a-fA-F]+)\s+a1=([0-9a-fA-F]+)\b', slice_text))
        require(len(favs) == 2, f'expected two EquipItemById calls in {label}')
        for fav in favs:
            require(any(vm.start() < fav.start() for vm in vm_matches),
                    f'EquipItemById preceded VM dispatch in {label}')
        actual = {(int(m.group(1), 16), _signed32(int(m.group(2), 16)))
                  for m in favs}
        require(actual == {(0x12eb7, sword_gid), (0x12e49, armor_gid)},
                f'equip calls mismatch in {label}: {actual}')

    pre_snaps = [s for s in qa.parse_state_snapshots(
        after_adds[:f1_match.start()]) if s['meta'].get('tag') == 'console']
    require(pre_snaps, 'missing pre-activation console snapshot')
    pre_snap = pre_snaps[-1]
    pre_hands = ui.hands(pre_snap)
    require(pre_hands[0] != 0x12eb7 and pre_hands[1] != 0x12eb7,
            'sword already equipped before group activation')
    for fid_hex in ('00012eb7', '00012e49'):
        require(ui.item(pre_snap, int(fid_hex, 16)).get('count') == '2',
                f'wrong pre-activation count for {fid_hex}')
        insts = _find_inst(pre_snap, fid_hex)
        require(insts and all(i.get('equipped') == '0' for i in insts),
                f'pre-activation tempered state mismatch for {fid_hex}')
        plains = _find_plain(pre_snap, fid_hex)
        require(plains and all(p.get('equipped') == '0' for p in plains),
                f'pre-activation plain state mismatch for {fid_hex}')

    first_console = re.search(
        r'(?m)^\[skse:state\] .*\btag=console\b', f1_window)
    require(first_console is not None, 'missing post-activation console snapshot')
    check_equip_calls(f1_window[:first_console.start()], 'group activation')

    require(ui.hands(post_snap) == (0, 0x12eb7),
            'sword not in exact right hand after activation')
    require(int(post_snap['meta']['rightId']) == sword_gid and
            int(post_snap['meta']['leftId']) == 0,
            'post-activation instance ids mismatch')
    item = ui.item(post_snap, 0x12eb7)
    require(item.get('count') == '2' and item.get('worn') == '1' and
            item.get('wornLeft') == '0' and item.get('equipped') == '1' and
            item.get('tempered') == '1' and item.get('enchanted') == '0',
            'post-activation sword flags mismatch')
    item = ui.item(post_snap, 0x12e49)
    require(item.get('count') == '2' and item.get('worn') == '1' and
            item.get('equipped') == '1' and item.get('tempered') == '1' and
            item.get('enchanted') == '0',
            'post-activation armor flags mismatch')
    for fid_hex, gid in (('00012eb7', sword_gid), ('00012e49', armor_gid)):
        insts = _find_inst(post_snap, fid_hex)
        require(len(insts) == 1 and
                int(insts[0].get('itemId', '0')) == gid and
                insts[0].get('equipped') == '1' and
                insts[0].get('worn') == '1' and
                insts[0].get('tempered') == '1' and
                insts[0].get('enchanted') == '0',
                f'post-activation tempered instance mismatch for {fid_hex}')
        plains = _find_plain(post_snap, fid_hex)
        require(len(plains) == 1 and
                int(plains[0].get('itemId', '0')) == plain_ids[fid_hex] and
                plains[0].get('count') == '1' and
                plains[0].get('equipped') == '0' and
                plains[0].get('worn') == '0',
                f'post-activation plain instance mismatch for {fid_hex}')

    f1_snaps = [s for s in qa.parse_state_snapshots(f1_window)
                if s['meta'].get('tag') == 'console']
    require(len(f1_snaps) >= 2, 'missing switched-away console snapshot')
    away_snap = f1_snaps[-1]
    away_hands = ui.hands(away_snap)
    require(away_hands[0] != 0x12eb7 and away_hands[1] != 0x12eb7,
            'sword remained equipped before save')
    for fid_hex in ('00012eb7', '00012e49'):
        require(ui.item(away_snap, int(fid_hex, 16)).get('equipped') == '0',
                f'item remained equipped before save: {fid_hex}')
        insts = _find_inst(away_snap, fid_hex)
        require(insts and all(i.get('equipped') == '0' for i in insts),
                f'tempered instance remained equipped before save: {fid_hex}')
        plains = _find_plain(away_snap, fid_hex)
        require(plains and all(p.get('equipped') == '0' for p in plains),
                f'plain instance remained equipped before save: {fid_hex}')

    pair_paths = pair(saves, 'temperedgrp')
    if before_saves is not None:
        check_fresh(before_saves)
    else:
        for path in pair_paths:
            status = qa._file_identity(path)
            require(status and status[1] > 0, f'missing or empty save: {path}')

    sidecar = saves / 'temperedgrp.macbeth-skse'
    if (expected_counts is None and expected_keys is None and
            sidecar.is_file()):
        sidecar_data = qa.parse_sidecar(sidecar)
        expected_counts = sidecar_data['counts']
        expected_keys = sidecar_data['key_codes']
    check_loads(log2, saves, ['temperedgrp'], expected_counts=expected_counts,
                expected_keys=expected_keys)

    require(not re.search(r'(?m)^\[skse:ev\] key (?:60|61|64) down$', log2),
            'unexpected shortcut key in reload log')
    f1_match2 = re.search(r'(?m)^\[skse:ev\] key 59 down$', log2)
    require(f1_match2 is not None, 'missing key 59 press in reload log')
    f1_win2, post_snap2 = ui.state_after(log2, 59, count=1)[0]
    pre_snaps2 = [s for s in qa.parse_state_snapshots(
        log2[:f1_match2.start()]) if s['meta'].get('tag') == 'console']
    require(pre_snaps2, 'missing pre-activation console snapshot in reload log')
    pre_snap2 = pre_snaps2[-1]
    pre_hands2 = ui.hands(pre_snap2)
    require(pre_hands2[0] != 0x12eb7 and pre_hands2[1] != 0x12eb7,
            'sword already equipped at reload start')
    for fid_hex, gid in (('00012eb7', sword_gid), ('00012e49', armor_gid)):
        item = ui.item(pre_snap2, int(fid_hex, 16))
        require(item.get('count') == '2' and item.get('equipped') == '0',
                f'wrong reload baseline state for {fid_hex}')
        insts = _find_inst(pre_snap2, fid_hex)
        require(len(insts) == 1 and
                int(insts[0].get('itemId', '0')) == gid and
                insts[0].get('equipped') == '0',
                f'reload baseline tempered instance mismatch for {fid_hex}')
        plains = _find_plain(pre_snap2, fid_hex)
        require(plains and all(p.get('equipped') == '0' for p in plains),
                f'reload baseline plain instance equipped for {fid_hex}')

    first_console2 = re.search(
        r'(?m)^\[skse:state\] .*\btag=console\b', f1_win2)
    require(first_console2 is not None,
            'missing reload post-activation console snapshot')
    check_equip_calls(f1_win2[:first_console2.start()], 'reload activation')

    require(ui.hands(post_snap2) == (0, 0x12eb7),
            'reload sword not in exact right hand')
    require(int(post_snap2['meta']['rightId']) == sword_gid,
            'reload sword instance id mismatch')
    for fid_hex, gid in (('00012eb7', sword_gid), ('00012e49', armor_gid)):
        require(ui.item(post_snap2, int(fid_hex, 16)).get('count') == '2',
                f'reload post-activation count mismatch for {fid_hex}')
        insts = _find_inst(post_snap2, fid_hex)
        require(len(insts) == 1 and
                int(insts[0].get('itemId', '0')) == gid and
                insts[0].get('equipped') == '1',
                f'reload tempered instance mismatch for {fid_hex}')
        plains = _find_plain(post_snap2, fid_hex)
        require(len(plains) == 1 and plains[0].get('count') == '1' and
                plains[0].get('equipped') == '0',
                f'reload plain instance mismatch for {fid_hex}')

    return {
        'sword_id': sword_gid,
        'armor_id': armor_gid,
        'plain_sword_id': plain_ids['00012eb7'],
        'plain_armor_id': plain_ids['00012e49'],
    }


def tempered_group(run, root, game, args):
    saves = game / 'Saves'
    before = identities(pair(saves, 'temperedgrp'))
    log1 = run('temper-assign', tempered_group_save_script())
    check_fresh(before)
    sc = qa.parse_sidecar(saves / 'temperedgrp.macbeth-skse')
    log2 = run('temper-reload', tempered_group_reload_script())
    check_tempered_group(log1, log2, saves, before_saves=before,
                         expected_counts=sc['counts'],
                         expected_keys=sc['key_codes'])


def main():
    app, _, skyui, ini = qa.default_paths()
    cases = {'profiles': profiles, 'renderer': renderer, 'enchanting': enchanting,
             'restrictions': restrictions, 'stolen': stolen, 'icons': icon_options,
             'tempered-group': tempered_group,
             'translation-fallback': translation_fallback}
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('case', choices=cases)
    p.add_argument('--app', type=Path, default=app)
    p.add_argument('--save', type=Path)
    p.add_argument('--alternate', type=Path, help='Enchanted save for profile B')
    p.add_argument('--ini-dir', type=Path, default=ini)
    p.add_argument('--skyui', type=Path, default=skyui)
    p.add_argument('--renderer', choices=['legacy', 'mtld3d'], default='legacy')
    p.add_argument('--verify-log', type=Path, help='Replay an existing log without launching Skyrim')
    p.add_argument('--verify-reload-log', type=Path,
                   help='Reload log for icons or tempered-group verification')
    p.add_argument('--saves-dir', type=Path,
                   help='Saves directory for icons or tempered-group verification')
    p.add_argument('--mod-dir', type=Path, help='Staged SkyUI mod directory for verification')
    args = p.parse_args()
    verify_cases = ('restrictions', 'stolen', 'icons', 'tempered-group',
                    'translation-fallback')
    if args.verify_log:
        if args.case not in verify_cases:
            p.error(f'{args.case} does not support --verify-log')
        if args.case in ('icons', 'tempered-group') and (
                not args.verify_reload_log or not args.saves_dir):
            p.error(f'{args.case} verification requires --verify-reload-log and --saves-dir')
        if args.case == 'translation-fallback' and not args.mod_dir:
            p.error('translation-fallback verification requires --mod-dir')
        log = args.verify_log.read_text(errors='replace')
        issues = qa.check_log_health(log)
        require(not issues, f'{args.verify_log} {issues[:4]}')
        if args.case == 'restrictions':
            check_restrictions(log)
        elif args.case == 'stolen':
            check_stolen(log)
        elif args.case == 'icons':
            log2 = args.verify_reload_log.read_text(errors='replace')
            issues = qa.check_log_health(log2)
            require(not issues, f'{args.verify_reload_log} {issues[:4]}')
            check_icon_options(log, log2, args.saves_dir)
        elif args.case == 'tempered-group':
            log2 = args.verify_reload_log.read_text(errors='replace')
            issues = qa.check_log_health(log2)
            require(not issues, f'{args.verify_reload_log} {issues[:4]}')
            check_tempered_group(log, log2, args.saves_dir)
        else:
            check_translation_fallback(log, args.mod_dir)
    else:
        if not args.save:
            p.error('--save is required unless --verify-log is used')
        if args.case == 'profiles' and not args.alternate:
            p.error('profiles requires --alternate')
        if args.save.suffix.lower() != '.ess' or args.save.stem.lower() == 'quicksave':
            p.error('use a named manual .ess save')
        root = Path(tempfile.mkdtemp(prefix='macbeth-qa-' + args.case + '-'))
        print('QA root:', root, flush=True)
        game = qa.stage_profile(root, args.save, args.skyui, args.ini_dir)

        def run(name, script):
            rc, log, path = qa.run_game(
                args.app, root, script.build(), renderer=args.renderer,
                dump_dir=root / (name + '-frames'), key_name=name + '.keys',
                log_name=name + '.log', quit_after=320, timeout=410,
                extra_env={'FNV_MAX_FPS': '60' if args.case in
                           ('renderer', 'icons', 'translation-fallback') else '120'})
            require(rc == 0, f'{path} exit {rc}')
            issues = qa.check_log_health(log)
            require(not issues, f'{path} {issues[:4]}')
            return log

        cases[args.case](run, root, game, args)
    if args.case in ('stolen', 'restrictions', 'icons', 'translation-fallback'):
        print('State checks passed. Visual review required.')
    else:
        print(args.case, 'PASS')


if __name__ == '__main__':
    try:
        main()
    except (ValueError, OSError, KeyError) as exc:
        raise SystemExit(f'FAIL: {exc}') from exc
