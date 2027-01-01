"""Shared opt-in isolated QA harness for Skyrim LE + SKSE Classic 1.7.3 + SkyUI 5.1.

Never run in CI (requires a packaged Skyrim.app, GameData, SkyUI files and a manual save).
Every game launch enforces FNV_MUTE_AUDIO=1 in the filtered child environment and refuses to
start if that exact value is missing.
"""
from __future__ import annotations
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tempfile

# Matches upstream/recomp/host/input.c dikmap (unshifted characters only; Skyrim console
# commands and SkyUI search are case-insensitive).
CHAR_TO_DIK = {
    '1': 0x02, '2': 0x03, '3': 0x04, '4': 0x05, '5': 0x06,
    '6': 0x07, '7': 0x08, '8': 0x09, '9': 0x0A, '0': 0x0B,
    '-': 0x0C, '=': 0x0D, '[': 0x1A, ']': 0x1B, ';': 0x27,
    '\'': 0x28, '`': 0x29, '\\': 0x2B, ',': 0x33, '.': 0x34,
    '/': 0x35, ' ': 0x39,
    'q': 0x10, 'w': 0x11, 'e': 0x12, 'r': 0x13, 't': 0x14,
    'y': 0x15, 'u': 0x16, 'i': 0x17, 'o': 0x18, 'p': 0x19,
    'a': 0x1E, 's': 0x1F, 'd': 0x20, 'f': 0x21, 'g': 0x22,
    'h': 0x23, 'j': 0x24, 'k': 0x25, 'l': 0x26,
    'z': 0x2C, 'x': 0x2D, 'c': 0x2E, 'v': 0x2F, 'b': 0x30,
    'n': 0x31, 'm': 0x32,
}

DIK = {
    'esc': 0x01, 'backspace': 0x0E, 'tab': 0x0F, 'enter': 0x1C, 'space': 0x39,
    'tilde': 0x29, 'shift': 0x2A, 'ctrl': 0x1D, 'alt': 0x38,
    'up': 0xC8, 'down': 0xD0, 'left': 0xCB, 'right': 0xCD,
    'f1': 0x3B, 'f2': 0x3C, 'f3': 0x3D, 'f4': 0x3E, 'f5': 0x3F,
    'f6': 0x40, 'f7': 0x41, 'f8': 0x42, 'f9': 0x43, 'f10': 0x44,
    'w': 0x11, 'a': 0x1E, 's': 0x1F, 'd': 0x20, 'e': 0x12, 'r': 0x13,
    't': 0x14, 'y': 0x15, 'q': 0x10, 'f': 0x21, 'i': 0x17, 'm': 0x32, 'j': 0x24,
    'c': 0x2E, 'x': 0x2D, 'z': 0x2C, 'v': 0x2F, 'b': 0x30, 'n': 0x31,
    '1': 0x02, '2': 0x03, '3': 0x04, '4': 0x05, '5': 0x06,
    '6': 0x07, '7': 0x08, '8': 0x09, '9': 0x0A, '0': 0x0B,
}


def parse_loaded_keys_payload(raw: str) -> list[int]:
    raw = raw.strip()
    if raw == '':
        raise ValueError('malformed empty loaded_keys line')
    if raw.lower() == 'none':
        return []
    tokens = raw.split(',')
    if any(re.fullmatch(r'\d+', token) is None or int(token) <= 0
           for token in tokens):
        raise ValueError(f'malformed loaded_keys payload: {raw!r}')
    return [int(token) for token in tokens]


def _parse_load_info(text: str) -> dict:
    return {
        'text': text,
        'paths': [(m.start(), m.group(1)) for m in re.finditer(
            r'(?m)^\[skse\] loading registrations (.+)$', text)],
        'loaded': [(m.start(), tuple(int(x) for x in m.groups())) for m in re.finditer(
            r'(?m)^\[skse:ev\] loaded menus=(\d+) keys=(\d+) controls=(\d+) mods=(\d+)$',
            text)],
        'loaded_keys': [(m.start(), m.group(1)) for m in re.finditer(
            r'(?m)^\[skse:ev\] loaded_keys(.*)$', text)],
        'rejected': len(re.findall(r'rejected malformed sidecar', text)),
    }


