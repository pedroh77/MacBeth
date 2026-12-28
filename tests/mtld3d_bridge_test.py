"""Exercise the 32-bit guest <-> 64-bit native mtld3d COM bridge end-to-end."""
import os
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
host = root / 'upstream/recomp/host'
default_dylib = Path('/Users/pedro/git/mtld3d/windows/target/native/aarch64-apple-darwin/release/libd3d9.dylib')
dylib = Path(os.environ.get('FNV_MTLD3D_DYLIB', str(default_dylib)))

if not dylib.is_file():
    print(f'SKIP: mtld3d dylib not found at {dylib}; set FNV_MTLD3D_DYLIB to run.', flush=True)
    raise SystemExit(0)

with tempfile.TemporaryDirectory(prefix='fnv-mtld3d-bridge-') as temp:
    work = Path(temp)
    binary = work / 'mtld3d-bridge-test'
    common = ['xcrun', 'clang', '-O1', '-DFNV_PROBE', '-I', str(root / 'macos'),
              '-I', str(host), '-I', str(root / 'upstream/recomp')]
    objects = []
    sources = [root / 'tests/mtld3d_bridge_test.m', root / 'macos/FNVDisplay.c',
               *[host / (name + '.c') for name in ['d3d9', 'd3d9_null', 'd3d9_mtld3d', 'scene_camera', 'gheap', 'com']]]
    for index, source in enumerate(sources):
        obj = work / f'{index}.o'
        language = ['-fobjc-arc'] if source.suffix == '.m' else []
        subprocess.run([*common, *language, '-c', str(source), '-o', str(obj)], check=True)
        objects.append(str(obj))
    frameworks = ['Foundation', 'AppKit', 'Metal', 'QuartzCore', 'CoreGraphics']
    subprocess.run(['xcrun', 'clang', *objects,
                    *[arg for name in frameworks for arg in ['-framework', name]], '-o', str(binary)], check=True)
    base_env = dict(os.environ)
    base_env['FNV_RENDERER'] = 'mtld3d'
    base_env['FNV_MTLD3D_DYLIB'] = str(dylib)
    base_env['FNV_MTLD3D_LOG_DIR'] = str(work / 'logs')
    base_env['FNV_MTLD3D_CACHE_DIR'] = str(work / 'cache')
    for key in ('FNV_FRAME_PACING', 'FNV_FRAME_LATENCY', 'FNV_MAX_FPS', 'FNV_NOVSYNC', 'MTLD3D_CONFIG'):
        base_env.pop(key, None)
    cases = [
        (None, {}),
        ('cpu', {}),
        ('native', {}),
        ('adaptive', {}),
        ('native', {'FNV_FRAME_LATENCY': '1'}),
        ('native', {'FNV_FRAME_LATENCY': 'auto'}),
        ('native', {'MTLD3D_CONFIG': 'present.maxFrameLatency=3'}),
    ]
    for mode, extra in cases:
        env = dict(base_env)
        if mode:
            env['FNV_FRAME_PACING'] = mode
        env.update(extra)
        result = subprocess.run([str(binary)], cwd=work, env=env, timeout=45)
        if result.returncode == 77:
            print('SKIP: host has no Metal device; mtld3d bridge test skipped.', flush=True)
            break
        result.check_returncode()
