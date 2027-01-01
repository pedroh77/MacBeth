"""Classic runtime isolation, generated hooks and native SkyUI callbacks."""
from pathlib import Path
import subprocess
import sys
import tempfile

from native_test_toolchain import COMPILER, PLATFORM_FLAGS, LIBRARIES, ROOT

sys.path.insert(0, str(ROOT / 'tools'))
import skse_patches as hooks
import skse_scripts

assert len(hooks.SUPPORTED) == 2 and '0' * 64 not in hooks.SUPPORTED
for accepted_sha in sorted(hooks.SUPPORTED):
    altered_sha = ('0' if accepted_sha[0] != '0' else '1') + accepted_sha[1:]
    assert altered_sha not in hooks.SUPPORTED
source = ['#include "rt.h"']
for addr, (target, name, before) in hooks.CALLS.items():
    source.append(f'L_{addr:x}: /* {name} */\n  g_{target:x}(c);')
for addr, (asm, _) in hooks.LOCALS.items():
    source.append(f'L_{addr:x}: /* {asm} */')
source += ['L_89a13c: ((V)0x1ULL)', 'L_84b50c: if(t17c00&1) goto end;', 'L_end: return;']
source = '\n'.join(source).encode()
patched, sites = hooks.patch_tu(source)
assert sites == hooks.EXPECTED
assert b'g_8f9720(c);if(skse_active)skse_hook' in patched
assert b'skse_hook(c,0x682275,0,0);g_67b720(c);' in patched
assert b'skse_hook(c,0x84e1cd,0,0);g_84cd40(c);if(skse_active)skse_hook(c,0x84e1cd,1,0);' in patched
for site, target in ((0x856cdd, 0x856650), (0x84e1cd, 0x84cd40), (0x84e5e0, 0x84d560)):
    assert (f'skse_hook(c,0x{site:x},0,0);g_{target:x}(c);'
            f'if(skse_active)skse_hook(c,0x{site:x},1,0);').encode() in patched
assert b'skse_hook(c,0x84fc93,0,0);g_922ed0(c);' in patched
assert b'skse_hook(c,0xa60d38,esi,esp)' in patched
assert hooks.patch_tu(b'/* other */') == (b'/* other */', set())
for bad in (source.replace(b'g_8f9720', b'g_999999'),):
    try:
        hooks.patch_tu(bad)
    except ValueError:
        pass
    else:
        raise AssertionError('unexpected translated instruction accepted')
try:
    hooks.patch_tu(source + source)
except ValueError:
    pass
else:
    raise AssertionError('duplicate Skyrim hook label accepted')
partial_source = b'\n'.join(
    line for line in source.split(b'\n') if not line.startswith(b'L_8d83cb:'))
_, partial_sites = hooks.patch_tu(partial_source)
assert set(hooks.EXPECTED) - partial_sites

with tempfile.TemporaryDirectory() as tmp:
    tmp = Path(tmp)
    archive = tmp / 'bad.7z'
    archive.write_bytes(b'invalid')
    try:
        skse_scripts.prepare(tmp / 'root', archive)
    except ValueError:
        assert not (tmp / 'root').exists()
    else:
        raise AssertionError('bad archive accepted')

    partial_root = tmp / 'partial'
    partial_scripts = partial_root / 'scripts'
    partial_scripts.mkdir(parents=True)
    missing_script = sorted(skse_scripts.REQUIRED)[0]
    for name in skse_scripts.REQUIRED - {missing_script}:
        (partial_scripts / (name + '.pex')).write_bytes(b'partial')
    try:
        skse_scripts.prepare(partial_root, archive)
    except ValueError:
        pass
    else:
        raise AssertionError('partial script install accepted')
    assert not (partial_scripts / (missing_script + '.pex')).exists()

    r = ROOT / 'upstream/recomp'
    h = r / 'host'
    binary = tmp / 'skse_test'
    subprocess.run([*COMPILER, *PLATFORM_FLAGS, '-std=gnu11', '-O1', '-DWITH_SKSE',
                    '-DFNV_GAME_SKYRIM', '-I', h, '-I', r, '-I', ROOT / 'macos',
                    ROOT / 'tests/skse_test.c', h / 'script_bridge.c',
                    h / 'skyrim_bsa.c',
                    *sorted(h.glob('skse_*.c')), *LIBRARIES, '-lz', '-o', binary], check=True)
    subprocess.run([binary], check=True)