def parse_load_segments(log: str) -> tuple[list[dict], dict]:
    markers = list(re.finditer(
        r'(?m)^\[skse:state\] [^\n]*\btag=load\b[^\n]*$', log))
    if not markers:
        return [], _parse_load_info(log)
    segments = [_parse_load_info(log[:markers[0].start()])]
    segments.extend(_parse_load_info(log[previous.end():current.start()])
                    for previous, current in zip(markers, markers[1:]))
    return segments, _parse_load_info(log[markers[-1].end():])


def assert_no_leaked_registrations(info: dict, label: str = 'trailing'):
    if info.get('paths') or info.get('loaded') or info.get('loaded_keys') or info.get('rejected'):
        raise ValueError(f'{label} contains registration load evidence')


def validate_valid_load_segment(seg: dict, *, label: str, saves_dir=None,
                                expected_name=None, expected_counts=None,
                                expected_keys=None, allow_zero_keys: bool = False):
    def require(condition, message):
        if not condition:
            raise ValueError(f'{label}: {message}')

    paths = seg.get('paths', [])
    loaded = seg.get('loaded', [])
    loaded_keys = seg.get('loaded_keys', [])
    require(seg.get('rejected', 0) == 0, 'unexpected malformed sidecar rejection')
    require(len(paths) == 1, f'expected exactly one registration path, got {len(paths)}')
    require(len(loaded) == 1, f'expected exactly one loaded event, got {len(loaded)}')
    require(len(loaded_keys) == 1,
            f'expected exactly one loaded_keys event, got {len(loaded_keys)}')
    path_pos, path_text = paths[0]
    loaded_pos, counts = loaded[0]
    loaded_keys_pos, raw_keys = loaded_keys[0]
    require(path_pos < loaded_pos < loaded_keys_pos,
            'registration path, loaded event, and loaded_keys event are out of order')
    path = Path(path_text)
    if saves_dir is not None:
        require(path.parent.resolve() == Path(saves_dir).resolve(),
                f'wrong registration directory: {path.parent}')
    if expected_name is not None:
        require(path.name.casefold() ==
                (str(expected_name) + '.macbeth-skse').casefold(),
                f'unexpected registration filename: {path.name}')
    klist = parse_loaded_keys_payload(raw_keys)
    require(len(klist) == counts[1], 'loaded_keys count does not match loaded event')
    require(len(set(klist)) == len(klist), 'duplicate loaded key codes')
    require(counts[0] > 0 and counts[3] > 0,
            'loaded counts contain zero menus or mods')
    if expected_keys is not None:
        want = {int(x) for x in expected_keys}
        if not want:
            require(counts[1] == 0 and raw_keys.strip().lower() == 'none' and
                    klist == [], 'expected an explicit zero-key loaded_keys payload')
        else:
            require(counts[1] > 0 and set(klist) == want and len(klist) == len(want),
                    'loaded key codes do not match expected keys')
    elif not allow_zero_keys:
        require(counts[1] > 0, 'loaded counts contain zero keys')
    if expected_counts is not None:
        want_counts = tuple(int(x) for x in expected_counts)
        require(counts == want_counts,
                f'loaded counts mismatch: {counts} != {want_counts}')
    return path, counts, klist


