"""Rank generated guest units by self samples on the macOS gameplay thread."""
import argparse
from collections import Counter
from pathlib import Path
import re
import sys


def self_samples(lines):
    # sample(1) prints inclusive counts. Subtract each immediate child once.
    active = False
    stack = []
    counts = Counter()
    for line in lines:
        if line.startswith('Binary Images:'):
            break
        if re.match(r'^\s+\d+ Thread_', line):
            active = False
            stack.clear()
        if not line.startswith('    +'):
            continue
        match = re.search(r'(\d+) (\S+)', line)
        if not match:
            continue
        symbol = match[2]
        if symbol == 'fnv_run_game':
            active = True
        if not active:
            continue
        depth, count = match.start(), int(match[1])
        while stack and stack[-1][0] >= depth:
            stack.pop()
        if stack:
            counts[stack[-1][1]] -= count
        counts[symbol] += count
        stack.append((depth, symbol))
    guest = {k: v for k, v in counts.items() if re.fullmatch(r'[gb]_[a-fA-F0-9]+', k) and v > 0}
    if not guest:
        raise ValueError('No symbolicated guest self samples under fnv_run_game')
    return guest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('generated', type=Path)
    parser.add_argument('samples', type=Path, nargs='+')
    parser.add_argument('--limit', type=int, default=20)
    args = parser.parse_args()
    if args.limit < 1:
        parser.error('limit must be positive')
    weights = Counter()
    for path in args.samples:
        with path.open(errors='replace') as stream:
            counts = self_samples(stream)
        total = sum(counts.values())
        weights.update({k: v/total for k, v in counts.items()})
    units = Counter()
    definition = re.compile(rb'^(?:static +)?void +([gb]_[a-fA-F0-9]+)\s*\([^;{}]*\)\s*\{', re.M)
    for path in sorted(args.generated.glob('tu_*.c')):
        for name in definition.findall(path.read_bytes()):
            weight = weights.pop(name.decode(), 0)
            if weight:
                units[path.stem] += weight
    if weights or not units:
        parser.error('Cannot map sampled symbols. Check executable and generated directory.')
    hot = units.most_common(args.limit)
    print(f'{sum(v for _, v in hot)/len(args.samples):.1%} of guest samples', file=sys.stderr)
    print(','.join(name for name, _ in hot))


if __name__ == '__main__':
    main()
