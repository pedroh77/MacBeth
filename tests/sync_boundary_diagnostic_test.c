#include <stdint.h>
#include <stdlib.h>
#include "../upstream/recomp/host/shims_sync.c"

uint8_t *MEM;
_Thread_local uint32_t host_last_error;
_Thread_local uint32_t rt_ct_ring[256], rt_ct_pos;

void host_sync_boundary(CPU *c);
void host_sync_diagnostics(CPU *c);
void rt_call(CPU *c, uint32_t a) { (void)c; (void)a; }
void rt_calltrace_dump(void) {}
void host_thread_init(CPU *c, uint32_t size) { (void)c; (void)size; }
int host_run_guest(CPU *c, uint32_t entry) { (void)c; (void)entry; return 0; }

int main(void) {
    MEM = calloc(1, 1 << 20);
    if (!MEM) return 2;

    CPU cpu = {0};
    SETREG(&cpu, R_ESP, 0x1000u);
    P32(0x1000u, 0x00401123u);
    SETREG(&cpu, 272, 0x2000u);
    P32(0x2024u, 1u);

    for (unsigned i = 0; i < 8192; i++) host_sync_boundary(&cpu);
    if (diagnostic_calls != (getenv("FNV_TRACE_SYNC") ? 8192u : 0u)) return 3;
    host_sync_diagnostics(&cpu);
    free(MEM);
    return 0;
}
