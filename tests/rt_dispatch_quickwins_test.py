"""Verify rt_call's ordinary and special-address dispatch paths."""
import os
from pathlib import Path
import subprocess
import tempfile

from native_test_toolchain import COMPILER, PLATFORM_FLAGS, LIBRARIES

ROOT = Path(__file__).resolve().parents[1]

with tempfile.TemporaryDirectory(prefix='rt-dispatch-quickwins-') as temp:
    binary = Path(temp) / 'rt-dispatch-quickwins-test'
    subprocess.run(
        [
            *COMPILER, *PLATFORM_FLAGS,
            '-std=gnu11', '-O1', '-Wall', '-Wextra', '-Werror',
            '-Wno-unused-parameter', '-Wno-unused-function',
            '-I', str(ROOT / 'upstream/recomp'),
            '-I', str(ROOT / 'upstream/recomp/host'),
            str(ROOT / 'upstream/recomp/rt_dispatch.c'),
            str(ROOT / 'tests/rt_dispatch_quickwins_test.c'),
            *LIBRARIES,
            '-o', str(binary),
        ],
        check=True,
    )
    env = os.environ.copy()
    env.pop('FNV_TRACE_VOICE', None)
    subprocess.run([str(binary)], env=env, check=True)