class InputBuilder:
    def __init__(self, start=0):
        self.frame = start
        self.lines = []

    def at(self, frame):
        self.frame = max(self.frame, frame)
        return self

    def wait(self, frames):
        self.frame += frames
        return self

    def tap(self, key, gap=12):
        code = DIK[key] if isinstance(key, str) else int(key)
        self.lines.append(f'{self.frame} tap {code}')
        self.frame += gap
        return self

    def hold(self, key, length, gap=12):
        code = DIK[key] if isinstance(key, str) else int(key)
        self.lines.append(f'{self.frame} hold {code} {length}')
        self.frame += length + gap
        return self

    def mouse(self, dx, dy, gap=6):
        self.lines.append(f'{self.frame} mouse {int(dx)} {int(dy)}')
        self.frame += gap
        return self

    def wheel(self, dz, gap=8):
        self.lines.append(f'{self.frame} wheel {int(dz)}')
        self.frame += gap
        return self

    def click(self, btn=0, gap=12):
        self.lines.append(f'{self.frame} click {int(btn)}')
        self.frame += gap
        return self

    def waitsteady(self, frames=1, min_draws=400, gap=20):
        self.lines.append(f'{self.frame} waitsteady {frames} {min_draws}')
        self.frame += gap
        return self

    def dump(self, gap=15):
        self.lines.append(f'{self.frame} dump')
        self.frame += gap
        return self

    def type_text(self, text, step=5):
        for ch in text.lower():
            if ch not in CHAR_TO_DIK:
                raise ValueError(f'Unsupported character {ch!r} in input script')
            self.lines.append(f'{self.frame} tap {CHAR_TO_DIK[ch]}')
            self.frame += step
        return self

    def console(self, *commands, close_gap=20, close=True):
        self.tap('tilde', gap=20)
        for cmd in commands:
            self.type_text(cmd, step=5)
            self.tap('enter', gap=16)
        if close:
            self.tap('tilde', gap=close_gap)
        elif close_gap:
            self.wait(close_gap)
        return self

    def coc(self, cell, wait_frames=120):
        # `coc` automatically closes the console and shows a loading screen.
        self.console(f'coc {cell}', close=False, close_gap=wait_frames)
        self.waitsteady(1, 200, gap=60)
        return self

    def load_continue(self):
        self.at(160).waitsteady(3, 9, gap=45).tap('enter', gap=75).tap('enter', gap=50)
        self.waitsteady(1, 400, gap=120)
        return self

    def quit(self):
        self.lines.append(f'{self.frame} quit')
        return self

    def build(self):
        return '\n'.join(self.lines) + '\n'


def assert_isolated_dir(root: Path):
    resolved = root.resolve()
    home_saves = (Path.home() / 'Library/Application Support/Skyrim').resolve()
    home_mods = (Path.home() / 'Library/Application Support/MacBeth/Mods').resolve()
    if str(resolved).startswith(str(home_saves)) or str(resolved).startswith(str(home_mods)):
        raise SystemExit(f'Refusing to write inside live user directory: {resolved}')
    return resolved


def stage_profile(root: Path, save: Path, skyui: Path | None, ini_dir: Path,
                  *, enable_skyui=True):
    root = assert_isolated_dir(root)
    mods = root / 'mods'
    profile = mods / 'profiles/Default'
    game = root / 'user/My Games/Skyrim'
    local = root / 'user/LocalAppData/Skyrim'
    frames = root / 'frames'
    for path in (profile, mods / 'mods', mods / 'overwrite', game / 'Saves',
                 game / 'Logs/Script', local, frames):
        path.mkdir(parents=True, exist_ok=True)
    mod_entries = []
    plugins = b'Skyrim.esm\r\nUpdate.esm\r\nDawnguard.esm\r\nHearthFires.esm\r\nDragonborn.esm\r\n'
    if enable_skyui:
        if skyui is None:
            raise ValueError('skyui directory required when enable_skyui=True')
        mod = mods / 'mods/SkyUI'
        mod.mkdir(parents=True, exist_ok=True)
        for name in ('SkyUI.esp', 'SkyUI.bsa'):
            shutil.copyfile(skyui / name, mod / name)
        mod_entries.append({'id': 'SkyUI', 'name': 'SkyUI', 'enabled': True})
        plugins += b'SkyUI.esp\r\n'
    (mods / 'active_profile.txt').write_text('Default\n')
    (profile / 'modlist.json').write_text(json.dumps({
        'version': 1, 'mods': mod_entries,
        'profileSpecificSaves': False, 'profileSpecificIni': False, 'manualPlugins': []
    }))
    for folder in (local, profile):
        (folder / 'plugins.txt').write_bytes(plugins)
    shutil.copyfile(save, game / 'Saves' / save.name)
    sidecar = save.with_suffix('.macbeth-skse')
    if enable_skyui and sidecar.is_file():
        shutil.copyfile(sidecar, game / 'Saves' / sidecar.name)
    prefs = (ini_dir / 'SkyrimPrefs.ini').read_text(errors='replace')
    prefs = re.sub(r'(?m)^bGamepadEnable=.*$', 'bGamepadEnable=0', prefs)
    if 'bGamepadEnable=' not in prefs:
        prefs += '\n[MAIN]\nbGamepadEnable=0\n'
    (game / 'SkyrimPrefs.ini').write_text(prefs)
    (game / 'Skyrim.ini').write_text(
        '[General]\nsLanguage=ENGLISH\nsIntroSequence=\n'
        '[Interface]\nbShowTutorials=0\n'
        '[Papyrus]\nbEnableLogging=1\nbEnableTrace=1\n')
    return game


