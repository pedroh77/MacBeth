"""Standalone live SkyUI crafting scenarios for all seven crafting stations.

This module only builds deterministic input scripts and validates captured logs;
it never launches the game or reads game data.
"""
from __future__ import annotations
import re

try:
    from skse_qa_harness import CHAR_TO_DIK, InputBuilder, parse_state_snapshots
except ImportError:  # Allow importing as tests.skse_crafting_qa from the repo root.
    from tests.skse_qa_harness import CHAR_TO_DIK, InputBuilder, parse_state_snapshots


def _station(ref, term, setup, initial, ingredients, *, outputs=None, temper=None,
             effect=False, cancel=False, crafts=1):
    return {
        'ref': ref,
        'term': term,
        'setup': list(setup),
        'initial': dict(initial),
        'ingredients': dict(ingredients),
        'outputs': dict(outputs or {}),
        'temper': dict(temper or {}),
        'effect': effect,
        'cancel': cancel,
        'crafts': crafts,
    }


STATIONS = {
    'forge': _station(
        '10196f', 'iron dagger',
        ['player.removeallitems',
         'player.additem 5ace4 2',
         'player.additem 800e4 2'],
        {'5ace4': 2, '800e4': 2},
        {'5ace4': 2, '800e4': 2},
        outputs={'1397e': 2}, cancel=True, crafts=2,
    ),
    'grindstone': _station(
        '101970', 'iron sword',
        ['player.additem 12eb7 1',
         'player.additem 5ace4 1'],
        {'12eb7': 1, '5ace4': 1},
        {'5ace4': 1},
        temper={'12eb7': 1},
    ),
    'workbench': _station(
        '10196e', 'iron armor',
        ['player.additem 12e49 1',
         'player.additem 5ace4 1'],
        {'12e49': 1, '5ace4': 1},
        {'5ace4': 1},
        temper={'12e49': 1},
    ),
    'smelter': _station(
        '101974', 'iron ingot',
        ['player.additem 71cf3 2'],
        {'71cf3': 2},
        {'71cf3': 2},
        outputs={'5ace4': 2}, crafts=2,
    ),
    'tanning': _station(
        '101975', 'leather strips',
        ['player.additem db5d2 2'],
        {'db5d2': 2},
        {'db5d2': 2},
        # One leather produces four leather strips in Skyrim.
        outputs={'800e4': 8}, crafts=2,
    ),
    'cooking': _station(
        '101973', 'potato soup',
        ['player.additem 64b41 2',
         'player.additem 34cdf 2'],
        {'64b41': 2, '34cdf': 2},
        {'64b41': 2, '34cdf': 2},
        outputs={'0300353d': 2}, crafts=2,
    ),
    'alchemy': _station(
        '10196b', None,
        ['player.additem 77e1c 1',
         'player.additem 4b0ba 1'],
        {'77e1c': 1, '4b0ba': 1},
        {'77e1c': 1, '4b0ba': 1},
        effect=True,
    ),
}

ALCHEMY_PRODUCTS = {
    frozenset({'00077e1c', '0004b0ba'}): 'Potion of Fortify Health',
}


def build(station: str) -> str:
    """Build the complete input script from the fresh Helgen save through quit."""
    cfg = STATIONS[station]
    ib = InputBuilder().load_continue().coc('qasmoke', wait_frames=140)
    ib.tap('ctrl', 25)
    commands = list(cfg['setup'])
    if commands[0] != 'player.removeallitems':
        commands.insert(0, 'player.removeallitems')
    ib.console(*commands, 'getskseversion', close_gap=40)
    ib.console('prid ' + cfg['ref'], 'activate player', close_gap=220)
    ib.mouse(-180, -180, 10)

    if station == 'alchemy':
        ib.tap('right', 30).tap('e', 30).tap('down', 20).tap('e', 30).tap('r', 30)
        ib.wait(45).dump(gap=0)
        ib.mouse(174, 324, 10).click(0, 35)
        ib.wait(100).dump()
        # Move cursor off Ok and retry crafting after ingredients are exhausted (no blind second click).
        ib.mouse(-174, -324, 10).tap('r', 30).wait(70).dump()
    else:
        ib.tap('space', 20).type_text(cfg['term'], step=5)
        ib.tap('enter', 25).tap('down', 15).dump()
        if station in ('grindstone', 'workbench'):
            ib.tap('e', 25).tap('r', 25).tap(0x15, 30).wait(90).dump()
            # Attempt to temper again after the single ingot was exhausted.
            ib.tap('e', 25).tap('r', 25).tap(0x15, 30).wait(60).dump()
        else:
            if cfg['cancel']:
                # Open the forge confirmation modal, then cancel it with N.
                ib.tap('enter', 25).tap('n', 30).wait(50).dump()
            for _ in range(cfg['crafts']):
                ib.tap('enter', 25).tap(0x15, 30).wait(90).dump()
            # Attempt to craft once more after all ingredients were exhausted.
            ib.tap('enter', 25).tap(0x15, 30).wait(60).dump()

    if station == 'alchemy':
        # Tab opens the "Quit Alchemy?" confirmation modal; confirm with Y.
        ib.tap('tab', 45).tap('y', 180)
    else:
        ib.tap('tab', 250)
    ib.console('getskseversion', close_gap=40)
    ib.quit()
    return ib.build()


