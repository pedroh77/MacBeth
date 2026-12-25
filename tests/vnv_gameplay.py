"""Prepare or check the isolated Viva New Vegas 11.8.26 gameplay exercise.

Use only with disposable game, user and profile copies. The setup changes
quest state and writes GPStart. The exercise spawns a creature in the saloon.
See docs/VNV-AUDIT.md for the host environment and command order.
"""
import argparse
import math
from pathlib import Path
import re
import subprocess


def setup():
    return [
        '@keydown 57', '@wait 5', '@keyup 57', '@wait 110',
        'coc GSProspectorSaloonInterior', '@wait 180',
        'player.setpos x -195', 'player.setpos y -460', 'player.setpos z 3462', '@wait 10',
        *(['@t ClickMenuButton "MessageMenu/MM_Button"', '@wait 65'] * 15),
        'player.getitemcount f', 'player.additem f 24', 'player.getitemcount f',
        'player.removeitem f 11', 'player.getitemcount f', 'player.additem e3778 1',
        'player.additem 8ed03 120', 'player.equipitem e3778',
        'player.additem 15038 1', 'player.equipitem 15038',
        'getstage 10a214', 'setstage 10a214 10', '@wait 80', 'getstage 10a214',
        'save GPStart', '@wait 180',
    ]


def exercise():
    dialog = '@t ClickMenuButton "MessageMenu/MM_Button"'
    sample = [
        '@wait 55', '@t GetActiveMenuMode', '@t GetPCUsingIronSights',
        '@t GetPlayerCurrentAmmoRounds', '@t player.IsWeaponOut',
        '@t IsControlPressed 6', '@t IsComponentLoaded "HUDMainMenu/ISControl"',
        '@t GetUIFloat "HUDMainMenu/visible"', dialog,
    ]
    return [
        '@keydown 57', '@wait 5', '@keyup 57', '@wait 80', 'load GPStart', '@wait 290',
        *([dialog, '@wait 60'] * 4), 'getstage 10a214', '@t GetPlayerCurrentAmmoRounds',
        'player.getitemcount f', 'player.getitemcount 8ed03', 'player.getav health',
        '@t player.GetEqObj 5',
        *(f'@t player.GetNifBlockScale "{node}" {view}' for view in (1, 2)
          for node in ('##trm', '##ISControl', '##ISMover', '##SightingNode', 'Bip01 Translate')),
        *(sample * 30), 'getstage 10a214', 'player.getitemcount 8ed03',
        'player.placeatme 9189c 1 120 0', '@wait 150', 'player.IsInCombat',
        'player.getav health', '@wait 470', 'player.getav health', 'player.IsInCombat',
        'player.getitemcount 8ed03',
    ]


def combat():
    # GPStart is the saloon save made by setup(). Avoid hitting a friendly NPC.
    counts = ['player.getitemcount 8ed03', 'player.getitemcount 140add']
    return [
        '@wait 60', 'load GPStart', '@wait 300',
        # Base can queue DLC and tutorial popups well after the saloon appears.
        *(['@t ClickMenuButton "MessageMenu/MM_Button"', '@wait 40'] * 30),
        'player.additem e3778 1', 'player.additem 8ed03 120', 'player.equipitem e3778 0 1',
        'player.setangle x 75', '@wait 80', '@t player.GetEqObj 5', '@t GetActiveMenuMode',
        *counts, '@wait 820', *counts, '@t GetActiveMenuMode', '@t GetVATSMode',
        '@t GetUIFloat "HUDMainMenu/visible"',
    ]


COMBAT_INPUTS = """2490 tap 19
2500 tap 29
2630 tap 29
2690 click 0
2770 click 0
2850 click 0
2930 click 0
3010 click 0
3090 click 0
3700 quit
"""


def verify_combat(log, extended):
    optional = int(extended)
    expected = (f'native combat: crouchEquip=1, burstCasings=1, npcCasings={optional}, '
                f'vatsStopFollow=1, vatsStopBurst={optional}, vatsDisarm={optional}, '
                f'playerNoScale={optional}/{optional}, vatsShift=1/0, killcamMask=0x48')
    if expected not in log:
        raise SystemExit(f'Unexpected combat settings for this profile. Expected {expected}')
    fixes = 'native combat fixes: vatsProjectile=1, armorDTDR=1, combatTimer=1, projImpactDmg=1'
    if fixes not in log:
        raise SystemExit(f'Missing combat fixes. Expected {fixes}')
    after = log.partition('autorun: load GPStart -> ran')[2]
    for token in ('player.GetEqObj 5 = form 000E3778', 'T GetVATSMode = 0',
                  'GetUIFloat "HUDMainMenu/visible" = 1', 'script quit at frame 3700'):
        if token not in after:
            raise SystemExit(f'Missing combat event: {token}')
    if re.findall(r'T GetActiveMenuMode = (\d+)', after) != ['0', '0']:
        raise SystemExit('Expected gameplay before and after firing')

    def counts(item):
        return [float(v) for v in re.findall(
            rf'GetItemCount >> ([\d.]+)\s*\[fme\] autorun: player.getitemcount {item} -> ran', after)]

    ammo, cases = counts('8ed03'), counts('140add')
    if len(ammo) != 2 or len(cases) != 2 or ammo[0] <= ammo[1]:
        raise SystemExit(f'Expected 9mm ammunition consumption. Saw {ammo}, cases {cases}')
    # The casing roll can fail on every shot.
    if not 0 <= cases[1] - cases[0] <= ammo[0] - ammo[1]:
        raise SystemExit(f'Impossible casing count. Saw {ammo}, cases {cases}')
    print('9mm rounds', ammo, 'casings', cases)


# Set the actual weapon and ammo records in this disposable process only.
CLIP_SCRIPT = """scn VNVClipProbe
ref pistol
ref rounds
int cost
float chance
begin function {}
    let pistol := GetFormFromMod "FalloutNV.esm" "000E3778"
    let rounds := GetFormFromMod "FalloutNV.esm" "0008ED03"
    SetWeaponAmmoUse 3 pistol
    SetAmmoConsumedPercent 100 rounds
    let cost := GetWeaponAmmoUse pistol
    let chance := GetAmmoConsumedPercent rounds
    PrintToConsole "VNVClip cost %.0f chance %.0f" cost chance
end
"""


def clip_probe(script):
    setup_steps = combat()
    setup_steps = setup_steps[:setup_steps.index('player.getitemcount 8ed03')]
    sample = ['player.getitemcount 8ed03', 'player.getitemcount 140add', '@t GetGameDaysPassed']
    return [
        *setup_steps, f'@script {script.resolve()}', '@t SetPlayerCurrentAmmoRounds 2',
        '@t GetPlayerCurrentAmmoRounds', *sample, '@wait 820', *sample, '@t GetActiveMenuMode',
    ]


def verify_clip(log):
    after = log.partition('autorun: load GPStart -> ran')[2]
    for marker in ('VNVClip cost 3 chance 100', 'T GetPlayerCurrentAmmoRounds = 2',
                   'script quit at frame 3700', 'burstCasings=1'):
        if marker not in log:
            raise SystemExit(f'Missing clip test event: {marker}')
    counts = [float(x) for x in re.findall(r'GetItemCount >> ([0-9.]+)', after)]
    if len(counts) != 4 or counts[0] - counts[2] != 2 or counts[3] - counts[1] != 2:
        raise SystemExit(f'Expected exactly two spent rounds and two returned cases. Saw {counts}')
    days = [float(x) for x in re.findall(r'T GetGameDaysPassed = ([0-9.]+)', after)]
    if len(days) != 2 or days[1] <= days[0]:
        raise SystemExit(f'Clock did not advance: {days}')
    if re.findall(r'T GetActiveMenuMode = (\d+)', after) != ['0', '0']:
        raise SystemExit('Expected gameplay before and after clip test')
    print('Partial clip consumed two rounds and returned two casings. Clock samples', days)


