#!/usr/bin/env python3
"""Compile and run tests/oblivion_runtime_fixes_test.c against upstream/recomp/rt_dispatch.c."""
import pathlib
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent


def main() -> int:
    with tempfile.TemporaryDirectory(prefix='oblivion-fixes-test-') as tmp:
        exe = pathlib.Path(tmp) / 'oblivion_runtime_fixes_test'
        cmd = [
            'xcrun', 'clang', '-std=gnu11', '-O1',
            '-Wall', '-Wextra', '-Werror',
            '-Wno-unused-parameter', '-Wno-unused-function',
            '-DFNV_GAME_OBLIVION',
            f'-I{ROOT / "upstream/recomp"}',
            str(ROOT / 'upstream/recomp/rt_dispatch.c'),
            str(ROOT / 'tests/oblivion_runtime_fixes_test.c'),
            '-lm',
            '-o', str(exe),
        ]
        subprocess.run(cmd, check=True)
        subprocess.run([str(exe)], check=True)
    return 0


if __name__ == '__main__':
    sys.exit(main())
