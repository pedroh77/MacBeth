// Unit tests for Oblivion runtime fixes in upstream/recomp/rt_dispatch.c (GitHub Issue #15):
//   1. Havok fMaxTime discovery at 0x00B2E2E8 (with TimeGlobal::fClamp at 0x00B33E94)
//   2. Runtime World FOV override (keeping Oblivion.ini fDefaultFOV=75 for UI/menus while
//      updating g_fDefaultFOV @ 0x00B0313C and invoking SceneGraph::SetCameraFOV 0x00411160
//      + UpdateParticleFOVData 0x007B70E0 once the 3D world SceneGraph is live).
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include "rt.h"

uint8_t *MEM;

static float mock_world_fov = 0.0f;
float fnv_display_oblivion_world_fov(void) { return mock_world_fov; }

static int import_calls = 0;
void rt_import_call(CPU *c, uint32_t a) {
    (void)c; (void)a;
    import_calls++;
}

static int set_fov_calls = 0;
static uint32_t set_fov_this = 0;
static float set_fov_arg0 = 0.0f;
static float set_fov_arg1 = -1.0f;
static void stub_set_camera_fov(CPU *c) {
    set_fov_calls++;
    set_fov_this = (uint32_t)LD(c->r + 4, 4); // ECX
    uint32_t esp = (uint32_t)LD(c->r + 16, 4);
    uint32_t b0 = (uint32_t)LDM(esp + 4u, 4);
    uint32_t b1 = (uint32_t)LDM(esp + 8u, 4);
    memcpy(&set_fov_arg0, &b0, 4);
    memcpy(&set_fov_arg1, &b1, 4);
    // Simulate SceneGraph::SetCameraFOV writing SceneGraph::cameraFOV (+0xEC).
    STM(set_fov_this + 0xECu, b0, 4);
    // Clobber volatile registers to verify rt_oblivion_call_guest restores CPU state.
    ST(c->r + 0, 0xDEADBEEFu, 4);
    ST(c->r + 4, 0xCAFEBABEu, 4);
    ST(c->r + 8, 0x12345678u, 4);
}

static int particle_fov_calls = 0;
static float particle_fov_arg0 = 0.0f;
static void stub_update_particle_fov(CPU *c) {
    particle_fov_calls++;
    uint32_t esp = (uint32_t)LD(c->r + 16, 4);
    uint32_t b0 = (uint32_t)LDM(esp + 4u, 4);
    memcpy(&particle_fov_arg0, &b0, 4);
    ST(c->r + 0, 0xBAADF00Du, 4);
}

const uint32_t rt_fn_addr[] = { 0x00411160u, 0x007B70E0u };
const GuestFn rt_fn_ptr[]   = { stub_set_camera_fov, stub_update_particle_fov };
const int rt_fn_count = 2;

void rt_trap(CPU *c, int kind, uint32_t addr) {
    (void)c;
    fprintf(stderr, "FAIL: unexpected rt_trap kind=%d addr=%#x\n", kind, addr);
    exit(2);
}

static void write_f32(uint32_t va, float v) {
    uint32_t bits = 0;
    memcpy(&bits, &v, 4);
    STM(va, bits, 4);
}
static float read_f32(uint32_t va) {
    uint32_t bits = (uint32_t)LDM(va, 4);
    float v = 0.0f;
    memcpy(&v, &bits, 4);
    return v;
}

static int fail_count = 0;
#define CHECK(cond, msg) do { \
    if (!(cond)) { fprintf(stderr, "FAIL: %s\n", (msg)); fail_count++; } \
} while (0)

static void tick_main_loop(CPU *c) {
    uint32_t esp = 0x00200000u;
    STM(esp, 0x0040D8A5u, 4); // Main::Update return address
    ST(c->r + 16, esp, 4);
    rt_call(c, 0xFEE00004u);  // Win32 import thunk
}

