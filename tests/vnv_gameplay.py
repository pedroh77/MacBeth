"""Prepare or check the isolated Viva New Vegas 11.8.26 gameplay exercise.

Use only with disposable game, user and profile copies. The setup changes
quest state and writes GPStart. The exercise spawns a creature in the saloon.
See docs/VNV-AUDIT.md for the host environment and command order.
"""
import argparse
from pathlib import Path
import re


def setup():
    return [
        '@keydown 57', '@wait 5', '@keyup 57', '@wait 110',
        'coc GSProspectorSaloonInterior', '@wait 180',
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


def vats():
    # PlaceAtMe picks navigable floor around the player. Sweep the camera so
    # that a settler is in view for at least one real keyboard press.
    dialog = '@t ClickMenuButton "MessageMenu/MM_Button"'
    sample = ['@t GetActiveMenuMode', '@t GetVATSMode']
    commands = [
        '@keydown 57', '@wait 5', '@keyup 57', '@wait 80', 'load GPStart', '@wait 310',
        dialog, '@wait 60', dialog, '@wait 70', dialog, '@wait 65',
        *([dialog, '@wait 40'] * 14), '@wait 30', *sample,
        'player.placeatme 104f02 3 160 0', '@wait 12', 'tai', 'player.setangle x 10',
    ]
    for angle in range(0, 360, 45):
        commands.extend([f'player.setangle z {angle}', '@wait 50', *sample])
    return commands + ['@wait 20', *sample] * 45


VATS_INPUTS = ('1750 tap 19\n' +
               ''.join(f'{frame} tap 47\n' for frame in range(1950, 2441, 20)) +
               '2490 tap 28\n2580 tap 18\n2680 tap 28\n2780 click 1\n2880 click 1\n3250 quit\n')


def verify_vats(log):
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
        *([dialog, '@wait 60'] * 10), 'player.placeatme 9189c 1 120 0', '@wait 220',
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


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('mode', choices=('prepare', 'verify', 'verify-roundtrip', 'verify-vats'))
    parser.add_argument('path', type=Path)
    args = parser.parse_args()
    if args.mode == 'prepare':
        args.path.mkdir(parents=True, exist_ok=True)
        for name, lines in [('setup', setup()), ('exercise', exercise()), ('roundtrip', roundtrip()),
                            ('vats', vats())]:
            (args.path / name).write_text('\n'.join(lines))
        (args.path / 'inputs').write_text(INPUTS)
        (args.path / 'vats-inputs').write_text(VATS_INPUTS)
    elif args.mode == 'verify-vats':
        verify_vats(args.path.read_text(errors='replace'))
    elif args.mode == 'verify-roundtrip':
        verify_roundtrip(args.path.read_text(errors='replace'))
    else:
        verify(args.path.read_text(errors='replace'))
