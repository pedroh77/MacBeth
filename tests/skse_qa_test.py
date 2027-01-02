"""Synthetic checks for the isolated SkyUI QA harness (no game launches)."""
from __future__ import annotations
import contextlib
import io
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent))
import skse_qa_harness as harness
from skse_qa_harness import CHAR_TO_DIK
import skse_skyui_scenarios as scenarios
import skse_skyui_extended as extended


VALID_LOG = (
    '[skse] Skyrim Classic, experimental SkyUI 5.1 compatibility enabled\n'
    '[skse] registered 67 Papyrus functions (registry 1, Form 2, EquipSlot 3)\n'
    '[input] script quit at frame 500\n'
)

VALID_REMAP = (
    '[skse:gfx] StartRemapMode  b=0\n'
    '[skse:gfx] EndRemapMode key=64\n'
    '[skse:gfx] SendModEvent SKICP_keymapChanged b=0\n'
)


def fake_app(base: Path) -> Path:
    app = base / 'Skyrim.app'
    (app / 'Contents/Resources/GameData').mkdir(parents=True)
    return app


def state_line(*, tag='console', gold=0, left='00000000', right='00000000',
               left_id=0, right_id=0):
    return (
        f'[skse:state] tag={tag} gold={gold} left=0 right=0 shout=0 '
        f'leftId={left_id} rightId={right_id} '
        f'leftFormId={left} rightFormId={right}\n'
    )


def item_line(form_id, count, *, equipped=0, worn=0, worn_left=0,
              hotkey=0, favorited=0, enchanted=0, renamed=0, tempered=0):
    return (
        f'[skse:state:item] form={form_id} formId={form_id} count={count} '
        f'worn={worn} wornLeft={worn_left} equipped={equipped} '
        f'hotkey={hotkey} favorited={favorited} '
        f'enchanted={enchanted} tempered={tempered} renamed={renamed} '
        f'gold=0 stackable={1 if int(count) > 1 else 0}\n'
    )


def smoke_log_text():
    return VALID_LOG + (
        '[skse] ENGLISH: 238 translations\n'
        '[skse:gfx] ExtendData  b=1\n'
        '[skse:ev] menu InventoryMenu open\n'
        '[skse:gfx]   AllowTextInput   b=1\n'
        '[skse:gfx] AllowTextInput b = 0\n'
        '[skse:ev] menu InventoryMenu close\n'
        '[skse:ev] menu Journal Menu open\n'
        '[skse:ui] MCM configPanel.flushOptionBuffers argc=1 fn=1 ok=1\n'
        '[skse:ev] menu Journal Menu close\n'
        '[skse:ui] HUD widget.initCommit argc=1 fn=1 ok=1\n'
    )


def barter_line(vendor='Belethors', vendor_gold=759, player_gold=34,
                form='0001396b', count=1, offered=1600,
                item='Daedric Armor', confirm=''):
    return (
        f'[skse:barter] vendor="{vendor}" vendorGold={vendor_gold} '
        f'playerGold={player_gold} formId={form} count={count} '
        f'offered={offered} item="{item}" confirm="{confirm}"\n'
    )


def native_merchant_events(*, vendor='Belethors', vendor_before=759,
                           player_before=34, offered=1600,
                           include_cancel=True, after_vendor=None,
                           after_player=None, post_cancel_vendor=None,
                           post_cancel_player=None,
                           second_vendor=None, post_vendor=None):
    payout = min(offered, vendor_before)
    if after_vendor is None:
        after_vendor = vendor_before - payout
    if after_player is None:
        after_player = player_before + payout
    confirm = (f'Transaction value: {offered} gold. '
               f'Vendor only has {vendor_before} gold.')
    lines = [
        '[skse:ev] menu Dialogue Menu open\n',
        '[skse:ev] menu BarterMenu open\n',
        '[skse:gfx] AllowTextInput  b=1\n',
        barter_line(vendor, vendor_before, player_before, offered=offered),
        '[skse:ev] key 28 down\n',
    ]
    if include_cancel:
        lines.extend([
            barter_line(vendor, vendor_before, player_before,
                        offered=offered, confirm=confirm),
            '[skse:ev] key 15 down\n',
            barter_line(
                vendor,
                vendor_before if post_cancel_vendor is None else post_cancel_vendor,
                player_before if post_cancel_player is None else post_cancel_player,
                offered=offered),
            '[skse:ev] key 28 down\n',
            barter_line(second_vendor or vendor, vendor_before, player_before,
                        offered=offered, confirm=confirm),
            '[skse:ev] key 28 down\n',
        ])
    else:
        lines.extend([
            barter_line(vendor, vendor_before, player_before,
                        offered=offered, confirm=confirm),
            '[skse:ev] key 28 down\n',
        ])
    lines.extend([
        barter_line(vendor if post_vendor is None else post_vendor,
                    after_vendor, after_player, count=0,
                    offered=offered, confirm=''),
        '[skse:gfx] AllowTextInput  b=0\n',
        '[skse:ev] menu BarterMenu close\n',
        '[skse:ev] menu Dialogue Menu close\n',
    ])
    return ''.join(lines)


def merchant_log_text(gold_b=None, armor_b='0', events=None, *, gold_a=34,
                      armor_a=1, vendor_before=762, offered=1600,
                      player_before=None, include_cancel=True, **kwargs):
    if player_before is None:
        player_before = gold_a
    if events is None:
        events = native_merchant_events(
            vendor_before=vendor_before, player_before=player_before,
            offered=offered, include_cancel=include_cancel, **kwargs)
    if gold_b is None:
        gold_b = player_before + min(offered, vendor_before)
    return (
        VALID_LOG
        + state_line(gold=gold_a)
        + item_line('0001396b', armor_a)
        + events
        + state_line(gold=int(gold_b))
        + item_line('0001396b', armor_b)
    )


def sidecar_bytes(*, menus=None, keys=None, controls=None, mods=None,
                  key_codes=(59, 60, 61, 64), version=2, plugins=None):
    if menus is None:
        menus = [(0x1000 + i, f'Menu{i}') for i in range(16)]
    if keys is None:
        keys = [(0x2000 + i, code) for i, code in enumerate(key_codes)]
    if controls is None:
        controls = []
    if mods is None:
        mods = [(0x4000 + i, f'Event{i}', f'Callback{i}') for i in range(27)]
    out = struct.pack('<II', 0x534B4556, version)
    if version == 2:
        plist = [] if plugins is None else list(plugins)
        out += struct.pack('<I', len(plist))
        for mod_idx, name in plist:
            raw = name.encode('utf-8')
            out += struct.pack('<BH', mod_idx, len(raw)) + raw
    out += struct.pack('<I', len(menus))
    for handle, name in menus:
        raw = name.encode('utf-8')
        out += struct.pack('<QH', handle, len(raw)) + raw
    out += struct.pack('<I', len(keys))
    for handle, code in keys:
        out += struct.pack('<QI', handle, code)
    out += struct.pack('<I', len(controls))
    for handle, name in controls:
        raw = name.encode('utf-8')
        out += struct.pack('<QH', handle, len(raw)) + raw
    out += struct.pack('<I', len(mods))
    for handle, event, callback in mods:
        eraw = event.encode('utf-8')
        craw = callback.encode('utf-8')
        out += (struct.pack('<QH', handle, len(eraw)) + eraw +
                struct.pack('<H', len(craw)) + craw)
    out += struct.pack('<I', 0x534B454E)
    return out


def sidecar_stage_log(saves_dir, *, initial_name='p5grpreal',
                      counts=(16, 4, 0, 27), key_codes=(59, 60, 61, 64),
                      restored_counts=None, restored_key_codes=None,
                      include_rejected=True, include_registered=True,
                      include_keys_line=True, restore_keys_line=True,
                      extra_post=''):
    saves = Path(saves_dir)
    counts_l = tuple(counts)
    restored_counts_l = counts_l if restored_counts is None else tuple(restored_counts)
    restored_keys = key_codes if restored_key_codes is None else restored_key_codes

    def key_seq(text):
        return ''.join(f'[skse:ev] key {CHAR_TO_DIK[ch]} down\n'
                       for ch in text) + '[skse:ev] key 28 down\n'

    def loaded(counts_value, keys_value):
        line = (f'[skse:ev] loaded menus={counts_value[0]} keys={counts_value[1]} '
                f'controls={counts_value[2]} mods={counts_value[3]}\n')
        if keys_value is not None:
            raw = ','.join(str(k) for k in keys_value) if keys_value else 'none'
            line += f'[skse:ev] loaded_keys {raw}\n'
        return line

    parts = []
    if include_registered:
        for code in key_codes:
            parts.append(
                f'[skse:ev] RegisterForKey handle=1 key={code} '
                f'cb=OnKeyDown code={code}\n')
    parts.append(f'[skse] loading registrations {saves}/{initial_name}.macbeth-skse\n')
    parts.append(loaded(counts_l, list(key_codes) if include_keys_line else None))
    parts.append(state_line(tag='load'))
    for name in ('badend', 'shortfile', 'absent', 'corrupt', 'restored'):
        if name == 'absent':
            parts.append(key_seq('load absent'))
        else:
            parts.append(key_seq('load ' + name))
            parts.append(f'[skse] loading registrations {saves}/{name}.macbeth-skse\n')
            if name in ('badend', 'shortfile', 'corrupt'):
                if include_rejected:
                    parts.append('[skse:ev] rejected malformed sidecar\n')
            else:
                parts.append(loaded(restored_counts_l,
                                    list(restored_keys) if restore_keys_line else None))
        parts.append(state_line(tag='load'))
    parts.append(extra_post)
    return ''.join(parts)


def sidecar_shortcuts_tail():
    return (
        '[skse:ev] key 59 down\n'
        '[skse:ev] key 59 up\n'
        + state_line(tag='console', left='00012eb6', right='00000000',
                     left_id=-1, right_id=0)
        + item_line('00012eb6', 1, equipped=1)
        + '[skse:ev] key 60 down\n'
        + '[skse:ev] key 60 up\n'
        + state_line(tag='console', left='0001359d', right='0001359d',
                     left_id=-2, right_id=-2)
        + item_line('0001359d', 1, equipped=1)
        + item_line('00012e49', 1, equipped=1)
    )


COMBINATIONS_INSTANCES = {
    0x877d5: 89646143,
    0x1cf2b: 1081887659,
    0x13985: -703180916,
    0x1397d: 415588814,
    0x1397e: -276674195,
    0x12eb7: -47449809,
}


