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


def render(extended):
    """Replay a disposable Goodsprings save, then enter the saloon."""
    # Base can queue DLC messages several seconds after a new game.
    dismiss = ['@t ClickMenuButton "MessageMenu/MM_Button"', '@wait 35']
    return [
        '@keydown 57', '@wait 5', '@keyup 57', '@wait 90', 'load GPStart', '@wait 100',
        *(dismiss * (0 if extended else 32)),
        '@t GetActiveMenuMode', 'player.getav health', 'player.getpos x', 'player.getpos y',
        'player.getpos z', 'player.getangle z', 'player.getangle x', '@wait 120', '@shot',
        '@wait 100', 'player.setangle z 180', '@wait 120', '@shot',
        '@wait 100', 'player.setangle z 270', '@wait 100', '@shot',
        '@wait 100', 'player.moveto 0010618E', '@wait 150',
        # Some COC markers face the wall. Use the open floor near Sunny's
        # starting position and verify the player remains inside the room.
        'player.getpos z', 'player.setpos x -195', 'player.setpos y -460',
        'player.setpos z 3462', 'player.setangle z 270', 'player.setangle x 0',
        '@wait 160', 'player.getpos z', '@shot',
        '@wait 260', '@t GetActiveMenuMode',
    ]


def verify_render(log, extended, reverse_z):
    """Check the replay and shader trace. Inspect the recorded frames separately."""
    # A headless launch can mount all mod folders while still using a vanilla
    # plugins.txt. Verify both the VFS order and the files actually read by FME.
    profile = 'Viva New Vegas Extended' if extended else 'Viva New Vegas'
    count = 43 if extended else 22
    active = re.findall(r'\[modmgr\] game=FalloutNV profile=(.*?) mods=\d+ plugins=(\d+)', log)
    scanned = re.findall(r'source scripts: \d+ editor IDs from (\d+) plugins', log)
    if active != [(profile, str(count))] or str(count) not in scanned:
        raise SystemExit(f'Expected {profile} with {count} plugins. Active {active}, scanned {scanned}')
    for marker in ('autorun: load GPStart -> ran', 'GetActorValue: Health >>',
                   'autorun: player.setangle z 180 -> ran', 'autorun: player.setangle z 270 -> ran',
                   'autorun: player.moveto 0010618E -> ran'):
        if marker not in log:
            raise SystemExit(f'Missing render replay step {marker}')
    menus = re.findall(r'T GetActiveMenuMode = (\d+)', log)
    if log.count('autorun: screenshot requested') < 4 or len(menus) < 2 or menus[0] != '0':
        raise SystemExit('Incomplete render replay or blocked exterior')
    if menus[-1] != '0':
        raise SystemExit(f'Interior interrupted by menu {menus[-1]}. Inspect the recording.')
    interior = log.split('autorun: player.moveto 0010618E -> ran')[-1]
    heights = re.findall(r'GetPos: Z >> ([-.0-9]+)', interior)
    if not heights or not 3450 <= float(heights[-1]) <= 3500:
        raise SystemExit('Missing or out-of-room saloon position. Inspect the transition.')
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
    loaded = sorted({name.lower() for name in re.findall(
        r'shader loader: loaded Data/Shaders/Loose/([^\s/]+)\s+\(\d+ bytes\)', log, re.I)})
    gdecal = [name for name in loaded if name.startswith('gdecal')]
    hdr = [name for name in loaded if name.startswith('ishdrblendinshader')]
    if gdecal != ['gdecal.pso', 'gdecal.vso']:
        raise SystemExit(f'Incomplete GDECAL override {gdecal}')
    if extended and set(hdr) != {f'ishdrblendinshader{variant}.{stage}'
                                 for variant in ('', 'cin', 'cinam') for stage in ('vso', 'pso')}:
        raise SystemExit(f'Incomplete Extended HDR blend overrides {hdr}')
    for name in loaded:
        stem = name.rsplit('.', 1)[0]
        if stem == 'isdof':
            raise SystemExit(f'ISDOF loose shader should be deferred: {name}')
        if name.startswith('nolight') and name.endswith('soft.pso'):
            raise SystemExit(f'Dependent NOLIGHT*SOFT.pso loaded: {name}')
    if not extended and hdr:
        raise SystemExit(f'HDR blend override loaded in Base: {hdr}')
    non_standalone = [name for name in loaded
                      if not (name.startswith('gdecal') or name.startswith('ishdrblendinshader'))]
    if not reverse_z and non_standalone:
        raise SystemExit(f'Non-standalone shaders loaded without Reverse-Z: {non_standalone[:5]}')
    if reverse_z and not non_standalone:
        raise SystemExit('No non-standalone shaders loaded with Reverse-Z')
    print('Loaded loose shaders', len(loaded))
    print('GDECAL shaders', gdecal)
    print('ISHDRBLENDINSHADER shaders', hdr)
    print('Non-standalone shaders', len(non_standalone))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('mode', choices=('prepare', 'verify', 'verify-roundtrip', 'verify-vats', 'verify-combat', 'verify-clip', 'verify-render'))
    parser.add_argument('path', type=Path)
    parser.add_argument('--extended', action='store_true', help='check the Extended profile')
    parser.add_argument('--reverse-z', action='store_true', help='check the Reverse-Z policy')
    args = parser.parse_args()
    if args.mode == 'prepare':
        args.path.mkdir(parents=True, exist_ok=True)
        for name, lines in [('setup', setup()), ('exercise', exercise()), ('roundtrip', roundtrip()),
                            ('vats', vats()), ('combat', combat()), ('render-base', render(False)),
                            ('render-extended', render(True))]:
            (args.path / name).write_text('\n'.join(lines))
        (args.path / 'inputs').write_text(INPUTS)
        (args.path / 'vats-inputs').write_text(VATS_INPUTS)
        (args.path / 'combat-inputs').write_text(COMBAT_INPUTS)
        script = args.path / 'clip.txt'
        script.write_text(CLIP_SCRIPT)
        (args.path / 'clip').write_text('\n'.join(clip_probe(script)))
        (args.path / 'clip-inputs').write_text('2490 tap 19\n2860 click 0\n3700 quit\n')
    elif args.mode == 'verify-clip':
        verify_clip(args.path.read_text(errors='replace'))
    elif args.mode == 'verify-combat':
        verify_combat(args.path.read_text(errors='replace'), args.extended)
    elif args.mode == 'verify-vats':
        verify_vats(args.path.read_text(errors='replace'))
    elif args.mode == 'verify-roundtrip':
        verify_roundtrip(args.path.read_text(errors='replace'))
    elif args.mode == 'verify-render':
        verify_render(args.path.read_text(errors='replace'), args.extended, args.reverse_z)
    else:
        verify(args.path.read_text(errors='replace'))