def vats():
    # PlaceAtMe picks navigable floor around the player. Sweep the camera so
    # that a settler is in view for at least one real keyboard press.
    dialog = '@t ClickMenuButton "MessageMenu/MM_Button"'
    sample = ['@t GetActiveMenuMode', '@t GetVATSMode']
    commands = [
        '@keydown 57', '@wait 5', '@keyup 57', '@wait 80', 'load GPStart', '@wait 310',
        dialog, '@wait 60', dialog, '@wait 70', dialog, '@wait 65',
        *([dialog, '@wait 40'] * 14), '@wait 30', *sample,
        'player.setpos x -195', 'player.setpos y -460', 'player.setpos z 3462', '@wait 10',
        'player.placeatme 104f02 3 160 0', '@wait 12', 'tai', 'player.setangle x 10',
    ]
    for angle in range(0, 360, 45):
        commands.extend([f'player.setangle z {angle}', '@wait 50', *sample])
    return commands + ['@wait 20', *sample] * 45


VATS_INPUTS = ('1750 tap 19\n' +
               ''.join(f'{frame} tap 47\n' for frame in range(1950, 2441, 20)) +
               '2490 tap 28\n2580 tap 18\n2680 tap 28\n2780 click 1\n2880 click 1\n3250 quit\n')


def verify_vats(log):
    if 'R6025' in log or 'pure virtual function call' in log:
        raise SystemExit('Pure virtual function call during VATS (check DoF texture dimensions)')
    after = log.partition('autorun: load GPStart -> ran')[2]
    for token in ('player.placeatme 104f02 3 160 0 -> ran', 'script quit at frame 3250'):
        if token not in after:
            raise SystemExit(f'Missing VATS test event: {token}')
    states = []
    menu = None
    for name, value in re.findall(r'\[fme\] T (GetActiveMenuMode|GetVATSMode) = (\d+)', after):
        if name == 'GetActiveMenuMode':
            menu = int(value)
        elif menu is not None:
            state = (menu, int(value))
            if not states or states[-1] != state:
                states.append(state)
            menu = None
    # Tutorial 1059 may already be dismissed on this save. Require an
    # actual target menu after it, followed by gameplay with VATS inactive.
    start = states.index((1059, 2)) if (1059, 2) in states else 0
    if (1056, 2) not in states[start:] or (0, 0) not in states[states.index((1056, 2), start) + 1:]:
        raise SystemExit(f'Expected VATS targeting followed by cancellation. Saw {states}')
    print('VATS menu and mode', states)


def roundtrip():
    dialog = '@t ClickMenuButton "MessageMenu/MM_Button"'
    check = ['player.getitemcount f', 'getstage 10a214', '@t player.GetEqObj 5']
    return [
        '@keydown 57', '@wait 5', '@keyup 57', '@wait 80', 'load GPStart', '@wait 300',
        *([dialog, '@wait 60'] * 10),
        'player.setpos x -195', 'player.setpos y -460', 'player.setpos z 3462', '@wait 10',
        'player.placeatme 9189c 1 120 0', '@wait 220',
        dialog, '@wait 20', dialog, '@wait 20',
        'player.IsInCombat', 'player.additem f 7', *check, 'save GPCombat', '@wait 120',
        'player.removeitem f 7', 'player.getitemcount f', 'load GPCombat', '@wait 360',
        *check, '@t GetUIFloat "HUDMainMenu/visible"',
    ]


def verify_roundtrip(log):
    # RemoveItem can also print the count before the removal. Check the
    # explicit cap queries only, in the three phases of the test.
    counts = re.findall(r'GetItemCount >> ([\d.]+)\s*\[fme\] autorun: player.getitemcount f -> ran', log)
    if [float(x) for x in counts] != [20, 13, 20]:
        raise SystemExit(f'Expected caps to be restored after reloading GPCombat. Saw {counts}')
    for event in ('written', 'read'):
        if not re.search(rf'co-save {event}: .*GPCombat\.fme', log):
            raise SystemExit(f'Missing GPCombat co-save event {event}')
    after = log.partition('autorun: load GPCombat -> ran')[2]
    for token in ('GetStage >> 10.00', 'player.GetEqObj 5 = form 000E3778',
                  'GetUIFloat "HUDMainMenu/visible" = 1'):
        if token not in after:
            raise SystemExit(f'Missing state after loading GPCombat: {token}')
    print('GPCombat restored caps, quest stage, equipped weapon and HUD')


INPUTS = """1400 tap 33
1740 button 1 down
1920 tap 54
2060 button 1 up
2180 click 0
2300 tap 60
2450 tap 61
2590 tap 15
2720 tap 1
2840 tap 1
3100 click 0
3200 click 0
3900 quit
"""


def verify(log):
    for token in ('co-save read:', 'ln_ISControl.txt (postloadgame)', 'GetStage >> 10.00',
                  'GetItemCount >> 13.00', 'player.GetEqObj 5 = form 000E3778',
                  'GetUIFloat "HUDMainMenu/visible" = 1', 'GetPCUsingIronSights = 1',
                  'player.GetNifBlockScale "##trm" 2 = 1', 'script quit at frame 3900'):
        if token not in log:
            raise SystemExit(f'Missing gameplay result: {token}')
    editor = re.findall(r'T IsComponentLoaded "HUDMainMenu/ISControl" = ([01])', log)
    if '10' not in ''.join(editor):
        raise SystemExit('ISControl did not open and close')
    health = [float(x) for x in re.findall(r'GetActorValue: Health >> ([\d.]+)', log)]
    ammo = [float(x) for x in re.findall(r'GetItemCount >> ([\d.]+)', log)]
    if len(health) < 2 or health[-1] >= health[0] or len(ammo) < 3 or ammo[-1] >= ammo[1]:
        raise SystemExit('Combat did not reduce health and ammunition')
    menus = re.findall(r'T GetActiveMenuMode = (\d+)', log)
    if not re.search(r'1002 .*1023 .*0 .*1013 .*0', ' '.join(menus)):
        raise SystemExit(f'Expected inventory, data, game, pause, game. Saw {menus}')
    print('Menu sequence', menus)
    print('Health', health, 'item counts', ammo)


# ---- Caravan settlement / FME string growth replay ------------------------------------------------
CARAVAN_BEFORE_SAVE = 'VNV6ACaravanBefore'
CARAVAN_SETTLED_SAVE = 'VNV6ACaravanSettled'
CARAVAN_INPUT_EVENTS = (
    (0, 'tap 30'),
    *((100 + 100 * k, 'tap 205') for k in range(29)),
    *((150 + 100 * k, 'tap 30') for k in range(29)),
    (4400, 'quit'),
)


def _caravan_pick_script(name, needle):
    return '\n'.join([
        f'scn {name}',
        'begin Function {}',
        '  int ok',
        '  int i',
        '  int n',
        '  string_var p',
        '  string_var s',
        '  let n := GetUIFloat "DialogMenu/DM_TopicList/childcount"',
        '  PrintC "CVDLG mode=%d count=%g" (GetActiveMenuMode) n',
        '  let i := 3',
        '  while i <= n',
        '    let p := "DialogMenu/DM_TopicList/*:" + $i + "/ListItemText/string"',
        '    let s := GetUIString $p',
        '    PrintC "CVDLG idx=%d txt=%z" i s',
        f'    if eval (sv_Find "{needle}" s) >= 0',
        '      let p := "DialogMenu/DM_TopicList/*:" + $i',
        '      let ok := ClickMenuButton $p',
        '      PrintC "CVDLG click=%d ok=%g" i ok',
        '      break',
        '    endif',
        '    let i += 1',
        '  loop',
        'end',
        '',
    ])


