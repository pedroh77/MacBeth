"""Optional real-package integration driver for the Wabbajack installer backend.

This compiles tests/vnv_install_driver.m with the production Objective-C sources and runs the
shared installation backend (package inspection, archive verification, profile preparation, final
profile commit, activation and persistence reload). It is not used by the synthetic unit tests;
they stay offline in tests/modlist_io_test.py.

Example (use disposable paths for every writable argument):

    python3 tests/vnv_install_driver.py install \
        --package VivaNewVegas.wabbajack --profile "Viva New Vegas" \
        --game-data /path/to/GameData/Data --game-root /path/to/GameData \
        --storage /path/to/disposable/MacBeth/Mods/FalloutNV \
        --user-dir /path/to/disposable/UserDocuments \
        --profile-name "VNV Base Clean" --report report.json \
        --downloads /path/to/readonly/downloads

    python3 tests/vnv_install_driver.py verify \
        --game-root /path/to/GameData \
        --storage /path/to/disposable/MacBeth/Mods/FalloutNV \
        --user-dir /path/to/disposable/UserDocuments \
        --profile-name "VNV Base Clean" --report verify.json
"""
import argparse
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
MACOS = ROOT / 'macos'

FME_STUB_HEADER = '''\
#pragma once
enum {
    FME_MACBETH_COMPAT_UNAVAILABLE = -1, FME_MACBETH_COMPAT_PLAIN = 0, FME_MACBETH_COMPAT_OK = 1,
    FME_MACBETH_COMPAT_PARTIAL = 2, FME_MACBETH_COMPAT_NO = 3,
};
typedef struct {
    int status;
    int scripts, commands, calls;
    int missing, missing_calls;
    char report[4096];
} FmeMacbethCompat;
int fme_macbeth_compat_available(void);
int fme_macbeth_compat_scan_plugin(const char *plugin_path, FmeMacbethCompat *out);
int fme_macbeth_compat_last_run(const char *tsv_path, const char *mod, char *report, size_t cap);
'''

FME_STUB_SOURCE = '''\
#include <stddef.h>
int fme_macbeth_compat_available(void) { return 1; }
int fme_macbeth_compat_scan_plugin(const char *plugin_path, void *out) {
    (void)plugin_path; (void)out; return 0;
}
int fme_macbeth_compat_last_run(const char *tsv, const char *mod, char *report, size_t cap) {
    (void)tsv; (void)mod; if (report && cap) report[0] = 0; return 0;
}
'''


def compile_driver(work: Path) -> Path:
    include = work / 'fme_include'
    include.mkdir(parents=True, exist_ok=True)
    (include / 'fme_macbeth_shim.h').write_text(FME_STUB_HEADER)
    stub = work / 'fme_stub.c'
    stub.write_text(FME_STUB_SOURCE)
    binary = work / 'vnv-install-driver'
    sources = [MACOS / name for name in (
        'FNVModlistIO.m', 'FNVFomodInstaller.m', 'FNVNexusClient.m', 'FNVWabbajack.m',
        'FNVWabbajackInstall.m', 'FNVWabbajackProfile.m')]
    sources += [ROOT / 'tests/vnv_install_driver.m', stub]
    subprocess.run([
        'xcrun', 'clang', '-fobjc-arc', '-O1', '-Wall', '-Wextra', '-Werror',
        '-I', str(include), '-I', str(MACOS),
        '-framework', 'AppKit', '-framework', 'Foundation', '-framework', 'ImageIO',
        '-framework', 'CoreGraphics', '-lz',
        *[str(s) for s in sources], '-o', str(binary),
    ], check=True)
    return binary


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest='mode', required=True)
    ins = sub.add_parser('install')
    ins.add_argument('--package', required=True, type=Path)
    ins.add_argument('--profile', required=True)
    ins.add_argument('--game-data', required=True, type=Path)
    ins.add_argument('--game-root', required=True, type=Path)
    ins.add_argument('--storage', required=True, type=Path)
    ins.add_argument('--user-dir', required=True, type=Path)
    ins.add_argument('--profile-name', required=True)
    ins.add_argument('--report', required=True, type=Path)
    ins.add_argument('--downloads', required=True, type=Path)
    ver = sub.add_parser('verify')
    ver.add_argument('--game-root', required=True, type=Path)
    ver.add_argument('--storage', required=True, type=Path)
    ver.add_argument('--user-dir', required=True, type=Path)
    ver.add_argument('--profile-name', required=True)
    ver.add_argument('--report', required=True, type=Path)
    args = parser.parse_args()

    with tempfile.TemporaryDirectory(prefix='macbeth-vnv-driver-') as tmp:
        binary = compile_driver(Path(tmp))
        env = os.environ.copy()
        if args.mode == 'install':
            env['MACBETH_WABBAJACK_CACHE_DIR'] = str(args.downloads)
            cmd = [str(binary), 'install', str(args.package), args.profile,
                   str(args.game_data), str(args.game_root), str(args.storage),
                   str(args.user_dir), args.profile_name, str(args.report)]
        else:
            cmd = [str(binary), 'verify', str(args.game_root), str(args.storage),
                   str(args.user_dir), args.profile_name, str(args.report)]
        result = subprocess.run(cmd, env=env)
        sys.exit(result.returncode)


if __name__ == '__main__':
    main()
