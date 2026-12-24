# /// script
# requires-python = ">=3.9"
# dependencies = ["xxhash>=3.5,<4"]
# ///
"""Offline profile audit. uv run tools/vnv_audit.py [package.wabbajack]"""
import argparse
import base64
from collections import Counter, defaultdict
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import zipfile

import xxhash

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tests'))
from fme_compat_bridge_test import build_bridge, build_fme_objects

HOME = Path.home()
SUPPORT = HOME / 'Library/Application Support/MacBeth'
NAMES = {'Viva New Vegas': 'base', 'Viva New Vegas Extended': 'extended'}
VANILLA = ('FalloutNV.esm', 'DeadMoney.esm', 'HonestHearts.esm', 'OldWorldBlues.esm',
           'LonesomeRoad.esm', 'GunRunnersArsenal.esm', 'ClassicPack.esm', 'MercenaryPack.esm',
           'TribalPack.esm', 'CaravanPack.esm')


def digest(data):
    h = xxhash.xxh64()
    if isinstance(data, Path):
        with data.open('rb') as stream:
            for chunk in iter(lambda: stream.read(1024 * 1024), b''):
                h.update(chunk)
    else:
        h.update(data)
    return base64.b64encode(h.digest()[::-1]).decode()


def patch(source, delta, size):
    """Read the VNV package's Octodiff v1 SHA1 copy/literal stream in memory."""
    if delta[:19] != b'OCTODELTA\x01\x04SHA1\x14\0\0\0' or delta[39:42] != b'>>>':
        raise ValueError('unsupported delta format')
    pos = 42
    result = bytearray()
    while pos < len(delta):
        op = delta[pos]
        pos += 1
        if op == 0x60:
            start, length = struct.unpack_from('<QQ', delta, pos)
            pos += 16
            data = source
        elif op == 0x80:
            length, = struct.unpack_from('<Q', delta, pos)
            start = pos + 8
            pos = start + length
            data = delta
        else:
            raise ValueError('unsupported delta instruction')
        if start + length > len(data) or len(result) + length > size:
            raise ValueError('invalid delta range')
        result.extend(memoryview(data)[start:start+length])
    if len(result) != size or hashlib.sha1(result).digest() != delta[19:39]:
        raise ValueError('delta target mismatch')
    return result


def masters(plugin):
    with plugin.open('rb') as f:
        header = f.read(24)
        if header[:4] != b'TES4':
            raise ValueError('not a TES4 file')
        length, = struct.unpack_from('<I', header, 4)
        if length > 16 << 20:
            raise ValueError('invalid TES4 header length')
        block = f.read(length)
    pos = 0
    while pos < length:
        tag, n = struct.unpack_from('<4sH', block, pos)
        pos += 6
        if tag == b'XXXX' and n == 4:
            n, tag = struct.unpack_from('<I4s', block, pos)
            pos += 10  # 32-bit size, real tag, unused 16-bit size
        if pos + n > len(block):
            raise ValueError('truncated TES4 field')
        if tag == b'MAST':
            yield block[pos:pos+n].rstrip(b'\0').decode('cp1252')
        pos += n


def scan(binary, path):
    deps = list(masters(path))
    text = subprocess.check_output([binary, '--scan', path], text=True,
                                   encoding='utf-8', errors='replace')
    stats, report = text.split('\n', 1)
    status, scripts, commands, calls, missing, misses = map(int, stats.split())
    return dict(status=['Vanilla', 'Ready', 'Partial', 'Not yet'][status], masters=deps,
                scripts=scripts, commands=commands, calls=calls, missing=missing, missing_calls=misses,
                top_missing=report.partition('Most used missing commands:\n')[2].strip().splitlines())


def child(root, name):
    if not name or name in ('.', '..') or '/' in name or '\\' in name:
        raise ValueError('invalid filename')
    return root / name


def extract(archive, parts):
    with tempfile.TemporaryDirectory() as tmp:
        for part in parts:
            # A nested FOMOD needs a seekable file. Never use member names as destinations.
            if isinstance(archive, bytes):
                file = Path(tmp) / 'nested'
                file.write_bytes(archive)
                archive = file
            archive = subprocess.check_output(['/usr/bin/bsdtar', '-xOf', archive, '--', part.replace('\\', '/')])
    return archive.read_bytes() if isinstance(archive, Path) else archive