def _caravan_probe_script(name, label):
    lines = [
        f'scn {name}',
        'begin Function {}',
        f'  PrintC "{label} mode=%d caps=%d ringo=%d deck=%d" (GetActiveMenuMode) '
        '(PlayerRef.GetItemCount Caps001) (RingoRef.GetItemCount Caps001) '
        '(PlayerRef.GetItemCount CaravanDeck)',
    ]
    if label == 'CVB':
        lines.append(
            '  PrintC "CVBOARD visible=%g" '
            '(GetUIFloat "CaravanMenu/NOGLOW_BRANCH/CDG_MainRect/visible")')
    lines += ['end', '']
    return '\n'.join(lines)


def caravan(directory):
    """Write the Caravan fixture scripts and return (autorun lines, input text)."""
    directory = Path(directory).resolve()
    directory.mkdir(parents=True, exist_ok=True)
    scripts = {
        'caravan-talk.gek': 'scn CaravanTalk\nbegin Function {}\n  RingoRef.Activate PlayerRef\nend\n',
        'caravan-notenemy.gek': _caravan_pick_script('CaravanNotEnemy', 'not an enemy'),
        'caravan-rules.gek': _caravan_pick_script('CaravanRules', 'rules of Caravan'),
        'caravan-play.gek': _caravan_pick_script('CaravanPlay', 'play'),
        'caravan-before.gek': _caravan_probe_script('CaravanBeforeProbe', 'CVB'),
        'caravan-settled.gek': _caravan_probe_script('CaravanSettledProbe', 'CVS'),
        'caravan-reload.gek': _caravan_probe_script('CaravanReloadProbe', 'CVR'),
    }
    for name, text in scripts.items():
        (directory / name).write_text(text)

    def ge(name):
        return str(directory / name)

    lines = []

    def add(line):
        lines.append(line)

    def wait(frames):
        nonlocal frame
        add(f'@wait {frames}')
        frame += frames

    # Frame accounting matches FME_AUTORUN_FRAME=600 and the absolute input frames below.
    frame = 600
    add('@keydown 57'); wait(5); add('@keyup 57'); wait(90)
    add('load GPStart'); wait(450)
    add('@t ClickMenuButton "MessageMenu/MM_Button"'); wait(20)
    add('coc GSGasStationInterior'); wait(220)
    add('player.moveto 00104c7d'); wait(60)
    add(f'save {CARAVAN_BEFORE_SAVE}'); wait(40)
    add(f'@script {ge("caravan-talk.gek")}'); wait(200)
    add('@t ClickMenuButton "DialogMenu/DM_ClickRect"'); wait(80)
    add('@t ClickMenuButton "DialogMenu/DM_ClickRect"'); wait(80)
    add(f'@script {ge("caravan-notenemy.gek")}'); wait(150)
    add('@t ClickMenuButton "DialogMenu/DM_ClickRect"'); wait(100)
    add('@t ClickMenuButton "DialogMenu/DM_ClickRect"'); wait(100)
    add(f'@script {ge("caravan-rules.gek")}'); wait(120)
    for _ in range(5):
        add('@t ClickMenuButton "DialogMenu/DM_ClickRect"'); wait(80)
    add(f'@script {ge("caravan-play.gek")}'); wait(80)
    add('@t ClickMenuButton "DialogMenu/DM_ClickRect"'); wait(140)
    add('@t ClickMenuButton "CaravanMenu/NOGLOW_BRANCH/CBM_MainRect/CBM_ButtonRect/CBM_AutoMatchButton"'); wait(60)
    add('@t ClickMenuButton "CaravanMenu/NOGLOW_BRANCH/CBM_MainRect/CBM_ButtonRect/CBM_AcceptButton"'); wait(100)
    input_base = frame + 40
    play_btn_frame = input_base + 3150
    assert frame < play_btn_frame
    wait(play_btn_frame - frame)
    add('@t ClickMenuButton "CaravanMenu/NOGLOW_BRANCH/CDM_MainRect/CDM_ButtonRect/CDM_PlayButton"'); wait(120)
    add(f'@script {ge("caravan-before.gek")}'); wait(20)
    add('@t ClickMenuButton "CaravanMenu/NOGLOW_BRANCH/CDG_MainRect/CGM_ButtonRect/CGM_ForfeitGameButton"')
    wait(80)
    add('@t ClickMenuButton "MessageMenu/NOGLOW_BRANCH/MM_MainRect/MM_ButtonList/MM_Button:0"')
    wait(120)
    add('@t CloseAllMenus'); wait(80)
    add(f'@script {ge("caravan-settled.gek")}'); wait(20)
    add(f'save {CARAVAN_SETTLED_SAVE}'); wait(180)
    add(f'load {CARAVAN_SETTLED_SAVE}'); wait(450)
    add('@t ClickMenuButton "MessageMenu/MM_Button"'); wait(20)
    add(f'@script {ge("caravan-reload.gek")}'); wait(20)
    inputs = ''.join(f'{input_base + offset} {action}\n'
                     for offset, action in sorted(CARAVAN_INPUT_EVENTS))
    return lines, inputs


def parse_fme_strings(text):
    """Count live S records and Aggression records in a text FME co-save."""
    total = aggression = 0
    mods = {}
    for line in text.splitlines():
        if line.startswith('M '):
            parts = line.split(' ', 2)
            if len(parts) == 3:
                try:
                    mods[int(parts[1])] = parts[2]
                except ValueError:
                    pass
        elif line.startswith('S '):
            parts = line.split(' ', 3)
            if len(parts) < 4:
                continue
            total += 1
            if parts[3] == 'Aggression':
                aggression += 1
    return total, aggression, mods