def build_env(app: Path, root: Path, *, skse_mode=True, trace=True, renderer='legacy',
              quit_after=200, dump_dir=None, dump_frames='200', input_script=None,
              extra_env=None, width=1024, height=640):
    if width <= 0 or height <= 0:
        raise ValueError(f'width and height must be positive (got {width}x{height})')
    root = assert_isolated_dir(root)
    bundle = app.resolve() / 'Contents'
    game_data = (bundle / 'Resources/GameData').resolve()
    if not game_data.is_dir():
        raise SystemExit(f'Missing read-only GameData at {game_data}')
    env = {k: v for k, v in os.environ.items() if not k.startswith(('FNV_', 'SKYRIM_'))}
    if os.environ.get('SKYRIM_SKSE_SCRIPTS_DIR', '').startswith('/'):
        env['SKYRIM_SKSE_SCRIPTS_DIR'] = os.environ['SKYRIM_SKSE_SCRIPTS_DIR']
    env.update(
        SKYRIM_ROOT=str(game_data),
        SKYRIM_USER_DIR=str((root / 'user').resolve()),
        SKYRIM_MODS_ROOT=str((root / 'mods').resolve()),
        SKYRIM_SCRIPT_EXT='1' if skse_mode else '0',
        SKYRIM_TRACE_SKSE='1' if trace else '0',
        FNV_STDERR='1',
        FNV_HEADLESS='1',
        FNV_MUTE_AUDIO='1',
        FNV_SKIP_LAUNCHER='1',
        FNV_WINDOWED='1',
        SKYRIM_OUTPUT_WIDTH=str(width),
        SKYRIM_OUTPUT_HEIGHT=str(height),
        SKYRIM_RENDER_SCALE='1',
        FNV_QUIT_AFTER=str(quit_after),
        FNV_RENDERER=renderer,
        FNV_DUMP_FRAMES=dump_frames,
    )
    if dump_dir is not None:
        env['FNV_DUMP_DIR'] = str(Path(dump_dir).resolve())
    if input_script is not None:
        env['FNV_INPUT_SCRIPT'] = str(Path(input_script).resolve())
    if extra_env:
        env.update(extra_env)
    return env


def verify_mute_env(env: dict):
    if env.get('FNV_MUTE_AUDIO') != '1':
        raise SystemExit('Refusing to launch game without FNV_MUTE_AUDIO=1 in child environment')


def safe_child_path(root: Path, name, *, label='file') -> Path:
    """Return a path strictly inside the isolated root, rejecting traversal/symlinks."""
    root_path = Path(root)
    root_resolved = assert_isolated_dir(root_path)
    rel = Path(name)
    if rel.is_absolute():
        raise SystemExit(f'Refusing absolute {label} path outside QA root: {name}')
    resolved = (root_resolved / rel).resolve()
    try:
        resolved.relative_to(root_resolved)
    except ValueError:
        raise SystemExit(f'Refusing {label} path outside QA root: {name}')
    if resolved == root_resolved:
        raise SystemExit(f'Refusing {label} path naming QA root itself: {name}')
    return root_path / rel