def materialize(z, directive, sources, output):
    if directive['$type'] == 'InlineFile':
        data = z.read(directive['SourceDataID'])
    else:
        key, *parts = directive['ArchiveHashPath']
        if key not in sources:
            raise ValueError('source unavailable or different hash')
        data = extract(sources[key], parts)
        if directive['$type'] == 'PatchedFromArchive':
            if digest(data) != directive['FromHash']:
                raise ValueError('patch input mismatch')
            data = patch(data, z.read(directive['PatchID']), directive['Size'])
    if digest(data) != directive['Hash']:
        raise ValueError('target hash mismatch')
    output.write_bytes(data)


def archive_info(a, opts):
    state = a['State']
    game = 'GameFileSource' in state['$type']
    path = child(opts.data, state['GameFile'].split('\\')[-1]) if game else child(opts.downloads, a['Name'])
    ok = path.is_file() and path.stat().st_size == a['Size'] and digest(path) == a['Hash']
    return path, dict(name=a['Name'], hash=a['Hash'], size=a['Size'], verified=ok,
                      source=state['$type'].split(',')[0], mod_id=state.get('ModID'),
                      game=state.get('GameName'), file_id=state.get('FileID'),
                      version=state.get('Version') or state.get('GameVersion'))


def selections(rows):
    """Recover the selected archive subtrees, including FOMOD variants, from resolved directives."""
    paths = Counter()
    for row in rows:
        source = row.get('ArchiveHashPath', [])
        if len(source) < 2:
            continue
        key, *nested, path = source
        target = row['To'].split('\\')[2:]
        path = path.split('\\')
        while path and target and path[-1].casefold() == target[-1].casefold():
            path.pop()
            target.pop()
        if nested or path or target:
            paths[key, tuple(nested), '\\'.join(path), '\\'.join(target)] += 1
    return [dict(archive=k, nested=n, source=s, destination=t, files=count)
            for (k, n, s, t), count in sorted(paths.items())]


def inventory(rows):
    categories = defaultdict(list)
    for row in rows:
        name = row['To'].split('\\', 2)[2]
        path = name.lower()
        if path.endswith(('.dll', '.asi', '.exe', '.dylib')):
            categories['binaries'].append(name)
        elif path.endswith(('.ini', '.json', '.toml', '.cfg')):
            categories['settings'].append(name)
        elif path.startswith(('nvse\\plugins\\scripts\\', 'nvse\\scripts\\', 'scripts\\')):
            categories['scripts'].append(name)
        elif path.startswith('shaders\\') or path.endswith(('.vso', '.pso', '.fx', '.hlsl')):
            categories['shaders'].append(name)
        elif path.endswith(('.esp', '.esm', '.bsa')):
            categories['plugins_and_bsas'].append(name)
    return {k: sorted(v) for k, v in categories.items()}


def installed(opts, name, binary):
    profile = opts.mods / 'profiles' / name
    if not (profile / 'modlist.json').is_file():
        return None
    mods = json.loads((profile / 'modlist.json').read_text())['mods']
    enabled = [m for m in mods if m['enabled']]
    order = [line.strip().lstrip('*') for line in (profile / 'plugins.txt').read_text(encoding='utf-8-sig').splitlines()
             if line.strip() and not line.startswith('#')]
    files = {}
    for directory in [opts.data, *(child(opts.mods / 'mods', m['id']) for m in enabled), opts.mods / 'overwrite']:
        if directory.is_dir():
            files.update({p.name.lower(): p for p in directory.iterdir() if p.is_file()})
    plugins = {}
    seen = set()
    for plugin in order:
        file = files.get(plugin.lower())
        if file is None:
            plugins[plugin] = {'error': 'missing file'}
            continue
        info = scan(binary, file)
        info['missing_or_late_masters'] = [m for m in info['masters'] if m.lower() not in seen]
        info['hash'] = digest(file)
        plugins[plugin] = info
        seen.add(plugin.lower())
    return dict(enabled=[m['name'] for m in enabled], load_order=order, plugins=plugins)


