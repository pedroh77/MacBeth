"""Opt-in AppKit integration test for the Skyrim launcher SKSE checkbox and Play handler.

Compiles the real macos/OptionsSkyrim.m with -DWITH_SKSE -DFNV_GAME_SKYRIM and presents the
real FNVOptionsController in a temporary process. External display, mod-manager and unrelated
LSFG/ReShade dependencies are stubbed in tests/skse_launcher_test.m. Preferences use a unique
NSUserDefaults suite that is removed when the test ends. Never launches the game.
"""
import os
import subprocess
import tempfile
from pathlib import Path

root = Path(__file__).resolve().parents[1]
macos = root / 'macos'


def main():
    with tempfile.TemporaryDirectory(prefix='fnv-skse-launcher-') as temp:
        work = Path(temp)
        binary = work / 'skse-launcher-test'
        subprocess.run(
            [
                'xcrun', 'clang',
                '-fobjc-arc',
                '-O1',
                '-Wall', '-Wextra',
                '-DWITH_SKSE',
                '-DFNV_GAME_SKYRIM',
                '-I', str(macos),
                str(macos / 'OptionsSkyrim.m'),
                str(root / 'tests/skse_launcher_test.m'),
                '-framework', 'Cocoa',
                '-o', str(binary),
            ],
            check=True,
        )
        env = dict(os.environ)
        env['FNV_MUTE_AUDIO'] = '1'
        env['FNV_RENDERER'] = 'legacy'
        for key in ('SKYRIM_SCRIPT_EXT', 'FNV_PROFILE_INI_DIR', 'FNV_HEADLESS',
                    'FNV_SKIP_LAUNCHER', 'SKYRIM_SKIP_LAUNCHER',
                    'FNV_WINDOWED', 'FNV_BORDERLESS', 'FNV_NOVSYNC'):
            env.pop(key, None)
        result = subprocess.run(
            [str(binary), str(work)],
            text=True,
            capture_output=True,
            env=env,
            timeout=60,
        )
        print(result.stdout.strip())
        if result.returncode != 0:
            if result.stderr.strip():
                print(result.stderr.strip(), flush=True)
            raise SystemExit(f'skse launcher integration test failed (exit {result.returncode})')


if __name__ == '__main__':
    main()
