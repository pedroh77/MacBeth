"""Synthetic checks for the seven-station SkyUI crafting QA module."""
from __future__ import annotations
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import skse_crafting_qa as qa
from skse_qa_harness import CHAR_TO_DIK


STATE = '[skse:state] tag=console gold=0 left=0 right=0 shout=0 leftId=0 rightId=0 leftFormId=00000000 rightFormId=00000000\n'
EFF0 = '[skse:state:eff] count=0\n'
OPEN = '[skse:ev] menu Crafting Menu open\n'
CLOSE = '[skse:ev] menu Crafting Menu close\n'
MBOX_OPEN = '[skse:ev] menu MessageBoxMenu open\n'
MBOX_CLOSE = '[skse:ev] menu MessageBoxMenu close\n'


def item(form_id, count, tempered=0, name=None):
    line = (
        f'[skse:state:item] form={form_id} formId={form_id} count={count} '
        f'worn=0 wornLeft=0 equipped=0 hotkey=0 favorited=0 enchanted=0 '
        f'tempered={tempered} renamed=0 gold=0 stackable=0'
    )
    if name is not None:
        line += f' name="{name}"'
    return line + '\n'


def snap(items, effects=()):
    text = STATE + EFF0
    for entry in items:
        form_id, count = entry[0], entry[1]
        tempered = entry[2] if len(entry) > 2 else 0
        name = entry[3] if len(entry) > 3 else None
        text += item(form_id, count, tempered, name)
    for effect in effects:
        text += effect
    return text


def key(code):
    return (f'[skse:ev] key {code} down\n'
            f'[skse:ev] key {code} up\n')


def ctrl(name):
    return (f'[skse:ev] control {name} down\n'
            f'[skse:ev] control {name} up\n')


def allow(value):
    return f'[skse:gfx] AllowTextInput  b={value}\n'


def interactions(station, *, term=None,
                 result_text=('Created Potion of Fortify Health  Discovered effects: '
                              'Fortify Health (Wheat) Fortify Health (Blue Mountain Flower) '
                              'Restore Health (Wheat) Restore Health (Blue Mountain Flower) '),
                 quit_text='Quit alchemy?'):
    cfg = qa.STATIONS[station]
    parts = []

    def k(code):
        parts.append(key(code))

    def c(name):
        parts.append(ctrl(name))

    def msg(text):
        if text is not None:
            parts.append(f'[skse:msgbox] text="{text}"\n')

    if station == 'alchemy':
        k(205)
        k(18)
        c('Accept')
        k(208)
        k(18)
        c('Accept')
        k(19)
        c('XButton')
        parts.append(MBOX_OPEN)
        msg(result_text)
        k(256)
        parts.append(MBOX_CLOSE)
        k(19)
        c('XButton')
        k(15)
        c('Cancel')
        parts.append(MBOX_OPEN)
        msg(quit_text)
        k(21)
        parts.append(MBOX_CLOSE)
    elif cfg['temper']:
        search = cfg['term'] if term is None else term
        k(57)
        parts.append(allow(1))
        for ch in search.lower():
            k(CHAR_TO_DIK[ch])
        k(28)
        parts.append(allow(0))
        k(208)
        k(18)
        c('Accept')
        k(19)
        c('XButton')
        parts.append(MBOX_OPEN)
        k(21)
        parts.append(MBOX_CLOSE)
        k(18)
        c('Accept')
        k(19)
        c('XButton')
        k(21)
        k(15)
        c('Cancel')
    else:
        search = cfg['term'] if term is None else term
        k(57)
        parts.append(allow(1))
        for ch in search.lower():
            k(CHAR_TO_DIK[ch])
        k(28)
        parts.append(allow(0))
        k(208)
        if cfg['cancel']:
            k(28)
            parts.append(MBOX_OPEN)
            k(49)
            parts.append(MBOX_CLOSE)
        for _ in range(cfg['crafts']):
            k(28)
            parts.append(MBOX_OPEN)
            k(21)
            parts.append(MBOX_CLOSE)
        k(28)
        k(21)
        k(15)
        c('Cancel')
    return ''.join(parts)


