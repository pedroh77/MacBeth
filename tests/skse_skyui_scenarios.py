"""Local SkyUI acceptance tests. All fixtures and saves are disposable copies."""
from __future__ import annotations

import argparse
import json
import math
import os
import skse_crafting_qa as crafting
from pathlib import Path
import re
import shutil
import tempfile
import time

from skse_qa_harness import (CHAR_TO_DIK, InputBuilder, check_log_health, check_remap,
                             assert_no_leaked_registrations, default_paths,
                             parse_load_segments, parse_sidecar, parse_state_snapshots,
                             run_game, stage_profile, validate_valid_load_segment)


def require(condition, message):
    if not condition:
        raise ValueError(message)


def start():
    # QASmoke saves can draw only 85 batches. The loading screen draws ~35.
    return InputBuilder(160).waitsteady(3, 9, gap=45).tap('enter', 75).tap('enter', 50).waitsteady(1, 70, gap=150)


def snapshot(b):
    return b.console('getskseversion', close_gap=30)


def press_groups(b, *keys):
    for key in keys:
        snapshot(b.tap(key, 70))
    return b


def general(b):
    return (b.tap('esc', 55).tap('s', 15).tap('s', 15).tap('s', 15).tap('enter', 40)
            .tap('s', 20).tap('enter', 50).tap('s', 20).tap('enter', 45))


def close_mcm(b):
    return b.tap('esc', 50).tap('esc', 50).tap('esc', 50).dump()


def remap():
    b = snapshot(start())
    press_groups(b, 'f1', 'f2')
    general(b).tap('s', 20).tap('enter', 50).mouse(264, -188, 18).dump()
    close_mcm(b.click(0, 30).tap('f6', 65).dump())
    return press_groups(b, 'f1', 'f6', 'f2').console('save remapcheck', close_gap=90).quit()


def select(b, term):
    return b.tap('space', 16).type_text(term).tap('enter', 26).tap('down', 15)


def enchanted():
    b = snapshot(start()).tap('i', 60)
    select(b, 'qablade').dump().tap('f', 25).dump().tap('tab', 45)
    b.tap('q', 65).tap('down', 20).dump().tap('f', 25).tap('d', 20).tap('enter', 35).dump().tap('tab', 50)
    return press_groups(snapshot(b), 'f1').console('save qaench', close_gap=70).quit()


def merchant():
    b = InputBuilder().load_continue().coc('WhiterunBelethorsGeneralGoods', 160).tap('ctrl', 30)
    b.console('set gamehour to 12', close_gap=90)
    b.console('player.additem 1396b 1', 'player.setav speechcraft 100',
              'getskseversion', close_gap=60)
    b.console('prid 1a672', 'activate player', close_gap=380).tap('enter', 430).tap('alt', 60)
    select(b, 'daedric').dump()
    b.tap('enter', 45).dump()
    b.tap('tab', 45).dump()
    b.tap('enter', 45).dump()
    b.tap('enter', 50).dump()
    return snapshot(b.tap('tab', 50).tap('tab', 50)).quit()


def state_after(log, key, *, count=1):
    """Pair presses with the next console sample. Never use a later key's state."""
    matches = list(re.finditer(r'^\[skse:ev\] key ' + str(key) + r' down$', log, re.M))
    require(len(matches) == count, f'expected {count} presses of key {key}, saw {len(matches)}')
    result = []
    for hit in matches:
        tail = log[hit.end():]
        nxt = re.search(r'^\[skse:ev\] key (?:59|60|61|64) down$', tail, re.M)
        window = tail[:nxt.start()] if nxt else tail
        samples = [s for s in parse_state_snapshots(window) if s['meta']['tag'] == 'console']
        require(samples, f'no post-action snapshot for key {key}')
        result.append((window, samples[0]))
    return result


def hands(s):
    return tuple(int(s['meta'][k], 16) for k in ('leftFormId', 'rightFormId'))


def item(s, form):
    return next((it for it in s['items'] if int(it['formId'], 16) == form), {})


def check_groups(log, reload=False, *, expected_counts=None, expected_keys=None,
                 saves_dir=None):
    if reload:
        segments, tail = parse_load_segments(log)
        require(len(segments) == 1, f'reload expected one load segment, got {len(segments)}')
        assert_no_leaked_registrations(tail, 'reload tail')
        want_keys = ({60, 61, 62, 64} if expected_keys is None
                     else {int(x) for x in expected_keys})
        require(64 in want_keys and 59 not in want_keys,
                'reload key codes violate remapped F1-to-F6 semantics')
        validate_valid_load_segment(
            segments[0], label='reload', saves_dir=saves_dir,
            expected_name='remapcheck', expected_counts=expected_counts,
            expected_keys=want_keys)
        log = tail['text']
    else:
        issues = check_remap(log)
        require(not issues, str(issues))
        before, log = log.split('[skse:ev] menu Journal Menu open', 1)
        segments, _ = parse_load_segments(before)
        should_validate_load = (
            expected_counts is not None or expected_keys is not None or
            saves_dir is not None or 'loading registrations' in before)
        if should_validate_load:
            require(bool(segments), 'missing initial registration load segment')
        if segments and should_validate_load:
            validate_valid_load_segment(
                segments[0], label='initial load', saves_dir=saves_dir,
                expected_counts=expected_counts, expected_keys=expected_keys)
        require('[skse:ev] menu Journal Menu close' in log, 'MCM remained open')
        log = log.split('[skse:ev] menu Journal Menu close', 1)[1]
        require('tag=console' in before.split('key 59 down')[0], 'missing pre-F1 snapshot')
        require(hands(state_after(before, 59)[0][1]) == (0x12eb6, 0), 'original F1 did not equip shield')
        require(hands(state_after(before, 60)[0][1]) == (0x1359d,)*2, 'original F2 failed')
    keys = re.findall(r'^\[skse:ev\] key (59|60|64) down$', log, re.M)
    require(keys == ['59','64','60'], f'unexpected remapped shortcut order {keys}')
    old, unchanged = state_after(log, 59)[0]
    require('Actor.Equip' not in old and 'Actor.Unequip' not in old and
            hands(unchanged) == (0x1359d,)*2, 'F1 still active or wrong initial equipment')
    new, shield = state_after(log, 64)[0]
    require(new.count('Actor.EquipItemById') == 1 and hands(shield) == (0x12eb6, 0), 'F6 equip mismatch')
    _, sword = state_after(log, 60)[0]
    require(hands(sword) == (0x1359d,)*2 and item(sword,0x12e49).get('equipped') == '1', 'Group 2 mismatch')