def verify_caravan(log, before_save=None, settled_save=None, max_growth=4096,
                   max_aggression_growth=64):
    """Verify a prepared Caravan replay log, settlement transfer and string growth."""
    if re.search(r'\[trap\]|\bTRAP (?:\(thread|at )|\bCRASH\b|\bR6025\b|FD000021|ExitProcess\(3\)', log, re.I):
        raise SystemExit('Runtime failure marker present in Caravan log')

    def marker(label):
        values = re.findall(
            rf'\[fme\] (?:game )?console: {label} mode=(\d+) caps=(-?\d+) ringo=(-?\d+) deck=(-?\d+)',
            log)
        if not values:
            raise SystemExit(f'Missing Caravan probe {label}')
        unique = {tuple(map(int, value)) for value in values}
        if len(unique) != 1:
            raise SystemExit(f'Inconsistent Caravan probe {label}: {sorted(unique)}')
        return next(iter(unique))

    before_mode, caps_before, ringo_before, _ = marker('CVB')
    if before_mode != 1083:
        raise SystemExit(f'Caravan board did not open before settlement (menu {before_mode})')
    if caps_before <= 0:
        raise SystemExit(f'Caravan replay started with no caps ante: {caps_before}')
    settled_mode, caps_settled, ringo_settled, _ = marker('CVS')
    if settled_mode != 0:
        raise SystemExit(f'Caravan settlement did not return to gameplay (menu {settled_mode})')
    caps_lost = caps_before - caps_settled
    if caps_settled < 0 or caps_lost <= 0:
        raise SystemExit(
            f'Caravan forfeit did not settle positive caps transfer: '
            f'{caps_before}->{caps_settled}')
    if ringo_settled != ringo_before + caps_lost:
        raise SystemExit(
            f'Caravan cap transfer mismatch: player {caps_before}->{caps_settled}, '
            f'Ringo {ringo_before}->{ringo_settled}')
    reload_mode, caps_reload, ringo_reload, _ = marker('CVR')
    if reload_mode != 0 or caps_reload != caps_settled or ringo_reload != ringo_settled:
        raise SystemExit(
            f'Caravan reload did not restore settled state: menu={reload_mode} '
            f'caps={caps_reload} ringo={ringo_reload}')

    before_re = re.compile(
        rf'\[fme\] co-save written: .*[/\\]{re.escape(CARAVAN_BEFORE_SAVE)}\.fme '
        rf'\((\d+) strings,')
    settled_re = re.compile(
        rf'\[fme\] co-save written: .*[/\\]{re.escape(CARAVAN_SETTLED_SAVE)}\.fme '
        rf'\((\d+) strings,')
    read_re = re.compile(
        rf'\[fme\] co-save read: .*[/\\]{re.escape(CARAVAN_SETTLED_SAVE)}\.fme '
        rf'\((\d+) strings,')
    before_write = before_re.search(log)
    settled_write = settled_re.search(log)
    if not before_write:
        raise SystemExit('Missing pre-settlement co-save write for string-growth baseline')
    if not settled_write:
        raise SystemExit('Missing settled co-save write (Caravan did not save after settlement)')
    load_match = re.search(rf'\[fme\] autorun: load {re.escape(CARAVAN_SETTLED_SAVE)} -> ran', log)
    if not load_match or load_match.start() < settled_write.start():
        raise SystemExit('Missing post-settlement reload of the settled save')
    reads = [m for m in read_re.finditer(log) if m.start() > load_match.start()]
    if not reads:
        raise SystemExit('Stale or incomplete Caravan reload: no co-save read after reload')
    reload_read = reads[0]
    cvb_pos = re.search(r'\[fme\] (?:game )?console: CVB ', log)
    cvs_pos = re.search(r'\[fme\] (?:game )?console: CVS ', log)
    cvr_pos = re.search(r'\[fme\] (?:game )?console: CVR ', log)
    if not (cvb_pos and cvs_pos and cvr_pos):
        raise SystemExit('Missing ordered Caravan markers')
    if not (before_write.start() < cvs_pos.start() and
            cvb_pos.start() < cvs_pos.start() < settled_write.start() <
            load_match.start() < reload_read.start() < cvr_pos.start()):
        raise SystemExit('Caravan settlement/reload markers are out of order (stale or incomplete reload)')
    before_strings = int(before_write[1])
    after_strings = int(settled_write[1])
    reload_strings = int(reload_read[1])
    if reload_strings != after_strings:
        raise SystemExit(
            f'Reloaded co-save string count {reload_strings} differs from written {after_strings}')
    growth = after_strings - before_strings
    if growth > max_growth:
        raise SystemExit(
            f'Caravan co-save string growth {growth} exceeds {max_growth} '
            f'({before_strings} -> {after_strings})')

    if (before_save is None) != (settled_save is None):
        raise SystemExit('Pass both pre-settlement and settled co-save files, or neither')
    if before_save is not None:
        before_total, before_agg, _ = parse_fme_strings(before_save)
        after_total, after_agg, _ = parse_fme_strings(settled_save)
        if before_total != before_strings or after_total != after_strings:
            raise SystemExit(
                f'Co-save files disagree with log counts: before {before_total}/{before_strings}, '
                f'settled {after_total}/{after_strings}')
        agg_growth = after_agg - before_agg
        if agg_growth > max_aggression_growth:
            raise SystemExit(
                f'Caravan Aggression string growth {agg_growth} exceeds {max_aggression_growth} '
                f'({before_agg} -> {after_agg})')
    print(f'Caravan caps {caps_before}->{caps_settled}, Ringo {ringo_before}->{ringo_settled}; '
          f'co-save strings {before_strings}->{after_strings} (growth {growth}); reload verified')


def render_start(extended):
    dismiss = ['@t ClickMenuButton "MessageMenu/MM_Button"', '@wait 35']
    return ['@keydown 57', '@wait 5', '@keyup 57', '@wait 90', 'load GPStart', '@wait 100',
            *(dismiss * (0 if extended else 32)), 'tdetect']


def depth_replay(extended):
    """Use VATScamDOFCloseBlur and move the camera through the lake off Callville Bay."""
    return [
        *render_start(extended), 'tgm', 'set gamehour to 12', 'coc CallvilleBay', '@wait 300',
        'player.setangle x 12', 'player.setangle z 90', '@wait 160', 'player.getpos z', '@shot',
        'imod 00053bcd', '@wait 180', '@shot', 'rimod 00053bcd', '@wait 150', '@shot',
        'tcl', 'player.setpos x 69800', 'player.setpos y 66950', 'player.setpos z 2920',
        '@wait 210', 'player.getpos x', 'player.getpos y', 'player.getpos z', '@shot',
        'player.setpos z 2370', '@wait 280', 'player.getpos z', '@shot',
        'player.setpos z 2920', '@wait 220', 'player.getpos z', '@shot',
        'player.setpos x 67391', 'player.setpos y 68741', 'player.setpos z 2740', 'tcl',
        '@wait 190', 'player.getpos z', '@t GetActiveMenuMode', '@shot',
    ]


def render(extended):
    """Visit three exteriors from the saloon save, then return to the saloon."""
    sample = ['player.IsInInterior', 'player.getpos x', 'player.getpos y', 'player.getpos z',
              '@t GetActiveMenuMode']
    return [
        *render_start(extended), 'set gamehour to 12', 'player.moveto 0010636F', '@wait 250',
        *sample, 'player.getav health', 'player.setangle x 0', 'player.setangle z 180',
        '@wait 160', '@shot', 'player.setangle z 270', '@wait 140', '@shot',
        'coc CallvilleBay', '@wait 270', *sample, 'player.setangle x 12', 'player.setangle z 90',
        '@wait 160', '@shot', 'player.setangle z 190', '@wait 170', '@shot',
        'coc GoodspringsSource', '@wait 260', *sample, 'player.setangle x 12',
        'player.setangle z 235', 'player.additem 432d 1', 'player.additem 29371 200',
        'player.equipitem 432d 0 1', '@wait 120', '@t player.GetEqObj 5',
        'player.getitemcount 29371', '@shot', '@wait 520', '@shot', 'player.getitemcount 29371',
        'player.moveto 0010618E', '@wait 150',
        # Keep the camera on the open floor, away from the COC marker.
        'player.setpos x -195', 'player.setpos y -460', 'player.setpos z 3462',
        'player.setangle z 270', 'player.setangle x 0', '@wait 160', *sample, '@shot', '@wait 200',
    ]


def render_inputs(extended):
    # Account for Base's DLC message queue before firing the Flamer.
    offset = 0 if extended else 1120
    return ''.join(f'{frame + offset} {action}\n' for frame, action in (
        (2950, 'tap 19'), (3150, 'button 0 down'), (3300, 'button 0 up'), (4500, 'quit')))


LIGHTING_SPAWN = (
    'player.placeatme 3D5B0 1 100 90', '@wait 8',
    'player.placeatme E89EA 1 120 180', '@wait 8',
    'player.placeatme E849C 1 140 270', '@wait 8',
    'player.placeatme 9213D 1 100 0', '@wait 8',
    'player.placeatme 76D9E 1 120 45', '@wait 8',
)


def lighting(extended):
    """Night exterior scenes with actual spawned LIGH scene point lights."""
    dismiss = ['@t ClickMenuButton "MessageMenu/MM_Button"', '@wait 35']
    sample = ['player.IsInInterior', 'player.getpos x', 'player.getpos y', 'player.getpos z',
              '@t GetActiveMenuMode']
    return [
        '@keydown 57', '@wait 5', '@keyup 57', '@wait 90', 'load GPStart', '@wait 100',
        *(dismiss * (0 if extended else 32)),
        'tdetect', 'set gamehour to 22', 'player.moveto 0010636F', '@wait 210',
        *sample, 'player.setangle x 0', 'player.setangle z 180', '@wait 140', '@shot',
        *LIGHTING_SPAWN, '@wait 160', '@shot',
        'player.setangle z 270', '@wait 140', '@shot',
        'coc GoodspringsSource', '@wait 230', *sample,
        'player.setangle x 12', 'player.setangle z 235', '@wait 140', '@shot',
        *LIGHTING_SPAWN[:8], '@wait 150', '@shot',
        'player.setangle z 55', '@wait 130', '@shot',
        'player.getav health',
    ]