def make_log(station, before_items, after_items, *, trace=None, effects=(),
             menu=True, before_snap=None, after_snap=None):
    trace = interactions(station) if trace is None else trace
    before = snap(before_items, effects) if before_snap is None else before_snap
    after = snap(after_items, effects) if after_snap is None else after_snap
    window = (OPEN + trace + CLOSE) if menu else ''
    return before + window + after


POSITIVE_ITEMS = {
    'forge': ([('0005ace4', 2), ('000800e4', 2)], [('0001397e', 2)]),
    'grindstone': ([('0012eb7', 1), ('0005ace4', 1)],
                   [('0012eb7', 1, 1)]),
    'workbench': ([('0012e49', 1), ('0005ace4', 1)],
                  [('0012e49', 1, 1)]),
    'smelter': ([('00071cf3', 2)], [('0005ace4', 2)]),
    'tanning': ([('000db5d2', 2)], [('000800e4', 8)]),
    'cooking': ([('00064b41', 2), ('00034cdf', 2)], [('0300353d', 2)]),
    'alchemy': ([('00077e1c', 1), ('0004b0ba', 1)],
                [('ff000ce6', 1, 0, 'Potion of Fortify Health')]),
}


def positive_log(station, **kwargs):
    before, after = POSITIVE_ITEMS[station]
    return make_log(station, before, after, **kwargs)