def check_render_profile(binary, work, slug, enabled, mods, z, sources):
    """Exercise the real FME reader on winning VNV 11.8.26 files in isolation."""
    root = work / slug
    data = root / 'Data'
    winners = {}
    for mod in enabled:
        for row in mods[mod]:
            parts = row['To'].split('\\')[2:]
            key = '/'.join(parts).lower()
            shader = len(parts) == 3 and key.startswith('shaders/loose/') and key.endswith(('.pso', '.vso'))
            ini = key.endswith('.ini') and (key.startswith('nvse/plugins/') or
                                            (len(parts) == 2 and key.startswith(('config/', 'uio/'))))
            if not (shader or ini):
                continue
            if any(p in ('', '.', '..') or '/' in p or ':' in p for p in parts):
                raise ValueError('invalid render fixture path')
            winners[key] = (mod, row, parts)
    shaders = {}
    for key, (mod, row, parts) in winners.items():
        dest = data.joinpath(*parts)
        dest.parent.mkdir(parents=True, exist_ok=True)
        materialize(z, row, sources, dest)
        if key.startswith('shaders/'):
            shaders[dest.name] = mod
    standalone = {name for name, mod in shaders.items()
                  if mod in ('Blood Decal Flashing Fix', 'Vanilla Plus Tonemapper')}
    depth = {name for name, mod in shaders.items() if mod == 'Depth Resolve - NVSE'}
    terrain = {name for name, mod in shaders.items() if mod == 'Vanilla Plus Terrain'}
    particles = {name for name, mod in shaders.items() if mod == 'Vanilla Plus Particles'}
    expected = standalone | depth | terrain | particles
    lod = {name for name, mod in shaders.items() if mod == 'LOD Flicker Fix - NVSE'}
    if (len(shaders), len(expected), len(particles), len(lod)) != {
            'base': (276, 37, 0, 239), 'extended': (292, 73, 30, 219)}[slug]:
        raise ValueError(f'{slug} shader inventory differs from VNV 11.8.26')
    config = data / 'Config' / 'MacBethVNV.ini'
    config.parent.mkdir(exist_ok=True)
    # Compare actual filenames for each provider independently. The staged profile includes LOD
    # Flicker Fix, so its pack enables Reverse-Z automatically; explicit settings still opt out.
    cases = [
        ('default', '', expected | lod),
        ('lod-disabled', 'LODFlickerFix=0', expected),
        ('no-depth', 'DepthResolve=0', standalone | terrain | lod),
        ('no-terrain', 'VanillaPlusTerrain=0', standalone | depth | particles | lod),
        ('particles-disabled', 'VanillaPlusParticles=0', standalone | depth | terrain | lod),
        ('particles-requested-no-depth', 'DepthResolve=0\nVanillaPlusParticles=1',
         standalone | terrain | lod),
        ('reverse-z', 'LODFlickerFix=1', expected | lod),
        ('diagnostic', 'AllowUnsafeLooseShaders=1', set(shaders)),
    ]
    for mode, settings, wanted in cases:
        config.write_text(f'[Fixes]\n{settings}\n')
        result = subprocess.check_output([binary, '--render', root], text=True).splitlines()
        loaded = {line[7:] for line in result if line.startswith('loaded ')}
        if (loaded != wanted or f'skipped {len(shaders) - len(wanted)}' not in result or
                f'map {512 if slug == "extended" else 0}' not in result):
            raise ValueError(f'{slug} {mode} mismatch: {sorted(loaded ^ wanted)}, {result[:2]}, {result[-1:]}')
        print(f'{slug} {mode} passed, {len(loaded)}/{len(shaders)} loose shaders')