def combinations_log_text(group_entries=None, *, ring_worn=True, arrow='iron',
                          steel_present=True, f3_noop=False,
                          f3_swapped=False, f3_ids=None,
                          keys=('59', '60', '61')):
    if group_entries is None:
        group_entries = [
            ('0', '000877d5'), ('0', '0001cf2b'),
            ('1', '00013985'), ('1', '0001397d'),
            ('2', '0001397e'), ('2', '00012eb7'),
        ]
    group_lines = []
    for entry in group_entries:
        group, form = entry[:2]
        instance = (entry[2] if len(entry) == 3
                    else COMBINATIONS_INSTANCES.get(int(form, 16), 1234567))
        group_lines.append(
            f'[skse:group] SKIFM_groupAdd group={group} formId={form} '
            f'str={instance}\n')
    groups = ''.join(group_lines)

    ring_equipped = int(ring_worn)
    jewelry = (
        item_line('000877d5', 1, worn=1, equipped=1, hotkey=1, favorited=1)
        + item_line('0001cf2b', 1, worn=ring_equipped,
                    equipped=ring_equipped, hotkey=1, favorited=1)
    )
    steel_f1 = (item_line('0001397f', 10) if steel_present else '')
    f1_state = (
        state_line()
        + jewelry
        + item_line('00013985', 1, hotkey=1, favorited=1)
        + item_line('0001397d', 10, hotkey=1, favorited=1)
        + item_line('0001397e', 1, hotkey=1, favorited=1)
        + item_line('00012eb7', 1, hotkey=1, favorited=1)
        + steel_f1
    )
    f1_calls = (
        '[skse:vm] Actor.EquipItemById\n'
        '[skse:fav] EquipItemById self=423a5840 form=65726680 '
        'formId=877d5 a1=557e43f res=0\n'
        '[skse:vm] Actor.EquipItemById\n'
        '[skse:fav] EquipItemById self=423a5840 form=65744600 '
        'formId=1cf2b a1=407c4bab res=0\n'
    )

    if arrow == 'steel':
        iron_line = item_line('0001397d', 10, hotkey=1, favorited=1)
        steel_line = (item_line('0001397f', 10, worn=1, equipped=1)
                      if steel_present else '')
    else:
        iron_line = item_line('0001397d', 10, worn=1, equipped=1,
                              hotkey=1, favorited=1)
        steel_line = item_line('0001397f', 10) if steel_present else ''
    f2_state = (
        state_line(left='00013985', right='00013985',
                   left_id=-703180916, right_id=-703180916)
        + jewelry
        + item_line('00013985', 1, worn=1, equipped=1, hotkey=1, favorited=1)
        + iron_line
        + item_line('0001397e', 1, hotkey=1, favorited=1)
        + item_line('00012eb7', 1, hotkey=1, favorited=1)
        + steel_line
    )
    f2_calls = (
        '[skse:vm] Actor.EquipItemById\n'
        '[skse:fav] EquipItemById self=423a5840 form=65aabe00 '
        'formId=13985 a1=d6164f8c res=0\n'
        '[skse:vm] Actor.EquipItemEx\n'
        '[skse:fav] EquipItemEx self=423a5840 form=657fe1a0 '
        'formId=1397d a1=0 res=0\n'
    )

    if f3_noop:
        f3_state = f2_state
        f3_calls = ''
    else:
        f3_state = (
            state_line(left='0001397e' if f3_swapped else '00012eb7',
                       right='00012eb7' if f3_swapped else '0001397e',
                       left_id=(f3_ids[0] if f3_ids else
                                (-276674195 if f3_swapped else -47449809)),
                       right_id=(f3_ids[1] if f3_ids else
                                 (-47449809 if f3_swapped else -276674195)))
            + jewelry
            + item_line('00013985', 1, hotkey=1, favorited=1)
            + item_line('0001397d', 10, worn=1, equipped=1,
                        hotkey=1, favorited=1)
            + item_line('0001397e', 1, worn=1, equipped=1,
                        hotkey=1, favorited=1)
            + item_line('00012eb7', 1, worn=0, worn_left=1, equipped=1,
                        hotkey=1, favorited=1)
            + (item_line('0001397f', 10) if steel_present else '')
        )
        f3_calls = (
            '[skse:vm] Actor.EquipItemById\n'
            '[skse:fav] EquipItemById self=423a5840 form=65aab680 '
            'formId=1397e a1=ef82496d res=0\n'
            '[skse:vm] Actor.EquipItemById\n'
            '[skse:fav] EquipItemById self=423a5840 form=65aaaf00 '
            'formId=12eb7 a1=fd2bf92f res=0\n'
        )

    def action(key, calls, state):
        return (f'[skse:ev] key {key} down\n'
                f'[skse:ev] key {key} up\n'
                + calls + state)

    actions = {
        '59': action('59', f1_calls, f1_state),
        '60': action('60', f2_calls, f2_state),
        '61': action('61', f3_calls, f3_state),
    }
    return VALID_LOG + groups + ''.join(actions[key] for key in keys)


def spells_log_text(*, baseline=True, removal=True, reequip=False):
    add = (
        '[skse:group] SKIFM_groupAdd group=0 formId=00012fcd str=\n'
        '[skse:group] SKIFM_groupAdd group=0 formId=00012fcc str=\n'
    )
    first = (
        '[skse:ev] key 59 down\n'
        + state_line(left='00012fcc', right='00012fcd')
        + (state_line(left='00000000', right='00000000') if baseline else '')
    )
    second = (
        '[skse:ev] key 59 down\n'
        + state_line(left='00012fcc', right='00012fcd')
        + ('[skse:group] SKIFM_groupRemove group=0 formId=00012fcc str=\n'
           if removal else '')
        + state_line(left='00000000', right='00000000')
    )
    third = (
        '[skse:ev] key 59 down\n'
        + state_line(left='00012fcc' if reequip else '00000000',
                     right='00012fcd' if reequip else '00000000')
    )
    return VALID_LOG + add + first + second + third


def enchanted_log_text(*, gid=-246514025, group='0', base_form='00012eb7',
                       stored_id=None, equipped_id=None,
                       pre_left='00000000', pre_right='00012eb6',
                       post_left='00000000', post_right='00012eb7',
                       pre_equipped=0, vm_call='Actor.EquipItemById',
                       fav_form='12eb7', fav_a1=None, group_str=None,
                       pre_key=False, extra_after='', count=2):
    if stored_id is None:
        stored_id = gid
    if equipped_id is None:
        equipped_id = gid
    group_value = gid if group_str is None else group_str
    a1_value = gid if fav_a1 is None else fav_a1
    a1_hex = f'{a1_value & 0xffffffff:x}'
    left_id = gid if post_left != '00000000' else 0
    right_id = gid if post_right != '00000000' else 0
    log = VALID_LOG
    if pre_key:
        log += '[skse:ev] key 59 down\n'
    log += (f'[skse:group] SKIFM_groupAdd group={group} '
            f'formId={base_form} str={group_value}\n')
    log += state_line(left=pre_left, right=pre_right)
    log += item_line('00012eb7', count, equipped=pre_equipped,
                     enchanted=1, renamed=1)
    log += f'[skse:instance] formId=00012eb7 itemId={stored_id} equipped=0\n'
    log += '[skse:ev] key 59 down\n'
    log += f'[skse:vm] {vm_call}\n'
    log += (f'[skse:fav] EquipItemById self=423a5840 form=65aaaf00 '
            f'formId={fav_form} a1={a1_hex} res=0\n')
    log += state_line(left=post_left, right=post_right,
                      left_id=left_id, right_id=right_id)
    log += item_line('00012eb7', count, equipped=1, worn=1, worn_left=0,
                     enchanted=1, renamed=1)
    log += f'[skse:instance] formId=00012eb7 itemId={equipped_id} equipped=1\n'
    log += extra_after
    return log


def behavior_log_text(*, allow_text=True):
    prefix = (
        '[skse:ev] menu Console open\n'
        '[skse:ev] key 59 down\n'
        '[skse:ev] menu Console close\n'
        '[skse:ev] menu InventoryMenu open\n'
        + ('[skse:gfx] AllowTextInput  b=1\n' if allow_text else '')
        + '[skse:ev] key 59 down\n'
        '[skse:gfx] AllowTextInput  b=0\n'
        '[skse:ev] menu InventoryMenu close\n'
    )
    actions = (
        '[skse:ev] menu Journal Menu open\n'
        '[skse:gfx] SendModEvent SKICP_optionSelected b=0\n'
        '[skse:gfx] SendModEvent SKICP_optionSelected b=1\n'
        '[skse:ev] key 59 down\n'
        '[skse:vm] Actor.UnequipItemEx\n'
        + state_line(left='00012eb6', right='00000000')
        + item_line('00012e49', 1, equipped=0)
        + '[skse:ev] key 60 down\n'
        + state_line(left='0001359d', right='0001359d')
        + item_line('00012e49', 1, equipped=1)
    )
    return VALID_LOG + prefix + actions


def hud_log_text(effect_snapshots):
    text = (
        VALID_LOG
        + '[skse:gfx] widget.initCommit argc=1 fn=1 ok=1\n'
        + '[skse:gfx] RequestActivePlayerEffects count=0\n'
        + '[skse:gfx] RequestActivePlayerEffects count=1\n'
        + '[skse:gfx] RequestActivePlayerEffects count=0\n'
    )
    for effect in effect_snapshots:
        text += state_line() + effect
    return text


def effect_block(duration, elapsed):
    return (
        '[skse:state:eff] count=1\n'
        f'[skse:state:eff] duration={duration:.2f} elapsed={elapsed:.2f} '
        'magnitude=5.00 formId=0003eade\n'
    )