def check_enchanted(log):
    adds = list(re.finditer(
        r'(?m)^\[skse:group\] SKIFM_groupAdd group=(\d+) '
        r'formId=([0-9a-fA-F]+) str=(-?\d+)$', log))
    require(len(adds) == 1, 'expected exactly one favorite group registration')
    add = adds[0]
    require(add.group(1) == '0', 'wrong favorite group')
    require(add.group(2).lower() == '00012eb7', 'wrong base form')
    gid = int(add.group(3))
    require(-2**31 <= gid < 2**31 and gid != 0, 'invalid favorite instance id')
    before_add = log[:add.start()]
    after_add = log[add.end():]
    require(not re.search(r'(?m)^\[skse:ev\] key 59 down$', before_add),
            'key 59 fired before favorite group registration')
    require(not re.search(r'(?m)^\[skse:ev\] key (?:60|61|64) down$', after_add),
            'unexpected extra shortcut key after favorite group registration')
    f1_hit = re.search(r'(?m)^\[skse:ev\] key 59 down$', after_add)
    require(f1_hit is not None, 'missing key 59 press')
    f1_window, post_snap = state_after(after_add, 59, count=1)[0]
    pre_window = after_add[:f1_hit.start()]
    pre_snaps = [s for s in parse_state_snapshots(pre_window)
                 if s['meta'].get('tag') == 'console']
    require(pre_snaps, 'missing pre-equip console snapshot')
    pre_snap = pre_snaps[-1]
    require(hands(pre_snap)[0] != 0x12eb7 and hands(pre_snap)[1] != 0x12eb7,
            'blade already equipped before shortcut')
    pre_blade = item(pre_snap, 0x12eb7)
    require(pre_blade.get('enchanted') == '1' and pre_blade.get('renamed') == '1' and
            pre_blade.get('equipped') == '0' and
            int(pre_blade.get('count', 0)) > 1,
            'need a renamed enchanted blade and a distinct plain copy before equip')
    pre_insts = [i for i in pre_snap['instances']
                 if i.get('formId', '').lower() == '00012eb7']
    require(pre_insts and all(int(i['itemId']) == gid and i.get('equipped') == '0'
                              for i in pre_insts),
            'pre-equip enchanted instance mismatch')
    first_console = re.search(r'(?m)^\[skse:state\] .*\btag=console\b', f1_window)
    require(first_console is not None, 'missing post-equip console snapshot')
    pre_post = f1_window[:first_console.start()]
    require('[skse:vm] Actor.EquipItemById' in pre_post,
            'missing Actor.EquipItemById call')
    fav_calls = list(re.finditer(
        r'(?m)^\[skse:fav\] EquipItemById self=\S+ form=\S+ '
        r'formId=([0-9a-fA-F]+) a1=([0-9a-fA-F]+)\b', pre_post))
    require(len(fav_calls) == 1, 'expected exactly one EquipItemById favorite call')
    vm_pos = pre_post.find('[skse:vm] Actor.EquipItemById')
    require(fav_calls[0].start() > vm_pos, 'EquipItemById call preceded VM dispatch')
    require(int(fav_calls[0].group(1), 16) == 0x12eb7, 'wrong equipped base form')
    a1 = int(fav_calls[0].group(2), 16)
    signed_a1 = a1 - 2**32 if a1 >= 2**31 else a1
    require(signed_a1 == gid, 'EquipItemById instance id mismatch')
    require(hands(post_snap) == (0, 0x12eb7), 'enchanted blade not in exact right hand')
    require(int(post_snap['meta']['rightId']) == gid and
            int(post_snap['meta']['leftId']) == 0,
            'post-equip instance ids mismatch')
    post_blade = item(post_snap, 0x12eb7)
    require(post_blade.get('enchanted') == '1' and post_blade.get('renamed') == '1' and
            post_blade.get('worn') == '1' and post_blade.get('wornLeft') == '0' and
            post_blade.get('equipped') == '1' and
            int(post_blade.get('count', 0)) > 1,
            'post-equip enchanted blade flags mismatch')
    post_insts = [i for i in post_snap['instances']
                  if i.get('formId', '').lower() == '00012eb7']
    require(post_insts and all(int(i['itemId']) == gid and i.get('equipped') == '1'
                               for i in post_insts),
            'post-equip enchanted instance mismatch')


def _barter_matches(window: str):
    pattern = re.compile(
        r'(?m)^\[skse:barter\] vendor="([^"]*)" vendorGold=(-?\d+) '
        r'playerGold=(-?\d+) formId=([0-9a-fA-F]+) count=(-?\d+) '
        r'offered=(-?\d+) item="([^"]*)" confirm="([^"]*)"$')
    result = []
    for m in pattern.finditer(window):
        result.append((m, {
            'vendor': m.group(1),
            'vendorGold': int(m.group(2)),
            'playerGold': int(m.group(3)),
            'formId': int(m.group(4), 16),
            'count': int(m.group(5)),
            'offered': int(m.group(6)),
            'item': m.group(7),
            'confirm': m.group(8),
        }))
    return result


