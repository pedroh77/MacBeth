"""Compile and run tests/skyrim_save_reader_test.c with ASan + UBSan."""
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
H = ROOT / 'upstream/recomp/host'

with tempfile.TemporaryDirectory(prefix='skyrim-save-reader-') as tmp:
    binary = Path(tmp) / 'skyrim_save_reader_test'
    subprocess.run([
        'xcrun', 'clang', '-std=gnu11', '-O1', '-g',
        '-Wall', '-Wextra', '-Werror',
        '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
        '-I', str(H),
        str(ROOT / 'tests/skyrim_save_reader_test.c'),
        str(H / 'skyrim_bsa.c'),
        str(H / 'skyrim_pex.c'),
        str(H / 'skyrim_save_reader.c'),
        '-lz',
        '-o', str(binary),
    ], check=True)
    res = subprocess.run([str(binary)], text=True, capture_output=True)
    if res.stdout.strip():
        print(res.stdout.strip())
    if res.returncode != 0:
        if res.stderr.strip():
            print(res.stderr.strip())
        raise SystemExit(f'skyrim_save_reader_test failed (exit {res.returncode})')
