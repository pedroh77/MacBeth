"""Measure a fixed wall-time window after a game scene begins in a visible Metal layer."""
import argparse
import json
from pathlib import Path
from statistics import fmean

if __package__:
    from . import frame_trace
else:
    import frame_trace


def intervals(times):
    timestamps = sorted(times)
    return frame_trace.stats((b-a)*1000 for a, b in zip(timestamps, timestamps[1:]))


def presentation_stages(rows, shown):
    # Multiple drawables may share a sequence under FG. Match the slot as well.
    # GPU completion and presentation callbacks need not arrive in order.
    ends = {(r['seq'], r['slot']): r['end'] for r in rows.get('present', [])
            if r['gpu_ms'] > 0 and 'seq' in r and 'slot' in r}
    pairs = [(r, ends.get((r.get('seq'), r['slot']))) for r in shown]
    valid = [(r, end) for r, end in pairs if end and r['start'] <= end <= r['shown']]
    return dict(missing_or_invalid=len(shown)-len(valid),
                hook_to_gpu_end_ms=frame_trace.stats(1000*(end-r['start']) for r, end in valid),
                gpu_end_to_shown_ms=frame_trace.stats(1000*(r['shown']-end) for r, end in valid),
                hook_to_shown_ms=frame_trace.stats(1000*(r['shown']-r['start']) for r in shown),
                gpu_end_interval_ms=intervals(end for _, end in valid))


def measure(rows, target, refresh, generated, warmup=3, seconds=8):
    scenes = sorted(r['end'] for r in rows['scene'] if r['gpu_ms'] > 0)
    if not scenes or scenes[-1] - scenes[0] < warmup + seconds:
        raise ValueError('Insufficient gameplay after the first SceneFX command buffer')
    start = scenes[0] + warmup
    end = start + seconds
    frames = [r for r in rows['display'] if start <= r['start'] < end]
    shown = sorted((r for r in frames if r['shown'] > 0), key=lambda r: r['shown'])
    if len(shown) < 2:
        raise ValueError('No visible presentations. Check window visibility and FNV_HEADLESS')
    synthetic = sum(not r['real'] for r in shown)
    if bool(synthetic) != generated:
        raise ValueError('Frame generation did not match the requested mode')
    real = [r for r in shown if r['real']]
    guest = [r for r in rows['guest'] if start <= r['time'] < end]
    acquire = [r for r in rows['acquire'] if start <= r['end'] < end]
    # Compare scheduling jitter with displayed jitter. The first hook starts
    # after acquiring the drawable, the other slots can still block acquiring one.
    hooks = intervals(r['start'] for r in frames if r['slot'] == 0)
    display = intervals(r['shown'] for r in shown)
    actual = intervals(r['shown'] for r in real)
    period = 1000 / min(refresh, target)
    late = sum(1000*(b['shown']-a['shown']) > 1.5*period for a,b in zip(shown, shown[1:]))
    return dict(target=target, refresh=refresh, generated=generated, seconds=seconds,
                warmup=warmup, submitted=len(frames), unshown=len(frames)-len(shown),
                real=len(real), synthetic=synthetic, late_percent=100*late/display['n'],
                guest_fps=1000/fmean(r['interval_ms'] for r in guest),
                display_fps=1000/display['mean'], real_fps=1000/actual['mean'],
                guest_ms=frame_trace.stats(r['interval_ms'] for r in guest),
                guest_cpu_ms=frame_trace.stats(r['cpu_ms'] for r in guest),
                stages=presentation_stages(rows, shown),
                display_ms=display, real_ms=actual, hook_interval_ms=hooks,
                acquire_ms=frame_trace.stats(r['acquire_ms'] for r in acquire),
                wait_ms=frame_trace.stats(r['wait_ms'] for r in acquire),
                scene_gpu_ms=frame_trace.stats(r['gpu_ms'] for r in rows['scene']
                                               if start <= r['end'] < end and r['gpu_ms'] > 0),
                display_error_ms=frame_trace.stats(abs(1000*(b['shown']-a['shown'])-period)
                                                   for a,b in zip(shown, shown[1:])))


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('log', type=Path)
    p.add_argument('--target', type=int, required=True)
    p.add_argument('--refresh', type=int, required=True)
    p.add_argument('--fg', action='store_true')
    p.add_argument('--warmup', type=float, default=3)
    p.add_argument('--seconds', type=float, default=8)
    args = p.parse_args()
    if min(args.target, args.refresh, args.seconds) <= 0 or args.warmup < 0:
        p.error('Use positive rates and duration, and a non-negative warmup')
    with args.log.open(errors='replace') as src:
        print(json.dumps(measure(frame_trace.parse(src), args.target, args.refresh, args.fg,
                                 args.warmup, args.seconds), indent=2, allow_nan=False))
