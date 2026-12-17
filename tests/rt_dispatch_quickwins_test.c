#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "rt.h"
#include "host/fme_macbeth_shim.h"

uint8_t *MEM;

static int hostfn_checks, hostfn_calls, import_calls, script_calls, fallback_calls, native_calls;
static void native_target(CPU *c) { (void)c; native_calls++; }

const uint32_t rt_fn_addr[] = { 0x00400000u, 0x0107ffffu, 0x02000000u };
const GuestFn rt_fn_ptr[] = { native_target, native_target, native_target };
const int rt_fn_count = 3;

int fme_macbeth_is_hostfn(uint32_t a) {
    hostfn_checks++;
    return a == FME_HOSTFN_BASE + 8u;
}
void fme_macbeth_hostfn_call(CPU *c, uint32_t a) { (void)c; (void)a; hostfn_calls++; }
void rt_import_call(CPU *c, uint32_t a) { (void)c; (void)a; import_calls++; }
void rt_script_call(CPU *c, uint32_t a) { (void)c; (void)a; script_calls++; }
void rt_fallback(CPU *c, uint32_t a) { (void)c; (void)a; fallback_calls++; }
void rt_trap(CPU *c, int kind, uint32_t a) { (void)c; (void)kind; (void)a; abort(); }

static void check(const char *name, int ok) {
    printf("%s: %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok) exit(1);
}

int main(void) {
    CPU cpu = {0};
    rt_call(&cpu, 0x02000000u);
    check("ordinary dispatch calls native target without querying FME host functions",
          native_calls == 1 && hostfn_checks == 0);

    rt_call(&cpu, FME_HOSTFN_BASE + 8u);
    check("FME host function routes before import and script dispatch",
          hostfn_checks == 1 && hostfn_calls == 1 &&
          import_calls == 0 && script_calls == 0 && fallback_calls == 0);

    rt_call(&cpu, 0xFEE00000u);
    check("import range lower bound routes to imports",
          hostfn_checks == 2 && import_calls == 1 && script_calls == 0);
    rt_call(&cpu, 0xFEE0FFFFu);
    check("import range upper edge remains an import",
          hostfn_checks == 3 && import_calls == 2);
    rt_call(&cpu, 0xFEE10000u);
    check("address after import range falls back", fallback_calls == 1);

    rt_call(&cpu, 0xFEE20000u);
    check("script range lower bound routes to scripts",
          script_calls == 1 && hostfn_checks == 5);
    rt_call(&cpu, 0xFEE2FFFFu);
    check("script range upper edge remains a script",
          script_calls == 2 && hostfn_checks == 6);
    rt_call(&cpu, 0xFEE30000u);
    check("address after script range falls back", fallback_calls == 2);

    rt_call(&cpu, FME_HOSTFN_END);
    check("FME host-function range excludes its end", hostfn_calls == 1 && fallback_calls == 3);
    rt_call(&cpu, 0x00400000u);
    rt_call(&cpu, 0x0107ffffu);
    rt_call(&cpu, 0x00400001u);
    rt_call(&cpu, 0x01080000u);
    check("direct table edges dispatch and holes fall back", native_calls == 3 && fallback_calls == 5);
    return 0;
}
