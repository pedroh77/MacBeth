"""Portable regression for Skyrim Papyrus object-array element assignment."""
from pathlib import Path
import subprocess
import sys
import tempfile

from native_test_toolchain import COMPILER, PLATFORM_FLAGS, LIBRARIES, ROOT

sys.path.insert(0, str(ROOT / 'tools'))
from build import patch_generated_tu


FIXTURE = r'''
#include <stdint.h>

static uint32_t array_type, element_type, edi, edx;
static int use_array, fZF, assignments, errors, branch_count, old_reads;

static uint32_t LDM(uint32_t address, uint32_t size)
{
    (void)size;
    if (address == 1) return array_type;
    if (address == 2) {
        old_reads++;
        return element_type;
    }
    return 0;
}

static void RT_BRANCH(uint32_t address)
{
    if (address == 0xc6134fu) branch_count++;
}

typedef int CPU;
void g_c611c0(CPU *c){
L_c611c0: /* SUB ESP,0x818 */
    edi = 1;
    if (use_array) {
L_c6124e: /* MOV ECX,dword ptr [ESP + 0x83c] */
        edi = 2;
    } else {
        edi = 2;
        goto L_c6134d;
    }
L_c6134d: /* CMP EDX,dword ptr [EDI] */
    fZF = edx == LDM(edi, 4);
L_c6134f: /* JZ 0x00c615d6 */
    if (fZF) goto L_c615d6;
    errors++;
    goto done;
L_c615d6: /* TEST BL,BL */
    assignments++;
done:
    return;
}

static int run_case(int is_array, uint32_t declared, uint32_t source,
                    uint32_t old, int expected_assignment, int expected_branch,
                    int expected_old_reads)
{
    use_array = is_array;
    array_type = declared;
    element_type = old;
    edx = source;
    assignments = errors = branch_count = old_reads = fZF = 0;
    g_c611c0(0);
    return assignments == expected_assignment && errors == !expected_assignment &&
           branch_count == expected_branch && old_reads == expected_old_reads;
}

int main(void)
{
    // A saved BYOHWorkbenchScript instance in an ObjectReference[] is replaced
    // with a new ObjectReference. Other mismatches must still hit validation.
    if (!run_case(1, 0x64cf8281u, 0x64cf8280u, 0x67a79240u, 1, 1, 2)) return 1;
    if (!run_case(1, 0x64cf8281u, 0x64cf8280u, 0x64cf8280u, 1, 0, 1)) return 2;
    if (!run_case(1, 0x64cf8281u, 0x64cf9200u, 0x67a79240u, 0, 0, 1)) return 3;
    if (!run_case(1, 0x64cf9201u, 0x64cf9201u, 0x67a79240u, 0, 0, 1)) return 4;
    if (!run_case(0, 0x64cf8281u, 0x64cf8280u, 0x67a79240u, 0, 0, 1)) return 5;
    if (!run_case(1, 9u, 8u, 4u, 0, 0, 1)) return 6;
    if (!run_case(1, 1u, 0u, 4u, 0, 0, 1)) return 7;
    if (!run_case(1, 0x64cf8281u, 0x64cf8281u, 0x67a79240u, 0, 0, 1)) return 8;
    if (!run_case(1, 0x64cf8281u, 0x64cf8280u, 4u, 0, 0, 2)) return 9;
    if (!run_case(1, 0x64cf8281u, 0x64cf8280u, 0u, 0, 0, 2)) return 10;
    if (!run_case(1, 0x64cf8281u, 0x64cf8280u, 0x67a79241u, 0, 0, 2)) return 11;
    return 0;
}'''


def expect_bad_anchors(source):
    try:
        patch_generated_tu(source)
    except ValueError:
        return
    raise AssertionError('invalid g_c611c0 anchors were accepted')


source = FIXTURE.encode()
patched, was_patched = patch_generated_tu(source)
assert was_patched
assert b'skyrim_array_type=(uint32_t)LDM(edi,4);' in patched
assert b'RT_BRANCH(0xc6134fu);goto L_c615d6;' in patched

unrelated = b'void g_c12345(void) { return; }\n'
assert patch_generated_tu(unrelated) == (unrelated, False)
declaration = b'void g_c611c0(CPU *);\n'
assert patch_generated_tu(declaration) == (declaration, False)

labels = (
    b'L_c611c0: /* SUB ESP,0x818 */',
    b'L_c6124e: /* MOV ECX,dword ptr [ESP + 0x83c] */',
    b'L_c6134d: /* CMP EDX,dword ptr [EDI] */',
    b'L_c6134f: /* JZ 0x00c615d6 */',
    b'L_c615d6: /* TEST BL,BL */',
)
expect_bad_anchors(source + source)
expect_bad_anchors(source.replace(labels[2], b'', 1) + labels[2])
expect_bad_anchors(source.replace(labels[2], labels[2] + b'\n' + labels[2], 1))
scrambled = source.replace(labels[2], b'ANCHOR_SWAP', 1)
scrambled = scrambled.replace(labels[3], labels[2], 1).replace(b'ANCHOR_SWAP', labels[3], 1)
expect_bad_anchors(scrambled)

with tempfile.TemporaryDirectory(prefix='skyrim-array-assignment-') as tmp:
    tmp = Path(tmp)
    c_file = tmp / 'fixture.c'
    binary = tmp / 'fixture'
    c_file.write_bytes(patched)
    subprocess.run(
        [*COMPILER, *PLATFORM_FLAGS, '-std=gnu11', '-O1', c_file, *LIBRARIES, '-o', binary],
        check=True,
    )
    subprocess.run([binary], check=True)
