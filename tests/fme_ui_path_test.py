"""upstream/fme/fme_nvse_ui.c: UI path traversal, ":N" suffixes and the virtual "childcount" trait.

Builds tests/fme_ui_path_test.c against the REAL upstream/fme/fme_nvse_ui.c (nothing stubbed from it)
and runs it over synthetic guest Tile nodes:

  * children are declared with FNV's own Tile::AddChild semantics (prepend at +0x04, oldest at +0x08),
    so XML declaration order is children.last walked back through node->prev;
  * "*:N" is NVSE's 1-based wildcard ("*:1" and "*:0" are both the first child) while a named "Name:N"
    is 0-based ("MCM:0" is the first MCM, "MCM:1" the second);
  * "Menu/.../childcount" answers Tile::childCount (+0x0c) through both GetUIFloat and
    fme_ui_get_float, which is what MCMMainScript line 167 calls.

No game files are needed: the four guest functions the file calls (Tile::TextToTrait, Tile::GetValue,
Tile::GetOrCreateValue and Tile::Value::SetFloat/SetString) are implemented in the harness.
"""
import subprocess
import tempfile
from pathlib import Path

from native_test_toolchain import COMPILER, PLATFORM_FLAGS, LIBRARIES

root = Path(__file__).resolve().parents[1]
recomp = root / 'upstream/recomp'
host = recomp / 'host'
fme = root / 'upstream/fme'

with tempfile.TemporaryDirectory(prefix='fnv-fme-uitest-') as temp:
    binary = Path(temp) / 'fme-ui-path-test'
    subprocess.run(
        [
            *COMPILER,
            *PLATFORM_FLAGS,
            '-std=gnu11',
            '-O1',
            '-Wall',
            '-Wextra',
            '-Werror',
            # fme_nvse_ui.c keeps a couple of unused parameters behind an interface it must match.
            '-Wno-unused-parameter',
            '-DWITH_FME',
            '-DMACBETH_HOST',
            '-I', str(host / 'fme_shim'),
            '-I', str(fme),
            '-I', str(root / 'macos'),   # FNVGuestMemory.h (the 4 GiB guest window)
            str(root / 'tests/fme_ui_path_test.c'),
            str(fme / 'fme_nvse_ui.c'),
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
        raise SystemExit(f'FME UI path tests failed (exit {result.returncode})')