int main(void) {
    // Map a 16 MB virtual guest arena covering 0x00000000..0x01000000.
    MEM = mmap(NULL, 0x01000000u, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (MEM == MAP_FAILED) { perror("mmap"); return 1; }

    CPU cpu;
    memset(&cpu, 0, sizeof cpu);
    ST(cpu.r + 0, 0x11111111u, 4); // EAX
    ST(cpu.r + 4, 0x22222222u, 4); // ECX
    ST(cpu.r + 8, 0x33333333u, 4); // EDX

    // --- 1. Tick Fix: fClamp works even before fMaxTime is populated, then discovers 0x00B2E2E8 ---
    MEM[0x00B33E90u] = 0; // bDisableClamp = 0
    write_f32(0x00B33E94u, 0.0f);
    write_f32(0x00B2E2E8u, 0.0f);
    write_f32(0x00B097C0u, 0.0f);

    tick_main_loop(&cpu);
    usleep(8000); // ~8 ms -> > 1/300 s and < 1/60 s
    tick_main_loop(&cpu);
    float clamp1 = read_f32(0x00B33E94u);
    CHECK(clamp1 >= 3.3f && clamp1 <= 50.0f, "TimeGlobal::fClamp updated even while fMaxTime == 0");

    // Now populate live Havok fMaxTime at 0x00B2E2E8 (1/60 s) and tick at ~8 ms (~125 FPS).
    write_f32(0x00B2E2E8u, 1.0f / 60.0f);
    usleep(8000);
    tick_main_loop(&cpu);
    float fmax = read_f32(0x00B2E2E8u);
    CHECK(fmax > 0.003f && fmax < (1.0f / 60.0f), "Havok fMaxTime @ 0x00B2E2E8 scaled below 1/60s");
    CHECK(read_f32(0x00B097C0u) == 0.0f, "Legacy address 0x00B097C0 untouched when 0x00B2E2E8 is valid");

    // --- 2. Runtime FOV: fail-closed when 0x00B0313C is not 75.0f ---
    const uint32_t sg1 = 0x00300000u;
    const uint32_t cam1 = 0x00310000u;
    STM(0x00B333CCu, sg1, 4);
    STM(sg1 + 0xDCu, cam1, 4);
    write_f32(sg1 + 0xECu, 75.0f);
    write_f32(0x00B0313Cu, 0.0f); // unexpected value -> must fail closed
    mock_world_fov = 90.0f;
    tick_main_loop(&cpu);
    CHECK(set_fov_calls == 0 && particle_fov_calls == 0, "FOV fails closed when g_fDefaultFOV != 75");
    CHECK(read_f32(0x00B0313Cu) == 0.0f, "g_fDefaultFOV untouched on fail-closed");

    // --- 3. Runtime FOV: applies 90.0f once g_fDefaultFOV == 75.0f and world SceneGraph is live ---
    write_f32(0x00B0313Cu, 75.0f);
    tick_main_loop(&cpu);
    CHECK(fabsf(read_f32(0x00B0313Cu) - 90.0f) < 1e-4f, "g_fDefaultFOV updated to 90.0");
    CHECK(set_fov_calls == 1, "SceneGraph::SetCameraFOV called once");
    CHECK(set_fov_this == sg1, "SetCameraFOV ECX == world SceneGraph");
    CHECK(fabsf(set_fov_arg0 - 90.0f) < 1e-4f && set_fov_arg1 == 0.0f, "SetCameraFOV args == (90.0, 0.0)");
    CHECK(particle_fov_calls == 1 && fabsf(particle_fov_arg0 - 90.0f) < 1e-4f, "UpdateParticleFOVData(90.0) called once");
    CHECK((uint32_t)LD(cpu.r + 0, 4) == 0x11111111u &&
          (uint32_t)LD(cpu.r + 4, 4) == 0x22222222u &&
          (uint32_t)LD(cpu.r + 8, 4) == 0x33333333u, "Caller CPU registers preserved across guest FOV calls");

    // Subsequent frame on same SceneGraph must be a no-op.
    tick_main_loop(&cpu);
    CHECK(set_fov_calls == 1 && particle_fov_calls == 1, "No redundant SetCameraFOV calls on same SceneGraph");

    // Recreated SceneGraph re-applies FOV cleanly.
    const uint32_t sg2 = 0x00320000u;
    STM(0x00B333CCu, sg2, 4);
    STM(sg2 + 0xDCu, cam1, 4);
    write_f32(sg2 + 0xECu, 75.0f);
    tick_main_loop(&cpu);
    CHECK(set_fov_calls == 2 && set_fov_this == sg2 && particle_fov_calls == 2,
          "Recreated SceneGraph re-applies world FOV");

    CHECK(import_calls == 7, "All 7 Main::Update import calls forwarded");

    munmap(MEM, 0x01000000u);
    if (fail_count) {
        fprintf(stderr, "FAIL: %d check(s) failed\n", fail_count);
        return 1;
    }
    printf("PASS: oblivion_runtime_fixes_test (all checks passed)\n");
    return 0;
}
