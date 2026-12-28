"""Compile and run the frame pacing coordinator / adaptive controller unit tests."""
import subprocess
import tempfile
from pathlib import Path

root = Path(__file__).resolve().parents[1]
macos = root / 'macos'

with tempfile.TemporaryDirectory(prefix='fnv-frame-pacing-') as temp:
    work = Path(temp)
    binary = work / 'frame-pacing-test'
    common = ['xcrun', 'clang', '-O2', '-Wall', '-Wextra', '-Werror', '-I', str(macos)]

    subprocess.run([*common, '-std=c99', str(root / 'tests/frame_pacing_test.c'),
                    '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True, cwd=work)

    # The shared header must also compile cleanly under Objective-C ARC.
    objc_probe = work / 'frame_pacing_probe.m'
    objc_probe.write_text('#include "FNVFramePacing.h"\nint main(void) { return 0; }\n')
    subprocess.run([*common, '-x', 'objective-c', '-fobjc-arc', '-std=c99',
                    '-fsyntax-only', str(objc_probe)], check=True)