def lighting_inputs(extended):
    lines = lighting(extended)
    wait = sum(int(m.group(1)) for m in (re.match(r'@wait (\d+)', line) for line in lines) if m)
    return f'{600 + wait + 1145} quit\n'


def verify_render_scenes(log, extended):
    stages = [
        ('player.moveto 0010636F', 'not', (-67722, 3619, 8394), 2),
        ('coc CallvilleBay', 'not', (67391, 68741, 2740), 2),
        ('coc GoodspringsSource', 'not', (-63157, -16491, 6804), 2),
        ('player.moveto 0010618E', 'in', (-195, -460, 3462), 1),
    ]
    rest = log.partition('autorun: load GPStart -> ran')[2]
    for i, (command, location, expected, shots) in enumerate(stages):
        rest = rest.partition(f'autorun: {command} -> ran')[2]
        scene = rest.partition(f'autorun: {stages[i+1][0]} -> ran')[0] if i + 1 < len(stages) else rest
        if f'is {location} an Interior' not in scene or 'T GetActiveMenuMode = 0\n' not in scene:
            raise SystemExit(f'Missing or blocked render location after {command}')
        coords = dict(re.findall(r'GetPos: ([XYZ]) >> ([-.0-9]+)', scene))
        tolerance = 12 if location == 'in' else 256
        if any(k not in coords or abs(float(coords[k]) - v) > tolerance for k, v in zip('XYZ', expected)):
            raise SystemExit(f'Unexpected position after {command}: {coords}')
        if scene.count('autorun: screenshot requested') != shots:
            raise SystemExit(f'Incomplete capture sequence after {command}')
        if command == 'coc GoodspringsSource':
            fuel = [float(x) for x in re.findall(
                r'GetItemCount >> ([\d.]+)\s*\[fme\] autorun: player.getitemcount 29371 -> ran', scene)]
            if 'player.GetEqObj 5 = form 0000432D' not in scene or len(fuel) != 2 or fuel[0] <= fuel[1]:
                raise SystemExit(f'Flamer did not fire at Goodsprings Source. Fuel samples {fuel}')
            print('Flamer fuel', fuel)
    if f'script quit at frame {4500 if extended else 5620}' not in rest:
        raise SystemExit('Incomplete render replay')


VPP_SOFT_SHADERS = {
    'nolighttexsoft.pso', 'nolightvconlysoft.pso', 'nolighttexvcsoft.pso',
    'nolighttexvcpmasoft.pso', 'nolightmatsoft.pso',
}
VPP_BASE_SHADERS = {
    'nolightmat.pso', 'nolighttex.pso', 'nolighttexvc.pso',
    'nolighttexvcpma.pso', 'nolightvconly.pso',
}
VPP_SHADERS = ({f'nolight{i:03d}.vso' for i in range(20)} | VPP_BASE_SHADERS |
               VPP_SOFT_SHADERS)