def parse_barter_traces(window: str) -> list[dict]:
    return [event for _, event in _barter_matches(window)]


def check_merchant(log, *, vendor_evidence=None, require_cancel=False):
    samples = [s for s in parse_state_snapshots(log)
               if s['meta'].get('tag') == 'console']
    require(len(samples) == 2, 'expected exactly two merchant console snapshots')
    markers = list(re.finditer(r'(?m)^\[skse:state\] .*\btag=console\b', log))
    require(len(markers) == 2, 'expected exactly two merchant console snapshot markers')
    window = log[markers[0].end():markers[1].start()]
    position = 0
    for pattern in (
        r'menu Dialogue Menu open',
        r'menu BarterMenu open',
        r'AllowTextInput\s+b\s*=\s*1',
        r'AllowTextInput\s+b\s*=\s*0',
        r'menu BarterMenu close',
        r'menu Dialogue Menu close',
    ):
        found = re.search(pattern, window[position:])
        require(found is not None, f'missing ordered merchant marker {pattern!r}')
        position += found.end()
    open_match = re.search(r'menu BarterMenu open', window)
    close_match = re.search(r'menu BarterMenu close', window[open_match.end():])
    require(close_match is not None, 'missing BarterMenu close marker')
    barter_window = window[open_match.end():open_match.end() + close_match.start()]
    matches = _barter_matches(barter_window)
    barter_events = [event for _, event in matches]
    a, b = samples
    item_a = item(a, 0x1396b)
    item_b = item(b, 0x1396b)

    if vendor_evidence is not None:
        ev = vendor_evidence
        require(isinstance(ev, dict), 'invalid vendor evidence')
        vendor = ev.get('vendor')
        require(isinstance(vendor, str) and bool(vendor.strip()),
                'invalid vendor evidence vendor')
        offered = ev.get('offered')
        require(isinstance(offered, int) and not isinstance(offered, bool) and
                offered > 0, 'invalid vendor evidence offered')
        vendor_before = ev.get('vendor_gold_before')
        require(isinstance(vendor_before, int) and not isinstance(vendor_before, bool)
                and vendor_before >= 0, 'invalid vendor evidence vendor_gold_before')
        vendor_after = ev.get('vendor_gold_after')
        require(isinstance(vendor_after, int) and not isinstance(vendor_after, bool)
                and vendor_after >= 0, 'invalid vendor evidence vendor_gold_after')
        cap_dialog = ev.get('cap_dialog')
        require(isinstance(cap_dialog, bool), 'invalid vendor evidence cap_dialog')
        accepted = ev.get('accepted')
        require(isinstance(accepted, bool), 'invalid vendor evidence accepted')
        item_form = ev.get('item_form')
        require(isinstance(item_form, int) and not isinstance(item_form, bool) and
                item_form == 0x1396b, 'invalid vendor evidence item_form')
        qty = ev.get('qty')
        require(isinstance(qty, int) and not isinstance(qty, bool) and qty == 1,
                'invalid vendor evidence qty')
        if 'vendor_after' in ev:
            require(ev['vendor_after'] == vendor, 'mismatched vendor')
        if 'player_gold_before' in ev:
            require(ev['player_gold_before'] == int(a['meta']['gold']),
                    'stale pre-sale snapshot or player gold mismatch')
        if ev.get('canceled_unchanged') is False:
            raise ValueError('canceled transaction altered balances')
        require(accepted is True, 'vendor transaction was not accepted')
        if offered > vendor_before:
            require(cap_dialog is True, 'cap dialog required for capped sale')
        expected_payout = min(offered, vendor_before)
        require(vendor_after == vendor_before - expected_payout,
                'vendor gold after does not match payout')
        require(int(b['meta']['gold']) - int(a['meta']['gold']) == expected_payout,
                'merchant sale gold delta does not match payout')
        require(int(item_a.get('count', 0)) == 1 and
                int(item_b.get('count', 0)) == 0, 'item transfer mismatch')
        return

    if not barter_events:
        raise ValueError('missing independent vendor balance and transaction evidence')

    vendors = {event['vendor'] for event in barter_events}
    require(len(vendors) == 1, 'expected exactly one non-empty merchant vendor')
    vendor = next(iter(vendors))
    require(bool(vendor.strip()), 'missing merchant vendor')
    item_events = [(m, event) for m, event in matches
                   if event['formId'] == 0x1396b]
    if not item_events:
        raise ValueError('missing pre-sale barter item trace')
    selected_item_events = [(m, event) for m, event in item_events
                            if event['count'] == 1]
    if not selected_item_events:
        raise ValueError('missing selected barter item trace')
    for _, event in selected_item_events:
        require(event['vendor'] == vendor, 'selected barter item vendor mismatch')
        require(event['vendorGold'] >= 0 and event['playerGold'] >= 0,
                'selected barter item has invalid gold balances')
        require(event['offered'] > 0, 'selected barter item has invalid offered price')
        if event['item']:
            require('daedric armor' in event['item'].lower(),
                    'selected barter item is not Daedric Armor')
    pre_event = selected_item_events[0][1]
    vendor_before = pre_event['vendorGold']
    player_before = pre_event['playerGold']
    observed_offered = pre_event['offered']
    cap_pattern = re.compile(
        r'Transaction value:\s*(\d+)\s*gold\.\s*Vendor only has\s*(\d+)\s*gold\.')
    caps = []
    for m, event in matches:
        cap = cap_pattern.search(event['confirm'])
        if cap and event['formId'] != 0 and event['formId'] != 0x1396b:
            raise ValueError('cap dialog attached to a foreign barter item')
        if cap and event['formId'] == 0x1396b and event['count'] == 1:
            caps.append((m, event, int(cap.group(1)), int(cap.group(2))))
    if not caps:
        raise ValueError('missing capped transaction confirmation trace')
    for m, event, dialog_offered, dialog_vendor_gold in caps:
        require(dialog_offered > 0, 'invalid capped dialog offer')
        require(dialog_offered == event['offered'] == observed_offered,
                'capped dialog offer does not match selected item offer')
        require(dialog_vendor_gold == vendor_before,
                'capped dialog vendor gold mismatch')
        require(dialog_offered > dialog_vendor_gold,
                'confirmation dialog is not capped')
        require(event['vendorGold'] == dialog_vendor_gold,
                'capped trace vendor gold mismatch')
        require(event['playerGold'] == player_before,
                'capped trace player gold mismatch')
        require(event['vendor'] == vendor, 'capped trace vendor mismatch')

    tab_matches = list(re.finditer(r'(?m)^\[skse:ev\] key 15 down$', barter_window))
    cancel_tab = None
    if len(caps) > 1:
        for tab in tab_matches:
            if caps[0][0].start() < tab.start() < caps[1][0].start():
                cancel_tab = tab
                break
    has_cancel = require_cancel or cancel_tab is not None
    if has_cancel:
        require(len(caps) >= 2, 'missing second cap confirmation after cancel')
        require(cancel_tab is not None, 'missing cancel key between cap dialogs')
        require(any(m.start() > cancel_tab.start() and m.start() < caps[1][0].start()
                    and event['confirm'] == '' and
                    event['offered'] == observed_offered and
                    event['vendor'] == vendor and
                    event['vendorGold'] == vendor_before and
                    event['playerGold'] == player_before and
                    event['formId'] == 0x1396b and event['count'] == 1
                    for m, event in matches),
                'canceled transaction altered balances')
        enter_after = [m for m in re.finditer(
            r'(?m)^\[skse:ev\] key 28 down$', barter_window)
            if m.start() > caps[1][0].start()]
        require(enter_after, 'missing acceptance key after re-opened cap dialog')
        accept_pos = enter_after[0].start()
    else:
        accept_pos = caps[-1][0].start()

    for m, event in item_events:
        if event['count'] != 1:
            require(event['count'] == 0 and m.start() > accept_pos,
                    'selected barter item count changed before acceptance')

    for m, event in matches:
        if m.start() >= accept_pos:
            continue
        if event['formId'] == 0x1396b:
            require(event['offered'] == observed_offered and
                    event['vendorGold'] == vendor_before and
                    event['playerGold'] == player_before and
                    event['vendor'] == vendor,
                    'pre-accept item transaction changed')
        elif event['formId'] == 0 and event['count'] == 0:
            require(event['vendor'] in ('', vendor),
                    'pre-accept placeholder vendor mismatch')
            if event['vendorGold'] >= 0:
                require(event['vendorGold'] == vendor_before,
                        'pre-accept placeholder vendor gold changed')
            if event['playerGold'] >= 0:
                require(event['playerGold'] == player_before,
                        'pre-accept placeholder player gold changed')

    expected_payout = min(observed_offered, vendor_before)
    expected_vendor_after = vendor_before - expected_payout
    expected_player_after = player_before + expected_payout
    post_sale = [(m, event) for m, event in matches
                 if m.start() > accept_pos and
                 (event['formId'] != 0x1396b or event['count'] == 0) and
                 event['vendor'] == vendor and
                 event['vendorGold'] == expected_vendor_after and
                 event['playerGold'] == expected_player_after]
    require(post_sale, 'missing post-sale vendor balance trace')
    post_sale_events = [(m, event) for m, event in matches
                        if m.start() > accept_pos and
                        (event['formId'] != 0x1396b or event['count'] == 0)]
    require(post_sale_events, 'missing post-sale transaction event')
    last_post_sale = post_sale_events[-1][1]
    require(last_post_sale['vendor'] == vendor and
            last_post_sale['vendorGold'] == expected_vendor_after and
            last_post_sale['playerGold'] == expected_player_after,
            'last post-sale event has inconsistent balances')
    require(int(a['meta']['gold']) == player_before, 'stale pre-sale snapshot')
    require(int(b['meta']['gold']) == expected_player_after,
            'merchant sale gold mismatch')
    require(int(item_a.get('count', 0)) == 1 and
            int(item_b.get('count', 0)) == 0, 'item transfer mismatch')


