"""Measure two checkouts in alternating order and fail on any differing BGRA frame."""
import argparse
import csv
import math
import os
import statistics
import subprocess
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]


def build(root, exe):
    subprocess.run(['xcrun', 'clang', '-O2', '-fobjc-arc', '-I', str(ROOT/'tests'),
                    '-Imacos', '-Iupstream/recomp/host', str(HERE/'scene_ab.m'),
                    'macos/FNVSceneFX.m', 'macos/FNVDisplay.c', '-framework', 'Metal',
                    '-framework', 'Foundation', '-o', str(exe)], cwd=root, check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('base', type=Path)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--runs', type=int, default=4)
    args = parser.parse_args()
    if args.runs < 1:
        parser.error('need at least one pair')
    builds = ['before', 'after']
    env = {k: v for k, v in os.environ.items() if not k.startswith(('FNV_', 'SKYRIM_', 'OBLIVION_'))}
    rows = []
    with tempfile.TemporaryDirectory() as work:
        for tag, root in zip(builds, [args.base, ROOT]):
            build(root, Path(work)/tag)
        for i in range(args.runs):
            for tag in builds[::(-1)**i]:
                env['FNV_SCENEFX_CACHE_DIR'] = str(Path(work)/f'{tag}-{i}')
                cmd = [Path(work)/tag] + (['timing'] if i else [])
                output = subprocess.check_output(cmd, env=env, text=True, timeout=180)
                for row in csv.reader(output.splitlines()):
                    rows.append([tag, i, *row])
    with args.out.open('w') as out:
        writer = csv.writer(out)
        writer.writerow(['build','run','case','frame','prepare_ms','encode_ms','gpu_ms','sha256'])
        writer.writerows(rows)
    images = [{(r[1],r[2],r[3]):r[-1] for r in rows if r[0]==tag and r[-1]} for tag in builds]
    mismatch = [k for k in images[0].keys() | images[1].keys() if images[0].get(k)!=images[1].get(k)]
    print(f'{len(images[0])} images, {len(mismatch)} differences', flush=True)
    for case in ('exterior','dense','fp'):
        for tag in builds:
            group = [r for r in rows if r[0]==tag and r[2]==case]
            gpu = sorted(float(r[6]) for r in group if int(r[3])>=12)
            med = statistics.median
            start = [med(float(r[col]) for r in group if int(r[3])==frame) for col,frame in [(4,0),(5,0),(5,4)]]
            print(tag, case, 'ms prep/first/sun/median/p95', *(round(v,3) for v in
                  (*start, med(gpu), gpu[math.ceil(len(gpu)*.95)-1])))
    if mismatch or not images[0]:
        raise SystemExit(f'Pixel mismatch: {mismatch}')


if __name__ == '__main__':
    main()