def run_game(app: Path, root: Path, keys_text: str, *, skse_mode=True, trace=True,
             renderer='legacy', quit_after=200, dump_frames='200', timeout=260,
             log_name='game.log', dump_dir=None, key_name='keys', extra_env=None,
             width=1024, height=640):
    if width <= 0 or height <= 0:
        raise ValueError(f'width and height must be positive (got {width}x{height})')
    assert_isolated_dir(root)
    # Validate both destinations before writing either file.
    keys_path = safe_child_path(root, key_name, label='input key')
    log_path = safe_child_path(root, log_name, label='log')
    bundle = app.resolve() / 'Contents'
    keys_path.write_text(keys_text)
    if dump_dir is None:
        dump_dir = root / 'frames'
    Path(dump_dir).mkdir(parents=True, exist_ok=True)
    env = build_env(app, root, skse_mode=skse_mode, trace=trace, renderer=renderer,
                    quit_after=quit_after, dump_dir=dump_dir, dump_frames=dump_frames,
                    input_script=keys_path, extra_env=extra_env,
                    width=width, height=height)
    verify_mute_env(env)
    rc = 0
    try:
        with log_path.open('wb') as stream:
            proc = subprocess.run([str(bundle / 'MacOS/Skyrim')], env=env, stdout=stream,
                                  stderr=subprocess.STDOUT, timeout=timeout)
        rc = proc.returncode
    except subprocess.TimeoutExpired:
        rc = 124
    text = log_path.read_text(errors='replace')
    return rc, text, log_path


def parse_state_snapshots(log_text: str):
    snaps = []
    cur = None
    for line in log_text.splitlines():
        if '[skse:state] ' in line:
            part = line.split('[skse:state] ', 1)[1]
            fields = dict(re.findall(r'(\w+)=([^\s]+)', part))
            cur = {'meta': fields, 'items': [], 'effects': [],
                   'instances': [], 'plain_instances': []}
            snaps.append(cur)
        elif cur is not None and '[skse:state:item] ' in line:
            part = line.split('[skse:state:item] ', 1)[1]
            m_name = re.search(r'name="(.*)"', part)
            fields = dict(re.findall(r'(\w+)=([^\s"]+)', part))
            if m_name:
                fields['name'] = m_name.group(1)
            cur['items'].append(fields)
        elif cur is not None and '[skse:state:eff] ' in line:
            part = line.split('[skse:state:eff] ', 1)[1]
            fields = dict(re.findall(r'(\w+)=([^\s]+)', part))
            cur['effects'].append(fields)
        elif cur is not None and '[skse:instance:plain] ' in line:
            part = line.split('[skse:instance:plain] ', 1)[1]
            m_name = re.search(r'name="(.*)"', part)
            fields = dict(re.findall(r'(\w+)=([^\s"]+)', part))
            if m_name:
                fields['name'] = m_name.group(1)
            cur['plain_instances'].append(fields)
        elif cur is not None and '[skse:instance] ' in line:
            part = line.split('[skse:instance] ', 1)[1]
            m_name = re.search(r'name="(.*)"', part)
            fields = dict(re.findall(r'(\w+)=([^\s"]+)', part))
            if m_name:
                fields['name'] = m_name.group(1)
            cur['instances'].append(fields)
    return snaps


def parse_sidecar(path: Path) -> dict:
    data = Path(path).read_bytes()
    pos = 0

    def take(fmt):
        nonlocal pos
        size = struct.calcsize(fmt)
        if pos + size > len(data):
            raise ValueError('truncated sidecar')
        values = struct.unpack_from(fmt, data, pos)
        pos += size
        return values

    def one(fmt):
        return take(fmt)[0]

    def take_str(limit):
        nonlocal pos
        n = one('<H')
        if n == 0 or n >= limit or pos + n > len(data):
            raise ValueError('invalid sidecar name length')
        raw = data[pos:pos + n]
        pos += n
        if b'\0' in raw:
            raise ValueError('invalid sidecar name')
        try:
            return raw.decode('utf-8')
        except UnicodeDecodeError as exc:
            raise ValueError('invalid sidecar name encoding') from exc

    def take_name():
        return take_str(128)

    magic, version = take('<II')
    if magic != 0x534B4556 or version not in (1, 2):
        raise ValueError('invalid sidecar header')
    plugins = []
    if version == 2:
        pcount = one('<I')
        if pcount > 255:
            raise ValueError('invalid sidecar plugin count')
        seen_mods = set()
        for _ in range(pcount):
            mod_idx = one('<B')
            if mod_idx >= 255 or mod_idx in seen_mods:
                raise ValueError('invalid sidecar plugin index')
            seen_mods.add(mod_idx)
            plugins.append((mod_idx, take_str(260)))
    menus = []
    for _ in range(one('<I')):
        handle = one('<Q')
        menus.append((handle, take_name()))
    keys = []
    for _ in range(one('<I')):
        handle = one('<Q')
        code = one('<I')
        keys.append((handle, code))
    controls = []
    for _ in range(one('<I')):
        handle = one('<Q')
        controls.append((handle, take_name()))
    mods = []
    for _ in range(one('<I')):
        handle = one('<Q')
        mods.append((handle, take_name(), take_name()))
    if one('<I') != 0x534B454E:
        raise ValueError('invalid sidecar trailer')
    if pos != len(data):
        raise ValueError('trailing bytes after sidecar trailer')
    return {
        'version': version,
        'plugins': plugins,
        'menus': menus,
        'keys': keys,
        'controls': controls,
        'mods': mods,
        'counts': (len(menus), len(keys), len(controls), len(mods)),
        'key_codes': [code for _, code in keys],
    }