def clear_search(b, length=18):
    b.tap('space',15)
    for _ in range(length):
        b.tap('backspace',4)
    return b.tap('enter',24)


def assign(b, n):
    b.tap('down',18).tap('f',24)
    for _ in range(n):
        b.tap('d',16)
    return b.tap('enter',30)


def assign_row(b, row, group):
    # FavoritesMenu resets selection to row 0 after assigning, so normalize with Up first.
    for _ in range(8):
        b.tap('up', 8)
    for _ in range(row):
        b.tap('down', 12)
    b.tap('f', 24)
    for _ in range(group):
        b.tap('d', 16)
    return b.tap('enter', 30)


def combinations():
    b = InputBuilder().load_continue().coc('qasmoke',140).tap('ctrl',25)
    b.console('player.removeallitems', 'player.additem 877d5 1', 'player.additem 1cf2b 1',
              'player.additem 13985 1', 'player.additem 1397d 10', 'player.additem 1397e 1',
              'player.additem 12eb7 1', 'player.additem 1397f 10', 'getskseversion',close_gap=50)
    b.tap('i',60).tap('down',20).dump()
    # Favorite the first 6 items (leave competing Steel Arrow 1397f unfavorited at the end).
    for n in range(6):
        if n:
            b.tap('down',15)
        b.tap('f',20)
    b.dump().tap('tab',55).tap('q',65).mouse(-1000,-1000,10).dump()
    # Sorted ALL list: 0=Gold Necklace, 1=Gold Ring, 2=Hunting Bow,
    # 3=Iron Arrow (10), 4=Iron Dagger, 5=Iron Sword.
    for row, group in ((0,1),(1,1),(2,2),(3,2),(4,3),(5,3)):
        assign_row(b, row, group).dump()
    b.tap('tab',55)
    press_groups(b,'f1','f2','f3')
    return b.console('save combotest',close_gap=75).quit()


