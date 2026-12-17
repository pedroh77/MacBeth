"""Summarize FNV_FRAME_TRACE=1 logs. Guest and compositor clocks share the uptime epoch."""
import argparse
import json
import math
import re
from collections import defaultdict
from pathlib import Path
from statistics import fmean

PAIR = re.compile(r'([\w.]+)=([-+\d.eE]+)(?=\s|$)')


REQUIRED = {
    'guest': {'frame', 'time', 'interval_ms', 'cpu_ms', 'present_ms'},
    'scene': {'end', 'gpu_ms'},
    'present': {'end', 'gpu_ms'},
    'display': {'start', 'shown', 'real'},
    'acquire': {'end', 'wait_ms', 'acquire_ms'},
    'input': {'frame', 'time', 'begin'},
    'read_ex': {'end', 'duration_ms', 'bytes'},
    'perf_kv': set(),
}


def parse(lines):
    rows = defaultdict(list)
    for line in lines:
        if '[mb-frame] ' in line:
            name, _, data = line.split('[mb-frame] ', 1)[1].partition(' ')
        elif 'perf-kv v1 ' in line:
            name, data = 'perf_kv', line.split('perf-kv v1 ', 1)[1]
        else:
            continue
        try:
            row = {k: float(v) for k, v in PAIR.findall(data)}
        except ValueError:
            continue
        if not row or name not in REQUIRED or not REQUIRED[name].issubset(row):
            continue  # Includes a truncated last line after a timeout.
        if not all(map(math.isfinite, row.values())):
            continue
        if name != 'guest' or row['interval_ms'] > 0:
            rows[name].append(row)
    return rows


def stats(values):
    xs = sorted(values)
    if not xs:
        return {}
    return dict(n=len(xs), mean=fmean(xs), maximum=xs[-1],
                **{f'p{p}': xs[math.ceil(len(xs)*p/100)-1] for p in (50, 95, 99)})


def summarize(rows, lo=0, hi=math.inf, target=60):
    guest = [r for r in rows.get('guest', []) if lo <= r['frame'] <= hi]
    start = guest[0]['time'] if guest and lo else 0
    end = guest[-1]['time'] if guest and math.isfinite(hi) else math.inf
    if not guest and (lo or math.isfinite(hi)):
        return {}
    out = {k: stats(r[k] for r in guest) for k in ('interval_ms','cpu_ms','present_ms')}
    if guest:
        out['guest_fps'] = 1000 / out['interval_ms']['mean']
    for stage in ('scene', 'present'):
        out[stage+'_gpu_ms'] = stats(r['gpu_ms'] for r in rows.get(stage, [])
                                    if start <= r['end'] <= end and r['gpu_ms'] >= 0)
    displays = [r for r in rows.get('display', []) if start <= r['start'] <= end]
    for k in ('wait_ms', 'acquire_ms'):
        out[k] = stats(r[k] for r in rows.get('acquire', []) if start <= r['end'] <= end)
    reads = [r for r in rows.get('read_ex', []) if start <= r['end'] <= end]
    out['read_ex_ms'] = stats(r['duration_ms'] for r in reads)
    out['read_ex_bytes'] = sum(max(0, r['bytes']) for r in reads)
    polls = {r['frame']: r for r in rows.get('input', []) if start <= r['begin'] <= end}
    out['poll_to_present_call_ms'] = stats(1000*(r['begin']-r['time']) for r in polls.values())
    # Single swap chain only. FG can present a previous capture, so matching its sequence
    # to the current guest poll would understate latency. Never infer a time from a drop.
    if not any(not r['real'] for r in displays):
        out['poll_to_screen_estimate_ms'] = stats(
            1000*(r['shown']-polls[r['seq']]['time']) for r in displays
            if r.get('seq') in polls and r['shown'] >= r['start'] >= polls[r['seq']]['begin'])
    out['unshown'] = sum(r['shown'] == 0 for r in displays)
    shown = sorted((r for r in displays if r['shown'] > 0), key=lambda r: r['shown'])
    out['hook_to_screen_ms'] = stats(1000*(r['shown']-r['start']) for r in shown)
    for key, subset in [('display', shown), ('real', [r for r in shown if r['real']])]:
        dt = [1000*(b['shown']-a['shown']) for a,b in zip(subset,subset[1:])]
        if dt and sum(dt)>0:
            out[key+'_fps'] = 1000/fmean(dt)
            out[key+'_ms'] = stats(dt)
            if key == 'display':
                out['late_percent'] = 100 * sum(v > 1500/target for v in dt)/len(dt)
    return out


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('log', type=Path)
    p.add_argument('--start', type=int, default=0)
    p.add_argument('--end', type=int, default=math.inf)
    p.add_argument('--target', type=int, default=60)
    args = p.parse_args()
    if args.target <= 0:
        p.error('target must be positive')
    with args.log.open(errors='replace') as log:
        data = parse(log)
    print(json.dumps(dict(metrics=summarize(data,args.start,args.end,args.target),
                          perf_kv=data['perf_kv']), indent=2))