def check_log_health(log_text: str, *, expect_skse=True):
    issues = []
    for bad in ('TRAP', 'SIGSEGV', 'SIGABRT', 'SIGBUS', 'SIGILL',
                'Segmentation fault', 'Bus error', 'Abort trap',
                'Assertion failed'):
        if bad in log_text:
            issues.append(f'fatal marker {bad!r}')
    if '[input] FNV_QUIT_AFTER' in log_text:
        issues.append('timeout clean-exit marker [input] FNV_QUIT_AFTER')
    if '[input] script quit' not in log_text:
        issues.append('missing [input] script quit marker')
    for line in log_text.splitlines():
        if 'rejected malformed sidecar' in line:
            issues.append(f'sidecar rejection: {line.strip()}')
    if expect_skse:
        if '[skse] Skyrim Classic, experimental SkyUI 5.1 compatibility enabled' not in log_text:
            issues.append('missing SKSE initialization marker')
        counts = [int(n) for n in re.findall(
            r'\[skse\] registered (\d+) Papyrus functions\b', log_text)]
        if not counts:
            issues.append('missing registered Papyrus functions marker')
        elif any(n != 62 for n in counts):
            issues.append(f'expected 62 Papyrus functions on each registration, got {counts}')
        seen_widget = False
        for line in log_text.splitlines():
            if ('[skse:ev] mod SKIWF_widgetLoaded ' in line or
                    '[skse:gfx] SendModEvent SKIWF_widgetLoaded ' in line):
                seen_widget = True
            if '[skse:ui]' in line and 'ok=0' in line:
                # Ignore empty HUD root failures only strictly before SKIWF_widgetLoaded.
                if not seen_widget and 'HUD Menu .' in line:
                    continue
                issues.append(f'unexpected UI ok=0: {line.strip()}')
    else:
        for line in log_text.splitlines():
            if '[skse]' in line or '[skse:' in line:
                issues.append(f'unexpected SKSE trace in disabled mode: {line.strip()}')
    return issues


def check_remap(log_text: str) -> list[str]:
    """Require ordered StartRemapMode -> EndRemapMode -> SendModEvent keymap change."""
    state = 0
    for line in log_text.splitlines():
        # Event registration lines mention SKICP_keymapChanged but are not changes.
        if 'RegisterFor' in line or 'UnregisterFor' in line:
            continue
        if state == 0:
            if '[skse:gfx] StartRemapMode' in line:
                state = 1
        elif state == 1:
            if line.strip() == '[skse:gfx] EndRemapMode key=64':
                state = 2
        elif state == 2:
            if line.startswith('[skse:gfx] SendModEvent SKICP_keymapChanged '):
                state = 3
                break
    issues = []
    if state < 1:
        issues.append('missing ordered [skse:gfx] StartRemapMode marker')
    if state < 2:
        issues.append('missing ordered EndRemapMode marker after StartRemapMode')
    if state < 3:
        issues.append('missing ordered [skse:gfx] SendModEvent SKICP_keymapChanged marker')
    return issues


def _ordered_search(text: str, steps, *, label: str) -> list[str]:
    issues = []
    pos = 0
    for name, pattern in steps:
        match = re.search(pattern, text[pos:], re.M)
        if not match:
            issues.append(f'missing ordered {label} marker: {name}')
            return issues
        pos += match.end()
    return issues