def check_combinations(log):
    expected = {
        0: {0x1cf2b, 0x877d5},
        1: {0x13985, 0x1397d},
        2: {0x1397e, 0x12eb7},
    }
    entries = re.findall(
        r'^\[skse:group\] SKIFM_groupAdd group=(\d+) formId=([0-9a-fA-F]+) '
        r'str=(-?\d+)$', log, re.M)
    groups = {group: [] for group in expected}
    for group_text, form_text, str_text in entries:
        group = int(group_text)
        require(group in expected, f'unexpected favorite group {group}')
        groups[group].append((int(form_text, 16), int(str_text)))
    for group, members in expected.items():
        forms = [form for form, _ in groups[group]]
        require(len(forms) == len(members) and set(forms) == members,
                f'favorite group {group} members mismatch: {forms}')
    instance_ids = {(group, form): instance
                    for group, values in groups.items()
                    for form, instance in values}

    keys = re.findall(r'^\[skse:ev\] key (59|60|61|64) down$', log, re.M)
    require(keys == ['59', '60', '61'], f'unexpected shortcut sequence {keys}')
    results = [state_after(log, key)[0] for key in (59, 60, 61)]
    (f1_window, f1), (f2_window, f2), (f3_window, f3) = results
    for sample in (f1, f2, f3):
        require(sample['meta'].get('tag') == 'console',
                'missing post-action console state')

    call_pattern = re.compile(
        r'^\[skse:fav\] (EquipItemById|EquipItemEx) self=\S+ form=\S+ '
        r'formId=([0-9a-fA-F]+)\b', re.M)
    def calls(window):
        return sorted((method, int(form, 16))
                      for method, form in call_pattern.findall(window))
    require(calls(f1_window) == sorted([
        ('EquipItemById', 0x1cf2b), ('EquipItemById', 0x877d5)]),
        'F1 equip calls do not match group 0')
    require(calls(f2_window) == sorted([
        ('EquipItemById', 0x13985), ('EquipItemEx', 0x1397d)]),
        'F2 equip calls do not match group 1')
    require(calls(f3_window) == sorted([
        ('EquipItemById', 0x1397e), ('EquipItemById', 0x12eb7)]),
        'F3 equip calls do not match group 2')

    for form in (0x1cf2b, 0x877d5):
        jewel = item(f1, form)
        require(jewel.get('worn') == '1' and jewel.get('equipped') == '1',
                f'jewelry {form:x} not worn after F1')
    require(hands(f2) == (0x13985, 0x13985), 'F2 bow not in both hands')
    require(item(f2, 0x1397d).get('equipped') == '1',
            'F2 iron arrow not equipped')
    steel = item(f2, 0x1397f)
    require(int(steel.get('count', 0)) > 0 and steel.get('equipped') == '0',
            'F2 unequipped steel arrow missing')
    require(hands(f3) == (0x12eb7, 0x1397e),
            'F3 must leave sword left and dagger right')
    left_id = int(f3['meta']['leftId'])
    right_id = int(f3['meta']['rightId'])
    sword_id = instance_ids[(2, 0x12eb7)]
    dagger_id = instance_ids[(2, 0x1397e)]
    require(left_id != 0 and right_id != 0 and
            sword_id != 0 and dagger_id != 0,
            'F3 instance ids must be nonzero')
    require(left_id == sword_id and right_id == dagger_id,
            'F3 instance ids do not match groupAdd str')


def spells():
    b = InputBuilder().load_continue().coc('qasmoke',140).tap('ctrl',25)
    b.console('player.additem 12eb7 1', close_gap=30)
    b.tap(25,65)
    for word in ('flames','healing'):
        clear_search(b)
        select(b,word).tap('f',20).dump()
    b.tap('tab',55).tap('q',60).dump()
    for _ in range(2):
        assign(b,1).dump()
    b.tap('tab',55)
    press_groups(snapshot(b),'f1')
    # Equip Iron Sword so the second F1 genuinely re-equips spells from a changed baseline.
    b.console('player.equipitem 12eb7', 'getskseversion', close_gap=35)
    press_groups(b,'f1')
    # Focus the group bar with a single Space, move down into group 1, and remove both members.
    b.tap('q',55).tap('space',35).tap('down',20).dump()
    b.tap('f',36).dump().tap('f',36).dump().tap('tab',55)
    b.console('player.equipitem 12eb7', 'getskseversion', close_gap=35)
    press_groups(b,'f1')
    return b.quit()


def stage_variants(game, source):
    raw = source.with_suffix('.macbeth-skse').read_bytes()
    require(len(raw) > 8, 'fixture needs a valid sidecar')
    stamp = time.time() - 60
    for name, data in [('badend',raw+b'!'), ('shortfile',raw[:-3]), ('absent',None),
                       ('corrupt',b'FAIL'+raw[4:]), ('restored',raw)]:
        dest = game/'Saves'/f'{name}.ess'
        shutil.copyfile(source,dest)
        if data is not None:
            dest.with_suffix('.macbeth-skse').write_bytes(data)
        os.utime(dest, (stamp, stamp))


def sidecars():
    b = start()
    for name in ('badend','shortfile','absent','corrupt','restored'):
        b.console('load '+name, close=False, close_gap=240).waitsteady(1,70,100)
    return press_groups(snapshot(b), 'f1', 'f2').quit()