def verify_particle_load_and_trace(log, loaded, extended, reverse_z, particles_on,
                                   require_trace=False):
    soft = {name for name in loaded if name in VPP_SOFT_SHADERS}
    particle = set(loaded) & VPP_SHADERS
    pso = soft | (set(loaded) & VPP_BASE_SHADERS)
    if extended and particles_on:
        if soft != VPP_SOFT_SHADERS:
            raise SystemExit(f'Missing particle soft pixel shaders: {sorted(VPP_SOFT_SHADERS - soft)}')
        if particle != VPP_SHADERS:
            raise SystemExit(f'Missing particle shaders: {sorted(VPP_SHADERS - particle)}')
    elif not extended:
        if pso:
            raise SystemExit(f'Particle pixel shaders loaded on Base: {sorted(pso)}')
        if not reverse_z and particle:
            raise SystemExit(f'Particle vertex shaders loaded on Base Forward-Z: {sorted(particle)}')
    else:
        if particle:
            raise SystemExit(f'Particle shaders loaded with VanillaPlusParticles=0: {sorted(particle)}')
    vpp = re.findall(r'\[fme\] vpp: ([^\r\n]*)', log)
    if not vpp:
        if require_trace:
            raise SystemExit('Missing FME_VPP_TRACE=1 output')
        return
    if not (extended and particles_on):
        raise SystemExit(f'Particle trace emitted with the provider off: {vpp[:3]}')
    loads = [line for line in vpp if line.startswith('shaders loaded=')]
    if not loads or any(line != 'shaders loaded=5 failed=0' for line in loads):
        raise SystemExit(f'Unexpected particle shader load trace: {loads[:5]}')
    expected_rev = '1' if reverse_z else '0'
    updates = [line for line in vpp if line.startswith('update ')]
    for line in updates:
        match = re.search(r'\brev=([01])\b', line)
        if not match or match.group(1) != expected_rev or 'soft=1' not in line:
            raise SystemExit(f'Particle update trace disagrees with depth convention: {line}')
    bound = set()
    swapped = set()
    locked = packed = False
    for line in vpp:
        if line.startswith('setup '):
            match = re.search(r'pass=(\d+) stage=(\d+) depth=1', line)
            if not match or not 66 <= int(match[1]) <= 87 or int(match[2]) == 0:
                raise SystemExit(f'Bad particle setup trace: {line}')
            bound.add(int(match[1]))
        elif line.startswith('update '):
            match = re.match(r'update pass=(\d+) soft=1 swap=([0-4])\b', line)
            if match and int(match[1]) in bound:
                swapped.add(int(match[1]))
        elif line.startswith('lock '):
            match = re.match(r'lock tex=([01]) in=(\d+) out=(\d+)', line)
            if not match:
                raise SystemExit(f'Bad particle lock trace: {line}')
            tex, size, out = (int(x) for x in match.groups())
            expected = (size // 40) * 44 if tex else (size // 36) * 40
            if size % (40 if tex else 36) or out != expected:
                raise SystemExit(f'Bad particle lock scaling: {line}')
            locked |= size > 0
        elif line.startswith('pack points '):
            match = re.match(r'pack points mode=([01]) count=\d+ stride=(\d+)', line)
            if not match or int(match.group(2)) != (44 if match.group(1) == '1' else 40):
                raise SystemExit(f'Bad particle point pack trace: {line}')
            packed |= 'count=0 ' not in line
        elif line.startswith('pack strips '):
            match = re.match(r'pack strips strips=\d+ verts=\d+ indices=\d+ stride=(\d+)', line)
            if not match or int(match.group(1)) not in (40, 44):
                raise SystemExit(f'Bad particle strip pack trace: {line}')
            packed |= 'verts=0 ' not in line
    if require_trace:
        if 'stages passes=22' not in vpp:
            raise SystemExit('Missing particle stages')
        if not swapped:
            raise SystemExit('No successful soft shader swap following depth setup for the same pass')
        if not (locked and packed):
            raise SystemExit('Missing nonempty particle lock or packed vertices')
    print('Particle trace', len(updates), 'updates',
          sum(line.startswith('setup ') for line in vpp), 'setups',
          sum(line.startswith('lock ') for line in vpp), 'locks',
          sum(line.startswith('pack ') for line in vpp), 'packs')


def verify_render_config(log, extended, reverse_z, particles_on):
    if re.search(r'\[trap\]|\bTRAP (?:\(thread|at )|\bCRASH\b|\bR6025\b|FD000021|ExitProcess\(3\)', log, re.I):
        raise SystemExit('Runtime failure marker present in render log')
    expected_particles = 1 if particles_on else 0
    expected_phase5 = (f'DepthResolve=1, VanillaPlusTerrain=1, '
                       f'VanillaPlusParticles={expected_particles}')
    phase5 = re.findall(r'native phase5:\s*([^\r\n]*)', log)
    if phase5 != [expected_phase5]:
        raise SystemExit(f'Expected native phase5 {expected_phase5}. Saw {phase5}')
    # A headless launch can mount all mod folders while still using a vanilla
    # plugins.txt. Verify both the VFS order and the files actually read by FME.
    profile = 'Viva New Vegas Extended' if extended else 'Viva New Vegas'
    count = 43 if extended else 22
    active = re.findall(r'\[modmgr\] game=FalloutNV profile=(.*?) mods=\d+ plugins=(\d+)', log)
    scanned = re.findall(r'source scripts: \d+ editor IDs from (\d+) plugins', log)
    if active != [(profile, str(count))] or str(count) not in scanned:
        raise SystemExit(f'Expected {profile} with {count} plugins. Active {active}, scanned {scanned}')
    phase3 = re.search(
        r'native phase3: shader loader (\d+), LODFlickerFix (\d+), '
        r'unsafe shaders (\d+), local map res (\d+)', log)
    if not phase3:
        raise SystemExit('Missing native phase3 render configuration line')
    loader, lod, unsafe, maps = (int(x) for x in phase3.groups())
    scene_depth = re.findall(r'\[scene-fx\] frame=.*?reverse_z=(\d+)', log)
    if set(scene_depth) != {str(int(reverse_z))}:
        raise SystemExit(f'SceneFX and the game disagree on depth convention {scene_depth}')
    if loader != 1:
        raise SystemExit(f'Expected shader loader 1, saw {loader}')
    if lod != int(reverse_z):
        raise SystemExit(f'Expected LODFlickerFix {int(reverse_z)}, saw {lod}')
    if unsafe != 0:
        raise SystemExit(f'Expected unsafe shaders 0, saw {unsafe}')
    expected_maps = 512 if extended else 0
    if maps != expected_maps:
        raise SystemExit(f'Expected local map res {expected_maps}, saw {maps}')


def verify_depth(log, extended, reverse_z):
    verify_render_config(log, extended, reverse_z, extended)
    rev = int(reverse_z)
    rest = log.partition('autorun: load GPStart -> ran')[2]
    shots = 'autorun: screenshot requested'
    if f'depth: underwater=0 first_alpha=1 rev={rev} intz=1' not in log.partition('autorun: coc CallvilleBay')[0]:
        raise SystemExit('Missing initial dry depth sample (enable FME_DEPTH_TRACE=1)')
    segments = []
    for command in ('coc CallvilleBay', 'imod 00053bcd', 'rimod 00053bcd',
                    'player.setpos z 2920', 'player.setpos z 2370', 'player.setpos z 2920',
                    'player.setpos z 2740'):
        before, marker, rest = rest.partition(f'autorun: {command} -> ran')
        if not marker:
            raise SystemExit(f'Missing depth replay command {command}')
        segments.append(before)
    _, pier, focus, restored, surface, submerged, emerged = segments
    samples = re.findall(r'depth: ISDOF rev=(\d) near=(\S+) far=(\S+) c2=(\S+)', focus)
    if not samples or any(s.count(shots) != 1 for s in (pier, focus, restored, surface, submerged, emerged, rest)):
        raise SystemExit('Missing ISDOF samples or shot during depth replay')
    if 'GetPos: X >> 69800.00' not in surface or 'GetPos: Y >> 66950.00' not in surface:
        raise SystemExit('Camera did not reach the lake')
    for flag, near, far, values in samples:
        n, f = float(near), float(far)
        c2 = list(map(float, values.split(',')))
        expected = [-1e8, n if rev else f, f - n if rev else n - f, n * f]
        if (int(flag) != rev or not 0 < n < f or len(c2) != 4 or
                not all(math.isclose(x, y, rel_tol=2e-5) for x, y in zip(c2, expected))):
            raise SystemExit(f'Invalid ISDOF depth parameters {flag, n, f, c2}')
    for scene, z in ((surface, 2920), (submerged, 2370), (emerged, 2920), (rest, 2740)):
        if f'GetPos: Z >> {z}.00' not in scene:
            raise SystemExit(f'Missing camera position sample at z={z}')
    for scene, wet in ((submerged, 1), (emerged, 0)):
        if f'depth: underwater={wet} first_alpha={1-wet} rev={rev} intz=1' not in scene:
            raise SystemExit(f'Missing depth transition to underwater={wet}')
    if 'T GetActiveMenuMode = 0\n' not in rest or f'script quit at frame {3400 if extended else 4520}' not in rest:
        raise SystemExit('Failed to return to gameplay on the pier')
    print(f'ISDOF samples={len(samples)} reverse_z={rev}, submerged and returned to the pier')


def verify_flamer_recording(path):
    """Catch the UBYTE4 white flare in the Extended Goodsprings Source replay."""
    # The input script holds fire from frame 3150 to 3300. Sample the burst and
    # its immediate tail. This deliberately tests gross clipping, not exact RGB.
    stream = subprocess.check_output([
        'ffmpeg', '-nostdin', '-loglevel', 'error', '-threads', '2', '-i', str(path),
        '-vf', "select='between(n,3180,3320)*not(mod(n,10))',scale=160:90:flags=area",
        '-frames:v', '15', '-fps_mode', 'passthrough', '-pix_fmt', 'rgb24', '-f', 'rawvideo', '-',
    ])
    pixels = 160 * 90
    stride = pixels * 3
    if len(stream) != 15 * stride:
        raise SystemExit('Incomplete Flamer recording')
    warm = white = 0
    for offset in range(0, len(stream), stride):
        frame = stream[offset:offset + stride]
        colors = list(zip(frame[0::3], frame[1::3], frame[2::3]))
        warm = max(warm, sum(r > 220 and g >= 90 and b < 150 and r - b > 70 for r, g, b in colors))
        white = max(white, sum(min(rgb) > 245 for rgb in colors))
    print(f'Flamer peak warm={warm} white={white} of {pixels} pixels')
    if white > pixels // 10 or warm < pixels // 100:
        raise SystemExit('Check the Flamer recording for clipping or a missing flame')


def verify_render(log, extended, reverse_z, particles_expected=True, require_trace=False):
    """Check the replay and shader trace. Inspect the recorded frames separately."""
    particles_on = extended and particles_expected
    verify_render_config(log, extended, reverse_z, particles_on)
    verify_render_scenes(log, extended)
    if 'GetActorValue: Health >>' not in log:
        raise SystemExit('Missing health sample in exterior')
    loaded = sorted({name.lower() for name in re.findall(
        r'shader loader: loaded Data/Shaders/Loose/([^\s/]+)\s+\(\d+ bytes\)', log, re.I)})
    gdecal = [name for name in loaded if name.startswith('gdecal')]
    hdr = [name for name in loaded if name.startswith('ishdrblendinshader')]
    if gdecal != ['gdecal.pso', 'gdecal.vso']:
        raise SystemExit(f'Incomplete GDECAL override {gdecal}')
    if extended and set(hdr) != {f'ishdrblendinshader{variant}.{stage}'
                                 for variant in ('', 'cin', 'cinam') for stage in ('vso', 'pso')}:
        raise SystemExit(f'Incomplete Extended HDR blend overrides {hdr}')
    if not extended and hdr:
        raise SystemExit(f'HDR blend override loaded in Base: {hdr}')
    # Phase 5A: the native Depth Resolve, Vanilla Plus Terrain and Vanilla Plus Particles providers
    # unlock their shaders in both conventions; Base keeps the particle provider off.
    isdof = sorted(n for n in loaded if n.startswith('isdof'))
    if isdof != ['isdof.pso', 'isdof.vso']:
        raise SystemExit(f'Incomplete Depth Resolve shaders: {isdof}')
    terrain = {n for n in loaded if n.startswith('sls2')}
    expected_terrain = {
        'sls2002.vso', 'sls2003.pso', 'sls2080.vso', 'sls2082.pso',
        'sls2100.vso', *(f'sls{n}.pso' for n in range(2092, 2147, 2)),
    }
    missing_terrain = expected_terrain - terrain
    if missing_terrain:
        raise SystemExit(f'Missing terrain shaders: {sorted(missing_terrain)}')
    if not reverse_z and terrain - expected_terrain:
        raise SystemExit(f'Unexpected terrain shaders: {sorted(terrain - expected_terrain)}')
    verify_particle_load_and_trace(log, loaded, extended, reverse_z, particles_expected, require_trace)
    if not extended:
        expected_loaded = 252 if reverse_z else 37
    elif particles_expected:
        expected_loaded = 268 if reverse_z else 73
    else:
        expected_loaded = 238 if reverse_z else 43
    if len(loaded) != expected_loaded:
        raise SystemExit(f'Expected {expected_loaded} loose shaders, saw {len(loaded)}')
    non_standalone = [name for name in loaded
                      if not (name.startswith('gdecal') or name.startswith('ishdrblendinshader'))]
    allowed_forward = ('isdof', 'sls2') if not particles_on else ('isdof', 'sls2', 'nolight')
    if not reverse_z and any(not n.startswith(allowed_forward) for n in non_standalone):
        raise SystemExit(f'Unexpected non-standalone shaders loaded without Reverse-Z: {non_standalone[:5]}')
    print('Loaded loose shaders', len(loaded))
    print('GDECAL shaders', gdecal)
    print('ISHDRBLENDINSHADER shaders', hdr)
    print('Non-standalone shaders', len(non_standalone))


def verify_lighting(log, extended, reverse_z, terrain, particles_expected=True):
    """Validate a night exterior point-light replay and its bounded trace."""
    if re.search(r'\[trap\]|\bTRAP (?:\(thread|at )|\bCRASH\b|\bR6025\b', log, re.I):
        raise SystemExit('Runtime failure marker present in lighting log')
    particles_on = extended and particles_expected
    expected_phase5 = (f'DepthResolve=1, VanillaPlusTerrain={1 if terrain else 0}, '
                       f'VanillaPlusParticles={1 if particles_on else 0}')
    phase5 = re.findall(r'native phase5:\s*([^\r\n]*)', log)
    if phase5 != [expected_phase5]:
        raise SystemExit(f'Expected native phase5 {expected_phase5}, saw {phase5}')
    profile = 'Viva New Vegas Extended' if extended else 'Viva New Vegas'
    count = 43 if extended else 22
    active = re.findall(r'\[modmgr\] game=FalloutNV profile=(.*?) mods=\d+ plugins=(\d+)', log)
    if active != [(profile, str(count))]:
        raise SystemExit(f'Expected {profile} with {count} plugins, saw {active}')
    phase3 = re.search(
        r'native phase3: shader loader (\d+), LODFlickerFix (\d+), '
        r'unsafe shaders (\d+), local map res (\d+)', log)
    if not phase3:
        raise SystemExit('Missing native phase3 render configuration line')
    loader, lod, unsafe, maps = (int(x) for x in phase3.groups())
    if loader != 1 or lod != int(reverse_z) or unsafe != 0 or maps != (512 if extended else 0):
        raise SystemExit(f'Unexpected phase3 config {phase3.groups()}')
    if re.findall(r'\[scene-fx\] frame=.*?reverse_z=(\d+)', log) and \
            set(re.findall(r'\[scene-fx\] frame=.*?reverse_z=(\d+)', log)) != {str(int(reverse_z))}:
        raise SystemExit('SceneFX depth convention disagrees with LODFlickerFix')

    rest = log.partition('autorun: load GPStart -> ran')[2]
    if 'autorun: set gamehour to 22 -> ran' not in rest:
        raise SystemExit('Missing night-time gamehour setting')
    for command, expected in (
        ('player.moveto 0010636F', (-67722, 3619, 8394)),
        ('coc GoodspringsSource', (-63157, -16491, 6804)),
    ):
        if f'autorun: {command} -> ran' not in rest:
            raise SystemExit(f'Missing lighting location {command}')
        section = rest.partition(f'autorun: {command} -> ran')[2]
        next_cmd = 'coc GoodspringsSource' if command.startswith('player.moveto') else 'player.getav health'
        section = section.partition(f'autorun: {next_cmd} -> ran')[0]
        if ' is not an Interior' not in section or 'T GetActiveMenuMode = 0\n' not in section:
            raise SystemExit(f'Lighting scene after {command} was not exterior gameplay')
        coords = dict(re.findall(r'GetPos: ([XYZ]) >> ([-.0-9]+)', section))
        if any(k not in coords or abs(float(coords[k]) - v) > 256 for k, v in zip('XYZ', expected)):
            raise SystemExit(f'Unexpected position after {command}: {coords}')
    if rest.count('autorun: screenshot requested') != 6:
        raise SystemExit('Incomplete lighting capture sequence')
    if 'script quit at frame ' not in log:
        raise SystemExit('Incomplete lighting replay')
    placed = re.findall(r'autorun: player\.placeatme ([0-9A-Fa-f]+) .* -> ran', rest)
    if len(placed) != 9 or any(x.upper() not in
                               {'3D5B0', 'E89EA', 'E849C', '9213D', '76D9E'} for x in placed):
        raise SystemExit(f'Missing spawned exterior LIGH scene lights: {placed}')

    loaded = sorted({name.lower() for name in re.findall(
        r'shader loader: loaded Data/Shaders/Loose/([^\s/]+)\s+\(\d+ bytes\)', log, re.I)})
    expected_terrain = {
        'sls2002.vso', 'sls2003.pso', 'sls2080.vso', 'sls2082.pso',
        'sls2100.vso', *(f'sls{n}.pso' for n in range(2092, 2147, 2)),
    }
    terrain_names = {n for n in loaded if n.startswith('sls2')}
    if terrain:
        missing = expected_terrain - terrain_names
        if missing:
            raise SystemExit(f'Missing terrain shaders: {sorted(missing)}')
        if not reverse_z and terrain_names - expected_terrain:
            raise SystemExit(f'Unexpected terrain shaders: {sorted(terrain_names - expected_terrain)}')
        if not extended:
            expected_loaded = 252 if reverse_z else 37
        elif particles_expected:
            expected_loaded = 268 if reverse_z else 73
        else:
            expected_loaded = 238 if reverse_z else 43
    else:
        terrain_loaded = expected_terrain & set(loaded)
        if terrain_loaded:
            raise SystemExit(f'Terrain shaders loaded with VanillaPlusTerrain=0: {sorted(terrain_loaded)}')
        if not extended:
            expected_loaded = 219 if reverse_z else 4
        elif particles_expected:
            expected_loaded = 235 if reverse_z else 40
        else:
            expected_loaded = 205 if reverse_z else 10
    if len(loaded) != expected_loaded:
        raise SystemExit(f'Expected {expected_loaded} loose shaders, saw {len(loaded)}')
    isdof = sorted(n for n in loaded if n.startswith('isdof'))
    if isdof != ['isdof.pso', 'isdof.vso']:
        raise SystemExit(f'Incomplete Depth Resolve shaders: {isdof}')
    verify_particle_load_and_trace(log, loaded, extended, reverse_z, particles_expected)

    vpt = re.findall(r'\[fme\] vpt: ([^\r\n]*)', log)
    if not terrain:
        if vpt:
            raise SystemExit(f'Terrain disabled but vpt trace was emitted: {vpt[:3]}')
    else:
        addpass = [line for line in vpt if line.startswith('addpass ')]
        native = [line for line in vpt if line.startswith('update path=native ')]
        if len(addpass) < 2 or len(native) < 2:
            raise SystemExit(f'Missing terrain lighting trace: addpass={addpass[:2]} native={native[:2]}')
        for line in addpass:
            for key in ('pass=', 'eligible=', 'selected=', 'uploaded=', 'points='):
                if key not in line:
                    raise SystemExit(f'AddPass trace missing {key}: {line}')
        max_points = 0
        max_lights = 0
        for line in native:
            m = re.search(r'pass=(\d+)', line)
            if not m or not 503 <= int(m.group(1)) <= 558:
                raise SystemExit(f'Native lighting on non-landscape pass: {line}')
            for key in ('eligible=', 'selected=', 'uploaded=', 'points=', 'regs2=', 'regs7=',
                        'colors=', 'positions=', 'count=', 'max_points=', 'max_lights='):
                if key not in line:
                    raise SystemExit(f'Native trace missing {key}: {line}')
            max_points = max(max_points, int(re.search(r'max_points=(\d+)', line).group(1)))
            max_lights = max(max_lights, int(re.search(r'max_lights=(\d+)', line).group(1)))
            point_count = int(re.search(r'\bpoints=(\d+)', line).group(1))
            if point_count > 24:
                raise SystemExit(f'Native pointlight count exceeds 24: {line}')
        if max_points < 4 or max_lights < 5:
            raise SystemExit(f'Live scene did not exercise >3 point lights: max_points={max_points} '
                             f'max_lights={max_lights}')
        if not any('path=original pass=560' in line for line in vpt):
            raise SystemExit('LOD blend pass 560 did not fall back to the original UpdateLights')
        print('Lighting trace', len(addpass), 'AddPass', len(native), 'native updates;',
              'max_points', max_points, 'max_lights', max_lights)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('mode', choices=('prepare', 'verify', 'verify-roundtrip', 'verify-vats',
                                         'verify-combat', 'verify-clip', 'verify-caravan',
                                         'verify-render', 'verify-lighting', 'verify-depth'))
    parser.add_argument('path', type=Path)
    parser.add_argument('--extended', action='store_true', help='check the Extended profile')
    parser.add_argument('--reverse-z', action='store_true', help='check the Reverse-Z policy')
    parser.add_argument('--no-terrain', action='store_true',
                        help='check the VanillaPlusTerrain=0 lighting replay')
    parser.add_argument('--particles-off', action='store_true',
                        help='check a render/lighting replay with VanillaPlusParticles=0')
    parser.add_argument('--require-particle-trace', action='store_true',
                        help='require depth binding, shader swap and vertex packing on Extended')
    parser.add_argument('--recording', type=Path, help='check the Extended Flamer burst using ffmpeg')
    parser.add_argument('--mtld3d-log', type=Path, help='also require a RESZ transfer in the driver log')
    parser.add_argument('--before-save', type=Path, help='pre-settlement .fme co-save for caravan verification')
    parser.add_argument('--settled-save', type=Path, help='settled .fme co-save for caravan verification')
    parser.add_argument('--max-growth', type=int, default=4096,
                        help='maximum allowed Caravan co-save string growth (default 4096)')
    parser.add_argument('--max-aggression-growth', type=int, default=64,
                        help='maximum allowed Aggression record growth in Caravan co-saves')
    args = parser.parse_args()
    if args.recording and (args.mode != 'verify-render' or not args.extended):
        parser.error('--recording needs verify-render --extended')
    if (args.before_save or args.settled_save) and args.mode != 'verify-caravan':
        parser.error('--before-save/--settled-save need verify-caravan')
    if bool(args.before_save) != bool(args.settled_save):
        parser.error('--before-save and --settled-save must be passed together')
    if args.require_particle_trace and (args.mode != 'verify-render' or not args.extended or args.particles_off):
        parser.error('--require-particle-trace needs verify-render --extended with particles enabled')
    if args.mode == 'prepare':
        args.path.mkdir(parents=True, exist_ok=True)
        for name, lines in [('setup', setup()), ('exercise', exercise()), ('roundtrip', roundtrip()),
                            ('vats', vats()), ('combat', combat()), ('render-base', render(False)),
                            ('render-extended', render(True)),
                            ('lighting-base', lighting(False)), ('lighting-extended', lighting(True))]:
            (args.path / name).write_text('\n'.join(lines))
        for profile, extended in [('base', False), ('extended', True)]:
            (args.path / f'depth-{profile}').write_text('\n'.join(depth_replay(extended)) + '\n')
            (args.path / f'depth-{profile}-inputs').write_text(f'{3400 if extended else 4520} quit\n')
        (args.path / 'inputs').write_text(INPUTS)
        (args.path / 'vats-inputs').write_text(VATS_INPUTS)
        (args.path / 'roundtrip-inputs').write_text('2700 quit\n')
        (args.path / 'render-base-inputs').write_text(render_inputs(False))
        (args.path / 'render-extended-inputs').write_text(render_inputs(True))
        (args.path / 'lighting-base-inputs').write_text(lighting_inputs(False))
        (args.path / 'lighting-extended-inputs').write_text(lighting_inputs(True))
        (args.path / 'combat-inputs').write_text(COMBAT_INPUTS)
        script = args.path / 'clip.txt'
        script.write_text(CLIP_SCRIPT)
        (args.path / 'clip').write_text('\n'.join(clip_probe(script)))
        (args.path / 'clip-inputs').write_text('2490 tap 19\n2860 click 0\n3700 quit\n')
        caravan_lines, caravan_inputs = caravan(args.path)
        (args.path / 'caravan').write_text('\n'.join(caravan_lines) + '\n')
        (args.path / 'caravan-inputs').write_text(caravan_inputs)
    elif args.mode == 'verify-caravan':
        verify_caravan(args.path.read_text(errors='replace'),
                       args.before_save.read_text(errors='replace') if args.before_save else None,
                       args.settled_save.read_text(errors='replace') if args.settled_save else None,
                       args.max_growth, args.max_aggression_growth)
    elif args.mode == 'verify-clip':
        verify_clip(args.path.read_text(errors='replace'))
    elif args.mode == 'verify-combat':
        verify_combat(args.path.read_text(errors='replace'), args.extended)
    elif args.mode == 'verify-vats':
        verify_vats(args.path.read_text(errors='replace'))
    elif args.mode == 'verify-roundtrip':
        verify_roundtrip(args.path.read_text(errors='replace'))
    elif args.mode in ('verify-lighting', 'verify-render', 'verify-depth'):
        log = args.path.read_text(errors='replace')
        if args.mode == 'verify-lighting':
            verify_lighting(log, args.extended, args.reverse_z, not args.no_terrain, not args.particles_off)
        elif args.mode == 'verify-depth':
            verify_depth(log, args.extended, args.reverse_z)
        else:
            verify_render(log, args.extended, args.reverse_z, not args.particles_off, args.require_particle_trace)
            if args.recording:
                verify_flamer_recording(args.recording)
        if args.mtld3d_log:
            driver = args.mtld3d_log.read_text(errors='replace')
            transfer = re.search(r'RESZ resolve: (?:resolving|copying) the bound .*?depth attachment '
                                 r'\(\d+x\d+\) into the stage-0 texture', driver)
            if not transfer:
                raise SystemExit('No RESZ depth transfer found in the mtld3d log')
            print(transfer.group())
    else:
        verify(args.path.read_text(errors='replace'))
