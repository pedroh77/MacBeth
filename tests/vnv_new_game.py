"""Extended 11.8.26 New Game replay for a disposable profile with saves.

Use the VUI+ main menu, default mouse sensitivity and 16:10 screen.
Set FME_AUTORUN_FRAME=1700, FME_AUTORUN_FILE=<dir>/intro,
FNV_INPUT_SCRIPT=<dir>/intro-inputs and FME_ECHO_LOG=1.
This overwrites autosave and VNV5BIntro. Never use a real profile.
"""
import argparse
from pathlib import Path
import re


def prepare(directory):
    # Select New, then Yes, skip the movie, type Courier, accept Doc's mirror.
    events = ['250 tap 57', '400 tap 57', '600 tap 57', '1200 click 0', '1300 click 0',
              '1450 mouse 567 -102', '1600 click 0', '1750 mouse -248 -53', '1820 click 0',
              '2100 tap 1', *(f'{n} tap 57' for n in range(2300, 3500, 100)),
              *(f'{3900 + 20*i} tap {key}' for i, key in enumerate((46, 24, 22, 19, 23, 18, 19))),
              '4100 mouse 259 51', '4150 click 0', '4900 mouse 255 168', '5050 click 0',
              '9530 quit']
    mode = '@t GetActiveMenuMode'
    position = [f'@t player.getpos {axis}' for axis in 'xyz']
    commands = [*([mode, '@wait 200'] * 19),
                *([mode, '@t ClickMenuButton "RaceSexMenu/RSM_next_button"', '@wait 70'] * 4),
                mode, '@wait 80', mode, '@t ClickMenuButton "MessageMenu/MM_Button"',
                '@wait 120', mode, *position, '@t IsInInterior',
                '@t GetGameDaysPassed', '@t player.GetLevel',
                '@wait 600', mode, 'save VNV5BIntro', '@wait 260', mode, 'load VNV5BIntro',
                '@wait 400', mode, '@t player.GetLevel', *position, '@t GetGameDaysPassed']
    directory.mkdir(parents=True, exist_ok=True)
    (directory / 'intro-inputs').write_text('\n'.join(events) + '\n')
    (directory / 'intro').write_text('\n'.join(commands) + '\n')


def verify(log):
    for error in ('[trap]', 'TRAP (', 'R6025', "didn't compile", 'pure virtual',
                  'Invalid arguments to entry point function Action Point Regen'):
        if error in log:
            raise SystemExit(f'Gameplay error: {error}')
    if '[modmgr] game=FalloutNV profile=Viva New Vegas Extended ' not in log:
        raise SystemExit('Expected the clean Extended profile')
    before, sep, after = log.partition('co-save read:')
    if not sep or 'VNV5BIntro.fme' not in after.splitlines()[0]:
        raise SystemExit('Expected the first load to be the new character')
    if 'autorun: load ' in before or 'autorun: coc ' in before:
        raise SystemExit('Unexpected shortcut before character creation')
    # Only accept the real intro, name menu, Reflectron and confirmation in order.
    patterns = [r'\[bink\].*FNVIntro\.mp4', r'T GetActiveMenuMode = 1051\b',
                r'T GetActiveMenuMode = 1036\b',
                r'T ClickMenuButton "RaceSexMenu/RSM_next_button" = 1\b',
                r'T GetActiveMenuMode = 1001\b',
                r'T ClickMenuButton "MessageMenu/MM_Button" = 1\b',
                r'T GetActiveMenuMode = 0\b', r'T player.GetLevel = 1\b']
    for pattern in patterns:
        match = re.search(pattern, before)
        if not match:
            raise SystemExit(f'Missing new-game step: {pattern}')
        before = before[match.end():]
    # Both the autosave and the manual VNV5BIntro save queue around the same
    # character-creation exit; the game can flush either first.
    writes = {
        'autosave': re.search(r'co-save written: .*[/\\]autosave\.fme', before),
        'VNV5BIntro': re.search(r'co-save written: .*[/\\]VNV5BIntro\.fme', before),
    }
    for name, match in writes.items():
        if not match:
            raise SystemExit(f'Missing new-game save write: {name}')
    if not re.search(r'T GetActiveMenuMode = 0\b.*T player.GetLevel = 1\b', after, re.S):
        raise SystemExit('Level 1 gameplay did not resume')
    for axis, expected in zip('xyz', (2257, 2318, 7360)):
        value = re.search(rf'T player.getpos {axis} = (-?[\d.]+)', after)
        if not value or abs(float(value[1]) - expected) > 100:
            raise SystemExit(f'Unexpected Doc Mitchell house coordinate: {axis}')
    if '[input] script quit at frame 9530' not in after:
        raise SystemExit('Replay did not finish')
    print('PASS: Extended New Game, name, Reflectron, autosave and level 1 reload')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('mode', choices=('prepare', 'verify'))
    parser.add_argument('path', type=Path)
    args = parser.parse_args()
    if args.mode == 'prepare':
        prepare(args.path)
    else:
        verify(args.path.read_text(errors='replace'))