def check_smoke(log_text: str, saves_dir: Path, *, pre_quicksave=None,
                pre_sidecar=None) -> list[str]:
    """Validate the SkyUI smoke run, including ordered callbacks and fresh saves."""
    issues = list(check_log_health(log_text))
    if not re.search(r'\[skse\] ENGLISH: [1-9]\d* translations\b', log_text):
        issues.append('missing nonempty ENGLISH translation table')
    if not re.search(r'\[skse:gfx\] ExtendData\s+b=1\b', log_text):
        issues.append('missing successful ExtendData call')

    inventory = [
        ('menu InventoryMenu open', r'\[skse:ev\] menu InventoryMenu open\b'),
        ('AllowTextInput b=1',
         r'\[skse:gfx\]\s*AllowTextInput\s+b\s*=\s*1\b'),
        ('AllowTextInput b=0',
         r'\[skse:gfx\]\s*AllowTextInput\s+b\s*=\s*0\b'),
        ('menu InventoryMenu close', r'\[skse:ev\] menu InventoryMenu close\b'),
    ]
    issues.extend(_ordered_search(log_text, inventory, label='smoke inventory'))

    journal = [
        ('menu Journal Menu open', r'\[skse:ev\] menu Journal Menu open\b'),
        ('configPanel.flushOptionBuffers ok=1',
         r'(?m)^(?=[^\n]*configPanel\.flushOptionBuffers)'
         r'(?=[^\n]*ok=1(?![0-9]))[^\n]*$'),
        ('menu Journal Menu close', r'\[skse:ev\] menu Journal Menu close\b'),
    ]
    issues.extend(_ordered_search(log_text, journal, label='smoke Journal Menu'))

    widget = re.search(
        r'(?m)^(?=[^\n]*widget\.initCommit)(?=[^\n]*ok=1(?![0-9]))[^\n]*$',
        log_text)
    if not widget:
        issues.append('missing smoke marker: line with widget.initCommit and ok=1')

    saves = Path(saves_dir)
    for filename, previous in (
            ('quicksave.ess', pre_quicksave),
            ('quicksave.macbeth-skse', pre_sidecar)):
        path = saves / filename
        if not path.is_file():
            issues.append(f'missing smoke save file {filename}')
            continue
        try:
            size = path.stat().st_size
        except OSError as exc:
            issues.append(f'cannot stat smoke save file {filename}: {exc}')
            continue
        if size <= 0:
            issues.append(f'empty smoke save file {filename}')
        if previous is not None and _file_identity(path) == previous:
            issues.append(f'stale smoke save file {filename} (unchanged from pre-run)')
    return issues


def default_paths():
    support = Path.home() / 'Library/Application Support'
    return (
        Path.cwd() / 'build/SKSE-Validated/Skyrim.app',
        None,
        support / 'MacBeth/Mods/Skyrim/mods/SkyUI_5_1-3863-5-1',
        support / 'Skyrim/UserDocuments/My Games/Skyrim',
    )


def _file_identity(path: Path):
    try:
        st = path.stat()
    except FileNotFoundError:
        return None
    return (st.st_ino, st.st_size, st.st_mtime_ns, st.st_ctime_ns)