def audit(opts, z, binary, work):
    manifest = json.loads(z.read('modlist'))
    archives, sources = {}, {}
    for a in manifest['Archives']:
        path, info = archive_info(a, opts)
        archives[a['Hash']] = info
        if info['verified']:
            sources[a['Hash']] = path
    profiles, mods, tools = defaultdict(dict), defaultdict(list), []
    for row in manifest['Directives']:
        parts = row['To'].split('\\')
        if parts[0] == 'profiles' and parts[-1] in ('modlist.txt', 'plugins.txt'):
            profiles[parts[1]][parts[-1]] = z.read(row['SourceDataID']).decode('utf-8-sig').splitlines()
        if parts[0] == 'mods' and parts[2].lower() != 'meta.ini' and not parts[-1].lower().endswith('.mohidden'):
            mods[parts[1]].append(row)
        if parts[0].startswith('__'):
            tools.append(row['To'])
    if not NAMES.keys() <= profiles.keys():
        raise ValueError('expected VNV Base and Extended in this package')
    opts.out.mkdir(parents=True, exist_ok=True)
    cache = {}
    def save(name, obj):
        (opts.out / name).write_text(json.dumps(obj, indent=2, ensure_ascii=False) + '\n')
    save('archives.json', {'version': manifest['Version'], 'archives': list(archives.values()),
                           'manual': sorted(tools)})
    print(f'Verified {len(sources)} of {len(archives)} sources')
    for name, slug in NAMES.items():
        files = profiles[name]
        order = [p.strip().lstrip('*') for p in files['plugins.txt'] if p.strip() and not p.startswith('#')]
        enabled = [m[1:] for m in reversed(files['modlist.txt']) if m.startswith('+')]
        if opts.check_render:
            check_render_profile(binary, work, slug, enabled, mods, z, sources)
        plugins, entries = {}, []
        for mod in enabled:
            rows = mods[mod]
            ids = sorted({r['ArchiveHashPath'][0] for r in rows if r.get('ArchiveHashPath')})
            entries.append(dict(name=mod, files=len(rows), archives=ids, selections=selections(rows),
                                **inventory(rows),
                                patches=sum(r['$type']=='PatchedFromArchive' for r in rows),
                                nested=sum(len(r.get('ArchiveHashPath', []))>2 for r in rows)))
            for row in rows:
                target = row['To'].split('\\')[2:]
                if len(target) == 1 and target[0].lower().endswith(('.esp', '.esm')):
                    plugins[target[0].lower()] = row
        save(f'vnv-{slug}.json', dict(profile=name, version=manifest['Version'], mods=entries, load_order=order))
        results = {}
        for plugin in order:
            row = plugins.get(plugin.lower())
            key = row['Hash'] if row else plugin
            if key not in cache:
                try:
                    if row:
                        path = work / 'target.esp'
                        materialize(z, row, sources, path)
                    elif plugin in VANILLA:
                        path = child(opts.data, plugin)
                    else:
                        raise ValueError('no enabled directive')
                    cache[key] = dict(hash=digest(path), **scan(binary, path))
                except (OSError, ValueError, KeyError, subprocess.CalledProcessError, struct.error) as exc:
                    cache[key] = {'error': str(exc).replace(str(opts.downloads), '<downloads>')}
            info = cache[key].copy()
            if 'masters' in info:
                seen = {p.lower() for p, i in results.items() if 'error' not in i}
                info['missing_or_late_masters'] = [m for m in info['masters'] if m.lower() not in seen]
            results[plugin] = info
        local = installed(opts, name, binary)
        if local:
            local['absent_mods'] = [m for m in enabled if m not in local['enabled']]
            local['absent_plugins'] = [p for p in order if p not in local['load_order']]
            local['different_plugins'] = [p for p, info in results.items() if 'hash' in info
                                          and p in local['plugins'] and 'hash' in local['plugins'][p]
                                          and info['hash'] != local['plugins'][p]['hash']]
        save(f'audit-{slug}.json', dict(profile=name, version=manifest['Version'], targets=results, installed=local))
        print(name, len(enabled), 'mods', Counter(r.get('status', 'unavailable') for r in results.values()))
        for p, r in results.items():
            if 'error' in r or r.get('missing'):
                print(p, r.get('error') or r['missing'])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('package', type=Path, nargs='?')
    parser.add_argument('--mods', type=Path, default=SUPPORT / 'Mods/FalloutNV')
    parser.add_argument('--downloads', type=Path, default=SUPPORT / 'Downloads/FalloutNV')
    parser.add_argument('--data', type=Path, default=HOME / 'Applications/Fallout New Vegas.app/Contents/Resources/GameData/Data')
    parser.add_argument('--out', type=Path, default=ROOT / 'build/vnv-audit')
    parser.add_argument('--check-render', action='store_true',
                        help='check VNV 11.8.26 winning configs and shaders in an isolated FME guest')
    opts = parser.parse_args()
    if not opts.package:
        packages = list(opts.downloads.glob('*.wabbajack'))
        if len(packages) != 1:
            parser.error('specify the VNV .wabbajack package')
        opts.package = packages[0]
    with tempfile.TemporaryDirectory() as tmp, zipfile.ZipFile(opts.package) as z:
        work = Path(tmp)
        defines = ['-DWITH_FME'] + (['-DTEST_VNV'] if opts.check_render else [])
        binary = build_bridge(work, 'scanner', defines, build_fme_objects(work, test_handlers=opts.check_render))
        audit(opts, z, binary, work)


if __name__ == '__main__':
    main()