class HarnessTest(unittest.TestCase):
    def test_check_remap_rejects_f6_without_remap_and_registration_only(self):
        log = VALID_LOG + (
            '[skse:ev] RegisterForModEvent handle=1 key=SKICP_keymapChanged cb=EndRemapMode code=0\n'
            '[skse:gfx] SendModEvent SKICP_keymapChanged b=0\n'
        )
        self.assertTrue(harness.check_remap(log))
        reg_only = VALID_LOG + (
            '[skse:ev] RegisterForModEvent handle=1 key=SKICP_keymapChanged cb=OnChange code=0\n'
        )
        self.assertTrue(harness.check_remap(reg_only))

    def test_check_remap_requires_order_and_accepts_positive(self):
        self.assertEqual([], harness.check_remap(VALID_LOG + VALID_REMAP))
        wrong_order = VALID_LOG + (
            '[skse:gfx] SendModEvent SKICP_keymapChanged b=0\n'
            '[skse:gfx] StartRemapMode  b=0\n'
            '[skse:gfx] EndRemapMode key=64\n'
        )
        self.assertTrue(harness.check_remap(wrong_order))
        self.assertTrue(harness.check_remap(VALID_REMAP.replace('key=64', 'key=59')))
        self.assertTrue(harness.check_remap(VALID_REMAP.replace('key=64', 'key=60')))
        self.assertTrue(harness.check_remap(VALID_REMAP.replace('key=64', 'key=640')))

    def test_missing_log_markers_fail_health(self):
        issues = harness.check_log_health('')
        self.assertTrue(any('SKSE initialization' in i for i in issues))
        self.assertTrue(any('Papyrus functions' in i for i in issues))
        self.assertTrue(any('script quit' in i for i in issues))
        disabled_issues = harness.check_log_health('', expect_skse=False)
        self.assertTrue(any('script quit' in i for i in disabled_issues))
        for count in (0, 1, 53, 60, 62, 66):
            partial = VALID_LOG.replace('registered 67', f'registered {count}')
            self.assertTrue(harness.check_log_health(partial))
            self.assertTrue(harness.check_log_health(VALID_LOG + partial))

    def test_health_detects_timeout_fatal_sidecar_and_accepts_clean(self):
        self.assertEqual([], harness.check_log_health(VALID_LOG))
        timeout = VALID_LOG + '[input] FNV_QUIT_AFTER: 200 s elapsed at frame 10, exiting\n'
        self.assertTrue(any('FNV_QUIT_AFTER' in i for i in harness.check_log_health(timeout)))
        self.assertTrue(any('fatal' in i for i in harness.check_log_health(VALID_LOG + 'TRAP\n')))
        sidecar = VALID_LOG + '[skse:ev] rejected malformed sidecar\n'
        self.assertTrue(any('sidecar' in i for i in harness.check_log_health(sidecar)))
        disabled_clean = '[input] script quit at frame 10\n'
        self.assertEqual([], harness.check_log_health(disabled_clean, expect_skse=False))

    def test_no_pass_for_unobserved_gameplay(self):
        for case in scenarios.CASES:
            with self.subTest(case=case), self.assertRaises(ValueError):
                scenarios.verify(case, VALID_LOG + VALID_REMAP)
        with self.assertRaises(ValueError):
            scenarios.state_after('[skse:ev] key 59 down\n[skse:ev] key 60 down\n'
                                  '[skse:state] tag=console gold=34\n', 59)

    def test_hud_errors_ignored_only_before_widget_loaded(self):
        early = VALID_LOG + (
            '[skse:ev] RegisterForModEvent key=SKIWF_widgetLoaded\n'
            '[skse:ui] HUD Menu .setModes argc=1 fn=1 ok=0\n'
            '[skse:ev] mod SKIWF_widgetLoaded sender=0\n'
        )
        self.assertEqual([], harness.check_log_health(early))
        late = VALID_LOG + (
            '[skse:ev] mod SKIWF_widgetLoaded sender=0\n'
            '[skse:ui] HUD Menu .setModes argc=1 fn=1 ok=0\n'
        )
        self.assertTrue(harness.check_log_health(late))
        other = VALID_LOG + '[skse:ui] Other Menu .x argc=1 fn=1 ok=0\n'
        self.assertTrue(harness.check_log_health(other))

    def test_mute_is_required_and_build_env_sets_it(self):
        with self.assertRaises(SystemExit):
            harness.verify_mute_env({})
        with self.assertRaises(SystemExit):
            harness.verify_mute_env({'FNV_MUTE_AUDIO': '0'})
        harness.verify_mute_env({'FNV_MUTE_AUDIO': '1'})
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp)
            app = fake_app(base)
            root = base / 'root'
            root.mkdir()
            env = harness.build_env(app, root)
            self.assertEqual(env['FNV_MUTE_AUDIO'], '1')
            harness.verify_mute_env(env)
            with self.assertRaises(SystemExit):
                harness.run_game(app, root, '100 quit\n', extra_env={'FNV_MUTE_AUDIO': '0'})

    def test_build_env_preserves_absolute_skse_scripts_dir(self):
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp)
            app = fake_app(base)
            root = base / 'root'
            root.mkdir()
            with mock.patch.dict(os.environ, {
                    'SKYRIM_SKSE_SCRIPTS_DIR': '/opt/skse/scripts',
                    'SKYRIM_ROOT': '/should-be-stripped',
                    'FNV_EXTRA': 'bad'}, clear=False):
                env = harness.build_env(app, root)
            self.assertEqual(env['SKYRIM_SKSE_SCRIPTS_DIR'], '/opt/skse/scripts')
            self.assertNotEqual(env['SKYRIM_ROOT'], '/should-be-stripped')
            self.assertNotIn('FNV_EXTRA', env)
            with mock.patch.dict(os.environ, {
                    'SKYRIM_SKSE_SCRIPTS_DIR': 'relative/scripts'}, clear=False):
                env = harness.build_env(app, root)
            self.assertNotIn('SKYRIM_SKSE_SCRIPTS_DIR', env)

    def test_parse_state_snapshots_instances_and_plain(self):
        log = (
            state_line() +
            item_line('00012eb7', 2, enchanted=1, renamed=1) +
            '[skse:instance] formId=00012eb7 itemId=-246514025 equipped=0 '
            'worn=0 wornLeft=0 tempered=0 enchanted=1 name="QA Blade"\n'
            '[skse:instance:plain] formId=00012eb7 itemId=123 count=2 '
            'equipped=0 worn=0 wornLeft=0 name="Iron Sword"\n' +
            state_line(gold=20)
        )
        snaps = harness.parse_state_snapshots(log)
        self.assertEqual(len(snaps), 2)
        self.assertEqual(snaps[0]['instances'][0]['itemId'], '-246514025')
        self.assertEqual(snaps[0]['instances'][0]['name'], 'QA Blade')
        self.assertEqual(snaps[0]['plain_instances'][0]['itemId'], '123')
        self.assertEqual(snaps[0]['plain_instances'][0]['count'], '2')
        self.assertEqual(snaps[0]['plain_instances'][0]['name'], 'Iron Sword')
        self.assertEqual(snaps[1]['instances'], [])
        self.assertEqual(snaps[1]['plain_instances'], [])

    def test_parse_sidecar_binary_format_and_malformed(self):
        menus = [(0x11, 'InventoryMenu'), (0x12, 'BarterMenu')]
        keys = [(0x21, 59), (0x22, 64)]
        controls = [(0x31, 'Activate')]
        mods = [(0x41, 'SKIFM_groupAdd', 'OnGroupAdd'),
                (0x42, 'SKIWF_widgetLoaded', 'OnWidget')]
        plugins = [(0, 'Skyrim.esm'), (5, 'SkyUI.esp')]
        data_v1 = sidecar_bytes(menus=menus, keys=keys, controls=controls,
                                mods=mods, version=1)
        data = sidecar_bytes(menus=menus, keys=keys, controls=controls,
                             mods=mods, version=2, plugins=plugins)
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'test.macbeth-skse'
            path.write_bytes(data_v1)
            parsed_v1 = harness.parse_sidecar(path)
            self.assertEqual(parsed_v1['version'], 1)
            self.assertEqual(parsed_v1['plugins'], [])
            self.assertEqual(parsed_v1['counts'], (2, 2, 1, 2))
            path.write_bytes(data)
            parsed = harness.parse_sidecar(path)
            self.assertEqual(parsed['version'], 2)
            self.assertEqual(parsed['plugins'], plugins)
            self.assertEqual(parsed['menus'], menus)
            self.assertEqual(parsed['keys'], keys)
            self.assertEqual(parsed['controls'], controls)
            self.assertEqual(parsed['mods'], mods)
            self.assertEqual(parsed['counts'], (2, 2, 1, 2))
            self.assertEqual(parsed['key_codes'], [59, 64])
            dup_plugins = sidecar_bytes(menus=menus, keys=keys, controls=controls,
                                        mods=mods, version=2,
                                        plugins=[(5, 'A.esp'), (5, 'B.esp')])
            ff_plugin = sidecar_bytes(menus=menus, keys=keys, controls=controls,
                                      mods=mods, version=2,
                                      plugins=[(0xFF, 'Dyn.esp')])
            empty_plugin_name = sidecar_bytes(menus=menus, keys=keys,
                                              controls=controls, mods=mods,
                                              version=2, plugins=[(1, '')])
            nul_plugin_name = sidecar_bytes(menus=menus, keys=keys,
                                            controls=controls, mods=mods,
                                            version=2, plugins=[(1, 'A\0.esp')])
            too_many_plugins = (struct.pack('<III', 0x534B4556, 2, 256) +
                                data[12:])
            malformed = {
                'empty': b'',
                'bad magic': b'XXXX' + data[4:],
                'bad version 0': data[:4] + struct.pack('<I', 0) + data[8:],
                'bad version 3': data[:4] + struct.pack('<I', 3) + data[8:],
                'truncated': data[:-1],
                'bad trailer': data[:-4] + struct.pack('<I', 0),
                'trailing': data + b'!',
                'duplicate plugin index': dup_plugins,
                '0xFF plugin index': ff_plugin,
                'empty plugin name': empty_plugin_name,
                'nul in plugin name': nul_plugin_name,
                'plugin count > 255': too_many_plugins,
            }
            for name, bad in malformed.items():
                path.write_bytes(bad)
                with self.subTest(name=name), self.assertRaises(ValueError):
                    harness.parse_sidecar(path)

    def test_sidecars_strict_reload_sequence(self):
        with tempfile.TemporaryDirectory() as tmp:
            saves = Path(tmp) / 'Saves'
            saves.mkdir()
            sidecar_data = sidecar_bytes()
            source = saves / 'p5grpreal.macbeth-skse'
            source.write_bytes(sidecar_data)
            parsed = harness.parse_sidecar(source)
            counts = parsed['counts']
            self.assertEqual(counts, (16, 4, 0, 27))
            log = sidecar_stage_log(
                saves, counts=counts, key_codes=parsed['key_codes'],
                extra_post=sidecar_shortcuts_tail())
            scenarios.check_sidecars(
                log, expected_counts=counts, expected_keys=parsed['key_codes'],
                expected_initial='p5grpreal', saves_dir=saves,
                require_shortcuts=True)
            scenarios.verify(
                'sidecars', VALID_LOG + log, expected_counts=counts,
                expected_keys=parsed['key_codes'],
                expected_initial='p5grpreal', saves_dir=saves,
                require_shortcuts=True)

            base = sidecar_stage_log(saves, counts=counts,
                                     key_codes=parsed['key_codes'])
            scenarios.check_sidecars(
                base, expected_counts=counts, expected_keys=parsed['key_codes'],
                expected_initial='p5grpreal', saves_dir=saves)
            negatives = {
                'zero keys': sidecar_stage_log(
                    saves, counts=(16, 0, 0, 27), key_codes=()),
                'partial keys': base.replace(
                    'loaded menus=16 keys=4', 'loaded menus=16 keys=2', 1
                ).replace('loaded_keys 59,60,61,64', 'loaded_keys 59,60', 1),
                'duplicate keys': base.replace(
                    'loaded_keys 59,60,61,64',
                    'loaded_keys 59,59,60,61', 1),
                'foreign key': base.replace(
                    'loaded_keys 59,60,61,64',
                    'loaded_keys 59,60,61,99', 1),
                'wrong dir': sidecar_stage_log(
                    Path(tmp) / 'Other', counts=counts,
                    key_codes=parsed['key_codes']),
                'wrong order': base.replace(
                    'badend', '__TMP__').replace(
                    'shortfile', 'badend').replace('__TMP__', 'shortfile'),
                'missing rejection': base.replace(
                    '[skse:ev] rejected malformed sidecar\n', '', 1),
                'missed reset': sidecar_stage_log(
                    saves, counts=counts, key_codes=parsed['key_codes'],
                    restored_counts=(15, 4, 0, 27)),
                'same initial restored': sidecar_stage_log(
                    saves, initial_name='restored', counts=counts,
                    key_codes=parsed['key_codes']),
                'late rejection': base + '[skse:ev] rejected malformed sidecar\n',
                'missing shortcuts': base,
            }
            for name, bad in negatives.items():
                with self.subTest(name=name), self.assertRaises(ValueError):
                    if name == 'missing shortcuts':
                        scenarios.check_sidecars(
                            bad, expected_counts=counts,
                            expected_keys=parsed['key_codes'],
                            expected_initial='p5grpreal', saves_dir=saves,
                            require_shortcuts=True)
                    else:
                        scenarios.check_sidecars(
                            bad, expected_counts=counts,
                            expected_keys=parsed['key_codes'],
                            expected_initial='p5grpreal', saves_dir=saves)
            with self.subTest(name='partial keys log-only'):
                partial_log = sidecar_stage_log(
                    saves, counts=(16, 4, 0, 27),
                    key_codes=parsed['key_codes'], restore_keys_line=False
                ).replace('loaded menus=16 keys=4', 'loaded menus=16 keys=2', 1)
                with self.assertRaises(ValueError):
                    scenarios.check_sidecars(
                        partial_log, expected_initial='p5grpreal',
                        saves_dir=saves)

    def test_findings_2_to_7_registration_evidence_and_reload_negatives(self):
        def verify_sidecars(log, expected_keys):
            scenarios.verify(
                'sidecars', VALID_LOG + log,
                expected_counts=(16, 4, 0, 27),
                expected_keys=expected_keys,
                expected_initial='p5grpreal',
                saves_dir=saves)

        def reject_mutation(name, original, mutated, verify):
            with self.subTest(name=name):
                self.assertNotEqual(original, mutated)
                with self.assertRaises(ValueError):
                    verify(mutated)

        with tempfile.TemporaryDirectory() as tmp:
            saves = Path(tmp) / 'Saves'
            saves.mkdir()
            keys = [59, 60, 61, 64]
            sidecars = sidecar_stage_log(
                saves, counts=(16, 4, 0, 27), key_codes=keys)
            verify_sidecars(sidecars, keys)
            reordered = sidecars.replace(
                'loaded_keys 59,60,61,64',
                'loaded_keys 64,61,60,59')
            with self.subTest(name='sidecars reordered loaded keys'):
                self.assertNotEqual(sidecars, reordered)
                verify_sidecars(reordered, keys)

            without_keys = ''.join(
                line for line in sidecars.splitlines(keepends=True)
                if not line.startswith('[skse:ev] loaded_keys '))
            reject_mutation(
                'sidecars missing keys with expectations',
                sidecars, without_keys, lambda log: verify_sidecars(log, keys))
            reject_mutation(
                'sidecars missing keys without expectations',
                sidecars, without_keys,
                lambda log: verify_sidecars(log, None))
            for label, second_line in (
                    ('contradictory loaded keys',
                     '[skse:ev] loaded_keys 59,60,61,99\n'),
                    ('duplicate loaded keys',
                     '[skse:ev] loaded_keys 59,60,61,64\n'),
                    ('empty loaded keys', '[skse:ev] loaded_keys \n'),
                    ('malformed loaded keys',
                     '[skse:ev] loaded_keys 59,,60\n')):
                mutated = sidecars.replace(
                    '[skse:ev] loaded_keys 59,60,61,64\n',
                    '[skse:ev] loaded_keys 59,60,61,64\n' + second_line, 1)
                reject_mutation(
                    f'sidecars {label}', sidecars, mutated,
                    lambda log: verify_sidecars(log, keys))

            badend_path = (
                f'[skse] loading registrations {saves}/badend.macbeth-skse\n')
            leaked_badend = sidecars.replace(
                badend_path,
                badend_path + '[skse:ev] loaded_keys 59,60,61,64\n', 1)
            reject_mutation(
                'sidecars keys leaked in badend segment',
                sidecars, leaked_badend,
                lambda log: verify_sidecars(log, keys))
            load_segments = sidecars.split('[skse:state] tag=load')
            load_segments[3] += '[skse:ev] loaded_keys 59,60,61,64\n'
            leaked_absent = '[skse:state] tag=load'.join(load_segments)
            reject_mutation(
                'sidecars keys leaked in absent segment',
                sidecars, leaked_absent,
                lambda log: verify_sidecars(log, keys))
            leaked_after_final = (
                sidecars + '[skse:ev] loaded_keys 59,60,61,64\n')
            reject_mutation(
                'sidecars keys after final load tag',
                sidecars, leaked_after_final,
                lambda log: verify_sidecars(log, keys))

        folder = Path('/mock/ProfA/Saves')

        def prof_load(name, counts=(15, 4, 0, 27), keys_line='59,60,61,62'):
            text = (f'[skse] loading registrations {folder}/{name}.macbeth-skse\n'
                    f'[skse:ev] loaded menus={counts[0]} keys={counts[1]} '
                    f'controls={counts[2]} mods={counts[3]}\n')
            if keys_line is not None:
                text += f'[skse:ev] loaded_keys {keys_line}\n'
            return text + state_line(tag='load')

        prof_keys = [59, 60, 61, 62]
        prof = prof_load('slota')

        def verify_prof(log, expected_keys=prof_keys, expected_counts=(15, 4, 0, 27)):
            extended.check_loads(
                log, folder, ['slota'],
                expected_counts=expected_counts, expected_keys=expected_keys)

        verify_prof(prof)
        prof_without_keys = prof.replace(
            '[skse:ev] loaded_keys 59,60,61,62\n', '')
        reject_mutation(
            'ProfA missing keys with expectations', prof, prof_without_keys,
            lambda log: verify_prof(log))
        reject_mutation(
            'ProfA missing keys without expectations', prof, prof_without_keys,
            lambda log: extended.check_loads(
                log, folder, ['slota'], expected_counts=None))
        for label, second_line in (
                ('duplicate keys', '[skse:ev] loaded_keys 59,60,61,62\n'),
                ('contradictory keys', '[skse:ev] loaded_keys 59,60,61,99\n')):
            mutated = prof.replace(
                '[skse:ev] loaded_keys 59,60,61,62\n',
                '[skse:ev] loaded_keys 59,60,61,62\n' + second_line, 1)
            reject_mutation(
                f'ProfA {label}', prof, mutated, lambda log: verify_prof(log))
        trailing_registration = (
            prof + f'[skse] loading registrations {folder}/slota.macbeth-skse\n')
        reject_mutation(
            'ProfA trailing registration', prof, trailing_registration,
            lambda log: verify_prof(log))
        trailing_keys = prof + '[skse:ev] loaded_keys 59,60,61,62\n'
        reject_mutation(
            'ProfA keys after load tag', prof, trailing_keys,
            lambda log: verify_prof(log))

        zero_keys = prof_load('slota', (15, 0, 0, 27), 'none')
        with self.subTest(name='ProfA valid zero keys'):
            try:
                verify_prof(
                    zero_keys, expected_keys=[], expected_counts=(15, 0, 0, 27))
            except ValueError as error:
                self.fail(f'valid zero-key ProfA load rejected: {error}')
        for label, mutated in (
                ('none changed to a key',
                 zero_keys.replace('loaded_keys none', 'loaded_keys 59', 1)),
                ('none removed',
                 zero_keys.replace('[skse:ev] loaded_keys none\n', '', 1))):
            reject_mutation(
                f'ProfA zero keys {label}', zero_keys, mutated,
                lambda log: verify_prof(
                    log, expected_keys=[], expected_counts=(15, 0, 0, 27)))

        def reload_log(*, counts=(16, 4, 0, 27),
                       keys_line='62,60,61,64',
                       save='remapcheck.macbeth-skse'):
            return (
                VALID_LOG
                + f'[skse] loading registrations /mock/Saves/{save}\n'
                + f'[skse:ev] loaded menus={counts[0]} keys={counts[1]} '
                  f'controls={counts[2]} mods={counts[3]}\n'
                + f'[skse:ev] loaded_keys {keys_line}\n'
                + state_line(tag='load')
                + '[skse:ev] key 59 down\n'
                + '[skse:ev] key 59 up\n'
                + state_line(tag='console', left='0001359d', right='0001359d')
                + '[skse:ev] key 64 down\n'
                + '[skse:ev] key 64 up\n'
                + '[skse:vm] Actor.EquipItemById\n'
                + state_line(tag='console', left='00012eb6', right='00000000')
                + '[skse:ev] key 60 down\n'
                + '[skse:ev] key 60 up\n'
                + '[skse:vm] Actor.EquipItemById\n'
                + state_line(tag='console', left='0001359d', right='0001359d')
                + item_line('00012e49', 1, equipped=1))

        reload = reload_log()
        scenarios.verify('reload', reload)
        with self.subTest(name='reload reordered keys and 15 menus'):
            scenarios.verify(
                'reload',
                reload_log(counts=(15, 4, 0, 27), keys_line='64,62,61,60'))
        reload_mutations = {
            'zero loaded keys': reload_log(
                counts=(16, 0, 0, 27), keys_line='none'),
            'old F1 instead of F6': reload.replace(
                'loaded_keys 62,60,61,64', 'loaded_keys 62,60,61,59', 1),
            'missing loaded keys': reload.replace(
                '[skse:ev] loaded_keys 62,60,61,64\n', '', 1),
            'duplicate loaded keys': reload.replace(
                '[skse:ev] loaded_keys 62,60,61,64\n',
                '[skse:ev] loaded_keys 62,60,61,64\n'
                '[skse:ev] loaded_keys 62,60,61,64\n', 1),
            'contradictory loaded keys': reload.replace(
                '[skse:ev] loaded_keys 62,60,61,64\n',
                '[skse:ev] loaded_keys 62,60,61,64\n'
                '[skse:ev] loaded_keys 62,60,61,99\n', 1),
            'wrong save filename': reload_log(save='p5grpreal.macbeth-skse'),
        }
        for name, mutated in reload_mutations.items():
            reject_mutation(
                f'reload {name}', reload, mutated,
                lambda log: scenarios.verify('reload', log))

    def test_run_game_timeout_and_safe_paths(self):
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp)
            app = fake_app(base)
            root = base / 'root'
            root.mkdir()
            with mock.patch.object(harness.subprocess, 'run',
                                   side_effect=subprocess.TimeoutExpired(['Skyrim'], 1)):
                rc, text, log_path = harness.run_game(app, root, '100 quit\n', timeout=1)
            self.assertNotEqual(rc, 0)
            self.assertEqual(log_path, root / 'game.log')
            self.assertEqual((root / 'keys').read_text(), '100 quit\n')
            self.assertEqual(text, '')

            bad_root = base / 'badroot'
            bad_root.mkdir()
            with self.assertRaises(SystemExit):
                harness.run_game(app, bad_root, 'x', key_name='../escape')
            self.assertFalse((base / 'escape').exists())
            with self.assertRaises(SystemExit):
                harness.run_game(app, bad_root, 'x', log_name='../escape.log')
            self.assertFalse((bad_root / 'keys').exists())
            self.assertFalse((base / 'escape.log').exists())

    def _run_main(self, argv, log):
        out = io.StringIO()
        with mock.patch.object(sys, 'argv', ['skse_qa_harness.py'] + argv), \
                mock.patch.object(harness, 'run_game', return_value=(0, log, Path('/tmp/game.log'))), \
                contextlib.redirect_stdout(out):
            code = 0
            try:
                harness.main()
            except SystemExit as exc:
                code = exc.code if isinstance(exc.code, int) else 1
        return code, out.getvalue()

    def test_cli_script_and_probe_are_capture_only_without_expectations(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp) / 'root'
            root.mkdir()
            keys = Path(tmp) / 'input.keys'
            keys.write_text('100 quit\n')
            code, out = self._run_main(['script', '--root', str(root), '--keys-file', str(keys)],
                                       VALID_LOG)
            self.assertEqual(code, 2)
            self.assertIn('CAPTURE ONLY', out)
            self.assertNotIn('PASS', out)
            code, out = self._run_main(['probe', '--root', str(root)], VALID_LOG)
            self.assertEqual(code, 2)
            self.assertIn('CAPTURE ONLY', out)
            self.assertNotIn('PASS', out)

    def test_cli_expect_and_expect_remap_validate_pass(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp) / 'root'
            root.mkdir()
            keys = Path(tmp) / 'input.keys'
            keys.write_text('100 quit\n')
            base = ['script', '--root', str(root), '--keys-file', str(keys)]
            code, out = self._run_main(base + ['--expect', '[input] script quit'], VALID_LOG)
            self.assertEqual(code, 0)
            self.assertIn('PASS', out)
            code, out = self._run_main(base + ['--expect', '[INPUT] SCRIPT QUIT'], VALID_LOG)
            self.assertEqual(code, 1)
            code, out = self._run_main(base + ['--expect-remap'], VALID_LOG + VALID_REMAP)
            self.assertEqual(code, 0)
            self.assertIn('PASS', out)
            code, out = self._run_main(base + ['--expect-remap'], VALID_LOG)
            self.assertEqual(code, 1)

    def test_cli_vanilla_requires_fresh_nonempty_quicksave_without_sidecars(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp) / 'root'
            saves = root / 'user/My Games/Skyrim/Saves'
            saves.mkdir(parents=True)
            vanilla_log = '[input] script quit at frame 10\n'

            def fresh_run(*args, **kwargs):
                (saves / 'quicksave.ess').write_bytes(b'new save')
                return 0, vanilla_log, root / 'game.log'

            with mock.patch.object(harness, 'run_game', side_effect=fresh_run), \
                    mock.patch.object(sys, 'argv', ['skse_qa_harness.py', 'vanilla-off',
                                                    '--root', str(root)]), \
                    contextlib.redirect_stdout(io.StringIO()):
                harness.main()  # Fresh nonempty save passes.

            (saves / 'quicksave.ess').write_bytes(b'old save')
            with mock.patch.object(harness, 'run_game',
                                   return_value=(0, vanilla_log, root / 'game.log')), \
                    mock.patch.object(sys, 'argv', ['skse_qa_harness.py', 'vanilla-off',
                                                    '--root', str(root)]), \
                    contextlib.redirect_stdout(io.StringIO()):
                with self.assertRaises(SystemExit) as exc:
                    harness.main()
                self.assertEqual(exc.exception.code, 1)  # Stale save fails.

            def sidecar_run(*args, **kwargs):
                (saves / 'quicksave.ess').write_bytes(b'new save')
                (saves / 'quicksave.macbeth-skse').write_bytes(b'x')
                return 0, vanilla_log, root / 'game.log'

            with mock.patch.object(harness, 'run_game', side_effect=sidecar_run), \
                    mock.patch.object(sys, 'argv', ['skse_qa_harness.py', 'vanilla-off',
                                                    '--root', str(root)]), \
                    contextlib.redirect_stdout(io.StringIO()):
                with self.assertRaises(SystemExit) as exc:
                    harness.main()
                self.assertEqual(exc.exception.code, 1)


    def test_missing_negative_mutations(self):
        def shield_state(i, *, count=None, favorited=None, equipped=None,
                         hands=None, left_id=None):
            count = int(i >= 3) if count is None else count
            favorited = int(i >= 5) if favorited is None else favorited
            equipped = int(i == 6) if equipped is None else equipped
            hands = ((0x12eb6, 0) if i == 6 else (0x1359d, 0x1359d)) if hands is None else hands
            left_id = (-9001 if i == 6 else 0) if left_id is None else left_id
            return (state_line(gold=i, left=f'{hands[0]:08x}', right=f'{hands[1]:08x}',
                               left_id=left_id, right_id=0) +
                    item_line('00012eb6', count, favorited=favorited, equipped=equipped))

        def missing_log(*, group_str='-9001', include_group=True,
                        state_overrides=None):
            state_overrides = state_overrides or {}
            def st(i):
                return shield_state(i, **state_overrides.get(i, {}))
            k59 = '[skse:ev] key 59 down\n'
            k60 = '[skse:ev] key 60 down\n'
            group = (f'[skse:group] SKIFM_groupAdd group=0 formId=00012eb6 '
                     f'str={group_str}\n') if include_group else ''
            return (VALID_LOG + st(0) + k59 + st(1) + k60 + st(2) + st(3) +
                    k59 + st(4) + st(5) + group + k59 + st(6) + k60 + st(7))

        good = missing_log()
        scenarios.verify('missing', good)

        wrong_id = missing_log(group_str='-9002')
        with self.assertRaises(ValueError):
            scenarios.verify('missing', wrong_id)

        no_reassign = missing_log(include_group=False)
        with self.assertRaises(ValueError):
            scenarios.verify('missing', no_reassign)

        stale_equipped = missing_log(state_overrides={6: {'equipped': 0}})
        with self.assertRaises(ValueError):
            scenarios.verify('missing', stale_equipped)

        stale_count = missing_log(state_overrides={3: {'count': 0}})
        with self.assertRaises(ValueError):
            scenarios.verify('missing', stale_count)

        first_swap = (good.replace(
            shield_state(0) + '[skse:ev] key 59 down\n' + shield_state(1) +
            '[skse:ev] key 60 down\n' + shield_state(2),
            shield_state(0) + '[skse:ev] key 60 down\n' + shield_state(1) +
            '[skse:ev] key 59 down\n' + shield_state(2)))
        with self.assertRaises(ValueError):
            scenarios.verify('missing', first_swap)

        trailing_swap = (good.replace(
            '[skse:group] SKIFM_groupAdd group=0 formId=00012eb6 str=-9001\n' +
            '[skse:ev] key 59 down\n' + shield_state(6) +
            '[skse:ev] key 60 down\n' + shield_state(7),
            '[skse:group] SKIFM_groupAdd group=0 formId=00012eb6 str=-9001\n' +
            '[skse:ev] key 60 down\n' + shield_state(6) +
            '[skse:ev] key 59 down\n' + shield_state(7)))
        self.assertNotEqual(trailing_swap, good)
        with self.assertRaises(ValueError):
            scenarios.verify('missing', trailing_swap)

    def test_dik_y_and_output_dimensions(self):
        self.assertEqual(harness.DIK['y'], 0x15)
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp)
            app = fake_app(base)
            root = base / 'root'
            root.mkdir()
            env = harness.build_env(app, root, width=1280, height=720)
            self.assertEqual(env['SKYRIM_OUTPUT_WIDTH'], '1280')
            self.assertEqual(env['SKYRIM_OUTPUT_HEIGHT'], '720')
            with self.assertRaises(ValueError):
                harness.build_env(app, root, width=0)
            with self.assertRaises(ValueError):
                harness.build_env(app, root, height=-1)
            with self.assertRaises(ValueError):
                harness.run_game(app, root, '100 quit\n', width=0)

    def test_cli_rejects_empty_and_whitespace_expect_markers(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp) / 'root'
            root.mkdir()
            keys = Path(tmp) / 'input.keys'
            keys.write_text('100 quit\n')
            base = ['script', '--root', str(root), '--keys-file', str(keys)]
            code, out = self._run_main(base + ['--expect', ''], VALID_LOG)
            self.assertEqual(code, 1)
            code, out = self._run_main(base + ['--expect', '   '], VALID_LOG)
            self.assertEqual(code, 1)
            code, out = self._run_main(
                base + ['--expect', '[input] script quit', '--expect', ' '], VALID_LOG)
            self.assertEqual(code, 1)

    def test_cli_passes_dimensions_to_run_game(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp) / 'root'
            root.mkdir()
            keys = Path(tmp) / 'input.keys'
            keys.write_text('100 quit\n')
            out = io.StringIO()
            with mock.patch.object(
                    sys, 'argv',
                    ['skse_qa_harness.py', 'script', '--root', str(root),
                     '--keys-file', str(keys), '--width', '800', '--height', '600',
                     '--expect', '[input] script quit']), \
                    mock.patch.object(harness, 'run_game',
                                      return_value=(0, VALID_LOG, root / 'game.log')) as run, \
                    contextlib.redirect_stdout(out):
                harness.main()
            self.assertEqual(run.call_args.kwargs['width'], 800)
            self.assertEqual(run.call_args.kwargs['height'], 600)

    def _smoke_saves(self, base):
        saves = base / 'Saves'
        saves.mkdir(parents=True)
        (saves / 'quicksave.ess').write_bytes(b'new quicksave data')
        (saves / 'quicksave.macbeth-skse').write_bytes(b'new sidecar data')
        return saves

    def test_check_smoke_accepts_positive_and_fresh_identities(self):
        with tempfile.TemporaryDirectory() as tmp:
            saves = Path(tmp) / 'Saves'
            saves.mkdir()
            (saves / 'quicksave.ess').write_bytes(b'old')
            (saves / 'quicksave.macbeth-skse').write_bytes(b'old')
            pre_ess = harness._file_identity(saves / 'quicksave.ess')
            pre_side = harness._file_identity(saves / 'quicksave.macbeth-skse')
            (saves / 'quicksave.ess').write_bytes(b'new quicksave data')
            (saves / 'quicksave.macbeth-skse').write_bytes(b'new sidecar data')
            self.assertEqual([], harness.check_smoke(
                smoke_log_text(), saves, pre_quicksave=pre_ess, pre_sidecar=pre_side))

    def test_check_smoke_rejects_missing_ordered_markers_and_saves(self):
        with tempfile.TemporaryDirectory() as tmp:
            saves = self._smoke_saves(Path(tmp))
            log = smoke_log_text()
            missing_journal_close = log.replace(
                '[skse:ev] menu Journal Menu close\n', '')
            issues = harness.check_smoke(missing_journal_close, saves)
            self.assertTrue(any('Journal Menu' in i for i in issues))
            missing_inventory_close = log.replace(
                '[skse:ev] menu InventoryMenu close\n', '')
            issues = harness.check_smoke(missing_inventory_close, saves)
            self.assertTrue(any('InventoryMenu' in i for i in issues))
            no_focus = log.replace('[skse:gfx]   AllowTextInput   b=1\n', '')
            issues = harness.check_smoke(no_focus, saves)
            self.assertTrue(any('AllowTextInput' in i for i in issues))
            reordered = log.replace(
                '[skse:gfx]   AllowTextInput   b=1\n'
                '[skse:gfx] AllowTextInput b = 0\n',
                '[skse:gfx] AllowTextInput b = 0\n'
                '[skse:gfx]   AllowTextInput   b=1\n')
            issues = harness.check_smoke(reordered, saves)
            self.assertTrue(any('AllowTextInput' in i for i in issues))
            no_widget = log.replace(
                'widget.initCommit argc=1 fn=1 ok=1',
                'widget.initCommit argc=1 fn=1 ok=0')
            issues = harness.check_smoke(no_widget, saves)
            self.assertTrue(any('widget.initCommit' in i for i in issues))
            empty = log.replace('238 translations', '0 translations')
            self.assertTrue(any('ENGLISH' in i for i in harness.check_smoke(empty, saves)))
            no_extend = log.replace('ExtendData  b=1', 'ExtendData  b=0')
            issues = harness.check_smoke(no_extend, saves)
            self.assertTrue(any('ExtendData' in i for i in issues))
            (saves / 'quicksave.ess').unlink()
            issues = harness.check_smoke(log, saves)
            self.assertTrue(any('quicksave.ess' in i for i in issues))

    def test_check_smoke_rejects_stale_save_and_sidecar(self):
        with tempfile.TemporaryDirectory() as tmp:
            saves = self._smoke_saves(Path(tmp))
            pre_ess = harness._file_identity(saves / 'quicksave.ess')
            pre_side = harness._file_identity(saves / 'quicksave.macbeth-skse')
            issues = harness.check_smoke(
                smoke_log_text(), saves, pre_quicksave=pre_ess)
            self.assertTrue(any('stale' in i and 'quicksave.ess' in i for i in issues))
            issues = harness.check_smoke(
                smoke_log_text(), saves, pre_sidecar=pre_side)
            self.assertTrue(any('stale' in i and 'quicksave.macbeth-skse' in i
                                for i in issues))

    def test_merchant_native_sales_cancel_and_evidence(self):
        log759 = merchant_log_text(vendor_before=759)
        scenarios.verify('merchant', log759)
        log762 = merchant_log_text(vendor_before=762)
        scenarios.verify('merchant', log762)
        scenarios.verify('merchant', merchant_log_text(
            vendor_before=759, include_cancel=False))

        for bad_gold in ('796', '790'):
            with self.subTest(bad_gold=bad_gold), self.assertRaises(ValueError):
                scenarios.verify('merchant', merchant_log_text(
                    gold_b=bad_gold, vendor_before=759))
        for bad_trace in (dict(vendor_before=759, after_player=796),
                          dict(vendor_before=759, after_player=790),
                          dict(vendor_before=759, after_vendor=1),
                          dict(vendor_before=759, second_vendor='Other'),
                          dict(vendor_before=759, post_vendor='Other'),
                          dict(vendor_before=759, post_cancel_vendor=758),
                          dict(vendor_before=759, post_cancel_player=35)):
            with self.subTest(bad_trace=bad_trace), self.assertRaises(ValueError):
                scenarios.verify('merchant', merchant_log_text(**bad_trace))

        bare_events = (
            '[skse:ev] menu Dialogue Menu open\n'
            '[skse:ev] menu BarterMenu open\n'
            '[skse:gfx] AllowTextInput  b=1\n'
            '[skse:gfx] AllowTextInput  b=0\n'
            '[skse:ev] menu BarterMenu close\n'
            '[skse:ev] menu Dialogue Menu close\n'
        )
        bare = merchant_log_text(events=bare_events, gold_b='796')
        with self.assertRaises(ValueError):
            scenarios.verify('merchant', bare)

        evidence = {
            'vendor': "Belethor's Gold", 'offered': 1600,
            'vendor_gold_before': 759, 'vendor_gold_after': 0,
            'cap_dialog': True, 'accepted': True,
            'item_form': 0x1396b, 'qty': 1,
        }
        bare793 = merchant_log_text(events=bare_events, gold_b='793')
        scenarios.verify('merchant', bare793, vendor_evidence=evidence)
        with self.assertRaises(ValueError):
            scenarios.verify('merchant', merchant_log_text(
                events=bare_events, gold_b='796'), vendor_evidence=evidence)

        bad_evidence = [
            {'vendor': ''}, {'offered': 0}, {'vendor_gold_before': -1},
            {'vendor_gold_after': -1}, {'cap_dialog': False},
            {'accepted': False}, {'item_form': 0x1396c}, {'qty': 2},
            {'vendor_after': 'Someone Else'}, {'player_gold_before': 99},
            {'canceled_unchanged': False},
        ]
        for change in bad_evidence:
            mutated = dict(evidence)
            mutated.update(change)
            with self.subTest(change=change), self.assertRaises(ValueError):
                scenarios.verify('merchant', bare793, vendor_evidence=mutated)
        with self.assertRaises(ValueError):
            scenarios.verify('merchant', merchant_log_text(
                vendor_before=759, gold_a=35, player_before=34))

        bad_armor = merchant_log_text(vendor_before=759, armor_b='1')
        with self.assertRaises(ValueError):
            scenarios.verify('merchant', bad_armor)
        missing_close = log759.replace('[skse:ev] menu BarterMenu close\n', '')
        with self.assertRaises(ValueError):
            scenarios.verify('merchant', missing_close)
        reordered = merchant_log_text(events=(
            '[skse:ev] menu Dialogue Menu open\n'
            '[skse:ev] menu BarterMenu open\n'
            '[skse:gfx] AllowTextInput  b=0\n'
            '[skse:gfx] AllowTextInput  b=1\n'
            '[skse:ev] menu BarterMenu close\n'
            '[skse:ev] menu Dialogue Menu close\n'))
        with self.assertRaises(ValueError):
            scenarios.verify('merchant', reordered)
        parsed = scenarios.parse_barter_traces(native_merchant_events(vendor_before=759))
        self.assertGreaterEqual(len(parsed), 4)
        self.assertEqual(parsed[0]['formId'], 0x1396b)
        self.assertEqual(parsed[0]['vendorGold'], 759)
        self.assertEqual(parsed[0]['playerGold'], 34)
        self.assertEqual(parsed[-1]['vendorGold'], 0)
        self.assertEqual(parsed[-1]['playerGold'], 793)
        self.assertIn('Transaction value: 1600 gold.',
                      next(e['confirm'] for e in parsed if e['confirm']))

    def test_finding_12_merchant_offered_price_consistency(self):
        first = merchant_log_text(
            vendor_before=758, offered=1600, gold_a=34,
            player_before=34, gold_b=792)
        second = merchant_log_text(
            vendor_before=850, offered=1250, gold_a=100,
            player_before=100, gold_b=950)
        scenarios.verify('merchant', first, require_cancel=True)
        scenarios.verify('merchant', second, require_cancel=True)

        def reject_mutation(name, original, mutated):
            with self.subTest(name=name):
                self.assertNotEqual(original, mutated)
                with self.assertRaises(ValueError):
                    scenarios.verify('merchant', mutated, require_cancel=True)

        all_offers_changed = first.replace('offered=1600', 'offered=200')
        reject_mutation(
            'offered price contradicts cap dialog',
            first, all_offers_changed)

        preselection_only = first.replace('offered=1600', 'offered=200', 1)
        reject_mutation(
            'pre-selection offered price near-miss',
            first, preselection_only)

        lines = first.splitlines(keepends=True)
        cap_events = [
            index for index, line in enumerate(lines)
            if 'confirm="Transaction value: 1600 gold.' in line
        ]
        self.assertEqual(len(cap_events), 2)
        reopened_cap_only = list(lines)
        reopened_cap_only[cap_events[1]] = reopened_cap_only[
            cap_events[1]].replace('offered=1600', 'offered=200', 1)
        reopened_cap_only = ''.join(reopened_cap_only)
        reject_mutation(
            'reopened-cap offered price near-miss',
            first, reopened_cap_only)

        placeholder_offer = first.replace(
            'formId=0001396b count=1 offered=1600',
            'formId=0001396b count=1 offered=-1', 1)
        reject_mutation(
            'selected item placeholder offer', first, placeholder_offer)

        empty_vendor = first.replace('vendor="Belethors"', 'vendor=""')
        reject_mutation('empty vendor name', first, empty_vendor)

        wrong_quantity = first.replace(
            'formId=0001396b count=1 offered=1600',
            'formId=0001396b count=2 offered=1600', 1)
        reject_mutation('selected item quantity', first, wrong_quantity)

    def test_combinations_exact_groups_equipment_and_instances(self):
        scenarios.verify('combinations', combinations_log_text())
        scenarios.verify('combinations', combinations_log_text([
            ('0', '0001cf2b'), ('0', '000877d5'),
            ('1', '0001397d'), ('1', '00013985'),
            ('2', '00012eb7'), ('2', '0001397e'),
        ]))
        negatives = {
            'wrong member': combinations_log_text([
                ('0', '0001cf2b'), ('0', '00012eb6'),
                ('1', '00013985'), ('1', '0001397d'),
                ('2', '0001397e'), ('2', '00012eb7'),
            ]),
            'arrow': combinations_log_text(arrow='steel'),
            'no-op F3': combinations_log_text(f3_noop=True),
            'swapped hands': combinations_log_text(f3_swapped=True),
            'wrong instance': combinations_log_text(
                f3_ids=(-47449809, -276674196)),
            'wrong sign instance': combinations_log_text(
                f3_ids=(-47449809, 276674195)),
            'zero instance': combinations_log_text(f3_ids=(-47449809, 0)),
            'inactive ring': combinations_log_text(ring_worn=False),
            'duplicate': combinations_log_text([
                ('0', '000877d5'), ('0', '0001cf2b'), ('0', '0001cf2b'),
                ('1', '00013985'), ('1', '0001397d'),
                ('2', '0001397e'), ('2', '00012eb7'),
            ]),
            'missing key': combinations_log_text(keys=('59', '60')),
        }
        for name, log in negatives.items():
            with self.subTest(name=name), self.assertRaises(ValueError):
                scenarios.verify('combinations', log)

    def test_spells_require_changed_baseline_and_removal(self):
        scenarios.verify('spells', spells_log_text())
        with self.assertRaises(ValueError):
            scenarios.verify('spells', spells_log_text(baseline=False))
        with self.assertRaises(ValueError):
            scenarios.verify('spells', spells_log_text(removal=False))
        with self.assertRaises(ValueError):
            scenarios.verify('spells', spells_log_text(reequip=True))

    def test_hud_requires_decreasing_positive_duration_effects(self):
        positive = hud_log_text([
            effect_block(30, 0),
            effect_block(30, 10),
            '[skse:state:eff] count=0\n',
        ])
        scenarios.verify('hud', positive)
        permanent = hud_log_text([
            effect_block(0, 0),
            effect_block(0, 0),
            '[skse:state:eff] count=0\n',
        ])
        with self.assertRaises(ValueError):
            scenarios.verify('hud', permanent)
        nondecreasing = hud_log_text([
            effect_block(30, 0),
            effect_block(30, 0),
            '[skse:state:eff] count=0\n',
        ])
        with self.assertRaises(ValueError):
            scenarios.verify('hud', nondecreasing)
        still_active = hud_log_text([
            effect_block(30, 0),
            effect_block(30, 10),
            effect_block(30, 20),
        ])
        with self.assertRaises(ValueError):
            scenarios.verify('hud', still_active)

    def test_behavior_requires_focused_input(self):
        scenarios.verify('behavior', behavior_log_text())
        with self.assertRaises(ValueError):
            scenarios.verify('behavior', behavior_log_text(allow_text=False))

    def test_enchanted_requires_matching_instance_and_group(self):
        scenarios.verify('enchanted', enchanted_log_text())
        for gid in (-246514025, -99999):
            with self.subTest(gid=gid):
                scenarios.verify('enchanted', enchanted_log_text(gid=gid))
        negatives = {
            'stored id': enchanted_log_text(stored_id='-124'),
            'equipped id': enchanted_log_text(equipped_id='-124'),
            'wrong group': enchanted_log_text(group='1'),
            'wrong base': enchanted_log_text(base_form='00012eb8'),
            'str mismatch': enchanted_log_text(group_str='12345'),
            'noop vm': enchanted_log_text(vm_call='Actor.NoOp'),
            'early key': enchanted_log_text(pre_key=True),
            'pre-equipped hand': enchanted_log_text(pre_right='00012eb7'),
            'pre-equipped item': enchanted_log_text(pre_equipped=1),
            'wrong hand': enchanted_log_text(
                post_left='00012eb7', post_right='00000000'),
            'wrong instance a1': enchanted_log_text(fav_a1=12345),
            'later key': enchanted_log_text(
                extra_after='[skse:ev] key 60 down\n'),
            'wrong favorite form': enchanted_log_text(fav_form='12eb6'),
        }
        for name, bad in negatives.items():
            with self.subTest(name=name), self.assertRaises(ValueError):
                scenarios.verify('enchanted', bad)