def _fid(value):
    text = str(value or '').strip().lower()
    if text.startswith('0x'):
        text = text[2:]
    text = text.lstrip('0')
    return text or '0'


def _expected_alchemy_product(cfg):
    expected = cfg.get('expected_product')
    if not expected:
        ingredients = frozenset(_fid(k) for k in cfg['ingredients'])
        expected = next(
            (product for recipe, product in ALCHEMY_PRODUCTS.items()
             if frozenset(_fid(k) for k in recipe) == ingredients),
            None,
        )
    if cfg.get('effect') is True and not expected:
        raise ValueError('alchemy: no expected product configured for ingredient recipe')
    return expected


def _item_counts(snapshot):
    counts = {}
    for item in snapshot.get('items', []):
        form_id = _fid(item.get('formId'))
        try:
            count = int(item.get('count', 0))
        except (TypeError, ValueError):
            count = 0
        counts[form_id] = counts.get(form_id, 0) + count
    return counts


def _tempered_items(snapshot):
    tempered = set()
    for item in snapshot.get('items', []):
        try:
            flag = int(item.get('tempered', 0))
        except (TypeError, ValueError):
            flag = 0
        if flag:
            tempered.add(_fid(item.get('formId')))
    return tempered


def _check_menu(log):
    issues = []
    depth = 0
    opens = closes = 0
    for line in log.splitlines():
        if '[skse:ev] menu Crafting Menu open' in line:
            opens += 1
            depth += 1
        elif '[skse:ev] menu Crafting Menu close' in line:
            closes += 1
            if depth == 0:
                issues.append('Crafting Menu close observed before open')
            else:
                depth -= 1
    if opens == 0:
        issues.append('missing real Crafting Menu open marker')
    if closes == 0:
        issues.append('missing real Crafting Menu close marker')
    if depth > 0:
        issues.append('Crafting Menu opened without a matching close')
    return issues


def _require_ordered(window, steps, station, issues):
    pos = 0
    for label, pattern in steps:
        match = re.search(pattern, window[pos:], re.M)
        if not match:
            issues.append(f'{station}: missing ordered interaction event: {label}')
            return
        pos += match.end()


def _count_msgboxes(window, expected, station, issues):
    depth = 0
    opens = closes = 0
    balanced = True
    for line in window.splitlines():
        if line.strip() == '[skse:ev] menu MessageBoxMenu open':
            opens += 1
            depth += 1
        elif line.strip() == '[skse:ev] menu MessageBoxMenu close':
            closes += 1
            if depth <= 0:
                balanced = False
            else:
                depth -= 1
    if not balanced or depth != 0:
        issues.append(f'{station}: unbalanced MessageBoxMenu open/close inside Crafting Menu')
    elif opens != expected or closes != expected:
        issues.append(
            f'{station}: expected {expected} MessageBoxMenu open/close pair(s), '
            f'saw {opens}/{closes}')


def _key_line(code):
    return rf'^\[skse:ev\] key {code} down$'


def _control_line(name):
    return rf'^\[skse:ev\] control {name} down$'