def main():
    def_app, def_save, def_skyui, def_ini = default_paths()
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('scenario', choices=['vanilla-off', 'probe', 'script'])
    p.add_argument('--app', type=Path, default=def_app)
    p.add_argument('--save', type=Path, default=def_save)
    p.add_argument('--skyui', type=Path, default=def_skyui)
    p.add_argument('--ini-dir', type=Path, default=def_ini)
    p.add_argument('--root', type=Path, default=None, help='Reuse an existing isolated root')
    p.add_argument('--cell', default='QASmoke')
    p.add_argument('--cmd', action='append', default=[], help='Console command(s) to run')
    p.add_argument('--keys-file', type=Path, default=None)
    p.add_argument('--renderer', default='legacy', choices=['legacy', 'mtld3d'])
    p.add_argument('--quit-after', type=int, default=200)
    p.add_argument('--timeout', type=int, default=260)
    p.add_argument('--wait-after', type=int, default=120)
    p.add_argument('--no-skyui', action='store_true')
    p.add_argument('--skse-off', action='store_true')
    p.add_argument('--log-name', default='game.log')
    p.add_argument('--expect', action='append', default=[], metavar='MARKER',
                   help='Repeatable case-sensitive literal log marker required for PASS')
    p.add_argument('--width', type=int, default=1024)
    p.add_argument('--height', type=int, default=640)
    p.add_argument('--expect-remap', action='store_true',
                   help='Require ordered F6 keymap remap markers in the log')
    args = p.parse_args()
    if any(not marker.strip() for marker in args.expect):
        print('ISSUE: empty --expect marker', flush=True)
        raise SystemExit(1)

    reuse = args.root is not None
    root = args.root.resolve() if reuse else Path(tempfile.mkdtemp(prefix=f'macbeth-qa-{args.scenario}-'))
    print(f'QA root: {root}', flush=True)
    if not reuse:
        if args.save is None:
            p.error('--save is required (no default save is bundled)')
        enable_skyui = (args.scenario != 'vanilla-off') and not args.no_skyui
        stage_profile(root, args.save, args.skyui if enable_skyui else None, args.ini_dir,
                      enable_skyui=enable_skyui)
    saves_dir = root / 'user/My Games/Skyrim/Saves'
    quicksave = saves_dir / 'quicksave.ess'
    pre_quicksave = _file_identity(quicksave)

    skse_mode = (args.scenario != 'vanilla-off') and not args.skse_off
    if args.scenario == 'vanilla-off':
        ib = InputBuilder().load_continue()
        ib.dump().tap('i', gap=60).dump().tap('tab', gap=60).dump().tap('esc', gap=60)
        ib.tap('m', gap=60).dump().tap('esc', gap=60).tap('f5', gap=100).quit()
        keys = ib.build()
    elif args.scenario == 'probe':
        ib = InputBuilder().load_continue()
        cmds = [f'coc {args.cell}'] + list(args.cmd) + ['getskseversion']
        ib.console(*cmds, close_gap=args.wait_after)
        ib.dump().quit()
        keys = ib.build()
    else:
        if not args.keys_file:
            p.error('--keys-file required for script scenario')
        keys = args.keys_file.read_text()

    rc, log_text, log_path = run_game(
        args.app, root, keys, skse_mode=skse_mode, trace=True, renderer=args.renderer,
        quit_after=args.quit_after, dump_frames='200', timeout=args.timeout,
        log_name=args.log_name, width=args.width, height=args.height,
    )
    print(f'Exit code: {rc}, log: {log_path}', flush=True)
    issues = check_log_health(log_text, expect_skse=skse_mode)
    snaps = parse_state_snapshots(log_text)
    print(f'State snapshots: {len(snaps)}', flush=True)
    for s in snaps:
        print('  STATE', s['meta'], f"items={len(s['items'])} effs={len(s['effects'])}")
    if args.scenario == 'vanilla-off':
        sidecars = list(saves_dir.glob('*.macbeth-skse'))
        if sidecars:
            issues.append(f'unexpected sidecar files in vanilla mode: {sidecars}')
        post_quicksave = _file_identity(quicksave)
        if post_quicksave is None:
            issues.append('vanilla quicksave.ess missing')
        else:
            if post_quicksave[1] <= 0:
                issues.append('vanilla quicksave.ess is empty')
            if post_quicksave == pre_quicksave:
                issues.append('vanilla quicksave.ess is stale (not rewritten this run)')
    if rc != 0:
        issues.append(f'nonzero exit code {rc}')
    if issues:
        for i in issues:
            print('ISSUE:', i, flush=True)
        raise SystemExit(1)
    if args.scenario == 'vanilla-off':
        print('PASS', flush=True)
        return
    if not args.expect_remap and not args.expect:
        print('CAPTURE ONLY', flush=True)
        raise SystemExit(2)
    if args.expect_remap:
        issues.extend(check_remap(log_text))
    for marker in args.expect:
        if not marker.strip() or marker not in log_text:
            issues.append(f'missing expected log marker {marker!r}')
    if issues:
        for i in issues:
            print('ISSUE:', i, flush=True)
        raise SystemExit(1)
    print('PASS', flush=True)


if __name__ == '__main__':
    main()