class ExtendedTests(unittest.TestCase):
    def test_missing_freshness_and_stale_manual_save(self):
        with tempfile.TemporaryDirectory() as d:
            pair = extended.pair(Path(d), 'same')
            for p in pair:
                p.write_bytes(b'old')
            old = extended.identities(pair)
            pair[0].write_bytes(b'updated')
            with self.assertRaises(ValueError):
                extended.check_fresh(old)
            pair[1].write_bytes(b'updated')
            extended.check_fresh(old)
            pair[0].unlink()
            with self.assertRaises(ValueError):
                extended.check_fresh(old)

    def test_profiles_case_and_load_order(self):
        folder = Path('/mock/ProfA/Saves')
        def load(name):
            return (f'[skse] loading registrations {folder}/{name}.macbeth-skse\n'
                    '[skse:ev] loaded menus=16 keys=4 controls=0 mods=27\n' +
                    '[skse:ev] loaded_keys 59,60,61,62\n' +
                    state_line(tag='load'))
        good = load('slotA') + load('slotb') + load('slota')
        order = ['slota', 'slotb', 'slota']
        extended.check_loads(good, folder, order)
        for bad in (good.replace('ProfA', 'ProfB'), good.replace('slotb', 'slota'),
                    good.replace('loaded menus=', 'ignored menus='), good + load('slotb')):
            with self.assertRaises(ValueError):
                extended.check_loads(bad, folder, order)

    def test_check_loads_counts_keys_and_profiles(self):
        folder = Path('/mock/ProfA/Saves')
        def load(name, counts, keys_line=None):
            text = (f'[skse] loading registrations {folder}/{name}.macbeth-skse\n'
                    f'[skse:ev] loaded menus={counts[0]} keys={counts[1]} '
                    f'controls={counts[2]} mods={counts[3]}\n')
            if keys_line is not None:
                text += f'[skse:ev] loaded_keys {keys_line}\n'
            return text + state_line(tag='load')
        keys = '59,60,61,64'
        counts_a = (15, 4, 0, 27)
        counts_b = (16, 4, 0, 27)
        log = (load('slota', counts_a, keys) +
               load('slotb', counts_b, keys) +
               load('slota', counts_a, keys))
        names = ['slota', 'slotb', 'slota']
        key_set = [59, 60, 61, 64]
        extended.check_loads(
            log, folder, names,
            expected_counts=[counts_a, counts_b, counts_a],
            expected_keys=[key_set, key_set, key_set])
        extended.check_loads(log, folder, names, expected_counts=None)
        single = load('slota', counts_a, keys)
        extended.check_loads(single, folder, ['slota'],
                             expected_counts=counts_a, expected_keys=key_set)
        negatives = {
            'zero menus': load('slota', (0, 4, 0, 27), keys),
            'zero keys': load('slota', (15, 0, 0, 27), 'none'),
            'zero mods': load('slota', (15, 4, 0, 0), keys),
            'duplicate keys': load('slota', counts_a, '59,59,60,61'),
            'foreign key': load('slota', counts_a, '59,60,61,99'),
            'wrong count': load('slota', counts_b, keys),
        }
        for name, bad in negatives.items():
            with self.subTest(name=name), self.assertRaises(ValueError):
                extended.check_loads(
                    bad, folder, ['slota'],
                    expected_counts=counts_a, expected_keys=key_set)
        with self.subTest(name='swapped profile counts'):
            with self.assertRaises(ValueError):
                extended.check_loads(
                    log, folder, names,
                    expected_counts=[counts_b, counts_a, counts_a])

    def test_enchanting_suppression_is_mandatory(self):
        log = (state_line() + item_line('00012eb7', 3) + item_line('00049bb8', 1) +
               item_line('0002e4ff', 2) +
               '[skse:group] SKIFM_groupAdd group=0 formId=00012eb7 str=-44\n'
               '[skse:ev] menu Crafting Menu open\n[skse:ev] key 59 down\n'
               '[skse:ev] key 59 skipped handle=ffff0500082a crafting\n'
               '[skse:ev] menu Crafting Menu close\n' +
               state_line() + item_line('00012eb7', 3, enchanted=1, renamed=1) +
               item_line('0002e4ff', 1) +
               '[skse:instance] formId=00012eb7 itemId=-88 equipped=0\n'
               '[skse:ev] key 59 down\n[skse:vm] Actor.EquipItemById\n' +
               state_line(right='00012eb7', right_id=-44))
        self.assertEqual(extended.check_enchant(log), '-88')
        for bad in (log.replace('key 59 skipped', 'key 60 skipped'),
                    log.replace('crafting\n', 'crafting\n[skse:vm] Actor.EquipItemById\n'),
                    log.replace('itemId=-88', 'itemId=-44'),
                    log.replace('Actor.EquipItemById', 'Actor.GetWornForm')):
            with self.assertRaises(ValueError):
                extended.check_enchant(bad)


    def test_tempered_group_validator_positive_and_negatives(self):
        sword_gid = -47449809
        armor_gid = 1597534682
        plain_sword_id = 111111111
        plain_armor_id = -222222222

        def hex32(value):
            return f'{value & 0xffffffff:x}'

        def inst_line(form_id, item_id, *, equipped=0, worn=0, worn_left=0,
                      tempered=1, enchanted=0, name=''):
            return (f'[skse:instance] formId={form_id} itemId={item_id} '
                    f'equipped={equipped} worn={worn} wornLeft={worn_left} '
                    f'tempered={tempered} enchanted={enchanted} name="{name}"\n')

        def plain_line(form_id, item_id, count=1, *, equipped=0, worn=0,
                       worn_left=0, name=''):
            return (f'[skse:instance:plain] formId={form_id} itemId={item_id} '
                    f'count={count} equipped={equipped} worn={worn} '
                    f'wornLeft={worn_left} name="{name}"\n')

        def snap(*, left='00000000', right='00000000', left_id=0, right_id=0,
                 body=''):
            return state_line(left=left, right=right, left_id=left_id,
                              right_id=right_id) + body

        baseline = snap(body=(
            item_line('00012eb7', 2) +
            item_line('00012e49', 2)))
        post_temper = snap(body=(
            item_line('00012eb7', 2, tempered=1) +
            item_line('00012e49', 2, tempered=1) +
            inst_line('00012eb7', sword_gid, name='Iron Sword (Fine)') +
            plain_line('00012eb7', plain_sword_id, name='Iron Sword') +
            inst_line('00012e49', armor_gid, name='Iron Armor (Fine)') +
            plain_line('00012e49', plain_armor_id, name='Iron Armor')))
        pre_snap = snap(left='0001359d', right='0001359d',
                        left_id=111, right_id=111, body=(
            item_line('00012eb7', 2, tempered=1) +
            item_line('00012e49', 2, tempered=1) +
            item_line('0001359d', 1, equipped=1, worn=1) +
            item_line('0003619e', 1, equipped=1, worn=1) +
            inst_line('00012eb7', sword_gid, name='Iron Sword (Fine)') +
            plain_line('00012eb7', plain_sword_id, name='Iron Sword') +
            inst_line('00012e49', armor_gid, name='Iron Armor (Fine)') +
            plain_line('00012e49', plain_armor_id, name='Iron Armor')))
        calls = (
            '[skse:vm] Actor.EquipItemById\n'
            f'[skse:fav] EquipItemById self=423a5840 form=65aaaf00 '
            f'formId=12eb7 a1={hex32(sword_gid)} res=0\n'
            '[skse:vm] Actor.EquipItemById\n'
            f'[skse:fav] EquipItemById self=423a5840 form=65aabe00 '
            f'formId=12e49 a1={hex32(armor_gid)} res=0\n')
        post_snap = snap(left='00000000', right='00012eb7',
                         left_id=0, right_id=sword_gid, body=(
            item_line('00012eb7', 2, equipped=1, worn=1, worn_left=0, tempered=1) +
            item_line('00012e49', 2, equipped=1, worn=1, tempered=1) +
            item_line('0001359d', 1) +
            item_line('0003619e', 1) +
            inst_line('00012eb7', sword_gid, equipped=1, worn=1,
                      name='Iron Sword (Fine)') +
            plain_line('00012eb7', plain_sword_id, name='Iron Sword') +
            inst_line('00012e49', armor_gid, equipped=1, worn=1,
                      name='Iron Armor (Fine)') +
            plain_line('00012e49', plain_armor_id, name='Iron Armor')))
        away_snap = snap(left='0001359d', right='0001359d',
                         left_id=111, right_id=111, body=(
            item_line('00012eb7', 2, tempered=1) +
            item_line('00012e49', 2, tempered=1) +
            item_line('0001359d', 1, equipped=1, worn=1) +
            item_line('0003619e', 1, equipped=1, worn=1) +
            inst_line('00012eb7', sword_gid, name='Iron Sword (Fine)') +
            plain_line('00012eb7', plain_sword_id, name='Iron Sword') +
            inst_line('00012e49', armor_gid, name='Iron Armor (Fine)') +
            plain_line('00012e49', plain_armor_id, name='Iron Armor')))
        sword_add = (f'[skse:group] SKIFM_groupAdd group=0 '
                     f'formId=00012eb7 str={sword_gid}\n')
        armor_add = (f'[skse:group] SKIFM_groupAdd group=0 '
                     f'formId=00012e49 str={armor_gid}\n')
        log1 = (VALID_LOG + baseline +
                '[skse:ev] menu Crafting Menu open\n'
                '[skse:ev] menu Crafting Menu close\n'
                '[skse:ev] menu Crafting Menu open\n'
                '[skse:ev] menu Crafting Menu close\n' +
                post_temper + sword_add + armor_add + pre_snap +
                '[skse:ev] key 59 down\n' + calls + post_snap +
                '[skse:ev] key 59 up\n' + away_snap)
        pre_snap2 = away_snap
        post_snap2 = post_snap
        loaded = (
            '[skse] loading registrations '
            f'{{saves}}/temperedgrp.macbeth-skse\n'
            '[skse:ev] loaded menus=16 keys=4 controls=0 mods=27\n'
            '[skse:ev] loaded_keys 59,60,61,64\n' +
            state_line(tag='load'))
        with tempfile.TemporaryDirectory() as d:
            saves = Path(d) / 'Saves'
            saves.mkdir()
            sidecar = saves / 'temperedgrp.macbeth-skse'
            for path in extended.pair(saves, 'temperedgrp'):
                path.write_bytes(b'old')
            before = extended.identities(extended.pair(saves, 'temperedgrp'))
            sidecar.write_bytes(sidecar_bytes())
            (saves / 'temperedgrp.ess').write_bytes(b'save data')
            log2 = (VALID_LOG + loaded.format(saves=saves) + pre_snap2 +
                    '[skse:ev] key 59 down\n' + calls + post_snap2 +
                    '[skse:ev] key 59 up\n')
            expected = {
                'sword_id': sword_gid,
                'armor_id': armor_gid,
                'plain_sword_id': plain_sword_id,
                'plain_armor_id': plain_armor_id,
            }
            self.assertEqual(
                extended.check_tempered_group(
                    log1, log2, saves, before_saves=before), expected)
            self.assertEqual(
                extended.check_tempered_group(log1, log2, saves), expected)
            parsed = harness.parse_sidecar(sidecar)
            self.assertEqual(
                extended.check_tempered_group(
                    log1, log2, saves, expected_counts=parsed['counts'],
                    expected_keys=parsed['key_codes']), expected)

            stale = extended.identities(extended.pair(saves, 'temperedgrp'))
            with self.subTest(name='stale save'), self.assertRaises(ValueError):
                extended.check_tempered_group(
                    log1, log2, saves, before_saves=stale)

            wrong_plain = log1.replace(
                f'formId=00012eb7 str={sword_gid}',
                f'formId=00012eb7 str={plain_sword_id}').replace(
                f'formId=12eb7 a1={hex32(sword_gid)}',
                f'formId=12eb7 a1={hex32(plain_sword_id)}').replace(
                f'rightId={sword_gid} ', f'rightId={plain_sword_id} ')
            plain_worn = post_snap.replace(
                f'[skse:instance] formId=00012e49 itemId={armor_gid} '
                'equipped=1 worn=1',
                f'[skse:instance] formId=00012e49 itemId={armor_gid} '
                'equipped=0 worn=1').replace(
                f'[skse:instance:plain] formId=00012e49 '
                f'itemId={plain_armor_id} count=1 equipped=0 worn=0',
                f'[skse:instance:plain] formId=00012e49 '
                f'itemId={plain_armor_id} count=1 equipped=1 worn=1')
            swapped = log1.replace(
                sword_add,
                f'[skse:group] SKIFM_groupAdd group=0 '
                f'formId=00012eb7 str={armor_gid}\n').replace(
                armor_add,
                f'[skse:group] SKIFM_groupAdd group=0 '
                f'formId=00012e49 str={sword_gid}\n')
            missing_assignment = log1.replace(armor_add, '', 1)
            no_equip = log1.replace(
                calls, '[skse:vm] Actor.NoOp\n[skse:vm] Actor.NoOp\n')
            later_equip = log1.replace(
                '[skse:ev] key 59 down\n' + calls,
                '[skse:ev] key 59 down\n[skse:ev] key 60 down\n' + calls, 1)
            wrong_reload_plain = log2.replace(
                f'formId=12eb7 a1={hex32(sword_gid)}',
                f'formId=12eb7 a1={hex32(plain_sword_id)}')
            wrong_reload_other = log2.replace(
                f'formId=12eb7 a1={hex32(sword_gid)}',
                f'formId=12eb7 a1={hex32(sword_gid + 1)}')
            duplicated = log2.replace(post_snap2, post_snap2.replace(
                '[skse:state:item] form=00012eb7 formId=00012eb7 count=2 ',
                '[skse:state:item] form=00012eb7 formId=00012eb7 count=3 '))
            same_names = log1.replace(
                'name="Iron Sword"', 'name="Iron Sword (Fine)"').replace(
                'name="Iron Armor"', 'name="Iron Armor (Fine)"')
            negatives = {
                'wrong plain-copy selection': (wrong_plain, log2),
                'wrong plain-copy armor worn': (log1.replace(post_snap, plain_worn), log2),
                'swapped ids': (swapped, log2),
                'missing assignment': (missing_assignment, log2),
                'no equip call': (no_equip, log2),
                'unrelated later equip': (later_equip, log2),
                'wrong post-reload plain id': (log1, wrong_reload_plain),
                'wrong post-reload other id': (log1, wrong_reload_other),
                'duplication after reload': (log1, duplicated),
                'identical plain and tempered names': (same_names, log2),
            }
            for name, (bad_log1, bad_log2) in negatives.items():
                with self.subTest(name=name), self.assertRaises(ValueError):
                    extended.check_tempered_group(bad_log1, bad_log2, saves)

    def test_restrictions_validator(self):
        def restrictions_log(*, armor_enchanted=0, key18=True, count='1'):
            fixture = (item_line('00012eb7', 1, enchanted=1, renamed=1) +
                       item_line('00049bb8', count) +
                       item_line('00012e49', count, enchanted=armor_enchanted) +
                       item_line('0002e4ff', count))
            events = ('[skse:ev] menu Crafting Menu open\n'
                      '[skse:ev] key 28 down\n' +
                      ('[skse:ev] key 18 down\n' if key18 else '') +
                      '[skse:ev] menu Crafting Menu close\n')
            state = state_line() + fixture
            return VALID_LOG + state + events + state

        good = restrictions_log()
        extended.check_restrictions(good)
        for bad in (restrictions_log(armor_enchanted=1),
                    restrictions_log(key18=False),
                    restrictions_log(count='2')):
            with self.assertRaises(ValueError):
                extended.check_restrictions(bad)

    def test_stolen_validator(self):
        def stolen_log(before, after, *, allow=True, close_container=True):
            events = ('[skse:ev] menu ContainerMenu open\n'
                      '[skse:ev] key 19 down\n' +
                      ('[skse:ev] menu ContainerMenu close\n' if close_container else '') +
                      '[skse:ev] menu InventoryMenu open\n' +
                      ('[skse:gfx]   AllowTextInput   b=1\n'
                       '[skse:gfx] AllowTextInput  b=0\n' if allow else '') +
                      '[skse:ev] menu InventoryMenu close\n')
            return (VALID_LOG + state_line() + item_line('0001397e', before) +
                    events + state_line() + item_line('0001397e', after))

        self.assertEqual(extended.check_stolen(stolen_log(0, 2)), (0, 2))
        for bad in (stolen_log(0, 0), stolen_log(1, 1),
                    stolen_log(0, 2, allow=False),
                    stolen_log(0, 2, close_container=False)):
            with self.assertRaises(ValueError):
                extended.check_stolen(bad)

    def test_icon_options_validator(self):
        with tempfile.TemporaryDirectory() as d:
            saves = Path(d)
            old_side = sidecar_bytes(key_codes=(59, 60, 61, 64))
            new_side = sidecar_bytes(
                menus=[(0x1000 + i, f'MenuLong{i}') for i in range(16)],
                key_codes=(59, 60, 61, 64))
            for path in extended.pair(saves, 'iconcheck'):
                path.write_bytes(old_side if path.suffix == '.macbeth-skse'
                                 else b'old save')
            before = extended.identities(extended.pair(saves, 'iconcheck'))
            for path in extended.pair(saves, 'iconcheck'):
                path.write_bytes(new_side if path.suffix == '.macbeth-skse'
                                 else b'new save')
            log1 = (VALID_LOG +
                    '[skse:ev] menu Journal Menu open\n'
                    '[skse:gfx] SendModEvent SKICP_menuSelected b=0\n'
                    '[skse:gfx] SendModEvent SKICP_menuAccepted b=0\n'
                    '[skse:gfx] SendModEvent SKICP_optionSelected b=0\n'
                    '[skse:ev] menu Journal Menu close\n'
                    '[skse:ev] menu InventoryMenu open\n'
                    '[skse:ev] menu InventoryMenu close\n')
            log2 = (VALID_LOG +
                    f'[skse] loading registrations {saves}/iconcheck.macbeth-skse\n'
                    '[skse:ev] loaded menus=16 keys=4 controls=0 mods=27\n'
                    '[skse:ev] loaded_keys 59,60,61,64\n' +
                    state_line(tag='load') +
                    '[skse:ev] menu Journal Menu open\n'
                    '[skse:ev] menu Journal Menu close\n'
                    '[skse:ev] menu InventoryMenu open\n'
                    '[skse:ev] menu InventoryMenu close\n')
            extended.check_icon_options(log1, log2, saves, before_saves=before)
            extended.check_icon_options(log1, log2, saves)
            bad_order = log1.replace(
                '[skse:gfx] SendModEvent SKICP_menuSelected b=0\n'
                '[skse:gfx] SendModEvent SKICP_menuAccepted b=0\n',
                '[skse:gfx] SendModEvent SKICP_menuAccepted b=0\n'
                '[skse:gfx] SendModEvent SKICP_menuSelected b=0\n')
            with self.assertRaises(ValueError):
                extended.check_icon_options(bad_order, log2, saves)
            no_close = log1.replace('[skse:ev] menu Journal Menu close\n', '')
            with self.assertRaises(ValueError):
                extended.check_icon_options(no_close, log2, saves)
            stale = extended.identities(extended.pair(saves, 'iconcheck'))
            with self.assertRaises(ValueError):
                extended.check_icon_options(log1, log2, saves, before_saves=stale)

    def test_omit_skyui_translation_and_fallback(self):
        def make_bsa(entries, *, magic=b'BSA\0', version=104, flags=27):
            folders = {}
            for folder, name, content in entries:
                folders.setdefault(folder, []).append((name, content))
            folder_items = list(folders.items())
            names_block = b''.join(
                name.encode('ascii') + b'\0'
                for _, items in folder_items for name, _ in items)
            dirs = len(folder_items)
            files = sum(len(items) for _, items in folder_items)
            start = 36
            folder_data_len = sum(
                1 + len(folder.encode('ascii')) + 1 + 16 * len(items)
                for folder, items in folder_items)
            content_base = 36 + 16 * dirs + folder_data_len + len(names_block)
            offsets = {}
            blob = b''
            for folder, items in folder_items:
                for name, content in items:
                    offsets[(folder, name)] = content_base + len(blob)
                    blob += content
            header = struct.pack('<4s8I', magic, version, start, flags,
                                 dirs, files, 0, len(names_block), 0)
            folder_records = b''
            name_offset = 36 + 16 * dirs
            for folder, items in folder_items:
                folder_records += struct.pack('<IIII', 0, 0, len(items), name_offset)
                name_offset += 1 + len(folder.encode('ascii')) + 1 + 16 * len(items)
            folder_data = b''
            for folder, items in folder_items:
                fb = folder.encode('ascii') + b'\0'
                folder_data += bytes([len(fb)]) + fb
                for name, content in items:
                    folder_data += struct.pack('<IIII', 0, 0, len(content),
                                               offsets[(folder, name)])
            return header + folder_records + folder_data + names_block + blob

        def fallback_log(*, english=False):
            return (VALID_LOG +
                    ('[skse] ENGLISH: 238 translations\n' if english else '') +
                    '[skse:gfx] ExtendData  b=1\n'
                    '[skse:ui] HUD widget.initCommit argc=1 fn=1 ok=1\n'
                    '[skse:ev] menu InventoryMenu open\n'
                    '[skse:ev] menu InventoryMenu close\n'
                    '[skse:ev] menu MagicMenu open\n'
                    '[skse:ev] menu MagicMenu close\n')

        with tempfile.TemporaryDirectory() as d:
            mod_dir = Path(d) / 'mods/mods/SkyUI'
            mod_dir.mkdir(parents=True)
            bsa_data = make_bsa([
                ('interface/translations', 'skyui_english.txt', b'translations'),
                ('interface', 'foo.swf', b'swf-data'),
            ])
            (mod_dir / 'SkyUI.bsa').write_bytes(bsa_data)
            backup = extended.omit_skyui_translation(mod_dir)
            self.assertEqual((mod_dir / 'interface/foo.swf').read_bytes(), b'swf-data')
            self.assertFalse((mod_dir / 'interface/translations/skyui_english.txt').exists())
            self.assertFalse((mod_dir / 'SkyUI.bsa').exists())
            self.assertEqual(backup, (mod_dir.parent.parent / 'original.bsa').resolve())
            self.assertEqual(backup.read_bytes(), bsa_data)

            log = fallback_log()
            extended.check_translation_fallback(log, mod_dir)
            with self.assertRaises(ValueError):
                extended.check_translation_fallback(fallback_log(english=True), mod_dir)
            with self.assertRaises(ValueError):
                extended.check_translation_fallback(
                    log.replace('[skse:ev] menu MagicMenu close\n', ''), mod_dir)

            english = mod_dir / 'interface/translations/skyui_english.txt'
            english.parent.mkdir(parents=True, exist_ok=True)
            english.write_bytes(b'x')
            with self.assertRaises(ValueError):
                extended.check_translation_fallback(log, mod_dir)
            english.unlink()

            (mod_dir / 'SkyUI.bsa').write_bytes(b'bsa')
            with self.assertRaises(ValueError):
                extended.check_translation_fallback(log, mod_dir)
            (mod_dir / 'SkyUI.bsa').unlink()

            for name, data in [
                ('bad header', make_bsa([('interface/translations',
                                          'skyui_english.txt', b'x')], version=103)),
                ('traversal', make_bsa([
                    ('interface/translations', 'skyui_english.txt', b'x'),
                    ('..', 'evil.txt', b'evil'),
                ])),
                ('missing english', make_bsa([('interface', 'foo.swf', b'swf-data')])),
            ]:
                with self.subTest(name=name):
                    case_dir = Path(d) / ('case-' + name.replace(' ', '-')) / 'mods/mods/SkyUI'
                    case_dir.mkdir(parents=True)
                    (case_dir / 'SkyUI.bsa').write_bytes(data)
                    with self.assertRaises(ValueError):
                        extended.omit_skyui_translation(case_dir)
            self.assertFalse((Path(d) / 'evil.txt').exists())


if __name__ == '__main__':
    unittest.main()