def check_sidecars(log, *, expected_counts=None, expected_keys=None,
                   expected_initial=None, saves_dir=None, require_shortcuts=False):
    segments, tail = parse_load_segments(log)
    require(len(segments) == 6, 'expected initial load and five console reloads')
    assert_no_leaked_registrations(tail, 'sidecars tail')
    registered_keys = {int(x) for x in re.findall(
        r'\[skse:ev\] RegisterForKey\b[^\n]*\bcode=(\d+)', log)}
    initial_counts = None
    initial_keys = None
    restored_counts = None
    restored_keys = None
    for seg, expected in zip(segments, ('valid', 'badend', 'shortfile',
                                        'absent', 'corrupt', 'restored')):
        text = seg['text']
        if expected == 'absent':
            require(not seg['paths'], 'unexpected sidecar for absent save')
            require(not seg['loaded'], 'absent save unexpectedly loaded sidecar')
            require(not seg['loaded_keys'], 'absent save unexpectedly emitted loaded_keys')
            require(seg['rejected'] == 0, 'absent save unexpectedly rejected sidecar')
            keys = re.findall(r'\[skse:ev\] key (\d+) down', text)
            command = [str(CHAR_TO_DIK[k]) for k in 'load absent'] + ['28']
            require(any(keys[i:i+len(command)] == command
                        for i in range(len(keys))), 'no load absent command')
            continue
        if expected == 'valid':
            if expected_initial is not None:
                expected_name = expected_initial
            else:
                expected_name = None
        else:
            expected_name = expected
        if expected in ('badend', 'shortfile', 'corrupt'):
            require(len(seg['paths']) == 1,
                    f'{expected} expected one sidecar load path')
            p = Path(seg['paths'][0][1])
            if saves_dir is not None:
                require(p.parent.resolve() == Path(saves_dir).resolve(),
                        f'{expected} wrong sidecar directory')
            require(p.name.casefold() == (expected_name + '.macbeth-skse').casefold(),
                    f'unexpected sidecar order for {expected}')
            require(not seg['loaded'], f'{expected} unexpectedly restored')
            require(not seg['loaded_keys'], f'{expected} unexpectedly emitted loaded_keys')
            require(seg['rejected'] == 1, f'{expected} expected one malformed rejection')
            require('Actor.Equip' not in text and 'Actor.Unequip' not in text,
                    f'{expected} executed equipment actions')
        else:
            path, counts, klist = validate_valid_load_segment(
                seg, label=expected, saves_dir=saves_dir,
                expected_name=expected_name, expected_counts=expected_counts,
                expected_keys=expected_keys)
            if expected == 'valid' and expected_initial is not None:
                require(path.name.casefold() != 'restored.macbeth-skse',
                        'initial save used restored sidecar')
            if expected_counts is None and registered_keys:
                require(counts[1] >= len(registered_keys),
                        f'{expected} loaded keys fewer than registered keys')
            if expected == 'valid':
                initial_counts = counts
                initial_keys = klist
            else:
                restored_counts = counts
                restored_keys = klist
    require(initial_counts is not None, 'missing valid initial load counts')
    require(restored_counts == initial_counts,
            'restored sidecar counts differ from initial load')
    require(initial_keys is not None and restored_keys is not None and
            set(restored_keys) == set(initial_keys),
            'restored sidecar keys differ from initial load')
    if require_shortcuts:
        _, f1 = state_after(tail['text'], 59)[0]
        _, f2 = state_after(tail['text'], 60)[0]
        require(hands(f1) == (0x12eb6, 0), 'restored F1 did not equip shield')
        require(hands(f2) == (0x1359d, 0x1359d) and
                item(f2, 0x12e49).get('equipped') == '1',
                'restored F2 did not equip group 2')


def hud():
    # Potion 3eaf2 grants a 60s active effect; wait long enough at ~30 fps for full expiration.
    return (start().console('player.additem 3eaf2 1','player.equipitem 3eaf2',
                           'getskseversion',close_gap=120).dump().wait(270)
            .console('getskseversion',close_gap=30).dump()
            .wait(1550).console('getskseversion',close_gap=50).dump().quit())


def check_hud(log):
    require(any('widget.initCommit' in line and 'ok=1' in line
                for line in log.splitlines()), 'HUD was not initialized')
    require(re.search(
        r'RequestActivePlayerEffects count=0.*?'
        r'RequestActivePlayerEffects count=[1-9]\d*.*?'
        r'RequestActivePlayerEffects count=0', log, re.S),
        'HUD did not observe effect start and expiration')
    console = [s for s in parse_state_snapshots(log)
               if s['meta'].get('tag') == 'console']
    require(console, 'HUD missing console snapshots')
    remaining = []
    for snapshot in console:
        values = []
        for effect in snapshot['effects']:
            try:
                duration = float(effect['duration'])
                elapsed = float(effect['elapsed'])
            except (KeyError, TypeError, ValueError):
                continue
            if not (math.isfinite(duration) and math.isfinite(elapsed)):
                continue
            if duration <= 0:
                continue
            left = duration - elapsed
            if math.isfinite(left):
                values.append(left)
        if values:
            remaining.append(max(values))
    require(len(remaining) >= 2,
            'HUD needs two console snapshots with positive-duration effects')
    require(all(later < earlier for earlier, later in zip(remaining, remaining[1:])),
            'HUD remaining effect time did not strictly decrease')
    def positive_duration(effect):
        try:
            duration = float(effect['duration'])
        except (KeyError, TypeError, ValueError):
            return False
        return math.isfinite(duration) and duration > 0
    require(not any(positive_duration(effect) for effect in console[-1]['effects']),
            'final HUD snapshot still has positive-duration effects')


def single_option(hands):
    # Start with armor, a shield and an independent one-handed weapon.
    b = snapshot(start().console('player.equipitem 12eb7', close_gap=75))
    general(b).wait(50).mouse(360, -18 if hands else -52, 20).dump().click(0, 50).dump()
    close_mcm(b)
    return press_groups(b, 'f1', 'f2').quit()


