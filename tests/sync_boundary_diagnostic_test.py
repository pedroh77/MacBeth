"""Verify disabled sync diagnostics are silent and enabled boundaries record state."""
import os
from pathlib import Path
import subprocess
import tempfile

from native_test_toolchain import COMPILER, PLATFORM_FLAGS, LIBRARIES

ROOT = Path(__file__).resolve().parents[1]
HOST = ROOT / 'upstream/recomp/host'

with tempfile.TemporaryDirectory(prefix='sync-boundary-diagnostic-') as temp:
    binary = Path(temp) / 'sync-boundary-diagnostic-test'
    subprocess.run(
        [
            *COMPILER, *PLATFORM_FLAGS,
            '-std=gnu11', '-O1', '-DRT_CALLTRACE',
            '-I', str(HOST),
            '-I', str(ROOT / 'upstream/recomp'),
            str(ROOT / 'tests/sync_boundary_diagnostic_test.c'),
            *LIBRARIES,
            '-o', str(binary),
        ],
        check=True,
    )

    disabled_env = os.environ.copy()
    disabled_env.pop('FNV_TRACE_SYNC', None)
    disabled = subprocess.run([str(binary)], env=disabled_env, capture_output=True, text=True, check=True)
    assert '[sync-snapshot]' not in disabled.stderr, disabled.stderr

    enabled_env = os.environ.copy()
    enabled_env['FNV_TRACE_SYNC'] = '1'
    enabled = subprocess.run([str(binary)], env=enabled_env, capture_output=True, text=True, check=True)
    assert '[sync-snapshot] tid=1 state=present object=0 caller=0x401123 transitions=2' in enabled.stderr, enabled.stderr

print('PASS: sync boundary is inert with FNV_TRACE_SYNC unset and records enabled diagnostic state')
