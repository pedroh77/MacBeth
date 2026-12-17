"""Test frame tracing, adaptive quality, FG hysteresis and editor-index invalidation."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / 'tools/bench'))
import frame_trace
import visible_pacing
import hot_tus

samples = hot_tus.self_samples("""
    10 Thread_1
    + 10 fnv_run_game  (in Game)
    +   10 g_401000  (in Game)
    +     4 g_402000  (in Game)
    +     3 rt_call  (in Game)
    10 Thread_2
    + 10 g_401000  (in Game)
""".splitlines())
assert samples == {'g_401000': 3, 'g_402000': 4}

stages = frame_trace.parse("""
[mb-frame] display seq=7 slot=0 real=0 start=1.00 shown=1.01
[mb-frame] display seq=7 slot=1 real=1 start=1.02 shown=1.03
[mb-frame] display seq=8 slot=0 real=0 start=1.04 shown=1.05
[mb-frame] present seq=7 slot=1 gpu_ms=2 end=1.024
[mb-frame] present seq=7 slot=0 gpu_ms=1 end=1.001
[mb-frame] present seq=8 slot=0 gpu_ms=-1 end=0
""".splitlines())
timing = visible_pacing.presentation_stages(stages, stages['display'])
assert timing['missing_or_invalid'] == 1
assert round(timing['gpu_end_interval_ms']['mean']) == 23
assert round(timing['gpu_end_to_shown_ms']['p95']) == 9

rows = frame_trace.parse("""
[mb-frame] input frame=12 time=0.992 begin=1
[mb-frame] read_ex end=1.01 bytes=1024 duration_ms=0.2
[mb-frame] acquire end=1.02 wait_ms=2 acquire_ms=1
[mb-frame] guest frame=12 time=1 interval_ms=10 cpu_ms=5 present_ms=1
[mb-frame] guest frame=13 time=1.04 interval_ms=30 cpu_ms=10 present_ms=4
[mb-frame] scene end=1.01 gpu_ms=7
[mb-frame] scene end=1.02 gpu_ms=-1
[mb-frame] display start=1.02 real=1 shown=1.04
[mb-frame] display start=1.00 real=1 shown=1.01
[mb-frame] display start=1.01 real=0 shown=1.02
[mb-frame] display start=1.03 real=1 shown=0
[mb-frame] guest frame=14 time=1e999
[mb-frame] display seq=15
perf-kv v1 gpu.ms=5.25
""".splitlines())
m = frame_trace.summarize(rows, 12, 13)
assert m['guest_fps'] == 50 and m['interval_ms']['p99'] == 30
assert m['read_ex_bytes'] == 1024 and m['wait_ms']['mean'] == 2
assert round(m['poll_to_present_call_ms']['mean']) == 8
assert 'poll_to_screen_estimate_ms' not in m
assert m['unshown'] == 1 and m['late_percent'] == 0
assert m['scene_gpu_ms']['mean'] == 7 and m['present_gpu_ms'] == {}
assert m['display_ms']['n'] == 2 and m['real_ms']['n'] == 1
assert rows['perf_kv'] == [{'gpu.ms': 5.25}]
assert frame_trace.summarize(rows, 14, 20) == {}
assert 'display_fps' not in frame_trace.summarize({})
with tempfile.TemporaryDirectory() as tmp:
    work = Path(tmp).resolve()
    (work / 'Library/Caches').mkdir(parents=True)
    for name in ('source.esp', 'test.esp'):
        (work / name).touch()
    subprocess.run(['cc', '-Wall', '-Wextra', '-Werror', '-I', root / 'macos',
                    '-I', root / 'upstream/recomp/host/fme_shim',
                    Path(__file__).with_suffix('.c'), '-lz', '-o', work / 'policy'], check=True)
    subprocess.run([work / 'policy'], cwd=work, check=True,
                   env=dict(os.environ, HOME=str(work), FNV_FME_CACHE='1'))
print('frame trace, timing policy and FME cache checks passed')