def check_option(log, clear_hands):
    states = [s for s in parse_state_snapshots(log) if s['meta']['tag'] == 'console']
    require(len(states) == 3, 'need baseline and two group activations')
    initial, first, last = states
    require(hands(initial) == (0x12eb6, 0x12eb7) and item(initial, 0x12e49).get('equipped') == '1',
            'baseline must include armor, shield and iron sword')
    require(log.count('SendModEvent SKICP_optionSelected') == 1, 'expected exactly one toggle')
    window, f1 = state_after(log, 59)[0]
    _, f2 = state_after(log, 60)[0]
    require(f1 == first and f2 == last and 'Actor.UnequipItemEx' in window,
            'missing post-toggle group actions')
    require(hands(first) == (0x12eb6, 0 if clear_hands else 0x12eb7) and
            item(first, 0x12e49).get('equipped') == ('1' if clear_hands else '0'),
            'unexpected interaction between Unequip Hands and Unequip Armor')
    require(hands(last) == (0x1359d, 0x1359d) and item(last, 0x12e49).get('equipped') == '1',
            'group 2 did not restore both armor and weapon')


def missing_member():
    b = snapshot(start().console('player.removeitem 12eb6 1', close_gap=55))
    press_groups(b, 'f1', 'f2')
    b.console('player.additem 12eb6 1', close_gap=60)
    press_groups(snapshot(b), 'f1')
    select(b.tap('i', 68), 'iron shield').dump().tap('f', 30).tap('tab', 60)
    b.tap('q', 75).mouse(-1000, -1000, 10).dump()
    assign_row(b, 2, 1).dump().tap('tab', 65)
    return press_groups(snapshot(b), 'f1', 'f2').quit()


def check_missing(log):
    states = [s for s in parse_state_snapshots(log) if s['meta']['tag'] == 'console']
    require(len(states) == 8, 'expected eight shield recovery snapshots')
    f1 = state_after(log, 59, count=3)
    f2 = state_after(log, 60, count=2)
    require([s for _, s in f1] == [states[i] for i in (1, 4, 6)] and
            [s for _, s in f2] == [states[i] for i in (2, 7)], 'wrong recovery action order')
    for i, state in enumerate(states):
        shield = item(state, 0x12eb6)
        require(shield.get('count') == str(int(i >= 3)) and
                shield.get('favorited') == str(int(i >= 5)) and
                shield.get('equipped') == str(int(i == 6)), f'wrong shield state at {i}')
        expected = (0x12eb6, 0) if i == 6 else (0x1359d, 0x1359d)
        require(hands(state) == expected, f'unexpected hands at {i}')
    restored = re.search(r'SKIFM_groupAdd group=0 formId=00012eb6 str=(-?\d+)', f1[1][0])
    require(restored and int(restored[1]) and states[6]['meta']['leftId'] == restored[1],
            'recovered shield was not reassigned and equipped by ID')


def remap_conflict():
    b = general(snapshot(start())).tap('s', 20).tap('enter', 50).mouse(264, -188, 18).dump()
    b.click(0, 30).tap('esc', 60).dump().click(0, 30).tap('f2', 60).dump().tap('tab', 50).dump()
    close_mcm(b)
    return press_groups(b, 'f1', 'f2').quit()


def check_conflict(log):
    before, after = log.split('[skse:ev] menu Journal Menu close', 1)
    ordered = (r'StartRemapMode.*EndRemapMode key=1\n.*SendModEvent SKICP_keymapChanged '
               r'.*RegisterForModEvent [^\n]*key=SKICP_messageDialogClosed '
               r'.*key 15 down.*SendModEvent SKICP_messageDialogClosed b=0')
    require(re.search(ordered, before, re.S), 'missing conflict or negative response')
    require('Actor.Equip' not in before and 'Actor.Unequip' not in before,
            'group activated while remapping')
    _, f1 = state_after(after, 59)[0]
    _, f2 = state_after(after, 60)[0]
    require(hands(f1) == (0x12eb6, 0) and hands(f2) == (0x1359d, 0x1359d),
            'canceling remap changed shortcuts')


def icon_options():
    b = general(start()).wait(65).mouse(-59, -114, 22).dump().click(0, 65).dump()
    b.tap('down', 28).tap('enter', 35).dump().tap('esc', 55).dump()
    b.mouse(4, 35, 20).dump().click(0, 60).dump()
    close_mcm(b)
    return b.tap('i', 75).dump().tap('tab', 50).console('save iconcheck', close_gap=90).quit()


def behavior():
    b = snapshot(start())
    b.tap('tilde',26).tap('f1',24).tap('tilde',35).tap('i',50).tap('space',18)
    b.tap('f1',18).tap('enter',24).tap('tab',45)
    general(snapshot(b)).wait(50)
    b.mouse(360,-52,20).dump().click(0,40).mouse(0,34,15).dump().click(0,50).dump()
    close_mcm(b)
    return press_groups(b,'f1','f2').quit()


def check_behavior(log):
    prefix, actions = log.split('[skse:ev] menu Journal Menu open',1)
    console = re.findall(r'menu Console open(.*?)menu Console close', prefix, re.S)
    search = prefix.split('menu InventoryMenu open', 1)[-1].split('menu InventoryMenu close')[0]
    require(any('key 59 down' in block for block in console) and
            re.search(r'AllowTextInput +b=1.*key 59 down.*AllowTextInput +b=0', search, re.S),
            'missing F1 in console or focused search')
    require(prefix.count('key 59 down')==2 and 'Actor.Equip' not in prefix and
            'Actor.Unequip' not in prefix, 'shortcut leaked into console/search or was not pressed')
    require(actions.count('SendModEvent SKICP_optionSelected') == 2, 'expected two MCM toggles')
    slot, first = state_after(actions,59)[0]
    require('Actor.UnequipItemEx' in slot and hands(first)==(0x12eb6,0) and
            item(first,0x12e49).get('equipped')=='0', 'Group 1 did not clear armor/hands')
    _, second = state_after(actions,60)[0]
    require(hands(second)==(0x1359d,)*2 and item(second,0x12e49).get('equipped')=='1',
            'Group 2 did not restore equipment')


