"""Native ARM64 tests for whole-program cached-register liveness specialization."""
import json
import shutil
import subprocess
import sys
from pathlib import Path

from native_test_toolchain import COMPILER, PLATFORM_FLAGS, LIBRARIES

ROOT = Path(__file__).resolve().parents[1]
EMIT = ROOT / "tools/translate/emit.py"
WORK = ROOT / "tests/.emit-liveness-test"
sys.path.insert(0, str(ROOT / "tools/translate"))
import flaglive


def insn(a, length, mnemonic, ops):
    return {"a": a, "len": length, "m": mnemonic, "ops": ops}


def reg(off, size=4):
    return ["register", off, size]


def const(value, size=4):
    return ["const", value, size]


def copy(dst, src):
    return ["COPY", dst, [src]]


def branch(target):
    return ["BRANCH", None, [["ram", target, 4]]]


def cbranch(target, condition):
    return ["CBRANCH", None, [["ram", target, 4], condition]]


def ret(a):
    return insn(a, 1, "RET", [
        ["LOAD", reg(644), [["const", 417, 8], reg(16)]],
        ["RETURN", None, [reg(16)]],
    ])


def fn(entry, name, insns):
    return {"entry": entry, "name": name, "insns": insns}


def emit(fns, extra=None, hooks=None, name="program", output_dir=None):
    jsonl = WORK / f"{name}.jsonl"
    jsonl.write_text("\n".join(json.dumps(f) for f in fns) + "\n")
    jsonl.with_name(jsonl.name + ".userops.json").write_text("[]")
    output_dir = output_dir or WORK / "out"
    cmd = [sys.executable, str(EMIT), str(jsonl), str(output_dir)]
    if extra:
        path = WORK / f"{name}.extra.json"
        path.write_text(json.dumps({str(k): v for k, v in extra.items()}))
        cmd += ["--extra", str(path)]
    if hooks:
        path = WORK / f"{name}.hooks.txt"
        path.write_text(hooks)
        cmd += ["--hooks", str(path)]
    result = subprocess.run(cmd, capture_output=True, text=True)
    assert result.returncode == 0, f"emit.py failed:\n{result.stdout}\n{result.stderr}"
    report = json.loads((output_dir / "emit_report.json").read_text())
    assert report["skipped"] == 0, report
    files = sorted(output_dir.glob("tu_*.c"))
    return "\n".join(p.read_text() for p in files), files


def build_and_run(files, harness, name="liveness-test"):
    main_c = WORK / f"{name}.c"
    main_c.write_text(harness)
    binary = WORK / name
    cmd = [*COMPILER, *PLATFORM_FLAGS, "-std=gnu11", "-O1", "-Wall", "-Wextra", "-Werror",
           "-I", str(ROOT / "upstream/recomp"), *(str(p) for p in files), str(main_c),
           *LIBRARIES, "-o", str(binary)]
    result = subprocess.run(cmd, capture_output=True, text=True)
    assert result.returncode == 0, f"compile/link failed:\n{result.stdout}\n{result.stderr}"
    run = subprocess.run([str(binary)], capture_output=True, text=True, timeout=15)
    assert run.returncode == 0, f"runtime failed:\n{run.stdout}\n{run.stderr}"
    assert "LIVENESS-OK" in run.stdout, run.stdout
    return run.stdout


def site_body(text, addr):
    start = text.index(f"L_{addr:x}:")
    end = text.find("\nL_", start + 1)
    return text[start:] if end < 0 else text[start:end]


def analysis_unit_tests():
    partial = fn(0x500000, "partial", [
        insn(0x500000, 1, "MOV AL,1", [copy(reg(0, 1), const(1, 1))]),
        ret(0x500001),
    ])
    row = flaglive.summarize_regs(partial)["rows"][0]
    assert row["use"] & 1 and row["may_def"] & 1 and not row["must_def"] & 1

    cpuid = flaglive.summarize_regs(fn(0x500100, "cpuid", [
        insn(0x500100, 1, "CPUID", []),
    ]))["rows"][0]
    assert cpuid["kind"] == "opaque_call"
    assert cpuid["use"] == cpuid["may_def"] == flaglive.ALL_MASK and cpuid["must_def"] == 0

    trap = flaglive.summarize_regs(fn(0x500200, "trap", [
        insn(0x500200, 1, "INT3", []),
    ]))["rows"][0]
    assert trap["kind"] == "trap" and not trap["succ"] and not trap["tails"]

    no_st = flaglive.summarize_regs(fn(0x500300, "no_st", [
        insn(0x500300, 1, "MMX", [copy(reg(4352, 8), reg(4368, 8))]),
    ]), no_st=True)["rows"][0]
    assert no_st["use"] & flaglive.ST_MASK == flaglive.ST_MASK
    assert no_st["may_def"] & flaglive.ST_MASK == flaglive.ST_MASK

    hooked = flaglive.summarize_regs(partial, hook_addrs={0x500000})
    assert hooked["opaque"]