class CraftingQATest(unittest.TestCase):
    def test_stations_keys_and_build_scripts(self):
        self.assertEqual(
            set(qa.STATIONS),
            {'forge', 'grindstone', 'workbench', 'smelter', 'tanning', 'cooking', 'alchemy'},
        )
        for station, cfg in qa.STATIONS.items():
            script = qa.build(station)
            self.assertTrue(script.startswith('160 waitsteady 3 9\n205 tap 28\n'))
            self.assertGreater(script.count('\n'), 50)
            self.assertIn('waitsteady', script)
            self.assertIn('dump', script)
            self.assertIn('mouse -180 -180', script)
            self.assertTrue(script.rstrip().endswith('quit'))
            if station == 'alchemy':
                self.assertIn('click 0', script)
                self.assertIn('mouse 174 324', script)
                self.assertIn('mouse -174 -324', script)
                self.assertEqual(script.count('click 0'), 1)
            else:
                self.assertIn('tap 208', script)
                self.assertGreaterEqual(script.count('tap 57'), 3)
        self.assertNotIn('click 0', qa.build('smelter'))
        self.assertIn('player.removeallitems', qa.STATIONS['forge']['setup'])
        self.assertIn('player.additem 5ace4 2', qa.STATIONS['forge']['setup'])
        self.assertIn('player.additem 800e4 2', qa.STATIONS['forge']['setup'])
        self.assertIn('tap 21', qa.build('forge'))
        self.assertIn('tap 49', qa.build('forge'))
        self.assertIn('player.additem 5ace4 1', qa.STATIONS['workbench']['setup'])
        self.assertEqual(qa.STATIONS['tanning']['outputs'], {'800e4': 8})
        self.assertEqual(qa.STATIONS['smelter']['outputs'], {'5ace4': 2})

    def test_all_stations_accept_realistic_positive_traces(self):
        for station in qa.STATIONS:
            with self.subTest(station=station):
                self.assertEqual([], qa.verify(station, positive_log(station)))

    def test_forge_missing_items_zero_accepted_with_output(self):
        log = make_log(
            'forge',
            [('0005ace4', 2), ('000800e4', 2)],
            [('0001397e', 2)],
        )
        self.assertEqual([], qa.verify('forge', log))

    def test_missing_items_zero_requires_initial_and_output(self):
        no_output = make_log(
            'forge',
            [('0005ace4', 2), ('000800e4', 2)],
            [],
        )
        self.assertTrue(qa.verify('forge', no_output))
        bad_initial = make_log(
            'forge',
            [('0005ace4', 1), ('000800e4', 2)],
            [('0001397e', 2)],
        )
        self.assertTrue(qa.verify('forge', bad_initial))
        wrong_initial_output = make_log(
            'forge',
            [('0005ace4', 2), ('000800e4', 2), ('0001397e', 1)],
            [('0001397e', 3)],
        )
        self.assertTrue(qa.verify('forge', wrong_initial_output))

    def test_menu_order_and_snapshot_presence(self):
        before, after = POSITIVE_ITEMS['forge']
        log = positive_log('forge')
        self.assertEqual([], qa.verify('forge', log))
        outside_events = snap(before) + OPEN + CLOSE + snap(after) + interactions('forge')
        self.assertTrue(qa.verify('forge', outside_events))
        outside_menu = snap(before) + snap(after) + OPEN + interactions('forge') + CLOSE
        self.assertTrue(qa.verify('forge', outside_menu))
        reversed_menu = snap(before) + CLOSE + OPEN + snap(after)
        self.assertTrue(any('Crafting Menu' in i for i in qa.verify('forge', reversed_menu)))
        missing_close = log.replace(CLOSE, '')
        self.assertTrue(any('Crafting Menu' in i for i in qa.verify('forge', missing_close)))
        missing_states = OPEN + interactions('forge') + CLOSE
        self.assertTrue(any('snapshot' in i for i in qa.verify('forge', missing_states)))

    def test_initial_total_and_exact_final_delta(self):
        wrong_delta = make_log(
            'forge',
            [('0005ace4', 2), ('000800e4', 2)],
            [('000800e4', 1), ('0001397e', 2)],
        )
        self.assertTrue(any('delta' in i for i in qa.verify('forge', wrong_delta)))
        wrong_total = make_log(
            'forge',
            [('0005ace4', 2), ('000800e4', 1)],
            [('0001397e', 2)],
        )
        self.assertTrue(any('initial' in i for i in qa.verify('forge', wrong_total)))
        extra_output = make_log(
            'forge',
            [('0005ace4', 2), ('000800e4', 2)],
            [('0001397e', 3)],
        )
        self.assertTrue(any('output' in i or 'unintended' in i
                            for i in qa.verify('forge', extra_output)))

    def test_tempering_requires_tempered_flag_and_consumption(self):
        good = make_log(
            'workbench',
            [('0012e49', 1), ('0005ace4', 1)],
            [('0012e49', 1, 1)],
        )
        self.assertEqual([], qa.verify('workbench', good))
        not_tempered = make_log(
            'workbench',
            [('0012e49', 1), ('0005ace4', 1)],
            [('0012e49', 1, 0)],
        )
        self.assertTrue(any('tempered' in i for i in qa.verify('workbench', not_tempered)))
        already_tempered = make_log(
            'workbench',
            [('0012e49', 1, 1), ('0005ace4', 1)],
            [('0012e49', 1, 1)],
        )
        self.assertTrue(qa.verify('workbench', already_tempered))

    def test_alchemy_requires_new_dynamic_product(self):
        effect = '[skse:state:eff] duration=0.00 elapsed=0.00 magnitude=5.00 formId=0003eade\n'
        good_effect = make_log(
            'alchemy',
            [('00077e1c', 1), ('0004b0ba', 1)],
            [],
            effects=(effect,),
        )
        self.assertTrue(qa.verify('alchemy', good_effect))
        good_item = make_log(
            'alchemy',
            [('00077e1c', 1), ('0004b0ba', 1)],
            [('ff000ce6', 1, 0, 'Potion of Fortify Health')],
        )
        self.assertEqual([], qa.verify('alchemy', good_item))
        unnamed_item = make_log(
            'alchemy',
            [('00077e1c', 1), ('0004b0ba', 1)],
            [('ff000ce6', 1)],
        )
        self.assertTrue(qa.verify('alchemy', unnamed_item))
        no_output = make_log(
            'alchemy',
            [('00077e1c', 1), ('0004b0ba', 1)],
            [],
        )
        self.assertTrue(qa.verify('alchemy', no_output))
        explicit_zero_no_output = make_log(
            'alchemy',
            [('00077e1c', 1), ('0004b0ba', 1)],
            [('00077e1c', 0), ('0004b0ba', 0)],
        )
        self.assertTrue(qa.verify('alchemy', explicit_zero_no_output))
        for name in ('', 'Potion', 'Poison', 'Restore', 'dynamic item'):
            with self.subTest(name=name):
                bad_name = make_log(
                    'alchemy',
                    [('00077e1c', 1), ('0004b0ba', 1)],
                    [('ff000ce6', 1, 0, name)],
                )
                self.assertTrue(qa.verify('alchemy', bad_name))

    def test_alchemy_product_identity_and_modal_negatives(self):
        before, after = POSITIVE_ITEMS['alchemy']
        full = positive_log('alchemy')
        self.assertEqual([], qa.verify('alchemy', full))

        short_trace = interactions(
            'alchemy',
            result_text='Created Potion of Fortify Health',
            quit_text='Quit Alchemy?',
        )
        short = positive_log('alchemy', trace=short_trace)
        self.assertEqual([], qa.verify('alchemy', short))

        result_line = (
            '[skse:msgbox] text="Created Potion of Fortify Health  Discovered effects: '
            'Fortify Health (Wheat) Fortify Health (Blue Mountain Flower) '
            'Restore Health (Wheat) Restore Health (Blue Mountain Flower) "\n'
        )
        quit_line = '[skse:msgbox] text="Quit alchemy?"\n'
        mutations = (
            ('wrong inventory product identity',
             lambda log: log.replace(
                 'name="Potion of Fortify Health"',
                 'name="Poison of Damage Health"', 1)),
            ('wrong modal and inventory product identity',
             lambda log: log.replace(
                 'Potion of Fortify Health', 'Potion of Invisibility')),
            ('failed brew with product in inventory',
             lambda log: log.replace(result_line,
                                     '[skse:msgbox] text="Potion creation failed"\n', 1)),
            ('failure text with discovered effects',
             lambda log: log.replace(
                 result_line,
                 '[skse:msgbox] text="Potion creation failed  Discovered effects: '
                 'Fortify Health (Wheat)"\n', 1)),
            ('no modal lines and unnamed inventory product',
             lambda log: ''.join(
                 line for line in log.splitlines(keepends=True)
                 if not line.startswith('[skse:msgbox] ')
             ).replace(' name="Potion of Fortify Health"', '', 1)),
            ('missing result modal',
             lambda log: log.replace(result_line, '', 1)),
            ('missing quit modal',
             lambda log: log.replace(quit_line, '', 1)),
            ('unnamed inventory product',
             lambda log: log.replace(' name="Potion of Fortify Health"', '', 1)),
            ('contradictory result modal',
             lambda log: log.replace(
                 result_line,
                 result_line + '[skse:msgbox] text="Potion creation failed"\n', 1)),
            ('stale dynamic product in before snapshot',
             lambda log: log.replace(
                 snap(before),
                 snap(before + [('ff000ce5', 1, 0, 'Old Potion')]), 1)),
            ('duplicate dynamic products in after snapshot',
             lambda log: log.replace(
                 snap(after),
                 snap(after + [('ff000ce6', 1, 0, 'Potion of Fortify Health')]), 1)),
            ('effects-only result modal',
             lambda log: log.replace(
                 result_line,
                 '[skse:msgbox] text="Discovered effects: Fortify Health (Wheat)"\n', 1)),
        )
        for case, mutate in mutations:
            with self.subTest(case=case):
                mutated = mutate(full)
                self.assertNotEqual(full, mutated)
                self.assertTrue(qa.verify('alchemy', mutated))

    def test_alchemy_requires_ordered_messagebox_lifecycle(self):
        before, after = POSITIVE_ITEMS['alchemy']
        trace = interactions('alchemy')
        good = make_log('alchemy', before, after, trace=trace)
        self.assertEqual([], qa.verify('alchemy', good))
        missing_open = make_log(
            'alchemy', before, after,
            trace=trace.replace(MBOX_OPEN, '', 1))
        self.assertTrue(qa.verify('alchemy', missing_open))
        missing_close = make_log(
            'alchemy', before, after,
            trace=trace.replace(MBOX_CLOSE, '', 1))
        self.assertTrue(qa.verify('alchemy', missing_close))
        reversed_trace = trace.replace(
            MBOX_OPEN + '[skse:msgbox] text="Created Potion of Fortify Health  '
            'Discovered effects: Fortify Health (Wheat) Fortify Health (Blue Mountain Flower) '
            'Restore Health (Wheat) Restore Health (Blue Mountain Flower) "\n',
            '')
        reversed_trace = reversed_trace.replace(
            '[skse:ev] key 256 up\n' + MBOX_CLOSE,
            '[skse:ev] key 256 up\n' + MBOX_CLOSE + MBOX_OPEN, 1)
        reversed_trace = ('[skse:msgbox] text="Created Potion of Fortify Health  '
                          'Discovered effects: Fortify Health (Wheat) '
                          'Fortify Health (Blue Mountain Flower) Restore Health (Wheat) '
                          'Restore Health (Blue Mountain Flower) "\n' +
                          reversed_trace)
        reversed_log = make_log('alchemy', before, after, trace=reversed_trace)
        self.assertTrue(qa.verify('alchemy', reversed_log))
        outside_trace = trace[:trace.index(MBOX_OPEN)] + trace[
            trace.index(MBOX_CLOSE) + len(MBOX_CLOSE):]
        outside_log = (snap(before) + OPEN + outside_trace + CLOSE + snap(after) +
                       MBOX_OPEN + MBOX_CLOSE)
        self.assertTrue(qa.verify('alchemy', outside_log))

    def test_smelter_tanning_cooking_and_grindstone(self):
        smelter = make_log('smelter', [('00071cf3', 2)], [('0005ace4', 2)])
        self.assertEqual([], qa.verify('smelter', smelter))
        tanning = make_log('tanning', [('000db5d2', 2)], [('000800e4', 8)])
        self.assertEqual([], qa.verify('tanning', tanning))
        cooking = make_log(
            'cooking',
            [('00064b41', 2), ('00034cdf', 2)],
            [('00064b41', 0), ('00034cdf', 0), ('0300353d', 2)],
        )
        self.assertEqual([], qa.verify('cooking', cooking))
        self.assertTrue(qa.verify('cooking', cooking.replace('0300353d', '0000000f')))
        grindstone = make_log(
            'grindstone',
            [('0012eb7', 1), ('0005ace4', 1)],
            [('0012eb7', 1, 1)],
        )
        self.assertEqual([], qa.verify('grindstone', grindstone))

    def test_negative_missing_key_and_focus_events_all_stations(self):
        for station in qa.STATIONS:
            cfg = qa.STATIONS[station]
            trace = interactions(station)
            before, after = POSITIVE_ITEMS[station]
            with self.subTest(station=station, event='missing initial key'):
                if station == 'alchemy':
                    bad_trace = trace.replace(key(205), '', 1)
                else:
                    bad_trace = trace.replace(key(57), '', 1)
                bad = make_log(station, before, after, trace=bad_trace)
                self.assertTrue(qa.verify(station, bad))
            if station != 'alchemy':
                for event_name, line in (
                        ('missing allow on', allow(1)),
                        ('missing allow off', allow(0)),
                        ('missing typed char',
                         key(CHAR_TO_DIK[cfg['term'].lower()[0]]))):
                    with self.subTest(station=station, event=event_name):
                        bad_trace = trace.replace(line, '', 1)
                        bad = make_log(station, before, after, trace=bad_trace)
                        self.assertTrue(qa.verify(station, bad))
                with self.subTest(station=station, event='reversed search'):
                    bad = positive_log(station, trace=interactions(
                        station, term=cfg['term'][::-1]))
                    self.assertTrue(qa.verify(station, bad))
                with self.subTest(station=station, event='wrong search term'):
                    bad = positive_log(station, trace=interactions(
                        station, term='wrong'))
                    self.assertTrue(qa.verify(station, bad))

    def test_negative_missing_forge_cancel_and_depletion_retry(self):
        before, after = POSITIVE_ITEMS['forge']
        trace = interactions('forge')
        missing_cancel = make_log(
            'forge', before, after,
            trace=trace.replace(key(49), '', 1))
        self.assertTrue(qa.verify('forge', missing_cancel))
        suffix = key(28) + key(21) + key(15) + ctrl('Cancel')
        self.assertTrue(trace.endswith(suffix))
        missing_retry = make_log(
            'forge', before, after,
            trace=trace[:-len(suffix)] + key(15) + ctrl('Cancel'))
        self.assertTrue(qa.verify('forge', missing_retry))
        spurious_trace = (trace[:-len(suffix)] + key(28) + MBOX_OPEN +
                          key(21) + key(15) + ctrl('Cancel'))
        spurious = make_log('forge', before, after, trace=spurious_trace)
        self.assertTrue(qa.verify('forge', spurious))

        before_g, after_g = POSITIVE_ITEMS['grindstone']
        trace_g = interactions('grindstone')
        retry_g = key(18) + ctrl('Accept') + key(19) + ctrl('XButton') + key(21)
        self.assertTrue(trace_g.count(retry_g) >= 1)
        no_retry_g = make_log(
            'grindstone', before_g, after_g,
            trace=trace_g.replace(retry_g, '', 1))
        self.assertTrue(qa.verify('grindstone', no_retry_g))

    def test_negative_alchemy_ingredient_result_and_exhaustion(self):
        before, after = POSITIVE_ITEMS['alchemy']
        trace = interactions('alchemy')
        for event_name, mutate in (
                ('missing ingredient selection',
                 lambda t: t.replace(key(205), '', 1)),
                ('missing second ingredient accept',
                 lambda t: t.replace(key(208), '', 1)),
                ('missing result dismissal',
                 lambda t: t.replace(key(256), '', 1)),
                ('missing exhaustion retry',
                 lambda t: t.replace(MBOX_CLOSE + key(19) + ctrl('XButton'),
                                     MBOX_CLOSE, 1)),
                ('spurious retry modal',
                 lambda t: t.replace(MBOX_CLOSE + key(19) + ctrl('XButton'),
                                     MBOX_CLOSE + MBOX_OPEN + MBOX_CLOSE +
                                     key(19) + ctrl('XButton'), 1)),
        ):
            with self.subTest(event=event_name):
                bad = make_log('alchemy', before, after, trace=mutate(trace))
                self.assertTrue(qa.verify('alchemy', bad))

        wrong_result_text = make_log(
            'alchemy', before, after,
            trace=interactions('alchemy', result_text='Quit Alchemy?'))
        self.assertTrue(any('Quit Alchemy' in i
                            for i in qa.verify('alchemy', wrong_result_text)))
        missing_quit_text = make_log(
            'alchemy', before, after,
            trace=interactions('alchemy', quit_text='Something else'))
        self.assertTrue(any('Quit Alchemy' in i
                            for i in qa.verify('alchemy', missing_quit_text)))

    def test_negative_events_outside_menu_products_and_reused_snapshot(self):
        for station in qa.STATIONS:
            before, after = POSITIVE_ITEMS[station]
            with self.subTest(station=station, case='outside'):
                outside = (snap(before) + OPEN + CLOSE + snap(after) +
                           interactions(station))
                self.assertTrue(qa.verify(station, outside))
        forge = make_log(
            'forge',
            [('0005ace4', 2), ('000800e4', 2)],
            [('0001397e', 2), ('0001397f', 1)],
        )
        forge_issues = qa.verify('forge', forge)
        self.assertTrue(any('unintended increased' in i for i in forge_issues))
        consumed = make_log(
            'forge',
            [('0005ace4', 2), ('000800e4', 2), ('00012eb7', 1)],
            [('0001397e', 2)],
        )
        consumed_issues = qa.verify('forge', consumed)
        self.assertTrue(any('unintended decreased' in i for i in consumed_issues))
        alchemy_extra = make_log(
            'alchemy',
            [('00077e1c', 1), ('0004b0ba', 1)],
            [('ff000ce6', 1, 0, 'Potion of Fortify Health'), ('0001397e', 1)],
        )
        self.assertTrue(any('unintended increased' in i
                            for i in qa.verify('alchemy', alchemy_extra)))
        before, _ = POSITIVE_ITEMS['forge']
        reused = make_log(
            'forge', before, before,
            before_snap=snap(before), after_snap=snap(before))
        self.assertTrue(any('identical' in i or 'reused' in i
                            for i in qa.verify('forge', reused)))


if __name__ == '__main__':
    unittest.main()