def check_spells(log):
    require(re.findall(r'\[skse:group\] SKIFM_groupAdd group=0 formId=(\w+)', log)
            == ['00012fcd', '00012fcc'], 'expected Flames and Healing')
    pair = {0x12fcc, 0x12fcd}
    results = state_after(log, 59, count=3)
    first_window, first = results[0]
    second_window, second = results[1]
    _, third = results[2]
    require(set(hands(first)) == pair, 'spell pair not equipped on first press')
    baseline_samples = [s for s in parse_state_snapshots(first_window)
                        if s['meta'].get('tag') == 'console']
    require(any(set(hands(s)) != pair for s in baseline_samples),
            'missing changed baseline between spell group activations')
    require(set(hands(second)) == pair, 'spell pair not re-equipped on second press')
    require('[skse:group] SKIFM_groupRemove' in second_window,
            'missing SKIFM_groupRemove between second and third press')
    require(set(hands(third)) != pair, 'removed spell group re-equipped on third press')


CASES = {
    'missing': (missing_member, check_missing),
    'remap': (remap, check_groups),
    'reload': (lambda: press_groups(snapshot(start()), 'f1', 'f6', 'f2').quit(),
               lambda log, **kwargs: check_groups(log, reload=True, **kwargs)),
    'behavior': (behavior, check_behavior),
    'conflict': (remap_conflict, check_conflict),
    'hands': (lambda: single_option(True), lambda log: check_option(log, True)),
    'armor': (lambda: single_option(False), lambda log: check_option(log, False)),
    'enchanted': (enchanted, check_enchanted),
    'merchant': (merchant, check_merchant),
    'sidecars': (sidecars, check_sidecars),
    'hud': (hud, check_hud),
    'spells': (spells, check_spells),
    'combinations': (combinations, check_combinations),
}


def verify(name, log, **kwargs):
    issues = check_log_health(log)
    if name in crafting.STATIONS:
        issues.extend(crafting.verify(name, log))
    else:
        if name in ('sidecars', 'merchant', 'remap', 'reload'):
            CASES[name][1](log, **kwargs)
        else:
            CASES[name][1](log)
        if name == 'sidecars':
            # check_sidecars has already checked each rejection against the load sequence.
            issues = [i for i in issues if not i.startswith('sidecar rejection:')]
    require(not issues, str(issues[:5]))


def main():
    app, _, skyui, ini = default_paths()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('case', choices=sorted([*CASES, *crafting.STATIONS]))
    parser.add_argument('--app', type=Path, default=app)
    parser.add_argument('--skyui', type=Path, default=skyui)
    parser.add_argument('--ini-dir', type=Path, default=ini)
    parser.add_argument('--width', type=int, default=1024)
    parser.add_argument('--height', type=int, default=640)
    parser.add_argument('--renderer', choices=['legacy', 'mtld3d'], default='legacy')
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument('--save', type=Path)
    source.add_argument('--verify-log', type=Path, help='Check existing evidence without launching Skyrim')
    parser.add_argument('--vendor-evidence-json', type=Path, default=None,
                        help='Independent vendor balance/trade evidence for merchant --verify-log')
    args = parser.parse_args()
    name = args.case
    if args.verify_log:
        log = args.verify_log.read_text(errors='replace')
        if name == 'merchant' and args.vendor_evidence_json is not None:
            verify(name, log, vendor_evidence=json.loads(
                args.vendor_evidence_json.read_text()))
        else:
            verify(name, log)
    else:
        if args.save.suffix.lower() != '.ess':
            parser.error('Expected a Skyrim .ess save')
        root = Path(tempfile.mkdtemp(prefix=f'macbeth-qa-{name}-'))
        print(f'QA root: {root}', flush=True)
        game = stage_profile(root, args.save, args.skyui, args.ini_dir)
        if name == 'sidecars':
            stage_variants(game, args.save)
            stamp = time.time() + 2
            os.utime(game / 'Saves' / args.save.name, (stamp, stamp))
        script = crafting.build(name) if name in crafting.STATIONS else CASES[name][0]().build()
        rc, log, _ = run_game(args.app, root, script, quit_after=350, timeout=440,
                              renderer=args.renderer, width=args.width,
                              height=args.height,
                              extra_env={'FNV_MAX_FPS': '60', 'FNV_LSFG': '2'})
        require(rc == 0, f'game exit code {rc}')
        if name == 'sidecars':
            sc = parse_sidecar(args.save.with_suffix('.macbeth-skse'))
            verify(name, log, expected_counts=sc['counts'],
                   expected_keys=sc['key_codes'],
                   expected_initial=args.save.stem,
                   saves_dir=game / 'Saves', require_shortcuts=True)
        elif name == 'merchant':
            verify(name, log, require_cancel=True)
        elif name in ('reload', 'remap'):
            sc = parse_sidecar(args.save.with_suffix('.macbeth-skse'))
            verify(name, log, expected_counts=sc['counts'],
                   expected_keys=sc['key_codes'], saves_dir=game / 'Saves')
        else:
            verify(name, log)
    print(name, 'log verified' if args.verify_log else 'PASS')


if __name__ == '__main__':
    try:
        main()
    except (ValueError, KeyError, OSError) as exc:
        raise SystemExit(f'FAIL: {exc}') from exc
