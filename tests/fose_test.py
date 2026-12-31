"""FOSE profile isolation, translated sites, FWE command coverage and guest callbacks."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile

from native_test_toolchain import COMPILER, PLATFORM_FLAGS, LIBRARIES

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / 'tools'))
import script_ext_patches as patches  # noqa: E402

gog, steam = [json.loads((root / 'symbols' / game / 'metadata.json').read_text())['sha256']
              for game in ('fallout3', 'fallout3-steam')]
assert not patches.is_supported(gog, 'fme') and not patches.is_supported(gog, 'legacy')
assert patches.fose_runtime_define(gog) == 'FME_FO3_GOG'
assert patches.fose_runtime_define(steam) == 'FME_FO3_STEAM'
assert len(patches.expected_labels(gog, 'fose')) == 41
assert len(patches.expected_labels(steam, 'fose')) == 40
sample = b"""#include "rt.h"
L_519b28:
  x = ((V)0xf54b78ULL);
L_50d514:
  y = ((V)0x1238ULL) + ((V)0x1238ULL) + ((V)0x1238ULL);
L_519ab0:
  z = ((V)0x1238ULL);
"""
for sha in (patches.FNV_GOG_SHA256, 'f' * 64, '0' * 64, None):
    assert patches.fose_runtime_define(sha) is None
    assert patches.patch_tu(sample, sha, 'fose') == (sample, set())
patched, sites = patches.patch_tu(sample, gog.upper(), 'fose')
assert sites == {'L_519b28:', 'L_50d514:'}
assert b'x = ((V)host_script_cmd_base)' in patched
assert patched.count(b'((V)host_script_cmd_max_opcode)') == 3
assert b'z = ((V)0x1238ULL)' in patched
try:
    patches.patch_tu(sample.replace(b'0x1238', b'0x1111', 1), gog, 'fose')
except ValueError as error:
    assert 'L_50d514' in str(error)
else:
    raise AssertionError('mismatched command bound accepted')
steam_sample = b"""#include "rt.h"
L_9be682:
  a = ((V)0xfa22d8ULL);
L_5cb202:
  b = ((V)0x1238ULL);
L_78a0a3:
  c = ((V)0x1110c4cULL) + ((V)0x1110c4cULL) + ((V)0x1110c4cULL);
L_78a06b:
  d = ((V)0x1110c4cULL);
"""
spatched, ssites = patches.patch_tu(steam_sample, steam.upper(), 'fose')
assert ssites == {'L_9be682:', 'L_5cb202:', 'L_78a0a3:'}
assert b'(fose_on_load(), ((V)0xfa22d8ULL))' in spatched
assert spatched.count(b'((V)host_script_cmd_max_opcode)') == 1
assert spatched.count(b'((V)(host_script_cmd_base+40u*host_script_cmd_count+4u))') == 3
assert b'L_78a06b:\n  d = ((V)0x1110c4cULL);' in spatched

r = root / 'upstream/recomp'
h = r / 'host'
f = root / 'upstream/fme'
with tempfile.TemporaryDirectory() as temp:
    for define, label in (('FME_FO3_GOG', 'GOG'), ('FME_FO3_STEAM', 'Steam')):
        binary = Path(temp) / f'fose_test_{define}'
        subprocess.run([*COMPILER, *PLATFORM_FLAGS, '-std=gnu11', '-O1',
                        '-DFNV_GAME_FALLOUT3', '-DWITH_FOSE', f'-D{define}',
                        '-I', root / 'macos', '-I', r, '-I', h, '-I', f,
                        root / 'tests/fose_test.c', r / 'rt_dispatch.c', h / 'gheap.c',
                        h / 'script_bridge.c', h / 'fose_macbeth.c', h / 'fose_input.c', h / 'input.c', f / 'fme_fose.c',
                        *LIBRARIES, '-o', binary], check=True)
        result = subprocess.run([binary], check=True, capture_output=True, text=True)
        assert f'FOSE {label} command table and callbacks passed' in result.stdout

    binary = Path(temp) / 'fose_input_test'
    subprocess.run([*COMPILER, *PLATFORM_FLAGS, '-std=gnu11', '-O1', '-DWITH_FOSE',
                    '-I', h, root / 'tests/fose_input_test.c', h / 'fose_input.c',
                    h / 'input.c', *LIBRARIES, '-o', binary], check=True)
    subprocess.run([binary], check=True)
