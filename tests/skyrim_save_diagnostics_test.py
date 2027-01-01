"""Compile and run tests/skyrim_save_diagnostics_test.m."""
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
H = ROOT / 'upstream/recomp/host'
M = ROOT / 'macos'

with tempfile.TemporaryDirectory(prefix='skyrim-save-diag-') as tmp:
    binary = Path(tmp) / 'skyrim_save_diagnostics_test'
    subprocess.run([
        'xcrun', 'clang', '-fobjc-arc', '-O1', '-Wall', '-Wextra', '-Werror',
        '-DFNV_GAME_SKYRIM',
        '-I', str(H), '-I', str(M),
        str(ROOT / 'tests/skyrim_save_diagnostics_test.m'),
        str(M / 'FNVSaveDiagnostics.m'),
        str(H / 'skyrim_bsa.c'),
        str(H / 'skyrim_pex.c'),
        str(H / 'skyrim_save_reader.c'),
        '-framework', 'Foundation',
        '-lz',
        '-o', str(binary),
    ], check=True)
    res = subprocess.run([str(binary)], text=True, capture_output=True)
    if res.stdout.strip():
        print(res.stdout.strip())
    if res.returncode != 0:
        if res.stderr.strip():
            print(res.stderr.strip())
        raise SystemExit(f'skyrim_save_diagnostics_test failed (exit {res.returncode})')