def verify(station: str, log: str) -> list[str]:
    """Return issues for a captured station log, or an empty list on success."""
    cfg = STATIONS[station]
    issues = _check_menu(log)
    expected_product = _expected_alchemy_product(cfg) if station == 'alchemy' else None

    opening = '[skse:ev] menu Crafting Menu open'
    closing = '[skse:ev] menu Crafting Menu close'
    sample = '[skse:state] tag=console '
    ordered_ok = (log.count(opening) == log.count(closing) == 1 and
                  log.count(sample) == 2 and
                  0 <= log.find(sample) < log.find(opening) < log.find(closing) < log.rfind(sample))
    if not ordered_ok:
        issues.append(f'{station}: expected one Crafting Menu between two console snapshots')
    open_line = re.search(r'(?m)^\[skse:ev\] menu Crafting Menu open$', log)
    close_line = re.search(r'(?m)^\[skse:ev\] menu Crafting Menu close$', log)
    window = ''
    if open_line and close_line and open_line.end() <= close_line.start():
        window = log[open_line.end():close_line.start()]

    if cfg['term'] is not None:
        term = cfg['term']
        steps = [
            ('search open', _key_line(57)),
            ('search focus', r'\[skse:gfx\]\s*AllowTextInput\s+b\s*=\s*1\b'),
        ]
        for ch in term.lower():
            steps.append((f'search character {ch!r}', _key_line(CHAR_TO_DIK[ch])))
        steps.extend([
            ('search submit', _key_line(28)),
            ('search focus release', r'\[skse:gfx\]\s*AllowTextInput\s+b\s*=\s*0\b'),
            ('search result selection', _key_line(208)),
        ])
        if cfg['temper']:
            steps.extend([
                ('temper key', _key_line(18)),
                ('temper accept control', _control_line('Accept')),
                ('temper apply key', _key_line(19)),
                ('temper xbutton control', _control_line('XButton')),
                ('temper modal open', r'^\[skse:ev\] menu MessageBoxMenu open$'),
                ('temper confirm', _key_line(21)),
                ('temper modal close', r'^\[skse:ev\] menu MessageBoxMenu close$'),
                ('depletion retry key', _key_line(18)),
                ('depletion retry accept control', _control_line('Accept')),
                ('depletion retry apply key', _key_line(19)),
                ('depletion retry xbutton control', _control_line('XButton')),
                ('depletion retry result', _key_line(21)),
                ('exit searchable menu', _key_line(15)),
                ('exit cancel control', _control_line('Cancel')),
            ])
            expected_modals = 1
        else:
            if cfg['cancel']:
                steps.extend([
                    ('forge cancel modal request', _key_line(28)),
                    ('forge cancel modal open', r'^\[skse:ev\] menu MessageBoxMenu open$'),
                    ('forge cancel reject', _key_line(49)),
                    ('forge cancel modal close', r'^\[skse:ev\] menu MessageBoxMenu close$'),
                ])
            for index in range(cfg['crafts']):
                steps.extend([
                    (f'craft {index + 1} modal request', _key_line(28)),
                    (f'craft {index + 1} modal open', r'^\[skse:ev\] menu MessageBoxMenu open$'),
                    (f'craft {index + 1} confirm', _key_line(21)),
                    (f'craft {index + 1} modal close', r'^\[skse:ev\] menu MessageBoxMenu close$'),
                ])
            steps.extend([
                ('depletion retry request', _key_line(28)),
                ('depletion retry confirm', _key_line(21)),
                ('exit searchable menu', _key_line(15)),
                ('exit cancel control', _control_line('Cancel')),
            ])
            expected_modals = 3 if station == 'forge' else 2
        _require_ordered(window, steps, station, issues)
        _count_msgboxes(window, expected_modals, station, issues)
        closes = list(re.finditer(r'(?m)^\[skse:ev\] menu MessageBoxMenu close$', window))
        if closes and re.search(r'(?m)^\[skse:ev\] menu MessageBoxMenu open$',
                                window[closes[-1].end():]):
            issues.append(f'{station}: depletion retry opened an unexpected MessageBoxMenu')
    else:
        steps = [
            ('alchemy ingredient right', _key_line(205)),
            ('alchemy ingredient accept key', _key_line(18)),
            ('alchemy ingredient accept control', _control_line('Accept')),
            ('alchemy ingredient down', _key_line(208)),
            ('alchemy second ingredient accept key', _key_line(18)),
            ('alchemy second ingredient accept control', _control_line('Accept')),
            ('alchemy brew key', _key_line(19)),
            ('alchemy brew xbutton control', _control_line('XButton')),
            ('alchemy result modal open', r'^\[skse:ev\] menu MessageBoxMenu open$'),
            ('alchemy result dismiss', _key_line(256)),
            ('alchemy result modal close', r'^\[skse:ev\] menu MessageBoxMenu close$'),
            ('alchemy exhaustion retry key', _key_line(19)),
            ('alchemy exhaustion retry xbutton control', _control_line('XButton')),
            ('alchemy quit modal key', _key_line(15)),
            ('alchemy quit cancel control', _control_line('Cancel')),
            ('alchemy quit modal open', r'^\[skse:ev\] menu MessageBoxMenu open$'),
            ('alchemy quit confirm', _key_line(21)),
            ('alchemy quit modal close', r'^\[skse:ev\] menu MessageBoxMenu close$'),
        ]
        _require_ordered(window, steps, station, issues)
        _count_msgboxes(window, 2, station, issues)
        result_close = re.search(r'(?m)^\[skse:ev\] menu MessageBoxMenu close$', window)
        quit_key = None
        if result_close:
            quit_key = re.search(r'(?m)^\[skse:ev\] key 15 down$',
                                 window[result_close.end():])
        if result_close and quit_key:
            retry_slice = window[result_close.end():result_close.end() + quit_key.start()]
            if re.search(r'(?m)^\[skse:ev\] menu MessageBoxMenu open$', retry_slice):
                issues.append(
                    f'{station}: exhaustion retry opened an unexpected MessageBoxMenu')
        opens = list(re.finditer(r'(?m)^\[skse:ev\] menu MessageBoxMenu open$', window))
        closes = list(re.finditer(r'(?m)^\[skse:ev\] menu MessageBoxMenu close$', window))
        modal_order_ok = (
            len(opens) == 2 and len(closes) == 2 and
            opens[0].end() <= closes[0].start() < opens[1].start() <= closes[1].start()
        )
        if not modal_order_ok:
            issues.append(
                f'{station}: expected two ordered MessageBoxMenu open/close pairs')
        else:
            first_modal = window[opens[0].end():closes[0].start()]
            second_modal = window[opens[1].end():closes[1].start()]
            first_msgs = re.findall(r'(?m)^\[skse:msgbox\] text="([^"]*)"$', first_modal)
            second_msgs = re.findall(r'(?m)^\[skse:msgbox\] text="([^"]*)"$', second_modal)
            if len(first_msgs) != 1:
                issues.append(
                    f'{station}: expected exactly one result modal message')
            else:
                text = first_msgs[0]
                if 'quit alchemy' in text.lower():
                    issues.append(
                        f'{station}: result modal message mentions Quit Alchemy')
                result_clause = re.split(
                    r'\bDiscovered effects\s*:', text, maxsplit=1, flags=re.I
                )[0].strip()
                if 'failed' in result_clause.lower() or 'creation failed' in text.lower():
                    issues.append(f'{station}: alchemy creation failed')
                created = re.fullmatch(
                    r'Created\s+(.+?)\.?', result_clause, flags=re.I)
                if not created:
                    issues.append(
                        f'{station}: result modal does not identify a created product')
                elif created.group(1).strip().casefold() != expected_product.casefold():
                    issues.append(
                        f'{station}: result modal product '
                        f'{created.group(1).strip()!r} does not match '
                        f'{expected_product!r}')
            if len(second_msgs) != 1:
                issues.append(
                    f'{station}: expected exactly one exit modal message')
            else:
                exit_text = second_msgs[0].lower()
                if 'quit alchemy' not in exit_text:
                    issues.append(
                        f'{station}: exit modal message missing Quit Alchemy')
                if 'created ' in exit_text or 'failed' in exit_text:
                    issues.append(
                        f'{station}: exit modal message mentions creation result')

    snaps = parse_state_snapshots(log)
    ordered = [s for s in snaps if s.get('meta', {}).get('tag') == 'console']
    if len(ordered) < 2:
        issues.append(f'{station}: missing ordered before/after state snapshots')
        return issues
    before, after = ordered[0], ordered[-1]
    if before == after:
        issues.append(f'{station}: before and after snapshots are identical (reused snapshot)')

    initial = {_fid(k): int(v) for k, v in cfg['initial'].items()}
    ingredients = {_fid(k): int(v) for k, v in cfg['ingredients'].items()}
    outputs = {_fid(k): int(v) for k, v in cfg['outputs'].items()}
    tempers = {_fid(k): int(v) for k, v in cfg['temper'].items()}

    before_counts = _item_counts(before)
    after_counts = _item_counts(after)
    before_tempered = _tempered_items(before)
    after_tempered = _tempered_items(after)

    before_ok = True
    expected_total = sum(initial.values())
    actual_total = sum(before_counts.get(fid, 0) for fid in initial)
    for fid, expected in initial.items():
        actual = before_counts.get(fid, 0)
        if actual != expected:
            before_ok = False
            issues.append(
                f'{station}: initial count for {fid} is {actual}, expected {expected}'
            )
    if actual_total != expected_total:
        before_ok = False
        issues.append(
            f'{station}: initial total is {actual_total}, expected {expected_total}'
        )
    for fid in outputs:
        if fid not in initial and before_counts.get(fid, 0) != 0:
            before_ok = False
            issues.append(
                f'{station}: initial output {fid} count is '
                f'{before_counts.get(fid, 0)}, expected 0'
            )
    for fid in tempers:
        if fid in before_tempered:
            before_ok = False
            issues.append(f'{station}: initial item {fid} is already tempered')

    output_observed = True
    alchemy_products = []
    if outputs:
        for fid, expected_gain in outputs.items():
            actual_gain = after_counts.get(fid, 0) - before_counts.get(fid, 0)
            if actual_gain != expected_gain:
                output_observed = False
                issues.append(
                    f'{station}: output {fid} delta is {actual_gain}, '
                    f'expected {expected_gain}'
                )
            if fid not in after_counts or after_counts.get(fid, 0) <= 0:
                output_observed = False
    elif tempers:
        for fid, expected_count in tempers.items():
            actual_count = after_counts.get(fid, 0)
            if actual_count != expected_count or expected_count != before_counts.get(fid, 0):
                output_observed = False
                issues.append(
                    f'{station}: tempered item {fid} count is {actual_count}, '
                    f'expected unchanged {before_counts.get(fid, 0)}'
                )
            if fid not in after_tempered:
                output_observed = False
                issues.append(f'{station}: item {fid} was not tempered')
    elif cfg.get('effect'):
        # A newly brewed potion is a dynamic form. An unrelated HUD effect or
        # a static form added to the inventory cannot prove a successful brew.
        stale_products = [
            fid for fid, count in before_counts.items()
            if len(fid) == 8 and fid.startswith('ff') and count > 0
        ]
        if stale_products:
            issues.append(
                f'{station}: dynamic product already present before crafting: '
                f'{", ".join(sorted(stale_products))}')
        products = [(fid, count) for fid, count in after_counts.items()
                    if len(fid) == 8 and fid.startswith('ff') and count > 0 and
                    before_counts.get(fid, 0) == 0]
        alchemy_products = products
        output_observed = (
            not stale_products and len(products) == 1 and products[0][1] == 1
        )
        if not output_observed:
            issues.append(f'{station}: expected one new dynamic potion output')
    else:
        raise ValueError(f'{station}: missing output specification')

    allowed_increases = set(outputs)
    if cfg.get('effect'):
        allowed_increases.update(fid for fid, _ in alchemy_products)
    for fid in sorted(set(before_counts) | set(after_counts)):
        delta = after_counts.get(fid, 0) - before_counts.get(fid, 0)
        if delta > 0 and fid not in allowed_increases:
            issues.append(f'{station}: unintended increased item {fid} (delta {delta})')
        if delta < 0 and fid not in ingredients:
            issues.append(f'{station}: unintended decreased item {fid} (delta {delta})')

    for fid, consumed in ingredients.items():
        expected_delta = -consumed
        actual_delta = after_counts.get(fid, 0) - before_counts.get(fid, 0)
        missing = fid not in after_counts
        if actual_delta != expected_delta:
            issues.append(
                f'{station}: ingredient {fid} delta is {actual_delta}, '
                f'expected {expected_delta}'
            )
        elif missing and not (before_ok and output_observed):
            issues.append(
                f'{station}: missing ingredient {fid} counted as 0 without '
                'verified initial state and observed output/effect'
            )

    if tempers:
        for fid, expected_count in tempers.items():
            if fid not in after_counts:
                issues.append(f'{station}: tempered item {fid} missing after snapshot')
            elif after_counts.get(fid, 0) != expected_count:
                issues.append(
                    f'{station}: tempered item {fid} count changed to '
                    f'{after_counts.get(fid, 0)}, expected {expected_count}'
                )

    if cfg.get('effect') and alchemy_products:
        product_fid = alchemy_products[0][0]
        product_items = [
            item for item in after.get('items', [])
            if _fid(item.get('formId')) == product_fid
        ]
        if len(product_items) != 1:
            issues.append(
                f'{station}: expected exactly one inventory entry for dynamic '
                f'product {product_fid}, found {len(product_items)}')
        if len(product_items) == 1:
            item = product_items[0]
            name = item.get('name')
            if not isinstance(name, str) or not name.strip():
                issues.append(
                    f'{station}: dynamic product {product_fid} is missing a name')
            else:
                name = name.strip()
                if name.casefold() in {'potion', 'poison', 'restore'}:
                    issues.append(
                        f'{station}: dynamic product name {name!r} is generic')
                if name.casefold() != expected_product.casefold():
                    issues.append(
                        f'{station}: dynamic product name {name!r} does not match '
                        f'{expected_product!r}')

    return issues