def main():
    analysis_unit_tests()
    WORK.mkdir(exist_ok=True)
    try:
        fns = [
            # A dirty EBX is irrelevant to a callee that reads EAX only.
            fn(0x600000, "dead_state_caller", [
                insn(0x600000, 1, "MOV EBX,55", [copy(reg(12), const(0x55))]),
                insn(0x600001, 1, "STC", [copy(reg(512, 1), const(1, 1))]),
                insn(0x600002, 1, "MOV ST0,ST1", [copy(reg(4352, 10), reg(4368, 10))]),
                insn(0x600003, 5, "CALL 0x600100", [["CALL", None, [const(0x600100, 8)]]]),
                ret(0x600008),
            ]),
            fn(0x600100, "eax_reader", [
                insn(0x600100, 1, "MOV ECX,EAX", [copy(reg(4), reg(0))]),
                ret(0x600101),
            ]),
            fn(0x600120, "ecx_reader", [
                insn(0x600120, 1, "MOV EAX,ECX", [copy(reg(0), reg(4))]),
                ret(0x600121),
            ]),
            fn(0x600320, "flag_writer", [
                insn(0x600320, 1, "STC", [copy(reg(518, 1), const(1, 1))]),
                ret(0x600321),
            ]),
            # CF is overwritten after this call and is dead at the call boundary.
            fn(0x600200, "dead_flags", [
                insn(0x600200, 1, "STC", [copy(reg(512, 1), const(1, 1))]),
                insn(0x600201, 5, "CALL 0x600100", [["CALL", None, [const(0x600100, 8)]]]),
                insn(0x600206, 1, "CLC", [copy(reg(512, 1), const(0, 1))]),
                ret(0x600207),
            ]),
            # EAX and ZF are written only on one branch.
            fn(0x600300, "conditional_writer", [
                insn(0x600300, 1, "JNZ", [cbranch(0x600310, reg(4))]),
                ret(0x600301),
                insn(0x600310, 1, "MOV EAX,5", [copy(reg(0), const(5))]),
                insn(0x600311, 1, "SET ZF", [copy(reg(518, 1), const(1, 1))]),
                ret(0x600312),
            ]),
            fn(0x600400, "conditional_caller", [
                insn(0x600400, 1, "MOV EAX,9", [copy(reg(0), const(9))]),
                insn(0x600401, 1, "CLC", [copy(reg(518, 1), const(0, 1))]),
                insn(0x600402, 5, "CALL 0x600300", [["CALL", None, [const(0x600300, 8)]]]),
                insn(0x600407, 1, "ADD ECX,EAX+ZF", [["INT_ADD", reg(4), [reg(0), reg(518, 1)]]]),
                ret(0x600408),
            ]),
            # One diamond arm dirties ZF; the other calls a callee that writes ZF.
            fn(0x600500, "diamond", [
                insn(0x600500, 1, "JNZ", [cbranch(0x600510, reg(0))]),
                insn(0x600501, 1, "CLC", [copy(reg(518, 1), const(0, 1))]),
                insn(0x600502, 1, "JMP", [branch(0x600515)]),
                insn(0x600510, 5, "CALL 0x600320", [["CALL", None, [const(0x600320, 8)]]]),
                ret(0x600515),
            ]),
            # The second visit to the call sees ECX dirtied after the first visit.
            fn(0x600600, "loop_caller", [
                insn(0x600600, 1, "MOV EDX,2", [copy(reg(8), const(2))]),
                insn(0x600601, 5, "CALL 0x600120", [["CALL", None, [const(0x600120, 8)]]]),
                insn(0x600606, 1, "MOV ECX,42", [copy(reg(4), const(42))]),
                insn(0x600607, 1, "DEC/JZ", [
                    ["INT_SUB", reg(8), [reg(8), const(1)]],
                    ["INT_EQUAL", reg(518, 1), [reg(8), const(0)]],
                    cbranch(0x60060D, reg(518, 1)),
                ]),
                insn(0x600608, 1, "JMP", [branch(0x600601)]),
                ret(0x60060D),
            ]),
            # Indirect calls may read/write all cached state: dirty EDX must be flushed and
            # the callee's EDX must be reloaded before the caller consumes it.
            fn(0x600700, "indirect_caller", [
                insn(0x600700, 1, "MOV EDX,44", [copy(reg(8), const(0x44))]),
                insn(0x600701, 1, "MOV EBX,33", [copy(reg(12), const(0x33))]),
                insn(0x600702, 1, "STC", [copy(reg(512, 1), const(1, 1))]),
                insn(0x600703, 5, "CALL EDX", [["CALLIND", None, [const(0x600800, 4)]]]),
                insn(0x600708, 1, "MOV EBX,55", [copy(reg(12), const(0x55))]),
                insn(0x600709, 1, "MOV ECX,EDX", [copy(reg(4), reg(8))]),
                ret(0x60070A),
            ]),
            fn(0x600800, "indirect_target", [
                insn(0x600800, 1, "MOV EDX,99", [copy(reg(8), const(0x99))]),
                ret(0x600801),
            ]),
            # The secondary entry starts at a later instruction and must get its own live-in.
            fn(0x600900, "secondary", [
                insn(0x600900, 1, "MOV EAX,1", [copy(reg(0), const(1))]),
                ret(0x600901),
                insn(0x600910, 1, "MOV EBX,EAX", [copy(reg(12), reg(0))]),
                ret(0x600911),
            ]),
            fn(0x600920, "secondary_caller", [
                insn(0x600920, 1, "MOV EAX,0x66", [copy(reg(0), const(0x66))]),
                insn(0x600921, 5, "CALL secondary", [["CALL", None, [const(0x600910, 8)]]]),
                insn(0x600926, 1, "MOV ECX,EBX", [copy(reg(4), reg(12))]),
                ret(0x600927),
            ]),
            # ST0 survives a non-x87 direct call without a spill at the call boundary.
            fn(0x600A00, "x87_caller", [
                *[insn(0x600A00 + i, 1, f"MOV ST{i},ST{i}",
                       [copy(reg(4352 + 16 * i, 10), reg(4352 + 16 * i, 10))])
                  for i in range(8)],
                insn(0x600A08, 5, "CALL 0x600100", [["CALL", None, [const(0x600100, 8)]]]),
                ret(0x600A0D),
            ]),
            # An x87 callee requires both a pre-call spill and reload before the caller reads ST0.
            fn(0x600A10, "x87_writer_caller", [
                insn(0x600A10, 1, "MOV ST0,ST1", [copy(reg(4352, 10), reg(4368, 10))]),
                insn(0x600A11, 5, "CALL 0x600A20", [["CALL", None, [const(0x600A20, 8)]]]),
                insn(0x600A16, 1, "MOV ST1,ST0", [copy(reg(4368, 10), reg(4352, 10))]),
                ret(0x600A17),
            ]),
            fn(0x600A20, "x87_callee", [
                insn(0x600A20, 1, "FADD", [["FLOAT_ADD", reg(4352, 10),
                                              [reg(4352, 10), reg(4368, 10)]]]),
                ret(0x600A21),
            ]),
            # An 8-bit write must preserve the untouched upper bytes of EAX.
            fn(0x600B00, "partial_gpr", [
                insn(0x600B00, 1, "MOV AL,AB", [copy(reg(0, 1), const(0xAB, 1))]),
                insn(0x600B01, 5, "CALL 0x600100", [["CALL", None, [const(0x600100, 8)]]]),
                ret(0x600B06),
            ]),
            # Hook writes a local cached register before translated p-code reads it.
            fn(0x600C00, "hooked", [
                insn(0x600C00, 1, "MOV EBX,EAX", [copy(reg(12), reg(0))]),
                ret(0x600C01),
            ]),
            fn(0x600D00, "memory_update", [
                insn(0x600D00, 1, "MOV EDX,[EAX]", [
                    ["LOAD", reg(8), [const(417, 8), reg(0)]],
                ]),
                insn(0x600D01, 1, "ADD EDX,ECX", [
                    ["INT_ADD", reg(8), [reg(8), reg(4)]],
                ]),
                insn(0x600D02, 1, "MOV [EAX],EDX", [
                    ["STORE", None, [const(417, 8), reg(0), reg(8)]],
                ]),
                ret(0x600D03),
            ]),
        ]
        text, files = emit(fns, extra={0x600900: [0x600910]}, hooks="600c00 R_EAX=0x77;\n")

        assert not any(token in site_body(text, 0x600003)
                       for token in ("STV(R+", "STF(R+", "R["))
        assert not any(token in site_body(text, 0x600201)
                       for token in ("STV(R+", "STF(R+", "R["))
        assert "STV(R+0,eax,4);" in site_body(text, 0x600402)
        assert "R[518]=fZF;" in site_body(text, 0x600402)
        assert "fZF=R[518];" in site_body(text, 0x600510)
        assert "STV(R+4,ecx,4);" in site_body(text, 0x600601)
        indirect = site_body(text, 0x600703)
        assert ("STV(R+8,edx,4);" in indirect and "STV(R+12,ebx,4);" in indirect
                and "R[512]=fCF;" in indirect), indirect
        after_indirect = site_body(text, 0x600703).split("rt_call(c,_t);", 1)[1]
        assert "edx=(uint32_t)LDV(R+8,4);" in after_indirect
        assert "ebx=(uint32_t)LDV(R+12,4);" not in after_indirect
        assert "fCF=R[512];" not in after_indirect
        assert "STV(R+0,eax,4);" in site_body(text, 0x600921)
        assert "ebx=(uint32_t)LDV(R+12,4);" in site_body(text, 0x600921)
        assert not any(token in site_body(text, 0x600a08)
                       for token in ("STF(R+", "LDF(R+"))
        assert "STF(R+4352,st0);" in site_body(text, 0x600a11)
        assert "st0=LDF(R+4352);" in site_body(text, 0x600a11)
        assert ("SAVE_REGS;" in site_body(text, 0x600b01)
                or "STV(R+0,eax,4);" in site_body(text, 0x600b01))
        assert "void g_600910(CPU *c)" in text

        harness = r"""
#include "rt.h"
#include <stdio.h>
#include <string.h>
uint8_t arena[65536] __attribute__((aligned(16)));
uint8_t *MEM = arena;
void rt_lock(void) {}
void rt_unlock(void) {}
void rt_fallback(CPU *c, uint32_t a) { (void)c; (void)a; }
void rt_trap(CPU *c, int code, uint32_t a) { (void)c; (void)code; (void)a; __builtin_trap(); }
uint64_t rt_rdtsc(void) { return 0; }
void rt_cpuid(CPU *c) { (void)c; }
void g_600000(CPU *c); void g_600100(CPU *c); void g_600200(CPU *c);
void g_600400(CPU *c); void g_600500(CPU *c); void g_600600(CPU *c);
void g_600700(CPU *c); void g_600800(CPU *c); void g_600910(CPU *c);
void g_600920(CPU *c); void g_600a00(CPU *c); void g_600a10(CPU *c);
void g_600b00(CPU *c); void g_600c00(CPU *c);
void rt_call(CPU *c, uint32_t a) { if (a == 0x600800) g_600800(c); else rt_fallback(c, a); }
#define CHECK(x) do { if (!(x)) { printf("failed line %d\n", __LINE__); return 1; } } while (0)
int main(void) {
    CPU c; memset(&c, 0, sizeof c);
    STV(c.r+0, 0x31, 4); c.r[512]=0; STF(c.r+4368, 3.25); g_600000(&c);
    CHECK(LDV(c.r+12,4)==0x55 && c.r[512]==1 && LDF(c.r+4352)==3.25);

    c.r[512]=1; g_600200(&c); CHECK(c.r[512]==0);
    STV(c.r+4,0,4); g_600400(&c);
    CHECK(LDV(c.r+0,4)==9 && c.r[518]==0 && LDV(c.r+4,4)==9);
    STV(c.r+4,1,4); g_600400(&c);
    CHECK(LDV(c.r+0,4)==5 && c.r[518]==1 && LDV(c.r+4,4)==6);

    STV(c.r+0,0,4); g_600500(&c);
    if (c.r[518]!=0) { printf("diamond dirty arm zf=%u\n", c.r[518]); return 1; }
    STV(c.r+0,1,4); g_600500(&c);
    if (c.r[518]!=1) { printf("diamond call arm zf=%u\n", c.r[518]); return 1; }
    STV(c.r+4,7,4); g_600600(&c);
    if (LDV(c.r+4,4)!=42 || LDV(c.r+0,4)!=42 || LDV(c.r+8,4)!=0) {
        printf("loop ecx=%x eax=%x edx=%x\n", (unsigned)LDV(c.r+4,4),
               (unsigned)LDV(c.r+0,4), (unsigned)LDV(c.r+8,4));
        return 1;
    }

    g_600700(&c);
    if (LDV(c.r+8,4)!=0x99 || LDV(c.r+4,4)!=0x99 || LDV(c.r+12,4)!=0x55 || c.r[512]!=1) {
        printf("indirect eax=%x ecx=%x edx=%x ebx=%x\n", (unsigned)LDV(c.r,4),
               (unsigned)LDV(c.r+4,4), (unsigned)LDV(c.r+8,4), (unsigned)LDV(c.r+12,4));
        return 1;
    }
    STV(c.r+0,0x55,4); g_600910(&c); CHECK(LDV(c.r+12,4)==0x55);
    g_600920(&c);
    if (LDV(c.r+4,4)!=0x66 || LDV(c.r+12,4)!=0x66) {
        printf("secondary caller ecx=%x ebx=%x\n", (unsigned)LDV(c.r+4,4),
               (unsigned)LDV(c.r+12,4));
        return 1;
    }

    for (int i=0; i<8; ++i) STF(c.r+4352+16*i, i+0.5);
    g_600a00(&c);
    for (int i=0; i<8; ++i) CHECK(LDF(c.r+4352+16*i)==i+0.5);
    STF(c.r+4352, 2.5); STF(c.r+4368, 4.5);
    g_600a10(&c); CHECK(LDF(c.r+4352)==9.0 && LDF(c.r+4368)==9.0);
    STV(c.r+0,0x12345678,4); g_600b00(&c);
    CHECK(LDV(c.r+0,4)==0x123456ab);
    STV(c.r+0,0x11,4); g_600c00(&c);
    CHECK(LDV(c.r+0,4)==0x77 && LDV(c.r+12,4)==0x77);
    puts("LIVENESS-OK");
    return 0;
}
"""
        build_and_run(files, harness)

        reference_hooks = "".join(
            f"{f['entry']:x} (void)0;\n" for f in fns if f["entry"] != 0x600C00
        ) + "600c00 R_EAX=0x77;\n"
        _, reference_files = emit(
            fns, extra={0x600900: [0x600910]}, hooks=reference_hooks,
            name="reference", output_dir=WORK / "reference-out")
        differential_harness = r"""
#include "rt.h"
#include <stdio.h>
#include <string.h>
uint8_t arena[65536] __attribute__((aligned(16)));
uint8_t *MEM = arena;
void rt_lock(void) {}
void rt_unlock(void) {}
void rt_fallback(CPU *c, uint32_t a) { (void)c; (void)a; }
void rt_trap(CPU *c, int code, uint32_t a) { (void)c; (void)code; (void)a; __builtin_trap(); }
uint64_t rt_rdtsc(void) { return 0; }
void rt_cpuid(CPU *c) { (void)c; }
void g_600400(CPU *c); void g_600500(CPU *c); void g_600600(CPU *c);
void g_600a10(CPU *c); void g_600b00(CPU *c); void g_600d00(CPU *c);
void rt_call(CPU *c, uint32_t a) { rt_trap(c, TRAP_NOFN, a); }
static uint32_t next_value(uint32_t *state) {
    *state = *state * 1664525u + 1013904223u;
    return *state >> 8;
}
static void snapshot(CPU *c) {
    const uint8_t *bytes = c->r;
    for (size_t i = 0; i < sizeof c->r; ++i) printf("%02x", bytes[i]);
    for (size_t i = 128; i < 128 + 512 * 4; ++i) printf("%02x", arena[i]);
    putchar('\n');
}
int main(void) {
    CPU c;
    uint32_t state = 0x6d2b79f5u;
    for (unsigned n = 0; n < 64; ++n) {
        memset(&c, 0, sizeof c);
        for (size_t i = 0; i < sizeof arena; ++i) arena[i] = (uint8_t)next_value(&state);
        STV(c.r + 16, 60000, 4);
        STV(c.r + 4, next_value(&state) & 1, 4);
        STV(c.r + 0, next_value(&state) & 1, 4);
        c.r[518] = (uint8_t)(next_value(&state) & 1);
        for (int i = 0; i < 8; ++i)
            STF(c.r + 4352 + 16 * i, (double)(next_value(&state) % 1000) / 16.0);
        g_600400(&c); snapshot(&c);
        STV(c.r + 0, next_value(&state) & 1, 4);
        g_600500(&c); snapshot(&c);
        g_600600(&c);
        g_600a10(&c);
        STV(c.r + 0, 0x12345600u | (next_value(&state) & 0xff), 4);
        g_600b00(&c);
        uint32_t address = 128 + (next_value(&state) % 512) * 4;
        STV(c.r + 0, address, 4);
        STV(c.r + 4, next_value(&state), 4);
        g_600d00(&c);
        snapshot(&c);
    }
    puts("LIVENESS-OK");
    return 0;
}
"""
        optimized_output = build_and_run(
            files, differential_harness, name="optimized-differential")
        reference_output = build_and_run(
            reference_files, differential_harness, name="reference-differential")
        assert optimized_output == reference_output, "optimized and conservative states differ"
    finally:
        shutil.rmtree(WORK, ignore_errors=True)


if __name__ == "__main__":
    main()
