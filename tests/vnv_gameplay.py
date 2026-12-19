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
    parser.add_argument('mode', choices=('prepare', 'verify'))
    parser.add_argument('path', type=Path)
    args = parser.parse_args()
    if args.mode == 'prepare':
        args.path.mkdir(parents=True, exist_ok=True)
        for name, lines in [('setup', setup()), ('exercise', exercise())]:
            (args.path / name).write_text('\n'.join(lines))
        (args.path / 'inputs').write_text(INPUTS)
    else:
        verify(args.path.read_text(errors='replace'))
