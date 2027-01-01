"""Opt-in SkyUI test for a packaged Skyrim LE app, a vanilla save and the official DLC."""
import argparse
from pathlib import Path
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
from skse_qa_harness import (_file_identity, build_env, check_smoke, stage_profile,
                             verify_mute_env)


# English title menu, Continue, wait for gameplay, Inventory, search for iron,
# close inventory, quicksave, Journal > Mod Configuration > Sky UI > General.
KEYS = """160 waitsteady 3 9
205 tap 28
280 tap 28
330 waitsteady 1 400
520 dump
560 tap 23
630 dump
660 tap 57
700 tap 23
710 tap 19
720 tap 24
730 tap 49
780 dump
800 tap 28
840 tap 15
920 tap 63
1050 tap 1
1100 tap 31
1115 tap 31
1130 tap 31
1160 tap 28
1220 tap 31
1260 tap 28
1330 dump
1380 tap 31
1420 tap 28
1500 dump
1520 tap 1
1555 tap 1
1590 tap 1
1650 quit
"""


def stage(root, args):
    game = stage_profile(root, args.save, args.skyui, args.ini_dir, enable_skyui=True)
    (root / 'keys').write_text(KEYS)
    return game


def main():
    support = Path.home() / 'Library/Application Support'
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--app', type=Path, required=True)
    parser.add_argument('--save', type=Path, required=True)
    parser.add_argument('--skyui', type=Path, required=True, help='Directory containing SkyUI.esp and SkyUI.bsa')
    parser.add_argument('--ini-dir', type=Path, default=support / 'Skyrim/UserDocuments/My Games/Skyrim')
    parser.add_argument('--width', type=int, default=1024)
    parser.add_argument('--height', type=int, default=640)
    args = parser.parse_args()
    if args.save.suffix.lower() != '.ess' or args.save.stem.lower() == 'quicksave':
        parser.error('Use a named manual save (.ess)')
    root = Path(tempfile.mkdtemp(prefix='macbeth-skyui-'))
    print(f'Isolated QA files in {root}', flush=True)
    game = stage(root, args)
    saves = game / 'Saves'
    pre_quicksave = _file_identity(saves / 'quicksave.ess')
    pre_sidecar = _file_identity(saves / 'quicksave.macbeth-skse')
    bundle = args.app.resolve() / 'Contents'
    env = build_env(args.app, root, skse_mode=True, trace=True, renderer='legacy',
                    quit_after=155, dump_dir=root / 'frames', dump_frames='200',
                    input_script=root / 'keys', width=args.width, height=args.height)
    verify_mute_env(env)
    log = root / 'game.log'
    with log.open('wb') as stream:
        subprocess.run([bundle / 'MacOS/Skyrim'], env=env, stdout=stream, stderr=subprocess.STDOUT,
                       check=True, timeout=240)
    trace = log.read_text(errors='replace')
    issues = check_smoke(trace, saves, pre_quicksave=pre_quicksave,
                         pre_sidecar=pre_sidecar)
    if issues:
        raise SystemExit(f'Smoke validation failed for {log}: ' + '; '.join(issues))
    print('SkyUI runtime, inventory callbacks, quicksave and MCM passed. Inspect frames for visual results.')


if __name__ == '__main__':
    main()
