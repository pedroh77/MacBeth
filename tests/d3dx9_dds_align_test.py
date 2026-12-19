"""upstream/recomp/host/d3dx9.c: compressed DDS levels are block-aligned before CreateTexture.

DDS stores every mip of a compressed format in 4x4 blocks, so a 253x86 DXT5 surface is really 64x22
blocks and the nearest texture extent is 256x88. The loader used to ask the device for 253x86, whose
level is 64x22 blocks of 64 bytes -- 22400 bytes, 128 short of the 22528 the file holds -- and every
mip whose width was not a multiple of 4 was copied at the wrong row stride.

Builds tests/d3dx9_dds_align_test.c against the REAL upstream/recomp/host/d3dx9.c, with the `d3d9_*`
entry points, `com_*`, `host_path`, `MEM`, `gmalloc` and `gfree` stubbed by the harness, and checks:

  * 253x86 single-mip DXT5 -> CreateTexture(256, 88) and all 22528 bytes copied;
  * 17x13 three-mip DXT5 -> CreateTexture(20, 16), mip 0 copied directly, mip 1 (2x2 blocks into a
    3x2 destination) and mip 2 (1x1 block into a 2x1 destination) copied row by row, zero padded;
  * uncompressed 32-bit 253x86 is NOT rounded up (it stays 253x86);
  * no level is written past its size and no level overreads the file (the DDS is placed so its last
    byte is the last byte of a mapped page, and every destination level has a sentinel after it);
  * CreateTexture returning 0 makes DDS loading fail without calling d3d9_texture_level_data or
    d3d9_texture_dirty.

No game files or Apple frameworks are needed.
"""
import subprocess
import sys
import tempfile
from pathlib import Path

from native_test_toolchain import COMPILER, PLATFORM_FLAGS, LIBRARIES

root = Path(__file__).resolve().parents[1]
host = root / 'upstream/recomp/host'
apple_frameworks = (
    ['-framework', 'CoreFoundation', '-framework', 'CoreGraphics', '-framework', 'ImageIO']
    if sys.platform == 'darwin' else []
)

with tempfile.TemporaryDirectory(prefix='fnv-dds-align-') as temp:
    binary = Path(temp) / 'd3dx9-dds-align-test'
    subprocess.run(
        [
            *COMPILER,
            *PLATFORM_FLAGS,
            '-std=gnu11',
            '-O1',
            '-Wall',
            '-Wextra',
            '-Werror',
            '-I', str(root / 'macos'),   # FNVGuestMemory.h (the 4 GiB guest window)
            '-I', str(host),
            '-I', str(root / 'upstream/recomp'),
            str(root / 'tests/d3dx9_dds_align_test.c'),
            *apple_frameworks,
            *LIBRARIES,
            '-o', str(binary),
        ],
        check=True,
    )
    result = subprocess.run([str(binary)], text=True, capture_output=True)
    print(result.stdout.strip())
    if result.returncode:
        if result.stderr.strip():
            print(result.stderr.strip(), flush=True)
        raise SystemExit(f'd3dx9 DDS alignment tests failed (exit {result.returncode})')